#pragma once
#include <hksr/Export.hpp>
#include <hksr/math/SpatialTypes.hpp>
#include <cstdint>
#include <string>
#include <vector>

namespace hksr::api {
class RuntimeMetadata;

struct Matrix4x4 {
    float m[16]{}; // Unity column-major 4x4 matrix
};
static_assert(sizeof(Matrix4x4) == 64);

struct CameraCapabilities {
    bool has_camera_core = false;      // MainCamera + Transform pose + FOV/Near/Far/Projection + Render
    bool has_camera_manager = false;   // RPG.Client.CameraManager
    bool has_hud_cameras = false;      // UICamera / UI3DCamera + Behaviour.enabled
    bool has_freelook = false;         // CinemachineBrain + active CinemachineFreeLook
    bool has_freelook_xaxis = false;   // CinemachineFreeLook.m_XAxis.Value
    bool has_local_scale = false;      // Transform.localScale
    bool has_renderer_enabled = false; // Renderer.enabled
    bool has_char_model_display = false; // CharacterModelComponent.GetModelGO / IsVisible
    std::vector<std::string> errors;
};

// Reusable semantic Camera, Transform, Cinemachine FreeLook, and Renderer visibility access.
// Independent capabilities degrade separately without disabling core camera access.
// Construct during Prepare(); call operational methods on Unity's main thread.
class HKSR_API CameraAccess {
  public:
    explicit CameraAccess(RuntimeMetadata& metadata);
    ~CameraAccess();
    CameraAccess(const CameraAccess&) = delete;
    CameraAccess& operator=(const CameraAccess&) = delete;

    CameraCapabilities Capabilities() const noexcept;

    bool IsUnityAlive(void* obj) const noexcept;
    bool ReadUnityObjectNameAscii(void* obj, std::string& out_name) const noexcept;

    void* MainCamera() const noexcept;
    void* UiCamera() const noexcept;
    void* Ui3dCamera() const noexcept;

    void* ComponentTransform(void* component) const noexcept;
    bool ReadTransformPosition(void* tr, Position3& out_pos) const noexcept;
    bool WriteTransformPosition(void* tr, const Position3& pos) const noexcept;
    bool ReadTransformRotation(void* tr, Rotation4& out_rot) const noexcept;
    bool WriteTransformRotation(void* tr, const Rotation4& rot) const noexcept;
    bool ReadTransformPose(void* tr, Position3& out_pos, Rotation4& out_rot) const noexcept;
    bool WriteTransformPose(void* tr, const Position3& pos, const Rotation4& rot) const noexcept;
    bool ReadTransformLocalScale(void* tr, Position3& out_scale) const noexcept;
    bool WriteTransformLocalScale(void* tr, const Position3& scale) const noexcept;
    bool ReadCameraPose(void* cam, Position3& out_pos, Rotation4& out_rot, void** out_tr = nullptr) const noexcept;

    bool ReadFov(void* cam, float& out_fov) const noexcept;
    bool WriteFov(void* cam, float fov) const noexcept;
    bool ReadNearClip(void* cam, float& out_near) const noexcept;
    bool WriteNearClip(void* cam, float near_clip) const noexcept;
    bool ReadFarClip(void* cam, float& out_far) const noexcept;

    bool ReadProjection(void* cam, Matrix4x4& out_proj) const noexcept;
    bool WriteProjection(void* cam, const Matrix4x4& proj) const noexcept;
    bool WriteNonJitteredProjection(void* cam, const Matrix4x4& proj) const noexcept;
    bool ResetProjection(void* cam) const noexcept;
    bool ReadUsePhysicalProperties(void* cam, bool& out_physical) const noexcept;
    bool WriteUsePhysicalProperties(void* cam, bool physical) const noexcept;
    bool ReadWorldToCamera(void* cam, Matrix4x4& out_w2c) const noexcept;
    bool ReadPreviousViewProjection(void* cam, Matrix4x4& out_vp) const noexcept;

    bool ReadTargetTexture(void* cam, void*& out_rt) const noexcept;
    bool WriteTargetTexture(void* cam, void* rt) const noexcept;
    bool ReadCullingMask(void* cam, std::int32_t& out_mask) const noexcept;
    bool WriteCullingMask(void* cam, std::int32_t mask) const noexcept;
    bool RenderCamera(void* cam) const noexcept;

    bool ReadBehaviourEnabled(void* behaviour, bool& out_enabled) const noexcept;
    bool WriteBehaviourEnabled(void* behaviour, bool enabled) const noexcept;
    bool ReadRendererEnabled(void* renderer, bool& out_enabled) const noexcept;
    bool WriteRendererEnabled(void* renderer, bool enabled) const noexcept;

    // Cinemachine Overworld FreeLook (independent of core camera readiness)
    void* ActiveFreeLookCamera(void* main_cam) const noexcept;
    bool ReadFreeLookXAxis(void* freelook, float& out_deg) const noexcept;
    bool WriteFreeLookXAxis(void* freelook, float deg) const noexcept;

    // CharacterModelComponent display helpers (exact GetModelGO / IsVisible; independent of ModelAccess::Art)
    bool ReadCharacterModelVisible(void* char_model_comp, bool& out_visible) const noexcept;
    void* GetCharacterModelGameObject(void* char_model_comp) const noexcept;

  private:
    struct State;
    State* state_;
};

} // namespace hksr::api
