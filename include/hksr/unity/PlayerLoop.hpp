#pragma once
#include <hksr/Export.hpp>
#include <cstddef>

namespace hksr::api {
class RuntimeMetadata;

struct PlayerLoopCapabilities {
    bool ready = false;        // Before/After FinishFrameRendering callbacks available
    bool pre_skinning = false; // BeforeUpdateAllSkinnedMeshes strictly precedes FinishFrameRendering
    std::size_t skin_index = 0;
    std::size_t finish_index = 0;
};

// Semantic Unity PlayerLoop callback registration (owns UnityPlayer/IL2CPP PlayerLoopSystemInternal layout).
// Construct during Prepare() on the metadata worker; call Install()/Uninstall() on Unity's main thread.
// Destructor performs no game calls.
class HKSR_API PlayerLoopCallbacks {
  public:
    explicit PlayerLoopCallbacks(RuntimeMetadata& metadata);
    ~PlayerLoopCallbacks();
    PlayerLoopCallbacks(const PlayerLoopCallbacks&) = delete;
    PlayerLoopCallbacks& operator=(const PlayerLoopCallbacks&) = delete;

    // Inserts callbacks around PostLateUpdate.UpdateAllSkinnedMeshes (optional) and
    // PostLateUpdate.FinishFrameRendering (required for ready=true).
    PlayerLoopCapabilities Install(void (*before_skinning)() noexcept,
                                   void (*before_finish_frame)() noexcept,
                                   void (*after_finish_frame)() noexcept) noexcept;

    // Immediately nulls active callbacks and removes inserted slots from Unity's PlayerLoop.
    bool Uninstall() noexcept;

    PlayerLoopCapabilities Capabilities() const noexcept;
    bool IsAvailable() const noexcept;
    bool IsInstalled() const noexcept;

  private:
    struct State;
    State* state_;
};

} // namespace hksr::api
