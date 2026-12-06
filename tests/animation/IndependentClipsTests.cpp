#include "../../src/animation/IndependentClips.hpp"
#include "../../src/unity/PlayableToken.hpp"
#include <hksr/managed/ManagedObjects.hpp>
#include <hksr/metadata/MetadataResolver.hpp>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace hksr::api;
using hksr::api::detail::IndependentClips;
using hksr::api::detail::PlayableToken;

int info_tag, clip_type_obj, mono_type_obj, animator_obj, root_tr_obj, go_obj, mono_obj, grounder_obj, ctrl_obj,
    mask_obj_storage;

struct FakeEnv {
    std::map<int, void*> roots;
    int next_root = 0;
    std::vector<std::unique_ptr<std::string>> strings;
    struct ClipAsset {
        std::string path;
        float length = 1.0f;
        bool looping = false;
    };
    std::map<std::string, std::unique_ptr<ClipAsset>> assets;
    std::set<void*> live_assets;

    std::uintptr_t next_handle = 100;
    std::uintptr_t active_graph = 0;
    std::uintptr_t active_output = 0;
    std::uintptr_t active_mixer = 0;
    std::uintptr_t active_layer_mixer = 0;
    std::uintptr_t output_source_handle = 0;
    int mixer_input_count = 0;
    int layer_mixer_input_count = 0;
    float layer_mixer_weights[1]{0.f};
    struct FakeTransform {
        std::string name;
        std::vector<FakeTransform*> children;
    };
    FakeTransform root_tr_node;
    std::vector<std::unique_ptr<FakeTransform>> tr_nodes;
    int tr_get_child_calls = 0;
    std::vector<std::string> mask_paths;
    std::vector<bool> mask_active;
    int mask_ctor_calls = 0;
    int mask_destroy_calls = 0;
    int set_layer_mask_calls = 0;
    float slot_weights[3]{0.f, 0.f, 0.f};
    std::uintptr_t slot_nodes[3]{0, 0, 0};
    std::map<std::uintptr_t, double> node_times;
    std::map<std::uintptr_t, double> node_speeds;
    std::set<std::uintptr_t> live_nodes;

    void* current_controller = &ctrl_obj;
    bool root_motion = true;
    bool foot_ik_forbidden = false;
    bool grounder_enabled = false;
    int set_controller_calls = 0;
    int set_controller_null_calls = 0;
    int animator_update_calls = 0;
    int enable_foot_ik_calls = 0;
    int graph_create_calls = 0;
    int graph_destroy_calls = 0;
    int evaluate_calls = 0;
    int output_weight_calls = 0;
    float output_weight = 1.f;
    float suppressed_layer_weight = 1.f;

    void Reset(bool has_controller) {
        roots.clear();
        next_root = 0;
        strings.clear();
        assets.clear();
        live_assets.clear();
        next_handle = 100;
        active_graph = active_output = active_mixer = active_layer_mixer = output_source_handle = 0;
        mixer_input_count = layer_mixer_input_count = 0;
        layer_mixer_weights[0] = 0.f;
        root_tr_node = {"NPC_Avatar_Girl_Klara_00_Render(Clone)", {}};
        tr_nodes.clear();
        tr_get_child_calls = 0;
        mask_paths.clear();
        mask_active.clear();
        mask_ctor_calls = mask_destroy_calls = set_layer_mask_calls = 0;
        for (int i = 0; i < 3; ++i) {
            slot_weights[i] = 0.f;
            slot_nodes[i] = 0;
        }
        node_times.clear();
        node_speeds.clear();
        live_nodes.clear();
        current_controller = has_controller ? &ctrl_obj : nullptr;
        root_motion = true;
        foot_ik_forbidden = false;
        grounder_enabled = false;
        set_controller_calls = set_controller_null_calls = animator_update_calls = enable_foot_ik_calls = 0;
        graph_create_calls = graph_destroy_calls = evaluate_calls = output_weight_calls = 0;
        output_weight = 1.f;
        suppressed_layer_weight = 1.f;
    }

    void Advance(double dt) {
        if (active_mixer)
            node_times[active_mixer] += dt;
        for (auto h : live_nodes) {
            const auto sp = node_speeds.count(h) ? node_speeds[h] : 1.0;
            node_times[h] += dt * sp;
        }
    }
};

FakeEnv* g = nullptr;

void CheckAt(bool cond, int line) {
    if (!cond)
        throw std::runtime_error("IndependentClipsTests failed at line " + std::to_string(line));
}
#define Check(cond) CheckAt((cond), __LINE__)

