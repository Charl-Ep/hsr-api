#pragma once
#include <hksr/math/SpatialTypes.hpp>
#include <hksr/managed/References.hpp>
#include <memory>
#include <optional>
#include <vector>

namespace hksr::api {
class RuntimeMetadata;
// Read-only queries on the owning frame. Neither query registers an actor or
// modifies a camera, scene navigation agent, or game interaction state.
class LocalSpatialQueries {
  public:
    HKSR_API explicit LocalSpatialQueries(RuntimeMetadata&);
    HKSR_API ~LocalSpatialQueries();
    HKSR_API std::optional<Position3> Project(Position3) const;
    HKSR_API std::optional<Position3> SamplePosition(Position3 point, float max_distance = 4.0f) const;
    HKSR_API std::vector<Position3> Path(Position3 from, Position3 to) const;

  private:
    struct State;
    std::unique_ptr<State> state_;
};
}
