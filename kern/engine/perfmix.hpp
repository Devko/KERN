// The performance mixer, the kill EQ's switches and the master looper, in the engine.
//
// STRATA's performance mixer (core/perffx.hpp, STRATA FEATURES.md "Performance mixer on VALUE")
// on KERN's engine: one effect at a time from a slot (sweeps, risers, echo freeze, wash, mute bus,
// tape stop, bass kill, pump, crush, noise, gate, build), an amount 0..127, and the master looper
// (1, 2, 4 or 8 bars of the finished mix from the bar line, crossfaded in by its own mix). None of
// it is saved with the project, and none of it is an edit: it is the live state of a set, and it
// carries on across a project switch (a loop can bridge two songs).
//
// Where it sits in Engine::render:
//   resolve_track   -> apply_track: the mute bus scales the fader, the risers raise the sends;
//   master_prepare  -> apply_master: the DJ filter, the feedback and decay floors, the kill EQ
//                      (the knobs are master2 LOW / MID / HIGH, the switches are kills_), and the
//                      delay freeze;
//   after the mixer -> process_mix: the looper, then the master effects (pump, crush, noise,
//                      gate), in time with the beat;
//   after repeat    -> process_out: the tape stop, which stops whatever comes out.
//
// Glide (STRATA's FX GLIDE): an amount set with Cmd::PerfFx b = 1 (a pad press or release) rides
// there over the glide length at the tempo, a ride back to rest over at most a 1/16; b = 0 (a
// Q-Link or pressure) sets it at once, and the DSP's own ~10 ms smoothing keeps that click-free.
// The rides run here, a block at a time (STRATA ran them in its UI).
#pragma once

#include <cstdint>

#include "../core/perffx.hpp"
#include "../ipc/commands.hpp"
#include "../machines/buses.hpp"
#include "../machines/chain.hpp"
#include "../machines/looper.hpp"
#include "../machines/masterfx.hpp"
#include "../machines/tapestop.hpp"
#include "../machines/track.hpp"

namespace kern {

class PerfMix {
public:
    ~PerfMix();
    // Engine::init only (allocates the looper's buffer: kLooperSeconds of int16 stereo).
    bool init(float sample_rate, bool enable_looper = true);

    // Cmd::PerfFx, PerfLooper, KillEq, PerfGlide, PerfShape. `bpm` for the glide and the looper's length.
    // Returns a toast text for the engine to show, or nullptr.
    const char* command(const Command& c, float bpm, float frames_per_bar);
    // SQ13: the bar in quarter notes (bar16 / 4; 4 in 4/4), what "1 BAR" glides and times span.
    void set_bar_beats(float beats) { bar_beats_ = beats; }

    // Once a block, before resolve_track: advances a ride and makes the plan.
    void tick(int frames, float bpm);
    // A recorded effect (the motion lane, LV34; engine/capture.cpp), before tick: it plays while no
    // effect is played by hand (none and no ride). none: nothing recorded holds here.
    void set_lane(PerfFx fx, uint8_t amount) { lane_fx_ = fx; lane_amount_ = amount; }
    PerfFx lane_fx() const { return lane_fx_; }

    // The mute bus's gain on every track's fader (1 open ... 0 shut), this block (after tick).
    float tracks_gain() const { return plan_.tracks; }
    // resolve_track: the mute bus, the send floors and the send throw on track t.
    void apply_track(int t, mach::TrackParams& bytes, mach::ChainMix& mix) const;

    // The SEND THROW (workflow review WM16), Cmd::SendThrow: while held, track t's send A (the
    // delay) rises to full in kThrowAttackMs and the delay's feedback rides towards
    // kThrowFeedback over a bar; released, the send is back in kThrowReleaseMs and the feedback
    // over two beats, so the echoes tail out. One track at a time: a throw on another track moves
    // it. Live state like the rest: not saved, not an edit; the panic ends it at once.
    void send_throw(int t, bool on);
    int throw_track() const { return throw_track_; }   // -1 once both rides are back
    bool throw_held() const { return throw_on_; }
    float throw_feedback_ride() const { return throw_fb_; }   // FX4: the ride, for a slot's FDBK on return A
    static constexpr float kThrowAttackMs = 20.0f, kThrowReleaseMs = 60.0f, kThrowFeedback = 0.85f;
    // The delay return's gain at the top of a throw: x1.6, about +4 dB on the echoes.
    static constexpr float kThrowReturnBoost = 0.6f;
    // master_prepare: the plan on the sends and the master; `eq` is the kill EQ's three knob
    // gains (0 kill .. 1 flat .. 2 +6 dB) before the switches.
    void apply_master(mach::SendSettings& s, mach::MasterSettings& m, const float eq[3], mach::Mixer& mixer);

