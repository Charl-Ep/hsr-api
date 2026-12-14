#include "../../adapters/entity/ExplorationControllerBindings.hpp"
#include "../support/NativeMetadataFixture.hpp"
#include <hksr/native/MetadataProvider.hpp>
#include <hksr/unity/OwnedUnityObjects.hpp>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#define HKSR_TEST_CHECK(cond)                                                                                          \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::cerr << "CHECK FAILED at line " << __LINE__ << ": " #cond << "\n";                                    \
            std::exit(1);                                                                                              \
        }                                                                                                              \
    } while (false)

namespace {
using namespace hksr::api;
using namespace hksr::api::detail;
using hksr::test::FakeMethod;
using hksr::test::Pointer;

struct FakeClass {
    const char* ns;
    const char* name;
    std::vector<FakeMethod*> methods;
};

struct FakeString {
    std::string text;
};

struct FakeClip {
    std::string name;
};

struct FakeAoc {
    void* base = nullptr;
    bool alive = true;
    std::vector<FakeClip*> originals;
    std::map<std::string, void*> bound;
    int set_clip_calls = 0;
    int notify_calls = 0;
};

struct FakeBundle {
    std::string file;
    bool alive = true;
    int unload_calls = 0;
};

struct FakeEnv {
    static FakeEnv* current;

    std::vector<std::unique_ptr<FakeString>> strings;
    std::vector<std::unique_ptr<FakeClip>> clips;
    std::vector<std::unique_ptr<FakeAoc>> aocs;
    std::vector<std::unique_ptr<FakeBundle>> bundles;

    std::map<std::int32_t, void*> handles;
    std::int32_t next_handle = 1;
    int live_handles = 0;

    std::set<std::string> missing_logical_paths;
    std::map<std::string, FakeClip*> logical_assets;
    int active_logical_assets = 0;

    void* embedded_art_ctrl = reinterpret_cast<void*>(0x1001);
    void* loaded_template_ctrl = reinterpret_cast<void*>(0x2002);
    void* loaded_custom_ctrl = reinterpret_cast<void*>(0x3003);
    int destroy_calls = 0;
    int destroy_immediate_calls = 0;

    std::vector<std::string> template_slot_names;

    FakeString* MakeString(const std::string& s) {
        strings.push_back(std::make_unique<FakeString>(FakeString{s}));
        return strings.back().get();
    }

