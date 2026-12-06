#include <hksr/unity/VisualObjects.hpp>
#include <hksr/native/Invocation.hpp>

namespace hksr::api {
VisualObjects::VisualObjects(VisualObjectMethods methods)
    : methods_(std::make_shared<const VisualObjectMethods>(std::move(methods))) {}
VisualObjects::~VisualObjects() = default;
VisualObjects::VisualObjects(const VisualObjects&) noexcept = default;
VisualObjects& VisualObjects::operator=(const VisualObjects&) noexcept = default;

CallResult VisualObjects::Initialize(void* object) const {
    return native::CallVoid(methods_->initialize, object);
}
CallResult VisualObjects::SetActive(void* object, bool active) const {
    return native::CallVoid(methods_->set_active, object, active);
}
ObjectResult VisualObjects::CloneUnderParent(void* source, void* parent, bool world) const {
    ObjectResult out;
    out.call = native::Call(methods_->clone_under_parent, &out.object, source, parent, world);
    return out;
}
ObjectResult VisualObjects::GameObject(void* component) const {
    ObjectResult out;
    out.call = native::Call(methods_->component_game_object, &out.object, component);
    return out;
}
Observed<int> VisualObjects::ChildCount(void* transform) const {
    Observed<int> out;
    out.read = native::Call(methods_->child_count, &out.value, transform);
    return out;
}
CallResult VisualObjects::SetName(void* unity_object, void* managed_name) const {
    return unity_object && managed_name ? native::CallVoid(methods_->set_name, unity_object, managed_name)
                                        : CallResult{};
}
ObjectResult VisualObjects::ParentTransform(void* transform) const {
    ObjectResult out;
    if (transform)
        out.call = native::Call(methods_->parent_transform, &out.object, transform);
    return out;
}
}
