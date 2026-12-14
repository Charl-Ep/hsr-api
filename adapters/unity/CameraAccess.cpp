#include <hksr/unity/CameraAccess.hpp>
#include <hksr/metadata/RuntimeMetadata.hpp>
#include <hksr/native/Invocation.hpp>
#include <hksr/native/MetadataReader.hpp>

#include <cmath>

namespace hksr::api {
namespace {

Method TryResolve(RuntimeMetadata& md, const char* ns, const char* type, const char* name,
                  const char* ret, std::initializer_list<const char*> params,
                  MethodKind kind, std::vector<std::string>& errors, bool required) noexcept {
    try {
        auto m = md.Resolve(ns, type, name, ret, params, kind);
        if (!m.code && required)
            errors.push_back(std::string("missing code: ") + ns + "." + type + "." + name);
        return m;
    } catch (const std::exception& e) {
        if (required)
            errors.push_back(std::string(ns) + "." + type + "." + name + ": " + e.what());
        return {};
    } catch (...) {
        if (required)
            errors.push_back(std::string(ns) + "." + type + "." + name + ": unknown error");
        return {};
    }
}

RuntimeType TryFindType(RuntimeMetadata& md, const char* ns, const char* name) noexcept {
    try {
        return md.FindType(ns, name);
    } catch (...) {
        return {};
    }
}

std::size_t TryFindFieldOffset(RuntimeMetadata& md, const char* ns, const char* type, const char* field) noexcept {
    try {
        const auto fields = md.ReadFields(ns, type, true);
        for (const auto& f : fields) {
            if (f.name == field && f.offset > 0)
                return f.offset;
        }
    } catch (...) {
    }
    return 0;
}

template <typename T>
bool SafeReadField(const void* obj, std::size_t off, T& out) noexcept {
    if (!obj || off == 0)
        return false;
    return native::CopyMemoryChecked(&out, reinterpret_cast<const unsigned char*>(obj) + off, sizeof(T));
}

template <typename T>
bool SafeWriteField(void* obj, std::size_t off, const T& val) noexcept {
    if (!obj || off == 0)
        return false;
    return native::CopyMemoryChecked(reinterpret_cast<unsigned char*>(obj) + off, &val, sizeof(T));
}

} // namespace

struct CameraAccess::State {
    RuntimeMetadata* metadata = nullptr;
    CameraCapabilities caps{};

    RuntimeType t_cinemachine_brain{};
    RuntimeType t_cinemachine_freelook{};

    Method obj_is_alive{};
    Method obj_get_name{};
    Method comp_get_transform{};
    Method comp_get_component{};
    Method beh_get_enabled{};
    Method beh_set_enabled{};
    Method rend_get_enabled{};
    Method rend_set_enabled{};

    Method tr_get_pos{};
    Method tr_set_pos{};
    Method tr_get_rot{};
    Method tr_set_rot{};
    Method tr_get_local_scale{};
    Method tr_set_local_scale{};

    Method cam_get_main{};
    Method cam_get_fov{};
    Method cam_set_fov{};
    Method cam_get_near{};
    Method cam_set_near{};
    Method cam_get_far{};
    Method cam_get_proj{};
    Method cam_set_proj{};
    Method cam_set_non_jittered_proj{};
    Method cam_reset_proj{};
    Method cam_get_use_physical{};
    Method cam_set_use_physical{};
    Method cam_get_w2c{};
    Method cam_get_prev_vp{};
    Method cam_get_target_texture{};
    Method cam_set_target_texture{};
    Method cam_get_culling_mask{};
    Method cam_set_culling_mask{};
    Method cam_render{};

    Method cm_get_instance{};
    Method cm_get_main_camera{};
    Method cm_get_ui_camera{};
    Method cm_get_ui3d_camera{};

    Method brain_get_active_vcam{};
    std::size_t off_fl_xaxis = 0;
    std::size_t off_axis_value = 0;
    bool has_axis_value = false;

    Method char_model_is_visible{};
    Method char_model_get_model_go{};

