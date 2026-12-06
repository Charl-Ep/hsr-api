#pragma once
#include <hksr/presentation/events/EventRegistrationLease.hpp>
#include <hksr/animation/AdventureConfig.hpp>
#include <hksr/entity/EntityAccess.hpp>

namespace hksr::api {
// Explicit low-level composition for synthetic or custom providers.
struct NpcEventBindings {
    EntityAccess entities;
    AdventureDataField data_field;
    AdventureConfig config;
    AnimationEvents events;
    ManagedArrays arrays;
    ManagedReferenceList lists;
    SceneObjects strings;
};
}
