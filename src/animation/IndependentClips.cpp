#include "IndependentClips.hpp"
#include "../../adapters/animation/IndependentClipBindings.hpp"
#include "../unity/PlayableToken.hpp"
#include <hksr/metadata/RuntimeMetadata.hpp>
#include <hksr/native/Invocation.hpp>
#include <hksr/managed/ManagedRoots.hpp>
#include <hksr/unity/AssetLeases.hpp>
#include <hksr/unity/LocalAssetBundle.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <vector>

namespace hksr::api::detail {
namespace {
void Require(CallResult call, const char* operation) {
    if (!call.returned)
        throw std::runtime_error(operation);
}
} // namespace

struct IndependentClips::State {
    MethodResolver& resolver;
    ManagedObjects& objects;
    AssetLeases leases;
    ManagedRoots roots;
    IndependentClipMethods methods;
    CarrierHandoffMethods carrier;
    BodyMaskMethods body_mask;
    Method root_motion;
    PlayableToken graph, binding, mixer, layer_mixer;
    struct Track {
        PlayableToken start, loop, fade_out;
        int start_slot = 0;
        int loop_slot = 1;
        int fade_slot = 2;
        double start_length = 0, loop_length = 0, last_start = 0;
        float fade_duration = 0.f;
        float entry_alpha = 1.f;
        float succ_weight = 0.f;
        bool available = false, loop_connected = false, fading = false;
    };
    Track active;
    bool carrier_overlay = false;
    float output_weight = 1.f;
    bool output_fading = false;
    float output_fade_from = 1.f;
    float output_fade_to = 1.f;
    float output_fade_duration = 0.f;
    double output_fade_start_clock = 0.0;
    bool stop_on_output_fade_done = false;
    std::map<std::string, AssetLeaseId> loaded;
    LocalAssetBundle::Factory bundle_factory;
    std::map<std::string, std::unique_ptr<LocalAssetBundle>> bundles;
    std::map<std::string, void*> bundle_clips;
    std::vector<ManagedRootId> inputs;
    void* animator = nullptr;
    void* clip_type = nullptr;
    void* mono_type = nullptr;
    void* graph_name = nullptr;
    void* suppressed_layer_name = nullptr;
    void* saved_controller = nullptr;
    ManagedRootId saved_controller_root = 0;
    void* saved_mono = nullptr;
    ManagedRootId saved_mono_root = 0;
    // Cached per-Animator AvatarMask excluding the facial rig subtree (joint_skin_GRP).
    void* cached_mask_animator = nullptr;
    void* body_mask_obj = nullptr;
    ManagedRootId body_mask_root = 0;
    bool saved_root_motion = true;
    double rate = 1;
    std::optional<bool> applied_root_motion;

    State(MethodResolver& res, ManagedObjects& obj, ReferenceMethods r)
        : resolver(res), objects(obj), leases(r), roots(r), methods(ResolveIndependentClipMethods(res)),
          carrier(ResolveCarrierHandoffMethods(res)), body_mask(ResolveBodyMaskMethods(res)) {}

