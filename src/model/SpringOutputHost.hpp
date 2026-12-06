#pragma once
#include <hksr/model/ArtSecondaryMotion.hpp>
#include <hksr/metadata/RuntimeMetadata.hpp>
#include <utility>

namespace hksr::api::detail {
// Transforms are retained by the caller until after its returned detach call.
std::function<void()> BindSpringOutput(RuntimeMetadata&, void* manager,
                                       std::vector<std::pair<void*, bool>> transforms,
                                       SpringPostUpdate update, std::function<void(const char*)> report_error);
} // namespace hksr::api::detail
