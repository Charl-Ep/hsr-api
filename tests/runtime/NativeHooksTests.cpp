#include "../../src/platform/NativeHooks.hpp"
#include <MinHook.h>
#include <iostream>
#include <map>
#include <stdexcept>

namespace {
struct Entry {
    bool queued = false, enabled = false;
};
std::map<void *, Entry> entries;
int targets[8], detour;
void *create_failure = &targets[4];
void *enable_failure = &targets[6];
unsigned applications = 0, creates = 0;
void Check(bool value) {
    if (!value)
        throw std::runtime_error("native binding/install contract failed");
}
} // namespace
extern "C" {
MH_STATUS WINAPI MH_Initialize() {
    return MH_OK;
}
const char *WINAPI MH_StatusToString(MH_STATUS) {
    return "injected native failure";
}
MH_STATUS WINAPI MH_CreateHook(void *target, void *, void **original) {
    ++creates;
    if (target == create_failure)
        return MH_ERROR_UNSUPPORTED_FUNCTION;
    entries.emplace(target, Entry{});
    *original = target;
    return MH_OK;
}
MH_STATUS WINAPI MH_RemoveHook(void *target) {
    entries.erase(target);
    return MH_OK;
}
MH_STATUS WINAPI MH_QueueEnableHook(void *target) {
    entries.at(target).queued = true;
    return MH_OK;
}
MH_STATUS WINAPI MH_QueueDisableHook(void *target) {
    entries.at(target).queued = false;
    return MH_OK;
}
MH_STATUS WINAPI MH_EnableHook(void *target) {
    if (target == enable_failure)
        return MH_ERROR_MEMORY_PROTECT;
    auto &entry = entries.at(target);
    if (entry.enabled)
        return MH_ERROR_ENABLED;
    entry.enabled = entry.queued = true;
    return MH_OK;
}
MH_STATUS WINAPI MH_ApplyQueued() {
    ++applications;
    for (auto &[target, entry] : entries)
        if (entry.queued != entry.enabled) {
            const auto result = MH_EnableHook(target);
            if (result != MH_OK && result != MH_ERROR_ENABLED)
                return result;
        }
    return MH_OK;
}
}
int main() try {
    using hksr::api::detail::NativeHooks;
    NativeHooks first, second, invalid, partial, independent, later;
    first.Bind({{"first", &targets[0], &detour}});
    second.Bind({{"second", &targets[1], &detour}});
    bool rejected = false;
    try {
        invalid.Bind({{"cleanup", &targets[3], &detour}, {"invalid", create_failure, &detour}});
    } catch (const std::exception &) {
        rejected = true;
    }
    Check(rejected && creates == 4 && applications == 0 && !first.Ready());
    bool retry_rejected = false;
    try {
        invalid.Bind({{"cleanup", &targets[3], &detour}, {"invalid", create_failure, &detour}});
    } catch (const std::exception &) {
        retry_rejected = true;
    }
    Check(retry_rejected && !invalid.HasEntries());
    Check(NativeHooks::InstallBound().empty());
    Check(first.Ready() && second.Ready() && !invalid.Ready() && applications == 1);
    Check(!entries.count(&targets[3]) && first.Original(0) == &targets[0]);
    first.Bind({{"same binding", &targets[0], &detour}});
    Check(NativeHooks::InstallBound().empty() && applications == 1);
    partial.Bind({{"partial", &targets[5], &detour}, {"write failure", enable_failure, &detour}});
    independent.Bind({{"independent", &targets[7], &detour}});
    Check(NativeHooks::InstallBound().size() == 1);
    Check(!partial.Ready() && independent.Ready() && entries.at(&targets[5]).enabled);
    Check(!entries.at(enable_failure).queued && partial.Original(0) == &targets[5]);
    later.Bind({{"later", &targets[2], &detour}});
    Check(NativeHooks::InstallBound().empty() && later.Ready() && applications == 3);
    Check(!entries.at(enable_failure).enabled);
    for (auto *group : {&first, &second, &invalid, &partial, &independent, &later})
        group->Remove();
    Check(entries.empty());
    std::cout << "Bindings install once; independent failures and failed-queue cleanup passed.\n";
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}
