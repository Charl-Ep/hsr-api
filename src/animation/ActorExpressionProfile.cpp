#include "ActorExpressionProfilePort.hpp"
#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace hksr::api::detail {
namespace {
void Validate(const ActorExpressionProfileInput &input) {
    const int sources = (!input.poses.empty() ? 1 : 0) + (!input.official_talk_asset.empty() ? 1 : 0) +
                        (!input.custom_full_poses.empty() ? 1 : 0);
    if (sources != 1 || input.graph_asset.find('\0') != input.graph_asset.npos ||
        input.official_talk_asset.find('\0') != input.official_talk_asset.npos)
        throw std::invalid_argument("expression profile requires exactly one valid pose source");
    if (!input.custom_full_poses.empty()) {
        if (!input.graph_asset.empty() || input.external_graph)
            throw std::invalid_argument("custom full emotion poses do not accept a graph asset");
        std::set<std::string> ids;
        for (const auto &pose : input.custom_full_poses)
            if (pose.id.empty() || pose.id.find('\0') != pose.id.npos || !ids.insert(pose.id).second ||
                pose.clip_path.empty() || pose.clip_path.find('\0') != pose.clip_path.npos)
                throw std::invalid_argument("invalid/duplicate custom full emotion pose");
        return;
    }
    const bool synthetic_clips = input.external_graph && !input.external_graph->clip_bundles.empty();
    // Explicit package poses require either clip_bundles (Schema 3 pure-clip mode)
    // or an EmoPlayableGraphConfig asset; official CharacterTalkEmotion may omit
    // graph_asset when binding a native actor's already-prepared MonoEmoPlayableGraph.
    if (!synthetic_clips && input.graph_asset.empty() && input.official_talk_asset.empty())
        throw std::invalid_argument("expression graph asset required");
    if (input.external_graph) {
        const auto &g = *input.external_graph;
        if (!synthetic_clips && input.graph_asset.empty())
            throw std::invalid_argument("external expression graph requires graph_asset");
        if (synthetic_clips) {
            for (const auto &src : g.clip_bundles)
                if (src.bundle_file.empty() || src.bundle_file.find('\0') != src.bundle_file.npos)
                    throw std::invalid_argument("external expression clip bundle path invalid");
            if (g.defaults.brow.empty() || g.defaults.eye.empty() || g.defaults.mouth.empty() ||
                g.defaults.eye_close.empty())
                throw std::invalid_argument("external expression clip bundles require default clip names");
        }
        if (g.bundle_file.find('\0') != g.bundle_file.npos ||
            g.animator_path.empty() || g.animator_path.find('\0') != g.animator_path.npos ||
            g.face_path.empty() || g.face_path.find('\0') != g.face_path.npos ||
            g.mask_path.find('\0') != g.mask_path.npos)
            throw std::invalid_argument("external graph face bindings required");
    }
    std::set<std::string> ids;
    for (const auto &pose : input.poses) {
        if (pose.id.empty() || pose.id.find('\0') != pose.id.npos || !ids.insert(pose.id).second)
            throw std::invalid_argument("invalid/duplicate expression pose id");
        for (const auto *track : {&pose.brow, &pose.eye, &pose.mouth})
            for (const auto &item : *track)
                if (item.clip.empty() || item.clip.find('\0') != item.clip.npos ||
                    !std::isfinite(item.left_weight) || !std::isfinite(item.right_weight) ||
                    item.left_weight < 0 || item.left_weight > 1 || item.right_weight < 0 ||
                    item.right_weight > 1)
                    throw std::invalid_argument("invalid expression clip/weight");
    }
}
class Profile final : public ActorExpressionProfile {
    ExpressionProfilePort port_;
    ExpressionProfileResult status_;
    ModelBindingToken binding_{};
    void *art_ = nullptr;
    bool prepared_ = false, prepare_attempted_ = false, closing_ = false, command_uncertain_ = false;
    void Error(const std::exception &error, ExpressionProfilePhase phase) {
        status_.phase = phase;
        status_.errors = {error.what()};
    }
    bool CanWrite(float duration) {
        status_.native_attempted = status_.native_returned = false;
        if (closing_ || !prepared_ || status_.phase == ExpressionProfilePhase::Failed || !binding_.model ||
            !std::isfinite(duration) || duration < 0) {
            status_.errors = {"expression binding unavailable or transition invalid"};
            return false;
        }
        if (!port_.current() || !port_.ready()) {
            status_.phase = ExpressionProfilePhase::Waiting;
            status_.errors = {"expression binding no longer current/ready"};
            return false;
        }
        return true;
    }
    ExpressionProfileResult Written(CallResult result) {
        status_.native_returned = result.returned;
        command_uncertain_ = !result.returned;
        status_.phase = result.returned ? ExpressionProfilePhase::Ready : ExpressionProfilePhase::Uncertain;
        if (result.returned)
            status_.errors.clear();
        else
            status_.errors = {"expression write outcome uncertain, exception=" +
                              std::to_string(result.exception)};
        return status_;
    }

