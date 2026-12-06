#include <hksr/presentation/audio/SoundAccess.hpp>
#include <hksr/native/Invocation.hpp>
#include <cmath>

namespace hksr::api {
Observed<bool> SoundAccess::EmitterAlive(void* emitter) const {
    Observed<bool> out;
    if (emitter)
        out.read = native::Call(methods_.alive, &out.value, emitter);
    return out;
}
SoundPostResult SoundAccess::Post(void* manager, void* name, void* emitter, void* ended, void* began) const {
    SoundPostResult out;
    if (!manager || !name || !emitter || !ended || !began)
        return out;
    const auto alive = EmitterAlive(emitter);
    if (!alive.read.returned || !alive.value)
        return out; // no listener fallback
    constexpr std::uint32_t end_of_event = 1;
    out.attempted = true;
    out.read = native::Call(methods_.post, &out.value, manager, name, emitter, ended, began, end_of_event);
    return out;
}
CallResult SoundAccess::Stop(void* manager, std::uint32_t id, float seconds) const {
    if (!manager || !id || !std::isfinite(seconds) || seconds < 0)
        return {};
    return native::CallVoid(methods_.stop, manager, id, seconds);
}
Observed<bool> SoundAccess::SetSwitch(void* manager, void* group, void* state, void* emitter) const {
    Observed<bool> out;
    if (!manager || !group || !state || !emitter || !methods_.set_switch.code)
        return out;
    const auto alive = EmitterAlive(emitter);
    if (!alive.read.returned || !alive.value)
        return out; // no listener fallback
    out.read = native::Call(methods_.set_switch, &out.value, manager, group, state, emitter);
    return out;
}
}
