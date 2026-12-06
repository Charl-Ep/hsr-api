#include "../../adapters/model/ModelBindings.hpp"
#include <hksr/model/ModelAccess.hpp>
#include <hksr/model/ModelServices.hpp>
#include <hksr/bindings/ModelServiceBindings.hpp>
#include <hksr/managed/ManagedObjects.hpp>

namespace hksr::api {
struct ModelServices::State {
    ModelServiceBindings bindings;
    EntityAccess entities;
    ArtSecondaryMotionFactory secondary_motion;
    explicit State(ModelServiceBindings input)
        : bindings(std::move(input)), entities(bindings.entities) {}
};
ModelServices::ModelServices(ModelServiceBindings bindings) : state_(new State(std::move(bindings))) {}
ModelServices::ModelServices(ModelServiceBindings bindings, ArtSecondaryMotionFactory factory)
    : ModelServices(std::move(bindings)) {
    state_->secondary_motion = std::move(factory);
}
std::unique_ptr<ArtSecondaryMotion> ModelServices::CreateSecondaryMotion() const {
    return state_->secondary_motion ? state_->secondary_motion() : nullptr;
}
ModelServices::~ModelServices() {
    delete state_;
}
const EntityAccess& ModelServices::Entities() const {
    return state_->entities;
}
const ModelAccess& ModelServices::Models() const {
    return state_->bindings.models;
}
const ArtAdmission& ModelServices::Admission() const {
    return state_->bindings.admission;
}
std::unique_ptr<MaterialConsumerDrain> ModelServices::CreateMaterialConsumerDrain() const {
    return state_->bindings.material_consumers ? state_->bindings.material_consumers() : nullptr;
}
ObjectResult ModelServices::ComponentType(ManagedObjects &objects) const {
    return detail::ResolveCharacterModelType(objects);
}
}
