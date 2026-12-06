#pragma once
#include <hksr/metadata/RuntimeMetadata.hpp>
#include <array>
#include <functional>
#include <unordered_map>

namespace hksr::api::detail {
using SpringRotation = std::array<float, 4>;
using AuthoredSpringPose = std::unordered_map<void*, SpringRotation>;
enum class SpringPoseMode { Coupled, Standalone };

std::function<void()> RegisterSpringAuthoredPose(RuntimeMetadata&, void* manager, AuthoredSpringPose poses,
                                                 SpringPoseMode mode = SpringPoseMode::Coupled);
} // namespace hksr::api::detail
