// NOISE: a texture machine, the first of the TEXTURE category (KERN BACKLOG SN26,
// docs/concept/53-pluck-super-noise.md §4). KERN's own code, written against the machine SDK
// (machines/sdk/machine_api.hpp). The risers, falls, wind, rain, vinyl and breath a melodic techno
// set builds and breaks with, from noise and a filter that moves.
//
// A note starts the sound and sets what it is tuned to; it does not play a pitch unless TUNED asks.
//
//   COLOR    white, to pink, to brown: how much of the top the noise has
//   DUST     0 is continuous noise; up, it turns into sparse crackle, rain and vinyl ticks (the
//            filter rings on each tick, so the filter's CUTOFF is the crackle's pitch)
//   FILTER   a state-variable filter of its own, per side: CUTOFF, RESO, MODE (low-pass, through
//            band-pass, to high-pass), KEYTRACK (the note moves the cutoff)
//   SWEEP    how far the cutoff travels in one trig, in octaves up (+) or down (-) over TIME, ending
//            at the CUTOFF knob's value going up and starting there going down: a riser is SWEEP
//            up and a long TIME, a fall the opposite, a hit a short TIME
//   TUNED    a comb at the note's pitch after the filter: noise becomes a breath, a whistle, a drone
//   MOTION   a slow random drift of the cutoff, so a held wind is never still
//   SPREAD   the two sides' noise from the same (0, mono) to independent (127, as wide as it goes)
//   ATK DEC SUS REL   the amplitude envelope; a gate or a key held sustains at SUS
//
// One voice a track: a new trig restarts the envelope from where it is (no click) and the sweep
// from its start. Stereo through the engine's wide path.
//
// Bytes: 0 COL, 1 SWP, 2 DST, 3 TUN, 8 DEC, 9 CUT, 10 RES, 11 LVL (voice), 24 ATK, 25 SUS, 26 REL,
// 27 MOD, 28 TIM, 30 SPR, 31 MOT, 40 KTK.
#pragma once

#include <cstdint>

#include "sdk/machine_api.hpp"

namespace kern::mach {

enum : uint8_t {
    kNzColor = 0, kNzSweep = 1, kNzDust = 2, kNzTuned = 3, kNzDecay = 8, kNzCutoff = 9, kNzReso = 10,
    kNzLevel = 11, kNzAttack = 24, kNzSustain = 25, kNzRelease = 26, kNzMode = 27, kNzTime = 28,
    kNzSpread = 30, kNzMotion = 31, kNzKeyTrack = 40,
};

float nz_attack_seconds(uint8_t value);    // 1 ms .. 8 s
float nz_decay_seconds(uint8_t value);     // 20 ms .. 10 s
float nz_release_seconds(uint8_t value);   // 5 ms .. 10 s
float nz_time_seconds(uint8_t value);      // 50 ms .. 25 s: the sweep's length
float nz_cutoff_hz(uint8_t value);         // 35 Hz .. 12.6 kHz
float nz_sweep_octaves(uint8_t value);     // -7 .. +7, 64 exactly 0

struct NoiseSettings {
    float color = 0.0f, dust = 0.0f, tuned = 0.0f, spread = 1.0f, motion = 0.0f;
    float cutoff_hz = 2000.0f, reso = 0.2f, mode = 0.0f, keytrack = 0.0f;
    float sweep_oct = 0.0f, time_s = 2.0f, level = 0.5f, sustain = 1.0f;
    float pitch_mod = 0.0f;
    float rate = 44100.0f, inv_rate = 1.0f / 44100.0f;
    enaga::dsp::EnvelopeShape amp_shape{};

    static NoiseSettings make(const TrackParams &params, float rate);
};

class NoiseMachine final : public PolyMachine {
public:
    static constexpr int kControl = 16;
    static constexpr int kComb = 2048;

    void init(float sample_rate) override;
    void prepare(const TrackParams &params) override;
    void trigger(const Trig &trig) override;
    void release(uint8_t note) override;
    void release_all() override;
    void kill_all() override;
    void render_add(float *out, int frames) override;
    void render_add_stereo(float *left, float *right, int frames) override;
    bool active() const override { return active_; }
    int used_params() const override { return 12; }
    const char *param_name(int index) const override;
    void set_pitch_mod(float semis) override {
        pitch_mod_ = semis;
        settings_.pitch_mod = semis;
    }
    bool envelope_now(uint8_t &stage, float &level) const override;

    // One voice a track, outside the poly budget.
    int budget_voices() const override { return 0; }
    bool would_add_voice(uint8_t) const override { return true; }
    int quietest_voice(float &level) const override {
        level = 0.0f;
        return -1;
    }
    void choke(int) override {}

    // For tests and the view: where the sweep is (0..1) and the cutoff now.
    float sweep_progress() const { return sweep_; }
    float cutoff_now() const { return cut_now_; }
    const NoiseSettings &settings() const { return settings_; }

private:
    void start();
    void render(float *l, float *r, int frames);

    NoiseSettings settings_;
    float rate_ = 44100.0f, pitch_mod_ = 0.0f;
    Trig next_{};
    int wait_ = 0, gate_left_ = -1;
    bool pending_ = false, active_ = false, on_ = false, held_ = false;
    float note_ = 60.0f, velocity_ = 1.0f, sweep_ = 1.0f, sweep_step_ = 0.0f, cut_now_ = 2000.0f;
    enaga::dsp::Envelope amp_;
    enaga::dsp::Svf svf_[2];
    uint32_t rng_[2] = {0x1234567u, 0x7654321u}, drift_rng_ = 0x2545F491u;
    float pink_[2][3] = {};
    float brown_[2] = {};
    float drift_ = 0.0f, drift_target_ = 0.0f;
    int drift_count_ = 0;
    float comb_[2][kComb] = {};
    int comb_w_ = 0;
    float amp_buf_[kControl] = {};
    float slice_l_[kControl] = {}, slice_r_[kControl] = {};
    int tail_ = 0;
};

}  // namespace kern::mach