bool Near(float a, float b, float eps = 1e-3f) {
    return std::fabs(a - b) <= eps;
}

template <class T> Method M(T fn) {
    return {reinterpret_cast<void*>(fn), &info_tag};
}

// ReferenceMethods
int __fastcall Retain(void* obj, int, int, void*) {
    g->roots[++g->next_root] = obj;
    return g->next_root;
}
void* __fastcall GetTarget(int id, void*) {
    return g->roots.at(id);
}
void __fastcall FreeRoot(int id, void*) {
    g->roots.erase(id);
}
void* __fastcall LoadAsset(void* path_obj, void* type_obj, bool, void*) {
    Check(type_obj == &clip_type_obj);
    const auto& path = *static_cast<std::string*>(path_obj);
    auto& slot = g->assets[path];
    if (!slot) {
        slot = std::make_unique<FakeEnv::ClipAsset>();
        slot->path = path;
        slot->length = 1.0f;
        slot->looping = path.find("Loop") != std::string::npos;
    }
    g->live_assets.insert(slot.get());
    return slot.get();
}
void __fastcall ReleaseAsset(void* obj, void*) {
    g->live_assets.erase(obj);
}

// PlayableGraph / PlayableHandle / Output / Clip
void __fastcall GraphCreate(void*, PlayableToken* out, void*) {
    g->active_graph = ++g->next_handle;
    ++g->graph_create_calls;
    *out = {g->active_graph, 1, 0};
}
bool __fastcall GraphValid(PlayableToken* tok, void*) {
    return tok && tok->handle != 0 && tok->handle == g->active_graph;
}
void __fastcall GraphDestroy(PlayableToken* tok, void*) {
    Check(tok && tok->handle == g->active_graph);
    g->active_graph = 0;
    g->active_output = 0;
    g->active_mixer = 0;
    g->active_layer_mixer = 0;
    g->live_nodes.clear();
    for (int i = 0; i < 3; ++i) {
        g->slot_nodes[i] = 0;
        g->slot_weights[i] = 0.f;
    }
    g->layer_mixer_weights[0] = 0.f;
    ++g->graph_destroy_calls;
}
void __fastcall GraphSetMode(PlayableToken* tok, int mode, void*) {
    Check(tok && tok->handle == g->active_graph && mode == 1);
}
void __fastcall GraphPlay(PlayableToken* tok, void*) {
    Check(tok && tok->handle == g->active_graph);
}
void __fastcall GraphEvaluate(PlayableToken* tok, float, void*) {
    Check(tok && tok->handle == g->active_graph);
    ++g->evaluate_calls;
}
void __fastcall DestroyNode(PlayableToken* gr, PlayableToken* node, void*) {
    Check(gr && gr->handle == g->active_graph && node && g->live_nodes.count(node->handle));
    g->live_nodes.erase(node->handle);
}
bool __fastcall ConnectNode(PlayableToken* gr, PlayableToken* src, int src_port, PlayableToken* dst, int dst_port,
                            void*) {
    Check(gr && gr->handle == g->active_graph && src_port == 0 && dst && src);
    if (dst->handle == g->active_layer_mixer) {
        Check(src->handle == g->active_mixer && dst_port == 0 && g->layer_mixer_input_count == 1);
        return true;
    }
    Check(dst->handle == g->active_mixer);
    Check(dst_port >= 0 && dst_port < g->mixer_input_count && g->slot_nodes[dst_port] == 0);
    g->slot_nodes[dst_port] = src->handle;
    return true;
}
void __fastcall DisconnectNode(PlayableToken* gr, PlayableToken* dst, int dst_port, void*) {
    Check(gr && gr->handle == g->active_graph && dst && dst->handle == g->active_mixer);
    Check(dst_port >= 0 && dst_port < g->mixer_input_count && g->slot_nodes[dst_port] != 0);
    g->slot_nodes[dst_port] = 0;
}
double __fastcall GetTime(PlayableToken* node, void*) {
    Check(node && node->handle != 0);
    return g->node_times[node->handle];
}
void __fastcall SetTime(PlayableToken* node, double t, void*) {
    Check(node && node->handle != 0);
    g->node_times[node->handle] = t;
}
void __fastcall SetSpeed(PlayableToken* node, double s, void*) {
    Check(node && node->handle != 0);
    g->node_speeds[node->handle] = s;
}
void __fastcall SetInputCount(PlayableToken* mixer, int count, void*) {
    if (mixer && mixer->handle == g->active_layer_mixer) {
        Check(count == 1);
        g->layer_mixer_input_count = count;
        return;
    }
    Check(mixer && mixer->handle == g->active_mixer && count == 3);
    g->mixer_input_count = count;
}
void __fastcall SetInputWeight(PlayableToken* mixer, int slot, float weight, void*) {
    if (mixer && mixer->handle == g->active_layer_mixer) {
        Check(slot >= 0 && slot < g->layer_mixer_input_count);
        g->layer_mixer_weights[slot] = weight;
        return;
    }
    Check(mixer && mixer->handle == g->active_mixer && slot >= 0 && slot < g->mixer_input_count);
    g->slot_weights[slot] = weight;
}
bool __fastcall CreateLayerMixer(PlayableToken* gr, PlayableToken* out, void*) {
    Check(gr && gr->handle == g->active_graph);
    g->active_layer_mixer = ++g->next_handle;
    *out = {g->active_layer_mixer, 1, 0};
    return true;
}
void __fastcall SetLayerMask(PlayableToken* lm, std::uint32_t layer, void* mask, void*) {
    Check(lm && lm->handle == g->active_layer_mixer && layer < static_cast<std::uint32_t>(g->layer_mixer_input_count) &&
          mask == &mask_obj_storage);
    ++g->set_layer_mask_calls;
}
void __fastcall MaskCtor(void* mask, void*) {
    Check(mask == &mask_obj_storage);
    ++g->mask_ctor_calls;
}
void __fastcall MaskSetCount(void* mask, int count, void*) {
    Check(mask == &mask_obj_storage && count >= 0);
    g->mask_paths.assign(static_cast<std::size_t>(count), {});
    g->mask_active.assign(static_cast<std::size_t>(count), false);
}
void __fastcall MaskSetPath(void* mask, int idx, void* text, void*) {
    Check(mask == &mask_obj_storage && idx >= 0 && static_cast<std::size_t>(idx) < g->mask_paths.size() && text);
    g->mask_paths[static_cast<std::size_t>(idx)] = *static_cast<std::string*>(text);
}
void __fastcall MaskSetActive(void* mask, int idx, bool active, void*) {
    Check(mask == &mask_obj_storage && idx >= 0 && static_cast<std::size_t>(idx) < g->mask_active.size());
    g->mask_active[static_cast<std::size_t>(idx)] = active;
}
void* __fastcall CompGetTransform(void* recv, void*) {
    Check(recv == &animator_obj);
    return &g->root_tr_node;
}
int __fastcall TrChildCount(void* tr, void*) {
    Check(tr != nullptr);
    return static_cast<int>(static_cast<FakeEnv::FakeTransform*>(tr)->children.size());
}
void* __fastcall TrGetChild(void* tr, int idx, void*) {
    auto* node = static_cast<FakeEnv::FakeTransform*>(tr);
    Check(node && idx >= 0 && static_cast<std::size_t>(idx) < node->children.size());
    ++g->tr_get_child_calls;
    return node->children[static_cast<std::size_t>(idx)];
}
void* __fastcall ObjGetName(void* obj, void*) {
    auto* node = static_cast<FakeEnv::FakeTransform*>(obj);
    Check(node != nullptr);
    return &node->name;
}
void __fastcall DestroyUnityObject(void* obj, void*) {
    Check(obj == &mask_obj_storage);
    ++g->mask_destroy_calls;
}
int __fastcall StrLength(void* obj, void*) {
    return static_cast<int>(static_cast<std::string*>(obj)->size());
}
std::uint16_t __fastcall StrChars(void* obj, int idx, void*) {
    return static_cast<unsigned char>(static_cast<std::string*>(obj)->at(static_cast<std::size_t>(idx)));
}

