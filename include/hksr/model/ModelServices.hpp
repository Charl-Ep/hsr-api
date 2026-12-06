#pragma once
#include <hksr/Export.hpp>
#include <memory>
#include <hksr/model/ArtSecondaryMotion.hpp>

namespace hksr::api {
struct ModelServiceBindings;
struct ManagedObjects;
struct ObjectResult;
class EntityAccess;
class ModelAccess;
class ArtAdmission;
class MaterialConsumerDrain;

// Native capability provider. Each factory returns a separate explicit owner;
// constructing or destroying this provider performs no engine operations.
// Borrowed accessors remain valid while this provider lives. Close every owner
// on its engine thread before destroying it; factories do not merge lifetimes.
class HKSR_API ModelServices {
  public:
    explicit ModelServices(ModelServiceBindings);
    ModelServices(ModelServiceBindings, ArtSecondaryMotionFactory);
    ~ModelServices();
    ModelServices(const ModelServices&) = delete;
    ModelServices& operator=(const ModelServices&) = delete;
    const EntityAccess& Entities() const;
    const ModelAccess& Models() const;
    const ArtAdmission& Admission() const;
    std::unique_ptr<MaterialConsumerDrain> CreateMaterialConsumerDrain() const;
    std::unique_ptr<ArtSecondaryMotion> CreateSecondaryMotion() const;
    ObjectResult ComponentType(ManagedObjects &) const;

  private:
    struct State;
    State* state_;
};
}
