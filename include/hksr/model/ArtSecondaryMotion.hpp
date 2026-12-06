#pragma once
#include <hksr/Export.hpp>
#include <array>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace hksr::api {
struct SecondaryMotionNode {
    std::string id, path, parent;
    std::array<float, 3> position{}, scale{1, 1, 1};
    std::array<float, 4> rotation{0, 0, 0, 1};
};
enum class SecondaryMotionTag { Cloth, Hair };
struct SecondaryMotionBone {
    std::string node, child, chain;
    SecondaryMotionTag tag = SecondaryMotionTag::Hair;
    std::array<float, 3> axis{-1, 0, 0}, force{};
    float radius = 0, root_offset_blend = 1, stiffness = 0, drag = 0;
    float dynamic_ratio = 1, threshold = .01f;
    bool each_bone_force = true;
    std::vector<std::string> colliders;
};
struct SecondaryMotionChain {
    std::string id, root, reference_root;
    float root_offset_blend = 1, dynamic_ratio = 1, stiffness = 0, drag = 0;
};
struct SecondaryMotionCollider {
    std::string id, existing_anchor, node;
    // New colliders currently use the official capsule configuration.
    std::array<float, 3> offset{}, rotation_degrees{};
    float radius = 0, height = 0;
};
struct ArtSecondaryMotionInput {
    std::vector<SecondaryMotionNode> nodes;
    std::vector<SecondaryMotionBone> bones;
    std::vector<SecondaryMotionChain> chains;
    std::vector<SecondaryMotionCollider> colliders;
};
HKSR_API void ValidateSecondaryMotionInput(const ArtSecondaryMotionInput &);
struct ArtSecondaryMotionResult {
    bool started = false, prepared = false, closing = false, closed = false;
    std::size_t nodes = 0, bones = 0, colliders = 0;
    std::vector<std::string> errors;
};
enum class SecondaryMotionMode { Coupled, Standalone };
struct SecondaryMotionSimulation {
    SecondaryMotionMode mode = SecondaryMotionMode::Coupled;
    bool always_enabled = false;
    bool detach_look_at_hair = false;
    bool use_authored_pose = false;
};

struct SpringPoseTarget {
    std::string path; // Art-relative Transform, retained for this binding
    bool matrix = false; // read a column-major Unity matrix and world rotation
};
struct SpringPose {
    std::array<float, 3> position{};
    std::array<float, 4> rotation{};
    std::array<float, 16> matrix{};
};
struct SpringRotationWrite {
    std::size_t target;
    std::array<float, 4> local_rotation;
};
using SpringPostUpdate = std::function<void(const std::vector<SpringPose>&, std::vector<SpringRotationWrite>&)>;

// One pre-Supply private Art. Does not activate, initialize, register jobs or
// own the Art. Attached nodes retire with Art; Close only drains construction
// scratch and a possible unparented GameObject. No engine calls in destructor.
class ArtSecondaryMotion {
  public:
    virtual ~ArtSecondaryMotion() = default;
    virtual ArtSecondaryMotionResult Prepare(void *retained_private_art, const ArtSecondaryMotionInput &) = 0;
    virtual ArtSecondaryMotionResult Close() = 0;
    // Configure simulation mode and authored-pose hooks after the private Art is active.
    virtual void ConfigureSimulation(SecondaryMotionSimulation) = 0;
    // Rebuild the current private rig from its authored rotation after a
    // discontinuous placement, before the next official simulation tick.
    virtual void ResetAfterPlacement() {}
    // Bind on the model thread after adoption. One callback per private Art.
    // The output applies only during this delivery. The owner must detach
    // before releasing native Art; Close also detaches.
    virtual void BindPostUpdate(const std::vector<SpringPoseTarget>&, SpringPostUpdate,
                                std::function<void(const char*)>) {
        throw std::logic_error("private Spring post-update is unavailable");
    }
    virtual void ClearPostUpdate() noexcept {}
};
using ArtSecondaryMotionFactory = std::function<std::unique_ptr<ArtSecondaryMotion>()>;
} // namespace hksr::api
