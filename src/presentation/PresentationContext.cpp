#include "PresentationContextState.hpp"
#include "runtime/DiagnosticTrace.hpp"
#include <hksr/runtime/RuntimeHost.hpp>
#include <hksr/entity/NpcCreationSession.hpp>
#include <hksr/entity/EntityCreationSession.hpp>
#include <hksr/entity/MapNpcInputs.hpp>
#include <hksr/animation/ActorAnimationSession.hpp>
#include <hksr/animation/ActorEmotion.hpp>
#include "../animation/IndependentClips.hpp"
#include <hksr/model/CharacterOutfit.hpp>
#include <hksr/model/ModelProfileRequest.hpp>
#include <hksr/model/ModelBaselineCapture.hpp>
#include <hksr/model/ModelRelease.hpp>
#include <hksr/presentation/timeline/EventRecordLifetime.hpp>
#include <hksr/model/ModelVisibilityLease.hpp>
#include <hksr/model/ModelTransition.hpp>
#include "../../adapters/model/SecondaryMotionBindings.hpp"
#include "../runtime/RuntimeResident.hpp"
#include "../platform/NativeHooks.hpp"
#include <hksr/animation/ControllerBinding.hpp>
#include <hksr/presentation/events/NpcEventSupplement.hpp>
#include <hksr/bindings/NpcEventBindings.hpp>
#include <hksr/control/ActorControlSession.hpp>
#include <hksr/control/PartnerControlSession.hpp>
#include "../../adapters/control/PartnerNativeBindings.hpp"
#include <hksr/bindings/ActorControlBindings.hpp>
#include <hksr/control/MouseMode.hpp>
#include <stdexcept>

