#pragma once
#include <memory>
#include <string>
#include <vector>
#include <hksr/managed/References.hpp>

namespace hksr::api {
struct RendererMethods {
    Method get_mesh, set_mesh, get_materials, set_materials, get_bones, set_bones;
    Method get_blend_shape_weight, set_blend_shape_weight;
    std::vector<std::string> binding_errors;
};
// Changes references on a renderer, not shared asset contents. Does not create
// or destroy meshes/materials, perform role matching, or claim ownership.
class RendererAccess {
  public:
    HKSR_API RendererAccess();
    HKSR_API explicit RendererAccess(RendererMethods methods);
    HKSR_API ~RendererAccess();
    HKSR_API RendererAccess(const RendererAccess&) noexcept;
    HKSR_API RendererAccess& operator=(const RendererAccess&) noexcept;
    HKSR_API ObjectResult Mesh(void* skinned_renderer) const;
    HKSR_API ObjectResult Materials(void* renderer) const;
    HKSR_API CallResult SetMesh(void* skinned_renderer, void* mesh) const;
    HKSR_API CallResult SetMaterials(void* renderer, void* material_array) const;
    HKSR_API ObjectResult Bones(void* skinned_renderer) const;
    HKSR_API CallResult SetBones(void* skinned_renderer, void* transform_array) const;
    HKSR_API Observed<float> BlendShapeWeight(void* skinned_renderer, std::int32_t index) const;
    HKSR_API CallResult SetBlendShapeWeight(void* skinned_renderer, std::int32_t index, float weight) const;
    HKSR_API bool CanOverrideMesh() const;
    HKSR_API bool CanOverrideMaterials() const;
    HKSR_API bool CanOverrideBones() const;
    HKSR_API bool CanControlBlendShapes() const;

  private:
    std::shared_ptr<const RendererMethods> methods_;
};
HKSR_API RendererMethods ResolveRendererMethods(MethodResolver& resolver);
}
