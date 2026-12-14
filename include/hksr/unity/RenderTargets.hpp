#pragma once
#include <hksr/Export.hpp>
#include <hksr/unity/CameraAccess.hpp>
#include <cstdint>

namespace hksr::api {
class RuntimeMetadata;

// Reusable Unity RenderTexture temporary pool, GL render-event/projection, Shader global, and Time.frameCount primitives.
// Construct during Prepare(); call operational methods on Unity's main thread.
class HKSR_API RenderTargets {
  public:
    explicit RenderTargets(RuntimeMetadata& metadata);
    ~RenderTargets();
    RenderTargets(const RenderTargets&) = delete;
    RenderTargets& operator=(const RenderTargets&) = delete;

    bool HasOffscreenRt() const noexcept;
    bool HasPluginEvent() const noexcept;
    bool HasGpuProjection() const noexcept;
    bool HasShaderGlobals() const noexcept;
    bool HasFrameCount() const noexcept;

    // Allocates an ARGB32 Linear temporary RenderTexture (depth=0). If force_create=true and Create() fails,
    // releases the temporary RT immediately and returns nullptr.
    void* GetTemporaryArgb32Linear(std::int32_t width, std::int32_t height, bool force_create = true) const noexcept;
    bool ReleaseTemporary(void* rt) const noexcept;
    void* GetNativeTexturePtr(void* tex) const noexcept;

    bool IssuePluginEvent(void* callback, std::int32_t event_id) const noexcept;
    bool GetGpuProjectionMatrix(const Matrix4x4& proj, bool render_into_texture, Matrix4x4& out_gpu_proj) const noexcept;

    std::int32_t PropertyToId(const char* name) const noexcept;
    bool SetGlobalInt(std::int32_t prop_id, std::int32_t value) const noexcept;
    bool GetGlobalInt(std::int32_t prop_id, std::int32_t& out_value) const noexcept;

    bool FrameCount(std::int32_t& out_frame) const noexcept;

  private:
    struct State;
    State* state_;
};

} // namespace hksr::api
