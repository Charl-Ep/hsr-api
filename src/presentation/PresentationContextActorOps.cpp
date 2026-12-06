#include "PresentationContextState.hpp"
#include "attachments/AttachmentVisibilityNative.hpp"
#include "attachments/AttachmentScaleNative.hpp"
#include "../../adapters/presentation/OwnedAnimationTaskRules.hpp"
#include <hksr/presentation/timeline/OwnedTimeline.hpp>
#include <hksr/presentation/audio/ActorAudio.hpp>
#include <hksr/presentation/audio/OwnedSoundRequest.hpp>
#include <hksr/presentation/effects/OwnedEffectRequest.hpp>
#include <hksr/presentation/effects/PresentationEffects.hpp>
#include <hksr/presentation/effects/EffectEntityFollow.hpp>
#include <hksr/presentation/effects/EffectSubmissions.hpp>
#include <hksr/presentation/events/AnimationEventPolicy.hpp>
#include <hksr/presentation/events/AnimationEventConstruction.hpp>
#include <hksr/presentation/events/AnimationSequenceExecutions.hpp>
#include <hksr/presentation/events/AnimationEventDefinitions.hpp>
#include <hksr/presentation/projectiles/OwnedProjectileGroup.hpp>
#include <hksr/model/ActorRendering.hpp>
#include <hksr/model/ActorModelChange.hpp>
#include <hksr/animation/ActorTiming.hpp>
#include <cmath>
#include <stdexcept>

