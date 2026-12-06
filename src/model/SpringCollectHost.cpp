#include "SpringCollectHost.hpp"
#include "../../adapters/model/SpringCollectBindings.hpp"
#include "../platform/NativeHooks.hpp"
#include <hksr/native/MetadataReader.hpp>
#include <Windows.h>
#include <algorithm>
#include <cstdint>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace hksr::api::detail {
namespace {
struct CoupledBufferTarget {
    void* manager = nullptr;
    std::int32_t expected_count = 0;
    std::vector<std::pair<std::int32_t, SpringRotation>> writes;
};

struct SpringCollectHost {
    NativeHooks hook;
    std::mutex install, mutex;
    std::shared_mutex coupled_mutex;
    std::size_t manager_offset = 0;
    bool coupled_hook_installed = false;
    std::string coupled_sample_error;
    bool pose_layout_ready = false;
    SpringAuthoredPoseLayout pose_layout{};
    std::size_t coupled_rotations_buffer_offset = 0;
    std::size_t coupled_rotations_count_offset = 0;
    std::unordered_map<void*, AuthoredSpringPose> authored_poses;
    std::unordered_map<SpringRotation*, CoupledBufferTarget> coupled_buffers;
    std::unordered_map<void*, SpringRotation*> coupled_manager_buffers;
};

SpringCollectHost& CollectHost() {
    static auto* host = new SpringCollectHost;
    return *host;
}

template <class T>
bool ReadSlot(const void* object, std::size_t offset, T& result) {
    return object && native::CopyMemoryChecked(&result, static_cast<const char*>(object) + offset, sizeof(result));
}

void EraseCoupledManagerLocked(SpringCollectHost& host, void* manager) {
    const auto it = host.coupled_manager_buffers.find(manager);
    if (it != host.coupled_manager_buffers.end()) {
        const auto buf = host.coupled_buffers.find(it->second);
        if (buf != host.coupled_buffers.end() && buf->second.manager == manager)
            host.coupled_buffers.erase(buf);
        host.coupled_manager_buffers.erase(it);
    }
}

void ApplyStandaloneAuthoredPose(const SpringPacketLayout& packet_layout, const StandaloneSpringLayout& standalone,
                                 const void* task, const char* driver, const AuthoredSpringPose& poses) {
    void* transforms = nullptr;
    if (!ReadSlot(task, standalone.transforms_offset, transforms) || !transforms)
        return;
    const auto* packet = driver + standalone.packet_offset;
    SpringRotation* rotations = nullptr;
    void* items = nullptr;
    std::int32_t count = 0;
    std::int32_t expected_count = 0;
    if (!ReadSlot(packet, packet_layout.rotations_buffer_offset, rotations) ||
        !ReadSlot(transforms, packet_layout.list_items_offset, items) ||
        !ReadSlot(transforms, packet_layout.list_size_offset, count) ||
        !ReadSlot(packet, packet_layout.rotations_count_offset, expected_count) || !rotations || !items || count < 0 ||
        count != expected_count)
        return;
    for (std::int32_t i = 0; i < count; ++i) {
        void* bone = nullptr;
        if (!ReadSlot(items, packet_layout.array_data_offset + sizeof(void*) * static_cast<std::size_t>(i), bone))
            return;
        const auto pose = poses.find(bone);
        if (pose != poses.end())
            native::CopyMemoryChecked(rotations + i, &pose->second, sizeof(SpringRotation));
    }
}

void SyncCoupledAuthoredBuffer(SpringCollectHost& host, void* manager, const SpringPacketLayout& packet_layout,
                               const CoupledSpringLayout& coupled, const char* ik_task,
                               const AuthoredSpringPose& poses) {
    const char* ik_job = nullptr;
    const char* holder = nullptr;
    if (!ReadSlot(ik_task, coupled.job_offset, ik_job) || !ik_job ||
        !ReadSlot(ik_job, coupled.holder_offset, holder) || !holder)
        return;
    const auto* packet = holder + coupled.packet_offset;
    SpringRotation* rotations = nullptr;
    std::int32_t expected_count = 0;
    if (!ReadSlot(packet, packet_layout.rotations_buffer_offset, rotations) ||
        !ReadSlot(packet, packet_layout.rotations_count_offset, expected_count) || !rotations || expected_count <= 0)
        return;

    // Fast path: buffer address and bone count unchanged since last frame.
    {
        std::shared_lock<std::shared_mutex> read_lock(host.coupled_mutex);
        const auto existing = host.coupled_manager_buffers.find(manager);
        if (existing != host.coupled_manager_buffers.end() && existing->second == rotations) {
            const auto entry = host.coupled_buffers.find(rotations);
            if (entry != host.coupled_buffers.end() && entry->second.manager == manager &&
                entry->second.expected_count == expected_count)
                return;
        }
    }

    // Coupled tasks keep the ordered bone list on the IK job transform list.
    void* transforms = nullptr;
    void* items = nullptr;
    std::int32_t count = 0;
    if (!ReadSlot(ik_job, coupled.transforms_offset, transforms) || !transforms ||
        !ReadSlot(transforms, packet_layout.list_items_offset, items) ||
        !ReadSlot(transforms, packet_layout.list_size_offset, count) || !items || count != expected_count)
        return;

    std::vector<std::pair<std::int32_t, SpringRotation>> writes;
    writes.reserve(std::min<std::size_t>(static_cast<std::size_t>(count), poses.size()));
    for (std::int32_t i = 0; i < count; ++i) {
        void* bone = nullptr;
        if (!ReadSlot(items, packet_layout.array_data_offset + sizeof(void*) * static_cast<std::size_t>(i), bone))
            return;
        const auto pose = poses.find(bone);
        if (pose != poses.end())
            writes.emplace_back(i, pose->second);
    }

    std::unique_lock<std::shared_mutex> write_lock(host.coupled_mutex);
    EraseCoupledManagerLocked(host, manager);
    if (!writes.empty()) {
        host.coupled_manager_buffers.insert_or_assign(manager, rotations);
        host.coupled_buffers.insert_or_assign(rotations, CoupledBufferTarget{manager, expected_count, std::move(writes)});
    }
}

void __fastcall CoupledSampleSpringHook(void* packet, void* refs, void* metadata) {
    auto& host = CollectHost();
    using CoupledSample = void(__fastcall*)(void*, void*, void*);
    reinterpret_cast<CoupledSample>(host.hook.Original(1))(packet, refs, metadata);

    if (!packet)
        return;
    std::shared_lock<std::shared_mutex> lock(host.coupled_mutex);
    if (host.coupled_buffers.empty())
        return;
    SpringRotation* rotations = nullptr;
    std::int32_t count = 0;
    if (!ReadSlot(packet, host.coupled_rotations_buffer_offset, rotations) ||
        !ReadSlot(packet, host.coupled_rotations_count_offset, count) || !rotations || count <= 0)
        return;
    const auto it = host.coupled_buffers.find(rotations);
    if (it == host.coupled_buffers.end() || it->second.expected_count != count)
        return;
    for (const auto& [index, pose] : it->second.writes) {
        if (index >= 0 && index < count)
            native::CopyMemoryChecked(rotations + index, &pose, sizeof(SpringRotation));
    }
}

void __fastcall CollectSpringHook(void* task, void* metadata) {
    auto& host = CollectHost();
    using Collect = void(__fastcall*)(void*, void*);
    reinterpret_cast<Collect>(host.hook.Original(0))(task, metadata);

    void* manager = nullptr;
    if (!ReadSlot(task, host.manager_offset, manager) || !manager)
        return;
    std::lock_guard<std::mutex> lock(host.mutex);
    if (!host.pose_layout_ready)
        return;
    const auto registration = host.authored_poses.find(manager);
    if (registration == host.authored_poses.end())
        return;
    const auto& layout = host.pose_layout;

    // Branch BEFORE reading any bone list: standalone uses the standalone bone list,
    // whereas coupled ACC+IK+Spring tasks leave it null and use the coupled IK job bone list.
    const char* driver = nullptr;
    if (layout.standalone.available && ReadSlot(task, layout.standalone.driver_offset, driver) && driver) {
        ApplyStandaloneAuthoredPose(layout.packet, layout.standalone, task, driver, registration->second);
        return;
    }

    const char* ik_task = nullptr;
    if (host.coupled_hook_installed && layout.coupled.available &&
        ReadSlot(task, layout.coupled.ik_task_offset, ik_task) && ik_task) {
        SyncCoupledAuthoredBuffer(host, manager, layout.packet, layout.coupled, ik_task, registration->second);
    }
}

void EnsureCollectHook(RuntimeMetadata& metadata, SpringCollectHost& host, SpringPoseMode mode) {
    std::lock_guard<std::mutex> lock(host.install);
    if (!host.hook.HasEntries()) {
        const auto contract = ResolveSpringCollectContract(metadata);
        if (mode == SpringPoseMode::Coupled && !contract.coupled_sample.code) {
            throw std::runtime_error(contract.coupled_sample_error.empty()
                                         ? "coupled Spring sample hook unavailable"
                                         : contract.coupled_sample_error);
        }
        host.manager_offset = contract.manager_offset;
        host.coupled_sample_error = contract.coupled_sample_error;
        std::vector<HookSpec> bindings = {
            {"Spring Collect", contract.collect.code, reinterpret_cast<void*>(&CollectSpringHook)},
        };
        if (contract.coupled_sample.code) {
            bindings.push_back({"Spring Coupled Sample", contract.coupled_sample.code,
                                reinterpret_cast<void*>(&CoupledSampleSpringHook)});
            host.coupled_hook_installed = true;
        }
        host.hook.Bind(bindings);
    }
    host.hook.RequireReady();
    if (mode == SpringPoseMode::Coupled && !host.coupled_hook_installed) {
        throw std::runtime_error(host.coupled_sample_error.empty() ? "coupled Spring sample hook unavailable"
                                                                   : host.coupled_sample_error);
    }
}
} // namespace

