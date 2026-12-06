#include "ExplorationNavigationBindings.hpp"
#include <hksr/entity/EntityAccess.hpp>
#include <hksr/entity/LifecycleHooks.hpp>
#include <hksr/managed/GenericFactory.hpp>
#include <hksr/managed/ManagedArrays.hpp>
#include <hksr/managed/ManagedObjects.hpp>
#include <hksr/managed/ManagedRoots.hpp>
#include <hksr/metadata/RuntimeMetadata.hpp>
#include <hksr/native/Invocation.hpp>
#include <hksr/native/MetadataReader.hpp>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace hksr::api::detail {
namespace {
constexpr int kFieldStaticFlag = 0x10;

struct ExplorationNavNativeTable {
    RuntimeMetadata& metadata;
    EntityAccess entities;
    ReferenceMethods refs;
    ArrayMethods arrays;
    GenericFactoryMethods generic_factory;

    // Non-obfuscated anchors on AdventureCharacterController, TransformComponent, GameEntity
    Method set_navigation;
    Method try_model_init_for_new_component;
    Method destroy_component;
    Method set_walk_speed_ratio;
    Method set_run_speed_ratio;
    Method set_fastrun_speed_ratio;
    Method turn_in_place;
    Method get_motion_flag;
    Method tf_get_yaw;

    // Navigation component (FOOIINCDBFA in CN 4.7.0)
    std::string nav_ns, nav_name;
    std::string ai_ctrl_ns, ai_ctrl_name;
    std::string req_ns, req_name;
    Method nav_init;
    Method nav_submit;
    Method nav_update;
    Method nav_set_gait;
    Method nav_stop;
    Method nav_abort;
    Method nav_on_mesh;
    Method nav_sample_nearest;
    Method req_ctor;

    // Structurally resolved field offsets
    std::size_t acc_json_config_offset = 0;
    std::size_t tf_world_pos_offset = 0;
    std::size_t nav_state_offset = 0;
    std::size_t nav_request_offset = 0;
    std::size_t req_wait_offset = 0;
    std::size_t req_pos_offset = 0;
    std::size_t req_gait_offset = 0;
    bool has_tf_world_pos = false;
    bool has_nav_state = false;
    bool has_nav_request = false;
    bool has_req_wait = false;

