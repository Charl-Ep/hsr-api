#pragma once
#include <hksr/entity/EntityCreationTypes.hpp>
#include <hksr/entity/EntityOwner.hpp>
#include <hksr/managed/ManagedRoots.hpp>
#include <hksr/world/WorldFrames.hpp>
#include <hksr/managed/ManagedObjects.hpp>
#include <functional>

namespace hksr::api {
class RuntimeMetadata;
// Story creation requests official asynchronous model loading. A returned,
// owned entity is not a loaded model; continue Service and observe readiness.
class HKSR_API EntityCreationSession {
  public:
    EntityCreationSession(const EntityOwner&, Method map_factory, Method story_factory, ManagedObjects*,
                          EntityAccessMethods, ReferenceMethods, EntityCreationScope::BirthObserver = {},
                          Method partner_factory = {});
    EntityCreationSession(const EntityOwner& owner, Method map_factory, EntityAccessMethods access,
                          ReferenceMethods refs, EntityCreationScope::BirthObserver observer = {})
        : EntityCreationSession(owner, map_factory, {}, nullptr, std::move(access), refs, std::move(observer)) {}
    ~EntityCreationSession();
    EntityCreationSession(const EntityCreationSession&) = delete;
    EntityCreationSession& operator=(const EntityCreationSession&) = delete;
    void Create(const NpcCreateInput&);
    void Create(const StoryCreateInput&);
    void Create(const VisualActorCreateInput&);
    // Creates an official Partner owned by this client, not a gameplay summon
    // task. Member naming, attachment and visual initialization are separate.
    void Create(const PartnerCreateInput&);
    void Remove();
    void Service(const WorldFrame&);
    const EntityCreationStatus& Status() const;
    bool IsStory() const;

  private:
    friend class PresentationContext;
    struct StoryEmotionController {
        std::function<void()> activate_on_current_thread;
        std::function<void()> stop;
    };
    using StoryEmotionFactory =
        std::function<StoryEmotionController(RuntimeMetadata&, Method, std::function<bool(void*)>,
                                             std::function<void(const std::string&)>)>;
    void PrepareStoryRuntime(RuntimeMetadata&, std::function<void(EntityToken, GameWorld*)>,
                             StoryEmotionFactory = {});
    void PreparePartnerRuntime(RuntimeMetadata&);
    void CreateOwned(GameWorld*, EntityManager*, bool require_birth, const std::function<CreateEntityResult()>&);
    struct State;
    State* state_;
};
HKSR_API Method ResolveStoryActorFactory(MethodResolver&);
HKSR_API Method ResolvePartnerFactory(MethodResolver&);
}
