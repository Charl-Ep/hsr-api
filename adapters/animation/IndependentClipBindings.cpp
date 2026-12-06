#include "IndependentClipBindings.hpp"

namespace hksr::api::detail {
namespace {
constexpr auto playables = "UnityEngine.Playables";
constexpr auto animations = "UnityEngine.Animations";
constexpr auto graph_ref = "UnityEngine.Playables.PlayableGraph&";
constexpr auto handle_ref = "UnityEngine.Playables.PlayableHandle&";
constexpr auto output_ref = "UnityEngine.Playables.PlayableOutputHandle&";
} // namespace

IndependentClipMethods ResolveIndependentClipMethods(MethodResolver& m) {
    const auto g = [&](const char* name, const char* returns, std::initializer_list<const char*> args) {
        return m.Resolve(playables, "PlayableGraph", name, returns, args, MethodKind::Static);
    };
    const auto h = [&](const char* name, const char* returns, std::initializer_list<const char*> args) {
        return m.Resolve(playables, "PlayableHandle", name, returns, args, MethodKind::Static);
    };
    IndependentClipMethods out;
    out.create = g("Create_Injected", "System.Void", {"System.String", graph_ref});
    out.valid = g("IsValid_Injected", "System.Boolean", {graph_ref});
    out.destroy = g("Destroy_Injected", "System.Void", {graph_ref});
    out.update = g("SetTimeUpdateMode_Injected", "System.Void", {graph_ref, "UnityEngine.Playables.DirectorUpdateMode"});
    out.play = g("Play_Injected", "System.Void", {graph_ref});
    try {
        out.evaluate = g("Evaluate_Injected", "System.Void", {graph_ref, "System.Single"});
    } catch (...) {
    }
    out.dispose_node = g("DestroyPlayableInternal_Injected", "System.Void", {graph_ref, handle_ref});
    out.connect = g("ConnectInternal_Injected", "System.Boolean",
                    {graph_ref, handle_ref, "System.Int32", handle_ref, "System.Int32"});
    out.disconnect = g("DisconnectInternal_Injected", "System.Void", {graph_ref, handle_ref, "System.Int32"});
    out.get_time = h("GetTime_Injected", "System.Double", {handle_ref});
    out.set_time = h("SetTime_Injected", "System.Void", {handle_ref, "System.Double"});
    out.set_speed = h("SetSpeed_Injected", "System.Void", {handle_ref, "System.Double"});
    out.input_count = h("SetInputCount_Injected", "System.Void", {handle_ref, "System.Int32"});
    out.weight = h("SetInputWeightFromIndex_Injected", "System.Void", {handle_ref, "System.Int32", "System.Single"});
    out.create_mixer = m.Resolve(animations, "AnimationMixerPlayable", "CreateHandleInternal_Injected",
                                 "System.Boolean", {graph_ref, "System.Boolean", handle_ref}, MethodKind::Static);
    out.output = m.Resolve(animations, "AnimationPlayableGraphExtensions", "InternalCreateAnimationOutput",
                           "System.Boolean", {graph_ref, "System.String", output_ref}, MethodKind::Static);
    out.target = m.Resolve(animations, "AnimationPlayableOutput", "InternalSetTarget", "System.Void",
                           {output_ref, "UnityEngine.Animator"}, MethodKind::Static);
    out.source = m.Resolve(playables, "PlayableOutputHandle", "SetSourcePlayable_Injected", "System.Void",
                           {output_ref, handle_ref, "System.Int32"}, MethodKind::Static);
    try {
        out.output_weight = m.Resolve(playables, "PlayableOutputHandle", "SetWeight_Injected", "System.Void",
                                      {output_ref, "System.Single"}, MethodKind::Static);
    } catch (...) {
    }
    out.clip = m.Resolve(animations, "AnimationClipPlayable", "CreateHandleInternal_Injected", "System.Boolean",
                         {graph_ref, "UnityEngine.AnimationClip", handle_ref}, MethodKind::Static);
    out.loop_override = m.Resolve(animations, "AnimationClipPlayable", "SetOverrideLoopTimeInternal", "System.Void",
                                  {handle_ref, "System.Boolean"}, MethodKind::Static);
    out.loop_time = m.Resolve(animations, "AnimationClipPlayable", "SetLoopTimeInternal", "System.Void",
                              {handle_ref, "System.Boolean"}, MethodKind::Static);
    out.length = m.Resolve("UnityEngine", "AnimationClip", "get_length", "System.Single", {});
    out.native_loop = m.Resolve("UnityEngine", "Motion", "get_isLooping", "System.Boolean", {});
    return out;
}

CarrierHandoffMethods ResolveCarrierHandoffMethods(MethodResolver& m) {
    CarrierHandoffMethods out;
    try {
        out.get_controller = m.Resolve("UnityEngine", "Animator", "get_runtimeAnimatorController",
                                       "UnityEngine.RuntimeAnimatorController", {});
        out.set_controller = m.Resolve("UnityEngine", "Animator", "set_runtimeAnimatorController", "System.Void",
                                       {"UnityEngine.RuntimeAnimatorController"});
        out.get_root_motion = m.Resolve("UnityEngine", "Animator", "get_applyRootMotion", "System.Boolean", {});
        out.set_root_motion =
            m.Resolve("UnityEngine", "Animator", "set_applyRootMotion", "System.Void", {"System.Boolean"});
        out.get_layer_index = m.Resolve("UnityEngine", "Animator", "GetLayerIndex", "System.Int32", {"System.String"});
        out.set_layer_weight =
            m.Resolve("UnityEngine", "Animator", "SetLayerWeight", "System.Void", {"System.Int32", "System.Single"});
        try {
            out.update = m.Resolve("UnityEngine", "Animator", "Update", "System.Void", {"System.Single"});
        } catch (...) {
        }
        out.comp_go = m.Resolve("UnityEngine", "Component", "get_gameObject", "UnityEngine.GameObject", {});
        out.get_in_parent = m.Resolve("UnityEngine", "GameObject", "GetComponentInParent", "UnityEngine.Component",
                                      {"System.Type"});
        out.forbid_foot_ik =
            m.Resolve("RPG.Client", "CharacterMonoAvatar", "ForbidFootIK", "System.Void", {"System.Boolean"});
        out.get_grounder_ik = m.Resolve("RPG.Client", "CharacterMonoAvatar", "get_GrounderIK",
                                        "RootMotion.FinalIK.GrounderIK", {});
        out.enable_foot_ik = m.Resolve("RPG.Client", "CharacterMonoAvatar", "EnableFootIK", "System.Void", {});
        out.behaviour_set_enabled =
            m.Resolve("UnityEngine", "Behaviour", "set_enabled", "System.Void", {"System.Boolean"});
        out.suppressed_layer_name = "Riboon Layer";
        out.ready = true;
    } catch (...) {
        out.ready = false;
    }
    return out;
}

Method ResolveAnimatorRootMotionSetter(MethodResolver& m) {
    return m.Resolve("UnityEngine", "Animator", "set_applyRootMotion", "System.Void", {"System.Boolean"});
}

BodyMaskMethods ResolveBodyMaskMethods(MethodResolver& m) {
    BodyMaskMethods out;
    try {
        out.create_layer_mixer =
            m.Resolve(animations, "AnimationLayerMixerPlayable", "CreateHandleInternal_Injected", "System.Boolean",
                      {graph_ref, handle_ref}, MethodKind::Static);
        out.set_layer_mask =
            m.Resolve(animations, "AnimationLayerMixerPlayable", "SetLayerMaskFromAvatarMaskInternal", "System.Void",
                      {handle_ref, "System.UInt32", "UnityEngine.AvatarMask"}, MethodKind::Static);
        out.mask_ctor = m.Resolve("UnityEngine", "AvatarMask", ".ctor", "System.Void", {});
        out.mask_set_count = m.Resolve("UnityEngine", "AvatarMask", "set_transformCount", "System.Void", {"System.Int32"});
        out.mask_set_path = m.Resolve("UnityEngine", "AvatarMask", "SetTransformPath", "System.Void",
                                      {"System.Int32", "System.String"});
        out.mask_set_active = m.Resolve("UnityEngine", "AvatarMask", "SetTransformActive", "System.Void",
                                        {"System.Int32", "System.Boolean"});
        out.comp_transform = m.Resolve("UnityEngine", "Component", "get_transform", "UnityEngine.Transform", {});
        out.tr_child_count = m.Resolve("UnityEngine", "Transform", "get_childCount", "System.Int32", {});
        out.tr_get_child = m.Resolve("UnityEngine", "Transform", "GetChild", "UnityEngine.Transform", {"System.Int32"});
        out.obj_name = m.Resolve("UnityEngine", "Object", "get_name", "System.String", {});
        out.destroy_object =
            m.Resolve("UnityEngine", "Object", "Destroy", "System.Void", {"UnityEngine.Object"}, MethodKind::Static);
        out.string_length = m.Resolve("System", "String", "get_Length", "System.Int32", {});
        out.string_chars = m.Resolve("System", "String", "get_Chars", "System.Char", {"System.Int32"});
        out.excluded_transform_token = "joint_skin_GRP";
        out.ready = true;
    } catch (...) {
        out.ready = false;
    }
    return out;
}

ObjectResult ResolveAnimationClipType(ManagedObjects& objects) {
    return objects.ManagedType("UnityEngine", "AnimationClip");
}

ObjectResult ResolveMonoAvatarType(ManagedObjects& objects) {
    return objects.ManagedType("RPG.Client", "CharacterMonoAvatar");
}

ObjectResult AllocateAvatarMask(ManagedObjects& objects) {
    return objects.AllocateObject("UnityEngine", "AvatarMask");
}
} // namespace hksr::api::detail
