#pragma once
#include <hksr/control/ExplorationNavigation.hpp>

namespace hksr::api::detail {
ExplorationNavigationSession::Factory BindExplorationNavigationAdapter(RuntimeMetadata& metadata);
} // namespace hksr::api::detail
