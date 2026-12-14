#include <hksr/control/ExplorationNavigation.hpp>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using namespace hksr::api;

void Check(bool ok, const char* message) {
    if (!ok)
        throw std::runtime_error(message);
}

struct FakeExplorationOps final : ExplorationNavigationOperations {
    bool entity_valid = true;
    bool target_valid = true;
    bool has_acc = true;
    bool attach_ok = true;
    bool attached_by_us = true;
    bool detach_ok = true;
    bool release_ok = true;
    bool submit_ok = true;
    bool gait_ok = true;
    std::optional<Position3> sample_result = Position3{1.f, 0.f, 2.f};

    int ensure_calls = 0;
    int detach_calls = 0;
    int submit_calls = 0;
    int gait_calls = 0;
    int stop_calls = 0;
    int speed_calls = 0;
    int turn_calls = 0;
    int release_calls = 0;

    Position3 last_dest{};
    ExplorationGait last_gait = ExplorationGait::None;
    bool last_update = false;
    float last_speed = 1.f;
    Position3 last_turn{};

    ExplorationNavTelemetry telemetry{};
    ExplorationEntityPose target_pose{true, {10.f, 1.f, 20.f}, 45.f};
    ExplorationMovementProfile self_profile{true, 0.95f, 5.11f, 7.50f, 0.36f, 1.10f, 3.39f};
    ExplorationMovementProfile target_profile{true, 0.95f, 5.11f, 7.50f, 0.27f, 1.40f, 3.98f};
    GameEntity* target_entity_hint = nullptr;

    bool IsEntityValid(EntityToken, GameWorld*) const override { return entity_valid; }
    bool IsTargetValid(GameEntity*, GameWorld*) const override { return target_valid; }
    bool HasAdventureController(GameEntity*) const override { return has_acc; }
    ExplorationNavAttachResult EnsureNavigation(GameEntity*) override {
        ++ensure_calls;
        if (!attach_ok)
            return {false, false, "attach failed"};
        return {true, attached_by_us, {}};
    }
    bool DetachNavigation(GameEntity*) override {
        ++detach_calls;
        return detach_ok;
    }
    bool SubmitMove(GameEntity*, Position3 destination, ExplorationGait gait, bool update_existing,
                    std::string& error) override {
        ++submit_calls;
        last_dest = destination;
        last_gait = gait;
        last_update = update_existing;
        if (!submit_ok) {
            error = "submit rejected";
            return false;
        }
        return true;
    }
    bool SetMoveGait(GameEntity*, ExplorationGait gait, std::string& error) override {
        ++gait_calls;
        last_gait = gait;
        if (!gait_ok) {
            error = "gait rejected";
            return false;
        }
        return true;
    }
    void StopMove(GameEntity*) override { ++stop_calls; }
    void SetSpeedRatio(GameEntity*, float ratio) override {
        ++speed_calls;
        last_speed = ratio;
    }
    void TurnInPlace(GameEntity*, Position3 world_direction) override {
        ++turn_calls;
        last_turn = world_direction;
    }
    std::optional<Position3> SampleNavMesh(GameEntity*, Position3, float) const override { return sample_result; }
    ExplorationEntityPose ReadEntityPose(GameEntity*) const override { return target_pose; }
    ExplorationMovementProfile ReadMovementProfile(GameEntity* e) const override {
        return (target_entity_hint && e == target_entity_hint) ? target_profile : self_profile;
    }
    ExplorationNavTelemetry ReadTelemetry(GameEntity*) const override { return telemetry; }
    bool ReleaseResources() override {
        ++release_calls;
        return release_ok;
    }
};

} // namespace

