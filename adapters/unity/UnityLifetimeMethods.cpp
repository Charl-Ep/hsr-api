#include <hksr/unity/OwnedUnityObjects.hpp>
#include "UnityObjectMethods.hpp"
#include "../../src/metadata/ResolveBatch.hpp"

namespace hksr::api {
UnityLifetimeMethods ResolveUnityLifetimeMethods(MethodResolver& source) {
    detail::ResolveBatch batch(source);
    UnityLifetimeMethods result;
    result.alive = detail::ResolveUnityObjectAlive(batch);
    result.destroy =
        batch.Resolve("UnityEngine", "Object", "Destroy", "System.Void", {"UnityEngine.Object"}, MethodKind::Static);
    batch.RequireComplete("owned Unity object lifetime");
    return result;
}
}
