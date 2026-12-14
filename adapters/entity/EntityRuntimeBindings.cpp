#include "EntityRuntimeBindings.hpp"
#include "ExplorationControllerBindings.hpp"
#include "../../src/managed/ReflectionFieldMethods.hpp"
#include <hksr/entity/EntityCreationSession.hpp>
#include <hksr/managed/GenericFactory.hpp>
#include <hksr/managed/ManagedArrays.hpp>
#include <hksr/managed/ManagedRoots.hpp>
#include <hksr/native/MetadataReader.hpp>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace hksr::api {
Method ResolveStoryActorFactory(MethodResolver& m) {
    return m.Resolve("RPG.GameCore", "EntityManagerExtension", "ClientCreateStoryNPCEntity", "RPG.GameCore.GameEntity",
                     {"RPG.GameCore.EntityManager", "RPG.GameCore.NPCSubType", "System.String", "System.String",
                      "System.String", "System.String", "RPG.GameCore.StoryCharacterRow", "System.String",
                      "System.String", "System.String[]", "System.Boolean", "System.Action<RPG.GameCore.GameEntity>"},
                     MethodKind::Static);
}

Method ResolvePartnerFactory(MethodResolver& m) {
    return m.Resolve("RPG.GameCore", "EntityManagerExtension", "CreatePartner", "RPG.GameCore.GameEntity",
                     {"RPG.GameCore.EntityManager", "RPG.GameCore.GameEntity", "System.String", "System.String"},
                     MethodKind::Static);
}

namespace detail {
struct ExplorationCarrierLease::State {
    ExplorationControllerLease controller;
    ManagedRoots roots;
    RuntimeMetadata* metadata = nullptr;
    void* model = nullptr;
    ManagedRootId model_root = 0;
    Method unload_model;
    void* audio_surface = nullptr;
    ManagedRootId audio_root = 0;
    void* shoes_field = nullptr;
    ManagedRootId shoes_field_root = 0;
    Method set_shoes_field;
    Method set_shoes_switch;
    bool unloaded = false;