std::function<void()> RegisterSpringAuthoredPose(RuntimeMetadata& metadata, void* manager, AuthoredSpringPose poses,
                                                 SpringPoseMode mode) {
    if (!manager)
        throw std::invalid_argument("Spring authored pose requires a manager");
    const auto layout = ResolveSpringAuthoredPoseLayout(metadata);
    if (mode == SpringPoseMode::Coupled && !layout.coupled.available) {
        throw std::runtime_error(layout.coupled.error.empty() ? "coupled spring pose input layout unavailable"
                                                              : layout.coupled.error);
    }
    if (mode == SpringPoseMode::Standalone && !layout.standalone.available) {
        throw std::runtime_error(layout.standalone.error.empty() ? "standalone spring pose input layout unavailable"
                                                                 : layout.standalone.error);
    }
    auto& host = CollectHost();
    EnsureCollectHook(metadata, host, mode);
    {
        std::lock_guard<std::mutex> lock(host.mutex);
        std::unique_lock<std::shared_mutex> write_lock(host.coupled_mutex);
        host.pose_layout = layout;
        host.pose_layout_ready = true;
        host.coupled_rotations_buffer_offset = layout.packet.rotations_buffer_offset;
        host.coupled_rotations_count_offset = layout.packet.rotations_count_offset;
        EraseCoupledManagerLocked(host, manager);
        host.authored_poses.insert_or_assign(manager, std::move(poses));
    }
    return [manager] {
        auto& h = CollectHost();
        std::lock_guard<std::mutex> lock(h.mutex);
        std::unique_lock<std::shared_mutex> write_lock(h.coupled_mutex);
        EraseCoupledManagerLocked(h, manager);
        h.authored_poses.erase(manager);
    };
}
} // namespace hksr::api::detail
