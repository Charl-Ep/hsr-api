#include <hksr/rendering/GraphicsOverrides.hpp>
#include <hksr/managed/ManagedRoots.hpp>
#include <hksr/metadata/RuntimeMetadata.hpp>
#include <hksr/native/Invocation.hpp>
#include <hksr/native/MetadataReader.hpp>
#include "platform/NativeHooks.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <string_view>
#include <vector>

namespace hksr::api {
namespace {

Method TryResolve(RuntimeMetadata& md, const char* ns, const char* type, const char* name,
                  const char* ret, std::initializer_list<const char*> params, MethodKind kind) noexcept {
    try {
        return md.Resolve(ns, type, name, ret, params, kind);
    } catch (...) {
        return {};
    }
}

RuntimeType TryFindType(RuntimeMetadata& md, const char* ns, const char* name) noexcept {
    try {
        return md.FindType(ns, name);
    } catch (...) {
        return {};
    }
}

std::size_t TryFindFieldOffset(RuntimeMetadata& md, const char* ns, const char* type, const char* field) noexcept {
    try {
        const auto fields = md.ReadFields(ns, type, true);
        for (const auto& f : fields) {
            if (f.name == field && f.offset > 0)
                return f.offset;
        }
    } catch (...) {
    }
    return 0;
}

std::size_t TryFindFieldOffsetOnType(RuntimeMetadata& md, RuntimeType type, const char* field) noexcept {
    if (!type)
        return 0;
    try {
        const auto fields = md.ReadFields(type, true);
        for (const auto& f : fields) {
            if (f.name == field && f.offset > 0)
                return f.offset;
        }
    } catch (...) {
    }
    return 0;
}

template <typename T>
bool SafeReadField(const void* obj, std::size_t off, T& out) noexcept {
    if (!obj || off == 0)
        return false;
    return native::CopyMemoryChecked(&out, reinterpret_cast<const unsigned char*>(obj) + off, sizeof(T));
}

template <typename T>
bool SafeWriteField(void* obj, std::size_t off, const T& val) noexcept {
    if (!obj || off == 0)
        return false;
    return native::CopyMemoryChecked(reinterpret_cast<unsigned char*>(obj) + off, &val, sizeof(T));
}

bool EndsWith(std::string_view value, std::string_view suffix) noexcept {
    return value.size() >= suffix.size() && value.substr(value.size() - suffix.size()) == suffix;
}

struct RuntimeUiAtlasController {
    std::mutex mutex;
    std::atomic<int> disable_count{0};
    detail::NativeHooks hooks;
    bool resolved = false;
    void* insert_target = nullptr;
    void* try_get_target = nullptr;
    std::atomic<void*> insert_orig{nullptr};
    std::atomic<void*> try_get_orig{nullptr};
};

RuntimeUiAtlasController& RuntimeUiAtlasCtl() {
    static auto* ctl = new RuntimeUiAtlasController();
    return *ctl;
}

// InsertionStatus is a bitmask enum: None=0, Success=1, NotPackable=2, DiffFormat=4, TooBig=8, NoAvailable=0x10.
// RuntimeAtlasManager::InsertImpl only tries to allocate extra RuntimeAtlas instances when (status & 0x14) != 0.
// Returning TooBig (0x08) declines runtime atlasing cleanly without allocating extra atlases.
constexpr std::int32_t kRuntimeAtlasInsertionStatusTooBig = 0x08;

std::int32_t DetourRuntimeAtlasInsert(void* self, void* texture, std::int32_t format) {
    auto& ctl = RuntimeUiAtlasCtl();
    if (ctl.disable_count.load(std::memory_order_acquire) > 0)
        return kRuntimeAtlasInsertionStatusTooBig;
    using Fn = std::int32_t (*)(void*, void*, std::int32_t);
    auto* orig = reinterpret_cast<Fn>(ctl.insert_orig.load(std::memory_order_acquire));
    return orig ? orig(self, texture, format) : kRuntimeAtlasInsertionStatusTooBig;
}

std::uint8_t DetourRuntimeAtlasTryGetScaleOffset(void* self, void* sprite_element, void* out_scale, void* out_offset) {
    auto& ctl = RuntimeUiAtlasCtl();
    if (ctl.disable_count.load(std::memory_order_acquire) > 0)
        return 0u;
    using Fn = std::uint8_t (*)(void*, void*, void*, void*);
    auto* orig = reinterpret_cast<Fn>(ctl.try_get_orig.load(std::memory_order_acquire));
    return orig ? orig(self, sprite_element, out_scale, out_offset) : 0u;
}

bool MatchRuntimeAtlasMethods(RuntimeMetadata& md, RuntimeType type, void*& out_insert, void*& out_try_get) noexcept {
    if (!type)
        return false;
    try {
        const auto observed = md.ObserveMethods(type);
        void* found_insert = nullptr;
        void* found_try_get = nullptr;
        for (const auto& obs : observed.methods) {
            const auto& decl = obs.declaration;
            if (decl.is_static || !decl.entry.code)
                continue;
            if (!found_insert && decl.name == "Insert" && decl.parameters.size() == 2 &&
                decl.parameters[0] == "UnityEngine.Texture" &&
                decl.parameters[1] == "UnityEngine.Experimental.Rendering.GraphicsFormat" &&
                EndsWith(decl.result, "InsertionStatus")) {
                found_insert = decl.entry.code;
            } else if (!found_try_get && decl.name == "TryGetScaleOffset" && decl.result == "System.Boolean" &&
                       decl.parameters.size() == 3 && decl.parameters[0] == "UnityEngine.UI.SpriteElement&" &&
                       decl.parameters[1] == "UnityEngine.Vector2&" &&
                       decl.parameters[2] == "UnityEngine.Vector2&") {
                found_try_get = decl.entry.code;
            }
        }
        if (found_insert) {
            out_insert = found_insert;
            out_try_get = found_try_get;
            return true;
        }
    } catch (...) {
    }
    return false;
}

bool EnsureRuntimeUiAtlasResolved(RuntimeMetadata& md, const std::function<void(const std::string&)>& log) noexcept {
    auto& ctl = RuntimeUiAtlasCtl();
    std::lock_guard<std::mutex> lock(ctl.mutex);
    if (ctl.resolved)
        return ctl.insert_target != nullptr;

    void* ins = nullptr;
    void* tgs = nullptr;
    bool found = false;
    // Fast path (<1ms): locate top-level UnityEngine.UI.RuntimeAtlasManager, then scan only its own assembly image
    // (~150 classes) for nested RuntimeAtlas instead of triggering a full-domain 88k-type inventory.
    if (const auto mgr = TryFindType(md, "UnityEngine.UI", "RuntimeAtlasManager")) {
        try {
            const auto candidates = md.FindTypesInSameImage(mgr, "RuntimeAtlas");
            for (const auto& candidate : candidates) {
                if (MatchRuntimeAtlasMethods(md, candidate, ins, tgs)) {
                    found = true;
                    break;
                }
            }
        } catch (...) {
        }
    }
    if (!found)
        found = MatchRuntimeAtlasMethods(md, TryFindType(md, "", "RuntimeAtlas"), ins, tgs);
    if (!found)
        found = MatchRuntimeAtlasMethods(md, TryFindType(md, "UnityEngine.UI", "RuntimeAtlas"), ins, tgs);
    if (!found) {
        try {
            const auto names = md.TypeNames();
            for (std::size_t i = 0; i < names.size(); ++i) {
                if (names[i].name != "RuntimeAtlas")
                    continue;
                if (MatchRuntimeAtlasMethods(md, md.TypeAt(i), ins, tgs)) {
                    found = true;
                    break;
                }
            }
        } catch (...) {
        }
    }

    ctl.insert_target = ins;
    ctl.try_get_target = tgs;
    ctl.resolved = true;
    if (log) {
        if (found) {
            log("GraphicsOverrides: resolved RuntimeAtlas hooks (Insert=" +
                std::to_string(reinterpret_cast<std::uintptr_t>(ins)) + ", TryGetScaleOffset=" +
                std::to_string(reinterpret_cast<std::uintptr_t>(tgs)) + ")");
        } else {
            log("GraphicsOverrides: RuntimeAtlas::Insert not found in runtime metadata");
        }
    }
    return found;
}

bool EnsureRuntimeUiAtlasHooksInstalled(const std::function<void(const std::string&)>& log) noexcept {
    auto& ctl = RuntimeUiAtlasCtl();
    std::lock_guard<std::mutex> lock(ctl.mutex);
    if (ctl.hooks.Ready())
        return true;
    if (!ctl.insert_target)
        return false;
    try {
        std::vector<detail::HookSpec> specs;
        specs.push_back({"RuntimeAtlas::Insert", ctl.insert_target,
                         reinterpret_cast<void*>(&DetourRuntimeAtlasInsert)});
        if (ctl.try_get_target) {
            specs.push_back({"RuntimeAtlas::TryGetScaleOffset", ctl.try_get_target,
                             reinterpret_cast<void*>(&DetourRuntimeAtlasTryGetScaleOffset)});
        }
        ctl.hooks.Bind(specs);
        ctl.insert_orig.store(ctl.hooks.Original(0), std::memory_order_release);
        if (specs.size() > 1)
            ctl.try_get_orig.store(ctl.hooks.Original(1), std::memory_order_release);
        ctl.hooks.RequireReady();
        return true;
    } catch (const std::exception& e) {
        if (log)
            log(std::string("GraphicsOverrides: failed to install RuntimeAtlas hooks: ") + e.what());
        return false;
    } catch (...) {
        if (log)
            log("GraphicsOverrides: failed to install RuntimeAtlas hooks (unknown error)");
        return false;
    }
}

} // namespace

struct GraphicsOverrides::State {
    struct SavedDitherEntry {
        ManagedRootId root = 0;
        std::uint8_t close_open = 1;
        float min_dist = 0.3f;
        float max_dist = 1.8f;
        float adv_alpha_min = 0.0f;
        float adv_min_dist = 0.0f;
        float adv_max_dist = 0.15f;
        float dlg_alpha_min = 0.0f;
        float dlg_min_dist = 0.0f;
        float dlg_max_dist = 0.15f;
    };

