#include "EngineFrameHookBridge.hpp"
#include "../../src/platform/NativeHooks.hpp"
#include "../../src/runtime/RuntimeDiagnosticDispatch.hpp"
#include <hksr/native/Invocation.hpp>
#include <hksr/native/MetadataReader.hpp>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace hksr::api::detail {
namespace {

using LoopFn = void (*)() noexcept;

struct PlayerLoopSystemInternalRaw {
    void* type;
    void* updateDelegate;
    void* updateFunction;
    void* loopConditionFunction;
    std::int32_t numSubSystems;
    std::int32_t pad;
};
static_assert(sizeof(PlayerLoopSystemInternalRaw) == 40, "PlayerLoopSystemInternal must be 40 bytes on x64");

constexpr std::size_t kInvalidHookIdx = (std::numeric_limits<std::size_t>::max)();

NativeHooks g_hooks;
std::size_t g_idx_canvas = kInvalidHookIdx;
std::size_t g_idx_event_system = kInvalidHookIdx;
std::size_t g_idx_cpp_pre_update = kInvalidHookIdx;

EngineTickCallback g_tick = nullptr;
RuntimeMetadata* g_metadata = nullptr;
RuntimeType g_t_plsi{};
RuntimeType g_t_script_late{};
RuntimeType g_t_pre_late{};
Method g_get_current{};
Method g_set_current{};
Method g_create_array{};
Method g_time_unscaled_dt{};
std::atomic<bool> g_bootstrap_attempted{false};
std::atomic<bool> g_player_loop_installed{false};
std::atomic<LoopFn> g_slot_engine_tick{nullptr};
thread_local bool g_in_engine_tick = false;

Method TryResolve(RuntimeMetadata& md, const char* ns, const char* type, const char* name, const char* ret,
                  std::initializer_list<const char*> params, MethodKind kind) noexcept {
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

bool ReadManagedArrayHeader(void* arr, std::size_t& out_len, void*& out_data) noexcept {
    out_len = 0;
    out_data = nullptr;
    if (!arr)
        return false;
    const auto* base = static_cast<const unsigned char*>(arr);
    std::uint64_t len = 0;
    if (!native::CopyMemoryChecked(&len, base + 0x18, sizeof(len)))
        return false;
    if (len == 0 || len > 8192u)
        return false;
    out_len = static_cast<std::size_t>(len);
    out_data = const_cast<unsigned char*>(base + 0x20);
    return true;
}

float ReadDeltaTime() noexcept {
    float dt = 1.0f / 60.0f;
    if (g_time_unscaled_dt.code) {
        float sample = 0.0f;
        if (native::Call(g_time_unscaled_dt, &sample).returned && sample >= 0.0f && sample < 10.0f)
            dt = sample;
    }
    return dt;
}

void FireEngineTick() noexcept {
    if (g_in_engine_tick || !g_tick)
        return;
    g_in_engine_tick = true;
    try {
        g_tick(ReadDeltaTime());
    } catch (...) {
    }
    g_in_engine_tick = false;
}

void OnPlayerLoopEngineTick() noexcept {
    FireEngineTick();
}

void EmitBootstrapDiagnostic(const char* trigger, bool ok, const std::string& detail) noexcept {
    try {
        RuntimeDiagnostic ev;
        ev.phase = ok ? RuntimeDiagnosticPhase::End : RuntimeDiagnosticPhase::Failed;
        ev.operation = "engine-frame.bootstrap";
        ev.detail = std::string("trigger=") + trigger + " " + detail;
        DispatchRuntimeDiagnostic(ev);
    } catch (...) {
    }
}

bool InstallPreLateUpdateSlot(std::string& diag) noexcept {
    if (!g_metadata || !g_t_plsi || (!g_t_script_late && !g_t_pre_late) || !g_get_current.code ||
        !g_set_current.code || !g_create_array.code) {
        diag = "missing_bindings";
        return false;
    }
    try {
        const auto plsi_type = g_metadata->ManagedType(g_t_plsi);
        if (!plsi_type.call.returned || !plsi_type.object) {
            diag = "plsi_type_failed";
            return false;
        }

        void* script_late_obj = nullptr;
        if (g_t_script_late) {
            const auto st = g_metadata->ManagedType(g_t_script_late);
            if (st.call.returned && st.object)
                script_late_obj = st.object;
        }
        void* pre_late_obj = nullptr;
        if (g_t_pre_late) {
            const auto pt = g_metadata->ManagedType(g_t_pre_late);
            if (pt.call.returned && pt.object)
                pre_late_obj = pt.object;
        }
        if (!script_late_obj && !pre_late_obj) {
            diag = "anchor_types_failed";
            return false;
        }

        void* cur_arr = nullptr;
        if (!native::Call(g_get_current, &cur_arr).returned || !cur_arr) {
            diag = "get_current_failed";
            return false;
        }

        std::size_t cur_len = 0;
        void* cur_data = nullptr;
        if (!ReadManagedArrayHeader(cur_arr, cur_len, cur_data) || cur_len < 16u || !cur_data) {
            diag = "bad_cur_array len=" + std::to_string(cur_len);
            return false;
        }

        std::vector<PlayerLoopSystemInternalRaw> cur(cur_len);
        if (!native::CopyMemoryChecked(cur.data(), cur_data, cur_len * sizeof(PlayerLoopSystemInternalRaw))) {
            diag = "copy_cur_failed";
            return false;
        }

        void* const fn_ptr = static_cast<void*>(&g_slot_engine_tick);
        std::size_t script_late_idx = 0;
        std::size_t pre_late_idx = 0;
        bool already_present = false;
        for (std::size_t i = 1; i < cur_len; ++i) {
            if (cur[i].updateFunction == fn_ptr)
                already_present = true;
            if (script_late_obj && cur[i].type == script_late_obj)
                script_late_idx = i;
            if (pre_late_obj && cur[i].type == pre_late_obj)
                pre_late_idx = i;
        }
        if (already_present) {
            g_slot_engine_tick.store(&OnPlayerLoopEngineTick, std::memory_order_release);
            diag = "already_present cur_len=" + std::to_string(cur_len);
            return true;
        }

        // Prefer inserting directly after PreLateUpdate.ScriptRunBehaviourLateUpdate (so GameWorld.LateUpdate
        // runs first when present, and we still run strictly before PostLateUpdate / FinishFrameRendering).
        std::size_t insert_after_inclusive = 0;
        std::size_t anchor_idx = 0;
        bool include_anchor_self = false;
        if (script_late_idx > 0) {
            const std::size_t span =
                1u + static_cast<std::size_t>(std::max<std::int32_t>(0, cur[script_late_idx].numSubSystems));
            if (script_late_idx + span > cur_len) {
                diag = "bad_script_late_span";
                return false;
            }
            insert_after_inclusive = script_late_idx + span - 1u;
            anchor_idx = script_late_idx;
            include_anchor_self = false;
        } else if (pre_late_idx > 0) {
            const std::size_t span =
                1u + static_cast<std::size_t>(std::max<std::int32_t>(0, cur[pre_late_idx].numSubSystems));
            if (pre_late_idx + span > cur_len) {
                diag = "bad_pre_late_span";
                return false;
            }
            insert_after_inclusive = pre_late_idx + span - 1u;
            anchor_idx = pre_late_idx;
            include_anchor_self = true;
        } else {
            diag = "anchors_not_in_loop cur_len=" + std::to_string(cur_len);
            return false;
        }

        const std::size_t next_len = cur_len + 1u;
        void* new_arr = nullptr;
        if (!native::Call(g_create_array, &new_arr, plsi_type.object, static_cast<std::int32_t>(next_len)).returned ||
            !new_arr) {
            diag = "create_array_failed";
            return false;
        }

        std::size_t alloc_len = 0;
        void* new_data = nullptr;
        if (!ReadManagedArrayHeader(new_arr, alloc_len, new_data) || alloc_len != next_len || !new_data) {
            diag = "bad_new_array";
            return false;
        }

        std::vector<PlayerLoopSystemInternalRaw> next;
        next.reserve(next_len);
        for (std::size_t i = 0; i < cur_len; ++i) {
            PlayerLoopSystemInternalRaw item = cur[i];
            const std::size_t end_i = i + static_cast<std::size_t>(std::max<std::int32_t>(0, item.numSubSystems));
            if (include_anchor_self) {
                if (i <= anchor_idx && end_i >= insert_after_inclusive)
                    item.numSubSystems += 1;
            } else {
                if (item.numSubSystems > 0 && i < anchor_idx && end_i >= insert_after_inclusive)
                    item.numSubSystems += 1;
            }
            next.push_back(item);
            if (i == insert_after_inclusive)
                next.push_back(PlayerLoopSystemInternalRaw{nullptr, nullptr, fn_ptr, nullptr, 0, 0});
        }

        if (next.size() != next_len ||
            next[0].numSubSystems != static_cast<std::int32_t>(next.size() - 1u) ||
            !native::CopyMemoryChecked(new_data, next.data(), next.size() * sizeof(PlayerLoopSystemInternalRaw))) {
            diag = "copy_next_failed";
            return false;
        }

        g_slot_engine_tick.store(&OnPlayerLoopEngineTick, std::memory_order_release);
        if (!native::CallVoid(g_set_current, new_arr).returned) {
            g_slot_engine_tick.store(nullptr, std::memory_order_release);
            diag = "set_current_failed";
            return false;
        }
        diag = "installed cur_len=" + std::to_string(cur_len) + " script_late=" + std::to_string(script_late_idx) +
               " pre_late=" + std::to_string(pre_late_idx) + " insert_after=" +
               std::to_string(insert_after_inclusive);
        return true;
    } catch (...) {
        g_slot_engine_tick.store(nullptr, std::memory_order_release);
        diag = "exception";
        return false;
    }
}

void HandleBootstrapMainThread(const char* trigger, bool allow_direct_fallback) noexcept {
    if (!g_bootstrap_attempted.exchange(true, std::memory_order_acq_rel)) {
        std::string diag;
        const bool ok = InstallPreLateUpdateSlot(diag);
        EmitBootstrapDiagnostic(trigger, ok, diag);
        if (ok) {
            g_player_loop_installed.store(true, std::memory_order_release);
            return;
        }
    }
    if (allow_direct_fallback && !g_player_loop_installed.load(std::memory_order_acquire))
        FireEngineTick();
}

void __fastcall DetourSendWillRenderCanvases(void* method_info) {
    const auto original = reinterpret_cast<void(__fastcall*)(void*)>(g_hooks.Original(g_idx_canvas));
    original(method_info);
    if (!g_player_loop_installed.load(std::memory_order_relaxed))
        HandleBootstrapMainThread("Canvas.SendWillRenderCanvases", /*allow_direct_fallback=*/true);
}

void __fastcall DetourEventSystemUpdate(void* self, void* method_info) {
    const auto original = reinterpret_cast<void(__fastcall*)(void*, void*)>(g_hooks.Original(g_idx_event_system));
    original(self, method_info);
    if (!g_player_loop_installed.load(std::memory_order_relaxed))
        HandleBootstrapMainThread("EventSystem.Update", /*allow_direct_fallback=*/true);
}

void __fastcall DetourCppPipelinePreUpdate(void* self, void* method_info) {
    const auto original = reinterpret_cast<void(__fastcall*)(void*, void*)>(g_hooks.Original(g_idx_cpp_pre_update));
    original(self, method_info);
    if (!g_player_loop_installed.load(std::memory_order_relaxed))
        HandleBootstrapMainThread("CPPPipeline._PreUpdate", /*allow_direct_fallback=*/false);
}

} // namespace

bool EngineFrameBridgePending() {
    return g_hooks.HasEntries();
}

bool EngineFrameBridgeReady() {
    return g_hooks.Ready();
}

void BindEngineFrameBridge(RuntimeMetadata& metadata, EngineTickCallback tick, std::vector<std::string>& errors) {
    if (!tick || g_hooks.HasEntries())
        return;

    std::vector<HookSpec> specs;
    g_idx_canvas = kInvalidHookIdx;
    g_idx_event_system = kInvalidHookIdx;
    g_idx_cpp_pre_update = kInvalidHookIdx;

    if (const auto m = TryResolve(metadata, "UnityEngine", "Canvas", "SendWillRenderCanvases", "System.Void", {},
                                  MethodKind::Static);
        m.code) {
        g_idx_canvas = specs.size();
        specs.push_back({"Canvas.SendWillRenderCanvases", m.code,
                         reinterpret_cast<void*>(&DetourSendWillRenderCanvases)});
    }
    if (const auto m = TryResolve(metadata, "UnityEngine.EventSystems", "EventSystem", "Update", "System.Void", {},
                                  MethodKind::Instance);
        m.code) {
        g_idx_event_system = specs.size();
        specs.push_back({"EventSystem.Update", m.code, reinterpret_cast<void*>(&DetourEventSystemUpdate)});
    }
    if (const auto m =
            TryResolve(metadata, "RPG.CustomRP", "CPPPipeline", "_PreUpdate", "System.Void", {}, MethodKind::Instance);
        m.code) {
        g_idx_cpp_pre_update = specs.size();
        specs.push_back({"CPPPipeline._PreUpdate", m.code, reinterpret_cast<void*>(&DetourCppPipelinePreUpdate)});
    }

    if (specs.empty()) {
        errors.push_back("EngineFrameBridge: no main-thread bootstrap target could be resolved");
        return;
    }

    g_metadata = &metadata;
    g_tick = tick;
    g_time_unscaled_dt = TryResolve(metadata, "UnityEngine", "Time", "get_unscaledDeltaTime", "System.Single", {},
                                    MethodKind::Static);
    g_t_plsi = TryFindType(metadata, "UnityEngine.LowLevel", "PlayerLoopSystemInternal");
    g_t_script_late = TryFindType(metadata, "UnityEngine.PlayerLoop", "PreLateUpdate/ScriptRunBehaviourLateUpdate");
    if (!g_t_script_late)
        g_t_script_late = TryFindType(metadata, "UnityEngine.PlayerLoop", "PreLateUpdate+ScriptRunBehaviourLateUpdate");
    if (!g_t_script_late)
        g_t_script_late = TryFindType(metadata, "UnityEngine.PlayerLoop", "PreLateUpdate.ScriptRunBehaviourLateUpdate");
    g_t_pre_late = TryFindType(metadata, "UnityEngine.PlayerLoop", "PreLateUpdate");
    g_get_current = TryResolve(metadata, "UnityEngine.LowLevel", "PlayerLoop", "GetCurrentPlayerLoopInternal",
                               "UnityEngine.LowLevel.PlayerLoopSystemInternal[]", {}, MethodKind::Static);
    g_set_current = TryResolve(metadata, "UnityEngine.LowLevel", "PlayerLoop", "SetPlayerLoopInternal", "System.Void",
                               {"UnityEngine.LowLevel.PlayerLoopSystemInternal[]"}, MethodKind::Static);
    g_create_array = TryResolve(metadata, "System", "Array", "CreateInstance", "System.Array",
                                {"System.Type", "System.Int32"}, MethodKind::Static);

    g_hooks.Bind(specs);
}

} // namespace hksr::api::detail
