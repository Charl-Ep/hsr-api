#include <hksr/unity/VisualObjects.hpp>
#include "../../src/metadata/ResolveBatch.hpp"

namespace hksr::api {
namespace {
const char* VisualObjectTypeName(VisualObjectType type) {
    switch (type) {
    case VisualObjectType::GameObject: return "GameObject";
    case VisualObjectType::Animator: return "Animator";
    case VisualObjectType::Transform: return "Transform";
    case VisualObjectType::Material: return "Material";
    case VisualObjectType::Texture2D: return "Texture2D";
    case VisualObjectType::Mesh: return "Mesh";
    case VisualObjectType::SkinnedMeshRenderer: return "SkinnedMeshRenderer";
    case VisualObjectType::Shader: return "Shader";
    }
    return nullptr;
}
} // namespace
ObjectResult ResolveVisualObjectType(ManagedObjects& objects, VisualObjectType type) {
    const char* name = VisualObjectTypeName(type);
    return name ? objects.ManagedType("UnityEngine", name) : ObjectResult{};
}
ObjectResult AllocateVisualObject(ManagedObjects& objects, VisualObjectType type) {
    const char* name = VisualObjectTypeName(type);
    return name ? objects.AllocateObject("UnityEngine", name) : ObjectResult{};
}
VisualObjectMethods ResolveVisualObjectMethods(MethodResolver& source) {
    detail::ResolveBatch b(source);
    VisualObjectMethods out{b.Resolve("UnityEngine", "GameObject", ".ctor", "System.Void", {}),
                            b.Resolve("UnityEngine", "GameObject", "SetActive", "System.Void", {"System.Boolean"}),
                            b.Resolve("UnityEngine", "Object", "Instantiate", "UnityEngine.Object",
                                      {"UnityEngine.Object", "UnityEngine.Transform", "System.Boolean"},
                                      MethodKind::Static),
                            b.Resolve("UnityEngine", "Component", "get_gameObject", "UnityEngine.GameObject", {}),
                            b.Resolve("UnityEngine", "Transform", "get_childCount", "System.Int32", {}),
                            b.Resolve("UnityEngine", "Object", "set_name", "System.Void", {"System.String"}),
                            b.Resolve("UnityEngine", "Transform", "get_parent", "UnityEngine.Transform", {})};
    out.binding_errors = b.Errors();
    return out;
}
}
