#include "NativeHooks.hpp"
#include <MinHook.h>
#include "runtime/DiagnosticTrace.hpp"
#include <algorithm>
#include <mutex>
#include <stdexcept>

namespace hksr::api::detail {
namespace {
struct Registry {
    std::mutex mutex;
    std::vector<NativeHooks *> groups;
    MH_STATUS initialization = MH_Initialize();
};
Registry &Hooks() {
    static auto *registry = new Registry;
    return *registry;
}
void Error(std::string &errors, const std::string &name, MH_STATUS status) {
    errors += name + ": " + MH_StatusToString(status) + "\n";
}
} // namespace
void NativeHooks::Bind(const std::vector<HookSpec> &specs) {
    auto &registry = Hooks();
    std::lock_guard<std::mutex> lock(registry.mutex);
    if (HasEntries()) {
        if (specs.size() == hooks_.size() &&
            std::equal(specs.begin(), specs.end(), hooks_.begin(), [](const auto &spec, const auto &hook) {
                return spec.target == hook.target && spec.detour == hook.detour;
            }))
            return;
        throw std::logic_error("native hook route already bound to different entries");
    }
    hooks_.reserve(specs.size());
    registry.groups.reserve(registry.groups.size() + 1);
    error_.clear();
    if (registry.initialization != MH_OK && registry.initialization != MH_ERROR_ALREADY_INITIALIZED)
        Error(error_, "MinHook initialization", registry.initialization);
    for (const auto &spec : specs) {
        hooks_.push_back({spec.name, spec.target, spec.detour});
        auto &hook = hooks_.back();
        native::DiagnosticScope create("hooks.create", hook.name);
        const auto result = MH_CreateHook(hook.target, hook.detour, &hook.original);
        if (result != MH_OK)
            Error(error_, "create " + hook.name, result);
    }
    if (!error_.empty()) {
        error_ += RemoveEntries();
        hooks_.clear();
        state_.store(State::Failed);
        throw std::runtime_error(error_);
    }
    if (HasEntries())
        registry.groups.push_back(this);
}
std::vector<std::string> NativeHooks::InstallBound() {
    auto &registry = Hooks();
    std::lock_guard<std::mutex> lock(registry.mutex);
    std::vector<NativeHooks *> batch;
    std::vector<std::string> errors;
    for (auto *group : registry.groups)
        if (group->state_.load() == State::Bound)
            batch.push_back(group);
    if (batch.empty())
        return errors;
    native::DiagnosticScope installation("hooks.install");
    for (auto *group : batch) {
        group->state_.store(State::Failed);
        for (const auto &hook : group->hooks_) {
            const auto result = MH_QueueEnableHook(hook.target);
            if (result != MH_OK)
                Error(group->error_, "queue " + hook.name, result);
        }
        if (!group->error_.empty())
            for (const auto &hook : group->hooks_) {
                const auto result = MH_QueueDisableHook(hook.target);
                if (result != MH_OK)
                    Error(group->error_, "unqueue " + hook.name, result);
            }
    }
    if (std::any_of(batch.begin(), batch.end(), [](auto *group) { return group->error_.empty(); })) {
        native::DiagnosticScope enable("hooks.apply-queued", "groups=" + std::to_string(batch.size()));
        const auto result = MH_ApplyQueued();
        for (auto *group : batch)
            if (group->error_.empty()) {
                if (result != MH_OK)
                    for (const auto &hook : group->hooks_) {
                        const auto status = MH_EnableHook(hook.target);
                        if (status != MH_OK && status != MH_ERROR_ENABLED) {
                            Error(group->error_, "enable " + hook.name, status);
                            const auto reset = MH_QueueDisableHook(hook.target);
                            if (reset != MH_OK)
                                Error(group->error_, "unqueue " + hook.name, reset);
                        }
                    }
                group->state_.store(group->error_.empty() ? State::Ready : State::Failed);
            }
    }
    for (auto *group : batch)
        if (!group->error_.empty())
            errors.push_back(group->error_);
    return errors;
}
void NativeHooks::RequireReady() {
    if (!Ready())
        InstallBound(); // Runtime-created consumers also install their newly bound entries.
    if (!Ready()) {
        std::string message;
        {
            std::lock_guard<std::mutex> lock(Hooks().mutex);
            message = error_;
        }
        throw std::runtime_error(message.empty() ? "native hook route is not bound" : message);
    }
}
std::string NativeHooks::RemoveEntries() {
    std::string errors;
    for (auto &hook : hooks_)
        if (hook.original) {
            const auto result = MH_RemoveHook(hook.target);
            if (result == MH_OK) {
                hook.original = nullptr;
            } else
                Error(errors, "remove " + hook.name, result);
        }
    return errors;
}
void NativeHooks::Remove() {
    auto &registry = Hooks();
    std::lock_guard<std::mutex> lock(registry.mutex);
    state_.store(State::Failed);
    const auto errors = RemoveEntries();
    if (!errors.empty())
        throw std::runtime_error(errors);
    registry.groups.erase(std::remove(registry.groups.begin(), registry.groups.end(), this), registry.groups.end());
    hooks_.clear();
    error_.clear();
    state_.store(State::Bound);
}
} // namespace hksr::api::detail
