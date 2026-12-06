#pragma once
#include <hksr/entity/LifecycleHooks.hpp>
#include <hksr/managed/ManagedArrays.hpp>
#include <hksr/managed/ManagedObjects.hpp>
#include <memory>
#include <string>

namespace hksr::api {
// Overrides inherited HideWeaponList for an explicitly selected owned model.
// The resolver and managed objects must outlive the lease. The first enabled
// selection binds the optional hook on the model's engine thread.
class HKSR_API ModelVisibilityLease {
  public:
    ModelVisibilityLease(MethodResolver&, ManagedObjects&, ReferenceMethods, ManagedArrays);
    ~ModelVisibilityLease();
    ModelVisibilityLease(const ModelVisibilityLease&) = delete;
    ModelVisibilityLease& operator=(const ModelVisibilityLease&) = delete;
    bool Select(EntityToken, void* model, bool ignore_inherited_weapon_hiding);
    bool Close();
    const std::string& Error() const;

  private:
    struct State;
    State* state_;
};
}
