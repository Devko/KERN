// ACID: a monophonic bass in the manner of a 303, with accent and slide as the step sequencer
// gives them (a step's ACCENT and SLIDE; KERN BACKLOG SN25, docs/concept/33-keys-acid.md §5). KERN's own
// code; the Force's Bassline does the same job.
//
// What makes the sound, and where it is here:
//
//   OSC      a saw that WAVE morphs to a square, PolyBLEP, run at twice the rate, and an optional
//            SUB (a square an octave down).
//   FILTER   a four-pole ladder with a tanh in every stage, run at twice the rate and read between
//            the third and the fourth pole (the 303's diode ladder is 18 dB an octave). RESO
//            feeds back from the fourth pole, so it thins the bass as it rises, as the original
//            does, and past 0.9 the ladder sings.
//   ENV MOD  a decay-only envelope (DECAY 0.2-2.2 s) swept over the cutoff, ENV MOD octaves deep.
//   ACCENT   an accented step takes a short decay, a deeper sweep and a louder VCA; ACCENT sets how
//            much. The sweep circuit is a capacitor: each accent charges it, and a run of accents
//            lifts the cutoff higher (ACC SWEEP is how far), which is the 303's squelch.
//   SLIDE    a slid step glides from the last pitch in SLIDE ms (20-250) and does not retrigger
//            either envelope, so the cutoff keeps falling through the tie: legato.
//
// Bytes: 0 WAV, 1 CUT, 2 RES, 3 ENV, 8 DEC, 9 ACC, 10 SLD, 11 LVL (voice), 24 ATK, 25 KTK, 26 REL,
// 28 DRV, 29 TUN, 30 SUB, 31 ASW. The machine filters itself: the insert chain runs in tone mode
// (byte 5), as for VA.
#pragma once

#include <cstdint>

#include <enaga/dsp.hpp>

#include "track.hpp"

namespace kern::mach {

enum : uint8_t {
    kAcWave = 0, kAcCut = 1, kAcRes = 2, kAcEnv = 3, kAcDecay = 8, kAcAccent = 9, kAcSlide = 10,
    kAcLevel = 11, kAcAttack = 24, kAcKeyTrack = 25, kAcRelease = 26, kAcDrive = 28, kAcTune = 29,
    kAcSub = 30, kAcSweep = 31,
};

float acid_cutoff_hz(uint8_t value);       // 40 Hz .. 7.2 kHz, exponential
float acid_env_octaves(uint8_t value);     // 0 .. 4.5
float acid_decay_seconds(uint8_t value);   // 0.2 s .. 2.2 s
float acid_slide_seconds(uint8_t value);   // 20 ms .. 250 ms
float acid_attack_seconds(uint8_t value);  // 0.5 ms .. 30 ms
float acid_release_seconds(uint8_t value); // 5 ms .. 600 ms
float acid_tune_semitones(uint8_t value);  // -12 .. +12, 64 exactly 0

struct AcidSettings {
    float wave = 0.0f;
    float cutoff_hz = 400.0f, res = 0.5f, env_oct = 2.5f, decay_s = 0.4f;
    float accent = 0.8f, slide_s = 0.06f, sub = 0.0f, drive = 0.0f, tune = 0.0f, sweep = 0.5f, keytrack = 0.0f;
    float attack_s = 0.002f, release_s = 0.03f, level = 0.5f;
    float pitch_mod = 0.0f;
    float rate = 44100.0f, inv_rate = 1.0f / 44100.0f;

    static AcidSettings make(const TrackParams &params, float rate);
};

class Acid final : public Machine {
public:
    static constexpr int kControl = 16;

    void init(float sample_rate) override;
    void prepare(const TrackParams &params) override;
    void trigger(const Trig &trig) override;
    void release_all() override;
    void kill_all() override;
    void release(uint8_t note) override;
    void render_add(float *out, int frames) override;
    bool active() const override { return active_; }
    const char *param_name(int index) const override;
    void set_pitch_mod(float semis) override {
        pitch_mod_ = semis;
        settings_.pitch_mod = semis;
    }
    bool envelope_now(uint8_t &stage, float &level) const override;

    // For tests: the glide's pitch now, the filter's envelope and accent capacitor.
    float pitch() const { return pitch_; }
    float filter_env() const { return menv_; }
    float accent_charge() const { return acap_; }
    float amp_level() const { return amp_; }
    const AcidSettings &settings() const { return settings_; }

private:
    void start();
    void step_slice(float *out, int n);

    AcidSettings settings_;
    float rate_ = 44100.0f, pitch_mod_ = 0.0f;
    Trig next_{};
    int wait_ = 0;
    bool pending_ = false, active_ = false;
    // The voice.
    float pitch_ = 48.0f, target_ = 48.0f;
    float ph_ = 0.0f, ph_sub_ = 0.0f;
    float amp_ = 0.0f;
    bool gate_ = false;
    int gate_left_ = -1;        // frames to the gate's end, -1 none
    bool one_shot_ = false;
    float menv_ = 0.0f, menv_mul_ = 0.999f;
    float acap_ = 0.0f;         // the accent sweep capacitor, 0..1
    bool accented_ = false;
    float velocity_ = 1.0f;
    float cut_now_ = 400.0f;    // the knob's cutoff, slewed
    // The ladder: four poles, their tanh, the last output (for the half-sample feedback), the decimator.
    float y_[4] = {}, th_[4] = {}, fb_prev_ = 0.0f;
    float dec_prev_ = 0.0f, dec_prev2_ = 0.0f;
    float drive_dc_x_ = 0.0f, drive_dc_y_ = 0.0f;
    bool first_ = true;
};

}  // namespace kern::mach
