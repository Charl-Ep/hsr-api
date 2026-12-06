#pragma once
#include <hksr/world/WorldPlacement.hpp>
#include <hksr/entity/EntityLifecycle.hpp>
#include <hksr/managed/ManagedObjects.hpp>
#include <optional>
#include <memory>
#include <string>
#include <cstdint>

namespace hksr::api {
class SceneObjects;
class VisualObjects;
struct ActorControlBindings;
enum class GazeMode { Automatic, Disabled, Entity, Point };
enum class AutoGazeSource : std::int32_t { Trigger = 1, Dialog = 3 };
struct GazeRequest {
    GazeMode mode = GazeMode::Automatic;
    Position3 point;
    float max_distance = 0;
}; // 0: no extra distance limit
enum class PlacementPhase { Idle, Waiting, Applied, Failed };
enum class GazePhase { Automatic, Following, Disabled, TargetUnavailable, Failed, OutOfRange, Restoring };
enum class ControlPhase { Waiting, Running, Returned, Failed, Cancelled, Superseded };
struct ControlResult {
    std::uint64_t id = 0;
    ControlPhase phase = ControlPhase::Waiting;
    std::string detail;
    bool Terminal() const noexcept {
        return phase != ControlPhase::Waiting && phase != ControlPhase::Running;
    }
};
// Live receipt, read only on the official owner thread. Copy the value before
// publishing to other threads. Terminal results never change; retaining a
// receipt does not retain an entity or any engine resource.
using ControlReceipt = std::shared_ptr<const ControlResult>;
struct ActorControlStatus {
    PlacementSnapshot live;
    bool placement_pending = false;
    PlacementPhase placement = PlacementPhase::Idle;
    GazePhase gaze = GazePhase::Automatic;
    std::string placement_error, gaze_error;
};
struct ActorControlServices {
    ManagedObjects& objects;
    const SceneObjects& scene;
    const VisualObjects& visuals;
};
// One entity incarnation. Owns component roots, the private gaze point, original
// automatic-target policy and post-movement placement receipts. No logical
// instance IDs, player selection, UI strings, persistence or entity destruction.
// All methods belong to the official owner thread; Place/Look only queue values.
// Service's target is borrowed for that frame and checked against the owner world.
// Call Suspend before replacing the model, and Close before retiring the entity;
// keep calling Close until point destruction and reference release complete.
class HKSR_API ActorControlSession {
  public:
    ActorControlSession(EntityToken, GameWorld*, const ActorControlBindings&);
    ~ActorControlSession(); // cancels native writes only; never calls the game
    ActorControlSession(const ActorControlSession&) = delete;
    ActorControlSession& operator=(const ActorControlSession&) = delete;
    // Optional ground policy is applied before the combined position setter.
    // False uses official direct navigation motion without terrain correction;
    // animation/navigation deltas still apply. True restores the session's
    // original movement mode and permits grounding, subject to official state
    // eligibility. Omission preserves policy; Close restores all original flags.
    ControlReceipt Place(Position3, Rotation4, bool relative, std::optional<bool> snap_to_ground = {});
    // Facing-only update: never enters placement_pending or triggers
    // post-placement secondary-motion resets.
    void SetFacing(Rotation4 rotation);
    ControlReceipt Look(GazeRequest);
    // Registers or withdraws a single automatic gaze candidate on this actor's own
    // native LookAt selector (never mutates the target entity). Passing nullptr clears
    // the candidate previously offered by this session. Applied on Service() and
    // symmetrically removed on !ready or Close().
    void OfferAutoGaze(GameEntity* target, AutoGazeSource source = AutoGazeSource::Trigger);
    void Service(const WorldFrame&, ActorControlServices, GameEntity* target, bool presentation_ready);
    void Cancel();
    // Waiting means the official fade is still advancing, not a failed call.
    // Keep servicing with presentation_ready=false and poll before replacing
    // the model. Returned permits handoff; Failed/Cancelled do not.
    ControlPhase Suspend();
    bool Close(const WorldFrame&);
    const ActorControlStatus& Status() const;
    PlacementSnapshot PlannedPlacement(PlacementSnapshot fallback = {}) const;

  private:
    struct State;
    State* state_;
};
}
