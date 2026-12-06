#pragma once
#include <hksr/model/ModelRelease.hpp>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace hksr::api {
struct ExpressionPoseWeight {
    std::string clip;
    float left_weight = 1, right_weight = 1;
};
struct ExpressionPoseDefinition {
    std::string id;
    std::vector<ExpressionPoseWeight> brow, eye, mouth;
};
struct ExternalExpressionGraph {
    // Empty loads graph_asset from the local game installation via AssetLeases;
    // non-empty loads graph_asset from a local AssetBundle file.
    std::string bundle_file;
    std::string animator_path, face_path, mask_path;
};
struct CustomFullEmotionPose {
    std::string id;
    std::string clip_path;
};
struct ActorExpressionProfileInput {
    std::string graph_asset;
    // Exactly one source: package definitions, an independently leased
    // official CharacterTalkEmotion asset, or official custom full-emotion
    // AnimationClip paths (Photo Mode / EmotionUtils).
    std::vector<ExpressionPoseDefinition> poses;
    std::string official_talk_asset;
    std::optional<ExternalExpressionGraph> external_graph;
    std::vector<CustomFullEmotionPose> custom_full_poses;
};
struct ExpressionProfileBinding {
    ModelBindingToken model;
    void *private_art = nullptr;
    // Caller qualifies the exact owned model/Art epoch on its engine thread.
    // Cleared by SealBeforeRelease; never called for a retiring incarnation.
    std::function<bool()> current;
    bool use_prepared_graph = false;
};
enum class ExpressionProfilePhase { Empty, Prepared, Waiting, Ready, Uncertain, Failed, Closing, Closed };
struct ExpressionProfileResult {
    ExpressionProfilePhase phase = ExpressionProfilePhase::Empty;
    std::vector<std::string> available_poses, errors;
    std::size_t pending_models = 0;
    bool native_attempted = false, native_returned = false;
};
// One actor's explicit expression resources and model incarnations. All methods
// require the actor's engine thread. Destructor performs no engine calls.
class ActorExpressionProfile {
  public:
    virtual ~ActorExpressionProfile() = default;
    virtual ExpressionProfileResult Prepare(const ActorExpressionProfileInput &) = 0;
    virtual ExpressionProfileResult Bind(ExpressionProfileBinding) = 0;
    virtual ExpressionProfileResult Observe() = 0;
    virtual ExpressionProfileResult SetPose(const std::string &id, float transition_seconds) = 0;
    // An explicit NEW user command. Automatic retirement never calls Reset.
    virtual ExpressionProfileResult Reset(float transition_seconds) = 0;
    // Pure bookkeeping: zero Graph writes, no second ModelRelease registration.
    virtual void SealBeforeRelease(ModelBindingToken) = 0;
    virtual void OwnerEnded() = 0;
    // Waits for actual Graph/Art end before releasing resources. A false/pending
    // result must not prevent the owner from continuing private Art retirement.
    virtual ExpressionProfileResult Close() = 0;
    // The inactive Art owns the created components; the profile keeps their
    // resources until retirement.
    virtual ExpressionProfileResult PrepareArt(void *) { return {}; }
};
} // namespace hksr::api
