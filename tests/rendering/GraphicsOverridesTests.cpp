#include "../support/NativeMetadataFixture.hpp"
#include <hksr/native/MetadataProvider.hpp>
#include <hksr/rendering/GraphicsOverrides.hpp>

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

using namespace hksr::api;
using namespace hksr::api::native;

namespace {

struct FakeClass {
    const char* space;
    const char* name;
};

FakeClass kManagerClass{"UnityEngine.UI", "RuntimeAtlasManager"};
FakeClass kNestedAtlasClass{"", "RuntimeAtlas"};
int kUiImage = 0;
int kOtherImage = 0;
std::atomic<int> g_other_image_scans{0};

std::atomic<int> g_insert_calls{0};
std::atomic<int> g_try_get_calls{0};

__declspec(noinline) std::int32_t StubRuntimeAtlasInsert(void* self, void* tex, std::int32_t fmt) {
    g_insert_calls.fetch_add(1, std::memory_order_relaxed);
    volatile auto acc = reinterpret_cast<std::uintptr_t>(self) ^ reinterpret_cast<std::uintptr_t>(tex) ^
                        static_cast<std::uintptr_t>(fmt);
    return acc == 0xDEADBEEFu ? 0 : 1; // InsertionStatus.Success (1)
}

__declspec(noinline) std::uint8_t StubRuntimeAtlasTryGetScaleOffset(void* self, void* elem, void* scale, void* offset) {
    g_try_get_calls.fetch_add(1, std::memory_order_relaxed);
    volatile auto acc = reinterpret_cast<std::uintptr_t>(self) ^ reinterpret_cast<std::uintptr_t>(elem) ^
                        reinterpret_cast<std::uintptr_t>(scale) ^ reinterpret_cast<std::uintptr_t>(offset);
    return acc == 0xDEADBEEFu ? 0u : 1u;
}

void** __fastcall TestAssemblies(void*, std::size_t* count) {
    static void* entries[] = {&kUiImage, &kOtherImage};
    *count = 2;
    return entries;
}
void* __fastcall TestImage(void* assembly) { return assembly; }
std::size_t __fastcall TestClassCount(void* image) {
    if (image == &kOtherImage) {
        g_other_image_scans.fetch_add(1, std::memory_order_relaxed);
        return 0u;
    }
    return 2u;
}
void* __fastcall TestClassAt(void* image, std::size_t idx) {
    if (image == &kOtherImage) {
        g_other_image_scans.fetch_add(1, std::memory_order_relaxed);
        return nullptr;
    }
    return idx == 0 ? static_cast<void*>(&kManagerClass) : static_cast<void*>(&kNestedAtlasClass);
}
const char* __fastcall TestClassName(void* klass) { return static_cast<FakeClass*>(klass)->name; }
const char* __fastcall TestClassSpace(void* klass) { return static_cast<FakeClass*>(klass)->space; }
void* __fastcall TestParent(void*, void*) { return nullptr; }
void* __fastcall TestFind(void* image, const char* space, const char* name) {
    // Simulate real IL2CPP il2cpp_class_from_name: finds top-level class in kUiImage, misses nested RuntimeAtlas.
    if (image == &kUiImage && std::strcmp(space, "UnityEngine.UI") == 0 &&
        std::strcmp(name, "RuntimeAtlasManager") == 0)
        return &kManagerClass;
    return nullptr;
}

void* __fastcall TestNextMethod(void* type, void** iterator) {
    if (type != &kNestedAtlasClass)
        return nullptr;
    return hksr::test::NextMethod(type, iterator);
}

void* __fastcall TestNextField(void*, void**) { return nullptr; }

MetadataConnection MakeConnection() {
    using namespace hksr::test;
    return {{Pointer(Domain), Pointer(TestAssemblies), Pointer(TestImage), Pointer(TestClassCount),
             Pointer(TestClassAt), Pointer(TestClassName), Pointer(TestClassSpace), Pointer(TestNextMethod),
             Pointer(hksr::test::Name), Pointer(Returns), Pointer(ParamCount), Pointer(Param), Pointer(TypeName),
             Pointer(Release), Pointer(TestParent), Pointer(TestNextField), Pointer(FieldName), Pointer(FieldType),
             Pointer(FieldOffset), Pointer(ClassFromType), Pointer(FieldFlags)},
            {8, 42},
            [](void* code) {
                return code == reinterpret_cast<void*>(&StubRuntimeAtlasInsert) ||
                       code == reinterpret_cast<void*>(&StubRuntimeAtlasTryGetScaleOffset);
            },
            {}};
}

} // namespace

