#pragma once
#include <hksr/presentation/PresentationContext.hpp>
#include <hksr/bindings/PresentationBindings.hpp>
#include <hksr/bindings/ModelServiceBindings.hpp>
#include <hksr/presentation/PresentationResources.hpp>
#include <hksr/presentation/PresentationIsolation.hpp>
#include <hksr/entity/EntityOwner.hpp>
#include <hksr/entity/LifecycleHooks.hpp>
#include <hksr/model/ModelAccess.hpp>
#include <hksr/model/ModelServices.hpp>
#include <hksr/model/CharacterSkin.hpp>
#include "../model/ActorSkinBindings.hpp"
#include "../model/ActorModelPresentationNative.hpp"
#include "../model/VisualConfigurationHost.hpp"
#include "../model/ActorModelChangeNative.hpp"
#include "../model/ActorRenderingNative.hpp"
#include "../animation/ActorAnimationParameters.hpp"
#include "../animation/ActorTimingNative.hpp"
#include "../animation/ActorBgmSyncNative.hpp"
#include "audio/ActorAudioHost.hpp"
#include "movement/MovementHostFactory.hpp"
#include "materials/FaceMaterialComponents.hpp"
#include "effects/EffectLayoutNative.hpp"
#include <hksr/presentation/effects/EffectLayouts.hpp>
#include <hksr/presentation/effects/EffectControl.hpp>
#include <hksr/presentation/effects/HitEffectControl.hpp>
#include <hksr/presentation/effects/EffectActions.hpp>
#include <hksr/presentation/effects/EffectAnimatorParameters.hpp>
#include <hksr/presentation/effects/EffectCompletion.hpp>
#include <hksr/presentation/effects/EffectInputs.hpp>
#include <hksr/presentation/effects/EffectTriggerSource.hpp>
#include <hksr/presentation/events/AnimationExitConfig.hpp>
#include <hksr/presentation/events/EventRegistrationLease.hpp>
#include <hksr/presentation/movement/OwnedMovementRequest.hpp>
#include <hksr/presentation/movement/MovementGeometry.hpp>
#include <hksr/animation/OfficialCatalog.hpp>
#include "../../adapters/presentation/ContextBindings.hpp"
#include <algorithm>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace hksr::api {
namespace detail {
inline bool IsEntityAlive(EntityToken token) {
    return token.entity && !TrackedEntities().IsDisposed(token) &&
           TrackedEntities().Current(token.entity).generation == token.generation;
}
struct TempRootScope {
    ManagedRoots& roots;
    std::vector<ManagedRootId>& handles;
    std::vector<ManagedRootId> temporary;
    TempRootScope(ManagedRoots& r, std::vector<ManagedRootId>& h, std::size_t reserve = 0)
        : roots(r), handles(h) {
        if (reserve)
            temporary.reserve(reserve);
    }
    void Keep(void* object, const char* failure_message) {
        if (!object)
            return;
        temporary.reserve(temporary.size() + 1);
        handles.reserve(handles.size() + 1);
        const auto id = roots.Keep(object);
        temporary.push_back(id);
        handles.push_back(id);
        if (!roots.Status(id).ready)
            throw std::runtime_error(failure_message);
    }
    void Release() noexcept {
        for (auto id : temporary)
            if (roots.Release(id).complete) {
                roots.Forget(id);
                const auto found = std::find(handles.begin(), handles.end(), id);
                if (found != handles.end())
                    handles.erase(found);
            }
        temporary.clear();
    }
    ~TempRootScope() {
        Release();
    }
};
} // namespace detail

