// SUPER: a supersaw, polyphonic (KERN BACKLOG SN26, docs/concept/53-pluck-super-noise.md §3). KERN's own code,
// written against the machine SDK (machines/sdk/machine_api.hpp). The stab, the pad and the lead of melodic
// techno and trance, and what VA POLY's two saws and DETUNE cannot reach.
//
// A voice is seven PolyBLEP saws on one note: one at the pitch and three either side, spread by DETUNE in
// the proportions of the classic hardware supersaw (the outer pair at +-1, then 0.56, 0.18 of it) and
// started at fixed, spread phases so a note always sounds the same. MIX sets how loud the six are against
// the centre, so 0 is a plain saw and 127 a wall of them; the voice is normalised, so turning DETUNE or MIX
// does not change the loudness. SUB adds a sine an octave down.
//
// Then a filter of its own, as every VA has: a 12 dB state-variable low-pass whose cutoff follows a decaying
// envelope (ENV AMT octaves up or down, FDECAY long), the note (KEYTRACK) and the velocity (VEL>FLT); a drive
// stage after it (a soft clip); and an ADSR for the amplitude. The insert chain runs in tone mode (byte 5), as for VA.
//
// Bytes: 0 DET, 1 MIX, 2 SUB, 8 DEC, 9 CUT, 10 RES, 11 LVL (voice), 24 ATK, 25 SUS, 26 REL, 27 ENV, 28 FDC,
// 30 DRV, 31 VFL, 40 KTK. CHORD is param 3 (kTgtChord). The track's WID spreads the voices over the field
// (polypool.hpp); the default is a fan, so a chord comes out wide.
#pragma once

#include <cstdint>

#include "sdk/machine_api.hpp"

namespace kern::mach {

enum : uint8_t {
    kSsDetune = 0, kSsMix = 1, kSsSub = 2, kSsDecay = 8, kSsCutoff = 9, kSsReso = 10, kSsLevel = 11,
    kSsAttack = 24, kSsSustain = 25, kSsRelease = 26, kSsEnv = 27, kSsFilterDecay = 28, kSsDrive = 30,
    kSsVelFilter = 31, kSsKeyTrack = 40,
};

constexpr int kSuperSaws = 7;

float ss_detune_cents(uint8_t value);      // the outer saws' offset: 0 .. 60 cents, 1.5 power
float ss_attack_seconds(uint8_t value);    // 0.5 ms .. 2 s
float ss_decay_seconds(uint8_t value);     // 20 ms .. 5 s
float ss_release_seconds(uint8_t value);   // 5 ms .. 5 s
float ss_filter_decay_seconds(uint8_t value);   // 20 ms .. 3 s
float ss_cutoff_hz(uint8_t value);         // 35 Hz .. 12.6 kHz
float ss_env_octaves(uint8_t value);       // -6 .. +6, 64 exactly 0

struct SuperSettings {
    float ratio[kSuperSaws] = {1, 1, 1, 1, 1, 1, 1};   // each saw's frequency over the note's
    float gain[kSuperSaws] = {0, 0, 0, 1, 0, 0, 0};    // normalised
    float sub = 0.0f, drive = 0.0f, level = 0.5f;
    float cutoff_hz = 4000.0f, reso = 0.2f, env_oct = 0.0f, keytrack = 0.0f, vel_filter = 0.0f;
    float fdec_mul = 0.999f;       // the filter envelope's multiplier a control step
    float sustain = 0.0f;
    float pitch_mod = 0.0f;
    float rate = 44100.0f, inv_rate = 1.0f / 44100.0f;
    enaga::dsp::EnvelopeShape amp_shape{};

    static SuperSettings make(const TrackParams &params, float rate);
};

class SuperVoice {
public:
    static constexpr int kControl = 16;
    static constexpr float kSilent = 1e-4f;

    void reset();
    void start(const SuperSettings &s, float note, float velocity, uint32_t seed);
    void render_add(const SuperSettings &s, float *out, int n);
    void gate_off() { amp_.gate_off(); }
    void kill() {
        amp_.kill();
        choking_ = false;
    }
    void choke() {
        if (sounding()) choking_ = true;
    }
    bool choking() const { return choking_; }
    bool sounding() const {
        return amp_.active() && !(amp_.level() < kSilent && amp_.stage() != enaga::dsp::Envelope::attack);
    }
    float amp_level() const { return amp_.level(); }
    uint8_t stage() const { return uint8_t(amp_.stage()); }
    float filter_env() const { return fenv_; }

private:
    enaga::dsp::Envelope amp_;
    enaga::dsp::Svf svf_;
    float ph_[kSuperSaws] = {};
    float sub_ph_ = 0.0f;
    float note_ = 60.0f, gain_ = 0.7f, vel_ = 0.7f, fenv_ = 1.0f, choke_gain_ = 1.0f;
    float amp_buf_[kControl] = {};
    bool choking_ = false;
};

class SuperSaw final : public PolyPool<SuperSaw, SuperVoice> {
public:
    void init(float sample_rate) override;
    void prepare(const TrackParams &params) override;
    const char *param_name(int index) const override;
    void set_pitch_mod(float semis) override {
        pitch_mod_ = semis;
        settings_.pitch_mod = semis;
    }
    bool envelope_now(uint8_t &stage, float &level) const override;

    const SuperSettings &settings() const { return settings_; }

    void begin(SuperVoice &v, const Trig &t, int slot);
    void step(SuperVoice &v, float *out, int n) { v.render_add(settings_, out, n); }
    bool sustains() const { return settings_.sustain > 0.0f; }

private:
    SuperSettings settings_;
    float rate_ = 44100.0f, pitch_mod_ = 0.0f;
    uint32_t serial_ = 1;
};

}  // namespace kern::mach
