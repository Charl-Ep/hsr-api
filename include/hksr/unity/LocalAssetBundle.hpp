#pragma once
#include <hksr/managed/References.hpp>
#include <hksr/unity/OwnedUnityObjects.hpp>
#include <functional>
#include <memory>
#include <string>

namespace hksr::api {
class RuntimeMetadata;
// A lease on a local bundle file. Call Close on the engine thread after all
// native consumers and instantiated objects have retired.
class HKSR_API LocalAssetBundle {
  public:
    using Factory = std::function<std::unique_ptr<LocalAssetBundle>()>;
    // Bind once against the current runtime. Each factory call creates a
    // separate lease owner; the file stays shared until its last lease closes.
    static Factory Bind(RuntimeMetadata&);
    LocalAssetBundle(std::shared_ptr<RuntimeMetadata>, ReferenceMethods, UnityLifetimeMethods);
    ~LocalAssetBundle();
    LocalAssetBundle(const LocalAssetBundle&) = delete;
    LocalAssetBundle& operator=(const LocalAssetBundle&) = delete;
    ObjectResult Load(const std::string& file, const std::string& address, void* managed_type);
    bool Close();

  private:
    struct State;
    explicit LocalAssetBundle(std::unique_ptr<State>);
    State* state_;
};
}
