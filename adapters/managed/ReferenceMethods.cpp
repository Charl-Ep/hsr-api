#include <hksr/managed/References.hpp>
#include "../../src/metadata/ResolveBatch.hpp"

namespace hksr::api {
namespace {
ReferenceMethods BindGcMethods(MethodResolver& source) {
    ReferenceMethods result{};
    result.retain = source.Resolve("System.Runtime.InteropServices", "GCHandle", "GetTargetHandle", "System.Int32",
                                  {"System.Object", "System.Int32", "System.Runtime.InteropServices.GCHandleType"},
                                  MethodKind::Static);
    result.get = source.Resolve("System.Runtime.InteropServices", "GCHandle", "GetTarget", "System.Object",
                               {"System.Int32"}, MethodKind::Static);
    result.free = source.Resolve("System.Runtime.InteropServices", "GCHandle", "FreeHandle", "System.Void",
                                {"System.Int32"}, MethodKind::Static);
    return result;
}
}
ReferenceMethods ResolveGcMethods(MethodResolver& resolver) {
    detail::ResolveBatch batch(resolver);
    auto result = BindGcMethods(batch);
    batch.RequireComplete("managed references");
    return result;
}
ReferenceMethods ResolveReferenceMethods(MethodResolver& resolver) {
    detail::ResolveBatch batch(resolver);
    auto result = BindGcMethods(batch);
    result.load_asset = batch.Resolve("RPG.Client", "CachedAssetLoader", "SyncLoadAsset", "UnityEngine.Object",
                                     {"System.String", "System.Type", "System.Boolean"}, MethodKind::Static);
    result.release_asset = batch.Resolve("RPG.Client", "CachedAssetLoader", "ReleaseAsset", "System.Void",
                                        {"UnityEngine.Object"}, MethodKind::Static);
    batch.RequireComplete("GC and resource lifetime");
    return result;
}
}