int main() {
    using hksr::test::Check;
    using hksr::test::Pointer;

    hksr::test::FakeMethod m_insert{};
    m_insert.code = reinterpret_cast<void*>(&StubRuntimeAtlasInsert);
    m_insert.name = "Insert";
    m_insert.result = "UnityEngine.UI.RuntimeAtlasManager/InsertionStatus";
    m_insert.parameters = {"UnityEngine.Texture", "UnityEngine.Experimental.Rendering.GraphicsFormat"};
    m_insert.flags = 0;

    hksr::test::FakeMethod m_try_get{};
    m_try_get.code = reinterpret_cast<void*>(&StubRuntimeAtlasTryGetScaleOffset);
    m_try_get.name = "TryGetScaleOffset";
    m_try_get.result = "System.Boolean";
    m_try_get.parameters = {"UnityEngine.UI.SpriteElement&", "UnityEngine.Vector2&", "UnityEngine.Vector2&"};
    m_try_get.flags = 0;

    hksr::test::methods = {&m_insert, &m_try_get};

    auto provider = MetadataProvider::OpenNamed(MakeConnection(), {Pointer(TestFind)});
    std::vector<std::string> logs;
    auto logger = [&](const std::string& msg) { logs.push_back(msg); };

    // Baseline before hook installation.
    int dummy_self = 1, dummy_tex = 2, dummy_elem = 3, dummy_scale = 4, dummy_offset = 5;
    Check(StubRuntimeAtlasInsert(&dummy_self, &dummy_tex, 109) == 1);
    Check(StubRuntimeAtlasTryGetScaleOffset(&dummy_self, &dummy_elem, &dummy_scale, &dummy_offset) == 1u);
    Check(g_insert_calls.load() == 1 && g_try_get_calls.load() == 1);

    GraphicsOverrides g1(*provider, logger);
    Check(!g1.IsRuntimeUiAtlasDisabled());
    Check(g1.HasRuntimeUiAtlas());
    // Must resolve nested RuntimeAtlas strictly within RuntimeAtlasManager's assembly image (no full-domain scan).
    Check(g_other_image_scans.load() == 0);
    Check(g1.SetRuntimeUiAtlasDisabled(true));
    Check(g1.IsRuntimeUiAtlasDisabled());

    // While disabled: Insert returns TooBig (0x08), TryGetScaleOffset returns 0 without calling originals.
    Check(StubRuntimeAtlasInsert(&dummy_self, &dummy_tex, 109) == 0x08);
    Check(StubRuntimeAtlasTryGetScaleOffset(&dummy_self, &dummy_elem, &dummy_scale, &dummy_offset) == 0u);
    Check(g_insert_calls.load() == 1 && g_try_get_calls.load() == 1);

    // Second instance shares process-wide ref-counted suppression.
    {
        GraphicsOverrides g2(*provider, logger);
        Check(g2.SetRuntimeUiAtlasDisabled(true));
        Check(g2.IsRuntimeUiAtlasDisabled());

        // Restoring g1 keeps suppression active while g2 still holds its lease.
        g1.RestoreAll();
        Check(!g1.IsRuntimeUiAtlasDisabled());
        Check(StubRuntimeAtlasInsert(&dummy_self, &dummy_tex, 109) == 0x08);
        Check(StubRuntimeAtlasTryGetScaleOffset(&dummy_self, &dummy_elem, &dummy_scale, &dummy_offset) == 0u);
        Check(g_insert_calls.load() == 1 && g_try_get_calls.load() == 1);
    }

    // Destroying g2 releases the final lease (with no game calls) and restores passthrough.
    Check(StubRuntimeAtlasInsert(&dummy_self, &dummy_tex, 109) == 1);
    Check(StubRuntimeAtlasTryGetScaleOffset(&dummy_self, &dummy_elem, &dummy_scale, &dummy_offset) == 1u);
    Check(g_insert_calls.load() == 2 && g_try_get_calls.load() == 2);

    return 0;
}
