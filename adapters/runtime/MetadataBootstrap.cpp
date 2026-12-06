#include "../../src/metadata/MetadataConnection.hpp"
#include <hksr/native/LoadedModule.hpp>
#include "runtime/DiagnosticTrace.hpp"
#include "LoadedGameModules.hpp"
#include <hksr/runtime/RuntimeThread.hpp>
#include "RuntimeDomain.hpp"
#include "../../src/runtime/RuntimeInitialization.hpp"
#include "RuntimeInitializationLocator.hpp"
#include <hksr/native/UnityMetadataLocator.hpp>
#include <Windows.h>
#include <cstring>
#include <stdexcept>
#include <mutex>

namespace hksr::api::detail {
using namespace native;
namespace {
using Module = LoadedModule;
void** UnityTable(const Module& unity) {
    // Called by the periodic readiness check: locate once per loaded image,
    // not once per Present/poll. The loaded PE supplies executable bounds.
    static std::mutex mutex;
    static unsigned char* located_base = nullptr;
    static void** cached = nullptr;
    std::lock_guard<std::mutex> lock(mutex);
    if (located_base == unity.base && cached)
        return cached;
    located_base = unity.base;
    cached = nullptr;
    std::vector<std::vector<unsigned char>> storage;
    std::vector<MetadataCodeSection> code;
    for (const auto& section : unity.sections) {
        if (!(section.Characteristics & IMAGE_SCN_MEM_EXECUTE))
            continue;
        storage.emplace_back(section.Misc.VirtualSize);
        auto& bytes = storage.back();
        if (!CopyMemoryChecked(bytes.data(), unity.base + section.VirtualAddress, bytes.size()))
            continue;
        code.push_back({bytes.data(), bytes.size(), section.VirtualAddress});
    }
    const auto locations =
        LocateUnityMetadataTables(code, unity.size, [&](std::uint32_t rva, void* out, std::size_t size) {
            return rva <= unity.size && size <= unity.size - rva && CopyMemoryChecked(out, unity.base + rva, size);
        });
    for (const auto& location : locations) {
        // Multiple call sites using the same table are not a conflict.
        auto** table = reinterpret_cast<void**>(unity.base + location.table);
        if (cached && cached != table) {
            cached = nullptr;
            break;
        }
        cached = table;
    }
    return cached;
}
bool BindTable(void** table, const Module& game, MetadataFunctions* result, ObjectFunctions* objects,
               std::vector<std::string>* errors) {
    *result = {};
    *objects = {};
    struct Slot {
        std::size_t index;
        const char* name;
        void** output;
    };
    Slot slots[] = {
        {63, "domain_get", &result->domain_get},
        {65, "domain_get_assemblies", &result->domain_get_assemblies},
        {22, "assembly_get_image", &result->assembly_get_image},
        {169, "image_class_count", &result->image_class_count},
        {170, "image_get_class", &result->image_get_class},
        {37, "class_get_name", &result->class_get_name},
        {39, "class_get_namespace", &result->class_get_namespace},
        {35, "class_get_methods", &result->class_get_methods},
        {117, "method_get_name", &result->method_get_name},
        {116, "method_return_type", &result->method_return_type},
        {123, "method_param_count", &result->method_param_count},
        {124, "method_get_param", &result->method_get_param},
        {161, "type_get_name", &result->type_get_name},
        {13, "release_type_name", &result->release_type_name},
        {40, "class_get_parent", &result->class_get_parent},
        {31, "class_get_fields", &result->class_get_fields},
        {73, "field_get_name", &result->field_get_name},
        {76, "field_get_type", &result->field_get_type},
        {75, "field_get_offset", &result->field_get_offset},
        {72, "field_get_flags", &result->field_get_flags},
        {49, "class_from_type", &result->class_from_type},
        {147, "string_new", &objects->string_new},
        {130, "object_new", &objects->object_new},
        // Class-to-reflection conversion uses the class type descriptor.
        {51, "class_get_type", &objects->class_get_type},
        {158, "type_get_object", &objects->type_get_object},
    };
    for (const auto& slot : slots) {
        void* entry = nullptr;
        if (!table || !CopyMemoryChecked(&entry, table + slot.index, sizeof(entry)) || !game.Executable(entry))
            errors->push_back(std::string(slot.name) + " is unavailable");
        else
            *slot.output = entry;
    }
    // Only domain/image access is needed to construct the provider. Inventory,
    // names, fields and methods are independent operations, qualified on use.
    return result->domain_get && result->domain_get_assemblies && result->assembly_get_image;
}
}
namespace {
MetadataConnection Connect(const Module& game, const Module& unity) {
    MetadataFunctions functions{};
    ObjectFunctions objects{};
    std::vector<std::string> errors;
    if (!BindTable(UnityTable(unity), game, &functions, &objects, &errors)) {
        std::string message = "Unity API table cannot access the current domain/images.";
        for (const auto& error : errors)
            message += "\n" + error;
        throw std::runtime_error(message);
    }
    // MethodInfo layout is an adapter contract, not an image identity test.
    // The basic metadata service no longer depends on SpringManager probes.
    return {functions, {8, 42}, [game](void* address) { return game.Executable(address); }, errors, objects};
}
}
MetadataConnection ConnectRuntimeMetadata() {
    DiagnosticScope trace("adapter.metadata.connect");
    return Connect(GameModule(), UnityModule());
}
native::MetadataTypeLookup ConnectRuntimeTypeLookup() {
    DiagnosticScope trace("adapter.metadata.named-lookup");
    const auto game = GameModule();
    auto** table = UnityTable(UnityModule());
    void* entry = nullptr;
    if (table && CopyMemoryChecked(&entry, table + 28, sizeof(entry)) && game.Executable(entry))
        return {entry};
    return {};
}
RuntimeThreadMethods ThreadConnection() {
    const auto game = GameModule();
    const auto unity = UnityModule();
    auto read = [&](void** table) {
        RuntimeThreadMethods out;
        struct Slot {
            std::size_t index;
            const char* name;
            void** result;
        };
        const Slot slots[] = {{63, "domain_get", &out.domain},
                              {153, "thread_current", &out.current},
                              {154, "thread_attach", &out.attach},
                              {155, "thread_detach", &out.detach}};
        for (const auto& slot : slots) {
            void* value = nullptr;
            if (table && CopyMemoryChecked(&value, table + slot.index, sizeof(value)) && game.Executable(value))
                *slot.result = value;
            else
                out.binding_errors.push_back(std::string(slot.name) + " unavailable");
        }
        return out;
    };
    auto selected = read(UnityTable(unity));
    // Keep independently available Unity entries; borrowing an existing engine
    // attachment only needs current, not every metadata or allocator operation.
    return selected;
}
RuntimeAvailabilityResult Availability() {
    if (!GetModuleHandleW(L"GameAssembly.dll") || !GetModuleHandleW(L"UnityPlayer.dll"))
        return {RuntimeAvailability::WaitingModules, {}};
    try {
        const auto game = GameModule();
        const auto unity = UnityModule();
        auto** table = UnityTable(unity);
        if (!table)
            return {RuntimeAvailability::Unsupported, "known Unity API table instruction is unavailable"};
        void* initialize = nullptr;
        if (!CopyMemoryChecked(&initialize, table, sizeof(initialize)))
            return {RuntimeAvailability::Unsupported, "runtime initialization entry cannot be read"};
        if (!initialize)
            return {RuntimeAvailability::WaitingTable, {}};
        if (!game.Executable(initialize))
            return {RuntimeAvailability::Unsupported, "runtime initialization entry is not executable"};
        // Bounded reads (two wrapper calls), cached after the populated entry is
        // seen. Do not scan the 500MB image or invoke init/GC registration here.
        static std::mutex location_mutex;
        static void* located_entry = nullptr;
        static std::optional<RuntimeInitializationLocation> location;
        std::optional<RuntimeInitializationLocation> selected;
        {
            std::lock_guard<std::mutex> lock(location_mutex);
            if (located_entry != initialize) {
                located_entry = initialize;
                const auto kernel = GetModuleHandleW(L"kernel32.dll");
                location = LocateRuntimeInitialization(
                    static_cast<std::uint32_t>(static_cast<unsigned char*>(initialize) - game.base), game.size,
                    [&](std::uint32_t rva, void* out, std::size_t size) {
                        return rva <= game.size && size <= game.size - rva &&
                               CopyMemoryChecked(out, game.base + rva, size);
                    },
                    reinterpret_cast<std::uintptr_t>(GetProcAddress(kernel, "EnterCriticalSection")),
                    reinterpret_cast<std::uintptr_t>(GetProcAddress(kernel, "LeaveCriticalSection")));
            }
            selected = location;
        }
        if (!selected)
            return {RuntimeAvailability::Unsupported,
                    "official runtime initialization synchronization could not be resolved"};
        const auto initialized =
            ObserveInitialization(reinterpret_cast<CRITICAL_SECTION* const*>(game.base + selected->mutex_slot),
                                  reinterpret_cast<const int*>(game.base + selected->count));
        if (initialized != RuntimeAvailability::Available)
            return {initialized, initialized == RuntimeAvailability::Unsupported
                                     ? "official runtime initialization observation faulted"
                                     : "waiting for official runtime initialization to complete"};
        // Availability observes the domain only. Thread attachment resolves
        // its own dependency set; optional attachment entries do not decide
        // whether an already initialized domain exists.
        const std::size_t slots[] = {63, 65};
        void* values[2]{};
        for (std::size_t i = 0; i < 2; ++i) {
            if (!CopyMemoryChecked(&values[i], table + slots[i], sizeof(void*)))
                return {RuntimeAvailability::Unsupported, "Unity API table cannot be read"};
            if (!values[i])
                return {RuntimeAvailability::WaitingTable, {}};
            if (!game.Executable(values[i]))
                return {RuntimeAvailability::Unsupported, "API table points outside known game code"};
        }
        auto result = ObserveDomain(values[0], values[1]);
        if (result.state == RuntimeAvailability::Available)
            result.error = ImageDiagnostic(game, unity);
        return result;
    } catch (const std::exception& e) {
        return {RuntimeAvailability::Unsupported, e.what()};
    }
}
}
namespace hksr::api {
RuntimeThreadMethods ResolveRuntimeThreadMethods() {
    return detail::ThreadConnection();
}
RuntimeAvailabilityResult ObserveRuntimeAvailability() {
    if (!GetModuleHandleW(L"GameAssembly.dll") || !GetModuleHandleW(L"UnityPlayer.dll"))
        return {RuntimeAvailability::WaitingModules, {}};
    try {
        return detail::Availability();
    } catch (const std::exception& e) {
        return {RuntimeAvailability::Unsupported, e.what()};
    }
}
}