    explicit State(ReferenceMethods refs) : controller(refs), roots(refs) {}
};

ExplorationCarrierLease::ExplorationCarrierLease() = default;
ExplorationCarrierLease::~ExplorationCarrierLease() = default;

void ExplorationCarrierLease::UnloadModelBeforeRetirement() {
    if (!state_ || state_->unloaded || !state_->model || !state_->unload_model.code)
        return;
    state_->unloaded = true;
    native::CallVoid(state_->unload_model, state_->model);
}

bool ExplorationCarrierLease::SetShoesType(std::string_view shoes_type) {
    if (!state_ || state_->unloaded || !state_->metadata || !state_->audio_surface || !state_->shoes_field ||
        !state_->set_shoes_field.code || !state_->set_shoes_switch.code)
        return false;
    if (shoes_type.empty() || shoes_type.find('\0') != std::string_view::npos)
        return false;
    const std::string value(shoes_type);
    const auto managed = state_->metadata->NewStringUtf8(value.c_str());
    if (!managed.call.returned || !managed.object)
        return false;
    const auto str_root = state_->roots.Keep(managed.object);
    struct TempRelease {
        ManagedRoots& roots;
        ManagedRootId id;
        ~TempRelease() {
            if (id && roots.Release(id).complete)
                roots.Forget(id);
        }
    } release{state_->roots, str_root};
    if (!state_->roots.Status(str_root).ready)
        return false;
    if (!native::CallVoid(state_->set_shoes_field, state_->shoes_field, state_->audio_surface, managed.object)
             .returned)
        return false;
    return native::CallVoid(state_->set_shoes_switch, state_->audio_surface, managed.object).returned;
}

bool ExplorationCarrierLease::Close() {
    if (!state_)
        return true;
    bool ok = state_->controller.Close(false);
    auto release_root = [&](ManagedRootId& id, void*& ptr) {
        if (!id)
            return;
        if (state_->roots.Release(id).complete) {
            state_->roots.Forget(id);
            id = 0;
            ptr = nullptr;
        } else {
            ok = false;
        }
    };
    release_root(state_->model_root, state_->model);
    release_root(state_->audio_root, state_->audio_surface);
    release_root(state_->shoes_field_root, state_->shoes_field);
    return ok;
}

namespace {
struct ArchetypeSpec {
    int body_size;
    const char* family;
    VisualActorCapsule default_capsule;
};

ArchetypeSpec ResolveArchetypeSpec(ExplorationArchetype archetype) {
    switch (archetype) {
    case ExplorationArchetype::Male:
        return {0, "Male", {{0.f, 0.90f, 0.f}, 0.25f, 1.80f}};
    case ExplorationArchetype::Lady:
        return {1, "Lady", {{0.f, 0.84f, 0.f}, 0.24f, 1.68f}};
    case ExplorationArchetype::Lad:
        return {2, "Lad", {{0.f, 0.86f, 0.f}, 0.24f, 1.72f}};
    case ExplorationArchetype::Miss:
        return {3, "Miss", {{0.f, 0.78f, 0.f}, 0.23f, 1.56f}};
    case ExplorationArchetype::Maid:
        return {4, "Maid", {{0.f, 0.80f, 0.f}, 0.23f, 1.60f}};
    case ExplorationArchetype::Boy:
        return {5, "Boy", {{0.f, 0.78f, 0.f}, 0.23f, 1.56f}};
    case ExplorationArchetype::Girl:
        return {6, "Girl", {{0.f, 0.52f, 0.f}, 0.22f, 1.05f}};
    case ExplorationArchetype::Kid:
        return {7, "Kid", {{0.f, 0.48f, 0.f}, 0.20f, 0.96f}};
    }
    throw std::invalid_argument("unsupported exploration carrier archetype");
}

std::size_t RequireFieldOffset(RuntimeMetadata& m, const char* ns, const char* type, const char* name,
                               bool inherited = true) {
    for (const auto& f : m.ReadFields(ns, type, inherited))
        if (f.name == name && f.offset >= 16)
            return f.offset;
    throw std::runtime_error(std::string("field unavailable: ") + ns + "." + type + "." + name);
}

void RollbackFailedCarrierEntity(RuntimeMetadata& m, GameWorld* world, GameEntity* entity, void* model,
                                 bool model_attached) noexcept {
    if (!entity || !world)
        return;
    try {
        const auto tickable =
            m.Resolve("RPG.GameCore", "GameEntity", "set_Tickable", "System.Void", {"System.Boolean"});
        native::CallVoid(tickable, entity, false);
    } catch (...) {
    }
    if (model && model_attached) {
        try {
            const auto unload = m.Resolve("RPG.GameCore", "CharacterModelComponent", "UnloadModel", "System.Void", {});
            native::CallVoid(unload, model);
        } catch (...) {
        }
    }
    try {
        const auto kill_now =
            m.Resolve("RPG.GameCore", "GameEntity", "set_KillImmediately", "System.Void", {"System.Boolean"});
        native::CallVoid(kill_now, entity, true);
    } catch (...) {
    }
    try {
        const auto die = m.Resolve("RPG.GameCore", "GameWorld", "MakeEntityDie", "System.Void",
                                   {"RPG.GameCore.GameEntity", "RPG.GameCore.GameEntity"});
        native::CallVoid(die, world, entity, static_cast<GameEntity*>(nullptr));
    } catch (...) {
    }
    try {
        const auto defer_destroy = m.Resolve("RPG.GameCore", "GameWorld", "MakeDeferDeleteEntityDestroy", "System.Void",
                                             {"RPG.GameCore.BattleInstance", "RPG.GameCore.GameEntity"});
        native::CallVoid(defer_destroy, world, static_cast<void*>(nullptr), entity);
    } catch (...) {
    }
}
} // namespace

CreateEntityResult CreateVisualActor(RuntimeMetadata& m, ReferenceMethods refs, const VisualActorCreateInput& input,
                                     std::unique_ptr<ExplorationCarrierLease>& carrier) {
    constexpr auto core = "RPG.GameCore";
    constexpr auto client = "RPG.Client";
    constexpr auto unity = "UnityEngine";
    auto require = [](CallResult call, const char* operation) {
        if (!call.returned)
            throw std::runtime_error(std::string(operation) + " failed, exception=" +
                                     std::to_string(call.exception));
    };

    const auto create = m.Resolve(core, "GameWorld", "CreateEmptyEntityClientOnly", "RPG.GameCore.GameEntity",
                                  {"RPG.GameCore.TeamType", "RPG.GameCore.EntityType"});
    const auto tickable = m.Resolve(core, "GameEntity", "set_Tickable", "System.Void", {"System.Boolean"});
    const auto init_transform = m.Resolve(core, "TransformComponent", "InitComponent", "System.Void", {});
    const auto post_transform =
        m.Resolve(core, "TransformComponent", "PostInitComponent", "System.Void", {"RPG.GameCore.EntityType"});
    const auto place = m.Resolve(core, "TransformComponent", "ForceSetTransform", "System.Void",
                                 {"UnityEngine.Vector3", "UnityEngine.Quaternion"});
    const auto init_model = m.Resolve(
        core, "CharacterModelComponent", "InitComponentWithModel", "System.Void",
        {"UnityEngine.GameObject", "System.Boolean", "RPG.GameCore.JsonConfig", "System.Boolean", "System.Boolean",
         "GDKHHPPIFBC", "RPG.GameCore.GameEntity", "RPG.GameCore.AdventureCharacterFloatingConfig", "LJLDEDPLHIL"});
    const auto unload_model = m.Resolve(core, "CharacterModelComponent", "UnloadModel", "System.Void", {});
    const auto active = m.Resolve(unity, "GameObject", "SetActive", "System.Void", {"System.Boolean"});

    const auto factories = ResolveGenericFactoryMethods(m);
    const ManagedArrays arrays(ResolveArrayMethods(m));
    ManagedRoots roots(refs);
    std::vector<ManagedRootId> handles;
    const auto keep = [&](ObjectResult value) {
        require(value.call, "visual actor managed input");
        if (!value.object)
            throw std::runtime_error("visual actor managed input missing");
        const auto handle = roots.Keep(value.object);
        handles.push_back(handle);
        if (!roots.Status(handle).ready)
            throw std::runtime_error("visual actor managed input retention failed");
        return value.object;
    };
    const auto keep_ptr = [&](void* object, const char* label) {
        if (!object)
            throw std::runtime_error(std::string(label) + " missing");
        const auto handle = roots.Keep(object);
        handles.push_back(handle);
        if (!roots.Status(handle).ready)
            throw std::runtime_error(std::string(label) + " retention failed");
        return object;
    };
    const auto cleanup_handles = [&] {
        for (auto handle : handles)
            roots.Release(handle);
    };

    auto lease = std::make_unique<ExplorationCarrierLease>();
    lease->state_ = std::make_unique<ExplorationCarrierLease::State>(refs);
    GameEntity* created_entity = nullptr;
    void* created_model = nullptr;
    void* created_shell = nullptr;
    void* art_tr_for_rollback = nullptr;
    void* staging_tr_for_rollback = nullptr;
    Method tr_set_parent_rb{};
    Method obj_destroy_rb{};
    bool model_attached = false;
    const auto report_optional = [&](const char* subsystem, const std::exception& e) {
        if (input.report_optional_error)
            input.report_optional_error(std::string(subsystem) + ": " + e.what());
    };

    try {
        auto* entity_type = keep(m.ManagedType(core, "GameEntity"));
        constexpr int team_npc = 4, story_character = 6;
        const auto add_entity_component = [&](GameEntity* entity, const char* type, const char* ns = "RPG.GameCore") {
            GenericFactory factory(factories, refs, m, arrays);
            if (!factory.Prepare(entity_type, "CreateComponent", keep(m.ManagedType(ns, type)))) {
                factory.Close();
                throw std::runtime_error(std::string(type) + " component factory: " + factory.Error());
            }
            const auto value = factory.Invoke(entity);
            factory.Close();
            return keep(value);
        };

        // Bare visual actor (without exploration carrier) — used only for static/alternate prefab previews.
        if (!input.exploration_carrier) {
            CreateEntityResult result;
            result.call = native::Call(create, &result.entity, input.world, team_npc, story_character);
            if (result.call.returned && result.entity) {
                created_entity = result.entity;
                require(native::CallVoid(tickable, result.entity, false), "suspend visual actor tick");
                auto* transform = add_entity_component(result.entity, "TransformComponent");
                require(native::CallVoid(init_transform, transform), "initialize visual actor transform");
                require(native::CallVoid(post_transform, transform, story_character),
                        "initialize visual actor transform type");
                auto* model = add_entity_component(result.entity, "CharacterModelComponent");
                created_model = model;
                void* absent = nullptr;
                if (!input.freestyle_character.empty() || !input.freestyle_config.empty()) {
                    const auto init_freestyle = m.Resolve(core, "FreeStyleComponent", "InitComponent", "System.Void",
                                                          {"System.String", "System.String", "RPG.Client.MockAnimator"});
                    auto* character = keep(m.NewStringUtf8(input.freestyle_character.c_str()));
                    auto* config = keep(m.NewStringUtf8(input.freestyle_config.c_str()));
                    auto* freestyle = add_entity_component(result.entity, "FreeStyleComponent");
                    require(native::CallVoid(init_freestyle, freestyle, character, config, absent),
                            "initialize visual actor FreeStyle");
                }
                if (input.before_model_attach)
                    input.before_model_attach(static_cast<CharacterModelComponent*>(model));
                require(native::CallVoid(init_model, model, input.model_root, false, absent, false, true, absent,
                                         absent, absent, absent),
                        "attach visual actor model");
                model_attached = true;
                require(native::CallVoid(active, input.staging_root, true), "activate visual actor staging parent");
                auto position = input.position;
                auto rotation = input.rotation;
                require(native::CallVoid(place, transform, &position, &rotation), "place visual actor");
                require(native::CallVoid(tickable, result.entity, true), "resume visual actor tick");
            }
            cleanup_handles();
            return result;
        }

        // ---- B1 Unified Exploration Carrier ----
        const auto& cfg_in = *input.exploration_carrier;
        const auto spec = ResolveArchetypeSpec(cfg_in.archetype);
        const std::string family = spec.family;
        // Leave FootScale at (1, 1, 1) when unspecified so native TriggerWalkingEffect delegates to
        // ClientOnlyCommonConfig.TryGetBodyFootScale(CharacterBodySize); explicit package values override it.
        const Position3 foot_scale = cfg_in.foot_scale.value_or(Position3{1.0f, 1.0f, 1.0f});
        const std::string shoes = cfg_in.shoes_type;

        // Reflection helpers for GC-barrier-safe reference field writes & Activator list instantiation.
        // Resolve FieldInfo accessors dynamically on the concrete runtime FieldInfo type (e.g. MonoField)
        // walking up to base FieldInfo, because GetValue/get_FieldType are abstract on FieldInfo.
        constexpr int kBindingFlagsAll = 0x3c; // Instance | Public | NonPublic | Static
        const auto get_field = ResolveReflectionFieldLookup(m);
        const auto activate =
            m.Resolve("System", "Activator", "CreateInstance", "System.Object", {"System.Type"}, MethodKind::Static);
        std::vector<std::pair<RuntimeType, ReflectionFieldAccessMethods>> field_access_cache;
        const auto field_access_for = [&](void* field_obj) -> const ReflectionFieldAccessMethods& {
            const auto concrete = m.ObjectType(field_obj);
            for (const auto& entry : field_access_cache)
                if (entry.first == concrete)
                    return entry.second;
            field_access_cache.emplace_back(concrete, ResolveReflectionFieldAccessMethods(m, field_obj));
            return field_access_cache.back().second;
        };
        const auto lookup_field = [&](const char* ns, const char* type_name, const char* field_name) -> void* {
            for (const auto& f : m.ReadFields(ns, type_name, true)) {
                if (f.name == field_name) {
                    auto* owner_type = keep(m.ManagedType(f.owner_namespace.c_str(), f.owner_name.c_str()));
                    auto* fname = keep(m.NewStringUtf8(field_name));
                    ObjectResult fi;
                    fi.call = native::Call(get_field, &fi.object, owner_type, fname, kBindingFlagsAll);
                    return keep(fi);
                }
            }
            throw std::runtime_error(std::string("reflection field unavailable: ") + ns + "." + type_name + "." +
                                     field_name);
        };
        const auto set_ref_field = [&](const char* ns, const char* type_name, void* obj, const char* name, void* val) {
            auto* field_obj = lookup_field(ns, type_name, name);
            require(native::CallVoid(field_access_for(field_obj).set_value, field_obj, obj, val), name);
        };
        const auto get_ref_field = [&](const char* ns, const char* type_name, void* obj, const char* name) -> void* {
            auto* field_obj = lookup_field(ns, type_name, name);
            ObjectResult val;
            val.call = native::Call(field_access_for(field_obj).get_value, &val.object, field_obj, obj);
            require(val.call, name);
            return val.object;
        };
        const auto create_field_instance = [&](const char* ns, const char* type_name, const char* name) -> void* {
            auto* field_obj = lookup_field(ns, type_name, name);
            ObjectResult ft;
            ft.call = native::Call(field_access_for(field_obj).get_field_type, &ft.object, field_obj);
            auto* ft_obj = keep(ft);
            ObjectResult inst;
            inst.call = native::Call(activate, &inst.object, ft_obj);
            return keep(inst);
        };
        const auto make_string_array = [&](const std::vector<std::string>& items) -> void* {
            auto* str_type = keep(m.ManagedType("System", "String"));
            auto* arr = keep(arrays.Create(str_type, static_cast<std::int32_t>(items.size())));
            for (std::size_t i = 0; i < items.size(); ++i) {
                auto* s = keep(m.NewStringUtf8(items[i].c_str()));
                require(arrays.Set(arr, s, static_cast<std::int32_t>(i)), "populate managed string array");
            }
            return arr;
        };

        // 1. Construct fresh owned AdventureCharacterConfig + AdventureAIControllerConfig.
        auto* cfg = keep(m.AllocateObject(core, "AdventureCharacterConfig"));
        require(native::CallVoid(m.Resolve(core, "AdventureCharacterConfig", ".ctor", "System.Void", {}), cfg),
                "construct AdventureCharacterConfig");
        auto* ai_cfg = keep(m.AllocateObject(core, "AdventureAIControllerConfig"));
        require(native::CallVoid(m.Resolve(core, "AdventureAIControllerConfig", ".ctor", "System.Void", {}), ai_cfg),
                "construct AdventureAIControllerConfig");

        const std::vector<std::string> common_events = {
            "Config/ConfigAnimEvents/LocalPlayer/Audio/Common/LocalPlayer_" + family + "_Move_Audio_AnimEvent.json",
            "Config/ConfigAnimEvents/LocalPlayer/Effect/Common/LocalPlayer_Common_" + family + "_Effect_AnimEvent.json",
            "Config/ConfigAnimEvents/LocalPlayer/Designer/Common/LocalPlayer_Common_" + family +
                "_Designer_AnimEvent.json",
        };
        const std::vector<std::string> disabled_layers = {"Riboon Layer"};
        auto* events_arr = make_string_array(common_events);
        auto* disabled_arr = make_string_array(disabled_layers);
        auto* common_zone = keep(m.NewStringUtf8(
            ("Config/ConfigAnimZone/LocalPlayer/Common/LocalPlayer_Common_" + family + "_AnimZone.json").c_str()));
        auto* shoes_str = keep(m.NewStringUtf8(shoes.c_str()));

        set_ref_field(core, "AdventureCharacterConfig", cfg, "CommonAnimZoneConfigPath", common_zone);
        set_ref_field(core, "AdventureCharacterConfig", cfg, "ShoesType", shoes_str);
        set_ref_field(core, "AdventureCharacterConfig", cfg, "AnimEventConfigList", events_arr);
        set_ref_field(core, "AdventureCharacterConfig", cfg, "DisableAnimEventLayers", disabled_arr);
        set_ref_field(core, "AdventureCharacterConfig", cfg, "AdvAIControllerConfig", ai_cfg);

        // Value-type fields on owned AdventureCharacterConfig.
        const auto body_size_off = RequireFieldOffset(m, core, "AdventureCharacterConfig", "CharacterBodySize");
        const auto foot_ik_off = RequireFieldOffset(m, core, "AdventureCharacterConfig", "EnableFootIK");
        const auto foot_scale_off = RequireFieldOffset(m, core, "AdventureCharacterConfig", "FootScale");
        std::memcpy(static_cast<char*>(cfg) + body_size_off, &spec.body_size, sizeof(spec.body_size));
        const unsigned char enable_foot_ik = 1;
        std::memcpy(static_cast<char*>(cfg) + foot_ik_off, &enable_foot_ik, sizeof(enable_foot_ik));
        std::memcpy(static_cast<char*>(cfg) + foot_scale_off, &foot_scale, sizeof(foot_scale));

        // 3. Build B1 split shell under staging_root and reparent private Art under shell.
        const auto go_ctor = m.Resolve(unity, "GameObject", ".ctor", "System.Void", {"System.String"});
        const auto go_tr = m.Resolve(unity, "GameObject", "get_transform", "UnityEngine.Transform", {});
        const auto go_get = m.Resolve(unity, "GameObject", "GetComponent", "UnityEngine.Component", {"System.Type"});
        const auto go_add =
            m.Resolve(unity, "GameObject", "Internal_AddComponentWithType", "UnityEngine.Component", {"System.Type"});
        const auto go_get_all = m.Resolve(unity, "GameObject", "GetComponentsInChildren", "UnityEngine.Component[]",
                                          {"System.Type", "System.Boolean"});
        const auto go_set_layer = m.Resolve(unity, "GameObject", "set_layer", "System.Void", {"System.Int32"});
        const auto obj_destroy_now =
            m.Resolve(unity, "Object", "DestroyImmediate", "System.Void", {"UnityEngine.Object"}, MethodKind::Static);
        const auto tr_set_parent =
            m.Resolve(unity, "Transform", "SetParent", "System.Void", {"UnityEngine.Transform", "System.Boolean"});
        const auto tr_set_pos =
            m.Resolve(unity, "Transform", "set_position_Injected", "System.Void", {"UnityEngine.Vector3&"});
        const auto tr_set_rot =
            m.Resolve(unity, "Transform", "set_rotation_Injected", "System.Void", {"UnityEngine.Quaternion&"});
        const auto tr_set_lpos =
            m.Resolve(unity, "Transform", "set_localPosition_Injected", "System.Void", {"UnityEngine.Vector3&"});
        const auto tr_set_lrot =
            m.Resolve(unity, "Transform", "set_localRotation_Injected", "System.Void", {"UnityEngine.Quaternion&"});
        const auto tr_find = m.Resolve(unity, "Transform", "Find", "UnityEngine.Transform", {"System.String"});

        const auto get_transform = [&](void* go) {
            ObjectResult tr;
            tr.call = native::Call(go_tr, &tr.object, go);
            return keep(tr);
        };
        const auto add_unity_comp = [&](void* go, const char* ns, const char* type) {
            auto* ct = keep(m.ManagedType(ns, type));
            ObjectResult c;
            c.call = native::Call(go_add, &c.object, go, ct);
            return keep(c);
        };

        auto* shell = keep(m.AllocateObject(unity, "GameObject"));
        require(native::CallVoid(go_ctor, shell, keep(m.NewStringUtf8("HKSR Exploration Shell"))),
                "construct exploration shell");
        created_shell = shell;
        tr_set_parent_rb = tr_set_parent;
        obj_destroy_rb = obj_destroy_now;
        auto* shell_tr = get_transform(shell);
        auto* staging_tr = get_transform(input.staging_root);
        auto* art_tr = get_transform(input.model_root);
        staging_tr_for_rollback = staging_tr;
        art_tr_for_rollback = art_tr;

        require(native::CallVoid(tr_set_parent, shell_tr, staging_tr, false), "parent exploration shell");
        auto spawn_pos = input.position;
        auto spawn_rot = input.rotation;
        require(native::CallVoid(tr_set_pos, shell_tr, &spawn_pos), "position exploration shell");
        require(native::CallVoid(tr_set_rot, shell_tr, &spawn_rot), "rotate exploration shell");

        require(native::CallVoid(tr_set_parent, art_tr, shell_tr, false), "parent private Art under shell");
        Position3 zero_pos{0.f, 0.f, 0.f};
        Rotation4 identity_rot{0.f, 0.f, 0.f, 1.f};
        require(native::CallVoid(tr_set_lpos, art_tr, &zero_pos), "zero Art local position");
        require(native::CallVoid(tr_set_lrot, art_tr, &identity_rot), "zero Art local rotation");

        // Strip stray root-level/physics components from Art before mounting on split shell.
        for (const auto* comp_name :
             {"EntityGameObjectConnection", "CharacterShaderPropertyTransition", "AttachPointMapping"}) {
            try {
                auto* ct = keep(m.ManagedType(client, comp_name));
                ObjectResult c;
                c.call = native::Call(go_get, &c.object, input.model_root, ct);
                if (c.call.returned && c.object)
                    native::CallVoid(obj_destroy_now, c.object);
            } catch (...) {
            }
        }
        const std::pair<const char*, const char*> strip_recursive[] = {
            {unity, "CapsuleCollider"},
            {unity, "Rigidbody"},
            {"RootMotion.FinalIK", "GrounderIK"},
            {"RootMotion.FinalIK", "LimbIK"},
        };
        for (const auto& [ns, cname] : strip_recursive) {
            try {
                auto* ct = keep(m.ManagedType(ns, cname));
                ObjectResult list;
                list.call = native::Call(go_get_all, &list.object, input.model_root, ct, true);
                if (list.call.returned && list.object) {
                    auto* arr = keep_ptr(list.object, cname);
                    const auto len = arrays.Length(arr);
                    if (len.read.returned) {
                        for (std::int32_t i = 0; i < len.value; ++i) {
                            const auto elem = arrays.Get(arr, i);
                            if (elem.call.returned && elem.object)
                                native::CallVoid(obj_destroy_now, elem.object);
                        }
                    }
                }
            } catch (...) {
            }
        }

        // Acquire or preserve the exploration RuntimeAnimatorController and enable RootMotion on Art's Animator.
        auto* animator_type = keep(m.ManagedType(unity, "Animator"));
        ObjectResult anim_res;
        anim_res.call = native::Call(go_get, &anim_res.object, input.model_root, animator_type);
        auto* animator = keep(anim_res);
        const auto anim_set_ctrl = m.Resolve(unity, "Animator", "set_runtimeAnimatorController", "System.Void",
                                             {"UnityEngine.RuntimeAnimatorController"});
        const auto anim_set_rm = m.Resolve(unity, "Animator", "set_applyRootMotion", "System.Void", {"System.Boolean"});
        const auto anim_layer_idx = m.Resolve(unity, "Animator", "GetLayerIndex", "System.Int32", {"System.String"});
        const auto anim_set_weight =
            m.Resolve(unity, "Animator", "SetLayerWeight", "System.Void", {"System.Int32", "System.Single"});
        void* runtime_controller = AcquireExplorationController(
            m, refs, cfg_in, animator, lease->state_->controller,
            [&](const std::string& msg) {
                if (input.report_optional_error)
                    input.report_optional_error("exploration controller: " + msg);
            });
        if (runtime_controller) {
            require(native::CallVoid(anim_set_ctrl, animator, runtime_controller),
                    "bind exploration AnimatorController");
        }
        require(native::CallVoid(anim_set_rm, animator, true), "enable exploration root motion");

        // Shell CapsuleCollider (layer 12), kinematic Rigidbody, optional AkGameObj & DeformRoot.
        const VisualActorCapsule cap_cfg = input.world_capsule.value_or(spec.default_capsule);
        auto* cap = add_unity_comp(shell, unity, "CapsuleCollider");
        auto cap_center = cap_cfg.center;
        require(native::CallVoid(m.Resolve(unity, "CapsuleCollider", "set_direction", "System.Void", {"System.Int32"}),
                                 cap, 1),
                "orient shell capsule");
        require(native::CallVoid(
                    m.Resolve(unity, "CapsuleCollider", "set_center", "System.Void", {"UnityEngine.Vector3"}), cap,
                    &cap_center),
                "center shell capsule");
        require(native::CallVoid(m.Resolve(unity, "CapsuleCollider", "set_height", "System.Void", {"System.Single"}),
                                 cap, cap_cfg.height),
                "size shell capsule height");
        require(native::CallVoid(m.Resolve(unity, "CapsuleCollider", "set_radius", "System.Void", {"System.Single"}),
                                 cap, cap_cfg.radius),
                "size shell capsule radius");
        constexpr int npc_layer = 12;
        require(native::CallVoid(go_set_layer, shell, npc_layer), "set exploration shell NPC layer");

        auto* rb = add_unity_comp(shell, unity, "Rigidbody");
        require(native::CallVoid(m.Resolve(unity, "Rigidbody", "set_isKinematic", "System.Void", {"System.Boolean"}),
                                 rb, true),
                "make shell rigidbody kinematic");
        require(native::CallVoid(m.Resolve(unity, "Rigidbody", "set_useGravity", "System.Void", {"System.Boolean"}), rb,
                                 false),
                "disable shell rigidbody gravity");

        try {
            add_unity_comp(shell, "", "AkGameObj");
        } catch (const std::exception& e) {
            report_optional("audio emitter (AkGameObj)", e);
        }

        try {
            auto* deform_root = keep(m.AllocateObject(unity, "GameObject"));
            require(native::CallVoid(go_ctor, deform_root, keep(m.NewStringUtf8("DeformRoot"))), "construct DeformRoot");
            auto* deform_tr = get_transform(deform_root);
            require(native::CallVoid(tr_set_parent, deform_tr, shell_tr, false), "parent DeformRoot");
            require(native::CallVoid(tr_set_lpos, deform_tr, &zero_pos), "zero DeformRoot local pos");
            require(native::CallVoid(tr_set_lrot, deform_tr, &identity_rot), "zero DeformRoot local rot");
            add_unity_comp(deform_root, client, "DeformationCharacterCasterMonoPlugin");
        } catch (const std::exception& e) {
            report_optional("surface deformation caster", e);
        }

        // B1 Verified Order: Add AttachPointMapping FIRST, populate & BuildDictIfUncreated, THEN add CharacterMonoAvatar.
        auto* shell_mapping = add_unity_comp(shell, client, "AttachPointMapping");

        // Populate official HSR AttachPointMapping entries from exact HSR humanoid skeleton paths.
        std::map<std::string, void*> attach_bones;
        attach_bones["Art"] = art_tr;
        const std::pair<const char*, const char*> official_skeleton_points[] = {
            {"Root", "Main/Root_M"},
            {"Chest", "Main/Root_M/Spine1_M/Spine2_M/Chest_M"},
            {"Head", "Main/Root_M/Spine1_M/Spine2_M/Chest_M/Neck_M/Head_M"},
            {"FootL", "Main/Root_M/Hip_L/Knee_L/Ankle_L/Toes_L"},
            {"FootR", "Main/Root_M/Hip_R/Knee_R/Ankle_R/Toes_R"},
        };
        for (const auto& [point_name, bone_path] : official_skeleton_points) {
            ObjectResult bone;
            bone.call = native::Call(tr_find, &bone.object, art_tr, keep(m.NewStringUtf8(bone_path)));
            if (bone.call.returned && bone.object)
                attach_bones[point_name] = keep_ptr(bone.object, point_name);
        }

        auto* points_list = create_field_instance(client, "AttachPointMapping", "AttachPoints");
        const auto point_ctor = m.Resolve(client, "AttachPoint", ".ctor", "System.Void", {});
        // Resolve List<AttachPoint>.Add via reflection on runtime list type.
        const auto obj_get_type = m.Resolve("System", "Object", "GetType", "System.Type", {});
        const auto type_get_method =
            m.Resolve("System", "Type", "GetMethod", "System.Reflection.MethodInfo", {"System.String"});
        const auto method_invoke = m.Resolve("System.Reflection", "MethodBase", "Invoke", "System.Object",
                                             {"System.Object", "System.Object[]"});
        ObjectResult list_rt;
        list_rt.call = native::Call(obj_get_type, &list_rt.object, points_list);
        auto* list_rt_obj = keep(list_rt);
        ObjectResult add_mi;
        add_mi.call = native::Call(type_get_method, &add_mi.object, list_rt_obj, keep(m.NewStringUtf8("Add")));
        auto* add_mi_obj = keep(add_mi);
        auto* obj_sys_type = keep(m.ManagedType("System", "Object"));
        auto* invoke_args = keep(arrays.Create(obj_sys_type, 1));
        for (const auto& [key, bone] : attach_bones) {
            auto* pt = keep(m.AllocateObject(client, "AttachPoint"));
            require(native::CallVoid(point_ctor, pt), "construct AttachPoint");
            set_ref_field(client, "AttachPoint", pt, "Name", keep(m.NewStringUtf8(key.c_str())));
            set_ref_field(client, "AttachPoint", pt, "PointTransform", bone);
            require(arrays.Set(invoke_args, pt, 0), "stage AttachPoint arg");
            ObjectResult ignored;
            ignored.call = native::Call(method_invoke, &ignored.object, add_mi_obj, points_list, invoke_args);
            require(ignored.call, "add AttachPoint");
        }
        set_ref_field(client, "AttachPointMapping", shell_mapping, "AttachPoints", points_list);
        set_ref_field(client, "AttachPointMapping", shell_mapping, "_AttachPointMap", nullptr);
        require(native::CallVoid(m.Resolve(client, "AttachPointMapping", "BuildDictIfUncreated", "System.Void", {}),
                                 shell_mapping),
                "build AttachPointMapping dict");

        // Now add CharacterMonoAvatar and populate deserialized-default shell fields.
        auto* mono = add_unity_comp(shell, client, "CharacterMonoAvatar");
        if (!get_ref_field(client, "CharacterMonoAvatar", mono, "AnimIKDependents")) {
            set_ref_field(client, "CharacterMonoAvatar", mono, "AnimIKDependents",
                          create_field_instance(client, "CharacterMonoAvatar", "AnimIKDependents"));
        }
        const auto max_step_off = RequireFieldOffset(m, client, "CharacterMonoAvatar", "MaxFootIKStep");
        float max_step = 0.f;
        native::CopyMemoryChecked(&max_step, static_cast<const char*>(mono) + max_step_off, sizeof(max_step));
        if (max_step <= 0.f) {
            max_step = 0.5f;
            std::memcpy(static_cast<char*>(mono) + max_step_off, &max_step, sizeof(max_step));
        }
        auto* solver = keep(m.AllocateObject(client, "AttachmentSolver"));
        require(native::CallVoid(m.Resolve(client, "AttachmentSolver", ".ctor", "System.Void", {}), solver),
                "construct AttachmentSolver");
        if (!get_ref_field(client, "AttachmentSolver", solver, "Attachments")) {
            set_ref_field(client, "AttachmentSolver", solver, "Attachments",
                          create_field_instance(client, "AttachmentSolver", "Attachments"));
        }
        set_ref_field(client, "CharacterMonoAvatar", mono, "AttachmentSolver", solver);

        // 4. Create client-only entity & initialize core exploration components,
        // isolating optional subsystems (platform, auto-gaze, anim events, audio surface)
        // so optional failures report via report_optional_error without rolling back creation.
        CreateEntityResult result;
        result.call = native::Call(create, &result.entity, input.world, team_npc, story_character);
        if (!result.call.returned || !result.entity) {
            if (created_shell && art_tr_for_rollback && staging_tr_for_rollback) {
                native::CallVoid(tr_set_parent_rb, art_tr_for_rollback, staging_tr_for_rollback, false);
                native::CallVoid(obj_destroy_rb, created_shell);
            }
            if (lease && lease->state_)
            lease->state_->controller.Close(true);
        lease->Close();
            cleanup_handles();
            return result;
        }
        created_entity = result.entity;
        require(native::CallVoid(tickable, result.entity, false), "suspend exploration carrier tick");

        auto* transform = add_entity_component(result.entity, "TransformComponent");
        require(native::CallVoid(init_transform, transform), "init carrier TransformComponent");
        require(native::CallVoid(post_transform, transform, story_character), "post-init carrier TransformComponent");

        auto* data_c = add_entity_component(result.entity, "AdventureCharacterDataComponent");
        auto* model = add_entity_component(result.entity, "CharacterModelComponent");
        created_model = model;
        auto* visible = add_entity_component(result.entity, "CharacterVisibleComponent");
        auto* ac_ai = add_entity_component(result.entity, "NJFHGODIBPN", "");
        auto* zone = add_entity_component(result.entity, "CharacterAnimZone");
        auto* nav_c = add_entity_component(result.entity, "FOOIINCDBFA", "");
        auto* bridge = add_entity_component(result.entity, "OKMFNNDDCGA", "");
        auto* acc = add_entity_component(result.entity, "AdventureCharacterController");

        const auto init_data = m.Resolve(core, "AdventureCharacterDataComponent", "InitComponent", "System.Void",
                                         {"System.UInt32", "RPG.GameCore.AdventureCharacterConfig", "System.String",
                                          "System.UInt32", "RPG.GameCore.AttackDamageType"});
        const auto init_visible =
            m.Resolve(core, "CharacterVisibleComponent", "InitComponent", "System.Void", {"FJDOAFPEONN"});
        const auto init_ai =
            m.Resolve("", "NJFHGODIBPN", "LMCEDCHJKFF", "System.Void", {"RPG.GameCore.AdventureAIControllerConfig"});
        const auto init_az = m.Resolve(core, "CharacterAnimZone", "InitComponent", "System.Void", {"FDFNLMKNOPH"});
        const auto init_bridge = m.Resolve("", "OKMFNNDDCGA", "LMCEDCHJKFF", "System.Void", {});
        const auto init_acc = m.Resolve(core, "AdventureCharacterController", "InitComponent", "System.Void",
                                        {"RPG.GameCore.CharacterAnimZone", "FOOIINCDBFA", "FDFNLMKNOPH"});
        const auto init_nav = m.Resolve("", "FOOIINCDBFA", "LMCEDCHJKFF", "System.Void",
                                        {"RPG.GameCore.TransformComponent", "RPG.GameCore.AdventureCharacterController",
                                         "NJFHGODIBPN", "FBONABFGKEF"});

        const auto set_world_pos =
            m.Resolve(core, "TransformComponent", "set_WorldPos", "System.Void", {"RPG.MVector3"});
        auto pre_pos = input.position;
        require(native::CallVoid(set_world_pos, transform, &pre_pos), "set carrier initial world position");

        require(native::CallVoid(init_data, data_c, std::uint32_t{0}, cfg, static_cast<void*>(nullptr),
                                 std::uint32_t{0}, std::int32_t{0}),
                "init carrier AdventureCharacterDataComponent");
        require(native::CallVoid(init_visible, visible, model), "init carrier visibility component");
        require(native::CallVoid(init_ai, ac_ai, ai_cfg), "init carrier AI controller");
        require(native::CallVoid(init_az, zone, cfg), "init carrier CharacterAnimZone");
        try {
            auto* plat = add_entity_component(result.entity, "EDJNAGDJEKB", "");
            const auto init_plat = m.Resolve("", "EDJNAGDJEKB", "LMCEDCHJKFF", "System.Void", {});
            require(native::CallVoid(init_plat, plat), "init carrier platform component");
        } catch (const std::exception& e) {
            report_optional("platform carrier", e);
        }
        require(native::CallVoid(init_bridge, bridge), "init carrier animator bridge");
        require(native::CallVoid(init_acc, acc, zone, nav_c, cfg), "init carrier AdventureCharacterController");
        try {
            // Optional native LookAt selector: construct private MapNpcDef + LevelNPCInfo
            // (DefaultLookAtMode = LookPlayer = 2) so PKBOEALAKCM runs native animation-zone
            // gating and candidate selection without NPCComponent or TalkTrigger.
            auto* look_c = add_entity_component(result.entity, "PKBOEALAKCM", "");
            const auto init_look = m.Resolve("", "PKBOEALAKCM", "LMCEDCHJKFF", "System.Void", {"RPG.Client.MapNpcDef"});
            auto* look_npc_info = keep(m.AllocateObject(core, "LevelNPCInfo"));
            require(native::CallVoid(m.Resolve(core, "LevelNPCInfo", ".ctor", "System.Void", {}), look_npc_info),
                    "construct carrier LevelNPCInfo");
            const std::int32_t look_mode_player = 2; // RPG.GameCore.ENpcLookAtMode.LookPlayer
            const auto look_mode_off = RequireFieldOffset(m, core, "LevelNPCInfo", "DefaultLookAtMode");
            std::memcpy(static_cast<char*>(look_npc_info) + look_mode_off, &look_mode_player,
                        sizeof(look_mode_player));
            auto* look_npc_def = keep(m.AllocateObject(client, "MapNpcDef"));
            set_ref_field(client, "MapNpcDef", look_npc_def, "<NpcInfo>k__BackingField", look_npc_info);
            require(native::CallVoid(init_look, look_c, look_npc_def), "init carrier native LookAt selector");
        } catch (const std::exception& e) {
            report_optional("native auto-gaze selector", e);
        }
        require(native::CallVoid(init_nav, nav_c, transform, acc, ac_ai, cfg), "init carrier navigation component");
        try {
            auto* events_c = add_entity_component(result.entity, "LGBHONLHNPN", "");
            const auto init_event = m.Resolve("", "LGBHONLHNPN", "LMCEDCHJKFF", "System.Void",
                                              {"System.String[]", "System.String[]", "IBEJMEEEJMB"});
            require(native::CallVoid(init_event, events_c, events_arr, disabled_arr, acc), "init carrier anim events");
        } catch (const std::exception& e) {
            report_optional("exploration animation events", e);
        }
        try {
            auto* audio = add_entity_component(result.entity, "DLLOHMOOHNE", "");
            const auto init_audio =
                m.Resolve("", "DLLOHMOOHNE", "LMCEDCHJKFF", "System.Void", {"System.String", "System.Boolean"});
            require(native::CallVoid(init_audio, audio, shoes_str, false), "init carrier audio surface component");
            try {
                auto* shoes_field_obj = lookup_field("", "DLLOHMOOHNE", "CIHFBKDBKMA");
                const auto set_shoes_field = field_access_for(shoes_field_obj).set_value;
                const auto set_shoes_switch =
                    m.Resolve("", "DLLOHMOOHNE", "OPFKJDMNIHB", "System.Void", {"System.String"});
                if (set_shoes_field.code && set_shoes_switch.code) {
                    const auto audio_root = lease->state_->roots.Keep(audio);
                    const auto field_root = lease->state_->roots.Keep(shoes_field_obj);
                    if (lease->state_->roots.Status(audio_root).ready &&
                        lease->state_->roots.Status(field_root).ready) {
                        lease->state_->metadata = &m;
                        lease->state_->audio_surface = audio;
                        lease->state_->audio_root = audio_root;
                        lease->state_->shoes_field = shoes_field_obj;
                        lease->state_->shoes_field_root = field_root;
                        lease->state_->set_shoes_field = set_shoes_field;
                        lease->state_->set_shoes_switch = set_shoes_switch;
                    } else {
                        if (audio_root && lease->state_->roots.Release(audio_root).complete)
                            lease->state_->roots.Forget(audio_root);
                        if (field_root && lease->state_->roots.Release(field_root).complete)
                            lease->state_->roots.Forget(field_root);
                    }
                }
            } catch (const std::exception& e) {
                report_optional("exploration footstep audio switching", e);
            }
        } catch (const std::exception& e) {
            report_optional("exploration footstep audio", e);
        }

        if (input.before_model_attach)
            input.before_model_attach(static_cast<CharacterModelComponent*>(model));

        require(native::CallVoid(active, input.staging_root, true), "activate exploration staging parent");
        void* absent = nullptr;
        require(native::CallVoid(init_model, model, shell, false, cfg, false, true, absent, absent, absent, absent),
                "admit exploration shell via InitComponentWithModel");
        model_attached = true;

        auto position = input.position;
        auto rotation = input.rotation;
        require(native::CallVoid(place, transform, &position, &rotation), "apply carrier initial transform");

        // Explicitly zero Riboon Layer weight (DisableAnimEventLayers only silences events, not layer blend weight).
        std::int32_t riboon_idx = -1;
        if (native::Call(anim_layer_idx, &riboon_idx, animator, keep(m.NewStringUtf8("Riboon Layer"))).returned &&
            riboon_idx >= 0) {
            native::CallVoid(anim_set_weight, animator, riboon_idx, 0.0f);
        }

        require(native::CallVoid(tickable, result.entity, true), "resume exploration carrier tick");

        // Retain model reference & unload handle in carrier lease for symmetric teardown.
        lease->state_->model_root = lease->state_->roots.Keep(model);
        if (lease->state_->roots.Status(lease->state_->model_root).ready) {
            lease->state_->model = model;
            lease->state_->unload_model = unload_model;
        }
        carrier = std::move(lease);
        cleanup_handles();
        return result;
    } catch (...) {
        if (created_entity)
            RollbackFailedCarrierEntity(m, input.world, created_entity, created_model, model_attached);
        if (!model_attached && created_shell && obj_destroy_rb.code) {
            if (art_tr_for_rollback && staging_tr_for_rollback && tr_set_parent_rb.code)
                native::CallVoid(tr_set_parent_rb, art_tr_for_rollback, staging_tr_for_rollback, false);
            native::CallVoid(obj_destroy_rb, created_shell);
        }
        if (lease && lease->state_)
            lease->state_->controller.Close(true);
        lease->Close();
        cleanup_handles();
        throw;
    }
}

CreateEntityResult CreateBattleActor(RuntimeMetadata& m, ReferenceMethods refs, const BattleActorCreateInput& input) {
    ManagedRoots roots(refs);
    std::vector<ManagedRootId> handles;
    const auto cleanup_handles = [&] {
        for (auto it = handles.rbegin(); it != handles.rend(); ++it)
            if (*it)
                roots.Release(*it);
        handles.clear();
    };
    const auto keep = [&](ObjectResult value) -> void* {
        if (!value.call.returned || !value.object)
            throw std::runtime_error("battle actor managed object unavailable");
        const auto id = roots.Keep(value.object);
        handles.push_back(id);
        if (!roots.Status(id).ready)
            throw std::runtime_error("battle actor managed object retention failed");
        return value.object;
    };
    const auto require = [](const CallResult& call, const char* step) {
        if (!call.returned)
            throw std::runtime_error(std::string(step) + " failed");
    };

    try {
        constexpr const char* core = "RPG.GameCore";
        constexpr int kBindingFlagsAll = 0x3c;
        const auto get_field = ResolveReflectionFieldLookup(m);
        const auto set_ref_field = [&](const char* type_name, void* obj, const char* field_name, void* val) {
            for (const auto& f : m.ReadFields(core, type_name, true)) {
                if (f.name == field_name) {
                    auto* owner_type = keep(m.ManagedType(f.owner_namespace.c_str(), f.owner_name.c_str()));
                    auto* fname = keep(m.NewStringUtf8(field_name));
                    ObjectResult fi;
                    fi.call = native::Call(get_field, &fi.object, owner_type, fname, kBindingFlagsAll);
                    auto* field_obj = keep(fi);
                    const auto concrete = m.ObjectType(field_obj);
                    const auto access = ResolveReflectionFieldAccessMethods(m, field_obj);
                    (void)concrete;
                    require(native::CallVoid(access.set_value, field_obj, obj, val), field_name);
                    return;
                }
            }
            throw std::runtime_error(std::string("battle actor field unavailable: ") + field_name);
        };

        auto* cfg = keep(m.AllocateObject(core, "BattlePerformCreateActor"));
        require(native::CallVoid(m.Resolve(core, "BattlePerformCreateActor", ".ctor", "System.Void", {}), cfg),
                "construct BattlePerformCreateActor");

        set_ref_field("BattlePerformCreateActor", cfg, "UniqueName", keep(m.NewStringUtf8(input.unique_name.c_str())));
        set_ref_field("BattlePerformCreateActor", cfg, "ModelPath", keep(m.NewStringUtf8(input.model_path.c_str())));
        set_ref_field("BattlePerformCreateActor", cfg, "JsonPath",
                      keep(m.NewStringUtf8(input.character_config.c_str())));

        const auto type_off = RequireFieldOffset(m, core, "BattlePerformCreateActor", "CharacterType");
        const auto id_off = RequireFieldOffset(m, core, "BattlePerformCreateActor", "CharacterID");
        const auto emo_off = RequireFieldOffset(m, core, "BattlePerformCreateActor", "UsePlayableGraphEmo");
        const auto override_off = RequireFieldOffset(m, core, "BattlePerformCreateActor", "OverridePrefab");

        const auto kind_val = static_cast<std::int32_t>(input.kind);
        const auto id_val = input.character_id;
        const unsigned char emo_val = input.use_playable_graph_emo ? 1 : 0;
        const unsigned char override_val = !input.model_path.empty() ? 1 : 0;

        std::memcpy(static_cast<char*>(cfg) + type_off, &kind_val, sizeof(kind_val));
        std::memcpy(static_cast<char*>(cfg) + id_off, &id_val, sizeof(id_val));
        std::memcpy(static_cast<char*>(cfg) + emo_off, &emo_val, sizeof(emo_val));
        std::memcpy(static_cast<char*>(cfg) + override_off, &override_val, sizeof(override_val));

        const auto create_bp = m.Resolve(core, "EntityManagerExtension", "CreateBattlePerformActorEntity",
                                         "RPG.GameCore.GameEntity",
                                         {"RPG.GameCore.EntityManager", "RPG.GameCore.BattlePerformCreateActor"},
                                         MethodKind::Static);

        CreateEntityResult result;
        result.call = native::Call(create_bp, &result.entity, input.manager, cfg);
        if (result.call.returned && result.entity) {
            try {
                const auto get_comp = m.Resolve(core, "GameEntity", "GetComponent", "RPG.GameCore.GameComponentBase",
                                                {"System.Type"});
                auto* tr_type = keep(m.ManagedType(core, "TransformComponent"));
                ObjectResult tr_res;
                tr_res.call = native::Call(get_comp, &tr_res.object, result.entity, tr_type);
                if (tr_res.call.returned && tr_res.object) {
                    auto* tr = keep(tr_res);
                    const auto place = m.Resolve(core, "TransformComponent", "ForceSetTransform", "System.Void",
                                                 {"UnityEngine.Vector3", "UnityEngine.Quaternion"});
                    auto pos = input.position;
                    auto rot = input.rotation;
                    native::CallVoid(place, tr, &pos, &rot);
                }
            } catch (...) {
            }
        }
        cleanup_handles();
        return result;
    } catch (...) {
        cleanup_handles();
        throw;
    }
}

StoryRuntimeBindings ResolveStoryRuntimeBindings(RuntimeMetadata& metadata) {
    std::size_t offset = 0;
    for (const auto& field : metadata.ReadFields("RPG.GameCore", "GameComponentBase", false))
        if (field.name == "_OwnerRef" && field.type == "RPG.GameCore.GameEntity")
            offset = field.offset;
    if (offset < 16)
        throw std::runtime_error("entity component owner field unavailable");
    return {offset,
            metadata.Resolve("RPG.GameCore", "CharacterOutfitComponent", "InitComponentForStoryCharacter",
                             "System.Void", {"System.String"}),
            metadata.Resolve("", "PEPNFLNCDHG", "JHDMCDCFDDP", "System.Void", {})};
}
} // namespace detail
} // namespace hksr::api
