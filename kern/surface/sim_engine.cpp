// KERN: SimEngine (see sim_engine.hpp).
#include "sim_engine.hpp"
#include "../core/scales.hpp"
#include <cmath>
#include <cstdio>
#include <cstring>
#include "../ipc/palette.hpp"

namespace kern {

namespace {
const char* const kParamNames[kTrackParams] = {
    "PITCH", "DECAY", "TONE", "SHAPE", "ATTACK", "SWEEP", "NOISE", "DRIVE",
    "CUTOFF", "RESO", "ENV AMT", "FLT DEC", "AMP ATK", "AMP DEC", "SUSTAIN", "RELEASE",
    "DRIVE", "CRUSH", "DLY SEND", "REV SEND", "PAN", "WIDTH", "CHORUS", "LEVEL",
    "NOTE", "VELOCITY", "LENGTH", "MICRO", "COND", "PROB", "RTRG RT", "RTRG N",
};
const char* const kMasterNames[8] = {"LEVEL", "COMP", "LIMIT", "FLT X", "DLY Y", "DLY FB", "SWING", "WIDTH"};
const char* const kTrackNames[8] = {"KICK", "SNARE", "CL HAT", "OP HAT", "PERC", "BASS", "LEAD", "CHORDS"};

float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }

void param_text(char* out, int id, float v) {
    if (id == 8) std::snprintf(out, kNameLen, "%.1fkHz", double(0.02f * std::pow(1000.f, v)));
    else if (id == 20) std::snprintf(out, kNameLen, v < 0.49f ? "L%d" : v > 0.51f ? "R%d" : "C", int(std::fabs(v - 0.5f) * 200.f));
    else if (id == 24) std::snprintf(out, kNameLen, "%d", int(v * 127.f));
    else std::snprintf(out, kNameLen, "%d%%", int(v * 100.f + 0.5f));
}
}  // namespace

SimEngine::SimEngine() {
    std::memset(&v_, 0, sizeof v_);
    v_.scene_ab[0] = 0;   // the STRATA port: stored scenes 1 and 2 at A and B, no macro learning
    v_.scene_ab[1] = 1;
    v_.scene_pick_side = v_.scene_pick_slot = -1;
    v_.macro_learn = -1;
    v_.version = kViewVersion;
    v_.bpm = 120.f;
    v_.queued_pattern = 255;
    v_.launch_quantize = kLaunchQuantizeDefault;
    v_.mute_quantize = 2;
    v_.chain_pos = v_.chain_next = v_.arp_index = v_.arp_last_note = 255;
    v_.track_count = 8;
    for (int t = 0; t < kMaxTracks; ++t) v_.pad_note[t] = uint8_t(36 + t);   // LV31: a note per track
    for (int p = 0; p < kPatterns; ++p) {
        default_pattern_name(p, v_.pattern_name[p]);
        v_.pattern_colour[p] = uint8_t((p * 5) % 16);
    }
    v_.click_level = 0.7071f;
    v_.crossfader = 0.f;
    v_.scene_pending = 255;
    for (int t = 0; t < kMaxTracks; ++t) {
        lengths_[t] = 16;
        for (int p = 0; p < kTrackParams; ++p) params_[t][p] = p == 20 ? 0.5f : 0.3f + 0.05f * float((p * 7 + t) % 9);
        TrackView& tv = v_.tracks[t];
        std::snprintf(tv.name, kNameLen, "%s", t < 8 ? kTrackNames[t] : "TRACK");
        if (t >= 8) std::snprintf(tv.name, kNameLen, "TRACK %d", t + 1);
        tv.colour = palette::default_colour(t);
        tv.level = 0.8f;
        v_.pan[t] = 0.5f;
        tv.playing_step = 255;
        for (int s = 0; s < kMaxSteps; ++s) tv.velocity[s] = 100;
    }
    for (int k = 0; k < 8; ++k) master_[k] = 0.5f;
    for (int t = 0; t < kMaxTracks; ++t) refresh_track(t);
    refresh_params();
}

void SimEngine::sync_v22() const {
    view_widen(v_);   // the sim keeps 32 steps and 16 patterns
    v_.step_count = uint8_t(kMaxSteps);
    v_.pattern_count = uint8_t(kPatterns);
}

