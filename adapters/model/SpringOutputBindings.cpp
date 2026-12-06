#include "SpringOutputBindings.hpp"
#include <algorithm>
#include <stdexcept>
#include <string>

namespace hksr::api::detail {
SpringFlushContract ResolveSpringFlushContract(RuntimeMetadata& metadata) {
    const auto fields = metadata.ReadFields("", "DJDBDBIIBNM", false);
    const auto manager = std::find_if(fields.begin(), fields.end(), [](const auto& field) {
        return field.name == "MMGDBGOIJEC" && field.type == "UnityChan.SpringManager" && field.offset > 0;
    });
    const auto flush = metadata.Resolve("", "DJDBDBIIBNM", "Flush", "System.Void", {});
    if (manager == fields.end() || !flush.code)
        throw std::runtime_error("Spring Flush contract unavailable");
    return {flush, manager->offset};
}

SpringTransformMethods ResolveSpringTransformMethods(MethodResolver& metadata) {
    const auto method = [&](const char* name, const char* value) {
        const auto entry = metadata.Resolve("UnityEngine", "Transform", name, "System.Void", {value});
        if (!entry.code)
            throw std::runtime_error(std::string("Spring transform method unavailable: ") + name);
        return entry;
    };
    return {method("get_position_Injected", "UnityEngine.Vector3&"),
            method("get_rotation_Injected", "UnityEngine.Quaternion&"),
            method("get_localToWorldMatrix_Injected", "UnityEngine.Matrix4x4&"),
            method("set_localRotation_Injected", "UnityEngine.Quaternion&")};
}
} // namespace hksr::api::detail
