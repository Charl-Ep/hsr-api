#include "../support/NativeMetadataFixture.hpp"
#include <hksr/native/MetadataProvider.hpp>

using namespace hksr::api;
using namespace hksr::api::native;
namespace {
struct Class { const char* space; const char* name; };
Class wanted{"Game", "Wanted"}, other{"Game", "Other"}, duplicate{"Game", "Wanted"}, helper{"", "Inner"};
int images[3]{}, query_calls = 0, class_reads = 0;
bool ambiguous = false, bad_image = false;
void** __fastcall Assemblies(void*, std::size_t* count) {
    static void* entries[] = {&images[0], &images[1], &images[2]};
    *count = 3;
    return entries;
}
void* __fastcall Image(void* assembly) { return assembly; }
std::size_t __fastcall Count(void* image) { return image == &images[2] ? 0u : 1u; }
void* __fastcall At(void* image, std::size_t) {
    ++class_reads;
    return image == &images[0] ? &wanted : &other;
}
const char* __fastcall Name(Class* klass) { return klass->name; }
const char* __fastcall Space(Class* klass) { return klass->space; }
void* __fastcall Parent(void*, void*) { return nullptr; }
void* __fastcall FieldTypeClass(void*) { return &helper; }
void* __fastcall Find(void* image, const char* space, const char* name) {
    ++query_calls;
    if (bad_image && image == &images[2])
        RaiseException(0xe0123456, 0, 0, nullptr);
    if (std::strcmp(space, "Game") != 0)
        return nullptr;
    if (std::strcmp(name, "Wanted") == 0) {
        if (image == &images[0]) return &wanted;
        if (ambiguous && image == &images[1]) return &duplicate;
    }
    return std::strcmp(name, "Other") == 0 && image == &images[1] ? &other : nullptr;
}
MetadataConnection Connection() {
    using namespace hksr::test;
    return {{Pointer(Domain), Pointer(Assemblies), Pointer(Image), Pointer(Count), Pointer(At), Pointer(Name),
             Pointer(Space), Pointer(NextMethod), Pointer(hksr::test::Name), Pointer(Returns), Pointer(ParamCount),
             Pointer(Param), Pointer(TypeName), Pointer(Release), Pointer(Parent), Pointer(Field), Pointer(FieldName),
             Pointer(FieldType), Pointer(FieldOffset), Pointer(FieldTypeClass), Pointer(FieldFlags)},
            {8, 42}, [](void* code) { return code == &executable; }, {}};
}
}
int main() {
    using hksr::test::Check;
    using hksr::test::Pointer;
    auto connection = Connection();
    // Production does not require enumeration functions to open or find types.
    connection.functions.image_class_count = nullptr;
    connection.functions.image_get_class = nullptr;
    auto provider = MetadataProvider::OpenNamed(connection, {Pointer(Find)});
    Check(query_calls == 0 && class_reads == 0);
    auto kind = provider->FindType("Game", "Wanted");
    Check(provider->TypeName(kind).name == "Wanted" && query_calls == 3 && class_reads == 0);
    provider->FindType("Game", "Wanted");
    Check(query_calls == 3); // Successful results are cached in this provider.
    bool absent = false;
    try { provider->FindType("Game", "Missing"); }
    catch (const std::runtime_error&) { absent = true; }
    Check(absent && class_reads == 0);
    Check(provider->TypeName(provider->FindType("Game", "Other")).name == "Other");
    hksr::test::FakeMethod method{};
    method.code = &hksr::test::executable;
    method.name = "Play";
    method.result = "System.Boolean";
    method.flags = 0x10;
    hksr::test::methods = {&method};
    Check(provider->Resolve("Game", "Wanted", "Play", "System.Boolean", {}, MethodKind::Static).metadata == &method);
    bool contract = false;
    try { provider->Resolve("Game", "Wanted", "Play", "System.Int32", {}, MethodKind::Static); }
    catch (const std::runtime_error&) { contract = true; }
    Check(contract && class_reads == 0);
    const auto before = query_calls;
    const auto fields = provider->ObserveFields(kind);
    auto nested = provider->FieldType(fields.fields.at(0).field);
    Check(provider->TypeName(nested).name == "Inner" && query_calls == before);
    auto unbound = MetadataProvider::OpenNamed(connection, {});
    absent = false;
    try { unbound->FindType("Game", "Wanted"); }
    catch (const std::runtime_error&) { absent = true; }
    Check(absent && query_calls == before && class_reads == 0);
    struct Object { void* klass; } object{&wanted};
    Check(unbound->ReadObjectTypeName(&object).name == "Wanted");
    ambiguous = true;
    auto duplicated = MetadataProvider::OpenNamed(connection, {Pointer(Find)});
    absent = false;
    try { duplicated->FindType("Game", "Wanted"); }
    catch (const std::runtime_error&) { absent = true; }
    Check(absent && class_reads == 0);
    Check(duplicated->TypeName(duplicated->FindType("Game", "Other")).name == "Other");
    ambiguous = false;
    bad_image = true;
    auto partial = MetadataProvider::OpenNamed(connection, {Pointer(Find)});
    Check(partial->TypeName(partial->FindType("Game", "Wanted")).name == "Wanted" && class_reads == 0);
    bad_image = false;
    // Full discovery remains an explicit NativeSupport operation for tools.
    auto inventory = MetadataProvider::Open(Connection());
    Check(inventory->TypeCount() == 2 && class_reads == 2);
    std::cout << "Native named lookup, local caching, no census fallback, handle-derived types and isolated failures passed.\n";
}