    explicit ExplorationNavNativeTable(RuntimeMetadata& m)
        : metadata(m), entities(ResolveEntityAccessMethods(m)), refs(ResolveGcMethods(m)),
          arrays(ResolveArrayMethods(m)), generic_factory(ResolveGenericFactoryMethods(m)) {}
};

void SplitQualifiedType(const std::string& full, std::string& ns, std::string& name) {
    const auto dot = full.rfind('.');
    if (dot == std::string::npos) {
        ns.clear();
        name = full;
    } else {
        ns = full.substr(0, dot);
        name = full.substr(dot + 1);
    }
}

std::optional<std::size_t> FindInstanceFieldOffsetByName(RuntimeMetadata& m, const char* ns, const char* type,
                                                         const char* field_name, bool inherited = false) {
    for (const auto& f : m.ReadFields(ns, type, inherited))
        if (f.name == field_name && f.flags_observed && !(f.flags & kFieldStaticFlag))
            return f.offset;
    return std::nullopt;
}

std::optional<std::size_t> FindInstanceFieldOffsetByType(RuntimeMetadata& m, const char* ns, const char* type,
                                                         const char* field_type, bool inherited = true) {
    std::optional<std::size_t> found;
    for (const auto& f : m.ReadFields(ns, type, inherited)) {
        if (f.type == field_type && f.flags_observed && !(f.flags & kFieldStaticFlag)) {
            if (found)
                return std::nullopt;
            found = f.offset;
        }
    }
    return found;
}

std::shared_ptr<ExplorationNavNativeTable> ResolveTable(RuntimeMetadata& m) {
    auto t = std::make_shared<ExplorationNavNativeTable>(m);

    const auto acc_type = m.ReadType("RPG.GameCore", "AdventureCharacterController");
    if (acc_type.name.empty())
        throw std::runtime_error("AdventureCharacterController type unavailable");

    std::string nav_full;
    for (const auto& method : acc_type.methods) {
        if (!method.is_static && method.name == "SetNavigation" && method.result == "System.Void" &&
            method.parameters.size() == 1 && method.entry.code) {
            nav_full = method.parameters[0];
            t->set_navigation = method.entry;
            break;
        }
    }
    if (nav_full.empty() || !t->set_navigation.code)
        throw std::runtime_error("AdventureCharacterController.SetNavigation structural anchor unavailable");
    SplitQualifiedType(nav_full, t->nav_ns, t->nav_name);

    t->try_model_init_for_new_component = m.Resolve(
        "RPG.GameCore", "GameEntityExtensions", "TryModelInitForNewComponent", "System.Void",
        {"RPG.GameCore.GameEntity", "RPG.GameCore.GameComponentBase"}, MethodKind::Static);
    t->destroy_component =
        m.Resolve("RPG.GameCore", "GameEntity", "DestroyComponent", "System.Void", {"System.Type"});
    t->set_walk_speed_ratio = m.Resolve("RPG.GameCore", "AdventureCharacterController", "SetWalkAdditiveSpeedRatio",
                                        "System.Void", {"System.Single"});
    t->set_run_speed_ratio = m.Resolve("RPG.GameCore", "AdventureCharacterController", "SetRunAdditiveSpeedRatio",
                                       "System.Void", {"System.Single"});
    t->set_fastrun_speed_ratio = m.Resolve("RPG.GameCore", "AdventureCharacterController",
                                           "SetFastRunAdditiveSpeedRatio", "System.Void", {"System.Single"});
    try {
        t->turn_in_place = m.Resolve(
            "RPG.GameCore", "AdventureCharacterController", "TurnInPlaceToDirection", "System.Void",
            {"UnityEngine.Vector3", "System.Single", "System.Single", "System.Single", "UnityEngine.AnimationCurve",
             "System.Boolean", "System.Boolean", "System.Boolean", "System.Boolean"});
    } catch (...) {
    }
    try {
        t->get_motion_flag = m.Resolve("RPG.GameCore", "AdventureCharacterController", "get_MotionFlag",
                                       "RPG.GameCore.CharacterMotionFlag", {});
    } catch (...) {
    }
    try {
        t->tf_get_yaw = m.Resolve("RPG.GameCore", "TransformComponent", "get_YawAngle", "System.Single", {});
    } catch (...) {
    }

    const auto json_off =
        FindInstanceFieldOffsetByName(m, "RPG.GameCore", "AdventureCharacterController", "_JsonConfig", true);
    if (!json_off)
        throw std::runtime_error("AdventureCharacterController._JsonConfig field unavailable");
    t->acc_json_config_offset = *json_off;

    if (const auto off = FindInstanceFieldOffsetByName(m, "RPG.GameCore", "TransformComponent", "_WorldPos", false)) {
        t->tf_world_pos_offset = *off;
        t->has_tf_world_pos = true;
    }

    const auto nav_type = m.ReadType(t->nav_ns.c_str(), t->nav_name.c_str());
    if (nav_type.name.empty())
        throw std::runtime_error("navigation component type unavailable: " + nav_full);

    for (const auto& method : nav_type.methods) {
        if (!method.is_static && method.result == "System.Void" && method.parameters.size() == 4 &&
            method.parameters[0] == "RPG.GameCore.TransformComponent" &&
            method.parameters[1] == "RPG.GameCore.AdventureCharacterController" && method.entry.code) {
            t->nav_init = method.entry;
            SplitQualifiedType(method.parameters[2], t->ai_ctrl_ns, t->ai_ctrl_name);
            break;
        }
    }
    if (!t->nav_init.code || t->ai_ctrl_name.empty())
        throw std::runtime_error("navigation component 4-param initializer unavailable");

    t->req_ns = "";
    t->req_name = "PEDAPLLONJD";
    t->nav_submit = m.Resolve(t->nav_ns.c_str(), t->nav_name.c_str(), "JNJEJKGFBAP", "System.Boolean", {"PEDAPLLONJD"});
    try {
        t->nav_update =
            m.Resolve(t->nav_ns.c_str(), t->nav_name.c_str(), "LFPGABPIDFI", "System.Boolean", {"PEDAPLLONJD"});
    } catch (...) {
    }
    try {
        t->nav_set_gait = m.Resolve(t->nav_ns.c_str(), t->nav_name.c_str(), "EBFNNKFKPNE", "System.Void",
                                    {"RPG.GameCore.CharacterMotionFlag"});
    } catch (...) {
    }
    t->nav_stop = m.Resolve(t->nav_ns.c_str(), t->nav_name.c_str(), "EPJGILHCKNK", "System.Void", {});
    t->nav_abort = m.Resolve(t->nav_ns.c_str(), t->nav_name.c_str(), "HAOBCCBLFNI", "System.Void",
                             {"RPG.GameCore.AdvNavigationFailReason", "System.Boolean"});
    try {
        t->nav_on_mesh = m.Resolve(t->nav_ns.c_str(), t->nav_name.c_str(), "IMOIECOGHHO", "System.Boolean",
                                   {"UnityEngine.Vector3"});
    } catch (...) {
    }
    try {
        t->nav_sample_nearest =
            m.Resolve(t->nav_ns.c_str(), t->nav_name.c_str(), "BEMMGPNCDAC", "System.Boolean",
                      {"UnityEngine.Vector3", "System.Single", "UnityEngine.Vector3&"});
    } catch (...) {
    }
    t->req_ctor = m.Resolve(t->req_ns.c_str(), t->req_name.c_str(), ".ctor", "System.Void", {});

    if (const auto off = FindInstanceFieldOffsetByName(m, t->req_ns.c_str(), t->req_name.c_str(), "DMPMPFFHDJE")) {
        t->req_wait_offset = *off;
        t->has_req_wait = true;
    }
    const auto pos_off = FindInstanceFieldOffsetByName(m, t->req_ns.c_str(), t->req_name.c_str(), "OPMGDNNAEJF");
    const auto gait_off = FindInstanceFieldOffsetByName(m, t->req_ns.c_str(), t->req_name.c_str(), "FPHBEHJJBIA");
    if (!pos_off || !gait_off)
        throw std::runtime_error("navigation request target/gait fields unavailable");
    t->req_pos_offset = *pos_off;
    t->req_gait_offset = *gait_off;

    if (const auto off = FindInstanceFieldOffsetByType(m, t->nav_ns.c_str(), t->nav_name.c_str(),
                                                       "RPG.GameCore.AdvNavigationState", false)) {
        t->nav_state_offset = *off;
        t->has_nav_state = true;
    }
    if (const auto off =
            FindInstanceFieldOffsetByType(m, t->nav_ns.c_str(), t->nav_name.c_str(), t->req_name.c_str(), false)) {
        t->nav_request_offset = *off;
        t->has_nav_request = true;
    }

    return t;
}

class NativeExplorationNavigationOperations final : public ExplorationNavigationOperations {
  public:
    explicit NativeExplorationNavigationOperations(std::shared_ptr<ExplorationNavNativeTable> table)
        : t_(std::move(table)), roots_(t_->refs),
          nav_factory_(t_->generic_factory, t_->refs, t_->metadata, ManagedArrays(t_->arrays)) {}

