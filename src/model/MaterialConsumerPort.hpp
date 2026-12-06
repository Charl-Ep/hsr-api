#pragma once
#include <hksr/model/MaterialConsumerDrain.hpp>
#include <hksr/managed/References.hpp>
#include <functional>
#include <set>

namespace hksr::api::detail {
using ConsumerRetain = std::function<void *(void *)>;
struct MaterialConsumerScope {
    std::vector<void *> caches, material_lists, blocks;
};
struct MaterialConsumerReferences {
    std::vector<int> materials, textures;
};
// Internal injectable I/O seam. It carries no game layout; adapters own that.
struct MaterialConsumerPort {
    std::function<void(const std::vector<std::string> &, const ConsumerRetain &)> prepare;
    std::function<int(void *)> identity;
    std::function<MaterialConsumerScope(CharacterModelComponent *, const MaterialConsumerInput &,
                                        const ConsumerRetain &)>
        capture;
    std::function<MaterialConsumerReferences(const MaterialConsumerScope &, const ConsumerRetain &)> observe;
};
std::unique_ptr<MaterialConsumerDrain> MakeMaterialConsumerDrain(MaterialConsumerPort, ReferenceMethods);
} // namespace hksr::api::detail