namespace hksr::api {
namespace {
bool Alive(EntityToken token) {
    return detail::IsEntityAlive(token);
}
} // namespace

std::unique_ptr<AttachmentVisibility> PresentationContext::CreateAttachmentVisibility(EntityToken token,
                                                                                      GameWorld* world) const {
    const auto s = storage_->state;
    if (!s->metadata || !world || !Alive(token) || s->owner.OwnedToken(token.entity).generation != token.generation)
        throw std::runtime_error("attachment visibility requires an owned live actor");
    auto* model_type = s->ComponentType(s->model_type, detail::ActorComponent::Model);
    const auto model = s->models->Entities().Component(token.entity, model_type);
    if (!model.call.returned || !model.object)
        throw std::runtime_error("attachment model unavailable");
    const auto art = s->models->Models().Art(static_cast<CharacterModelComponent*>(model.object));
    if (!art.read.returned || !art.value)
        throw std::runtime_error("attachment Art unavailable");
    auto current = [s, token, world, model = model.object, art = art.value] {
        if (!Alive(token) || s->owner.OwnedToken(token.entity).generation != token.generation)
            return false;
        const auto entity = s->models->Entities().Read(token.entity);
        if (!entity.owner_world.read.returned || entity.owner_world.value != world)
            return false;
        const auto actual = s->models->Entities().Component(token.entity, s->model_type);
        if (!actual.call.returned || actual.object != model)
            return false;
        const auto now = s->models->Models().Art(static_cast<CharacterModelComponent*>(model));
        return Alive(token) && now.read.returned && now.value == art;
    };
    if (!current())
        throw std::runtime_error("attachment model replaced during capture");
    auto* type = s->ComponentType(s->visible_type, detail::ActorComponent::Visibility);
    const auto component = s->models->Entities().Component(token.entity, type);
    if (!component.call.returned || !component.object || !current())
        throw std::runtime_error("attachment visibility component unavailable");
    auto visible_current = [s, token, current = std::move(current), component = component.object] {
        if (!current())
            return false;
        const auto value = s->models->Entities().Component(token.entity, s->visible_type);
        return value.call.returned && value.object == component;
    };
    return detail::NativeAttachmentVisibility(*s->metadata, *s->metadata, s->objects, s->bindings.references,
                                              s->resources.Arrays(), component.object, std::move(visible_current));
}
std::unique_ptr<AttachmentScale> PresentationContext::CreateAttachmentScale(EntityToken token, GameWorld* world) const {
    const auto s = storage_->state;
    if (!s->metadata || !world || !Alive(token) || s->owner.OwnedToken(token.entity).generation != token.generation)
        throw std::runtime_error("attachment scale requires an owned live actor");
    auto* type = s->ComponentType(s->model_type, detail::ActorComponent::Model);
    const auto model = s->models->Entities().Component(token.entity, type);
    if (!model.call.returned || !model.object)
        throw std::runtime_error("attachment scale model unavailable");
    const auto art = s->models->Models().Art(static_cast<CharacterModelComponent*>(model.object));
    if (!art.read.returned || !art.value)
        throw std::runtime_error("attachment scale Art unavailable");
    auto current = [s, token, world, model = model.object, art = art.value] {
        if (!Alive(token) || s->owner.OwnedToken(token.entity).generation != token.generation)
            return false;
        const auto entity = s->models->Entities().Read(token.entity);
        if (!entity.owner_world.read.returned || entity.owner_world.value != world)
            return false;
        const auto actual = s->models->Entities().Component(token.entity, s->model_type);
        if (!actual.call.returned || actual.object != model)
            return false;
        const auto now = s->models->Models().Art(static_cast<CharacterModelComponent*>(model));
        return Alive(token) && now.read.returned && now.value == art;
    };
    if (!current())
        throw std::runtime_error("attachment scale model replaced during capture");
    return detail::NativeAttachmentScale(*s->metadata, *s->metadata, s->objects, s->bindings.references, model.object,
                                         std::move(current));
}
std::unique_ptr<ActorModelPresentation> PresentationContext::CreateActorModelPresentation(EntityToken token,
                                                                                          GameWorld* world) const {
    auto& s = *storage_->state;
    if (!s.model_presentations)
        throw ModelPresentationUnsupported("model presentation bindings unavailable");
    return s.model_presentations->Create(token, world);
}
std::unique_ptr<ActorVisualConfiguration> PresentationContext::CreateActorVisualConfiguration(EntityToken token,
                                                                                              GameWorld* world) const {
    auto& s = *storage_->state;
    if (!s.visual_configurations || s.closing)
        throw std::runtime_error("visual configuration bindings unavailable");
    return s.visual_configurations->Create(token, world);
}
std::unique_ptr<ActorModelChange> PresentationContext::CreateActorModelChange(EntityToken token, GameWorld* world,
                                                                              std::optional<std::string> path) const {
    auto& s = *storage_->state;
    if (!s.model_changes || s.closing)
        throw std::runtime_error("skill model change bindings unavailable");
    return s.model_changes->Create(token, world, std::move(path));
}
std::unique_ptr<ModelScaleProgram> PresentationContext::CreateModelScaleProgram() const {
    auto& s = *storage_->state;
    if (!s.model_presentations)
        throw ModelPresentationUnsupported("model presentation bindings unavailable");
    return s.model_presentations->CreateScaleProgram();
}
PlacementSnapshot PresentationContext::ReadEntityPlacement(EntityToken token, GameWorld* world) const {
    const auto s = storage_->state;
    PlacementSnapshot missing;
    missing.error = "entity placement lifetime/world unavailable";
    if (!world || !Alive(token))
        return missing;
    const auto state = s->models->Entities().Read(token.entity);
    if (!Alive(token) || !state.owner_world.read.returned || state.owner_world.value != world)
        return missing;
    const auto result = s->placement.ReadEntity(token.entity);
    return Alive(token) ? result : missing;
}
Observed<Position3> PresentationContext::ReadLogicalPosition(EntityToken token, GameWorld* world) const {
    auto& s = *storage_->state;
    if (!world || !Alive(token) || s.owner.OwnedToken(token.entity).generation != token.generation)
        return {};
    const auto entity = s.models->Entities().Read(token.entity);
    if (!Alive(token) || !entity.owner_world.read.returned || entity.owner_world.value != world ||
        !entity.loaded.read.returned || !entity.loaded.value)
        return {};
    const auto type = s.ComponentType(s.transform_type, detail::ActorComponent::Transform);
    if (!Alive(token))
        return {};
    const auto transform = s.models->Entities().Component(token.entity, type);
    if (!Alive(token) || !transform.call.returned || !transform.object)
        return {};
    const auto position = HitGeometry(s.bindings.hit_geometry).LogicalPosition(transform.object);
    return Alive(token) ? position : Observed<Position3>{};
}
std::optional<ActorAnimatorView> PresentationContext::ReadAnimator(EntityToken token) const {
    auto& s = *storage_->state;
    if (!Alive(token))
        return {};
    const auto type = s.ComponentType(s.model_type, detail::ActorComponent::Model);
    if (!Alive(token))
        return {};
    const auto component = s.models->Entities().Component(token.entity, type);
    if (!component.call.returned || !component.object || !Alive(token))
        return {};
    const auto model = s.models->Models().Read(static_cast<CharacterModelComponent*>(component.object));
    if (!Alive(token) || !model.changing.read.returned || model.changing.value || !model.animator.read.returned ||
        !model.animator.value)
        return {};
    const auto initialized = s.profile_inputs.AnimatorInitialized(model.animator.value);
    if (!initialized.read.returned || !initialized.value || !Alive(token))
        return {};
    const auto controller = s.animation.Controller(model.animator.value);
    if (!controller.call.returned || !controller.object || !Alive(token))
        return {};
    return ActorAnimatorView{component.object, model.animator.value, controller.object};
}
void* PresentationContext::ReadEventReceiver(EntityToken token, GameWorld* world) const {
    auto& s = *storage_->state;
    if (!world || !Alive(token))
        return nullptr;
    const auto entity = s.models->Entities().Read(token.entity);
    if (!Alive(token) || !entity.owner_world.read.returned || entity.owner_world.value != world ||
        !entity.loaded.read.returned || !entity.loaded.value)
        return nullptr;
    s.EventType();
    if (!Alive(token))
        return nullptr;
    const auto component = s.models->Entities().Component(token.entity, s.event_type);
    if (!Alive(token) || !component.call.returned || !component.object)
        return nullptr;
    const auto receiver = AnimationEvents(s.bindings.events).Consumer(component.object);
    return Alive(token) && receiver.call.returned ? receiver.object : nullptr;
}
void* PresentationContext::NpcMotionComponent(EntityToken token, GameWorld* world) const {
    auto& s = *storage_->state;
    if (!Alive(token))
        throw std::runtime_error("selected character is retiring");
    const auto& entities = s.models->Entities();
    const auto state = entities.Read(token.entity);
    if (!Alive(token))
        throw std::runtime_error("selected character ended during query");
    if (!state.owner_world.read.returned || state.owner_world.value != world || !state.loaded.read.returned ||
        !state.loaded.value)
        throw std::runtime_error("selected character is not loaded in the current world");
    const auto type = s.ComponentType(s.style_type, detail::ActorComponent::FreeStyle);
    if (!Alive(token))
        throw std::runtime_error("selected character ended during query");
    const auto component = entities.Component(token.entity, type);
    if (!component.call.returned || !component.object || !Alive(token))
        throw std::runtime_error("own FreeStyle component unavailable");
    return component.object;
}
std::optional<MovementGeometry> PresentationContext::ReadMovementGeometry(EntityToken token, GameWorld* world) const {
    auto& s = *storage_->state;
    if (!s.metadata || s.closing)
        throw std::logic_error("movement geometry context unavailable");
    if (!Alive(token))
        throw std::runtime_error("movement geometry entity ended");
    const auto state = s.models->Entities().Read(token.entity);
    if (!state.owner_world.read.returned || state.owner_world.value != world || !Alive(token))
        throw std::runtime_error("movement geometry world changed");
    const auto type = s.ComponentType(s.character_data_type, detail::ActorComponent::CharacterData);
    const auto component = s.models->Entities().Component(token.entity, type);
    if (!component.call.returned || !Alive(token))
        throw std::runtime_error("movement geometry component unread");
    if (!component.object)
        return {};
    if (!s.movement_geometry)
        s.movement_geometry = detail::ResolveActorMovementGeometry(*s.metadata);
    const auto value = s.movement_geometry->Read(component.object);
    if (!value.read.returned || !Alive(token))
        throw std::runtime_error("movement geometry values unread");
    return value.value;
}
std::unique_ptr<ActorTiming> PresentationContext::CreateActorTiming(EntityToken token, GameWorld* world) const {
    const auto& s = *storage_->state;
    if (!s.actor_timing || s.closing)
        throw std::runtime_error("actor timing bindings unavailable");
    return s.actor_timing->Create(token, world);
}
std::unique_ptr<ActorBgmSync> PresentationContext::CreateActorBgmSync(EntityToken token, GameWorld* world) const {
    auto& s = *storage_->state;
    if (!s.actor_bgm || s.closing)
        throw std::runtime_error("actor BGM sync bindings unavailable");
    return s.actor_bgm->Create(token, world);
}
std::unique_ptr<ActorRendering> PresentationContext::CreateActorRendering(EntityToken token, GameWorld* world) const {
    auto& s = *storage_->state;
    if (!s.actor_rendering || s.closing)
        throw std::runtime_error("actor rendering bindings unavailable");
    return s.actor_rendering->Create(token, world);
}
std::shared_ptr<EffectLayouts> PresentationContext::CreateEffectLayouts() const {
    auto& s = *storage_->state;
    if (s.closing || !s.effect_layouts)
        throw std::runtime_error("effect layout bindings unavailable");
    return s.effect_layouts;
}
std::unique_ptr<ActorExpressionProfile> PresentationContext::CreateExpressionProfile() const {
    const auto& s = *storage_->state;
    return !s.closing && s.bindings.expression_profiles ? s.bindings.expression_profiles() : nullptr;
}
std::optional<EffectRequestServices> PresentationContext::Effects() const {
    const auto s = storage_->state;
    if (!s->effect_access)
        return {};
    return EffectRequestServices{
        s->bindings.references,
        *s->effect_access,
        s->completion,
        [s] { return s->effect_inputs->Manager(); },
        [s](void* input, void* target, void* callback) { return s->effect_inputs->Configure(input, target, callback); },
        s->trace,
        [s](EffectReference ref, void* entity) {
            if (s->isolation)
                s->isolation->RememberRequest(ref, static_cast<GameEntity*>(entity));
        },
        [s](EffectReference ref) {
            if (s->isolation)
                s->isolation->RetireRequest(ref);
        },
        [s](EntityToken entity, const std::string& state, const std::vector<EffectRemovalSource>& sources) {
            return s->ExitEvents(entity, state, sources);
        },
        [s](void* parameters, void* caster, void* callback, const SpatialEffectOptions& options) {
            return s->effect_inputs->ConfigureSpatial(parameters, caster, callback, options);
        },
        [s](void* parameters, void* caster, void* target, void* callback, const ImpactEffectOptions& options) {
            return s->effect_inputs->ConfigureImpact(parameters, caster, target, callback, options);
        },
        [s](void* parameters, void* caster, void* target, void* callback, const HitEffectPlacement& placement) {
            auto& control = s->HitEffects();
            auto out = s->effect_inputs->ConfigureHitReferences(parameters, caster, target, callback);
            if (out.target.returned && out.completion.returned)
                out.target = control.Configure(parameters, placement);
            return out;
        },
        [s](EffectReference ref, void* effect, Position3 direction) {
            return s->HitEffects().Loaded(ref, effect, direction);
        },
        [s](void* manager, EffectReference ref, const HitEffectPlacement& placement) {
            return s->HitEffects().Update(manager, ref, placement);
        },
        [s](EffectReference ref, EffectMutexKind kind) { return s->HitEffects().Replay(ref, kind); },
        [s](void* caster, void* target, void* path, const EffectMutexRule& rule, float delay,
            const std::vector<EffectReference>& candidates) {
            const auto manager = s->effect_inputs->Manager();
            if (!manager.call.returned || !manager.object)
                throw std::runtime_error("effect mutex manager unavailable");
            return s->HitEffects().Mutex(manager.object, caster, target, path, rule, delay, candidates);
        },
        [s](const std::string& path) {
            if (!s->effect_catalog)
                s->effect_catalog =
                    std::make_unique<OfficialCatalog>(*s->metadata, *s->metadata, s->objects, s->bindings.references,
                                                      s->resources.Arrays(), s->resources.Components());
            return s->effect_catalog->ReadHitEffectRules(path);
        },
        [s](EffectReference ref, void* caster, void* path) { return s->HitEffects().Matches(ref, caster, path); },
        [s](void* parameters, bool enabled) { return s->effect_inputs->ConfigureReplay(parameters, enabled); }};
}
std::shared_ptr<const PresentationEffects> PresentationContext::EffectServices() const {
    auto services = Effects();
    if (!services)
        return {};
    const auto s = storage_->state;
    EffectControlServices control;
    control.progress = [s](EffectReference ref, float value, float duration) {
        return s->EffectControls().SetProgress(ref, value, duration);
    };
    control.animator = [s](EffectReference ref, int hash, float duration, bool restart) {
        return s->EffectControls().SetAnimatorState(ref, hash, duration, restart);
    };
    control.named_animator = [s](EffectReference ref, const std::string& name, float duration, bool restart) {
        return s->EffectControls().SetAnimatorState(ref, name, duration, restart);
    };
    EffectActionServices actions;
    actions.trigger = [s](EffectReference ref, const std::string& name, bool reset) {
        return s->EffectOperations().Trigger(ref, name, reset);
    };
    actions.remove = [s](void* manager, EffectReference ref, const EffectRemovalOptions& options) {
        return s->EffectOperations().Remove(manager, ref, options);
    };
    actions.parameter = [s](EffectReference ref, const EffectAnimatorParameter& value) {
        return s->EffectParameters().Set(ref, value);
    };
    return std::make_shared<PresentationEffects>(
        std::move(*services), std::move(control),
        [s](void* parameters, void* caster, void* target, void* callback, const EntityEffectOptions& options) {
            return s->effect_inputs->ConfigureEntity(parameters, caster, target, callback, options);
        },
        std::move(actions));
}
std::unique_ptr<EffectEntityFollow> PresentationContext::CreateEffectEntityFollow() const {
    const auto s = storage_->state;
    if (!s->metadata || s->closing)
        throw std::logic_error("presentation effects are not prepared or are closed");
    auto& metadata = *s->metadata;
    auto follow = detail::ResolveEffectFollowBindings(metadata);
    if (!s->effect_access) {
        follow.methods = {};
        follow.methods.binding_errors.push_back("effect request access unavailable");
    }
    for (const auto& error : follow.methods.binding_errors)
        s->Log("effect follow binding: " + error);
    for (const auto& error : follow.list.binding_errors)
        s->Log("effect follow list: " + error);
    return std::make_unique<EffectEntityFollow>(s->effect_access.value_or(EffectAccess(EffectAccessMethods{})),
                                                std::move(follow.methods), follow.fields, s->bindings.references,
                                                s->objects, s->resources.Arrays(),
                                                ManagedReferenceList(std::move(follow.list)), follow.motion);
}
std::unique_ptr<OwnedTimeline> PresentationContext::CreateTimeline(EntityToken token, GameWorld* world) const {
    const auto s = storage_->state;
    if (!s->isolation)
        throw std::logic_error("Timeline playback requires presentation isolation");
    return s->isolation->CreateTimeline({token, world});
}
std::unique_ptr<OwnedSoundRequest> PresentationContext::StartSound(EntityToken token, GameWorld* world,
                                                                   const std::string& event) const {
    return storage_->state->audio->Start(token, world, event);
}
void PresentationContext::SetActorAudio(EntityToken token, GameWorld* world, std::vector<ActorAudioEvent> events,
                                        unsigned rate) {
    storage_->state->audio->Set(token, world, std::move(events), rate);
}
void PresentationContext::SetActorAudioRate(EntityToken token, GameWorld* world, unsigned rate) {
    storage_->state->audio->SetRate(token, world, rate);
}
void PresentationContext::ClearActorAudio(EntityToken token, GameWorld* world) {
    storage_->state->audio->Clear(token, world);
}
std::string PresentationContext::ReadVoiceEvent(EntityToken token, GameWorld* world, std::uint32_t avatar,
                                                VoiceCue cue) const {
    auto& s = *storage_->state;
    auto event = s.audio->ReadVoiceEvent(token, world, avatar, cue);
    if (event.empty())
        return event;
    if (const auto skin = s.skins->Find(token.entity, world))
        event = skin->SelectSound(event);
    return s.audio->VoiceExists(event) ? event : std::string{};
}
std::optional<VoiceCue> PresentationContext::ReadReadyVoiceCue(std::int32_t type) const {
    return storage_->state->audio->ReadReadyVoiceCue(type);
}
std::vector<std::string> PresentationContext::ReadActorEventFiles(EntityToken token, GameWorld* world) const {
    auto& s = *storage_->state;
    if (!world || !Alive(token) || s.owner.OwnedToken(token.entity).generation != token.generation)
        throw std::invalid_argument("event files require this client's owned actor");
    auto* receiver = ReadEventReceiver(token, world);
    if (!receiver)
        throw std::runtime_error("actor event consumer unavailable");
    detail::TempRootScope pins(s.roots, s.pending_root_releases, 2);
    pins.Keep(receiver, "actor event file retention failed");
    const auto input = ReadProfileEventArrays(receiver, s.bindings.profile_events);
    if (!input.paths.call.returned)
        throw std::runtime_error("adopted actor event files unreadable");
    if (!input.paths.object)
        return {};
    pins.Keep(input.paths.object, "actor event file retention failed");
    const auto count = s.resources.Arrays().Length(input.paths.object);
    if (!count.read.returned || count.value < 0)
        throw std::runtime_error("actor event file count unavailable");
    std::vector<std::string> result;
    result.reserve(static_cast<std::size_t>(count.value));
    for (int i = 0; i < count.value; ++i) {
        const auto item = s.resources.Arrays().Get(input.paths.object, i);
        if (!item.call.returned)
            throw std::runtime_error("actor event file item unavailable");
        if (!item.object)
            continue;
        const auto text = s.resources.Components().ReadText(item.object);
        if (!text.read.returned)
            throw std::runtime_error("actor event file text unavailable");
        result.push_back(text.utf8);
    }
    return result;
}
std::shared_ptr<OwnedMovementHost> PresentationContext::AcquireMovementHost(EntityToken token, GameWorld* world) const {
    const auto s = storage_->state;
    if (!s->metadata || s->closing)
        throw std::logic_error("movement context unavailable");
    const auto model = s->MovementModel(token, world);
    if (!model.animator)
        throw std::runtime_error("movement requires this client's current owned model");
    if (!s->movement_hosts)
        s->movement_hosts = std::make_unique<detail::MovementHostFactory>(*s->metadata, s->bindings.references,
                                                                          s->resources.Arrays(), s->trace);
    const auto current = [s, token, world, model] {
        const auto now = s->MovementModel(token, world);
        return now.component == model.component && now.animator == model.animator && now.controller == model.controller;
    };
    return s->movement_hosts->Acquire(token, model.animator, current, [token] { return Alive(token); });
}
ProjectileLaunch PresentationContext::CaptureProjectileTarget(EntityToken token, GameWorld* world) const {
    const auto s = storage_->state;
    const auto read = [s, token, world]() -> std::pair<void*, void*> {
        const auto live = [&] {
            return world && !s->closing && Alive(token) && !TrackedEntities().IsRetiring(token) &&
                   s->owner.OwnedToken(token.entity).generation == token.generation;
        };
        if (!live())
            return {};
        const auto entity = s->models->Entities().Read(token.entity);
        if (!live() || !entity.owner_world.read.returned || entity.owner_world.value != world ||
            !entity.loaded.read.returned || !entity.loaded.value)
            return {};
        const auto type = s->ComponentType(s->model_type, detail::ActorComponent::Model);
        if (!live())
            return {};
        const auto model = s->models->Entities().Component(token.entity, type);
        if (!live() || !model.call.returned || !model.object)
            return {};
        const auto art = s->models->Models().Art(static_cast<CharacterModelComponent*>(model.object));
        return live() && art.read.returned && art.value ? std::make_pair(model.object, art.value)
                                                        : std::pair<void*, void*>{};
    };
    const auto model = read();
    if (!model.first)
        throw std::runtime_error("projectile target requires this client's current owned model");
    ProjectileLaunch out;
    out.target = {token, world};
    out.retained_inputs = {model.first, model.second};
    out.target_current = [read, model] { return read() == model; };
    return out;
}
std::unique_ptr<OwnedProjectileGroup>
PresentationContext::CreateProjectiles(EntityToken token, GameWorld* world,
                                       std::function<void(const ProjectileArrival&)> arrival) const {
    const auto s = storage_->state;
    if (!s->metadata || s->closing)
        throw std::logic_error("projectile context unavailable");
    auto owner = CaptureProjectileTarget(token, world);
    ProjectileGroupServices services;
    services.methods = s->metadata;
    services.metadata = s->metadata;
    services.objects = &s->objects;
    services.fields = [s](const char* ns, const char* type) { return s->metadata->ReadFields(ns, type); };
    services.references = s->bindings.references;
    services.arrays = s->bindings.arrays;
    services.lifecycle = &TrackedEntities();
    services.effects = EffectServices();
    services.owner_current = std::move(owner.target_current);
    services.retained_inputs = std::move(owner.retained_inputs);
    services.arrival = std::move(arrival);
    services.trace = s->trace;
    auto group = std::make_unique<OwnedProjectileGroup>(std::move(services), EntityOrigin{token, world});
    if (auto skin = s->Skin(token.entity, world))
        group->SetResourceTransform([skin](const auto& path) { return skin->MapResource(path); });
    return group;
}
std::unique_ptr<OwnedMovementRequest> PresentationContext::StartMovement(EntityToken token, GameWorld* world,
                                                                         const std::string& state,
                                                                         AnimationMovePlan plan) const {
    const auto s = storage_->state;
    if (!s->metadata || s->closing)
        throw std::logic_error("movement context unavailable");
    if (state.empty() || state.find('\0') != std::string::npos)
        throw std::invalid_argument("movement animation state is empty or contains NUL");
    const auto source = [s, token, world] { return s->MovementModel(token, world); };
    if (!s->movements) {
        MovementRequestServices value;
        value.data = ResolveAnimationMoveData(*s->metadata);
        if (!s->movement_access)
            s->movement_access = ResolveAnimationMovementAccess(*s->metadata);
        value.access = *s->movement_access;
        value.update = ResolveAnimationMovementUpdate(*s->metadata);
        value.lifecycle = &TrackedEntities();
        s->movements = std::move(value);
    }
    const auto model = source();
    if (!model.animator)
        throw std::runtime_error("movement requires this client's current owned model");
    detail::TempRootScope pins(s->roots, s->handles, 5);
    pins.Keep(token.entity, "movement preparation retention failed");
    pins.Keep(model.component, "movement preparation retention failed");
    pins.Keep(model.animator, "movement preparation retention failed");
    pins.Keep(model.controller, "movement preparation retention failed");
    const auto current = [source, model] {
        const auto now = source();
        return now.component == model.component && now.animator == model.animator && now.controller == model.controller;
    };
    if (!current())
        throw std::runtime_error("movement model changed during preparation");
    const auto name = s->objects.NewStringUtf8(state.c_str());
    if (!name.call.returned || !name.object)
        throw std::runtime_error("movement state name allocation failed");
    pins.Keep(name.object, "movement preparation retention failed");
    if (!current())
        throw std::runtime_error("movement model changed during preparation");
    const auto key = s->animation.StateHash(name.object);
    const auto member = key.read.returned ? s->animation.HasState(model.animator, 0, key.value) : Observed<bool>{};
    if (!key.read.returned || !member.read.returned || !member.value)
        throw std::runtime_error("movement state is absent from the owned Animator base layer");
    if (!current())
        throw std::runtime_error("movement model changed during preparation");
    const auto origin = s->placement.ReadEntity(token.entity);
    if (!origin.ready)
        throw std::runtime_error("movement origin unavailable: " + origin.error);
    plan.origin = origin.position;
    plan.animation_key = key.value;
    auto services = *s->movements;
    services.model_objects = {model.component, model.animator, model.controller};
    services.current = current;
    services.alive = [token] { return Alive(token); };
    services.host = AcquireMovementHost(token, world);
    if (!services.host->Status().prepared)
        throw std::runtime_error(services.host->Status().error);
    services.origin = [s, token] {
        const auto pose = s->placement.ReadEntity(token.entity);
        if (!pose.ready)
            throw std::runtime_error("movement origin unavailable: " + pose.error);
        return pose.position;
    };
    auto* component = services.host->Component();
    auto request = std::make_unique<OwnedMovementRequest>(std::move(services), token, component);
    request->Start(plan);
    return request;
}
std::unique_ptr<OwnedMovementRequest> PresentationContext::StartPosition(EntityToken token, GameWorld* world,
                                                                         Position3 position) const {
    const auto s = storage_->state;
    if (!s->metadata || s->closing)
        throw std::logic_error("movement context unavailable");
    const auto model = s->MovementModel(token, world);
    if (!model.animator)
        throw std::runtime_error("positioning requires this client's current owned model");
    MovementRequestServices services;
    services.data.references = s->bindings.references;
    if (!s->movement_access)
        s->movement_access = ResolveAnimationMovementAccess(*s->metadata);
    services.access = *s->movement_access;
    services.lifecycle = &TrackedEntities();
    services.model_objects = {model.component, model.animator, model.controller};
    services.alive = [token] { return Alive(token); };
    services.current = [s, token, world, model] {
        const auto now = s->MovementModel(token, world);
        return now.component == model.component && now.animator == model.animator && now.controller == model.controller;
    };
    auto host = AcquireMovementHost(token, world);
    if (!host->Status().prepared)
        throw std::runtime_error(host->Status().error);
    services.host = host;
    try {
        auto request = std::make_unique<OwnedMovementRequest>(std::move(services), token, host->Component());
        request->StartPosition(position);
        return request;
    } catch (...) {
        host->Close();
        throw;
    }
}
TextResult PresentationContext::ReadEffectTriggerPath(const EffectTriggerExecution& trigger) const {
    auto& s = *storage_->state;
    if (!s.metadata)
        throw std::logic_error("effect source reading requires prepared metadata");
    if (!s.effect_sources)
        s.effect_sources = std::make_unique<EffectTriggerSource>(detail::ReadTriggerEffectFields(*s.metadata),
                                                                 s.bindings.references, s.resources.Components());
    return s.effect_sources->Path(trigger);
}
std::unique_ptr<EffectSubmissions>
PresentationContext::CreateEffectObserver(std::function<void(const EffectSubmission&)> before,
                                          std::function<void(const EffectSubmission&, bool)> after) const {
    const auto s = storage_->state;
    if (!s->metadata || !s->isolation)
        throw std::logic_error("effect observation requires a prepared isolation context");
    return std::make_unique<EffectSubmissions>(
        *s->metadata, s->bindings.references,
        [s](const char* ns, const char* type) { return s->metadata->ReadFields(ns, type); },
        [s](GameEntity* entity) { return s->isolation->Source(entity); }, std::move(before), std::move(after),
        s->trace);
}
CallResult PresentationContext::FaceEntity(EntityToken token, GameWorld* world, Position3 target, float ratio,
                                           float offset, float duration) const {
    const auto s = storage_->state;
    if (!std::isfinite(target.x) || !std::isfinite(target.y) || !std::isfinite(target.z) || !std::isfinite(ratio) ||
        !std::isfinite(offset) || !std::isfinite(duration))
        throw std::invalid_argument("facing inputs must be finite");
    const auto current_transform = [s, token, world]() -> void* {
        const auto owned = [&] {
            return !s->closing && world && Alive(token) && !TrackedEntities().IsRetiring(token) &&
                   s->owner.OwnedToken(token.entity).generation == token.generation;
        };
        if (!owned())
            return nullptr;
        const auto actor = s->models->Entities().Read(token.entity);
        if (!owned() || !actor.owner_world.read.returned || actor.owner_world.value != world)
            return nullptr;
        auto* type = s->ComponentType(s->transform_type, detail::ActorComponent::Transform);
        if (!owned())
            return nullptr;
        const auto transform = s->models->Entities().Component(token.entity, type);
        return transform.call.returned && owned() ? transform.object : nullptr;
    };
    auto* transform = current_transform();
    if (!transform)
        throw std::runtime_error("facing requires this client's current owned transform");
    detail::TempRootScope pins(s->roots, s->handles, 3);
    pins.Keep(token.entity, "facing input retention failed");
    pins.Keep(world, "facing input retention failed");
    pins.Keep(transform, "facing input retention failed");
    const ActorControl control(s->bindings.actor_control);
    const auto current = control.Yaw(transform);
    const auto pose = s->placement.ReadEntity(token.entity);
    if (!current.read.returned || !std::isfinite(current.value) || !pose.ready)
        throw std::runtime_error("facing origin unreadable");
    const float requested = ResolveFacingYaw(pose.position, target, current.value, ratio, offset);
    if (current_transform() != transform)
        throw std::runtime_error("facing owner or transform changed during preparation");
    return control.Turn(transform, requested, duration);
}
std::unique_ptr<AnimationEventConstruction> PresentationContext::CreateEventConstructionObserver(
    std::function<void(const AnimationEventSource&)> before,
    std::function<void(const AnimationEventSource&, const AnimationTaskConstruction&)> tasks,
    std::function<void(const AnimationEventSource&, bool)> after) const {
    const auto s = storage_->state;
    if (!s->metadata || !s->isolation)
        throw std::logic_error("event observation requires a prepared isolation context");
    return std::make_unique<AnimationEventConstruction>(
        *s->metadata, s->bindings.references, [s](GameEntity* entity) { return s->isolation->Source(entity); },
        std::move(before), std::move(tasks), std::move(after), s->trace);
}
AnimationEventDefinitions PresentationContext::ReadEventDefinitions(const AnimationEventSource& source) const {
    const auto s = storage_->state;
    if (!s->metadata)
        throw std::logic_error("event definitions require prepared metadata");
    return ReadAnimationEventDefinitions(source, *s->metadata, s->bindings.references, s->resources.Arrays(),
                                         s->resources.Components());
}
std::unique_ptr<AnimationSequenceExecutions>
PresentationContext::CreateSequenceObserver(std::function<void(const AnimationSequenceObservation&)> observe) const {
    const auto s = storage_->state;
    if (!s->metadata || !s->isolation)
        throw std::logic_error("sequence observation requires a prepared isolation context");
    return std::make_unique<AnimationSequenceExecutions>(
        *s->metadata, *s->metadata, s->bindings.references,
        [s](const char* ns, const char* type) { return s->metadata->ReadFields(ns, type); },
        [s](GameEntity* entity) { return s->isolation->Source(entity); }, std::move(observe), s->trace);
}
std::unique_ptr<AnimationEventPolicy> PresentationContext::CreateAnimationPolicy(AnimationTaskPolicy policy) const {
    const auto s = storage_->state;
    if (!s->metadata)
        throw std::logic_error("animation policy requires a prepared runtime context");
    auto disabled = detail::DisabledOwnedAnimationTasks(policy, s->isolation_policy);
    std::vector<SelfPerformerRule> performers;
    if (policy.constrain_head_look_to_owner)
        performers.push_back(detail::HeadLookPerformerRule());
    auto& metadata = *s->metadata;
    auto result = std::make_unique<AnimationEventPolicy>(
        metadata, metadata, metadata, metadata,
        [s](const char* ns, const char* type) { return s->metadata->ReadFields(ns, type); }, s->bindings.references,
        [s](GameEntity* entity) { return s->owner.Owns(entity); }, s->trace, std::move(disabled),
        std::move(performers));
    result->SetStringTransform([s](GameEntity* entity, AnimationStringKind kind, const std::string& original) {
        if (kind == AnimationStringKind::AnimationSound)
            try {
                s->audio->Refresh(entity);
            } catch (const std::exception& e) {
                s->Log(e.what());
            }
        const auto skin = s->Skin(entity);
        if (!skin)
            return AnimationStringEdit{};
        auto value = kind == AnimationStringKind::AnimationSound
                         ? std::optional<std::string>(skin->SelectSound(original))
                         : skin->MapResource(original);
        return AnimationStringEdit{!value || *value != original, std::move(value)};
    });
    return result;
}
} // namespace hksr::api
