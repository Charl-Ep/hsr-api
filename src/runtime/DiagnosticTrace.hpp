#pragma once
#include <hksr/runtime/RuntimeDiagnostics.hpp>
#include <atomic>
#include <chrono>
#include <exception>
#include <utility>

namespace hksr::api::native {
namespace diagnostic_detail {
inline thread_local const RuntimeDiagnosticSink* sink = nullptr;
inline thread_local std::uint64_t parent = 0;
inline std::atomic<std::uint64_t> sequence{0};
inline void Emit(const RuntimeDiagnosticSink* target, const RuntimeDiagnostic& event) noexcept {
    if (target && *target)
        try {
            (*target)(event);
        } catch (...) {
        }
}
}
// Internal synchronous trace context for one preparation pass inside Hksr.Api.
// Not part of the public SDK header surface.
class DiagnosticSession {
    RuntimeDiagnosticSink sink_;
    const RuntimeDiagnosticSink* previous_;
    std::uint64_t parent_;
  public:
    explicit DiagnosticSession(RuntimeDiagnosticSink sink)
        : sink_(std::move(sink)), previous_(diagnostic_detail::sink), parent_(diagnostic_detail::parent) {
        diagnostic_detail::sink = &sink_;
        diagnostic_detail::parent = 0;
    }
    ~DiagnosticSession() {
        diagnostic_detail::sink = previous_;
        diagnostic_detail::parent = parent_;
    }
    DiagnosticSession(const DiagnosticSession&) = delete;
    DiagnosticSession& operator=(const DiagnosticSession&) = delete;
};
class DiagnosticScope {
    const RuntimeDiagnosticSink* sink_ = nullptr;
    RuntimeDiagnostic record_;
    std::chrono::steady_clock::time_point start_;
    int exceptions_ = 0;
  public:
    explicit DiagnosticScope(const char* operation, std::string detail = {}) noexcept {
        try {
            const auto* sink = diagnostic_detail::sink;
            if (!sink || !*sink)
                return;
            record_.operation = operation;
            record_.detail = std::move(detail);
            record_.scope = ++diagnostic_detail::sequence;
            record_.parent = diagnostic_detail::parent;
            exceptions_ = std::uncaught_exceptions();
            start_ = std::chrono::steady_clock::now();
            sink_ = sink;
            diagnostic_detail::parent = record_.scope;
            diagnostic_detail::Emit(sink_, record_);
        } catch (...) {
        }
    }
    ~DiagnosticScope() {
        if (!sink_)
            return;
        record_.elapsed_us = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start_).count());
        record_.phase = std::uncaught_exceptions() > exceptions_
                            ? RuntimeDiagnosticPhase::Failed : RuntimeDiagnosticPhase::End;
        diagnostic_detail::parent = record_.parent;
        diagnostic_detail::Emit(sink_, record_);
    }
    void Detail(std::string detail) noexcept {
        if (sink_)
            record_.detail = std::move(detail);
    }
    bool Active() const noexcept { return sink_ != nullptr; }
    DiagnosticScope(const DiagnosticScope&) = delete;
    DiagnosticScope& operator=(const DiagnosticScope&) = delete;
};
}