    bool IsEntityValid(EntityToken token, GameWorld* world) const override {
        if (!token.entity || !world)
            return false;
        if (TrackedEntities().IsDisposed(token) ||
            TrackedEntities().Current(token.entity).generation != token.generation)
            return false;
        const auto state = t_->entities.Read(token.entity);
        return state.owner_world.read.returned && state.owner_world.value == world && state.loaded.read.returned &&
               state.loaded.value;
    }

    bool IsTargetValid(GameEntity* target, GameWorld* world) const override {
        if (!target || !world)
            return false;
        const auto state = t_->entities.Read(target);
        return state.owner_world.read.returned && state.owner_world.value == world && state.loaded.read.returned &&
               state.loaded.value;
    }

    bool HasAdventureController(GameEntity* entity) const override {
        auto* acc_type = CachedType(acc_type_, "RPG.GameCore", "AdventureCharacterController");
        if (!acc_type)
            return false;
        const auto comp = t_->entities.Component(entity, acc_type);
        return comp.call.returned && comp.object != nullptr;
    }

    ExplorationNavAttachResult EnsureNavigation(GameEntity* entity) override {
        ExplorationNavAttachResult out;
        auto* nav_type = CachedType(nav_type_, t_->nav_ns.c_str(), t_->nav_name.c_str());
        auto* acc_type = CachedType(acc_type_, "RPG.GameCore", "AdventureCharacterController");
        auto* tf_type = CachedType(tf_type_, "RPG.GameCore", "TransformComponent");
        auto* ai_type = CachedType(ai_type_, t_->ai_ctrl_ns.c_str(), t_->ai_ctrl_name.c_str());
        if (!nav_type || !acc_type || !tf_type || !ai_type) {
            out.error = "exploration navigation component types unavailable";
            return out;
        }
        const auto existing = t_->entities.Component(entity, nav_type);
        if (!existing.call.returned) {
            out.error = "navigation component lookup failed";
            return out;
        }
        if (existing.object) {
            out.ok = true;
            out.attached = false;
            return out;
        }

        // StoryCharacter path: dynamically attach, initialize, bind, and model-init FOOIINCDBFA.
        auto* entity_type = CachedType(entity_type_, "RPG.GameCore", "GameEntity");
        if (!entity_type || !nav_factory_.Prepare(entity_type, "CreateComponent", nav_type)) {
            out.error = nav_factory_.Error().empty() ? "CreateComponent<Nav> factory unavailable" : nav_factory_.Error();
            return out;
        }
        const auto acc = t_->entities.Component(entity, acc_type);
        const auto tf = t_->entities.Component(entity, tf_type);
        const auto ai = t_->entities.Component(entity, ai_type);
        if (!acc.call.returned || !acc.object || !tf.call.returned || !tf.object || !ai.call.returned || !ai.object) {
            out.error = "actor lacks Transform/Controller/AI components for navigation attach";
            return out;
        }
        void* json_config = nullptr;
        if (!native::CopyMemoryChecked(&json_config,
                                       static_cast<const char*>(acc.object) + t_->acc_json_config_offset,
                                       sizeof(void*))) {
            out.error = "failed to read AdventureCharacterController._JsonConfig";
            return out;
        }
        const auto created = nav_factory_.Invoke(entity);
        if (!created.call.returned || !created.object) {
            out.error = "CreateComponent<Nav> invocation failed";
            return out;
        }
        if (!native::CallVoid(t_->nav_init, created.object, tf.object, acc.object, ai.object, json_config).returned) {
            native::CallVoid(t_->destroy_component, entity, nav_type);
            out.error = "navigation component initializer failed";
            return out;
        }
        if (!native::CallVoid(t_->set_navigation, acc.object, created.object).returned) {
            native::CallVoid(t_->destroy_component, entity, nav_type);
            out.error = "AdventureCharacterController.SetNavigation failed";
            return out;
        }
        if (!native::CallVoid(t_->try_model_init_for_new_component, entity, created.object).returned) {
            native::CallVoid(t_->set_navigation, acc.object, static_cast<void*>(nullptr));
            native::CallVoid(t_->destroy_component, entity, nav_type);
            out.error = "TryModelInitForNewComponent failed";
            return out;
        }
        out.ok = true;
        out.attached = true;
        return out;
    }

