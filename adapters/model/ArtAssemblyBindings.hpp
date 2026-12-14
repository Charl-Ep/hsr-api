#pragma once
#include <hksr/managed/References.hpp>
#include <hksr/metadata/RuntimeMetadata.hpp>
#include <hksr/model/ArtAssembly.hpp>
#include <hksr/unity/LocalAssetBundle.hpp>
#include <hksr/unity/OwnedUnityObjects.hpp>
#include <memory>

namespace hksr::api::detail {

struct ArtAssemblyLease {
    std::unique_ptr<LocalAssetBundle> avatar_bundle;
    std::unique_ptr<OwnedUnityObjects> owned;
    UnityObjectId art_id = 0;
    void* art = nullptr;
};

ArtAssemblyResult BuildIndependentArt(RuntimeMetadata& metadata, ReferenceMethods refs, UnityLifetimeMethods lifetime,
                                      const ArtAssemblyInput& input, ArtAssemblyLease& lease,
                                      LocalAssetBundle::Factory bundle_factory = {});

} // namespace hksr::api::detail
