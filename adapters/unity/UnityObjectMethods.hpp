#pragma once
#include <hksr/metadata/MethodResolver.hpp>

namespace hksr::api::detail {
inline Method ResolveUnityObjectAlive(MethodResolver& source) {
    return source.Resolve("UnityEngine", "Object", "IsNativeObjectAlive", "System.Boolean",
                          {"UnityEngine.Object"}, MethodKind::Static);
}
}
