#pragma once
#include "MetadataReader.hpp"

namespace hksr::api::native {
// Adapter-owned, already qualified native table and layout. This entry does
// not discover/validate a game build or enable actor/runtime services. The
// table, domain and callback dependencies must outlive the returned provider.
class MetadataProvider {
  public:
    HKSR_API static std::unique_ptr<RuntimeMetadata> Open(MetadataConnection connection);
    // Production provider: named queries use the supplied official lookup API;
    // missing targets never trigger a full-domain inventory.
    HKSR_API static std::unique_ptr<RuntimeMetadata> OpenNamed(MetadataConnection connection, MetadataTypeLookup lookup);
    // Current-process IL2CPP type descriptor, not a class or managed object.
    // The caller establishes its provenance and keeps any owner alive.
    HKSR_API static RuntimeType FromTypeDescriptor(RuntimeMetadata& provider, void* descriptor);
};
}