void SimEngine::load_demo() {
    uint32_t* p = trigs_[0];
    p[0] = 0x1111;                     // kick on the beats
    p[1] = 0x1010;                     // snare on 2 and 4
    p[2] = 0x4444;                     // closed hat offbeats
    p[3] = 0x8080;
    p[4] = 0x0402 | 0x2000;
    p[5] = 0x0001 | 0x0008 | 0x0040 | 0x0200 | 0x0800 | 0x4000;
    p[6] = 0x0101 | 0x0110;
    p[7] = 0x0001 | 0x0100;
    lengths_[4] = 12;                  // polymeter
    lengths_[6] = 32;
    p[6] |= 0x00110000u;
    trigs_[1][0] = 0x1111; trigs_[1][1] = 0x1010; trigs_[1][2] = 0xFFFF;
    trigs_[2][0] = 0x1111;
    locks_[5] = 0x0208;
    lock_param_[5][3] = 9; lock_val_[5][3] = 0.8f;
    lock_param_[5][9] = 9; lock_val_[5][9] = 0.6f;
    for (int t = 0; t < kMaxTracks; ++t) refresh_track(t);
    v_.playing = 1;
    v_.launch_quantize = kLaunchQuantizeDefault;
    v_.mute_quantize = 2;
}

void SimEngine::refresh_track(int t) {
    TrackView& tv = v_.tracks[t];
    tv.trig_mask = trigs_[v_.pattern][t];
    tv.length = lengths_[t];
    tv.lock_mask = locks_[t];
    tv.audible = !tv.mute;
    uint32_t used = 0;
    for (int p = 0; p < kPatterns; ++p)
        for (int k = 0; k < v_.track_count; ++k)
            if (trigs_[p][k]) used |= 1u << p;
    v_.pattern_used_mask = used;
}

void SimEngine::refresh_params() {
    const int t = v_.selected_track;
    for (int p = 0; p < kTrackParams; ++p) {
        ParamView& pv = v_.params[p];
        std::snprintf(pv.name, kNameLen, "%s", kParamNames[p]);
        pv.base = params_[t][p];
        // Scene morph: scene A = stored, scene B = stored + 0.3 on the filter page, mixed by the crossfader.
        pv.value = (p >= 8 && p < 16) ? clamp01(pv.base + 0.3f * v_.crossfader) : pv.base;
        pv.bipolar = p == 20;
        param_text(pv.text, p, pv.value);
    }
    for (int k = 0; k < 8; ++k) {
        ParamView& pv = v_.master[k];
        std::snprintf(pv.name, kNameLen, "%s", kMasterNames[k]);
        pv.value = pv.base = master_[k];
        std::snprintf(pv.text, kNameLen, "%d%%", int(master_[k] * 100.f + 0.5f));
    }
    std::memset(v_.master2, 0, sizeof v_.master2);
    std::snprintf(v_.master2[0].name, kNameLen, "WARMTH");
    v_.master2[0].value = v_.master2[0].base = warmth_;
    std::snprintf(v_.master2[0].text, kNameLen, "%d%%", int(warmth_ * 100.f + 0.5f));
    for (int s = 0; s < kMaxSteps; ++s) {
        const uint8_t* f = fields_[t][s];
        v_.step_cond[s] = f[int(StepField::Cond)];
        v_.step_micro[s] = int8_t(f[int(StepField::Micro)]);
        v_.step_retrig[s] = f[int(StepField::RetrigCount)];
        v_.step_retrig_rate[s] = f[int(StepField::RetrigRate)];
        v_.step_retrig_ramp[s] = f[int(StepField::RetrigRamp)];
    }
    v_.arp_on = arp_[t][int(ArpField::Count)];
    v_.arp_mode = arp_[t][int(ArpField::Mode)];
    v_.arp_rate = arp_[t][int(ArpField::Rate)];
    v_.arp_octaves = uint8_t(arp_[t][int(ArpField::Octaves)] ? arp_[t][int(ArpField::Octaves)] : 1);
    v_.arp_gate = uint8_t(arp_[t][int(ArpField::Gate)] ? arp_[t][int(ArpField::Gate)] : 50);
    v_.arp_latch = arp_[t][int(ArpField::Latch)];
    v_.arp_mask = 0;
    for (int k = 0; k < kMaxTracks; ++k) {
        if (arp_[k][int(ArpField::Count)]) v_.arp_mask |= 1ull << k;
        uint32_t cm = 0, rm = 0, mm = 0;
        for (int s = 0; s < kMaxSteps; ++s) {
            if (!((trigs_[v_.pattern][k] >> s) & 1u)) continue;
            if (fields_[k][s][int(StepField::Cond)]) cm |= 1u << s;
            if (fields_[k][s][int(StepField::RetrigCount)] >= 2) rm |= 1u << s;
            if (fields_[k][s][int(StepField::Micro)]) mm |= 1u << s;
        }
        v_.cond_mask[k] = cm;
        v_.retrig_mask[k] = rm;
        v_.micro_mask[k] = mm;
    }
    v_.detail_flags = kDetailSteps | kDetailTrig;
    for (int s = 0; s < kMaxSteps; ++s) {
        v_.step_note[s] = 48;
        for (int l = 0; l < kMaxLocks; ++l) { v_.lock_param[s][l] = -1; v_.lock_value[s][l] = 0; }
        if (lock_param_[t][s]) { v_.lock_param[s][0] = int8_t(lock_param_[t][s] - 1); v_.lock_value[s][0] = lock_val_[t][s]; }
    }
}

