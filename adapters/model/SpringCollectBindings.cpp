#include "SpringCollectBindings.hpp"
#include <algorithm>
#include <exception>
#include <stdexcept>

namespace hksr::api::detail {
namespace {
std::size_t FindFieldOffset(const std::vector<DeclaredField>& fields, const char* name, const char* type) {
    const auto found = std::find_if(fields.begin(), fields.end(), [&](const DeclaredField& field) {
        return field.name == name && field.type == type && field.offset >= 16;
    });
    return found != fields.end() ? found->offset : 0;
}
} // namespace

SpringCollectContract ResolveSpringCollectContract(RuntimeMetadata& metadata) {
    const auto task = metadata.ReadFields("", "DJDBDBIIBNM", false);
    const auto manager_offset = FindFieldOffset(task, "MMGDBGOIJEC", "UnityChan.SpringManager");
    const auto collect = metadata.Resolve("", "DJDBDBIIBNM", "Collect", "System.Void", {});
    if (!collect.code || manager_offset < 16)
        throw std::runtime_error("Spring Collect contract unavailable");
    SpringCollectContract contract{collect, {}, manager_offset, {}};
    try {
        contract.coupled_sample = metadata.Resolve("", "CANPMKJJJNK", "CHMGFKCEPPF", "System.Void",
                                                   {"PFDHDMPMEGE&", "RootMotion.IKJob.IKTransformRef[]"},
                                                   MethodKind::Static);
        if (!contract.coupled_sample.code)
            contract.coupled_sample_error = "coupled spring sample method unavailable";
    } catch (const std::exception& error) {
        contract.coupled_sample_error = error.what();
    } catch (...) {
        contract.coupled_sample_error = "coupled spring sample resolution failed";
    }
    return contract;
}

SpringAuthoredPoseLayout ResolveSpringAuthoredPoseLayout(RuntimeMetadata& metadata) {
    const auto task = metadata.ReadFields("", "DJDBDBIIBNM", false);
    const auto packet = metadata.ReadFields("", "PFDHDMPMEGE", false);
    const auto rotations =
        FindFieldOffset(packet, "OKPLAHOLOKL", "Unity.Collections.NativeArray<UnityEngine.Quaternion>");
    if (rotations != 0x50)
        throw std::runtime_error("Spring pose packet layout unavailable");

    // PFDHDMPMEGE is stored inline inside the standalone driver and coupled holder (minus managed object header 0x10).
    SpringAuthoredPoseLayout layout{};
    layout.packet = {rotations - 0x10, rotations - 0x08, 0x10, 0x18, 0x20};

    try {
        const auto driver = metadata.ReadFields("", "OKIPLLDOPCA", false);
        const auto transforms =
            FindFieldOffset(task, "EEBHGENEICK", "System.Collections.Generic.List<UnityEngine.Transform>");
        const auto driver_off = FindFieldOffset(task, "DNOOKOOHLIA", "OKIPLLDOPCA");
        const auto packet_off = FindFieldOffset(driver, "ICLIBPOMLHA", "PFDHDMPMEGE");
        if (transforms >= 16 && driver_off >= 16 && packet_off >= 16) {
            layout.standalone = {true, transforms, driver_off, packet_off, {}};
        } else {
            layout.standalone.error = "standalone spring pose input layout unavailable";
        }
    } catch (const std::exception& error) {
        layout.standalone.error = error.what();
    } catch (...) {
        layout.standalone.error = "standalone spring pose layout resolution failed";
    }

    try {
        const auto ik_task_off = FindFieldOffset(task, "CLGLOGJNKOI", "BCKLNJEBKLK");
        const auto ik_task = metadata.ReadFields("", "BCKLNJEBKLK", false);
        const auto job_off = FindFieldOffset(ik_task, "COKDGBEABHP", "BJPKCHPDJBO");
        const auto job = metadata.ReadFields("", "BJPKCHPDJBO", false);
        const auto transforms_off =
            FindFieldOffset(job, "IFBNCKCIAAG", "System.Collections.Generic.List<UnityEngine.Transform>");
        const auto holder_off = FindFieldOffset(job, "APPIHABBCGK", "PKIIEFHDOKD");
        const auto holder = metadata.ReadFields("", "PKIIEFHDOKD", false);
        const auto packet_off = FindFieldOffset(holder, "NFJFMDNNBIG", "PFDHDMPMEGE");
        if (ik_task_off >= 16 && job_off >= 16 && transforms_off >= 16 && holder_off >= 16 && packet_off >= 16) {
            layout.coupled = {true, ik_task_off, job_off, transforms_off, holder_off, packet_off, {}};
        } else {
            layout.coupled.error = "coupled spring pose input layout unavailable";
        }
    } catch (const std::exception& error) {
        layout.coupled.error = error.what();
    } catch (...) {
        layout.coupled.error = "coupled spring pose layout resolution failed";
    }

    return layout;
}
} // namespace hksr::api::detail
