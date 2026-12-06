#include <hksr/runtime/RuntimeHost.hpp>
#include <hksr/animation/ActorEmotion.hpp>
#include <hksr/math/SpatialTypes.hpp>
#include <hksr/model/ModelAccess.hpp>
#include <hksr/metadata/MetadataResolver.hpp>
#include <hksr/unity/UnityAssetAccess.hpp>
#include <hksr/world/WorldMap.hpp>
#include <iostream>
#include <stdexcept>

namespace {
bool __fastcall HasProperty(void* material, std::int32_t id, void*) {
    return material && id == 17;
}
}

int main() {
    // Merely reading an unopened host must not start the game or a worker.
    const auto status = hksr::api::ReadRuntimeHostStatus();
    if (status.phase != hksr::api::RuntimeHostPhase::Stopped || status.resident)
        throw std::runtime_error("package consumer unexpectedly started the SDK host");
    hksr::api::ActorEmotionSetup emotion({}, {});
    if (emotion.State().attempted || !emotion.Close())
        throw std::runtime_error("unused actor setup unexpectedly acquired resources");
    const hksr::api::Position3 position{1, 2, 3};
    const hksr::api::Rotation4 rotation;
    hksr::api::ModelAccess models({});
    if (position.z != 3 || rotation.w != 1 || models.Read(nullptr).root.read.returned)
        throw std::runtime_error("installed spatial/model contracts differ");
    hksr::api::MetadataResolver render_only({
        {"UnityEngine", "Material", {{"HasProperty", "System.Boolean", {"System.Int32"}, false,
                                     {reinterpret_cast<void*>(&HasProperty), nullptr}}}}});
    hksr::api::MaterialAccess materials(hksr::api::ResolveMaterialMethods(render_only));
    const auto property = materials.HasProperty(&render_only, 17);
    const hksr::api::WorldMap map({});
    if (!property.read.returned || !property.value || map.Read({}).map.read.returned)
        throw std::runtime_error("standalone material/world capabilities require actor services");
    // The returned status contains SDK-allocated C++ members and is destroyed
    // in the consumer. Existing boundary tests cover populated results.
    std::cout << hksr::api::build::sdk_version << ' ' << hksr::api::build::compiler << ' '
              << hksr::api::build::configuration << '\n';
}