    // After the mixer, on the interleaved stereo master. `bar` / `bar_frame`: a bar line falls in
    // this block at `bar_frame` (bar < 0: none). `beat_phase`: where in the beat the block starts,
    // 0..1; `phase_step`: per frame.
    void process_mix(float* out, int frames, bool running, int32_t bar, int32_t bar_frame,
                     float beat_phase, float phase_step);
    // After beat repeat: the tape stop, from full speed to a standstill over its TIME (AUTO: two beats).
    void process_out(float* out, int frames, float frames_per_beat);

    // The panic (STOP twice, engine/panic.cpp): an effect that keeps sound going
    // (perf_fx_panic_off) and a ride toward one stop at once, so the echo freeze, the tape stop
    // and the risers' sends let go at the next block; a take armed and not begun is dropped
    // (Looper::disarm); a loop is kept but its mix goes to 0, live, so the next PLAY plays the
    // patterns and VALUE on the looper's slot brings the loop back. Nothing else changes.
    void panic(bool loop_too = true);

    // For the view.
    PerfFx fx() const { return fx_; }
    uint8_t amount() const { return amount_; }
    PerfFx target_fx() const { return target_fx_; }
    uint8_t asked_amount() const { return asked_amount_; }
    uint8_t target_amount() const { return target_amount_; }
    PerfGlide glide() const { return glide_; }
    // Each effect's DEPTH and TIME (core/perffx.hpp), by slot 1..16; out of range: the defaults.
    uint8_t depth(int slot) const { return slot > 0 && slot <= kPerfSlots ? depth_[slot] : kPerfDepthDefault; }
    PerfTime time(int slot) const { return slot > 0 && slot <= kPerfSlots ? time_[slot] : PerfTime::automatic; }
    uint8_t kills() const { return kills_; }
    uint8_t looper_state() const { return uint8_t(looper_.state()); }
    uint8_t looper_bars() const { return looper_.holding() ? uint8_t(looper_.bars()) : 0; }
    uint8_t looper_mix() const { return looper_mix_; }
    float looper_position() const;   // 0..1 through the loop while it plays (or the take while it records), else 0
    float glide_position() const { return riding_ && ride_.length_ms > 0 ? ride_ms_ / float(ride_.length_ms) : 1.0f; }
    bool tape_stopping() const { return tape_.running(); }
    const PerfPlan& plan() const { return plan_; }

    static constexpr float kLooperSeconds = 30.0f;   // 8 bars down to 64 BPM, as STRATA's

private:
    void set_now(PerfFx fx, uint8_t amount);
    void shape(const Command& c);   // Cmd::PerfShape

    float rate_ = 44100.0f;
    PerfFx fx_ = PerfFx::none;          // what plays now (a ride moves it)
    uint8_t amount_ = 0;
    PerfFx target_fx_ = PerfFx::none;   // where a ride is going
    uint8_t target_amount_ = 0;
    uint8_t asked_amount_ = 0;          // the target as asked, before DEPTH (a new DEPTH rescales it)
    PerfRide ride_{};
    float ride_ms_ = 0.0f;
    bool riding_ = false;
    PerfGlide glide_ = kPerfGlideDefault;
    uint8_t depth_[kPerfSlots + 1] = {kPerfDepthDefault, kPerfDepthDefault, kPerfDepthDefault, kPerfDepthDefault,
                                      kPerfDepthDefault, kPerfDepthDefault, kPerfDepthDefault, kPerfDepthDefault,
                                      kPerfDepthDefault, kPerfDepthDefault, kPerfDepthDefault, kPerfDepthDefault,
                                      kPerfDepthDefault, kPerfDepthDefault, kPerfDepthDefault, kPerfDepthDefault,
                                      kPerfDepthDefault};   // [slot], [0] unused
    PerfTime time_[kPerfSlots + 1] = {};                     // [slot]: AUTO
    PerfFx lane_fx_ = PerfFx::none;     // set_lane
    uint8_t lane_amount_ = 0;
    PerfPlan plan_{};
    uint8_t kills_ = 0;                 // MasterSettings::kills: bit 0 LOW, 1 MID, 2 HIGH
    bool freeze_applied_ = false;
    uint8_t looper_mix_ = 127;          // 0 live .. 127 only the loop; a fresh take plays alone
    bool loop_leaving_ = false;         // PerfLooper a = 2: the loop fades out, then is thrown away

    int throw_track_ = -1;              // send_throw
    bool throw_on_ = false;
    float throw_send_ = 0.0f;           // 0..1: how far send A is towards full
    float throw_fb_ = 0.0f;             // 0..1: how far the feedback is towards kThrowFeedback
    float throw_bpm_ = 120.0f;

    mach::TapeStop tape_;
    mach::MasterFx fx_dsp_;
    mach::Looper looper_;
    int16_t* loop_buffer_ = nullptr;
    uint32_t loop_capacity_ = 0;
    float bar_beats_ = 4.0f;
};

}  // namespace kern