bool __fastcall CreateMixer(PlayableToken* gr, bool, PlayableToken* out, void*) {
    Check(gr && gr->handle == g->active_graph);
    g->active_mixer = ++g->next_handle;
    g->node_times[g->active_mixer] = 0.0;
    *out = {g->active_mixer, 1, 0};
    return true;
}
bool __fastcall CreateOutput(PlayableToken* gr, void*, PlayableToken* out, void*) {
    Check(gr && gr->handle == g->active_graph);
    g->active_output = ++g->next_handle;
    *out = {g->active_output, 1, 0};
    return true;
}
void __fastcall OutputSetTarget(PlayableToken* out, void* target, void*) {
    Check(out && out->handle == g->active_output && target == &animator_obj);
}
void __fastcall OutputSetSource(PlayableToken* out, PlayableToken* src, int port, void*) {
    Check(out && out->handle == g->active_output && src &&
          (src->handle == g->active_mixer || src->handle == g->active_layer_mixer) && port == 0);
    g->output_source_handle = src->handle;
}
void __fastcall OutputSetWeight(PlayableToken* out, float weight, void*) {
    Check(out && out->handle == g->active_output);
    g->output_weight = weight;
    ++g->output_weight_calls;
}
bool __fastcall CreateClip(PlayableToken* gr, void* asset, PlayableToken* out, void*) {
    Check(gr && gr->handle == g->active_graph && g->live_assets.count(asset));
    const auto h = ++g->next_handle;
    g->live_nodes.insert(h);
    g->node_times[h] = 0.0;
    g->node_speeds[h] = 1.0;
    *out = {h, 1, 0};
    return true;
}
void __fastcall ClipLoopOverride(PlayableToken* node, bool, void*) {
    Check(node && g->live_nodes.count(node->handle));
}
void __fastcall ClipLoopTime(PlayableToken* node, bool, void*) {
    Check(node && g->live_nodes.count(node->handle));
}
float __fastcall ClipLength(void* asset, void*) {
    return static_cast<FakeEnv::ClipAsset*>(asset)->length;
}
bool __fastcall ClipNativeLoop(void* asset, void*) {
    return static_cast<FakeEnv::ClipAsset*>(asset)->looping;
}