void SimEngine::apply(const Command& c) {
    ++applied_;
    const int t = c.track < kMaxTracks ? c.track : 0;
    const int s = c.step < kMaxSteps ? c.step : 0;
    uint32_t& trig = trigs_[v_.pattern][t];
    switch (c.type) {
    case Cmd::KeySet:   // WM1: the project key
        if (c.param == 1) v_.key_follow = key_follow_of(c.a);
        else { v_.key_root = uint8_t(((c.a % 12) + 12) % 12); v_.key_scale = uint8_t(c.b); }
        break;
    case Cmd::Play: v_.playing = 1; break;
    case Cmd::PlayFromTop: v_.playing = 1; v_.sixteenth = 0; acc_ = 0; break;
    case Cmd::Stop:
        v_.playing = 0;
        if (c.a) { v_.sixteenth = 0; v_.bar = 0; v_.beat = 0; v_.perf_fx = v_.perf_target_fx = 0; }
        for (auto& tv : v_.tracks) tv.playing_step = 255;
        break;
    case Cmd::SetTempo: v_.bpm = c.f; break;
    case Cmd::NudgeTempo: v_.bpm = v_.bpm + c.f < 30 ? 30 : v_.bpm + c.f > 300 ? 300 : v_.bpm + c.f; break;
    case Cmd::Metronome: v_.metronome = uint8_t(c.a); break;
    case Cmd::NudgeClickLevel: v_.click_level = clamp01(v_.click_level + c.f); break;
    case Cmd::SetClickLevel: v_.click_level = clamp01(c.f); break;
    case Cmd::SetClickSound: v_.click_sound = c.a ? 1 : 0; break;
    case Cmd::SetPatternColour: if (c.a >= 0 && c.a < kPatterns) v_.pattern_colour[c.a] = uint8_t(c.b % 16); break;
    case Cmd::AddBank: if (v_.track_count + kBankTracks <= kMaxTracks) v_.track_count = uint8_t(v_.track_count + kBankTracks); break;
    case Cmd::SelectTrack: v_.selected_track = uint8_t(t); break;
    case Cmd::SetMute: v_.tracks[t].mute = uint8_t(c.a); break;
    case Cmd::SetSolo: v_.tracks[t].solo = uint8_t(c.a); break;
    case Cmd::SetTrackLength: lengths_[t] = uint8_t(c.a < 1 ? 1 : c.a > kMaxSteps ? kMaxSteps : c.a); break;
    case Cmd::ClearTrack: trig = 0; locks_[t] = 0; break;
    case Cmd::CopyTrack: if (c.a >= 0 && c.a < kMaxTracks) trigs_[v_.pattern][c.a] = trig; break;
    case Cmd::ToggleStep: trig ^= 1u << s; ++v_.undo_depth; break;
    case Cmd::SetStep:
        trig = c.a ? trig | (1u << s) : trig & ~(1u << s);
        if (!c.a) { locks_[t] &= ~(1u << s); lock_param_[t][s] = 0; }
        ++v_.undo_depth;
        break;
    case Cmd::ClearStep: trig &= ~(1u << s); locks_[t] &= ~(1u << s); lock_param_[t][s] = 0; ++v_.undo_depth; break;
    case Cmd::CopyStep: if (c.a >= 0 && c.a < kMaxSteps) trig = (trig & (1u << s)) ? trig | (1u << c.a) : trig & ~(1u << c.a); break;
    case Cmd::CopyStepTo:
        if (c.a >= 0 && c.a < kMaxTracks && c.b >= 0 && c.b < kMaxSteps) {
            uint32_t& dt = trigs_[v_.pattern][c.a];
            dt = (trig & (1u << s)) ? dt | (1u << c.b) : dt & ~(1u << c.b);
            ++v_.undo_depth;
        }
        break;
    case Cmd::NudgeParam:
        if (c.param >= 0 && c.param < kTrackParams) params_[t][c.param] = clamp01(params_[t][c.param] + c.f);
        break;
    case Cmd::SetParam: if (c.param >= 0 && c.param < kTrackParams) params_[t][c.param] = clamp01(c.f); break;
    case Cmd::ResetParam: if (c.param >= 0 && c.param < kTrackParams) params_[t][c.param] = 0.5f; break;
    case Cmd::NudgeLock:
        locks_[t] |= 1u << s;
        if (lock_param_[t][s] != c.param + 1) { lock_param_[t][s] = uint8_t(c.param + 1); lock_val_[t][s] = params_[t][c.param]; }
        lock_val_[t][s] = clamp01(lock_val_[t][s] + c.f);
        trig |= 1u << s;
        break;
    case Cmd::ClearLock: locks_[t] &= ~(1u << s); lock_param_[t][s] = 0; break;
    case Cmd::QueuePattern: if (c.a >= 0 && c.a < kPatterns) { if (v_.playing) v_.queued_pattern = uint8_t(c.a); else v_.pattern = uint8_t(c.a); } break;
    case Cmd::SwitchPattern: if (c.a >= 0 && c.a < kPatterns) { v_.pattern = uint8_t(c.a); v_.queued_pattern = 255; } break;
    case Cmd::ClearPattern: if (c.a >= 0 && c.a < kPatterns) std::memset(trigs_[c.a], 0, sizeof trigs_[c.a]); break;
    case Cmd::CopyPattern: if (c.a >= 0 && c.a < kPatterns && c.b >= 0 && c.b < kPatterns) std::memcpy(trigs_[c.b], trigs_[c.a], sizeof trigs_[0]); break;
    case Cmd::RecordArm: v_.recording = uint8_t(c.a); break;
    case Cmd::Fill: v_.fill = uint8_t(c.a); break;
    case Cmd::BeatRepeat: v_.repeat = uint8_t(c.a); break;
    case Cmd::Crossfader: v_.crossfader = clamp01(c.f); v_.scene_pending = 255; break;
    case Cmd::XyFx: v_.xy_on = uint8_t(c.a); if (c.a) { v_.xy_x = c.f; v_.xy_y = float(c.b) / 1000.f; } break;
    case Cmd::MasterNudge: if (c.param >= 0 && c.param < 8) master_[c.param] = clamp01(master_[c.param] + c.f); break;
    case Cmd::Master2Nudge: if (c.param == 0) warmth_ = clamp01(warmth_ + c.f); break;
    case Cmd::Master2Set: if (c.param == 0) warmth_ = clamp01(c.f); break;
    case Cmd::SceneRecall:   // PERF: stopped, "none" or b >= 0 at once; else pending (the sim never lands it)
        if (c.a < 0 || c.a > 1) v_.scene_pending = 255;
        else if (c.b >= 0 || !v_.playing || v_.launch_quantize == 0) { v_.crossfader = float(c.a); v_.scene_pending = 255; }
        else v_.scene_pending = uint8_t(c.a);
        break;
    case Cmd::Undo: if (v_.undo_depth) { --v_.undo_depth; ++v_.redo_depth; } break;
    case Cmd::Redo: if (v_.redo_depth) { --v_.redo_depth; ++v_.undo_depth; } break;
    case Cmd::NudgeLevel: v_.tracks[t].level = clamp01(v_.tracks[t].level + c.f); break;
    case Cmd::SetLevel: v_.tracks[t].level = clamp01(c.f); break;
    // workflow pass (stand-ins: no undo, no machines)
    case Cmd::NudgePan: v_.pan[t] = clamp01(v_.pan[t] + c.f); break;
    case Cmd::SetPan: v_.pan[t] = clamp01(c.f); break;
    case Cmd::NudgeSend: if (c.a == 0 || c.a == 1) v_.send[c.a][t] = clamp01(v_.send[c.a][t] + c.f); break;
    case Cmd::SetSend: if (c.a == 0 || c.a == 1) v_.send[c.a][t] = clamp01(c.f); break;
    case Cmd::QueueMute: case Cmd::QueueSolo: {
        uint8_t& st = c.type == Cmd::QueueSolo ? v_.tracks[t].solo : v_.tracks[t].mute;
        uint64_t& pend = c.type == Cmd::QueueSolo ? v_.pending_solo : v_.pending_mute;
        const int grid = c.b < 0 ? v_.launch_quantize : c.b;   // b = -1: the project's launch quantize
        if ((st != 0) == (c.a != 0) || grid <= 0 || !v_.playing) { st = uint8_t(c.a != 0); pend &= ~(1ull << t); }
        else pend |= 1ull << t;   // the sim lands every pending flip on the bar
        break;
    }
    case Cmd::ClearMutes: {   // every mute / solo off: at the bar while playing with a grid, else now
        uint64_t& pend = c.a == 1 ? v_.pending_solo : v_.pending_mute;
        for (int i = 0; i < v_.track_count && i < kMaxTracks; ++i) {
            uint8_t& st = c.a == 1 ? v_.tracks[i].solo : v_.tracks[i].mute;
            const bool pending = (pend >> i) & 1u;
            if ((st != 0) == pending) continue;
            if (c.b == 0 || !v_.playing || st == 0) { st = 0; pend &= ~(1ull << i); }
            else pend |= 1ull << i;
        }
        break;
    }
    case Cmd::SetMuteQuantize: v_.mute_quantize = uint8_t(c.a); v_.launch_quantize = c.a == 1 ? 5 : c.a == 2 ? 4 : 0; break;
    case Cmd::SetLaunchQuantize:   // CONTROL-MAP: the sim keeps the value; every flip still lands on the bar
        if (c.a >= 0 && c.a < kLaunchQuantizes) {
            v_.launch_quantize = uint8_t(c.a);
            v_.mute_quantize = c.a == 0 ? 0 : c.a >= 5 ? 1 : 2;
        }
        break;
    case Cmd::StopAll:
        if (c.a == 0 && v_.stop_all_pending) { v_.stop_all_pending = 0; break; }   // a cancel keeps all_stopped
        v_.stop_all_pending = uint8_t(c.a != 0 && v_.playing); v_.all_stopped = uint8_t(c.a != 0 && !v_.playing);
        break;
    case Cmd::SetCountIn: v_.count_in = uint8_t(c.a); break;
    case Cmd::Tap: {
        if (c.a == 1) { ntaps_ = 0; v_.tap_count = 0; break; }   // TAP held for a tempo move
        const double now = double(v_.frame) / 44100.0;
        if (ntaps_ && now - taps_[ntaps_ - 1] > 2.0) ntaps_ = 0;
        if (ntaps_ == 5) { for (int i = 0; i < 4; ++i) taps_[i] = taps_[i + 1]; ntaps_ = 4; }
        taps_[ntaps_++] = now;
        if (ntaps_ >= 2) v_.bpm = float(60.0 * double(ntaps_ - 1) / (taps_[ntaps_ - 1] - taps_[0]));
        v_.tap_count = uint8_t(ntaps_);
        break;
    }
    case Cmd::SceneCapture: if (c.a == 0 || c.a == 1) v_.scene_used = uint8_t(v_.scene_used | (1u << c.a)); break;
    case Cmd::SceneClear: if (c.a == 0 || c.a == 1) v_.scene_used = uint8_t(v_.scene_used & ~(1u << c.a)); break;
    // The PERFORM bank and 8 scenes (engine/perform_bank.cpp), as far as the view shows them.
    case Cmd::ScenePick: if ((c.a == 0 || c.a == 1) && c.b >= 0 && c.b < kSceneSlots) v_.scene_ab[c.a] = uint8_t(c.b); break;
    case Cmd::MacroSet:
        if (c.a >= 0 && c.a < kMacros) {
            const float f = c.b == 1 ? v_.macro_pos[c.a] + c.f : c.f;
            v_.macro_pos[c.a] = f < 0.f ? 0.f : (f > 1.f ? 1.f : f);
        }
        break;
    case Cmd::MacroLearn: v_.macro_learn = int8_t(c.a == 1 ? c.b : -1); break;
    case Cmd::StartInClip: v_.start_clip = c.a ? 1 : 0; break;   // LV28
    // The perf FX as the view shows it, no glide; the panic lets every effect go (the engine only
    // those that feed the sends, core/perffx.hpp perf_fx_panic_off; the sim has no effects).
    case Cmd::PerfFx: v_.perf_fx = v_.perf_target_fx = uint8_t(c.b > 0 && c.a > 0 ? c.a : 0); break;
    case Cmd::Panic: v_.perf_fx = v_.perf_target_fx = 0; break;
    case Cmd::SetRecordTo: v_.rec_to = uint8_t(c.a >= 0 && c.a < v_.track_count ? c.a + 1 : 0); break;
    case Cmd::PerformReset:   // LV30: stopped, "none" or param 1 at once; else waits (the sim never lands it)
        if (c.a == 0) v_.perf_reset_pending = 0;
        else if (c.param == 1 || !v_.playing || v_.launch_quantize == 0) { v_.perf_reset_pending = 0; ++v_.perf_reset_seq; }
        else v_.perf_reset_pending = 1;
        break;
    case Cmd::MacroClear: if (c.a >= 0 && c.a < kMacros) v_.macro_count[c.a] = 0; break;
    // performance depth: values kept, no timing (the panel and screen only need to see them)
    case Cmd::SetStepField: case Cmd::NudgeStepField:
        if (c.param >= 0 && c.param < int(StepField::Count) && (trig & (1u << s))) {
            static constexpr int kLo[] = {0, 1, 0, 0, -23, 0, 0, 0, 0, 0, 0}, kHi[] = {127, 127, 15, 100, 23, 15, 4, 16, 2, 1, 1};
            uint8_t& f = fields_[t][s][c.param];
            const int cur = c.param == int(StepField::Micro) ? int(int8_t(f)) : int(f);
            int v = c.type == Cmd::SetStepField ? c.a : cur + c.a;
            v = v < kLo[c.param] ? kLo[c.param] : v > kHi[c.param] ? kHi[c.param] : v;
            f = uint8_t(int8_t(v));
            ++v_.undo_depth;
        }
        break;
    case Cmd::ArpToggle: arp_[t][int(ArpField::Count)] = uint8_t(c.a == 2 ? !arp_[t][int(ArpField::Count)] : c.a != 0); break;
    case Cmd::SetArpField: case Cmd::NudgeArpField:
        if (c.param >= 0 && c.param < int(ArpField::Count)) {
            static constexpr int kHi[] = {kArpModes - 1, kArpRates - 1, 4, 100, 1};
            int v = c.type == Cmd::SetArpField ? c.a : arp_[t][c.param] + c.a;
            v = v < 0 ? 0 : v > kHi[c.param] ? kHi[c.param] : v;
            arp_[t][c.param] = uint8_t(v);
        }
        break;
    case Cmd::ChainAppend: if (v_.chain_len < kChainLen && c.a >= 0 && c.a < kPatterns) v_.chain[v_.chain_len++] = uint8_t(c.a); break;
    case Cmd::ChainDelete:
        if (c.a >= 0 && c.a < v_.chain_len) {
            for (int i = c.a; i + 1 < v_.chain_len; ++i) v_.chain[i] = v_.chain[i + 1];
            --v_.chain_len;
        }
        break;
    case Cmd::ChainClear: v_.chain_len = 0; v_.chain_pos = v_.chain_next = 255; break;
    case Cmd::ChainSet:   // the engine's: a = slot, b = pattern; param 1 inserts, the slot after the last appends
        if (c.a >= 0 && c.b >= 0 && c.b < kPatterns) {
            if (c.a >= v_.chain_len) {
                if (v_.chain_len < kChainLen) v_.chain[v_.chain_len++] = uint8_t(c.b);
            } else if (c.param == 1) {
                if (v_.chain_len < kChainLen) {
                    for (int i = v_.chain_len; i > c.a; --i) v_.chain[i] = v_.chain[i - 1];
                    v_.chain[c.a] = uint8_t(c.b);
                    ++v_.chain_len;
                }
            } else {
                v_.chain[c.a] = uint8_t(c.b);
            }
        }
        break;
    case Cmd::ChainJump:
        if (c.a >= 0 && c.a < v_.chain_len) {
            if (c.b == 1 || !v_.playing) { v_.pattern = v_.chain[c.a]; v_.chain_pos = uint8_t(c.a); }
            else { v_.queued_pattern = v_.chain[c.a]; v_.chain_next = uint8_t(c.a); }
        }
        break;
    case Cmd::ChainEnable: v_.chain_on = uint8_t(c.a == 2 ? !v_.chain_on : c.a != 0); break;
    default: break;
    }
    if (v_.chain_on && v_.chain_len && v_.queued_pattern == 255)
        v_.chain_next = uint8_t(v_.chain_pos == 255 ? 0 : (v_.chain_pos + 1) % v_.chain_len);
    else if (!v_.chain_on && v_.queued_pattern == 255) v_.chain_next = 255;
    for (int k = 0; k < kMaxTracks; ++k) refresh_track(k);
    refresh_params();
}

