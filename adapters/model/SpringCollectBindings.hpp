#pragma once
#include <hksr/metadata/RuntimeMetadata.hpp>
#include <cstddef>
#include <string>

namespace hksr::api::detail {
struct SpringCollectContract {
    Method collect;
    Method coupled_sample;
    std::size_t manager_offset = 0;
    std::string coupled_sample_error;
};

struct SpringPacketLayout {
    std::size_t rotations_buffer_offset = 0;
    std::size_t rotations_count_offset = 0;
    std::size_t list_items_offset = 0;
    std::size_t list_size_offset = 0;
    std::size_t array_data_offset = 0;
};

struct StandaloneSpringLayout {
    bool available = false;
    std::size_t transforms_offset = 0;
    std::size_t driver_offset = 0;
    std::size_t packet_offset = 0;
    std::string error;
};

struct CoupledSpringLayout {
    bool available = false;
    std::size_t ik_task_offset = 0;
    std::size_t job_offset = 0;
    std::size_t transforms_offset = 0;
    std::size_t holder_offset = 0;
    std::size_t packet_offset = 0;
    std::string error;
};

struct SpringAuthoredPoseLayout {
    SpringPacketLayout packet{};
    StandaloneSpringLayout standalone{};
    CoupledSpringLayout coupled{};
};

SpringCollectContract ResolveSpringCollectContract(RuntimeMetadata&);
SpringAuthoredPoseLayout ResolveSpringAuthoredPoseLayout(RuntimeMetadata&);
} // namespace hksr::api::detail