// Carrier Handoff
void* __fastcall AnimGetController(void* recv, void*) {
    Check(recv == &animator_obj);
    return g->current_controller;
}
void __fastcall AnimSetController(void* recv, void* ctrl, void*) {
    Check(recv == &animator_obj);
    g->current_controller = ctrl;
    ++g->set_controller_calls;
    if (!ctrl)
        ++g->set_controller_null_calls;
}
bool __fastcall AnimGetRootMotion(void* recv, void*) {
    Check(recv == &animator_obj);
    return g->root_motion;
}
void __fastcall AnimSetRootMotion(void* recv, bool v, void*) {
    Check(recv == &animator_obj);
    g->root_motion = v;
}
int __fastcall AnimGetLayerIndex(void* recv, void*, void*) {
    Check(recv == &animator_obj);
    return 1;
}
void __fastcall AnimSetLayerWeight(void* recv, int layer, float w, void*) {
    Check(recv == &animator_obj && layer == 1);
    g->suppressed_layer_weight = w;
}
void __fastcall AnimUpdate(void* recv, float dt, void*) {
    Check(recv == &animator_obj && dt == 0.f);
    ++g->animator_update_calls;
}
void* __fastcall CompGetGo(void* recv, void*) {
    Check(recv == &animator_obj);
    return &go_obj;
}
void* __fastcall GoGetInParent(void* recv, void* type, void*) {
    Check(recv == &go_obj && type == &mono_type_obj);
    return &mono_obj;
}
void __fastcall MonoForbidFootIk(void* recv, bool forbid, void*) {
    Check(recv == &mono_obj);
    g->foot_ik_forbidden = forbid;
}
void* __fastcall MonoGetGrounderIk(void* recv, void*) {
    Check(recv == &mono_obj);
    return &grounder_obj;
}
void __fastcall MonoEnableFootIk(void* recv, void*) {
    Check(recv == &mono_obj);
    ++g->enable_foot_ik_calls;
}
void __fastcall BehaviourSetEnabled(void* recv, bool enabled, void*) {
    Check(recv == &grounder_obj);
    g->grounder_enabled = enabled;
}

struct FakeObjects final : ManagedObjects {
    ObjectResult NewStringUtf8(const char* text) override {
        g->strings.push_back(std::make_unique<std::string>(text ? text : ""));
        return {{true, 0}, g->strings.back().get()};
    }
    ObjectResult AllocateObject(const char* ns, const char* name) override {
        if (std::string(ns) == "UnityEngine" && std::string(name) == "AvatarMask")
            return {{true, 0}, &mask_obj_storage};
        throw std::runtime_error("unexpected allocation");
    }
    ObjectResult ManagedType(const char* ns, const char* name) override {
        if (std::string(ns) == "UnityEngine" && std::string(name) == "AnimationClip")
            return {{true, 0}, &clip_type_obj};
        if (std::string(ns) == "RPG.Client" && std::string(name) == "CharacterMonoAvatar")
            return {{true, 0}, &mono_type_obj};
        throw std::runtime_error("unexpected managed type");
    }
};

