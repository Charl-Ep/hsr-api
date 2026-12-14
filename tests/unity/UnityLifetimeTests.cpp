#include <hksr/unity/OwnedUnityObjects.hpp>
#include <hksr/metadata/MetadataResolver.hpp>
#include <hksr/unity/RendererAccess.hpp>
#include <Windows.h>
#include <map>
#include <stdexcept>
#include <iostream>

namespace {
using namespace hksr::api;
struct Object {
    bool alive = true;
    unsigned requests = 0;
} first, second;
int metadata, sequence = 0;
std::map<int, void*> roots;
bool destroy_fault = false, alive_fault = false, target_fault = false;
void Check(bool ok) {
    if (!ok)
        throw std::runtime_error("Unity lifetime test failed");
}
int __fastcall Keep(void* object, int zero, int kind, void*) {
    Check(!zero && kind == 2);
    roots[++sequence] = object;
    return sequence;
}
void* __fastcall Target(int id, void*) {
    if (target_fault)
        RaiseException(0xE0530001, 0, 0, nullptr);
    return roots.at(id);
}
void __fastcall Free(int id, void*) {
    roots.erase(id);
}
bool __fastcall Alive(Object* object, void* info) {
    Check(info == &metadata);
    if (alive_fault && object == &first)
        RaiseException(0xE0530002, 0, 0, nullptr);
    return object->alive;
}
void __fastcall Destroy(Object* object, void* info) {
    Check(info == &metadata);
    ++object->requests;
    if (destroy_fault)
        RaiseException(0xE0530003, 0, 0, nullptr);
    // It is scheduled, not immediately destroyed.
}
template <class T> Method M(T function) {
    return {reinterpret_cast<void*>(function), &metadata};
}
}
void TestUnityLifetime() {
    // A missing write entry must preserve independent reads and bone access.
    MetadataResolver partial(
        {{"UnityEngine",
          "SkinnedMeshRenderer",
          {{"get_sharedMesh", "UnityEngine.Mesh", {}, false, M(Alive)},
           {"get_bones", "UnityEngine.Transform[]", {}, false, M(Alive)},
           {"set_bones", "System.Void", {"UnityEngine.Transform[]"}, false, M(Destroy)}}},
         {"UnityEngine",
          "Renderer",
          {{"get_sharedMaterials", "UnityEngine.Material[]", {}, false, M(Alive)},
           {"set_sharedMaterials", "System.Void", {"UnityEngine.Material[]"}, false, M(Destroy)}}}});
    const auto renderer = ResolveRendererMethods(partial);
    Check(renderer.get_mesh.code && !renderer.set_mesh.code && renderer.get_materials.code &&
          renderer.set_materials.code && renderer.get_bones.code && renderer.set_bones.code &&
          renderer.binding_errors.size() == 1);
    Check(!RendererAccess(renderer).CanControlBlendShapes());
    {
        float weight_value = 0.0f;
        static float* g_weight = nullptr;
        g_weight = &weight_value;
        auto get_w = +[](void* obj, int index, void* info) -> float {
            Check(obj == &first && index == 3 && info == &metadata);
            return *g_weight;
        };
        auto set_w = +[](void* obj, int index, float w, void* info) {
            Check(obj == &first && index == 3 && info == &metadata);
            *g_weight = w;
        };
        MetadataResolver with_bs(
            {{"UnityEngine",
              "SkinnedMeshRenderer",
              {{"get_sharedMesh", "UnityEngine.Mesh", {}, false, M(Alive)},
               {"set_sharedMesh", "System.Void", {"UnityEngine.Mesh"}, false, M(Destroy)},
               {"get_bones", "UnityEngine.Transform[]", {}, false, M(Alive)},
               {"set_bones", "System.Void", {"UnityEngine.Transform[]"}, false, M(Destroy)},
               {"GetBlendShapeWeight", "System.Single", {"System.Int32"}, false, M(get_w)},
               {"SetBlendShapeWeight", "System.Void", {"System.Int32", "System.Single"}, false, M(set_w)}}},
             {"UnityEngine",
              "Renderer",
              {{"get_sharedMaterials", "UnityEngine.Material[]", {}, false, M(Alive)},
               {"set_sharedMaterials", "System.Void", {"UnityEngine.Material[]"}, false, M(Destroy)}}}});
        const auto bs_methods = ResolveRendererMethods(with_bs);
        Check(bs_methods.binding_errors.empty());
        const RendererAccess bs_access(bs_methods);
        Check(bs_access.CanControlBlendShapes());
        Check(bs_access.SetBlendShapeWeight(&first, 3, 62.5f).returned);
        const auto read_w = bs_access.BlendShapeWeight(&first, 3);
        Check(read_w.read.returned && read_w.value == 62.5f);
    }
    MetadataResolver resolver({{"UnityEngine",
                                "Object",
                                {{"IsNativeObjectAlive", "System.Boolean", {"UnityEngine.Object"}, true, M(Alive)},
                                 {"Destroy", "System.Void", {"UnityEngine.Object"}, true, M(Destroy)}}}});
    const auto methods = ResolveUnityLifetimeMethods(resolver);
    const ReferenceMethods references{M(Keep), M(Target), M(Free), {}, {}};
    OwnedUnityObjects owned(methods, references);
    const auto a = owned.Adopt(&first), b = owned.Adopt(&second);
    Check(roots.size() == 2 && owned.Status(a).root.ready);
    bool duplicate = false;
    try {
        owned.Adopt(&first);
    } catch (const std::logic_error&) {
        duplicate = true;
    }
    Check(duplicate && roots.size() == 2);
    alive_fault = true;
    const auto independent = owned.CloseAll();
    Check(independent.size() == 2 && first.requests == 0 && second.requests == 1 && roots.size() == 2);
    alive_fault = false;
    destroy_fault = true;
    Check(owned.Close(a).destroy.exception == 0xE0530003 && first.requests == 1);
    destroy_fault = false;
    owned.CloseAll();
    Check(first.requests == 1 && second.requests == 1 && roots.size() == 2);
    first.alive = false;
    target_fault = true;
    Check(!owned.Close(a).complete && roots.size() == 2);
    target_fault = false;
    Check(owned.Close(a).complete && roots.size() == 1);
    second.alive = false;
    Check(owned.Close(b).complete && roots.empty());
    owned.Forget(a);
    owned.Forget(b);
    {
        first.alive = true;
        const auto delegated = owned.Adopt(&first);
        Check(!owned.ObserveEnd(delegated).complete && first.requests == 1);
        first.alive = false;
        Check(owned.ObserveEnd(delegated).complete && first.requests == 1 && roots.empty());
        owned.Forget(delegated);
    }
    {
        first.alive = false;
        const auto dead = owned.Adopt(&first);
        Check(owned.Close(dead).complete && first.requests == 1 && roots.empty());
        owned.Forget(dead);
    }
    std::cout
        << "Owned Unity lifetime tests passed: delayed destruction, independent outcomes and no repeated Destroy.\n";
}
