#pragma once
#include <hksr/world/WorldPlacement.hpp>
#include <hksr/model/ModelAccess.hpp>
#include <hksr/control/ActorControl.hpp>
#include <hksr/animation/AnimationControl.hpp>
#include <hksr/animation/HitDirection.hpp>
#include <hksr/presentation/hits/HitGeometry.hpp>
#include <hksr/presentation/events/AnimationEvents.hpp>
#include <hksr/presentation/effects/EffectAccess.hpp>
#include <hksr/animation/AdventureConfig.hpp>
#include <hksr/model/ArtAdmission.hpp>
#include <hksr/unity/ComponentConfig.hpp>
#include <hksr/entity/EntityFactory.hpp>
#include <hksr/managed/ManagedArrays.hpp>
#include <hksr/managed/ManagedLists.hpp>
#include <hksr/unity/MeshSkinning.hpp>
#include <hksr/model/ModelProfile.hpp>
#include <hksr/unity/OwnedUnityObjects.hpp>
#include <hksr/model/ProfileInputs.hpp>
#include <hksr/unity/RendererAccess.hpp>
#include <hksr/unity/SceneObjects.hpp>
#include <hksr/unity/UnityAssetAccess.hpp>
#include <hksr/unity/VisualObjects.hpp>
#include <hksr/world/WorldMap.hpp>
#include <functional>
#include <hksr/model/MaterialConsumerDrain.hpp>
#include <hksr/animation/ActorExpressionProfile.hpp>

namespace hksr::api {
// Native value assembly only. Resolving this does not allocate managed objects,
// create actors or load prefabs. Unavailable groups remain explicit; errors
// are not a global permission gate for unrelated operations.
struct PresentationBindings {
    Method factory;
    ReferenceMethods references;
    EntityAccessMethods entity;
    ModelAccessMethods model;
    RendererMethods renderer;
    UnityLifetimeMethods lifetime;
    ArtAdmissionMethods admission;
    VisualObjectMethods visual;
    AdventureConfigMethods config;
    AdventureDataField adventure_data;
    AnimationEventMethods events;
    ReferenceListMethods event_list;
    ProfileInputMethods profile_inputs;
    ProfileEventFields profile_events;
    ModelMethods profile;
    AnimationControlMethods animation;
    ControllerLinkField model_loader, loader_model, loader_manager;
    SceneObjectMethods scene;
    ComponentConfigMethods components;
    ArrayMethods arrays;
    HierarchyMethods hierarchy;
    MeshMethods mesh;
    MeshTemplateMethods mesh_templates;
    MeshSkinningMethods skinning;
    TextureMethods texture;
    MaterialMethods material;
    ShaderMethods shader;
    WorldMapMethods world_map;
    WorldPlacementMethods placement;
    ActorControlMethods actor_control;
    HitGeometryMethods hit_geometry;
    HitDirectionMethods hit_direction;
    EffectAccessMethods effects;
    std::function<std::unique_ptr<MaterialConsumerDrain>()> material_consumers;
    std::function<std::unique_ptr<ActorExpressionProfile>()> expression_profiles;
    std::vector<std::string> errors;
};
// Select from the provider that actually opened this domain, not a Framework
// version constant. This does not qualify unknown future versions.
HKSR_API PresentationBindings ResolvePresentationBindings(RuntimeMetadata& metadata);
}
