#pragma once
#include <hksr/animation/ActorEmotion.hpp>
#include <hksr/animation/ActorExpressionProfile.hpp>
#include <hksr/metadata/RuntimeMetadata.hpp>
#include <array>

namespace hksr::api::detail {
struct ExpressionStaticField {
    std::size_t graph = 0, config = 0;
    const char *name = nullptr;
};
struct ExpressionTrackFields : ExpressionStaticField {
    std::size_t record = 0;
};
struct ExpressionProfileBindings {
    ActorEmotionMethods emotion;
    Method owner, art, set_pose, reset;
    RuntimeType config_type, talk_type, record_type, graph_type, animator_type, renderer_type, model_type,
        emotion_type;
    std::array<ExpressionTrackFields, 3> tracks;
    std::vector<ExpressionStaticField> static_inputs;
    std::size_t record_name = 0, pose_clip = 0, pose_left = 0, pose_right = 0, talk_emotions = 0,
                graph_animator = 0;
    const char *face_renderer_name = "Face";
};
struct ExternalExpressionBindings {
    RuntimeType game_object_type, clip_type, mask_type;
    Method game_object, get_component, add_component, ctor, activate, parent, destroy;
    Method face, mask, enabled, find_field;
    Method mask_ctor, mask_set_count, mask_set_path, mask_set_active;
    const char *animator_field_name = "Animator";
    int field_lookup_flags = 54;
};
struct CustomFullEmotionBindings {
    RuntimeType model_type, emotion_type;
    Method owner, art, set_custom, reset_full, emotion_type_getter;
    std::int32_t animator_layer_type = 2;
};
ExpressionProfileBindings ResolveExpressionProfileBindings(RuntimeMetadata &);
ExternalExpressionBindings ResolveExternalExpressionBindings(RuntimeMetadata &, RuntimeType graph);
CustomFullEmotionBindings ResolveCustomFullEmotionBindings(RuntimeMetadata &);
Method ResolveExpressionFieldSetter(RuntimeMetadata &, void *field);
std::string ExpressionPoseJson(const ExpressionPoseDefinition &);
} // namespace hksr::api::detail