MetadataResolver MakeResolver(bool with_output_weight, bool with_body_mask = false) {
    constexpr auto gr = "UnityEngine.Playables.PlayableGraph&";
    constexpr auto hr = "UnityEngine.Playables.PlayableHandle&";
    constexpr auto outr = "UnityEngine.Playables.PlayableOutputHandle&";

    DeclaredType output_handle{
        "UnityEngine.Playables",
        "PlayableOutputHandle",
        {{"SetSourcePlayable_Injected", "System.Void", {outr, hr, "System.Int32"}, true, M(OutputSetSource)}}};
    if (with_output_weight)
        output_handle.methods.push_back(
            {"SetWeight_Injected", "System.Void", {outr, "System.Single"}, true, M(OutputSetWeight)});

    DeclaredType animator_type{
        "UnityEngine",
        "Animator",
        {{"get_runtimeAnimatorController", "UnityEngine.RuntimeAnimatorController", {}, false, M(AnimGetController)},
         {"set_runtimeAnimatorController", "System.Void", {"UnityEngine.RuntimeAnimatorController"}, false,
          M(AnimSetController)},
         {"get_applyRootMotion", "System.Boolean", {}, false, M(AnimGetRootMotion)},
         {"set_applyRootMotion", "System.Void", {"System.Boolean"}, false, M(AnimSetRootMotion)},
         {"GetLayerIndex", "System.Int32", {"System.String"}, false, M(AnimGetLayerIndex)},
         {"SetLayerWeight", "System.Void", {"System.Int32", "System.Single"}, false, M(AnimSetLayerWeight)},
         {"Update", "System.Void", {"System.Single"}, false, M(AnimUpdate)}}};

    std::vector<DeclaredType> types{
        {"UnityEngine.Playables",
         "PlayableGraph",
         {{"Create_Injected", "System.Void", {"System.String", gr}, true, M(GraphCreate)},
          {"IsValid_Injected", "System.Boolean", {gr}, true, M(GraphValid)},
          {"Destroy_Injected", "System.Void", {gr}, true, M(GraphDestroy)},
          {"SetTimeUpdateMode_Injected", "System.Void", {gr, "UnityEngine.Playables.DirectorUpdateMode"}, true,
           M(GraphSetMode)},
          {"Play_Injected", "System.Void", {gr}, true, M(GraphPlay)},
          {"Evaluate_Injected", "System.Void", {gr, "System.Single"}, true, M(GraphEvaluate)},
          {"DestroyPlayableInternal_Injected", "System.Void", {gr, hr}, true, M(DestroyNode)},
          {"ConnectInternal_Injected", "System.Boolean", {gr, hr, "System.Int32", hr, "System.Int32"}, true,
           M(ConnectNode)},
          {"DisconnectInternal_Injected", "System.Void", {gr, hr, "System.Int32"}, true, M(DisconnectNode)}}},
        {"UnityEngine.Playables",
         "PlayableHandle",
         {{"GetTime_Injected", "System.Double", {hr}, true, M(GetTime)},
          {"SetTime_Injected", "System.Void", {hr, "System.Double"}, true, M(SetTime)},
          {"SetSpeed_Injected", "System.Void", {hr, "System.Double"}, true, M(SetSpeed)},
          {"SetInputCount_Injected", "System.Void", {hr, "System.Int32"}, true, M(SetInputCount)},
          {"SetInputWeightFromIndex_Injected", "System.Void", {hr, "System.Int32", "System.Single"}, true,
           M(SetInputWeight)}}},
        output_handle,
        {"UnityEngine.Animations",
         "AnimationMixerPlayable",
         {{"CreateHandleInternal_Injected", "System.Boolean", {gr, "System.Boolean", hr}, true, M(CreateMixer)}}},
        {"UnityEngine.Animations",
         "AnimationPlayableGraphExtensions",
         {{"InternalCreateAnimationOutput", "System.Boolean", {gr, "System.String", outr}, true, M(CreateOutput)}}},
        {"UnityEngine.Animations",
         "AnimationPlayableOutput",
         {{"InternalSetTarget", "System.Void", {outr, "UnityEngine.Animator"}, true, M(OutputSetTarget)}}},
        {"UnityEngine.Animations",
         "AnimationClipPlayable",
         {{"CreateHandleInternal_Injected", "System.Boolean", {gr, "UnityEngine.AnimationClip", hr}, true,
           M(CreateClip)},
          {"SetOverrideLoopTimeInternal", "System.Void", {hr, "System.Boolean"}, true, M(ClipLoopOverride)},
          {"SetLoopTimeInternal", "System.Void", {hr, "System.Boolean"}, true, M(ClipLoopTime)}}},
        {"UnityEngine", "AnimationClip", {{"get_length", "System.Single", {}, false, M(ClipLength)}}},
        {"UnityEngine", "Motion", {{"get_isLooping", "System.Boolean", {}, false, M(ClipNativeLoop)}}},
        animator_type,
        {"UnityEngine",
         "Component",
         {{"get_gameObject", "UnityEngine.GameObject", {}, false, M(CompGetGo)},
          {"get_transform", "UnityEngine.Transform", {}, false, M(CompGetTransform)}}},
        {"UnityEngine",
         "GameObject",
         {{"GetComponentInParent", "UnityEngine.Component", {"System.Type"}, false, M(GoGetInParent)}}},
        {"RPG.Client",
         "CharacterMonoAvatar",
         {{"ForbidFootIK", "System.Void", {"System.Boolean"}, false, M(MonoForbidFootIk)},
          {"get_GrounderIK", "RootMotion.FinalIK.GrounderIK", {}, false, M(MonoGetGrounderIk)},
          {"EnableFootIK", "System.Void", {}, false, M(MonoEnableFootIk)}}},
        {"UnityEngine", "Behaviour", {{"set_enabled", "System.Void", {"System.Boolean"}, false, M(BehaviourSetEnabled)}}},
    };
    if (with_body_mask) {
        types.push_back(
            {"UnityEngine.Animations",
             "AnimationLayerMixerPlayable",
             {{"CreateHandleInternal_Injected", "System.Boolean", {gr, hr}, true, M(CreateLayerMixer)},
              {"SetLayerMaskFromAvatarMaskInternal", "System.Void", {hr, "System.UInt32", "UnityEngine.AvatarMask"},
               true, M(SetLayerMask)}}});
        types.push_back({"UnityEngine",
                         "AvatarMask",
                         {{".ctor", "System.Void", {}, false, M(MaskCtor)},
                          {"set_transformCount", "System.Void", {"System.Int32"}, false, M(MaskSetCount)},
                          {"SetTransformPath", "System.Void", {"System.Int32", "System.String"}, false,
                           M(MaskSetPath)},
                          {"SetTransformActive", "System.Void", {"System.Int32", "System.Boolean"}, false,
                           M(MaskSetActive)}}});
        types.push_back({"UnityEngine",
                         "Transform",
                         {{"get_childCount", "System.Int32", {}, false, M(TrChildCount)},
                          {"GetChild", "UnityEngine.Transform", {"System.Int32"}, false, M(TrGetChild)}}});
        types.push_back({"UnityEngine",
                         "Object",
                         {{"get_name", "System.String", {}, false, M(ObjGetName)},
                          {"Destroy", "System.Void", {"UnityEngine.Object"}, true, M(DestroyUnityObject)}}});
        types.push_back({"System",
                         "String",
                         {{"get_Length", "System.Int32", {}, false, M(StrLength)},
                          {"get_Chars", "System.Char", {"System.Int32"}, false, M(StrChars)}}});
    }
    return MetadataResolver(std::move(types));
}

