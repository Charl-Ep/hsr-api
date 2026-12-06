#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <set>
#include <vector>

namespace hksr::api::detail {
// GF packs unsigned child indexes into bytes. The consumer calls the low-byte
// child BEFORE comparing the remaining pack to 0xff; index 255 is usable.
inline bool SecondaryMotionBoneCountFits(std::size_t count) { return count <= 256; }

// GF accumulates per-bone collision bits with addition, not OR. Deduplicate
// actual Unity component identities, including distinct author aliases, before
// assigning the array. Preserve the first reference and its authored order.
inline std::vector<void *> UniqueBoneColliderReferences(const std::vector<void *> &values,
                                                        const std::function<std::int32_t(void *)> &identity) {
    std::set<std::int32_t> seen;
    std::vector<void *> result;
    for (auto *value : values)
        if (seen.insert(identity(value)).second)
            result.push_back(value);
    return result;
}
} // namespace hksr::api::detail
