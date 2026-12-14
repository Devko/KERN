// KERN UI: what the screen draws from. One copy of each view per frame (read through the seqlocks
// by data/link.cpp) plus the derived, interpolated time base: the engine publishes about 60 times
// a second, the playhead must move smoothly at the display's rate, so the UI runs its own clock
// between publishes and phase-locks it to the published position (Playhead).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include "ipc/shm.hpp"

namespace kern::ui {

constexpr double kRate = 44100.0;

// Musical position of an EngineView as sixteenths since the top. The view's counters are a
// bar.beat.sixteenth display in the project's meter (SQ13; bar from 0, beat 0..num-1, sixteenth
// 0..beat16-1; 4/4 for a view without a meter).
inline uint64_t position16(const EngineView& ev) {
    const uint32_t beat16 = uint32_t(view_beat16(ev));
    return uint64_t(ev.bar) * uint64_t(view_bar16(ev)) + uint64_t(ev.beat % uint32_t(view_meter_num(ev))) * beat16 +
           uint64_t(ev.sixteenth % beat16);
}

// Continuous playhead in sixteenths. The UI advances it with the tempo every frame and keeps it
// inside the published sixteenth [s, s + 1): it never runs backwards except on a real jump
// (stop, restart, pattern reset), and a late publish only holds it at the edge for a moment.
class Playhead {
public:
    void publish(double now, uint64_t frame, uint64_t pos16, float bpm, bool playing) {
        frame_pub_ = double(frame);
        t_pub_ = now;
        bpm_ = bpm;
        if (!playing) {
            playing_ = false;
            pos_ = double(pos16);
            s_ = pos16;
            return;
        }
        if (!playing_ || pos16 < s_ || pos16 > s_ + 4) {
            pos_ = double(pos16);   // start or jump: snap
        } else if (pos16 != s_) {
            // The boundary just passed: the true position is s + (time since boundary), on average
            // half a publish interval in. Pull gently towards that, never backwards past s.
            const double expect = double(pos16) + 0.5 * publish_dt_ * rate16();
            pos_ += 0.25 * (expect - pos_);
            pos_ = std::max(pos_, double(pos16));
        }
        if (t_prev_pub_ > 0) publish_dt_ = std::clamp(now - t_prev_pub_, 0.004, 0.05);
        t_prev_pub_ = now;
        s_ = pos16;
        playing_ = true;
        pos_ = std::clamp(pos_, double(s_), double(s_) + 0.999);
    }
    void advance(double now) {
        const double dt = std::clamp(now - t_adv_, 0.0, 0.1);
        t_adv_ = now;
        if (!playing_) return;
        pos_ = std::clamp(pos_ + dt * rate16(), double(s_), double(s_) + 0.999);
    }
    double pos() const { return pos_; }            // sixteenths since the top
    double frac() const { return pos_ - double(s_); }   // 0..1 within the published sixteenth
    bool playing() const { return playing_; }
    // Engine frame counter now (for trig-flash ages); held at most 100 ms past the last publish.
    double frame(double now) const { return frame_pub_ + std::clamp(now - t_pub_, 0.0, 0.1) * kRate; }
    double rate16() const { return double(bpm_) / 60.0 * 4.0; }

private:
    double pos_ = 0, frame_pub_ = 0, t_pub_ = 0, t_adv_ = 0, t_prev_pub_ = 0;
    double publish_dt_ = 1.0 / 60.0;
    uint64_t s_ = 0;
    float bpm_ = 120.f;
    bool playing_ = false;
};

// Position inside the pattern cycle in sixteenths, continuous: the published phase gives the step,
// the UI clock's fraction the part of it that has passed since. The engine switches a queued
// pattern when the cycle wraps (engine.cpp: at the longest track's length).
inline double cycle_position(float bar_phase, int cycle_len, double frac) {
    const double step = std::floor(double(bar_phase) * cycle_len + 1e-3);
    return std::clamp(step + std::clamp(frac, 0.0, 0.999), 0.0, double(cycle_len) - 1e-3);
}
// How far through its step a track is, 0..0.999, from the UI clock's position in sixteenths: a
// step lasts speed_div / speed_per16 sixteenths (views.hpp). REV counts down; PING and RND sit in the
// middle (the view does not say which way PING goes).
inline double step_fraction(int speed, int mode, double pos16) {
    const double s16 = std::floor(pos16), frac = std::clamp(pos16 - s16, 0.0, 0.999);
    double f = frac;
    if (speed_per16(speed) > 1) f = frac * speed_per16(speed) - std::floor(frac * speed_per16(speed));
    else if (const int d = speed_div(speed); d > 1) f = (std::fmod(s16, double(d)) + frac) / double(d);
    if (mode == kPlayRev) f = 1.0 - f;
    else if (mode != kPlayFwd) f = 0.5;
    return std::clamp(f, 0.0, 0.999);
}
// Countdown to the switch: whole beats left (4 sixteenths, rounded up: "3, 2, 1"), bars left.
// SQ13: a beat and a bar of the project's meter, in sixteenths (4 and 16 in 4/4).
inline int beats_left(double sixteenths, int beat16 = 4) { return std::max(1, int(std::ceil(sixteenths / double(beat16) - 1e-6))); }
inline int bars_left(double sixteenths, int bar16 = 16) { return std::max(1, int(std::ceil(sixteenths / double(bar16) - 1e-6))); }
// The 1-based bar and beat of a position in sixteenths since the top (the header's "012.3").
struct BarBeat { int bar, beat; };
inline BarBeat bar_beat_at(double pos16, int bar16 = 16, int beat16 = 4) {
    return {int(pos16 / double(bar16)) + 1, int(std::fmod(pos16, double(bar16)) / double(beat16)) + 1};
}
// The beat dots of the header: one a beat up to 8; past that a dot covers two or more beats.
inline int beat_dots(int beats) { return std::min(std::max(beats, 1), 8); }
inline int beat_dot_lit(int beat, int beats) { return beats > 8 ? (beat - 1) * 8 / beats : beat - 1; }

// The longest pattern cycle in sixteenths: kTrackSteps steps at 1/4X (SQ3 / SQ4).
constexpr int kMaxCycle = kTrackSteps * 4;
// A pattern slot from a published index (chain slots, queued pattern): 0..kPatternSlots-1.
constexpr int pattern_slot(int p) { return ((p % kPatternSlots) + kPatternSlots) % kPatternSlots; }
// The bank of 16 a pattern is in (NAVIGATE's LEFT / RIGHT, SurfaceView.pattern_bank: A1-B8 .. O1-P8)
// and the letter of 8 (A..P).
constexpr int kPatternBanks = kPatternSlots / 16;
constexpr int pattern_bank_of(int p) { return pattern_slot(p) / 16; }
constexpr int pattern_letter(int p) { return pattern_slot(p) / 8; }

struct Model {
    // Before the first publish, the views must read as "nothing held, nothing queued", not as the
    // all-zero struct (where 0 means step 1 held, pattern A1 queued, knobs just turned).
    Model() {
        ev.queued_pattern = 255;
        for (auto& t : ev.tracks) t.playing_step = 255;
        sv.held_step = sv.held_track = sv.held_scene = 255;
        for (float& s : sv.qlink_last_turn_s) s = 1e9f;
    }
    EngineView ev{};
    SurfaceView sv{};
    SurfaceOut so{};
    // The machines the engine knows (ipc/catalog.hpp, 14 MR5): names for every page and SOUND's
    // picker (ui/app/machines.hpp). generation 0: none published yet, the compiled table stands in.
    MachineCatalog catalog{};
    // Every factory preset of every machine (layout 32), for the browser's search (14 §7).
    // generation 0: none (an older engine, the demo): the search covers the machines alone.
    PresetIndex preset_index{};
    bool engine = false;        // views come from somewhere (engine or demo)
    bool online = false;        // heartbeat advancing
    bool demo = false;
    Playhead ph;
    double frame_now = 0;       // interpolated engine frame