    bool DetachNavigation(GameEntity* entity) override {
        auto* acc_type = CachedType(acc_type_, "RPG.GameCore", "AdventureCharacterController");
        auto* nav_type = CachedType(nav_type_, t_->nav_ns.c_str(), t_->nav_name.c_str());
        if (!acc_type || !nav_type)
            return false;
        bool ok = true;
        const auto acc = t_->entities.Component(entity, acc_type);
        if (acc.call.returned && acc.object)
            ok = native::CallVoid(t_->set_navigation, acc.object, static_cast<void*>(nullptr)).returned && ok;
        ok = native::CallVoid(t_->destroy_component, entity, nav_type).returned && ok;
        return ok;
    }

    bool SubmitMove(GameEntity* entity, Position3 destination, ExplorationGait gait, bool update_existing,
                    std::string& error) override {
        auto* nav_type = CachedType(nav_type_, t_->nav_ns.c_str(), t_->nav_name.c_str());
        if (!nav_type) {
            error = "navigation component type unavailable";
            return false;
        }
        const auto nav = t_->entities.Component(entity, nav_type);
        if (!nav.call.returned || !nav.object) {
            error = "navigation component absent";
            return false;
        }
        const auto req = t_->metadata.AllocateObject(t_->req_ns.c_str(), t_->req_name.c_str());
        if (!req.call.returned || !req.object) {
            error = "failed to allocate navigation request";
            return false;
        }
        const auto root_id = roots_.Keep(req.object);
        if (!roots_.Status(root_id).ready) {
            error = "failed to retain navigation request";
            return false;
        }
        auto release_req = [&] {
            if (roots_.Release(root_id).complete)
                roots_.Forget(root_id);
        };
        if (!native::CallVoid(t_->req_ctor, req.object).returned) {
            release_req();
            error = "navigation request constructor failed";
            return false;
        }
        if (t_->has_req_wait) {
            const unsigned char wait_flag = 0;
            std::memcpy(static_cast<char*>(req.object) + t_->req_wait_offset, &wait_flag, sizeof(wait_flag));
        }
        std::memcpy(static_cast<char*>(req.object) + t_->req_pos_offset, &destination, sizeof(destination));
        const std::int32_t pace = static_cast<std::int32_t>(gait);
        std::memcpy(static_cast<char*>(req.object) + t_->req_gait_offset, &pace, sizeof(pace));

        const Method& submit = (update_existing && t_->nav_update.code) ? t_->nav_update : t_->nav_submit;
        bool accepted = false;
        const auto call = native::Call(submit, &accepted, nav.object, req.object);
        if (update_existing && t_->nav_update.code && (!call.returned || !accepted)) {
            const auto fallback = native::Call(t_->nav_submit, &accepted, nav.object, req.object);
            release_req();
            if (!fallback.returned) {
                error = "navigation move submission threw native exception";
                return false;
            }
            if (!accepted) {
                error = "navigation move rejected";
                return false;
            }
            return true;
        }
        release_req();
        if (!call.returned) {
            error = "navigation move submission threw native exception";
            return false;
        }
        if (!accepted) {
            error = "navigation move rejected";
            return false;
        }
        return true;
    }

