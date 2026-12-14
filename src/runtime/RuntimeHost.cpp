#include <hksr/runtime/RuntimeHost.hpp>
#include <hksr/runtime/RuntimeAvailability.hpp>
#include "runtime/DiagnosticTrace.hpp"
#include "RuntimeDiagnosticDispatch.hpp"
#include "RuntimeExtensions.hpp"
#include "RuntimeResident.hpp"
#include "RuntimeClients.hpp"
#include "../../adapters/world/WorldFrameBindings.hpp"
#include "../../adapters/world/WorldFrameHookBridge.hpp"
#include "../../adapters/world/EngineFrameHookBridge.hpp"
#include "../platform/NativeHooks.hpp"
#include <optional>
#include <Windows.h>
#include <atomic>
#include <mutex>
#include <stdexcept>

namespace hksr::api {
namespace {
struct Host {
    std::mutex status_mutex, delivery_mutex;
    RuntimeHostStatus status;
    std::atomic<bool> enabled{false};
    // Infrastructure outlives subscriptions; cancellation belongs to each client.
    detail::RuntimeClients clients;
    HANDLE wake = nullptr;
    std::shared_ptr<RuntimeMetadata> metadata;
    std::unique_ptr<RuntimeThread> attachment;
    WorldFrameMethods frames;
    std::optional<RuntimeThreadMethods> thread_methods;
    void Error(const char *error) noexcept {
        try {
            std::lock_guard<std::mutex> lock(status_mutex);
            status.startup_errors.emplace_back(error);
        } catch (...) {
        } // an allocation failure cannot escape the thread procedure
    }
    void Enter() {
        native::DiagnosticScope trace("runtime.thread.enter");
        if (attachment && !attachment->Status().closed)
            throw std::runtime_error("previous worker attachment was not cleanly closed; not attaching again");
        if (!thread_methods) {
            const auto availability = ObserveRuntimeAvailability();
            if (availability.state != RuntimeAvailability::Available)
                throw std::runtime_error("runtime initialization has not completed: " + availability.error);
            thread_methods = ResolveRuntimeThreadMethods();
        }
        attachment = std::make_unique<RuntimeThread>(*thread_methods);
        if (!attachment->Enter().ready)
            throw std::runtime_error(attachment->Status().error);
    }
    static void FailedFrame(const char *error, void *context) noexcept {
        auto &self = *static_cast<Host *>(context);
        try {
            std::lock_guard<std::mutex> lock(self.status_mutex);
            ++self.status.frame_failures;
            self.status.last_frame_error = error;
        } catch (...) {
        }
    }
    static void Deliver(const WorldFrame &frame, void *context) {
        auto &self = *static_cast<Host *>(context);
        // Never block an official update behind UI or another world callback.
        // This lock protects client lifetime, not the original engine update.
        std::unique_lock<std::mutex> delivery(self.delivery_mutex, std::try_to_lock);
        if (!delivery.owns_lock()) {
            std::lock_guard<std::mutex> lock(self.status_mutex);
            ++self.status.skipped_frames;
            return;
        }
        detail::RunFrameTailTasks();
        if (!self.enabled.load())
            return;
        {
            std::lock_guard<std::mutex> lock(self.status_mutex);
            if (!self.status.consumer_thread)
                self.status.consumer_thread = frame.thread_id;
            if (self.status.consumer_thread != frame.thread_id) {
                ++self.status.skipped_frames;
                self.status.last_frame_error = "world callback changed OS thread; client was not migrated";
                return;
            }
            ++self.status.frames;
        }
        // One failed observer cannot suppress another client's cleanup.
        self.clients.Deliver(frame, [&](const char *error) { FailedFrame(error, &self); });
    }
    void Leave() {
        native::DiagnosticScope trace("runtime.thread.leave");
        if (!attachment)
            return;
        const auto result = attachment->Leave();
        {
            std::lock_guard<std::mutex> lock(status_mutex);
            status.attachment = result;
        }
        if (!result.closed)
            Error(result.error.c_str());
    }
    void Initialize() noexcept {
        native::DiagnosticSession diagnostics(detail::DispatchRuntimeDiagnostic);
        native::DiagnosticScope startup("runtime.startup");
        const bool initial = !status.startup_finished;
        bool success = false;
        try {
            Enter();
            if (!metadata) {
                metadata = RuntimeMetadata::Open();
                frames = detail::ResolveWorldFrameBindings(*metadata);
                for (const auto &error : frames.binding_errors)
                    Error(error.c_str());
                if (frames.late_update.code)
                    BindWorldFrameHook(frames, {Deliver, FailedFrame, this});
                else
                    detail::SetEngineFrameSink({Deliver, FailedFrame, this});
                std::vector<std::string> engine_errors;
                detail::BindEngineFrameBridge(*metadata, detail::DeliverEngineFrame, engine_errors);
                for (const auto &error : engine_errors)
                    Error(error.c_str());
            }
            clients.PreparePending([&](RuntimeClient &client) {
                native::DiagnosticScope preparation("runtime.client.prepare");
                client.Prepare(*metadata);
            });
            for (const auto &error : detail::NativeHooks::InstallBound())
                Error(error.c_str());
            {
                std::lock_guard<std::mutex> lock(status_mutex);
                status.world_hook = detail::WorldFrameBridgeReady();
                status.engine_hook = detail::EngineFrameBridgeReady();
                if (!status.world_hook && !status.engine_hook)
                    throw std::runtime_error("world-frame and engine-frame hooks unavailable");
            }
            success = true;
        } catch (const std::exception &error) {
            Error(error.what());
        } catch (...) {
            Error("unknown SDK initialization failure");
        }
        try {
            Leave();
        } catch (const std::exception &error) {
            Error(error.what());
        } catch (...) {
            Error("SDK worker detach failed");
        }
        {
            std::lock_guard<std::mutex> lock(status_mutex);
            status.startup_finished = true;
            if (initial)
                status.phase = success ? RuntimeHostPhase::Running : RuntimeHostPhase::Failed;
        }
        if (success) {
            clients.PublishPrepared();
            enabled.store(true);
        } else if (initial)
            clients.FailStartup("SDK host initialization failed; see host startup_errors");
        else
            clients.FailPending("SDK client initialization failed; see host startup_errors");
    }
    void PrepareLater() noexcept {
        std::lock_guard<std::mutex> delivery(delivery_mutex);
        if (!clients.HasPending())
            return;
        Initialize();
    }
};
// Process lifetime is deliberate: no static-destructor game calls, joining a
// dead world thread, freeing live trampolines, or DLL detach cleanup.
std::mutex &StartMutex() {
    static auto *value = new std::mutex;
    return *value;
}
Host *&Instance() {
    static Host *value = nullptr;
    return value;
}
DWORD WINAPI Worker(void *data) {
    auto &host = *static_cast<Host *>(data);
    {
        std::lock_guard<std::mutex> lock(host.status_mutex);
        host.status.worker_thread = GetCurrentThreadId();
    }
    {
        std::lock_guard<std::mutex> delivery(host.delivery_mutex);
        host.Initialize();
    }
    // Idle worker holds no runtime attachment. No polling or game auto-start.
    if (host.enabled.load())
        while (WaitForSingleObject(host.wake, INFINITE) == WAIT_OBJECT_0)
            host.PrepareLater();
    {
        std::lock_guard<std::mutex> lock(host.status_mutex);
        host.status.worker_finished = true;
    }
    return 0;
}
} // namespace
namespace {
std::shared_ptr<detail::RuntimeClientRecord> Register(std::shared_ptr<RuntimeClient> client) {
    if (!client)
        throw std::invalid_argument("runtime host requires a client");
    std::lock_guard<std::mutex> lock(StartMutex());
    if (auto *host = Instance()) {
        std::lock_guard<std::mutex> status(host->status_mutex);
        if (host->status.phase == RuntimeHostPhase::Failed)
            throw std::logic_error("runtime host initialization failed; not restarted");
        auto record = host->clients.Add(std::move(client));
        SetEvent(host->wake);
        return record;
    }
    auto host = std::make_unique<Host>();
    auto record = host->clients.Add(std::move(client));
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            reinterpret_cast<LPCWSTR>(&Worker), &module))
        throw std::runtime_error("cannot retain SDK code for worker/hooks");
    host->status.resident = true;
    host->wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!host->wake)
        throw std::runtime_error("cannot create runtime registration event");
    auto *raw = host.get();
    const auto thread = CreateThread(nullptr, 0, Worker, raw, 0, nullptr);
    if (!thread) {
        CloseHandle(host->wake);
        throw std::runtime_error("cannot create metadata worker");
    }
    Instance() = host.release();
    CloseHandle(thread);
    return record;
}
} // namespace
RuntimeSubscription RegisterRuntimeClient(std::shared_ptr<RuntimeClient> client) {
    return RuntimeSubscription(Register(std::move(client)));
}
struct RuntimeSubscription::State {
    std::shared_ptr<detail::RuntimeClientRecord> record;
};
RuntimeSubscription::RuntimeSubscription(std::shared_ptr<detail::RuntimeClientRecord> record) {
    try {
        state_ = new State{record};
    } catch (...) {
        record->stop.store(true);
        throw;
    }
}
RuntimeSubscription::~RuntimeSubscription() {
    RequestStop();
    delete state_;
}
RuntimeSubscription::RuntimeSubscription(RuntimeSubscription &&other) noexcept : state_(other.state_) {
    other.state_ = nullptr;
}
RuntimeSubscription &RuntimeSubscription::operator=(RuntimeSubscription &&other) noexcept {
    if (this != &other) {
        RequestStop();
        delete state_;
        state_ = other.state_;
        other.state_ = nullptr;
    }
    return *this;
}
void RuntimeSubscription::RequestStop() noexcept {
    if (state_)
        state_->record->stop.store(true);
}
RuntimeClientStatus RuntimeSubscription::Status() const {
    if (state_)
        return state_->record->Read();
    RuntimeClientStatus status;
    status.phase = RuntimeHostPhase::Stopped;
    return status;
}
RuntimeHostStatus ReadRuntimeHostStatus() {
    std::lock_guard<std::mutex> lock(StartMutex());
    if (!Instance()) {
        RuntimeHostStatus out;
        out.phase = RuntimeHostPhase::Stopped;
        return out;
    }
    std::lock_guard<std::mutex> state(Instance()->status_mutex);
    auto out = Instance()->status;
    out.capabilities = {detail::QueryCapabilityReady(detail::RuntimeCapabilitySlot::EntityLifecycle),
                        detail::QueryCapabilityReady(detail::RuntimeCapabilitySlot::ModelRelease),
                        detail::QueryCapabilityReady(detail::RuntimeCapabilitySlot::EventRecordLifetime)};
    return out;
}
namespace detail {
std::shared_ptr<RuntimeMetadata> RetainRuntimeMetadata(RuntimeMetadata &provider) {
    std::lock_guard<std::mutex> lock(StartMutex());
    if (!Instance() || Instance()->metadata.get() != &provider)
        throw std::logic_error("resident presentation service needs the actual RuntimeHost provider");
    return Instance()->metadata;
}
} // namespace detail
} // namespace hksr::api
