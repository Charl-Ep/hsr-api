#include <hksr/runtime/RuntimeHost.hpp>
#include "../../adapters/runtime/RuntimeDomain.hpp"
#include "../../src/runtime/RuntimeInitialization.hpp"
#include <Windows.h>
#include <iostream>
#include <stdexcept>
#include <vector>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <chrono>

namespace {
void Check(bool ok) {
    if (!ok)
        throw std::runtime_error("runtime host test failed");
}
struct Client : hksr::api::RuntimeClient {
    void Prepare(hksr::api::RuntimeMetadata&) override {
        Check(false);
    }
    bool Frame(const hksr::api::WorldFrame&, bool) override {
        Check(false);
        return false;
    }
};
unsigned readiness = 0;
void* __fastcall TestDomain() {
    return readiness ? &readiness : nullptr;
}
void** __fastcall TestAssemblies(void*, std::size_t* count) {
    static void* assembly = &readiness;
    if (readiness == 3)
        RaiseException(0xE0170002, 0, 0, nullptr);
    *count = readiness == 2 ? 1 : 0;
    return &assembly;
}
}
void TestRuntimeHost() {
    using hksr::api::RuntimeAvailability;
    using hksr::api::detail::ObserveDomain;
    // Reproduce the actual missing boundary: assemblies may exist while the
    // official initializer still owns its lock and its count is already one.
    CRITICAL_SECTION initialization;
    InitializeCriticalSection(&initialization);
    CRITICAL_SECTION* slot = nullptr;
    int count = 0;
    using hksr::api::detail::ObserveInitialization;
    Check(ObserveInitialization(&slot, &count) == RuntimeAvailability::WaitingInitialization);
    slot = &initialization;
    Check(ObserveInitialization(&slot, &count) == RuntimeAvailability::WaitingInitialization);
    EnterCriticalSection(&initialization);
    count = 1;
    Check(ObserveInitialization(&slot, &count) == RuntimeAvailability::WaitingInitialization);
    RuntimeAvailability concurrent = RuntimeAvailability::Available;
    std::thread observer([&] { concurrent = ObserveInitialization(&slot, &count); });
    observer.join();
    Check(concurrent == RuntimeAvailability::WaitingInitialization);
    LeaveCriticalSection(&initialization);
    Check(ObserveInitialization(&slot, &count) == RuntimeAvailability::Available);
    Check(initialization.OwningThread == nullptr);
    count = 0;
    Check(ObserveInitialization(&slot, &count) == RuntimeAvailability::WaitingInitialization);
    Check(ObserveInitialization(&slot, nullptr) == RuntimeAvailability::Unsupported);
    Check(initialization.OwningThread == nullptr);
    DeleteCriticalSection(&initialization);
    Check(ObserveDomain(nullptr, nullptr).state == RuntimeAvailability::WaitingTable);
    Check(ObserveDomain(TestDomain, TestAssemblies).state == RuntimeAvailability::WaitingDomain);
    readiness = 1;
    Check(ObserveDomain(TestDomain, TestAssemblies).state == RuntimeAvailability::WaitingAssemblies);
    readiness = 2;
    Check(ObserveDomain(TestDomain, TestAssemblies).state == RuntimeAvailability::Available);
    readiness = 3;
    Check(ObserveDomain(TestDomain, TestAssemblies).state == RuntimeAvailability::Unsupported);
    Check(hksr::api::ObserveRuntimeAvailability().state == RuntimeAvailability::WaitingModules);
    bool unsupported_thread = false;
    try {
        hksr::api::ResolveRuntimeThreadMethods();
    } catch (const std::exception&) {
        unsupported_thread = true;
    }
    Check(unsupported_thread);
    // Real DLL worker in this test process: no Unity/GameAssembly is loaded,
    // therefore metadata/consumer preparation must not run. Not a game test.
    using namespace hksr::api;
    Check(!GetModuleHandleW(L"GameAssembly.dll") && !GetModuleHandleW(L"UnityPlayer.dll"));
    auto client = std::make_shared<Client>();
    std::weak_ptr<Client> life = client;
    const auto caller = GetCurrentThreadId();
    struct Diagnostics {
        std::mutex mutex;
        std::vector<RuntimeDiagnostic> events;
        std::condition_variable changed;
        bool started = false, resume = false;
    };
    auto diagnostics = std::make_shared<Diagnostics>();
    auto diagnostic_subscription = ObserveRuntimeDiagnostics([diagnostics](const auto& event) {
        std::unique_lock<std::mutex> lock(diagnostics->mutex);
        diagnostics->events.push_back(event);
        if (event.operation == "runtime.startup" && event.phase == RuntimeDiagnosticPhase::Begin) {
            diagnostics->started = true;
            diagnostics->changed.notify_all();
            diagnostics->changed.wait(lock, [&] { return diagnostics->resume; });
        }
    });
    auto subscription = RegisterRuntimeClient(client);
    {
        std::unique_lock<std::mutex> lock(diagnostics->mutex);
        Check(diagnostics->changed.wait_for(lock, std::chrono::seconds(5), [&] { return diagnostics->started; }));
    }
    auto late_diagnostics = std::make_shared<Diagnostics>();
    auto late_diagnostic_subscription = ObserveRuntimeDiagnostics([late_diagnostics](const auto& event) {
        std::lock_guard<std::mutex> lock(late_diagnostics->mutex);
        late_diagnostics->events.push_back(event);
    });
    {
        std::lock_guard<std::mutex> lock(diagnostics->mutex);
        diagnostics->resume = true;
    }
    diagnostics->changed.notify_all();
    client.reset();
    const auto deadline = GetTickCount64() + 5000;
    while (!ReadRuntimeHostStatus().worker_finished && GetTickCount64() < deadline)
        Sleep(1);
    const auto state = ReadRuntimeHostStatus();
    {
        std::lock_guard<std::mutex> lock(diagnostics->mutex);
        bool began = false, failed = false, completed = false;
        for (const auto& event : diagnostics->events) {
            began |= event.operation == "runtime.thread.enter" && event.phase == RuntimeDiagnosticPhase::Begin;
            failed |= event.operation == "runtime.thread.enter" && event.phase == RuntimeDiagnosticPhase::Failed;
            completed |= event.operation == "runtime.startup" && event.phase == RuntimeDiagnosticPhase::End;
        }
        Check(began && failed && completed);
    }
    {
        std::lock_guard<std::mutex> lock(late_diagnostics->mutex);
        Check(!late_diagnostics->events.empty());
        Check(late_diagnostics->events.back().operation == "runtime.startup" &&
              late_diagnostics->events.back().phase == RuntimeDiagnosticPhase::End);
    }
    Check(state.worker_finished && state.worker_thread != caller && state.resident);
    Check(state.phase == RuntimeHostPhase::Failed && !state.world_hook && !state.startup_errors.empty() &&
          life.expired());
    Check(subscription.Status().phase == RuntimeHostPhase::Failed && !subscription.Status().prepared);
    auto moved = std::move(subscription);
    Check(subscription.Status().phase == RuntimeHostPhase::Stopped);
    moved.RequestStop();
    Check(moved.Status().phase == RuntimeHostPhase::Failed);
    bool failed_host = false;
    try {
        auto rejected = RegisterRuntimeClient(std::make_shared<Client>());
    } catch (const std::logic_error& error) {
        failed_host = std::string(error.what()).find("initialization failed") != std::string::npos;
    }
    Check(failed_host);
    bool restarted = false;
    try {
        auto rejected = RegisterRuntimeClient(std::make_shared<Client>());
    } catch (const std::logic_error&) {
        restarted = true;
    }
    Check(restarted);
    std::cout << "Runtime host tests passed: shared startup ordering/failure and actual "
                 "unsupported-process worker.\n";
}
