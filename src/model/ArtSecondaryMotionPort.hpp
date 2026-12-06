#pragma once
#include <hksr/model/ArtSecondaryMotion.hpp>
#include <map>

namespace hksr::api::detail {
// Internal transaction seam. Native object identities and all field/ABI
// knowledge stay in the adapter. Tests exercise the same build ordering.
struct SecondaryMotionPort {
    std::function<void(void *, const ArtSecondaryMotionInput &)> inspect;
    std::function<void(const SecondaryMotionNode &)> node;
    std::function<void(const SecondaryMotionCollider &)> collider;
    std::function<void(const SecondaryMotionBone &)> bone;
    std::function<void(const ArtSecondaryMotionInput &)> commit;
    std::function<bool()> close;
    std::function<void(SecondaryMotionSimulation)> configure_simulation = {};
    std::function<void()> reset_after_placement = {};
    std::function<void(const std::vector<SpringPoseTarget>&, SpringPostUpdate,
                       std::function<void(const char*)>)> bind_post_update = {};
    std::function<void()> clear_post_update = {};
};
std::unique_ptr<ArtSecondaryMotion> MakeArtSecondaryMotion(SecondaryMotionPort);
} // namespace hksr::api::detail
