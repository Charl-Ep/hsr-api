#pragma once
#include <hksr/managed/ManagedObjects.hpp>
#include <hksr/managed/References.hpp>
#include <memory>
#include <string>
#include <vector>

namespace hksr::api {
enum class VisualObjectType { GameObject, Animator, Transform, Material, Texture2D, Mesh, SkinnedMeshRenderer, Shader };
HKSR_API ObjectResult ResolveVisualObjectType(ManagedObjects& objects, VisualObjectType type);
HKSR_API ObjectResult AllocateVisualObject(ManagedObjects& objects, VisualObjectType type);

struct VisualObjectMethods {
    Method initialize, set_active, clone_under_parent, component_game_object, child_count;
    Method set_name, parent_transform;
    std::vector<std::string> binding_errors;
};

class VisualObjects {
  public:
    HKSR_API explicit VisualObjects(VisualObjectMethods methods);
    HKSR_API ~VisualObjects();
    HKSR_API VisualObjects(const VisualObjects&) noexcept;
    HKSR_API VisualObjects& operator=(const VisualObjects&) noexcept;
    HKSR_API CallResult Initialize(void* allocated_game_object) const;
    HKSR_API CallResult SetActive(void* game_object, bool active) const;
    HKSR_API ObjectResult CloneUnderParent(void* source, void* parent_transform, bool world_position_stays) const;
    HKSR_API ObjectResult GameObject(void* component) const;
    HKSR_API Observed<int> ChildCount(void* transform) const;
    HKSR_API CallResult SetName(void* unity_object, void* managed_name) const;
    HKSR_API ObjectResult ParentTransform(void* transform) const;

  private:
    std::shared_ptr<const VisualObjectMethods> methods_;
};
HKSR_API VisualObjectMethods ResolveVisualObjectMethods(MethodResolver& source);
}
