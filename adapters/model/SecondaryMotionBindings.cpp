#include "SecondaryMotionBindings.hpp"
#include "../../src/model/SpringCollectHost.hpp"
#include "../../src/model/SpringOutputHost.hpp"
#include "../../src/model/ArtSecondaryMotionPort.hpp"
#include "../../src/managed/ReflectionFieldMethods.hpp"
#include "../../src/model/SecondaryMotionPendingNode.hpp"
#include "SecondaryMotionEncoding.hpp"
#include <algorithm>
#include <cstring>
#include <hksr/managed/ManagedArrays.hpp>
#include <hksr/managed/ManagedLists.hpp>
#include <hksr/native/Invocation.hpp>
#include <hksr/native/MetadataReader.hpp>
#include <hksr/unity/ComponentConfig.hpp>
#include <hksr/unity/SceneObjects.hpp>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <type_traits>
#include <unordered_map>

namespace hksr::api::detail {
namespace {
void Require(bool value, const char *why) {
    if (!value)
        throw std::runtime_error(why);
}

struct NativeBuilder {
    std::shared_ptr<RuntimeMetadata> runtime;
    RuntimeMetadata &m;
    ManagedRoots roots;
    UnityLifetimeMethods lifetime;
    ManagedArrays arrays;
    SceneObjects scene;
    ComponentConfig components;
    HierarchyAccess hierarchy;
    std::vector<ManagedRootId> handles;
    std::string current = "preflight", operation = "resolve";
    struct Field {
        void *object;
        Method get, set;
    };
    std::map<std::string, Field> fields;
    std::map<std::string, void *> nodes, collider_objects, profiles;
    std::set<std::string> authored_bone_paths;
    AuthoredSpringPose authored_bone_rotations;
    std::function<void()> detach_pose;
    std::function<void()> detach_output;
    std::vector<void *> original_bones, original_rows, original_roots, new_bones;
    void *art = nullptr, *art_tr = nullptr, *manager = nullptr, *root_list = nullptr;
    SecondaryMotionPendingNode pending;
    Method ctor, set_parent, set_position, set_rotation, set_scale, active, list_add, list_ctor, row_ctor, game_object,
        add_component, memberwise_clone, reset_data, get_enabled, set_enabled, reset_always_weight;
    RuntimeType list_type, row_type;
    void *row_element = nullptr;
    bool authored_hair = false;
    bool always_enabled = false;
    explicit NativeBuilder(std::shared_ptr<RuntimeMetadata> metadata, ReferenceMethods refs,
                           UnityLifetimeMethods life)
        : runtime(std::move(metadata)), m(*runtime), roots(refs), lifetime(life),
          arrays(ResolveArrayMethods(m)), scene(ResolveSceneObjectMethods(m)),
          components(ResolveComponentConfigMethods(m)), hierarchy(ResolveHierarchyMethods(m)) {}
    ~NativeBuilder() { ClearPostUpdate(); ForgetAuthoredPose(); }
    void *Keep(void *object, bool nullable = false) {
        if (!object) {
            Require(nullable, "secondary motion object absent");
            return nullptr;
        }
        handles.push_back(0);
        const auto id = roots.Keep(object);
        handles.back() = id;
        Require(roots.Status(id).ready, "secondary motion GC retention failed");
        return object;
    }
    void *Keep(ObjectResult value, bool nullable = false) {
        if (!value.call.returned)
            throw std::runtime_error("secondary motion " + current + ": " + operation +
                                     " failed; exception=" + std::to_string(value.call.exception));
        return Keep(value.object, nullable);
    }
    template <class... A> void Call(Method method, A... args) {
        const auto result = native::CallVoid(method, args...);
        if (!result.returned)
            throw std::runtime_error("secondary motion " + current + ": " + operation +
                                     " failed; exception=" + std::to_string(result.exception));
    }
    template <class... A> void *Object(Method method, A... args) {
        ObjectResult result;
        result.call = native::Call(method, &result.object, args...);
        return Keep(result, true);
    }
    void *Text(const std::string &text) { return Keep(m.NewStringUtf8(text.c_str())); }
    Method MethodOf(const char *ns, const char *type, const char *name, const char *result,
                    std::initializer_list<const char *> args = {}, MethodKind kind = MethodKind::Instance) {
        return m.Resolve(ns, type, name, result, args, kind);
    }
    Field &Resolve(const char *ns, const char *type, const char *name, const char *expected) {
        return Resolve(m.FindType(ns, type), name, expected);
    }
    Field &Resolve(RuntimeType owner_type, const char *name, const char *expected) {
        const auto identity = m.TypeName(owner_type);
        const std::string key = identity.name_space + "." + identity.name + "." + name;
        auto prior = fields.find(key);
        if (prior != fields.end())
            return prior->second;
        unsigned matches = 0;
        for (const auto &f : m.ReadFields(owner_type))
            if (f.name == name && (!expected || f.type == expected) && f.flags_observed && !(f.flags & 0x10))
                ++matches;
        if (matches != 1)
            throw std::runtime_error("secondary motion field declaration differs: " + key + " expected " +
                                     (expected ? expected : "an instance field"));
        auto *owner = Keep(m.ManagedType(owner_type));
        auto *field = Object(ResolveReflectionFieldLookup(m), owner, Text(name), 54);
        Require(field != nullptr, "secondary motion FieldInfo absent");
        const auto actual = m.ReadObjectType(field);
        MetadataResolver resolver({actual});
        return fields
            .emplace(key, Field{field,
                                resolver.Resolve(actual.name_space.c_str(), actual.name.c_str(), "GetValue",
                                                 "System.Object", {"System.Object"}),
                                resolver.Resolve(
                                    actual.name_space.c_str(), actual.name.c_str(), "SetValue", "System.Void",
                                    {"System.Object", "System.Object", "System.Reflection.BindingFlags",
                                     "System.Reflection.Binder", "System.Globalization.CultureInfo"})})
            .first->second;
    }
    void *GetRow(void *row, const char *name, const char *type) {
        auto &field = Resolve(row_type, name, type);
        operation = std::string("read spring row ") + name;
        return Object(field.get, field.object, row);
    }
    void SetRow(void *row, const char *name, const char *type, void *value) {
        auto &field = Resolve(row_type, name, type);
        operation = std::string("write spring row ") + name;
        Call(field.set, field.object, row, value, 0, static_cast<void *>(nullptr), static_cast<void *>(nullptr));
    }
    void *Get(void *target, const char *ns, const char *owner, const char *name, const char *type) {
        auto &f = Resolve(ns, owner, name, type);
        operation = std::string("read ") + ns + "." + owner + "." + name;
        return Object(f.get, f.object, target);
    }
    void Set(void *target, const char *ns, const char *owner, const char *name, const char *type,
             void *value) {
        auto &f = Resolve(ns, owner, name, type);
        operation = std::string("write ") + ns + "." + owner + "." + name;
        Call(f.set, f.object, target, value, 0, static_cast<void *>(nullptr), static_cast<void *>(nullptr));
    }
    template <class T> void Data(void *box, const char *name, const char *type, const T &value) {
        static_assert(std::is_same_v<T, float> || std::is_same_v<T, bool>,
                      "only primitive boxed payloads may be copied; references require managed setters");
        unsigned found = 0;
        for (const auto &f : m.ReadObjectFields(box))
            if (f.name == name && f.type == type && f.flags_observed && !(f.flags & 0x10)) {
                ++found;
                Require(native::CopyMemoryChecked(static_cast<char *>(box) + f.offset, &value, sizeof(T)),
                        "secondary motion boxed value write failed");
            }
        Require(found == 1, "secondary motion boxed value layout differs");
    }
    void *Scalar(float value) {
        auto *box = Keep(m.AllocateObject("System", "Single"));
        Data(box, "m_value", "System.Single", value);
        return box;
    }
    void *Boolean(bool value) {
        auto *box = Keep(m.AllocateObject("System", "Boolean"));
        Data(box, "m_value", "System.Boolean", value);
        return box;
    }
    void *Vector(const std::array<float, 3> &value) {
        auto *box = Keep(m.AllocateObject("UnityEngine", "Vector3"));
        const char *names[] = {"x", "y", "z"};
        for (std::size_t i = 0; i < 3; ++i)
            Data(box, names[i], "System.Single", value[i]);
        return box;
    }
    int Integer(void *box) {
        int value = 0;
        Require(native::Call(MethodOf("System", "Convert", "ToInt32", "System.Int32", {"System.Object"},
                                      MethodKind::Static),
                             &value, box)
                    .returned,
                "secondary motion enum read failed");
        return value;
    }
    void *Enum(Field &field, int value) {
        const auto actual = m.ReadObjectType(field.object);
        MetadataResolver resolver({actual});
        auto *type = Object(resolver.Resolve(actual.name_space.c_str(), actual.name.c_str(), "get_FieldType",
                                             "System.Type", {}),
                            field.object);
        Require(type != nullptr, "secondary motion enum type absent");
        return Object(MethodOf("System", "Enum", "ToObject", "System.Object", {"System.Type", "System.Int32"},
                               MethodKind::Static),
                      type, value);
    }
    std::vector<void *> Values(void *array) {
        std::vector<void *> out;
        if (!array)
            return out;
        const auto length = arrays.Length(array);
        Require(length.read.returned && length.value >= 0, "secondary motion array length failed");
        for (int i = 0; i < length.value; ++i)
            out.push_back(Keep(arrays.Get(array, i), true));
        return out;
    }
    void *Array(const char *ns, const char *type, const std::vector<void *> &values) {
        return Array(Keep(m.ManagedType(ns, type)), values);
    }
    void *Array(void *element, const std::vector<void *> &values) {
        Require(values.size() <= static_cast<std::size_t>((std::numeric_limits<int>::max)()),
                "secondary motion array too large");
        auto *array = Keep(arrays.Create(element, static_cast<int>(values.size())));
        for (std::size_t i = 0; i < values.size(); ++i)
            Require(arrays.Set(array, values[i], static_cast<int>(i)).returned,
                    "secondary motion array assignment failed");
        return array;
    }
    std::vector<void *> Components(void *go, const char *ns, const char *type) {
        return Values(Keep(scene.Components(go, Keep(m.ManagedType(ns, type)), true)));
    }
    void *Find(const std::string &path, bool nullable = false) {
        auto prior = nodes.find(path);
        if (prior != nodes.end())
            return prior->second;
        return Keep(hierarchy.Find(art_tr, Text(path)), nullable);
    }
    bool Inside(void *transform) {
        std::set<void *> visited;
        while (transform && visited.insert(transform).second) {
            if (transform == art_tr)
                return true;
            transform = Keep(components.Parent(transform), true);
        }
        return false;
    }
    bool Named(void *tr, const std::string &requested) {
        if (requested.find('/') != requested.npos)
            return Find(requested, true) == tr;
        const auto text = components.ReadText(Keep(scene.Name(tr)));
        Require(text.read.returned, "secondary motion reference root name unread");
        return text.utf8 == requested;
    }
    static constexpr const char *tag_type = "UnityChan.SpringManager.BoneTag";
    static int Tag(SecondaryMotionTag tag) { return tag == SecondaryMotionTag::Hair ? 3 : 1; }
    void Inspect(void *input_art, const ArtSecondaryMotionInput &input) {
        authored_hair = std::any_of(input.bones.begin(), input.bones.end(), [](const auto& bone) {
            return bone.tag == SecondaryMotionTag::Hair;
        });
        art = Keep(input_art);
        art_tr = Keep(scene.Transform(art));
        active = MethodOf("UnityEngine", "GameObject", "get_activeInHierarchy", "System.Boolean");
        bool is_active = true;
        Require(native::Call(active, &is_active, art).returned && !is_active,
                "secondary motion requires inactive private Art before Supply");
        auto managers = Components(art, "UnityChan", "SpringManager");
        const bool authored_rows = std::any_of(input.chains.begin(), input.chains.end(),
                                              [](const auto& chain) { return chain.reference_root.empty(); });
        const bool replace_existing =
            !input.chains.empty() &&
            std::all_of(input.chains.begin(), input.chains.end(),
                        [](const auto& chain) { return chain.reference_root.empty(); }) &&
            std::none_of(input.colliders.begin(), input.colliders.end(),
                         [](const auto& collider) { return !collider.existing_anchor.empty(); });
        const bool fresh_manager = managers.empty() && authored_rows;
        const bool retain_existing = !fresh_manager && !replace_existing;
        if (fresh_manager) {
            const auto add = MethodOf("UnityEngine", "GameObject", "AddComponent", "UnityEngine.Component",
                                      {"System.Type"});
            manager = Keep(Object(add, art, Keep(m.ManagedType("UnityChan", "SpringManager"))));
        } else {
            Require(managers.size() == 1 && managers.front(), "private Art SpringManager is not unique");
            manager = managers.front();
        }
        auto *manager_tr = Keep(components.Transform(manager));
        Require(Keep(components.Parent(manager_tr), true) != nullptr,
                "SpringManager actual parent is absent");
        Require(Get(manager, "UnityChan", "SpringManager", "GDDBNMMBBMC", "DJDBDBIIBNM") == nullptr,
                "secondary motion task already initialized; arrays cannot be changed");
        if (retain_existing)
            original_bones =
                Values(Get(manager, "UnityChan", "SpringManager", "springBones", "UnityChan.SpringBone[]"));
        auto &table = Resolve("UnityChan", "SpringManager", "TableList", nullptr);
        const auto field_info = m.ObjectType(table.object);
        auto *table_type = Object(m.Resolve(field_info, "get_FieldType", "System.Type", {}), table.object);
        Require(table_type != nullptr, "secondary motion table field type absent");
        row_element = Object(m.Resolve(m.ObjectType(table_type), "GetElementType", "System.Type", {}), table_type);
        Require(row_element != nullptr, "secondary motion table row type absent");
        if (retain_existing)
            original_rows = Values(Object(table.get, table.object, manager));
        const auto first_row = std::find_if(original_rows.begin(), original_rows.end(), [](auto *p) { return p != nullptr; });
        if (authored_rows) {
            const auto activate = MethodOf("System", "Activator", "CreateInstance", "System.Object",
                                           {"System.Type"}, MethodKind::Static);
            auto* row = Keep(Object(activate, row_element));
            row_type = m.ObjectType(row);
            row_ctor = m.Resolve(row_type, ".ctor", "System.Void", {});
        } else {
            Require(first_row != original_rows.end(), "secondary motion table has no reference profile");
            row_type = m.ObjectType(*first_row);
        }
        if (retain_existing)
            root_list = Get(manager, "UnityChan", "SpringManager", "rootTransforms",
                            "System.Collections.Generic.List<UnityEngine.Transform>");
        RuntimeField list_field;
        for (const auto &f : m.ObserveFields(m.FindType("UnityChan", "SpringManager")).fields)
            if (f.error.empty() && f.declaration.name == "rootTransforms")
                list_field = f.field;
        Require(static_cast<bool>(list_field), "SpringManager root list type absent");
        list_type = m.FieldType(list_field);
        list_add = m.Resolve(list_type, "Add", "System.Void", {"UnityEngine.Transform"});
        list_ctor = m.Resolve(list_type, ".ctor", "System.Void", {});
        ManagedReferenceList list(ResolveReferenceListHierarchy(m, list_type, "UnityEngine.Transform"));
        if (root_list) {
            const auto count = list.Count(root_list);
            Require(count.read.returned && count.value >= 0, "SpringManager root list unread");
            for (int i = 0; i < count.value; ++i)
                original_roots.push_back(Keep(list.Item(root_list, i), true));
        }
        if (original_roots.empty() && !original_bones.empty()) {
            std::set<void *> registered;
            for (auto *b : original_bones)
                if (b)
                    registered.insert(Keep(components.Transform(b)));
            for (auto *row : original_rows)
                if (row)
                    for (auto *root :
                         Values(GetRow(row, "rootArray", "UnityEngine.Transform[]")))
                        if (root && registered.count(root) && Inside(root) &&
                            std::find(original_roots.begin(), original_roots.end(), root) ==
                                original_roots.end())
                            original_roots.push_back(root);
        }
        for (const auto &c : input.chains) {
            if (c.reference_root.empty())
                continue;
            void *match = nullptr;
            for (auto *row : original_rows)
                if (row) {
                    bool matches = false;
                    for (auto *root :
                         Values(GetRow(row, "rootArray", "UnityEngine.Transform[]")))
                        if (root && Named(root, c.reference_root))
                            matches = true;
                    if (matches) {
                        Require(!match, "secondary motion reference profile is ambiguous");
                        match = row;
                    }
                }
            Require(match != nullptr, "secondary motion reference profile absent");
            profiles.emplace(c.id, match);
        }
        for (const auto &n : input.nodes) {
            Require(Find(n.path, true) == nullptr,
                    "secondary motion node would overwrite an existing transform");
            bool authored_parent = false;
            for (const auto &p : input.nodes)
                if (p.path == n.parent)
                    authored_parent = true;
            if (!authored_parent)
                Require(Find(n.parent, true) != nullptr, "secondary motion official parent absent");
        }
        for (const auto &c : input.colliders)
            if (!c.existing_anchor.empty()) {
                auto *anchor = Find(c.existing_anchor);
                auto *go = Keep(
                    Object(MethodOf("UnityEngine", "Component", "get_gameObject", "UnityEngine.GameObject"),
                           anchor));
                auto found = Components(go, "UnityChan", "SpringCollider");
                // ComponentsInChildren includes descendants; consume only the actual anchor.
                void *chosen = nullptr;
                for (auto *collider : found)
                    if (collider && Keep(components.Transform(collider)) == anchor) {
                        Require(!chosen, "secondary motion existing collider anchor is ambiguous");
                        chosen = collider;
                    }
                Require(chosen, "secondary motion existing collider anchor has no component");
                collider_objects.emplace(c.id, chosen);
            }
        ctor = MethodOf("UnityEngine", "GameObject", ".ctor", "System.Void", {"System.String"});
        set_parent = MethodOf("UnityEngine", "Transform", "SetParent", "System.Void",
                              {"UnityEngine.Transform", "System.Boolean"});
        set_position =
            MethodOf("UnityEngine", "Transform", "set_localPosition", "System.Void", {"UnityEngine.Vector3"});
        set_rotation = MethodOf("UnityEngine", "Transform", "set_localRotation", "System.Void",
                                {"UnityEngine.Quaternion"});
        set_scale =
            MethodOf("UnityEngine", "Transform", "set_localScale", "System.Void", {"UnityEngine.Vector3"});
        game_object = MethodOf("UnityEngine", "Component", "get_gameObject", "UnityEngine.GameObject");
        add_component =
            MethodOf("UnityEngine", "GameObject", "AddComponent", "UnityEngine.Component", {"System.Type"});
        memberwise_clone = MethodOf("System", "Object", "MemberwiseClone", "System.Object");
        // Resolve every field consumed by new bones before creating native nodes.
        for (const auto *name :
             {"radius", "rootOffsetBlend", "stiffnessForce", "dragForce", "dynamicRatio", "threshold"})
            Resolve("UnityChan", "SpringBone", name, "System.Single");
        for (const auto *name : {"boneAxis", "springForce"})
            Resolve("UnityChan", "SpringBone", name, "UnityEngine.Vector3");
        Resolve("UnityChan", "SpringBone", "child", "UnityEngine.Transform");
        Resolve("UnityChan", "SpringBone", "boneTag", tag_type);
        Resolve("UnityChan", "SpringBone", "customChildPosEnable", "System.Boolean");
        Resolve("UnityChan", "SpringBone", "isUseEachBoneForceSettings", "System.Boolean");
        Resolve("UnityChan", "SpringBone", "colliders", "UnityChan.SpringCollider[]");
        Resolve(row_type, "boneTag", tag_type);
        for (const auto *name : {"rootOffsetBlend", "dynamicRatio", "stiffnessForce", "dragForce"})
            Resolve(row_type, name, "System.Single");
        for (const auto &c : input.colliders)
            if (!c.node.empty()) {
                Resolve("UnityChan", "SpringCollider", "type", "UnityChan.SpringColliderType");
                Resolve("UnityChan", "SpringCollider", "radius", "System.Single");
                Resolve("UnityChan", "SpringCollider", "height", "System.Single");
                Resolve("UnityChan", "SpringCollider", "offset", "UnityEngine.Vector3");
                Resolve("UnityChan", "SpringCollider", "rotation", "UnityEngine.Vector3");
            }
        for (const auto &bone : input.bones) {
            authored_bone_paths.insert(bone.node);
            if (const auto profile = profiles.find(bone.chain); profile != profiles.end()) {
                auto *tag = GetRow(profile->second, "boneTag", tag_type);
                Require(tag && Integer(tag) == Tag(bone.tag), "secondary motion reference profile tag differs");
            }
        }
    }
    void Node(const SecondaryMotionNode &n) {
        current = n.path;
        operation = "create node";
        auto *pending_parent = Find(n.parent);
        const auto allocated = m.AllocateObject("UnityEngine", "GameObject");
        Require(allocated.call.returned && allocated.object, "secondary motion node allocation failed");
        pending.Begin(allocated.object);
        Keep(pending.object);
        pending.retained = true;
        Call(ctor, pending.object, Text(n.path.substr(n.path.rfind('/') + 1)));
        auto *tr = Keep(scene.Transform(pending.object));
        const auto parent_result = native::CallVoid(set_parent, tr, pending_parent, false);
        const auto actual = components.Parent(tr);
        if (actual.call.returned && actual.object && Inside(actual.object))
            pending.object = nullptr;
        Require(parent_result.returned && actual.call.returned && actual.object == pending_parent,
                "secondary motion parenting failed or incomplete");
        nodes.emplace(n.path, tr);
        Call(set_position, tr, n.position);
        Call(set_rotation, tr, n.rotation);
        Call(set_scale, tr, n.scale);
        if (authored_bone_paths.count(n.path))
            authored_bone_rotations.emplace(tr, n.rotation);
    }
    void *Add(void *tr, const char *type) {
        auto *go = Object(game_object, tr);
        auto *value = Object(add_component, go, Keep(m.ManagedType("UnityChan", type)));
        Require(value != nullptr, "secondary motion component creation failed");
        return value;
    }
    void Collider(const SecondaryMotionCollider &c) {
        current = c.id;
        if (!c.existing_anchor.empty())
            return;
        auto *collider = Add(Find(c.node), "SpringCollider");
        auto &type = Resolve("UnityChan", "SpringCollider", "type", "UnityChan.SpringColliderType");
        Set(collider, "UnityChan", "SpringCollider", "type", "UnityChan.SpringColliderType", Enum(type, 1));
        Set(collider, "UnityChan", "SpringCollider", "radius", "System.Single", Scalar(c.radius));
        Set(collider, "UnityChan", "SpringCollider", "height", "System.Single", Scalar(c.height));
        Set(collider, "UnityChan", "SpringCollider", "offset", "UnityEngine.Vector3", Vector(c.offset));
        Set(collider, "UnityChan", "SpringCollider", "rotation", "UnityEngine.Vector3",
            Vector(c.rotation_degrees));
        collider_objects.emplace(c.id, collider);
    }
    void Bone(const SecondaryMotionBone &b) {
        current = b.node;
        auto *bone = Add(Find(b.node), "SpringBone");
        auto *tag = Enum(Resolve(row_type, "boneTag", tag_type), Tag(b.tag));
        Set(bone, "UnityChan", "SpringBone", "child", "UnityEngine.Transform", Find(b.child));
        Set(bone, "UnityChan", "SpringBone", "boneTag", tag_type, tag);
        Set(bone, "UnityChan", "SpringBone", "customChildPosEnable", "System.Boolean", Boolean(false));
        Set(bone, "UnityChan", "SpringBone", "isUseEachBoneForceSettings", "System.Boolean",
            Boolean(b.each_bone_force));
        Set(bone, "UnityChan", "SpringBone", "boneAxis", "UnityEngine.Vector3", Vector(b.axis));
        Set(bone, "UnityChan", "SpringBone", "springForce", "UnityEngine.Vector3", Vector(b.force));
        const char *names[] = {"radius",    "rootOffsetBlend", "stiffnessForce",
                               "dragForce", "dynamicRatio",    "threshold"};
        const float values[] = {b.radius, b.root_offset_blend, b.stiffness,
                                b.drag,   b.dynamic_ratio,     b.threshold};
        for (std::size_t i = 0; i < 6; ++i)
            Set(bone, "UnityChan", "SpringBone", names[i], "System.Single", Scalar(values[i]));
        std::vector<void *> collision;
        for (const auto &id : b.colliders)
            collision.push_back(collider_objects.at(id));
        collision = UniqueBoneColliderReferences(collision, [&](void *collider) {
            const auto id = components.InstanceId(collider);
            Require(id.read.returned, "secondary motion collider identity unread");
            return id.value;
        });
        Set(bone, "UnityChan", "SpringBone", "colliders", "UnityChan.SpringCollider[]",
            Array("UnityChan", "SpringCollider", collision));
        new_bones.push_back(bone);
    }
    void Commit(const ArtSecondaryMotionInput &input) {
        current = "manager commit";
        auto bones = original_bones;
        bones.insert(bones.end(), new_bones.begin(), new_bones.end());
        // Current task packs child indexes into eight bits and collider
        // membership into a 32-bit mask. These are adapter implementation limits.
        Require(SecondaryMotionBoneCountFits(bones.size()),
                "secondary motion bone count exceeds current task index encoding");
        std::set<void *> collision;
        for (auto *b : bones)
            if (b)
                for (auto *c :
                     Values(Get(b, "UnityChan", "SpringBone", "colliders", "UnityChan.SpringCollider[]")))
                    if (c)
                        collision.insert(c);
        Require(collision.size() <= 32, "secondary motion colliders exceed current task bitset encoding");
        auto rows = original_rows;
        std::vector<void *> added_roots;
        for (const auto &c : input.chains) {
            void* row = nullptr;
            if (c.reference_root.empty()) {
                row = Keep(m.AllocateObject(row_type));
                Call(row_ctor, row);
                const auto bone = std::find_if(input.bones.begin(), input.bones.end(), [&](const auto& candidate) {
                    return candidate.node == c.root;
                });
                SetRow(row, "boneTag", tag_type, Enum(Resolve(row_type, "boneTag", tag_type), Tag(bone->tag)));
            } else {
                auto* original = profiles.at(c.id);
                row = Object(memberwise_clone, original);
                Require(row && row != original, "secondary motion table row clone failed");
            }
            auto *root = Find(c.root);
            added_roots.push_back(root);
            SetRow(row, "rootArray", "UnityEngine.Transform[]", Array("UnityEngine", "Transform", {root}));
            const char *names[] = {"rootOffsetBlend", "dynamicRatio", "stiffnessForce", "dragForce"};
            const float values[] = {c.root_offset_blend, c.dynamic_ratio, c.stiffness, c.drag};
            for (std::size_t i = 0; i < 4; ++i)
                SetRow(row, names[i], "System.Single", Scalar(values[i]));
            rows.push_back(row);
        }
        auto *bone_array = Array("UnityChan", "SpringBone", bones);
        auto *row_array = Array(row_element, rows);
        bool new_list = !root_list;
        if (new_list) {
            root_list = Keep(m.AllocateObject(list_type));
            Call(list_ctor, root_list);
        }
        // Empty lists may need actual registered old roots restored, without
        // imposing unrelated old TableList consistency checks.
        ManagedReferenceList list(ResolveReferenceListHierarchy(m, list_type, "UnityEngine.Transform"));
        const auto count = list.Count(root_list);
        Require(count.read.returned, "secondary motion roots unavailable at commit");
        if (count.value == 0)
            for (auto *root : original_roots)
                Call(list_add, root_list, root);
        bool is_active = true;
        Require(native::Call(active, &is_active, art).returned && !is_active &&
                    !Get(manager, "UnityChan", "SpringManager", "GDDBNMMBBMC", "DJDBDBIIBNM"),
                "secondary motion preparation window ended before commit");
        Set(manager, "UnityChan", "SpringManager", "springBones", "UnityChan.SpringBone[]", bone_array);
        Set(manager, "UnityChan", "SpringManager", "TableList", nullptr, row_array);
        if (new_list)
            Set(manager, "UnityChan", "SpringManager", "rootTransforms",
                "System.Collections.Generic.List<UnityEngine.Transform>", root_list);
        for (auto *root : added_roots)
            Call(list_add, root_list, root);
    }
    void ConfigureSimulation(SecondaryMotionSimulation options) {
        current = "private Art";
        operation = "resolve SpringManager simulation controls";
        always_enabled = options.always_enabled;
        if (options.detach_look_at_hair && authored_hair) {
            const auto current_manager = MethodOf("RPG.Client", "LookAtIK", "get_SpringManager", "UnityChan.SpringManager");
            const auto set_manager = MethodOf("RPG.Client", "LookAtIK", "set_SpringManager", "System.Void",
                                              {"UnityChan.SpringManager"});
            const auto remove_weight = MethodOf("UnityChan", "SpringManager", "RemoveTypeWeight", "System.Void",
                                                {tag_type});
            for (auto* ik : Components(art, "RPG.Client", "LookAtIK")) {
                if (!ik || Object(current_manager, ik) != manager)
                    continue;
                operation = "detach LookAtIK's hair override";
                Call(set_manager, ik, static_cast<void*>(nullptr));
                constexpr int look_at_tag = 2;
                Call(remove_weight, manager, look_at_tag);
            }
        }
        if (options.always_enabled) {
            const auto reset = MethodOf("UnityChan", "SpringManager", "ResetAlwaysModeRatio", "System.Void");
            Set(manager, "UnityChan", "SpringManager", "AlwaysEnableSpringBone", "System.Boolean", Boolean(true));
            operation = "enable native always-mode weight";
            Call(reset, manager);
        }
        if (options.use_authored_pose) {
            RegisterAuthoredPose(options.mode == SecondaryMotionMode::Standalone ? SpringPoseMode::Standalone
                                                                                 : SpringPoseMode::Coupled);
        }
    }
    void RegisterAuthoredPose(SpringPoseMode mode) {
        ForgetAuthoredPose();
        detach_pose = RegisterSpringAuthoredPose(m, manager, authored_bone_rotations, mode);
    }
    void ForgetAuthoredPose() {
        if (detach_pose) {
            detach_pose();
            detach_pose = {};
        }
    }
    void ResetAfterPlacement() {
        current = "private Art placement";
        if (!reset_data.code) {
            get_enabled = MethodOf("UnityEngine", "Behaviour", "get_enabled", "System.Boolean");
            set_enabled = MethodOf("UnityEngine", "Behaviour", "set_enabled", "System.Void", {"System.Boolean"});
            reset_data = MethodOf("UnityChan", "SpringManager", "ResetAllData", "System.Void");
        }
        if (always_enabled && !reset_always_weight.code)
            reset_always_weight = MethodOf("UnityChan", "SpringManager", "ResetAlwaysModeRatio", "System.Void");
        bool enabled = false;
        Require(native::Call(get_enabled, &enabled, manager).returned, "spring manager enabled state unread");
        try {
            if (enabled) {
                operation = "pause private spring manager";
                Call(set_enabled, manager, false);
            }
            operation = "restore authored local rotations";
            for (const auto& [bone, rotation] : authored_bone_rotations)
                Call(set_rotation, bone, rotation);
            operation = "rebuild native spring history";
            Call(reset_data, manager);
        } catch (...) {
            if (enabled)
                native::CallVoid(set_enabled, manager, true);
            throw;
        }
        if (enabled) {
            operation = "resume private spring manager";
            Call(set_enabled, manager, true);
            if (always_enabled)
                Call(reset_always_weight, manager);
        }
    }
    void BindPostUpdate(const std::vector<SpringPoseTarget>& targets, SpringPostUpdate callback,
                        std::function<void(const char*)> report) {
        if (detach_output)
            throw std::logic_error("Spring post-update is already bound");
        std::vector<std::pair<void*, bool>> transforms;
        transforms.reserve(targets.size());
        for (const auto& target : targets)
            transforms.emplace_back(Find(target.path), target.matrix);
        detach_output = BindSpringOutput(m, manager, std::move(transforms), std::move(callback), std::move(report));
    }
    void ClearPostUpdate() noexcept {
        if (detach_output) {
            detach_output();
            detach_output = {};
        }
    }
    bool Close() {
        ClearPostUpdate();
        ForgetAuthoredPose();
        if (!pending.Close([&](void *node) { return UnityObjectAlive(lifetime.alive, node); },
                           [&](void *node) {
                               const auto tr = scene.Transform(node);
                               if (!tr.call.returned || !tr.object)
                                   return PendingNodeParent::Unknown;
                               const auto parent = components.Parent(Keep(tr));
                               if (!parent.call.returned)
                                   return PendingNodeParent::Unknown;
                               if (!parent.object)
                                   return PendingNodeParent::Unparented;
                               return Inside(Keep(parent)) ? PendingNodeParent::PrivateArt
                                                           : PendingNodeParent::Other;
                           },
                           [&](void *node) { native::CallVoid(lifetime.destroy, node); }))
            return false;
        bool complete = true;
        for (auto &id : handles)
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
} // namespace
ArtSecondaryMotionFactory NativeSecondaryMotionFactory(std::shared_ptr<RuntimeMetadata> metadata,
                                                       ReferenceMethods refs, UnityLifetimeMethods lifetime) {
    return [metadata = std::move(metadata), refs, lifetime] {
        auto state = std::make_shared<NativeBuilder>(metadata, refs, lifetime);
        return MakeArtSecondaryMotion(
            {[state](void *art, const ArtSecondaryMotionInput &in) { state->Inspect(art, in); },
             [state](const SecondaryMotionNode &n) { state->Node(n); },
             [state](const SecondaryMotionCollider &c) { state->Collider(c); },
             [state](const SecondaryMotionBone &b) { state->Bone(b); },
             [state](const ArtSecondaryMotionInput &in) { state->Commit(in); },
             [state] { return state->Close(); },
             [state](SecondaryMotionSimulation options) { state->ConfigureSimulation(options); },
             [state] { state->ResetAfterPlacement(); },
             [state](const auto& targets, auto callback, auto report) {
                 state->BindPostUpdate(targets, std::move(callback), std::move(report));
             },
             [state] { state->ClearPostUpdate(); }});
    };
}
} // namespace hksr::api::detail
