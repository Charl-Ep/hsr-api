#pragma once

namespace hksr::api {
struct ClipPlaybackSample {
    double start_time = 0, loop_time = 0;
    bool available = false, start_active = false, loop_active = false;
    bool has_successor = false;
};
}
