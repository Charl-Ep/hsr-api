#include "ExplorationControllerBindings.hpp"
#include "../unity/UnityObjectMethods.hpp"
#include <hksr/unity/OwnedUnityObjects.hpp>
#include <stdexcept>
#include <utility>

namespace hksr::api::detail {

const char* ExplorationArchetypeFamily(ExplorationArchetype archetype) {
    switch (archetype) {
    case ExplorationArchetype::Male: return "Male";
    case ExplorationArchetype::Lady: return "Lady";
    case ExplorationArchetype::Lad: return "Lad";
    case ExplorationArchetype::Miss: return "Miss";
    case ExplorationArchetype::Maid: return "Maid";
    case ExplorationArchetype::Boy: return "Boy";
    case ExplorationArchetype::Girl: return "Girl";
    case ExplorationArchetype::Kid: return "Kid";
    }
    throw std::invalid_argument("unsupported exploration carrier archetype");
}

const char* DefaultExplorationTemplateAssetAddress() {
    return "assets/hksr/controllers/exploration-base.controller";
}

const std::vector<CommonLocomotionSlot>& CommonLocomotionSlots() {
    static const std::vector<CommonLocomotionSlot> slots = {
        {"HKSR_StandBy", "StandBy", true},
        {"HKSR_Walk", "Walk", true},
        {"HKSR_Run", "Run", true},
        {"HKSR_FastRun", "FastRun", false},
        {"HKSR_WalkDown30", "WalkDown30", false},
        {"HKSR_WalkUp30", "WalkUp30", false},
        {"HKSR_RunDown30", "RunDown30", false},
        {"HKSR_RunUp30", "RunUp30", false},
        {"HKSR_Turn_45_R", "Turn_45_R", false},
        {"HKSR_Turn_90_R", "Turn_90_R", false},
        {"HKSR_Turn_180_R", "Turn_180_R", false},
        {"HKSR_Turn_180_L", "Turn_180_L", false},
        {"HKSR_Turn_90_L", "Turn_90_L", false},
        {"HKSR_Turn_45_L", "Turn_45_L", false},
        {"HKSR_FastRun_TurnRight_L", "FastRun_TurnRight_L", false},
        {"HKSR_FastRunStop_R", "FastRunStop_R", false},
        {"HKSR_RunStop_R", "RunStop_R", false},
        {"HKSR_RunStop_L", "RunStop_L", false},
        {"HKSR_Run_BS_L", "Run_BS_L", false},
        {"HKSR_Run_BS_R", "Run_BS_R", false},
        {"HKSR_Run_TurnRight_L", "Run_TurnRight_L", false},
        {"HKSR_Run_TurnRight_R", "Run_TurnRight_R", false},
        {"HKSR_Run_TurnLeft_R", "Run_TurnLeft_R", false},
        {"HKSR_Run_TurnLeft_L", "Run_TurnLeft_L", false},
        {"HKSR_WalkStop_L", "WalkStop_L", false},
        {"HKSR_WalkStop_R", "WalkStop_R", false},
    };
    return slots;
}

std::string FormatCommonLocomotionClipPath(ExplorationArchetype archetype, std::string_view suffix) {
    const std::string family = ExplorationArchetypeFamily(archetype);
    return "Characters/Avatar/00_Common/Animation/" + family + "/Avatar_" + family + "_Adv_Ani_" +
           std::string(suffix) + ".fbx";
}

const char* LegacyFallbackControllerPath(ExplorationArchetype archetype) {
    switch (archetype) {
    case ExplorationArchetype::Male:
        return "Characters/CharacterPrefabs/NPC/Avatar/Argenti_00/NPC_Avatar_Argenti_00_AniController.controller";
    case ExplorationArchetype::Lady:
        return "Characters/CharacterPrefabs/NPC/Avatar/Himeko_00/NPC_Avatar_Himeko_00_AniController.controller";
    case ExplorationArchetype::Lad:
        return "Characters/CharacterPrefabs/NPC/Avatar/DanHeng_00/NPC_Avatar_DanHeng_00_AniController.controller";
    case ExplorationArchetype::Miss:
        return "Characters/CharacterPrefabs/NPC/Avatar/Robin_00/NPC_Avatar_Robin_00_AniController.controller";
    case ExplorationArchetype::Maid:
        return "Characters/CharacterPrefabs/NPC/Avatar/Robin_00/NPC_Avatar_Robin_00_AniController.controller";
    case ExplorationArchetype::Boy:
        return "Characters/CharacterPrefabs/NPC/Avatar/Yanqing_00/NPC_Avatar_Yanqing_00_AniController.controller";
    case ExplorationArchetype::Girl:
        return "Characters/CharacterPrefabs/NPC/Avatar/Klara_00/NPC_Avatar_Klara_00_AniController.controller";
    case ExplorationArchetype::Kid:
        return "Characters/CharacterPrefabs/NPC/Avatar/Hook_00/NPC_Avatar_Hook_00_AniController.controller";
    }
    throw std::invalid_argument("unsupported exploration carrier archetype");
}

ExplorationControllerLease::ExplorationControllerLease(ReferenceMethods refs) : assets(refs), roots(refs) {}
ExplorationControllerLease::~ExplorationControllerLease() = default;

bool ExplorationControllerLease::Close(bool immediate) {
    bool ok = true;
    // 1. Destroy owned AnimatorOverrideController before releasing clip/bundle leases.
    if (override_controller || override_root) {
        void* target = override_controller;
        if (override_root) {
            const auto resolved = roots.Target(override_root);
            if (resolved.call.returned && resolved.object)
                target = resolved.object;
        }
        bool native_gone = (target == nullptr);
        if (!native_gone && alive_method.code) {
            const auto alive = UnityObjectAlive(alive_method, target);
            if (alive.read.returned && !alive.value)
                native_gone = true;
        }
        if (!native_gone) {
            if (immediate && destroy_immediate_method.code) {
                native::CallVoid(destroy_immediate_method, target);
                native_gone = true;
            } else if (!destroy_requested && destroy_method.code) {
                destroy_requested = true;
                native::CallVoid(destroy_method, target);
                if (alive_method.code) {
                    const auto alive = UnityObjectAlive(alive_method, target);
                    if (alive.read.returned && !alive.value)
                        native_gone = true;
                } else {
                    native_gone = true;
                }
            } else if (!destroy_method.code) {
                native_gone = true;
            }
        }
        if (!native_gone) {
            return false;
        }
        override_controller = nullptr;
        if (override_root) {
            if (roots.Release(override_root).complete) {
                roots.Forget(override_root);
                override_root = 0;
            } else {
                ok = false;
            }
        }
        if (!ok)
            return false;
    }

    // 2. Release all game asset leases (common clips, logical overrides, or legacy controller).
    for (auto it = asset_leases.begin(); it != asset_leases.end();) {
        const auto release = assets.Release(*it);
        if (release.complete) {
            assets.Forget(*it);
            it = asset_leases.erase(it);
        } else {
            ok = false;
            ++it;
        }
    }

    // 3. Close all local asset bundle leases (template/custom controller and clip bundles).
    for (auto it = bundles.begin(); it != bundles.end();) {
        if (!it->second || it->second->Close()) {
            it = bundles.erase(it);
        } else {
            ok = false;
            ++it;
        }
    }
    return ok;
}

namespace {

struct DesiredClip {
    ExplorationClipOverride source;
    bool required = false;
    bool explicit_override = false;
};

std::string ReadManagedAsciiString(void* managed_str, Method str_len, Method str_chars) {
    if (!managed_str)
        return {};
    std::int32_t length = 0;
    if (!native::Call(str_len, &length, managed_str).returned || length <= 0 || length > 512)
        return {};
    std::string out;
    out.reserve(static_cast<std::size_t>(length));
    for (std::int32_t i = 0; i < length; ++i) {
        std::uint16_t ch = 0;
        if (!native::Call(str_chars, &ch, managed_str, i).returned)
            return {};
        if (ch < 0x80) {
            out.push_back(static_cast<char>(ch));
        } else {
            out.push_back('?');
        }
    }
    return out;
}

} // namespace

void* AcquireExplorationController(RuntimeMetadata& m, ReferenceMethods refs, const ExplorationCarrierConfig& cfg,
                                   void* animator, ExplorationControllerLease& lease,
                                   const std::function<void(const std::string&)>& report_optional,
                                   LocalAssetBundle::Factory bundle_factory) {
    constexpr auto unity = "UnityEngine";
    auto require = [](CallResult call, const char* operation) {
        if (!call.returned)
            throw std::runtime_error(std::string(operation) + " failed, exception=" +
                                     std::to_string(call.exception));
    };

    ManagedRoots temp_roots(refs);
    std::vector<ManagedRootId> temp_handles;
    const auto keep = [&](ObjectResult value, const char* label) -> void* {
        require(value.call, label);
        if (!value.object)
            throw std::runtime_error(std::string(label) + " missing");
        const auto id = temp_roots.Keep(value.object);
        temp_handles.push_back(id);
        if (!temp_roots.Status(id).ready)
            throw std::runtime_error(std::string(label) + " retention failed");
        return value.object;
    };
    struct TempCleanup {
        ManagedRoots& roots;
        std::vector<ManagedRootId>& handles;
        ~TempCleanup() {
            for (auto id : handles)
                roots.Release(id);
        }
    } cleanup{temp_roots, temp_handles};

    const auto open_bundle = [&](const std::string& file) -> LocalAssetBundle& {
        auto it = lease.bundles.find(file);
        if (it != lease.bundles.end())
            return *it->second;
        if (!bundle_factory)
            bundle_factory = LocalAssetBundle::Bind(m);
        auto b = bundle_factory();
        auto* raw = b.get();
        lease.bundles.emplace(file, std::move(b));
        return *raw;
    };

    const auto& ctrl_cfg = cfg.controller;
    const bool bind_common = ctrl_cfg.bind_common_clips.value_or(ctrl_cfg.mode == ExplorationControllerMode::Template);
    const bool has_overrides = !ctrl_cfg.clip_overrides.empty();

    void* base_controller = nullptr;
    bool preserve_art_without_rebind = false;

    if (ctrl_cfg.mode == ExplorationControllerMode::ArtEmbedded) {
        if (!animator)
            throw std::runtime_error("exploration ArtEmbedded controller mode requires an Animator");
        const auto get_ctrl =
            m.Resolve(unity, "Animator", "get_runtimeAnimatorController", "UnityEngine.RuntimeAnimatorController", {});
        ObjectResult cur;
        cur.call = native::Call(get_ctrl, &cur.object, animator);
        require(cur.call, "read art embedded RuntimeAnimatorController");
        if (!cur.object)
            throw std::runtime_error("art prefab Animator has no embedded RuntimeAnimatorController");
        base_controller = keep(cur, "art embedded RuntimeAnimatorController");
        if (!bind_common && !has_overrides)
            preserve_art_without_rebind = true;
    } else if (ctrl_cfg.mode == ExplorationControllerMode::CustomBundle) {
        if (ctrl_cfg.bundle_file.empty() || ctrl_cfg.asset_address.empty())
            throw std::invalid_argument("CustomBundle controller mode requires bundle_file and asset_address");
        auto* ctrl_type = keep(m.ManagedType(unity, "RuntimeAnimatorController"), "RuntimeAnimatorController type");
        auto& bundle = open_bundle(ctrl_cfg.bundle_file);
        auto loaded = bundle.Load(ctrl_cfg.bundle_file, ctrl_cfg.asset_address, ctrl_type);
        if (!loaded.call.returned || !loaded.object)
            throw std::runtime_error("custom exploration controller unavailable: " + ctrl_cfg.bundle_file + " @ " +
                                     ctrl_cfg.asset_address);
        base_controller = keep(loaded, "custom RuntimeAnimatorController");
    } else {
        // ExplorationControllerMode::Template (Plan A default)
        auto* ctrl_type = keep(m.ManagedType(unity, "RuntimeAnimatorController"), "RuntimeAnimatorController type");
        if (!ctrl_cfg.bundle_file.empty()) {
            const std::string addr = ctrl_cfg.asset_address.empty()
                                         ? std::string(DefaultExplorationTemplateAssetAddress())
                                         : ctrl_cfg.asset_address;
            auto& bundle = open_bundle(ctrl_cfg.bundle_file);
            auto loaded = bundle.Load(ctrl_cfg.bundle_file, addr, ctrl_type);
            if (!loaded.call.returned || !loaded.object)
                throw std::runtime_error("exploration template controller unavailable: " + ctrl_cfg.bundle_file +
                                         " @ " + addr);
            base_controller = keep(loaded, "template RuntimeAnimatorController");
        } else {
            // Legacy fallback when caller omitted template bundle_file.
            const char* legacy_path = LegacyFallbackControllerPath(cfg.archetype);
            auto* path_str = keep(m.NewStringUtf8(legacy_path), "legacy controller path");
            const auto lid = lease.assets.Acquire(path_str, ctrl_type, false);
            lease.asset_leases.push_back(lid);
            base_controller = lease.assets.Object(lid);
            if (!base_controller)
                throw std::runtime_error(std::string("exploration archetype controller unavailable: ") + legacy_path);
        }
    }

    if (preserve_art_without_rebind)
        return nullptr;

    // Only construct an AnimatorOverrideController when binding common archetype clips
    // (Template with bundle_file, or opt-in on ArtEmbedded/CustomBundle) or explicit clip overrides.
    const bool using_template_bundle =
        ctrl_cfg.mode == ExplorationControllerMode::Template && !ctrl_cfg.bundle_file.empty();
    const bool apply_common = bind_common && (using_template_bundle ||
                                              ctrl_cfg.mode != ExplorationControllerMode::Template);
    if (!apply_common && !has_overrides)
        return base_controller;

    // Build desired override map keyed by original clip name (and short suffix where applicable).
    std::map<std::string, DesiredClip> desired;
    if (apply_common) {
        for (const auto& slot : CommonLocomotionSlots()) {
            DesiredClip entry;
            entry.source.logical_path = FormatCommonLocomotionClipPath(cfg.archetype, slot.suffix);
            entry.required = slot.required;
            entry.explicit_override = false;
            desired[slot.placeholder_name] = std::move(entry);
        }
    }
    for (const auto& [slot_key, override_src] : ctrl_cfg.clip_overrides) {
        DesiredClip entry;
        entry.source = override_src;
        entry.required = true;
        entry.explicit_override = true;
        desired[slot_key] = entry;
        if (slot_key.rfind("HKSR_", 0) != 0)
            desired["HKSR_" + slot_key] = std::move(entry);
    }

    // Resolve AnimatorOverrideController + lifecycle methods.
    const auto aoc_ctor = m.Resolve(unity, "AnimatorOverrideController", ".ctor", "System.Void",
                                    {"UnityEngine.RuntimeAnimatorController"});
    const auto aoc_count = m.Resolve(unity, "AnimatorOverrideController", "get_overridesCount", "System.Int32", {});
    const auto aoc_get_orig = m.Resolve(unity, "AnimatorOverrideController", "GetOriginalClip",
                                        "UnityEngine.AnimationClip", {"System.Int32"});
    const auto aoc_set_clip = m.Resolve(unity, "AnimatorOverrideController", "SetClip", "System.Void",
                                        {"UnityEngine.AnimationClip", "UnityEngine.AnimationClip", "System.Boolean"});
    const auto aoc_notify = m.Resolve(unity, "AnimatorOverrideController", "SendNotification", "System.Void", {});
    const auto obj_name = m.Resolve(unity, "Object", "get_name", "System.String", {});
    const auto str_len = m.Resolve("System", "String", "get_Length", "System.Int32", {});
    const auto str_chars = m.Resolve("System", "String", "get_Chars", "System.Char", {"System.Int32"});

    lease.alive_method = ResolveUnityObjectAlive(m);
    lease.destroy_method =
        m.Resolve(unity, "Object", "Destroy", "System.Void", {"UnityEngine.Object"}, MethodKind::Static);
    lease.destroy_immediate_method =
        m.Resolve(unity, "Object", "DestroyImmediate", "System.Void", {"UnityEngine.Object"}, MethodKind::Static);

    auto* aoc = keep(m.AllocateObject(unity, "AnimatorOverrideController"), "allocate AnimatorOverrideController");
    require(native::CallVoid(aoc_ctor, aoc, base_controller), "construct AnimatorOverrideController");

    lease.override_root = lease.roots.Keep(aoc);
    if (!lease.roots.Status(lease.override_root).ready)
        throw std::runtime_error("retain AnimatorOverrideController failed");
    lease.override_controller = aoc;

    auto* clip_type = keep(m.ManagedType(unity, "AnimationClip"), "AnimationClip type");
    std::int32_t slot_count = 0;
    require(native::Call(aoc_count, &slot_count, aoc), "query AnimatorOverrideController slot count");

    // Deduplicate loaded clips within this binding pass.
    std::map<std::string, void*> loaded_clips;
    const auto acquire_clip = [&](const std::string& slot_label, const DesiredClip& want) -> void* {
        const std::string cache_key = want.source.bundle_file.empty()
                                          ? ("L:" + want.source.logical_path)
                                          : ("B:" + want.source.bundle_file + "|" + want.source.asset_address);
        if (auto found = loaded_clips.find(cache_key); found != loaded_clips.end())
            return found->second;

        void* clip = nullptr;
        std::string source_desc;
        if (!want.source.bundle_file.empty()) {
            source_desc = want.source.bundle_file + " @ " + want.source.asset_address;
            if (want.source.asset_address.empty())
                throw std::invalid_argument("clip override for " + slot_label + " requires asset_address");
            auto& bundle = open_bundle(want.source.bundle_file);
            auto res = bundle.Load(want.source.bundle_file, want.source.asset_address, clip_type);
            if (res.call.returned && res.object)
                clip = keep(res, "override AnimationClip");
        } else if (!want.source.logical_path.empty()) {
            source_desc = want.source.logical_path;
            auto* path_str = keep(m.NewStringUtf8(want.source.logical_path.c_str()), "clip logical path");
            const auto lid = lease.assets.Acquire(path_str, clip_type, false);
            lease.asset_leases.push_back(lid);
            clip = lease.assets.Object(lid);
        } else {
            throw std::invalid_argument("clip override for " + slot_label + " has neither logical_path nor bundle_file");
        }

        if (!clip) {
            const std::string msg = "exploration clip unavailable for slot " + slot_label + ": " + source_desc;
            if (want.required || want.explicit_override)
                throw std::runtime_error(msg);
            if (report_optional)
                report_optional(msg);
            return nullptr;
        }
        loaded_clips.emplace(cache_key, clip);
        return clip;
    };

    int bound_count = 0;
    for (std::int32_t i = 0; i < slot_count; ++i) {
        ObjectResult orig;
        orig.call = native::Call(aoc_get_orig, &orig.object, aoc, i);
        if (!orig.call.returned || !orig.object)
            continue;
        auto* orig_clip = keep(orig, "original AnimationClip");
        ObjectResult name_res;
        name_res.call = native::Call(obj_name, &name_res.object, orig_clip);
        if (!name_res.call.returned || !name_res.object)
            continue;
        auto* name_obj = keep(name_res, "original AnimationClip name");
        const std::string clip_name = ReadManagedAsciiString(name_obj, str_len, str_chars);
        if (clip_name.empty())
            continue;

        auto found = desired.find(clip_name);
        if (found == desired.end() && clip_name.rfind("HKSR_", 0) == 0)
            found = desired.find(clip_name.substr(5));
        if (found == desired.end())
            continue;

        if (void* replacement = acquire_clip(clip_name, found->second)) {
            require(native::CallVoid(aoc_set_clip, aoc, orig_clip, replacement, false),
                    "bind AnimatorOverrideController slot");
            ++bound_count;
        }
    }

    if (bound_count > 0)
        require(native::CallVoid(aoc_notify, aoc), "notify AnimatorOverrideController");

    return aoc;
}

} // namespace hksr::api::detail
