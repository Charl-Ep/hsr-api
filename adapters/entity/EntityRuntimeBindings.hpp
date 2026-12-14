#pragma once
#include <hksr/metadata/RuntimeMetadata.hpp>
#include <hksr/entity/EntityFactory.hpp>
#include <hksr/native/Invocation.hpp>
#include <memory>
#include <string_view>

namespace hksr::api {
struct VisualActorCreateInput;
struct BattleActorCreateInput;
}

namespace hksr::api::detail {
struct StoryRuntimeBindings {
    std::size_t component_owner = 0;
    Method outfit_initialize, emotion_initialize;
};
StoryRuntimeBindings ResolveStoryRuntimeBindings(RuntimeMetadata&);

class ExplorationCarrierLease {
  public:
    ExplorationCarrierLease();
    ~ExplorationCarrierLease();
    ExplorationCarrierLease(const ExplorationCarrierLease&) = delete;
    ExplorationCarrierLease& operator=(const ExplorationCarrierLease&) = delete;

    // Unloads the attached model before MakeEntityDie so native OnModelArtUnloaded
    // cleanly releases Spring bindings, deformation casters, and shader transitions.
    void UnloadModelBeforeRetirement();
    // Dynamically updates the exploration carrier's footstep ShoesType on the live
    // audio surface component (both cached string field and Wwise switch state).
    bool SetShoesType(std::string_view shoes_type);
    // Releases the standalone RuntimeAnimatorController asset lease and retained roots
    // after the owning entity has been disposed.
    bool Close();

    struct State;
    std::unique_ptr<State> state_;
};

CreateEntityResult CreateVisualActor(RuntimeMetadata&, ReferenceMethods, const VisualActorCreateInput&,
                                     std::unique_ptr<ExplorationCarrierLease>& carrier);
CreateEntityResult CreateBattleActor(RuntimeMetadata&, ReferenceMethods, const BattleActorCreateInput&);

inline CreateEntityResult CallStoryActorFactory(Method factory, EntityManager* manager, void* graph, void* model,
                                                void* name, void* config) {
    CreateEntityResult out;
    out.call = native::Call(factory, &out.entity, manager, 4, graph, model, static_cast<void*>(nullptr), name,
                            static_cast<void*>(nullptr), config, static_cast<void*>(nullptr),
                            static_cast<void*>(nullptr), true, static_cast<void*>(nullptr));
    return out;
}

inline CreateEntityResult CallPartnerFactory(Method factory, EntityManager* manager, GameEntity* summoner, void* model,
                                             void* config) {
    CreateEntityResult out;
    out.call = native::Call(factory, &out.entity, manager, summoner, model, config);
    return out;
}
} // namespace hksr::api::detail