    bool SetMoveGait(GameEntity* entity, ExplorationGait gait, std::string& error) override {
        if (!t_->nav_set_gait.code)
            return true;
        auto* nav_type = CachedType(nav_type_, t_->nav_ns.c_str(), t_->nav_name.c_str());
        if (!nav_type)
            return false;
        const auto nav = t_->entities.Component(entity, nav_type);
        if (!nav.call.returned || !nav.object)
            return false;
        const auto call = native::CallVoid(t_->nav_set_gait, nav.object, static_cast<std::int32_t>(gait));
        if (!call.returned) {
            error = "navigation gait update failed";
            return false;
        }
        return true;
    }

    void StopMove(GameEntity* entity) override {
        auto* nav_type = CachedType(nav_type_, t_->nav_ns.c_str(), t_->nav_name.c_str());
        if (!nav_type)
            return;
        const auto nav = t_->entities.Component(entity, nav_type);
        if (!nav.call.returned || !nav.object)
            return;
        // Official OGNANNDJCFA stop sequence: unsubscribe NavMesh watcher first,
        // then abort any active navigation request/state back to Ready.
        native::CallVoid(t_->nav_stop, nav.object);
        bool need_abort = true;
        if (t_->has_nav_state || t_->has_nav_request) {
            bool state_busy = false;
            if (t_->has_nav_state) {
                std::int32_t st = 0;
                if (native::CopyMemoryChecked(&st, static_cast<const char*>(nav.object) + t_->nav_state_offset,
                                              sizeof(st)))
                    state_busy = (st != 0);
            }
            bool has_req = false;
            if (t_->has_nav_request) {
                void* req = nullptr;
                if (native::CopyMemoryChecked(&req, static_cast<const char*>(nav.object) + t_->nav_request_offset,
                                              sizeof(req)))
                    has_req = (req != nullptr);
            }
            need_abort = state_busy || has_req;
        }
        if (need_abort && t_->nav_abort.code) {
            constexpr std::int32_t kFailReasonAbort = 1;
            native::CallVoid(t_->nav_abort, nav.object, kFailReasonAbort, false);
        }
    }

