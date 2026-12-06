#pragma once
#include "../../src/model/MaterialConsumerPort.hpp"
#include <hksr/entity/EntityAccess.hpp>
#include <hksr/managed/ManagedArrays.hpp>
#include <hksr/unity/SceneObjects.hpp>
#include <hksr/unity/OwnedUnityObjects.hpp>
#include <hksr/metadata/RuntimeMetadata.hpp>
namespace hksr::api::detail {
MaterialConsumerPort MakeNativeMaterialConsumerPort(std::shared_ptr<RuntimeMetadata>, SceneObjectMethods,
                                                    ArrayMethods, EntityAccessMethods, UnityLifetimeMethods);
}
