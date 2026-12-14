#include <hksr/unity/RenderTargets.hpp>
#include <hksr/metadata/RuntimeMetadata.hpp>
#include <hksr/native/Invocation.hpp>

namespace hksr::api {
namespace {

Method TryResolve(RuntimeMetadata& md, const char* ns, const char* type, const char* name,
                  const char* ret, std::initializer_list<const char*> params, MethodKind kind) noexcept {
    try {
        return md.Resolve(ns, type, name, ret, params, kind);
    } catch (...) {
        return {};
    }
}

} // namespace

struct RenderTargets::State {
    RuntimeMetadata* metadata = nullptr;
    Method rt_get_temporary_5{};
    Method rt_create{};
    Method rt_release_temporary{};
    Method tex_get_native_ptr{};
    Method gl_issue_plugin_event{};
    Method gl_get_gpu_proj{};
    Method shader_prop_to_id{};
    Method shader_set_global_int{};
    Method shader_get_global_int{};
    Method time_get_frame_count{};
};

RenderTargets::RenderTargets(RuntimeMetadata& md) : state_(new State) {
    auto& s = *state_;
    s.metadata = &md;

    s.rt_get_temporary_5 = TryResolve(
        md, "UnityEngine", "RenderTexture", "GetTemporary", "UnityEngine.RenderTexture",
        {"System.Int32", "System.Int32", "System.Int32", "UnityEngine.RenderTextureFormat",
         "UnityEngine.RenderTextureReadWrite"},
        MethodKind::Static);
    s.rt_create = TryResolve(md, "UnityEngine", "RenderTexture", "Create", "System.Boolean", {}, MethodKind::Instance);
    s.rt_release_temporary = TryResolve(md, "UnityEngine", "RenderTexture", "ReleaseTemporary", "System.Void",
                                        {"UnityEngine.RenderTexture"}, MethodKind::Static);
    s.tex_get_native_ptr = TryResolve(md, "UnityEngine", "Texture", "GetNativeTexturePtr", "System.IntPtr", {},
                                      MethodKind::Instance);

    s.gl_issue_plugin_event = TryResolve(md, "UnityEngine", "GL", "IssuePluginEvent", "System.Void",
                                         {"System.IntPtr", "System.Int32"}, MethodKind::Static);
    s.gl_get_gpu_proj = TryResolve(md, "UnityEngine", "GL", "GetGPUProjectionMatrix_Injected", "System.Void",
                                   {"UnityEngine.Matrix4x4&", "System.Boolean", "UnityEngine.Matrix4x4&"},
                                   MethodKind::Static);

    s.shader_prop_to_id = TryResolve(md, "UnityEngine", "Shader", "PropertyToID", "System.Int32",
                                     {"System.String"}, MethodKind::Static);
    s.shader_set_global_int = TryResolve(md, "UnityEngine", "Shader", "SetGlobalInt", "System.Void",
                                         {"System.Int32", "System.Int32"}, MethodKind::Static);
    s.shader_get_global_int = TryResolve(md, "UnityEngine", "Shader", "GetGlobalInt", "System.Int32",
                                         {"System.Int32"}, MethodKind::Static);

    s.time_get_frame_count = TryResolve(md, "UnityEngine", "Time", "get_frameCount", "System.Int32", {},
                                        MethodKind::Static);
}

RenderTargets::~RenderTargets() {
    delete state_;
}

bool RenderTargets::HasOffscreenRt() const noexcept {
    const auto& s = *state_;
    return s.rt_get_temporary_5.code != nullptr && s.rt_release_temporary.code != nullptr &&
           s.tex_get_native_ptr.code != nullptr;
}

bool RenderTargets::HasPluginEvent() const noexcept {
    return state_->gl_issue_plugin_event.code != nullptr;
}

bool RenderTargets::HasGpuProjection() const noexcept {
    return state_->gl_get_gpu_proj.code != nullptr;
}

bool RenderTargets::HasShaderGlobals() const noexcept {
    return state_->shader_prop_to_id.code != nullptr && state_->shader_set_global_int.code != nullptr;
}

bool RenderTargets::HasFrameCount() const noexcept {
    return state_->time_get_frame_count.code != nullptr;
}

void* RenderTargets::GetTemporaryArgb32Linear(std::int32_t width, std::int32_t height, bool force_create) const noexcept {
    const auto& s = *state_;
    if (!s.rt_get_temporary_5.code || width < 1 || height < 1)
        return nullptr;
    void* rt = nullptr;
    // RenderTextureFormat.ARGB32 = 0, RenderTextureReadWrite.Linear = 1
    if (!native::Call(s.rt_get_temporary_5, &rt, width, height, static_cast<std::int32_t>(0),
                      static_cast<std::int32_t>(0), static_cast<std::int32_t>(1))
             .returned ||
        !rt) {
        return nullptr;
    }
    if (force_create && s.rt_create.code) {
        bool created = false;
        if (!native::Call(s.rt_create, &created, rt).returned || !created) {
            (void)ReleaseTemporary(rt);
            return nullptr;
        }
    }
    return rt;
}

bool RenderTargets::ReleaseTemporary(void* rt) const noexcept {
    if (!rt || !state_->rt_release_temporary.code)
        return false;
    return native::CallVoid(state_->rt_release_temporary, rt).returned;
}

void* RenderTargets::GetNativeTexturePtr(void* tex) const noexcept {
    if (!tex || !state_->tex_get_native_ptr.code)
        return nullptr;
    void* native_ptr = nullptr;
    if (!native::Call(state_->tex_get_native_ptr, &native_ptr, tex).returned)
        return nullptr;
    return native_ptr;
}

bool RenderTargets::IssuePluginEvent(void* callback, std::int32_t event_id) const noexcept {
    if (!callback || !state_->gl_issue_plugin_event.code)
        return false;
    return native::CallVoid(state_->gl_issue_plugin_event, callback, event_id).returned;
}

bool RenderTargets::GetGpuProjectionMatrix(const Matrix4x4& proj, bool render_into_texture,
                                           Matrix4x4& out_gpu_proj) const noexcept {
    if (!state_->gl_get_gpu_proj.code)
        return false;
    Matrix4x4 copy = proj;
    return native::CallVoid(state_->gl_get_gpu_proj, &copy, render_into_texture, &out_gpu_proj).returned;
}

std::int32_t RenderTargets::PropertyToId(const char* name) const noexcept {
    if (!name || !*name || !state_->metadata || !state_->shader_prop_to_id.code)
        return 0;
    try {
        const auto s = state_->metadata->NewStringUtf8(name);
        if (!s.call.returned || !s.object)
            return 0;
        std::int32_t id = 0;
        if (!native::Call(state_->shader_prop_to_id, &id, s.object).returned)
            return 0;
        return id;
    } catch (...) {
        return 0;
    }
}

bool RenderTargets::SetGlobalInt(std::int32_t prop_id, std::int32_t value) const noexcept {
    if (prop_id == 0 || !state_->shader_set_global_int.code)
        return false;
    return native::CallVoid(state_->shader_set_global_int, prop_id, value).returned;
}

bool RenderTargets::GetGlobalInt(std::int32_t prop_id, std::int32_t& out_value) const noexcept {
    if (prop_id == 0 || !state_->shader_get_global_int.code)
        return false;
    return native::Call(state_->shader_get_global_int, &out_value, prop_id).returned;
}

bool RenderTargets::FrameCount(std::int32_t& out_frame) const noexcept {
    if (!state_->time_get_frame_count.code)
        return false;
    return native::Call(state_->time_get_frame_count, &out_frame).returned;
}

} // namespace hksr::api