    void SetSpeedRatio(GameEntity* entity, float ratio) override {
        auto* acc_type = CachedType(acc_type_, "RPG.GameCore", "AdventureCharacterController");
        if (!acc_type)
            return;
        const auto acc = t_->entities.Component(entity, acc_type);
        if (!acc.call.returned || !acc.object)
            return;
        native::CallVoid(t_->set_walk_speed_ratio, acc.object, ratio);
        native::CallVoid(t_->set_run_speed_ratio, acc.object, ratio);
        native::CallVoid(t_->set_fastrun_speed_ratio, acc.object, ratio);
    }

    void TurnInPlace(GameEntity* entity, Position3 world_direction) override {
        if (!t_->turn_in_place.code)
            return;
        auto* acc_type = CachedType(acc_type_, "RPG.GameCore", "AdventureCharacterController");
        if (!acc_type)
            return;
        const auto acc = t_->entities.Component(entity, acc_type);
        if (!acc.call.returned || !acc.object)
            return;
        native::CallVoid(t_->turn_in_place, acc.object, &world_direction, 360.f, 0.f, 0.f, static_cast<void*>(nullptr),
                         false, false, false, false);
    }

    std::optional<Position3> SampleNavMesh(GameEntity* entity, Position3 position, float max_distance) const override {
        auto* nav_type = CachedType(nav_type_, t_->nav_ns.c_str(), t_->nav_name.c_str());
        if (!nav_type)
            return {};
        const auto nav = t_->entities.Component(entity, nav_type);
        if (!nav.call.returned || !nav.object)
            return {};
        if (t_->nav_sample_nearest.code) {
            Position3 sampled{};
            bool ok = false;
            const auto call = native::Call(t_->nav_sample_nearest, &ok, nav.object, &position, max_distance, &sampled);
            if (call.returned && ok && std::isfinite(sampled.x) && std::isfinite(sampled.y) && std::isfinite(sampled.z))
                return sampled;
        }
        if (t_->nav_on_mesh.code) {
            bool on = false;
            const auto call = native::Call(t_->nav_on_mesh, &on, nav.object, &position);
            if (call.returned && on)
                return position;
        }
        return {};
    }

    ExplorationEntityPose ReadEntityPose(GameEntity* entity) const override {
        ExplorationEntityPose out;
        if (!entity || !t_->has_tf_world_pos)
            return out;
        auto* tf_type = CachedType(tf_type_, "RPG.GameCore", "TransformComponent");
        if (!tf_type)
            return out;
        const auto tf = t_->entities.Component(entity, tf_type);
        if (!tf.call.returned || !tf.object)
            return out;
        Position3 pos{};
        if (!native::CopyMemoryChecked(&pos, static_cast<const char*>(tf.object) + t_->tf_world_pos_offset,
                                       sizeof(pos)) ||
            !std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z))
            return out;
        out.position = pos;
        if (t_->tf_get_yaw.code) {
            float yaw = 0.f;
            if (native::Call(t_->tf_get_yaw, &yaw, tf.object).returned && std::isfinite(yaw))
                out.yaw_degrees = yaw;
        }
        out.valid = true;
        return out;
    }

