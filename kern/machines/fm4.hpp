// FM4: a polyphonic four-operator FM synth -- bells, e-pianos, glassy pads, metallic stabs, FM
// basses (docs/concept/19-fm4-wave.md).
//
// KERN's own code (2026-12-13). STRATA had an FM4 machine, but its source sat on the owner's PC,
// offline when this was written; this file follows STRATA's contract for it as KERN's docs record
// it (machines/track.hpp: FM4 adds the LFO's semitones to its own pitch; machines/polypool.hpp:
// FM shares PolyPool's slot rules; core/energy.hpp: the PAD tier; docs/concept/04-performance.md:
// 12-30 us a voice a block) and nothing else of it. Compare with STRATA's once the PC is back
// (BACKLOG SN20).
//
// Four sine operators in phase modulation (what every "FM" synth since the DX7 does; perc.cpp
// says why a bare phase accumulator rather than Enaga's Oscillator). Operator 1 sounds at the
// note; 2, 3 and 4 at RATIO A, B and C times it. Operator 4 feeds back on itself. ALGO wires them,
// eight ways, from a stack of four (the most sidebands) to four carriers (an organ):
//
//   0  4>3>2>1    one stack: 4 modulates 3, 3 modulates 2, 2 modulates 1
//   1  3+4>2>1    3 and 4 together modulate 2
//   2  3>2+4>1    the stack 3>2, and 4 alone, both into 1
//   3  4>3+2>1    the stack 4>3, and 2 alone, both into 1
//   4  4>3, 2>1   two pairs: two carriers, 1 and 3
//   5  4>1,2,3    one modulator under three carriers
//   6  4>3, 1, 2  one pair and two plain carriers
//   7  1+2+3+4    four carriers, no modulation: drawbars (FEEDBACK still makes 4 a saw)
//
// The modulators share one index envelope (INDEX its peak, MOD DECAY its fall, MOD SUS its
// sustain): that envelope is the FM sound -- a bright attack that mellows is the electric piano,
// a long one the bell. Every modulator's depth is INDEX, scaled down where its sidebands would
// fold past Nyquist (the same ceiling as PERC's, per operator, at control rate), so a high note
// stays clean instead of turning to noise. Velocity moves the index (VEL>INDEX) as well as the
// level: struck harder, brighter, as an FM piano should.
//
// No filter of its own: the insert chain's filter is on the FILTER bank, as on the drums.
//
// Per sample a voice is four sin_turns, four phase adds and the routing's adds; the index ramps
// linearly across each 16-frame control slice so a fast MOD DECAY does not zipper.
#pragma once

#include <cstdint>

#include <enaga/dsp.hpp>

#include "polypool.hpp"
#include "track.hpp"

namespace kern::mach {

constexpr int kFm4Algorithms = 8;
constexpr int kFm4Ratios = 24;

// The knobs (TrackParams bytes), for core/params.cpp's table and the tests.
//   0  ALG   algorithm, byte * 8 / 128
//   1  RTA   operator 2's ratio, byte * 24 / 128 into kFm4RatioTable
//   2  RTB   operator 3's ratio
//   3  IDX   the index envelope's peak: 0 to kFm4IndexMax turns, square law
//   8  DEC   the amplitude envelope's decay, 10 ms to 8 s
//   9  MDC   the index envelope's decay, 5 ms to 5 s
//  10  FBK   operator 4's feedback, 0 to kFm4FeedbackMax turns
//  11  LVL   output level, square law
//  24  ATK   attack, 1 ms to 5 s (0 is 1 ms: a click-free strike)
//  25  SUS   sustain, 0 to 1. 0: a one-shot whose length is DEC
//  26  REL   release, 5 ms to 8 s
//  27  MAT   the index envelope's attack, 1 ms to 2 s: a slow bloom of brightness
//  28  DET   detune of operators 2-4 against 1, 0 to 20 cents, square law
//  29  RTC   operator 4's ratio
//  30  MSU   the index envelope's sustain, 0 to 1 of the peak
//  31  VIX   VEL>INDEX: how much a soft note closes the index, 0 none to 1 all of it
//  40  TLT   TILT: operators 3 and 4's depth against operator 2's, 0 to 2x (64 equal). A stack
//              at one depth throughout is harsh fast; a tilt under 1 keeps its top mellow.
//  41  KTR   KEYTRACK: the index falls with the key above middle C, 0 none to 1 an octave of
//              index (half) per octave, so high notes do not turn to glass (STRATA's BRT).
// FLTR 4-7 and FX 12-15 are the insert chain's.
enum : uint8_t {
    kFm4Alg = 0, kFm4RatioA = 1, kFm4RatioB = 2, kFm4Index = 3,
    kFm4Decay = 8, kFm4ModDecay = 9, kFm4Feedback = 10, kFm4Level = 11,
    kFm4Attack = 24, kFm4Sustain = 25, kFm4Release = 26, kFm4ModAttack = 27,
    kFm4Detune = 28, kFm4RatioC = 29, kFm4ModSustain = 30, kFm4VelIndex = 31, kFm4Tilt = 40,
    kFm4KeyTrack = 41,
};

// The ratio table RATIO A, B and C pick from: the harmonic ones, plus sqrt 2, 2.76 and 5.41,
// the classic inharmonic bell and metal ratios.
extern const float kFm4RatioTable[kFm4Ratios];
int fm4_ratio_index(uint8_t value);           // byte * 24 / 128
int fm4_algorithm(uint8_t value);             // byte * 8 / 128
float fm4_index_turns(uint8_t value);         // IDX: peak index in turns (1 turn = 2 pi rad)
float fm4_decay_seconds(uint8_t value);       // DEC
float fm4_mod_decay_seconds(uint8_t value);   // MDC
float fm4_attack_seconds(uint8_t value);      // ATK
float fm4_release_seconds(uint8_t value);     // REL
float fm4_mod_attack_seconds(uint8_t value);  // MAT
float fm4_detune_cents(uint8_t value);        // DET
float fm4_feedback_turns(uint8_t value);      // FBK
// The deepest index an operator at phase increment `dt` (cycles a sample) may take before its
// sidebands fold back past Nyquist, in turns; capped at kFm4IndexMax.
float fm4_index_ceiling(float dt);
// The deepest PEAK index (operator 2's; 3 and 4 take it times `tilt`) that keeps every carrier's
// sidebands under `limit` (a fraction of the rate) for algorithm `a`, operator increments `dt`
// (cycles a sample) and operator 4's feedback (turns). Carson's rule taken through the chain:
// an operator's band reaches its own frequency plus (I + 1) times the band of each operator
// modulating it, so in a stack the bands multiply, which a ceiling per modulator does not see.
// STRATA's dsp/fm.cpp fm_index_cap, with FM4's tilt. A 16-step bisection: control rate, and
// only when the note or a knob moves (Fm4Voice caches it).
float fm4_index_cap(int a, const float dt[4], float tilt, float feedback, float limit);
constexpr float kFm4BandLimit = 1.0f;   // STRATA's measured limit (fm.cpp kBandLimit), 19 §3
// How many carriers algorithm `a` has (1-4), and whether operator `op` (0-3) is one.
int fm4_carriers(int a);
bool fm4_is_carrier(int a, int op);

constexpr float kFm4IndexMax = 2.0f;      // turns: 12.6 rad, past where a DX7's top level sits
constexpr float kFm4FeedbackMax = 0.3f;   // turns: a bright saw at the top; past ~0.33 it turns chaotic

// Everything a voice reads, made once a block in Fm4::prepare.
struct Fm4Settings {
    int algorithm = 0;
    float ratio[4] = {1.0f, 1.0f, 1.0f, 1.0f};   // operator 1 is always 1
    float index = 0.5f;                          // peak, turns
    float tilt = 1.0f;                           // operators 3 and 4 against 2
    float keytrack = 0.0f;                       // KTR, 0-1
    float feedback = 0.0f;                       // turns
    float vel_index = 0.5f;
    float out_gain = 0.5f;
    float pitch_mod = 0.0f;                      // the LFO and VariSpeed, semitones
    float inv_rate = 1.0f / 44100.0f;
    float sustain = 0.0f;
    enaga::dsp::EnvelopeShape amp_shape{};       // at the sample rate
    enaga::dsp::EnvelopeShape mod_shape{};       // at the control rate

