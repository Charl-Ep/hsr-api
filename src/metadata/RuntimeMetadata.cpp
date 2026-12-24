#include <hksr/metadata/RuntimeMetadata.hpp>
#include "MetadataConnection.hpp"
#include "MetadataTypeIndex.hpp"
#include "MetadataCache.hpp"
#include <hksr/native/MetadataProvider.hpp>
#include "runtime/DiagnosticTrace.hpp"
#include <map>
#include <stdexcept>
#include <utility>
#include <iterator>
#include <atomic>
#include <mutex>

namespace hksr::api {
struct RuntimeMetadata::Storage {
    native::NativeMetadataReader reader;
    std::vector<native::NativeType> types;
    detail::MetadataTypeIndex names;
    detail::MetadataCache<void *, native::NativeType> descriptions;
    detail::MetadataCache<void *, native::NativeType> parents;
    detail::MetadataCache<void *, native::FieldObservations> observed_fields;
    detail::MetadataCache<void *, DeclaredType> methods;
    detail::MetadataCache<std::pair<void *, bool>, std::vector<DeclaredField>> fields;
    std::vector<std::string> unavailable;
    native::ObjectFunctions objects;
    native::MetadataTypeLookup lookup;
    std::once_flag inventory_once;
    std::atomic<bool> inventory_ready{false};
    std::mutex errors_mutex;
    detail::MetadataCache<std::pair<std::string, std::string>, native::NativeType> selected_types;
    Storage(native::MetadataConnection connection, native::MetadataTypeLookup functions)
        : reader(connection), unavailable(std::move(connection.unavailable_operations)), objects(connection.objects),
          lookup(functions) {}
    void Inventory() {
        std::call_once(inventory_once, [this] {
            auto observed = reader.ObserveTypes();
            types = std::move(observed.types);
            {
                std::lock_guard<std::mutex> lock(errors_mutex);
                unavailable.insert(unavailable.end(), std::make_move_iterator(observed.errors.begin()),
                                   std::make_move_iterator(observed.errors.end()));
            }
            native::DiagnosticScope trace("metadata.types.index");
            detail::MetadataTypeIndex discovered_names;
            for (std::size_t i = 0; i < types.size(); ++i) {
                discovered_names.Add(types[i].name_space, types[i].name, i);
                descriptions.Seed(types[i].type, types[i]);
            }
            names = std::move(discovered_names);
            trace.Detail("types=" + std::to_string(types.size()));
            inventory_ready.store(true);
        });
    }
    native::NativeType Describe(void *klass) {
        return descriptions.Get(klass, [&] { return reader.DescribeType(klass); });
    }
    native::NativeType Find(const char *space, const char *name) {
        return selected_types.Get({space, name}, [&] {
            native::NativeType selected;
            if (lookup.class_from_name)
                selected = reader.FindType(lookup, space, name);
            else if (inventory_ready.load())
                selected = types.at(names.Find(space, name));
            else
                throw std::runtime_error("native named type lookup is unavailable");
            descriptions.Seed(selected.type, selected);
            return selected;
        });
    }
    const DeclaredType &DeclaredMethods(const native::NativeType &match) {
        return methods.Get(match.type, [&] {
            auto observed = reader.ObserveDeclaredMethods(match);
            DeclaredType result{match.name_space, match.name, {}};
            result.iteration_error = std::move(observed.iteration_error);
            for (auto &row : observed.methods) {
                if (row.error.empty())
                    result.methods.push_back(std::move(row.declaration));
                else
                    result.method_issues.push_back(
                        {std::move(row.declaration), std::move(row.error), row.parameter_count});
            }
            return result;
        });
    }
};
RuntimeMetadata::RuntimeMetadata(Storage *storage) : storage_(storage) {}
RuntimeMetadata::~RuntimeMetadata() {
    delete storage_;
}
std::unique_ptr<RuntimeMetadata> RuntimeMetadata::Open() {
    return native::MetadataProvider::OpenNamed(detail::ConnectRuntimeMetadata(), detail::ConnectRuntimeTypeLookup());
}
std::unique_ptr<RuntimeMetadata> native::MetadataProvider::Open(MetadataConnection connection) {
    auto storage = std::make_unique<RuntimeMetadata::Storage>(std::move(connection), native::MetadataTypeLookup{});
    storage->Inventory();
    auto result = std::unique_ptr<RuntimeMetadata>(new RuntimeMetadata(storage.get()));
    storage.release();
    return result;
}
std::unique_ptr<RuntimeMetadata> native::MetadataProvider::OpenNamed(MetadataConnection connection,
                                                                     MetadataTypeLookup lookup) {
    auto storage = std::make_unique<RuntimeMetadata::Storage>(std::move(connection), lookup);
    auto result = std::unique_ptr<RuntimeMetadata>(new RuntimeMetadata(storage.get()));
    storage.release();
    return result;
}
Method RuntimeMetadata::Resolve(const char *space, const char *type, const char *name, const char *result,
                                std::initializer_list<const char *> parameters, MethodKind kind) {
    return MetadataResolver::Resolve(storage_->DeclaredMethods(storage_->Find(space, type)), name, result, parameters, kind);
}
DeclaredType RuntimeMetadata::ReadType(const char *space, const char *name) {
    return storage_->DeclaredMethods(storage_->Find(space, name));
}
std::vector<DeclaredField> RuntimeMetadata::ReadFields(const char *space, const char *name, bool include_parents) {
    return ReadFields(FindType(space, name), include_parents);
}
std::size_t RuntimeMetadata::TypeCount() const {
    storage_->Inventory();
    return storage_->types.size();
}
RuntimeCodeEntries RuntimeMetadata::ReadCodeEntries(std::size_t index) const {
    storage_->Inventory();
    return storage_->reader.ReadCodeEntries(storage_->types.at(index));
}
DeclaredType RuntimeMetadata::ReadTypeAt(std::size_t index) {
    storage_->Inventory();
    return storage_->DeclaredMethods(storage_->types.at(index));
}
RuntimeType RuntimeMetadata::TypeAt(std::size_t index) {
    storage_->Inventory();
    return {storage_->types.at(index).type, this};
}
RuntimeType RuntimeMetadata::ParentType(RuntimeType type) {
    const auto klass = CheckedClass(type);
    const auto parent =
        storage_->parents.Get(klass, [&] { return storage_->reader.ParentType(storage_->Describe(klass)); });
    return parent.type ? RuntimeType{parent.type, this} : RuntimeType{};
}
RuntimeTypeName RuntimeMetadata::TypeName(RuntimeType type) {
    const auto declaration = storage_->Describe(CheckedClass(type));
    return {declaration.name_space, declaration.name};
}
bool RuntimeMetadata::TypeDerivesFrom(RuntimeType type, RuntimeType base) {
    return storage_->reader.DerivesFrom(CheckedClass(type), CheckedClass(base));
}
RuntimeFields RuntimeMetadata::ObserveFields(RuntimeType type) {
    const auto klass = CheckedClass(type);
    const auto &observed =
        storage_->observed_fields.Get(klass, [&] { return storage_->reader.ObserveFields(storage_->Describe(klass)); });
    RuntimeFields result;
    result.iteration_error = observed.iteration_error;
    for (const auto &row : observed.fields)
        result.fields.push_back(
            {RuntimeField{row.metadata, type, this}, row.declaration, row.error, row.offset_observed});
    return result;
}
RuntimeType RuntimeMetadata::DeclaringType(RuntimeField field) const {
    if (field.provider_ != this || !field.metadata_)
        throw std::invalid_argument("runtime field belongs to another provider or is empty");
    CheckedClass(field.owner_);
    return field.owner_;
}
RuntimeMethods RuntimeMetadata::ObserveMethods(RuntimeType type) {
    return storage_->reader.ObserveDeclaredMethods(storage_->Describe(CheckedClass(type)));
}
RuntimeCodeEntries RuntimeMetadata::ReadCodeEntries(RuntimeType type) const {
    return storage_->reader.ReadCodeEntries(storage_->Describe(CheckedClass(type)));
}
RuntimeType native::MetadataProvider::FromTypeDescriptor(RuntimeMetadata &provider, void *descriptor) {
    return {provider.storage_->reader.FromTypeDescriptor(descriptor).type, &provider};
}
RuntimeType RuntimeMetadata::FieldType(RuntimeField field) {
    DeclaringType(field);
    return {storage_->reader.FieldType(field.metadata_).type, this};
}
std::vector<RuntimeTypeName> RuntimeMetadata::TypeNames() const {
    storage_->Inventory();
    std::vector<RuntimeTypeName> result;
    result.reserve(storage_->types.size());
    for (const auto &type : storage_->types)
        result.push_back({type.name_space, type.name});
    return result;
}
std::vector<std::string> RuntimeMetadata::UnavailableOperations() const {
    std::lock_guard<std::mutex> lock(storage_->errors_mutex);
    return storage_->unavailable;
}
ObjectResult RuntimeMetadata::NewStringUtf8(const char *text) {
    return native::NewString(storage_->objects, text);
}
ObjectResult RuntimeMetadata::AllocateObject(const char *space, const char *name) {
    return native::AllocateObject(storage_->objects, storage_->Find(space, name).type);
}
ObjectResult RuntimeMetadata::ManagedType(const char *space, const char *name) {
    return native::TypeObject(storage_->objects, storage_->Find(space, name).type);
}
void *RuntimeMetadata::CheckedClass(RuntimeType type) const {
    if (type.provider_ != this || !type.klass_)
        throw std::invalid_argument("runtime type belongs to another provider or is empty");
    return type.klass_;
}
RuntimeType RuntimeMetadata::FindType(const char *space, const char *name) {
    return {storage_->Find(space, name).type, this};
}
std::vector<RuntimeType> RuntimeMetadata::FindTypesInSameImage(RuntimeType anchor, const char *name) {
    std::vector<RuntimeType> out;
    if (!anchor || !name || !name[0])
        return out;
    const auto &desc = storage_->Describe(CheckedClass(anchor));
    if (!desc.image)
        return out;
    const auto matches = storage_->reader.FindTypesInImage(desc.image, name);
    out.reserve(matches.size());
    for (const auto &match : matches) {
        storage_->descriptions.Seed(match.type, match);
        out.push_back(RuntimeType{match.type, this});
    }
    return out;
}
RuntimeType RuntimeMetadata::ParameterType(Method method, unsigned index) {
    return {storage_->reader.ParameterType(method, index).type, this};
}
RuntimeType RuntimeMetadata::ReturnType(Method method) {
    return {storage_->reader.ReturnType(method).type, this};
}
RuntimeType RuntimeMetadata::ObjectType(void *object) {
    // Qualified IL2CPP object-header contract, not a
    // portable Unity ABI. Names/declarations are subsequently read by the API.
    void *klass = nullptr;
    if (!object || !native::CopyMemoryChecked(&klass, object, sizeof(klass)) || !klass)
        throw std::runtime_error("managed object class unavailable");
    storage_->Describe(klass);
    return {klass, this};
}
DeclaredType RuntimeMetadata::ReadObjectType(void *object) {
    return ReadType(ObjectType(object));
}
RuntimeTypeName RuntimeMetadata::ReadObjectTypeName(void *object) {
    const auto &type = storage_->Describe(CheckedClass(ObjectType(object)));
    return {type.name_space, type.name};
}
std::vector<DeclaredField> RuntimeMetadata::ReadObjectFields(void *object) {
    return ReadFields(ObjectType(object));
}
bool RuntimeMetadata::TypeDerivesFrom(const char *space, const char *name, const char *base_space,
                                      const char *base_name) {
    return storage_->reader.DerivesFrom(storage_->Find(space, name).type, storage_->Find(base_space, base_name).type);
}
DeclaredType RuntimeMetadata::ReadType(RuntimeType type) {
    return storage_->DeclaredMethods(storage_->Describe(CheckedClass(type)));
}
std::vector<DeclaredField> RuntimeMetadata::ReadFields(RuntimeType type, bool include_parents) {
    const auto key = std::make_pair(CheckedClass(type), include_parents);
    return storage_->fields.Get(key, [&] {
        return storage_->reader.ReadFields(storage_->Describe(key.first), include_parents, [&](const auto &owner) {
            return storage_->observed_fields.Get(owner.type, [&] { return storage_->reader.ObserveFields(owner); });
        });
    });
}
Method RuntimeMetadata::Resolve(RuntimeType type, const char *name, const char *result,
                                std::initializer_list<const char *> parameters, MethodKind kind) {
    return MetadataResolver::Resolve(storage_->DeclaredMethods(storage_->Describe(CheckedClass(type))), name, result, parameters,
                                     kind);
}
ObjectResult RuntimeMetadata::AllocateObject(RuntimeType type) {
    return native::AllocateObject(storage_->objects, CheckedClass(type));
}
ObjectResult RuntimeMetadata::ManagedType(RuntimeType type) {
    return native::TypeObject(storage_->objects, CheckedClass(type));
}
} // namespace hksr::api
