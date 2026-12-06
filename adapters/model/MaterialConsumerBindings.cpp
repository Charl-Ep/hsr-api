#include "MaterialConsumerBindings.hpp"
#include <hksr/native/Invocation.hpp>
#include <hksr/native/MetadataReader.hpp>
#include <algorithm>
#include <array>
#include <set>
#include <stdexcept>

namespace hksr::api::detail {
namespace {
struct Reader {
    std::shared_ptr<RuntimeMetadata> metadata;
    SceneObjects scene;
    ManagedArrays arrays;
    EntityAccess entities;
    UnityLifetimeMethods lifetime;
    Method owner, transition_owner, instance_id, material_texture, material_has_property, block_texture,
        property_id;
    void *deg_type = nullptr;
    void *transition_type = nullptr;
    std::size_t unity_go = 0, deg_cache = 0, transition_cache = 0, transition_block = 0;
    std::size_t cache_list = 0, material_list = 0;
    std::array<std::size_t, 4> material_arrays{};
    std::vector<int> properties;
    struct ListMethods {
        RuntimeType type;
        Method count, item;
    };
    std::vector<ListMethods> lists;
    Reader(std::shared_ptr<RuntimeMetadata> m, SceneObjectMethods s, ArrayMethods a, EntityAccessMethods e,
           UnityLifetimeMethods l)
        : metadata(std::move(m)), scene(std::move(s)), arrays(std::move(a)), entities(std::move(e)),
          lifetime(l) {}
    static void *Object(ObjectResult result, const char *label) {
        if (!result.call.returned)
            throw std::runtime_error(label);
        return result.object;
    }
    std::size_t Offset(const char *ns, const char *type, const char *name, const char *value) {
        std::size_t offset = 0;
        unsigned count = 0;
        for (const auto &field : metadata->ReadFields(ns, type, true))
            if (field.name == name) {
                if (field.type != value || !field.flags_observed || (field.flags & 16) || field.offset < 16)
                    throw std::runtime_error(std::string(type) + "." + name + " declaration differs");
                offset = field.offset;
                ++count;
            }
        if (count != 1)
            throw std::runtime_error(std::string(type) + "." + name + " declaration absent/ambiguous");
        return offset;
    }
    template <class T> static T Read(void *object, std::size_t offset, const char *label) {
        T value{};
        if (!object ||
            !native::CopyMemoryChecked(&value, static_cast<unsigned char *>(object) + offset, sizeof(value)))
            throw std::runtime_error(label);
        return value;
    }
    int Identity(void *object) {
        int value = 0;
        if (!object || !native::Call(instance_id, &value, object).returned)
            throw std::runtime_error("consumer Unity instance identity unread");
        return value;
    }
    void Prepare(const std::vector<std::string> &names, const ConsumerRetain &retain) {
        auto &m = *metadata;
        owner = m.Resolve("RPG.GameCore", "GameComponentBase", "get_OwnerRef", "RPG.GameCore.GameEntity", {});
        transition_owner = m.Resolve("RPG.Client", "BaseShaderPropertyTransition", "GetOwnerEntity",
                                     "RPG.GameCore.GameEntity", {});
        instance_id = m.Resolve("UnityEngine", "Object", "GetInstanceID", "System.Int32", {});
        if (!names.empty()) {
            material_texture =
                m.Resolve("UnityEngine", "Material", "GetTexture", "UnityEngine.Texture", {"System.Int32"});
            material_has_property =
                m.Resolve("UnityEngine", "Material", "HasProperty", "System.Boolean", {"System.Int32"});
            block_texture = m.Resolve("UnityEngine", "MaterialPropertyBlock", "GetTexture",
                                      "UnityEngine.Texture", {"System.Int32"});
            property_id = m.Resolve("UnityEngine", "Shader", "PropertyToID", "System.Int32",
                                    {"System.String"}, MethodKind::Static);
        }
        deg_type = retain(Object(m.ManagedType("", "DEGDOEMPKCM"), "DEG Type unread"));
        transition_type = retain(Object(m.ManagedType("RPG.Client", "CharacterShaderPropertyTransition"),
                                        "Transition Type unread"));
        unity_go = Offset("RPG.GameCore", "GameEntity", "_UnityGO", "UnityEngine.GameObject");
        deg_cache = Offset("", "DEGDOEMPKCM", "EAIBBECPIFJ", "RPG.Client.RendererMaterialCache");
        transition_cache = Offset("RPG.Client", "BaseShaderPropertyTransition", "OIDAGBPPNBJ", "DEBEAKKOHLN");
        if (!names.empty())
            transition_block = Offset("RPG.Client", "BaseShaderPropertyTransition", "KHELAKLGGJL",
                                      "UnityEngine.MaterialPropertyBlock");
        cache_list = Offset("", "DEBEAKKOHLN", "CDGLCCCOMJM",
                            "System.Collections.Generic.List<RPG.Client.RendererMaterialCache>");
        material_list = Offset("", "DEBEAKKOHLN", "EKLIFAPHNJM",
                               "System.Collections.Generic.List<System.Collections.Generic.KeyValuePair<"
                               "UnityEngine.Material,System.Int32>>");
        const char *array_names[] = {"_InstMats", "_SharedMatInsts", "_OriginMatsBak", "_OriginMats"};
        for (std::size_t i = 0; i < 4; ++i)
            material_arrays[i] =
                Offset("RPG.Client", "RendererMaterialCache", array_names[i], "UnityEngine.Material[]");
        for (const auto &name : names) {
            auto *text = retain(Object(m.NewStringUtf8(name.c_str()), "texture property string unread"));
            int id = 0;
            if (!native::Call(property_id, &id, text).returned)
                throw std::runtime_error("texture property ID unread: " + name);
            if (std::find(properties.begin(), properties.end(), id) == properties.end())
                properties.push_back(id);
        }
    }
    ListMethods List(void *object) {
        auto type = metadata->ObjectType(object);
        for (const auto &list : lists)
            if (list.type == type)
                return list;
        // Non-generic IList returns boxed KeyValuePair as System.Object too;
        // never invoke a value-returning get_Item through a guessed native ABI.
        ListMethods list{
            type, metadata->Resolve(type, "get_Count", "System.Int32", {}),
            metadata->Resolve(type, "System.Collections.IList.get_Item", "System.Object", {"System.Int32"})};
        lists.push_back(list);
        return list;
    }
    std::vector<void *> Items(void *list, const ConsumerRetain &retain) {
        if (!list)
            return {};
        const auto methods = List(list);
        int count = 0;
        if (!native::Call(methods.count, &count, list).returned || count < 0)
            throw std::runtime_error("consumer list count unread");
        std::vector<void *> out;
        out.reserve(static_cast<std::size_t>(count));
        for (int i = 0; i < count; ++i) {
            void *value = nullptr;
            if (!native::Call(methods.item, &value, list, i).returned)
                throw std::runtime_error("consumer list item unread");
            out.push_back(value ? retain(value) : nullptr);
        }
        int after = 0;
        if (!native::Call(methods.count, &after, list).returned || after != count)
            throw std::runtime_error("consumer list changed during observation");
        return out;
    }
    MaterialConsumerScope Capture(CharacterModelComponent *model, const MaterialConsumerInput &,
                                  const ConsumerRetain &retain) {
        MaterialConsumerScope out;
        GameEntity *entity = nullptr;
        if (!native::Call(owner, &entity, model).returned || !entity)
            throw std::runtime_error("material consumer model owner unread");
        retain(entity);
        auto *deg = Object(entities.Component(entity, deg_type), "DEG lookup failed");
        if (deg) {
            retain(deg);
            auto *cache = Read<void *>(deg, deg_cache, "DEG cache unread");
            if (cache)
                out.caches.push_back(retain(cache));
        }
        auto *root = retain(Read<void *>(entity, unity_go, "material consumer owner root unread"));
        if (!root)
            throw std::runtime_error("material consumer owner root absent");
        auto *transitions =
            retain(Object(scene.Components(root, transition_type, true), "Transition subtree query failed"));
        if (!transitions)
            throw std::runtime_error("Transition component array absent");
        const auto count = arrays.Length(transitions);
        if (!count.read.returned || count.value < 0)
            throw std::runtime_error("Transition component count unread");
        std::set<void *> seen;
        for (int i = 0; i < count.value; ++i) {
            auto *component = Object(arrays.Get(transitions, i), "Transition component unread");
            if (!component || !seen.insert(component).second)
                continue;
            retain(component);
            GameEntity *actual_owner = nullptr;
            if (!native::Call(transition_owner, &actual_owner, component).returned)
                throw std::runtime_error("Transition owner unread");
            if (actual_owner && actual_owner != entity)
                continue; // other entity under an attachment subtree
            auto *container = Read<void *>(component, transition_cache, "Transition cache container unread");
            if (container) {
                retain(container);
                auto *caches = Read<void *>(container, cache_list, "Transition cache list unread");
                if (caches) {
                    retain(caches);
                    for (auto *cache : Items(caches, retain))
                        if (cache)
                            out.caches.push_back(cache);
                }
                auto *materials =
                    Read<void *>(container, material_list, "Transition Material/int list unread");
                if (materials)
                    out.material_lists.push_back(retain(materials));
            }
            auto *block = transition_block
                              ? Read<void *>(component, transition_block, "Transition property block unread")
                              : nullptr;
            if (block)
                out.blocks.push_back(retain(block));
        }
        std::sort(out.caches.begin(), out.caches.end(), std::less<void *>{});
        out.caches.erase(std::unique(out.caches.begin(), out.caches.end()), out.caches.end());
        return out;
    }
    MaterialConsumerReferences Observe(const MaterialConsumerScope &scope, const ConsumerRetain &retain) {
        MaterialConsumerReferences out;
        std::set<void *> materials;
        for (auto *cache : scope.caches)
            for (auto offset : material_arrays) {
                auto *values = Read<void *>(cache, offset, "captured cache material array unread");
                if (!values)
                    continue;
                retain(values);
                const auto count = arrays.Length(values);
                if (!count.read.returned || count.value < 0)
                    throw std::runtime_error("captured material array count unread");
                for (int i = 0; i < count.value; ++i) {
                    auto *material = Object(arrays.Get(values, i), "captured material array entry unread");
                    if (material)
                        materials.insert(retain(material));
                }
            }
        for (auto *list : scope.material_lists)
            for (auto *pair : Items(list, retain)) {
                if (!pair)
                    throw std::runtime_error("boxed Material/int pair absent");
                std::size_t offset = 0;
                unsigned matches = 0;
                for (const auto &field : metadata->ReadObjectFields(pair))
                    if (field.type == "UnityEngine.Material" && field.flags_observed && !(field.flags & 16)) {
                        offset = field.offset;
                        ++matches;
                    }
                if (matches != 1 || offset < 16)
                    throw std::runtime_error("boxed Material/int key declaration differs");
                auto *material = Read<void *>(pair, offset, "boxed Material/int key unread");
                if (material)
                    materials.insert(retain(material));
            }
        const auto textures = [&](void *object, Method getter, bool material) {
            for (int property : properties) {
                if (material) {
                    bool has = false;
                    if (!native::Call(material_has_property, &has, object, property).returned)
                        throw std::runtime_error("captured material property presence unread");
                    if (!has)
                        continue;
                }
                void *texture = nullptr;
                if (!native::Call(getter, &texture, object, property).returned)
                    throw std::runtime_error("captured consumer texture property unread: " +
                                             std::to_string(property));
                if (texture) {
                    retain(texture);
                    out.textures.push_back(Identity(texture));
                }
            }
        };
        for (auto *material : materials) {
            const auto alive = UnityObjectAlive(lifetime.alive, material);
            if (!alive.read.returned)
                throw std::runtime_error("captured material native lifetime unread");
            if (!alive.value)
                continue;
            out.materials.push_back(Identity(material));
            textures(material, material_texture, true);
        }
        for (auto *block : scope.blocks)
            textures(block, block_texture, false);
        return out;
    }
};
} // namespace
MaterialConsumerPort MakeNativeMaterialConsumerPort(std::shared_ptr<RuntimeMetadata> metadata,
                                                    SceneObjectMethods scene, ArrayMethods arrays,
                                                    EntityAccessMethods entities,
                                                    UnityLifetimeMethods lifetime) {
    auto reader = std::make_shared<Reader>(std::move(metadata), std::move(scene), std::move(arrays),
                                           std::move(entities), lifetime);
    return {[reader](const auto &names, const auto &retain) { reader->Prepare(names, retain); },
            [reader](void *object) { return reader->Identity(object); },
            [reader](auto *model, const auto &input, const auto &retain) {
                return reader->Capture(model, input, retain);
            },
            [reader](const auto &scope, const auto &retain) { return reader->Observe(scope, retain); }};
}
} // namespace hksr::api::detail
