#pragma once

namespace hksr::api::detail {
enum class RuntimeCapabilitySlot { EntityLifecycle, ModelRelease, EventRecordLifetime };
using FrameTailTask = void (*)() noexcept;
using CapabilityProbe = bool (*)();

void RegisterFrameTailTask(FrameTailTask task);
void RunFrameTailTasks() noexcept;
void RegisterCapabilityProbe(RuntimeCapabilitySlot slot, CapabilityProbe probe);
bool QueryCapabilityReady(RuntimeCapabilitySlot slot);
} // namespace hksr::api::detail
