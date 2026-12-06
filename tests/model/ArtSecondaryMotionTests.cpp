#include "../../adapters/model/SecondaryMotionEncoding.hpp"
#include "../../src/model/ArtSecondaryMotionPort.hpp"
#include "../../src/model/SecondaryMotionPendingNode.hpp"
#include <hksr/bindings/ModelServiceBindings.hpp>
#include <hksr/model/ModelServices.hpp>
#include <iostream>
#include <stdexcept>

using namespace hksr::api;
void Check(bool ok) {
    if (!ok)
        throw std::runtime_error("secondary motion transaction test failed");
}
ArtSecondaryMotionInput Input() {
    ArtSecondaryMotionInput in;
    in.nodes = {{"tip", "Head/Root/Tip", "Head/Root"}, {"root", "Head/Root", "Head"}};
    SecondaryMotionBone b;
    b.node = "Head/Root";
    b.child = "Head/Root/Tip";
    b.chain = "hair";
    b.colliders = {"chest"};
    in.bones = {b};
    SecondaryMotionChain c;
    c.id = "hair";
    c.root = b.node;
    c.reference_root = "HairBA1_JNT";
    in.chains = {c};
    SecondaryMotionCollider collider;
    collider.id = "chest";
    collider.existing_anchor = "Chest";
    in.colliders = {collider};
    return in;
}
int main() {
    {
        int first = 0, second = 0, alias = 0;
        const auto identity = [&](void *value) { return value == &second ? 20 : 10; };
        const auto unique =
            detail::UniqueBoneColliderReferences({&first, &first, &second, &alias, &second}, identity);
        Check(unique == std::vector<void *>({&first, &second}));
        std::uint32_t mask = 0;
        for (auto *collider : unique)
            mask += std::uint32_t{1} << (collider == &first ? 0 : 1);
        Check(mask == 3); // repeated bit zero must not carry into bit one
        const auto high = detail::UniqueBoneColliderReferences({&first, &alias}, identity);
        mask = 0;
        for (auto *collider : high) {
            Check(identity(collider) == 10);
            mask += std::uint32_t{1} << 31;
        }
        Check(mask == 0x80000000u); // repeated high bit must not wrap to zero
        Check(detail::SecondaryMotionBoneCountFits(255));
        Check(detail::SecondaryMotionBoneCountFits(256));
        Check(!detail::SecondaryMotionBoneCountFits(257));
    }
    {
        detail::SecondaryMotionPendingNode pending;
        int node = 0, destroys = 0, parent_reads = 0;
        bool live = true, observed = true;
        auto ownership = detail::PendingNodeParent::Unknown;
        auto alive = [&](void *) {
            Observed<bool> result;
            result.read = {observed, 0};
            result.value = live;
            return result;
        };
        auto parent = [&](void *) {
            ++parent_reads;
            return ownership;
        };
        auto destroy = [&](void *) { ++destroys; };
        pending.Begin(&node);
        Check(!pending.Close(alive, parent, destroy) && !parent_reads && !destroys);
        pending.retained = true;
        Check(!pending.Close(alive, parent, destroy) && destroys == 0);
        ownership = detail::PendingNodeParent::PrivateArt;
        Check(pending.Close(alive, parent, destroy) && !pending.object && destroys == 0);
        pending.Begin(&node);
        pending.retained = true;
        ownership = detail::PendingNodeParent::Unparented;
        Check(!pending.Close(alive, parent, destroy) && destroys == 1);
        Check(!pending.Close(alive, parent, destroy) && destroys == 1);
        live = false;
        const auto before = parent_reads;
        Check(pending.Close(alive, parent, destroy) && destroys == 1 && parent_reads == before);
        pending.Begin(&node);
        pending.retained = true;
        live = true;
        observed = false;
        Check(!pending.Close(alive, parent, destroy) && destroys == 1);
        observed = true;
        ownership = detail::PendingNodeParent::Other;
        Check(!pending.Close(alive, parent, destroy) && destroys == 1);
    }
    auto input = Input();
    std::vector<std::string> events;
    bool fail_inspect = false, fail_node = false, fail_commit = false, can_close = false;
    detail::SecondaryMotionPort port{[&](void *, const ArtSecondaryMotionInput &) {
                                         events.push_back("inspect");
                                         if (fail_inspect)
                                             throw std::runtime_error("active Art/task exists");
                                     },
                                     [&](const SecondaryMotionNode &n) {
                                         events.push_back(n.id);
                                         if (fail_node)
                                             throw std::runtime_error("partial parent");
                                     },
                                     [&](const SecondaryMotionCollider &) { events.push_back("collider"); },
                                     [&](const SecondaryMotionBone &) { events.push_back("bone"); },
                                     [&](const ArtSecondaryMotionInput &) {
                                         events.push_back("commit");
                                         if (fail_commit)
                                             throw std::runtime_error("partial commit");
                                     },
                                     [&] {
                                         events.push_back("close");
                                         return can_close;
                                     }};
    int art = 0, placement_resets = 0;
    SecondaryMotionSimulation applied;
    port.configure_simulation = [&](SecondaryMotionSimulation value) { applied = value; };
    port.reset_after_placement = [&] { ++placement_resets; };
    auto builder = detail::MakeArtSecondaryMotion(port);
    builder->ResetAfterPlacement();
    Check(placement_resets == 0);
    Check(builder->Prepare(&art, input).prepared);
    builder->ConfigureSimulation({SecondaryMotionMode::Standalone, true, false, true});
    Check(applied.mode == SecondaryMotionMode::Standalone && applied.always_enabled && !applied.detach_look_at_hair &&
          applied.use_authored_pose);
    builder->ConfigureSimulation({SecondaryMotionMode::Coupled, true, true, true});
    Check(applied.mode == SecondaryMotionMode::Coupled && applied.always_enabled && applied.detach_look_at_hair &&
          applied.use_authored_pose);
    builder->ConfigureSimulation({SecondaryMotionMode::Coupled, false, false, true});
    Check(applied.mode == SecondaryMotionMode::Coupled && !applied.always_enabled && !applied.detach_look_at_hair &&
          applied.use_authored_pose);
    Check(events == std::vector<std::string>({"inspect", "root", "tip", "collider", "bone", "commit"}));
    builder->ResetAfterPlacement();
    Check(placement_resets == 1);
    Check(!builder->Close().closed);
    can_close = true;
    Check(builder->Close().closed);
    auto size = events.size();
    Check(builder->Close().closed && events.size() == size);
    builder->ResetAfterPlacement();
    Check(placement_resets == 1);
    bool rejected = false;
    try {
        builder->Prepare(&art, input);
    } catch (const std::logic_error &) {
        rejected = true;
    }
    Check(rejected);
    for (int stage = 0; stage < 3; ++stage) {
        events.clear();
        fail_inspect = stage == 0;
        fail_node = stage == 1;
        fail_commit = stage == 2;
        auto failed = detail::MakeArtSecondaryMotion(port);
        auto result = failed->Prepare(&art, input);
        Check(!result.prepared && result.errors.size() == 1);
        if (stage < 2)
            for (const auto &e : events)
                Check(e != "commit");
        Check(failed->Close().closed);
    }
    events.clear();
    auto invalid = input;
    invalid.bones[0].colliders = {"missing"};
    auto failed = detail::MakeArtSecondaryMotion(port);
    Check(!failed->Prepare(&art, invalid).prepared && events.empty());
    Check(failed->Close().closed);
    auto disconnected = input;
    disconnected.chains[0].root = "Head/Root/Tip";
    rejected = false;
    try {
        ValidateSecondaryMotionInput(disconnected);
    } catch (const std::exception &) {
        rejected = true;
    }
    Check(rejected);
    ModelServiceBindings original;
    ModelServices legacy(original);
    Check(!legacy.CreateSecondaryMotion());
    ModelServices extended(original, [port] { return detail::MakeArtSecondaryMotion(port); });
    Check(extended.CreateSecondaryMotion() != nullptr);
    std::cout << "Secondary motion: ordering, precondition/fault isolation, partial commit retirement, "
                 "single epoch and legacy provider passed.\n";
}
