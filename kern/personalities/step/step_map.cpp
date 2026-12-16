// KERN STEP: gesture state and actions (see step_map.hpp). Feedback rendering is in feedback.cpp.
#include "step_map.hpp"
#include "menu_pads.hpp"
#include <algorithm>
#include <cstring>
#include "../../core/fx_addr.hpp"
#include "../../core/motion.hpp"
#include "../../core/settings.hpp"
#include "../../core/vary.hpp"
#include "accel.hpp"
#include "browse_pads.hpp"
#include "menu_pads.hpp"
#include "open_map.hpp"
#include "scales.hpp"
#include "layouts.hpp"

namespace kern::step {

namespace {
constexpr uint64_t kTapLatch = 400 * kMs;     // a mode/assign/scene button released sooner, unused, latches (G2)
constexpr uint64_t kStepTap = 500 * kMs;      // a step held longer than this is a hold, not a toggle
constexpr uint64_t kPanicWait = 150 * kMs;   // the engine's view shows a panic within this
constexpr uint64_t kXyTap = 250 * kMs;        // XY pad tap = latch
constexpr int kRepeatRates[3] = {8, 16, 32};
// The beat repeat's divisions slow to fast (1/4, 1/4T, 1/8, 1/8T, 1/16, 1/16T, 1/32, 1/32T).
constexpr int kRepeatDivs[8] = {4, 6, 8, 12, 16, 24, 32, 48};
// Pad dynamics (surface-map). The pressure amount every track starts with: the engine's
// PadPressure::kAmountDefault (engine/pressure.hpp), mirrored so the OLED shows it before any turn.
constexpr float kPressureAmountDefault = 0.4f;
// NOTE held + Q-Link 4: velocity source. 0 = the pad's Note On velocity, the rest fixed values.
constexpr int kVelChoices[] = {0, 127, 110, 96, 80, 64};
constexpr int kVelChoiceCount = int(sizeof kVelChoices / sizeof kVelChoices[0]);
// EngineView.mute_quantize as the engine derives it from launch_quantize (core/project.hpp).
constexpr uint8_t launch_quantize_legacy_view(int lq) { return lq <= 0 ? 0 : lq >= 5 ? 1 : 2; }
// The master page's two banks: core/params.hpp kMasterKnobs (WM7). SHIFT + touch puts each back:
// the saved value, the loop alone, 1 BEAT, ENERGY at rest, TRANSPOSE 0.
// MASTER pads (the STRATA port, engine/perfmix.hpp), since WM10 in CLIP's live shape
// (step_map.hpp clip_master_pad / master_live_pad): loops 1, 2, 4, 8 bars, the effects in slot
// order, MORPH (13) left out: the crossfader is the morph. core/perffx.hpp PerfFx, mirrored (personalities/ links without core/).
// perf_slot_of_pad: step_map.hpp (the screen's pad map names the effects with it).
// The mixer's parameter ids (core/params.hpp kPVolume, kPDelay, kPReverb, kPPan), mirrored.
constexpr int kParamVolume = 15, kParamDelay = 16, kParamReverb = 17, kParamChorus = 18, kParamPan = 19;
}  // namespace

StepMap::StepMap() {
    std::memset(&view_, 0, sizeof view_);
    view_.queued_pattern = 255;
    for (int t = 0; t < kMaxTracks; ++t) length_[t] = v_length_[t] = 16;
    for (int t = 0; t < kMaxTracks; ++t) { press_amt_[t] = kPressureAmountDefault; press_sent_[t] = -1; }
}

// ---------------------------------------------------------------- helpers

void StepMap::send(Cmd t, int track, int step, int param, int a, int b, float f) {
    Command c{};
    c.type = t;
    c.track = uint8_t(track);
    c.step = uint8_t(step);
    c.param = int16_t(param);
    c.a = int16_t(a);
    c.b = b;
    c.f = f;
    if (!sink_.push || !sink_.push(sink_.user, c)) ++dropped_;
}

int StepMap::banks() const {
    const int n = view_.track_count ? view_.track_count : kBankTracks;
    return (n + kBankTracks - 1) / kBankTracks;
}

// WM1: the key is the project's. The engine stores it and the view brings it back (on_view keeps
// ours until the view's changes); an engine before v40 has no key and the pads keep their own.
void StepMap::key_set() {
    if (have_view_ && view_.version >= 44) send(Cmd::KeySet, 0, 0, 0, root_, scale_);
}

int StepMap::note_for_key(int row_from_bottom, int col) const {
    int notes[5];
    return pad_notes(row_from_bottom, col, notes) > 0 ? notes[0] : 0;
}

// LV39 / LV40 (layouts.hpp): what a key pad plays under NOTE's layout. 16 LEVELS play the track's
// own note (EngineView.pad_note, as DRUMS does; TUNE moves it); PROGRESSION plays a chord where the
// track's machine plays chords, else the chord's root; TONNETZ a note a pad.
int StepMap::pad_notes(int rfb, int col, int* out) const {
    if (slice_keys()) {
        const int slice = rfb * 8 + col;
        out[0] = 60 + slice;   // Sampler::setup uses note - 60 as the cue index.
        return slice < view_.sample_slices ? 1 : 0;
    }
    if (xpm_kind() == 1) {
        out[0] = view_.xpm_notes[xpm_pad(rfb, col)];
        return out[0] < 128 ? 1 : 0;
    }
    if (xpm_kind() == 2 && key_layout() == kLayKeys) {
        out[0] = 12 * (octave_ + 1) + root_ + rfb * 5 + col;
        return out[0] < 128 ? 1 : 0;
    }
    if (rack_track(key_track())) {   // the drum rack (55): a pad a sound, the block repeated over the grid
        out[0] = kRackFirstNote + level_index(rfb, col);
        return 1;
    }
    const int lay = key_layout();
    if (lay == kLayChords) { out[0] = chord_pad_note(kScales[scale_], root_, octave_, rfb, col); return 1; }   // WM2
    if (layout_levels(lay)) {
        const int t = key_track();
        int n = view_.version >= 27 && t >= 0 && t < kMaxTracks ? view_.pad_note[t] : 60;
        if (lay == kLayTune) n += level_semitones(level_index(rfb, col));
        out[0] = n < 0 ? 0 : n > 127 ? 127 : n;
        return 1;
    }
    if (lay == kLayTonnetz) { out[0] = tonnetz_note(root_, octave_, rfb, col); return 1; }
    if (lay == kLayProgression) {
        int chord[5];
        const int n = progression_chord(root_, scale_, octave_, rfb, col, chord);
        if (n <= 0) { out[0] = 0; return 0; }
        const int t = key_track();
        const bool poly = t >= 0 && t < kMaxTracks && have_view_ && machine_has(MachineId(view_.tracks[t].machine), kMachPoly);
        const int use = poly ? n : 1;
        for (int k = 0; k < use; ++k) out[k] = chord[k];
        return use;
    }
    out[0] = key_note(kScales[scale_], root_, octave_, rfb, col);
    return 1;
}

// The key GEN writes melodic parts in: the NOTE pads' scale on their root (core/vary.hpp
// gen_key_pack: bits 0-11 the pitch classes, 12-15 the root).
int32_t StepMap::gen_key() const {
    const Scale& sc = kScales[scale_];
    int32_t mask = 0;
    for (int i = 0; i < sc.n; ++i) mask |= int32_t(1) << ((root_ + sc.steps[i]) % 12);
    return mask | (int32_t(root_ % 12) << 12);
}

// The panic (STOP twice, SHIFT + STOP, SHIFT + STOP ALL; engine/panic.cpp) ends the XY pad's
// throw and every note repeat, so their latches here go with it; the latched perf FX is followed
// in on_view, since only some effects stop.
void StepMap::panic_latches(uint64_t now) {
    xy_latched_ = false;
    roll_latched_ = false;
    if (perf_latched_ >= 0) panic_wait_until_ = now + kPanicWait;
}

void StepMap::flash(int pad, uint8_t kind, uint64_t now) {
    if (pad < 0 || pad >= 64) return;
    flash_t_[pad] = now;
    flash_kind_[pad] = kind;
}

bool StepMap::any_pad_held() const {
    for (const auto& p : pads_)
        if (p.active) return true;
    for (const auto& p : screen_)
        if (p.active) return true;
    return false;
}

KnobPage StepMap::knob_page() const {
    if (held_vary_) return KnobPage::Vary;   // a MUTATE / GEN pad held (20)
    if (gen_on()) return KnobPage::Gen;      // the GEN panel (50)
    if (held_ext_) return KnobPage::Seq;     // an EUCLID / LIVE RND pad held (41 §9)
    if (copy_ && copy_end_ >= 0) return KnobPage::Seq;   // COPY RANGE made: TRANSPOSE, NUDGE for its destination
    if (held_perf_ > 0) return KnobPage::PerfFx;   // an effect pad held: its DEPTH and TIME
    if (tap_held_) return KnobPage::Tempo;
    if (settings_shown()) return KnobPage::Settings;   // MENU's SETTINGS page (23)
    if (arp_held_) return KnobPage::Arp;
    if (note_held_) return KnobPage::NoteSettings;
    if (click_page_) return KnobPage::Click;
    if (rec_page_) return KnobPage::Record;
    if (rs_page_) return KnobPage::Resample;
    if (ed_page_) return KnobPage::SampleEdit;
    if (mod_page_) return KnobPage::Mod;
    if (arp_page_) return KnobPage::Arp;
    if (note_page_) return KnobPage::NoteSettings;
    if (perform_) return KnobPage::Perform;   // the PERFORM bank, the same in every mode
    // A scene button held (LAUNCH 4 / 5, ASSIGN A / B): the Q-Links edit that scene's track parameters in every mode
    // (SceneTurn), so the page is the track's, not MIXER's or MASTER's behind it: the screen then shows the scene's
    // bank, not levels or master knobs the hand is not turning (the 2026-12-15 audit).
    if (held_scene_ >= 0 && (knob_mode() == Mode::Mixer || knob_mode() == Mode::Master || knob_mode() == Mode::XyFx))
        return KnobPage::Track;
    if (knob_mode() == Mode::Mixer) return KnobPage::Mixer;
    if (knob_mode() == Mode::Master || knob_mode() == Mode::XyFx) return ret_bank_ >= 0 ? KnobPage::FxSlot : KnobPage::Master;
    if (ins_bank_ >= 0) return KnobPage::FxSlot;   // FX4: INSERT 1 / 2 (fx_panel.cpp)
    if (qlink_bank_ == 3 && held_steps_ && held_steps_track_ >= 0) return KnobPage::Trig;
    return KnobPage::Track;
}

// UI19: everything that decides what Q-Link n edits; the jog's focus lapses when it changes.
uint64_t StepMap::knob_sig() const {
    uint64_t s = uint64_t(knob_page());
    auto add = [&s](int v) { s = s * 31u + uint64_t(v + 2); };
    add(selected_);
    add(int(peek_));
    add(qlink_bank_);
    add(trig_page_);
    add(mix_page_);
    add(master_bank_);
    add(ins_bank_);
    add(ret_bank_);
    add(perform_ ? 1 : 0);
    add(gen_on() ? 1 + gen_bank_ : 0);
    return s;
}

void StepMap::screen_touch(int q, uint64_t now) {
    if (q < 0 || q >= 8) return;
    // A touch that means something else (SHIFT: reset, DELETE: clear moves, KNOBS: pick a bank, COPY)
    // or on a page the jog already owns (MENU, the browser) does not become the jog's value.
    if (shift_ || del_ || copy_ || knobs_held_ || select_ || edit_held_ || peek_ == Mode::Menu || browse_) {
        jog_q_ = -1;
        return;
    }
    jog_q_ = q;
    jog_sig_ = knob_sig();
    jog_t_ = now;
}

bool StepMap::jog_focus(uint64_t now) const {
    if (jog_q_ < 0 || peek_ == Mode::Menu || browse_) return false;
    if (now - jog_t_ > kJogFocusNs) return false;
    return knob_sig() == jog_sig_;
}

int StepMap::qlink_lane(int idx) const {
    if (idx < 0 || idx >= 8) return -1;
    switch (knob_page()) {
    case KnobPage::Perform: return kLaneMacro0 + idx;
    case KnobPage::Master:
    {
        const MasterSlot ms = master_knob(master_bank_, idx);   // WM7
        return ms.kind == MasterKnob::Master ? lane_of_master(ms.id) : ms.kind == MasterKnob::Master2 ? lane_of_master2(ms.id) : -1;
    }
    default: return -1;
    }
}

int StepMap::collect_mods(Mod* out) const {
    int n = 0;
    if (fx_picker()) out[n++] = Mod::FxPick;   // FX4: Q1 held on a slot bank, the pads pick its type
    if (viz_on()) out[n++] = Mod::Viz;         // UI24: the visualizer up, the pads only leave it
    if (gen_on()) out[n++] = Mod::Gen;         // PS3: the GEN panel up, its pads, LAUNCH column and KNOBS first
    if (del_) out[n++] = Mod::Delete;
    if (copy_) out[n++] = Mod::Copy;
    if (select_) out[n++] = Mod::Select;
    if (edit_held_) out[n++] = Mod::Edit;
    if (knobs_held_) out[n++] = Mod::HoldKnobs;
    if (length_hold_) out[n++] = Mod::HoldLength;
    if (held_vary_) out[n++] = Mod::HoldVary;
    if (held_perf_ > 0) out[n++] = Mod::HoldPerf;
    if (held_scene_ >= 0) out[n++] = Mod::HoldScene;
    if (tap_held_) out[n++] = Mod::HoldTap;
    if (note_held_) out[n++] = Mod::HoldNote;
    if (arp_held_) out[n++] = Mod::HoldArp;
    if (held_pattern_ >= 0) out[n++] = Mod::HoldPattern;
    if (held_slot_ >= 0) out[n++] = Mod::HoldSlot;   // SQ7
    if (peek_ == Mode::Note && key_layout() == 1) out[n++] = Mod::DrumLayout;   // LV31
    if (held_steps_) out[n++] = Mod::HoldStep;
    if (held_track_ >= 0) out[n++] = Mod::HoldTrack;
    if (repeat_n_ > 0) out[n++] = Mod::HoldRepeat;
    if (browse_) out[n++] = Mod::Browse;
    if (rs_page_) out[n++] = Mod::ResamplePage;   // 22 §3: row 3 columns 3 / 4 (WM10)
    if (ed_page_) out[n++] = Mod::SampleEditPage;   // 32 §4: the jog push applies
    if (shift_) out[n++] = Mod::Shift;
    out[n++] = Mod::None;
    return n;
}

// ---------------------------------------------------------------- engine view

void StepMap::on_view(const EngineView& v, uint64_t now) {
    if (v.selected_track != view_.selected_track || v.xpm_kind != view_.xpm_kind || v.xpm_preview != view_.xpm_preview)
        xpm_page_ = 0;
    view_ = v;
    if (xpm_page_ && !xpm_upper()) xpm_page_ = 0;
    if (stage_history_) earlier_cursor_ = std::min<int>(earlier_cursor_, std::max(0, int(v.project_stage.count) - 1));
    if (settings_shown()) settings_on_view(now);   // SETTINGS asks for the readings (23)
    if (v.version >= 32) {   // 20: a new MUTATE / GEN draw flashes its pad
        if (v.vary_seq != vary_seq_seen_) vary_flash_t_ = now;
        vary_seq_seen_ = v.vary_seq;
    }
    if (v.version < 22) view_widen(view_);   // a writer before SQ3: its 32 steps, 16 patterns
    have_view_ = true;
    // The preset browser follows the engine where the engine changed it: opened from the screen,
    // ended by a track or machine change. Our own open survives the views before the engine saw it.
    const bool vb = v.preset_browsing != 0;
    if (vb != v_browsing_) browse_ = vb;
    if (vb && !v_browsing_) browse_tab_ = bpads::kNoTab;   // opened from the screen: the machine's category
    if (vb && !v_browsing_) smp_open();   // ... and a sample machine's samples (browse_samples.cpp)
    v_browsing_ = vb;
    smp_on_view();
    // Mirrors follow the view only where the view changed: our own optimistic change survives until
    // the engine has seen it, an edit from the screen (kern-ui) still shows up here.
    for (int t = 0; t < kMaxTracks; ++t) {
        const TrackView& tv = v.tracks[t];
        const uint64_t tm = view_.trig_mask64[t];   // steps 1-64 (SQ3)
        if (tm != v_trig_[t]) trig_[t] = v_trig_[t] = tm;
        if (tv.mute != v_mute_[t]) mute_[t] = v_mute_[t] = tv.mute;
        if (tv.solo != v_solo_[t]) solo_[t] = v_solo_[t] = tv.solo;
        if (tv.length != v_length_[t]) length_[t] = v_length_[t] = tv.length;
        if (tv.last_trig_frame != last_trig_frame_[t]) {
            last_trig_frame_[t] = tv.last_trig_frame;
            trig_seen_t_[t] = now;
        }
    }
    if (v.version >= 44) {   // WM1: the NOTE pads play the project's key (a project opened, a key set elsewhere)
        if (v.key_root != v_key_root_) root_ = v_key_root_ = v.key_root % 12;
        if (v.key_scale != v_key_scale_) scale_ = v_key_scale_ = v.key_scale < kScaleCount ? v.key_scale : 0;
        if (v.key_follow != v_harmony_) { v_harmony_ = v.key_follow; harmony_ = key_follow_step(v.key_follow); }
    }
    if (v.pending_mute != v_pend_mute_) pend_mute_ = v_pend_mute_ = v.pending_mute;
    if (v.pending_solo != v_pend_solo_) pend_solo_ = v_pend_solo_ = v.pending_solo;
    count_in_ = v.count_in;
    if (v.selected_track != v_selected_) selected_ = v_selected_ = v.selected_track;
    if (v.pattern != v_pattern_) {
        v_pattern_ = v.pattern;
        std::memset(clipstop_, 0, sizeof clipstop_);
    }
    // SQ13: any change of bar, beat or sixteenth is the next sixteenth (in x/16 the sixteenth stays 0)
    const uint32_t pos_key = v.bar * 4096u + v.beat * 64u + v.sixteenth;
    if (pos_key != last_sixteenth_) { last_sixteenth_ = pos_key; sixteenth_t_ = now; }
    playing_ = v.playing;
    recording_ = v.recording;
    if (v.rec_mode != v_rec_mode_) rec_mode_ = v_rec_mode_ = v.rec_mode;
    if (!recording_) rec_mode_ = 0;
    metronome_ = v.metronome;
    // "Start in CLIP" (LV28): the first view that carries the setting opens CLIP, unless a mode
    // button or the setting itself was touched first.
    if (!start_mode_done_ && v.version >= 27 && v.start_clip) {
        if (latched_ == Mode::StepSeq && peek_ == Mode::StepSeq) set_mode_now(Mode::Clip);
        start_mode_done_ = true;
    }
    // RESET PERFORM landed (LV30): the latches kept here go with it. A held pad keeps its own
    // release (it lets go of nothing the engine still has).
    if (v.version >= 27 && v.perf_reset_seq != perf_reset_seen_) {
        if (have_reset_seen_) {
            kill_latch_ = 0;
            perf_latched_ = perf_active_ = -1;
            xy_latched_ = false;
            roll_latched_ = false;
            transpose_acc_ = 0.f;
        }
        perf_reset_seen_ = v.perf_reset_seq;
    }
    have_reset_seen_ = true;
    // A panic let go of the latched perf FX when it feeds the sends (core/perffx.hpp
    // perf_fx_panic_off, not linked here): the view then goes dry. One that only shapes what
    // plays stays up, and so does its latch once the wait is over.
    if (panic_wait_until_) {
        if (perf_latched_ >= 0 && v.perf_fx == 0 && v.perf_target_fx == 0) {
            perf_latched_ = perf_active_ = -1;
            panic_wait_until_ = 0;
        } else if (now >= panic_wait_until_ || perf_latched_ < 0) {
            panic_wait_until_ = 0;
        }
    }
    if (pending_bank_ >= 0 && banks() > pending_bank_) { track_bank_ = pending_bank_; pending_bank_ = -1; }
    if (track_bank_ >= banks()) track_bank_ = banks() - 1;
    if (selected_ >= (v.track_count ? v.track_count : kBankTracks)) selected_ = 0;
}

// ---------------------------------------------------------------- events

void StepMap::on_event(const ControlEvent& e, uint64_t now) {
    if (e.control == Control::ScreenHistory) {
        if (peek_ != Mode::Menu || menu_page_ != 0 || e.kind != EventKind::Position || saver_) return;
        const uint32_t gen = (uint32_t(e.pad2_) << 16) | uint16_t(e.value);
        if (e.pad_ < kProjectListMax) {
            if (gen == view_.proj_gen) menu_earlier_request(e.pad_);
        } else if (e.pad_ == kHistoryStageTab) {
            menu_stage_enter();
        } else if (e.pad_ == kHistoryEarlierTab && stage_history_ && gen == view_.proj_gen && view_.proj_count) {
            menu_earlier_request(std::min<int>(proj_cursor_, view_.proj_count - 1));
        } else if (stage_history_ && gen == view_.project_stage.generation &&
                   e.pad_ >= kHistoryStageOpen) {
            const bool discard = e.pad_ >= kHistoryStageDiscard;
            menu_stage_action(e.pad_ - (discard ? kHistoryStageDiscard : kHistoryStageOpen), discard, now);
        } else if (!stage_history_ && menu_earlier_ready() && gen == view_.project_earlier.generation &&
                   !view_.project_busy && !view_.proj_queued) {
            const int row = int(e.pad_) - kHistoryEarlierOpen;
            if (row < 0 || row >= kProjectEarlierMax || row >= view_.project_earlier.count) return;
            if (earlier_cursor_ != row) proj_armed_ = 0;
            earlier_cursor_ = row;
            menu_push(now);
        }
        return;
    }
    if (saver_gate(e, now)) return;   // UI35: the idle saver's wake, and kern-ui's ScreenTouch
    const Control c = e.control;
    if (e.kind == EventKind::Release) {
        if (is_pad(c)) { release_pad(index_in_group(c, Control::Pad0), now); return; }
        if (c == Control::ScreenStep) { release_screen_step(e.value, now); return; }
        const int ts = index_in_group(c, Control::TrackSel1);
        // ASSIGN A / B are the scene buttons (LAUNCH 4 / 5) [A62]
        const int ln = c == Control::AssignA ? 3 : c == Control::AssignB ? 4 : index_in_group(c, Control::Launch1);
        switch (c) {
        case Control::Shift: shift_ = false; return;
        case Control::Delete: del_ = false; del_armed_ = 0; return;
        case Control::Copy: copy_ = false; copy_src_ = -1; copy_src_track_ = -1; copy_end_ = -1; copy_tr_ = copy_nudge_ = 0; return;
        case Control::Select: select_ = false; return;
        case Control::TapTempo:
            // TAP held for a jog or Q-Link tempo move: its press went to the engine as a tap; forget
            // the series, or the next TAP press within 2 s would time against it and jump the tempo.
            if (tap_held_ && tap_used_) send(Cmd::Tap, 0, 0, 0, 1);
            tap_held_ = tap_used_ = false;
            return;
        case Control::Knobs: knobs_held_ = false; return;
        case Control::Edit:   // G8: a tap toggles the editor; a hold that pressed a target does not
            if (edit_held_ && !edit_used_ && now - edit_t_ < kTapLatch) edit_ = !edit_;
            edit_held_ = false;
            return;
        case Control::Arp:
            if (arp_held_ && !arp_used_ && now - arp_t_ < kTapLatch) send(Cmd::ArpToggle, selected_, 0, 0, 2);
            arp_held_ = false;
            return;
        default: break;
        }
        if (c == mode_btn_) { mode_release(c, now); return; }
        if (c == assign_btn_) {
            if (!assign_used_ && now - assign_btn_t_ < kTapLatch) assign_latched_ = assign_peek_;
            else assign_peek_ = assign_latched_;
            assign_btn_ = Control::kControlCount;
            return;
        }
        if (ts >= 0 && ts < 8) {
            // The button pressed, not the bank now showing: an arrow or the jog may change the bank
            // while the button is held, and HOLD TRACK must still end on its release.
            if (ts == held_track_btn_) { held_track_ = -1; held_track_btn_ = -1; }
            return;
        }
        if (ln >= 0 && ln < 8) {
            held_launch_ = uint8_t(held_launch_ & ~(1u << ln));
            if (ln <= 1) length_hold_ = length_hold_ && (held_launch_ & 3u) != 0;   // LAUNCH 1 or 2 still held
            if (ln == 2 && !fill_latched_) send(Cmd::Fill, 0, 0, 0, 0);
            if ((ln == 3 || ln == 4) && held_scene_ == ln - 3) {
                if (!scene_used_ && now - scene_t_ < kTapLatch)   // tap = recall the scene: the fader
                    send(Cmd::SceneRecall, 0, 0, 0, held_scene_, shift_ ? 0 : -1);   // snaps at the launch line; SHIFT: now
                held_scene_ = (held_launch_ & (1u << 3)) ? 0 : (held_launch_ & (1u << 4)) ? 1 : -1;
            }
            if (ln == 0 && roll_down_) {   // NOTE REPEAT: a tap latches, a hold was momentary
                if (!roll_used_ && now - roll_t_ < kTapLatch) roll_latched_ = !roll_latched_;
                roll_down_ = false;
            }
            if (ln >= 5) {
                int k = 0;
                for (int i = 0; i < repeat_n_; ++i)
                    if (repeat_stack_[i] != ln - 5) repeat_stack_[k++] = repeat_stack_[i];
                repeat_n_ = k;
                const int v = repeat_n_ ? repeat_val_[repeat_stack_[repeat_n_ - 1]] : 0;
                send(Cmd::BeatRepeat, 0, 0, 0, v & 0x7F, v >> 7);
                send_repeat_pressure();   // the last repeat up: the level returns to the full loop
            }
        }
        return;
    }
    if (e.kind == EventKind::Untouch) {
        const int q = index_in_group(c, Control::Qlink1);
        if (q >= 0 && q < 8) {
            const uint8_t bit = uint8_t(1u << q);
            if (reset_armed_ & bit) {   // SHIFT + touch let go without a turn: the saved value (D4)
                const bool on_steps = (reset_on_steps_ & bit) != 0;
                reset_armed_ = uint8_t(reset_armed_ & ~bit);
                reset_on_steps_ = uint8_t(reset_on_steps_ & ~bit);
                if (on_steps == (held_steps_ != 0)) qlink_restore(q);   // steps let go first: nothing
            }
            touched_ = uint8_t(touched_ & ~(1u << q));
            if (touch_param_[q] >= 0) send(Cmd::MotionTouch, selected_, 0, touch_param_[q], 0);   // motion ends
            touch_param_[q] = -1;
            if (touch_lane_[q] >= 0) send(Cmd::LaneTouch, 0, 0, 0, touch_lane_[q], 0);   // a lane's move ends
            touch_lane_[q] = -1;
        }
        return;
    }
    if (e.kind == EventKind::Pressure) {   // poly aftertouch (measured run 1): see on_pressure
        if (is_pad(c)) on_pressure(index_in_group(c, Control::Pad0), e.value, now);
        return;
    }
    if (e.kind == EventKind::Press) {   // SurfaceView.last_control / press_seq: any press, bound or not
        last_control_ = uint16_t(c);
        ++press_seq_;
    }

    // Any other control acting while a mode or assign button is held makes that hold a peek (G3).
    if (mode_btn_ != Control::kControlCount && c != mode_btn_) mode_used_ = true;
    if (assign_btn_ != Control::kControlCount && c != assign_btn_) assign_used_ = true;
    if (edit_held_ && c != Control::Edit) edit_used_ = true;
    // TAP held + jog or Q-Link: a tempo move, not a tap (SHIFT for fine steps or a crossfader move
    // between taps keeps the series).
    if (tap_held_ && (e.kind == EventKind::Turn || e.kind == EventKind::Touch)) tap_used_ = true;

    if (e.kind == EventKind::Turn) {   // a turn after SHIFT + touch is the fine turn (G10), not a reset
        const int q = index_in_group(c, Control::Qlink1);
        if (q >= 0 && q < 8) reset_armed_ = uint8_t(reset_armed_ & ~(1u << q));
    }
    const Trig trig = e.kind == EventKind::Turn ? Trig::Turn : e.kind == EventKind::Touch ? Trig::Touch
                    : e.kind == EventKind::Position ? Trig::Position : Trig::Press;
    Mod mods[int(Mod::kCount)];
    const int nm = collect_mods(mods);
    const Binding* b = lookup(c, trig, peek_, mods, nm);
    if (b && trig == Trig::Press && is_pad(c) && xpm_preview() &&
        (b->act == Act::BrowsePad || b->mod == Mod::None)) {
        Binding play = *b;
        play.act = Act::KeyPad;
        dispatch(play, e, now);
    } else if (b) dispatch(*b, e, now);
}

void StepMap::mode_press(Control c, Mode m, uint64_t now) {
    const bool editor_was_up = edit_ || viz_ || gen_;   // this press only closes it
    start_mode_done_ = true;   // the player has picked a mode: "start in CLIP" no longer applies
    // A mode button leaves the sound editor (EDIT, G8) and shows its own page, as on the Force; a
    // latched editor over every mode read as a dead NAVIGATE / MATRIX / CLIP (the owner, 2026-12-13).
    edit_ = false;
    viz_ = false;   // UI24: and the visualizer, for its page
    gen_ = false;   // PS3: and the GEN panel (its candidate stays until KEEP or REVERT)
    if (m == Mode::Menu && latched_ == Mode::Menu) m = menu_return_;
    if (m == Mode::Menu && latched_ != Mode::Menu) menu_return_ = latched_;
    if (m == Mode::Menu && peek_ != Mode::Menu) menu_enter();
    if (any_pad_held()) {   // pads never change meaning while held: apply after release
        pending_mode_ = m;
        have_pending_mode_ = true;
        return;
    }
    reset_armed_ = 0;   // the page changes under a SHIFT + touch: no reset on the lift
    mode_again_ = !editor_was_up && (m == Mode::Mixer || m == Mode::Master) && latched_ == m && peek_ == m;   // the page it is on: a tap does more (below)
    mode_btn_ = c;
    mode_btn_t_ = now;
    mode_used_ = false;
    peek_ = m;
    click_page_ = rec_page_ = arp_page_ = note_page_ = rs_page_ = ed_page_ = mod_page_ = false;   // a mode button closes a latched page
    if (c == Control::Note) note_held_ = true;
    menu_armed_ = -1;
}

void StepMap::mode_release(Control c, uint64_t now) {
    if (c != mode_btn_) return;
    if (!mode_used_ && now - mode_btn_t_ < kTapLatch) {
        latched_ = peek_;
        if (mode_again_) mode_again();
    } else {
        peek_ = latched_;
    }
    mode_again_ = false;
    mode_btn_ = Control::kControlCount;
    note_held_ = false;
}

// A tap on the button of the page that is already up (the owner, 2026-12-15: the way back from MIXER's
// send pages and the way to the global effects were five KNOBS presses): MIXER goes back to the track
// LEVELs; MASTER goes between its own banks and the effect banks (RETURN A on, MASTER again off).
void StepMap::mode_again() {
    if (peek_ == Mode::Mixer) {
        mix_page_ = 0;
    } else if (peek_ == Mode::Master) {
        if (ret_bank_ >= 0) ret_bank_ = -1;
        else ret_bank_ = 0;
    }
}

void StepMap::set_mode_now(Mode m) {
    latched_ = peek_ = m;
    menu_armed_ = -1;
}

void StepMap::dispatch(const Binding& b, const ControlEvent& e, uint64_t now) {
    const Control c = e.control;
    const int idx = index_in_group(c, b.first);
    switch (b.act) {
    // modes
    case Act::ModeStepSeq: mode_press(c, Mode::StepSeq, now); break;
    case Act::ModeMatrix: mode_press(c, Mode::Matrix, now); break;
    case Act::ModeNote: mode_press(c, Mode::Note, now); break;
    case Act::ModeClip: mode_press(c, Mode::Clip, now); break;
    case Act::ModeXyFx: mode_press(c, Mode::XyFx, now); break;
    case Act::ModeMixer: mode_press(c, Mode::Mixer, now); break;
    case Act::ModeMaster: mode_press(c, Mode::Master, now); break;
    case Act::ModeMenu: mode_press(c, Mode::Menu, now); break;
    case Act::ModeNavigate: mode_press(c, Mode::Navigate, now); break;
    case Act::ChainToggle: send(Cmd::ChainEnable, 0, 0, 0, 2); view_.chain_on = !view_.chain_on; break;
    case Act::ChainEnd: send(Cmd::ChainEnable, 0, 0, 1, 3); break;   // LOOP -> LAST -> STOP (toast)
    // The visualizer (UI24, viz_panel.cpp): its pad on MASTER; while up, a pad leaves it (the press
    // plays nothing: pads_ never take it, so its release finds nothing to end) and the jog picks.
    case Act::Viz: viz_ = true; viz_t_ = 0; viz_kind_seen_ = 255; viz_state_ = viz::State{}; viz_rings_ = VizRings{}; break;
    case Act::VizLeave: viz_ = false; break;
    // The GEN panel (PS3, gen_panel.cpp): MASTER pad 58 opens it, a mode button leaves it (mode_press).
    case Act::GenPanel: gen_ = true; gen_bank_ = 0; for (float& a : gen_acc_) a = 0.f; break;
    case Act::GenPad: gen_pad(idx); break;
    case Act::GenLaunch: gen_launch(idx); break;
    case Act::GenBank: gen_bank_ = uint8_t(1 - gen_bank_); break;
    case Act::VizKind: viz_kind_ = uint8_t(viz::step_kind(viz_kind_, e.value > 0 ? 1 : -1)); break;
    // CLIP steers the song (WM3-WM5, engine/song.cpp); the LEDs follow the engine's song_flags.
    case Act::SongHold: send(Cmd::Song, 0, 0, kSongHold, 2); break;
    case Act::SongNext: send(Cmd::Song, 0, 0, kSongNext, 2, shift_ ? 1 : 0); break;
    case Act::SongBack: send(Cmd::Song, 0, 0, kSongBack, 2, shift_ ? 1 : 0); break;
    case Act::ArrRec: send(Cmd::Song, 0, 0, kSongArrRec, 2); break;
    case Act::AutoRec: send(Cmd::Song, 0, 0, kSongAutoRec, 2); break;                // SQ14
    case Act::AutoClear: send(Cmd::Song, 0, 0, kSongAutoClear, -1, -1); break;
    case Act::Arp:
        arp_held_ = true;
        arp_used_ = false;
        arp_t_ = now;
        for (float& a : arp_acc_) a = 0.f;
        break;
    case Act::ArpLatch:
        send(Cmd::SetArpField, selected_, 0, int(ArpField::Latch), view_.arp_latch ? 0 : 1);
        view_.arp_latch = !view_.arp_latch;
        break;
    // SHIFT + a button: its settings, latched on the Q-Links until the same press or a mode button.
    case Act::ArpSettings: {
        const bool open = !arp_page_;
        click_page_ = rec_page_ = note_page_ = rs_page_ = ed_page_ = mod_page_ = false;
        arp_page_ = open;
        for (float& a : arp_acc_) a = 0.f;
        break;
    }
    case Act::NoteSettings:
    case Act::StepSettings: {
        const bool open = !note_page_;
        click_page_ = rec_page_ = arp_page_ = rs_page_ = ed_page_ = mod_page_ = false;
        note_page_ = open;
        bars_page_ = open && b.act == Act::StepSettings;   // WM14: Q5 BARS
        bars_acc_ = 0.f;
        for (float& a : note_acc_) a = 0.f;
        for (float& a : shape_acc_) a = 0.f;
        break;
    }
    case Act::TrackSettings: {
        // Hold EDIT + track select n: track n's settings (the SOUND page); SHIFT + CLIP: the selected one.
        if (c == Control::Clip) { edit_ = !edit_; break; }
        const int t = track_bank_ * 8 + idx;
        if (t >= (view_.track_count ? view_.track_count : kBankTracks)) break;
        if (t != selected_) send(Cmd::SelectTrack, t);
        selected_ = t;
        edit_ = true;
        break;
    }
    case Act::LaunchQuantize: {
        const int q = open::kLaunchQuantizeOrder[idx & 7];
        view_.launch_quantize = uint8_t(q);
        view_.mute_quantize = launch_quantize_legacy_view(q);
        send(Cmd::SetLaunchQuantize, 0, 0, 0, q);
        break;
    }
    case Act::ClearMutes: {
        // DELETE + MUTE / SOLO (G5: DELETE + target = clear): every track whose mute / solo is on, or
        // will be at the line, flips off at the launch line (at once when stopped or "none"). The
        // assign row's function stays as it was (11 §4 item 11).
        // One command, so the engine toasts once ("2 mutes clear at bar 17"); the mirrors follow.
        const bool solo = c == Control::Solo;
        const int n = view_.track_count ? view_.track_count : kBankTracks;
        const bool at_once = view_.launch_quantize == 0 || !playing_;
        uint64_t& pend = solo ? pend_solo_ : pend_mute_;
        for (int t = 0; t < n && t < kMaxTracks; ++t) {
            if (!(solo ? solo_target(t) : mute_target(t))) continue;
            const uint64_t bit = 1ull << t;
            const bool now_on = solo ? solo_[t] : mute_[t];
            if (at_once) (solo ? solo_ : mute_)[t] = false;
            if (at_once || !now_on) pend &= ~bit;
            else pend |= bit;
        }
        send(Cmd::ClearMutes, 0, 0, 0, solo ? 1 : 0, at_once ? 0 : -1);
        break;
    }
    case Act::PerformReset:
        // RESET PERFORM (LV30): at the launch line; SHIFT (DELETE + SHIFT + MASTER): now; a second
        // press while it waits cancels it, as STOP ALL. The latches here drop when the engine's
        // view says it happened (on_view, perf_reset_seq).
        if (shift_) {
            send(Cmd::PerformReset, 0, 0, 1, 1);
            view_.perf_reset_pending = 0;
        } else if (view_.perf_reset_pending) {
            send(Cmd::PerformReset, 0, 0, 0, 0);
            view_.perf_reset_pending = 0;
        } else {
            send(Cmd::PerformReset, 0, 0, 0, 1);
            view_.perf_reset_pending = playing_ && view_.launch_quantize > 0 ? 1 : 0;
        }
        break;
    case Act::StopAll:
        // A second press while it waits for the line cancels it: the same "press again before the
        // line" rule as patterns and mutes (11 §4 item 6; D6, as recommended).
        if (view_.stop_all_pending) {
            send(Cmd::StopAll, 0, 0, 0, 0);
            view_.stop_all_pending = 0;
        } else {
            send(Cmd::StopAll, 0, 0, 0, 1);
            view_.stop_all_pending = playing_ ? 1 : 0;
        }
        break;
    case Act::KnobsPick:
        if (idx == 7 && !perform_) {   // Q8: PERFORM; the press's bank step is taken back
            if (knobs_from_[0] >= 0) {
                qlink_bank_ = knobs_from_[0];
                trig_page_ = knobs_from_[1];
                mix_page_ = knobs_from_[2];
                master_bank_ = knobs_from_[3];
                ins_bank_ = knobs_from_[4];
                ret_bank_ = knobs_from_[5];
            }
            perform_ = true;
            touched_ = uint8_t(touched_ | (1u << idx));
            break;
        }
        perform_ = false;
        knobs_pick(idx);   // fx_panel.cpp: the track page's six banks, MASTER's eight, MIXER's six pages
        touched_ = uint8_t(touched_ | (1u << idx));
        break;
    case Act::MicroJog:
        if (held_steps_track_ < 0) break;
        for (int s = 0; s < kTrackSteps; ++s)
            if (held_steps_ & (1ull << s)) send(Cmd::NudgeStepField, held_steps_track_, s, int(StepField::Micro), e.value);
        mark_steps_used();
        break;
    case Act::PatternColour:
        if (held_pattern_ >= 0) {
            const int col = ((view_.pattern_colours[held_pattern_ % kPatternSlots] + e.value) % 16 + 16) % 16;
            view_.pattern_colours[held_pattern_ % kPatternSlots] = uint8_t(col);
            if (held_pattern_ < kPatterns) view_.pattern_colour[held_pattern_] = uint8_t(col);
            send(Cmd::SetPatternColour, 0, 0, 0, held_pattern_, col);
        }
        break;
    case Act::ArpTurn: arp_used_ = true; qlink_turn(b.act, idx, e.value, now); break;
    case Act::KitTurn:   // SQ10: the held pattern's bank's kit, one per two detents
        if (held_pattern_ >= 0) {
            kit_acc_ += float(e.value) * 0.5f;
            const int steps = int(kit_acc_);
            if (!steps) break;
            kit_acc_ -= float(steps);
            send(Cmd::KitSet, 0, 0, 1, pattern_kit_bank(held_pattern_), steps);
        }
        break;
    case Act::FollowTurn:   // LV37: the held pattern's clip on the selected track: Q2 ACTION, Q3 BARS
        if (held_pattern_ >= 0 && (idx == 0 || idx == 1)) {   // idx counts from the row's first control, Q-Link 2
            follow_acc_[idx] += float(e.value) * 0.5f;
            const int steps = int(follow_acc_[idx]);
            if (!steps) break;
            follow_acc_[idx] -= float(steps);
            send(Cmd::FollowSet, selected_, 1, idx, held_pattern_, steps);
        }
        break;
    case Act::SectionTurn:   // SQ7: the held slot's field; MORPH and TEMPO one a detent, the rest one per two
        if (held_slot_ >= 0 && held_slot_ < view_.chain_len && shift_ && (idx == int(SectionField::Morph) || idx == int(SectionField::Energy))) {
            // WM3: SHIFT + MORPH / ENERGY on a held slot: its RAMP (right on, left off)
            if (e.value != 0) send(Cmd::SectionSet, 0, 0, int(SectionField::Ramp), held_slot_, e.value > 0 ? 1 : 0);
            for (auto& p : pads_)
                if (p.active && p.act == Act::SlotHold) p.used = true;
            break;
        }
        if (held_slot_ >= 0 && held_slot_ < view_.chain_len && idx >= 0 && idx < kSectionFields) {
            const bool fine = idx == int(SectionField::Morph) || idx == int(SectionField::Tempo);
            section_acc_[idx] += float(e.value) * (fine ? 1.0f : 0.5f);
            const int steps = int(section_acc_[idx]);
            if (!steps) break;
            section_acc_[idx] -= float(steps);
            send(Cmd::SectionSet, 0, 1, idx, held_slot_, steps);
            for (auto& p : pads_)
                if (p.active && p.act == Act::SlotHold) p.used = true;   // no jump on release
        }
        break;
    case Act::AssignButton:
        assign_btn_ = c;
        assign_btn_t_ = now;
        assign_used_ = false;
        assign_peek_ = Assign(index_in_group(c, Control::Mute));
        break;
    case Act::KnobsNext:
        knobs_held_ = true;
        reset_armed_ = 0;   // the bank changes under a SHIFT + touch: no reset on the lift
        // PERFORM (hold KNOBS + touch Q-Link 8): KNOBS goes back to the page's bank it left.
        knobs_from_[0] = -1;
        if (perform_) { perform_ = false; break; }
        knobs_from_[0] = int8_t(qlink_bank_);
        knobs_from_[1] = int8_t(trig_page_);
        knobs_from_[2] = int8_t(mix_page_);
        knobs_from_[3] = int8_t(master_bank_);
        knobs_from_[4] = int8_t(ins_bank_);
        knobs_from_[5] = int8_t(ret_bank_);
        // With a step held, bank TRIG has a second page (SLIDE ACCENT RAMP) before SOUND.
        if (knob_page() == KnobPage::Trig && trig_page_ == 0) trig_page_ = 1;
        else knobs_step(1);   // fx_panel.cpp: past the last bank, the slot banks (FX4)
        break;
    case Act::KnobsPrev:
        if (perform_) { perform_ = false; break; }   // back to the page's bank it left
        if (knob_page() == KnobPage::Trig && trig_page_ == 1) trig_page_ = 0;
        else knobs_step(-1);
        break;
    case Act::Edit: edit_held_ = true; edit_used_ = false; edit_t_ = now; break;   // toggles on release (G8)
    // modifiers
    case Act::ModShift: shift_ = true; break;
    case Act::ModDelete: del_ = true; break;
    case Act::ModCopy: copy_ = true; copy_src_ = -1; copy_src_track_ = -1; copy_end_ = -1; copy_tr_ = copy_nudge_ = 0; break;
    case Act::ModSelect: select_ = true; break;
    // transport
    case Act::Play:
        if (!playing_) { send(Cmd::Play); playing_ = true; }
        break;
    case Act::PlayFromTop: send(Cmd::PlayFromTop); playing_ = true; break;
    case Act::Stop:
        if (!playing_) panic_latches(now);   // STOP twice: the panic
        send(Cmd::Stop, 0, 0, 0, playing_ ? 0 : 1);
        playing_ = false;
        break;
    case Act::StopReset: panic_latches(now); send(Cmd::Stop, 0, 0, 0, 1); playing_ = false; break;
    case Act::Panic: panic_latches(now); send(Cmd::Panic); break;   // SHIFT + STOP ALL: plays on (LV33)
    case Act::Record:
    case Act::Overdub:
        // REC uses the chosen mode and punches out on the next press. The OVERDUB action can
        // switch a running replace pass into overdub.
        if (recording_ && (b.act == Act::Record || rec_mode_ != 1)) {
            recording_ = false;
            rec_mode_ = 0;
            send(Cmd::RecordArm, 0, 0, 0, 0);
        } else {
            recording_ = true;
            rec_mode_ = b.act == Act::Record && !rec_overdub_ ? 1 : 2;   // the overdub setting (SHIFT + REC)
            send(Cmd::RecordArm, 0, 0, 0, 1, rec_mode_ == 1 ? 1 : 0);
        }
        break;
    case Act::Metronome:
        if (click_page_) { click_page_ = false; break; }   // METRONOME closes its settings page
        metronome_ = !metronome_;
        send(Cmd::Metronome, 0, 0, 0, metronome_);
        break;
    case Act::ClickSettings: {   // SHIFT + TAP TEMPO: the tempo page with the click
        const bool open = !click_page_;
        rec_page_ = arp_page_ = note_page_ = rs_page_ = ed_page_ = mod_page_ = false;
        click_page_ = open;
        for (float& a : click_acc_) a = 0.f;
        break;
    }
    case Act::ScreenStep: press_screen_step(e.value, now); break;
    case Act::Undo: send(Cmd::Undo); break;
    case Act::Redo: send(Cmd::Redo); break;
    case Act::Tap:   // the engine times the taps (one clock for the panel and the screen)
        tap_held_ = true;
        tap_used_ = false;
        send(Cmd::Tap);
        break;
    case Act::MuteQuantize: {
        const int q = (view_.mute_quantize + 1) % 3;
        view_.mute_quantize = uint8_t(q);
        send(Cmd::SetMuteQuantize, 0, 0, 0, q);
        break;
    }
    case Act::CountIn: {   // SHIFT + REC: the record settings page (Q1 quantize, Q2 count-in, Q3 overdub,
                         // Q4 record to, Q5 length)
        const bool open = !rec_page_;
        click_page_ = arp_page_ = note_page_ = rs_page_ = ed_page_ = mod_page_ = false;
        rec_page_ = open;
        for (float& a : rec_acc_) a = 0.f;
        break;
    }
    case Act::ResampleSettings: {   // SHIFT + MASTER: Q1 SOURCE, Q2 LENGTH, Q3 START, Q4 the input's level
        const bool open = !rs_page_;
        click_page_ = rec_page_ = arp_page_ = note_page_ = ed_page_ = mod_page_ = false;
        rs_page_ = open;
        for (float& a : rs_acc_) a = 0.f;
        break;
    }
    case Act::SampleEditSettings: {   // SHIFT + EDIT: SAMPLE EDIT, Q1 EDIT, Q2 AMOUNT, Q3 CHOP BY
        const bool open = !ed_page_;
        click_page_ = rec_page_ = arp_page_ = note_page_ = rs_page_ = mod_page_ = false;
        ed_page_ = open;
        for (float& a : ed_acc_) a = 0.f;
        break;
    }
    case Act::ModSettings: {   // SHIFT + MIXER: the MOD page (41 §5)
        const bool open = !mod_page_;
        click_page_ = rec_page_ = arp_page_ = note_page_ = rs_page_ = ed_page_ = false;
        mod_page_ = open;
        for (float& a : mod_acc_) a = 0.f;
        break;
    }
    case Act::TempoRamp: {   // TAP TEMPO held + jog push: run to RAMP TO over BARS bars; again while it runs: stop
        tap_used_ = true;
        if (view_.tramp_bars_left_x10 > 0) {
            send(Cmd::TempoRamp, 0, 0, 0, 0);
        } else {
            const float to = ramp_to_ >= 30.f ? ramp_to_ : view_.bpm;
            send(Cmd::TempoRamp, 0, 0, 0, ramp_bars_, 0, to);
        }
        break;
    }
    case Act::SampleEditApply:   // zone 1 of the selected track; on a RACK the jog push splits the pad struck last off to a track of its own (55 section 7)
        if (rack_track(selected_)) {
            if ((view_.rack_have >> (rack_pad_ & 15)) & 1u) send(Cmd::RackSplit, selected_, 0, rack_lane_note(), -1);
        } else {
            send(Cmd::SampleEdit, selected_, 0, 0, -1);
        }
        break;
    case Act::SceneCapture:
        send(Cmd::SceneCapture, 0, 0, 0, idx);
        view_.scene_used = uint8_t(view_.scene_used | (1u << idx));
        break;
    case Act::SceneClear: {
        // LAUNCH 4/5 with DELETE held, or DELETE with LAUNCH 4/5 held.
        const int sc = c == Control::Delete ? held_scene_ : idx;
        if (sc < 0 || sc >= kScenes) break;
        send(Cmd::SceneClear, 0, 0, 0, sc);
        view_.scene_used = uint8_t(view_.scene_used & ~(1u << sc));
        if (c == Control::Delete) scene_used_ = true;   // the release must not snap the crossfader
        break;
    }
    case Act::TempoJog: send(Cmd::NudgeTempo, 0, 0, 0, 0, 0, float(e.value) * (shift_ ? 0.1f : 1.f)); break;
    // pads
    case Act::StepPad: case Act::StepClear: case Act::StepCopy: case Act::StepSelect: case Act::SetLength:
    case Act::KeyPad: case Act::StepNote: case Act::MatrixPad: case Act::MatrixClear: case Act::MatrixCopy:
    case Act::PatternQueue: case Act::PatternNow: case Act::PatternClear: case Act::PatternCopy:
    case Act::XyPad: case Act::LevelPad: case Act::MenuPad: case Act::ProjectEarlier: case Act::PatternHold:
    case Act::NavPad: case Act::NavNow: case Act::NavDelete: case Act::RecErase: case Act::SectionCapture:
    case Act::KillPad: case Act::KillLatch: case Act::LoopPad: case Act::PerfPad: case Act::PerfLatch:
    case Act::JamRec: case Act::JamStop: case Act::DrumPad: case Act::SetListAdd: case Act::SetListRemove:
    case Act::Resample: case Act::ResampleDrop: case Act::Throw:
    case Act::InLoop: case Act::InLoopClear: case Act::InLoopExport: case Act::InLoopUndo: case Act::InLoopRedo:
    case Act::InLoopMute:
    case Act::Mutate: case Act::MutateAll: case Act::Gen: case Act::GenAll: case Act::VaryRevert:
    case Act::ClipLaunch:
    case Act::LockPad: case Act::LockClear: case Act::LiveRndPad: case Act::EuclidPad:
    case Act::MuteStatePad: case Act::MuteStateStore: case Act::MuteStateClear:
        hw_vel_ = e.value;   // PAD TEST shows the strike before the curve
        press_pad(b, index_in_group(c, Control::Pad0), pad_velocity(e.value), now);
        break;
    case Act::SetListNext: send(Cmd::SetListNext); break;   // SHIFT + MENU (LV23; again: cancel)
    case Act::BrowsePad: browse_pad(index_in_group(c, Control::Pad0), now); break;   // browse.cpp (14 MR6)
    case Act::FxPick: fx_pick_pad(index_in_group(c, Control::Pad0)); break;
    case Act::FxSave: fx_save(); break;                                        // FX7b
    case Act::FxStep: fx_step(c == Control::Jog ? (e.value < 0 ? -1 : 1) : (idx == 0 ? -1 : 1)); break;   // FX4: the type picker (fx_panel.cpp)
    // track rows
    case Act::TrackSelect: {
        const int t = track_bank_ * 8 + idx;
        if (t >= (view_.track_count ? view_.track_count : kBankTracks)) break;
        send(Cmd::SelectTrack, t);
        selected_ = t;
        held_track_ = t;
        held_track_btn_ = idx;
        track_used_ = false;
        break;
    }
    case Act::TrackClear: {
        const int t = track_bank_ * 8 + idx;
        if (t >= (view_.track_count ? view_.track_count : kBankTracks)) break;
        if (!del_confirm(2, t, -1, now)) break;
        send(Cmd::ClearTrack, t);
        trig_[t] = 0;
        break;
    }
    case Act::TrackCopy: {
        const int t = track_bank_ * 8 + idx;
        if (copy_src_ < 0) copy_src_ = t;
        else if (copy_src_ != t) { send(Cmd::CopyTrack, copy_src_, 0, 0, t); trig_[t] = trig_[copy_src_]; }
        break;
    }
    case Act::TrackSide: {   // LV38: hold ASSIGN A / B (a scene button) + a track button
        const int t = track_bank_ * 8 + idx;
        if (t >= (view_.track_count ? view_.track_count : kBankTracks) || held_scene_ < 0) break;
        scene_used_ = true;   // the scene button's release must not recall the scene
        send(Cmd::XfSide, t, 0, 0, held_scene_ == 0 ? kXfA : kXfB, 1);
        break;
    }
    case Act::SoloCueMode:   // LV22: SHIFT + SOLO
        send(Cmd::SoloCue, 0, 0, 0, 2);
        break;
    case Act::TrackAssign: {
        const int t = track_bank_ * 8 + idx;
        if (t >= (view_.track_count ? view_.track_count : kBankTracks)) break;
        if (assign_peek_ == Assign::Solo && view_.version >= 53 && view_.solo_cue) {   // LV22: SOLO is the cue
            send(Cmd::Cue, t, 0, 0, 2);
            break;
        }
        switch (assign_peek_) {
        case Assign::Mute: case Assign::Solo: assign_flip(t); break;
        case Assign::RecArm:
            // Explicit arming moves a fixed destination too. Ordinary Track Select
            // leaves it pinned; FOLLOW remains FOLLOW.
            send(Cmd::SelectTrack, t);
            selected_ = t;
            if (view_.rec_to) {
                send(Cmd::SetRecordTo, 0, 0, 0, t);
                view_.rec_to = uint8_t(t + 1);
            }
            view_.rec_track = uint8_t(t);
            break;
        case Assign::ClipStop: clipstop_[t] = !clipstop_[t]; send(Cmd::ClipStop, t, 0, 0, clipstop_[t]); break;
        }
        break;
    }
    // launch column
    case Act::StepPage:   // LAUNCH 1 / 2: steps 1-32 / 33-64 (SQ3); held + step: the length on that page
        held_launch_ = uint8_t(held_launch_ | (1u << idx));
        step_page_ = idx;
        if (peek_ == Mode::Matrix) step_window_ = idx * 4;   // MATRIX: that page's first 8 steps
        length_hold_ = true;
        break;
    case Act::Fill:
        held_launch_ = uint8_t(held_launch_ | (1u << 2));
        if (!fill_latched_) send(Cmd::Fill, 0, 0, 0, 1);
        break;
    case Act::FillLatch:
        fill_latched_ = !fill_latched_;
        send(Cmd::Fill, 0, 0, 0, fill_latched_);
        break;
    case Act::Scene:
        held_launch_ = uint8_t(held_launch_ | (1u << (3 + idx)));
        held_scene_ = idx;
        scene_used_ = false;
        scene_t_ = now;
        break;
    // Note repeat and the fuller beat repeat (the STRATA port, engine/rolls.cpp)
    case Act::NoteRepeat:
        held_launch_ = uint8_t(held_launch_ | 1u);
        roll_down_ = true;
        roll_used_ = false;
        roll_t_ = now;
        break;
    case Act::RollRate: send(Cmd::RepeatRate, 0, 0, 1, shift_ ? -1 : 1); break;
    case Act::RepeatWalk: {
        if (repeat_n_ == 0) break;
        const int top = repeat_stack_[repeat_n_ - 1];
        const int v = repeat_val_[top];
        int i = 0;
        while (i < 7 && kRepeatDivs[i] != (v & 0x7F)) ++i;
        i += c == Control::Right ? 1 : (c == Control::Left ? -1 : 0);
        i = i < 0 ? 0 : (i > 7 ? 7 : i);
        repeat_val_[top] = uint8_t(kRepeatDivs[i] | (v & 0x80));
        send(Cmd::BeatRepeat, 0, 0, 0, kRepeatDivs[i], v >> 7);
        break;
    }
    // The PERFORM bank and 8 scenes (the STRATA port)
    case Act::MacroAuto:   // WM13: then the PERFORM bank, to play them
        send(Cmd::MacroAuto);
        perform_ = true;
        break;
    case Act::MacroLearn:
        if (view_.xy_learning || (peek_ == Mode::XyFx && view_.xy_slot)) {
            send(Cmd::XyLayout, 0, 0, 1, (view_.xy_learning + 1) % 3);
            break;
        }
        if (view_.macro_learn >= 0) {
            send(Cmd::MacroLearn, 0, 0, 0, 0);   // done: the turns go back, the macro keeps them
            view_.macro_learn = -1;
        } else {
            send(Cmd::MacroLearn, 0, 0, 0, 1, perform_macro_);
            view_.macro_learn = int8_t(perform_macro_);
            perform_ = false;                    // the Q-Links address parameters again
        }
        break;
    case Act::MacroClear: {
        // DELETE + touch: the knob's recorded moves (LV34). PERFORM: the macro's lane when it has
        // one, else the macro's targets (the first press keeps the targets: a second clears them).
        touched_ = uint8_t(touched_ | (1u << idx));
        if (learn_touch(idx, true)) break;   // MIDI LEARN: DELETE + touch takes the knob's controller away
        const KnobPage pg = knob_page();
        const int lane = qlink_lane(idx);
        if (pg == KnobPage::Perform) {
            perform_macro_ = idx;   // cleared, then usually learnt again: SHIFT + KNOBS
            if ((view_.motion_lanes >> lane) & 1u) {
                view_.motion_lanes &= ~(1u << lane);
                send(Cmd::ClearMotion, 0, 0, 0, lane);
            } else {
                send(Cmd::MacroClear, 0, 0, 0, idx);
            }
        } else if (pg == KnobPage::Master) {
            if (lane >= 0) send(Cmd::ClearMotion, 0, 0, 0, lane);
        } else if (pg == KnobPage::Track && !held_steps_ && held_track_ < 0) {
            send(Cmd::ClearLocks, selected_, 0, qlink_bank_ * 8 + idx);
        } else if (pg == KnobPage::FxSlot && !held_steps_ && held_track_ < 0 && fx_lock_addr(idx) >= 0) {
            send(Cmd::ClearLocks, selected_, 0, fx_lock_addr(idx));   // FX4b: every lock on that insert knob
        }
        break;
    }
    case Act::Capture: send(Cmd::CapturePlayed, selected_, 0, 0); break;   // COPY + REC (WM11)
    // SQ17: the whole track, one step grid at full strength; HUMANIZE +-6 ticks and +-10 velocity (core/quantize.hpp)
    case Act::Quantize: send(Cmd::Quantize, selected_, 0, 0, 0, 100); break;
    case Act::Humanize: send(Cmd::Humanize, selected_, 0, 0, 6, 10); break;
    case Act::ClearMoves: {   // DELETE + REC
        const KnobPage pg = knob_page();
        if (pg == KnobPage::Master || pg == KnobPage::Perform) send(Cmd::ClearMotion, 0, 0, 0, -1);
        else send(Cmd::ClearLocks, selected_, 0, -1);
        break;
    }
    case Act::ScenePick:
        if (held_scene_ < 0) break;
        scene_used_ = true;   // the scene button's release must not recall it
        send(Cmd::ScenePick, 0, 0, shift_ ? 1 : 0, held_scene_, idx);
        break;
    case Act::Repeat:
    case Act::RepeatPitch: {   // SHIFT: pitched down an octave (STRATA's FUNC)
        held_launch_ = uint8_t(held_launch_ | (1u << (5 + idx)));
        repeat_val_[idx] = uint8_t(kRepeatRates[idx] | (b.act == Act::RepeatPitch ? 0x80 : 0));
        int k = 0;   // to the top of the stack (a second press without a release: no duplicate)
        for (int i = 0; i < repeat_n_; ++i)
            if (repeat_stack_[i] != idx) repeat_stack_[k++] = repeat_stack_[i];
        repeat_n_ = k;
        if (repeat_n_ < 3) repeat_stack_[repeat_n_++] = uint8_t(idx);
        send(Cmd::BeatRepeat, 0, 0, 0, repeat_val_[idx] & 0x7F, repeat_val_[idx] >> 7);
        send_repeat_pressure();   // a pad already squeezed sets the level at once
        break;
    }
    // navigation
    case Act::Arrow:
    case Act::ArrowJump: {
        const bool jump = b.act == Act::ArrowJump;
        if (!jump && peek_ == Mode::XyFx && (c == Control::Left || c == Control::Right)) {
            xy_latched_ = false;
            send(Cmd::XyLayout, 0, 0, 0, (view_.xy_slot + (c == Control::Left ? 3 : 1)) % 4);
            break;
        }
        const int last = banks() - 1;
        auto bank_to = [&](int nb, bool add_at_end) {
            if (nb > last && add_at_end) {
                if (view_.track_count + kBankTracks <= kMaxTracks) { send(Cmd::AddBank); pending_bank_ = last + 1; }
                return;
            }
            track_bank_ = nb < 0 ? 0 : nb > last ? last : nb;
        };
        if (peek_ == Mode::Navigate && (c == Control::Up || c == Control::Down)) {
            chain_scroll_ = c == Control::Down ? 32 : 0;   // slots 1-32 / 33-64 on rows 1-4
            break;
        }
        constexpr int kNavBanks = kPatternSlots / 16;
        // The bank of 16 patterns: NAVIGATE's rows 5-6 (LEFT / RIGHT) and CLIP's columns 1-2 (UP /
        // DOWN; LV28) show the same one.
        const bool nav_bank_move = (peek_ == Mode::Navigate && (c == Control::Left || c == Control::Right)) ||
                                   (peek_ == Mode::Clip && (c == Control::Up || c == Control::Down));
        if (nav_bank_move) {
            const int last = kNavBanks - 1;
            if (c == Control::Left || c == Control::Up) nav_bank_ = jump ? 0 : (nav_bank_ > 0 ? nav_bank_ - 1 : 0);
            else nav_bank_ = jump ? last : (nav_bank_ < last ? nav_bank_ + 1 : last);
            break;
        }
        if (peek_ == Mode::Matrix) {
            constexpr int last = kTrackSteps / 8 - 1;   // windows of 8 steps: 1-8 .. 57-64
            if (c == Control::Left) step_window_ = jump ? 0 : (step_window_ > 0 ? step_window_ - 1 : 0);
            if (c == Control::Right) step_window_ = jump ? last : (step_window_ < last ? step_window_ + 1 : last);
            if (c == Control::Up) bank_to(jump ? 0 : track_bank_ - 1, false);
            if (c == Control::Down) bank_to(jump ? (track_bank_ == last ? last + 1 : last) : track_bank_ + 1, jump);
        } else {
            if (c == Control::Left) bank_to(jump ? 0 : track_bank_ - 1, false);
            if (c == Control::Right) bank_to(jump ? (track_bank_ == last ? last + 1 : last) : track_bank_ + 1, jump);
            // UP / DOWN: the keys' octave (SHIFT: root), only where keys are on the pads. In MIXER,
            // MASTER, XYFX and MENU they would move the octave unseen.
            const bool keys = peek_ == Mode::StepSeq || (peek_ == Mode::Note && key_layout() != 1) || xpm_preview();
            if (keys && !jump && xpm_kind() == 1 && (c == Control::Up || c == Control::Down)) {
                xpm_page_ = c == Control::Up && xpm_upper() ? 1 : 0;
                break;
            }
            if ((c == Control::Up || c == Control::Down) && keys) {
                const int d = c == Control::Up ? 1 : -1;
                if (jump) { root_ = (root_ + 12 + d) % 12; key_set(); }   // SHIFT + up/down: root (the project's key)
                else octave_ = octave_ + d < 0 ? 0 : octave_ + d > 8 ? 8 : octave_ + d;
            }
        }
        break;
    }
    case Act::JogTurn: {
        if (peek_ == Mode::Menu) { menu_jog(e.value); break; }   // the project list
        if (jog_focus(now)) {   // UI19: the value the screen was touched on, turned as its Q-Link is
            ControlEvent q = e;
            q.control = qlink(jog_q_);
            Mod mods[int(Mod::kCount)];
            const int nm = collect_mods(mods);
            if (const Binding* nb = lookup(q.control, Trig::Turn, peek_, mods, nm)) {
                jog_t_ = now;   // turning keeps the focus
                dispatch(*nb, q, now);
                break;
            }
        }
        const int n = view_.track_count ? view_.track_count : kBankTracks;
        int s = selected_ + (e.value > 0 ? 1 : -1);
        s = s < 0 ? 0 : s >= n ? n - 1 : s;
        if (s != selected_) {
            send(Cmd::SelectTrack, s);
            selected_ = s;
            track_bank_ = s / kBankTracks;
        }
        break;
    }
    case Act::JogPush:
        if (peek_ == Mode::Menu) menu_push(now);
        else if (view_.vary_kind != 0) send(Cmd::VaryEnd, 0, 0, 0, 1);   // KEEP the MUTATE / GEN candidate (20)
        else if (jog_focus(now)) jog_q_ = -1;   // UI19: enter: the value is set, the jog selects tracks again
        break;
    // presets (13 §5): the selected track's
    case Act::PresetStep: send(Cmd::PresetStep, selected_, 0, shift_ ? 1 : 0, idx == 0 ? -1 : 1); break;
    case Act::PresetBrowse:
        browse_ = true;
        browse_tab_ = bpads::kNoTab;   // the pads open on the track's machine's category
        send(Cmd::PresetBrowse, selected_, 0, 0, 1);
        smp_open();   // a sample machine opens on its samples (WM8, browse_samples.cpp)
        break;
    case Act::BrowseBack: case Act::BrowseIn:
        if (view_.xp_filter) break;   // never navigate the folder behind EXPANSIONS
        if (!smp_track()) {   // not a sample machine: LEFT / RIGHT keep their arrow meaning
            const Mod none[1] = {Mod::None};
            if (const Binding* nb = lookup(c, Trig::Press, peek_, none, 1)) dispatch(*nb, e, now);
            break;
        }
        if (b.act == Act::BrowseBack) smp_back();
        else smp_in();
        break;
    case Act::PresetJog: {
        if (view_.xp_filter || samples_level()) { smp_jog(e.value); break; }   // the SAMPLES level: files (WM8)
        const int n = e.value < 0 ? (e.value < -4 ? 4 : -e.value) : (e.value > 4 ? 4 : e.value);
        // step 1: the browser's jog; while the track is heard it only moves the cursor (LV27)
        for (int k = 0; k < n; ++k) send(Cmd::PresetStep, selected_, 1, shift_ ? 1 : 0, e.value < 0 ? -1 : 1);
        break;
    }
    case Act::PresetKeep:
        if (view_.xp_filter || samples_level()) { smp_push(c); break; }   // the SAMPLES level: open, assign (WM8)
        // SHIFT + jog push: the preset under the cursor starred or not (FAV, 14 §7); the browse stays.
        if (shift_ && c == Control::JogPush) {
            const int cur = view_.preset_cursor >= 0 ? view_.preset_cursor : view_.preset_current;
            if (cur >= 0 && cur < view_.preset_count && view_.preset_track == selected_)
                send(Cmd::FavPreset, selected_, 0, 0, cur, int(view_.preset_gen));
            break;
        }
        // Jog push: the cursor's preset now (on the loaded one already: keep). LOAD: that, then keep.
        send(Cmd::PresetBrowse, selected_, 0, 0, 2);
        if (c == Control::Load) { browse_ = false; send(Cmd::PresetBrowse, selected_, 0, 0, 0); }
        break;
    case Act::PresetCancel:
        if (samples_level()) smp_stop();   // what was heard stops with the browser
        browse_ = false;
        send(Cmd::PresetBrowse, selected_, 0, 0, -1);
        break;
    case Act::PresetSave: send(Cmd::PresetSave, selected_, 0, 0, 1); break;
    case Act::ProjectSave: send(Cmd::ProjectSave); break;
    case Act::ProjectSaveAs: send(Cmd::ProjectSaveAs, 0, 0, 0, 1); break;
    case Act::Crossfade: send(Cmd::Crossfader, 0, 0, 0, 0, 1, float(e.value) / 127.f); break;   // b = 1: picks up (D3)
    // Q-Links
    case Act::QlinkTurn: case Act::LockTurn: case Act::TrackTurn: case Act::SceneTurn: case Act::NoteSetTurn:
    case Act::TempoTurn: case Act::VaryTurn: case Act::PerfShapeTurn:
        qlink_turn(b.act, idx, e.value, now);
        break;
    case Act::QlinkTouch:
        touched_ = uint8_t(touched_ | (1u << idx));
        if (knob_page() == KnobPage::Settings) { settings_touch(idx); break; }   // shows the row (G9)
        if (learn_touch(idx, false)) break;   // MIDI LEARN: the touch names the knob (learn.cpp)
        if (groups_bank() && idx >= kGroupBuses && view_.version >= 47) {   // FX11: a touch mutes the group
            send(Cmd::GroupSet, idx - kGroupBuses, 0, kGrpMute, 2);
            break;
        }
        // Recording: a held MASTER or PERFORM Q-Link records its lane until let go (LV34).
        if (recording_ && playing_ && qlink_lane(idx) >= 0) {
            touch_lane_[idx] = int8_t(qlink_lane(idx));
            send(Cmd::LaneTouch, 0, 0, 0, touch_lane_[idx], 1);
        }
        if (knob_page() == KnobPage::Perform) { perform_macro_ = idx; break; }
        // Recording: a touched Q-Link records its moves as locks (motion), until let go.
        if (recording_ && playing_ && knob_page() == KnobPage::Track && !held_steps_ && held_track_ < 0 &&
            key_track() == selected_) {   // motion records into the Record To track only
            touch_param_[idx] = int8_t(qlink_bank_ * 8 + idx);
            send(Cmd::MotionTouch, selected_, 0, touch_param_[idx], 1);
        }
        if (recording_ && playing_ && knob_page() == KnobPage::FxSlot && !held_steps_ && held_track_ < 0 &&
            key_track() == selected_ && fx_lock_addr(idx) >= 0) {   // FX4b: an insert's knob records as locks too
            touch_param_[idx] = int8_t(fx_lock_addr(idx));
            send(Cmd::MotionTouch, selected_, 0, touch_param_[idx], 1);
        }
        break;
    case Act::QlinkReset: {
        touched_ = uint8_t(touched_ | (1u << idx));
        if (knob_page() == KnobPage::Settings) { settings_touch(idx); break; }   // nothing to reset (23)
        if (learn_touch(idx, false)) break;   // MIDI LEARN: SHIFT + touch names the knob too, no reset
        // Recording: SHIFT + touch erases that knob's locks as the playhead passes, until let go.
        if (recording_ && playing_ && knob_page() == KnobPage::Track && !held_steps_ && held_track_ < 0 &&
            key_track() == selected_) {   // motion records into the Record To track only
            touch_param_[idx] = int8_t(qlink_bank_ * 8 + idx);
            send(Cmd::MotionTouch, selected_, 0, touch_param_[idx], 2);
            break;
        }
        if (recording_ && playing_ && knob_page() == KnobPage::FxSlot && !held_steps_ && held_track_ < 0 &&
            key_track() == selected_ && fx_lock_addr(idx) >= 0) {   // FX4b: SHIFT + touch erases an insert knob's locks
            touch_param_[idx] = int8_t(fx_lock_addr(idx));
            send(Cmd::MotionTouch, selected_, 0, touch_param_[idx], 2);
            break;
        }
        // D4 (11 §4 item 8): SHIFT + touch returns a parameter to the project as last saved or
        // loaded. It acts when the knob is let go without a turn: SHIFT + touch + turn is the fine
        // turn (G10), and every turn begins with a touch. Held steps are taken now, so their
        // release does not toggle them.
        reset_armed_ = uint8_t(reset_armed_ | (1u << idx));
        reset_on_steps_ = uint8_t(held_steps_ ? reset_on_steps_ | (1u << idx) : reset_on_steps_ & ~(1u << idx));
        if (held_steps_) {
            for (auto& p : pads_)
                if (p.active) p.used = true;
            for (auto& p : screen_)
                if (p.active) p.used = true;
        }
        break;
    }
    default: break;
    }
}

// SHIFT + touch, let go without a turn (D4): the knob's value as saved, on the page it showed.
void StepMap::qlink_restore(int idx) {
    if (knob_page() == KnobPage::PerfFx) {   // the held effect's DEPTH all of it, TIME AUTO
        if (idx < 2) send(Cmd::PerfShape, 0, 0, idx, held_perf_, 1);
        return;
    }
    if (knob_page() == KnobPage::FxSlot) {   // FX4b: an insert's parameter back to the saved value; held steps: no lock
        const int addr = fx_lock_addr(idx);
        if (addr < 0) return;
        if (held_steps_) {
            for (int s = 0; s < kTrackSteps; ++s)
                if (held_steps_ & (1ull << s)) send(Cmd::ClearLock, held_steps_track_, s, addr);
            for (auto& p : pads_)
                if (p.active) p.used = true;
            for (auto& p : screen_)
                if (p.active) p.used = true;
        } else {
            send(Cmd::RestoreParam, held_track_ >= 0 ? held_track_ : selected_, 0, addr);
        }
        return;
    }
    if (knob_page() == KnobPage::Perform) {   // a macro: back to rest (every target live)
        perform_macro_ = idx;
        send(Cmd::MacroSet, 0, 0, 0, idx, 0, 0.f);
        return;
    }
    if (knob_page() == KnobPage::Mixer) {   // level, pan, send A / B as saved
        const int t = held_track_ >= 0 ? held_track_ : track_bank_ * 8 + idx;
        if (t >= (view_.track_count ? view_.track_count : kBankTracks)) return;
        int param = kParamVolume;
        switch (mix_page()) {
        case MixPage::Level: param = kParamVolume; break;
        case MixPage::Pan: param = kParamPan; break;
        case MixPage::SendA: param = kParamDelay; break;
        case MixPage::SendB: param = kParamReverb; break;
        case MixPage::SendC: param = kParamChorus; break;
        case MixPage::SendD: return;   // FX4: SEND D is a slot byte, not a saved parameter
        case MixPage::Group: case MixPage::Choke: return;   // FX11, SN11: routing, not a saved parameter
        }
        send(Cmd::RestoreParam, t, 0, param);
        return;
    }
    if (knob_page() == KnobPage::Master) {   // WM7: the knob's parameter, as saved
        const MasterSlot ms = master_knob(master_bank_, idx);
        switch (ms.kind) {
        case MasterKnob::Master: send(Cmd::RestoreMaster, 0, 0, ms.id, 0); break;
        case MasterKnob::Master2: send(Cmd::RestoreMaster, 0, 0, ms.id, 1); break;
        case MasterKnob::LoopMix: send(Cmd::PerfLooper, 0, 0, 0, 0, 127); break;   // the loop alone
        case MasterKnob::Glide: send(Cmd::PerfGlide, 0, 0, 0, 2); break;            // 1 BEAT, the default
        case MasterKnob::Energy: send(Cmd::Energy, 0, 0, 0, 2); break;              // rest
        case MasterKnob::Transpose: send(Cmd::Transpose, 0, 0, 0, 2); break;        // 0
        case MasterKnob::None: break;
        }
        return;
    }
    if (knob_page() == KnobPage::Tempo && idx == 3) { send(Cmd::VariSpeed, 0, 0, 0, 2); return; }   // VARISPEED back to 0
    if (knob_page() == KnobPage::Tempo && idx == 1) { ramp_to_ = 0.f; return; }                    // RAMP TO: the tempo now
    if (knob_page() == KnobPage::Tempo && (idx == 4 || idx == 5)) { send(Cmd::SetMeter, 0, 0, 0, kMeterNumDefault, kMeterDenDefault); return; }   // METER back to 4/4
    if ((knob_page() == KnobPage::Tempo && idx == 0) || (knob_page() == KnobPage::Click && idx == 4)) {
        send(Cmd::RestoreTempo);   // the tempo knob (TAP TEMPO held: Q1; the tempo page: Q5)
        return;
    }
    if (knob_page() == KnobPage::Trig) {   // the field back to a plain trig's
        const StepField f = kTrigPage[trig_page_ & 1][idx];
        int def = -1;
        switch (f) {
        case StepField::Micro: case StepField::Cond: case StepField::RetrigRate: case StepField::RetrigCount:
        case StepField::RetrigRamp: case StepField::Slide: case StepField::Accent:
        case StepField::LockRnd: case StepField::LockGlide: def = 0; break;
        case StepField::Prob: def = 100; break;
        default: break;
        }
        if (def < 0) return;
        for (int s = 0; s < kTrackSteps; ++s)
            if (held_steps_ & (1ull << s)) send(Cmd::SetStepField, held_steps_track_, s, int(f), def);
        mark_steps_used();
        return;
    }
    if (knob_page() != KnobPage::Track) return;
    const int param = qlink_bank_ * 8 + idx;
    if (held_steps_) {
        for (int s = 0; s < kTrackSteps; ++s)
            if (held_steps_ & (1ull << s)) send(Cmd::ClearLock, held_steps_track_, s, param);
        for (auto& p : pads_)
            if (p.active) p.used = true;
        for (auto& p : screen_)
            if (p.active) p.used = true;
    } else {
        send(Cmd::RestoreParam, held_track_ >= 0 ? held_track_ : selected_, 0, param);
    }
}

void StepMap::mix_nudge(int t, float d) {
    switch (mix_page()) {
    case MixPage::Level: send(Cmd::NudgeLevel, t, 0, 0, 0, 0, d); break;
    case MixPage::Pan: send(Cmd::NudgePan, t, 0, 0, 0, 0, d); break;
    case MixPage::SendA: send(Cmd::NudgeSend, t, 0, 0, 0, 0, d); break;
    case MixPage::SendB: send(Cmd::NudgeSend, t, 0, 0, 1, 0, d); break;
    case MixPage::SendC: send(Cmd::NudgeSend, t, 0, 0, 2, 0, d); break;
    case MixPage::SendD: send(Cmd::FxSet, t, 0, kFxTgtSendD, d < 0.f ? -1 : 1, 2, d); break;
    case MixPage::Group: case MixPage::Choke: break;   // FX11, SN11: a choice, turned a group per two detents (qlink_turn)
    }
}

// A MUTE or SOLO row press flips the track's target state. The project's launch quantization
// (SHIFT + track select) decides when it lands; "none" is at once. A second press before the grid
// line cancels the pending flip.
// DELETE on more than one object asks twice (08 §3; 11 §4 item 2, D2 as recommended): the first
// press arms the target (its pad or LED flashes fast), a second press of the same target within
// kArmS, DELETE still held, clears it. Steps stay one press.
bool StepMap::del_confirm(int kind, int idx, int pad, uint64_t now) {
    if (del_armed_live(now) && del_armed_ == kind && del_armed_idx_ == idx) {
        del_armed_ = 0;
        return true;
    }
    del_armed_ = kind;
    del_armed_idx_ = idx;
    del_armed_pad_ = pad;
    del_armed_t_ = now;
    return false;
}

void StepMap::assign_flip(int t) { assign_flip(t, assign_peek_ == Assign::Solo); }

void StepMap::assign_flip(int t, bool solo) {
    const int grid = view_.launch_quantize;
    const bool now_on = solo ? solo_[t] : mute_[t];
    const bool target = !(solo ? solo_target(t) : mute_target(t));
    uint64_t& pend = solo ? pend_solo_ : pend_mute_;
    const uint64_t bit = 1ull << t;
    if (grid == 0 || !playing_) {
        (solo ? solo_ : mute_)[t] = target;
        pend &= ~bit;
        send(solo ? Cmd::SetSolo : Cmd::SetMute, t, 0, 0, target);
        return;
    }
    send(solo ? Cmd::QueueSolo : Cmd::QueueMute, t, 0, 0, target, -1);   // -1: on the project's grid
    if (target == now_on) pend &= ~bit;
    else pend |= bit;
}

void StepMap::qlink_turn(Act a, int k, int detents, uint64_t now) {
    if (a == Act::QlinkTurn && peek_ == Mode::Menu && menu_page_ == 4 && k == 0) {
        menu_set_ending(detents);
        return;
    }
    knob_last_turn_[k] = now;
    const float d = knob_accel_[k].delta(detents, now, shift_);
    const KnobPage page = knob_page();
    const int param = qlink_bank_ * 8 + k;
    if (page == KnobPage::Settings) { settings_turn(k, detents, now); return; }   // settings_page.cpp
    if (page == KnobPage::Arp) { arp_turn(k, detents, d); return; }
    if (page == KnobPage::Seq) { seq_turn(k, detents); return; }   // extras_panel.cpp
    if (page == KnobPage::Mod) { mod_turn(k, detents); return; }
    if (page == KnobPage::Gen) { gen_turn(k, detents, d); return; }   // gen_panel.cpp
    if (page == KnobPage::Vary) {   // 20: a MUTATE / GEN pad held
        for (auto& p : pads_)
            if (p.active && (p.act == Act::Mutate || p.act == Act::MutateAll || p.act == Act::Gen || p.act == Act::GenAll))
                p.used = true;
        if (k == 0) {   // AMOUNT / DENSITY in %, a point a detent, faster with the turn's speed
            int pct = int(d * 100.f + (d < 0.f ? -0.5f : 0.5f));
            if (pct == 0) pct = detents > 0 ? 1 : -1;
            send(Cmd::VarySet, 0, 0, held_vary_ == 2 ? 2 : 0, pct, 1);
        } else if (k == 1 && held_vary_ == 1) {   // EVOLVE: OFF, ORBIT, DRIFT 1-8 bars, two detents a value
            evolve_acc_ += float(detents) * 0.5f;
            const int steps = int(evolve_acc_);
            if (!steps) return;
            evolve_acc_ -= float(steps);
            send(Cmd::VarySet, 0, 0, 1, steps, 1);
        } else if (k == 2 && held_vary_ == 1) {   // the kind the next press makes (MIX, ROTATE ...)
            kind_acc_ += float(detents) * 0.5f;
            const int steps = int(kind_acc_);
            if (!steps) return;
            kind_acc_ -= float(steps);
            mutate_kind_ = std::clamp(mutate_kind_ + steps, 0, kMutateKinds - 1);
        }
        return;
    }
    if (page == KnobPage::PerfFx) {   // an effect pad held: Q1 DEPTH, Q2 TIME of that effect
        for (auto& p : pads_)
            if (p.active && (p.act == Act::PerfPad || p.act == Act::PerfLatch) && p.note == held_perf_) p.used = true;
        if (k == 0) {
            send(Cmd::PerfShape, 0, 0, 0, held_perf_, 0, d);
        } else if (k == 1) {
            perf_time_acc_ += float(detents) * 0.5f;
            const int steps = int(perf_time_acc_);
            if (!steps) return;
            perf_time_acc_ -= float(steps);
            send(Cmd::PerfShape, 0, 0, 1, held_perf_, 0, float(steps));
        }
        return;
    }
    if (page == KnobPage::Perform) {   // a macro's knob (engine/perform_bank.cpp)
        perform_macro_ = k;
        send(Cmd::MacroSet, 0, 0, 0, k, 1, d);
        return;
    }
    if (page == KnobPage::FxSlot) {   // FX4 (fx_panel.cpp); FX4b: an insert's parameter takes locks and scene values
        const int addr = fx_lock_addr(k);
        if (a == Act::LockTurn && addr >= 0 && held_steps_track_ >= 0) {
            for (int s = 0; s < kTrackSteps; ++s)
                if (held_steps_ & (1ull << s)) send(Cmd::NudgeLock, held_steps_track_, s, addr, detents, 0, d);
            for (auto& p : pads_)
                if (p.active) p.used = true;
            for (auto& p : screen_)
                if (p.active) p.used = true;
            return;
        }
        if (a == Act::SceneTurn && addr >= 0) {
            scene_used_ = true;
            send(Cmd::SceneEditParam, selected_, 0, addr, held_scene_, detents, d);
            return;
        }
        if (a == Act::LockTurn || a == Act::SceneTurn) return;   // a slot's TYPE, a return or a master slot: nothing to lock
        fx_turn(k, detents, d);
        return;
    }
    if (page == KnobPage::NoteSettings && a == Act::QlinkTurn) a = Act::NoteSetTurn;   // latched (SHIFT + NOTE)
    if (page == KnobPage::Trig && (a == Act::LockTurn || a == Act::QlinkTurn)) { step_field_turn(k, detents, d); return; }
    switch (a) {
    case Act::LockTurn:
        if (page == KnobPage::Track && held_steps_track_ >= 0) {
            for (int s = 0; s < kTrackSteps; ++s)
                if (held_steps_ & (1ull << s)) send(Cmd::NudgeLock, held_steps_track_, s, param, 0, 0, d);
            for (auto& p : pads_)
                if (p.active) p.used = true;
            for (auto& p : screen_)
                if (p.active) p.used = true;
            return;
        }
        break;
    case Act::TrackTurn:
        track_used_ = true;
        if (page == KnobPage::Track) { send(Cmd::NudgeParam, held_track_, 0, param, 0, 0, d); return; }
        if (page == KnobPage::Mixer) break;   // the strip under the knob moves, as the screen shows (a held track moved the held one for every knob; the 2026-12-15 audit)
        break;
    case Act::SceneTurn:
        scene_used_ = true;
        send(Cmd::SceneEditParam, selected_, 0, param, held_scene_, 0, d);
        return;
    case Act::NoteSetTurn: {
        if (k == 4 && bars_page_ && note_page_) {   // WM14: the selected track's BARS (1 2 4 8 16)
            bars_acc_ += float(detents) * 0.5f;      // two detents a choice, as SPEED
            const int steps = int(bars_acc_);
            if (!steps) return;
            bars_acc_ -= float(steps);
            send(Cmd::SetTrackBars, selected_, 0, 0, steps, 1);
            return;
        }
        if (k == 4) {   // pressure amount of the selected track, -100..+100 % of CUTOFF's range
            float& a = press_amt_[selected_];
            a = a + d < -1.f ? -1.f : a + d > 1.f ? 1.f : a + d;
            send(Cmd::SetPressureAmount, selected_, 0, 0, 0, 0, a);
            return;
        }
        if (k == 5 || k == 6) {   // SQ4: the selected track's SPEED (1/4X .. 2X) and PLAY mode, this pattern
            float& a = shape_acc_[k - 5];
            a += float(detents) * 0.5f;                 // two detents a value, as scale and root
            const int steps = int(a);
            if (!steps) return;
            a -= float(steps);
            send(k == 5 ? Cmd::SetTrackSpeed : Cmd::SetPlayMode, selected_, 0, 0, steps, 1);
            return;
        }
        if (k == 7) {   // LV31: LAYOUT, KEYS / DRUMS / CHORDS (WM2; NOTE's pads), one value per two detents
            layout_acc_ += float(detents) * 0.5f;
            const int steps = int(layout_acc_);
            if (!steps) return;
            layout_acc_ -= float(steps);
            const int l = note_layout_ + steps < 0 ? 0 : note_layout_ + steps >= kLayoutCount ? kLayoutCount - 1 : note_layout_ + steps;
            if (l != note_layout_ && !any_pad_held()) note_layout_ = l;   // pads keep their meaning while held
            return;
        }
        if (k > 3) return;
        note_acc_[k] += float(detents) * 0.5f;          // two detents per scale, root or octave step
        const int steps = int(note_acc_[k]);
        if (!steps) return;
        note_acc_[k] -= float(steps);
        if (k == 0) scale_ = ((scale_ + steps) % kScaleCount + kScaleCount) % kScaleCount;
        if (k == 1) root_ = ((root_ + steps) % 12 + 12) % 12;
        if (k <= 1) key_set();   // WM1: SCALE and ROOT are the project's key
        if (k == 2) octave_ = octave_ + steps < 0 ? 0 : octave_ + steps > 8 ? 8 : octave_ + steps;
        if (k == 3) {
            int i = 0;
            while (i < kVelChoiceCount - 1 && kVelChoices[i] != vel_fixed_) ++i;
            i = i + steps < 0 ? 0 : i + steps >= kVelChoiceCount ? kVelChoiceCount - 1 : i + steps;
            vel_fixed_ = kVelChoices[i];
        }
        return;
    }
    case Act::TempoTurn:
        if (k == 0) send(Cmd::NudgeTempo, 0, 0, 0, 0, 0, d * 128.f);   // 1 BPM per detent at rest, 0.1 fine
        else tempo_turn(k, detents, d);   // Q2 RAMP TO, Q3 BARS, Q4 VARISPEED, Q5 / Q6 METER
        return;
    default: break;
    }
    // QlinkTurn, and the fallbacks above
    switch (page) {
    case KnobPage::Track: send(Cmd::NudgeParam, selected_, 0, param, 0, 0, d); break;
    case KnobPage::Mixer: {
        const int t = track_bank_ * 8 + k;
        if (t >= (view_.track_count ? view_.track_count : kBankTracks)) break;
        if (mix_page() == MixPage::Group) {   // FX11: a group per two detents, as TYPE is
            group_acc_[k & 7] += float(detents) * 0.5f;
            const int steps = int(group_acc_[k & 7]);
            if (!steps || view_.version < 47) break;
            group_acc_[k & 7] -= float(steps);
            send(Cmd::GroupSet, t, 0, kGrpAssign, steps, 1);
            break;
        }
        if (mix_page() == MixPage::Choke) {   // SN11: the same, a choke group
            group_acc_[k & 7] += float(detents) * 0.5f;
            const int steps = int(group_acc_[k & 7]);
            if (!steps || view_.version < 60) break;
            group_acc_[k & 7] -= float(steps);
            send(Cmd::ChokeSet, t, 0, 0, steps, 1);
            break;
        }
        mix_nudge(t, d);
        break;
    }
    case KnobPage::Master: {   // WM7: core/params.hpp kMasterKnobs says what each knob turns
        const MasterSlot ms = master_knob(master_bank_, k);
        switch (ms.kind) {
        case MasterKnob::Master:
            if (!fx_shortcut(ms.id, detents, d)) send(Cmd::MasterNudge, 0, 0, ms.id, 0, 0, d);   // FX4
            break;
        case MasterKnob::Master2: send(Cmd::Master2Nudge, 0, 0, ms.id, 0, 0, d); break;
        case MasterKnob::LoopMix: send(Cmd::PerfLooper, 0, 0, 0, 3, 0, d); break;
        case MasterKnob::Glide: {
            glide_acc_ += float(detents) * 0.5f;
            const int steps = int(glide_acc_);
            if (!steps) break;
            glide_acc_ -= float(steps);
            int g = int(view_.perf_glide) + steps;
            send(Cmd::PerfGlide, 0, 0, 0, g < 0 ? 0 : (g > 3 ? 3 : g));
            break;
        }
        case MasterKnob::Energy: send(Cmd::Energy, 0, 0, 0, 1, detents); break;   // 2 counts a detent, a stop at rest
        case MasterKnob::Transpose: {
            if (shift_ && view_.version >= 44) {   // SHIFT + turn: the harmony, FREE / IN KEY / CLOSE
                const int h = harmony_ + (detents > 0 ? 1 : detents < 0 ? -1 : 0);
                if (h >= 0 && h <= 2 && h != harmony_) {
                    harmony_ = h;
                    send(Cmd::KeySet, 0, 0, 1, h);
                }
                break;
            }
            transpose_acc_ += float(detents) * 0.5f;   // a step (a degree IN KEY, else a semitone) per two detents
            const int steps = int(transpose_acc_);
            if (!steps) break;
            transpose_acc_ -= float(steps);
            send(Cmd::Transpose, 0, 0, 0, 1, steps);
            break;
        }
        case MasterKnob::None: break;
        }
        break;
    }
    case KnobPage::Record: {
        // Q1 record quantize (off, 1/16, 1/32), Q2 count-in bars, Q3 REC replaces / adds (the Force
        // has no OVERDUB button [V:S18]), Q4 RECORD TO (FOLLOW, then tracks 1..n), Q5 LENGTH (OFF,
        // 1, 2, 4, 8 bars), Q6 MOTION RES (1/16, 1/32, 1/64: how finely MASTER and macro moves
        // are recorded, LV34); one value per two detents. Q7 SWING GRID (the playing pattern's:
        // 1/16, 1/8; SQ11, which had it on Q6), Q8 SWING: the selected track's share (SQ11; NOTE
        // settings Q8 is LV31's LAYOUT).
        if (k == 6 || k == 7) { swing_turn(k, detents); break; }
        if (k > 5) break;
        rec_acc_[k] += float(detents) * 0.5f;
        const int steps = int(rec_acc_[k]);
        if (!steps) break;
        rec_acc_[k] -= float(steps);
        if (k == 2) { rec_overdub_ = steps > 0; break; }
        if (k == 5) {
            int r = view_.motion_res + steps;
            r = r < 0 ? 0 : r >= kMotionRes ? kMotionRes - 1 : r;
            if (r != view_.motion_res) { view_.motion_res = uint8_t(r); send(Cmd::SetMotionRes, 0, 0, 0, r); }
            break;
        }
        if (k == 3) {
            const int n = view_.track_count ? view_.track_count : kBankTracks;
            int to = view_.rec_to + steps;   // 0 follow, else track + 1
            to = to < 0 ? 0 : to > n ? n : to;
            if (to != view_.rec_to) { view_.rec_to = uint8_t(to); send(Cmd::SetRecordTo, 0, 0, 0, to - 1); }
            break;
        }
        if (k == 4) {
            int i = rec_length_index(view_.rec_length) + steps;
            i = i < 0 ? 0 : i >= kRecLengths ? kRecLengths - 1 : i;
            if (kRecLengthBars[i] != view_.rec_length) {
                view_.rec_length = kRecLengthBars[i];
                send(Cmd::SetRecLength, 0, 0, 0, kRecLengthBars[i]);
            }
            break;
        }
        if (k == 0) {
            int q = view_.rec_quantize + steps;
            q = q < 0 ? 0 : q > 2 ? 2 : q;
            if (q != view_.rec_quantize) { view_.rec_quantize = uint8_t(q); send(Cmd::SetRecQuantize, 0, 0, 0, q); }
        } else {
            int ci = count_in_ + steps;
            ci = ci < 0 ? 0 : ci > 2 ? 2 : ci;
            if (ci != count_in_) { count_in_ = ci; send(Cmd::SetCountIn, 0, 0, 0, ci); }
        }
        break;
    }
    case KnobPage::Resample: {
        // SHIFT + MASTER (latched): Q1 SOURCE (MASTER, INPUT, tracks 1..n), Q2 LENGTH (FREE, 1, 2,
        // 4, 8, 16 bars), Q3 START (BAR, NOW, LEVEL); one value per two detents. Q4 shows the
        // input's level and turns nothing. The input looper's (SM19): Q5 LENGTH, Q6 MONITOR (one value
        // per two detents), Q7 LEVEL (4 of 127 a detent); Q8 shows its state.
        if (k > 6 || k == 3) break;
        rs_acc_[k] += float(detents) * (k == 6 ? 4.0f : 0.5f);
        const int steps = int(rs_acc_[k]);
        if (!steps) break;
        rs_acc_[k] -= float(steps);
        if (k >= 4) send(Cmd::InLooperSet, 0, 0, k - 4, steps, 1);
        else send(Cmd::ResampleSet, 0, 0, k, steps, 1);
        break;
    }
    case KnobPage::SampleEdit: {
        if (rack_track(selected_)) {   // a RACK: the pad last struck (55 §2). Q1 TUNE, Q2 LEVEL, Q3 PAN, Q4 DECAY,
            // Q5 CHOKE, Q6 PLAY, Q7 START, Q8 FINE. Tune, level, pan, decay, start and fine move a unit a
            // detent (SHIFT: ten); choke and play one value per two detents.
            static const uint8_t kField[8] = {kPadFTune, kPadFLevel, kPadFPan, kPadFDecay, kPadFChoke, kPadFPlay, kPadFStart, kPadFFine};
            const int f = kField[k & 7];
            if (!(view_.rack_have & (1u << (rack_pad_ & 15)))) break;   // no sample on that pad
            int steps;
            if (f == kPadFChoke || f == kPadFPlay) {
                rack_acc_[k] += float(detents) * 0.5f;
                steps = int(rack_acc_[k]);
                if (!steps) break;
                rack_acc_[k] -= float(steps);
            } else {
                steps = detents * (shift_ ? 10 : (f == kPadFDecay || f == kPadFStart || f == kPadFPan) ? 2 : 1);
            }
            send(Cmd::RackPad, selected_, f, kRackFirstNote + (rack_pad_ & 15), 1, steps);
            break;
        }
        // SHIFT + EDIT (latched): Q1 EDIT (the operation), Q2 AMOUNT (what it needs: the fade, the
        // level, the chop's amount), Q3 CHOP BY; one value per two detents. The jog push applies.
        if (k > 2) break;
        ed_acc_[k] += float(detents) * 0.5f;
        const int steps = int(ed_acc_[k]);
        if (!steps) break;
        ed_acc_[k] -= float(steps);
        send(Cmd::SampleEditSet, selected_, 0, k == 0 ? kEdOp : k == 1 ? kEdAmount : kEdChop, steps, 1);
        break;
    }
    case KnobPage::Click: {
        // Q1 level; Q2 sound (right = HIGH, left = LOW); Q3 count-in bars; Q4 click on / off;
        // Q5 tempo (the Force's tempo window); Q6 MIDI CLOCK (INT, SEND, FOLLOW, FOLLOW+SEND;
        // engine/midiclock.cpp); Q7 CLICK OUT (MAIN, 3/4, BOTH; LV26); Q8 TEMPO GLIDE (OFF, 1, 2,
        // 4 bars; LV29). The switches move one value per two detents.
        if (k == 0) { send(Cmd::NudgeClickLevel, 0, 0, 0, 0, 0, d); break; }
        if (k == 4) { send(Cmd::NudgeTempo, 0, 0, 0, 0, 0, d * 128.f); break; }
        if (k > 7) break;
        click_acc_[k] += float(detents) * 0.5f;
        const int steps = int(click_acc_[k]);
        if (!steps) break;
        click_acc_[k] -= float(steps);
        if (k == 1) {
            const int sound = steps > 0 ? 0 : 1;
            view_.click_sound = uint8_t(sound);
            send(Cmd::SetClickSound, 0, 0, 0, sound);
        } else if (k == 2) {
            int ci = count_in_ + steps;
            ci = ci < 0 ? 0 : ci > 2 ? 2 : ci;
            if (ci != count_in_) { count_in_ = ci; send(Cmd::SetCountIn, 0, 0, 0, ci); }
        } else if (k == 5) {
            int m = int(view_.clock_mode) + steps;
            m = m < 0 ? 0 : (m >= kClockModes ? kClockModes - 1 : m);
            if (m != view_.clock_mode) { view_.clock_mode = uint8_t(m); send(Cmd::MidiClockMode, 0, 0, 0, m); }
        } else if (k == 6) {
            int m = int(view_.click_out) + steps;
            m = m < 0 ? 0 : (m >= kClickOuts ? kClickOuts - 1 : m);
            if (m != view_.click_out) { view_.click_out = uint8_t(m); send(Cmd::ClickOut, 0, 0, 0, m); }
        } else if (k == 7) {
            int m = int(view_.tempo_glide) + steps;
            m = m < 0 ? 0 : (m >= kTempoGlides ? kTempoGlides - 1 : m);
            if (m != view_.tempo_glide) { view_.tempo_glide = uint8_t(m); send(Cmd::TempoGlide, 0, 0, 0, m); }
        } else {
            const bool on = steps > 0;
            if (on != metronome_) { metronome_ = on; send(Cmd::Metronome, 0, 0, 0, on); }
        }
        break;
    }
    default: break;
    }
}

// SQ11: swing per pattern. Record settings Q8 (k 7): the selected track's share of the pattern's
// swing, 5 % a detent (SHIFT: 1 %); SQ11 had it on NOTE settings Q8, which LV31's LAYOUT holds.
// Record settings Q7 (k 6; SQ11's Q6 is LV34's MOTION RES): the playing pattern's swing grid, one
// value per two detents. The amount itself is MASTER Q2 SWING, which edits the playing pattern's.
void StepMap::swing_turn(int k, int detents) {
    if (k == 7) {
        send(Cmd::SetTrackSwing, selected_, 0, 0, detents * (shift_ ? 1 : 5), 1);
        return;
    }
    swing_acc_ += float(detents) * 0.5f;
    const int steps = int(swing_acc_);
    if (!steps) return;
    swing_acc_ -= float(steps);
    int g = int(view_.swing_grid) + steps;
    g = g < 0 ? 0 : (g >= kSwingGrids ? kSwingGrids - 1 : g);
    if (g != view_.swing_grid) { view_.swing_grid = uint8_t(g); send(Cmd::SetSwingGrid, 0, 0, 0, g); }
}

// ---------------------------------------------------------------- pads

void StepMap::press_pad(const Binding& b, int n, int vel, uint64_t now) {
    if (n < 0 || n >= 64) return;
    const int row = n / 8, col = n % 8;
    const int ntracks = view_.track_count ? view_.track_count : kBankTracks;
    PadCtx& p = pads_[n];
    p = PadCtx{};
    p.act = b.act;
    p.active = true;
    p.t_ns = now;
    auto hold_step = [&](int t, int s, bool toggle) {
        if (held_steps_ && held_steps_track_ != t) {   // holds stay on one track: this press only toggles
            const bool on = !(trig_[t] & (1ull << s));
            send(Cmd::SetStep, t, s, 0, on);
            trig_[t] = on ? trig_[t] | (1ull << s) : trig_[t] & ~(1ull << s);
            p.act = Act::None;
            return;
        }
        p.track = uint8_t(t);
        p.step = uint8_t(s);
        if (toggle && rack_lane(t)) {   // the drum input (55 §6): the press toggles the struck pad's lane, a hold is still a target
            p.was_on = true;
            p.used = true;              // the lift does not turn the step off
            send(Cmd::RackStep, t, s, rack_lane_note());
            held_steps_ |= 1ull << s;
            held_steps_track_ = t;
            return;
        }
        p.was_on = !toggle || (trig_[t] & (1ull << s));
        p.used = !toggle;
        if (!p.was_on) {                                 // an empty step lights at once, on press
            send(Cmd::SetStep, t, s, 0, 1);
            trig_[t] |= 1ull << s;
        }
        held_steps_ |= 1ull << s;
        held_steps_track_ = t;
    };
    // NOTE's drum layout (LV31): column c plays track 8 bank + c, row r (from the bottom) at
    // kDrumVelocity[r], with the track's own note (EngineView.pad_note). The strike's velocity and
    // the fixed VELOCITY setting are not used: the row is the velocity. Played, recorded (REC: into
    // the pad's track, whatever Record To says; the engine records a NoteOn into its track) and
    // rolled by note repeat as a key is; pressure is left alone (a drum hit held must not wobble
    // the track's CUTOFF, and the row already says how loud).
    auto drum_hit = [&]() {
        const int t = track_bank_ * 8 + col;
        if (t >= ntracks) { p.act = Act::None; return; }
        const int dv = kDrumVelocity[7 - row];
        p.track = uint8_t(t);
        p.note = uint8_t(view_.version >= 27 ? view_.pad_note[t] : 60);
        if (roll_on()) {
            p.roll = true;
            roll_used_ = true;
            send(Cmd::NoteRepeat, t, 0, 1, p.note, dv);
            return;
        }
        send(Cmd::NoteOn, t, 0, 0, p.note, dv);
    };
    switch (b.act) {
    case Act::StepPad: hold_step(selected_, n + step_page_ * 32, true); break;
    case Act::StepSelect: hold_step(selected_, n + step_page_ * 32, false); break;
    case Act::StepClear: {
        const int s = n + step_page_ * 32;
        send(Cmd::ClearStep, selected_, s);
        trig_[selected_] &= ~(1ull << s);
        flash(n, 1, now);
        break;
    }
    case Act::StepCopy: {
        const int s = n + step_page_ * 32;
        const int sn = copy_src_ - step_page_ * 32;   // the source's pad, while it is still held a second step ends a range
        if (copy_src_ >= 0 && copy_src_track_ == selected_ && s != copy_src_ && sn >= 0 && sn < 32 && pads_[sn].active) {
            copy_end_ = s;   // COPY RANGE (SQ8, 41 §4): the range first .. last; the next press is the destination
            flash(n, 2, now);
        } else if (copy_src_ < 0 || copy_src_track_ < 0) { copy_src_ = s; copy_src_track_ = selected_; copy_end_ = -1; flash(n, 2, now); }
        else if (copy_end_ >= 0 && copy_src_track_ >= 0) {   // a range chosen: its destination, moved by TRANSPOSE and NUDGE
            const int lo = std::min(copy_src_, copy_end_), hi = std::max(copy_src_, copy_end_);
            send(Cmd::CopyRange, copy_src_track_, lo, copy_src_track_ == selected_ ? -1 : selected_, hi - lo + 1,
                 copy_range_b(s, copy_tr_, copy_nudge_));
            flash(n, 2, now);
        }
        else if (copy_src_track_ >= 0 && copy_src_track_ != selected_) {   // another track selected (jog)
            send(Cmd::CopyStepTo, copy_src_track_, copy_src_, 0, selected_, s);
            const bool on = trig_[copy_src_track_] & (1ull << copy_src_);
            trig_[selected_] = on ? trig_[selected_] | (1ull << s) : trig_[selected_] & ~(1ull << s);
            flash(n, 2, now);
        } else if (copy_src_ != s) {
            send(Cmd::CopyStep, selected_, copy_src_, 0, s);
            const bool on = trig_[selected_] & (1ull << copy_src_);
            trig_[selected_] = on ? trig_[selected_] | (1ull << s) : trig_[selected_] & ~(1ull << s);
            flash(n, 2, now);
        }
        break;
    }
    case Act::SetLength: {   // held LAUNCH 1: 1-32, LAUNCH 2: 33-64
        const int len = n + 1 + step_page_ * 32;
        send(Cmd::SetTrackLength, selected_, 0, 0, len);
        length_[selected_] = uint8_t(len);
        flash(n, 2, now);
        break;
    }
    case Act::RecErase:
        if (peek_ == Mode::Note && key_layout() == 1) {   // the drum layout (LV31): the column's track
            const int t = track_bank_ * 8 + col;
            if (t >= ntracks) { p.act = Act::None; break; }
            if (!recording_) { p.act = Act::DrumPad; drum_hit(); break; }   // not recording: it plays
            p.track = uint8_t(t);
            p.note = 255;   // every note of the track (a drum column is the whole track)
            send(Cmd::RecErase, t, 0, 0, -1, 1);
            flash(n, 1, now);
            break;
        }
        if (recording_) {   // DELETE + key: the note is erased as the playhead passes, while held
            p.track = uint8_t(key_track());
            int notes[5];
            const int nn = pad_notes(7 - row, col, notes);   // a chord pad: every note of it
            if (nn <= 0) { p.act = Act::None; break; }
            p.note = uint8_t(notes[0]);
            for (int k = 1; k < nn && k <= 4; ++k) p.more[p.nmore++] = uint8_t(notes[k]);
            send(Cmd::RecErase, p.track, 0, 0, p.note, 1);
            for (int k = 0; k < p.nmore; ++k) send(Cmd::RecErase, p.track, 0, 0, p.more[k], 1);
            flash(n, 1, now);
            break;
        }
        p.act = Act::KeyPad;   // not recording: DELETE + key plays, as before
        [[fallthrough]];
    case Act::KeyPad: {
        const int rfb = 7 - row;
        p.track = uint8_t(key_track());   // armed with Record To: that track; release follows p.track
        int notes[5];
        const int nn = pad_notes(rfb, col, notes);
        if (nn <= 0) { p.act = Act::None; break; }   // a chord off the top of the range
        p.note = uint8_t(notes[0]);
        if (rack_track(p.track)) rack_pad_ = p.note - kRackFirstNote;   // the pad SHIFT + EDIT's page edits
        for (int k = 1; k < nn && k <= 4; ++k) p.more[p.nmore++] = uint8_t(notes[k]);
        const int lay = key_layout();
        int v = vel;   // 16 LEVELS (LV39): VELOCITY's pad is the velocity; FILTER and DECAY set the knob, then play
        if (layout_levels(lay)) {
            const int li = level_index(rfb, col);
            const int prm = view_.version >= 27 ? level_param(view_.tracks[p.track].machine, lay) : -1;
            if (prm >= 0) send(Cmd::SetParam, p.track, 0, prm, 0, 0, level_value(li));
            else if (lay != kLayTune) v = level_velocity(li);
        }
        const bool roll = roll_on() && peek_ == Mode::Note;   // NOTE REPEAT: the key rolls (engine/rolls.cpp)
        if (roll) { p.roll = true; roll_used_ = true; }
        for (int k = 0; k <= p.nmore; ++k) {
            const int nt = k == 0 ? p.note : p.more[k - 1];
            send(roll ? Cmd::NoteRepeat : Cmd::NoteOn, p.track, 0, roll ? 1 : 0, nt, v);
        }
        break;
    }
    case Act::DrumPad: drum_hit(); break;
    case Act::StepNote: {
        p.act = Act::KeyPad;                             // release sends NoteOff like a key
        p.track = uint8_t(selected_);
        int notes[5];
        const int nn = pad_notes(7 - row, col, notes);   // a chord pad (PROGRESSION) is a chord
        if (nn <= 0) { p.act = Act::None; break; }
        p.note = uint8_t(notes[0]);
        if (rack_track(selected_)) rack_pad_ = p.note - kRackFirstNote;
        for (int k = 1; k < nn && k <= 4; ++k) p.more[p.nmore++] = uint8_t(notes[k]);
        p.step_note = true;
        // SQ16: another key of this hold is still down: this one joins the step's chord, or leaves it
        // when it is in it. The first key of a hold sets the step's note (a chord on it goes).
        bool joining = false;
        for (auto& q : pads_)
            if (q.active && &q != &p && q.step_note) joining = true;
        const bool rack_step = rack_track(held_steps_track_);   // a rack: the pad is toggled in the step, a chord of pads (55 §6)
        for (int s = 0; s < kTrackSteps; ++s) {
            if (!(held_steps_ & (1ull << s))) continue;
            if (rack_step) { send(Cmd::RackStep, held_steps_track_, s, p.note); continue; }
            if (!joining) send(Cmd::SetStepNote, held_steps_track_, s, 0, p.note);
            for (int k = joining ? 0 : 1; k <= p.nmore; ++k)
                send(Cmd::StepChord, held_steps_track_, s, 0, k == 0 ? p.note : p.more[k - 1], joining ? 0 : 1);
        }
        for (auto& q : pads_)
            if (q.active && &q != &p) q.used = true;
        for (auto& q : screen_)
            if (q.active) q.used = true;
        send(Cmd::NoteOn, selected_, 0, 0, p.note, vel);
        break;
    }
    case Act::MatrixPad: {
        const int t = track_bank_ * 8 + row, s = step_window_ * 8 + col;
        if (t >= ntracks) { p.act = Act::None; break; }
        if (b.mod == Mod::HoldLength) { send(Cmd::SetTrackLength, t, 0, 0, s + 1); length_[t] = uint8_t(s + 1); p.act = Act::None; break; }
        hold_step(t, s, b.mod != Mod::Select);   // SELECT + pad (G7): held without toggling, as in STEP SEQ
        break;
    }
    case Act::MatrixCopy: {   // G6 across tracks: source, then destinations while COPY is held
        const int t = track_bank_ * 8 + row, s = step_window_ * 8 + col;
        if (t >= ntracks) break;
        if (copy_src_ < 0 || copy_src_track_ < 0) { copy_src_ = s; copy_src_track_ = t; flash(n, 2, now); break; }
        if (t == copy_src_track_ && s == copy_src_) break;
        send(Cmd::CopyStepTo, copy_src_track_, copy_src_, 0, t, s);
        const bool on = trig_[copy_src_track_] & (1ull << copy_src_);
        trig_[t] = on ? trig_[t] | (1ull << s) : trig_[t] & ~(1ull << s);
        flash(n, 2, now);
        break;
    }
    case Act::MatrixClear: {
        const int t = track_bank_ * 8 + row, s = step_window_ * 8 + col;
        if (t >= ntracks) break;
        send(Cmd::ClearStep, t, s);
        trig_[t] &= ~(1ull << s);
        flash(n, 1, now);
        break;
    }
    case Act::NavPad: case Act::NavNow: case Act::NavDelete: case Act::SectionCapture: nav_pad(b.act, n, now); break;
    case Act::PatternQueue: case Act::PatternNow: case Act::PatternClear: case Act::PatternCopy: case Act::PatternHold: {
        // Columns 1-2 (LV28): the bank of 16, a column a letter (A1-A8, B1-B8 .. O1-O8, P1-P8).
        if (col > 1) { p.act = Act::None; break; }
        const int pat = nav_bank_ * 16 + col * 8 + row;
        p.note = uint8_t(pat);
        if (b.act != Act::PatternClear && b.act != Act::PatternCopy) held_pattern_ = pat;
        if (b.act == Act::PatternHold) break;
        if (b.act == Act::PatternQueue) {
            if (!(pat == view_.pattern && view_.queued_pattern == 255 && !clips_away())) send(Cmd::QueuePattern, 0, 0, 0, pat);
        } else if (b.act == Act::PatternNow) {
            send(Cmd::SwitchPattern, 0, 0, 0, pat);
        } else if (b.act == Act::PatternClear) {
            if (held_track_ >= 0) {   // CL9: a track's select button held: that track's clip only
                track_used_ = true;
                if (!del_confirm(4, held_track_ * kPatternSlots + pat, n, now)) break;
                send(Cmd::ClipClear, held_track_, 0, 0, pat);
                flash(n, 1, now);
                break;
            }
            if (!del_confirm(1, pat, n, now)) break;
            send(Cmd::ClearPattern, 0, 0, 0, pat);
            flash(n, 1, now);
        } else if (held_track_ >= 0) {   // CL9: the held track's clip, to another pattern (or, with another track held, to that track's)
            track_used_ = true;
            if (copy_src_ < 0 || copy_src_track_ < 0) { copy_src_ = pat; copy_src_track_ = held_track_; flash(n, 2, now); }
            else if (copy_src_ != pat || copy_src_track_ != held_track_) {
                send(Cmd::ClipCopy, copy_src_track_, 0, held_track_, copy_src_, pat);
                flash(n, 2, now);
            }
        } else {
            if (copy_src_ < 0) { copy_src_ = pat; copy_src_track_ = -1; flash(n, 2, now); }
            else if (copy_src_ != pat && copy_src_track_ < 0) { send(Cmd::CopyPattern, 0, 0, 0, copy_src_, pat); flash(n, 2, now); }
        }
        break;
    }
    case Act::ClipLaunch: {   // LV37: the held track plays this pattern's clip (columns 1-2 of CLIP)
        if (col > 1 || held_track_ < 0) { p.act = Act::None; break; }
        const int pat = nav_bank_ * 16 + col * 8 + row;
        p.note = uint8_t(pat);
        p.track = uint8_t(held_track_);   // CL10: the pad held past kGateNs is a gate: its release goes back
        track_used_ = true;
        send(Cmd::ClipLaunch, held_track_, 0, 0, pat, shift_ ? 1 : 0);
        break;
    }
    case Act::XyPad: {
        p.used = xy_latched_ && n == xy_pad_;            // tapping the latched point again releases it
        xy_pad_ = n;
        ++xy_held_;
        xy_t_ = now;
        const float y = float(7 - row) / 7.f;   // XYFX: the whole matrix (MASTER has no XY since WM10)
        send(Cmd::XyFx, 0, 0, 0, 1, int(y * 1000.f + 0.5f), float(col) / 7.f);
        break;
    }
    case Act::KillPad: case Act::KillLatch: {   // CLIP and MASTER: row 1, columns 3-5
        const int mp = clip_master_pad(n);   // CLIP and MASTER: one shape (WM10)
        if (mp < 0 || mp > 2) { p.act = Act::None; break; }
        const int bit = 1 << mp;
        p.note = uint8_t(bit);
        if (b.act == Act::KillLatch) {
            kill_latch_ ^= uint8_t(bit);
            send(Cmd::KillEq, 0, 0, 0, bit, (kill_latch_ & bit) ? 1 : 0);
        } else {
            send(Cmd::KillEq, 0, 0, 0, bit, 1);   // the release lets go (and ends a latch)
        }
        break;
    }
    case Act::Throw:   // CLIP and MASTER row 1 column 6 (WM16): the selected track's send A while held
        p.note = uint8_t(selected_);
        throw_track_ = selected_;
        send(Cmd::SendThrow, selected_, 0, 0, 1);
        break;
    case Act::JamRec: send(Cmd::JamRec, 0, 0, 0, 1); break;    // MASTER row 1, pad 1 (jamrec.hpp)
    case Act::JamStop: send(Cmd::JamRec, 0, 0, 0, 0); break;   // SHIFT + pad 1
    case Act::Mutate: case Act::MutateAll:   // 20: CLIP and MASTER row 3 column 3
        send(Cmd::Mutate, selected_, 0, 0, b.act == Act::MutateAll ? 1 : 0, gen_key() | (int32_t(mutate_kind_) << 16));
        held_vary_ = 1;
        ++vary_pads_;
        break;
    case Act::Gen: case Act::GenAll:         // CLIP and MASTER row 3 column 4
        send(Cmd::Generate, selected_, 0, 0, b.act == Act::GenAll ? 1 : 0, gen_key());
        held_vary_ = 2;
        ++vary_pads_;
        break;
    case Act::VaryRevert: send(Cmd::VaryEnd, 0, 0, 0, 0); break;   // DELETE + MUTATE / GEN
    case Act::LockPad: case Act::LockClear: case Act::LiveRndPad: case Act::EuclidPad:   // the sequencer extras (extras_panel.cpp)
    case Act::MuteStatePad: case Act::MuteStateStore: case Act::MuteStateClear:
        ext_pad_press(b, n, p, now);
        break;
    // the input looper (SM19): MASTER row 4, columns 3-5
    case Act::InLoop: send(Cmd::InLooper, selected_, 0, 0, kInLoopPress); break;
    case Act::InLoopClear: send(Cmd::InLooper, selected_, 0, 0, kInLoopClear); break;
    case Act::InLoopExport: send(Cmd::InLooper, selected_, 0, 0, kInLoopExport); break;
    case Act::InLoopUndo: send(Cmd::InLooper, selected_, 0, 0, kInLoopUndo); break;
    case Act::InLoopRedo: send(Cmd::InLooper, selected_, 0, 0, kInLoopRedo); break;
    case Act::InLoopMute: send(Cmd::InLooper, selected_, 0, 0, kInLoopMute); break;
    case Act::Resample: send(Cmd::Resample, selected_, 0, 0, 1); break;   // page open: MASTER row 3 column 3 (resample.hpp)
    case Act::ResampleDrop: send(Cmd::Resample, selected_, 0, 0, 2); break;   // page open: row 3 column 4
    case Act::LoopPad: {   // CLIP and MASTER row 2, columns 3-6: 1, 2, 4, 8 bars
        const int mp = clip_master_pad(n);   // CLIP and MASTER: one shape (WM10)
        if (mp < 4 || mp > 7) { p.act = Act::None; break; }
        const int bars = 1 << (mp - 4);
        const bool same = view_.looper_state != 0 && view_.looper_bars == bars;
        send(Cmd::PerfLooper, 0, 0, 0, same ? 2 : 1, bars);
        break;
    }
    case Act::PerfPad: case Act::PerfLatch: {   // CLIP and MASTER columns 7-8, rows 1-7
        const int mp = clip_master_pad(n);   // CLIP and MASTER: one shape (WM10)
        if (mp < 8 || mp > 21) { p.act = Act::None; break; }
        const int slot = perf_slot_of_pad(mp);
        p.note = uint8_t(slot);
        held_perf_ = slot;   // the Q-Links are its DEPTH and TIME while held
        ++perf_pads_;
        perf_time_acc_ = 0.f;
        if (perf_latched_ == slot) {   // the effect latched: held, its Q-Links; let go untouched: off
            p.perf_edit = true;
            break;
        }
        perf_active_ = slot;
        perf_latched_ = b.act == Act::PerfLatch ? slot : -1;
        send(Cmd::PerfFx, 0, 0, 1, slot, 127);
        break;
    }
    case Act::LevelPad: {   // a column is a fader of the current mixer page
        const int t = track_bank_ * 8 + col;
        if (t >= ntracks) break;
        const float v = float(7 - row) / 7.f;
        switch (mix_page()) {
        case MixPage::Level: send(Cmd::SetLevel, t, 0, 0, 0, 0, v); break;
        case MixPage::Pan: send(Cmd::SetPan, t, 0, 0, 0, 0, v); break;
        case MixPage::SendA: send(Cmd::SetSend, t, 0, 0, 0, 0, v); break;
        case MixPage::SendB: send(Cmd::SetSend, t, 0, 0, 1, 0, v); break;
        case MixPage::SendC: send(Cmd::SetSend, t, 0, 0, 2, 0, v); break;
        case MixPage::SendD: send(Cmd::FxSet, t, 0, kFxTgtSendD, int(v * 127.f + 0.5f), 0); break;
        case MixPage::Group: {   // FX11: the bottom pad of a column is no group, then G1 .. G4 going up
            const int g = 7 - row;
            if (g <= kGroupBuses && view_.version >= 47) send(Cmd::GroupSet, t, 0, kGrpAssign, g, 0);
            break;
        }
        case MixPage::Choke: {   // SN11: the bottom pad of a column is no group, then 1 .. 4 going up
            const int g = 7 - row;
            if (g <= kChokeGroups && view_.version >= 60) send(Cmd::ChokeSet, t, 0, 0, g, 0);
            break;
        }
        }
        break;
    }
    case Act::MenuPad:
        (void)row; (void)col;
        if (pad_test_on() && n >= mpads::kTestPad0) { pad_test_press(p, n, now); break; }   // PAD TEST (settings_page.cpp)
        menu_pad(n, now);   // menu.cpp
        break;
    case Act::ProjectEarlier:
        if (menu_page_ == 0 && !new_held_) menu_earlier_request(n - mpads::kListPad0);
        else menu_pad(n, now);
        break;
    case Act::SetListAdd: case Act::SetListRemove: menu_set_edit(b.act, n, now); break;   // menu.cpp
    default: p.act = Act::None; break;
    }
}

void StepMap::release_pad(int n, uint64_t now) {
    if (n < 0 || n >= 64) return;
    PadCtx& p = pads_[n];
    if (!p.active) return;
    p.active = false;
    if (p.act == Act::KeyPad && p.has_pressure) send_track_pressure(p.track);
    if ((p.act == Act::KeyPad || p.act == Act::XyPad) && p.has_pressure) send_repeat_pressure();
    switch (p.act) {
    case Act::StepPad: case Act::StepSelect: case Act::MatrixPad: end_step_hold(p, now); break;
    case Act::KeyPad:
        for (int k = 0; k <= p.nmore; ++k)
            send(p.roll ? Cmd::NoteRepeat : Cmd::NoteOff, p.track, 0, 0, k == 0 ? p.note : p.more[k - 1]);
        break;
    case Act::RecErase:
        send(Cmd::RecErase, p.track, 0, 0, p.note == 255 ? -1 : p.note, 0);
        for (int k = 0; k < p.nmore; ++k) send(Cmd::RecErase, p.track, 0, 0, p.more[k], 0);
        break;
    case Act::DrumPad:
        if (p.roll) send(Cmd::NoteRepeat, p.track, 0, 0, p.note);
        else send(Cmd::NoteOff, p.track, 0, 0, p.note);
        break;
    case Act::PatternQueue: case Act::PatternNow: case Act::PatternHold: case Act::NavPad:
        if (held_pattern_ == p.note) held_pattern_ = -1;
        break;
    case Act::ClipLaunch:   // CL10: held past kGateNs the launch was a gate: letting go sends the track back
        if (now - p.t_ns >= kGateNs) send(Cmd::ClipLaunch, p.track, 0, 0, -3, 0);
        break;
    case Act::SlotHold:   // SQ7: a tap jumps at the pattern's end (as the press did before sections);
                          // a hold that turned a Q-Link edited the section instead
        if (held_slot_ == p.note) held_slot_ = -1;
        if (!p.used && p.note < view_.chain_len) send(Cmd::ChainJump, 0, 0, 0, p.note, 0);
        break;
    case Act::MenuPad:
        if (n == mpads::kPadNew) menu_new_release(now);   // WM12
        break;
    case Act::Throw:   // the echoes tail out (engine/perfmix.hpp); the track pressed, whatever is selected now
        send(Cmd::SendThrow, p.note, 0, 0, 0);
        if (throw_track_ == p.note) throw_track_ = -1;
        break;
    case Act::KillPad:
        kill_latch_ = uint8_t(kill_latch_ & ~p.note);
        send(Cmd::KillEq, 0, 0, 0, p.note, 0);
        break;
    case Act::EuclidPad: case Act::LiveRndPad: ext_pad_release(p, now); break;
    case Act::Mutate: case Act::MutateAll: case Act::Gen: case Act::GenAll:
        if (--vary_pads_ <= 0) { vary_pads_ = 0; held_vary_ = 0; evolve_acc_ = 0.f; kind_acc_ = 0.f; }
        break;
    case Act::PerfPad: case Act::PerfLatch:
        if (--perf_pads_ <= 0) { perf_pads_ = 0; held_perf_ = 0; }
        else if (held_perf_ == p.note) {   // another effect pad still held: the Q-Links are its
            held_perf_ = 0;
            for (const auto& o : pads_)
                if (o.active && (o.act == Act::PerfPad || o.act == Act::PerfLatch)) held_perf_ = o.note;
        }
        if (p.perf_edit) {   // pressed on the latched effect: a tap lets go, a turned Q-Link keeps it
            if (!p.used && perf_latched_ == p.note) {
                perf_latched_ = perf_active_ = -1;
                send(Cmd::PerfFx, 0, 0, 1, p.note, 0);
            }
            break;
        }
        // let go of the effect this pad holds, unless another pad took over or it was latched
        if (p.act == Act::PerfPad && perf_active_ == p.note && perf_latched_ != p.note) {
            perf_active_ = -1;
            send(Cmd::PerfFx, 0, 0, 1, p.note, 0);
        }
        break;
    case Act::XyPad:
        if (--xy_held_ > 0) break;
        xy_held_ = 0;
        if (now - p.t_ns < kXyTap) {
            if (p.used) { xy_latched_ = false; send(Cmd::XyFx, 0, 0, 0, 0); }
            else xy_latched_ = true;
        } else {
            xy_latched_ = false;
            send(Cmd::XyFx, 0, 0, 0, 0);
        }
        break;
    default: break;
    }
    if (have_pending_mode_ && !any_pad_held()) {
        have_pending_mode_ = false;
        set_mode_now(pending_mode_);
    }
}

// ---------------------------------------------------------------- pad dynamics (surface-map)
//
// Velocity. On the Force (spike run 1) every firm press sends Note On velocity 127; only glancing
// touches send less, and the poly aftertouch that carries the real dynamics starts ~72 ms after the
// Note On (force_map.hpp kAftertouchOnsetMs). Deriving the hit's velocity from early aftertouch would
// hold every note for that 72 ms plus a peak window (~10-20 ms): ~85-90 ms against 08 §8's pad-to-sound
// target of under 6 ms [A36], unplayable for drums. So the default (vel_fixed_ = 0) passes the Note
// On velocity through: zero added latency, firm hits at full level, glancing touches quiet instead of
// loud. NOTE held + Q-Link 4 picks a fixed velocity instead (127 .. 64) for players who want every
// hit, glancing or not, at one level. Dynamics while a note sounds come from pressure (below).
//
// SETTINGS > PADS (WM9) puts every strike through the rig's CURVE and MIN VEL (settings::pad_curve;
// LINEAR at MIN 1, the default, passes it unchanged). A fixed velocity is fixed: no curve.
int StepMap::pad_velocity(int hw) const {
    if (vel_fixed_ > 0) return vel_fixed_;
    if (view_.version >= settings::kPadsViewVersion)
        return settings::pad_curve(hw, settings::value(view_, settings::kPadCurve), view_.set_pad_floor);
    return hw < 1 ? 1 : hw > 127 ? 127 : hw;
}

// Pressure routes: a key pad (NOTE, the STEP keys rows, a step's note key) moves its track's
// pressure destination (engine/pressure.hpp: CUTOFF by the track's amount); the strongest held key
// of a track wins, so a chord follows the hardest finger. While a beat repeat is held, any held key
// or XY pad also sets the repeat level. Step, pattern, mixer and menu pads ignore pressure: a step
// held for a lock must not wobble anything. Commands go out only on change; the engine smooths.
void StepMap::on_pressure(int n, int value, uint64_t now) {
    if (n < 0 || n >= 64) return;
    PadCtx& p = pads_[n];
    if (p.active && p.test >= 0) pad_test_pressure(p, value, now);   // PAD TEST
    if (!p.active || (p.act != Act::KeyPad && p.act != Act::XyPad)) return;
    p.pressure = uint8_t(value < 0 ? 0 : value > 127 ? 127 : value);
    p.has_pressure = true;
    if (p.act == Act::KeyPad) send_track_pressure(p.track);
    if (p.act == Act::KeyPad && p.roll && p.pressure > 0)   // pressure is a rolling key's velocity
        send(Cmd::NoteRepeat, p.track, 0, 2, p.note, p.pressure);
    if (repeat_n_ > 0) send_repeat_pressure();
}

void StepMap::send_track_pressure(int t) {
    if (t < 0 || t >= kMaxTracks) return;
    int m = -1;
    for (const auto& q : pads_)
        if (q.active && q.act == Act::KeyPad && q.track == t && q.has_pressure && q.pressure > m) m = q.pressure;
    if (m == press_sent_[t]) return;
    press_sent_[t] = int16_t(m);
    send(Cmd::PadPressure, t, 0, 0, 0, m < 0 ? 1 : 0, m < 0 ? 0.f : float(m) / 127.f);
}

void StepMap::send_repeat_pressure() {
    int m = -1;
    if (repeat_n_ > 0)
        for (const auto& q : pads_)
            if (q.active && (q.act == Act::KeyPad || q.act == Act::XyPad) && q.has_pressure && q.pressure > m) m = q.pressure;
    if (m == rep_press_sent_) return;
    rep_press_sent_ = int16_t(m);
    send(Cmd::PadPressure, 0, 0, 0, 1, m < 0 ? 1 : 0, m < 0 ? 1.f : float(m) / 127.f);
}

void StepMap::end_step_hold(PadCtx& p, uint64_t now) {
    // A short, unused press on a step that was already on turns it off (tap = toggle).
    if (!p.used && p.was_on && now - p.t_ns < kStepTap) {
        send(Cmd::SetStep, p.track, p.step, 0, 0);
        trig_[p.track] &= ~(1ull << p.step);
    }
    auto holds = [&](const PadCtx& q) {
        return q.active && q.step == p.step && q.track == p.track &&
               (q.act == Act::StepPad || q.act == Act::StepSelect || q.act == Act::MatrixPad || q.act == Act::ScreenStep);
    };
    bool still = false;   // the screen and a pad may hold the same step
    for (const auto& q : pads_) still = still || holds(q);
    for (const auto& q : screen_) still = still || holds(q);
    if (!still) held_steps_ &= ~(1ull << p.step);
    if (!held_steps_) held_steps_track_ = -1;
}

// The screen holds a step of the selected track where no pad shows it (NOTE mode): the same
// gesture as its pad, so a tap toggles, a hold is a G1 target for the Q-Links and the keys.
void StepMap::press_screen_step(int s, uint64_t now) {
    if (s < 0 || s >= kTrackSteps) return;
    const int t = selected_;
    PadCtx& p = screen_[s];
    p = PadCtx{};
    p.t_ns = now;
    if (held_steps_ && held_steps_track_ != t) {   // holds stay on one track: this press only toggles
        const bool on = !(trig_[t] & (1ull << s));
        send(Cmd::SetStep, t, s, 0, on);
        trig_[t] = on ? trig_[t] | (1ull << s) : trig_[t] & ~(1ull << s);
        return;
    }
    p.act = Act::ScreenStep;
    p.active = true;
    p.track = uint8_t(t);
    p.step = uint8_t(s);
    p.was_on = trig_[t] & (1ull << s);
    if (!p.was_on) {
        send(Cmd::SetStep, t, s, 0, 1);
        trig_[t] |= 1ull << s;
    }
    held_steps_ |= 1ull << s;
    held_steps_track_ = t;
}

void StepMap::release_screen_step(int s, uint64_t now) {
    if (s < 0 || s >= kTrackSteps) return;
    PadCtx& p = screen_[s];
    if (!p.active) return;
    p.active = false;
    end_step_hold(p, now);
    if (have_pending_mode_ && !any_pad_held()) {
        have_pending_mode_ = false;
        set_mode_now(pending_mode_);
    }
}

// ---------------------------------------------------------------- performance depth

void StepMap::mark_steps_used() {
    for (auto& p : pads_)
        if (p.active) p.used = true;
    for (auto& p : screen_)
        if (p.active) p.used = true;
}

// Bank TRIG with steps held (03 §3): NOTE VELOCITY LENGTH MICRO COND PROB RATE RETRIG, and on the
// second page SLIDE ACCENT RAMP. Discrete fields move one value per detent (a condition or a
// micro tick is a choice, not a sweep); velocity and probability take the accelerated delta.
void StepMap::step_field_turn(int k, int detents, float d) {
    if (held_steps_track_ < 0) return;
    const StepField f = kTrigPage[trig_page_ & 1][k];
    if (f == StepField::Count) return;
    int n = detents;
    if (f == StepField::Velocity || f == StepField::Prob) {
        field_acc_[k] += d * 128.f;
        n = int(field_acc_[k]);
        field_acc_[k] -= float(n);
    } else if (f == StepField::Cond || f == StepField::RetrigRate || f == StepField::RetrigRamp ||
               f == StepField::Slide || f == StepField::Accent || f == StepField::Length ||
               f == StepField::LockGlide) {
        field_acc_[k] += float(detents) * 0.5f;   // two detents per choice, as the note settings
        n = int(field_acc_[k]);
        field_acc_[k] -= float(n);
    }
    if (n == 0) return;
    for (int s = 0; s < kTrackSteps; ++s)
        if (held_steps_ & (1ull << s)) send(Cmd::NudgeStepField, held_steps_track_, s, int(f), n);
    mark_steps_used();
}

// ARP held: MODE RATE OCTAVES GATE LATCH on Q-Links 1-5.
void StepMap::arp_turn(int k, int detents, float d) {
    const ArpField f = kArpPage[k];
    if (f == ArpField::Count) return;
    int n;
    if (f == ArpField::Gate) {
        arp_acc_[k] += d * 100.f;
    } else {
        arp_acc_[k] += float(detents) * 0.5f;
    }
    n = int(arp_acc_[k]);
    arp_acc_[k] -= float(n);
    if (n == 0) return;
    if (f == ArpField::Latch) {
        const int on = n > 0 ? 1 : 0;
        view_.arp_latch = uint8_t(on);
        send(Cmd::SetArpField, selected_, 0, int(f), on);
        return;
    }
    send(Cmd::NudgeArpField, selected_, 0, int(f), n);
}

// NAVIGATE (03 §3): rows 1-4 the chain's slots (tap = jump at the pattern's end, SHIFT = now,
// DELETE = remove); rows 5-6 the 16 patterns (tap = queue; with NAVIGATE held = append to the
// chain); row 8 pad 1 chain playback on / off (DELETE: clear the chain).
void StepMap::nav_pad(Act a, int n, uint64_t now) {
    PadCtx& p = pads_[n];
    const int row = n / 8, col = n % 8;
    const EngineView& v = view_;
    if (row < 4) {
        p.act = Act::None;
        const int slot = chain_scroll_ + n;
        if (slot >= v.chain_len) {
            // An empty slot can be held too: the patterns tapped meanwhile go onto the end of the
            // chain, one after the other (nothing to jump to or edit in it).
            if (a == Act::NavPad && slot < kChainLen) {
                p.act = Act::SlotHold;
                p.note = uint8_t(slot);
                p.used = false;
                held_slot_ = slot;
                for (float& acc : section_acc_) acc = 0.f;
            }
            return;
        }
        if (a == Act::NavDelete) {
            send(Cmd::ChainDelete, 0, 0, 0, slot);
            flash(n, 1, now);
        } else if (a == Act::SectionCapture) {   // SQ7: EDIT + slot
            send(Cmd::SectionCapture, 0, 0, 0, slot);
            flash(n, 2, now);
            edit_used_ = true;
        } else if (a == Act::NavNow) {
            send(Cmd::ChainJump, 0, 0, 0, slot, 1);
        } else {   // SQ7: held, the Q-Links edit its section; a tap jumps on release
            p.act = Act::SlotHold;
            p.note = uint8_t(slot);
            p.used = false;
            held_slot_ = slot;
            for (float& acc : section_acc_) acc = 0.f;
        }
        return;
    }
    if (row < 6) {
        const int pat = nav_bank_ * 16 + (row - 4) * 8 + col;   // the bank of 16 LEFT / RIGHT picks
        p.act = Act::NavPad;
        p.note = uint8_t(pat);
        held_pattern_ = pat;
        if (a == Act::NavDelete) return;
        if (held_slot_ >= 0) {
            // A slot held (empty or not) + a pattern: the pattern goes there. Held and filled: it
            // replaces the slot's pattern (its section stays), with COPY it goes in before it. Held
            // and empty: it lands at the chain's end. One command, so one undo step per tap.
            const bool empty = held_slot_ >= v.chain_len;
            const bool insert = copy_ && !empty;
            const int at = empty ? int(v.chain_len) : held_slot_;   // (the view may lag a tap: the end is any slot past it)
            send(Cmd::ChainSet, 0, 0, insert ? 1 : 0, empty ? 255 : at, pat);
            if (empty || insert) {
                if (view_.chain_len < kChainLen) view_.chain_len++;   // optimistic: the next tap lands after it
                held_slot_ = empty ? int(view_.chain_len) : held_slot_ + 1;   // the next empty slot / the same slot, one on
                if (held_slot_ >= kChainLen) held_slot_ = kChainLen - 1;
                chain_scroll_ = at >= 32 ? 32 : chain_scroll_;
            }
            for (auto& hp : pads_)
                if (hp.active && hp.act == Act::SlotHold) { hp.used = true; hp.note = uint8_t(held_slot_); }   // no jump on release
            const int pad = at - chain_scroll_;
            if (pad >= 0 && pad < 32) flash(pad, 2, now);
            mode_used_ = true;
        } else if (chain_edit() || copy_) {
            send(Cmd::ChainAppend, 0, 0, 0, pat);
            const int at = v.chain_len;
            if (at >= 32) chain_scroll_ = 32;   // the slot it lands in stays on the pads
            if (at - chain_scroll_ >= 0 && at - chain_scroll_ < 32) flash(at - chain_scroll_, 2, now);
            if (view_.chain_len < kChainLen) view_.chain_len++;   // optimistic: the next append lands after it
            mode_used_ = true;   // NAVIGATE held was a gesture, not a tap
        } else if (a == Act::NavNow) {
            send(Cmd::SwitchPattern, 0, 0, 0, pat);
        } else if (!(pat == v.pattern && v.queued_pattern == 255)) {
            send(Cmd::QueuePattern, 0, 0, 0, pat);
        }
        return;
    }
    p.act = Act::None;
    if (row == 7 && col == 0) {
        if (a == Act::NavDelete) {
            if (v.chain_len == 0 || !del_confirm(3, 0, n, now)) return;
            send(Cmd::ChainClear);
            flash(n, 1, now);
        } else {
            send(Cmd::ChainEnable, 0, 0, 0, 2);
            view_.chain_on = !view_.chain_on;
        }
    }
}

// EngineView.rack_pad, one byte of pad `pad` (0..15): 0 tune, 1 fine, 2 level, 3 pan (signed bytes), 4 decay,
// 5 flags, 6 start, 7 has a sample.
uint8_t StepMap::rack_pad_field(int pad, int field) const {
    return pad >= 0 && pad < kRackPads && field >= 0 && field < 8 ? view_.rack_pad[pad][field] : uint8_t(0);
}

}  // namespace kern::step
