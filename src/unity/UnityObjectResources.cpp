#include <hksr/unity/UnityObjectResources.hpp>

namespace hksr::api {
UnityObjectResources::UnityObjectResources(ReferenceMethods references, UnityLifetimeMethods lifetime)
    : references_(references), lifetime_(lifetime) {}

std::unique_ptr<ManagedRoots> UnityObjectResources::CreateRoots() const {
    return std::make_unique<ManagedRoots>(references_);
}
std::unique_ptr<AssetLeases> UnityObjectResources::CreateAssetLeases() const {
    return std::make_unique<AssetLeases>(references_);
}
std::unique_ptr<OwnedUnityObjects> UnityObjectResources::CreateNativeObjects() const {
    return std::make_unique<OwnedUnityObjects>(lifetime_, references_);
}
Observed<bool> UnityObjectResources::Alive(void* object) const {
    return UnityObjectAlive(lifetime_.alive, object);
}
}
