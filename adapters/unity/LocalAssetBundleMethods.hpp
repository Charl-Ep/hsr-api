#pragma once
#include <hksr/metadata/MethodResolver.hpp>

namespace hksr::api::detail {
struct LocalAssetBundleMethods {
    Method open, open_offset, load, load_all, unload;
};

inline LocalAssetBundleMethods ResolveLocalAssetBundleMethods(MethodResolver& source) {
    LocalAssetBundleMethods out{};
    out.open = source.Resolve("UnityEngine", "AssetBundle", "LoadFromFile", "UnityEngine.AssetBundle",
                              {"System.String"}, MethodKind::Static);
    try {
        out.open_offset = source.Resolve("UnityEngine", "AssetBundle", "LoadFromFile", "UnityEngine.AssetBundle",
                                         {"System.String", "System.UInt32", "System.UInt64"}, MethodKind::Static);
    } catch (...) {
    }
    out.load = source.Resolve("UnityEngine", "AssetBundle", "LoadAsset", "UnityEngine.Object",
                              {"System.String", "System.Type"});
    try {
        out.load_all =
            source.Resolve("UnityEngine", "AssetBundle", "LoadAllAssets", "UnityEngine.Object[]", {"System.Type"});
    } catch (...) {
    }
    out.unload = source.Resolve("UnityEngine", "AssetBundle", "Unload", "System.Void", {"System.Boolean"});
    return out;
}
}