namespace hksr::api {
std::unique_ptr<PresentationContext> PresentationContext::Create(RuntimeMetadata& metadata,
                                                                 PresentationIsolationPolicy policy, Trace trace) {
    native::DiagnosticScope diagnostic("presentation.context.create");
    auto bindings = ResolvePresentationBindings(metadata);
    ArtSecondaryMotionFactory factory;
    try {
        auto retained = detail::RetainRuntimeMetadata(metadata);
        factory = detail::NativeSecondaryMotionFactory(std::move(retained), bindings.references, bindings.lifetime);
    } catch (const std::exception& error) {
        bindings.errors.push_back(std::string("secondary motion provider: ") + error.what());
    }
    auto context = std::unique_ptr<PresentationContext>(
        new PresentationContext(metadata, std::move(bindings), std::move(factory)));
    context->Prepare(metadata, policy, std::move(trace));
    return context;
}
PresentationContext::PresentationContext(ManagedObjects& objects, PresentationBindings bindings)
    : storage_(new Storage{std::make_shared<State>(objects, std::move(bindings))}) {}
PresentationContext::PresentationContext(ManagedObjects& objects, PresentationBindings bindings,
                                         ArtSecondaryMotionFactory factory)
    : storage_(new Storage{std::make_shared<State>(objects, std::move(bindings), std::move(factory))}) {}
PresentationContext::~PresentationContext() {
    delete storage_;
}
const PresentationBindings& PresentationContext::Bindings() const {
    return storage_->state->bindings;
}
const PresentationResources& PresentationContext::Resources() const {
    return storage_->state->resources;
}
std::shared_ptr<const ModelServices> PresentationContext::Models() const {
    return storage_->state->models;
}
std::unique_ptr<ManagedRoots> PresentationContext::CreateRoots() const {
    return std::make_unique<ManagedRoots>(storage_->state->bindings.references);
}
CharacterSkinCatalog PresentationContext::ReadSkins() const {
    return storage_->state->skins->Read();
}
std::shared_ptr<CharacterSkin> PresentationContext::PrepareSkin(std::uint32_t id) const {
    return storage_->state->skins->PrepareSkin(id);
}
WorldMapSnapshot PresentationContext::ReadMap(const WorldFrame& frame) const {
    return storage_->state->map.Read(frame);
}
PlacementSnapshot PresentationContext::ReadPlayerPlacement(const WorldFrame& frame) const {
    return storage_->state->placement.ReadPlayer(frame);
}
const std::vector<std::string>& PresentationContext::BindingErrors() const {
    return storage_->state->bindings.errors;
}
const EntityOwner& PresentationContext::Owner() const {
    return storage_->state->owner;
}
PresentationIsolationStatus PresentationContext::IsolationStatus() const {
    return storage_->state->isolation_status;
}
std::unique_ptr<OfficialCatalog> PresentationContext::CreateCatalog() const {
    const auto& s = *storage_->state;
    if (!s.metadata)
        throw std::logic_error("official catalog requires a prepared runtime context");
    return std::make_unique<OfficialCatalog>(*s.metadata, *s.metadata, s.objects, s.bindings.references,
                                             s.resources.Arrays(), s.resources.Components());
}
std::unique_ptr<MouseModeLease> PresentationContext::CreateMouseMode() const {
    const auto& s = *storage_->state;
    if (!s.metadata)
        throw std::logic_error("mouse mode requires a prepared runtime context");
    const auto methods = ResolveMouseMode(*s.metadata);
    ObserveMouseModeOwners(methods);
    return std::make_unique<MouseModeLease>(methods, s.bindings.references);
}
PresentationContext::NpcFactory PresentationContext::Npcs() const {
    return [s = storage_->state, observer = BirthObserver()] {
        if (s->metadata && !EntityLifecycleHooksReady())
            throw std::runtime_error("entity lifecycle unavailable");
        const auto& b = s->bindings;
        return std::make_unique<NpcCreationSession>(s->owner, b.factory, b.entity, b.references, observer);
    };
}
PresentationContext::AnimationFactory PresentationContext::Animations() const {
    return [s = storage_->state](EntityToken owner) {
        const auto& b = s->bindings;
        auto session = std::make_unique<ActorAnimationSession>(
            owner, b.references, EntityAccess(b.entity), ModelAccess(b.model), AnimationControl(b.animation),
            ProfileInputs(b.profile_inputs),
            ActorHitGeometryBindings{b.hit_geometry, b.hit_direction, b.placement, b.scene});
        if (s->metadata)
            session->BindClips([s] {
                if (s->closing)
                    throw std::runtime_error("presentation context is closing");
                return std::make_unique<detail::IndependentClips>(*s->metadata, s->bindings.references);
            });
        session->BindParameters([s, owner](GameWorld* world, const AnimationParameter& parameter,
                                           AnimationParameterPropagation propagation) {
            AnimationParameterResult out;
            if (!s->animation_parameters || s->closing) {
                out.detail = "animation parameter bindings unavailable";
                return out;
            }
            try {
                return s->animation_parameters->Apply(
                    owner, world, parameter, propagation,
                    [s] { return s->effect_inputs ? s->effect_inputs->Manager() : ObjectResult{}; },
                    [s](EffectReference ref, const EffectRelationsSnapshot& facts) {
                        return s->isolation ? s->isolation->Source(ref, facts) : EntityOrigin{};
                    });
            } catch (const std::exception& e) {
                out.state = AnimationParameterState::Failed;
                out.detail = e.what();
                return out;
            }
        });
        return session;
    };
}
PresentationContext::EntityFactory PresentationContext::Entities() const {
    return Entities({});
}
PresentationContext::EntityFactory PresentationContext::Entities(std::shared_ptr<CharacterSkin> skin) const {
    auto s = storage_->state;
    Method story;
    if (s->metadata) {
        story = ResolveStoryActorFactory(*s->metadata);
        if (!s->face_materials)
            s->face_materials = std::make_shared<detail::FaceMaterialComponents>(
                *s->metadata, s->bindings.references, s->bindings.entity, s->resources.Arrays(), s->owner);
    }
    return [s, story, observer = SkinBirthObserver(std::move(skin))] {
        if (s->metadata && !EntityLifecycleHooksReady())
            throw std::runtime_error("entity lifecycle unavailable");
        auto session = std::make_unique<EntityCreationSession>(s->owner, s->bindings.factory, story, &s->objects,
                                                               s->bindings.entity, s->bindings.references, observer);
        if (s->metadata)
            session->PrepareStoryRuntime(
                *s->metadata,
                [factory = s->face_materials](EntityToken owner, GameWorld* world) { factory->Ensure(owner, world); },
                [refs = s->bindings.references](RuntimeMetadata& meta, Method emotion_init,
                                                std::function<bool(void*)> owned,
                                                std::function<void(const std::string&)> fail) {
                    const auto methods = ResolveActorEmotionMethods(meta);
                    auto boundary = std::make_shared<ActorEmotionBoundary>(
                        emotion_init, [methods, refs, owned = std::move(owned), fail = std::move(fail)](void* component) {
                            if (!owned(component))
                                return false;
                            ActorEmotionSetup setup(methods, refs);
                            setup.Apply(component, nullptr, nullptr, false);
                            if (!setup.State().ready)
                                fail(setup.State().error);
                            return true;
                        });
                    return EntityCreationSession::StoryEmotionController{
                        [boundary] { boundary->ActivateOnCurrentThread(); }, [boundary] { boundary->Stop(); }};
                });
        return session;
    };
}
std::function<void(EntityOrigin)> PresentationContext::SkinBirthObserver(std::shared_ptr<CharacterSkin> skin) const {
    return storage_->state->skins->BirthObserver(std::move(skin), BirthObserver());
}
PresentationContext::EntityEventFactory PresentationContext::EntityEvents() const {
    auto s = storage_->state;
    std::size_t story_offset = 0;
    if (s->metadata)
        story_offset = detail::ResolveStoryEventOffset(*s->metadata);
    return [s, story_offset](EntityCreationSession& entity, GameWorld* world) {
        if (s->metadata && !EventRecordLifetimeReady())
            return std::unique_ptr<NpcEventSupplement>{};
        const auto& b = s->bindings;
        const auto& r = s->resources;
        return std::make_unique<NpcEventSupplement>(entity, world, b.references,
                                                    NpcEventBindings{EntityAccess(b.entity), b.adventure_data,
                                                                     r.Config(), AnimationEvents(b.events), r.Arrays(),
                                                                     ManagedReferenceList(b.event_list), r.Scene()},
                                                    story_offset);
    };
}
PresentationContext::EntityFactory PresentationContext::Partners() const {
    return Partners({});
}
PresentationContext::EntityFactory PresentationContext::Partners(std::shared_ptr<CharacterSkin> skin) const {
    auto s = storage_->state;
    Method partner;
    if (s->metadata)
        partner = ResolvePartnerFactory(*s->metadata);
    return [s, partner, observer = SkinBirthObserver(std::move(skin))] {
        if (s->metadata && !EntityLifecycleHooksReady())
            throw std::runtime_error("entity lifecycle unavailable");
        auto session = std::make_unique<EntityCreationSession>(
            s->owner, Method{}, Method{}, &s->objects, s->bindings.entity, s->bindings.references, observer, partner);
        if (s->metadata)
            session->PreparePartnerRuntime(*s->metadata);
        return session;
    };
}
std::unique_ptr<PartnerControlSession> PresentationContext::PartnerControls(EntityToken partner, EntityToken summoner,
                                                                            GameWorld* world) const {
    auto& s = *storage_->state;
    if (!s.metadata)
        throw std::logic_error("partner controls require a prepared runtime context");
    auto methods = detail::ResolvePartnerControlBindings(*s.metadata);
    return std::make_unique<PartnerControlSession>(s.owner, partner, summoner, world, methods, s.bindings.references,
                                                   s.objects);
}
PresentationContext::NpcInputFactory PresentationContext::NpcInputs() const {
    if (!storage_->state->metadata)
        return {};
    return [s = storage_->state](std::uint32_t id, const char* name, Position3 position, Rotation4 rotation) {
        return MapNpcInputs::Prepare(*s->metadata, s->bindings.references, id, name, position, rotation);
    };
}
PresentationContext::NpcEventFactory PresentationContext::NpcEvents() const {
    return [s = storage_->state](NpcCreationSession& npc, GameWorld* world) {
        const auto& b = s->bindings;
        const auto& r = s->resources;
        return std::make_unique<NpcEventSupplement>(npc, world, b.references,
                                                    NpcEventBindings{EntityAccess(b.entity), b.adventure_data,
                                                                     r.Config(), AnimationEvents(b.events), r.Arrays(),
                                                                     ManagedReferenceList(b.event_list), r.Scene()});
    };
}
PresentationContext::ControlFactory PresentationContext::Controls() const {
    return [s = storage_->state](EntityToken entity, GameWorld* world) {
        const auto& b = s->bindings;
        return std::make_unique<ActorControlSession>(
            entity, world,
            ActorControlBindings{b.references, b.lifetime, b.entity, b.actor_control, b.placement, b.arrays});
    };
}
PresentationContext::PlayerResolver PresentationContext::Player() const {
    return [s = storage_->state](const WorldFrame& frame) { return s->placement.PlayerEntity(frame); };
}
EntityCreationScope::BirthObserver PresentationContext::BirthObserver() const {
    return [s = storage_->state](EntityOrigin origin) {
        if (s->isolation)
            s->isolation->RememberBirth(origin);
    };
}
void PresentationContext::SetCameraPresentations(bool enabled) {
    auto& s = *storage_->state;
    if (!s.isolation)
        throw std::runtime_error("effect visibility service unavailable");
    s.isolation->SetCameraPresentations(enabled);
}
std::function<std::unique_ptr<CharacterOutfit>()> PresentationContext::Outfits() const {
    if (!storage_->state->metadata)
        return {};
    return [s = storage_->state] {
        return std::make_unique<CharacterOutfit>(*s->metadata, *s->metadata, s->objects, s->bindings.references,
                                                 s->bindings.entity);
    };
}
ModelRequestServices PresentationContext::ModelRequests() const {
    const auto& b = storage_->state->bindings;
    std::function<std::unique_ptr<EventValueLease>()> values;
    if (storage_->state->metadata)
        values = [s = storage_->state] {
            return std::make_unique<EventValueInputs>(*s->metadata, *s->metadata, *s->metadata, s->bindings.references);
        };
    const auto pending = storage_->state->metadata ? ResolveModelPending(*storage_->state->metadata) : Method{};
    return {ModelProfile(b.profile, pending),
            ModelAccess(b.model),
            ProfileInputs(b.profile_inputs),
            SceneObjects(b.scene),
            AnimationEvents(b.events),
            ModelLoadCompleted,
            std::move(values)};
}
ControllerBindingServices PresentationContext::Controllers() const {
    const auto& b = storage_->state->bindings;
    return {AnimationControl(b.animation),
            EntityAccess(b.entity),
            SceneObjects(b.scene),
            ManagedArrays(b.arrays),
            b.model_loader,
            b.loader_model,
            b.loader_manager};
}
PresentationContext::BaselineFactory PresentationContext::Baselines() const {
    return [s = storage_->state, requests = ModelRequests()](EntityToken entity, GameWorld* world,
                                                             const ProfileDescription& profile) {
        const auto& b = s->bindings;
        auto capture = std::make_unique<ModelBaselineCapture>(entity, world, b.references, EntityAccess(b.entity),
                                                              requests, b.profile_events, profile);
        if (s->metadata)
            capture->SetVisibilityLease(
                std::make_unique<ModelVisibilityLease>(*s->metadata, s->objects, b.references, s->resources.Arrays()));
        return capture;
    };
}
PresentationContext::ModelTransitionFactory PresentationContext::ModelTransitions() const {
    return [s = storage_->state, controllers = Controllers()](EntityToken entity, GameWorld* world,
                                                              std::unique_ptr<ModelProfileRequest> request) {
        const auto& b = s->bindings;
        return std::make_unique<ModelTransition>(
            entity, world, std::move(request),
            ModelTransitionServices{b.references, EntityAccess(b.entity), ModelAccess(b.model),
                                    AnimationControl(b.animation), controllers, b.profile_events});
    };
}
void PresentationContext::Prepare(RuntimeMetadata& metadata, PresentationIsolationPolicy policy, Trace trace) {
    native::DiagnosticScope diagnostic("presentation.context.prepare");
    auto& s = *storage_->state;
    if (s.prepared)
        throw std::logic_error("presentation context already prepared");
    s.prepared = true;
    s.trace = std::move(trace);
    s.isolation_policy = policy;
    const auto bind_actor_hook = [&](const char* capability, auto bind, auto ready) {
        if (ready())
            return;
        try {
            bind(metadata);
        } catch (const std::exception& e) {
            s.PreparationError(capability, e.what());
        }
    };
    bind_actor_hook("entity lifecycle", BindEntityLifecycleHooks, EntityLifecycleHooksReady);
    bind_actor_hook("model release", BindModelReleaseHooks, ModelReleaseHooksReady);
    bind_actor_hook("event record lifetime", BindEventRecordLifetime, EventRecordLifetimeReady);
    try {
        BindMovementPlacement(s.bindings.actor_control);
    } catch (const std::exception& e) {
        s.PreparationError("movement placement unavailable", e.what());
    }
    try {
        s.isolation = std::make_unique<PresentationIsolation>(metadata, s.bindings.references, s.bindings.effects,
                                                              policy, s.trace);
        s.isolation_status.phase = PresentationIsolationPhase::Prepared;
        s.Log("presentation isolation prepared; activation precedes owned creation; game qualification pending");
    } catch (const std::exception& e) {
        s.isolation_status = {PresentationIsolationPhase::Unavailable, e.what()};
        s.PreparationError("presentation isolation unavailable (original behavior retained)", e.what());
    }
    // Resolve each capability independently from actual declarations. A game
    // version label cannot suppress unrelated creation or model services.
    s.metadata = &metadata;
    s.audio->Prepare(metadata, s.trace);
    s.skins->Prepare(metadata);
    try {
        s.actor_timing = std::make_unique<detail::ActorTimingFactory>(
            metadata, s.bindings.references, s.models->Entities(), s.models->Models(), s.owner);
    } catch (const std::exception& e) {
        s.PreparationError("actor timing unavailable", e.what());
    }
    try {
        s.actor_bgm = std::make_unique<detail::ActorBgmSyncFactory>(
            metadata, s.bindings.references, s.models->Entities(), s.models->Models(), s.resources.Arrays(), s.owner);
    } catch (const std::exception& e) {
        s.PreparationError("actor BGM sync unavailable", e.what());
    }
    try {
        s.actor_rendering = std::make_unique<detail::ActorRenderingFactory>(
            metadata, s.bindings.references, s.models->Entities(), s.models->Models(), s.resources.Arrays(), s.owner);
    } catch (const std::exception& e) {
        s.PreparationError("actor rendering unavailable", e.what());
    }
    try {
        if (!s.face_materials)
            s.face_materials = std::make_shared<detail::FaceMaterialComponents>(
                metadata, s.bindings.references, s.bindings.entity, s.resources.Arrays(), s.owner);
    } catch (const std::exception& error) {
        s.PreparationError("face component preparation unavailable", error.what());
    }
    try {
        s.model_presentations = std::make_unique<detail::ActorModelPresentationFactory>(
            metadata, s.bindings.references, s.models->Entities(), s.models->Models(), s.resources.Arrays(), s.owner,
            [face = s.face_materials](EntityToken owner, GameWorld* world) {
                if (face)
                    face->Ensure(owner, world);
            });
    } catch (const std::exception& error) {
        s.PreparationError("model presentation preparation unavailable", error.what());
    }
    try {
        s.visual_configurations = std::make_unique<detail::VisualConfigurationHost>(
            metadata, metadata, s.objects,
            [&metadata](const char* ns, const char* name) { return metadata.ReadFields(ns, name); },
            s.bindings.references, s.resources.Arrays(), s.models->Entities(),
            [owner = s.owner](EntityToken token) {
                return owner.OwnedToken(token.entity).generation == token.generation;
            },
            AnimationEvents(s.bindings.events));
    } catch (const std::exception& error) {
        s.PreparationError("visual configuration preparation unavailable", error.what());
    }
    try {
        s.model_changes = std::make_unique<detail::ActorModelChangeFactory>(
            metadata, s.bindings.references, s.models->Entities(), s.models->Models(), s.owner);
    } catch (const std::exception& error) {
        s.PreparationError("skill model change preparation unavailable", error.what());
    }
    try {
        s.animation_parameters = std::make_unique<detail::ActorAnimationParameters>(
            metadata, s.bindings.references, s.models->Entities(), s.models->Models(), s.owner);
        if (!s.animation_parameters->PropagationError().empty())
            s.PreparationError("animation parameter propagation unavailable",
                               s.animation_parameters->PropagationError());
    } catch (const std::exception& e) {
        s.PreparationError("animation parameters unavailable", e.what());
    }
    try {
        const auto& methods = s.bindings.effects;
        for (const auto& error : methods.binding_errors)
            s.PreparationError("effect binding", error);
        s.completion = ResolveEffectCompletion(metadata);
        s.effect_inputs = std::make_unique<EffectInputs>(metadata, metadata, metadata, s.bindings.references);
        s.effect_access.emplace(methods);
        try {
            s.effect_layouts = detail::PrepareEffectLayouts(metadata, *s.effect_access, s.bindings.references);
        } catch (const std::exception& error) {
            s.PreparationError("effect layout bindings unavailable", error.what());
        }
    } catch (const std::exception& e) {
        s.PreparationError("ready effect services unavailable", e.what());
    }
}
void PresentationContext::Activate() {
    auto& s = *storage_->state;
    if (s.metadata && !s.actor_hooks_activated) {
        for (const auto& error : detail::NativeHooks::InstallBound())
            s.PreparationError("actor hook installation", error.c_str());
        s.actor_hooks_activated = true;
    }
    s.audio->Activate();
    if (s.isolation && s.isolation_status.phase == PresentationIsolationPhase::Prepared) {
        s.isolation->ActivateOnCurrentThread();
        s.isolation_status.phase = PresentationIsolationPhase::Active;
    }
}
void PresentationContext::Collect() {
    auto& s = *storage_->state;
    if (s.movement_hosts)
        s.movement_hosts->Collect();
    if (s.isolation)
        s.isolation->Collect();
    s.skins->Collect();
    s.audio->Collect();
    s.CollectPendingRoots();
}
bool PresentationContext::Close() {
    auto& s = *storage_->state;
    s.audio->BeginClose();
    s.skins->Collect();
    if (!s.skins->ActorsDrained())
        return false;
    bool closed = s.audio->Close();
    if (!s.CollectPendingRoots())
        closed = false;
    if (!s.skins->Close())
        closed = false;
    if (s.effect_inputs && !s.effect_inputs->Close())
        closed = false;
    if (s.movement_hosts && !s.movement_hosts->Close())
        closed = false;
    if (s.face_materials && !s.face_materials->Close())
        closed = false;
    if (s.animation_parameters && !s.animation_parameters->Close())
        closed = false;
    if (s.actor_timing && !s.actor_timing->Close())
        closed = false;
    if (s.actor_bgm && !s.actor_bgm->Close())
        closed = false;
    if (s.actor_rendering && !s.actor_rendering->Close())
        closed = false;
    if (s.effect_layouts && !s.effect_layouts->Close())
        closed = false;
    if (s.model_presentations && !s.model_presentations->Close())
        closed = false;
    if (s.visual_configurations && !s.visual_configurations->Close())
        closed = false;
    if (s.model_changes && !s.model_changes->Close())
        closed = false;
    s.closing = true;
    s.effect_catalog.reset();
    s.effect_sources.reset();
    if (s.effect_control && !s.effect_control->Close())
        closed = false;
    if (s.hit_effect_control && !s.hit_effect_control->Close())
        closed = false;
    if (s.effect_actions && !s.effect_actions->Close())
        closed = false;
    if (s.effect_parameters && !s.effect_parameters->Close())
        closed = false;
    for (auto it = s.exit_inputs.begin(); it != s.exit_inputs.end();) {
        if ((*it)->Close())
            it = s.exit_inputs.erase(it);
        else {
            closed = false;
            ++it;
        }
    }
    for (auto it = s.handles.begin(); it != s.handles.end();) {
        if (s.roots.Release(*it).complete) {
            s.roots.Forget(*it);
            it = s.handles.erase(it);
        } else {
            closed = false;
            ++it;
        }
    }
    s.event_type = nullptr;
    s.model_type = nullptr;
    s.style_type = nullptr;
    s.transform_type = nullptr;
    s.character_data_type = nullptr;
    s.visible_type = nullptr;
    if (closed && s.isolation) {
        s.isolation->Retire();
        s.isolation_status.phase = PresentationIsolationPhase::Retired;
    }
    return closed;
}
} // namespace hksr::api
