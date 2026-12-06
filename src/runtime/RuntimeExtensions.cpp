#include "RuntimeExtensions.hpp"
#include <algorithm>
#include <array>
#include <mutex>
#include <vector>

namespace hksr::api::detail {
namespace {
struct ExtensionRegistry {
    std::mutex mutex;
    std::vector<FrameTailTask> tail_tasks;
    std::array<CapabilityProbe, 3> probes{};
};
ExtensionRegistry& Extensions() {
    static auto* registry = new ExtensionRegistry;
    return *registry;
}
std::size_t SlotIndex(RuntimeCapabilitySlot slot) {
    return static_cast<std::size_t>(slot);
}
} // namespace

void RegisterFrameTailTask(FrameTailTask task) {
    if (!task)
        return;
    auto& registry = Extensions();
    std::lock_guard<std::mutex> lock(registry.mutex);
    if (std::find(registry.tail_tasks.begin(), registry.tail_tasks.end(), task) == registry.tail_tasks.end())
        registry.tail_tasks.push_back(task);
}

void RunFrameTailTasks() noexcept {
    try {
        std::vector<FrameTailTask> tasks;
        auto& registry = Extensions();
        {
            std::lock_guard<std::mutex> lock(registry.mutex);
            tasks = registry.tail_tasks;
        }
        for (const auto task : tasks)
            if (task)
                task();
    } catch (...) {
    }
}

void RegisterCapabilityProbe(RuntimeCapabilitySlot slot, CapabilityProbe probe) {
    auto& registry = Extensions();
    std::lock_guard<std::mutex> lock(registry.mutex);
    registry.probes[SlotIndex(slot)] = probe;
}

bool QueryCapabilityReady(RuntimeCapabilitySlot slot) {
    CapabilityProbe probe = nullptr;
    auto& registry = Extensions();
    {
        std::lock_guard<std::mutex> lock(registry.mutex);
        probe = registry.probes[SlotIndex(slot)];
    }
    return probe ? probe() : false;
}
} // namespace hksr::api::detail
