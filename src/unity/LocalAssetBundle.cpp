#include <hksr/unity/LocalAssetBundle.hpp>
#include <hksr/metadata/RuntimeMetadata.hpp>
#include <hksr/managed/ManagedRoots.hpp>
#include <hksr/native/Invocation.hpp>
#include "../../adapters/unity/LocalAssetBundleMethods.hpp"
#include "../../adapters/unity/UnityObjectMethods.hpp"
#include "../runtime/RuntimeResident.hpp"
#include <map>
#include <stdexcept>
#include <vector>

namespace hksr::api {
namespace {
struct Bundle {
    explicit Bundle(ReferenceMethods methods) : roots(methods) {}
    ManagedRoots roots;
    void* object = nullptr;
    ManagedRootId bundle_root = 0;
    unsigned users = 1;
    bool retiring = false, unload_returned = false;
};
// All access occurs on the engine thread and the game indexes bundles by file.
std::map<std::string, std::unique_ptr<Bundle>>& Bundles() {
    static auto* bundles = new std::map<std::string, std::unique_ptr<Bundle>>;
    return *bundles;
}
}
struct LocalAssetBundle::State {
    std::shared_ptr<RuntimeMetadata> metadata;
    ReferenceMethods references;
    Method alive;
    ManagedRoots roots;
    std::vector<ManagedRootId> inputs;
    detail::LocalAssetBundleMethods methods;
    Bundle* bundle = nullptr;
    std::string file;
    State(std::shared_ptr<RuntimeMetadata> m, ReferenceMethods r, Method alive_method,
          detail::LocalAssetBundleMethods bindings)
        : metadata(std::move(m)), references(r), alive(alive_method), roots(r), methods(bindings) {}
};
LocalAssetBundle::Factory LocalAssetBundle::Bind(RuntimeMetadata& metadata) {
    auto runtime = detail::RetainRuntimeMetadata(metadata);
    const auto references = ResolveGcMethods(metadata);
    const auto alive = detail::ResolveUnityObjectAlive(metadata);
    const auto methods = detail::ResolveLocalAssetBundleMethods(metadata);
    return [runtime = std::move(runtime), references, alive, methods] {
        auto state = std::make_unique<State>(runtime, references, alive, methods);
        return std::unique_ptr<LocalAssetBundle>(new LocalAssetBundle(std::move(state)));
    };
}
LocalAssetBundle::LocalAssetBundle(std::unique_ptr<State> state) : state_(state.release()) {}
LocalAssetBundle::LocalAssetBundle(std::shared_ptr<RuntimeMetadata> m, ReferenceMethods r, UnityLifetimeMethods life)
    : LocalAssetBundle(std::make_unique<State>(m, r, life.alive, detail::ResolveLocalAssetBundleMethods(*m))) {}
LocalAssetBundle::~LocalAssetBundle() { delete state_; }
ObjectResult LocalAssetBundle::Load(const std::string& file, const std::string& address, void* type) {
    auto& s = *state_;
    if (s.bundle && (file != s.file || s.bundle->retiring))
        throw std::logic_error("local bundle lease already bound or retiring");
    auto release_temp = [&](ManagedRootId id) {
        if (!id)
            return;
        if (s.roots.Release(id).complete)
            s.roots.Forget(id);
        else
            s.inputs.push_back(id);
    };
    if (!s.bundle) {
        auto& cache = Bundles();
        const auto found = cache.find(file);
        if (found != cache.end()) {
            if (found->second->retiring || !found->second->object)
                throw std::runtime_error("local bundle still retiring: " + file);
            s.file = file;
            s.bundle = found->second.get();
            ++s.bundle->users;
        } else {
            const auto path = s.metadata->NewStringUtf8(file.c_str());
            if (!path.call.returned || !path.object)
                throw std::runtime_error("local bundle path allocation failed");
            const auto path_root = s.roots.Keep(path.object);
            if (!s.roots.Status(path_root).ready) {
                release_temp(path_root);
                throw std::runtime_error("local bundle path retention failed");
            }
            void* opened_object = nullptr;
            const auto opened = native::Call(s.methods.open, &opened_object, path.object);
            release_temp(path_root);
            if (!opened.returned || !opened_object)
                throw std::runtime_error("local bundle open failed: " + file);
            auto entry = std::make_unique<Bundle>(s.references);
            entry->object = opened_object;
            s.file = file;
            s.bundle = cache.emplace(file, std::move(entry)).first->second.get();
            auto& bundle = *s.bundle;
            bundle.bundle_root = bundle.roots.Keep(bundle.object);
            if (!bundle.roots.Status(bundle.bundle_root).ready)
                throw std::runtime_error("local bundle retention failed");
        }
    }
    const auto name = s.metadata->NewStringUtf8(address.c_str());
    if (!name.call.returned || !name.object)
        throw std::runtime_error("local bundle asset address allocation failed");
    const auto id = s.roots.Keep(name.object);
    if (!s.roots.Status(id).ready) {
        release_temp(id);
        throw std::runtime_error("local bundle asset address retention failed");
    }
    ObjectResult result;
    result.call = native::Call(s.methods.load, &result.object, s.bundle->object, name.object, type);
    release_temp(id);
    return result;
}
bool LocalAssetBundle::Close() {
    auto& s = *state_;
    if (s.bundle) {
        auto& bundle = *s.bundle;
        if (bundle.users > 1) {
            --bundle.users;
        } else {
            if (bundle.object) {
                const bool first_attempt = !bundle.retiring;
                bundle.retiring = true;
                // A failed invocation may already have destroyed the object.
                // Observe it before retrying, and never resubmit a returned unload.
                auto alive = first_attempt ? Observed<bool>{} : UnityObjectAlive(s.alive, bundle.object);
                if (first_attempt || (!bundle.unload_returned && alive.read.returned && alive.value)) {
                    bundle.unload_returned = native::CallVoid(s.methods.unload, bundle.object, true).returned;
                    alive = UnityObjectAlive(s.alive, bundle.object);
                }
                if (!alive.read.returned || alive.value)
                    return false;
                bundle.object = nullptr;
            }
            if (bundle.bundle_root && bundle.roots.Release(bundle.bundle_root).complete) {
                bundle.roots.Forget(bundle.bundle_root);
                bundle.bundle_root = 0;
            }
            if (bundle.bundle_root)
                return false;
            Bundles().erase(s.file);
        }
        s.bundle = nullptr;
    }
    for (auto i = s.inputs.begin(); i != s.inputs.end();) {
        if (s.roots.Release(*i).complete) {
            s.roots.Forget(*i);
            i = s.inputs.erase(i);
        } else
            ++i;
    }
    return s.inputs.empty();
}
}