    void* Hold(ObjectResult result) {
        Require(result.call, "prepare independent animation input");
        const auto id = roots.Keep(result.object);
        inputs.push_back(id);
        if (!roots.Status(id).ready)
            throw std::runtime_error("retain independent animation input");
        return result.object;
    }
    void* Load(const std::string& path) {
        constexpr const char* kBundlePrefix = "bundle://";
        if (path.rfind(kBundlePrefix, 0) == 0) {
            if (const auto cached = bundle_clips.find(path); cached != bundle_clips.end())
                return cached->second;
            if (!bundle_factory)
                throw std::runtime_error("local clip bundle factory unavailable");
            const std::string rest = path.substr(9);
            const auto p1 = rest.find('|');
            const auto p2 = p1 == std::string::npos ? std::string::npos : rest.find('|', p1 + 1);
            if (p1 == std::string::npos || p2 == std::string::npos)
                throw std::invalid_argument("malformed bundle clip URI: " + path);
            const std::string file = rest.substr(0, p1);
            const std::uint64_t offset = std::stoull(rest.substr(p1 + 1, p2 - p1 - 1));
            const std::string address = rest.substr(p2 + 1);
            if (file.empty() || address.empty())
                throw std::invalid_argument("incomplete bundle clip URI: " + path);
            if (!clip_type)
                clip_type = Hold(ResolveAnimationClipType(objects));
            const std::string bkey = offset == 0 ? file : (file + "#@" + std::to_string(offset));
            auto it = bundles.find(bkey);
            if (it == bundles.end())
                it = bundles.emplace(bkey, bundle_factory()).first;
            auto loaded_clip = it->second->LoadAtOffset(file, offset, address, clip_type);
            if (!loaded_clip.call.returned || !loaded_clip.object)
                return nullptr;
            void* kept = Hold(loaded_clip);
            bundle_clips.emplace(path, kept);
            return kept;
        }
        if (const auto old = loaded.find(path); old != loaded.end()) {
            if (auto* asset = leases.Object(old->second))
                return asset;
            if (!leases.Release(old->second).complete)
                return nullptr;
            leases.Forget(old->second);
            loaded.erase(old);
        }
        if (!clip_type)
            clip_type = Hold(ResolveAnimationClipType(objects));
        const auto text = objects.NewStringUtf8(path.c_str());
        Require(text.call, "create animation clip path");
        const auto id = roots.Keep(text.object);
        inputs.push_back(id);
        if (!roots.Status(id).ready)
            throw std::runtime_error("retain animation clip path");
        const auto lease = leases.Acquire(text.object, clip_type, false);
        loaded.emplace(path, lease);
        if (roots.Release(id).complete) {
            roots.Forget(id);
            inputs.pop_back();
        }
        return leases.Object(lease);
    }
    void ApplyRootMotionFlag(void* receiver, std::optional<bool> apply_root_motion) {
        if (!apply_root_motion || apply_root_motion == applied_root_motion)
            return;
        if (!root_motion.code)
            root_motion = ResolveAnimatorRootMotionSetter(resolver);
        Require(native::CallVoid(root_motion, receiver, *apply_root_motion), "configure clip root motion");
        applied_root_motion = apply_root_motion;
    }
    void SuspendCarrier(void* receiver) {
        if (!carrier.ready || !receiver || carrier_overlay || saved_controller)
            return;
        void* ctrl = nullptr;
        if (!native::Call(carrier.get_controller, &ctrl, receiver).returned || !ctrl)
            return;
        bool rm = true;
        if (native::Call(carrier.get_root_motion, &rm, receiver).returned)
            saved_root_motion = rm;
        if (!mono_type) {
            const auto mt = ResolveMonoAvatarType(objects);
            if (mt.call.returned && mt.object)
                mono_type = Hold(mt);
        }
        if (mono_type) {
            void* go = nullptr;
            void* mono = nullptr;
            if (native::Call(carrier.comp_go, &go, receiver).returned && go &&
                native::Call(carrier.get_in_parent, &mono, go, mono_type).returned && mono) {
                const auto mono_id = roots.Keep(mono);
                if (roots.Status(mono_id).ready) {
                    saved_mono = mono;
                    saved_mono_root = mono_id;
                    native::CallVoid(carrier.forbid_foot_ik, mono, true);
                }
            }
        }
        if (methods.output_weight.code) {
            // Keep the native RuntimeAnimatorController alive underneath the PlayableGraph.
            carrier_overlay = true;
            return;
        }
        const auto ctrl_id = roots.Keep(ctrl);
        if (!roots.Status(ctrl_id).ready)
            return;
        saved_controller = ctrl;
        saved_controller_root = ctrl_id;
        native::CallVoid(carrier.set_controller, receiver, static_cast<void*>(nullptr));
    }
    void RestoreCarrier(void* receiver, bool apply_native) {
        if (apply_native && carrier.ready && receiver && (carrier_overlay || saved_controller)) {
            if (!carrier_overlay && saved_controller) {
                native::CallVoid(carrier.set_controller, receiver, saved_controller);
                if (!suppressed_layer_name && carrier.suppressed_layer_name && *carrier.suppressed_layer_name) {
                    const auto rn = objects.NewStringUtf8(carrier.suppressed_layer_name);
                    if (rn.call.returned && rn.object)
                        suppressed_layer_name = Hold(rn);
                }
                if (suppressed_layer_name) {
                    std::int32_t layer_idx = -1;
                    if (native::Call(carrier.get_layer_index, &layer_idx, receiver, suppressed_layer_name).returned &&
                        layer_idx >= 0) {
                        native::CallVoid(carrier.set_layer_weight, receiver, layer_idx, 0.0f);
                    }
                }
                if (carrier.update.code)
                    native::CallVoid(carrier.update, receiver, 0.0f);
            }
            native::CallVoid(carrier.set_root_motion, receiver, saved_root_motion);
            if (saved_mono) {
                native::CallVoid(carrier.forbid_foot_ik, saved_mono, false);
                void* grounder = nullptr;
                if (native::Call(carrier.get_grounder_ik, &grounder, saved_mono).returned && grounder) {
                    native::CallVoid(carrier.behaviour_set_enabled, grounder, true);
                }
                native::CallVoid(carrier.enable_foot_ik, saved_mono);
            }
        }
        carrier_overlay = false;
        if (saved_mono_root) {
            if (roots.Release(saved_mono_root).complete)
                roots.Forget(saved_mono_root);
            saved_mono_root = 0;
            saved_mono = nullptr;
        }
        if (saved_controller_root) {
            if (roots.Release(saved_controller_root).complete)
                roots.Forget(saved_controller_root);
            saved_controller_root = 0;
            saved_controller = nullptr;
        }
    }
    void SetOutputWeight(float w) {
        output_weight = std::clamp(w, 0.f, 1.f);
        if (methods.output_weight.code && binding.handle)
            Require(native::CallVoid(methods.output_weight, &binding, output_weight), "set animation output weight");
    }
    void StartOutputFade(float from, float to, float duration, bool stop_after) {
        output_fade_from = std::clamp(from, 0.f, 1.f);
        output_fade_to = std::clamp(to, 0.f, 1.f);
        output_fade_duration = duration;
        output_fade_start_clock = Time(mixer);
        output_fading = true;
        stop_on_output_fade_done = stop_after;
        SetOutputWeight(output_fade_from);
    }
    void ClearOutputFade() {
        output_fading = false;
        output_fade_from = output_weight;
        output_fade_to = output_weight;
        output_fade_duration = 0.f;
        output_fade_start_clock = 0.0;
        stop_on_output_fade_done = false;
    }
    bool ReadUtf8(void* managed_string, std::string& out) const {
        out.clear();
        if (!managed_string || !body_mask.string_length.code || !body_mask.string_chars.code)
            return false;
        std::int32_t len = 0;
        if (!native::Call(body_mask.string_length, &len, managed_string).returned || len < 0)
            return false;
        out.reserve(static_cast<std::size_t>(len));
        for (std::int32_t i = 0; i < len; ++i) {
            std::uint16_t ch = 0;
            if (!native::Call(body_mask.string_chars, &ch, managed_string, i).returned)
                return false;
            std::uint32_t cp = ch;
            if (ch >= 0xD800 && ch <= 0xDBFF && i + 1 < len) {
                std::uint16_t low = 0;
                if (!native::Call(body_mask.string_chars, &low, managed_string, i + 1).returned)
                    return false;
                if (low >= 0xDC00 && low <= 0xDFFF) {
                    cp = 0x10000u + ((static_cast<std::uint32_t>(ch - 0xD800u) << 10) |
                                     static_cast<std::uint32_t>(low - 0xDC00u));
                    ++i;
                }
            }
            if (cp < 0x80u) {
                out.push_back(static_cast<char>(cp));
            } else if (cp < 0x800u) {
                out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
                out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
            } else if (cp < 0x10000u) {
                out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
                out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
                out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
            } else {
                out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
                out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
                out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
                out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
            }
        }
        return true;
    }
    void ReleaseBodyMask(bool destroy_native) {
        if (destroy_native && body_mask_obj && body_mask.destroy_object.code)
            native::CallVoid(body_mask.destroy_object, body_mask_obj);
        if (body_mask_root) {
            if (roots.Release(body_mask_root).complete)
                roots.Forget(body_mask_root);
            body_mask_root = 0;
        }
        body_mask_obj = nullptr;
        cached_mask_animator = nullptr;
    }
    struct MaskEntry {
        std::string path;
        bool active = true;
    };
    bool CollectMaskEntries(void* root_tr, std::vector<MaskEntry>& entries, bool& found_excluded) const {
        entries.clear();
        found_excluded = false;
        entries.push_back({"", true});
        struct Frame {
            void* tr = nullptr;
            std::string prefix;
            int depth = 0;
        };
        std::vector<Frame> stack;
        stack.push_back({root_tr, {}, 0});
        constexpr int max_depth = 64;
        constexpr std::size_t max_entries = 4096;
        std::string node_name;
        while (!stack.empty()) {
            Frame cur = std::move(stack.back());
            stack.pop_back();
            if (cur.depth >= max_depth)
                continue;
            std::int32_t child_count = 0;
            if (!native::Call(body_mask.tr_child_count, &child_count, cur.tr).returned || child_count < 0)
                return false;
            std::vector<Frame> children;
            children.reserve(static_cast<std::size_t>(child_count));
            for (std::int32_t i = 0; i < child_count; ++i) {
                void* child_tr = nullptr;
                void* managed_name = nullptr;
                if (!native::Call(body_mask.tr_get_child, &child_tr, cur.tr, i).returned || !child_tr ||
                    !native::Call(body_mask.obj_name, &managed_name, child_tr).returned || !managed_name ||
                    !ReadUtf8(managed_name, node_name)) {
                    return false;
                }
                std::string rel_path = cur.prefix.empty() ? node_name : (cur.prefix + "/" + node_name);
                if (body_mask.excluded_transform_token && *body_mask.excluded_transform_token &&
                    node_name == body_mask.excluded_transform_token) {
                    found_excluded = true;
                    entries.push_back({std::move(rel_path), false});
                    if (entries.size() > max_entries)
                        return false;
                    // Skip recursing into the excluded facial subtree; absent descendants are masked out.
                    continue;
                }
                entries.push_back({rel_path, true});
                if (entries.size() > max_entries)
                    return false;
                children.push_back({child_tr, std::move(rel_path), cur.depth + 1});
            }
            for (auto it = children.rbegin(); it != children.rend(); ++it)
                stack.push_back(std::move(*it));
        }
        return true;
    }
    void EnsureBodyMask(void* receiver) {
        if (!body_mask.ready || !receiver)
            return;
        if (cached_mask_animator == receiver)
            return;
        ReleaseBodyMask(true);
        void* root_tr = nullptr;
        if (!native::Call(body_mask.comp_transform, &root_tr, receiver).returned || !root_tr)
            return;
        std::vector<MaskEntry> entries;
        bool found_excluded = false;
        if (!CollectMaskEntries(root_tr, entries, found_excluded))
            return;
        if (found_excluded) {
            const auto allocated = AllocateAvatarMask(objects);
            if (allocated.call.returned && allocated.object) {
                const auto mask_id = roots.Keep(allocated.object);
                if (roots.Status(mask_id).ready) {
                    body_mask_obj = allocated.object;
                    body_mask_root = mask_id;
                    bool mask_ok =
                        native::CallVoid(body_mask.mask_ctor, body_mask_obj).returned &&
                        native::CallVoid(body_mask.mask_set_count, body_mask_obj,
                                         static_cast<std::int32_t>(entries.size()))
                            .returned;
                    for (std::size_t i = 0; mask_ok && i < entries.size(); ++i) {
                        const auto managed_path = objects.NewStringUtf8(entries[i].path.c_str());
                        mask_ok = managed_path.call.returned && managed_path.object &&
                                  native::CallVoid(body_mask.mask_set_path, body_mask_obj,
                                                   static_cast<std::int32_t>(i), managed_path.object)
                                      .returned &&
                                  native::CallVoid(body_mask.mask_set_active, body_mask_obj,
                                                   static_cast<std::int32_t>(i), entries[i].active)
                                      .returned;
                    }
                    if (!mask_ok)
                        ReleaseBodyMask(true);
                }
            }
        }
        cached_mask_animator = receiver;
    }
    bool TryAttachBodyMask() {
        if (!body_mask.ready || !body_mask_obj)
            return false;
        bool created = false;
        if (!native::Call(body_mask.create_layer_mixer, &created, &graph, &layer_mixer).returned || !created) {
            layer_mixer = {};
            return false;
        }
        bool connected = false;
        if (!native::CallVoid(methods.input_count, &layer_mixer, 1).returned ||
            !native::Call(methods.connect, &connected, &graph, &mixer, 0, &layer_mixer, 0).returned || !connected ||
            !native::CallVoid(methods.weight, &layer_mixer, 0, 1.f).returned ||
            !native::CallVoid(body_mask.set_layer_mask, &layer_mixer, std::uint32_t{0}, body_mask_obj).returned) {
            layer_mixer = {};
            return false;
        }
        return true;
    }
    void Open(void* receiver, std::optional<bool> apply_root_motion) {
        if (!graph_name)
            graph_name = Hold(objects.NewStringUtf8("HKSR.ActorClips"));
        EnsureBodyMask(receiver);
        SuspendCarrier(receiver);
        applied_root_motion.reset();
        ApplyRootMotionFlag(receiver, apply_root_motion.value_or(false));
        Require(native::CallVoid(methods.create, graph_name, &graph), "create animation graph");
        bool created = false;
        Require(native::Call(methods.output, &created, &graph, graph_name, &binding), "create animation output");
        if (!created)
            throw std::runtime_error("create animation output returned false");
        Require(native::CallVoid(methods.target, &binding, receiver), "bind animation output");
        constexpr int game_time = 1; // DirectorUpdateMode.GameTime
        Require(native::CallVoid(methods.update, &graph, game_time), "set animation graph time");
        created = false;
        Require(native::Call(methods.create_mixer, &created, &graph, true, &mixer), "create animation mixer");
        if (!created)
            throw std::runtime_error("create animation mixer returned false");
        Require(native::CallVoid(methods.input_count, &mixer, 3), "set animation mixer inputs");
        PlayableToken& output_source = TryAttachBodyMask() ? layer_mixer : mixer;
        Require(native::CallVoid(methods.source, &binding, &output_source, 0), "connect animation mixer to output");
        animator = receiver;
        output_weight = 1.f;
        ClearOutputFade();
    }
    double Duration(void* asset) {
        float value = 0;
        Require(native::Call(methods.length, &value, asset), "read clip duration");
        if (!std::isfinite(value) || value <= 0)
            throw std::runtime_error("public action clip duration unavailable");
        return value;
    }
    void Node(PlayableToken& node, void* asset, bool loop) {
        bool created = false;
        Require(native::Call(methods.clip, &created, &graph, asset, &node), "create clip playable");
        if (!created)
            throw std::runtime_error("create clip playable returned false");
        Require(native::CallVoid(methods.loop_override, &node, true), "enable clip loop override");
        Require(native::CallVoid(methods.loop_time, &node, loop), "set clip loop policy");
    }
    void Connect(PlayableToken& node, int slot, double start_time = 0.0) {
        bool connected = false;
        Require(native::Call(methods.connect, &connected, &graph, &node, 0, &mixer, slot),
                "connect animation clip");
        if (!connected)
            throw std::runtime_error("animation mixer returned false while connecting clip");
        Require(native::CallVoid(methods.set_time, &node, start_time), "set the clip clock");
        Require(native::CallVoid(methods.set_speed, &node, rate), "set clip playback rate");
    }
    void SetSlotWeight(int slot, float w) {
        Require(native::CallVoid(methods.weight, &mixer, slot, w), "set clip blend weight");
    }
    void ApplySlotWeights() {
        const float entry = active.fading ? active.entry_alpha : 1.f;
        const float w_fade = active.fading ? (1.f - entry) : 0.f;
        const float w_start = active.start.handle ? entry * (1.f - active.succ_weight) : 0.f;
        const float w_loop = active.loop_connected ? entry * active.succ_weight : 0.f;
        SetSlotWeight(active.fade_slot, w_fade);
        SetSlotWeight(active.start_slot, w_start);
        SetSlotWeight(active.loop_slot, w_loop);
    }
    double Time(PlayableToken& node) {
        double time = 0;
        Require(native::Call(methods.get_time, &time, &node), "read public action clip clock");
        return time;
    }
    ClipPlaybackSample Sample() {
        return {active.last_start, active.loop_connected ? Time(active.loop) / active.loop_length : 0.0,
                active.available, active.start.handle != 0, active.loop_connected, active.loop.handle != 0};
    }
    void Drop(PlayableToken& node, int slot, bool connected) {
        if (node.handle) {
            if (connected)
                Require(native::CallVoid(methods.disconnect, &graph, &mixer, slot),
                        "disconnect retired playable");
            Require(native::CallVoid(methods.dispose_node, &graph, &node), "destroy retired playable");
            node = {};
        }
    }
    void DropAllActive() {
        Drop(active.fade_out, active.fade_slot, active.fading);
        Drop(active.start, active.start_slot, active.start.handle != 0);
        Drop(active.loop, active.loop_slot, active.loop_connected);
        active = {};
    }
    bool ClearGraph(bool restore_carrier = true) {
        void* prev_animator = animator;
        if (graph.handle) {
            bool exists = false;
            if (!native::Call(methods.valid, &exists, &graph).returned)
                return false;
            if (exists && !native::CallVoid(methods.destroy, &graph).returned)
                return false;
        }
        graph = binding = mixer = layer_mixer = {};
        active = {};
        animator = nullptr;
        applied_root_motion.reset();
        output_weight = 1.f;
        ClearOutputFade();
        RestoreCarrier(prev_animator, restore_carrier && prev_animator != nullptr);
        return true;
    }
};

IndependentClips::IndependentClips(RuntimeMetadata& m, ReferenceMethods r) : IndependentClips(m, m, r) {
    try {
        state_->bundle_factory = LocalAssetBundle::Bind(m);
    } catch (...) {
    }
}
IndependentClips::IndependentClips(MethodResolver& res, ManagedObjects& obj, ReferenceMethods r)
    : state_(std::make_unique<State>(res, obj, r)) {}
IndependentClips::~IndependentClips() = default;

void IndependentClips::Play(void* animator, const std::string& start, const std::string& loop,
                            std::optional<bool> apply_root_motion, std::optional<bool> loop_override,
                            float blend_in_seconds) {
    auto& s = *state_;
    auto* first = s.Load(start);
    auto* successor = loop.empty() || start == loop ? nullptr : s.Load(loop);
    if (!first || (!loop.empty() && start != loop && !successor))
        throw std::runtime_error("public action clip unavailable");
    State::Track next{};
    next.start_length = s.Duration(first);
    next.loop_length = successor ? s.Duration(successor) : 0;
    bool repeats = false;
    if (!successor) {
        if (loop_override)
            repeats = *loop_override;
        else
            Require(native::Call(s.methods.native_loop, &repeats, first), "read native clip loop setting");
    }
    const bool valid_fade = std::isfinite(blend_in_seconds) && blend_in_seconds > 1e-3f;
    try {
        bool opened = false;
        if (animator != s.animator) {
            if (!s.ClearGraph())
                throw std::runtime_error("previous model animation graph still pending");
            s.Open(animator, apply_root_motion);
            opened = true;
        } else {
            // Update root-motion flag in place without tearing down the live PlayableGraph.
            s.ApplyRootMotionFlag(animator, apply_root_motion);
        }

        if (opened) {
            if (s.carrier_overlay && valid_fade)
                s.StartOutputFade(0.f, 1.f, blend_in_seconds, false);
            else {
                s.ClearOutputFade();
                s.SetOutputWeight(1.f);
            }
        } else if (s.stop_on_output_fade_done || s.output_weight < 1.f - 1e-4f) {
            if (s.carrier_overlay && valid_fade)
                s.StartOutputFade(s.output_weight, 1.f, blend_in_seconds, false);
            else {
                s.ClearOutputFade();
                s.SetOutputWeight(1.f);
            }
        }

        const bool has_outgoing = s.active.start.handle != 0 ||
                                  (s.active.loop_connected && s.active.loop.handle != 0) ||
                                  (s.active.fading && s.active.fade_out.handle != 0);
        const bool can_crossfade = !opened && valid_fade && s.active.available && has_outgoing;
        if (can_crossfade) {
            PlayableToken outgoing{};
            int outgoing_slot = 0;
            if (s.active.loop_connected && s.active.loop.handle != 0 &&
                (s.active.start.handle == 0 || s.active.succ_weight >= 0.5f)) {
                s.Drop(s.active.start, s.active.start_slot, s.active.start.handle != 0);
                s.Drop(s.active.fade_out, s.active.fade_slot, s.active.fading);
                outgoing = s.active.loop;
                outgoing_slot = s.active.loop_slot;
            } else if (s.active.start.handle != 0) {
                s.Drop(s.active.fade_out, s.active.fade_slot, s.active.fading);
                s.Drop(s.active.loop, s.active.loop_slot, s.active.loop_connected);
                outgoing = s.active.start;
                outgoing_slot = s.active.start_slot;
            } else {
                s.Drop(s.active.start, s.active.start_slot, s.active.start.handle != 0);
                s.Drop(s.active.loop, s.active.loop_slot, s.active.loop_connected);
                outgoing = s.active.fade_out;
                outgoing_slot = s.active.fade_slot;
            }
            next.fade_out = outgoing;
            next.fade_slot = outgoing_slot;
            next.start_slot = (outgoing_slot + 1) % 3;
            next.loop_slot = (outgoing_slot + 2) % 3;
            s.Node(next.start, first, repeats);
            if (successor)
                s.Node(next.loop, successor, true);
            s.Connect(next.start, next.start_slot);
            next.fade_duration = blend_in_seconds;
            next.entry_alpha = 0.f;
            next.succ_weight = 0.f;
            next.fading = true;
            next.available = true;
            s.active = next;
            s.ApplySlotWeights();
            Require(native::CallVoid(s.methods.play, &s.graph), "start the animation graph");
            return;
        }

        s.DropAllActive();
        s.Node(next.start, first, repeats);
        if (successor)
            s.Node(next.loop, successor, true);
        next.start_slot = 0;
        next.loop_slot = 1;
        next.fade_slot = 2;
        next.entry_alpha = 1.f;
        next.succ_weight = 0.f;
        s.Connect(next.start, next.start_slot);
        next.available = true;
        s.active = next;
        s.ApplySlotWeights();
        Require(native::CallVoid(s.methods.play, &s.graph), "start the animation graph");
        if (s.methods.evaluate.code)
            native::CallVoid(s.methods.evaluate, &s.graph, 0.f);
    } catch (...) {
        s.active.available = false;
        s.ClearGraph();
        throw;
    }
}

ClipPlaybackSample IndependentClips::Service(void* animator, double rate) {
    auto& s = *state_;
    if (s.animator && animator != s.animator) {
        if (!s.ClearGraph())
            throw std::runtime_error("retire the previous model animation graph");
        return {};
    }
    auto& a = s.active;
    if (rate != s.rate) {
        for (auto* track : {&a.start, &a.loop, &a.fade_out})
            if (track->handle)
                Require(native::CallVoid(s.methods.set_speed, track, rate), "update clip playback rate");
        s.rate = rate;
    }
    if (s.output_fading && s.graph.handle) {
        const double elapsed = s.Time(s.mixer) - s.output_fade_start_clock;
        const float alpha = s.output_fade_duration > 1e-4f
                                ? static_cast<float>(std::clamp(elapsed / s.output_fade_duration, 0.0, 1.0))
                                : 1.f;
        const float w = s.output_fade_from + (s.output_fade_to - s.output_fade_from) * alpha;
        s.SetOutputWeight(w);
        if (alpha >= 1.f) {
            const bool should_stop = s.stop_on_output_fade_done;
            s.ClearOutputFade();
            if (should_stop) {
                s.ClearGraph(true);
                return {};
            }
        }
    }
    if (s.stop_on_output_fade_done || !a.available)
        return {};
    if (a.start.handle) {
        const double elapsed = s.Time(a.start);
        a.last_start = elapsed / a.start_length;
        if (a.fading && a.fade_out.handle) {
            a.entry_alpha =
                a.fade_duration > 1e-4f ? static_cast<float>(std::clamp(elapsed / a.fade_duration, 0.0, 1.0)) : 1.f;
            if (a.entry_alpha >= 1.f) {
                s.Drop(a.fade_out, a.fade_slot, true);
                a.fading = false;
            }
            s.ApplySlotWeights();
        }
    }
    return s.Sample();
}

ClipPlaybackSample IndependentClips::Blend(float weight, bool retire_start) {
    auto& s = *state_;
    auto& a = s.active;
    if (!a.available || s.stop_on_output_fade_done || !a.start.handle || !a.loop.handle)
        throw std::logic_error("no start and successor clips to mix");
    if (!std::isfinite(weight) || weight < 0 || weight > 1 || (retire_start && weight != 1))
        throw std::invalid_argument("invalid clip mix weight/retirement");
    try {
        if (!a.loop_connected) {
            s.Connect(a.loop, a.loop_slot);
            a.loop_connected = true;
        }
        a.succ_weight = weight;
        if (retire_start) {
            if (a.fading && a.fade_out.handle) {
                s.Drop(a.fade_out, a.fade_slot, true);
                a.fading = false;
                a.entry_alpha = 1.f;
            }
            s.Drop(a.start, a.start_slot, true);
        }
        s.ApplySlotWeights();
    } catch (...) {
        a.available = false;
        s.ClearGraph();
        throw;
    }
    return s.Sample();
}

bool IndependentClips::Stop(float fade_out_seconds) {
    auto& s = *state_;
    if (!s.graph.handle)
        return true;
    const bool wants_fade =
        s.carrier_overlay && std::isfinite(fade_out_seconds) && fade_out_seconds > 1e-3f && s.active.available;
    if (wants_fade && s.output_weight > 1e-3f) {
        if (s.stop_on_output_fade_done && s.output_fading) {
            const double elapsed = s.Time(s.mixer) - s.output_fade_start_clock;
            const double remaining = std::max(0.0, static_cast<double>(s.output_fade_duration) - elapsed);
            if (fade_out_seconds < remaining)
                s.StartOutputFade(s.output_weight, 0.f, fade_out_seconds, true);
            return true;
        }
        s.StartOutputFade(s.output_weight, 0.f, fade_out_seconds, true);
        return true;
    }
    return s.ClearGraph(true);
}

bool IndependentClips::Close() {
    auto& s = *state_;
    if (!s.ClearGraph(false))
        return false;
    s.ReleaseBodyMask(true);
    for (auto it = s.loaded.begin(); it != s.loaded.end();) {
        if (s.leases.Release(it->second).complete) {
            s.leases.Forget(it->second);
            it = s.loaded.erase(it);
        } else
            ++it;
    }
    for (auto it = s.inputs.begin(); it != s.inputs.end();) {
        if (s.roots.Release(*it).complete) {
            s.roots.Forget(*it);
            it = s.inputs.erase(it);
        } else
            ++it;
    }
    s.bundle_clips.clear();
    for (auto it = s.bundles.begin(); it != s.bundles.end();) {
        if (!it->second || it->second->Close())
            it = s.bundles.erase(it);
        else
            ++it;
    }
    return s.loaded.empty() && s.inputs.empty() && s.bundles.empty();
}
} // namespace hksr::api::detail
