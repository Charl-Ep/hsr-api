#include <hksr/model/SegmentContact.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <memory>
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
Vec InverseTransformDirection(const std::array<float, 16>& m, Vec v) {
    const auto cx = Normal({m[0], m[1], m[2]}, {1, 0, 0});
    const auto cy = Normal({m[4], m[5], m[6]}, {0, 1, 0});
    const auto cz = Normal({m[8], m[9], m[10]}, {0, 0, 1});
    return Normal({Dot(cx, v), Dot(cy, v), Dot(cz, v)}, v);
}
float Smoothstep(float lo, float hi, float x) {
    const float t = std::clamp((x - lo) / (hi - lo), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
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
struct Edge { std::size_t a, b, side; bool vertical = false; };
struct Quad { std::size_t a0, a1, b0, b1, side; };
struct Endpoint { std::size_t transform; Vec local; };
struct Capsule { Endpoint a, b; float radius; };
struct WorldCapsule { Vec a, b; float radius; };

class Solver {
  public:
    std::size_t height = 0, basis = 0;
    bool closed = true;
    float margin = .005f;
    float drape = .08f;
    float smoothing = .90f;
    std::vector<Vec> sides;
    std::vector<Quad> quads;
    std::vector<Edge> trailing_verticals;
    std::vector<Capsule> capsules;
    void Reset() noexcept {
        has_prev_ = false;
        has_time_ = false;
    }
    void Prepare() {
        const auto count = sides.size() * height;
        input_.resize(count);
        input_dirs_.resize(count);
        prev_local_dirs_.resize(count);
        points_.resize(count);
        lengths_.resize(count);
        gradient_.resize(2 * height);
        chain_outward_.resize(sides.size());
        pair_outward_.resize(sides.size());
        world_.resize(capsules.size());
        const std::size_t pair_count = closed ? sides.size() : (sides.size() - 1);
        for (std::size_t i = 0; i < pair_count; ++i) {
            const auto next = (i + 1) % sides.size();
            for (std::size_t level = 1; level < height; ++level) {
                const auto a = i * height + level, b = next * height + level;
                quads.push_back(Quad{a - 1, a, b - 1, b, i});
            }
        }
        if (!closed) {
            // Protect the trailing boundary chain of an open strip without closing a phantom wall to chain 0.
            const std::size_t last = sides.size() - 1;
            for (std::size_t level = 1; level < height; ++level) {
                const auto a = last * height + level;
                trailing_verticals.push_back(Edge{a - 1, a, last, true});
            }
        }
    }
    void Correct(const std::vector<SpringPose>& poses, std::vector<SpringRotationWrite>& output) {
        const auto now = std::chrono::steady_clock::now();
        float dt = 1.f / 60.f;
        if (has_time_) {
            const float elapsed = std::chrono::duration<float>(now - last_time_).count();
            if (elapsed > .25f) {
                // Long pause / focus loss: drop stale temporal history cleanly.
                has_prev_ = false;
            } else if (elapsed >= .0005f) {
                dt = std::clamp(elapsed, 1.f / 240.f, 1.f / 20.f);
            }
        }
        last_time_ = now;
        has_time_ = true;

        const auto basis_pos = From(poses[basis].position);
        if (has_prev_ && Length(basis_pos - prev_basis_pos_) > .5f)
            has_prev_ = false;
        for (std::size_t i = 0; i < points_.size(); ++i)
            input_[i] = From(poses[i].position);
        points_ = input_;
        for (std::size_t i = 0; i < capsules.size(); ++i) {
            const auto& capsule = capsules[i];
            const auto end = [&](Endpoint p) {
                const auto& frame = poses[p.transform];
                return From(frame.position) + TransformVector(frame.matrix, p.local);
            };
            world_[i] = {end(capsule.a), end(capsule.b), capsule.radius + margin};
        }
        const auto touches = [&](std::size_t ea, std::size_t eb, const WorldCapsule& capsule) {
            const auto a = points_[ea], b = points_[eb];
            const auto radius = std::max(0.f, capsule.radius - std::min(.0005f, margin * .25f));
            if (Separated(a, b, capsule.a, capsule.b, radius))
                return false;
            const auto v = ClosestSegments(a, b, capsule.a, capsule.b).offset;
            return Dot(v, v) < radius * radius;
        };
        const auto any_hit = [&]() {
            for (const auto& q : quads) {
                if (std::any_of(world_.begin(), world_.end(), [&](const auto& c) {
                        return touches(q.a0, q.a1, c) || touches(q.a1, q.b1, c) ||
                               touches(q.a0, q.b1, c) || touches(q.b0, q.a1, c);
                    }))
                    return true;
            }
            for (const auto& e : trailing_verticals) {
                if (std::any_of(world_.begin(), world_.end(), [&](const auto& c) { return touches(e.a, e.b, c); }))
                    return true;
            }
            return false;
        };
        const bool raw_hit = any_hit();
        const bool use_temporal = smoothing > 1.e-4f;
        if (!raw_hit && (!use_temporal || !has_prev_))
            return;
        for (std::size_t i = 0; i < sides.size(); ++i) {
            chain_outward_[i] = Normal(TransformVector(poses[basis].matrix, sides[i]), {0, 0, 1});
            const auto next = (closed || i + 1 < sides.size()) ? ((i + 1) % sides.size()) : i;
            pair_outward_[i] = Normal(TransformVector(poses[basis].matrix, sides[i] + sides[next]), chain_outward_[i]);
        }
        for (std::size_t i = 0; i < points_.size(); ++i)
            if (i % height) {
                const auto seg = points_[i] - points_[i - 1];
                lengths_[i] = Length(seg);
                input_dirs_[i] = Normal(seg, {0, -1, 0});
            }
        const auto run_quad_pass = [&](bool reverse, float min_penetration) {
            const auto step_quad = [&](const Quad& q) {
                for (const auto& capsule : world_)
                    Project(Edge{q.a0, q.a1, q.side, true}, capsule, 1.f, min_penetration);
                for (const auto& capsule : world_)
                    Project(Edge{q.a1, q.b1, q.side, false}, capsule, 1.f, min_penetration);
                // C1 smooth diagonal weighting: full weight on both diagonals in flat/walk/stop poses;
                // smoothly fades only the over-stretched ghost anti-diagonal when folding around a convex limb.
                const float d1 = Length(points_[q.a0] - points_[q.b1]);
                const float d2 = Length(points_[q.b0] - points_[q.a1]);
                const float d_min = std::max(1.e-5f, std::min(d1, d2));
                const float w1 = 1.f - Smoothstep(.08f, .28f, (d1 - d_min) / d_min);
                const float w2 = 1.f - Smoothstep(.08f, .28f, (d2 - d_min) / d_min);
                if (w1 > 1.e-4f)
                    for (const auto& capsule : world_)
                        Project(Edge{q.a0, q.b1, q.side, false}, capsule, w1, min_penetration);
                if (w2 > 1.e-4f)
                    for (const auto& capsule : world_)
                        Project(Edge{q.b0, q.a1, q.side, false}, capsule, w2, min_penetration);
            };
            const auto step_trailing = [&]() {
                for (const auto& edge : trailing_verticals)
                    for (const auto& capsule : world_)
                        Project(edge, capsule, 1.f, min_penetration);
            };
            if (!reverse) {
                for (const auto& q : quads)
                    step_quad(q);
                step_trailing();
            } else {
                step_trailing();
                for (auto it = quads.rbegin(); it != quads.rend(); ++it)
                    step_quad(*it);
            }
        };
        if (raw_hit) {
            constexpr int kTotalPasses = 20;
            constexpr int kFinalPurePasses = 4;
            const float denom = static_cast<float>(std::max<std::size_t>(1, height - 1));
            for (int pass = 0; pass < kTotalPasses; ++pass) {
                run_quad_pass((pass & 1) != 0, 0.f);
                // Optional C1 smooth upward-lift-only gravity drape before the final pure collision passes.
                if (drape > 1.e-5f && pass < kTotalPasses - kFinalPurePasses) {
                    for (std::size_t start = 0; start < points_.size(); start += height) {
                        for (std::size_t j = 1; j < height; ++j) {
                            const auto i = start + j;
                            const auto original = points_[i] - points_[i - 1];
                            const auto cur_dir = Normal(original, input_dirs_[i]);
                            const float lift = cur_dir.y - input_dirs_[i].y;
                            if (lift <= 0.f)
                                continue;
                            const float s = Smoothstep(0.f, .15f, lift);
                            const float frac = static_cast<float>(j) / denom;
                            const float pull_y = std::min(lift, 1.f) * s * drape * (.35f + .65f * frac);
                            const auto target =
                                Normal(Vec{cur_dir.x, cur_dir.y - pull_y, cur_dir.z}, cur_dir) * lengths_[i];
                            const auto change = target - original;
                            for (auto child = i; child < start + height; ++child)
                                points_[child] += change;
                        }
                    }
                }
            }
        }
        // Frame-rate independent adaptive basis-local temporal filter (1-Euro principle):
        // strong damping (smoothing) on small seated breathing jitter, dropping smoothly on fast kicks/stops;
        // followed by 2 penetration-gated safety passes scaled to margin so micro-grazing never re-jitters.
        if (use_temporal) {
            if (has_prev_) {
                const float dt_scale = dt * 60.f;
                const float fast_alpha60 = std::min(smoothing, .55f);
                const float recover_alpha60 = std::min(smoothing, .50f);
                float max_diff = 0.f;
                for (std::size_t start = 0; start < points_.size(); start += height) {
                    points_[start] = input_[start];
                    for (std::size_t j = 1; j < height; ++j) {
                        const auto i = start + j;
                        const auto solved_w = Normal(points_[i] - points_[i - 1], input_dirs_[i]);
                        const auto prev_w = Normal(TransformVector(poses[basis].matrix, prev_local_dirs_[i]), solved_w);
                        const float dd = Length(prev_w - solved_w);
                        max_diff = std::max(max_diff, dd);
                        const float alpha60 =
                            raw_hit ? (smoothing + (fast_alpha60 - smoothing) * Smoothstep(.10f, .45f, dd))
                                    : recover_alpha60;
                        const float alpha = std::pow(std::clamp(alpha60, 0.f, .99f), dt_scale);
                        const auto blended = Normal(prev_w * alpha + solved_w * (1.f - alpha), solved_w);
                        points_[i] = points_[i - 1] + blended * lengths_[i];
                    }
                }
                if (!raw_hit && max_diff < .004f) {
                    has_prev_ = false;
                    return;
                }
                if (raw_hit || any_hit()) {
                    const float safety_gate = margin * .60f;
                    run_quad_pass(false, safety_gate);
                    run_quad_pass(true, safety_gate);
                }
            }
            for (std::size_t start = 0; start < points_.size(); start += height) {
                for (std::size_t j = 1; j < height; ++j) {
                    const auto i = start + j;
                    const auto dir_w = Normal(points_[i] - points_[i - 1], input_dirs_[i]);
                    prev_local_dirs_[i] = InverseTransformDirection(poses[basis].matrix, dir_w);
                }
            }
            prev_basis_pos_ = basis_pos;
            has_prev_ = true;
        }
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
    void Project(Edge edge, const WorldCapsule& capsule, float edge_weight, float min_penetration) {
        const auto a = points_[edge.a], b = points_[edge.b];
        if (Separated(a, b, capsule.a, capsule.b, capsule.radius))
            return;
        const auto hit = ClosestSegments(a, b, capsule.a, capsule.b);
        const auto distance_squared = Dot(hit.offset, hit.offset);
        const auto radius_squared = capsule.radius * capsule.radius;
        if (distance_squared >= radius_squared)
            return;
        if (min_penetration > 0.f) {
            const float active_r = std::max(0.f, capsule.radius - min_penetration);
            if (distance_squared >= active_r * active_r)
                return;
        }
        const auto base_axis = edge.vertical ? chain_outward_[edge.side] : pair_outward_[edge.side];
        Vec axis = base_axis;
        if (distance_squared > 1.e-10f) {
            const auto contact_normal = hit.offset * (1.f / std::sqrt(distance_squared));
            // C1 smooth hemisphere transition (eliminates the 90-degree cliff at dot == 0).
            const float blend = .84f * Smoothstep(-.20f, .25f, Dot(contact_normal, base_axis));
            axis = Normal(contact_normal * blend + base_axis * (1.f - blend), base_axis);
        }
        const auto direction = Dot(hit.offset, axis);
        const auto penetration =
            std::sqrt(std::max(0.f, radius_squared - distance_squared + direction * direction)) - direction;
        const std::size_t root_a = edge.a / height * height, root_b = edge.b / height * height;
        const std::size_t level_a = edge.a % height, level_b = edge.b % height;
        const std::size_t roots[]{root_a, root_b};
        const std::size_t count = root_a == root_b ? 1 : 2;
        float response = 0;
        for (std::size_t c = 0; c < count; ++c) {
            const auto root = roots[c];
            const std::size_t max_level =
                std::max<std::size_t>(1, std::max(root == root_a ? level_a : 0, root == root_b ? level_b : 0));
            for (std::size_t j = 1; j < height; ++j) {
                const auto i = root + j;
                float weight = (root == root_a && i <= edge.a ? 1.f - hit.along : 0.f) +
                               (root == root_b && i <= edge.b ? hit.along : 0.f);
                if (weight <= 1.e-8f) {
                    gradient_[c * height + j] = {};
                    continue;
                }
                const float frac = static_cast<float>(j) / static_cast<float>(max_level);
                weight *= frac * frac;
                const auto along = Normal(points_[i] - points_[i - 1]);
                const auto gradient = (axis - along * Dot(along, axis)) * weight;
                gradient_[c * height + j] = gradient;
                response += Dot(gradient, gradient);
            }
        }
        if (response < 1.e-5f)
            return;
        const auto step = std::min(.012f, (penetration * edge_weight) / response);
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
    bool has_prev_ = false;
    bool has_time_ = false;
    std::chrono::steady_clock::time_point last_time_{};
    Vec prev_basis_pos_;
    std::vector<Vec> input_, input_dirs_, prev_local_dirs_, points_, gradient_, chain_outward_, pair_outward_;
    std::vector<float> lengths_;
    std::vector<WorldCapsule> world_;
};
} // namespace

SegmentContactBinding PrepareSegmentContact(const SegmentContactInput& contact, const ArtSecondaryMotionInput& rig) {
    const std::size_t min_chains = contact.closed ? 3 : 2;
    if (contact.chains.size() < min_chains)
        throw std::invalid_argument(contact.closed ? "closed contact ring requires at least three chains"
                                                   : "open contact strip requires at least two chains");
    if (!std::isfinite(contact.margin) || contact.margin < 0.f ||
        !std::isfinite(contact.drape) || contact.drape < 0.f || contact.drape > 1.f ||
        !std::isfinite(contact.smoothing) || contact.smoothing < 0.f || contact.smoothing > .98f)
        throw std::invalid_argument("contact solver parameters invalid");
    auto solver = std::make_shared<Solver>();
    solver->closed = contact.closed;
    solver->margin = contact.margin;
    solver->drape = contact.drape;
    solver->smoothing = contact.smoothing;
    SegmentContactBinding binding;
    std::map<std::string, const SecondaryMotionBone*> bones;
    for (const auto& bone : rig.bones)
        bones.emplace(bone.node, &bone);
    for (const auto& declared : contact.chains) {
        const auto chain = std::find_if(rig.chains.begin(), rig.chains.end(),
                                        [&](const auto& row) { return row.id == declared.id; });
        if (chain == rig.chains.end() || chain->root.substr(0, chain->root.rfind('/')) != contact.basis)
            throw std::invalid_argument("contact chain requires a root under its basis: " + declared.id);
        solver->sides.push_back(From(declared.outward));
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
        if (count < 2 || (solver->height && solver->height != count))
            throw std::invalid_argument("contact chains must have the same number of nodes");
        solver->height = count;
    }
    std::map<std::string, std::size_t> anchors;
    const auto anchor = [&](const std::string& path) {
        const auto [it, added] = anchors.emplace(path, binding.targets.size());
        if (added)
            binding.targets.push_back({path, true});
        return it->second;
    };
    solver->basis = anchor(contact.basis);
    for (const auto& id : contact.colliders) {
        const auto collider = std::find_if(rig.colliders.begin(), rig.colliders.end(),
                                           [&](const auto& row) { return row.id == id; });
        if (collider == rig.colliders.end() || collider->node.empty())
            throw std::invalid_argument("contact needs an authored capsule: " + id);
        const auto transform = anchor(collider->node);
        const auto center = RotateZxy(From(collider->offset), collider->rotation_degrees);
        const auto half_axis = RotateZxy({0, collider->height * .5f, 0}, collider->rotation_degrees);
        solver->capsules.push_back(
            {{transform, center - half_axis}, {transform, center + half_axis}, collider->radius});
    }
    for (const auto& bridge : contact.bridges)
        solver->capsules.push_back({{anchor(bridge.first.bone), From(bridge.first.offset)},
                                    {anchor(bridge.second.bone), From(bridge.second.offset)}, bridge.radius});
    solver->Prepare();
    binding.update = [solver](const auto& poses, auto& output) {
        solver->Correct(poses, output);
    };
    binding.reset = [solver]() noexcept {
        solver->Reset();
    };
    return binding;
}
} // namespace hksr::api
