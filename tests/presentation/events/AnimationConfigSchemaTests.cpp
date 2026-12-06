#include "../../../src/presentation/events/AnimationConfigSchema.hpp"
#include "../../../adapters/presentation/OwnedAnimationTaskRules.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>
using namespace hksr::api;
using namespace hksr::api::detail;
namespace {
void Check(bool v) {
    if (!v)
        throw std::runtime_error("animation config schema test failed");
}
struct Types : TypeRelationships {
    std::set<std::string> tasks{"RPG.GameCore.TaskConfig", "RPG.GameCore.CameraTask", "RPG.GameCore.Sequence",
                                "RPG.GameCore.Switch"};
    std::map<std::string, std::vector<DeclaredField>> fields;
    unsigned reads = 0;
    bool TypeDerivesFrom(const char* ns, const char* name, const char*, const char* base) override {
        const auto full = std::string(ns) + "." + name;
        if (std::string(base) == "ValueType")
            return full == "RPG.GameCore.Enum" || full == "RPG.GameCore.DynamicFloat";
        if (std::string(base) == "JsonConfig")
            return full == "RPG.Client.ForeignCarrier";
        Check(std::string(base) == "TaskConfig");
        return tasks.count(full) != 0;
    }
    void Field(const char* owner, const char* name, const char* type) {
        fields[owner].push_back({"RPG.GameCore", owner, name, type, 128, 6, true});
    }
};
}
void TestAnimationConfigSchema() {
    Types types;
    types.Field("SingleAnimEventConfig", "EventList", "RPG.GameCore.TaskConfig[]");
    types.Field("SingleAnimEventConfig", "StateName", "System.String");
    types.Field("Sequence", "TaskList", "RPG.GameCore.TaskConfig[]");
    types.Field("Switch", "CaseTaskList", "RPG.GameCore.SwitchCaseTaskList[]");
    types.Field("Switch", "DefaultTaskList", "RPG.GameCore.TaskConfig[]");
    types.Field("Switch", "Mode", "RPG.GameCore.Enum");
    types.Field("SwitchCaseTaskList", "Case", "RPG.GameCore.DynamicFloat");
    types.Field("SwitchCaseTaskList", "TaskList", "RPG.GameCore.TaskConfig[]");
    types.Field("CameraTask", "TaskEnabled", "System.Boolean");
    // A newly named carrier is identified by structure without adding a name.
    types.Field("Switch", "Other", "RPG.GameCore.NewWrapper[]");
    types.Field("NewWrapper", "Recursive", "RPG.GameCore.NewWrapper");
    types.Field("NewWrapper", "Peer", "RPG.GameCore.Peer");
    types.Field("Peer", "Back", "RPG.GameCore.NewWrapper");
    types.Field("Peer", "Task", "RPG.GameCore.CameraTask");
    AnimationConfigSchema schema(types,
                                 [&](const char*, const char* name) {
                                     ++types.reads;
                                     return types.fields.at(name);
                                 },
                                 {"RPG.GameCore.CameraTask"});
    auto describe = [&](const char* name) { return schema.Describe(nullptr, {"RPG.GameCore", name, {}}); };
    Check(describe("SingleAnimEventConfig").edges.size() == 1);
    Check(describe("Switch").edges.size() == 3);
    Check(describe("SwitchCaseTaskList").edges.size() == 1);
    Check(describe("NewWrapper").edges.size() == 2 && describe("Peer").edges.size() == 2);
    const auto camera = describe("CameraTask");
    Check(camera.disable_task && camera.enabled.offset == 128 && camera.edges.empty());
    const auto reads = types.reads;
    Check(describe("Switch").edges.size() == 3 && types.reads == reads);
    Check(!describe("Sequence").disable_task);
    types.tasks.insert("RPG.GameCore.Unsupported");
    types.Field("Unsupported", "Tasks", "System.Collections.Generic.List<RPG.GameCore.TaskConfig>");
    bool failed = false;
    try {
        describe("Unsupported");
    } catch (const std::exception&) {
        failed = true;
    }
    Check(failed);
    // Actual task ancestry, not namespace spelling, determines eligibility.
    types.tasks.insert(".ObfuscatedTask");
    types.tasks.insert("RPG.Client.ClientTask");
    types.Field("ObfuscatedTask", "TaskEnabled", "System.Boolean");
    types.Field("ClientTask", "TaskEnabled", "System.Boolean");
    types.Field("ClientTask", "OnDelayTrigger", "RPG.GameCore.TaskConfig[]");
    types.Field("Switch", "Foreign", "ObfuscatedTask");
    types.Field("ForeignCarrier", "Tasks", "RPG.GameCore.TaskConfig[]");
    types.Field("ForeignCarrier", "World", "RPG.Client.GameWorld");
    types.Field("ObfuscatedTask", "Nested", "RPG.Client.ForeignCarrier");
    AnimationConfigSchema extended(types,
                                   [&](const char*, const char* name) {
                                       ++types.reads;
                                       return types.fields.at(name);
                                   },
                                   {".ObfuscatedTask", "RPG.Client.ClientTask"});
    const auto obfuscated = extended.Describe(nullptr, {"", "ObfuscatedTask", {}});
    Check(obfuscated.disable_task && obfuscated.edges.size() == 1);
    const auto client = extended.Describe(nullptr, {"RPG.Client", "ClientTask", {}});
    Check(client.disable_task && client.edges.size() == 1);
    Check(extended.Describe(nullptr, {"RPG.Client", "ForeignCarrier", {}}).edges.size() == 1);
    Check(extended.Describe(nullptr, {"RPG.GameCore", "Switch", {}}).edges.size() == 4);
    bool unrelated = false;
    try {
        extended.Describe(nullptr, {"RPG.Client", "GameWorld", {}});
    } catch (const std::exception&) {
        unrelated = true;
    }
    Check(unrelated);
    // Resource leaves do not need a TaskConfig descendant to be reachable.
    types.tasks.insert("RPG.GameCore.AttachmentTask");
    types.Field("AttachmentTask", "Nodes", "RPG.GameCore.AttachmentVisibilityNode[]");
    types.Field("AttachmentVisibilityNode", "TriggerEffectPath", "System.String");
    types.Field("AttachmentVisibilityNode", "Next", "RPG.GameCore.AttachmentVisibilityNode");
    types.Field("TriggerEffect", "EffectPath", "System.String");
    types.Field("RemoveEffect", "EffectPath", "System.String");
    types.Field("TriggerSoundInAnim", "SoundName", "System.String");
    types.Field("TriggerSoundInAnim", "SoundEvent", "System.String");
    Check(extended.Describe(nullptr, {"RPG.GameCore", "AttachmentTask", {}}).edges.empty());
    extended.EnableStrings(true);
    Check(extended.Describe(nullptr, {"RPG.GameCore", "AttachmentTask", {}}).edges.size() == 1);
    const auto resource = extended.Describe(nullptr, {"RPG.GameCore", "AttachmentVisibilityNode", {}});
    Check(!resource.disable_task && resource.strings.size() == 1 && resource.edges.size() == 1);
    Check(resource.strings[0].kind == AnimationStringKind::ResourcePath);
    Check(extended.Describe(nullptr, {"RPG.GameCore", "TriggerEffect", {}}).strings.size() == 1);
    Check(extended.Describe(nullptr, {"RPG.GameCore", "RemoveEffect", {}}).strings.size() == 1);
    const auto sound = extended.Describe(nullptr, {"RPG.GameCore", "TriggerSoundInAnim", {}});
    Check(sound.strings.size() == 1 && sound.strings[0].kind == AnimationStringKind::AnimationSound &&
          sound.strings[0].field.name == "SoundName");
    extended.EnableStrings(false);
    Check(extended.Describe(nullptr, {"RPG.GameCore", "AttachmentTask", {}}).edges.empty());
    const auto defaults = DisabledOwnedAnimationTasks({false, true, false, false}, {false, false});
    const auto opted_in = DisabledOwnedAnimationTasks({}, {});
    const auto only_input_lock = DisabledOwnedAnimationTasks({true, false, false, true}, {});
    auto has = [](const auto& list, const char* type) {
        return std::find(list.begin(), list.end(), type) != list.end();
    };
    Check(has(defaults, "RPG.Client.AdventureGameplayLockWithDelay") &&
          has(defaults, "RPG.GameCore.GlobalMainIntensityEffect"));
    Check(has(defaults, "RPG.GameCore.GlobalTimeSlow") && has(defaults, "RPG.GameCore.RemoveGlobalTimeSlow"));
    Check(has(defaults, "RPG.GameCore.VCameraNoiseChange") && !has(opted_in, "RPG.GameCore.VCameraNoiseChange"));
    Check(opted_in.empty());
    Check(only_input_lock == std::vector<std::string>{"RPG.Client.AdventureGameplayLockWithDelay"});
    std::cout << "Animation config schema passed: declared task paths, unnamed carriers, cycles, value boundaries and "
                 "per-domain cache. Synthetic declarations only.\n";
}