    RuntimeMetadata* metadata = nullptr;
    ManagedRoots* roots = nullptr;
    std::function<void(const std::string&)> log;

    Method obj_is_alive{};
    Method gs_get_current_rp{};
    Method res_find_objects_of_type_all{};
    Method arr_get_length{};
    Method arr_get_value{};
    Method shader_prop_to_id{};
    Method shader_set_global_int{};
    Method shader_get_global_int{};

    RuntimeType t_dither_module_config{};

    std::size_t off_asset_crp_settings = 0;
    std::size_t off_gset_render_scale = 0;
    std::size_t off_gset_enable_capsule_ao = 0;
    std::size_t off_gset_post_process = 0;
    std::size_t off_gset_dlss_settings = 0;
    std::size_t off_pp_enable_taa = 0;
    std::size_t off_pp_enable_fxaa = 0;
    std::size_t off_dlss_quality = 0;

    std::size_t off_dither_close_open = 0;
    std::size_t off_dither_min_dist = 0;
    std::size_t off_dither_max_dist = 0;
    std::size_t off_adv_dither_alpha_min = 0;
    std::size_t off_adv_dither_min_dist = 0;
    std::size_t off_adv_dither_max_dist = 0;
    std::size_t off_dlg_dither_alpha_min = 0;
    std::size_t off_dlg_dither_min_dist = 0;
    std::size_t off_dlg_dither_max_dist = 0;