    // Continuous step position of a track's lane playhead: the engine's step plus the
    // interpolated fraction. -1 when stopped.
    // SQ4: at 2X a step lasts half a sixteenth, at 1/2X and 1/4X two and four (the part of the step
    // gone by from the sixteenth count); REV runs right to left; PING and RND hold the step's middle
    // (the direction is not published).
    float lane_pos(int t) const {
        const TrackView& tv = ev.tracks[t];
        if (!ev.playing || tv.playing_step == 255) return -1.f;
        return float(tv.playing_step) + float(step_fraction(speed(t), play_mode(t), ph.pos()));
    }
    // SQ13: the project's time signature (ipc/views.hpp view_bar16): 16 / 4 sixteenths in 4/4.
    int bar16() const { return view_bar16(ev); }
    int beat16() const { return view_beat16(ev); }
    int beats_per_bar() const { return view_meter_num(ev); }
    BarBeat bar_beat() const { return bar_beat_at(ph.pos(), bar16(), beat16()); }
    float beat_phase() const { return float(std::fmod(ph.pos(), double(beat16())) / double(beat16())); }   // 0..1 in a beat
    float bar_phase() const { return float(std::fmod(ph.pos(), double(bar16())) / double(bar16())); }
    // Seconds since track t last triggered (large when never).
    float trig_age(int t) const {
        const uint32_t f = ev.tracks[t].last_trig_frame;
        if (f == 0) return 1e9f;
        // last_trig_frame is the low 32 bits of the frame counter: subtract modulo 2^32.
        const uint32_t d = uint32_t(uint64_t(frame_now)) - f;
        return d > 0x80000000u ? 0.f : float(double(d) / kRate);
    }
    // The pattern cycle in sixteenths: published since kViewVersion 5 (EngineView::cycle_len, where
    // the engine switches a queued pattern), since v23 (SQ3) as cycle_steps, which goes past 255 (a
    // pattern is as long as its longest track in time: 64 steps at 1/4X are 256 sixteenths); before
    // v5, the longest track (pattern_master_length).
    int cycle_len() const {
        if (ev.cycle_steps) return std::min(int(ev.cycle_steps), kMaxCycle);
        int len = 1;
        for (int t = 0; t < ev.track_count && t < kMaxTracks; ++t) len = std::max(len, int(ev.tracks[t].length));
        return std::min(len, kTrackSteps);
    }
    double cycle_pos() const {
        const int L = cycle_len();
        // v5: the engine's own steps-to-switch; the phase it implies, then the UI clock's fraction.
        const float phase = ev.cycle_steps ? float((double(L) - double(ev.switch_steps)) / double(L)) : ev.bar_phase;
        return cycle_position(phase, L, ev.playing ? ph.frac() : 0.0);
    }
    // Pattern identity (v5; 128 slots since v23, SQ3): the name ("GROOVE"; "A1" .. "P8" when none)
    // and the palette colour; whether the slot holds anything.
    const char* pattern_name(int p) const {
        static char fallback[kPatternSlots][kPatternNameLen];
        p = pattern_slot(p);
        if (ev.pattern_names[p][0]) return ev.pattern_names[p];
        default_pattern_name(p, fallback[p]);
        return fallback[p];
    }
    bool pattern_named(int p) const {   // a name other than the slot's
        char d[kPatternNameLen] = {};
        default_pattern_name(pattern_slot(p), d);
        return std::strcmp(pattern_name(p), d) != 0;
    }
    // CL2: the pattern whose clip track t plays: the one its edits and its recording address. The playing pattern's
    // unless a clip launch or a follow action moved the track (EngineView.clip_pat); a stopped track edits the playing one.
    int edit_pattern(int t) const {
        const uint8_t c = t >= 0 && t < kMaxTracks ? ev.clip_pat[t] : kClipOwn;
        return c < kPatternSlots && ev.version >= 48 ? int(c) : int(ev.pattern);
    }
    int pattern_colour(int p) const { return ev.version >= 5 ? ev.pattern_colours[pattern_slot(p)] : (p * 5) % 16; }
    bool pattern_used(int p) const { p = pattern_slot(p); return (ev.pattern_used[p >> 6] >> (p & 63)) & 1u; }
    double to_switch16() const { return double(cycle_len()) - cycle_pos(); }
    bool any_solo() const {
        for (int t = 0; t < ev.track_count && t < kMaxTracks; ++t) if (ev.tracks[t].solo) return true;
        return false;
    }
    // Performance depth (kViewVersion 6): conditions, retrigs, micro-timing of the selected track's
    // steps (kDetailTrig), the masks of every track, ARP and the chain.
    bool v6() const { return ev.version >= 6; }
    bool trig_detail() const { return v6() && (ev.detail_flags & kDetailTrig); }
    bool arp_on(int t) const { return v6() && (ev.arp_mask >> (t & 63) & 1u); }
    // What plays after the current pattern: a queued pattern (or chain jump), else the chain's next
    // slot while the chain is on; 255 = the pattern repeats.
    int next_pattern() const {
        if (ev.queued_pattern != 255) return ev.queued_pattern;
        if (v6() && ev.chain_on && ev.chain_len && ev.chain_next < ev.chain_len) return pattern_slot(ev.chain[ev.chain_next]);
        return 255;
    }
    bool next_from_chain() const { return ev.queued_pattern == 255 && next_pattern() != 255; }
    // The selected track's or any track's steps, 1-64 (SQ3, EngineView v23): bit n = step n.
    uint64_t trigs(int t) const { return ev.trig_mask64[t & 63]; }
    uint64_t locks(int t) const { return ev.lock_mask64[t & 63]; }
    uint64_t probs(int t) const { return ev.prob_mask64[t & 63]; }
    int velocity(int t, int s) const { return ev.velocity64[t & 63][s & 63]; }
    // SQ4: the track's speed (kSpeed*) and play mode (kPlay*) in the current pattern.
    int speed(int t) const { return ev.track_speed[t & 63] < kSpeeds ? ev.track_speed[t & 63] : kSpeedX1; }
    int play_mode(int t) const { return ev.track_mode[t & 63] < kPlayModes ? ev.track_mode[t & 63] : kPlayFwd; }
    // The project's step pool (EngineView v23 pool_free, pages of 16 steps): low under kPoolLowPages
    // (4096 steps, a 16th of the engine's pool), full at 0 (new steps are refused).
    static constexpr uint32_t kPoolLowPages = 256;
    bool pool_known() const { return ev.version >= 23; }
    bool pool_low() const { return pool_known() && ev.pool_free < kPoolLowPages; }
    bool pool_full() const { return pool_known() && ev.pool_free == 0; }
    const ParamView& param(int bank, int knob) const { return ev.params[(bank & 3) * 8 + (knob & 7)]; }
    int bank_first_track() const { return int(sv.track_bank) * kBankTracks; }
};

}  // namespace kern::ui
