#pragma once
#include <hksr/Export.hpp>
#include <functional>
#include <string>

namespace hksr::api {
class ManagedRoots;
class RuntimeMetadata;

enum class AntiAliasingMode : unsigned int {
    Native = 0,      // Restore game's native EnableTAA / EnableFXAA
    SpatialFxaa = 1, // EnableTAA = 0, EnableFXAA = 1
    DisableAll = 2,  // EnableTAA = 0, EnableFXAA = 0
};

// Reversible, GC-rooted official HSR graphics overrides:
// - CRPGraphicsSettingsData: RenderScale, DLSS Quality, TAA/FXAA, CapsuleAO (owner-tracked across pipeline swaps)
// - Shader stereo Hi-Z globals (_CloseHizTest / _CloseHizCull, baseline-captured)
// - DitherModuleConfig close-camera character dither suppression (GC-rooted per asset)
// - UnityEngine.UI RuntimeAtlas dynamic UI sprite atlas suppression (process-wide ref-counted hook;
//   preserves font and compile-time packed atlases; may be called from Prepare() or Unity's main thread
//   without BindRoots())
// Construct during Prepare(); call BindRoots() and override/restore methods on Unity's main thread.
// Destructor performs no game calls.
class HKSR_API GraphicsOverrides {
  public:
    explicit GraphicsOverrides(RuntimeMetadata& metadata, std::function<void(const std::string&)> log = {});
    ~GraphicsOverrides();
    GraphicsOverrides(const GraphicsOverrides&) = delete;
    GraphicsOverrides& operator=(const GraphicsOverrides&) = delete;

    // Must be called on Unity's main thread before applying dither or owner-tracked settings overrides.
    void BindRoots(ManagedRoots* roots) noexcept;

    bool HasRenderScale() const noexcept;
    bool HasDlss() const noexcept;
    bool HasAntiAliasing() const noexcept;
    bool HasCapsuleAo() const noexcept;
    bool HasStereoHiz() const noexcept;
    bool HasDither() const noexcept;
    bool HasRuntimeUiAtlas() const noexcept;

    bool IsRenderScaleOverridden() const noexcept;
    bool IsDitherSuppressed() const noexcept;
    bool IsStereoHizDisabled() const noexcept;
    bool IsRuntimeUiAtlasDisabled() const noexcept;
    AntiAliasingMode ActiveAntiAliasing() const noexcept;

    bool SetRenderScale(bool enable, float scale = 1.0f) noexcept;
    bool SetDlssSuppressed(bool suppress) noexcept;
    bool SetAntiAliasing(AntiAliasingMode mode) noexcept;
    bool SetCapsuleAoDisabled(bool disable) noexcept;
    bool SetStereoHizDisabled(bool disable) noexcept;
    bool SetCloseCameraDitherSuppressed(bool suppress) noexcept;
    bool SetRuntimeUiAtlasDisabled(bool disable) noexcept;

    void RestoreAll() noexcept;

  private:
    struct State;
    State* state_;
};

} // namespace hksr::api
