#include "../../src/model/MaterialConsumerPort.hpp"
#include <Windows.h>
#include <iostream>
#include <map>
#include <stdexcept>
using namespace hksr::api;
using namespace hksr::api::detail;
namespace {
std::map<int, void *> handles;
int sequence = 0, free_calls = 0, info, model, art, renderer, material, texture, cache, block;
bool fail_free = false;
int __fastcall Retain(void *object, int, int kind, void *) {
    if (kind != 2)
        throw std::runtime_error("expected strong root");
    handles[++sequence] = object;
    return sequence;
}
void *__fastcall Target(int id, void *) {
    return handles.at(id);
}
void __fastcall Free(int id, void *) {
    ++free_calls;
    if (fail_free)
        RaiseException(0xe0423001, 0, 0, nullptr);
    handles.erase(id);
}
template <class T> Method M(T f) {
    return {reinterpret_cast<void *>(f), &info};
}
void CheckAt(bool value, int line) {
    if (!value)
        throw std::runtime_error("material consumer drain mismatch line " + std::to_string(line));
}
#define Check(value) CheckAt((value), __LINE__)
} // namespace
int main() {
    try {
        const ReferenceMethods refs{M(Retain), M(Target), M(Free)};
        MaterialConsumerReferences references;
        bool fail_capture = false, fail_read = false;
        int captures = 0, reads = 0;
        MaterialConsumerPort port{[](const auto &names, const ConsumerRetain &) {
                                      Check(names == std::vector<std::string>{"_MainTex"});
                                  },
                                  [](void *object) {
                                      return object == &material ? 10 : object == &texture ? 20 : 99;
                                  },
                                  [&](auto *, const auto &, const ConsumerRetain &keep) {
                                      ++captures;
                                      keep(&cache);
                                      keep(&block);
                                      if (fail_capture)
                                          throw std::runtime_error("DEG cache list unread");
                                      return MaterialConsumerScope{{&cache}, {}, {&block}};
                                  },
                                  [&](const auto &scope, const ConsumerRetain &keep) {
                                      ++reads;
                                      Check(scope.caches == std::vector<void *>{&cache});
                                      keep(&material);
                                      if (fail_read)
                                          throw std::runtime_error("cache[0]._InstMats texture unread");
                                      return references;
                                  }};
        MaterialConsumerInput input{&art, {&renderer}, {&material}, {{"_MainTex", &texture}}};
        auto start = [&] {
            auto drain = MakeMaterialConsumerDrain(port, refs);
            Check(drain->Arm(reinterpret_cast<CharacterModelComponent *>(&model), input).phase ==
                  MaterialDrainPhase::Watching);
            return drain;
        };
        {
            auto drain = start();
            Check(drain->CaptureBeforeRelease().phase == MaterialDrainPhase::Captured);
            drain->CaptureBeforeRelease();
            Check(captures == 1);
            references.materials = {10};
            Check(drain->Observe().phase == MaterialDrainPhase::Retained);
            references = {{99}, {20}}; // official clone has different material identity
            Check(drain->Observe().retained_textures == 1);
            drain->OwnerEnded();
            Check(drain->Observe().phase == MaterialDrainPhase::Retained); // outer owner/null is insufficient
            fail_read = true;
            const auto unread = drain->Observe();
            Check(unread.phase == MaterialDrainPhase::Unknown &&
                  unread.errors[0].find("_InstMats") != std::string::npos);
            fail_read = false;
            references = {{99}, {99}}; // same captured cache reused, no owned resources
            Check(drain->Observe().phase == MaterialDrainPhase::Clear);
            const auto before = reads;
            drain->Observe();
            Check(reads == before); // terminal clear does not inspect destroyed resources
            Check(drain->Close().phase == MaterialDrainPhase::Closed && handles.empty());
        }
        {
            auto drain = start();
            Check(drain->CloseUnsubmitted().phase == MaterialDrainPhase::Closed && handles.empty());
        }
        {
            auto drain = start();
            drain->CaptureBeforeRelease();
            references = {};
            Check(drain->Observe().phase == MaterialDrainPhase::Clear);
            fail_free = true;
            Check(drain->Close().phase == MaterialDrainPhase::Clear);
            fail_free = false;
            const auto frees = free_calls;
            Check(drain->Close().phase == MaterialDrainPhase::Clear && free_calls == frees);
            // An uncertain Free is never retried. Its diagnostic owner stays pending.
        }
        {
            auto drain = start();
            fail_capture = true;
            Check(drain->CaptureBeforeRelease().phase == MaterialDrainPhase::Unknown);
            fail_capture = false;
            drain->OwnerEnded();
            Check(drain->Observe().phase == MaterialDrainPhase::Unknown);
            Check(drain->CloseUnsubmitted().phase == MaterialDrainPhase::Unknown);
            Check(!handles.empty()); // deliberately retain unresolved scope; no false cleanup
        }
        {
            // Empty private material/texture set short-circuits without requiring observation port callbacks.
            MaterialConsumerPort empty_port;
            auto drain = detail::MakeMaterialConsumerDrain(std::move(empty_port), refs);
            MaterialConsumerInput empty_input;
            empty_input.private_art = &art;
            Check(drain->Arm(reinterpret_cast<CharacterModelComponent*>(&model), empty_input).phase ==
                  MaterialDrainPhase::Watching);
            Check(drain->CaptureBeforeRelease().phase == MaterialDrainPhase::Captured);
            Check(drain->Observe().phase == MaterialDrainPhase::Clear);
            Check(drain->Close().phase == MaterialDrainPhase::Closed);
        }
        std::cout << "Material consumer ownership, clone texture references, unknown capture, clear, empty-set "
                     "fast-path and uncertain-GC no-replay passed.\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
