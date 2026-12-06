#include <hksr/runtime/RuntimeDiagnostics.hpp>
#include "RuntimeDiagnosticDispatch.hpp"
#include <algorithm>
#include <atomic>
#include <mutex>
#include <stdexcept>
#include <vector>
#include <utility>

namespace hksr::api {
namespace {
struct Receiver {
    RuntimeDiagnosticSink sink;
    std::atomic<bool> active{true};
    explicit Receiver(RuntimeDiagnosticSink value) : sink(std::move(value)) {}
};
struct Observers {
    std::mutex mutex;
    std::vector<std::weak_ptr<Receiver>> receivers;
};
Observers& Registry() {
    static auto* value = new Observers;
    return *value;
}
}
struct RuntimeDiagnosticSubscription::State {
    std::shared_ptr<Receiver> receiver;
    explicit State(std::shared_ptr<Receiver> value) : receiver(std::move(value)) {}
    ~State() { receiver->active.store(false); }
};
RuntimeDiagnosticSubscription::~RuntimeDiagnosticSubscription() { delete state_; }
RuntimeDiagnosticSubscription::RuntimeDiagnosticSubscription(RuntimeDiagnosticSubscription&& other) noexcept
    : state_(std::exchange(other.state_, nullptr)) {}
RuntimeDiagnosticSubscription& RuntimeDiagnosticSubscription::operator=(RuntimeDiagnosticSubscription&& other) noexcept {
    if (this != &other) {
        delete state_;
        state_ = std::exchange(other.state_, nullptr);
    }
    return *this;
}
RuntimeDiagnosticSubscription ObserveRuntimeDiagnostics(RuntimeDiagnosticSink sink) {
    if (!sink)
        return {};
    auto state = std::make_unique<RuntimeDiagnosticSubscription::State>(std::make_shared<Receiver>(std::move(sink)));
    auto& observers = Registry();
    {
        std::lock_guard<std::mutex> lock(observers.mutex);
        observers.receivers.erase(std::remove_if(observers.receivers.begin(), observers.receivers.end(),
                                                [](const auto& value) { return value.expired(); }), observers.receivers.end());
        observers.receivers.push_back(state->receiver);
    }
    return RuntimeDiagnosticSubscription(state.release());
}
void detail::DispatchRuntimeDiagnostic(const RuntimeDiagnostic& event) noexcept {
    try {
        std::vector<std::shared_ptr<Receiver>> receivers;
        auto& observers = Registry();
        {
            std::lock_guard<std::mutex> lock(observers.mutex);
            for (auto it = observers.receivers.begin(); it != observers.receivers.end();) {
                if (auto receiver = it->lock()) {
                    receivers.push_back(std::move(receiver));
                    ++it;
                } else
                    it = observers.receivers.erase(it);
            }
        }
        for (const auto& receiver : receivers)
            if (receiver->active.load())
                try {
                    receiver->sink(event);
                } catch (...) {
                }
    } catch (...) {
    }
}
}
