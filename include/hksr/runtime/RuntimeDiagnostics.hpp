#pragma once
#include <hksr/Export.hpp>
#include <cstdint>
#include <functional>
#include <string>
#include <memory>

namespace hksr::api {
enum class RuntimeDiagnosticPhase { Begin, End, Failed };
struct RuntimeDiagnostic {
    std::uint64_t scope = 0, parent = 0, elapsed_us = 0;
    RuntimeDiagnosticPhase phase = RuntimeDiagnosticPhase::Begin;
    std::string operation, detail;
};
// Called synchronously on the producing thread, outside diagnostic registry
// locks. Copy/enqueue the value; perform file/network IO on the consumer's worker.
// Exceptions from a sink are ignored and never alter runtime operations.
using RuntimeDiagnosticSink = std::function<void(const RuntimeDiagnostic&)>;
class HKSR_API RuntimeDiagnosticSubscription {
  public:
    RuntimeDiagnosticSubscription() = default;
    ~RuntimeDiagnosticSubscription();
    RuntimeDiagnosticSubscription(RuntimeDiagnosticSubscription&&) noexcept;
    RuntimeDiagnosticSubscription& operator=(RuntimeDiagnosticSubscription&&) noexcept;
    RuntimeDiagnosticSubscription(const RuntimeDiagnosticSubscription&) = delete;
    RuntimeDiagnosticSubscription& operator=(const RuntimeDiagnosticSubscription&) = delete;
  private:
    struct State;
    State* state_ = nullptr;
    explicit RuntimeDiagnosticSubscription(State* state) : state_(state) {}
    friend HKSR_API RuntimeDiagnosticSubscription ObserveRuntimeDiagnostics(RuntimeDiagnosticSink);
};
// Observe independently of runtime clients, preferably before registering one.
// Reset stops future deliveries; an already executing sink may finish afterward.
HKSR_API RuntimeDiagnosticSubscription ObserveRuntimeDiagnostics(RuntimeDiagnosticSink sink);
}
