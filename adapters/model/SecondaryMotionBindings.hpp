#pragma once
#include <hksr/metadata/RuntimeMetadata.hpp>
#include <hksr/model/ArtSecondaryMotion.hpp>
#include <hksr/unity/OwnedUnityObjects.hpp>

namespace hksr::api::detail {
ArtSecondaryMotionFactory NativeSecondaryMotionFactory(std::shared_ptr<RuntimeMetadata>, ReferenceMethods,
                                                       UnityLifetimeMethods);
}