ReferenceMethods MakeRefs() {
    return {M(Retain), M(GetTarget), M(FreeRoot), M(LoadAsset), M(ReleaseAsset)};
}

FakeEnv::FakeTransform& AddChild(FakeEnv& env, FakeEnv::FakeTransform& parent, const char* name) {
    auto node = std::make_unique<FakeEnv::FakeTransform>();
    node->name = name;
    auto* ptr = node.get();
    env.tr_nodes.push_back(std::move(node));
    parent.children.push_back(ptr);
    return *ptr;
}

void TestRoute2BAndThreeSlotMixer() {
    FakeEnv env;
    g = &env;
    env.Reset(true);
    auto resolver = MakeResolver(true);
    FakeObjects objects;
    IndependentClips clips(resolver, objects, MakeRefs());

    // 1. Fresh play on exploration carrier: controller MUST stay attached; output fades 0 -> 1.
    clips.Play(&animator_obj, "Sit_BS", "Sit_Loop", false, std::nullopt, 0.20f);
    Check(env.graph_create_calls == 1 && env.mixer_input_count == 3);
    Check(env.set_controller_calls == 0 && env.current_controller == &ctrl_obj);
    Check(env.foot_ik_forbidden && !env.root_motion);
    Check(Near(env.output_weight, 0.0f));
    Check(Near(env.slot_weights[0], 1.0f) && Near(env.slot_weights[1], 0.0f) && Near(env.slot_weights[2], 0.0f));

    env.Advance(0.10);
    auto s = clips.Service(&animator_obj, 1.0);
    Check(s.available && s.start_active && s.has_successor && Near(env.output_weight, 0.5f));

    env.Advance(0.10);
    s = clips.Service(&animator_obj, 1.0);
    Check(s.available && Near(env.output_weight, 1.0f));

    // Blend Sit_BS -> Sit_Loop and retire start.
    s = clips.Blend(0.5f, false);
    Check(s.loop_active && Near(env.slot_weights[0], 0.5f) && Near(env.slot_weights[1], 0.5f));
    s = clips.Blend(1.0f, true);
    Check(!s.start_active && s.loop_active && Near(env.slot_weights[0], 0.0f) && Near(env.slot_weights[1], 1.0f));
    Check(env.live_nodes.size() == 1);

    // 2. Switch from Sit_Loop to 3-phase ending (Sit_AS + StandBy) with crossfade!
    clips.Play(&animator_obj, "Sit_AS", "StandBy", false, std::nullopt, 0.20f);
    Check(env.graph_create_calls == 1);
    Check(env.live_nodes.size() == 3);
    Check(Near(env.slot_weights[1], 1.0f) && Near(env.slot_weights[2], 0.0f) && Near(env.slot_weights[0], 0.0f));

    env.Advance(0.10);
    s = clips.Service(&animator_obj, 1.0);
    Check(Near(env.slot_weights[1], 0.5f) && Near(env.slot_weights[2], 0.5f) && Near(env.slot_weights[0], 0.0f));

    s = clips.Blend(0.4f, false);
    Check(Near(env.slot_weights[1], 0.5f) && Near(env.slot_weights[2], 0.3f) && Near(env.slot_weights[0], 0.2f));
    Check(Near(env.slot_weights[0] + env.slot_weights[1] + env.slot_weights[2], 1.0f));

    env.Advance(0.10);
    s = clips.Service(&animator_obj, 1.0);
    Check(env.slot_nodes[1] == 0 && Near(env.slot_weights[1], 0.0f));
    Check(Near(env.slot_weights[2], 0.6f) && Near(env.slot_weights[0], 0.4f));
    Check(env.live_nodes.size() == 2);

    // 3. Graceful Stop(0.20f): output fades 1 -> 0, graph stays alive until 0, then destroys and restores carrier.
    Check(clips.Stop(0.20f));
    Check(env.active_graph != 0 && env.graph_destroy_calls == 0 && env.foot_ik_forbidden);
    env.Advance(0.10);
    s = clips.Service(&animator_obj, 1.0);
    Check(!s.available && Near(env.output_weight, 0.5f) && env.active_graph != 0);

    // Interrupt fade-out mid-flight with a new Play!
    clips.Play(&animator_obj, "Wave", "", false, true, 0.20f);
    Check(env.graph_create_calls == 1 && env.graph_destroy_calls == 0);
    Check(Near(env.output_weight, 0.5f));
    env.Advance(0.10);
    s = clips.Service(&animator_obj, 1.0);
    Check(s.available && Near(env.output_weight, 0.75f));
    env.Advance(0.10);
    s = clips.Service(&animator_obj, 1.0);
    Check(s.available && Near(env.output_weight, 1.0f));

    Check(clips.Stop(0.25f));
    env.Advance(0.25);
    s = clips.Service(&animator_obj, 1.0);
    Check(!s.available && env.active_graph == 0 && env.graph_destroy_calls == 1);
    Check(env.set_controller_calls == 0 && env.current_controller == &ctrl_obj);
    Check(!env.foot_ik_forbidden && env.grounder_enabled && env.enable_foot_ik_calls == 1 && env.root_motion);

    Check(clips.Close());
    Check(env.roots.empty() && env.live_assets.empty());
}

