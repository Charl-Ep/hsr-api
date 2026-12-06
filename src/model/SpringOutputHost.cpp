#include "SpringOutputHost.hpp"
#include "../../adapters/model/SpringOutputBindings.hpp"
#include "../platform/NativeHooks.hpp"
#include <hksr/native/Invocation.hpp>
#include <hksr/native/MetadataReader.hpp>
#include <Windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <stdexcept>
#include <unordered_map>

namespace hksr::api::detail {
namespace {
struct Binding {
    DWORD thread = GetCurrentThreadId();
    std::atomic<bool> attached{true};
    std::vector<std::pair<void*, bool>> transforms;
    std::vector<SpringPose> samples;
    std::vector<SpringRotationWrite> writes;
    SpringTransformMethods methods;
    SpringPostUpdate update;
    std::function<void(const char*)> report;
    std::string last_error;

    void Correct() {
        for (std::size_t i = 0; i < transforms.size(); ++i) {
            const auto& [transform, read_matrix] = transforms[i];
            auto& sample = samples[i];
            if (!attached)
                return;
            if (read_matrix) {
                if (!native::CallVoid(methods.matrix, transform, sample.matrix.data()).returned)
                    throw std::runtime_error("Spring output matrix unreadable");
                std::copy_n(sample.matrix.data() + 12, 3, sample.position.data());
            } else if (!native::CallVoid(methods.position, transform, sample.position.data()).returned)
                throw std::runtime_error("Spring output position unreadable");
            if (!attached)
                return;
            if (!native::CallVoid(methods.rotation, transform, sample.rotation.data()).returned)
                throw std::runtime_error("Spring output rotation unreadable");
        }
        if (!attached)
            return;
        writes.clear();
        update(samples, writes);
        for (const auto& write : writes) {
            float norm = 0;
            for (const float v : write.local_rotation)
                norm += v * v;
            if (write.target >= transforms.size() || !std::isfinite(norm) || std::abs(norm - 1) > .002f)
                throw std::runtime_error("invalid Spring output correction");
        }
        for (const auto& write : writes) {
            if (!attached)
                return;
            if (!native::CallVoid(methods.set_rotation, transforms[write.target].first, write.local_rotation.data())
                     .returned)
                throw std::runtime_error("Spring local rotation write failed");
        }
        last_error.clear();
    }
    void Report(const char* error) noexcept {
        try {
            if (attached && report && last_error != error) {
                last_error = error;
                report(error);
            }
        } catch (...) {
        }
    }
};

struct SpringOutput {
    NativeHooks hook;
    std::mutex install, mutex;
    std::size_t manager_offset = 0;
    std::unordered_map<void*, std::shared_ptr<Binding>> managers;
};

SpringOutput& Output() {
    static auto* output = new SpringOutput;
    return *output;
}

void __fastcall FlushSpringOutput(void* task, void* metadata) {
    auto& output = Output();
    using Flush = void(__fastcall*)(void*, void*);
    reinterpret_cast<Flush>(output.hook.Original(0))(task, metadata);
    void* manager = nullptr;
    if (!task ||
        !native::CopyMemoryChecked(&manager, static_cast<const char*>(task) + output.manager_offset, sizeof(manager)))
        return;
    std::shared_ptr<Binding> bound;
    {
        std::lock_guard<std::mutex> lock(output.mutex);
        const auto entry = output.managers.find(manager);
        if (entry != output.managers.end())
            bound = entry->second;
    }
    if (!bound || !bound->attached || bound->thread != GetCurrentThreadId())
        return;
    try {
        bound->Correct();
    } catch (const std::exception& error) {
        bound->Report(error.what());
    } catch (...) {
        bound->Report("Spring post-update failed");
    }
}

void PrepareFlush(RuntimeMetadata& metadata, SpringOutput& output) {
    std::lock_guard<std::mutex> lock(output.install);
    if (!output.hook.HasEntries()) {
        const auto contract = ResolveSpringFlushContract(metadata);
        output.manager_offset = contract.manager_offset;
        output.hook.Bind({{"Spring Flush", contract.flush.code, reinterpret_cast<void*>(&FlushSpringOutput)}});
    }
    output.hook.RequireReady();
}
} // namespace

std::function<void()> BindSpringOutput(RuntimeMetadata& metadata, void* manager,
                                       std::vector<std::pair<void*, bool>> transforms, SpringPostUpdate update,
                                       std::function<void(const char*)> report) {
    if (!manager || transforms.empty() || !update)
        throw std::invalid_argument("Spring post-update requires retained transforms and a callback");
    auto bound = std::make_shared<Binding>();
    bound->methods = ResolveSpringTransformMethods(metadata);
    bound->transforms = std::move(transforms);
    bound->samples.resize(bound->transforms.size());
    bound->writes.reserve(bound->transforms.size());
    bound->update = std::move(update);
    bound->report = std::move(report);
    auto& output = Output();
    PrepareFlush(metadata, output);
    std::function<void()> detach = [manager, bound] {
        bound->attached = false;
        auto& output = Output();
        std::lock_guard<std::mutex> lock(output.mutex);
        const auto entry = output.managers.find(manager);
        if (entry != output.managers.end() && entry->second == bound)
            output.managers.erase(entry);
    };
    std::lock_guard<std::mutex> lock(output.mutex);
    if (!output.managers.emplace(manager, std::move(bound)).second)
        throw std::logic_error("Spring manager already has a post-update binding");
    return detach;
}
} // namespace hksr::api::detail
