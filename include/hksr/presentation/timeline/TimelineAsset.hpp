#pragma once
#include <hksr/metadata/RuntimeMetadata.hpp>
#include <hksr/managed/References.hpp>
#include <memory>
namespace hksr::api {
enum class TimelineTrackKind { Other, Marker, EnvironmentLight };
struct TimelineTrackInfo {
    std::string type;
    bool muted = false;
    int markers = 0;
    TimelineTrackKind kind = TimelineTrackKind::Other;
};
struct TimelineAssetInfo {
    std::vector<TimelineTrackInfo> tracks;
    bool complete = false;
    std::string error;
};
// Resource data only: no Director, graph creation, playback or shared mutation.
// Calls on the official engine thread; returned data contains no game pointers.
class HKSR_API TimelineAssetReader {
  public:
    TimelineAssetReader(MethodResolver&, ManagedObjects&, ObjectMetadata&, ReferenceMethods);
    ~TimelineAssetReader();
    TimelineAssetReader(const TimelineAssetReader&) = delete;
    TimelineAssetReader& operator=(const TimelineAssetReader&) = delete;
    TimelineAssetInfo Inspect(const std::string& path);

  private:
    struct State;
    State* state_;
};
}
