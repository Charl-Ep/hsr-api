#pragma once
#include <hksr/metadata/MethodResolver.hpp>

namespace hksr::api::detail {
struct LocalAssetBundleMethods {
    Method open, load, unload;
};

inline LocalAssetBundleMethods ResolveLocalAssetBundleMethods(MethodResolver& source) {
    return {
        source.Resolve("UnityEngine", "AssetBundle", "LoadFromFile", "UnityEngine.AssetBundle",
                       {"System.String"}, MethodKind::Static),
        source.Resolve("UnityEngine", "AssetBundle", "LoadAsset", "UnityEngine.Object",
                       {"System.String", "System.Type"}),
        source.Resolve("UnityEngine", "AssetBundle", "Unload", "System.Void", {"System.Boolean"}),
    };
}
}
