#include <hksr/control/ExplorationNavigation.hpp>
#include "../../adapters/control/ExplorationNavigationBindings.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace hksr::api {
struct ExplorationNavigationSession::State {
    EntityToken owner;
    GameWorld* world = nullptr;
    std::unique_ptr<ExplorationNavigationOperations> ops;
    bool attached_navigation = false;
    bool nav_ready = false;
    bool closing = false;
    float applied_speed_ratio = 1.f;
    ExplorationNavStatus status;

    State(EntityToken token, GameWorld* w, std::unique_ptr<ExplorationNavigationOperations> operations)
        : owner(token), world(w), ops(std::move(operations)) {
        if (!ops)
            throw std::invalid_argument("exploration navigation operations required");
    }

    bool AliveInFrame(const WorldFrame& frame) const {
        return !closing && frame.world == world && ops->IsEntityValid(owner, world);
    }

    void SyncTelemetry(const ExplorationNavTelemetry& telemetry) {
        status.has_navigation = telemetry.has_navigation;
        status.on_navmesh = telemetry.on_navmesh;
        status.in_standby_anim_zone = telemetry.in_standby_anim_zone;
        status.motion = telemetry.motion;
        status.nav_state = telemetry.nav_state;
    }

    void ResetSpeed(bool alive) {
        if (std::abs(applied_speed_ratio - 1.f) > 1e-3f) {
            if (alive)
                ops->SetSpeedRatio(owner.entity, 1.f);
            applied_speed_ratio = 1.f;
        }
    }
};

ExplorationNavigationSession::Factory ExplorationNavigationSession::Bind(RuntimeMetadata& metadata) {
    return detail::BindExplorationNavigationAdapter(metadata);
}

ExplorationNavigationSession::ExplorationNavigationSession(EntityToken owner, GameWorld* world,
                                                           std::unique_ptr<ExplorationNavigationOperations> ops)
    : state_(new State(owner, world, std::move(ops))) {}

ExplorationNavigationSession::~ExplorationNavigationSession() {
    delete state_;
}

bool ExplorationNavigationSession::EnsureReady(const WorldFrame& frame) {
    auto& s = *state_;
    if (!s.AliveInFrame(frame)) {
        s.nav_ready = false;
        s.status.ready = false;
        return false;
    }
    if (s.nav_ready)
        return true;
    if (!s.ops->HasAdventureController(s.owner.entity)) {
        s.status.ready = false;
        s.status.error = "actor does not expose exploration movement controller";
        return false;
    }
    const auto attach = s.ops->EnsureNavigation(s.owner.entity);
    if (!attach.ok) {
        s.status.ready = false;
        s.status.error = attach.error.empty() ? "navigation component unavailable" : attach.error;
        return false;
    }
    s.nav_ready = true;
    s.status.ready = true;
    if (attach.attached) {
        s.attached_navigation = true;
        s.status.attached_navigation = true;
    }
    s.status.error.clear();
    return true;
}

bool ExplorationNavigationSession::MoveTo(const WorldFrame& frame, Position3 destination, ExplorationGait gait,
                                          bool update_existing) {
    auto& s = *state_;
    if (!EnsureReady(frame))
        return false;
    if (!std::isfinite(destination.x) || !std::isfinite(destination.y) || !std::isfinite(destination.z)) {
        s.status.error = "navigation destination must be finite";
        return false;
    }
    if (gait == ExplorationGait::None) {
        Stop();
        return true;
    }
    std::string error;
    if (!s.ops->SubmitMove(s.owner.entity, destination, gait, update_existing, error)) {
        s.status.error = std::move(error);
        return false;
    }
    s.status.error.clear();
    return true;
}

bool ExplorationNavigationSession::UpdateGait(const WorldFrame& frame, ExplorationGait gait) {
    auto& s = *state_;
    if (!EnsureReady(frame))
        return false;
    if (gait == ExplorationGait::None) {
        Stop();
        return true;
    }
    std::string error;
    if (!s.ops->SetMoveGait(s.owner.entity, gait, error)) {
        s.status.error = std::move(error);
        return false;
    }
    s.status.error.clear();
    return true;
}

