#include <hksr/unity/RendererAccess.hpp>
#include <hksr/native/Invocation.hpp>
namespace hksr::api {
RendererAccess::RendererAccess() : RendererAccess(RendererMethods{}) {}
RendererAccess::RendererAccess(RendererMethods methods)
    : methods_(std::make_shared<const RendererMethods>(std::move(methods))) {}
RendererAccess::~RendererAccess() = default;
RendererAccess::RendererAccess(const RendererAccess&) noexcept = default;
RendererAccess& RendererAccess::operator=(const RendererAccess&) noexcept = default;

ObjectResult RendererAccess::Mesh(void* renderer) const {
    ObjectResult result;
    result.call = native::Call(methods_->get_mesh, &result.object, renderer);
    return result;
}
ObjectResult RendererAccess::Materials(void* renderer) const {
    ObjectResult result;
    result.call = native::Call(methods_->get_materials, &result.object, renderer);
    return result;
}
CallResult RendererAccess::SetMesh(void* renderer, void* mesh) const {
    return native::CallVoid(methods_->set_mesh, renderer, mesh);
}
CallResult RendererAccess::SetMaterials(void* renderer, void* array) const {
    return native::CallVoid(methods_->set_materials, renderer, array);
}
ObjectResult RendererAccess::Bones(void* renderer) const {
    ObjectResult result;
    result.call = native::Call(methods_->get_bones, &result.object, renderer);
    return result;
}
CallResult RendererAccess::SetBones(void* renderer, void* array) const {
    return native::CallVoid(methods_->set_bones, renderer, array);
}
Observed<float> RendererAccess::BlendShapeWeight(void* renderer, std::int32_t index) const {
    Observed<float> result;
    result.read = native::Call(methods_->get_blend_shape_weight, &result.value, renderer, index);
    return result;
}
CallResult RendererAccess::SetBlendShapeWeight(void* renderer, std::int32_t index, float weight) const {
    return native::CallVoid(methods_->set_blend_shape_weight, renderer, index, weight);
}
bool RendererAccess::CanOverrideMesh() const {
    return methods_->get_mesh.code && methods_->set_mesh.code;
}
bool RendererAccess::CanOverrideMaterials() const {
    return methods_->get_materials.code && methods_->set_materials.code;
}
bool RendererAccess::CanOverrideBones() const {
    return methods_->get_bones.code && methods_->set_bones.code;
}
bool RendererAccess::CanControlBlendShapes() const {
    return methods_->get_blend_shape_weight.code && methods_->set_blend_shape_weight.code;
}
}
