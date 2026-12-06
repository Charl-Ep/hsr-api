#pragma once
#include <hksr/unity/AssetLeases.hpp>
#include <hksr/unity/OwnedUnityObjects.hpp>
#include <hksr/managed/ManagedRoots.hpp>

namespace hksr::api {
// Bound Unity resource operations. Each owner has its own explicit cleanup.
class HKSR_API UnityObjectResources {
  public:
    UnityObjectResources(ReferenceMethods, UnityLifetimeMethods);
    std::unique_ptr<ManagedRoots> CreateRoots() const;
    std::unique_ptr<AssetLeases> CreateAssetLeases() const;
    std::unique_ptr<OwnedUnityObjects> CreateNativeObjects() const;
    Observed<bool> Alive(void* rooted_object) const;

  private:
    ReferenceMethods references_;
    UnityLifetimeMethods lifetime_;
};
}