    ExplorationNavTelemetry ReadTelemetry(GameEntity* entity) const override {
        ExplorationNavTelemetry out;
        const auto pose = ReadEntityPose(entity);
        out.pose_valid = pose.valid;
        out.position = pose.position;
        out.yaw_degrees = pose.yaw_degrees;

        auto* acc_type = CachedType(acc_type_, "RPG.GameCore", "AdventureCharacterController");
        if (acc_type) {
            const auto acc = t_->entities.Component(entity, acc_type);
            if (acc.call.returned && acc.object) {
                if (t_->get_motion_flag.code) {
                    std::int32_t raw = 0;
                    if (native::Call(t_->get_motion_flag, &raw, acc.object).returned) {
                        if (raw == 1)
                            out.motion = ExplorationGait::Walk;
                        else if (raw == 2)
                            out.motion = ExplorationGait::Run;
                        else if (raw == 3)
                            out.motion = ExplorationGait::Sprint;
                        else
                            out.motion = ExplorationGait::None;
                    }
                }
            }
        }
        auto* nav_type = CachedType(nav_type_, t_->nav_ns.c_str(), t_->nav_name.c_str());
        if (nav_type) {
            const auto nav = t_->entities.Component(entity, nav_type);
            if (nav.call.returned && nav.object) {
                if (t_->has_nav_state) {
                    std::int32_t st = -1;
                    if (native::CopyMemoryChecked(&st, static_cast<const char*>(nav.object) + t_->nav_state_offset,
                                                  sizeof(st)) &&
                        st >= 0 && st <= 6)
                        out.nav_state = static_cast<ExplorationNavState>(st);
                }
                bool has_req = false;
                if (t_->has_nav_request) {
                    void* req = nullptr;
                    if (native::CopyMemoryChecked(&req, static_cast<const char*>(nav.object) + t_->nav_request_offset,
                                                  sizeof(req)))
                        has_req = (req != nullptr);
                }
                const bool state_active =
                    out.nav_state != ExplorationNavState::Ready && out.nav_state != ExplorationNavState::Unknown;
                out.has_navigation = has_req || state_active;
                if (t_->nav_on_mesh.code && pose.valid) {
                    bool on = true;
                    auto pos = pose.position;
                    if (native::Call(t_->nav_on_mesh, &on, nav.object, &pos).returned)
                        out.on_navmesh = on;
                }
            }
        }
        return out;
    }

    bool ReleaseResources() override {
        nav_factory_.Close();
        bool ok = true;
        for (const auto id : retained_)
            if (id && !roots_.Release(id).complete)
                ok = false;
        retained_.clear();
        acc_type_ = nav_type_ = tf_type_ = ai_type_ = entity_type_ = nullptr;
        return ok;
    }

  private:
    void* CachedType(void*& slot, const char* ns, const char* name) const {
        if (slot)
            return slot;
        const auto obj = t_->metadata.ManagedType(ns, name);
        if (!obj.call.returned || !obj.object)
            return nullptr;
        const auto id = roots_.Keep(obj.object);
        if (!roots_.Status(id).ready)
            return nullptr;
        retained_.push_back(id);
        slot = obj.object;
        return slot;
    }

    std::shared_ptr<ExplorationNavNativeTable> t_;
    mutable ManagedRoots roots_;
    mutable std::vector<ManagedRootId> retained_;
    GenericFactory nav_factory_;
    mutable void* acc_type_ = nullptr;
    mutable void* nav_type_ = nullptr;
    mutable void* tf_type_ = nullptr;
    mutable void* ai_type_ = nullptr;
    mutable void* entity_type_ = nullptr;
};
} // namespace

ExplorationNavigationSession::Factory BindExplorationNavigationAdapter(RuntimeMetadata& metadata) {
    auto table = ResolveTable(metadata);
    return [table = std::move(table)](EntityToken owner, GameWorld* world) {
        return std::make_unique<ExplorationNavigationSession>(
            owner, world, std::make_unique<NativeExplorationNavigationOperations>(table));
    };
}
} // namespace hksr::api::detail
