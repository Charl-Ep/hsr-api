#include "../support/NativeMetadataFixture.hpp"
#include <hksr/native/MetadataProvider.hpp>
#include <hksr/unity/LocalAssetBundle.hpp>
#include <map>

namespace {
using namespace hksr::api;
using hksr::test::Pointer;

void Check(bool value, const char* message) {
    if (!value)
        throw std::runtime_error(message);
}

int bundle_type, bundle_object, loaded_asset, managed_string;
int opens = 0, unloads = 0, next_root = 0;
std::map<int, void*> roots;
bool alive = false, unreadable = false, deferred = false, fail_open = false;
enum class Fault { None, BeforeUnload, AfterUnload };
Fault fault = Fault::None;

void* __fastcall NewString(const char*) { return &managed_string; }
void* __fastcall Open(void*, void*) {
    Check(!alive, "opened a second native bundle");
    if (fail_open)
        return nullptr;
    ++opens;
    alive = true;
    return &bundle_object;
}
void* __fastcall Load(void* bundle, void*, void*, void*) {
    Check(bundle == &bundle_object && alive, "load needs a live bundle");
    return &loaded_asset;
}
void __fastcall Unload(void* bundle, bool all, void*) {
    Check(bundle == &bundle_object && alive && all, "Unload called on a dead bundle or with wrong policy");
    ++unloads;
    if (fault == Fault::BeforeUnload)
        RaiseException(0xe0671001, 0, 0, nullptr);
    if (!deferred)
        alive = false;
    if (fault == Fault::AfterUnload)
        RaiseException(0xe0671002, 0, 0, nullptr);
}
bool __fastcall Alive(void* bundle, void*) {
    Check(bundle == &bundle_object, "unexpected bundle identity");
    if (unreadable)
        RaiseException(0xe0671003, 0, 0, nullptr);
    return alive;
}
int __fastcall Keep(void* object, int, int, void*) {
    roots[++next_root] = object;
    return next_root;
}
void* __fastcall Target(int id, void*) { return roots.at(id); }
void __fastcall Free(int id, void*) { roots.erase(id); }
const char* __fastcall BundleName(void*) { return "AssetBundle"; }
const char* __fastcall BundleSpace(void*) { return "UnityEngine"; }

std::shared_ptr<RuntimeMetadata> Metadata() {
    using namespace hksr::test;
    using hksr::api::native::MetadataConnection;
    using hksr::api::native::MetadataProvider;
    static FakeMethod open{&bundle_type, Pointer(Open), {}, 0x10, "LoadFromFile", "UnityEngine.AssetBundle",
                           {"System.String"}};
    static FakeMethod load{&bundle_type, Pointer(Load), {}, 0, "LoadAsset", "UnityEngine.Object",
                           {"System.String", "System.Type"}};
    static FakeMethod unload{&bundle_type, Pointer(Unload), {}, 0, "Unload", "System.Void", {"System.Boolean"}};
    classes = {&bundle_type};
    methods = {&open, &load, &unload};
    MetadataConnection connection{
        {Pointer(Domain), Pointer(Assemblies), Pointer(Image), Pointer(ClassCount), Pointer(ClassAt),
         Pointer(BundleName), Pointer(BundleSpace), Pointer(NextMethod), Pointer(Name), Pointer(Returns),
         Pointer(ParamCount), Pointer(Param), Pointer(TypeName), Pointer(Release), Pointer(Parent), Pointer(Field),
         Pointer(FieldName), Pointer(FieldType), Pointer(FieldOffset), Pointer(ClassFromType), Pointer(FieldFlags)},
        {8, 42}, [](void* code) { return code != nullptr; }, {}, {Pointer(NewString)}};
    return MetadataProvider::Open(connection);
}
}

int main() try {
    const auto metadata = Metadata();
    const ReferenceMethods references{{Pointer(Keep), {}}, {Pointer(Target), {}}, {Pointer(Free), {}}, {}, {}};
    const UnityLifetimeMethods lifetime{{Pointer(Alive), {}}, {}};
    LocalAssetBundle left(metadata, references, lifetime), right(metadata, references, lifetime);
    Check(left.Load("art.bundle", "model", &bundle_type).object == &loaded_asset &&
              right.Load("art.bundle", "model", &bundle_type).object == &loaded_asset && opens == 1,
          "same file should share its native bundle");
    Check(left.Close() && unloads == 0, "first user must not unload a shared bundle");
    fault = Fault::BeforeUnload;
    Check(!right.Close() && unloads == 1 && alive, "failed unload must keep its owner");
    LocalAssetBundle replacement(metadata, references, lifetime);
    bool pending = false;
    try { replacement.Load("art.bundle", "model", &bundle_type); }
    catch (const std::runtime_error&) { pending = true; }
    Check(pending && opens == 1, "cannot load again while old bundle is still retiring");
    fault = Fault::None;
    unreadable = true;
    Check(!right.Close() && unloads == 1, "retry requires observed liveness");
    unreadable = false;
    Check(right.Close() && unloads == 2 && roots.empty(), "the next close must retry and drain");
    Check(replacement.Load("art.bundle", "model", &bundle_type).object == &loaded_asset && opens == 2,
          "the same path must reopen after retirement");

    fault = Fault::AfterUnload;
    unreadable = true;
    Check(!replacement.Close() && unloads == 3 && !alive, "destruction after a fault may be observed later");
    unreadable = false;
    Check(replacement.Close() && unloads == 3 && roots.empty(), "an already destroyed bundle must not be unloaded again");

    fault = Fault::None;
    deferred = true;
    Check(replacement.Load("art.bundle", "model", &bundle_type).object == &loaded_asset && opens == 3,
          "retired lease can read the path again");
    Check(!replacement.Close() && unloads == 4, "returned unload can await destruction");
    Check(!replacement.Close() && unloads == 4, "returned unload must not be repeated");
    alive = false;
    Check(replacement.Close() && roots.empty(), "the observed end must release all roots");

    fail_open = true;
    bool open_failed = false;
    try { replacement.Load("failed.bundle", "model", &bundle_type); }
    catch (const std::runtime_error&) { open_failed = true; }
    Check(open_failed && roots.empty() && opens == 3, "failed open must release temp roots and not poison cache");
    fail_open = false;
    Check(replacement.Load("failed.bundle", "model", &bundle_type).object == &loaded_asset && opens == 4,
          "a subsequent open after failure must succeed");
    alive = false;
    Check(replacement.Close() && roots.empty(), "cleanup after retry must drain all roots");
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
