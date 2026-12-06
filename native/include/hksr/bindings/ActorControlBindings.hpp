#pragma once
#include <hksr/control/ActorControl.hpp>
#include <hksr/unity/OwnedUnityObjects.hpp>
#include <hksr/managed/ManagedArrays.hpp>

namespace hksr::api {
// Explicit low-level composition for adapters and test providers.
// Ordinary clients obtain sessions from PresentationContext::Controls().
struct ActorControlBindings {
    ReferenceMethods references;
    UnityLifetimeMethods lifetime;
    EntityAccessMethods entity;
    ActorControlMethods control;
    WorldPlacementMethods placement;
    ArrayMethods arrays;
};
}