    FakeClip* MakeClip(const std::string& name) {
        clips.push_back(std::make_unique<FakeClip>(FakeClip{name}));
        return clips.back().get();
    }
};
FakeEnv* FakeEnv::current = nullptr;

// Native IL2CPP ObjectFunctions (no trailing MethodInfo)
void* __fastcall NativeNewString(const char* utf8) {
    return FakeEnv::current->MakeString(utf8 ? utf8 : "");
}
void* __fastcall NativeObjectNew(void* klass) {
    auto* cls = static_cast<FakeClass*>(klass);
    HKSR_TEST_CHECK(std::string(cls->name) == "AnimatorOverrideController");
    FakeEnv::current->aocs.push_back(std::make_unique<FakeAoc>());
    return FakeEnv::current->aocs.back().get();
}
void* __fastcall NativeClassGetType(void* klass) { return klass; }
void* __fastcall NativeTypeGetObject(void* type) {
    auto* cls = static_cast<FakeClass*>(type);
    return FakeEnv::current->MakeString(std::string(cls->ns) + "." + cls->name);
}

// Metadata callbacks using FakeClass
const char* __fastcall FakeClassName(void* c) { return static_cast<FakeClass*>(c)->name; }
const char* __fastcall FakeClassSpace(void* c) { return static_cast<FakeClass*>(c)->ns; }
void* __fastcall FakeNextMethod(void* c, void** iter) {
    auto* cls = static_cast<FakeClass*>(c);
    const auto idx = reinterpret_cast<std::uintptr_t>(*iter);
    *iter = reinterpret_cast<void*>(idx + 1);
    return idx < cls->methods.size() ? cls->methods[idx] : nullptr;
}
void* __fastcall FakeParent(void*, void*) { return nullptr; }

// Managed IL2CPP method stubs (with trailing MethodInfo* argument)
std::int32_t __fastcall FakeRetain(void* obj, std::int32_t, std::int32_t, void*) {
    auto* e = FakeEnv::current;
    const auto id = e->next_handle++;
    e->handles[id] = obj;
    ++e->live_handles;
    return id;
}
void* __fastcall FakeTarget(std::int32_t id, void*) {
    auto* e = FakeEnv::current;
    auto it = e->handles.find(id);
    return it == e->handles.end() ? nullptr : it->second;
}
void __fastcall FakeFree(std::int32_t id, void*) {
    auto* e = FakeEnv::current;
    if (e->handles.erase(id))
        --e->live_handles;
}
void* __fastcall FakeLoadAsset(void* path_obj, void*, bool, void*) {
    auto* e = FakeEnv::current;
    const std::string path = static_cast<FakeString*>(path_obj)->text;
    if (e->missing_logical_paths.count(path))
        return nullptr;
    auto* clip = e->MakeClip("Loaded:" + path);
    e->logical_assets[path] = clip;
    ++e->active_logical_assets;
    return clip;
}
void __fastcall FakeReleaseAsset(void*, void*) {
    --FakeEnv::current->active_logical_assets;
}
void* __fastcall FakeBundleOpen(void* path_obj, void*) {
    auto* e = FakeEnv::current;
    const std::string file = static_cast<FakeString*>(path_obj)->text;
    e->bundles.push_back(std::make_unique<FakeBundle>(FakeBundle{file, true, 0}));
    return e->bundles.back().get();
}
void* __fastcall FakeBundleLoad(void* bundle_obj, void* addr_obj, void* type_obj, void*) {
    auto* e = FakeEnv::current;
    auto* b = static_cast<FakeBundle*>(bundle_obj);
    const std::string addr = static_cast<FakeString*>(addr_obj)->text;
    const std::string type = static_cast<FakeString*>(type_obj)->text;
    if (addr == "missing")
        return nullptr;
    if (type == "UnityEngine.AnimationClip")
        return e->MakeClip("BundleClip:" + b->file + "@" + addr);
    if (b->file.find("template") != std::string::npos)
        return e->loaded_template_ctrl;
    return e->loaded_custom_ctrl;
}
void __fastcall FakeBundleUnload(void* bundle_obj, bool, void*) {
    auto* b = static_cast<FakeBundle*>(bundle_obj);
    ++b->unload_calls;
    b->alive = false;
}
bool __fastcall FakeObjAlive(void* obj, void*) {
    auto* e = FakeEnv::current;
    for (auto& a : e->aocs)
        if (a.get() == obj)
            return a->alive;
    for (auto& b : e->bundles)
        if (b.get() == obj)
            return b->alive;
    return obj != nullptr;
}
void __fastcall FakeObjDestroy(void*, void*) {
    ++FakeEnv::current->destroy_calls;
}
void __fastcall FakeObjDestroyImmediate(void* obj, void*) {
    auto* e = FakeEnv::current;
    ++e->destroy_immediate_calls;
    for (auto& a : e->aocs)
        if (a.get() == obj)
            a->alive = false;
}
void* __fastcall FakeObjName(void* obj, void*) {
    return FakeEnv::current->MakeString(static_cast<FakeClip*>(obj)->name);
}
std::int32_t __fastcall FakeStrLen(void* obj, void*) {
    return static_cast<std::int32_t>(static_cast<FakeString*>(obj)->text.size());
}
std::uint16_t __fastcall FakeStrChar(void* obj, std::int32_t idx, void*) {
    return static_cast<std::uint8_t>(static_cast<FakeString*>(obj)->text[static_cast<std::size_t>(idx)]);
}
void* __fastcall FakeAnimGetCtrl(void*, void*) {
    return FakeEnv::current->embedded_art_ctrl;
}
void __fastcall FakeAocCtor(void* self, void* base, void*) {
    auto* e = FakeEnv::current;
    auto* a = static_cast<FakeAoc*>(self);
    a->base = base;
    for (const auto& slot : e->template_slot_names)
        a->originals.push_back(e->MakeClip(slot));
}
std::int32_t __fastcall FakeAocCount(void* self, void*) {
    return static_cast<std::int32_t>(static_cast<FakeAoc*>(self)->originals.size());
}
void* __fastcall FakeAocGetOrig(void* self, std::int32_t idx, void*) {
    return static_cast<FakeAoc*>(self)->originals[static_cast<std::size_t>(idx)];
}
void __fastcall FakeAocSetClip(void* self, void* orig, void* replacement, bool notify, void*) {
    auto* a = static_cast<FakeAoc*>(self);
    HKSR_TEST_CHECK(!notify);
    a->bound[static_cast<FakeClip*>(orig)->name] = replacement;
    ++a->set_clip_calls;
}
void __fastcall FakeAocNotify(void* self, void*) {
    ++static_cast<FakeAoc*>(self)->notify_calls;
}

std::shared_ptr<RuntimeMetadata> CreateMetadata() {
    using namespace hksr::test;
    using hksr::api::native::MetadataConnection;
    using hksr::api::native::MetadataProvider;

    static FakeClass cls_bundle{"UnityEngine", "AssetBundle", {}};
    static FakeClass cls_obj{"UnityEngine", "Object", {}};
    static FakeClass cls_str{"System", "String", {}};
    static FakeClass cls_anim{"UnityEngine", "Animator", {}};
    static FakeClass cls_rac{"UnityEngine", "RuntimeAnimatorController", {}};
    static FakeClass cls_clip{"UnityEngine", "AnimationClip", {}};
    static FakeClass cls_aoc{"UnityEngine", "AnimatorOverrideController", {}};

    static FakeMethod m_b_open{&cls_bundle, Pointer(FakeBundleOpen), {}, 0x10, "LoadFromFile",
                               "UnityEngine.AssetBundle", {"System.String"}};
    static FakeMethod m_b_load{&cls_bundle, Pointer(FakeBundleLoad), {}, 0, "LoadAsset", "UnityEngine.Object",
                               {"System.String", "System.Type"}};
    static FakeMethod m_b_unload{&cls_bundle, Pointer(FakeBundleUnload), {}, 0, "Unload", "System.Void",
                                 {"System.Boolean"}};
    static FakeMethod m_o_alive{&cls_obj, Pointer(FakeObjAlive), {}, 0x10, "IsNativeObjectAlive", "System.Boolean",
                                {"UnityEngine.Object"}};
    static FakeMethod m_o_destroy{&cls_obj, Pointer(FakeObjDestroy), {}, 0x10, "Destroy", "System.Void",
                                  {"UnityEngine.Object"}};
    static FakeMethod m_o_destroy_now{&cls_obj, Pointer(FakeObjDestroyImmediate), {}, 0x10, "DestroyImmediate",
                                      "System.Void", {"UnityEngine.Object"}};
    static FakeMethod m_o_name{&cls_obj, Pointer(FakeObjName), {}, 0, "get_name", "System.String", {}};
    static FakeMethod m_s_len{&cls_str, Pointer(FakeStrLen), {}, 0, "get_Length", "System.Int32", {}};
    static FakeMethod m_s_chars{&cls_str, Pointer(FakeStrChar), {}, 0, "get_Chars", "System.Char", {"System.Int32"}};
    static FakeMethod m_a_get_ctrl{&cls_anim, Pointer(FakeAnimGetCtrl), {}, 0, "get_runtimeAnimatorController",
                                   "UnityEngine.RuntimeAnimatorController", {}};
    static FakeMethod m_aoc_ctor{&cls_aoc, Pointer(FakeAocCtor), {}, 0, ".ctor", "System.Void",
                                 {"UnityEngine.RuntimeAnimatorController"}};
    static FakeMethod m_aoc_cnt{&cls_aoc, Pointer(FakeAocCount), {}, 0, "get_overridesCount", "System.Int32", {}};
    static FakeMethod m_aoc_orig{&cls_aoc, Pointer(FakeAocGetOrig), {}, 0, "GetOriginalClip",
                                 "UnityEngine.AnimationClip", {"System.Int32"}};
    static FakeMethod m_aoc_set{&cls_aoc, Pointer(FakeAocSetClip), {}, 0, "SetClip", "System.Void",
                                {"UnityEngine.AnimationClip", "UnityEngine.AnimationClip", "System.Boolean"}};
    static FakeMethod m_aoc_notify{&cls_aoc, Pointer(FakeAocNotify), {}, 0, "SendNotification", "System.Void", {}};

    cls_bundle.methods = {&m_b_open, &m_b_load, &m_b_unload};
    cls_obj.methods = {&m_o_alive, &m_o_destroy, &m_o_destroy_now, &m_o_name};
    cls_str.methods = {&m_s_len, &m_s_chars};
    cls_anim.methods = {&m_a_get_ctrl};
    cls_aoc.methods = {&m_aoc_ctor, &m_aoc_cnt, &m_aoc_orig, &m_aoc_set, &m_aoc_notify};

    classes = {&cls_bundle, &cls_obj, &cls_str, &cls_anim, &cls_rac, &cls_clip, &cls_aoc};
    MetadataConnection conn{
        {Pointer(Domain), Pointer(Assemblies), Pointer(Image), Pointer(ClassCount), Pointer(ClassAt),
         Pointer(FakeClassName), Pointer(FakeClassSpace), Pointer(FakeNextMethod), Pointer(Name), Pointer(Returns),
         Pointer(ParamCount), Pointer(Param), Pointer(TypeName), Pointer(Release), Pointer(FakeParent), Pointer(Field),
         Pointer(FieldName), Pointer(FieldType), Pointer(FieldOffset), Pointer(ClassFromType), Pointer(FieldFlags)},
        {8, 42},
        [](void* code) { return code != nullptr; },
        {},
        {Pointer(NativeNewString), Pointer(NativeObjectNew), Pointer(NativeClassGetType),
         Pointer(NativeTypeGetObject)}};
    return MetadataProvider::Open(conn);
}

ReferenceMethods MakeRefs() {
    return {{Pointer(FakeRetain), {}},
            {Pointer(FakeTarget), {}},
            {Pointer(FakeFree), {}},
            {Pointer(FakeLoadAsset), {}},
            {Pointer(FakeReleaseAsset), {}}};
}

LocalAssetBundle::Factory MakeTestBundleFactory(std::shared_ptr<RuntimeMetadata> meta, ReferenceMethods refs) {
    UnityLifetimeMethods life{{Pointer(FakeObjAlive), {}}, {Pointer(FakeObjDestroy), {}}};
    return [meta = std::move(meta), refs, life] { return std::make_unique<LocalAssetBundle>(meta, refs, life); };
}

void PopulateTemplateSlots(FakeEnv& env) {
    env.template_slot_names = {
        "HKSR_FreeStyle_Sequence1", "HKSR_FreeStyle_Sequence2", "HKSR_FreeStyle_Sequence3", "HKSR_FreeStyle_Sequence4",
    };
    for (const auto& s : CommonLocomotionSlots())
        env.template_slot_names.push_back(s.placeholder_name);
}

void TestArchetypePathFormatting() {
    HKSR_TEST_CHECK(CommonLocomotionSlots().size() == 26);
    HKSR_TEST_CHECK(FormatCommonLocomotionClipPath(ExplorationArchetype::Miss, "StandBy") ==
                    "Characters/Avatar/00_Common/Animation/Miss/Avatar_Miss_Adv_Ani_StandBy.fbx");
    HKSR_TEST_CHECK(FormatCommonLocomotionClipPath(ExplorationArchetype::Kid, "Walk") ==
                    "Characters/Avatar/00_Common/Animation/Kid/Avatar_Kid_Adv_Ani_Walk.fbx");
    HKSR_TEST_CHECK(FormatCommonLocomotionClipPath(ExplorationArchetype::Girl, "RunStop_L") ==
                    "Characters/Avatar/00_Common/Animation/Girl/Avatar_Girl_Adv_Ani_RunStop_L.fbx");
    HKSR_TEST_CHECK(FormatCommonLocomotionClipPath(ExplorationArchetype::Male, "FastRun") ==
                    "Characters/Avatar/00_Common/Animation/Male/Avatar_Male_Adv_Ani_FastRun.fbx");
    HKSR_TEST_CHECK(FormatCommonLocomotionClipPath(ExplorationArchetype::Lad, "Turn_180_R") ==
                    "Characters/Avatar/00_Common/Animation/Lad/Avatar_Lad_Adv_Ani_Turn_180_R.fbx");
}

void TestTemplateModeWithOverrideAndLifecycle(std::shared_ptr<RuntimeMetadata> meta) {
    FakeEnv env;
    FakeEnv::current = &env;
    PopulateTemplateSlots(env);
    const auto refs = MakeRefs();
    auto factory = MakeTestBundleFactory(meta, refs);

    env.missing_logical_paths.insert(
        "Characters/Avatar/00_Common/Animation/Miss/Avatar_Miss_Adv_Ani_FastRun_TurnRight_L.fbx");

    ExplorationCarrierConfig cfg;
    cfg.archetype = ExplorationArchetype::Miss;
    cfg.controller.mode = ExplorationControllerMode::Template;
    cfg.controller.bundle_file = "C:/mods/Assets/exploration-base-template.bundle";
    cfg.controller.clip_overrides["StandBy"] = {"", "C:/mods/char/custom-clips.bundle", "assets/char/standby.anim"};

    std::vector<std::string> warnings;
    ExplorationControllerLease lease(refs);
    void* ctrl = AcquireExplorationController(
        *meta, refs, cfg, reinterpret_cast<void*>(0x9999), lease,
        [&](const std::string& w) { warnings.push_back(w); }, factory);

    HKSR_TEST_CHECK(ctrl != nullptr);
    HKSR_TEST_CHECK(env.aocs.size() == 1);
    auto& aoc = *env.aocs[0];
    HKSR_TEST_CHECK(ctrl == &aoc);
    HKSR_TEST_CHECK(aoc.base == env.loaded_template_ctrl);
    HKSR_TEST_CHECK(aoc.set_clip_calls == 25);
    HKSR_TEST_CHECK(aoc.notify_calls == 1);
    HKSR_TEST_CHECK(warnings.size() == 1);
    HKSR_TEST_CHECK(static_cast<FakeClip*>(aoc.bound["HKSR_StandBy"])->name ==
                    "BundleClip:C:/mods/char/custom-clips.bundle@assets/char/standby.anim");
    HKSR_TEST_CHECK(static_cast<FakeClip*>(aoc.bound["HKSR_Walk"])->name ==
                    "Loaded:Characters/Avatar/00_Common/Animation/Miss/Avatar_Miss_Adv_Ani_Walk.fbx");
    HKSR_TEST_CHECK(env.active_logical_assets == 24);
    HKSR_TEST_CHECK(env.bundles.size() == 2);

    HKSR_TEST_CHECK(!lease.Close(false));
    HKSR_TEST_CHECK(env.destroy_calls == 1);
    HKSR_TEST_CHECK(env.active_logical_assets == 24);

    aoc.alive = false;
    HKSR_TEST_CHECK(lease.Close(false));
    HKSR_TEST_CHECK(env.active_logical_assets == 0);
    HKSR_TEST_CHECK(env.live_handles == 0);
    for (const auto& b : env.bundles)
        HKSR_TEST_CHECK(b->unload_calls == 1);
}

void TestTemplateModeFailsOnMissingRequiredClip(std::shared_ptr<RuntimeMetadata> meta) {
    FakeEnv env;
    FakeEnv::current = &env;
    PopulateTemplateSlots(env);
    const auto refs = MakeRefs();
    auto factory = MakeTestBundleFactory(meta, refs);

    env.missing_logical_paths.insert("Characters/Avatar/00_Common/Animation/Girl/Avatar_Girl_Adv_Ani_Run.fbx");

    ExplorationCarrierConfig cfg;
    cfg.archetype = ExplorationArchetype::Girl;
    cfg.controller.mode = ExplorationControllerMode::Template;
    cfg.controller.bundle_file = "C:/mods/Assets/exploration-base-template-req.bundle";

    ExplorationControllerLease lease(refs);
    bool threw = false;
    try {
        AcquireExplorationController(*meta, refs, cfg, nullptr, lease, {}, factory);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    HKSR_TEST_CHECK(threw);
    HKSR_TEST_CHECK(lease.Close(true));
    HKSR_TEST_CHECK(env.destroy_immediate_calls == 1);
    HKSR_TEST_CHECK(env.active_logical_assets == 0);
    HKSR_TEST_CHECK(env.live_handles == 0);
}

void TestArtEmbeddedPreservedWithoutOverwrite(std::shared_ptr<RuntimeMetadata> meta) {
    FakeEnv env;
    FakeEnv::current = &env;
    const auto refs = MakeRefs();
    auto factory = MakeTestBundleFactory(meta, refs);

    ExplorationCarrierConfig cfg;
    cfg.controller.mode = ExplorationControllerMode::ArtEmbedded;
    ExplorationControllerLease lease(refs);
    void* ctrl = AcquireExplorationController(*meta, refs, cfg, reinterpret_cast<void*>(0x8888), lease, {}, factory);
    HKSR_TEST_CHECK(ctrl == nullptr);
    HKSR_TEST_CHECK(env.aocs.empty());
    HKSR_TEST_CHECK(env.bundles.empty());
    HKSR_TEST_CHECK(lease.Close(false));
    HKSR_TEST_CHECK(env.live_handles == 0);
}

void TestCustomBundleDirectAndCommonOptIn(std::shared_ptr<RuntimeMetadata> meta) {
    FakeEnv env;
    FakeEnv::current = &env;
    PopulateTemplateSlots(env);
    const auto refs = MakeRefs();
    auto factory = MakeTestBundleFactory(meta, refs);

    {
        ExplorationCarrierConfig cfg;
        cfg.archetype = ExplorationArchetype::Kid;
        cfg.controller.mode = ExplorationControllerMode::CustomBundle;
        cfg.controller.bundle_file = "C:/mods/char/standalone.bundle";
        cfg.controller.asset_address = "assets/char/ctrl.controller";

        ExplorationControllerLease lease(refs);
        void* ctrl = AcquireExplorationController(*meta, refs, cfg, nullptr, lease, {}, factory);
        HKSR_TEST_CHECK(ctrl == env.loaded_custom_ctrl);
        HKSR_TEST_CHECK(env.aocs.empty());
        HKSR_TEST_CHECK(lease.Close(false));
        HKSR_TEST_CHECK(env.live_handles == 0);
    }

    {
        ExplorationCarrierConfig cfg;
        cfg.archetype = ExplorationArchetype::Kid;
        cfg.controller.mode = ExplorationControllerMode::CustomBundle;
        cfg.controller.bundle_file = "C:/mods/char/standalone-optin.bundle";
        cfg.controller.asset_address = "assets/char/ctrl.controller";
        cfg.controller.bind_common_clips = true;

        ExplorationControllerLease lease(refs);
        void* ctrl = AcquireExplorationController(*meta, refs, cfg, nullptr, lease, {}, factory);
        HKSR_TEST_CHECK(env.aocs.size() == 1);
        HKSR_TEST_CHECK(ctrl == env.aocs[0].get());
        HKSR_TEST_CHECK(env.aocs[0]->set_clip_calls == 26);
        HKSR_TEST_CHECK(env.aocs[0]->notify_calls == 1);
        HKSR_TEST_CHECK(static_cast<FakeClip*>(env.aocs[0]->bound["HKSR_Run"])->name ==
                        "Loaded:Characters/Avatar/00_Common/Animation/Kid/Avatar_Kid_Adv_Ani_Run.fbx");
        HKSR_TEST_CHECK(lease.Close(true));
        HKSR_TEST_CHECK(env.active_logical_assets == 0);
        HKSR_TEST_CHECK(env.live_handles == 0);
    }

    // Template mode without bundle_file must fail cleanly (no specific-character fallback).
    {
        ExplorationCarrierConfig cfg2;
        cfg2.archetype = ExplorationArchetype::Girl;
        cfg2.controller.mode = ExplorationControllerMode::Template;
        ExplorationControllerLease lease2(refs);
        bool threw = false;
        try {
            AcquireExplorationController(*meta, refs, cfg2, nullptr, lease2, {}, factory);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        HKSR_TEST_CHECK(threw);
        HKSR_TEST_CHECK(lease2.Close(true));
        HKSR_TEST_CHECK(env.active_logical_assets == 0);
        HKSR_TEST_CHECK(env.live_handles == 0);
    }
}

} // namespace

int main() {
    auto meta = CreateMetadata();
    TestArchetypePathFormatting();
    TestTemplateModeWithOverrideAndLifecycle(meta);
    TestTemplateModeFailsOnMissingRequiredClip(meta);
    TestArtEmbeddedPreservedWithoutOverwrite(meta);
    TestCustomBundleDirectAndCommonOptIn(meta);
    return 0;
}
