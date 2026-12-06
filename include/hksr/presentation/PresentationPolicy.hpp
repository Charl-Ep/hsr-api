#pragma once

namespace hksr::api {
struct PresentationIsolationPolicy {
    bool allow_main_camera = true;
    bool allow_timeline_environment = true;
};
// Policy intent only; concrete game declarations are selected by the SDK.
struct AnimationTaskPolicy {
    bool allow_camera_noise = true;
    bool constrain_head_look_to_owner = false;
    bool allow_input_lock = true;
    bool allow_world_time = true;
};
}
