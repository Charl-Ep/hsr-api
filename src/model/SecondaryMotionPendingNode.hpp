#pragma once
#include <functional>
#include <hksr/managed/References.hpp>

namespace hksr::api::detail {
enum class PendingNodeParent { Unknown, Unparented, PrivateArt, Other };
// The only construction slot with independent native responsibility. Once
// parented, native retirement belongs exclusively to the enclosing private Art.
struct SecondaryMotionPendingNode {
    void *object = nullptr;
    bool retained = false, destroy_attempted = false;
    void Begin(void *value) {
        object = value;
        retained = false;
        destroy_attempted = false;
    }
    bool Close(const std::function<Observed<bool>(void *)> &alive,
               const std::function<PendingNodeParent(void *)> &parent,
               const std::function<void(void *)> &destroy) {
        if (!object)
            return true;
        if (!retained)
            return false;
        const auto state = alive(object);
        if (!state.read.returned)
            return false;
        if (!state.value) {
            object = nullptr;
            return true;
        }
        const auto ownership = parent(object);
        if (ownership == PendingNodeParent::PrivateArt) {
            object = nullptr;
            return true;
        }
        if (ownership == PendingNodeParent::Unparented && !destroy_attempted) {
            destroy_attempted = true; // a throwing Destroy is never repeated
            destroy(object);
        }
        return false;
    }
};
} // namespace hksr::api::detail
