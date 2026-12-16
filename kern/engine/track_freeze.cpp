// Session-only track bounce. Record one audible pattern cycle from RESAMPLE's
// pre-fader tap, then loop it through the ordinary live mixer with the inserts bypassed.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

#include "../core/machines.hpp"
#include "engine.hpp"
#include "track_rt.hpp"

namespace kern {
namespace {
constexpr int kMaxFreezeSeconds = 16;
// Preserve the original maximum crossfade slope (1/32 per sample), but
// ease both endpoints to avoid a gain derivative jump on bass-heavy loops.
constexpr int kFreezeSeamFrames = 48;
float seam_gain(uint32_t pos) {
    if (pos >= kFreezeSeamFrames) return 1.f;
    const float x = float(pos) / kFreezeSeamFrames;
    return x * x * (3.f - 2.f * x);
}
}

void Engine::freeze_init() {
    freeze_capacity_ = uint32_t(rate_ * kMaxFreezeSeconds) + kBlock;
    freeze_audio_ = new (std::nothrow) float[2 * size_t(freeze_capacity_)];
    // Touch every page during initialization. A first capture has no page initializations due.
    if (freeze_audio_) std::memset(freeze_audio_, 0, 2 * size_t(freeze_capacity_) * sizeof(float));
}

void Engine::freeze_clear(const char* reason, int offset) {
    if (!reason) {
        // A new project has its own output fade. It must never mix in the old cache.
        freeze_thaw_track_ = 255;
        freeze_frames_ = 0;
    }
    if (freeze_state_ == kFreezeIdle) return;
    if (reason) {
        if (freeze_state_ == kFreezePlaying) {
            freeze_thaw_track_ = freeze_track_;
            freeze_thaw_at_ = frame_ + uint64_t(offset);
        } else {
            freeze_frames_ = 0;
        }
        toast("Freeze: %s", reason);
    }
    freeze_state_ = kFreezeIdle;
    freeze_track_ = freeze_pattern_ = 255;
}

bool Engine::freeze_command_keeps_cache(const Command& c) const {
    switch (c.type) {
    case Cmd::Nop: case Cmd::SelectTrack: case Cmd::ProjectName: case Cmd::ProjectSave:
    case Cmd::ProjectSaveAs: case Cmd::Save: case Cmd::ProjectRescan: case Cmd::SetTrackName:
    case Cmd::InputMonitor: case Cmd::JamRec: case Cmd::Metronome:
    case Cmd::Resample: case Cmd::ResampleSet: case Cmd::TrackFreeze:
    case Cmd::SetLevel: case Cmd::SetPan: case Cmd::SetSend:
    case Cmd::NudgeLevel: case Cmd::NudgePan: case Cmd::NudgeSend:
    case Cmd::SetMute: case Cmd::SetSolo: case Cmd::QueueMute: case Cmd::QueueSolo:
    case Cmd::ClearMutes: case Cmd::MixReference:
    case Cmd::PerfFx: case Cmd::PerfLooper: case Cmd::KillEq: case Cmd::BeatRepeat:
    case Cmd::OverClear: case Cmd::XyFx: case Cmd::ClickOut:
        return true;
    case Cmd::QueuePattern: case Cmd::ProjectLoad: case Cmd::ProjectEarlierOpen:
        return true;   // the cache belongs to the project and pattern still sounding
    case Cmd::FxSet:
        return c.param == kFxTgtSendD;
    case Cmd::PadPressure:
        return c.a == 1 || c.track != freeze_track_;
    case Cmd::NoteOn: case Cmd::NoteOff: case Cmd::SetPressureAmount:
    case Cmd::SetMachine: case Cmd::SetTrackLength: case Cmd::ClearTrack:
    case Cmd::ToggleStep: case Cmd::SetStep: case Cmd::ClearStep: case Cmd::CopyStep:
    case Cmd::SetStepNote: case Cmd::SetStepField: case Cmd::NudgeStepField:
    case Cmd::NudgeParam: case Cmd::SetParam: case Cmd::ResetParam: case Cmd::RestoreParam:
    case Cmd::NudgeLock: case Cmd::ClearLock: case Cmd::ClipStop:
        return c.track != freeze_track_;
    default:
        return false;
    }
}

bool Engine::freeze_capture_audible(int track) const {
    if (all_stopped_ || tr_[track].clip_stopped) return false;
    if (cued(track)) return true;
    const Project& p = *live_;
    for (int t = 0; t < p.track_count; ++t) if (p.tracks[t].solo) return p.tracks[track].solo;
    return !p.tracks[track].mute;
}

bool Engine::freeze_choke_coupled(int track) const {
    const Project& p = *live_;
    const uint8_t group = p.choke_group[track];
    const bool hat = tr_[track].machine == MachineId::Hat;
    if (!group && !hat) return false;
    for (int other = 0; other < p.track_count; ++other) {
        if (other == track) continue;
        if (group && p.choke_group[other] == group) return true;
        // Hat GROUP can move during playback via locks or modulation. Two hats can become coupled.
        if (hat && tr_[other].machine == MachineId::Hat) return true;
    }
    return false;
}

bool Engine::track_triggers_duck(int track) const {
    const Project& p = *live_;
    const int source = p.sidechain[kScByteSource];
    const bool fires = source == 0 ? machine_has(tr_[track].machine, kMachDucks) : track == source - 1;
    const bool heard = any_solo_ ? p.tracks[track].solo != 0 : p.tracks[track].mute == 0;
    return fires && heard && tr_[track].mix.level > 0.0f;
}

void Engine::freeze_command(const Command& c) {
    if (c.a == 0) {
        freeze_clear("track live again");
        return;
    }
    if (c.a != 1) return;
    if (freeze_state_ != kFreezeIdle) {
        toast("Unfreeze the current track first");
        return;
    }
    if (freeze_thaw_track_ != 255) { toast("Freeze: wait for the track to return"); return; }
    const Project& p = *live_;
    const int track = c.track;
    if (!freeze_audio_) { toast("Freeze: no memory for the bounce"); return; }
    if (track >= p.track_count || !playing_ || countin_on_ || recording_) {
        toast("Freeze: play the pattern with REC off");
        return;
    }
    if (p.chain_on || clip_ref_[track] || clip_qref_[track] || queued_ != 255) {
        toast("Freeze: use a single pattern");
        return;
    }
    if ((clk_mode_ & kClockFollow) || tramp_on_ || glide_bpm_ > 0.0f || vari_) {
        toast("Freeze: use a fixed internal tempo");
        return;
    }
    if (!freeze_capture_audible(track) || tr_[track].ndown || tr_[track].nlatched ||
        (preset_browsing_ && browse_track_ == track)) {
        toast("Freeze: play the track without held notes or previews");
        return;
    }
    if (freeze_choke_coupled(track)) {
        toast("Freeze: coupled tracks share a choke");
        return;
    }
    const TrackSlot& slot = track_slot(p, p.pattern, track);
    const int length = master_length();
    if (tr_[track].machine == MachineId::Midi || slot.speed != kSpeedX1 || slot.mode != kPlayFwd ||
        slot.length == 0 || length % slot.length != 0) {
        toast("Freeze: use a repeating forward 1X audio track");
        return;
    }
    if (double(length) * double(step_frames()) > double(freeze_capacity_ - kBlock)) {
        toast("Freeze: pattern exceeds 16 seconds");
        return;
    }
    freeze_state_ = kFreezeArmed;
    freeze_track_ = uint8_t(track);
    freeze_pattern_ = p.pattern;
    freeze_kit_ = p.kit_live;
    freeze_tempo_ = tempo();
    freeze_length_ = length;
    freeze_edit_seq_ = edit_seq_;
    freeze_frames_ = 0;
    freeze_trig_count_ = freeze_trig_next_ = 0;
    freeze_pair_ = false;
    toast("Track %d freezes after the next cycle", track + 1);
}

void Engine::freeze_check_scope(int offset) {
    if (freeze_state_ == kFreezeIdle) return;
    const Project& p = *live_;
    if (!playing_ || p.pattern != freeze_pattern_ || p.kit_live != freeze_kit_ ||
        freeze_track_ >= p.track_count || p.chain_on || clip_ref_[freeze_track_] || all_stopped_ ||
        (clk_mode_ & kClockFollow) || tempo() != freeze_tempo_ || recording_ ||
        edit_seq_ != freeze_edit_seq_ || master_length() != freeze_length_ || freeze_choke_coupled(freeze_track_) ||
        (freeze_state_ != kFreezePlaying && !freeze_capture_audible(freeze_track_))) {
        freeze_clear("source changed, track live again", offset);
    }
}

void Engine::freeze_block_start() {
    freeze_from_ = 0;
    freeze_to_ = freeze_wrap_ = -1;
    freeze_block_trigs_ = 0;
    freeze_check_scope();
}

void Engine::freeze_cycle_line(int offset) {
    freeze_check_scope(offset);
    switch (freeze_state_) {
    case kFreezeArmed:
        freeze_state_ = kFreezeCapturing;
        freeze_from_ = offset;
        break;
    case kFreezeCapturing:
        freeze_to_ = offset;
        break;
    case kFreezePlaying:
        freeze_wrap_ = offset;
        break;
    default: break;
    }
}

void Engine::freeze_capture_block(int frames) {
    if (freeze_thaw_track_ != 255 && frame_ + uint64_t(frames) >= freeze_thaw_at_ + kFreezeThawFrames) {
        freeze_thaw_track_ = 255;
        freeze_frames_ = 0;
    }
    if (freeze_state_ == kFreezePlaying) {
        if (freeze_wrap_ >= 0) freeze_origin_ = frame_ + uint64_t(freeze_wrap_);
        return;
    }
    if (freeze_state_ != kFreezeCapturing) return;
    const int end = freeze_to_ >= 0 ? freeze_to_ : frames;
    const int count = end - freeze_from_;
    if (count < 0 || freeze_frames_ + uint32_t(count) > freeze_capacity_) {
        freeze_clear("cycle exceeded cache");
        return;
    }
    const float* tap = freeze_use_rs_tap_ ? rs_tap_ : freeze_tap_;
    std::copy_n(tap + freeze_from_, count, freeze_audio_ + freeze_frames_);
    std::copy_n(tap + kBlock + freeze_from_, count, freeze_audio_ + freeze_capacity_ + freeze_frames_);
    // Chords can dispatch multiple notes at the same sample, but the duck needs one onset there.
    uint64_t trigs = freeze_block_trigs_ >> freeze_from_;
    while (trigs) {
        const int offset = __builtin_ctzll(trigs);
        if (offset >= count) break;
        if (freeze_trig_count_ == kFreezeTriggerMax) {
            freeze_clear("too many trigs in the cycle");
            return;
        }
        freeze_triggers_[freeze_trig_count_++] = freeze_frames_ + uint32_t(offset);
        trigs &= trigs - 1;
    }
    freeze_frames_ += uint32_t(count);
    if (freeze_to_ < 0) return;
    if (freeze_frames_ == 0) { freeze_clear("empty capture"); return; }
    freeze_origin_ = frame_ + uint64_t(end);
    freeze_switch_frame_ = frame_ + uint64_t(frames);
    freeze_entry_l_ = tap[frames - 1];
    freeze_entry_r_ = tap[kBlock + frames - 1];
    freeze_state_ = kFreezePlaying;
    // There are no active source voices while the cache plays. Unfreeze resumes with the next trig.
    tr_[freeze_track_].m->kill_all();
    cut_now(freeze_track_);
    toast("Track %d frozen for this pattern", freeze_track_ + 1);
}

bool Engine::freeze_suppresses_event(int track, int offset) const {
    return freeze_active(track) || (track == freeze_thaw_track_ && frame_ + uint64_t(offset) < freeze_thaw_at_);
}

void Engine::freeze_replay_duck(int frames) {
    const bool playing_cache = freeze_state_ == kFreezePlaying;
    const int track = playing_cache ? freeze_track_ : freeze_thaw_track_;
    if (track >= live_->track_count || freeze_trig_count_ == 0) return;
    const bool trigger = track_triggers_duck(track);
    const uint64_t block_end = frame_ + uint64_t(frames);
    // A thaw can land inside the callback, for example when a quantized launch changes the pattern.
    const uint64_t end = playing_cache ? block_end : std::min(block_end, freeze_thaw_at_);
    auto play_range = [&](uint64_t origin, uint64_t until) {
        while (freeze_trig_next_ < freeze_trig_count_) {
            const uint64_t at = origin + freeze_triggers_[freeze_trig_next_];
            if (at >= until) break;
            if (trigger && at >= frame_) mixer_->trigger_duck(uint32_t(at - frame_));
            ++freeze_trig_next_;
        }
    };
    if (freeze_wrap_ >= 0 && frame_ + uint64_t(freeze_wrap_) < end) {
        const uint64_t wrap = frame_ + uint64_t(freeze_wrap_);
        play_range(freeze_origin_, wrap);
        freeze_trig_next_ = 0;
        play_range(wrap, end);
    } else {
        play_range(freeze_origin_, end);
    }
}

void Engine::freeze_output(float* left, float* right, int frames) const {
    const float* cached_r = freeze_audio_ + freeze_capacity_;
    const float end_l = freeze_audio_[freeze_frames_ - 1], end_r = cached_r[freeze_frames_ - 1];
    for (int i = 0; i < frames; ++i) {
        const uint64_t at = frame_ + uint64_t(i);
        const uint64_t origin = freeze_wrap_ >= 0 && i >= freeze_wrap_ ? frame_ + uint64_t(freeze_wrap_) : freeze_origin_;
        const uint32_t pos = uint32_t(std::min<uint64_t>(at - origin, freeze_frames_ - 1));
        const float seam = seam_gain(pos);
        float l = end_l + (freeze_audio_[pos] - end_l) * seam;
        float r = end_r + (cached_r[pos] - end_r) * seam;
        if (at - freeze_switch_frame_ < kFreezeSeamFrames) {
            const float entry = seam_gain(uint32_t(at - freeze_switch_frame_));
            l = freeze_entry_l_ + (l - freeze_entry_l_) * entry;
            r = freeze_entry_r_ + (r - freeze_entry_r_) * entry;
        }
        left[i] = l;
        right[i] = r;
    }
}
} // namespace kern
