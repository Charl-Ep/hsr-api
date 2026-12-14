#pragma once
#include <hksr/Export.hpp>
#include <hksr/math/SpatialTypes.hpp>
#include <hksr/unity/LocalAssetBundle.hpp>
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace hksr::api {
class RuntimeMetadata;

struct ArtSkeletonNode {
    std::string path;
    Position3 local_position{0.f, 0.f, 0.f};
    Rotation4 local_rotation{0.f, 0.f, 0.f, 1.f};
    Position3 local_scale{1.f, 1.f, 1.f};
};

struct ArtRendererSpec {
    std::string name;
    std::string parent_path;
    std::string root_bone_path;
    std::int32_t layer = 0;
    std::int32_t shadow_casting_mode = 1;
    bool receive_shadows = true;
    std::int32_t light_probe_usage = 1;
    bool update_when_offscreen = false;
    std::int32_t quality = 0;
    bool has_local_bounds = false;
    Position3 bounds_center{0.f, 0.f, 0.f};
    Position3 bounds_extents{0.5f, 0.5f, 0.5f};
};

struct ArtCurveKey {
    float time = 0.f;
    float value = 0.f;
    float in_tangent = 0.f;
    float out_tangent = 0.f;
};

struct ArtLookAtSpec {
    float fade_in = 0.5f;
    float fade_out = 0.5f;
    float speed = 3.0f;
    float stop_speed = -1.0f;
    float up_down_filter = 0.5f;
    float left_right_filter = 0.06f;

    std::string head_path;
    std::string left_shoulder_path;
    std::string right_shoulder_path;
    std::int32_t spine_num = 4;
    float body_weight = 0.3f;
    float head_weight = 1.0f;
    float body_rot_max = 180.0f;
    float head_rot_max = 180.0f;
    float body_pitch_up = 0.25f;
    float body_pitch_down = 1.0f;
    float head_pitch = 1.0f;
    float body_default_fwd = 0.5f;
    float head_default_fwd = 1.0f;
    bool use_new_rot = false;
    bool normalize_target = false;
    std::vector<ArtCurveKey> upright_curve;
    std::vector<ArtCurveKey> spine_curve;

    float pitch_up = 30.0f;
    float pitch_down = 30.0f;
    float yaw_left = 60.0f;
    float yaw_right = 60.0f;
};

struct ArtCapsuleEntry {
    std::string bone_path;
    Position3 center{0.f, 0.f, 0.f};
    Position3 direction{0.f, 0.f, 0.f};
    float length = 0.5f;
    float radius = 0.1f;
    float radius_z = 0.1f;
};

struct ArtCapsuleOcclusionSpec {
    float scale = 1.0f;
    std::vector<ArtCapsuleEntry> capsules;
};

struct ArtEmoEyeSpec {
    std::string origin_path;
    std::string left_eye_path;
    std::string right_eye_path;
    std::string left_eye_end_path;
    std::string right_eye_end_path;
    std::string left_eye_end01_path;
    std::string right_eye_end01_path;
    float stop_time = 0.25f;
    float blink_eye_x_rot = 6.0f;
    bool use_rot_z = false;
    std::array<float, 2> axis_x_range{-2.0f, 2.0f};
    std::array<float, 2> axis_y_range{-5.0f, 5.0f};
    std::array<float, 2> speed{10000.0f, 10000.0f};
    std::array<float, 2> forward_range{3.0f, 3.0f};
};

struct ArtAssemblyInput {
    std::string art_name;
    void* parent_transform = nullptr;
    // Optional pure-engine Unity Generic Avatar bundle (e.g. Assets/archetypes/<family>-avatar.bundle).
    std::string avatar_bundle_file;
    std::string avatar_asset_address;
    std::uint64_t avatar_bundle_offset = 0;
    // Optional relative path under Art for the dedicated facial Animator (e.g. .../joint_skin_GRP).
    std::string face_animator_path;
    std::vector<ArtSkeletonNode> skeleton;
    std::vector<ArtRendererSpec> renderers;
    bool enable_root_motion_handler = true;
    std::optional<ArtLookAtSpec> look_at;
    std::optional<ArtCapsuleOcclusionSpec> capsule_occlusion;
    std::optional<ArtEmoEyeSpec> emo_eye;
};

struct ArtAssemblyResult {
    void* art = nullptr;
    std::map<std::string, void*> renderers;
    std::vector<std::string> warnings;
    std::string error;
    bool complete = false;
};

// Pure-code Art GameObject assembler. Owns the optional Avatar bundle lease and
// roots the assembled Art until Close() is called after entity/model retirement.
class HKSR_API ArtAssemblySession {
  public:
    using Factory = std::function<std::unique_ptr<ArtAssemblySession>()>;
    static Factory Bind(RuntimeMetadata& metadata);
    ~ArtAssemblySession();
    ArtAssemblySession(const ArtAssemblySession&) = delete;
    ArtAssemblySession& operator=(const ArtAssemblySession&) = delete;

    // Builds an inactive private Art hierarchy under input.parent_transform.
    // Call on the engine thread. Single-use per session.
    ArtAssemblyResult Build(const ArtAssemblyInput& input);
    void* Art() const noexcept;
    // Destroys the assembled Art if still alive and releases the Avatar bundle lease.
    bool Close();

  private:
    struct State;
    explicit ArtAssemblySession(std::unique_ptr<State> state);
    State* state_;
};
} // namespace hksr::api
