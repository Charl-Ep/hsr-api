#pragma once
#include <hksr/metadata/RuntimeMetadata.hpp>
#include <cstddef>

namespace hksr::api::detail {
struct SpringFlushContract {
    Method flush;
    std::size_t manager_offset = 0;
};
struct SpringTransformMethods {
    Method position, rotation, matrix, set_rotation;
};
SpringFlushContract ResolveSpringFlushContract(RuntimeMetadata&);
SpringTransformMethods ResolveSpringTransformMethods(MethodResolver&);
} // namespace hksr::api::detail
