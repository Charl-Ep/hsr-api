#include <hksr/unity/LocalAssetBundle.hpp>
#include "ActorExpressionProfileNative.hpp"
#include "ActorExpressionProfilePort.hpp"
#include "../../adapters/animation/ExpressionProfileBindings.hpp"
#include <hksr/managed/ManagedArrays.hpp>
#include <hksr/managed/ManagedRoots.hpp>
#include <hksr/native/Invocation.hpp>
#include <hksr/native/MetadataReader.hpp>
#include <hksr/unity/AssetLeases.hpp>
#include <hksr/unity/ComponentConfig.hpp>
#include <hksr/unity/OwnedUnityObjects.hpp>
#include <hksr/unity/SceneObjects.hpp>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>

namespace hksr::api::detail {
namespace {
void Require(CallResult result, const char *step) {
    if (!result.returned)
        throw std::runtime_error(std::string(step) + " exception=" + std::to_string(result.exception));
}
template <class T> T Read(void *object, std::size_t offset) {
    T value{};
    if (!object ||
        !native::CopyMemoryChecked(&value, static_cast<const char *>(object) + offset, sizeof(value)))
        throw std::runtime_error("expression field unreadable");
    return value;
}
struct Held {
    ManagedRoots roots;
    std::vector<ManagedRootId> ids;
    std::set<void *> objects;
    explicit Held(ReferenceMethods refs) : roots(refs) {}
    void *Keep(void *object) {
        if (!object || objects.count(object))
            return object;
        ids.push_back(0);
        auto id = roots.Keep(object);
        ids.back() = id;
        if (!roots.Status(id).ready)
            throw std::runtime_error("expression reference retention failed");
        objects.insert(object);
        return object;
    }
    void *Keep(ObjectResult result, const char *step) {
        Require(result.call, step);
        return Keep(result.object);
    }
    bool Close() {
        bool complete = true;
        for (auto &id : ids)
            if (id) {
                if (roots.Release(id).complete) {
                    roots.Forget(id);
                    id = 0;
                } else
                    complete = false;
            }
        return complete;
    }
};
struct Scope {
    ExpressionProfileBinding binding;
    Held held;
    void *entity = nullptr, *emotion = nullptr, *graph = nullptr;
    void *face = nullptr;
    std::unique_ptr<ActorEmotionSetup> setup;
    bool sealed = false, native_ended = false, ready_verified = false, assembled = false;
    explicit Scope(ReferenceMethods refs) : held(refs) {}
};
struct NativeState {
    std::shared_ptr<RuntimeMetadata> metadata;
    ReferenceMethods references;
    UnityLifetimeMethods lifetime;
    std::optional<ExpressionProfileBindings> bindings_storage;
    std::optional<CustomFullEmotionBindings> custom_bindings;
    EntityAccess entities;
    ManagedArrays arrays;
    ComponentConfig config;
    SceneObjects scene;
    Held held;
    AssetLeases leases;
    std::vector<AssetLeaseId> asset_ids;
    std::map<std::string, void *> poses;
    std::map<std::string, void *> custom_clips;
    std::map<std::string, std::array<std::vector<std::string>, 3>> pose_keys;
    std::vector<std::string> names;
    std::map<int, std::string> clip_names;
    void *configuration = nullptr, *graph_type = nullptr, *animator_type = nullptr, *renderer_type = nullptr,
         *model_type = nullptr, *emotion_type = nullptr;
    std::unique_ptr<Scope> active;
    std::vector<std::unique_ptr<Scope>> retiring;
    std::map<void *, std::unique_ptr<Scope>> staged;
    std::optional<ExternalExpressionGraph> external;
    std::optional<ExternalExpressionBindings> external_calls;
    std::unique_ptr<LocalAssetBundle> bundle;
    std::vector<std::unique_ptr<LocalAssetBundle>> clip_bundles;
    std::unique_ptr<OwnedUnityObjects> owned_masks;
    std::map<std::string, void *> synthetic_static_inputs;
    std::array<void *, 3> synthetic_tracks = {nullptr, nullptr, nullptr};
    bool synthetic_graph_mode = false;
    std::map<std::string, std::pair<void *, Method>> graph_fields;
    bool custom_full_mode = false;
    bool prepared = false, closing = false;
    NativeState(std::shared_ptr<RuntimeMetadata> m, ReferenceMethods refs, EntityAccessMethods e,
                UnityLifetimeMethods life)
        : metadata(std::move(m)), references(refs), lifetime(life), entities(e),
          arrays(ResolveArrayMethods(*metadata)), config(ResolveComponentConfigMethods(*metadata)),
          scene(ResolveSceneObjectMethods(*metadata)), held(refs), leases(refs) {}
    const ExpressionProfileBindings &GraphBindings() const {
        if (!bindings_storage)
            throw std::runtime_error("expression graph bindings unavailable");
        return *bindings_storage;
    }
    void *Type(RuntimeType type) {
        auto *result = held.Keep(metadata->ManagedType(type), "expression System.Type");
        if (!result)
            throw std::runtime_error("expression type missing");
        return result;
    }
    void *Asset(const std::string &path, RuntimeType type) {
        auto *key = held.Keep(metadata->NewStringUtf8(path.c_str()), "expression asset path");
        if (!key)
            throw std::runtime_error("expression asset path allocation failed");
        asset_ids.push_back(0);
        auto id = leases.Acquire(key, Type(type), false);
        asset_ids.back() = id;
        if (!leases.Status(id).ready || !leases.Object(id))
            throw std::runtime_error("expression asset lease unavailable: " + path);
        return leases.Object(id);
    }
    template <class... A> void *Object(Held &scope, Method method, const char *step, A... args) {
        ObjectResult result;
        result.call = native::Call(method, &result.object, args...);
        return scope.Keep(result, step);
    }
    void *String(Held &scope, const std::string &text) {
        return scope.Keep(metadata->NewStringUtf8(text.c_str()), "expression string");
    }
    void *BundleAsset(const std::string &address) {
        const auto &bindings = GraphBindings();
        bundle = std::make_unique<LocalAssetBundle>(metadata, references, lifetime);
        auto* graph = held.Keep(bundle->Load(external->bundle_file, address, Type(bindings.config_type)),
                                "load external expression graph");
        if (!graph)
            throw std::runtime_error("external expression graph unavailable");
        return graph;
    }
    void WriteGraph(void *graph, const char *name, void *input) {
        const auto &bindings = GraphBindings();
        auto it = graph_fields.find(name);
        if (it == graph_fields.end()) {
            auto *type = Type(bindings.graph_type);
            auto *key = String(held, name);
            auto *field = Object(held, external_calls->find_field, "get external expression field", type, key,
                                 external_calls->field_lookup_flags);
            if (!field)
                throw std::runtime_error(std::string("external expression field absent: ") + name);
            const auto setter = ResolveExpressionFieldSetter(*metadata, field);
            it = graph_fields.emplace(name, std::make_pair(field, setter)).first;
        }
        void *none = nullptr;
        Require(native::CallVoid(it->second.second, it->second.first, graph, input, 0, none, none),
                "write external expression field");
    }
    void PrepareArt(void *art) {
        if (custom_full_mode || !external || staged.count(art))
            return;
        const auto &bindings = GraphBindings();
        const auto &calls = *external_calls;
        auto &scope = *staged.emplace(art, std::make_unique<Scope>(references)).first->second;
        scope.binding.private_art = scope.held.Keep(art);
        auto *root = scope.held.Keep(scene.Transform(art), "external expression Art root");
        HierarchyAccess hierarchy(ResolveHierarchyMethods(*metadata));
        const auto component = [&](const std::string &path, void *type) {
            auto *key = String(scope.held, path);
            auto *tr = scope.held.Keep(hierarchy.Find(root, key), "find external expression binding path");
            if (!tr)
                throw std::runtime_error("external expression binding path absent: " + path);
            auto *go = Object(scope.held, calls.game_object, "expression binding GameObject", tr);
            auto *result = Object(scope.held, calls.get_component, "expression binding component", go, type);
            if (!result)
                throw std::runtime_error("external expression binding component absent: " + path);
            return result;
        };
        auto *animator = component(external->animator_path, animator_type);
        auto *animator_go = Object(scope.held, calls.game_object, "expression animator GameObject", animator);
        scope.face = component(external->face_path, renderer_type);
        void *mask = external->mask_path.empty() ? nullptr : component(external->mask_path, renderer_type);
        auto *existing_on_animator =
            Object(scope.held, calls.get_component, "check existing face graph on animator host", animator_go, graph_type);
        void *host = nullptr;
        bool created_host = false;
        if (!existing_on_animator) {
            // Mount MonoEmoPlayableGraph directly on the facial Animator host (e.g. joint_skin_GRP),
            // matching official prefabs so GetComponent<EmoEyeCtrl>() resolves and no dummy Animator is created.
            host = animator_go;
            Require(native::CallVoid(calls.activate, host, false), "hold facial expression host inactive");
        } else {
            auto *unity_name = String(scope.held, "Expression");
            host = scope.held.Keep(metadata->AllocateObject(calls.game_object_type), "expression host allocation");
            if (!host)
                throw std::runtime_error("expression host allocation null");
            created_host = true;
            try {
                Require(native::CallVoid(calls.ctor, host, unity_name), "create external expression host");
                Require(native::CallVoid(calls.activate, host, false), "hold expression host inactive");
                auto *host_transform = scope.held.Keep(scene.Transform(host), "external expression host transform");
                Require(native::CallVoid(calls.parent, host_transform, root, false), "attach external expression host");
            } catch (...) {
                native::CallVoid(calls.destroy, host);
                throw;
            }
        }
        try {
            scope.graph = Object(scope.held, calls.add_component, "assemble external expression graph", host, graph_type);
            if (!scope.graph)
                throw std::runtime_error("external expression graph creation returned null");
            WriteGraph(scope.graph, calls.animator_field_name, animator);
            if (synthetic_graph_mode) {
                for (const auto &field : bindings.static_inputs)
                    WriteGraph(scope.graph, field.name, synthetic_static_inputs.at(field.name));
                for (std::size_t i = 0; i < 3; ++i)
                    WriteGraph(scope.graph, bindings.tracks[i].name, synthetic_tracks[i]);
            } else {
                for (const auto &field : bindings.static_inputs)
                    WriteGraph(scope.graph, field.name, Read<void *>(configuration, field.config));
                for (const auto &field : bindings.tracks)
                    WriteGraph(scope.graph, field.name, Read<void *>(configuration, field.config));
            }
            Require(native::CallVoid(calls.face, scope.graph, scope.face), "bind the external expression renderer");
            if (mask)
                Require(native::CallVoid(calls.mask, scope.graph, mask), "bind the external expression mask renderer");
            Require(native::CallVoid(bindings.emotion.always_evaluate, scope.graph, true), "enable expression evaluation");
            auto *previous = scope.held.Keep(scene.Components(art, graph_type, true), "find existing face graphs");
            for (auto *existing : Values(previous, scope.held))
                if (existing && existing != scope.graph && Read<void *>(existing, bindings.graph_animator) == animator)
                    Require(native::CallVoid(calls.enabled, existing, false), "disable the inherited face graph");
            Require(native::CallVoid(calls.activate, host, true), "arm external expression graph activation");
        } catch (...) {
            if (created_host)
                native::CallVoid(calls.destroy, host);
            else {
                if (scope.graph) {
                    native::CallVoid(calls.enabled, scope.graph, false);
                    native::CallVoid(calls.destroy, scope.graph);
                }
                native::CallVoid(calls.activate, host, true);
            }
            throw;
        }
        scope.assembled = true;
    }
    std::string Text(void *object, Held &roots) {
        if (!object)
            throw std::runtime_error("expression text null");
        roots.Keep(object);
        auto text = config.ReadText(object);
        Require(text.read, "expression text read");
        if (!text.error.empty())
            throw std::runtime_error(text.error);
        return text.utf8;
    }
    std::vector<void *> Values(void *array, Held &roots) {
        if (!array)
            throw std::runtime_error("expression array null");
        roots.Keep(array);
        const auto length = arrays.Length(array);
        Require(length.read, "expression array length");
        if (length.value < 0)
            throw std::runtime_error("expression array length negative");
        std::vector<void *> out;
        for (int i = 0; i < length.value; ++i)
            out.push_back(roots.Keep(arrays.Get(array, i), "expression array element"));
        return out;
    }
    int Identity(void *object) {
        const auto id = config.InstanceId(object);
        Require(id.read, "expression Unity identity");
        return id.value;
    }
    bool Equal(void *a, void *b) {
        return (!a || !b) ? a == b : Identity(a) == Identity(b);
    }
    std::string ClipName(void *clip, Held &roots) {
        if (!clip)
            throw std::runtime_error("expression library clip null");
        const int id = Identity(clip);
        const auto found = clip_names.find(id);
        if (found != clip_names.end())
            return found->second;
        auto *name = roots.Keep(scene.Name(clip), "expression clip name");
        auto text = Text(name, roots);
        if (text.empty())
            throw std::runtime_error("expression library clip name empty");
        clip_names.emplace(id, text);
        return text;
    }
    std::array<std::vector<std::string>, 3> ReadPose(void *record, Held &roots) {
        const auto &bindings = GraphBindings();
        if (!record)
            throw std::runtime_error("expression data record null");
        roots.Keep(record);
        std::array<std::vector<std::string>, 3> out;
        for (std::size_t i = 0; i < 3; ++i)
            for (auto *pose : Values(Read<void *>(record, bindings.tracks[i].record), roots)) {
                if (!pose)
                    throw std::runtime_error("expression pose entry null");
                auto name = Text(Read<void *>(pose, bindings.pose_clip), roots);
                float left = Read<float>(pose, bindings.pose_left),
                      right = Read<float>(pose, bindings.pose_right);
                if (name.empty() || !std::isfinite(left) || !std::isfinite(right) || left < 0 || left > 1 ||
                    right < 0 || right > 1)
                    throw std::runtime_error("expression native pose fields invalid");
                out[i].push_back(std::move(name));
            }
        return out;
    }
    void AddRecord(void *record, const std::string &expected = {}) {
        const auto &bindings = GraphBindings();
        held.Keep(record);
        auto id = Text(Read<void *>(record, bindings.record_name), held);
        if (id.empty() || (!expected.empty() && id != expected) || poses.count(id))
            throw std::runtime_error("expression record id differs/duplicate");
        pose_keys.emplace(id, ReadPose(record, held));
        poses.emplace(id, record);
        names.push_back(id);
    }
    std::vector<std::string> Prepare(const ActorExpressionProfileInput &input) {
        if (prepared || closing)
            throw std::runtime_error("expression resource owner is single-use");
        prepared = true;
        if (!input.custom_full_poses.empty()) {
            custom_full_mode = true;
            custom_bindings = ResolveCustomFullEmotionBindings(*metadata);
            model_type = Type(custom_bindings->model_type);
            emotion_type = Type(custom_bindings->emotion_type);
            for (const auto &pose : input.custom_full_poses) {
                auto *clip_str = String(held, pose.clip_path);
                if (!clip_str)
                    throw std::runtime_error("custom full emotion clip path allocation failed");
                custom_clips.emplace(pose.id, clip_str);
                names.push_back(pose.id);
            }
            return names;
        }
        bindings_storage = ResolveExpressionProfileBindings(*metadata);
        const auto &bindings = GraphBindings();
        graph_type = Type(bindings.graph_type);
        animator_type = Type(bindings.animator_type);
        renderer_type = Type(bindings.renderer_type);
        model_type = Type(bindings.model_type);
        emotion_type = Type(bindings.emotion_type);
        external = input.external_graph;
        if (external)
            external_calls = ResolveExternalExpressionBindings(*metadata, bindings.graph_type);
        if (external && !external->clip_bundles.empty()) {
            synthetic_graph_mode = true;
            const auto &calls = *external_calls;
            if (!calls.mask_ctor.code || !calls.mask_set_count.code || !calls.mask_set_path.code ||
                !calls.mask_set_active.code)
                throw std::runtime_error("AvatarMask construction bindings unavailable");
            auto *clip_managed_type = Type(calls.clip_type);
            std::map<std::string, void *> by_name;
            std::vector<std::string> ordered_names;
            for (const auto &src : external->clip_bundles) {
                auto b = std::make_unique<LocalAssetBundle>(metadata, references, lifetime);
                auto *loaded = held.Keep(b->LoadAll(src.bundle_file, src.bundle_offset, clip_managed_type),
                                         "load expression clip bundle");
                clip_bundles.push_back(std::move(b));
                if (!loaded)
                    throw std::runtime_error("expression clip bundle returned null: " + src.bundle_file);
                for (auto *clip : Values(loaded, held)) {
                    if (!clip)
                        continue;
                    const std::string cname = ClipName(clip, held);
                    if (!by_name.count(cname))
                        ordered_names.push_back(cname);
                    by_name[cname] = clip;
                }
            }
            const auto require_clip = [&](const std::string &cname, const char *role) -> void * {
                auto it = by_name.find(cname);
                if (it == by_name.end() || !it->second)
                    throw std::runtime_error(std::string("expression clip missing for ") + role + ": " + cname);
                return it->second;
            };
            synthetic_static_inputs["BrowDefaultClip"] = require_clip(external->defaults.brow, "BrowDefaultClip");
            synthetic_static_inputs["EyeDefaultClip"] = require_clip(external->defaults.eye, "EyeDefaultClip");
            synthetic_static_inputs["MouthDefaultClip"] = require_clip(external->defaults.mouth, "MouthDefaultClip");
            synthetic_static_inputs["EyeCloseClip"] = require_clip(external->defaults.eye_close, "EyeCloseClip");

            owned_masks = std::make_unique<OwnedUnityObjects>(lifetime, references);
            // Unity's AnimationLayerMixerPlayable treats transforms absent from a Generic AvatarMask
            // as active=true by default. Populate every mask with the complete union of facial paths
            // and explicitly mark non-member paths active=false (matching official GraphEmotion masks).
            std::vector<std::string> all_mask_paths;
            {
                std::set<std::string> seen_paths;
                const std::vector<std::string> *all_lists[] = {
                    &external->masks.left_eye, &external->masks.right_eye, &external->masks.eye,
                    &external->masks.left_brow, &external->masks.right_brow, &external->masks.mouth};
                for (const auto *lst : all_lists) {
                    for (const auto &p : *lst) {
                        if (seen_paths.insert(p).second)
                            all_mask_paths.push_back(p);
                    }
                }
            }
            const auto build_mask = [&](const char *label, const std::vector<std::string> &active_paths) -> void * {
                const std::set<std::string> active_set(active_paths.begin(), active_paths.end());
                const auto &mask_paths = all_mask_paths.empty() ? active_paths : all_mask_paths;
                auto *mk = held.Keep(metadata->AllocateObject(calls.mask_type), "allocate expression AvatarMask");
                if (!mk)
                    throw std::runtime_error(std::string("AvatarMask allocation null: ") + label);
                const auto oid = owned_masks->Adopt(mk);
                if (!owned_masks->Status(oid).root.ready)
                    throw std::runtime_error(std::string("AvatarMask ownership retention failed: ") + label);
                Require(native::CallVoid(calls.mask_ctor, mk), "construct expression AvatarMask");
                Require(native::CallVoid(calls.mask_set_count, mk, static_cast<std::int32_t>(mask_paths.size())),
                        "size expression AvatarMask");
                for (std::size_t i = 0; i < mask_paths.size(); ++i) {
                    auto *pstr = String(held, mask_paths[i]);
                    Require(native::CallVoid(calls.mask_set_path, mk, static_cast<std::int32_t>(i), pstr),
                            "set AvatarMask transform path");
                    const bool is_active = active_set.count(mask_paths[i]) != 0;
                    Require(native::CallVoid(calls.mask_set_active, mk, static_cast<std::int32_t>(i), is_active),
                            "set AvatarMask transform active");
                }
                return mk;
            };
            synthetic_static_inputs["LeftEyeMask"] = build_mask("LeftEyeMask", external->masks.left_eye);
            synthetic_static_inputs["RightEyeMask"] = build_mask("RightEyeMask", external->masks.right_eye);
            synthetic_static_inputs["EyeMask"] = build_mask("EyeMask", external->masks.eye);
            synthetic_static_inputs["LeftBrowMask"] = build_mask("LeftBrowMask", external->masks.left_brow);
            synthetic_static_inputs["RightBrowMask"] = build_mask("RightBrowMask", external->masks.right_brow);
            synthetic_static_inputs["MouthMask"] = build_mask("MouthMask", external->masks.mouth);

            const std::vector<std::string> *track_lists[3] = {
                &external->brow_clips, &external->eye_clips, &external->mouth_clips};
            const char *track_labels[3] = {"BrowClips", "EyeClips", "MouthClips"};
            for (std::size_t i = 0; i < 3; ++i) {
                const auto &wanted = track_lists[i]->empty() ? ordered_names : *track_lists[i];
                auto *arr = held.Keep(arrays.Create(clip_managed_type, static_cast<std::int32_t>(wanted.size())),
                                      "create expression clip array");
                for (std::size_t j = 0; j < wanted.size(); ++j)
                    Require(arrays.Set(arr, require_clip(wanted[j], track_labels[i]), static_cast<std::int32_t>(j)),
                            "populate expression clip array");
                synthetic_tracks[i] = arr;
            }
        } else if (!input.graph_asset.empty()) {
            configuration =
                (external && !external->bundle_file.empty()) ? BundleAsset(input.graph_asset)
                                                             : Asset(input.graph_asset, bindings.config_type);
        }
        if (!input.official_talk_asset.empty()) {
            auto *talk = Asset(input.official_talk_asset, bindings.talk_type);
            for (auto *record : Values(Read<void *>(talk, bindings.talk_emotions), held))
                AddRecord(record);
        } else
            for (const auto &pose : input.poses) {
                auto *record =
                    held.Keep(metadata->AllocateObject(bindings.record_type), "expression record allocation");
                if (!record)
                    throw std::runtime_error("expression record allocation null");
                const auto encoded = ExpressionPoseJson(pose);
                auto *json = held.Keep(metadata->NewStringUtf8(encoded.c_str()), "expression record JSON");
                Require(config.Overwrite(json, record), "expression record serialization");
                AddRecord(record, pose.id);
                const std::vector<ExpressionPoseWeight> *expected[] = {&pose.brow, &pose.eye, &pose.mouth};
                for (std::size_t i = 0; i < 3; ++i) {
                    const auto actual = Values(Read<void *>(record, bindings.tracks[i].record), held);
                    if (actual.size() != expected[i]->size())
                        throw std::runtime_error("expression serialized track count differs");
                    for (std::size_t j = 0; j < actual.size(); ++j) {
                        const auto &item = expected[i]->at(j);
                        if (pose_keys.at(pose.id)[i][j] != item.clip ||
                            std::abs(Read<float>(actual[j], bindings.pose_left) - item.left_weight) > 1e-6f ||
                            std::abs(Read<float>(actual[j], bindings.pose_right) - item.right_weight) > 1e-6f)
                            throw std::runtime_error("expression serialized ordered pose differs");
                    }
                }
            }
        return names;
    }
    bool Alive(void *object) {
        const auto alive = UnityObjectAlive(lifetime.alive, object);
        Require(alive.read, "expression Unity lifetime");
        return alive.value;
    }
    void Seal(ModelBindingToken token) {
        if (active && active->binding.model.model == token.model &&
            active->binding.model.generation == token.generation) {
            active->sealed = true;
            active->binding.current = {};
            retiring.push_back(std::move(active));
        }
    }
    bool Current() {
        if (!active || active->sealed || closing || !active->binding.current || !active->binding.current())
            return false;
        if (!Alive(active->binding.private_art))
            return false;
        if (!custom_full_mode && (!active->graph || !Alive(active->graph)))
            return false;
        const Method art_method = custom_full_mode ? custom_bindings->art : GraphBindings().art;
        const Method owner_method = custom_full_mode ? custom_bindings->owner : GraphBindings().owner;
        void *art = nullptr;
        Require(native::Call(art_method, &art, active->binding.model.model), "expression current Art");
        if (art != active->binding.private_art)
            return false;
        void *owner = nullptr;
        Require(native::Call(owner_method, &owner, active->binding.model.model),
                "expression current owner");
        return owner == active->entity;
    }
    void VerifyInputs(Scope &scope) {
        const auto &bindings = GraphBindings();
        if (synthetic_graph_mode) {
            for (const auto &field : bindings.static_inputs)
                if (!Equal(Read<void *>(scope.graph, field.graph), synthetic_static_inputs.at(field.name)))
                    throw std::runtime_error("expression synthetic Graph static input mismatch");
        } else if (configuration) {
            for (const auto &field : bindings.static_inputs)
                if (!Equal(Read<void *>(scope.graph, field.graph), Read<void *>(configuration, field.config)))
                    throw std::runtime_error("expression selected Graph static input mismatch");
        }
        std::array<std::set<std::string>, 3> library;
        for (std::size_t i = 0; i < 3; ++i) {
            void *expected_arr =
                synthetic_graph_mode ? synthetic_tracks[i]
                                     : (configuration ? Read<void *>(configuration, bindings.tracks[i].config) : nullptr);
            if (expected_arr) {
                const auto actual = Values(Read<void *>(scope.graph, bindings.tracks[i].graph), scope.held);
                const auto required = Values(expected_arr, scope.held);
                if (actual.size() != required.size())
                    throw std::runtime_error("expression selected Clip library length mismatch");
                for (std::size_t j = 0; j < actual.size(); ++j) {
                    if (!Equal(actual[j], required[j]))
                        throw std::runtime_error("expression selected Clip asset mismatch");
                    if (!library[i].insert(ClipName(actual[j], scope.held)).second)
                        throw std::runtime_error("expression Clip name ambiguous");
                }
            } else {
                auto *arr = Read<void *>(scope.graph, bindings.tracks[i].graph);
                if (arr)
                    for (auto *clip : Values(arr, scope.held))
                        if (clip)
                            library[i].insert(ClipName(clip, scope.held));
            }
        }
        if (configuration || synthetic_graph_mode) {
            for (const auto &pose : pose_keys)
                for (std::size_t i = 0; i < 3; ++i)
                    for (const auto &key : pose.second[i])
                        if (!library[i].count(key))
                            throw std::runtime_error("expression Clip missing: " + key);
        } else if (library[0].empty() && library[1].empty() && library[2].empty()) {
            throw std::runtime_error("expression prepared Graph has no animation clips");
        }
    }
    bool Contains(void *root, void *type, void *object, Held &roots) {
        auto *list =
            roots.Keep(scene.Components(root, type, true), "expression private component enumeration");
        for (auto *item : Values(list, roots))
            if (item == object)
                return true;
        return false;
    }
    bool Ready() {
        if (!Current())
            return false;
        auto &scope = *active;
        if (custom_full_mode) {
            if (!scope.emotion)
                return false;
            std::int32_t emo_type = 0;
            Require(native::Call(custom_bindings->emotion_type_getter, &emo_type, scope.emotion),
                    "expression emotion mode");
            return emo_type == custom_bindings->animator_layer_type;
        }
        const auto &bindings = GraphBindings();
        if (scope.setup && !scope.setup->State().error.empty())
            return false;
        void *built = nullptr;
        Require(native::Call(bindings.emotion.built_graph, &built, scope.graph), "expression built Graph");
        if (!built)
            return false;
        if (!scope.ready_verified) {
            auto *animator = Read<void *>(scope.graph, bindings.graph_animator);
            if (!animator || !Contains(scope.binding.private_art, animator_type, animator, scope.held))
                throw std::runtime_error("expression dedicated Animator outside private Art");
            // Explicit Graph configs verify an authored Face SMR under the private
            // Art. Native prepared NPC Graphs drive their own face rig directly.
            void *face = scope.face;
            if (!external && (configuration || !scope.binding.use_prepared_graph)) {
                auto *list = scope.held.Keep(scene.Components(scope.binding.private_art, renderer_type, true),
                                             "expression Face discovery");
                for (auto *renderer : Values(list, scope.held)) {
                    auto *name = scope.held.Keep(scene.Name(renderer), "expression renderer name");
                    if (Text(name, scope.held) == bindings.face_renderer_name) {
                        if (face)
                            throw std::runtime_error("expression Face renderer ambiguous");
                        face = renderer;
                    }
                }
                if (!face)
                    throw std::runtime_error("expression Face renderer absent from private Art");
            }
            scope.held.Keep(animator);
            if (face)
                scope.held.Keep(face);
            scope.held.Keep(built);
            scope.ready_verified = true;
        }
        return true;
    }
    bool Bind(ExpressionProfileBinding binding) {
        if (!prepared || closing)
            throw std::runtime_error("expression resources unavailable");
        if (active)
            Seal(active->binding.model);
        if (custom_full_mode) {
            active = std::make_unique<Scope>(references);
            auto &scope = *active;
            scope.binding = std::move(binding);
            scope.held.Keep(scope.binding.model.model);
            scope.held.Keep(scope.binding.private_art);
            if (!scope.binding.current || !scope.binding.current())
                throw std::runtime_error("expression binding stale before discovery");
            Require(native::Call(custom_bindings->owner, &scope.entity, scope.binding.model.model),
                    "expression model owner");
            if (!scope.entity)
                throw std::runtime_error("expression owner null");
            scope.held.Keep(scope.entity);
            auto *model = scope.held.Keep(entities.Component(static_cast<GameEntity *>(scope.entity), model_type),
                                          "expression owner model");
            if (model != scope.binding.model.model)
                throw std::runtime_error("expression owner model differs");
            scope.emotion = scope.held.Keep(entities.Component(static_cast<GameEntity *>(scope.entity), emotion_type),
                                            "expression emotion component");
            if (!scope.emotion)
                throw std::runtime_error("expression component absent");
            return Ready();
        }
        const auto &bindings = GraphBindings();
        if (external) {
            auto staged_graph = staged.find(binding.private_art);
            if (staged_graph == staged.end() || !staged_graph->second->assembled)
                throw std::runtime_error("external expression graph was not assembled for the current Art");
            active = std::move(staged_graph->second);
            staged.erase(staged_graph);
        } else
            active = std::make_unique<Scope>(references);
        auto &scope = *active;
        scope.binding = std::move(binding);
        scope.held.Keep(scope.binding.model.model);
        scope.held.Keep(scope.binding.private_art);
        if (!scope.binding.current || !scope.binding.current())
            throw std::runtime_error("expression binding stale before discovery");
        if (!external && !configuration && !scope.binding.use_prepared_graph)
            throw std::runtime_error("expression binding without graph_asset requires a prepared native Graph");
        Require(native::Call(bindings.owner, &scope.entity, scope.binding.model.model),
                "expression model owner");
        if (!scope.entity)
            throw std::runtime_error("expression owner null");
        scope.held.Keep(scope.entity);
        auto *model = scope.held.Keep(entities.Component(static_cast<GameEntity *>(scope.entity), model_type),
                                      "expression owner model");
        if (model != scope.binding.model.model)
            throw std::runtime_error("expression owner model differs");
        if (!external) {
            auto *list = scope.held.Keep(scene.Components(scope.binding.private_art, graph_type, true),
                                         "expression private Graph enumeration");
            const auto graphs = Values(list, scope.held);
            if (graphs.size() != 1 || !graphs.front())
                throw std::runtime_error("expression needs one private Art Graph");
            scope.graph = graphs.front();
        }
        if (!Current())
            throw std::runtime_error("expression binding stale before setup");
        VerifyInputs(scope);
        if (external || scope.binding.use_prepared_graph)
            return Ready();
        scope.emotion = scope.held.Keep(entities.Component(static_cast<GameEntity *>(scope.entity), emotion_type),
                                        "expression emotion component");
        if (!scope.emotion)
            throw std::runtime_error("expression component absent");
        void *official_graph = nullptr;
        Require(native::Call(bindings.emotion.graph, &official_graph, scope.emotion), "expression emotion Graph");
        if (official_graph != scope.graph)
            throw std::runtime_error("expression Graph does not match the private Art Graph");
        if (!Current())
            throw std::runtime_error("expression binding changed during validation");
        scope.setup = std::make_unique<ActorEmotionSetup>(bindings.emotion, references);
        scope.setup->ApplyConfiguration(scope.emotion, configuration);
        if (!scope.setup->State().error.empty())
            throw std::runtime_error(scope.setup->State().error);
        return Ready();
    }
    CallResult Set(const std::string &id, float duration) {
        if (!Ready())
            throw std::runtime_error("expression binding no longer ready");
        if (custom_full_mode)
            return native::CallVoid(custom_bindings->set_custom, active->entity, custom_clips.at(id), duration, true);
        return native::CallVoid(GraphBindings().set_pose, active->graph, poses.at(id), duration, false);
    }
    CallResult Reset(float duration) {
        if (!Ready())
            throw std::runtime_error("expression binding no longer ready");
        if (custom_full_mode) {
            bool ok = false;
            return native::Call(custom_bindings->reset_full, &ok, active->entity, duration);
        }
        return native::CallVoid(GraphBindings().reset, active->graph, duration);
    }
    void OwnerEnded() {
        closing = true;
        if (active)
            Seal(active->binding.model); // No engine mutation.
    }
    std::size_t Retired() {
        for (auto it = retiring.begin(); it != retiring.end();) {
            auto &scope = **it;
            if (!scope.native_ended) {
                const bool wait_native = ExpressionScopeRequiresNativeDestruction(
                    external.has_value(), configuration != nullptr, scope.setup != nullptr);
                scope.native_ended =
                    !wait_native || (scope.graph ? !Alive(scope.graph) : !Alive(scope.binding.private_art));
            }
            if (scope.native_ended && scope.held.Close())
                it = retiring.erase(it);
            else
                ++it;
        }
        for (auto it = staged.begin(); it != staged.end();) {
            auto &scope = *it->second;
            if (Alive(scope.binding.private_art) || !scope.held.Close())
                ++it;
            else
                it = staged.erase(it);
        }
        return retiring.size() + staged.size();
    }
    bool Close() {
        if (active || !retiring.empty() || !staged.empty())
            return false;
        bool complete = true;
        for (auto &id : asset_ids)
            if (id) {
                if (leases.Release(id).complete) {
                    leases.Forget(id);
                    id = 0;
                } else
                    complete = false;
            }
        if (!complete)
            return false;
        if (owned_masks) {
            for (const auto &state : owned_masks->CloseAll())
                if (!state.complete)
                    return false;
        }
        for (auto it = clip_bundles.begin(); it != clip_bundles.end();) {
            if (!*it || (*it)->Close())
                it = clip_bundles.erase(it);
            else
                ++it;
        }
        if (!clip_bundles.empty())
            return false;
        return (!bundle || bundle->Close()) && held.Close();
    }
};
} // namespace
std::unique_ptr<ActorExpressionProfile>
CreateNativeActorExpressionProfile(std::shared_ptr<RuntimeMetadata> metadata, ReferenceMethods refs,
                                   EntityAccessMethods entities, UnityLifetimeMethods lifetime) {
    auto state = std::make_shared<NativeState>(std::move(metadata), refs, entities, lifetime);
    ExpressionProfilePort p;
    p.prepare = [state](const auto &input) { return state->Prepare(input); };
    p.prepare_art = [state](void *art) { state->PrepareArt(art); };
    p.bind = [state](auto input) { return state->Bind(std::move(input)); };
    p.current = [state] { return state->Current(); };
    p.ready = [state] { return state->Ready(); };
    p.set_pose = [state](const auto &id, float time) { return state->Set(id, time); };
    p.reset = [state](float time) { return state->Reset(time); };
    p.seal = [state](auto token) { state->Seal(token); };
    p.owner_ended = [state] { state->OwnerEnded(); };
    p.observe_retired = [state] { return state->Retired(); };
    p.close = [state] { return state->Close(); };
    return MakeExpressionProfile(std::move(p));
}
} // namespace hksr::api::detail