void TestNonCarrierAndFallback() {
    {
        FakeEnv env;
        g = &env;
        env.Reset(false);
        auto resolver = MakeResolver(true);
        FakeObjects objects;
        IndependentClips clips(resolver, objects, MakeRefs());

        clips.Play(&animator_obj, "Idle_Loop", "", false, true, 0.20f);
        Check(Near(env.output_weight, 1.0f));
        Check(clips.Stop(0.25f));
        Check(env.active_graph == 0 && env.graph_destroy_calls == 1);
        Check(clips.Close() && env.roots.empty() && env.live_assets.empty());
    }
    {
        FakeEnv env;
        g = &env;
        env.Reset(true);
        auto resolver = MakeResolver(false);
        FakeObjects objects;
        IndependentClips clips(resolver, objects, MakeRefs());

        clips.Play(&animator_obj, "Attack", "", false, false, 0.20f);
        Check(env.set_controller_null_calls == 1 && env.current_controller == nullptr);
        Check(clips.Stop(0.25f));
        Check(env.active_graph == 0 && env.current_controller == &ctrl_obj);
        Check(env.animator_update_calls == 1 && Near(env.suppressed_layer_weight, 0.f));
        Check(clips.Close() && env.roots.empty() && env.live_assets.empty());
    }
}

