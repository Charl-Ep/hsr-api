#include "../../src/animation/ActorExpressionProfilePort.hpp"
#include <hksr/animation/ActorEmotion.hpp>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace hksr::api;
using namespace hksr::api::detail;
namespace {
void Check(bool value, const char *message) {
    if (!value)
        throw std::runtime_error(message);
}
struct Engine {
    int prepares = 0, binds = 0, sets = 0, resets = 0, seals = 0, closes = 0;
    bool current = true, ready = true, alive = true, sealed = false, write_ok = true;
    ExpressionProfilePort Port() {
        ExpressionProfilePort p;
        p.prepare = [&](const auto &) {
            ++prepares;
            return std::vector<std::string>{"neutral", "smile"};
        };
        p.bind = [&](auto) {
            ++binds;
            sealed = false;
            return ready;
        };
        p.current = [&] { return current && !sealed; };
        p.ready = [&] { return ready; };
        p.set_pose = [&](const auto &, float) {
            ++sets;
            return CallResult{write_ok, write_ok ? 0ul : 7ul};
        };
        p.reset = [&](float) {
            ++resets;
            return CallResult{write_ok, write_ok ? 0ul : 7ul};
        };
        p.seal = [&](auto) {
            ++seals;
            sealed = true;
        };
        p.owner_ended = [&] { sealed = true; };
        p.observe_retired = [&] { return sealed && alive ? std::size_t(1) : std::size_t(0); };
        p.close = [&] {
            ++closes;
            return true;
        };
        return p;
    }
};
ActorExpressionProfileInput Input() {
    ActorExpressionProfileInput input;
    input.graph_asset = "official-graph.asset";
    input.poses.push_back({"neutral", {{"brow", 1, 1}}, {{"eye", 1, 1}}, {{"mouth", 1, 1}}});
    input.poses.push_back(
        {"smile", {{"brow", .5f, .5f}, {"brow", 0, 1}}, {{"eye", 1, 0}}, {{"mouth", .7f, 1}}});
    return input;
}
ExpressionProfileBinding Binding(unsigned generation = 1) {
    return {{reinterpret_cast<CharacterModelComponent *>(0x1234), generation},
            reinterpret_cast<void *>(0x2345),
            [] { return true; }};
}
void Policy() {
    Engine e;
    auto p = MakeExpressionProfile(e.Port());
    Check(p->Prepare(Input()).phase == ExpressionProfilePhase::Prepared, "resource preparation");
    Check(p->Prepare(Input()).phase == ExpressionProfilePhase::Prepared && e.prepares == 1,
          "prepare replayed");
    Check(p->Bind(Binding()).phase == ExpressionProfilePhase::Ready, "bind");
    p->Bind(Binding());
    Check(e.binds == 1 && e.seals == 0, "same epoch setup replayed");
    Check(p->SetPose("smile", .15f).native_returned && e.sets == 1, "explicit pose");
    p->Observe();
    p->Observe();
    Check(e.sets == 1 && e.resets == 0, "observe replayed pose");
    Check(!p->SetPose("missing", 0).native_attempted && e.sets == 1, "missing pose reached engine");
    Check(!p->SetPose("smile", std::numeric_limits<float>::infinity()).native_attempted, "invalid duration");
    Check(p->Reset(0).native_returned && e.resets == 1, "explicit default");
    const auto set_count = e.sets, reset_count = e.resets;
    p->SealBeforeRelease(Binding().model);
    Check(e.sets == set_count && e.resets == reset_count, "release wrote graph");
    Check(p->Close().phase == ExpressionProfilePhase::Closing && e.closes == 0,
          "live Graph released resources");
    // The separate Art owner is free to complete retirement while Close waits.
    e.alive = false;
    Check(p->Close().phase == ExpressionProfilePhase::Closed && e.closes == 1, "ended Graph not drained");
    Check(e.sets == set_count && e.resets == reset_count, "automatic close wrote graph");
}
void Failures() {
    Engine bad;
    auto p = MakeExpressionProfile(bad.Port());
    auto input = Input();
    input.poses[0].eye[0].left_weight = -1;
    Check(p->Prepare(input).phase == ExpressionProfilePhase::Failed && bad.prepares == 0,
          "invalid input allocated resources");
    // External graph without local bundle (direct local-game asset reference) must be accepted.
    {
        Engine local_asset_engine;
        auto local_profile = MakeExpressionProfile(local_asset_engine.Port());
        auto local_input = Input();
        local_input.external_graph = ExternalExpressionGraph{"", "Head/FaceRig", "Face", "Face_Mask"};
        Check(local_profile->Prepare(local_input).phase == ExpressionProfilePhase::Prepared &&
                  local_asset_engine.prepares == 1,
              "external graph without local bundle rejected");
        Engine missing_face_engine;
        auto missing_face = MakeExpressionProfile(missing_face_engine.Port());
        local_input.external_graph->face_path.clear();
        Check(missing_face->Prepare(local_input).phase == ExpressionProfilePhase::Failed &&
                  missing_face_engine.prepares == 0,
              "external graph missing face binding accepted");
    }
    // Schema 3 pure clip-bundle external graph without graph_asset must be accepted.
    {
        Engine clip_bundle_engine;
        auto clip_profile = MakeExpressionProfile(clip_bundle_engine.Port());
        auto clip_input = Input();
        clip_input.graph_asset.clear();
        ExternalExpressionGraph eg;
        eg.animator_path = "Main/Head/joint_skin_GRP";
        eg.face_path = "Face";
        eg.mask_path = "Face_Mask";
        eg.clip_bundles.push_back({"girl-expressions.bundle", 0});
        eg.defaults = {"Emo_Girl_Brow_02_Default", "Emo_Girl_Eye_02_Default", "Emo_Girl_Mouth_00_Default",
                       "Emo_Girl_Eye_02_Blink"};
        clip_input.external_graph = eg;
        Check(clip_profile->Prepare(clip_input).phase == ExpressionProfilePhase::Prepared &&
                  clip_bundle_engine.prepares == 1,
              "pure clip-bundle external expression graph without graph_asset rejected");
    }
    // Official TalkEmotion without graph_asset (for native prepared NPC Graph) must be accepted.
    {
        Engine npc_engine;
        auto npc_profile = MakeExpressionProfile(npc_engine.Port());
        ActorExpressionProfileInput npc_input;
        npc_input.official_talk_asset = "Story/TalkEmotion/Avatar/Mar_7th_00_TalkEmotion.asset";
        Check(npc_profile->Prepare(npc_input).phase == ExpressionProfilePhase::Prepared && npc_engine.prepares == 1,
              "official TalkEmotion without graph_asset rejected");
    }
    // Official custom full-emotion clips (Photo Mode) validation.
    {
        Engine clip_engine;
        auto clip_profile = MakeExpressionProfile(clip_engine.Port());
        ActorExpressionProfileInput clip_input;
        clip_input.custom_full_poses = {{"Angry", "Characters/Animations/Emo_Angry.anim"},
                                        {"Gentle", "Characters/Animations/Emo_Gentle.anim"}};
        Check(clip_profile->Prepare(clip_input).phase == ExpressionProfilePhase::Prepared && clip_engine.prepares == 1,
              "valid custom full emotion clips rejected");

        Engine dup_engine;
        auto dup_profile = MakeExpressionProfile(dup_engine.Port());
        auto dup_input = clip_input;
        dup_input.custom_full_poses.push_back({"Angry", "Characters/Animations/Emo_Angry2.anim"});
        Check(dup_profile->Prepare(dup_input).phase == ExpressionProfilePhase::Failed && dup_engine.prepares == 0,
              "duplicate custom full emotion pose accepted");

        Engine mixed_engine;
        auto mixed_profile = MakeExpressionProfile(mixed_engine.Port());
        auto mixed_input = clip_input;
        mixed_input.graph_asset = "official-graph.asset";
        Check(mixed_profile->Prepare(mixed_input).phase == ExpressionProfilePhase::Failed &&
                  mixed_engine.prepares == 0,
              "custom full emotion with graph_asset accepted");

        Engine two_sources_engine;
        auto two_sources = MakeExpressionProfile(two_sources_engine.Port());
        auto two_input = clip_input;
        two_input.official_talk_asset = "Story/TalkEmotion/Avatar/Mar_7th_00_TalkEmotion.asset";
        Check(two_sources->Prepare(two_input).phase == ExpressionProfilePhase::Failed &&
                  two_sources_engine.prepares == 0,
              "mixed custom full emotion and official talk asset accepted");
    }
    Engine e;
    p = MakeExpressionProfile(e.Port());
    p->Prepare(Input());
    e.ready = false;
    Check(p->Bind(Binding()).phase == ExpressionProfilePhase::Waiting, "pending Graph falsely ready");
    Check(!p->SetPose("smile", 0).native_attempted && e.sets == 0, "pending Graph write");
    e.ready = true;
    Check(p->Observe().phase == ExpressionProfilePhase::Ready, "Start not observed");
    e.write_ok = false;
    Check(p->SetPose("smile", 0).phase == ExpressionProfilePhase::Uncertain && e.sets == 1,
          "native failure hidden");
    p->Observe();
    Check(e.sets == 1, "uncertain write retried");
    e.write_ok = true;
    Check(p->SetPose("smile", 0).native_returned && e.sets == 2, "explicit retry rejected");
    e.current = false;
    Check(!p->Reset(0).native_attempted && e.resets == 0, "stale epoch wrote");
    Check(p->Observe().phase == ExpressionProfilePhase::Waiting, "stale epoch reported ready");
    p->SealBeforeRelease(Binding().model);
    e.current = true;
    e.alive = false;
    Check(p->Bind(Binding(2)).phase == ExpressionProfilePhase::Ready, "new epoch blocked by old scope");
}
void *graph_value = nullptr, *built_value = nullptr;
int setup_writes = 0;
void *__fastcall Graph(void *, void *) {
    return graph_value;
}
void *__fastcall Built(void *, void *) {
    return built_value;
}
void __fastcall Config(void *, void *, void *) {
    ++setup_writes;
}
void __fastcall Flag(void *, bool, void *) {
    ++setup_writes;
}
void ExplicitSetup() {
    ActorEmotionMethods m;
    m.graph = {reinterpret_cast<void *>(Graph), nullptr};
    m.built_graph = {reinterpret_cast<void *>(Built), nullptr};
    m.apply_config = {reinterpret_cast<void *>(Config), nullptr};
    m.select_mode = m.auto_blink = m.eye_blink =
        m.always_evaluate = {reinterpret_cast<void *>(Flag), nullptr};
    ActorEmotionSetup missing(m, {});
    missing.ApplyConfiguration(reinterpret_cast<void *>(1), reinterpret_cast<void *>(2));
    Check(!missing.State().ready && !missing.State().has_graph && setup_writes == 0,
          "explicit null Graph accepted");
    graph_value = reinterpret_cast<void *>(3);
    built_value = reinterpret_cast<void *>(4);
    ActorEmotionSetup valid(m, {});
    valid.ApplyConfiguration(reinterpret_cast<void *>(1), reinterpret_cast<void *>(2));
    Check(valid.State().ready && setup_writes == 5, "explicit setup chain");
    valid.ApplyConfiguration(reinterpret_cast<void *>(1), reinterpret_cast<void *>(2));
    Check(setup_writes == 5, "setup repeated");
    valid.Close();
    Check(setup_writes == 5, "setup Close wrote Graph");
}
void NativeDestructionPolicy() {
    // Borrowed official NPC (use_prepared_graph, no external/config/setup) and
    // official Player (custom_full_mode) Art GameObjects are pooled by HSR (~60s TTL)
    // and must not block retirement on Unity destruction.
    static_assert(!ExpressionScopeRequiresNativeDestruction(false, false, false));
    static_assert(ExpressionScopeRequiresNativeDestruction(true, false, false));
    static_assert(ExpressionScopeRequiresNativeDestruction(false, true, false));
    static_assert(ExpressionScopeRequiresNativeDestruction(false, false, true));
    static_assert(ExpressionScopeRequiresNativeDestruction(true, true, true));

    Engine borrowed;
    auto p = MakeExpressionProfile(borrowed.Port());
    ActorExpressionProfileInput official_npc;
    official_npc.official_talk_asset = "Story/TalkEmotion/Avatar/Mar_7th_00_TalkEmotion.asset";
    Check(p->Prepare(official_npc).phase == ExpressionProfilePhase::Prepared, "official talk prepare");
    Check(p->Bind(Binding()).phase == ExpressionProfilePhase::Ready, "official talk bind");
    // Simulate pooled official Art: observe_retired returns 0 once sealed even while Art stays pooled.
    borrowed.alive = false;
    p->OwnerEnded();
    Check(p->Close().phase == ExpressionProfilePhase::Closed && borrowed.closes == 1,
          "borrowed official expression profile did not close immediately");
}
} // namespace
int main() try {
    Policy();
    Failures();
    ExplicitSetup();
    NativeDestructionPolicy();
    std::cout << "Expression resource/epoch/command lifecycle passed\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
