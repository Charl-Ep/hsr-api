#pragma once
#include <hksr/entity/EntityAccess.hpp>
#include <hksr/entity/EntityFactory.hpp>
#include <hksr/entity/LifecycleHooks.hpp>
#include <hksr/math/SpatialTypes.hpp>
#include <functional>
#include <map>
#include <optional>
#include <string_view>

namespace hksr::api {
struct CharacterModelComponent;
struct NpcCreateInput {
    GameWorld* world = nullptr;
    EntityManager* manager = nullptr;
    MapNpcDefinition* definition = nullptr;
    NpcDataRow* row = nullptr;
    bool factory_option = true;
};
struct StoryCreateInput {
    GameWorld* world = nullptr;
    EntityManager* manager = nullptr;
    std::string unique_name, model_path, adventure_config;
};
struct VisualActorCapsule {
    Position3 center;
    float radius = 0;
    float height = 0;
};
enum class ExplorationArchetype { Male, Lady, Lad, Miss, Maid, Boy, Girl, Kid };
inline const char* ExplorationArchetypeName(ExplorationArchetype value) {
    switch (value) {
    case ExplorationArchetype::Male: return "male";
    case ExplorationArchetype::Lady: return "lady";
    case ExplorationArchetype::Lad: return "lad";
    case ExplorationArchetype::Miss: return "miss";
    case ExplorationArchetype::Maid: return "maid";
    case ExplorationArchetype::Boy: return "boy";
    case ExplorationArchetype::Girl: return "girl";
    case ExplorationArchetype::Kid: return "kid";
    }
    return "girl";
}
inline std::optional<ExplorationArchetype> ParseExplorationArchetype(std::string_view text) {
    if (text == "male") return ExplorationArchetype::Male;
    if (text == "lady") return ExplorationArchetype::Lady;
    if (text == "lad") return ExplorationArchetype::Lad;
    if (text == "miss") return ExplorationArchetype::Miss;
    if (text == "maid") return ExplorationArchetype::Maid;
    if (text == "boy") return ExplorationArchetype::Boy;
    if (text == "girl") return ExplorationArchetype::Girl;
    if (text == "kid") return ExplorationArchetype::Kid;
    return std::nullopt;
}
enum class ExplorationControllerMode { Template, ArtEmbedded, CustomBundle };
inline const char* ExplorationControllerModeName(ExplorationControllerMode value) {
    switch (value) {
    case ExplorationControllerMode::Template: return "template";
    case ExplorationControllerMode::ArtEmbedded: return "art";
    case ExplorationControllerMode::CustomBundle: return "bundle";
    }
    return "template";
}
inline std::optional<ExplorationControllerMode> ParseExplorationControllerMode(std::string_view text) {
    if (text == "template") return ExplorationControllerMode::Template;
    if (text == "art") return ExplorationControllerMode::ArtEmbedded;
    if (text == "bundle") return ExplorationControllerMode::CustomBundle;
    return std::nullopt;
}
struct ExplorationClipOverride {
    std::string logical_path;
    std::string bundle_file;
    std::string asset_address;
    std::uint64_t bundle_offset = 0;
};
struct ExplorationControllerConfig {
    ExplorationControllerMode mode = ExplorationControllerMode::Template;
    std::string bundle_file;
    std::string asset_address;
    std::uint64_t bundle_offset = 0;
    // Defaults to true for Template mode and false for ArtEmbedded / CustomBundle.
    std::optional<bool> bind_common_clips = {};
    // Map from locomotion slot key (e.g. "StandBy", "Walk", "Run") or original clip
    // name to its replacement clip source.
    std::map<std::string, ExplorationClipOverride> clip_overrides;
};
struct ExplorationCarrierConfig {
    ExplorationArchetype archetype = ExplorationArchetype::Girl;
    std::string shoes_type;
    std::optional<Position3> foot_scale;
    ExplorationControllerConfig controller = {};
};
struct VisualActorCreateInput {
    GameWorld* world = nullptr;
    EntityManager* manager = nullptr;
    void* model_root = nullptr;
    void* staging_root = nullptr;
    std::string freestyle_character, freestyle_config;
    Position3 position;
    Rotation4 rotation;
    std::function<void(CharacterModelComponent*)> before_model_attach;
    std::optional<ExplorationCarrierConfig> exploration_carrier = {};
    std::optional<VisualActorCapsule> world_capsule = {};
    std::function<void(const std::string&)> report_optional_error = {};
};
struct PartnerCreateInput {
    GameWorld* world = nullptr;
    EntityManager* manager = nullptr;
    EntityToken summoner;
    std::string model_path, character_config;
};
enum class BattleActorKind : std::int32_t {
    Avatar = 0,
    Monster = 1,
    Servant = 2,
};
struct BattleActorCreateInput {
    GameWorld* world = nullptr;
    EntityManager* manager = nullptr;
    BattleActorKind kind = BattleActorKind::Monster;
    std::uint32_t character_id = 0;
    std::string unique_name;
    std::string model_path;
    std::string character_config;
    bool use_playable_graph_emo = false;
    Position3 position;
    Rotation4 rotation{0.f, 0.f, 0.f, 1.f};
};
struct EntityReceipt {
    EntityToken token;
    EntitySnapshot observation;
    RetirementResult retirement;
    bool retirement_started = false, disposed = false;
};
struct EntityCreationStatus {
    CreateEntityResult factory;
    CreationReceipt creation;
    std::vector<EntityReceipt> entities;
    std::vector<std::string> errors;
    bool create_started = false, create_returned = false;
    bool removal_requested = false, closed = false;
};
}
