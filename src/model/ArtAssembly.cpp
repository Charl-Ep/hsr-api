#include <hksr/model/ArtAssembly.hpp>
#include <hksr/metadata/RuntimeMetadata.hpp>
#include <hksr/unity/OwnedUnityObjects.hpp>
#include "../../adapters/model/ArtAssemblyBindings.hpp"
#include "../runtime/RuntimeResident.hpp"
#include <stdexcept>

namespace hksr::api {
struct ArtAssemblySession::State {
    std::shared_ptr<RuntimeMetadata> metadata;
    ReferenceMethods references;
    UnityLifetimeMethods lifetime;
    LocalAssetBundle::Factory bundle_factory;
    detail::ArtAssemblyLease lease;
    bool built = false;

    State(std::shared_ptr<RuntimeMetadata> m, ReferenceMethods refs, UnityLifetimeMethods life,
          LocalAssetBundle::Factory bundles)
        : metadata(std::move(m)), references(refs), lifetime(life), bundle_factory(std::move(bundles)) {}
};

ArtAssemblySession::Factory ArtAssemblySession::Bind(RuntimeMetadata& metadata) {
    auto runtime = detail::RetainRuntimeMetadata(metadata);
    const auto references = ResolveGcMethods(metadata);
    const auto lifetime = ResolveUnityLifetimeMethods(metadata);
    auto bundles = LocalAssetBundle::Bind(metadata);
    return [runtime = std::move(runtime), references, lifetime, bundles = std::move(bundles)] {
        auto state = std::make_unique<State>(runtime, references, lifetime, bundles);
        return std::unique_ptr<ArtAssemblySession>(new ArtAssemblySession(std::move(state)));
    };
}

ArtAssemblySession::ArtAssemblySession(std::unique_ptr<State> state) : state_(state.release()) {}
ArtAssemblySession::~ArtAssemblySession() { delete state_; }

ArtAssemblyResult ArtAssemblySession::Build(const ArtAssemblyInput& input) {
    auto& s = *state_;
    if (s.built)
        throw std::logic_error("ArtAssemblySession is single-use");
    s.built = true;
    return detail::BuildIndependentArt(*s.metadata, s.references, s.lifetime, input, s.lease, s.bundle_factory);
}

void* ArtAssemblySession::Art() const noexcept { return state_ ? state_->lease.art : nullptr; }

bool ArtAssemblySession::Close() {
    if (!state_)
        return true;
    auto& s = *state_;
    bool ok = true;
    if (s.lease.owned) {
        for (const auto& st : s.lease.owned->CloseAll())
            if (!st.complete)
                ok = false;
    }
    if (!ok)
        return false;
    s.lease.art = nullptr;
    s.lease.art_id = 0;
    if (s.lease.avatar_bundle) {
        if (!s.lease.avatar_bundle->Close())
            return false;
        s.lease.avatar_bundle.reset();
    }
    return true;
}
} // namespace hksr::api
