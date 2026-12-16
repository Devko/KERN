// Session-only fader reference. No file I/O, allocation, locks or changes to song lines.
#include <cmath>
#include <algorithm>
#include "engine.hpp"

namespace kern {
namespace {
constexpr int params[5] = {kPVolume, kPPan, kPDelay, kPReverb, kPChorus};
}

float Engine::mix_reference_value(int t, int field) {
    return field < 5 ? *edit_slot(t, params[field]) : float(live_->tracks[t].send_d) / 127.f;
}

bool Engine::mix_reference_scope(int t) {
    if (t >= mix_ref_count_ || t >= live_->track_count || live_->kit_live != mix_ref_kit_) return false;
    for (int f = 0; f < 5; ++f)
        if (edit_scene(*live_, t, params[f], xfade_) != mix_ref_scope_[t][f]) return false;
    return true;
}

void Engine::mix_reference_command(const Command& c) {
    if (c.a == 3) { mix_reference_clear(); toast("Fader reference cleared"); return; }
    if (c.a == 0) {
        mix_ref_count_ = live_->track_count;
        mix_ref_kit_ = live_->kit_live;
        mix_ref_ramping_ = 0;
        for (int t = 0; t < mix_ref_count_; ++t)
            for (int f = 0; f < kMixRefFields; ++f) {
                mix_ref_[t][f] = mix_reference_value(t, f);
                mix_ref_scope_[t][f] = int8_t(f < 5 ? edit_scene(*live_, t, params[f], xfade_) : -1);
            }
        toast("Fader reference captured; song still applies");
        return;
    }
    if (c.a != 1 && c.a != 2) return;
    if (!mix_ref_count_) { toast("Capture a fader reference first"); return; }
    const int first = c.a == 1 ? c.track : 0, end = c.a == 1 ? c.track + 1 : mix_ref_count_;
    // Validate the whole requested recall first, so scope mismatch never gives a partial recall.
    for (int t = first; t < end; ++t)
        if (!mix_reference_scope(t)) { toast("Fader scope changed: capture again"); return; }
    mix_ref_frames_ = std::max(1, int(rate_ * .05f));
    for (int t = first; t < end; ++t) {
        for (int f = 0; f < kMixRefFields; ++f) mix_ref_from_[t][f] = mix_reference_value(t, f);
        mix_ref_left_[t] = mix_ref_frames_;
        mix_ref_ramping_ |= uint64_t(1) << t;
    }
    // Like existing manual faders, recall is a performance move, not an undo gesture.
    edited_ = true;
    ++edit_seq_;
    toast("Faders recalling; song modulation still applies");
}

void Engine::mix_reference_tick(int frames) {
    if (!mix_ref_ramping_) return;
    edited_ = true;
    const bool freeze_current = freeze_edit_seq_ == edit_seq_;
    ++edit_seq_;   // an autosave copying during the ramp must retain its later values
    if (freeze_current) freeze_edit_seq_ = edit_seq_;   // the ramp only touches post-cache controls
    resolve_dirty();   // the heard-parameter cache must follow every intermediate ramp value
    for (int t = 0; t < mix_ref_count_; ++t) {
        const uint64_t bit = uint64_t(1) << t;
        if (!(mix_ref_ramping_ & bit)) continue;
        if (!mix_reference_scope(t)) { mix_ref_ramping_ &= ~bit; continue; }
        mix_ref_left_[t] = std::max(0, mix_ref_left_[t] - frames);
        const float k = 1.f - float(mix_ref_left_[t]) / float(mix_ref_frames_);
        for (int f = 0; f < kMixRefFields; ++f) {
            const float value = mix_ref_from_[t][f] + (mix_ref_[t][f] - mix_ref_from_[t][f]) * k;
            if (f < 5) *edit_slot(t, params[f]) = value;
            else live_->tracks[t].send_d = uint8_t(value * 127.f + .5f);
        }
        if (!mix_ref_left_[t]) mix_ref_ramping_ &= ~bit;
    }
}

void Engine::mix_reference_view(EngineView& v) {
    v.mix_ref_valid = mix_ref_count_ > 0;
    v.mix_ref_ramping = mix_ref_ramping_;
    v.mix_ref_changed = 0;
    int scope = -2;
    for (int t = 0; t < mix_ref_count_; ++t) {
        if (!mix_reference_scope(t)) v.mix_ref_changed |= uint64_t(1) << t;
        for (int f = 0; f < kMixRefFields; ++f) {
            if (scope == -2) scope = mix_ref_scope_[t][f];
            else if (scope != mix_ref_scope_[t][f]) scope = -3;
            if (std::fabs(mix_reference_value(t, f) - mix_ref_[t][f]) > .004f)
                v.mix_ref_changed |= uint64_t(1) << t;
        }
    }
    v.mix_ref_scope = scope == -3 ? 255 : uint8_t(std::max(0, scope + 1));
}
}  // namespace kern
