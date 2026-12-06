#pragma once
#include <hksr/metadata/MethodResolver.hpp>

namespace hksr::api {
struct GameWorld;
}
namespace hksr::api::detail {
using WorldLateCallback = void (*)(GameWorld*, float delta_time);
bool WorldFrameBridgePending();
bool WorldFrameBridgeReady();
void BindWorldFrameBridge(Method late_update, WorldLateCallback completed);
void RemoveWorldFrameBridgeAtQuiescentPoint();
}
