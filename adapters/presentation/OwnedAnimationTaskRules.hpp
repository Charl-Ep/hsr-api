#pragma once
#include <hksr/presentation/PresentationPolicy.hpp>
#include <string>
#include <vector>

namespace hksr::api::detail {
// Shared-service task identities used by the owned-actor policy.
// The construction policy applies these only after confirming entity ownership.
inline std::vector<std::string> DisabledOwnedAnimationTasks(AnimationTaskPolicy animation,
                                                            PresentationIsolationPolicy isolation) {
    std::vector<std::string> result;
    if (!animation.allow_input_lock)
        result.emplace_back("RPG.Client.AdventureGameplayLockWithDelay");
    if (!animation.allow_world_time) {
        result.emplace_back("RPG.GameCore.GlobalTimeSlow");
        result.emplace_back("RPG.GameCore.RemoveGlobalTimeSlow");
    }
    if (!animation.allow_camera_noise)
        result.emplace_back("RPG.GameCore.VCameraNoiseChange");
    if (!isolation.allow_timeline_environment)
        result.emplace_back("RPG.GameCore.GlobalMainIntensityEffect");
    return result;
}
}
