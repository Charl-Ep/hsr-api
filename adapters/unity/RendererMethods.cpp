#include <hksr/unity/RendererAccess.hpp>
#include "../../src/metadata/ResolveBatch.hpp"
namespace hksr::api {
RendererMethods ResolveRendererMethods(MethodResolver& resolver) {
    detail::ResolveBatch batch(resolver);
    RendererMethods methods{
        batch.Resolve("UnityEngine", "SkinnedMeshRenderer", "get_sharedMesh", "UnityEngine.Mesh", {}),
        batch.Resolve("UnityEngine", "SkinnedMeshRenderer", "set_sharedMesh", "System.Void", {"UnityEngine.Mesh"}),
        batch.Resolve("UnityEngine", "Renderer", "get_sharedMaterials", "UnityEngine.Material[]", {}),
        batch.Resolve("UnityEngine", "Renderer", "set_sharedMaterials", "System.Void", {"UnityEngine.Material[]"})};
    // Bone overrides are optional; consumers which do not change bones do
    // not depend on this pair. Prepare checks it before any bone write.
    methods.get_bones = batch.Resolve("UnityEngine", "SkinnedMeshRenderer", "get_bones", "UnityEngine.Transform[]", {});
    methods.set_bones =
        batch.Resolve("UnityEngine", "SkinnedMeshRenderer", "set_bones", "System.Void", {"UnityEngine.Transform[]"});
    // BlendShape controls are optional; missing entries must not fail non-BlendShape renderers.
    try {
        methods.get_blend_shape_weight = resolver.Resolve("UnityEngine", "SkinnedMeshRenderer", "GetBlendShapeWeight",
                                                          "System.Single", {"System.Int32"});
    } catch (...) {
    }
    try {
        methods.set_blend_shape_weight = resolver.Resolve("UnityEngine", "SkinnedMeshRenderer", "SetBlendShapeWeight",
                                                          "System.Void", {"System.Int32", "System.Single"});
    } catch (...) {
    }
    methods.binding_errors = batch.Errors();
    return methods;
}
}
