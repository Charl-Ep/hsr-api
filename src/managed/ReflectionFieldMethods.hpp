#pragma once
#include <hksr/metadata/MethodResolver.hpp>
#include <hksr/metadata/RuntimeMetadata.hpp>
#include <cstddef>
#include <stdexcept>
#include <string>

namespace hksr::api::detail {
inline Method ResolveReflectionFieldLookup(MethodResolver& source) {
    return source.Resolve("System", "RuntimeType", "GetField", "System.Reflection.FieldInfo",
                          {"System.String", "System.Reflection.BindingFlags"});
}

struct ReflectionFieldAccessMethods {
    Method get_value;
    Method set_value;
    Method get_field_type;
};

inline Method ResolveMethodOnHierarchy(RuntimeMetadata& metadata, RuntimeType type, const char* name,
                                       const char* result, std::initializer_list<const char*> parameters,
                                       MethodKind kind = MethodKind::Instance) {
    constexpr std::size_t kMaxDepth = 32;
    RuntimeType current = type;
    for (std::size_t depth = 0; current && depth < kMaxDepth; ++depth) {
        try {
            const auto resolved = metadata.Resolve(current, name, result, parameters, kind);
            if (resolved.code)
                return resolved;
        } catch (const std::runtime_error&) {
        }
        const auto parent = metadata.ParentType(current);
        if (parent == current)
            break;
        current = parent;
    }
    throw std::runtime_error(std::string("concrete method unavailable on runtime hierarchy: ") + name);
}

inline ReflectionFieldAccessMethods ResolveReflectionFieldAccessMethods(RuntimeMetadata& metadata,
                                                                        void* field_object) {
    const auto concrete = metadata.ObjectType(field_object);
    return {ResolveMethodOnHierarchy(metadata, concrete, "GetValue", "System.Object", {"System.Object"}),
            ResolveMethodOnHierarchy(metadata, concrete, "SetValue", "System.Void",
                                     {"System.Object", "System.Object"}),
            ResolveMethodOnHierarchy(metadata, concrete, "get_FieldType", "System.Type", {})};
}
}
