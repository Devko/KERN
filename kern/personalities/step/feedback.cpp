// KERN STEP: panel feedback. Pads speak the colour language of 08 §6 (hue = track, brightness =
// state, slow pulse = queued, fast flash = recording or warning, red only for record and delete);
// button LEDs show every mode (08 §10 orientation test). The OLEDs are drawn in oled_pages.cpp (08 §5).
#include <cmath>
#include <cstdio>
#include <cstring>
#include "../../ipc/palette.hpp"
#include "layouts.hpp"
#include "open_map.hpp"
#include "scales.hpp"
#include "step_map.hpp"
#include "../../core/crossfade.hpp"

namespace kern::step {

namespace {

using palette::Rgb8;

// State levels (perceived brightness).
constexpr float kGhost = 0.11f;   // empty step inside the track length: shows the length
constexpr float kBeat = 0.17f;    // empty step on a beat (1, 5, 9, ...): a grid to count by
constexpr float kDim = 0.45f;     // has content
constexpr float kTrig = 0.66f;    // a step with a trig: content, but it must pop from the grid
constexpr float kMid = 0.7f;
constexpr float kFull = 1.f;      // playing, selected, held

}  // namespace

// Pad brightness: `level` is perceived brightness 0..1. An LED's light is linear in its drive, the
// eye is roughly a 2.2 power law, so drive = level^2.2: equal steps of `level` look like equal steps.
// The 6% floor keeps every lit pad visibly on: 7-bit drive near zero rounds to dark, and a dim pad
// that vanishes reads as "empty" on stage. The colour is the palette's pad tint, so the hue holds at
// every level. Output 0..255 (SurfaceOut convention; the encoder sends the top 7 bits).
Rgb pad_light(Rgb8 c, float level) {
    if (level <= 0.f) return Rgb{0, 0, 0};
    if (level > 1.f) level = 1.f;
    const float k = 0.06f + 0.94f * std::pow(level, 2.2f);
    const Rgb8 t = palette::pad_tint(c);
    auto ch = [k](uint8_t v) { const float o = float(v) * k + 0.5f; return uint8_t(o > 255.f ? 255.f : o); };
    return Rgb{ch(t.r), ch(t.g), ch(t.b)};
}

namespace {

Rgb8 mix(Rgb8 a, Rgb8 b, float t) {
    auto m = [t](uint8_t x, uint8_t y) { return uint8_t(float(x) + (float(y) - float(x)) * t + 0.5f); };
    return {m(a.r, b.r), m(a.g, b.g), m(a.b, b.b)};
}

constexpr Rgb8 kWhite{255, 255, 255};
constexpr Rgb8 kXyHue = palette::kTrack[6];
// MASTER pads (the STRATA port): kills red, loops green, the effects in two hues by row.
constexpr Rgb8 kKillHue{255, 40, 30};
constexpr Rgb8 kLoopHue{40, 230, 90};
constexpr Rgb8 kQueuedHue{255, 150, 20};   // amber: queued (UI1), RESAMPLE armed
constexpr Rgb8 kFxHueA = palette::kTrack[1];
constexpr Rgb8 kFxHueB = palette::kTrack[12];
// MUTATE and GEN (20): yellow and violet, apart from the kills, loops, effects and the XY field.
constexpr Rgb8 kMutateHue = palette::kTrack[2];
constexpr Rgb8 kLockHue = palette::kTrack[5], kLiveRndHue = palette::kTrack[9], kEuclidHue = palette::kTrack[12];   // the sequencer extras
constexpr Rgb8 kGenHue = palette::kTrack[10];
constexpr Rgb8 kClipHue{255, 30, 20};     // the clip indicator (LV42): red
constexpr int kOverPad = 7;               // ... on the top right pad (pad n = row * 8 + col, row 0 the top)
constexpr Rgb8 kThrowHue{60, 200, 255};   // THROW (WM16): the delay send's cyan
constexpr uint64_t kVaryFlashNs = 150 * kMs;

bool blink(uint64_t now, uint64_t half_period_ms) { return (now / (half_period_ms * kMs)) & 1; }
float fast_flash(uint64_t now) { return blink(now, 62) ? 1.f : 0.25f; }   // 8 Hz: recording, warning

Rgb8 track_hue(const EngineView& v, int t) { return palette::kTrack[v.tracks[t].colour % palette::kCount]; }

}  // namespace

// Beat phase 0..1, 0 on the beat. Interpolated between the engine's sixteenths so pulses are smooth
// at 60 Hz yet stay locked to the transport; free-running at the tempo when stopped.
float StepMap::beat_phase(uint64_t now) const {
    const float bpm = view_.bpm > 1.f ? view_.bpm : 120.f;
    const int b16 = view_beat16(view_);   // SQ13: the meter's beat in sixteenths (4 in x/4)
    const double beat_s = 60.0 / bpm * double(b16) / 4.0;
    if (view_.playing) {
        double frac = double(now - sixteenth_t_) / 1e9 / (60.0 / bpm / 4.0);
        frac = frac < 0 ? 0 : frac > 1 ? 1 : frac;
        return float((double(view_.sixteenth % uint32_t(b16)) + frac) / double(b16));
    }
    return float(std::fmod(double(now) / 1e9 / beat_s, 1.0));
}

void StepMap::render(SurfaceOut& out, SurfaceView& sv, uint64_t now) {
    render_pads(out, now);
    render_leds(out, now);
    render_oleds(out, now);
    render_gen(out, now);   // PS3: the GEN panel's pads while it is up (gen_panel.cpp)
    render_viz(out, now);   // UI24: over the pads and Q8's OLED while it is up (viz_panel.cpp)
    saver_tick(now);        // UI35: the idle time (saver_panel.cpp) ...
    render_saver(out, now);   // ... and, while it is up, over everything on the pads and the OLEDs
    render_over(out, now);    // LV42: a clip flashes the top right pad red, over whatever it showed
    ++out.frame;

    sv = SurfaceView{};
    sv.seq_publish = out.frame;
    sv.mode = latched_;
    sv.peek = peek_;
    sv.assign = assign_peek_;
    sv.shift = shift_;
    sv.qlink_bank = uint8_t(qlink_bank_);
    sv.track_bank = uint8_t(track_bank_);
    sv.step_page = uint8_t(step_page_);
    int first = -1;
    for (int s = 0; s < kTrackSteps && first < 0; ++s)
        if (held_steps_ & (1ull << s)) first = s;
    sv.held_step = uint8_t(first < 0 ? 255 : first);
    sv.held_track = uint8_t(held_track_ < 0 ? 255 : held_track_);
    sv.held_scene = uint8_t(held_scene_ < 0 ? 255 : held_scene_);
    sv.modifier = uint8_t((del_ ? 1 : 0) | (copy_ ? 2 : 0) | (select_ ? 4 : 0));
    sv.qlink_touched = touched_;
    sv.note_octave = uint8_t(octave_);
    sv.scale = uint8_t(scale_);
    sv.root = uint8_t(root_);
    for (int k = 0; k < 8; ++k)
        sv.qlink_last_turn_s[k] = knob_last_turn_[k] ? float(double(now - knob_last_turn_[k]) / 1e9) : 1e6f;
    sv.edit = edit_;
    sv.held_steps = uint32_t(held_steps_);   // steps 1-32, for older readers
    sv.held_steps64 = held_steps_;
    sv.pattern_page = uint8_t(clip_page());
    sv.pattern_bank = uint8_t(nav_bank_);
    sv.held_steps_track = uint8_t(held_steps_track_ < 0 ? 255 : held_steps_track_);
    sv.step_window = uint8_t(step_window_);
    sv.knob_page = uint8_t(knob_page());
    sv.vary_held = uint8_t(held_vary_);   // 20
    sv.perf_held = uint8_t(held_perf_);   // v37: an effect pad held (KnobPage::PerfFx)
    sv.xy_latched = xy_latched_;
    {
        const int to = int(ramp_to_ * 10.f + .5f);
        sv.ramp_to_lo = uint8_t(to & 0xFF);
        sv.ramp_to_hi = uint8_t((to >> 8) & 0xFF);
        sv.ramp_bars = uint8_t(ramp_bars_);
    }
    sv.seq_held = uint8_t(held_ext_);   // v60: knob_page Seq's values for the strip
    sv.eu_hits = uint8_t(eu_hits_);
    sv.eu_rot = uint8_t(eu_rot_);
    sv.eu_steps = uint8_t(eu_steps_);
    sv.copy_tr = int8_t(copy_tr_);
    sv.copy_nudge = int8_t(copy_nudge_);
    sv.copy_source = uint8_t(copy_src_ < 0 ? 255 : copy_src_);
    sv.held_launch = held_launch_;
    sv.menu_armed = uint8_t(menu_armed_ < 0 ? 255 : menu_armed_);
    sv.menu_page = uint8_t(menu_page_);
    sv.proj_cursor = uint8_t(proj_cursor_);
    sv.proj_armed = uint8_t(proj_armed_);
    if (peek_ == Mode::Menu && menu_page_ == 0 && (earlier_name_[0] || stage_history_)) {
        sv.project_earlier_base = earlier_base_;
        sv.project_earlier_cursor = uint8_t(earlier_cursor_);
        const bool armed = now - proj_armed_t_ < kArmS;
        sv.project_stage_active = stage_history_;
        sv.project_stage_discard_armed = stage_history_ && armed && earlier_armed_gen_ == view_.project_stage.generation &&
                                         proj_armed_ == kArmStageDiscard + earlier_cursor_;
        sv.project_earlier_confirm = armed && (stage_history_
            ? earlier_armed_gen_ == view_.project_stage.generation && proj_armed_ == kArmStageOpen + earlier_cursor_
            : menu_earlier_ready() && earlier_armed_gen_ == view_.project_earlier.generation && proj_armed_ == kArmEarlier + earlier_cursor_);
        std::memcpy(sv.project_earlier_name, earlier_name_, sizeof earlier_name_);
    }
    sv.setlist_cursor = uint8_t(set_cursor_);
    sv.find_cat = uint8_t(find_cat_);   // WM6
    sv.find_cursor = uint8_t(find_cursor_);
    sv.settings_section = uint8_t(settings_section_);   // SETTINGS (settings_page.cpp, 23)
    sv.settings_cursor = uint8_t(settings_row_);
    sv.settings_armed = uint8_t(settings_armed_ >= 0 && now - settings_armed_t_ < kArmS ? settings_armed_ : 255);
    std::memcpy(sv.pad_hits, pt_hits_, sizeof sv.pad_hits);   // PAD TEST (WM9, settings_page.cpp)
    sv.pad_hit_seq = pt_seq_;
    sv.browse_samples = uint8_t(samples_level());   // the browser's SAMPLES level (WM8, browse_samples.cpp)
    sv.sample_cursor = int16_t(samples_level() && !view_.xp_filter ? smp_cursor_ : -1);
    sv.xp_turn = xp_turn_;
    sv.xp_push = xp_push_;
    sv.xp_wheel_gen = xp_wheel_gen_;
    sv.xp_wheel_track = xp_wheel_track_;
    {
        const bool armed = del_armed_live(now);
        sv.del_armed = uint8_t(armed ? del_armed_ : 0);
        sv.del_armed_index = uint8_t(armed ? del_armed_idx_ : 0);
        sv.del_armed_playing = uint8_t(armed && del_armed_ == 1 && del_armed_idx_ == view_.pattern);
    }
    sv.mixer_page = uint8_t(mix_page_);
    sv.trig_page = uint8_t(trig_page_);
    sv.arp_held = arp_held_;
    sv.held_pattern = uint8_t(held_pattern_ < 0 ? 255 : held_pattern_);
    sv.chain_edit = chain_edit();
    sv.chain_scroll = uint8_t(chain_scroll_);
    sv.rec_page = rec_page_;
    sv.perform_macro = uint8_t(perform_macro_);
    sv.note_repeat = roll_on() ? 1 : 0;
    sv.edit_held = edit_held_;
    sv.knobs_held = knobs_held_;
    sv.rec_overdub = rec_overdub_;
    sv.settings_latched = settings_latched();
    sv.master_bank = uint8_t(master_bank_);
    sv.fx_bank = uint8_t(fx_bank() < 0 ? 255 : fx_bank());   // FX4 (fx_panel.cpp)
    sv.fx_picker = fx_picker() ? 1 : 0;
    sv.viz = viz_on() ? 1 : 0;   // UI24 (viz_panel.cpp)
    sv.viz_kind = viz_kind_;
    sv.gen = gen_on() ? 1 : 0;   // PS3 (gen_panel.cpp)
    sv.gen_bank = gen_bank_;
    sv.saver = saver_ ? 1 : 0;   // UI35
    sv.saver_kind = saver_kind_;
    sv.last_control = last_control_;
    sv.press_seq = press_seq_;
    sv.note_layout = uint8_t(note_layout_);   // Q8 preference survives temporary overrides
    sv.xpm_audition = xpm_preview();
    const bool key_pads = sv.xpm_audition || peek_ == Mode::Note || peek_ == Mode::StepSeq;
    sv.xpm_map = key_pads && key_layout() == kLayKeys ? uint8_t(xpm_kind()) : 0;
    sv.xpm_page = sv.xpm_map == 1 ? uint8_t(xpm_page_) : 0;
    sv.xpm_upper = sv.xpm_map == 1 && xpm_upper();
    sv.held_slot = uint8_t(held_slot_ < 0 ? 255 : held_slot_);   // SQ7
    sv.note_page_bars = note_page_ && bars_page_ ? 1 : 0;       // WM14
    sv.rec_erase_held = 0;
    for (const auto& p : pads_)
        if (p.active && p.act == Act::RecErase) sv.rec_erase_held = 1;
}

// ---------------------------------------------------------------- pads

// LV42, the clip indicator on the panel: while a track, a group bus or the master clipped in the last 2 s the
// pad in the top right corner flashes red (4 Hz), whatever page or animation it belongs to; the press still
// does what the pad does. One pad's change a half period, so the pad traffic and the OLED frames (8 a second,
// full frames only) are not asked for more.
void StepMap::render_over(SurfaceOut& out, uint64_t now) {
    const EngineView& v = view_;
    if (!have_view_ || v.version < 67 || v.over_kind == 0 || v.over_age_ms >= 2000) return;
    out.pads[kOverPad] = blink(now, 125) ? pad_light(kClipHue, kFull) : Rgb{0, 0, 0};
}

void StepMap::render_pads(SurfaceOut& out, uint64_t now) {
    const EngineView& v = view_;
    const int ntracks = v.track_count ? v.track_count : kBankTracks;
    const float phase = beat_phase(now);
    const float beat_pulse = 0.5f + 0.5f * std::cos(6.2831853f * phase);   // 1 on the beat
    const Rgb8 head = recording_ ? palette::kRecord : palette::kPlayhead;
    Rgb* px = out.pads;
    for (int i = 0; i < 64; ++i) px[i] = Rgb{0, 0, 0};

    auto step_cell = [&](int t, int s, int pad, bool show_held) {
        const TrackView& tv = v.tracks[t];
        const Rgb8 hue = track_hue(v, t);
        const int len = length_[t] ? length_[t] : 16;
        const bool on = trig_[t] & (1ull << s), lock = v.lock_mask64[t] & (1ull << s);
        const bool held = show_held && held_steps_track_ == t && (held_steps_ & (1ull << s));
        const float mute_k = mute_[t] ? 0.4f : 1.f;
        if (length_hold_ && peek_ == Mode::StepSeq) {
            px[pad] = s == len - 1 ? pad_light(kWhite, kFull) : s < len ? pad_light(hue, kDim) : Rgb{0, 0, 0};
            return;
        }
        if (s >= len) return;
        Rgb8 c = hue;
        const bool beat_pad = s % view_beat16(v) == 0;   // SQ13: the meter's beat
        float level = on ? kTrig * mute_k : (beat_pad ? kBeat : kGhost);
        // The drum input (55 §6): a step with other pads but not the struck pad's lane is dim, so the lane reads alone.
        const bool other = on && peek_ == Mode::StepSeq && rack_lane(t) && !rack_step_has(s, rack_lane_note());
        if (other) level = kDim * mute_k;
        if (on && lock) c = mix(c, kWhite, 0.3f);
        if (!on && !beat_pad) c = mix(c, kWhite, 0.15f);
        if (del_ && on) { c = palette::kDelete; level = kDim; }
        if (v.playing && tv.playing_step == s) {
            if (other) {
                c = mix(hue, head, 0.3f);
                level = 0.4f;
            } else if (on) {
                const float since = float(double(now - trig_seen_t_[t]) / 1e6);
                const float fl = std::exp(-since / 150.f);           // trig flash: ~150 ms decay
                c = mix(hue, head, 0.25f + 0.4f * fl);
                level = kFull * (mute_k < 1.f ? 0.6f : 1.f);
            } else {
                c = head;
                level = 0.32f;
            }
        }
        if (held) { c = mix(hue, kWhite, 0.25f); level = kFull; }
        if (copy_ && copy_src_ == s && peek_ == Mode::StepSeq && t == selected_) { c = kWhite; level = fast_flash(now); }
        px[pad] = pad_light(c, level);
    };
    auto key_cell = [&](int pad, int rfb, int col) {
        const Scale& sc = kScales[scale_];
        const int t = selected_;
        const Rgb8 hue = track_hue(v, t);
        if (slice_keys()) {
            const int slice = rfb * 8 + col;
            px[pad] = slice >= v.sample_slices ? Rgb{} :
                      pads_[pad].active ? pad_light(mix(hue, kWhite, .55f), kFull) :
                      pad_light(hue, col % 4 == 0 ? kFull : .55f);
            return;
        }
        if (xpm_kind() == 1) {
            const int slot = xpm_pad(rfb, col);
            const Rgb8 bank = palette::kTrack[1 + 3 * ((slot / 16) % 4)];
            px[pad] = v.xpm_notes[slot] >= 128 ? Rgb{} :
                      pads_[pad].active ? pad_light(mix(bank, kWhite, 0.55f), kFull) : pad_light(bank, 0.58f);
            return;
        }
        if (xpm_kind() == 2 && key_layout() == kLayKeys) {
            int notes[5];
            const bool valid = pad_notes(rfb, col, notes) > 0;
            const int pc = notes[0] % 12;
            const bool black = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
            px[pad] = !valid ? Rgb{} : pads_[pad].active ? pad_light(mix(hue, kWhite, 0.55f), kFull) :
                      pc == root_ ? pad_light(hue, kFull) : pad_light(palette::kKeyWhite, black ? 0.1f : 0.38f);
            return;
        }
        if (pads_[pad].active) { px[pad] = pad_light(mix(hue, kWhite, 0.5f), kFull); return; }
        if (rack_track(t)) {   // the drum rack (55): the pads with a sample lit, the pad last struck brightest, the rest dim
            const int n = level_index(rfb, col);
            const bool has = (v.rack_have >> n) & 1u;
            px[pad] = has ? pad_light(n == rack_pad_ ? mix(hue, kWhite, 0.3f) : hue, n == rack_pad_ ? kFull : 0.55f)
                          : pad_light(palette::kKeyWhite, 0.08f);
            return;
        }
        const int lay = key_layout();
        if (layout_levels(lay)) {   // 16 LEVELS (LV39): the level is the brightness; the note's own level (TUNE 8) in white
            const int li = level_index(rfb, col);
            px[pad] = lay == kLayTune && li == 8 ? pad_light(mix(hue, kWhite, 0.5f), kMid)
                                                 : pad_light(hue, 0.12f + 0.78f * float(li) / 15.f);
            return;
        }
        if (lay == kLayProgression) {   // LV40: the tonic chord of each row bright, the others mid, sevenths dimmer
            const int deg = kProgressions[rfb & 7].degree[col & 3];
            px[pad] = pad_light(hue, (deg == 0 ? 0.9f : 0.45f) * (col >= 4 ? 0.6f : 1.f));
            return;
        }
        const int note = note_for_key(rfb, col);
        bool step_note = false;
        if ((v.detail_flags & kDetailSteps) && held_steps_ && held_steps_track_ == t)
            for (int s = 0; s < kTrackSteps; ++s)
                if (held_steps_ & (1ull << s)) {   // SQ16: any note of the step's chord
                    if (v.step_note64[s] == note) step_note = true;
                    for (int k = 0; k < kViewChordMax; ++k)
                        if (v.step_chord64[s][k] > 0 && v.step_note64[s] + v.step_chord64[s][k] == note) step_note = true;
                }
        if (lay == kLayTonnetz) {   // LV40: the root bright, notes of the key mid, the others dim; a held step's notes full
            const int off = tonnetz_offset(rfb, col);
            const bool in_key = (key_mask(root_, scale_) >> ((root_ + off) % 12)) & 1u;
            px[pad] = step_note ? pad_light(mix(hue, kWhite, 0.25f), kFull) : off % 12 == 0 ? pad_light(hue, kFull)
                      : in_key ? pad_light(hue, kMid) : pad_light(palette::kKeyWhite, 0.12f);
            return;
        }
        if (chords_layout() && note > 126) px[pad] = Rgb{};   // WM2: past the top note: dark
        else if (step_note) px[pad] = pad_light(hue, kFull);
        else if (chords_layout() ? col % sc.n == 0 : key_is_root(sc, rfb, col)) px[pad] = pad_light(hue, kMid);
        else px[pad] = pad_light(palette::kKeyWhite, 0.2f);
    };

    // The performance pads (the STRATA port), by MASTER pad index 0-24: 0-2 kills, 3 JAM REC, 4-7
    // loops, 8-21 the effects, 22-23 MUTATE and GEN, 24 THROW. CLIP's live columns and MASTER both place them
    // through clip_master_pad (LV28, WM10); MASTER's JAM REC is its row 1 column 1.
    auto master_pad = [&](int n) -> Rgb {
        if (n < 3) {   // kills: red while killed (latched: breathing), a dim red otherwise
            const bool killed = (v.kills >> n) & 1u;
            const bool latched = (kill_latch_ >> n) & 1u;
            return pad_light(kKillHue, killed ? (latched ? 0.6f + 0.4f * beat_pulse : kFull) : 0.15f);
        }
        if (n == 3)   // JAM REC: a dim red; recording red on the beat; saving a fast flash
            return pad_light(kKillHue, v.jam_state == 1 ? 0.55f + 0.45f * beat_pulse
                                                         : (v.jam_state == 2 ? fast_flash(now) : 0.1f));
        if (n < 8) {   // loops: dim green; the length armed pulses, recording red, playing green on the beat
            const int bars = 1 << (n - 4);
            float level = 0.12f;
            Rgb8 hue = kLoopHue;
            if (v.looper_bars == bars) {
                if (v.looper_state == 1) level = 0.25f + 0.75f * beat_pulse;
                else if (v.looper_state == 2) { hue = kKillHue; level = kFull; }
                else if (v.looper_state == 3) level = 0.75f + 0.25f * beat_pulse;
            }
            return pad_light(hue, level);
        }
        if (n == 22 && rs_page_ && peek_ == Mode::Master) {   // RESAMPLE (its page open): dim amber; armed
                                                            // amber on the beat; recording red; saving a flash
            if (v.version < 35) return Rgb{0, 0, 0};
            if (v.rs_state == 2) return pad_light(kKillHue, 0.55f + 0.45f * beat_pulse);
            if (v.rs_state == 3) return pad_light(kQueuedHue, fast_flash(now));
            return pad_light(kQueuedHue, v.rs_state == 1 ? 0.25f + 0.75f * beat_pulse : 0.12f);
        }
        if (n == 23 && rs_page_ && peek_ == Mode::Master)   // DROP: dim red; brighter while there is a take to drop
            return pad_light(kKillHue, v.version >= 35 && (v.rs_state == 1 || v.rs_state == 2) ? 0.5f : 0.1f);
        if (n == 22 || n == 23) {   // MUTATE, GEN (20): dim; its candidate playing breathes; a new draw flashes
            const int kind = n == 22 ? 1 : 2;
            const Rgb8 hue = kind == 1 ? kMutateHue : kGenHue;
            if (v.vary_kind == kind && now - vary_flash_t_ < kVaryFlashNs) return pad_light(mix(hue, kWhite, 0.5f), kFull);
            if (v.vary_kind == kind) return pad_light(hue, 0.5f + 0.5f * beat_pulse);
            if (del_ && v.vary_kind != 0) return pad_light(mix(hue, palette::kDelete, 0.6f), kDim);
            return pad_light(hue, 0.15f);
        }
        if (n == kThrowPad)   // THROW (WM16): a dim send colour; full while held
            return pad_light(kThrowHue, throw_track_ >= 0 ? kFull : 0.15f);
        if (n == kLockPad)   // LOCK (SQ9a): dim; a sound kept in scene 8 glows, breathing while it waits to swap
            return pad_light(kLockHue, v.version >= 58 && v.lock_on ? 0.45f + 0.35f * beat_pulse : 0.15f);
        if (n == kLiveRndPad) {   // LIVE RND (SQ9): the selected track plays at random: lit; any other: a hint
            bool any = false;
            if (v.version >= 53)
                for (int t = 0; t < kMaxTracks; ++t) any = any || v.live_rnd[t];
            const bool mine = v.version >= 53 && selected_ >= 0 && selected_ < kMaxTracks && v.live_rnd[selected_];
            return pad_light(kLiveRndHue, mine ? 0.7f + 0.3f * beat_pulse : any ? 0.3f : 0.15f);
        }
        if (n == kEuclidPad) return pad_light(kEuclidHue, held_ext_ == 1 ? kFull : 0.15f);   // EUCLID (SQ5)
        if (n >= 22) return Rgb{0, 0, 0};
        // Effects: the one heard at its amount (a glide shows), latched breathing; the rest dim.
        const int slot = n - 8 < 12 ? n - 8 + 1 : n - 8 + 2;
        const Rgb8 hue = n < 16 ? kFxHueA : kFxHueB;
        float level = 0.12f;
        if (v.perf_fx == slot && v.perf_amount > 0) {
            level = 0.3f + 0.7f * float(v.perf_amount) / 127.f;
            if (perf_latched_ == slot) level *= 0.75f + 0.25f * beat_pulse;
        }
        return pad_light(level > 0.12f ? mix(hue, kWhite, 0.3f) : hue, level);
    };

    switch (peek_) {
    case Mode::Navigate: {
        // Rows 1-4: the chain's slots in their pattern's colour; the playing slot bright and
        // breathing, the next one pulsing; the first free slot glows faintly, and where an append
        // lands (NAVIGATE held, or a slot held) it pulses white. A slot held (empty or not): its
        // pad white-ish, and the patterns lit up, since the next tap puts one there. Rows 5-6: the
        // 16 patterns. Row 8 pad 1: chain playback (green = on).
        const bool edit = chain_edit();
        const bool slot_held = held_slot_ >= 0;
        const bool end_held = slot_held && held_slot_ >= v.chain_len;
        for (int i = 0; i < 32; ++i) {
            const int slot = chain_scroll_ + i;
            if (slot < v.chain_len) {
                const Rgb8 hue = palette::kTrack[v.pattern_colours[v.chain[slot] % kPatternSlots] % palette::kCount];
                if (slot == held_slot_) px[i] = pad_light(mix(hue, kWhite, 0.6f), kFull);
                else if (slot == v.chain_pos) px[i] = pad_light(mix(hue, kWhite, 0.35f), v.playing ? 0.85f + 0.15f * beat_pulse : kFull);
                else if (slot == v.chain_next) px[i] = pad_light(hue, 0.25f + 0.75f * beat_pulse);
                else px[i] = pad_light(hue, del_ ? 0.3f : kDim);
                if (del_) px[i] = pad_light(mix(hue, palette::kDelete, 0.6f), kDim);
            } else if (slot == v.chain_len && (edit || end_held)) {
                px[i] = pad_light(kWhite, 0.35f + 0.3f * beat_pulse);
            } else if (slot == v.chain_len) {
                px[i] = pad_light(kWhite, 0.1f);   // where the chain goes on
            } else if (slot < kChainLen) {
                px[i] = pad_light(kWhite, 0.04f);
            }
        }
        for (int i = 0; i < 16; ++i) {   // rows 5-6: the bank of 16 LEFT / RIGHT picks (SQ3)
            const int pat = nav_bank_ * 16 + i, pad = 32 + i;
            const Rgb8 hue = palette::kTrack[v.pattern_colours[pat] % palette::kCount];
            const bool used = (v.pattern_used[pat >> 6] >> (pat & 63)) & 1u;
            if (pat == v.queued_pattern) px[pad] = pad_light(hue, 0.25f + 0.75f * beat_pulse);
            else if (pat == v.pattern) px[pad] = pad_light(mix(hue, kWhite, 0.35f), kFull);
            else px[pad] = pad_light(hue, edit || slot_held ? kMid : (used ? kDim : 0.12f));
        }
        px[56] = v.chain_on ? pad_light(palette::kTrack[4], v.playing ? 0.8f + 0.2f * beat_pulse : kFull)
                            : pad_light(palette::kTrack[4], 0.15f);
        if (del_) px[56] = pad_light(palette::kDelete, kDim);
        break;
    }
    case Mode::StepSeq:
        for (int s = 0; s < 32; ++s) step_cell(selected_, step_page_ * 32 + s, s, true);   // LAUNCH 1 / 2: the page
        for (int r = 4; r < 8; ++r)
            for (int c = 0; c < 8; ++c) key_cell(r * 8 + c, 7 - r, c);
        break;
    case Mode::Matrix:
        for (int r = 0; r < 8; ++r) {
            const int t = track_bank_ * 8 + r;
            if (t >= ntracks) continue;
            for (int c = 0; c < 8; ++c) {
                step_cell(t, step_window_ * 8 + c, r * 8 + c, true);
                // The selected track's empty steps glow a little more, so the row reads as selected.
                if (t == selected_ && !(trig_[t] & (1ull << (step_window_ * 8 + c))) &&
                    step_window_ * 8 + c < (length_[t] ? length_[t] : 16) && !(v.playing && v.tracks[t].playing_step == step_window_ * 8 + c))
                    px[r * 8 + c] = pad_light(track_hue(v, t), 0.3f);
            }
        }
        break;
    case Mode::Note:
        if (key_layout() == 1) {
            // The drum layout (LV31): a column a track in its colour, brighter towards the top row
            // (the louder hit); a muted track grey; a pad held white-ish; the column lights up as
            // its track plays a hit; tracks past the project's count dark.
            for (int c = 0; c < 8; ++c) {
                const int t = track_bank_ * 8 + c;
                if (t >= ntracks) continue;
                const Rgb8 hue = mute_[t] ? Rgb8{90, 90, 90} : track_hue(v, t);
                const bool hit = v.playing && now - trig_seen_t_[t] < 90 * kMs;
                for (int r = 0; r < 8; ++r) {
                    const int pad = r * 8 + c, rfb = 7 - r;
                    float level = 0.12f + 0.5f * float(rfb) / 7.f;
                    if (hit) level = level + 0.25f > 1.f ? 1.f : level + 0.25f;
                    px[pad] = pads_[pad].active ? pad_light(mix(hue, kWhite, 0.5f), kFull) : pad_light(hue, level);
                }
            }
            break;
        }
        for (int r = 0; r < 8; ++r)
            for (int c = 0; c < 8; ++c) key_cell(r * 8 + c, 7 - r, c);
        break;
    case Mode::Clip:
        // The live layout (LV28): columns 3-8 MASTER's performance pads, lit as on MASTER.
        for (int pad = 0; pad < 64; ++pad)
            if (pad % 8 > 1) px[pad] = clip_master_pad(pad) >= 0 ? master_pad(clip_master_pad(pad)) : Rgb{0, 0, 0};
        for (int c = 0; c < 2; ++c)   // columns 1-2: the bank of 16, a column a letter (UP / DOWN)
            for (int r = 0; r < 8; ++r) {
                const int pat = nav_bank_ * 16 + c * 8 + r, pad = r * 8 + c;
                // The pattern's own colour (EngineView v5), so GROOVE on the pad is GROOVE on the screen.
                const Rgb8 hue = palette::kTrack[v.pattern_colours[pat] % palette::kCount];
                const bool used = (v.pattern_used[pat >> 6] >> (pat & 63)) & 1u;
                const bool clip_scope = held_track_ >= 0 && v.version >= 48;   // CL9: COPY / DELETE act on the held track's clip
                const bool clip_has = clip_scope && ((v.clip_used[pat >> 6] >> (pat & 63)) & 1u);
                if (copy_ && copy_src_ == pat && (!clip_scope || copy_src_track_ == held_track_)) px[pad] = pad_light(kWhite, fast_flash(now));
                else if (del_ && (clip_scope ? clip_has : used)) px[pad] = pad_light(palette::kDelete, kDim);
                else if (clip_scope) {
                    // LV37: a track's select button held: the pads are that track's clips. The one it
                    // plays is the brightest (the pattern's own while it is on its row), a queued one
                    // pulses, the clips with steps show in their colour, the rest are dark (launching
                    // an empty clip is silence). A follow action marks a clip with a white edge.
                    const int ct = held_track_;
                    const bool has = (v.clip_used[pat >> 6] >> (pat & 63)) & 1u;
                    const uint8_t cp = v.clip_pat[ct], cq = v.clip_queued[ct];
                    const bool plays = cp == kClipOwn ? pat == v.pattern : cp == pat;
                    const bool fol = (v.clip_follow[pat] & 7) != 0;
                    if (cq == pat) px[pad] = pad_light(hue, 0.25f + 0.75f * beat_pulse);
                    else if (plays) px[pad] = pad_light(mix(hue, kWhite, 0.35f), v.playing ? 0.85f + 0.15f * beat_pulse : kFull);
                    else if (has) px[pad] = pad_light(fol ? mix(hue, kWhite, 0.3f) : hue, kDim);
                    else px[pad] = pad_light(kWhite, 0.03f);
                }
                else if (pat == v.queued_pattern) px[pad] = pad_light(hue, 0.25f + 0.75f * beat_pulse);   // slow pulse
                // The playing pattern: its colour towards white at full, breathing on the beat, so it
                // is the brightest pad of the column whatever its hue (violet and blue read dim).
                else if (pat == v.pattern) px[pad] = pad_light(mix(hue, kWhite, 0.35f), v.playing ? 0.85f + 0.15f * beat_pulse : kFull);
                else if (used) px[pad] = pad_light(hue, kDim);
                else px[pad] = pad_light(kWhite, 0.05f);   // empty slot: a faint neutral, colour = content
            }
        break;
    case Mode::XyFx: {
        // XYFX: the whole matrix is the XY field.
        bool on = xy_held_ > 0 || xy_latched_;
        int x = 0, y = 0;
        if (on && xy_pad_ >= 0) { x = xy_pad_ % 8; y = xy_pad_ / 8; }
        else if (v.xy_on) { on = true; x = int(v.xy_x * 7.f + 0.5f); y = 7 - int(v.xy_y * 7.f + 0.5f); }
        for (int r = 0; r < 8; ++r)
            for (int c = 0; c < 8; ++c) {
                float level = 0.07f;
                if (on && (r == y || c == x)) level = 0.3f;
                px[r * 8 + c] = pad_light(kXyHue, level);
            }
        if (on) px[y * 8 + x] = pad_light(mix(kXyHue, kWhite, 0.5f), xy_latched_ && !xy_held_ ? 0.6f + 0.4f * beat_pulse : kFull);
        break;
    }
    case Mode::Master:
        // WM10: CLIP's live shape (columns 3-8 through clip_master_pad), row 1 column 1 JAM REC.
        for (int pad = 0; pad < 64; ++pad) {
            const int mp = master_live_pad(pad);
            px[pad] = mp >= 0 ? master_pad(mp) : Rgb{0, 0, 0};
        }
        if (v.version >= 47) {   // the input looper (SM19): row 4, columns 3-5
            // LOOP: dim green idle; armed amber on the beat; recording red; playing green on the beat;
            // overdubbing red on the beat; a grid loop waiting for its bar line, amber
            Rgb p = pad_light(kLoopHue, 0.12f);
            if (v.il_state == 1) p = pad_light(kQueuedHue, 0.25f + 0.75f * beat_pulse);
            else if (v.il_state == 2) p = pad_light(kKillHue, kFull);
            else if (v.il_state == 4) p = pad_light(kKillHue, 0.55f + 0.45f * beat_pulse);
            else if (v.il_state == 3)
                p = (v.il_flags & kInLoopFlagWaiting) ? pad_light(kQueuedHue, 0.4f + 0.3f * beat_pulse)
                                                      : pad_light(kLoopHue, 0.75f + 0.25f * beat_pulse);
            px[26] = p;
            // UNDO: dim amber, brighter while there is a layer to take off (REDO: with SHIFT)
            px[27] = pad_light(kQueuedHue, shift_ ? ((v.il_flags & kInLoopFlagRedo) ? kMid : 0.06f)
                                                  : (v.il_layers > 1 || v.il_state == 4 ? kMid : (v.il_layers ? 0.25f : 0.06f)));
            // MUTE: dim; lit while muted
            px[28] = pad_light(kLoopHue, (v.il_flags & kInLoopFlagMuted) ? kFull : (v.il_layers ? 0.25f : 0.06f));
        }
        break;
    case Mode::Mixer:
        for (int c = 0; c < 8; ++c) {
            const int t = track_bank_ * 8 + c;
            if (t >= ntracks) continue;
            const TrackView& tv = v.tracks[t];
            const Rgb8 hue = mute_[t] ? Rgb8{90, 90, 90} : track_hue(v, t);
            const MixPage mp = mix_page();
            if (mp == MixPage::Level) {
                const int cap = int(tv.level * 7.f + 0.5f);           // fader position on the pads
                for (int r = 0; r < 8; ++r) {
                    const int rfb = 7 - r;
                    float level = 0.f;
                    if (rfb <= cap) level = kGhost + 0.25f;
                    if (float(rfb) / 7.f <= tv.meter && rfb <= cap && tv.meter > 0.02f) level = kFull;   // meter inside the fader
                    Rgb8 col = hue;
                    if (rfb == cap) { col = mix(hue, kWhite, 0.35f); level = level < kMid ? kMid : level; }
                    px[r * 8 + c] = pad_light(col, level);
                }
            } else if (mp == MixPage::Pan) {
                // Bipolar: lit from the centre (between rows 4 and 5) to the pan position; the
                // position itself bright. Centred = both centre pads at mid, so "centre" is visible.
                const float pan = v.pan[t];
                const int pos = int(pan * 7.f + 0.5f);
                const bool centre = pan > 0.46f && pan < 0.54f;
                for (int r = 0; r < 8; ++r) {
                    const int rfb = 7 - r;
                    float level = 0.06f;
                    if (centre) level = (rfb == 3 || rfb == 4) ? kMid : 0.06f;
                    else if ((pan > 0.5f && rfb >= 4 && rfb <= pos) || (pan < 0.5f && rfb <= 3 && rfb >= pos)) level = kGhost + 0.25f;
                    Rgb8 col = hue;
                    if (!centre && rfb == pos) { col = mix(hue, kWhite, 0.35f); level = kFull; }
                    px[r * 8 + c] = pad_light(col, level);
                }
            } else if (mp == MixPage::Group) {   // FX11: the pad at the track's group lit, bottom row none
                const int g = v.version >= 47 ? v.group_of[t] : 0;
                static constexpr Rgb8 kGroupHue[kGroupBuses] = {{255, 150, 20}, {80, 200, 255}, {190, 120, 255}, {120, 255, 170}};
                for (int r = 0; r < 8; ++r) {
                    const int rfb = 7 - r;   // 0 none, 1..4 G1..G4, above: nothing
                    if (rfb > kGroupBuses) { px[r * 8 + c] = Rgb{0, 0, 0}; continue; }
                    const Rgb8 col = rfb == 0 ? Rgb8{200, 200, 200} : kGroupHue[rfb - 1];
                    px[r * 8 + c] = pad_light(col, rfb == g ? kFull : 0.12f);
                }
            } else if (mp == MixPage::Choke) {   // SN11: as GROUP, four groups, bottom row none
                const int g = v.version >= 60 ? v.choke_of[t] : 0;
                static constexpr Rgb8 kChokeHue[kChokeGroups] = {{255, 90, 90}, {255, 200, 60}, {90, 220, 255}, {200, 120, 255}};
                for (int r = 0; r < 8; ++r) {
                    const int rfb = 7 - r;   // 0 none, 1..4, above: nothing
                    if (rfb > kChokeGroups) { px[r * 8 + c] = Rgb{0, 0, 0}; continue; }
                    const Rgb8 col = rfb == 0 ? Rgb8{200, 200, 200} : kChokeHue[rfb - 1];
                    px[r * 8 + c] = pad_light(col, rfb == g ? kFull : 0.12f);
                }
            } else {
                const float sv = mix_send_value(t);
                const int cap = int(sv * 7.f + 0.5f);
                static constexpr Rgb8 kSendHue[4] = {{80, 200, 255}, {190, 120, 255}, {120, 255, 170}, {255, 190, 90}};
                const Rgb8 send_hue = mix(hue, kSendHue[(int(mp) - int(MixPage::SendA)) & 3], 0.5f);
                for (int r = 0; r < 8; ++r) {
                    const int rfb = 7 - r;
                    float level = sv > 0.01f && rfb <= cap ? kGhost + 0.25f : 0.05f;
                    Rgb8 col = send_hue;
                    if (sv > 0.01f && rfb == cap) { col = mix(send_hue, kWhite, 0.35f); level = kFull; }
                    px[r * 8 + c] = pad_light(col, level);
                }
            }
        }
        break;
    case Mode::Menu: render_menu_pads(px, now); break;   // menu.cpp
    }
    // The machine browser (14 §7 MR6): its category and machine levels over the mode's pads.
    if (xpm_preview()) {
        for (int pad = 0; pad < 64; ++pad) key_cell(pad, 7 - pad / 8, pad % 8);
    } else if (browse_) render_browse_pads(px, now);
    if (fx_picker()) render_fx_pads(px, now);   // FX4: Q1 held on a slot bank, over everything

    // A scene held: row 1 is the 8 stored scenes (the STRATA port). The held side's scene bright,
    // the other side's mid, a scene that stores something dim; a pick waiting for the line pulses.
    if (held_scene_ >= 0) {
        const Rgb8 kSceneHue = palette::kTrack[10];
        for (int s = 0; s < 8; ++s) {
            const bool used = (v.scene_slots_used >> s) & 1u;
            float level = used ? kDim : 0.05f;
            Rgb8 c = kSceneHue;
            if (v.scene_ab[1 - held_scene_] == s) level = kMid;
            if (v.scene_ab[held_scene_] == s) { c = mix(kSceneHue, kWhite, 0.4f); level = kFull; }
            if (v.scene_pick_side == held_scene_ && v.scene_pick_slot == s) level = 0.25f + 0.75f * beat_pulse;
            px[s] = pad_light(c, level);
        }
    }

    // One-shot flashes on top: red for delete, white for copy / confirm, ~250 ms.
    for (int i = 0; i < 64; ++i) {
        if (!flash_kind_[i]) continue;
        const float age = float(double(now - flash_t_[i]) / 1e6);
        if (age > 250.f) { flash_kind_[i] = 0; continue; }
        const float k = 1.f - age / 250.f;
        px[i] = pad_light(flash_kind_[i] == 1 ? palette::kDelete : kWhite, 0.3f + 0.7f * k);
    }
    // DELETE armed (D2): the target's pad flashes red fast until the second press or kArmS.
    if (del_armed_live(now) && del_armed_pad_ >= 0 && del_armed_pad_ < 64 &&
        ((peek_ == Mode::Clip && (del_armed_ == 1 || del_armed_ == 4)) || (peek_ == Mode::Navigate && del_armed_ == 3)))
        px[del_armed_pad_] = pad_light(palette::kDelete, blink(now, 62) ? 1.f : 0.3f);
}

// ---------------------------------------------------------------- button LEDs

void StepMap::render_leds(SurfaceOut& out, uint64_t now) {
    const EngineView& v = view_;
    Led* L = out.leds;
    for (int i = 0; i < int(Control::kControlCount); ++i) L[i] = Led::Off;
    auto set = [&](Control c, Led l) { L[uint16_t(c)] = l; };
    auto on_dim = [&](Control c, bool on) { set(c, on ? Led::On : Led::Dim); };
    const int ntracks = v.track_count ? v.track_count : kBankTracks;

    // Modes: every mode button glows dim (available), the one in force is full (08 §10).
    const struct { Control c; Mode m; } modes[] = {
        {Control::StepSeq, Mode::StepSeq}, {Control::Matrix, Mode::Matrix}, {Control::Note, Mode::Note},
        {Control::Clip, Mode::Clip}, {Control::LaunchMode, Mode::Clip}, {Control::Mixer, Mode::Mixer},
        {Control::Master, Mode::Master}, {Control::Menu, Mode::Menu},
    };
    for (const auto& m : modes) on_dim(m.c, peek_ == m.m);
    // RESET PERFORM waits for the launch line (LV30): MASTER blinks on the eighths, as STOP ALL.
    if (v.perf_reset_pending) set(Control::Master, std::fmod(beat_phase(now) * 2.f, 1.f) < 0.5f ? Led::On : Led::Dim);
    // XYFX has no button [V:S18]: it is SHIFT + NAVIGATE [A61], so NAVIGATE blinks fast while XYFX is
    // on (the chain's slow blink stays distinct).
    if (peek_ == Mode::XyFx) set(Control::Navigate, blink(now, 125) ? Led::On : Led::Dim);
    else set(Control::Navigate, peek_ == Mode::Navigate ? Led::On : (v.chain_on && blink(now, 600) ? Led::On : Led::Dim));
    // ARP: on while the selected track's arp plays; blinking while its page is open (held or latched).
    set(Control::Arp, arp_held_ || arp_page_ ? (blink(now, 100) ? Led::On : Led::Dim) : v.arp_on ? Led::On : Led::Dim);
    // SHIFT + NOTE / STEP SEQ latched the note settings: the button that opened it blinks.
    if (note_page_) {
        set(Control::Note, blink(now, 250) ? Led::On : (peek_ == Mode::Note ? Led::On : Led::Dim));
        set(Control::StepSeq, blink(now, 250) ? Led::On : (peek_ == Mode::StepSeq ? Led::On : Led::Dim));
    }
    on_dim(Control::Load, peek_ == Mode::Menu || browse_);   // lit: the project list or the preset browser
    on_dim(Control::Save, v.project_dirty || peek_ == Mode::Menu);   // lit: unsaved edits
    if (v.recovery && peek_ != Mode::Menu) set(Control::Menu, blink(now, 400) ? Led::On : Led::Dim);   // autosave on offer
    if (v.proj_queued) set(Control::Menu, beat_phase(now) < 0.25f ? Led::On : Led::Dim);   // a project waits for the line (D1)

    // KNOBS shows the bank: dim, full, slow blink, fast blink (08 §5); in MIXER the mixer page
    // (level, pan, send A, send B) the same way. Off when the page has no banks.
    {
        const Led b[4] = {Led::Dim, Led::On, blink(now, 300) ? Led::On : Led::Off, blink(now, 100) ? Led::On : Led::Off};
        if (knob_page() == KnobPage::Track) set(Control::Knobs, b[qlink_bank_ & 3]);
        else if (knob_page() == KnobPage::Mixer) set(Control::Knobs, b[mix_page_ < 4 ? mix_page_ : 3]);   // SEND C, D: fast
        else if (knob_page() == KnobPage::Master) set(Control::Knobs, b[master_bank_ & 1]);
        else if (knob_page() == KnobPage::Perform) set(Control::Knobs, b[2]);
        else if (knob_page() == KnobPage::FxSlot) set(Control::Knobs, b[3]);   // FX4: a slot bank, fast
        if (view_.macro_learn >= 0) set(Control::Knobs, fast_flash(now) > 0.5f ? Led::On : Led::Off);   // learning
    }

    on_dim(Control::Shift, shift_);
    on_dim(Control::Delete, del_);
    on_dim(Control::Copy, copy_);
    on_dim(Control::Select, select_);
    on_dim(Control::Edit, edit_ || edit_held_);
    // UNDO is lit while it has something to take back, a project switch included (D1).
    set(Control::Undo, shift_ ? (v.redo_depth ? Led::Dim : Led::Off) : (v.undo_depth || v.proj_undo_back ? Led::Dim : Led::Off));
    if (shift_ && v.redo_depth) set(Control::Undo, Led::On);

    // Transport and tempo.
    on_dim(Control::Play, playing_);
    if (v.engine_restarted && !playing_) set(Control::Play, blink(now, 300) ? Led::On : Led::Dim);   // D7: PLAY resumes
    on_dim(Control::Stop, !playing_);
    // REC: flashing while recording; on the beat during a count-in; steady when armed and stopped.
    if (v.count_in_left) set(Control::Rec, beat_phase(now) < 0.2f ? Led::On : Led::Off);
    else if (rec_page_) set(Control::Rec, blink(now, 250) ? Led::On : Led::Dim);   // its settings are open
    else set(Control::Rec, recording_ && rec_mode_ != 2 ? (playing_ ? (blink(now, 125) ? Led::On : Led::Dim) : Led::On) : Led::Dim);
    // No OVERDUB or METRONOME button [V:S18]: overdub is a record setting, the click lives in the
    // tempo page (SHIFT + TAP TEMPO), which blinks TAP TEMPO while open.
    if (click_page_) set(Control::TapTempo, blink(now, 250) ? Led::On : Led::Dim);
    else set(Control::TapTempo, tap_held_ || beat_phase(now) < 0.12f ? Led::On : Led::Dim);
    // STOP ALL: blinks on the eighths while it waits for the launch line, steady while everything is stopped.
    set(Control::StopAll, v.stop_all_pending ? (std::fmod(beat_phase(now) * 2.f, 1.f) < 0.5f ? Led::On : Led::Dim)
                          : v.all_stopped ? Led::On : Led::Dim);

    // Assign row function buttons, and the rows.
    const Control fn[4] = {Control::Mute, Control::Solo, Control::RecArm, Control::ClipStop};
    for (int i = 0; i < 4; ++i) on_dim(fn[i], int(assign_peek_) == i);
    // LV22: SOLO sets the cue (SHIFT + SOLO): the button flashes while it does.
    if (v.version >= 53 && v.solo_cue) set(Control::Solo, blink(now, 250) ? Led::On : Led::Dim);
    for (int i = 0; i < 8; ++i) {
        const int t = track_bank_ * 8 + i;
        if (t >= ntracks) continue;
        set(track_sel(i), t == selected_ ? Led::On : Led::Dim);
        if (del_armed_ == 2 && del_armed_idx_ == t && del_armed_live(now))   // DELETE armed (D2)
            set(track_sel(i), blink(now, 62) ? Led::On : Led::Off);
        const bool trig_now = now - trig_seen_t_[t] < 80 * kMs && v.playing;
        Led a = Led::Off;
        // A pending (quantized) flip alternates between now and the target on the eighth notes,
        // so the row says "this one changes at the line" without the screen.
        const bool eighth = std::fmod(beat_phase(now) * 2.f, 1.f) < 0.5f;
        switch (assign_peek_) {
        case Assign::Mute: {
            const bool muted = (pend_mute_ >> t) & 1u ? (eighth ? mute_[t] : !mute_[t]) : mute_[t];
            a = muted ? Led::Off : (trig_now && !((pend_mute_ >> t) & 1u) ? Led::Dim : Led::On);   // lit = audible
            break;
        }
        case Assign::Solo: {
            const bool soloed = (pend_solo_ >> t) & 1u ? (eighth ? solo_[t] : !solo_[t]) : solo_[t];
            a = soloed ? Led::On : Led::Dim;
            if (v.version >= 53 && v.solo_cue) a = (v.cue_mask >> t) & 1u ? Led::On : Led::Dim;   // the cue's tracks
            break;
        }
        case Assign::RecArm: a = t == record_track() ? (recording_ && blink(now, 125) ? Led::Dim : Led::On) : Led::Dim; break;
        case Assign::ClipStop: a = clipstop_[t] ? Led::Off : (trig_now ? Led::On : Led::Dim); break;
        }
        set(track_assign(i), a);
    }

    // SHIFT held: the launch-quantize row shows its printed values, the one in force lit [A63].
    if (shift_) {
        for (int i = 0; i < 8; ++i) {
            const Control c = open::kLaunchQuantizeOnSelectRow ? track_sel(i) : track_assign(i);
            set(c, open::kLaunchQuantizeOrder[i] == v.launch_quantize ? Led::On : Led::Dim);
        }
    }

    // The two track rows are RGB buttons (spikes/surface check 12; UI14, the owner 2026-12-13), lit in
    // colour like pads; the Led states above stay for the tests and the views. The select row: each
    // track in its own colour, the selected one bright towards white, the rest low. The assign row
    // reads at a glance whatever its function: muted orange, soloed blue, audible a low green that
    // flashes with the track's trigs; in MUTE the mutes are full and the solos low, in SOLO the
    // reverse; a flip waiting for the launch line alternates on the eighths. REC ARM: the record
    // target red (fast while recording); CLIP STOP: playing tracks white on their trigs, stopped dark.
    {
        constexpr Rgb8 kMuteHue{255, 80, 0}, kSoloHue{30, 110, 255}, kLiveHue{40, 220, 70}, kArmHue{255, 20, 20};
        const bool eighth = std::fmod(beat_phase(now) * 2.f, 1.f) < 0.5f;
        for (int i = 0; i < 8; ++i) {
            const int t = track_bank_ * 8 + i;
            Rgb& sel = out.rows[i];
            Rgb& as = out.rows[8 + i];
            sel = as = Rgb{0, 0, 0};
            if (t >= ntracks) continue;
            const Rgb8 hue = track_hue(v, t);
            sel = t == selected_ ? pad_light(mix(hue, kWhite, 0.35f), kFull) : pad_light(hue, 0.22f);
            if (del_armed_ == 2 && del_armed_idx_ == t && del_armed_live(now))   // DELETE armed (D2)
                sel = blink(now, 62) ? pad_light(kKillHue, kFull) : Rgb{0, 0, 0};
            if (held_scene_ >= 0 && v.version >= 51) {   // LV38: ASSIGN A / B held: the tracks' sides
                const uint8_t sd = v.xf_side[t], want = held_scene_ == 0 ? kXfA : kXfB;
                sel = sd == want ? pad_light(mix(hue, kWhite, 0.5f), kFull) : sd != 0 ? pad_light(hue, 0.4f) : pad_light(hue, 0.08f);
            }
            const bool trig_now = now - trig_seen_t_[t] < 80 * kMs && v.playing;
            const bool muted = (pend_mute_ >> t) & 1u ? (eighth ? mute_[t] : !mute_[t]) : mute_[t];
            const bool soloed = (pend_solo_ >> t) & 1u ? (eighth ? solo_[t] : !solo_[t]) : solo_[t];
            switch (assign_peek_) {
            case Assign::Mute: case Assign::Solo: {
                const bool solo_fn = assign_peek_ == Assign::Solo;
                if (solo_fn && v.version >= 53 && v.solo_cue) {   // LV22: the cue's tracks in the cue hue
                    constexpr Rgb8 kCueHue{230, 60, 230};
                    as = (v.cue_mask >> t) & 1u ? pad_light(kCueHue, kFull) : pad_light(kCueHue, 0.12f);
                } else if (soloed) as = pad_light(kSoloHue, solo_fn ? kFull : 0.4f);
                else if (muted) as = pad_light(kMuteHue, solo_fn ? 0.4f : kFull);
                else as = pad_light(kLiveHue, trig_now ? kMid : 0.18f);
                break;
            }
            case Assign::RecArm:
                as = t == record_track() ? pad_light(kArmHue, recording_ && blink(now, 125) ? 0.3f : kFull) : pad_light(kArmHue, 0.1f);
                break;
            case Assign::ClipStop:
                as = clipstop_[t] ? Rgb{0, 0, 0} : pad_light(kWhite, trig_now ? kMid : 0.15f);
                break;
            }
        }
        if (shift_) {   // the launch-quantize values [A63]: the one in force white, the rest low
            for (int i = 0; i < 8; ++i) {
                Rgb& r = out.rows[open::kLaunchQuantizeOnSelectRow ? i : 8 + i];
                r = pad_light(kWhite, open::kLaunchQuantizeOrder[i] == v.launch_quantize ? kFull : 0.12f);
            }
        }
    }

    // Launch column.
    if (peek_ == Mode::StepSeq || peek_ == Mode::Matrix) {   // the step page shown: on; held (length): blinking
        const int page = peek_ == Mode::Matrix ? step_window_ / 4 : step_page_;
        for (int i = 0; i < 2; ++i)
            set(launch(i), length_hold_ && (held_launch_ & (1u << i)) ? (blink(now, 100) ? Led::On : Led::Dim)
                                                                        : page == i ? Led::On : Led::Dim);
    }
    if (peek_ == Mode::Note) {   // NOTE REPEAT (the STRATA port): on latched, blinking while held; RATE dim
        set(launch(0), roll_down_ ? (blink(now, 100) ? Led::On : Led::Dim) : roll_latched_ ? Led::On : Led::Dim);
        set(launch(1), Led::Dim);
    }
    set(launch(2), v.fill || fill_latched_ || (held_launch_ & 4) ? Led::On : Led::Dim);
    // Scenes: on = the crossfader is at that side, dim = the scene stores something, off = empty.
    for (int s = 0; s < 2; ++s) {
        const bool near = s == 0 ? v.crossfader < 0.34f : v.crossfader > 0.66f;
        const bool used = (v.scene_used >> s) & 1u;
        set(launch(3 + s), held_scene_ == s ? (blink(now, 100) ? Led::On : Led::Dim) : near ? Led::On : used ? Led::Dim : Led::Off);
    }
    const int rates[3] = {8, 16, 32};
    for (int i = 0; i < 3; ++i) on_dim(launch(5 + i), v.repeat == rates[i] || (held_launch_ & (1u << (5 + i))));
    // NAVIGATE: LAUNCH 1 is the chain's on / off.
    if (peek_ == Mode::Navigate) on_dim(launch(open::kChainToggleLaunch), v.chain_on);
    // CLIP steers the song (WM3-WM5): LAUNCH 1 HOLD on while it holds, alternating on the eighths
    // while BACK TO SONG waits, flashing while ARR REC is armed or taking; LAUNCH 2 NEXT alternating
    // while it waits. Dim with the chain on, off without one (they do nothing then; ARR REC still works).
    if (peek_ == Mode::Clip) {
        const uint8_t f = v.version >= 39 ? v.song_flags : 0;
        const bool song = v.chain_on && v.chain_len > 0;
        const bool eighth = std::fmod(beat_phase(now) * 2.f, 1.f) < 0.5f;
        if (f & (kSongFlagArmed | kSongFlagTaking | kSongFlagAutoArmed | kSongFlagAutoRec)) set(launch(0), blink(now, 62) ? Led::On : Led::Dim);
        else if (f & kSongFlagBack) set(launch(0), eighth ? Led::On : Led::Dim);
        else set(launch(0), (f & kSongFlagHold) ? Led::On : song ? Led::Dim : Led::Off);
        set(launch(1), (f & kSongFlagNext) ? (eighth ? Led::On : Led::Dim) : song ? Led::Dim : Led::Off);
    }
    // ASSIGN A / B are the scenes [A62]: the same picture as LAUNCH 4 / 5.
    set(Control::AssignA, L[uint16_t(launch(3))]);
    set(Control::AssignB, L[uint16_t(launch(4))]);

    // Arrows: dim where they can move; SHIFT + RIGHT (or DOWN in MATRIX) at the last bank blinks: "add a bank".
    const int last = banks() - 1;
    const bool matrix = peek_ == Mode::Matrix;
    const Control bank_prev = matrix ? Control::Up : Control::Left, bank_next = matrix ? Control::Down : Control::Right;
    set(bank_prev, track_bank_ > 0 ? Led::Dim : Led::Off);
    set(bank_next, track_bank_ < last ? Led::Dim : Led::Off);
    if (shift_ && track_bank_ == last && ntracks + kBankTracks <= kMaxTracks) set(bank_next, blink(now, 150) ? Led::On : Led::Off);
    if (matrix) {
        set(Control::Left, step_window_ > 0 ? Led::Dim : Led::Off);
        set(Control::Right, step_window_ < kTrackSteps / 8 - 1 ? Led::Dim : Led::Off);
    } else if (peek_ == Mode::Clip) {   // the bank of 16 (LV28); lit towards the playing or queued pattern
        const int want = v.queued_pattern != 255 ? v.queued_pattern / 16 : v.pattern / 16;
        set(Control::Up, nav_bank_ > 0 ? (want < nav_bank_ ? Led::On : Led::Dim) : Led::Off);
        set(Control::Down, nav_bank_ < kPatternSlots / 16 - 1 ? (want > nav_bank_ ? Led::On : Led::Dim) : Led::Off);
    } else if (peek_ == Mode::Navigate) {   // the bank of 16
        set(Control::Left, nav_bank_ > 0 ? Led::Dim : Led::Off);
        set(Control::Right, nav_bank_ < kPatternSlots / 16 - 1 ? Led::Dim : Led::Off);
    } else if (xpm_kind() == 1 && (peek_ == Mode::Note || peek_ == Mode::StepSeq || xpm_preview())) {
        set(Control::Up, xpm_page_ == 0 && xpm_upper() ? Led::Dim : Led::Off);
        set(Control::Down, xpm_page_ == 1 ? Led::Dim : Led::Off);
    } else if (peek_ == Mode::StepSeq || (peek_ == Mode::Note && key_layout() != 1)) {   // drums: no octave
        set(Control::Up, octave_ < 8 ? Led::Dim : Led::Off);
        set(Control::Down, octave_ > 0 ? Led::Dim : Led::Off);
    }
}

// OLEDs: render_oleds is in oled_pages.cpp.

}  // namespace kern::step
