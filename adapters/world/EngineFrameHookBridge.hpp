#pragma once
#include <hksr/metadata/RuntimeMetadata.hpp>
#include <hksr/world/WorldFrames.hpp>
#include <string>
#include <vector>

namespace hksr::api::detail {
using EngineTickCallback = void (*)(float delta_time);
bool EngineFrameBridgePending();
bool EngineFrameBridgeReady();
void BindEngineFrameBridge(RuntimeMetadata& metadata, EngineTickCallback tick, std::vector<std::string>& errors);
void SetEngineFrameSink(WorldFrameSink sink);
void DeliverEngineFrame(float delta_time);
} // namespace hksr::api::detail
