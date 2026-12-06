#include "MaterialConsumerPort.hpp"
#include <hksr/managed/ManagedRoots.hpp>
#include <stdexcept>
#include <utility>

namespace hksr::api::detail {
namespace {
class Drain final : public MaterialConsumerDrain {
    MaterialConsumerPort port_;
    ManagedRoots roots_;
    std::vector<ManagedRootId> handles_, pending_scratch_;
    std::set<void *> kept_;
    std::set<int> materials_, textures_;
    MaterialConsumerInput input_;
    CharacterModelComponent *model_ = nullptr;
    MaterialConsumerScope scope_;
    MaterialDrainResult status_;
    std::vector<std::string> capture_errors_;
    bool started_ = false, captured_ = false, complete_capture_ = false, ended_ = false, noop_ = false;
    void *Keep(void *object, std::vector<ManagedRootId> &list) {
        if (!object)
            return nullptr;
        list.push_back(0);
        const auto id = roots_.Keep(object);
        list.back() = id;
        if (!roots_.Status(id).ready)
            throw std::runtime_error("material consumer root retention failed");
        return object;
    }
    void *Keep(void *object) {
        if (!object || kept_.count(object))
            return object;
        Keep(object, handles_);
        kept_.insert(object);
        return object;
    }
    bool Release(std::vector<ManagedRootId> &ids) {
        bool complete = true;
        for (auto &id : ids)
            if (id) {
                if (roots_.Release(id).complete) {
                    roots_.Forget(id);
                    id = 0;
                } else
                    complete = false;
            }
        return complete;
    }
    void Error(const std::exception &e) {
        status_.phase = MaterialDrainPhase::Unknown;
        status_.errors.push_back(e.what());
    }

  public:
    Drain(MaterialConsumerPort port, ReferenceMethods refs) : port_(std::move(port)), roots_(refs) {}
    MaterialDrainResult Arm(CharacterModelComponent *model, const MaterialConsumerInput &input) override {
        if (started_)
            throw std::logic_error("material observer is one Art epoch");
        started_ = true;
        try {
            if (!model || !input.private_art)
                throw std::runtime_error("material consumer observer inputs unavailable");
            if (input.owned_materials.empty() && input.owned_texture_uses.empty()) {
                noop_ = true;
                status_.phase = MaterialDrainPhase::Watching;
                return status_;
            }
            if (!port_.prepare || !port_.identity || !port_.capture || !port_.observe)
                throw std::runtime_error("material consumer observer inputs/backend unavailable");
            model_ = model;
            input_ = input;
            Keep(model);
            Keep(input.private_art);
            for (auto *renderer : input.renderers)
                Keep(renderer);
            for (auto *material : input.owned_materials) {
                if (!material)
                    throw std::invalid_argument("null owned material");
                Keep(material);
            }
            std::set<std::string> properties;
            for (const auto &use : input.owned_texture_uses) {
                if (use.property.empty() || !use.texture)
                    throw std::invalid_argument("invalid owned texture use");
                Keep(use.texture);
                properties.insert(use.property);
            }
            port_.prepare({properties.begin(), properties.end()}, [this](void *o) { return Keep(o); });
            for (auto *material : input.owned_materials)
                materials_.insert(port_.identity(material));
            for (const auto &use : input.owned_texture_uses)
                textures_.insert(port_.identity(use.texture));
            status_.phase = MaterialDrainPhase::Watching;
        } catch (const std::exception &e) {
            Error(e);
        }
        return status_;
    }
    MaterialDrainResult CaptureBeforeRelease() override {
        if (captured_)
            return status_; // never rediscover a pooled epoch
        captured_ = true;
        try {
            if (!started_ || ended_ || status_.phase != MaterialDrainPhase::Watching)
                throw std::runtime_error("material consumer capture was not armed/current");
            if (noop_) {
                complete_capture_ = true;
                status_.phase = MaterialDrainPhase::Captured;
                return status_;
            }
            scope_ = port_.capture(model_, input_, [this](void *o) { return Keep(o); });
            complete_capture_ = true;
            status_.captured_caches = scope_.caches.size();
            status_.phase = MaterialDrainPhase::Captured;
        } catch (const std::exception &e) {
            Error(e);
            capture_errors_ = status_.errors;
        }
        return status_;
    }
    MaterialDrainResult Observe() override {
        if (status_.phase == MaterialDrainPhase::Clear || status_.phase == MaterialDrainPhase::Closed)
            return status_;
        status_.errors.clear();
        if (!complete_capture_) {
            status_.phase = MaterialDrainPhase::Unknown;
            status_.errors = capture_errors_;
            status_.errors.push_back("material consumer release scope was not completely captured");
            return status_;
        }
        if (noop_) {
            status_.phase = MaterialDrainPhase::Clear;
            return status_;
        }
        std::vector<ManagedRootId> scratch;
        try {
            const auto references =
                port_.observe(scope_, [this, &scratch](void *o) { return Keep(o, scratch); });
            std::set<int> materials, textures;
            for (int id : references.materials)
                if (materials_.count(id))
                    materials.insert(id);
            for (int id : references.textures)
                if (textures_.count(id))
                    textures.insert(id);
            status_.retained_materials = materials.size();
            status_.retained_textures = textures.size();
            status_.phase = materials.empty() && textures.empty() ? MaterialDrainPhase::Clear
                                                                  : MaterialDrainPhase::Retained;
        } catch (const std::exception &e) {
            Error(e);
        }
        if (!Release(scratch)) {
            pending_scratch_.insert(pending_scratch_.end(), scratch.begin(), scratch.end());
            status_.errors.push_back("material observation scratch GC release unresolved");
        }
        return status_;
    }
    void OwnerEnded() override {
        ended_ = true;
    }
    MaterialDrainResult CloseUnsubmitted() override {
        if (captured_) {
            status_.phase = MaterialDrainPhase::Unknown;
            status_.errors = {"cannot discard a captured official consumer as unsubmitted"};
            return status_;
        }
        status_.phase = MaterialDrainPhase::Clear;
        return Close();
    }
    MaterialDrainResult Close() override {
        if (status_.phase == MaterialDrainPhase::Closed)
            return status_;
        if (status_.phase != MaterialDrainPhase::Clear)
            return Observe();
        status_.errors.clear();
        const bool scratch = Release(pending_scratch_);
        const bool inputs = Release(handles_);
        if (scratch && inputs)
            status_.phase = MaterialDrainPhase::Closed;
        else
            status_.errors.push_back("material consumer GC roots release unresolved");
        return status_;
    }
};
} // namespace
std::unique_ptr<MaterialConsumerDrain> MakeMaterialConsumerDrain(MaterialConsumerPort port,
                                                                 ReferenceMethods refs) {
    return std::make_unique<Drain>(std::move(port), refs);
}
} // namespace hksr::api::detail
