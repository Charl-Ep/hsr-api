#include "PresentationDeclarations.hpp"
#include "runtime/DiagnosticTrace.hpp"
#include <exception>
#include "../model/MaterialConsumerBindings.hpp"
#include "../../src/runtime/RuntimeResident.hpp"
#include "../../src/animation/ActorExpressionProfileNative.hpp"

namespace hksr::api {
namespace {
PresentationBindings ResolveBindings(RuntimeMetadata& metadata) {
    native::DiagnosticScope trace("presentation.declarations.resolve");
    auto out = detail::ResolvePresentationDeclarations(
        metadata, [&](const char* ns, const char* type) { return metadata.ReadFields(ns, type); });
    try {
        out.event_list = ResolveReturnedReferenceList(metadata, out.events.records, "LDMKDJJLOIL");
    } catch (const std::exception& e) {
        out.errors.push_back(std::string("event list: ") + e.what());
    }
    out.errors.insert(out.errors.end(), out.event_list.binding_errors.begin(), out.event_list.binding_errors.end());
    try {
        out.skinning = ResolveMeshSkinning(metadata);
    } catch (const std::exception& e) {
        out.errors.push_back(std::string("skinning: ") + e.what());
    }
    return out;
}
} // namespace
PresentationBindings ResolvePresentationBindings(RuntimeMetadata &metadata) {
    native::DiagnosticScope trace("presentation.bindings.resolve");
    auto out = ResolveBindings(metadata);
    try {
        auto runtime = detail::RetainRuntimeMetadata(metadata);
        out.material_consumers = [runtime, scene = out.scene, arrays = out.arrays, entities = out.entity,
                                  lifetime = out.lifetime, refs = out.references] {
            return detail::MakeMaterialConsumerDrain(
                detail::MakeNativeMaterialConsumerPort(runtime, scene, arrays, entities, lifetime), refs);
        };
        out.expression_profiles = [runtime, refs = out.references, entities = out.entity,
                                   lifetime = out.lifetime] {
            return detail::CreateNativeActorExpressionProfile(runtime, refs, entities, lifetime);
        };
    } catch (const std::exception &error) {
        out.errors.push_back(std::string("material consumer provider: ") + error.what());
    }
    return out;
}
}
