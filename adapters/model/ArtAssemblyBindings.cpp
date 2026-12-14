#include "ArtAssemblyBindings.hpp"
#include "../../src/managed/ReflectionFieldMethods.hpp"
#include <hksr/managed/ManagedArrays.hpp>
#include <hksr/managed/ManagedRoots.hpp>
#include <hksr/native/Invocation.hpp>
#include <hksr/native/MetadataReader.hpp>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace hksr::api::detail {
namespace {

struct UnityBounds {
    Position3 center;
    Position3 extents;
};

struct UnityVec2 {
    float x;
    float y;
};

std::size_t RequireFieldOffset(RuntimeMetadata& m, const char* ns, const char* type, const char* name,
                               bool inherited = true) {
    for (const auto& f : m.ReadFields(ns, type, inherited))
        if (f.name == name && f.offset >= 16)
            return f.offset;
    throw std::runtime_error(std::string("art assembly field unavailable: ") + ns + "." + type + "." + name);
}

std::string ParentPathOf(const std::string& path) {
    const auto slash = path.rfind('/');
    return slash == std::string::npos ? std::string{} : path.substr(0, slash);
}

std::string LeafNameOf(const std::string& path) {
    const auto slash = path.rfind('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

} // namespace

ArtAssemblyResult BuildIndependentArt(RuntimeMetadata& m, ReferenceMethods refs, UnityLifetimeMethods lifetime,
                                      const ArtAssemblyInput& input, ArtAssemblyLease& lease,
                                      LocalAssetBundle::Factory bundle_factory) {
    constexpr auto unity = "UnityEngine";
    constexpr auto client = "RPG.Client";
    constexpr auto custom_rp = "RPG.CustomRP";

    ArtAssemblyResult result;
    auto require = [](CallResult call, const char* op) {
        if (!call.returned)
            throw std::runtime_error(std::string(op) + " failed, exception=" + std::to_string(call.exception));
    };

    ManagedRoots roots(refs);
    std::vector<ManagedRootId> handles;
    const auto keep = [&](ObjectResult value, const char* label) -> void* {
        require(value.call, label);
        if (!value.object)
            throw std::runtime_error(std::string(label) + " returned null");
        const auto id = roots.Keep(value.object);
        handles.push_back(id);
        if (!roots.Status(id).ready)
            throw std::runtime_error(std::string(label) + " retention failed");
        return value.object;
    };
    const auto keep_ptr = [&](void* ptr, const char* label) -> void* {
        if (!ptr)
            throw std::runtime_error(std::string(label) + " null");
        const auto id = roots.Keep(ptr);
        handles.push_back(id);
        if (!roots.Status(id).ready)
            throw std::runtime_error(std::string(label) + " retention failed");
        return ptr;
    };
    struct TempGuard {
        ManagedRoots& roots;
        std::vector<ManagedRootId>& handles;
        ~TempGuard() {
            for (auto id : handles) {
                if (roots.Release(id).complete)
                    roots.Forget(id);
            }
        }
    } guard{roots, handles};

    try {
        const ManagedArrays arrays(ResolveArrayMethods(m));

        // Core Unity GameObject / Transform / Component methods
        const auto go_ctor = m.Resolve(unity, "GameObject", ".ctor", "System.Void", {"System.String"});
        const auto go_tr = m.Resolve(unity, "GameObject", "get_transform", "UnityEngine.Transform", {});
        const auto go_add =
            m.Resolve(unity, "GameObject", "Internal_AddComponentWithType", "UnityEngine.Component", {"System.Type"});
        const auto go_set_layer = m.Resolve(unity, "GameObject", "set_layer", "System.Void", {"System.Int32"});
        const auto comp_go = m.Resolve(unity, "Component", "get_gameObject", "UnityEngine.GameObject", {});
        const auto tr_set_parent =
            m.Resolve(unity, "Transform", "SetParent", "System.Void", {"UnityEngine.Transform", "System.Boolean"});
        const auto tr_set_lpos =
            m.Resolve(unity, "Transform", "set_localPosition_Injected", "System.Void", {"UnityEngine.Vector3&"});
        const auto tr_set_lrot =
            m.Resolve(unity, "Transform", "set_localRotation_Injected", "System.Void", {"UnityEngine.Quaternion&"});
        const auto tr_set_lscale =
            m.Resolve(unity, "Transform", "set_localScale_Injected", "System.Void", {"UnityEngine.Vector3&"});

        // Reflection helpers for GC-barrier-safe managed reference writes & List instantiation.
        constexpr int kBindingFlagsAll = 0x3c;
        const auto get_field = ResolveReflectionFieldLookup(m);
        const auto activate =
            m.Resolve("System", "Activator", "CreateInstance", "System.Object", {"System.Type"}, MethodKind::Static);
        const auto obj_get_type = m.Resolve("System", "Object", "GetType", "System.Type", {});
        const auto type_get_method =
            m.Resolve("System", "Type", "GetMethod", "System.Reflection.MethodInfo", {"System.String"});
        const auto method_invoke = m.Resolve("System.Reflection", "MethodBase", "Invoke", "System.Object",
                                             {"System.Object", "System.Object[]"});
        std::vector<std::pair<RuntimeType, ReflectionFieldAccessMethods>> field_access_cache;
        const auto field_access_for = [&](void* field_obj) -> const ReflectionFieldAccessMethods& {
            const auto concrete = m.ObjectType(field_obj);
            for (const auto& entry : field_access_cache)
                if (entry.first == concrete)
                    return entry.second;
            field_access_cache.emplace_back(concrete, ResolveReflectionFieldAccessMethods(m, field_obj));
            return field_access_cache.back().second;
        };
        const auto lookup_field = [&](const char* ns, const char* type_name, const char* field_name) -> void* {
            for (const auto& f : m.ReadFields(ns, type_name, true)) {
                if (f.name == field_name) {
                    auto* owner_type =
                        keep(m.ManagedType(f.owner_namespace.c_str(), f.owner_name.c_str()), "field owner type");
                    auto* fname = keep(m.NewStringUtf8(field_name), "field name");
                    ObjectResult fi;
                    fi.call = native::Call(get_field, &fi.object, owner_type, fname, kBindingFlagsAll);
                    return keep(fi, field_name);
                }
            }
            throw std::runtime_error(std::string("reflection field unavailable: ") + ns + "." + type_name + "." +
                                     field_name);
        };
        const auto set_ref_field = [&](const char* ns, const char* type_name, void* obj, const char* name, void* val) {
            auto* field_obj = lookup_field(ns, type_name, name);
            require(native::CallVoid(field_access_for(field_obj).set_value, field_obj, obj, val), name);
        };
        const auto create_field_instance = [&](const char* ns, const char* type_name, const char* name) -> void* {
            auto* field_obj = lookup_field(ns, type_name, name);
            ObjectResult ft;
            ft.call = native::Call(field_access_for(field_obj).get_field_type, &ft.object, field_obj);
            auto* ft_obj = keep(ft, "field type");
            ObjectResult inst;
            inst.call = native::Call(activate, &inst.object, ft_obj);
            return keep(inst, "field instance");
        };
        const auto write_value_field = [&](const char* ns, const char* type_name, void* obj, const char* name,
                                           const void* data, std::size_t size) {
            const auto off = RequireFieldOffset(m, ns, type_name, name);
            std::memcpy(static_cast<char*>(obj) + off, data, size);
        };
        const auto add_component = [&](void* go, const char* ns, const char* type_name) -> void* {
            auto* ct = keep(m.ManagedType(ns, type_name), type_name);
            ObjectResult c;
            c.call = native::Call(go_add, &c.object, go, ct);
            return keep(c, type_name);
        };
        const auto create_go = [&](const std::string& name, void* parent_tr) -> std::pair<void*, void*> {
            auto* go = keep(m.AllocateObject(unity, "GameObject"), "allocate GameObject");
            require(native::CallVoid(go_ctor, go, keep(m.NewStringUtf8(name.c_str()), "GameObject name")),
                    "construct GameObject");
            ObjectResult tr_res;
            tr_res.call = native::Call(go_tr, &tr_res.object, go);
            auto* tr = keep(tr_res, "GameObject transform");
            if (parent_tr)
                require(native::CallVoid(tr_set_parent, tr, parent_tr, false), "parent GameObject");
            return {go, tr};
        };

        // 1. Construct root Art GameObject under parent_transform (caller keeps parent inactive).
        lease.owned = std::make_unique<OwnedUnityObjects>(lifetime, refs);
        const std::string art_name = input.art_name.empty() ? std::string("HKSR_Art") : input.art_name;
        auto [art_go, art_tr] = create_go(art_name, input.parent_transform);
        lease.art_id = lease.owned->Adopt(art_go);
        if (!lease.owned->Status(lease.art_id).root.ready)
            throw std::runtime_error("art GameObject ownership retention failed");
        lease.art = art_go;

        Position3 zero_pos{0.f, 0.f, 0.f};
        Rotation4 id_rot{0.f, 0.f, 0.f, 1.f};
        Position3 unit_scale{1.f, 1.f, 1.f};
        require(native::CallVoid(tr_set_lpos, art_tr, &zero_pos), "zero art localPosition");
        require(native::CallVoid(tr_set_lrot, art_tr, &id_rot), "zero art localRotation");
        require(native::CallVoid(tr_set_lscale, art_tr, &unit_scale), "unit art localScale");

        // 2. Build complete skeleton Transform hierarchy before adding Animators.
        std::map<std::string, void*> transforms;
        std::map<std::string, void*> game_objects;
        transforms[""] = art_tr;
        game_objects[""] = art_go;

        for (const auto& node : input.skeleton) {
            if (node.path.empty())
                throw std::invalid_argument("skeleton node path cannot be empty");
            if (transforms.count(node.path))
                throw std::invalid_argument("duplicate skeleton node path: " + node.path);
            const std::string parent_path = ParentPathOf(node.path);
            auto parent_it = transforms.find(parent_path);
            if (parent_it == transforms.end())
                throw std::invalid_argument("skeleton node parent not yet created: " + node.path);
            auto [ngo, ntr] = create_go(LeafNameOf(node.path), parent_it->second);
            auto lp = node.local_position;
            auto lr = node.local_rotation;
            auto ls = node.local_scale;
            require(native::CallVoid(tr_set_lpos, ntr, &lp), "set skeleton localPosition");
            require(native::CallVoid(tr_set_lrot, ntr, &lr), "set skeleton localRotation");
            require(native::CallVoid(tr_set_lscale, ntr, &ls), "set skeleton localScale");
            transforms.emplace(node.path, ntr);
            game_objects.emplace(node.path, ngo);
        }

        const auto find_transform = [&](const std::string& path) -> void* {
            auto it = transforms.find(path);
            return it == transforms.end() ? nullptr : it->second;
        };

        // 3. Create SkinnedMeshRenderers with exact rendering flags & rootBone/localBounds.
        const auto smr_set_root =
            m.Resolve(unity, "SkinnedMeshRenderer", "set_rootBone", "System.Void", {"UnityEngine.Transform"});
        const auto smr_set_bounds =
            m.Resolve(unity, "SkinnedMeshRenderer", "SetLocalAABB_Injected", "System.Void", {"UnityEngine.Bounds&"});
        const auto smr_set_offscreen =
            m.Resolve(unity, "SkinnedMeshRenderer", "set_updateWhenOffscreen", "System.Void", {"System.Boolean"});
        const auto smr_set_quality =
            m.Resolve(unity, "SkinnedMeshRenderer", "set_quality", "System.Void", {"UnityEngine.SkinQuality"});
        const auto ren_set_shadow = m.Resolve(unity, "Renderer", "set_shadowCastingMode", "System.Void",
                                              {"UnityEngine.Rendering.ShadowCastingMode"});
        const auto ren_set_recv =
            m.Resolve(unity, "Renderer", "set_receiveShadows", "System.Void", {"System.Boolean"});
        const auto ren_set_probes = m.Resolve(unity, "Renderer", "set_lightProbeUsage", "System.Void",
                                              {"UnityEngine.Rendering.LightProbeUsage"});

        for (const auto& rspec : input.renderers) {
            if (rspec.name.empty())
                throw std::invalid_argument("art renderer name cannot be empty");
            if (result.renderers.count(rspec.name))
                throw std::invalid_argument("duplicate art renderer name: " + rspec.name);
            void* parent_tr = find_transform(rspec.parent_path);
            if (!parent_tr)
                throw std::invalid_argument("art renderer parent path missing: " + rspec.parent_path);
            auto [rgo, rtr] = create_go(rspec.name, parent_tr);
            require(native::CallVoid(tr_set_lpos, rtr, &zero_pos), "zero renderer localPosition");
            require(native::CallVoid(tr_set_lrot, rtr, &id_rot), "zero renderer localRotation");
            require(native::CallVoid(tr_set_lscale, rtr, &unit_scale), "unit renderer localScale");
            require(native::CallVoid(go_set_layer, rgo, rspec.layer), "set renderer layer");

            auto* smr = add_component(rgo, unity, "SkinnedMeshRenderer");
            if (!rspec.root_bone_path.empty()) {
                void* root_bone = find_transform(rspec.root_bone_path);
                if (!root_bone)
                    throw std::invalid_argument("art renderer root bone missing: " + rspec.root_bone_path);
                require(native::CallVoid(smr_set_root, smr, root_bone), "set renderer rootBone");
            }
            if (rspec.has_local_bounds) {
                UnityBounds bounds{rspec.bounds_center, rspec.bounds_extents};
                require(native::CallVoid(smr_set_bounds, smr, &bounds), "set renderer localBounds");
            }
            require(native::CallVoid(smr_set_offscreen, smr, rspec.update_when_offscreen),
                    "set renderer updateWhenOffscreen");
            require(native::CallVoid(smr_set_quality, smr, rspec.quality), "set renderer quality");
            require(native::CallVoid(ren_set_shadow, smr, rspec.shadow_casting_mode), "set renderer shadowCastingMode");
            require(native::CallVoid(ren_set_recv, smr, rspec.receive_shadows), "set renderer receiveShadows");
            require(native::CallVoid(ren_set_probes, smr, rspec.light_probe_usage), "set renderer lightProbeUsage");
            result.renderers.emplace(rspec.name, smr);
        }

        // 4. Attach root body Animator + bind archetype Generic Avatar (if provided).
        auto* body_anim = add_component(art_go, unity, "Animator");
        if (!input.avatar_bundle_file.empty()) {
            if (!bundle_factory)
                bundle_factory = LocalAssetBundle::Bind(m);
            lease.avatar_bundle = bundle_factory();
            auto* avatar_type = keep(m.ManagedType(unity, "Avatar"), "UnityEngine.Avatar type");
            void* avatar_obj = nullptr;
            if (!input.avatar_asset_address.empty()) {
                auto loaded = lease.avatar_bundle->LoadAtOffset(
                    input.avatar_bundle_file, input.avatar_bundle_offset, input.avatar_asset_address, avatar_type);
                avatar_obj = keep(loaded, "load archetype Generic Avatar");
            } else {
                auto loaded_all =
                    lease.avatar_bundle->LoadAll(input.avatar_bundle_file, input.avatar_bundle_offset, avatar_type);
                auto* arr = keep(loaded_all, "load all archetype Generic Avatars");
                const auto len = arrays.Length(arr);
                if (!len.read.returned || len.value <= 0)
                    throw std::runtime_error("archetype Avatar bundle contained no Avatar object: " +
                                             input.avatar_bundle_file);
                avatar_obj = keep(arrays.Get(arr, 0), "first archetype Avatar");
            }
            const auto anim_set_avatar =
                m.Resolve(unity, "Animator", "set_avatar", "System.Void", {"UnityEngine.Avatar"});
            require(native::CallVoid(anim_set_avatar, body_anim, avatar_obj), "bind body Animator Generic Avatar");
        }
        try {
            const auto anim_set_culling = m.Resolve(unity, "Animator", "set_cullingMode", "System.Void",
                                                    {"UnityEngine.AnimatorCullingMode"});
            require(native::CallVoid(anim_set_culling, body_anim, std::int32_t{0}), "set body Animator AlwaysAnimate");
        } catch (...) {
        }

        // 5. Optional dedicated facial Animator (e.g. .../joint_skin_GRP).
        if (!input.face_animator_path.empty()) {
            auto go_it = game_objects.find(input.face_animator_path);
            if (go_it == game_objects.end())
                throw std::invalid_argument("face_animator_path missing from skeleton: " + input.face_animator_path);
            auto* face_anim = add_component(go_it->second, unity, "Animator");
            try {
                const auto anim_set_culling = m.Resolve(unity, "Animator", "set_cullingMode", "System.Void",
                                                        {"UnityEngine.AnimatorCullingMode"});
                require(native::CallVoid(anim_set_culling, face_anim, std::int32_t{0}), "set face Animator AlwaysAnimate");
            } catch (...) {
            }
        }

        // 6. Optional RootMotionHandler.
        if (input.enable_root_motion_handler) {
            try {
                auto* rmh = add_component(art_go, client, "RootMotionHandler");
                const unsigned char enable = 1;
                write_value_field(client, "RootMotionHandler", rmh, "EnableRootMotion", &enable, sizeof(enable));
            } catch (const std::exception& e) {
                result.warnings.push_back(std::string("RootMotionHandler: ") + e.what());
            }
        }

        // 7. Optional LookAtIK (pure code construction, zero prefab).
        if (input.look_at) {
            try {
                const auto& la = *input.look_at;
                void* head_tr = find_transform(la.head_path);
                if (!head_tr)
                    throw std::runtime_error("LookAtIK head_path missing: " + la.head_path);
                auto* ik = add_component(art_go, client, "LookAtIK");
                auto* solver = keep(m.AllocateObject(client, "LookAtSolver"), "allocate LookAtSolver");
                require(native::CallVoid(m.Resolve(client, "LookAtSolver", ".ctor", "System.Void", {}), solver),
                        "construct LookAtSolver");
                set_ref_field(client, "LookAtSolver", solver, "Head", head_tr);
                if (!la.left_shoulder_path.empty()) {
                    if (void* ls = find_transform(la.left_shoulder_path))
                        set_ref_field(client, "LookAtSolver", solver, "LeftShoulder", ls);
                }
                if (!la.right_shoulder_path.empty()) {
                    if (void* rs = find_transform(la.right_shoulder_path))
                        set_ref_field(client, "LookAtSolver", solver, "RightShoulder", rs);
                }
                write_value_field(client, "LookAtSolver", solver, "SpineNum", &la.spine_num, sizeof(la.spine_num));
                write_value_field(client, "LookAtSolver", solver, "BodyWeight", &la.body_weight,
                                  sizeof(la.body_weight));
                write_value_field(client, "LookAtSolver", solver, "HeadWeight", &la.head_weight,
                                  sizeof(la.head_weight));
                write_value_field(client, "LookAtSolver", solver, "BodyRotMax", &la.body_rot_max,
                                  sizeof(la.body_rot_max));
                write_value_field(client, "LookAtSolver", solver, "HeadRotMax", &la.head_rot_max,
                                  sizeof(la.head_rot_max));
                write_value_field(client, "LookAtSolver", solver, "BodyPitchUpFactor", &la.body_pitch_up,
                                  sizeof(la.body_pitch_up));
                write_value_field(client, "LookAtSolver", solver, "BodyPitchDownFactor", &la.body_pitch_down,
                                  sizeof(la.body_pitch_down));
                write_value_field(client, "LookAtSolver", solver, "HeadPitchFactor", &la.head_pitch,
                                  sizeof(la.head_pitch));
                write_value_field(client, "LookAtSolver", solver, "BodyDefaultFwdWeight", &la.body_default_fwd,
                                  sizeof(la.body_default_fwd));
                write_value_field(client, "LookAtSolver", solver, "HeadDefaultFwdWeight", &la.head_default_fwd,
                                  sizeof(la.head_default_fwd));
                const unsigned char use_new = la.use_new_rot ? 1 : 0;
                const unsigned char norm_tgt = la.normalize_target ? 1 : 0;
                write_value_field(client, "LookAtSolver", solver, "UseNewRotationEvaluateMode", &use_new,
                                  sizeof(use_new));
                write_value_field(client, "LookAtSolver", solver, "NormalizeTarget", &norm_tgt, sizeof(norm_tgt));

                const auto build_curve = [&](const std::vector<ArtCurveKey>& keys) -> void* {
                    if (keys.empty())
                        return nullptr;
                    auto* curve = keep(m.AllocateObject(unity, "AnimationCurve"), "allocate AnimationCurve");
                    const auto c_ctor = m.Resolve(unity, "AnimationCurve", ".ctor", "System.Void", {});
                    const auto c_add = m.Resolve(unity, "AnimationCurve", "AddKey", "System.Int32",
                                                 {"System.Single", "System.Single"});
                    require(native::CallVoid(c_ctor, curve), "construct AnimationCurve");
                    for (const auto& k : keys) {
                        std::int32_t ignored_idx = -1;
                        require(native::Call(c_add, &ignored_idx, curve, k.time, k.value), "add AnimationCurve key");
                    }
                    return curve;
                };
                if (void* uc = build_curve(la.upright_curve))
                    set_ref_field(client, "LookAtSolver", solver, "UprightConstraintCurve", uc);
                if (void* sc = build_curve(la.spine_curve))
                    set_ref_field(client, "LookAtSolver", solver, "SpineWeightCurve", sc);

                auto* constraint =
                    keep(m.AllocateObject(client, "LookAtTargetConstraint"), "allocate LookAtTargetConstraint");
                require(native::CallVoid(m.Resolve(client, "LookAtTargetConstraint", ".ctor", "System.Void", {}),
                                         constraint),
                        "construct LookAtTargetConstraint");
                write_value_field(client, "LookAtTargetConstraint", constraint, "PitchUp", &la.pitch_up,
                                  sizeof(la.pitch_up));
                write_value_field(client, "LookAtTargetConstraint", constraint, "PitchDown", &la.pitch_down,
                                  sizeof(la.pitch_down));
                write_value_field(client, "LookAtTargetConstraint", constraint, "YawLeft", &la.yaw_left,
                                  sizeof(la.yaw_left));
                write_value_field(client, "LookAtTargetConstraint", constraint, "YawRight", &la.yaw_right,
                                  sizeof(la.yaw_right));

                set_ref_field(client, "LookAtIK", ik, "LookAtSolver", solver);
                set_ref_field(client, "LookAtIK", ik, "LookAtConstraint", constraint);
                write_value_field(client, "LookAtIK", ik, "FadeInTime", &la.fade_in, sizeof(la.fade_in));
                write_value_field(client, "LookAtIK", ik, "FadeOutTime", &la.fade_out, sizeof(la.fade_out));
                write_value_field(client, "LookAtIK", ik, "Speed", &la.speed, sizeof(la.speed));
                write_value_field(client, "LookAtIK", ik, "StopSpeed", &la.stop_speed, sizeof(la.stop_speed));
                write_value_field(client, "LookAtIK", ik, "UpDownFilterIntensity", &la.up_down_filter,
                                  sizeof(la.up_down_filter));
                write_value_field(client, "LookAtIK", ik, "LeftRightFilterIntensity", &la.left_right_filter,
                                  sizeof(la.left_right_filter));
            } catch (const std::exception& e) {
                result.warnings.push_back(std::string("LookAtIK: ") + e.what());
            }
        }

        // 8. Optional CapsuleOcclusion (populated explicitly from data).
        if (input.capsule_occlusion) {
            try {
                const auto& co = *input.capsule_occlusion;
                auto* occ = add_component(art_go, custom_rp, "CapsuleOcclusion");
                write_value_field(custom_rp, "CapsuleOcclusion", occ, "occulusionScale", &co.scale, sizeof(co.scale));
                if (!co.capsules.empty()) {
                    auto* list_obj = create_field_instance(custom_rp, "CapsuleOcclusion", "capsulesList");
                    ObjectResult list_rt;
                    list_rt.call = native::Call(obj_get_type, &list_rt.object, list_obj);
                    auto* list_rt_obj = keep(list_rt, "capsulesList runtime type");
                    ObjectResult add_mi;
                    add_mi.call = native::Call(type_get_method, &add_mi.object, list_rt_obj,
                                               keep(m.NewStringUtf8("Add"), "Add method name"));
                    auto* add_mi_obj = keep(add_mi, "List.Add MethodInfo");
                    auto* obj_sys_type = keep(m.ManagedType("System", "Object"), "System.Object type");
                    auto* invoke_args = keep(arrays.Create(obj_sys_type, 1), "List.Add args");
                    const auto cap_ctor =
                        m.Resolve(custom_rp, "CapsuleOcclusion/CapsuleTransform", ".ctor", "System.Void", {});
                    for (const auto& entry : co.capsules) {
                        void* btr = find_transform(entry.bone_path);
                        if (!btr)
                            continue;
                        auto* item = keep(m.AllocateObject(custom_rp, "CapsuleOcclusion/CapsuleTransform"),
                                          "allocate CapsuleTransform");
                        require(native::CallVoid(cap_ctor, item), "construct CapsuleTransform");
                        set_ref_field(custom_rp, "CapsuleOcclusion/CapsuleTransform", item, "boneTrans", btr);
                        write_value_field(custom_rp, "CapsuleOcclusion/CapsuleTransform", item, "center", &entry.center,
                                          sizeof(entry.center));
                        write_value_field(custom_rp, "CapsuleOcclusion/CapsuleTransform", item, "direction",
                                          &entry.direction, sizeof(entry.direction));
                        write_value_field(custom_rp, "CapsuleOcclusion/CapsuleTransform", item, "length", &entry.length,
                                          sizeof(entry.length));
                        write_value_field(custom_rp, "CapsuleOcclusion/CapsuleTransform", item, "radius", &entry.radius,
                                          sizeof(entry.radius));
                        write_value_field(custom_rp, "CapsuleOcclusion/CapsuleTransform", item, "radiusZ",
                                          &entry.radius_z, sizeof(entry.radius_z));
                        require(arrays.Set(invoke_args, item, 0), "stage CapsuleTransform arg");
                        ObjectResult ignored;
                        ignored.call = native::Call(method_invoke, &ignored.object, add_mi_obj, list_obj, invoke_args);
                        require(ignored.call, "add CapsuleTransform");
                    }
                    set_ref_field(custom_rp, "CapsuleOcclusion", occ, "capsulesList", list_obj);
                }
            } catch (const std::exception& e) {
                result.warnings.push_back(std::string("CapsuleOcclusion: ") + e.what());
            }
        }

        // 9. Optional EmoEyeCtrl (eye-lookat / blink controller attached on face root or art root).
        if (input.emo_eye) {
            try {
                const auto& ee = *input.emo_eye;
                void* host_go = art_go;
                if (!input.face_animator_path.empty()) {
                    if (auto it = game_objects.find(input.face_animator_path); it != game_objects.end())
                        host_go = it->second;
                }
                auto* ec = add_component(host_go, client, "EmoEyeCtrl");
                const auto bind_tr = [&](const char* fname, const std::string& path) {
                    if (!path.empty()) {
                        if (void* tr = find_transform(path))
                            set_ref_field(client, "EmoEyeCtrl", ec, fname, tr);
                    }
                };
                bind_tr("EyeLookAtOrigin", ee.origin_path);
                bind_tr("LeftEye", ee.left_eye_path);
                bind_tr("RightEye", ee.right_eye_path);
                bind_tr("LeftEyeEnd", ee.left_eye_end_path);
                bind_tr("RightEyeEnd", ee.right_eye_end_path);
                bind_tr("LeftEyeEnd01", ee.left_eye_end01_path);
                bind_tr("RightEyeEnd01", ee.right_eye_end01_path);
                write_value_field(client, "EmoEyeCtrl", ec, "EyeLookAtStopTime", &ee.stop_time, sizeof(ee.stop_time));
                write_value_field(client, "EmoEyeCtrl", ec, "BlinkEyeXRot", &ee.blink_eye_x_rot,
                                  sizeof(ee.blink_eye_x_rot));
                const unsigned char use_rz = ee.use_rot_z ? 1 : 0;
                write_value_field(client, "EmoEyeCtrl", ec, "UseRotZ", &use_rz, sizeof(use_rz));
                const UnityVec2 rx{ee.axis_x_range[0], ee.axis_x_range[1]};
                const UnityVec2 ry{ee.axis_y_range[0], ee.axis_y_range[1]};
                const UnityVec2 spd{ee.speed[0], ee.speed[1]};
                const UnityVec2 fwd{ee.forward_range[0], ee.forward_range[1]};
                write_value_field(client, "EmoEyeCtrl", ec, "EyeLookAtAxisXRange", &rx, sizeof(rx));
                write_value_field(client, "EmoEyeCtrl", ec, "EyeLookAtAxisYRange", &ry, sizeof(ry));
                write_value_field(client, "EmoEyeCtrl", ec, "EyeLookAtSpeed", &spd, sizeof(spd));
                write_value_field(client, "EmoEyeCtrl", ec, "EyeLookAtForwardRange", &fwd, sizeof(fwd));
            } catch (const std::exception& e) {
                result.warnings.push_back(std::string("EmoEyeCtrl: ") + e.what());
            }
        }

        // Keep compiler happy about comp_go if unused later.
        (void)comp_go;
        (void)keep_ptr;

        result.art = art_go;
        result.complete = true;
        return result;
    } catch (const std::exception& e) {
        result.error = e.what();
        result.art = nullptr;
        result.renderers.clear();
        result.complete = false;
        if (lease.owned)
            lease.owned->CloseAll();
        if (lease.avatar_bundle)
            lease.avatar_bundle->Close();
        lease.art = nullptr;
        lease.art_id = 0;
        return result;
    }
}

} // namespace hksr::api::detail
