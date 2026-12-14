// PLUCK: a plucked or struck string, polyphonic (KERN BACKLOG SN12 / SN26, docs/concept/53-pluck-super-noise.md §2).
// KERN's own code, written against the machine SDK (machines/sdk/machine_api.hpp).
//
// A voice is a waveguide: a delay line one period long, a loop filter that takes the highs out a
// little on every trip round (the string's damping) and a loop gain that sets how long the note
// rings. The note starts by filling the line with the excitation:
//
//   EXCITE   noise (a finger or a pick on a real string) to a saw (the sharp, synthetic pluck of a
//            techno stab: every harmonic present, all ringing)
//   TONE     the excitation's low-pass: a soft finger to a hard pick; VEL>TONE opens it with velocity
//   PICK     where on the string it is plucked: a comb of the excitation at that fraction of the
//            line, so 0 is bridge-bright and 100 % hollow, like a pluck over the middle
//
// then the loop does the rest:
//
//   DECAY    the time the fundamental takes to fall 60 dB while the note is held; KEYTRACK shortens
//            it for high notes, as a real string does
//   DAMP     how quickly the highs go: 0 is a bright, harsh ring, high is a dull thump
//   STRETCH  a first-order all-pass in the loop whose delay falls with frequency: the upper partials go
//            sharp, as a stiff string or a bar does. It is a physical effect of high frequencies, so it
//            shows on high notes (a bell from C5 up, a kalimba, a marimba's top) and as a shimmer in the top
//            of a low note's spectrum; at C3 it does little
//   BODY     a short sine (80 Hz + 0.2 x the note) under the attack: the thump of the body
//   RELEASE  how fast the string stops when the note is let go (the gate, or a key coming up)
//
// The fractional delay is a first-order all-pass and the loop filter's own delay is taken off,
// so the pitch is exact (test_machines_pluck measures it). A voice's memory is its line: kLine
// floats, enough for notes down to 29 Hz at 44.1 kHz. Notes lower than that play at the lowest
// pitch the line holds.
//
// Bytes: 0 EXC, 1 TON, 2 PCK, 8 DEC, 9 DMP, 10 BDY, 11 LVL (voice), 25 KTK, 26 REL, 29 TUN, 30 STR,
// 31 VTN. CHORD is param 3 (kTgtChord). The machine has no filter of its own: the insert chain's
// is on the FILTER bank.
#pragma once

#include <cstdint>

#include "sdk/machine_api.hpp"

namespace kern::mach {

enum : uint8_t {
    kPkExcite = 0, kPkTone = 1, kPkPick = 2, kPkDecay = 8, kPkDamp = 9, kPkBody = 10, kPkLevel = 11,
    kPkKeyTrack = 25, kPkRelease = 26, kPkTune = 29, kPkStretch = 30, kPkVelTone = 31,
};

float pk_decay_seconds(uint8_t value);     // 50 ms .. 29 s, exponential
float pk_release_seconds(uint8_t value);   // 20 ms .. 2.5 s
float pk_damp_coef(uint8_t value);         // the loop filter's b: 0 (none) .. 0.48
float pk_stretch_coef(uint8_t value);      // the dispersion all-pass's c: 0 .. -0.75, square law
float pk_tune_semitones(uint8_t value);    // -12 .. +12, 64 exactly 0

struct PluckSettings {
    float excite = 0.3f, tone = 0.6f, pick = 0.1f, vel_tone = 0.5f;
    float decay_s = 2.0f, release_s = 0.3f, keytrack = 0.0f;
    float damp = 0.2f, stretch = 0.0f, body = 0.0f;
    float tune = 0.0f, pitch_mod = 0.0f;
    float level = 0.5f;
    float rate = 44100.0f, inv_rate = 1.0f / 44100.0f;

    static PluckSettings make(const TrackParams &params, float rate);
};

class PluckVoice {
public:
    static constexpr int kControl = 16;
    static constexpr int kLine = 1536;
    static constexpr float kSilent = 3e-5f;

    void reset();
    void start(const PluckSettings &s, float note, float velocity, uint32_t seed);
    void render_add(const PluckSettings &s, float *out, int n);
    void gate_off();
    void kill() {
        on_ = false;
        choking_ = false;
        env_ = 0.0f;
    }
    void choke() {
        if (on_) choking_ = true;
    }
    bool choking() const { return choking_; }
    bool sounding() const { return on_; }
    float amp_level() const { return env_; }
    uint8_t stage() const { return !on_ ? 0 : released_ ? 4 : 2; }   // Envelope::Stage: decay while held, release

    // For tests: the line's length and the loop gain a trip round.
    int line_length() const { return len_; }
    float loop_gain() const { return g_; }

private:
    float line_[kLine] = {};
    int len_ = 2, p_ = 0;
    float ap_a_ = 0.0f, ap_x_ = 0.0f, ap_y_ = 0.0f;       // the fractional delay's all-pass
    float ds_c_ = 0.0f, ds_x_ = 0.0f, ds_y_ = 0.0f;       // the dispersion all-pass
    float damp_b_ = 0.2f, prev_ = 0.0f;
    float g_ = 0.99f, g_rel_ = 0.9f;
    float gain_ = 0.5f, env_ = 0.0f, pk_ = 0.0f;   // env_: the loudest sample of the last trip round
    float body_ph_ = 0.0f, body_dt_ = 0.0f, body_amp_ = 0.0f, body_mul_ = 0.99f;
    float xf_ = 0.0f, last_ = 0.0f;                        // declick: the old note's last sample fading out
    float choke_gain_ = 1.0f;
    uint32_t rng_ = 0x9E3779B9u;
    bool on_ = false, released_ = false, choking_ = false;
};

class Pluck final : public PolyPool<Pluck, PluckVoice> {
public:
    void init(float sample_rate) override;
    void prepare(const TrackParams &params) override;
    const char *param_name(int index) const override;
    void set_pitch_mod(float semis) override {
        pitch_mod_ = semis;
        settings_.pitch_mod = semis;
    }
    bool envelope_now(uint8_t &stage, float &level) const override;

    const PluckSettings &settings() const { return settings_; }

    // PolyPool's three:
    void begin(PluckVoice &v, const Trig &t, int slot);
    void step(PluckVoice &v, float *out, int n) { v.render_add(settings_, out, n); }
    bool sustains() const { return false; }   // a plucked note rings out; only a gate or a key stops it

private:
    PluckSettings settings_;
    float rate_ = 44100.0f, pitch_mod_ = 0.0f;
    uint32_t serial_ = 1;   // seeds each note's noise: the same trigs give the same samples
};

}  // namespace kern::mach