struct PresentationContext::State {
    ManagedObjects& objects;
    PresentationBindings bindings;
    PresentationResources resources;
    std::shared_ptr<ModelServices> models;
    WorldMap map;
    WorldPlacement placement;
    AnimationControl animation;
    ProfileInputs profile_inputs;
    EntityOwner owner;
    RuntimeMetadata* metadata = nullptr;
    bool prepared = false, actor_hooks_activated = false;
    PresentationIsolationStatus isolation_status;
    PresentationIsolationPolicy isolation_policy;
    Trace trace;
    std::unique_ptr<PresentationIsolation> isolation;
    std::unique_ptr<EffectInputs> effect_inputs;
    std::unique_ptr<EffectControl> effect_control;
    std::unique_ptr<HitEffectControl> hit_effect_control;
    std::unique_ptr<OfficialCatalog> effect_catalog;
    std::unique_ptr<EffectActions> effect_actions;
    std::unique_ptr<EffectAnimatorParameters> effect_parameters;
    std::unique_ptr<EffectTriggerSource> effect_sources;
    bool closing = false;
    std::optional<EffectAccess> effect_access;
    EffectCompletionAllocation completion;
    std::unique_ptr<detail::ActorAudioHost> audio;
    std::shared_ptr<detail::ActorSkinBindings> skins;
    std::optional<MovementRequestServices> movements;
    std::optional<AnimationMovementAccessBinding> movement_access;
    std::unique_ptr<detail::MovementHostFactory> movement_hosts;
    std::shared_ptr<detail::FaceMaterialComponents> face_materials;
    std::unique_ptr<detail::ActorAnimationParameters> animation_parameters;
    std::unique_ptr<detail::ActorTimingFactory> actor_timing;
    std::unique_ptr<detail::ActorBgmSyncFactory> actor_bgm;
    std::unique_ptr<detail::ActorRenderingFactory> actor_rendering;
    std::shared_ptr<EffectLayouts> effect_layouts;
    std::unique_ptr<detail::ActorModelPresentationFactory> model_presentations;
    std::unique_ptr<detail::VisualConfigurationHost> visual_configurations;
    std::unique_ptr<detail::ActorModelChangeFactory> model_changes;
    std::vector<std::unique_ptr<AnimationExitConfig>> exit_inputs;
    ManagedRoots roots;
    std::vector<ManagedRootId> handles;
    std::vector<ManagedRootId> pending_root_releases;
    void* event_type = nullptr;
    void* model_type = nullptr;
    void* style_type = nullptr;
    void* transform_type = nullptr;
    void* character_data_type = nullptr;
    void* visible_type = nullptr;
    std::optional<MovementGeometryAccess> movement_geometry;

