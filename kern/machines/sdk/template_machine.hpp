// TEMPLATE: the machine to copy (docs/concept/52-machine-sdk.md §3). A polyphonic saw with a one-pole
// low-pass and an ADSR: the least that is still a real machine, written the way the built-in ones are, so
// every part is where a reviewer expects it. It is built and run by tests/test_machine_template.cpp, which
// is the machine contract (tests/machine_contract.hpp) with nothing else added; it is NOT in the registry,
// so no track can pick it and the browser does not show it.
//
// To make a machine of your own: copy this file and template_machine.cpp to machines/<name>.{hpp,cpp},
// rename Template* and kTm*, then follow §3 of the how-to (the id, the param table, the descriptor, the
// bank, at least 8 presets, the test). The comments marked "// SDK:" say what to change.
//
// Bytes (docs/concept/52 §2: which bytes a machine may use): 0 TONE, 1 WAVE, 8 DEC, 11 LVL (voice), 24 ATK,
// 25 SUS, 26 REL. CHORD is param 3 in the table (kTgtChord), not a byte.
#pragma once

#include <cstdint>

#include "machine_api.hpp"

namespace kern::mach {

// SDK: one name per byte you read. Use the pages' own bytes (0-3 SRC, 8-11 AMP, 24-31 ASR and OSC, 40-43
// SCN); 4-7 are the insert chain's filter, 12-23 its FX, the LFO and the arpeggiator.
enum : uint8_t {
    kTmTone = 0, kTmWave = 1, kTmDecay = 8, kTmLevel = 11, kTmAttack = 24, kTmSustain = 25, kTmRelease = 26,
};

// SDK: a byte to a physical unit, as a free function, so a test can pin the curve.
float tm_cutoff_hz(uint8_t value);   // 80 Hz .. 12 kHz, exponential

// Everything a voice reads, made once a block in prepare() from the bytes.
struct TemplateSettings {
    float k_tone = 0.2f;       // the one-pole's coefficient
    float wave = 0.0f;         // 0 saw .. 1 triangle-ish (the saw folded)
    float level = 0.5f;
    float pitch_mod = 0.0f;    // semitones, from set_pitch_mod
    float sustain = 1.0f;
    float rate = 44100.0f, inv_rate = 1.0f / 44100.0f;
    enaga::dsp::EnvelopeShape amp_shape{};

    static TemplateSettings make(const TrackParams &params, float rate);
};

// One voice. PolyPool needs exactly this much of it: reset, start, render_add, gate_off, kill, choke, choking,
// sounding, amp_level, and kControl (the slice it renders in).
class TemplateVoice {
public:
    static constexpr int kControl = 16;
    static constexpr float kSilent = 1e-4f;

    void reset();
    void start(const TemplateSettings &s, float note, float velocity);
    void render_add(const TemplateSettings &s, float *out, int n);
    void gate_off() { amp_.gate_off(); }
    void kill() {
        amp_.kill();
        choking_ = false;
    }
    void choke() {   // the engine stole the slot: fade out in a few ms, then kill
        if (sounding()) choking_ = true;
    }
    bool choking() const { return choking_; }
    bool sounding() const {
        return amp_.active() && !(amp_.level() < kSilent && amp_.stage() != enaga::dsp::Envelope::attack);
    }
    float amp_level() const { return amp_.level(); }
    uint8_t stage() const { return uint8_t(amp_.stage()); }

private:
    enaga::dsp::Envelope amp_;
    float phase_ = 0.0f, lp_ = 0.0f, note_ = 60.0f, gain_ = 0.7f, choke_gain_ = 1.0f;
    float amp_buf_[kControl] = {};
    bool choking_ = false;
};

class TemplateMachine final : public PolyPool<TemplateMachine, TemplateVoice> {
public:
    void init(float sample_rate) override;           // the only place that may allocate (this one does not)
    void prepare(const TrackParams &params) override;
    const char *param_name(int index) const override;
    void set_pitch_mod(float semis) override {
        pitch_mod_ = semis;
        settings_.pitch_mod = semis;
    }
    bool envelope_now(uint8_t &stage, float &level) const override;

    const TemplateSettings &settings() const { return settings_; }

    // PolyPool's three (polypool.hpp): start a note on a voice, render a slice of one, and whether a
    // one-shot (a trig with no gate and no release) lets go at once because the machine sustains.
    void begin(TemplateVoice &v, const Trig &t, int slot);
    void step(TemplateVoice &v, float *out, int n) { v.render_add(settings_, out, n); }
    bool sustains() const { return settings_.sustain > 0.0f; }

private:
    TemplateSettings settings_;
    float rate_ = 44100.0f, pitch_mod_ = 0.0f;
};

}  // namespace kern::mach