void TestBodyMaskExcludesFaceSubtree() {
    {
        FakeEnv env;
        g = &env;
        env.Reset(true);
        AddChild(env, env.root_tr_node, "Body");
        auto& main_n = AddChild(env, env.root_tr_node, "Main");
        auto& root_m = AddChild(env, main_n, "Root_M");
        auto& head_m = AddChild(env, root_m, "Head_M");
        auto& face_grp = AddChild(env, head_m, "joint_skin_GRP");
        auto& face_jnt = AddChild(env, face_grp, "joint_face");
        AddChild(env, face_jnt, "mouthLower_M");
        AddChild(env, root_m, "Shoulder_L");

        auto resolver = MakeResolver(true, true);
        FakeObjects objects;
        IndependentClips clips(resolver, objects, MakeRefs());

        clips.Play(&animator_obj, "Alert01", "", false, false, 0.20f);
        Check(env.mask_ctor_calls == 1 && env.set_layer_mask_calls == 1 && env.mask_destroy_calls == 0);
        Check(env.active_layer_mixer != 0 && env.output_source_handle == env.active_layer_mixer);
        Check(Near(env.layer_mixer_weights[0], 1.f));
        Check(env.tr_get_child_calls == 6);
        Check(env.mask_paths.size() == 7);
        Check(env.mask_paths[0].empty() && env.mask_active[0]);
        Check(env.mask_paths[1] == "Body" && env.mask_active[1]);
        Check(env.mask_paths[2] == "Main" && env.mask_active[2]);
        Check(env.mask_paths[3] == "Main/Root_M" && env.mask_active[3]);
        Check(env.mask_paths[4] == "Main/Root_M/Head_M" && env.mask_active[4]);
        Check(env.mask_paths[5] == "Main/Root_M/Shoulder_L" && env.mask_active[5]);
        Check(env.mask_paths[6] == "Main/Root_M/Head_M/joint_skin_GRP" && !env.mask_active[6]);

        // Second Play/Stop reuses cached AvatarMask; Close() destroys it cleanly.
        Check(clips.Stop(0.f));
        Check(env.active_layer_mixer == 0 && env.mask_destroy_calls == 0);
        clips.Play(&animator_obj, "Alert01", "", false, false, 0.f);
        Check(env.mask_ctor_calls == 1 && env.set_layer_mask_calls == 2);
        Check(clips.Close() && env.mask_destroy_calls == 1 && env.roots.empty() && env.live_assets.empty());
    }
    {
        FakeEnv env;
        g = &env;
        env.Reset(true);
        auto& main_n = AddChild(env, env.root_tr_node, "Main");
        AddChild(env, main_n, "Root_M");

        auto resolver = MakeResolver(true, true);
        FakeObjects objects;
        IndependentClips clips(resolver, objects, MakeRefs());

        clips.Play(&animator_obj, "Alert01", "", false, false, 0.20f);
        Check(env.mask_ctor_calls == 0 && env.mask_destroy_calls == 0 && env.set_layer_mask_calls == 0);
        Check(env.active_layer_mixer == 0 && env.output_source_handle == env.active_mixer);
        Check(clips.Close() && env.roots.empty() && env.live_assets.empty());
    }
}
} // namespace

int main() {
    TestRoute2BAndThreeSlotMixer();
    TestNonCarrierAndFallback();
    TestBodyMaskExcludesFaceSubtree();
    std::cout << "IndependentClips Route 2B, 3-slot mixer, body mask, and fallback passed.\n";
    return 0;
}