    void* GetCameraManagerCamera(const Method& getter) const noexcept {
        if (!caps.has_camera_manager || !getter.code)
            return nullptr;
        void* cm = nullptr;
        if (!native::Call(cm_get_instance, &cm).returned || !cm)
            return nullptr;
        void* cam = nullptr;
        if (!native::Call(getter, &cam, cm).returned || !cam)
            return nullptr;
        return IsAlive(cam) ? cam : nullptr;
    }

    bool IsAlive(void* obj) const noexcept {
        if (!obj || !obj_is_alive.code)
            return false;
        bool alive = false;
        return native::Call(obj_is_alive, &alive, obj).returned && alive;
    }
};

CameraAccess::CameraAccess(RuntimeMetadata& md) : state_(new State) {
    auto& s = *state_;
    s.metadata = &md;
    auto& errs = s.caps.errors;

    s.obj_is_alive = TryResolve(md, "UnityEngine", "Object", "IsNativeObjectAlive", "System.Boolean",
                                {"UnityEngine.Object"}, MethodKind::Static, errs, true);
    s.obj_get_name = TryResolve(md, "UnityEngine", "Object", "get_name", "System.String", {},
                                MethodKind::Instance, errs, false);

    s.comp_get_transform = TryResolve(md, "UnityEngine", "Component", "get_transform", "UnityEngine.Transform", {},
                                      MethodKind::Instance, errs, true);
    // Component.GetComponent(System.Type) is optional (only required for Cinemachine FreeLook detection, never core stereo!)
    s.comp_get_component = TryResolve(md, "UnityEngine", "Component", "GetComponent", "UnityEngine.Component",
                                      {"System.Type"}, MethodKind::Instance, errs, false);
    s.beh_get_enabled = TryResolve(md, "UnityEngine", "Behaviour", "get_enabled", "System.Boolean", {},
                                   MethodKind::Instance, errs, false);
    s.beh_set_enabled = TryResolve(md, "UnityEngine", "Behaviour", "set_enabled", "System.Void", {"System.Boolean"},
                                   MethodKind::Instance, errs, false);
    s.rend_get_enabled = TryResolve(md, "UnityEngine", "Renderer", "get_enabled", "System.Boolean", {},
                                    MethodKind::Instance, errs, false);
    s.rend_set_enabled = TryResolve(md, "UnityEngine", "Renderer", "set_enabled", "System.Void", {"System.Boolean"},
                                    MethodKind::Instance, errs, false);

    s.tr_get_pos = TryResolve(md, "UnityEngine", "Transform", "get_position_Injected", "System.Void",
                              {"UnityEngine.Vector3&"}, MethodKind::Instance, errs, true);
    s.tr_set_pos = TryResolve(md, "UnityEngine", "Transform", "set_position_Injected", "System.Void",
                              {"UnityEngine.Vector3&"}, MethodKind::Instance, errs, true);
    s.tr_get_rot = TryResolve(md, "UnityEngine", "Transform", "get_rotation_Injected", "System.Void",
                              {"UnityEngine.Quaternion&"}, MethodKind::Instance, errs, true);
    s.tr_set_rot = TryResolve(md, "UnityEngine", "Transform", "set_rotation_Injected", "System.Void",
                              {"UnityEngine.Quaternion&"}, MethodKind::Instance, errs, true);
    s.tr_get_local_scale = TryResolve(md, "UnityEngine", "Transform", "get_localScale_Injected", "System.Void",
                                      {"UnityEngine.Vector3&"}, MethodKind::Instance, errs, false);
    s.tr_set_local_scale = TryResolve(md, "UnityEngine", "Transform", "set_localScale_Injected", "System.Void",
                                      {"UnityEngine.Vector3&"}, MethodKind::Instance, errs, false);

    s.cam_get_main = TryResolve(md, "UnityEngine", "Camera", "get_main", "UnityEngine.Camera", {},
                                MethodKind::Static, errs, false);
    s.cam_get_fov = TryResolve(md, "UnityEngine", "Camera", "get_fieldOfView", "System.Single", {},
                               MethodKind::Instance, errs, true);
    s.cam_set_fov = TryResolve(md, "UnityEngine", "Camera", "set_fieldOfView", "System.Void", {"System.Single"},
                               MethodKind::Instance, errs, false);
    s.cam_get_near = TryResolve(md, "UnityEngine", "Camera", "get_nearClipPlane", "System.Single", {},
                                MethodKind::Instance, errs, true);
    s.cam_set_near = TryResolve(md, "UnityEngine", "Camera", "set_nearClipPlane", "System.Void", {"System.Single"},
                                MethodKind::Instance, errs, true);
    s.cam_get_far = TryResolve(md, "UnityEngine", "Camera", "get_farClipPlane", "System.Single", {},
                               MethodKind::Instance, errs, true);
    s.cam_get_proj = TryResolve(md, "UnityEngine", "Camera", "get_projectionMatrix_Injected", "System.Void",
                                {"UnityEngine.Matrix4x4&"}, MethodKind::Instance, errs, true);
    s.cam_set_proj = TryResolve(md, "UnityEngine", "Camera", "set_projectionMatrix_Injected", "System.Void",
                                {"UnityEngine.Matrix4x4&"}, MethodKind::Instance, errs, true);
    s.cam_set_non_jittered_proj =
        TryResolve(md, "UnityEngine", "Camera", "set_nonJitteredProjectionMatrix_Injected", "System.Void",
                   {"UnityEngine.Matrix4x4&"}, MethodKind::Instance, errs, false);
    s.cam_reset_proj = TryResolve(md, "UnityEngine", "Camera", "ResetProjectionMatrix", "System.Void", {},
                                  MethodKind::Instance, errs, true);
    s.cam_get_use_physical = TryResolve(md, "UnityEngine", "Camera", "get_usePhysicalProperties", "System.Boolean", {},
                                        MethodKind::Instance, errs, false);
    s.cam_set_use_physical = TryResolve(md, "UnityEngine", "Camera", "set_usePhysicalProperties", "System.Void",
                                        {"System.Boolean"}, MethodKind::Instance, errs, false);
    s.cam_get_w2c = TryResolve(md, "UnityEngine", "Camera", "get_worldToCameraMatrix_Injected", "System.Void",
                               {"UnityEngine.Matrix4x4&"}, MethodKind::Instance, errs, false);
    s.cam_get_prev_vp = TryResolve(md, "UnityEngine", "Camera", "get_previousViewProjectionMatrix_Injected",
                                   "System.Void", {"UnityEngine.Matrix4x4&"}, MethodKind::Instance, errs, false);
    s.cam_get_target_texture = TryResolve(md, "UnityEngine", "Camera", "get_targetTexture",
                                          "UnityEngine.RenderTexture", {}, MethodKind::Instance, errs, true);
    s.cam_set_target_texture = TryResolve(md, "UnityEngine", "Camera", "set_targetTexture", "System.Void",
                                          {"UnityEngine.RenderTexture"}, MethodKind::Instance, errs, true);
    s.cam_get_culling_mask = TryResolve(md, "UnityEngine", "Camera", "get_cullingMask", "System.Int32", {},
                                        MethodKind::Instance, errs, false);
    s.cam_set_culling_mask = TryResolve(md, "UnityEngine", "Camera", "set_cullingMask", "System.Void",
                                        {"System.Int32"}, MethodKind::Instance, errs, false);
    s.cam_render = TryResolve(md, "UnityEngine", "Camera", "Render", "System.Void", {},
                              MethodKind::Instance, errs, true);

    s.cm_get_instance = TryResolve(md, "RPG.Client", "CameraManager", "get_Instance", "RPG.Client.CameraManager", {},
                                   MethodKind::Static, errs, false);
    s.cm_get_main_camera = TryResolve(md, "RPG.Client", "CameraManager", "get_MainCamera", "UnityEngine.Camera", {},
                                      MethodKind::Instance, errs, false);
    s.cm_get_ui_camera = TryResolve(md, "RPG.Client", "CameraManager", "get_UICamera", "UnityEngine.Camera", {},
                                    MethodKind::Instance, errs, false);
    s.cm_get_ui3d_camera = TryResolve(md, "RPG.Client", "CameraManager", "get_UI3DCamera", "UnityEngine.Camera", {},
                                      MethodKind::Instance, errs, false);

    s.t_cinemachine_brain = TryFindType(md, "Cinemachine", "CinemachineBrain");
    s.t_cinemachine_freelook = TryFindType(md, "Cinemachine", "CinemachineFreeLook");
    s.brain_get_active_vcam = TryResolve(md, "Cinemachine", "CinemachineBrain", "get_ActiveVirtualCamera",
                                         "Cinemachine.ICinemachineCamera", {}, MethodKind::Instance, errs, false);
    s.off_fl_xaxis = TryFindFieldOffset(md, "Cinemachine", "CinemachineFreeLook", "m_XAxis");
    const std::size_t raw_axis_val = TryFindFieldOffset(md, "Cinemachine", "AxisState", "Value");
    if (s.off_fl_xaxis != 0 && raw_axis_val >= 0x10u) {
        s.off_axis_value = raw_axis_val - 0x10u; // Zero is a valid first-field struct offset!
        s.has_axis_value = true;
    }

    s.char_model_is_visible = TryResolve(md, "RPG.GameCore", "CharacterModelComponent", "IsVisible",
                                         "System.Boolean", {}, MethodKind::Instance, errs, false);
    s.char_model_get_model_go = TryResolve(md, "RPG.GameCore", "CharacterModelComponent", "GetModelGO",
                                           "UnityEngine.GameObject", {}, MethodKind::Instance, errs, false);

    s.caps.has_camera_manager = (s.cm_get_instance.code != nullptr && s.cm_get_main_camera.code != nullptr);
    s.caps.has_hud_cameras = s.caps.has_camera_manager && s.beh_get_enabled.code != nullptr &&
                             s.beh_set_enabled.code != nullptr &&
                             (s.cm_get_ui_camera.code != nullptr || s.cm_get_ui3d_camera.code != nullptr);
    s.caps.has_freelook = static_cast<bool>(s.t_cinemachine_brain) && static_cast<bool>(s.t_cinemachine_freelook) &&
                          s.comp_get_component.code != nullptr && s.brain_get_active_vcam.code != nullptr;
    s.caps.has_freelook_xaxis = (s.off_fl_xaxis != 0 && s.has_axis_value);
    s.caps.has_local_scale = (s.tr_get_local_scale.code != nullptr && s.tr_set_local_scale.code != nullptr);
    s.caps.has_renderer_enabled = (s.rend_get_enabled.code != nullptr && s.rend_set_enabled.code != nullptr);
    s.caps.has_char_model_display = (s.char_model_get_model_go.code != nullptr);
    s.caps.has_camera_core = errs.empty() && (s.caps.has_camera_manager || s.cam_get_main.code != nullptr);
}

CameraAccess::~CameraAccess() {
    delete state_;
}

CameraCapabilities CameraAccess::Capabilities() const noexcept {
    return state_->caps;
}

bool CameraAccess::IsUnityAlive(void* obj) const noexcept {
    return state_->IsAlive(obj);
}

bool CameraAccess::ReadUnityObjectNameAscii(void* obj, std::string& out_name) const noexcept {
    out_name.clear();
    if (!obj || !state_->obj_get_name.code)
        return false;
    void* str_obj = nullptr;
    if (!native::Call(state_->obj_get_name, &str_obj, obj).returned || !str_obj)
        return false;
    std::int32_t len = 0;
    if (!SafeReadField(str_obj, 0x10u, len) || len <= 0 || len > 128)
        return false;
    out_name.reserve(static_cast<std::size_t>(len));
    for (std::int32_t i = 0; i < len; ++i) {
        std::uint16_t ch = 0;
        if (!SafeReadField(str_obj, 0x14u + static_cast<std::size_t>(i) * 2u, ch))
            return false;
        out_name.push_back((ch < 128u) ? static_cast<char>(ch) : '?');
    }
    return true;
}

void* CameraAccess::MainCamera() const noexcept {
    if (void* cam = state_->GetCameraManagerCamera(state_->cm_get_main_camera))
        return cam;
    if (!state_->cam_get_main.code)
        return nullptr;
    void* cam = nullptr;
    if (!native::Call(state_->cam_get_main, &cam).returned || !cam)
        return nullptr;
    return state_->IsAlive(cam) ? cam : nullptr;
}

void* CameraAccess::UiCamera() const noexcept {
    return state_->GetCameraManagerCamera(state_->cm_get_ui_camera);
}

void* CameraAccess::Ui3dCamera() const noexcept {
    return state_->GetCameraManagerCamera(state_->cm_get_ui3d_camera);
}

void* CameraAccess::ComponentTransform(void* component) const noexcept {
    if (!component || !state_->comp_get_transform.code)
        return nullptr;
    void* tr = nullptr;
    if (!native::Call(state_->comp_get_transform, &tr, component).returned || !tr)
        return nullptr;
    return state_->IsAlive(tr) ? tr : nullptr;
}

bool CameraAccess::ReadTransformPosition(void* tr, Position3& out_pos) const noexcept {
    if (!tr || !state_->tr_get_pos.code)
        return false;
    return native::CallVoid(state_->tr_get_pos, tr, &out_pos).returned;
}

bool CameraAccess::WriteTransformPosition(void* tr, const Position3& pos) const noexcept {
    if (!tr || !state_->tr_set_pos.code)
        return false;
    Position3 copy = pos;
    return native::CallVoid(state_->tr_set_pos, tr, &copy).returned;
}

bool CameraAccess::ReadTransformRotation(void* tr, Rotation4& out_rot) const noexcept {
    if (!tr || !state_->tr_get_rot.code)
        return false;
    return native::CallVoid(state_->tr_get_rot, tr, &out_rot).returned;
}

bool CameraAccess::WriteTransformRotation(void* tr, const Rotation4& rot) const noexcept {
    if (!tr || !state_->tr_set_rot.code)
        return false;
    Rotation4 copy = rot;
    return native::CallVoid(state_->tr_set_rot, tr, &copy).returned;
}

bool CameraAccess::ReadTransformPose(void* tr, Position3& out_pos, Rotation4& out_rot) const noexcept {
    return ReadTransformPosition(tr, out_pos) && ReadTransformRotation(tr, out_rot);
}

bool CameraAccess::WriteTransformPose(void* tr, const Position3& pos, const Rotation4& rot) const noexcept {
    return WriteTransformPosition(tr, pos) && WriteTransformRotation(tr, rot);
}

bool CameraAccess::ReadTransformLocalScale(void* tr, Position3& out_scale) const noexcept {
    if (!tr || !state_->tr_get_local_scale.code)
        return false;
    return native::CallVoid(state_->tr_get_local_scale, tr, &out_scale).returned;
}

bool CameraAccess::WriteTransformLocalScale(void* tr, const Position3& scale) const noexcept {
    if (!tr || !state_->tr_set_local_scale.code)
        return false;
    Position3 copy = scale;
    return native::CallVoid(state_->tr_set_local_scale, tr, &copy).returned;
}

bool CameraAccess::ReadCameraPose(void* cam, Position3& out_pos, Rotation4& out_rot, void** out_tr) const noexcept {
    void* tr = ComponentTransform(cam);
    if (!tr || !ReadTransformPose(tr, out_pos, out_rot))
        return false;
    if (out_tr)
        *out_tr = tr;
    return true;
}

bool CameraAccess::ReadFov(void* cam, float& out_fov) const noexcept {
    if (!cam || !state_->cam_get_fov.code)
        return false;
    return native::Call(state_->cam_get_fov, &out_fov, cam).returned;
}

bool CameraAccess::WriteFov(void* cam, float fov) const noexcept {
    if (!cam || !state_->cam_set_fov.code)
        return false;
    return native::CallVoid(state_->cam_set_fov, cam, fov).returned;
}

bool CameraAccess::ReadNearClip(void* cam, float& out_near) const noexcept {
    if (!cam || !state_->cam_get_near.code)
        return false;
    return native::Call(state_->cam_get_near, &out_near, cam).returned;
}

bool CameraAccess::WriteNearClip(void* cam, float near_clip) const noexcept {
    if (!cam || !state_->cam_set_near.code)
        return false;
    return native::CallVoid(state_->cam_set_near, cam, near_clip).returned;
}

bool CameraAccess::ReadFarClip(void* cam, float& out_far) const noexcept {
    if (!cam || !state_->cam_get_far.code)
        return false;
    return native::Call(state_->cam_get_far, &out_far, cam).returned;
}

bool CameraAccess::ReadProjection(void* cam, Matrix4x4& out_proj) const noexcept {
    if (!cam || !state_->cam_get_proj.code)
        return false;
    return native::CallVoid(state_->cam_get_proj, cam, &out_proj).returned;
}

bool CameraAccess::WriteProjection(void* cam, const Matrix4x4& proj) const noexcept {
    if (!cam || !state_->cam_set_proj.code)
        return false;
    Matrix4x4 copy = proj;
    return native::CallVoid(state_->cam_set_proj, cam, &copy).returned;
}

bool CameraAccess::WriteNonJitteredProjection(void* cam, const Matrix4x4& proj) const noexcept {
    if (!cam || !state_->cam_set_non_jittered_proj.code)
        return false;
    Matrix4x4 copy = proj;
    return native::CallVoid(state_->cam_set_non_jittered_proj, cam, &copy).returned;
}

bool CameraAccess::ResetProjection(void* cam) const noexcept {
    if (!cam || !state_->cam_reset_proj.code)
        return false;
    return native::CallVoid(state_->cam_reset_proj, cam).returned;
}

bool CameraAccess::ReadUsePhysicalProperties(void* cam, bool& out_physical) const noexcept {
    if (!cam || !state_->cam_get_use_physical.code)
        return false;
    return native::Call(state_->cam_get_use_physical, &out_physical, cam).returned;
}

bool CameraAccess::WriteUsePhysicalProperties(void* cam, bool physical) const noexcept {
    if (!cam || !state_->cam_set_use_physical.code)
        return false;
    return native::CallVoid(state_->cam_set_use_physical, cam, physical).returned;
}

bool CameraAccess::ReadWorldToCamera(void* cam, Matrix4x4& out_w2c) const noexcept {
    if (!cam || !state_->cam_get_w2c.code)
        return false;
    return native::CallVoid(state_->cam_get_w2c, cam, &out_w2c).returned;
}

bool CameraAccess::ReadPreviousViewProjection(void* cam, Matrix4x4& out_vp) const noexcept {
    if (!cam || !state_->cam_get_prev_vp.code)
        return false;
    return native::CallVoid(state_->cam_get_prev_vp, cam, &out_vp).returned;
}

bool CameraAccess::ReadTargetTexture(void* cam, void*& out_rt) const noexcept {
    out_rt = nullptr;
    if (!cam || !state_->cam_get_target_texture.code)
        return false;
    return native::Call(state_->cam_get_target_texture, &out_rt, cam).returned;
}

bool CameraAccess::WriteTargetTexture(void* cam, void* rt) const noexcept {
    if (!cam || !state_->cam_set_target_texture.code)
        return false;
    return native::CallVoid(state_->cam_set_target_texture, cam, rt).returned;
}

bool CameraAccess::ReadCullingMask(void* cam, std::int32_t& out_mask) const noexcept {
    if (!cam || !state_->cam_get_culling_mask.code)
        return false;
    return native::Call(state_->cam_get_culling_mask, &out_mask, cam).returned;
}

bool CameraAccess::WriteCullingMask(void* cam, std::int32_t mask) const noexcept {
    if (!cam || !state_->cam_set_culling_mask.code)
        return false;
    return native::CallVoid(state_->cam_set_culling_mask, cam, mask).returned;
}

bool CameraAccess::RenderCamera(void* cam) const noexcept {
    if (!cam || !state_->cam_render.code)
        return false;
    return native::CallVoid(state_->cam_render, cam).returned;
}

bool CameraAccess::ReadBehaviourEnabled(void* behaviour, bool& out_enabled) const noexcept {
    if (!behaviour || !state_->beh_get_enabled.code)
        return false;
    return native::Call(state_->beh_get_enabled, &out_enabled, behaviour).returned;
}

bool CameraAccess::WriteBehaviourEnabled(void* behaviour, bool enabled) const noexcept {
    if (!behaviour || !state_->beh_set_enabled.code)
        return false;
    return native::CallVoid(state_->beh_set_enabled, behaviour, enabled).returned;
}

bool CameraAccess::ReadRendererEnabled(void* renderer, bool& out_enabled) const noexcept {
    if (!renderer || !state_->rend_get_enabled.code)
        return false;
    return native::Call(state_->rend_get_enabled, &out_enabled, renderer).returned;
}

bool CameraAccess::WriteRendererEnabled(void* renderer, bool enabled) const noexcept {
    if (!renderer || !state_->rend_set_enabled.code)
        return false;
    return native::CallVoid(state_->rend_set_enabled, renderer, enabled).returned;
}

void* CameraAccess::ActiveFreeLookCamera(void* main_cam) const noexcept {
    const auto& s = *state_;
    if (!s.caps.has_freelook || !main_cam || !s.metadata)
        return nullptr;
    try {
        const auto brain_t = s.metadata->ManagedType(s.t_cinemachine_brain);
        if (!brain_t.call.returned || !brain_t.object)
            return nullptr;
        void* brain = nullptr;
        if (!native::Call(s.comp_get_component, &brain, main_cam, brain_t.object).returned || !brain)
            return nullptr;
        void* vcam = nullptr;
        if (!native::Call(s.brain_get_active_vcam, &vcam, brain).returned || !vcam || !s.IsAlive(vcam))
            return nullptr;
        const auto actual = s.metadata->ReadObjectType(vcam);
        if (actual.name_space == "Cinemachine" && actual.name == "CinemachineFreeLook")
            return vcam;
    } catch (...) {
    }
    return nullptr;
}

bool CameraAccess::ReadFreeLookXAxis(void* freelook, float& out_deg) const noexcept {
    const auto& s = *state_;
    if (!s.caps.has_freelook_xaxis || !freelook)
        return false;
    float v = 0.0f;
    if (!SafeReadField(freelook, s.off_fl_xaxis + s.off_axis_value, v) || !std::isfinite(v))
        return false;
    out_deg = v;
    return true;
}

bool CameraAccess::WriteFreeLookXAxis(void* freelook, float deg) const noexcept {
    const auto& s = *state_;
    if (!s.caps.has_freelook_xaxis || !freelook || !std::isfinite(deg))
        return false;
    return SafeWriteField(freelook, s.off_fl_xaxis + s.off_axis_value, deg);
}

bool CameraAccess::ReadCharacterModelVisible(void* char_model_comp, bool& out_visible) const noexcept {
    if (!char_model_comp || !state_->char_model_is_visible.code)
        return false;
    return native::Call(state_->char_model_is_visible, &out_visible, char_model_comp).returned;
}

void* CameraAccess::GetCharacterModelGameObject(void* char_model_comp) const noexcept {
    if (!char_model_comp || !state_->char_model_get_model_go.code)
        return nullptr;
    void* go = nullptr;
    if (!native::Call(state_->char_model_get_model_go, &go, char_model_comp).returned || !go)
        return nullptr;
    return state_->IsAlive(go) ? go : nullptr;
}

} // namespace hksr::api
