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
    // Topology & solver behavior (defaults preserve existing closed hanging-skirt rings).
    bool closed = true;      // true: 360-deg closed ring; false: open strip (split skirt / coat / cape)
    float margin = 0.005f;   // capsule clearance margin in meters (>= 0)
    float drape = 0.08f;     // upward-lift gravity drape strength (>= 0; 0 disables)
    float smoothing = 0.90f; // 60 Hz reference slow-motion temporal damping in [0, 0.98] (0 = stateless)
};
struct SegmentContactBinding {
    std::vector<SpringPoseTarget> targets;
    SpringPostUpdate update;
    std::function<void()> reset;
};
// Builds a reusable chain-ring / open-strip segment-contact post-update solver bound
// to an authored secondary-motion rig. Pure math over SpringPose / SpringRotationWrite;
// does not touch native objects directly.
HKSR_API SegmentContactBinding PrepareSegmentContact(const SegmentContactInput& contact,
                                                     const ArtSecondaryMotionInput& rig);
} // namespace hksr::api
