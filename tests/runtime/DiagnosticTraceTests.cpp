#include "runtime/DiagnosticTrace.hpp"
#include "../../src/runtime/RuntimeDiagnosticDispatch.hpp"
#include <iostream>
#include <stdexcept>
#include <vector>

using namespace hksr::api;
namespace {
void Check(bool value) {
    if (!value)
        throw std::runtime_error("diagnostic trace test failed");
}
}
int main() {
    auto disabled_subscription = ObserveRuntimeDiagnostics({});
    std::vector<RuntimeDiagnostic> events;
    {
        native::DiagnosticSession session([&](const auto& event) { events.push_back(event); });
        native::DiagnosticScope outer("outer");
        {
            native::DiagnosticScope inner("inner", "start");
            inner.Detail("count=7");
        }
        try {
            native::DiagnosticScope failure("failure");
            throw std::runtime_error("expected");
        } catch (const std::runtime_error&) {
        }
    }
    Check(events.size() == 6);
    Check(events[0].phase == RuntimeDiagnosticPhase::Begin && events[0].parent == 0);
    Check(events[1].parent == events[0].scope && events[2].scope == events[1].scope);
    Check(events[2].phase == RuntimeDiagnosticPhase::End && events[2].detail == "count=7");
    Check(events[4].phase == RuntimeDiagnosticPhase::Failed && events[4].parent == events[0].scope);
    Check(events[5].scope == events[0].scope && events[5].phase == RuntimeDiagnosticPhase::End);
    {
        native::DiagnosticScope inactive("inactive");
    }
    Check(events.size() == 6);
    {
        native::DiagnosticSession session([&](const auto& event) { events.push_back(event); });
        native::DiagnosticScope outer("restored");
        {
            native::DiagnosticSession throwing([](const auto&) { throw std::runtime_error("sink failed"); });
            native::DiagnosticScope ignored("throwing-sink");
        }
        native::DiagnosticScope next("next");
    }
    Check(events[7].parent == events[6].scope);
    events.clear();
    // Start tracing with no subscribers, then subscribe during the same pass.
    // A research client can start the host before Framework's worker is ready.
    {
        native::DiagnosticSession session(detail::DispatchRuntimeDiagnostic);
        native::DiagnosticScope root("already-starting");
        auto throwing = ObserveRuntimeDiagnostics([](const auto&) { throw std::runtime_error("sink failed"); });
        RuntimeDiagnosticSubscription reentered;
        bool registered = false;
        auto observer = ObserveRuntimeDiagnostics([&](const auto& event) {
            events.push_back(event);
            if (!registered) {
                registered = true;
                reentered = ObserveRuntimeDiagnostics([](const auto&) {});
            }
        });
        {
            native::DiagnosticScope child("late-observer");
        }
        observer = {};
        native::DiagnosticScope stopped("after-unsubscribe");
    }
    Check(events.size() == 2 && events[0].operation == "late-observer" &&
          events[1].phase == RuntimeDiagnosticPhase::End && events[0].parent != 0);
    std::cout << "Diagnostic nesting, completion, failure, disabled tracing and sink isolation passed.\n";
}
