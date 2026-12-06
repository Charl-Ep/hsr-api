#include <hksr/world/LocalSpatialQueries.hpp>
#include <hksr/managed/ManagedArrays.hpp>
#include <hksr/metadata/RuntimeMetadata.hpp>
#include <hksr/native/Invocation.hpp>
#include <hksr/native/MetadataReader.hpp>
#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace hksr::api {
namespace {
struct NavMeshHitNative {
    Position3 position;
    Position3 normal;
    float distance = 0;
    std::int32_t mask = 0;
    std::int32_t hit = 0;
};
static_assert(sizeof(NavMeshHitNative) == 36, "UnityEngine.AI.NavMeshHit ABI size mismatch");

bool IsFinite(Position3 p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}
} // namespace

struct LocalSpatialQueries::State {
    RuntimeMetadata& metadata;
    Method camera, viewport;
    Method sample_position;
    bool sample_resolved = false;
    Method path_ctor, calculate_path, path_status, path_corners;
    std::optional<ManagedArrays> arrays;
    std::optional<References> refs;
    std::array<std::size_t, 3> vec3_offsets{0, 0, 0};
    bool path_resolved = false;

    explicit State(RuntimeMetadata& value) : metadata(value) {}

    void EnsureSample() {
        if (sample_resolved)
            return;
        sample_position = metadata.Resolve(
            "UnityEngine.AI", "NavMesh", "SamplePosition_Injected", "System.Boolean",
            {"UnityEngine.Vector3&", "UnityEngine.AI.NavMeshHit&", "System.Single", "System.Int32"},
            MethodKind::Static);
        sample_resolved = true;
    }

    void EnsurePath() {
        if (path_resolved)
            return;
        constexpr auto ns = "UnityEngine.AI";
        path_ctor = metadata.Resolve(ns, "NavMeshPath", ".ctor", "System.Void", {});
        calculate_path = metadata.Resolve(
            ns, "NavMesh", "CalculatePathInternal_Injected", "System.Boolean",
            {"UnityEngine.Vector3&", "UnityEngine.Vector3&", "System.Int32", "UnityEngine.AI.NavMeshPath"},
            MethodKind::Static);
        path_status = metadata.Resolve(ns, "NavMeshPath", "get_status", "UnityEngine.AI.NavMeshPathStatus", {});
        path_corners = metadata.Resolve(ns, "NavMeshPath", "get_corners", "UnityEngine.Vector3[]", {});
        arrays.emplace(ResolveArrayMethods(metadata));
        std::array<std::optional<std::size_t>, 3> offsets;
        for (const auto& field : metadata.ReadFields("UnityEngine", "Vector3", false))
            if (field.type == "System.Single" && field.flags_observed && !(field.flags & 16)) {
                if (field.name == "x") offsets[0] = field.offset;
                if (field.name == "y") offsets[1] = field.offset;
                if (field.name == "z") offsets[2] = field.offset;
            }
        if (!offsets[0] || !offsets[1] || !offsets[2])
            throw std::runtime_error("NavMesh corner layout unavailable");
        vec3_offsets = {*offsets[0], *offsets[1], *offsets[2]};
        refs.emplace(ResolveGcMethods(metadata));
        path_resolved = true;
    }
};

LocalSpatialQueries::LocalSpatialQueries(RuntimeMetadata& metadata) : state_(std::make_unique<State>(metadata)) {}
LocalSpatialQueries::~LocalSpatialQueries() = default;

std::optional<Position3> LocalSpatialQueries::Project(Position3 point) const {
    if (!IsFinite(point))
        return {};
    auto& s = *state_;
    if (!s.camera.code || !s.viewport.code) {
        s.camera = s.metadata.Resolve("UnityEngine", "Camera", "get_main", "UnityEngine.Camera", {},
                                      MethodKind::Static);
        s.viewport = s.metadata.Resolve("UnityEngine", "Camera", "WorldToViewportPoint", "UnityEngine.Vector3",
                                       {"UnityEngine.Vector3"});
    }
    void* camera = nullptr;
    Position3 result;
    if (!native::Call(s.camera, &camera).returned || !camera ||
        !native::Call(s.viewport, &result, camera, point).returned)
        return {};
    if (!(result.x >= 0 && result.x <= 1 && result.y >= 0 && result.y <= 1 && result.z > 0))
        return {};
    return result;
}

std::optional<Position3> LocalSpatialQueries::SamplePosition(Position3 point, float max_distance) const {
    if (!IsFinite(point) || !std::isfinite(max_distance) || max_distance <= 0.f)
        return {};
    auto& s = *state_;
    s.EnsureSample();
    NavMeshHitNative hit{};
    bool ok = false;
    constexpr std::int32_t all_areas = -1;
    if (!native::Call(s.sample_position, &ok, &point, &hit, max_distance, all_areas).returned || !ok || !hit.hit ||
        !IsFinite(hit.position))
        return {};
    return hit.position;
}

std::vector<Position3> LocalSpatialQueries::Path(Position3 from, Position3 to) const {
    if (!IsFinite(from) || !IsFinite(to))
        return {};
    auto& s = *state_;
    s.EnsurePath();
    if (const auto snapped_from = SamplePosition(from, 2.5f))
        from = *snapped_from;
    if (const auto snapped_to = SamplePosition(to, 2.5f))
        to = *snapped_to;

    struct Root {
        const References& refs;
        RootResult receipt;
        Root(const References& r, void* object) : refs(r), receipt(r.Retain(object)) {
            if (!receipt.call.returned || !receipt.handle)
                throw std::runtime_error("NavMesh query input could not be retained");
        }
        ~Root() { refs.Free(receipt.handle); }
    };

    const auto path = s.metadata.AllocateObject("UnityEngine.AI", "NavMeshPath");
    if (!path.call.returned || !path.object)
        throw std::runtime_error("NavMeshPath allocation failed");
    const Root path_root(*s.refs, path.object);
    bool success = false;
    int state = 0;
    void* buffer = nullptr;
    constexpr int all_areas = -1, complete = 0;
    if (!native::CallVoid(s.path_ctor, path.object).returned ||
        !native::Call(s.calculate_path, &success, &from, &to, all_areas, path.object).returned || !success ||
        !native::Call(s.path_status, &state, path.object).returned || state != complete ||
        !native::Call(s.path_corners, &buffer, path.object).returned || !buffer)
        return {};
    const Root buffer_root(*s.refs, buffer);
    const auto count = s.arrays->Length(buffer);
    if (!count.read.returned || count.value <= 0)
        return {};
    std::vector<Position3> points;
    points.reserve(static_cast<std::size_t>(count.value));
    for (int i = 0; i < count.value; ++i) {
        const auto point = s.arrays->Get(buffer, i);
        if (!point.call.returned || !point.object)
            return {};
        std::array<float, 3> values;
        for (std::size_t axis = 0; axis != values.size(); ++axis)
            if (!native::CopyMemoryChecked(&values[axis], static_cast<char*>(point.object) + s.vec3_offsets[axis],
                                           sizeof(float)) ||
                !std::isfinite(values[axis]))
                return {};
        points.push_back({values[0], values[1], values[2]});
    }
    return points;
}
} // namespace hksr::api
