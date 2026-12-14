#include <hksr/unity/PlayerLoop.hpp>
#include <hksr/metadata/RuntimeMetadata.hpp>
#include <hksr/native/Invocation.hpp>
#include <hksr/native/MetadataReader.hpp>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <vector>

namespace hksr::api {
namespace {

using LoopFn = void (*)() noexcept;

// Pinned static slots so Unity's native PlayerLoop never holds a dangling function-pointer address
// even if SetPlayerLoopInternal fails during teardown.
std::atomic<LoopFn> g_slot_pre_skin{nullptr};
std::atomic<LoopFn> g_slot_pre_finish{nullptr};
std::atomic<LoopFn> g_slot_post_finish{nullptr};
std::atomic<void*> g_active_owner{nullptr};

// Unity 2019.4 x64 PlayerLoopSystemInternal layout (40 bytes)
struct PlayerLoopSystemInternalRaw {
    void* type;
    void* updateDelegate;
    void* updateFunction;
    void* loopConditionFunction;
    std::int32_t numSubSystems;
    std::int32_t pad;
};
static_assert(sizeof(PlayerLoopSystemInternalRaw) == 40, "PlayerLoopSystemInternal must be 40 bytes on x64");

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

} // namespace

struct PlayerLoopCallbacks::State {
    RuntimeMetadata* metadata = nullptr;
    RuntimeType t_plsi{};
    RuntimeType t_finish{};
    RuntimeType t_skin{};
    Method get_current{};
    Method set_current{};
    Method create_array{};
    bool available = false;
    bool installed = false;
    PlayerLoopCapabilities caps{};
};

PlayerLoopCallbacks::PlayerLoopCallbacks(RuntimeMetadata& metadata) : state_(new State) {
    auto& s = *state_;
    s.metadata = &metadata;
    s.t_plsi = TryFindType(metadata, "UnityEngine.LowLevel", "PlayerLoopSystemInternal");
    s.t_finish = TryFindType(metadata, "UnityEngine.PlayerLoop", "PostLateUpdate/FinishFrameRendering");
    if (!s.t_finish)
        s.t_finish = TryFindType(metadata, "UnityEngine.PlayerLoop", "PostLateUpdate+FinishFrameRendering");
    if (!s.t_finish)
        s.t_finish = TryFindType(metadata, "UnityEngine.PlayerLoop", "PostLateUpdate.FinishFrameRendering");

    s.t_skin = TryFindType(metadata, "UnityEngine.PlayerLoop", "PostLateUpdate/UpdateAllSkinnedMeshes");
    if (!s.t_skin)
        s.t_skin = TryFindType(metadata, "UnityEngine.PlayerLoop", "PostLateUpdate+UpdateAllSkinnedMeshes");
    if (!s.t_skin)
        s.t_skin = TryFindType(metadata, "UnityEngine.PlayerLoop", "PostLateUpdate.UpdateAllSkinnedMeshes");

    s.get_current = TryResolve(metadata, "UnityEngine.LowLevel", "PlayerLoop", "GetCurrentPlayerLoopInternal",
                               "UnityEngine.LowLevel.PlayerLoopSystemInternal[]", {}, MethodKind::Static);
    s.set_current = TryResolve(metadata, "UnityEngine.LowLevel", "PlayerLoop", "SetPlayerLoopInternal",
                               "System.Void", {"UnityEngine.LowLevel.PlayerLoopSystemInternal[]"}, MethodKind::Static);
    s.create_array = TryResolve(metadata, "System", "Array", "CreateInstance", "System.Array",
                                {"System.Type", "System.Int32"}, MethodKind::Static);

    s.available = static_cast<bool>(s.t_plsi) && static_cast<bool>(s.t_finish) &&
                  s.get_current.code != nullptr && s.set_current.code != nullptr &&
                  s.create_array.code != nullptr;
}

PlayerLoopCallbacks::~PlayerLoopCallbacks() {
    void* expected = state_;
    if (g_active_owner.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel)) {
        g_slot_pre_skin.store(nullptr, std::memory_order_release);
        g_slot_pre_finish.store(nullptr, std::memory_order_release);
        g_slot_post_finish.store(nullptr, std::memory_order_release);
    }
    delete state_;
}