    static Fm4Settings make(const TrackParams &params, float rate);
};

class Fm4Voice {
public:
    static constexpr int kControl = 16;
    static constexpr float kSilent = 1e-4f;

    void reset();
    void start(const Fm4Settings &s, float note, float velocity, bool accent);
    // n <= kControl frames, ADDED into out.
    void render_add(const Fm4Settings &s, float *out, int n);

    void gate_off() {
        amp_.gate_off();
        mod_.gate_off();
    }
    void kill() {
        amp_.kill();
        mod_.kill();
        choking_ = false;
    }
    // A fast fade (about 3 ms), then idle: the voice budget's steal (Engine::poly_make_room).
    void choke() {
        if (sounding()) choking_ = true;
    }
    bool choking() const { return choking_; }
    bool sounding() const {
        return amp_.active() && !(amp_.level() < kSilent && amp_.stage() != enaga::dsp::Envelope::attack);
    }
    float amp_level() const { return amp_.level(); }
    uint8_t stage() const { return uint8_t(amp_.stage()); }

private:
    enaga::dsp::Envelope amp_, mod_;
    float phase_[4] = {};
    float fb_[2] = {};          // operator 4's last two outputs, averaged for the feedback
    float note_ = 60.0f;
    float velocity_ = 0.8f;
    float index_scale_ = 1.0f;  // velocity and accent on the index
    float gain_ = 1.0f;         // velocity and accent on the level
    float index_now_[4] = {};   // per operator, turns, where the last slice ended
    float choke_gain_ = 1.0f;
    bool choking_ = false;
    bool started_ = false;
    // fm4_index_cap for what it was computed for: recomputed only on a note start or a knob turn.
    float cap_ = 0.0f;
    float cap_key_[7] = {-1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    float amp_buf_[kControl] = {};
};

class Fm4 final : public PolyPool<Fm4, Fm4Voice> {
public:
    void init(float sample_rate) override;
    void prepare(const TrackParams &params) override;
    void render_add(float *out, int frames) override { PolyPool::render_add(out, frames); }
    const char *param_name(int index) const override;
    void set_pitch_mod(float semis) override {
        pitch_mod_ = semis;
        settings_.pitch_mod = semis;
    }
    bool envelope_now(uint8_t &stage, float &level) const override;

    const Fm4Settings &settings() const { return settings_; }

    // PolyPool's hooks.
    void begin(Fm4Voice &v, const Trig &t, int slot);
    void step(Fm4Voice &v, float *out, int n) { v.render_add(settings_, out, n); }
    bool sustains() const { return settings_.sustain > 0.0f; }

private:
    Fm4Settings settings_;
    float rate_ = 44100.0f;
    float pitch_mod_ = 0.0f;
};

}  // namespace kern::mach
