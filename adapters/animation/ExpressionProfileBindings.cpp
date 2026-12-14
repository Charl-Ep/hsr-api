#include "ExpressionProfileBindings.hpp"
#include "../../src/managed/ReflectionFieldMethods.hpp"
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace hksr::api::detail {
namespace {
std::size_t Field(RuntimeMetadata &m, RuntimeType owner, const char *name, const char *type) {
    std::size_t found = 0;
    unsigned matches = 0;
    for (const auto &field : m.ReadFields(owner, false))
        if (field.name == name) {
            if (field.type != type || !field.flags_observed || (field.flags & 0x10))
                throw std::runtime_error(std::string("expression field type differs: ") + name);
            found = field.offset;
            ++matches;
        }
    if (matches != 1)
        throw std::runtime_error(std::string("expression field missing/ambiguous: ") + name);
    return found;
}
void Quote(std::ostream &s, const std::string &text) {
    s << '"';
    for (unsigned char c : text) {
        if (c == '"' || c == '\\')
            s << '\\' << static_cast<char>(c);
        else if (c < 32) {
            constexpr const char *hex = "0123456789abcdef";
            s << "\\u00" << hex[c >> 4] << hex[c & 15];
        } else
            s << static_cast<char>(c);
    }
    s << '"';
}
} // namespace
ExpressionProfileBindings ResolveExpressionProfileBindings(RuntimeMetadata &m) {
    ExpressionProfileBindings b;
    b.config_type = m.FindType("RPG.Client", "EmoPlayableGraphConfig");
    b.talk_type = m.FindType("RPG.Client", "CharacterTalkEmotion");
    b.record_type = m.FindType("RPG.Client", "TalkEmotionData");
    auto pose = m.FindType("RPG.Client", "TalkEmotionPoseData");
    b.graph_type = m.FindType("RPG.Client", "MonoEmoPlayableGraph");
    b.animator_type = m.FindType("UnityEngine", "Animator");
    b.renderer_type = m.FindType("UnityEngine", "SkinnedMeshRenderer");
    b.model_type = m.FindType("RPG.GameCore", "CharacterModelComponent");
    b.emotion_type = m.FindType("", "PEPNFLNCDHG");
    // Resolve only the explicit-config chain; CharacterData/path lookup is not
    // a dependency of ordinary NPC Graph control.
    b.emotion.graph = m.Resolve(b.emotion_type, "AGEEOFENFMP", "RPG.Client.MonoEmoPlayableGraph", {});
    b.emotion.apply_config =
        m.Resolve(b.emotion_type, "BDIIADDGLBO", "System.Void", {"RPG.Client.EmoPlayableGraphConfig"});
    b.emotion.select_mode = m.Resolve(b.emotion_type, "GNKBMOIOFFC", "System.Void", {"System.Boolean"});
    b.emotion.auto_blink =
        m.Resolve(b.graph_type, "SetEnableAutoBlinkState", "System.Void", {"System.Boolean"});
    b.emotion.eye_blink =
        m.Resolve(b.graph_type, "SetEnableAutoBlickWithEyeState", "System.Void", {"System.Boolean"});
    b.emotion.always_evaluate =
        m.Resolve(b.graph_type, "set_AlwaysEvaluate", "System.Void", {"System.Boolean"});
    b.emotion.built_graph = m.Resolve(b.graph_type, "get_emotionPlayableGraph", "BKLJMPGNFNB", {});
    b.owner = m.Resolve("RPG.GameCore", "GameComponentBase", "get_OwnerRef", "RPG.GameCore.GameEntity", {});
    b.art = m.Resolve(b.model_type, "GetModelArt", "UnityEngine.GameObject", {});
    b.set_pose = m.Resolve(b.graph_type, "SetTalkPermanent", "System.Void",
                           {"RPG.Client.TalkEmotionData", "System.Single", "System.Boolean"});
    b.reset = m.Resolve(b.graph_type, "StopTalkPermanent", "System.Void", {"System.Single"});
    const char *lists[] = {"BrowClips", "EyeClips", "MouthClips"};
    const char *records[] = {"Brow", "Eye", "Mouth"};
    for (std::size_t i = 0; i < 3; ++i) {
        b.tracks[i].graph = Field(m, b.graph_type, lists[i], "UnityEngine.AnimationClip[]");
        b.tracks[i].config = Field(m, b.config_type, lists[i], "UnityEngine.AnimationClip[]");
        b.tracks[i].record = Field(m, b.record_type, records[i], "RPG.Client.TalkEmotionPoseData[]");
        b.tracks[i].name = lists[i];
    }
    for (const char *name : {"BrowDefaultClip", "EyeDefaultClip", "MouthDefaultClip", "EyeCloseClip"})
        b.static_inputs.push_back({Field(m, b.graph_type, name, "UnityEngine.AnimationClip"),
                                   Field(m, b.config_type, name, "UnityEngine.AnimationClip"), name});
    for (const char *name :
         {"LeftEyeMask", "RightEyeMask", "EyeMask", "LeftBrowMask", "RightBrowMask", "MouthMask"})
        b.static_inputs.push_back({Field(m, b.graph_type, name, "UnityEngine.AvatarMask"),
                                   Field(m, b.config_type, name, "UnityEngine.AvatarMask"), name});
    b.record_name = Field(m, b.record_type, "Name", "System.String");
    b.pose_clip = Field(m, pose, "Clip", "System.String");
    b.pose_left = Field(m, pose, "LeftWeight", "System.Single");
    b.pose_right = Field(m, pose, "RightWeight", "System.Single");
    b.talk_emotions = Field(m, b.talk_type, "Emotions", "RPG.Client.TalkEmotionData[]");
    b.graph_animator = Field(m, b.graph_type, "Animator", "UnityEngine.Animator");
    return b;
}
ExternalExpressionBindings ResolveExternalExpressionBindings(RuntimeMetadata &m, RuntimeType graph) {
    ExternalExpressionBindings out;
    out.game_object_type = m.FindType("UnityEngine", "GameObject");
    out.game_object = m.Resolve("UnityEngine", "Component", "get_gameObject", "UnityEngine.GameObject", {});
    out.get_component = m.Resolve("UnityEngine", "GameObject", "GetComponent", "UnityEngine.Component",
                                  {"System.Type"});
    out.add_component = m.Resolve("UnityEngine", "GameObject", "Internal_AddComponentWithType",
                                  "UnityEngine.Component", {"System.Type"});
    out.ctor = m.Resolve("UnityEngine", "GameObject", ".ctor", "System.Void", {"System.String"});
    out.activate = m.Resolve("UnityEngine", "GameObject", "SetActive", "System.Void", {"System.Boolean"});
    out.parent = m.Resolve("UnityEngine", "Transform", "SetParent", "System.Void",
                          {"UnityEngine.Transform", "System.Boolean"});
    out.destroy = m.Resolve("UnityEngine", "Object", "Destroy", "System.Void", {"UnityEngine.Object"},
                           MethodKind::Static);
    out.face = m.Resolve(graph, "set_FaceRenderer", "System.Void", {"UnityEngine.SkinnedMeshRenderer"});
    out.mask = m.Resolve(graph, "SetMaskRenderer", "System.Void", {"UnityEngine.SkinnedMeshRenderer"});
    out.enabled = m.Resolve("UnityEngine", "Behaviour", "set_enabled", "System.Void", {"System.Boolean"});
    out.find_field = hksr::api::detail::ResolveReflectionFieldLookup(m);
    try {
        out.clip_type = m.FindType("UnityEngine", "AnimationClip");
        out.mask_type = m.FindType("UnityEngine", "AvatarMask");
        out.mask_ctor = m.Resolve("UnityEngine", "AvatarMask", ".ctor", "System.Void", {});
        out.mask_set_count =
            m.Resolve("UnityEngine", "AvatarMask", "set_transformCount", "System.Void", {"System.Int32"});
        out.mask_set_path = m.Resolve("UnityEngine", "AvatarMask", "SetTransformPath", "System.Void",
                                      {"System.Int32", "System.String"});
        out.mask_set_active = m.Resolve("UnityEngine", "AvatarMask", "SetTransformActive", "System.Void",
                                        {"System.Int32", "System.Boolean"});
    } catch (...) {
    }
    return out;
}
CustomFullEmotionBindings ResolveCustomFullEmotionBindings(RuntimeMetadata &m) {
    CustomFullEmotionBindings out;
    out.model_type = m.FindType("RPG.GameCore", "CharacterModelComponent");
    out.emotion_type = m.FindType("", "PEPNFLNCDHG");
    out.owner = m.Resolve("RPG.GameCore", "GameComponentBase", "get_OwnerRef", "RPG.GameCore.GameEntity", {});
    out.art = m.Resolve(out.model_type, "GetModelArt", "UnityEngine.GameObject", {});
    out.set_custom = m.Resolve("RPG.Client", "EmotionUtils", "SetCustomFullEmotion", "System.Void",
                               {"RPG.GameCore.GameEntity", "System.String", "System.Single", "System.Boolean"},
                               MethodKind::Static);
    out.reset_full = m.Resolve("RPG.Client", "EmotionUtils", "ResetFullEmotion", "System.Boolean",
                               {"RPG.GameCore.GameEntity", "System.Single"}, MethodKind::Static);
    out.emotion_type_getter = m.Resolve(out.emotion_type, "BKIBMIAJMJH", "RPG.GameCore.EmotionType", {});
    return out;
}
Method ResolveExpressionFieldSetter(RuntimeMetadata &m, void *field) {
    const auto actual = m.ReadObjectType(field);
    return MetadataResolver({actual}).Resolve(actual.name_space.c_str(), actual.name.c_str(),
        "SetValue", "System.Void", {"System.Object", "System.Object", "System.Reflection.BindingFlags",
                                    "System.Reflection.Binder", "System.Globalization.CultureInfo"});
}
std::string ExpressionPoseJson(const ExpressionPoseDefinition &pose) {
    std::ostringstream s;
    s.imbue(std::locale::classic());
    s << std::setprecision(std::numeric_limits<float>::max_digits10) << "{\"Name\":";
    Quote(s, pose.id);
    const std::vector<ExpressionPoseWeight> *tracks[] = {&pose.brow, &pose.eye, &pose.mouth};
    const char *names[] = {"Brow", "Eye", "Mouth"};
    for (std::size_t i = 0; i < 3; ++i) {
        s << ",\"" << names[i] << "\":[";
        bool first = true;
        for (const auto &item : *tracks[i]) {
            if (!first)
                s << ',';
            first = false;
            s << "{\"Clip\":";
            Quote(s, item.clip);
            s << ",\"LeftWeight\":" << item.left_weight << ",\"RightWeight\":" << item.right_weight << '}';
        }
        s << ']';
    }
    s << '}';
    return s.str();
}
} // namespace hksr::api::detail
