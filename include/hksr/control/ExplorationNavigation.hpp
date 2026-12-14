#pragma once
#include <hksr/Export.hpp>
#include <hksr/entity/EntityLifecycle.hpp>
#include <hksr/math/SpatialTypes.hpp>
#include <hksr/world/WorldFrames.hpp>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace hksr::api {
class RuntimeMetadata;

enum class ExplorationGait : std::int32_t {
    None = 0,
    Walk = 1,
    Run = 2,
    Sprint = 3
};

enum class ExplorationNavState : std::int32_t {
    Ready = 0,
    Calculating = 1,
    PreSteer = 2,
    Pathing = 3,
    WaitForRootMotion = 4,
    PostSteer = 5,
    WaitForStop = 6,
    Unknown = -1
};

struct ExplorationEntityPose {
    bool valid = false;
    Position3 position{};
    float yaw_degrees = 0.f;
};

struct ExplorationMovementProfile {
    bool valid = false;
    float walk_speed = 0.96f;
    float run_speed = 5.11f;
    float sprint_speed = 7.50f;
    float walk_stop_distance = 0.35f;
    float run_stop_distance = 1.12f;
    float sprint_stop_distance = 3.38f;
};

struct ExplorationNavTelemetry {
    bool has_navigation = false;
    bool on_navmesh = true;
    bool in_standby_anim_zone = true;
    ExplorationGait motion = ExplorationGait::None;
    ExplorationNavState nav_state = ExplorationNavState::Unknown;
    Position3 position{};
    float yaw_degrees = 0.f;
    bool pose_valid = false;
};

struct ExplorationNavAttachResult {
    bool ok = false;
    bool attached = false;
    std::string error;
};

struct ExplorationNavStatus {
    bool ready = false;
    bool attached_navigation = false;
    bool has_navigation = false;
    bool on_navmesh = true;
    bool in_standby_anim_zone = true;
    ExplorationGait motion = ExplorationGait::None;
    ExplorationNavState nav_state = ExplorationNavState::Ready;
    std::string error;
};

// Semantic adapter contract consumed by ExplorationNavigationSession.
// Keeps all game type/method names, field layouts, and GC retention inside adapters/.
class ExplorationNavigationOperations {
  public:
    virtual ~ExplorationNavigationOperations() = default;
    virtual bool IsEntityValid(EntityToken token, GameWorld* world) const = 0;
    virtual bool IsTargetValid(GameEntity* target, GameWorld* world) const = 0;
    virtual bool HasAdventureController(GameEntity* entity) const = 0;
    virtual ExplorationNavAttachResult EnsureNavigation(GameEntity* entity) = 0;
    virtual bool DetachNavigation(GameEntity* entity) = 0;
    virtual bool SubmitMove(GameEntity* entity, Position3 destination, ExplorationGait gait, bool update_existing,
                            std::string& error) = 0;
    virtual bool SetMoveGait(GameEntity* entity, ExplorationGait gait, std::string& error) = 0;
    virtual void StopMove(GameEntity* entity) = 0;
    virtual void SetSpeedRatio(GameEntity* entity, float ratio) = 0;
    virtual void TurnInPlace(GameEntity* entity, Position3 world_direction) = 0;
    virtual std::optional<Position3> SampleNavMesh(GameEntity* entity, Position3 position, float max_distance) const = 0;
    virtual ExplorationEntityPose ReadEntityPose(GameEntity* entity) const = 0;
    virtual ExplorationMovementProfile ReadMovementProfile(GameEntity* entity) const = 0;
    virtual ExplorationNavTelemetry ReadTelemetry(GameEntity* entity) const = 0;
    virtual bool ReleaseResources() = 0;
};

// Unified single-track native exploration movement & navigation session for any
// entity carrying the exploration movement controller (NPC, Story, and external
// exploration carriers). Never mutates official player or pet state.
class HKSR_API ExplorationNavigationSession {
  public:
    using Factory = std::function<std::unique_ptr<ExplorationNavigationSession>(EntityToken, GameWorld*)>;
    static Factory Bind(RuntimeMetadata& metadata);

    ExplorationNavigationSession(EntityToken owner, GameWorld* world,
                                 std::unique_ptr<ExplorationNavigationOperations> ops);
    ~ExplorationNavigationSession();
    ExplorationNavigationSession(const ExplorationNavigationSession&) = delete;
    ExplorationNavigationSession& operator=(const ExplorationNavigationSession&) = delete;

    bool EnsureReady(const WorldFrame& frame);
    bool MoveTo(const WorldFrame& frame, Position3 destination, ExplorationGait gait, bool update_existing = false);
    bool UpdateGait(const WorldFrame& frame, ExplorationGait gait);
    void Stop();
    void SetSpeedRatio(float ratio);
    // World-space repositioning/teleporting must go through ActorControlSession::Place
    // (synchronized after the movement controller's thread-data flush boundary).
    void TurnInPlace(Position3 world_direction);
    std::optional<Position3> SampleNavMesh(const WorldFrame& frame, Position3 position,
                                           float max_distance = 3.0f) const;
    ExplorationEntityPose ReadTargetPose(const WorldFrame& frame, GameEntity* target) const;
    ExplorationMovementProfile ReadMovementProfile(const WorldFrame& frame, GameEntity* target = nullptr) const;
    ExplorationNavTelemetry PollTelemetry(const WorldFrame& frame);
    bool Close(const WorldFrame& frame);
    const ExplorationNavStatus& Status() const;

  private:
    struct State;
    State* state_;
};
} // namespace hksr::api