    bool has_render_scale = false;
    bool has_dlss = false;
    bool has_aa = false;
    bool has_capsule_ao = false;
    bool has_hiz = false;
    bool has_dither = false;

    // Owner-tracked CRP overrides (strictly GC-rooted; never store unrooted raw pointers across frames)
    ManagedRootId rs_owner_root = 0;
    bool rs_overridden = false;
    float saved_rs = 1.0f;

    ManagedRootId dlss_owner_root = 0;
    bool dlss_suppressed = false;
    std::int32_t saved_dlss = 0;

    ManagedRootId aa_owner_root = 0;
    bool aa_saved = false;
    bool aa_logged = false;
    std::uint8_t saved_taa = 1;
    std::uint8_t saved_fxaa = 0;
    AntiAliasingMode active_aa = AntiAliasingMode::Native;

    ManagedRootId ao_owner_root = 0;
    bool ao_disabled = false;
    std::uint8_t saved_ao = 1;

    // Hi-Z shader global baseline capture
    bool hiz_ids_resolved = false;
    std::int32_t hiz_test_id = 0;
    std::int32_t hiz_cull_id = 0;
    bool hiz_disabled = false;
    std::int32_t saved_hiz_test = 0;
    std::int32_t saved_hiz_cull = 0;

    // GC-rooted DitherModuleConfig entries
    bool dither_suppressed = false;
    bool dither_logged = false;
    std::vector<SavedDitherEntry> saved_dither;

    // Ref-counted process-wide RuntimeAtlas suppression
    bool runtime_ui_atlas_disabled = false;

    bool IsAlive(void* obj) const noexcept {
        if (!obj || !obj_is_alive.code)
            return false;
        bool alive = false;
        return native::Call(obj_is_alive, &alive, obj).returned && alive;
    }

    ManagedRootId KeepRootSafe(void* obj) noexcept {
        if (!obj || !roots)
            return 0;
        try {
            ManagedRootId id = roots->Keep(obj);
            if (id && roots->Status(id).ready)
                return id;
            if (id)
                SafeReleaseRoot(id);
        } catch (...) {
        }
        return 0;
    }

    void SafeReleaseRoot(ManagedRootId& id) noexcept {
        if (!id)
            return;
        if (roots) {
            try {
                const auto r = roots->Release(id);
                if (r.complete)
                    (void)roots->Forget(id);
            } catch (...) {
            }
        }
        id = 0;
    }

    void* ResolveRoot(ManagedRootId id) const noexcept {
        if (!id || !roots)
            return nullptr;
        try {
            const auto t = roots->Target(id);
            if (t.call.returned && t.object)
                return t.object;
        } catch (...) {
        }
        return nullptr;
    }

    void* ResolveCurrentCrpSettings() const noexcept {
        if (!gs_get_current_rp.code || off_asset_crp_settings == 0)
            return nullptr;
        void* rp = nullptr;
        if (!native::Call(gs_get_current_rp, &rp).returned || !rp)
            return nullptr;
        void* gset = nullptr;
        if (!SafeReadField(rp, off_asset_crp_settings, gset) || !gset)
            return nullptr;
        return gset;
    }

