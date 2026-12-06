#pragma once
#include <hksr/Export.hpp>
#include <hksr/presentation/hits/HitGeometry.hpp>
#include <hksr/animation/AnimationParameter.hpp>
#include <hksr/animation/ClipPlayback.hpp>
#include <hksr/animation/HitDirection.hpp>
#include <hksr/world/WorldPlacement.hpp>
#include <hksr/unity/SceneObjects.hpp>
#include <functional>
#include <optional>

namespace hksr::api {
namespace detail { class IndependentClips; }
struct EntityToken;
struct ReferenceMethods;
class EntityAccess;
class ModelAccess;
class AnimationControl;
class ProfileInputs;
class AnimationResources;
class PresentationContext;

// Optional actor-bound spatial reads. Each query uses only its own methods;
// missing direction bindings do not disable hit-effect placement.
struct ActorHitGeometryBindings {
    HitGeometryMethods geometry;
    HitDirectionMethods direction;
    WorldPlacementMethods placement;
    SceneObjectMethods scene;
};

// SDK-owned call bindings and managed inputs for one entity epoch. Construction
// is native-only; Close releases managed inputs on the owning engine thread.
// Does not select, play, advance or restore an animation automatically.
class HKSR_API ActorAnimationSession {
  public:
    ActorAnimationSession(EntityToken, ReferenceMethods, EntityAccess, ModelAccess, AnimationControl, ProfileInputs,
                          std::optional<ActorHitGeometryBindings> spatial = {});
    ~ActorAnimationSession(); // no engine calls; drain Close before destruction
    ActorAnimationSession(const ActorAnimationSession&) = delete;
    ActorAnimationSession& operator=(const ActorAnimationSession&) = delete;
    EntityToken Owner() const;
    const EntityAccess& Entities() const;
    const ModelAccess& Models() const;
    const AnimationControl& Control() const;
    const ProfileInputs& Inputs() const;
    AnimationResources& Resources();
    // Engine-thread clip playback on this actor's current Animator. An empty
    // successor uses loop_override when provided, otherwise the clip's native loop setting.
    void PlayClips(void* animator, const std::string& start_path, const std::string& loop_path,
                   std::optional<bool> apply_root_motion = std::nullopt,
                   std::optional<bool> loop_override = std::nullopt, float blend_in_seconds = 0.f);
    ClipPlaybackSample AdvanceClips(void* animator, double playback_rate);
    ClipPlaybackSample BlendClips(float successor_weight, bool retire_start);
    void StopClips();
    void StopClips(float fade_out_seconds);
    // Available on sessions returned by a prepared PresentationContext. Engine
    // thread only; binds this owned actor and its current model for the call.
    AnimationParameterResult SetParameter(GameWorld*, const AnimationParameter&,
                                          AnimationParameterPropagation = AnimationParameterPropagation::BodyOnly);
    // Unavailable without spatial bindings, after Close, or when this entity/model
    // ends during the query. No binding means no component lookup or allocation.
    Observed<float> ReadHitAngle(Position3 attacker, const HitShapeParameters&, const std::string& attach_point,
                                 float horizontal_degrees, float vertical_degrees, ManagedObjects&);
    Observed<HitEffectPlacement> ReadHitEffectPlacement(Position3 attacker, const HitShapeParameters&,
                                                        const std::string& attach_point, float height,
                                                        float angle_degrees,
                                                        const std::optional<Position3>& offset_override,
                                                        bool offset_by_scale, float delay, ManagedObjects&);
    bool Close();

  private:
    friend class PresentationContext;
    using ParameterWriter =
        std::function<AnimationParameterResult(GameWorld*, const AnimationParameter&, AnimationParameterPropagation)>;
    void BindParameters(ParameterWriter);
    void BindClips(std::function<std::unique_ptr<detail::IndependentClips>()>);
    struct State;
    State* state_;
};
} // namespace hksr::api