    State(ManagedObjects& input, PresentationBindings value, ArtSecondaryMotionFactory secondary_motion = {})
        : objects(input), bindings(std::move(value)), resources(bindings),
          models(std::make_shared<ModelServices>(
              ModelServiceBindings{bindings.entity, ModelAccess(bindings.model), ArtAdmission(bindings.admission),
                                   bindings.material_consumers},
              std::move(secondary_motion))),
          map(bindings.world_map), placement(bindings.placement), animation(bindings.animation),
          profile_inputs(bindings.profile_inputs), roots(bindings.references) {
        audio =
            std::make_unique<detail::ActorAudioHost>(objects, bindings.references, models->Entities(), models->Models(),
                                                     owner, resources.Arrays(), resources.Components());
        skins = std::make_shared<detail::ActorSkinBindings>(objects, bindings.references, owner, resources.Arrays(),
                                                            resources.Components());
    }
    void* ComponentType(void*& cached, detail::ActorComponent component) {
        if (!cached) {
            const auto type = detail::ResolveActorComponentType(objects, component);
            if (!type.call.returned || !type.object)
                throw std::runtime_error("actor component Type unavailable");
            handles.push_back(0);
            handles.back() = roots.Keep(type.object);
            const auto kept = roots.Target(handles.back());
            if (!kept.call.returned || !kept.object)
                throw std::runtime_error("actor component Type retention failed");
            cached = kept.object;
        }
        return cached;
    }
    void* EventType() {
        if (!event_type) {
            const auto type = ResolveAnimationInputTypes(objects).events;
            if (!type.call.returned || !type.object)
                throw std::runtime_error("event Type unavailable");
            handles.push_back(0);
            handles.back() = roots.Keep(type.object);
            const auto kept = roots.Target(handles.back());
            if (!kept.call.returned || !kept.object)
                throw std::runtime_error("event Type retention failed");
            event_type = kept.object;
        }
        return event_type;
    }
    void Log(const std::string& text) const noexcept {
        if (trace)
            try {
                trace(text);
            } catch (...) {
            }
    }
    std::shared_ptr<CharacterSkin> Skin(GameEntity* entity, GameWorld* world = nullptr) const {
        return skins->Find(entity, world);
    }
    void PreparationError(const std::string& capability, const std::string& error) {
        const auto message = capability + ": " + error;
        bindings.errors.push_back(message);
        Log(message);
    }
    bool CollectPendingRoots() {
        for (auto it = pending_root_releases.begin(); it != pending_root_releases.end();)
            if (roots.Release(*it).complete) {
                roots.Forget(*it);
                it = pending_root_releases.erase(it);
            } else
                ++it;
        return pending_root_releases.empty();
    }
    ActorAnimatorView MovementModel(EntityToken token, GameWorld* world) {
        if (!world || closing || !detail::IsEntityAlive(token) || TrackedEntities().IsRetiring(token) ||
            owner.OwnedToken(token.entity).generation != token.generation)
            return {};
        const auto entity = models->Entities().Read(token.entity);
        if (!entity.owner_world.read.returned || entity.owner_world.value != world || !entity.loaded.read.returned ||
            !entity.loaded.value || !detail::IsEntityAlive(token))
            return {};
        const auto type = ComponentType(model_type, detail::ActorComponent::Model);
        const auto model = models->Entities().Component(token.entity, type);
        if (!model.call.returned || !model.object || !detail::IsEntityAlive(token))
            return {};
        const auto view = models->Models().Read(static_cast<CharacterModelComponent*>(model.object));
        if (!detail::IsEntityAlive(token) || !view.changing.read.returned || view.changing.value ||
            !view.animator.read.returned || !view.animator.value)
            return {};
        const auto controller = animation.Controller(view.animator.value);
        return controller.call.returned && controller.object && detail::IsEntityAlive(token)
                   ? ActorAnimatorView{model.object, view.animator.value, controller.object}
                   : ActorAnimatorView{};
    }
    EffectControl& EffectControls() {
        if (closing)
            throw std::logic_error("presentation effect control closed");
        if (!effect_control) {
            const auto methods = ResolveEffectControl(*metadata);
            for (const auto& error : methods.binding_errors)
                Log("effect control binding: " + error);
            effect_control = std::make_unique<EffectControl>(*effect_access, methods, bindings.references, objects,
                                                             detail::ReadMonoEffectFields(*metadata));
        }
        return *effect_control;
    }
    HitEffectControl& HitEffects() {
        if (closing)
            throw std::logic_error("presentation hit effects closed");
        if (!hit_effect_control)
            hit_effect_control = std::make_unique<HitEffectControl>(
                *effect_access, detail::ResolveHitEffects(*metadata), bindings.references);
        return *hit_effect_control;
    }
    EffectActions& EffectOperations() {
        if (closing)
            throw std::logic_error("presentation effect actions closed");
        if (!effect_actions) {
            const auto methods = ResolveEffectActions(*metadata);
            for (const auto& error : methods.binding_errors)
                Log("effect action binding: " + error);
            effect_actions =
                std::make_unique<EffectActions>(*effect_access, methods, bindings.references, objects,
                                                resources.Arrays(), detail::ReadMonoEffectFields(*metadata));
        }
        return *effect_actions;
    }
    EffectAnimatorParameters& EffectParameters() {
        if (closing)
            throw std::logic_error("presentation effect parameters closed");
        if (!effect_parameters) {
            const auto methods = ResolveEffectAnimatorParameters(*metadata);
            for (const auto& error : methods.binding_errors)
                Log("effect parameter binding: " + error);
            effect_parameters =
                std::make_unique<EffectAnimatorParameters>(*effect_access, methods, bindings.references, objects,
                                                           resources.Arrays(), detail::ReadMonoEffectFields(*metadata));
        }
        return *effect_parameters;
    }
    std::unique_ptr<EventRegistrationLease> ExitEvents(EntityToken entity, const std::string& state,
                                                       const std::vector<EffectRemovalSource>& sources) {
        for (auto it = exit_inputs.begin(); it != exit_inputs.end();) {
            if ((*it)->Close())
                it = exit_inputs.erase(it);
            else
                ++it;
        }
        auto config = std::make_unique<AnimationExitConfig>(*metadata, *metadata, objects, *metadata,
                                                            bindings.references, bindings.arrays);
        auto* input = config.get();
        exit_inputs.push_back(std::move(config));
        const bool ready = input->Prepare(state, sources);
        for (const auto& error : input->Errors())
            Log("action exit input: " + error);
        if (!ready)
            return {};
        EventType();
        const auto component = models->Entities().Component(entity.entity, event_type);
        if (!component.call.returned || !component.object)
            throw std::runtime_error("action exit event component unavailable");
        auto events = std::make_unique<EventRegistrationLease>(bindings.references, AnimationEvents(bindings.events),
                                                               ManagedReferenceList(bindings.event_list));
        events->PrepareInline(input->Groups());
        if (!events->Status().prepared)
            return events;
        events->Attach(entity.entity, component.object, entity);
        input->Close();
        return events;
    }
};

struct PresentationContext::Storage {
    std::shared_ptr<State> state;
};
} // namespace hksr::api