    void* ResolveOwnerTarget(ManagedRootId root) const noexcept {
        return root ? ResolveRoot(root) : nullptr;
    }
};

GraphicsOverrides::GraphicsOverrides(RuntimeMetadata& md, std::function<void(const std::string&)> log)
    : state_(new State) {
    auto& s = *state_;
    s.metadata = &md;
    s.log = std::move(log);

    s.obj_is_alive = TryResolve(md, "UnityEngine", "Object", "IsNativeObjectAlive", "System.Boolean",
                                {"UnityEngine.Object"}, MethodKind::Static);
    s.gs_get_current_rp = TryResolve(md, "UnityEngine.Rendering", "GraphicsSettings", "get_currentRenderPipeline",
                                     "UnityEngine.Rendering.RenderPipelineAsset", {}, MethodKind::Static);
    s.res_find_objects_of_type_all = TryResolve(md, "UnityEngine", "Resources", "FindObjectsOfTypeAll",
                                                "UnityEngine.Object[]", {"System.Type"}, MethodKind::Static);
    s.arr_get_length = TryResolve(md, "System", "Array", "get_Length", "System.Int32", {}, MethodKind::Instance);
    s.arr_get_value = TryResolve(md, "System", "Array", "GetValue", "System.Object", {"System.Int32"},
                                 MethodKind::Instance);
    s.shader_prop_to_id = TryResolve(md, "UnityEngine", "Shader", "PropertyToID", "System.Int32",
                                     {"System.String"}, MethodKind::Static);
    s.shader_set_global_int = TryResolve(md, "UnityEngine", "Shader", "SetGlobalInt", "System.Void",
                                         {"System.Int32", "System.Int32"}, MethodKind::Static);
    s.shader_get_global_int = TryResolve(md, "UnityEngine", "Shader", "GetGlobalInt", "System.Int32",
                                         {"System.Int32"}, MethodKind::Static);

    s.off_asset_crp_settings = TryFindFieldOffset(md, "RPG.CustomRP", "CustomRenderPipelineAsset", "_CRPSettings");
    s.off_gset_render_scale = TryFindFieldOffset(md, "RPG.CustomRP", "CRPGraphicsSettingsData", "RenderScale");
    s.off_gset_enable_capsule_ao = TryFindFieldOffset(md, "RPG.CustomRP", "CRPGraphicsSettingsData", "EnableCapsuleAO");
    s.off_gset_post_process = TryFindFieldOffset(md, "RPG.CustomRP", "CRPGraphicsSettingsData", "PostProcess");
    s.off_gset_dlss_settings = TryFindFieldOffset(md, "RPG.CustomRP", "CRPGraphicsSettingsData", "dlssSettings");

    try {
        const auto t_gset = md.FindType("RPG.CustomRP", "CRPGraphicsSettingsData");
        if (t_gset) {
            const auto obs = md.ObserveFields(t_gset);
            for (const auto& fo : obs.fields) {
                if (fo.declaration.name == "PostProcess" && fo.field) {
                    const auto t_pp = md.FieldType(fo.field);
                    s.off_pp_enable_taa = TryFindFieldOffsetOnType(md, t_pp, "EnableTAA");
                    s.off_pp_enable_fxaa = TryFindFieldOffsetOnType(md, t_pp, "EnableFXAA");
                } else if (fo.declaration.name == "dlssSettings" && fo.field) {
                    const auto t_dlss = md.FieldType(fo.field);
                    s.off_dlss_quality = TryFindFieldOffsetOnType(md, t_dlss, "Quality");
                }
            }
        }
    } catch (...) {
    }

    s.t_dither_module_config = TryFindType(md, "RPG.Client", "DitherModuleConfig");
    if (s.t_dither_module_config) {
        s.off_dither_close_open = TryFindFieldOffsetOnType(md, s.t_dither_module_config, "DitherCloseOpen");
        s.off_dither_min_dist = TryFindFieldOffsetOnType(md, s.t_dither_module_config, "DitherMinDistance");
        s.off_dither_max_dist = TryFindFieldOffsetOnType(md, s.t_dither_module_config, "DitherMaxDistance");
        s.off_adv_dither_alpha_min = TryFindFieldOffsetOnType(md, s.t_dither_module_config, "ADVDitherAlphaMinValue");
        s.off_adv_dither_min_dist = TryFindFieldOffsetOnType(md, s.t_dither_module_config, "ADVDitherMinDistance");
        s.off_adv_dither_max_dist = TryFindFieldOffsetOnType(md, s.t_dither_module_config, "ADVDitherMaxDistance");
        s.off_dlg_dither_alpha_min =
            TryFindFieldOffsetOnType(md, s.t_dither_module_config, "DialogModeDitherAlphaMinValue");
        s.off_dlg_dither_min_dist = TryFindFieldOffsetOnType(md, s.t_dither_module_config, "DialogModeDitherMinDistance");
        s.off_dlg_dither_max_dist = TryFindFieldOffsetOnType(md, s.t_dither_module_config, "DialogModeDitherMaxDistance");
    }

    s.has_render_scale = (s.gs_get_current_rp.code != nullptr && s.off_asset_crp_settings != 0 &&
                          s.off_gset_render_scale != 0);
    s.has_dlss = (s.gs_get_current_rp.code != nullptr && s.off_asset_crp_settings != 0 &&
                  s.off_gset_dlss_settings != 0 && s.off_dlss_quality != 0);
    s.has_aa = (s.gs_get_current_rp.code != nullptr && s.off_asset_crp_settings != 0 &&
                s.off_gset_post_process != 0 && s.off_pp_enable_taa != 0 && s.off_pp_enable_fxaa != 0);
    s.has_capsule_ao = (s.gs_get_current_rp.code != nullptr && s.off_asset_crp_settings != 0 &&
                        s.off_gset_enable_capsule_ao != 0);
    s.has_hiz = (s.shader_prop_to_id.code != nullptr && s.shader_set_global_int.code != nullptr);
    s.has_dither = static_cast<bool>(s.t_dither_module_config) && s.res_find_objects_of_type_all.code != nullptr &&
                   s.arr_get_length.code != nullptr && s.arr_get_value.code != nullptr &&
                   s.off_dither_close_open != 0;
}

GraphicsOverrides::~GraphicsOverrides() {
    if (state_ && state_->runtime_ui_atlas_disabled) {
        RuntimeUiAtlasCtl().disable_count.fetch_sub(1, std::memory_order_acq_rel);
        state_->runtime_ui_atlas_disabled = false;
    }
    delete state_;
}

void GraphicsOverrides::BindRoots(ManagedRoots* roots) noexcept {
    state_->roots = roots;
}

bool GraphicsOverrides::HasRenderScale() const noexcept { return state_->has_render_scale; }
bool GraphicsOverrides::HasDlss() const noexcept { return state_->has_dlss; }
bool GraphicsOverrides::HasAntiAliasing() const noexcept { return state_->has_aa; }
bool GraphicsOverrides::HasCapsuleAo() const noexcept { return state_->has_capsule_ao; }
bool GraphicsOverrides::HasStereoHiz() const noexcept { return state_->has_hiz; }
bool GraphicsOverrides::HasDither() const noexcept { return state_->has_dither; }
bool GraphicsOverrides::HasRuntimeUiAtlas() const noexcept {
    if (!state_->metadata)
        return false;
    return EnsureRuntimeUiAtlasResolved(*state_->metadata, state_->log);
}
bool GraphicsOverrides::IsRenderScaleOverridden() const noexcept { return state_->rs_overridden; }
bool GraphicsOverrides::IsDitherSuppressed() const noexcept { return state_->dither_suppressed; }
bool GraphicsOverrides::IsStereoHizDisabled() const noexcept { return state_->hiz_disabled; }
bool GraphicsOverrides::IsRuntimeUiAtlasDisabled() const noexcept { return state_->runtime_ui_atlas_disabled; }
AntiAliasingMode GraphicsOverrides::ActiveAntiAliasing() const noexcept { return state_->active_aa; }

bool GraphicsOverrides::SetRenderScale(bool enable, float scale) noexcept {
    auto& s = *state_;
    if (!s.has_render_scale)
        return false;
    if (!enable) {
        if (!s.rs_overridden)
            return true;
        if (void* owner = s.ResolveOwnerTarget(s.rs_owner_root))
            (void)SafeWriteField(owner, s.off_gset_render_scale, s.saved_rs);
        if (s.log)
            s.log("GraphicsOverrides: restored native RenderScale -> " + std::to_string(s.saved_rs));
        s.SafeReleaseRoot(s.rs_owner_root);
        s.rs_overridden = false;
        return true;
    }

    void* gset = s.ResolveCurrentCrpSettings();
    if (!gset)
        return false;
    void* prev_owner = s.ResolveOwnerTarget(s.rs_owner_root);
    if (s.rs_overridden && prev_owner != gset) {
        if (prev_owner)
            (void)SafeWriteField(prev_owner, s.off_gset_render_scale, s.saved_rs);
        s.SafeReleaseRoot(s.rs_owner_root);
        s.rs_overridden = false;
    }
    float cur = 1.0f;
    if (!SafeReadField(gset, s.off_gset_render_scale, cur))
        return false;
    if (!s.rs_overridden) {
        ManagedRootId new_root = s.KeepRootSafe(gset);
        if (!new_root)
            return false;
        s.saved_rs = cur;
        s.rs_owner_root = new_root;
        s.rs_overridden = true;
        if (s.log) {
            s.log("GraphicsOverrides: VR took ownership of RenderScale (" + std::to_string(cur) + " -> " +
                  std::to_string(scale) + ")");
        }
    }
    if (std::abs(cur - scale) > 1e-4f)
        return SafeWriteField(gset, s.off_gset_render_scale, scale);
    return true;
}

bool GraphicsOverrides::SetDlssSuppressed(bool suppress) noexcept {
    auto& s = *state_;
    if (!s.has_dlss)
        return false;
    if (!suppress) {
        if (!s.dlss_suppressed)
            return true;
        if (void* owner = s.ResolveOwnerTarget(s.dlss_owner_root))
            (void)SafeWriteField(owner, s.off_dlss_quality, s.saved_dlss);
        if (s.log)
            s.log("GraphicsOverrides: restored DLSS Quality -> " + std::to_string(s.saved_dlss));
        s.SafeReleaseRoot(s.dlss_owner_root);
        s.dlss_suppressed = false;
        return true;
    }

    void* gset = s.ResolveCurrentCrpSettings();
    void* dlss = nullptr;
    if (!gset || !SafeReadField(gset, s.off_gset_dlss_settings, dlss) || !dlss)
        return false;
    void* prev_owner = s.ResolveOwnerTarget(s.dlss_owner_root);
    if (s.dlss_suppressed && prev_owner != dlss) {
        if (prev_owner)
            (void)SafeWriteField(prev_owner, s.off_dlss_quality, s.saved_dlss);
        s.SafeReleaseRoot(s.dlss_owner_root);
        s.dlss_suppressed = false;
    }
    std::int32_t cur = 0;
    if (!SafeReadField(dlss, s.off_dlss_quality, cur))
        return false;
    if (!s.dlss_suppressed) {
        ManagedRootId new_root = s.KeepRootSafe(dlss);
        if (!new_root)
            return false;
        s.saved_dlss = cur;
        s.dlss_owner_root = new_root;
        s.dlss_suppressed = true;
        if (cur != 0 && s.log)
            s.log("GraphicsOverrides: suppressed DLSS Quality (" + std::to_string(cur) + " -> 0)");
    }
    if (cur != 0) {
        const std::int32_t zero = 0;
        return SafeWriteField(dlss, s.off_dlss_quality, zero);
    }
    return true;
}

bool GraphicsOverrides::SetAntiAliasing(AntiAliasingMode mode) noexcept {
    auto& s = *state_;
    if (!s.has_aa)
        return false;
    if (mode == AntiAliasingMode::Native) {
        if (s.aa_saved) {
            if (void* owner = s.ResolveOwnerTarget(s.aa_owner_root)) {
                (void)SafeWriteField(owner, s.off_pp_enable_taa, s.saved_taa);
                (void)SafeWriteField(owner, s.off_pp_enable_fxaa, s.saved_fxaa);
            }
            s.SafeReleaseRoot(s.aa_owner_root);
            s.aa_saved = false;
        }
        s.active_aa = AntiAliasingMode::Native;
        return true;
    }

    void* gset = s.ResolveCurrentCrpSettings();
    void* pp = nullptr;
    if (!gset || !SafeReadField(gset, s.off_gset_post_process, pp) || !pp)
        return false;
    void* prev_owner = s.ResolveOwnerTarget(s.aa_owner_root);
    if (s.aa_saved && prev_owner != pp) {
        if (prev_owner) {
            (void)SafeWriteField(prev_owner, s.off_pp_enable_taa, s.saved_taa);
            (void)SafeWriteField(prev_owner, s.off_pp_enable_fxaa, s.saved_fxaa);
        }
        s.SafeReleaseRoot(s.aa_owner_root);
        s.aa_saved = false;
    }
    if (!s.aa_saved) {
        std::uint8_t cur_taa = 0, cur_fxaa = 0;
        if (!SafeReadField(pp, s.off_pp_enable_taa, cur_taa) || !SafeReadField(pp, s.off_pp_enable_fxaa, cur_fxaa))
            return false;
        ManagedRootId new_root = s.KeepRootSafe(pp);
        if (!new_root)
            return false;
        s.saved_taa = cur_taa;
        s.saved_fxaa = cur_fxaa;
        s.aa_owner_root = new_root;
        s.aa_saved = true;
        if (!s.aa_logged && s.log) {
            s.aa_logged = true;
            s.log("GraphicsOverrides: captured native AA (TAA=" + std::to_string(cur_taa) +
                  ", FXAA=" + std::to_string(cur_fxaa) + ")");
        }
    }
    const std::uint8_t want_taa = 0u;
    const std::uint8_t want_fxaa = (mode == AntiAliasingMode::SpatialFxaa) ? 1u : 0u;
    const bool ok = SafeWriteField(pp, s.off_pp_enable_taa, want_taa) &&
                    SafeWriteField(pp, s.off_pp_enable_fxaa, want_fxaa);
    if (ok)
        s.active_aa = mode;
    return ok;
}

bool GraphicsOverrides::SetCapsuleAoDisabled(bool disable) noexcept {
    auto& s = *state_;
    if (!s.has_capsule_ao)
        return false;
    if (!disable) {
        if (!s.ao_disabled)
            return true;
        if (void* owner = s.ResolveOwnerTarget(s.ao_owner_root))
            (void)SafeWriteField(owner, s.off_gset_enable_capsule_ao, s.saved_ao);
        s.SafeReleaseRoot(s.ao_owner_root);
        s.ao_disabled = false;
        return true;
    }

    void* gset = s.ResolveCurrentCrpSettings();
    if (!gset)
        return false;
    void* prev_owner = s.ResolveOwnerTarget(s.ao_owner_root);
    if (s.ao_disabled && prev_owner != gset) {
        if (prev_owner)
            (void)SafeWriteField(prev_owner, s.off_gset_enable_capsule_ao, s.saved_ao);
        s.SafeReleaseRoot(s.ao_owner_root);
        s.ao_disabled = false;
    }
    std::uint8_t cur = 0;
    if (!SafeReadField(gset, s.off_gset_enable_capsule_ao, cur))
        return false;
    if (!s.ao_disabled) {
        ManagedRootId new_root = s.KeepRootSafe(gset);
        if (!new_root)
            return false;
        s.saved_ao = cur;
        s.ao_owner_root = new_root;
        s.ao_disabled = true;
    }
    const std::uint8_t zero = 0u;
    return SafeWriteField(gset, s.off_gset_enable_capsule_ao, zero);
}

bool GraphicsOverrides::SetStereoHizDisabled(bool disable) noexcept {
    auto& s = *state_;
    if (!s.has_hiz)
        return false;
    if (!s.hiz_ids_resolved) {
        if (!s.metadata)
            return false;
        try {
            const auto st = s.metadata->NewStringUtf8("_CloseHizTest");
            const auto sc = s.metadata->NewStringUtf8("_CloseHizCull");
            if (st.call.returned && st.object)
                (void)native::Call(s.shader_prop_to_id, &s.hiz_test_id, st.object);
            if (sc.call.returned && sc.object)
                (void)native::Call(s.shader_prop_to_id, &s.hiz_cull_id, sc.object);
            s.hiz_ids_resolved = (s.hiz_test_id != 0 && s.hiz_cull_id != 0);
            if (s.hiz_ids_resolved && s.log) {
                s.log("GraphicsOverrides: resolved stereo Hi-Z globals (_CloseHizTest=" +
                      std::to_string(s.hiz_test_id) + ", _CloseHizCull=" + std::to_string(s.hiz_cull_id) + ")");
            }
        } catch (...) {
            return false;
        }
    }
    if (!s.hiz_ids_resolved)
        return false;

    if (disable) {
        if (!s.hiz_disabled) {
            s.saved_hiz_test = 0;
            s.saved_hiz_cull = 0;
            if (s.shader_get_global_int.code) {
                (void)native::Call(s.shader_get_global_int, &s.saved_hiz_test, s.hiz_test_id);
                (void)native::Call(s.shader_get_global_int, &s.saved_hiz_cull, s.hiz_cull_id);
            }
        }
        const bool ok = native::CallVoid(s.shader_set_global_int, s.hiz_test_id, static_cast<std::int32_t>(1)).returned &&
                        native::CallVoid(s.shader_set_global_int, s.hiz_cull_id, static_cast<std::int32_t>(1)).returned;
        if (ok)
            s.hiz_disabled = true;
        return ok;
    }

    if (!s.hiz_disabled)
        return true;
    (void)native::CallVoid(s.shader_set_global_int, s.hiz_test_id, s.saved_hiz_test);
    (void)native::CallVoid(s.shader_set_global_int, s.hiz_cull_id, s.saved_hiz_cull);
    s.hiz_disabled = false;
    return true;
}

bool GraphicsOverrides::SetCloseCameraDitherSuppressed(bool suppress) noexcept {
    auto& s = *state_;
    if (!s.has_dither || !s.roots)
        return false;

    auto write_suppressed = [&](void* obj) {
        const std::uint8_t zero_b = 0;
        const float zero_f = 0.0f;
        const float one_f = 1.0f;
        (void)SafeWriteField(obj, s.off_dither_close_open, zero_b);
        (void)SafeWriteField(obj, s.off_dither_min_dist, zero_f);
        (void)SafeWriteField(obj, s.off_dither_max_dist, zero_f);
        (void)SafeWriteField(obj, s.off_adv_dither_alpha_min, one_f);
        (void)SafeWriteField(obj, s.off_adv_dither_min_dist, zero_f);
        (void)SafeWriteField(obj, s.off_adv_dither_max_dist, zero_f);
        (void)SafeWriteField(obj, s.off_dlg_dither_alpha_min, one_f);
        (void)SafeWriteField(obj, s.off_dlg_dither_min_dist, zero_f);
        (void)SafeWriteField(obj, s.off_dlg_dither_max_dist, zero_f);
    };

    if (!suppress) {
        if (!s.dither_suppressed && s.saved_dither.empty())
            return true;
        for (auto& e : s.saved_dither) {
            if (void* obj = s.ResolveRoot(e.root); obj && s.IsAlive(obj)) {
                (void)SafeWriteField(obj, s.off_dither_close_open, e.close_open);
                (void)SafeWriteField(obj, s.off_dither_min_dist, e.min_dist);
                (void)SafeWriteField(obj, s.off_dither_max_dist, e.max_dist);
                (void)SafeWriteField(obj, s.off_adv_dither_alpha_min, e.adv_alpha_min);
                (void)SafeWriteField(obj, s.off_adv_dither_min_dist, e.adv_min_dist);
                (void)SafeWriteField(obj, s.off_adv_dither_max_dist, e.adv_max_dist);
                (void)SafeWriteField(obj, s.off_dlg_dither_alpha_min, e.dlg_alpha_min);
                (void)SafeWriteField(obj, s.off_dlg_dither_min_dist, e.dlg_min_dist);
                (void)SafeWriteField(obj, s.off_dlg_dither_max_dist, e.dlg_max_dist);
            }
            s.SafeReleaseRoot(e.root);
        }
        s.saved_dither.clear();
        s.dither_suppressed = false;
        if (s.log)
            s.log("GraphicsOverrides: restored DitherModuleConfig close-camera dither");
        return true;
    }

    if (s.dither_suppressed) {
        bool any_alive = false;
        for (const auto& e : s.saved_dither) {
            if (void* obj = s.ResolveRoot(e.root); obj && s.IsAlive(obj)) {
                any_alive = true;
                write_suppressed(obj);
            }
        }
        if (any_alive)
            return true;
        for (auto& e : s.saved_dither)
            s.SafeReleaseRoot(e.root);
        s.saved_dither.clear();
        s.dither_suppressed = false;
    }

    if (!s.metadata)
        return false;
    try {
        const auto dmc_type = s.metadata->ManagedType(s.t_dither_module_config);
        if (!dmc_type.call.returned || !dmc_type.object)
            return false;
        void* arr = nullptr;
        if (!native::Call(s.res_find_objects_of_type_all, &arr, dmc_type.object).returned || !arr)
            return false;
        std::int32_t len = 0;
        if (!native::Call(s.arr_get_length, &len, arr).returned || len <= 0)
            return false;

        const std::int32_t capped = std::min<std::int32_t>(len, 16);
        for (std::int32_t i = 0; i < capped; ++i) {
            void* obj = nullptr;
            if (!native::Call(s.arr_get_value, &obj, arr, i).returned || !obj || !s.IsAlive(obj))
                continue;
            const ManagedRootId rid = s.KeepRootSafe(obj);
            if (!rid)
                continue;
            State::SavedDitherEntry e{};
            e.root = rid;
            (void)SafeReadField(obj, s.off_dither_close_open, e.close_open);
            (void)SafeReadField(obj, s.off_dither_min_dist, e.min_dist);
            (void)SafeReadField(obj, s.off_dither_max_dist, e.max_dist);
            (void)SafeReadField(obj, s.off_adv_dither_alpha_min, e.adv_alpha_min);
            (void)SafeReadField(obj, s.off_adv_dither_min_dist, e.adv_min_dist);
            (void)SafeReadField(obj, s.off_adv_dither_max_dist, e.adv_max_dist);
            (void)SafeReadField(obj, s.off_dlg_dither_alpha_min, e.dlg_alpha_min);
            (void)SafeReadField(obj, s.off_dlg_dither_min_dist, e.dlg_min_dist);
            (void)SafeReadField(obj, s.off_dlg_dither_max_dist, e.dlg_max_dist);
            s.saved_dither.push_back(e);
            write_suppressed(obj);
        }

        if (!s.saved_dither.empty()) {
            s.dither_suppressed = true;
            if (!s.dither_logged && s.log) {
                s.dither_logged = true;
                s.log("GraphicsOverrides: globally suppressed close-camera dither on " +
                      std::to_string(s.saved_dither.size()) + " GC-rooted DitherModuleConfig asset(s)");
            }
            return true;
        }
    } catch (...) {
    }
    return false;
}

bool GraphicsOverrides::SetRuntimeUiAtlasDisabled(bool disable) noexcept {
    auto& s = *state_;
    if (!disable) {
        if (!s.runtime_ui_atlas_disabled)
            return true;
        const int remaining = RuntimeUiAtlasCtl().disable_count.fetch_sub(1, std::memory_order_acq_rel) - 1;
        s.runtime_ui_atlas_disabled = false;
        if (s.log) {
            s.log("GraphicsOverrides: restored RuntimeAtlas dynamic UI atlasing (active_suppressors=" +
                  std::to_string(remaining) + ")");
        }
        return true;
    }
    if (s.runtime_ui_atlas_disabled)
        return true;
    if (!s.metadata || !EnsureRuntimeUiAtlasResolved(*s.metadata, s.log))
        return false;
    if (!EnsureRuntimeUiAtlasHooksInstalled(s.log))
        return false;
    const int active = RuntimeUiAtlasCtl().disable_count.fetch_add(1, std::memory_order_acq_rel) + 1;
    s.runtime_ui_atlas_disabled = true;
    if (s.log) {
        auto& ctl = RuntimeUiAtlasCtl();
        s.log("GraphicsOverrides: disabled RuntimeAtlas dynamic UI atlasing (try_get_hook=" +
              std::string(ctl.try_get_target ? "1" : "0") + ", active_suppressors=" + std::to_string(active) + ")");
    }
    return true;
}

void GraphicsOverrides::RestoreAll() noexcept {
    (void)SetRuntimeUiAtlasDisabled(false);
    (void)SetCloseCameraDitherSuppressed(false);
    (void)SetStereoHizDisabled(false);
    (void)SetCapsuleAoDisabled(false);
    (void)SetAntiAliasing(AntiAliasingMode::Native);
    (void)SetDlssSuppressed(false);
    (void)SetRenderScale(false);
}

} // namespace hksr::api