void ExplorationNavigationSession::Stop() {
    auto& s = *state_;
    const bool alive = s.ops->IsEntityValid(s.owner, s.world);
    if (alive && s.nav_ready) {
        s.ops->StopMove(s.owner.entity);
        s.ResetSpeed(true);
    } else {
        s.applied_speed_ratio = 1.f;
    }
    s.status.error.clear();
}

void ExplorationNavigationSession::SetSpeedRatio(float ratio) {
    auto& s = *state_;
    if (!std::isfinite(ratio))
        ratio = 1.f;
    ratio = std::clamp(ratio, 0.5f, 2.0f);
    if (std::abs(ratio - s.applied_speed_ratio) <= 0.02f)
        return;
    if (s.nav_ready && s.ops->IsEntityValid(s.owner, s.world)) {
        s.ops->SetSpeedRatio(s.owner.entity, ratio);
        s.applied_speed_ratio = ratio;
    }
}

void ExplorationNavigationSession::TurnInPlace(Position3 world_direction) {
    auto& s = *state_;
    if (!s.nav_ready || !s.ops->IsEntityValid(s.owner, s.world))
        return;
    const float len2 = world_direction.x * world_direction.x + world_direction.z * world_direction.z;
    if (!std::isfinite(len2) || len2 < 1e-4f)
        return;
    const float inv = 1.f / std::sqrt(len2);
    s.ops->TurnInPlace(s.owner.entity, {world_direction.x * inv, 0.f, world_direction.z * inv});
}

std::optional<Position3> ExplorationNavigationSession::SampleNavMesh(const WorldFrame& frame, Position3 position,
                                                                     float max_distance) const {
    const auto& s = *state_;
    if (!s.AliveInFrame(frame) || !s.nav_ready)
        return {};
    return s.ops->SampleNavMesh(s.owner.entity, position, std::max(0.25f, max_distance));
}

ExplorationEntityPose ExplorationNavigationSession::ReadTargetPose(const WorldFrame& frame, GameEntity* target) const {
    const auto& s = *state_;
    if (s.closing || frame.world != s.world || !target || !s.ops->IsTargetValid(target, s.world))
        return {};
    return s.ops->ReadEntityPose(target);
}

ExplorationMovementProfile ExplorationNavigationSession::ReadMovementProfile(const WorldFrame& frame,
                                                                             GameEntity* target) const {
    const auto& s = *state_;
    if (s.closing || frame.world != s.world)
        return {};
    if (target) {
        if (!s.ops->IsTargetValid(target, s.world))
            return {};
        return s.ops->ReadMovementProfile(target);
    }
    if (!s.ops->IsEntityValid(s.owner, s.world))
        return {};
    return s.ops->ReadMovementProfile(s.owner.entity);
}

ExplorationNavTelemetry ExplorationNavigationSession::PollTelemetry(const WorldFrame& frame) {
    auto& s = *state_;
    if (!s.AliveInFrame(frame)) {
        s.nav_ready = false;
        s.status.ready = false;
        return {};
    }
    const auto telemetry = s.ops->ReadTelemetry(s.owner.entity);
    s.SyncTelemetry(telemetry);
    return telemetry;
}

bool ExplorationNavigationSession::Close(const WorldFrame& frame) {
    auto& s = *state_;
    s.closing = true;
    const bool alive = frame.world == s.world && s.ops->IsEntityValid(s.owner, s.world);
    if (alive && s.nav_ready) {
        s.ops->StopMove(s.owner.entity);
        s.ResetSpeed(true);
    }
    if (s.attached_navigation) {
        if (alive)
            s.ops->DetachNavigation(s.owner.entity);
        s.attached_navigation = false;
        s.status.attached_navigation = false;
    }
    s.nav_ready = false;
    s.status.ready = false;
    return s.ops->ReleaseResources();
}

const ExplorationNavStatus& ExplorationNavigationSession::Status() const {
    return state_->status;
}
} // namespace hksr::api
