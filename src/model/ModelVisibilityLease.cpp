#include "../../adapters/model/ModelBindings.hpp"
#include <hksr/model/ModelVisibilityLease.hpp>
#include <hksr/managed/ManagedRoots.hpp>
#include "ActorInputPolicy.hpp"
#include <stdexcept>

namespace hksr::api {
struct ModelVisibilityLease::State {
    MethodResolver& methods;
    ManagedObjects& objects;
    ManagedArrays arrays;
    ManagedRoots roots;
    std::vector<ManagedRootId> handles;
    std::unique_ptr<ActorInputPolicy> policy;
    EntityToken owner;
    void* model = nullptr;
    void* empty = nullptr;
    bool ignore_inherited_weapon_hiding = false, closing = false;
    std::string error;
    State(MethodResolver& m, ManagedObjects& o, ReferenceMethods r, ManagedArrays a)
        : methods(m), objects(o), arrays(std::move(a)), roots(r) {}
    void* Keep(ObjectResult result) {
        if (!result.call.returned || !result.object)
            throw std::runtime_error("weapon visibility input unavailable");
        handles.push_back(0);
        handles.back() = roots.Keep(result.object);
        if (!roots.Status(handles.back()).ready)
            throw std::runtime_error("weapon visibility input retention failed");
        return result.object;
    }
    void BindPolicy() {
        policy = std::make_unique<ActorInputPolicy>(
            ActorInputKind::WeaponVisibility, detail::ResolveModelWeaponVisibility(methods),
            [this](void* receiver, void*) -> std::optional<void*> {
                if (closing || !ignore_inherited_weapon_hiding || receiver != model || !empty || !owner.entity)
                    return {};
                if (TrackedEntities().IsDisposed(owner) ||
                    TrackedEntities().Current(owner.entity).generation != owner.generation)
                    return {};
                return empty;
            });
    }
};
ModelVisibilityLease::ModelVisibilityLease(MethodResolver& methods, ManagedObjects& objects, ReferenceMethods refs,
                                           ManagedArrays arrays)
    : state_(new State(methods, objects, refs, std::move(arrays))) {}
ModelVisibilityLease::~ModelVisibilityLease() {
    if (state_->policy)
        state_->policy->Stop();
    delete state_;
}
const std::string& ModelVisibilityLease::Error() const {
    return state_->error;
}
bool ModelVisibilityLease::Select(EntityToken owner, void* model, bool ignore_inherited_weapon_hiding) {
    auto& s = *state_;
    if (s.closing)
        return false;
    s.error.clear();
    try {
        if (!owner.entity || !model)
            throw std::invalid_argument("weapon visibility requires an owned model");
        if (ignore_inherited_weapon_hiding) {
            if (!s.policy)
                s.BindPolicy();
            if (!s.empty) {
                auto* type = s.Keep(s.objects.ManagedType("System", "String"));
                s.empty = s.Keep(s.arrays.Create(type, 0));
            }
        }
        s.owner = owner;
        s.model = model;
        s.ignore_inherited_weapon_hiding = ignore_inherited_weapon_hiding;
        if (s.policy && ignore_inherited_weapon_hiding)
            s.policy->ActivateOnCurrentThread();
        return true;
    } catch (const std::exception& e) {
        s.error = e.what();
        return false;
    }
}
bool ModelVisibilityLease::Close() {
    auto& s = *state_;
    s.closing = true;
    s.ignore_inherited_weapon_hiding = false;
    if (s.policy)
        s.policy->Stop();
    bool complete = true;
    for (auto id : s.handles)
        complete = s.roots.Release(id).complete && complete;
    return complete;
}
}
