#pragma once
#include <hksr/model/ArtAdmission.hpp>
#include <hksr/model/ModelAccess.hpp>
#include <hksr/entity/EntityAccess.hpp>
#include <functional>
#include <hksr/model/MaterialConsumerDrain.hpp>

namespace hksr::api {
// Explicit low-level composition for custom providers and tests.
struct ModelServiceBindings {
    EntityAccessMethods entities;
    ModelAccess models{ModelAccessMethods{}};
    ArtAdmission admission{ArtAdmissionMethods{}};
    std::function<std::unique_ptr<MaterialConsumerDrain>()> material_consumers;
};
}
