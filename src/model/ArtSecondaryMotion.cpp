#include "ArtSecondaryMotionPort.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>

namespace hksr::api {
namespace {
void Need(bool ok, const char *why) {
    if (!ok)
        throw std::invalid_argument(why);
}
bool Path(const std::string &p) {
    if (p.empty() || p.front() == '/' || p.back() == '/' || p.find('\\') != p.npos || p.find('\0') != p.npos)
        return false;
    std::size_t at = 0;
    while (at < p.size()) {
        const auto end = p.find('/', at);
        const auto part = p.substr(at, end == p.npos ? end : end - at);
        if (part.empty() || part == "." || part == "..")
            return false;
        if (end == p.npos)
            break;
        at = end + 1;
    }
    return true;
}
template <class T> bool Finite(const T &v) {
    for (auto x : v)
        if (!std::isfinite(x))
            return false;
    return true;
}
} // namespace
void ValidateSecondaryMotionInput(const ArtSecondaryMotionInput &in) {
    Need(!in.nodes.empty() && !in.bones.empty() && !in.chains.empty(), "secondary motion rig is empty");
    std::map<std::string, const SecondaryMotionNode *> nodes;
    std::set<std::string> ids, collider_ids, chains, active;
    for (const auto &n : in.nodes) {
        Need(!n.id.empty() && ids.insert(n.id).second && Path(n.path) && Path(n.parent) &&
                 nodes.emplace(n.path, &n).second,
             "secondary motion node identity/path duplicate or invalid");
        const auto slash = n.path.rfind('/');
        Need(slash != n.path.npos && n.path.substr(0, slash) == n.parent,
             "node path must follow authored parent");
        Need(Finite(n.position) && Finite(n.scale) && Finite(n.rotation), "nonfinite node TRS");
        float q = 0;
        for (auto v : n.rotation)
            q += v * v;
        Need(std::abs(q - 1) < .002f, "node rotation must be a unit quaternion");
        for (auto v : n.scale)
            Need(v != 0, "node scale is singular");
    }
    for (const auto &c : in.colliders) {
        Need(!c.id.empty() && collider_ids.insert(c.id).second, "collider id missing or duplicate");
        Need(c.existing_anchor.empty() != c.node.empty(),
             "collider requires one existing anchor or new node");
        Need(c.node.empty() ? Path(c.existing_anchor) : nodes.count(c.node) != 0,
             "collider node/anchor missing");
        if (!c.node.empty())
            Need(Finite(c.offset) && Finite(c.rotation_degrees) && std::isfinite(c.radius) && c.radius > 0 &&
                     std::isfinite(c.height) && c.height >= 0,
                 "new collider parameters invalid");
    }
    for (const auto &c : in.chains) {
        Need(!c.id.empty() && chains.insert(c.id).second && nodes.count(c.root) &&
                 (c.reference_root.empty() || Path(c.reference_root)),
             "chain id/root/reference profile invalid");
        Need(std::isfinite(c.root_offset_blend) && std::isfinite(c.dynamic_ratio) &&
                 std::isfinite(c.stiffness) && std::isfinite(c.drag),
             "nonfinite chain parameters");
    }
    for (const auto &b : in.bones) {
        Need(nodes.count(b.node) && nodes.count(b.child) && nodes.at(b.child)->parent == b.node &&
                 active.insert(b.node).second && chains.count(b.chain),
             "spring bone node/child/chain invalid");
        Need(b.tag == SecondaryMotionTag::Hair || b.tag == SecondaryMotionTag::Cloth,
             "unknown spring bone tag");
        Need(Finite(b.axis) && Finite(b.force) && std::isfinite(b.radius) && b.radius >= 0 &&
                 std::isfinite(b.root_offset_blend) && std::isfinite(b.stiffness) && std::isfinite(b.drag) &&
                 std::isfinite(b.dynamic_ratio) && std::isfinite(b.threshold),
             "spring bone parameters invalid");
        float axis = 0;
        for (auto v : b.axis)
            axis += v * v;
        Need(axis > 0, "spring bone axis is zero");
        for (const auto &id : b.colliders)
            Need(collider_ids.count(id) != 0, "spring collider reference missing");
    }
    for (const auto &c : in.chains) {
        std::set<std::string> visited;
        const auto head = std::find_if(in.bones.begin(), in.bones.end(), [&](const auto& bone) {
            return bone.node == c.root;
        });
        Need(head != in.bones.end(), "chain root has no spring bone");
        auto next = c.root;
        for (;;) {
            const SecondaryMotionBone *found = nullptr;
            for (const auto &b : in.bones)
                if (b.node == next)
                    found = &b;
            if (!found)
                break;
            Need(found->chain == c.id && visited.insert(next).second,
                 "spring chain membership/cycle invalid");
            if (c.reference_root.empty())
                Need(found->tag == head->tag, "authored spring chain has conflicting tags");
            next = found->child;
        }
        Need(!visited.empty(), "chain root has no spring bone");
        for (const auto &b : in.bones)
            if (b.chain == c.id)
                Need(visited.count(b.node) != 0, "spring chain contains disconnected bones");
    }
}
namespace detail {
namespace {
class Builder final : public ArtSecondaryMotion {
    SecondaryMotionPort port_;
    ArtSecondaryMotionResult status_;

