// Temporary preset comparison. Only the background worker measures; audio work is bounded.
#include <algorithm>
#include <cmath>
#include <cstring>
#include "engine.hpp"
#include "machine_bank.hpp"
#include "../core/project_samples.hpp"

namespace kern {
void Engine::preset_preview_capture(PreviewSound& out, int t) {
    out = PreviewSound{};
    out.track = live_->tracks[t];
    auto& map = out.track.smap;
    map.nzones = std::min<int>(map.nzones, kSampleZones);
    for (int z = 0; z < map.nzones; z++) {
        const int index = map.zones[z].slot;
        if (index < kProjectSamples)
            std::snprintf(out.sample_path[z], kSamplePathLen, "%s", live_->sample_path[index]);
        map.zones[z].slot = uint8_t(z);
    }
}
void Engine::preset_preview_begin(int t) {
    preset_preview_clear();
    preset_preview_capture(preview_reference_, t);
    preview_track_ = t;
    const SampleMap& map = live_->tracks[t].smap;
    for (int z = 0; z < map.nzones && z < kSampleZones; z++) {
        const int index = map.zones[z].slot;
        preview_sample_serial_[z] = index < kProjectSamples ? live_->sample_serial[index] : 0;
        preview_sample_slot_[z] = index < kProjectSamples ? live_->sample_slot[index] : kNoSample;
        if (preview_sample_serial_[z]) bank_->samples().preview_pin(preview_sample_slot_[z]);
    }
}
void Engine::preset_preview_clear() {
    preview_wanted_token.store(++preview_token_, std::memory_order_release);
    preview_pending_ = preview_available_ = preview_raw_ = false;
    preview_failed_ = false;
    preview_db_ = 0;
    preview_target_ = 1;
    if (sample_busy_) bank_->samples().preview_defer_unpin();
    else bank_->samples().preview_unpin();
}
bool Engine::preset_preview_enqueue() {
    const int t = preview_track_;
    PreviewRequest req;
    req.token = preview_token_;
    req.candidate_seq = preset_seq_;
    req.track = uint8_t(t);
    req.reference = preview_reference_;
    preset_preview_capture(req.candidate, t);
    req.candidate.track = preview_candidate_;
    for (int z = 0; z < req.candidate.track.smap.nzones && z < kSampleZones; z++) {
        req.candidate.track.smap.zones[z].slot = uint8_t(z);
    }
    req.candidate_preset = preview_preset_;
    req.candidate_factory = preview_machine_ >= 0 ? preview_factory_ > 0 : preview_index_ >= 0 && preview_index_ < plist_->factory;
    return to_preview.push(req);
}
bool Engine::preset_preview_request(int t, const Track& candidate, const Preset& pr, int index, int machine, int factory) {
    if (!preset_browsing_ || browse_track_ != t || preview_loading_) return false;
    preview_track_ = t;
    preview_candidate_ = candidate;
    preview_preset_ = pr;
    preview_index_ = index;
    preview_machine_ = machine;
    preview_factory_ = factory;
    preview_edit_seq_ = edit_seq_;
    preview_pending_ = true;
    preview_wanted_token.store(++preview_token_, std::memory_order_release);
    preview_queued_ = preset_preview_enqueue();
    browse_cursor_ = index;
    toast("Measuring %s", candidate.preset[0] ? candidate.preset : "candidate");
    return true;
}
void Engine::preset_preview_poll() {
    PreviewResult answer;
    while (from_preview.pop(answer)) {
        if (!preview_pending_ || !preset_browsing_ || answer.token != preview_token_ ||
            answer.track != browse_track_ || edit_seq_ != preview_edit_seq_) continue;
        preview_pending_ = false;
        preview_available_ = answer.ok && std::isfinite(answer.trim_db);
        preview_failed_ = !preview_available_;
        preview_db_ = preview_available_ ? std::clamp(answer.trim_db, -18.f, 0.f) : 0.f;
        preview_target_ = preview_raw_ ? 1.f : std::pow(10.f, preview_db_ / 20.f);
        preview_gain_track_ = preview_track_;
        preview_gain_ = std::min(preview_gain_, preview_target_); // a new candidate never starts louder than its measured trim
        preview_loading_ = true;
        browse_cursor_ = -1;
        if (preview_machine_ >= 0) browse_machine(preview_track_, preview_machine_, preview_factory_);
        else preset_load(preview_track_, preview_preset_, preview_index_);
        preview_loading_ = false;
        // The normal load toast retains its name/category and any FX-budget warning.
        // The browser's persistent readout carries the measured trim.
        if (!preview_available_) toast("Preview unmeasured: original gain");
    }
    if (preview_pending_ && edit_seq_ != preview_edit_seq_) {
        preview_pending_ = false;
        preview_wanted_token.store(++preview_token_, std::memory_order_release);
        toast("Sound changed: choose preview again");
    }
    if (preview_pending_ && !preview_queued_) preview_queued_ = preset_preview_enqueue();
}
void Engine::preset_preview_command(const Command& c) {
    if (!preset_browsing_) return;
    if (c.a == 0) {
        preview_raw_ = c.b != 0;
        preview_target_ = preview_raw_ ? 1.f : std::pow(10.f, preview_db_ / 20.f);
    } else if (c.a == 1) {
        if (!preview_available_ || preview_pending_) { toast("Wait for a measured preview"); return; }
        const int t = browse_track_;
        Track& tr = live_->tracks[t];
        SoundState before{}, after{};
        sound_capture(tr, before);
        tr.params[kPVolume] *= std::pow(10.f, preview_db_ / 40.f); // the track fader uses square law
        sound_capture(tr, after);
        if (!undo_->merge_sound(t, after, frame_, ~0ull)) {
            undo_->begin_group(UndoLabel::Preset);
            undo_->push_sound(t, before, after);
        }
        edited_ = true;
        ++edit_seq_;
        resolve_dirty();
        preset_browse_end(true);
        toast("Preview trim kept; locks unchanged");
    }
}
void Engine::preset_preview_output(int frames) {
    if (preview_gain_track_ < 0 || (preview_gain_ == 1.f && preview_target_ == 1.f)) return;
    auto& out = outs_[preview_gain_track_];
    const float step = 1.f / std::max(1.f, rate_ * .005f);
    for (int i = 0; i < frames; i++) {
        preview_gain_ += std::clamp(preview_target_ - preview_gain_, -step, step);
        const float gain = preview_gain_;
        out.l[i] *= gain;
        out.r[i] *= gain;
        for (int send = 0; send < 4; send++) if (out.live & (1u << send)) out.send[send][i] *= gain;
        if (out.cued) { out.cue_l[i] *= gain; out.cue_r[i] *= gain; }
    }
}
} // namespace kern
