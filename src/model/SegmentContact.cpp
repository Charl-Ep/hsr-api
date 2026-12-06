#include <hksr/model/SegmentContact.hpp>
#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>

namespace hksr::api {
namespace {
struct Vec {
    float x = 0, y = 0, z = 0;
    Vec operator+(Vec b) const { return {x + b.x, y + b.y, z + b.z}; }
    Vec operator-(Vec b) const { return {x - b.x, y - b.y, z - b.z}; }
    Vec operator*(float s) const { return {x * s, y * s, z * s}; }
    Vec& operator+=(Vec b) { return *this = *this + b; }
};
Vec From(const std::array<float, 3>& v) { return {v[0], v[1], v[2]}; }
float Dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec Cross(Vec a, Vec b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Length(Vec v) { return std::sqrt(Dot(v, v)); }
Vec Normal(Vec v, Vec backup = {}) {
    const auto length = Length(v);
    return length > 1.e-8f ? v * (1.f / length) : backup;
}
Vec TransformVector(const std::array<float, 16>& m, Vec v) {
    return {m[0] * v.x + m[4] * v.y + m[8] * v.z,
            m[1] * v.x + m[5] * v.y + m[9] * v.z,
            m[2] * v.x + m[6] * v.y + m[10] * v.z};
}
Vec RotateZxy(Vec v, const std::array<float, 3>& degrees) {
    constexpr float radians = 0.0174532925199433f;
    const float cx = std::cos(degrees[0] * radians), sx = std::sin(degrees[0] * radians);
    const float cy = std::cos(degrees[1] * radians), sy = std::sin(degrees[1] * radians);
    const float cz = std::cos(degrees[2] * radians), sz = std::sin(degrees[2] * radians);
    v = {cz * v.x - sz * v.y, sz * v.x + cz * v.y, v.z};
    v = {v.x, cx * v.y - sx * v.z, sx * v.y + cx * v.z};
    return {cy * v.x + sy * v.z, v.y, -sy * v.x + cy * v.z};
}
struct Quat {
    Vec axis;
    float real;
};
Quat Rotation(const SpringPose& pose) {
    const auto& r = pose.rotation;
    return {{r[0], r[1], r[2]}, r[3]};
}
Quat Multiply(Quat a, Quat b) {
    return {a.axis * b.real + b.axis * a.real + Cross(a.axis, b.axis), a.real * b.real - Dot(a.axis, b.axis)};
}
Quat Swing(Vec from, Vec to) {
    const auto a = Normal(from, {0, 1, 0}), b = Normal(to, a);
    const auto w = 1.f + Dot(a, b);
    if (w < 1.e-6f) {
        const auto basis = std::abs(a.x) < .8f ? Vec{1, 0, 0} : Vec{0, 1, 0};
        return {Normal(Cross(a, basis), {0, 0, 1}), 0};
    }
    const auto axis = Cross(a, b);
    const auto s = 1.f / std::sqrt(Dot(axis, axis) + w * w);
    return {axis * s, w * s};
}
struct Closest { Vec offset; float along; };
Closest ClosestSegments(Vec p, Vec q, Vec a, Vec b) {
    const auto v = q - p, w = b - a, x = p - a;
    const auto vv = Dot(v, v), ww = Dot(w, w), vw = Dot(v, w), vx = Dot(v, x), wx = Dot(w, x);
    if (vv <= 1.e-12f)
        return {x - w * std::clamp(wx / std::max(1.e-12f, ww), 0.f, 1.f), 0};
    if (ww <= 1.e-12f) {
        const auto s = std::clamp(-vx / vv, 0.f, 1.f);
        return {x + v * s, s};
    }
    const auto determinant = vv * ww - vw * vw;
    auto s = determinant > 1.e-14f ? std::clamp((vw * wx - vx * ww) / determinant, 0.f, 1.f) : 0.f;
    auto t = (vw * s + wx) / ww;
    if (t < 0) {
        t = 0;
        s = std::clamp(-vx / vv, 0.f, 1.f);
    } else if (t > 1) {
        t = 1;
        s = std::clamp((vw - vx) / vv, 0.f, 1.f);
    }
    return {x + v * s - w * t, s};
}
bool Separated(Vec a, Vec b, Vec p, Vec q, float r) {
    return std::max(a.x, b.x) + r < std::min(p.x, q.x) || std::min(a.x, b.x) - r > std::max(p.x, q.x) ||
           std::max(a.y, b.y) + r < std::min(p.y, q.y) || std::min(a.y, b.y) - r > std::max(p.y, q.y) ||
           std::max(a.z, b.z) + r < std::min(p.z, q.z) || std::min(a.z, b.z) - r > std::max(p.z, q.z);
}
struct Edge { std::size_t a, b, side; };
struct Endpoint { std::size_t transform; Vec local; };
struct Capsule { Endpoint a, b; float radius; };
struct WorldCapsule { Vec a, b; float radius; };

class Solver {
  public:
    std::size_t height = 0, basis = 0;
    std::vector<Vec> sides;
    std::vector<Edge> edges;
    std::vector<Capsule> capsules;
    void Prepare() {
        const auto count = sides.size() * height;
        input_.resize(count);
        points_.resize(count);
        lengths_.resize(count);
        gradient_.resize(2 * height);
        outward_.resize(sides.size());
        world_.resize(capsules.size());
        for (std::size_t i = 0; i < sides.size(); ++i) {
            const auto next = (i + 1) % sides.size();
            for (std::size_t level = 1; level < height; ++level) {
                const auto a = i * height + level, b = next * height + level;
                for (const auto edge : {Edge{a - 1, a, i}, Edge{a, b, i}, Edge{a - 1, b, i}, Edge{b - 1, a, i}})
                    edges.push_back(edge);
            }
        }
    }
    void Correct(const std::vector<SpringPose>& poses, std::vector<SpringRotationWrite>& output) {
        for (std::size_t i = 0; i < points_.size(); ++i)
            input_[i] = From(poses[i].position);
        points_ = input_;
        for (std::size_t i = 0; i < capsules.size(); ++i) {
            const auto& capsule = capsules[i];
            const auto end = [&](Endpoint p) {
                const auto& frame = poses[p.transform];
                return From(frame.position) + TransformVector(frame.matrix, p.local);
            };
            world_[i] = {end(capsule.a), end(capsule.b), capsule.radius + .005f};
        }
        const auto touches = [&](const Edge& edge, const WorldCapsule& capsule) {
            const auto a = points_[edge.a], b = points_[edge.b];
            const auto radius = capsule.radius - .0005f;
            if (Separated(a, b, capsule.a, capsule.b, radius))
                return false;
            const auto v = ClosestSegments(a, b, capsule.a, capsule.b).offset;
            return Dot(v, v) < radius * radius;
        };
        bool hit = false;
        for (const auto& edge : edges)
            if (std::any_of(world_.begin(), world_.end(), [&](const auto& c) { return touches(edge, c); })) {
                hit = true;
                break;
            }
        if (!hit)
            return;
        for (std::size_t i = 0; i < sides.size(); ++i)
            outward_[i] = Normal(TransformVector(poses[basis].matrix, sides[i] + sides[(i + 1) % sides.size()]),
                                 {0, 0, 1});
        for (std::size_t i = 0; i < points_.size(); ++i)
            if (i % height)
                lengths_[i] = Length(points_[i] - points_[i - 1]);
        for (int pass = 0; pass < 12; ++pass)
            for (const auto& edge : edges)
                for (const auto& capsule : world_)
                    Project(edge, capsule);
        for (std::size_t start = 0; start < points_.size(); start += height) {
            auto parent = Rotation(poses[basis]);
            for (std::size_t i = start; i + 1 < start + height; ++i) {
                const auto change = Swing(input_[i + 1] - input_[i], points_[i + 1] - points_[i]);
                const auto updated = Multiply(change, Rotation(poses[i]));
                const auto local = Multiply({parent.axis * -1.f, parent.real}, updated);
                output.push_back({i, {local.axis.x, local.axis.y, local.axis.z, local.real}});
                parent = updated;
            }
        }
    }

  private:
    void Project(Edge edge, const WorldCapsule& capsule) {
        const auto a = points_[edge.a], b = points_[edge.b];
        if (Separated(a, b, capsule.a, capsule.b, capsule.radius))
            return;
        const auto hit = ClosestSegments(a, b, capsule.a, capsule.b);
        const auto distance_squared = Dot(hit.offset, hit.offset);
        const auto radius_squared = capsule.radius * capsule.radius;
        if (distance_squared >= radius_squared)
            return;
        const auto axis = outward_[edge.side];
        const auto direction = Dot(hit.offset, axis);
        const auto penetration =
            std::sqrt(std::max(0.f, radius_squared - distance_squared + direction * direction)) - direction;
        const std::size_t root_a = edge.a / height * height, root_b = edge.b / height * height;
        const std::size_t roots[]{root_a, root_b};
        const std::size_t count = root_a == root_b ? 1 : 2;
        float response = 0;
        for (std::size_t c = 0; c < count; ++c) {
            const auto root = roots[c];
            for (std::size_t j = 1; j < height; ++j) {
                const auto i = root + j;
                const auto weight = (root == root_a && i <= edge.a ? 1.f - hit.along : 0.f) +
                                    (root == root_b && i <= edge.b ? hit.along : 0.f);
                const auto along = Normal(points_[i] - points_[i - 1]);
                const auto gradient = (axis - along * Dot(along, axis)) * weight;
                gradient_[c * height + j] = gradient;
                response += Dot(gradient, gradient);
            }
        }
        if (response < 1.e-5f)
            return;
        const auto step = std::min(.012f, penetration / response);
        for (std::size_t c = 0; c < count; ++c) {
            const auto root = roots[c];
            for (std::size_t j = 1; j < height; ++j) {
                const auto g = gradient_[c * height + j];
                if (Dot(g, g) < 1.e-8f)
                    continue;
                const auto i = root + j;
                const auto original = points_[i] - points_[i - 1];
                const auto target = Normal(original + g * step, Normal(original)) * lengths_[i];
                const auto change = target - original;
                for (auto child = i; child < root + height; ++child)
                    points_[child] += change;
            }
        }
    }
    std::vector<Vec> input_, points_, gradient_, outward_;
    std::vector<float> lengths_;
    std::vector<WorldCapsule> world_;
};
} // namespace

SegmentContactBinding PrepareSegmentContact(const SegmentContactInput& contact, const ArtSecondaryMotionInput& rig) {
    if (contact.chains.size() < 3)
        throw std::invalid_argument("contact ring requires at least three chains");
    Solver solver;
    SegmentContactBinding binding;
    std::map<std::string, const SecondaryMotionBone*> bones;
    for (const auto& bone : rig.bones)
        bones.emplace(bone.node, &bone);
    for (const auto& declared : contact.chains) {
        const auto chain = std::find_if(rig.chains.begin(), rig.chains.end(),
                                        [&](const auto& row) { return row.id == declared.id; });
        if (chain == rig.chains.end() || chain->root.substr(0, chain->root.rfind('/')) != contact.basis)
            throw std::invalid_argument("contact chain requires a root under its basis: " + declared.id);
        solver.sides.push_back(From(declared.outward));
        const auto start = binding.targets.size();
        auto path = chain->root;
        for (;;) {
            binding.targets.push_back({path});
            const auto child = bones.find(path);
            if (child == bones.end())
                break;
            if (child->second->chain != chain->id)
                throw std::invalid_argument("contact chain contains bone from a different chain: " + declared.id);
            path = child->second->child;
        }
        const auto count = binding.targets.size() - start;
        if (count < 2 || (solver.height && solver.height != count))
            throw std::invalid_argument("contact ring chains must have the same number of nodes");
        solver.height = count;
    }
    std::map<std::string, std::size_t> anchors;
    const auto anchor = [&](const std::string& path) {
        const auto [it, added] = anchors.emplace(path, binding.targets.size());
        if (added)
            binding.targets.push_back({path, true});
        return it->second;
    };
    solver.basis = anchor(contact.basis);
    for (const auto& id : contact.colliders) {
        const auto collider = std::find_if(rig.colliders.begin(), rig.colliders.end(),
                                           [&](const auto& row) { return row.id == id; });
        if (collider == rig.colliders.end() || collider->node.empty())
            throw std::invalid_argument("contact needs an authored capsule: " + id);
        const auto transform = anchor(collider->node);
        const auto center = RotateZxy(From(collider->offset), collider->rotation_degrees);
        const auto half_axis = RotateZxy({0, collider->height * .5f, 0}, collider->rotation_degrees);
        solver.capsules.push_back(
            {{transform, center - half_axis}, {transform, center + half_axis}, collider->radius});
    }
    for (const auto& bridge : contact.bridges)
        solver.capsules.push_back({{anchor(bridge.first.bone), From(bridge.first.offset)},
                                   {anchor(bridge.second.bone), From(bridge.second.offset)}, bridge.radius});
    solver.Prepare();
    binding.update = [solver = std::move(solver)](const auto& poses, auto& output) mutable {
        solver.Correct(poses, output);
    };
    return binding;
}
} // namespace hksr::api