bool PlayerLoopCallbacks::IsAvailable() const noexcept {
    return state_->available;
}

bool PlayerLoopCallbacks::IsInstalled() const noexcept {
    return state_->installed;
}

PlayerLoopCapabilities PlayerLoopCallbacks::Capabilities() const noexcept {
    return state_->caps;
}

PlayerLoopCapabilities PlayerLoopCallbacks::Install(void (*before_skinning)() noexcept,
                                                    void (*before_finish_frame)() noexcept,
                                                    void (*after_finish_frame)() noexcept) noexcept {
    auto& s = *state_;
    s.caps = {};
    if (!s.available || !s.metadata)
        return s.caps;

    void* cur_owner = g_active_owner.load(std::memory_order_acquire);
    if (cur_owner != nullptr && cur_owner != state_)
        return s.caps;
    if (cur_owner == nullptr && !g_active_owner.compare_exchange_strong(cur_owner, state_, std::memory_order_acq_rel))
        return s.caps;

    try {
        const auto plsi_type = s.metadata->ManagedType(s.t_plsi);
        const auto fin_type = s.metadata->ManagedType(s.t_finish);
        if (!plsi_type.call.returned || !plsi_type.object || !fin_type.call.returned || !fin_type.object) {
            g_active_owner.store(nullptr, std::memory_order_release);
            return s.caps;
        }

        void* skin_type_obj = nullptr;
        if (s.t_skin) {
            const auto st = s.metadata->ManagedType(s.t_skin);
            if (st.call.returned && st.object)
                skin_type_obj = st.object;
        }

        void* cur_arr = nullptr;
        if (!native::Call(s.get_current, &cur_arr).returned || !cur_arr) {
            g_active_owner.store(nullptr, std::memory_order_release);
            return s.caps;
        }

        std::size_t cur_len = 0;
        void* cur_data = nullptr;
        if (!ReadManagedArrayHeader(cur_arr, cur_len, cur_data) || cur_len < 16u || !cur_data) {
            g_active_owner.store(nullptr, std::memory_order_release);
            return s.caps;
        }

        std::vector<PlayerLoopSystemInternalRaw> cur(cur_len);
        if (!native::CopyMemoryChecked(cur.data(), cur_data, cur_len * sizeof(PlayerLoopSystemInternalRaw))) {
            g_active_owner.store(nullptr, std::memory_order_release);
            return s.caps;
        }

        void* const fn_pre_ptr = static_cast<void*>(&g_slot_pre_finish);
        void* const fn_post_ptr = static_cast<void*>(&g_slot_post_finish);
        void* const fn_anim_ptr = static_cast<void*>(&g_slot_pre_skin);

        std::size_t fin_idx = 0;
        std::size_t skin_idx = 0;
        std::size_t existing_pre_idx = 0;
        std::size_t existing_anim_idx = 0;
        bool has_pre = false;
        bool has_post = false;
        bool has_anim = false;

        for (std::size_t i = 1; i < cur_len; ++i) {
            if (cur[i].updateFunction == fn_pre_ptr) {
                has_pre = true;
                existing_pre_idx = i;
            }
            if (cur[i].updateFunction == fn_post_ptr)
                has_post = true;
            if (cur[i].updateFunction == fn_anim_ptr) {
                has_anim = true;
                existing_anim_idx = i;
            }
            if (cur[i].type == fin_type.object)
                fin_idx = i;
            if (skin_type_obj && cur[i].type == skin_type_obj)
                skin_idx = i;
        }
        if (fin_idx == 0) {
            g_active_owner.store(nullptr, std::memory_order_release);
            return s.caps;
        }

        const bool skin_order_valid = (skin_idx > 0 && skin_idx < fin_idx);
        const bool need_anim = (skin_order_valid && !has_anim);
        if (has_pre && has_post && !need_anim) {
            g_slot_pre_finish.store(before_finish_frame, std::memory_order_release);
            g_slot_post_finish.store(after_finish_frame, std::memory_order_release);
            const bool anim_ok = (has_anim && existing_anim_idx > 0 && existing_anim_idx < existing_pre_idx);
            g_slot_pre_skin.store(anim_ok ? before_skinning : nullptr, std::memory_order_release);
            s.installed = true;
            s.caps = {true, anim_ok, skin_idx, fin_idx};
            return s.caps;
        }

        const std::size_t fin_span = 1u + static_cast<std::size_t>(std::max<std::int32_t>(0, cur[fin_idx].numSubSystems));
        const std::size_t post_after = fin_idx + fin_span;
        if (post_after > cur_len) {
            g_active_owner.store(nullptr, std::memory_order_release);
            return s.caps;
        }

        const std::size_t add_pre = has_pre ? 0u : 1u;
        const std::size_t add_post = has_post ? 0u : 1u;
        const std::size_t add_anim = need_anim ? 1u : 0u;
        const std::size_t added = add_pre + add_post + add_anim;

        void* new_arr = nullptr;
        const std::int32_t new_len_i32 = static_cast<std::int32_t>(cur_len + added);
        if (!native::Call(s.create_array, &new_arr, plsi_type.object, new_len_i32).returned || !new_arr) {
            g_active_owner.store(nullptr, std::memory_order_release);
            return s.caps;
        }

        std::size_t alloc_len = 0;
        void* new_data = nullptr;
        if (!ReadManagedArrayHeader(new_arr, alloc_len, new_data) || alloc_len != cur_len + added || !new_data) {
            g_active_owner.store(nullptr, std::memory_order_release);
            return s.caps;
        }

        std::vector<PlayerLoopSystemInternalRaw> next;
        next.reserve(cur_len + added);
        for (std::size_t i = 0; i < cur_len; ++i) {
            if (need_anim && i == skin_idx)
                next.push_back(PlayerLoopSystemInternalRaw{nullptr, nullptr, fn_anim_ptr, nullptr, 0, 0});
            if (i == fin_idx && !has_pre)
                next.push_back(PlayerLoopSystemInternalRaw{nullptr, nullptr, fn_pre_ptr, nullptr, 0, 0});
            PlayerLoopSystemInternalRaw item = cur[i];
            if (item.numSubSystems > 0) {
                const std::size_t end_i = i + static_cast<std::size_t>(item.numSubSystems);
                std::int32_t extra = 0;
                if (need_anim && i < skin_idx && end_i >= skin_idx)
                    extra += 1;
                if (i < fin_idx && end_i >= fin_idx)
                    extra += static_cast<std::int32_t>(add_pre + add_post);
                item.numSubSystems += extra;
            }
            next.push_back(item);
            if (i + 1u == post_after && !has_post)
                next.push_back(PlayerLoopSystemInternalRaw{nullptr, nullptr, fn_post_ptr, nullptr, 0, 0});
        }

        if (next.size() != cur_len + added ||
            next[0].numSubSystems != static_cast<std::int32_t>(next.size() - 1u) ||
            !native::CopyMemoryChecked(new_data, next.data(), next.size() * sizeof(PlayerLoopSystemInternalRaw))) {
            g_active_owner.store(nullptr, std::memory_order_release);
            return s.caps;
        }

        const bool enable_anim = skin_order_valid && (need_anim || has_anim);
        g_slot_pre_finish.store(before_finish_frame, std::memory_order_release);
        g_slot_post_finish.store(after_finish_frame, std::memory_order_release);
        g_slot_pre_skin.store(enable_anim ? before_skinning : nullptr, std::memory_order_release);

        if (!native::CallVoid(s.set_current, new_arr).returned) {
            g_slot_pre_finish.store(nullptr, std::memory_order_release);
            g_slot_post_finish.store(nullptr, std::memory_order_release);
            g_slot_pre_skin.store(nullptr, std::memory_order_release);
            g_active_owner.store(nullptr, std::memory_order_release);
            return s.caps;
        }

        s.installed = true;
        s.caps = {true, enable_anim, skin_idx, fin_idx};
        return s.caps;
    } catch (...) {
        g_slot_pre_finish.store(nullptr, std::memory_order_release);
        g_slot_post_finish.store(nullptr, std::memory_order_release);
        g_slot_pre_skin.store(nullptr, std::memory_order_release);
        g_active_owner.store(nullptr, std::memory_order_release);
        s.installed = false;
        s.caps = {};
        return s.caps;
    }
}