  public:
    explicit Builder(SecondaryMotionPort port) : port_(std::move(port)) {}
    void ResetAfterPlacement() override {
        if (status_.prepared && !status_.closing && port_.reset_after_placement)
            port_.reset_after_placement();
    }
    void BindPostUpdate(const std::vector<SpringPoseTarget>& targets, SpringPostUpdate update,
                        std::function<void(const char*)> report) override {
        if (!status_.prepared || status_.closing || !port_.bind_post_update)
            throw std::logic_error("private Spring post-update is unavailable");
        port_.bind_post_update(targets, std::move(update), std::move(report));
    }
    void ClearPostUpdate() noexcept override {
        if (port_.clear_post_update)
            port_.clear_post_update();
    }
    void ConfigureSimulation(SecondaryMotionSimulation options) override {
        if (!status_.prepared || status_.closing || !port_.configure_simulation)
            throw std::logic_error("private secondary motion is not prepared");
        port_.configure_simulation(options);
    }
    ArtSecondaryMotionResult Prepare(void *art, const ArtSecondaryMotionInput &input) override {
        if (status_.started || status_.closing)
            throw std::logic_error("secondary motion builder is single-use");
        status_.started = true;
        try {
            ValidateSecondaryMotionInput(input);
            if (!art || !port_.inspect || !port_.node || !port_.collider || !port_.bone || !port_.commit ||
                !port_.close)
                throw std::runtime_error("secondary motion backend/private Art unavailable");
            port_.inspect(art, input);
            std::set<std::string> done;
            while (done.size() != input.nodes.size()) {
                bool progress = false;
                for (const auto &n : input.nodes) {
                    if (done.count(n.path))
                        continue;
                    bool pending_parent = false;
                    for (const auto &parent : input.nodes)
                        if (parent.path == n.parent && !done.count(n.parent))
                            pending_parent = true;
                    if (pending_parent)
                        continue;
                    port_.node(n);
                    done.insert(n.path);
                    ++status_.nodes;
                    progress = true;
                }
                if (!progress)
                    throw std::runtime_error("secondary motion parent graph cannot be ordered");
            }
            for (const auto &c : input.colliders) {
                port_.collider(c);
                ++status_.colliders;
            }
            // Match appended root order and construct every chain from its
            // root toward the terminal, regardless of author array order.
            std::map<std::string, const SecondaryMotionBone *> bone_by_node;
            for (const auto &b : input.bones)
                bone_by_node.emplace(b.node, &b);
            for (const auto &chain : input.chains) {
                auto current = bone_by_node.find(chain.root);
                while (current != bone_by_node.end()) {
                    port_.bone(*current->second);
                    ++status_.bones;
                    current = bone_by_node.find(current->second->child);
                }
            }
            port_.commit(input);
            status_.prepared = true;
        } catch (const std::exception &e) {
            if (std::find(status_.errors.begin(), status_.errors.end(), e.what()) == status_.errors.end())
                status_.errors.push_back(e.what());
        }
        return status_;
    }
    ArtSecondaryMotionResult Close() override {
        if (status_.closed)
            return status_;
        status_.closing = true;
        status_.prepared = false;
        try {
            status_.closed = !port_.close || port_.close();
        } catch (const std::exception &e) {
            if (std::find(status_.errors.begin(), status_.errors.end(), e.what()) == status_.errors.end())
                status_.errors.push_back(e.what());
        }
        return status_;
    }
};
} // namespace
std::unique_ptr<ArtSecondaryMotion> MakeArtSecondaryMotion(SecondaryMotionPort port) {
    return std::make_unique<Builder>(std::move(port));
}
} // namespace detail
} // namespace hksr::api
