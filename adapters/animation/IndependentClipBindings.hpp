#pragma once
#include <hksr/metadata/RuntimeMetadata.hpp>

namespace hksr::api::detail {
struct IndependentClipMethods {
    Method create, valid, destroy, update, play, evaluate, output, target, source, output_weight;
    Method clip, length, native_loop, loop_override, loop_time, set_time, get_time, set_speed, dispose_node;
    Method create_mixer, input_count, weight, connect, disconnect;
};
struct CarrierHandoffMethods {
    Method get_controller, set_controller, get_root_motion, set_root_motion;
    Method get_layer_index, set_layer_weight, update;
    Method comp_go, get_in_parent;
    Method forbid_foot_ik, get_grounder_ik, enable_foot_ik;
    Method behaviour_set_enabled;
    const char* suppressed_layer_name = nullptr;
    bool ready = false;
};
struct BodyMaskMethods {
    Method create_layer_mixer, set_layer_mask;
    Method mask_ctor, mask_set_count, mask_set_path, mask_set_active;
    Method comp_transform, tr_child_count, tr_get_child, obj_name, destroy_object;
    Method string_length, string_chars;
    const char* excluded_transform_token = nullptr;
    bool ready = false;
};
IndependentClipMethods ResolveIndependentClipMethods(MethodResolver&);
CarrierHandoffMethods ResolveCarrierHandoffMethods(MethodResolver&);
BodyMaskMethods ResolveBodyMaskMethods(MethodResolver&);
Method ResolveAnimatorRootMotionSetter(MethodResolver&);
ObjectResult ResolveAnimationClipType(ManagedObjects&);
ObjectResult ResolveMonoAvatarType(ManagedObjects&);
ObjectResult AllocateAvatarMask(ManagedObjects&);
} // namespace hksr::api::detail