void SimEngine::on_sixteenth() {
    const uint32_t n = v_.sixteenth;
    if (n % 16 == 0 && (v_.pending_mute | v_.pending_solo)) {
        for (int t = 0; t < kMaxTracks; ++t) {
            if ((v_.pending_mute >> t) & 1u) v_.tracks[t].mute ^= 1;
            if ((v_.pending_solo >> t) & 1u) v_.tracks[t].solo ^= 1;
        }
        v_.pending_mute = v_.pending_solo = 0;
    }
    if (n % 16 == 0 && v_.queued_pattern == 255 && v_.chain_on && v_.chain_len) {   // the chain's next slot
        v_.chain_pos = uint8_t(v_.chain_pos == 255 ? 0 : (v_.chain_pos + 1) % v_.chain_len);
        v_.pattern = v_.chain[v_.chain_pos];
        v_.chain_next = uint8_t((v_.chain_pos + 1) % v_.chain_len);
        for (int k = 0; k < kMaxTracks; ++k) refresh_track(k);
    }
    if (n % 16 == 0 && v_.queued_pattern != 255) {
        v_.pattern = v_.queued_pattern;
        v_.queued_pattern = 255;
        if (v_.chain_next != 255 && v_.chain_next < v_.chain_len && v_.chain[v_.chain_next] == v_.pattern) v_.chain_pos = v_.chain_next;
        for (int k = 0; k < kMaxTracks; ++k) refresh_track(k);
    }
    bool solo = false;
    for (int t = 0; t < v_.track_count; ++t) solo |= v_.tracks[t].solo;
    for (int t = 0; t < v_.track_count; ++t) {
        TrackView& tv = v_.tracks[t];
        const int len = tv.length ? tv.length : 16;
        tv.playing_step = uint8_t(n % uint32_t(len));
        const bool hit = (tv.trig_mask >> tv.playing_step) & 1;
        if (hit && !tv.mute && (!solo || tv.solo)) {
            tv.last_trig_frame = uint32_t(v_.frame);
            tv.meter = tv.level * (0.7f + 0.3f * float((t * 13 + int(n)) % 5) / 4.f);
        }
    }
    v_.beat = n / 4;
    v_.bar = n / 16;
}

void SimEngine::advance(double seconds) {
    v_.frame += uint64_t(seconds * 44100.0);
    for (int t = 0; t < v_.track_count; ++t) v_.tracks[t].meter *= float(std::exp(-seconds / 0.12));
    for (int i = 0; i < 256; ++i)
        v_.scope[i] = 0.4f * float(std::sin(double(i) * 0.15 + double(v_.frame) * 0.0003));
    ++v_.seq_publish;
    if (!v_.playing) return;
    acc_ += seconds;
    const double six = 60.0 / double(v_.bpm) / 4.0;
    while (acc_ >= six) {
        acc_ -= six;
        ++v_.sixteenth;
        on_sixteenth();
    }
    v_.bar_phase = float(double(v_.sixteenth % 16) / 16.0);
}

}  // namespace kern
