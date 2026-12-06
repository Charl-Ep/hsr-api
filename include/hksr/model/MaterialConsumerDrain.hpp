#pragma once
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace hksr::api {
struct CharacterModelComponent;
enum class MaterialDrainPhase { Unarmed, Watching, Captured, Retained, Unknown, Clear, Closed };
struct MaterialTextureUse {
    std::string property;
    void *texture = nullptr;
};
struct MaterialConsumerInput {
    void *private_art = nullptr;
    std::vector<void *> renderers, owned_materials;
    std::vector<MaterialTextureUse> owned_texture_uses;
};
struct MaterialDrainResult {
    MaterialDrainPhase phase = MaterialDrainPhase::Unarmed;
    std::size_t captured_caches = 0, retained_materials = 0, retained_textures = 0;
    std::vector<std::string> errors;
};
// Independent observer for one private Art incarnation. Does not own Unity
// Destroy or mutate official caches/property blocks. Explicit engine-thread
// calls; destructor must never invoke the game. Inputs are rooted by Arm.
class MaterialConsumerDrain {
  public:
    virtual ~MaterialConsumerDrain() = default;
    virtual MaterialDrainResult Arm(CharacterModelComponent *, const MaterialConsumerInput &) = 0;
    virtual MaterialDrainResult CaptureBeforeRelease() = 0;
    virtual MaterialDrainResult Observe() = 0;
    virtual void OwnerEnded() = 0;
    // Only before any official Supply attempt, including a throwing attempt.
    virtual MaterialDrainResult CloseUnsubmitted() = 0;
    virtual MaterialDrainResult Close() = 0;
};
} // namespace hksr::api
