#pragma once
#include <cstdint>

namespace hksr::api::detail {
// Unboxed x64 payload, NOT a managed object and NOT a boxed adjustor receiver.
// The declaration adapter checks boxed field offsets before using this ABI.
struct PlayableToken {
    std::uintptr_t handle = 0;
    std::uint32_t version = 0;
    std::uint32_t padding = 0;
    bool operator==(const PlayableToken& b) const {
        return handle == b.handle && version == b.version;
    }
};
static_assert(sizeof(PlayableToken) == 16);
} // namespace hksr::api::detail