bool PlayerLoopCallbacks::Uninstall() noexcept {
    auto& s = *state_;
    void* expected = state_;
    if (g_active_owner.load(std::memory_order_acquire) == state_) {
        g_slot_pre_finish.store(nullptr, std::memory_order_release);
        g_slot_post_finish.store(nullptr, std::memory_order_release);
        g_slot_pre_skin.store(nullptr, std::memory_order_release);
    }

    if (!s.installed || !s.available || !s.metadata) {
        g_active_owner.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel);
        s.installed = false;
        s.caps = {};
        return true;
    }

    bool removed_ok = false;
    try {
        const auto plsi_type = s.metadata->ManagedType(s.t_plsi);
        void* cur_arr = nullptr;
        std::size_t cur_len = 0;
        void* cur_data = nullptr;
        if (plsi_type.call.returned && plsi_type.object &&
            native::Call(s.get_current, &cur_arr).returned && cur_arr &&
            ReadManagedArrayHeader(cur_arr, cur_len, cur_data) && cur_len >= 16u && cur_data) {
            std::vector<PlayerLoopSystemInternalRaw> cur(cur_len);
            if (native::CopyMemoryChecked(cur.data(), cur_data, cur_len * sizeof(PlayerLoopSystemInternalRaw))) {
                void* const fn_pre_ptr = static_cast<void*>(&g_slot_pre_finish);
                void* const fn_post_ptr = static_cast<void*>(&g_slot_post_finish);
                void* const fn_anim_ptr = static_cast<void*>(&g_slot_pre_skin);
                std::vector<std::size_t> rem_indices;
                for (std::size_t i = 1; i < cur_len; ++i) {
                    if (cur[i].updateFunction == fn_pre_ptr || cur[i].updateFunction == fn_post_ptr ||
                        cur[i].updateFunction == fn_anim_ptr) {
                        rem_indices.push_back(i);
                    }
                }
                if (rem_indices.empty()) {
                    removed_ok = true;
                } else {
                    const std::size_t next_len = cur_len - rem_indices.size();
                    void* new_arr = nullptr;
                    const std::int32_t new_len_i32 = static_cast<std::int32_t>(next_len);
                    std::size_t alloc_len = 0;
                    void* new_data = nullptr;
                    if (native::Call(s.create_array, &new_arr, plsi_type.object, new_len_i32).returned && new_arr &&
                        ReadManagedArrayHeader(new_arr, alloc_len, new_data) && alloc_len == next_len && new_data) {
                        std::vector<PlayerLoopSystemInternalRaw> next;
                        next.reserve(next_len);
                        for (std::size_t i = 0; i < cur_len; ++i) {
                            if (std::find(rem_indices.begin(), rem_indices.end(), i) != rem_indices.end())
                                continue;
                            PlayerLoopSystemInternalRaw item = cur[i];
                            if (item.numSubSystems > 0) {
                                const std::size_t end_i = i + static_cast<std::size_t>(item.numSubSystems);
                                std::int32_t removed_inside = 0;
                                for (std::size_t r : rem_indices) {
                                    if (r > i && r <= end_i)
                                        ++removed_inside;
                                }
                                item.numSubSystems -= removed_inside;
                            }
                            next.push_back(item);
                        }
                        if (next.size() == next_len &&
                            native::CopyMemoryChecked(new_data, next.data(),
                                                      next.size() * sizeof(PlayerLoopSystemInternalRaw))) {
                            removed_ok = native::CallVoid(s.set_current, new_arr).returned;
                        }
                    }
                }
            }
        }
    } catch (...) {
        removed_ok = false;
    }

    s.installed = false;
    s.caps = {};
    g_active_owner.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel);
    return removed_ok;
}

} // namespace hksr::api
