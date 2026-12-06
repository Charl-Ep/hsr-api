#pragma once
#include <hksr/entity/EntityCreationTypes.hpp>
#include <hksr/managed/ManagedRoots.hpp>
#include <hksr/managed/References.hpp>
#include <hksr/metadata/RuntimeMetadata.hpp>
#include <hksr/native/Invocation.hpp>
#include <hksr/unity/AssetLeases.hpp>
#include <hksr/unity/LocalAssetBundle.hpp>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace hksr::api::detail {

struct CommonLocomotionSlot {
    const char* placeholder_name;
    const char* suffix;
    bool required;
};

const char* ExplorationArchetypeFamily(ExplorationArchetype archetype);
const char* DefaultExplorationTemplateAssetAddress();
const std::vector<CommonLocomotionSlot>& CommonLocomotionSlots();
std::string FormatCommonLocomotionClipPath(ExplorationArchetype archetype, std::string_view suffix);
const char* LegacyFallbackControllerPath(ExplorationArchetype archetype);

class ExplorationControllerLease {
  public:
    explicit ExplorationControllerLease(ReferenceMethods refs);
    ~ExplorationControllerLease();
    ExplorationControllerLease(const ExplorationControllerLease&) = delete;
    ExplorationControllerLease& operator=(const ExplorationControllerLease&) = delete;

    // Releases the owned override controller (if any), clip/controller asset leases,
    // and local bundle leases. When immediate is true (creation rollback), uses
    // DestroyImmediate so cleanup completes synchronously in one call.
    bool Close(bool immediate = false);

    AssetLeases assets;
    ManagedRoots roots;
    std::vector<AssetLeaseId> asset_leases;
    std::map<std::string, std::unique_ptr<LocalAssetBundle>> bundles;
    void* override_controller = nullptr;
    ManagedRootId override_root = 0;
    Method alive_method;
    Method destroy_method;
    Method destroy_immediate_method;
    bool destroy_requested = false;
};

// Acquires or preserves the exploration RuntimeAnimatorController according to
// cfg.controller.mode. Returns nullptr ONLY when ArtEmbedded preserves the art
// prefab's existing RuntimeAnimatorController untouched (caller should skip
// set_runtimeAnimatorController).
void* AcquireExplorationController(RuntimeMetadata& m, ReferenceMethods refs, const ExplorationCarrierConfig& cfg,
                                   void* animator, ExplorationControllerLease& lease,
                                   const std::function<void(const std::string&)>& report_optional = {},
                                   LocalAssetBundle::Factory bundle_factory = {});

} // namespace hksr::api::detail
