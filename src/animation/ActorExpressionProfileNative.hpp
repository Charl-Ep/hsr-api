#pragma once
#include <hksr/animation/ActorExpressionProfile.hpp>
#include <hksr/entity/EntityAccess.hpp>
#include <hksr/metadata/RuntimeMetadata.hpp>
#include <hksr/unity/OwnedUnityObjects.hpp>

namespace hksr::api::detail {
// ModelServices composition captures the retained current metadata provider.
// No shared field/layout knowledge is supplied by Framework.
std::unique_ptr<ActorExpressionProfile> CreateNativeActorExpressionProfile(std::shared_ptr<RuntimeMetadata>,
                                                                           ReferenceMethods,
                                                                           EntityAccessMethods,
                                                                           UnityLifetimeMethods);
} // namespace hksr::api::detail
