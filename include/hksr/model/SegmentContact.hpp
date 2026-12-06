#pragma once
#include <hksr/Export.hpp>
#include <hksr/model/ArtSecondaryMotion.hpp>
#include <array>
#include <string>
#include <vector>

namespace hksr::api {
struct SegmentContactChain {
    std::string id;
    std::array<float, 3> outward;
};
struct SegmentContactAnchor {
    std::string bone;
    std::array<float, 3> offset;
};
struct SegmentContactBridge {
    SegmentContactAnchor first, second;
    float radius = 0;
};
struct SegmentContactInput {
    std::string basis;
    std::vector<SegmentContactChain> chains;
    std::vector<std::string> colliders;
    std::vector<SegmentContactBridge> bridges;
};
struct SegmentContactBinding {
    std::vector<SpringPoseTarget> targets;
    SpringPostUpdate update;
};
// Builds a reusable chain-ring segment-contact post-update solver bound to an
// authored secondary-motion rig. Pure math over SpringPose / SpringRotationWrite;
// does not touch native objects directly.
HKSR_API SegmentContactBinding PrepareSegmentContact(const SegmentContactInput& contact,
                                                     const ArtSecondaryMotionInput& rig);
} // namespace hksr::api
