#pragma once
#include <hksr/Export.hpp>
#include <atomic>
#include <string>
#include <vector>

namespace hksr::api::detail {
struct HookSpec {
    const char *name;
    void *target;
    void *detour;
};
// Binding records are resident with their routes. Only installation changes game code.
class NativeHooks {
  public:
    NativeHooks() = default;
    NativeHooks(const NativeHooks &) = delete;
    NativeHooks &operator=(const NativeHooks &) = delete;
    HKSR_API void Bind(const std::vector<HookSpec> &hooks);
    HKSR_API void Remove();
    bool HasEntries() const {
        return !hooks_.empty();
    }
    bool Ready() const {
        return state_.load() == State::Ready;
    }
    HKSR_API void RequireReady();
    HKSR_API static std::vector<std::string> InstallBound();
    void *Original(std::size_t index) const {
        return hooks_[index].original;
    }

  private:
    std::string RemoveEntries();
    struct Hook {
        std::string name;
        void *target;
        void *detour;
        void *original = nullptr;
    };
    std::vector<Hook> hooks_;
    enum class State { Bound, Ready, Failed };
    std::atomic<State> state_{State::Bound};
    std::string error_;
};
} // namespace hksr::api::detail
