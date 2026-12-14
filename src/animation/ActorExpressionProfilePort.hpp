#pragma once
#include <hksr/animation/ActorExpressionProfile.hpp>
#include <hksr/managed/References.hpp>

namespace hksr::api::detail {
// Only scopes that created or injected native resources into Art/Graph must
// wait for Unity destruction of that Art/Graph before releasing owned assets.
// Borrowed official NPC/Player Art is pooled by the game (~60s TTL).
constexpr bool ExpressionScopeRequiresNativeDestruction(bool external_graph, bool has_configuration,
                                                        bool has_emotion_setup) noexcept {
    return external_graph || has_configuration || has_emotion_setup;
}
// Internal injectable engine I/O; version/layout knowledge stays in adapters.
struct ExpressionProfilePort {
    std::function<std::vector<std::string>(const ActorExpressionProfileInput &)> prepare;
    std::function<bool(ExpressionProfileBinding)> bind;
    std::function<bool()> ready, current;
    std::function<CallResult(const std::string &, float)> set_pose;
    std::function<CallResult(float)> reset;
    std::function<void(ModelBindingToken)> seal;
    std::function<void()> owner_ended;
    std::function<std::size_t()> observe_retired;
    std::function<bool()> close;
    std::function<void(void *)> prepare_art;
};
std::unique_ptr<ActorExpressionProfile> MakeExpressionProfile(ExpressionProfilePort);
} // namespace hksr::api::detail
