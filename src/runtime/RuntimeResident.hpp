#pragma once
#include <hksr/metadata/RuntimeMetadata.hpp>

namespace hksr::api::detail {
// Only the shared process RuntimeHost's provider can acquire this lease.
std::shared_ptr<RuntimeMetadata> RetainRuntimeMetadata(RuntimeMetadata&);
} // namespace hksr::api::detail