int main() {
    auto* world = reinterpret_cast<GameWorld*>(0x1000);
    auto* entity = reinterpret_cast<GameEntity*>(0x2000);
    auto* target = reinterpret_cast<GameEntity*>(0x3000);
    const EntityToken token{entity, 1};
    WorldFrame frame{};
    frame.world = world;

    // 1. Happy path: EnsureReady -> MoveTo -> UpdateGait -> SetSpeedRatio -> TurnInPlace -> Close.
    {
        auto ops = std::make_unique<FakeExplorationOps>();
        auto* raw = ops.get();
        raw->telemetry.has_navigation = true;
        raw->telemetry.on_navmesh = true;
        raw->telemetry.in_standby_anim_zone = false;
        raw->telemetry.motion = ExplorationGait::Run;
        raw->telemetry.nav_state = ExplorationNavState::Pathing;
        raw->telemetry.pose_valid = true;
        raw->telemetry.position = {3.f, 0.f, 4.f};
        raw->telemetry.yaw_degrees = 90.f;

        ExplorationNavigationSession session(token, world, std::move(ops));
        Check(session.EnsureReady(frame), "EnsureReady should succeed");
        Check(session.Status().ready && session.Status().attached_navigation, "status should record attached nav");
        Check(raw->ensure_calls == 1, "EnsureNavigation should be called once");
        Check(session.EnsureReady(frame) && raw->ensure_calls == 1, "EnsureReady should be idempotent");

        Check(session.MoveTo(frame, {5.f, 0.f, 6.f}, ExplorationGait::Run, false), "MoveTo should succeed");
        Check(raw->submit_calls == 1 && !raw->last_update && raw->last_gait == ExplorationGait::Run,
              "MoveTo should forward args");
        Check(session.MoveTo(frame, {7.f, 0.f, 8.f}, ExplorationGait::Sprint, true), "MoveTo update should succeed");
        Check(raw->submit_calls == 2 && raw->last_update && raw->last_gait == ExplorationGait::Sprint,
              "MoveTo update_existing should forward");

        Check(session.UpdateGait(frame, ExplorationGait::Walk), "UpdateGait should succeed");
        Check(raw->gait_calls == 1 && raw->last_gait == ExplorationGait::Walk, "UpdateGait should forward gait");

        session.SetSpeedRatio(3.5f);
        Check(raw->speed_calls == 1 && std::abs(raw->last_speed - 2.0f) < 1e-4f, "SetSpeedRatio should clamp upper");
        session.SetSpeedRatio(0.1f);
        Check(raw->speed_calls == 2 && std::abs(raw->last_speed - 0.5f) < 1e-4f, "SetSpeedRatio should clamp lower");

        session.TurnInPlace({3.f, 99.f, 4.f});
        Check(raw->turn_calls == 1 && std::abs(raw->last_turn.x - 0.6f) < 1e-4f && raw->last_turn.y == 0.f &&
                  std::abs(raw->last_turn.z - 0.8f) < 1e-4f,
              "TurnInPlace should flatten Y and normalize");
        session.TurnInPlace({0.f, 5.f, 0.f});
        Check(raw->turn_calls == 1, "TurnInPlace should ignore degenerate horizontal direction");

        const auto sampled = session.SampleNavMesh(frame, {1.f, 0.f, 2.f}, 3.f);
        Check(sampled.has_value() && sampled->x == 1.f && sampled->z == 2.f, "SampleNavMesh should return sample");

        const auto target_pose = session.ReadTargetPose(frame, target);
        Check(target_pose.valid && target_pose.position.x == 10.f && target_pose.yaw_degrees == 45.f,
              "ReadTargetPose should read target pose");

        raw->target_entity_hint = target;
        const auto self_prof = session.ReadMovementProfile(frame);
        const auto target_prof = session.ReadMovementProfile(frame, target);
        Check(self_prof.valid && std::abs(self_prof.sprint_stop_distance - 3.39f) < 1e-3f,
              "ReadMovementProfile(frame) should read owner profile");
        Check(target_prof.valid && std::abs(target_prof.sprint_stop_distance - 3.98f) < 1e-3f,
              "ReadMovementProfile(frame, target) should read target profile");

        const auto tel = session.PollTelemetry(frame);
        Check(tel.pose_valid && !tel.in_standby_anim_zone && tel.motion == ExplorationGait::Run &&
                  tel.nav_state == ExplorationNavState::Pathing,
              "PollTelemetry should update and return telemetry");
        Check(!session.Status().in_standby_anim_zone && session.Status().motion == ExplorationGait::Run &&
                  session.Status().nav_state == ExplorationNavState::Pathing,
              "Status should reflect telemetry");

        session.Stop();
        Check(raw->stop_calls == 1, "Stop should call StopMove");

        Check(session.Close(frame), "Close should succeed");
        Check(raw->stop_calls == 2, "Close should stop active movement");
        Check(raw->detach_calls == 1, "Close should detach dynamically attached navigation");
        Check(raw->release_calls == 1, "Close should release native resources");
        Check(session.Close(frame) && raw->detach_calls == 1, "Close should be idempotent");
    }

    // 2. Pre-existing navigation component (attached_by_us == false) must NOT be detached on Close.
    {
        auto ops = std::make_unique<FakeExplorationOps>();
        auto* raw = ops.get();
        raw->attached_by_us = false;
        ExplorationNavigationSession session(token, world, std::move(ops));
        Check(session.EnsureReady(frame), "EnsureReady should succeed with pre-existing nav");
        Check(!session.Status().attached_navigation, "attached_navigation must be false when pre-existing");
        Check(session.Close(frame), "Close should succeed");
        Check(raw->detach_calls == 0, "Close must NOT detach pre-existing navigation");
    }

    // 3. Missing ACC rejects EnsureReady cleanly; wrong world rejects calls.
    {
        auto ops = std::make_unique<FakeExplorationOps>();
        ops->has_acc = false;
        ExplorationNavigationSession session(token, world, std::move(ops));
        Check(!session.EnsureReady(frame) && !session.Status().error.empty(), "Missing ACC must fail EnsureReady");
        WorldFrame other_world{};
        other_world.world = reinterpret_cast<GameWorld*>(0x9999);
        Check(!session.MoveTo(other_world, {1.f, 0.f, 1.f}, ExplorationGait::Walk, false),
              "Wrong world must fail MoveTo");
        Check(session.Close(frame), "Close should clean up cleanly even after failure");
    }

    std::cout << "ExplorationNavigationSession unit tests passed.\n";
    return 0;
}