  public:
    explicit Profile(ExpressionProfilePort port) : port_(std::move(port)) {}
    ExpressionProfileResult Prepare(const ActorExpressionProfileInput &input) override {
        if (prepare_attempted_)
            return status_;
        prepare_attempted_ = true;
        try {
            Validate(input);
            if (!port_.prepare || !port_.bind || !port_.ready || !port_.current || !port_.set_pose ||
                !port_.reset || !port_.seal || !port_.owner_ended || !port_.observe_retired || !port_.close)
                throw std::runtime_error("expression provider incomplete");
            status_.available_poses = port_.prepare(input);
            std::set<std::string> unique;
            for (const auto &name : status_.available_poses)
                if (name.empty() || !unique.insert(name).second)
                    throw std::runtime_error("invalid native expression library");
            if (unique.empty())
                throw std::runtime_error("native expression library empty");
            prepared_ = true;
            status_.phase = ExpressionProfilePhase::Prepared;
        } catch (const std::exception &error) {
            Error(error, ExpressionProfilePhase::Failed);
        }
        return status_;
    }
    ExpressionProfileResult Bind(ExpressionProfileBinding binding) override {
        status_.native_attempted = status_.native_returned = false;
        if (closing_ || !prepared_)
            return status_;
        if (binding_.model && binding.model.model == binding_.model &&
            binding.model.generation == binding_.generation && binding.private_art == art_)
            return Observe(); // Never replay native setup for the same epoch.
        try {
            if (!binding.model.model || !binding.model.generation || !binding.private_art ||
                !binding.current || !binding.current())
                throw std::runtime_error("invalid current expression Art binding");
            if (binding_.model)
                port_.seal(binding_);
            binding_ = binding.model;
            art_ = binding.private_art;
            command_uncertain_ = false;
            status_.errors.clear();
            status_.phase = port_.bind(std::move(binding)) ? ExpressionProfilePhase::Ready
                                                           : ExpressionProfilePhase::Waiting;
        } catch (const std::exception &error) {
            Error(error, ExpressionProfilePhase::Failed);
        }
        return status_;
    }
    ExpressionProfileResult PrepareArt(void *art) override {
        if (!prepared_ || closing_ || status_.phase == ExpressionProfilePhase::Failed)
            return status_;
        try {
            if (!art || !port_.prepare_art)
                throw std::runtime_error("external expression Art assembly unavailable");
            port_.prepare_art(art);
        } catch (const std::exception &error) {
            Error(error, ExpressionProfilePhase::Failed);
        }
        return status_;
    }
    ExpressionProfileResult Observe() override {
        if (closing_)
            return Close();
        status_.native_attempted = status_.native_returned = false;
        try {
            status_.pending_models = port_.observe_retired ? port_.observe_retired() : 0;
            if (prepared_ && binding_.model && status_.phase != ExpressionProfilePhase::Failed) {
                const bool ready = port_.current() && port_.ready();
                status_.phase = ready ? (command_uncertain_ ? ExpressionProfilePhase::Uncertain
                                                            : ExpressionProfilePhase::Ready)
                                      : ExpressionProfilePhase::Waiting;
            }
        } catch (const std::exception &error) {
            Error(error, ExpressionProfilePhase::Failed);
        }
        return status_;
    }
    ExpressionProfileResult SetPose(const std::string &id, float duration) override {
        try {
            if (!CanWrite(duration))
                return status_;
            if (std::find(status_.available_poses.begin(), status_.available_poses.end(), id) ==
                status_.available_poses.end()) {
                status_.errors = {"expression pose unavailable"};
                return status_;
            }
            status_.native_attempted = true;
            return Written(port_.set_pose(id, duration));
        } catch (const std::exception &error) {
            command_uncertain_ = status_.native_attempted;
            Error(error,
                  command_uncertain_ ? ExpressionProfilePhase::Uncertain : ExpressionProfilePhase::Waiting);
        }
        return status_;
    }
    ExpressionProfileResult Reset(float duration) override {
        try {
            if (!CanWrite(duration))
                return status_;
            status_.native_attempted = true;
            return Written(port_.reset(duration));
        } catch (const std::exception &error) {
            command_uncertain_ = status_.native_attempted;
            Error(error,
                  command_uncertain_ ? ExpressionProfilePhase::Uncertain : ExpressionProfilePhase::Waiting);
        }
        return status_;
    }
    void SealBeforeRelease(ModelBindingToken token) override {
        if (port_.seal)
            port_.seal(token); // No Graph writes in this callback.
        if (binding_.model == token.model && binding_.generation == token.generation) {
            binding_ = {};
            art_ = nullptr;
            if (!closing_ && prepared_)
                status_.phase = ExpressionProfilePhase::Prepared;
        }
    }
    void OwnerEnded() override {
        if (!closing_ && port_.owner_ended)
            port_.owner_ended();
        closing_ = true;
        binding_ = {};
        art_ = nullptr;
        if (status_.phase != ExpressionProfilePhase::Closed)
            status_.phase = ExpressionProfilePhase::Closing;
    }
    ExpressionProfileResult Close() override {
        if (status_.phase == ExpressionProfilePhase::Closed)
            return status_;
        OwnerEnded();
        status_.phase = ExpressionProfilePhase::Closing;
        status_.native_attempted = status_.native_returned = false;
        try {
            status_.pending_models = port_.observe_retired ? port_.observe_retired() : 0;
            if (!status_.pending_models && (!port_.close || port_.close()))
                status_.phase = ExpressionProfilePhase::Closed;
        } catch (const std::exception &error) {
            Error(error, ExpressionProfilePhase::Closing);
        }
        return status_;
    }
};
} // namespace
std::unique_ptr<ActorExpressionProfile> MakeExpressionProfile(ExpressionProfilePort port) {
    return std::make_unique<Profile>(std::move(port));
}
} // namespace hksr::api::detail
