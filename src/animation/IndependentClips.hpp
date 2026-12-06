#pragma once
#include <hksr/managed/References.hpp>
#include <hksr/animation/ClipPlayback.hpp>
#include <memory>
#include <optional>
#include <string>

namespace hksr::api {
struct ManagedObjects;
struct MethodResolver;
class RuntimeMetadata;
namespace detail {
class IndependentClips {
  public:
    IndependentClips(RuntimeMetadata&, ReferenceMethods);
    IndependentClips(MethodResolver&, ManagedObjects&, ReferenceMethods);
    ~IndependentClips();
    void Play(void* animator, const std::string& start, const std::string& loop, std::optional<bool> apply_root_motion,
              std::optional<bool> loop_override = std::nullopt, float blend_in_seconds = 0.f);
    ClipPlaybackSample Service(void* animator, double rate);
    ClipPlaybackSample Blend(float successor_weight, bool retire_start);
    // Stops active PlayableGraph playback (immediately when fade_out_seconds <= 0,
    // or by fading output weight to 0 over a live native RuntimeAnimatorController
    // before destroying the graph) and restores FootIK / root-motion state.
    bool Stop(float fade_out_seconds = 0.f);
    bool Close();

  private:
    struct State;
    std::unique_ptr<State> state_;
};
} // namespace detail
} // namespace hksr::api
