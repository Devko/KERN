// KICK: the techno kick machine.
//
// Follows Mutable Instruments Plaits, `synthetic_bass_drum.h` -- the model its author describes
// as "naive bass drum model (modulated oscillator with FM + envelope). Inadvertently 909-ish."
// Plaits is MIT licensed, **Copyright 2016 Emilie Gillet**. STRATA reimplements the topology and
// the published constants on Enaga's primitives rather than porting stmlib, because our code has
// to be block-based with control-rate coefficients. docs/SOUND.md records the recipe, the reason
// the 909 architecture is the right default for techno, and what is left out here.
//
// The parts of the model implemented, with the reference's numbers:
//   - one phase accumulator, increment f0 * (1 + 3.5 * fm_amount * fm_envelope), capped at 0.5
//   - the phase pinned at 0.25 for 1.3 ms after a trigger, where the shaper reads 0, so the body
//     enters at a zero crossing and the click is what is heard first
//   - the body as lerp(clean sine, rational soft sine, dirtiness), where the fold is
//     2*t/(1+|t|) of a bare triangle t: dirtiness 0 is a pure sine and 1 is the fold, and the
//     bare triangle is only an intermediate, never the output. dirtiness is itself scaled by
//     max(1 - 8*f0, 0), which forces it towards clean where the distortion would alias
//   - amplitude envelope time constant 20 ms * 2^(5 * decay^2), so 20 ms to 640 ms, decay squared
//   - FM envelope time constant from a base of 8 ms
//   - click: a 1 ms gate, slewed 0.5 rising / 0.1 falling, a one-pole high-pass, then a low-pass
//     at 5 kHz with Q 2; attack noise: a one-pole low-pass at 0.05 minus one at 0.005
//   - output low-pass coefficient min(4 * f0 * 2^(tone * 108/12), 1)
//
// Left out, and why: the reference ties the transient level to `tone`, where docs/SPEC.md asks
// for a click control of its own, so CLK is split out and the output low-pass applies to the body
// only; the phase noise that Plaits also scales by dirtiness is not implemented, which keeps the
// hot loop free of a per-sample random.
//
// Two voices, so a ratchet or a flam does not cut itself off. When both are busy the quieter one
// is stolen; if it is still loud it fades over kFadeFrames first and the new hit starts at the
// end of that fade -- the spec's "retrigger with a short fade".
//
// The PNCH page (the ASR page's four slots, 24-27, which no other drum reads) adds what the
// techno benchmark (2026-11-28) found the model cannot reach: measured against 400+ techno kicks
// from sample libraries, its first 20 ms was 11-25 dB short from 250 Hz to 4 kHz, and nothing of
// it fell below f0. A layered techno kick is a low punch, a mid punch and a top; these are the
// last two and the fall:
//   KNK  knock: a second pitch envelope on top of FMA's, up to 15 x f0 more (four octaves above
//        the body), much faster -- the "mid punch" layer, 250 Hz-1 kHz in the first milliseconds
//   KND  the knock's time constant, 1-16 ms exponential
//   TCK  tick: noise high-passed at 3 kHz under a 1.5 ms envelope -- the top layer, 2-6 kHz.
//        KERN (2026-12-12): CLK sets how much of it sounds (square law), TCK only its ceiling.
//   DRP  drop: the pitch keeps falling below TUN as the hit decays, up to an octave
// All four at 0 was STRATA's kick, bit for bit (KERN's CLK, DRT and TON changes moved that): KNK 0 runs the old body loop, TCK 0 skips
// the tick (its noise has a generator of its own, so the click's noise stream never moves), and
// DRP 0 leaves f0 alone.
//
// And the OSC page's four slots (28-31), on a page of its own, TAIL:
//   CHK  choke: 0 lets a hit ring under the next as it always has; above 0 the next hit fades the
//        sounding one out, over 60 ms at 1 down to 1 ms at 127. Sample-based techno kicks are
//        cut at the next beat (RY Divinity's are exactly one beat long), which is what lets a long,
//        sustained body sit under a four-on-the-floor without stacking.
//   RMB  rumble: low-passed noise and a sine at the kick's own note under a swell that rises
//        after the hit and dies like a reverb's low end, added before the chain's drive so body
//        and rumble distort together (after fm1-HYP1's kick, GPL-3, reimplemented). 0: none.
//   RLN  the rumble's length: the swell's fall, 0.1-1.2 s
//   HLD  hold: the body stays at full level for 0-400 ms before DEC's decay starts (a 909's amp
//        hold; RY Divinity's layered kicks hold their sub near full for about 300 ms). 0: as
//        before, the Enaga envelope from the first millisecond.
//
// And the SCN page's four slots (40-43), on a page of its own, TAPS: the rolling rumble of
// tempo-synced ghost hits (the "taps" rumble, 2026-11-29), beside TAIL's noise swell.
//   TAP  the first ghost's level against the hit; 0: none (a kit from before TAPS loads 0)
//   TDV  the division between ghosts: 1/32, 1/16, 1/8T, 1/8, 1/4
//   TFB  each ghost against the one before, 20-75%
//   TDC  a ghost's length, 10-120 ms
// Each ghost is a sine at the kick's note, added before the chain's drive like the rumble, so
// the drive and the drum bus make it a rolling growl. A new hit starts the run again.
//
// It reads the SRC page (0-3), the AMP page (8-11), PNCH (24-27), TAIL (28-31) and TAPS
// (40-43); FLTR and FX belong to the insert chain.
#pragma once

#include <enaga/dsp.hpp>

#include "levelglide.hpp"
#include "track.hpp"

namespace kern::mach {

// PNCH's knob curves, for the screen as well as for prepare().
float kick_knock_seconds(uint8_t value);     // KND: 1-16 ms
float kick_choke_seconds(uint8_t value);     // CHK: 0 off, else 60 ms at 1 to 1 ms at 127
int kick_drop_cents(uint8_t value);          // DRP: 0 to -1200, where the fall ends

class Kick final : public Machine {
public:
    void init(float sample_rate) override;
    void prepare(const TrackParams &params) override;
    void trigger(const Trig &trig) override;
    void release_all() override;
    void kill_all() override;
    void render_add(float *out, int frames) override;
    bool active() const override { return active_; }
    const char *param_name(int index) const override;

    // f0 as TUN last set it, in Hz, before the trig note transposes it. For the UI, and for
    // tests that pin the tuning.
    float base_frequency() const { return base_hz_; }

    static constexpr int kVoices = 2;

private:
    // The slice render_add works in, so every scratch buffer is a fixed member array: nothing is
    // allocated and nothing large goes on the stack. KERN_BLOCK_FRAMES is 64; a longer call is
    // cut into slices of this size.
    static constexpr int kBlock = 64;
    // The declick fade a stolen voice gets, and the level below which it is not worth one.
    static constexpr int kFadeFrames = 24;              // 0.5 ms at 48 kHz
    static constexpr float kFadeStep = 1.0f / float(kFadeFrames);
    static constexpr float kFadeFloor = 0.01f;

    struct Voice {
        enaga::dsp::Envelope amp, transient;
        enaga::dsp::Svf click_band;                  // the reference's 5 kHz Q 2 on the click
        enaga::dsp::OnePole noise_lp, noise_hp;      // attack noise, 0.05 minus 0.005
        enaga::dsp::OnePole tone_lp;                 // the output low-pass
        enaga::dsp::Svf tick_hp;                     // TCK's 3 kHz high-pass
        float phase = 0.0f;
        float fm_env = 0.0f;
        float knock_env = 0.0f;    // KNK's pitch envelope
        float tick_env = 0.0f;     // TCK's level envelope
        float drop_env = 1.0f;     // DRP: 1 at the hit, falling towards 0 (the full drop)
        bool held = false;         // HLD: this hit runs the hold envelope, not `amp`
        float hold_level = 0.0f;   // its level
        int hold_left = 0;         // and the frames it still holds
        float slew = 0.0f;         // the click gate's slew limiter
        float click_hp = 0.0f;     // the click's one-pole high-pass state
        float note_ratio = 1.0f;   // the trig note's frequency ratio against note 60
        float trigger_level = 1.0f;   // 0.3 + 0.7 * accent, as in the reference
        float gain = 1.0f;         // the declick fade's current gain
        int hold = 0;              // frames the phase is still pinned at 0.25
        int gate = 0;              // frames the click gate is still high
        int fade = 0;              // frames of fade left, 0 when not fading
        float fade_step = 1.0f / 24.0f;   // gain lost a frame while fading
        int wait = 0;              // frames until `next` starts
        bool pending = false;
        Trig next{};

        // An envelope with sustain 0 ends up in the `sustain` stage, not `idle`, so neither
        // Envelope::active() nor the stage alone can say a one-shot voice has finished: its
        // level is what tells us. The attack is excluded because it starts from zero.
        static bool done(const enaga::dsp::Envelope &e) {
            const enaga::dsp::Envelope::Stage s = e.stage();
            return s == enaga::dsp::Envelope::idle ||
                   (s != enaga::dsp::Envelope::attack && e.level() < 1e-4f);
        }
        bool sounding() const { return held ? hold_level > 1e-4f : !done(amp); }
        float level() const { return held ? hold_level : amp.level(); }
        bool busy() const { return pending || sounding(); }
    };

    void start(Voice &voice);
    void silence(Voice &voice);
    void render_voice(Voice &voice, float *out, int n);
    void run(Voice &voice, float *out, int n);

    Voice voices_[kVoices];
    enaga::dsp::Random rng_{0x5F2A41C7u};
    enaga::dsp::Random tick_rng_{0x2C9E5B13u};    // TCK's own, so the click's noise never moves
    enaga::dsp::EnvelopeShape amp_shape_{};
    enaga::dsp::EnvelopeShape transient_shape_{};
    enaga::dsp::SvfCoefficients click_coefficients_{};
    enaga::dsp::SvfCoefficients tick_coefficients_{};

    float rate_ = 44100.0f;
    float inv_rate_ = 1.0f / 44100.0f;
    int hold_frames_ = 62;         // 1.3 ms
    int gate_frames_ = 48;         // 1 ms
    float base_hz_ = 55.0f;        // TUN
    float fm_amount_ = 0.0f;       // FMA
    float fm_decay_ = 0.9f;        // FMD, as a per-sample multiplier
    float dirtiness_ = 0.0f;       // DRT, 0-1 (the body drive below; the shaper runs clean)
    float click_level_ = 0.0f;     // CLK
    float tone_ratio_ = 1.0f;      // TON, as 2^(tone * 4)
    float out_gain_ = 0.25f;       // LVL
    LevelGlide level_;             // out_gain_ as the voices mix it, glided
    float knock_amount_ = 0.0f;    // KNK: extra multiples of f0 at the hit, 0-15
    float knock_decay_ = 0.98f;    // KND, as a per-sample multiplier
    float tick_gain_ = 0.0f;       // the tick: TCK's ceiling x CLK's share
    float tick_own_ = 0.0f;        // TCK: the tick at CLK's top
    float tick_click_ = 0.0f;      // CLK's share of it, square law
    float body_drive_ = 0.0f;      // DRT: gain into the body's soft clip, 0 off
    float body_norm_ = 1.0f;       // and back, so a full-scale sine stays at full scale
    float tick_decay_ = 0.986f;    // the tick's 1.5 ms, as a per-sample multiplier
    float drop_target_ = 1.0f;     // DRP: f0's ratio at the end of the fall, 1 (none) to 0.5
    float drop_rate_ = 0.0f;       // -1 / (the fall's time constant in frames)
    // The bytes PNCH's coefficients were last made from (four PNCH, then DEC), so prepare() pays
    // for its exponentials only when a knob moves. 0xFF: never made.
    uint8_t punch_bytes_[5] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    int choke_frames_ = 0;         // CHK: 0 off, else the fade a new hit gives the sounding one
    uint8_t choke_byte_ = 0;

    // TAIL's rumble and hold (RMB RLN HLD).
    float rumble_lp_[2] = {0.0f, 0.0f};
    float rumble_slow_ = 0.0f, rumble_fast_ = 0.0f;
    float rumble_phase_ = 0.0f;
    float rumble_inc_ = 0.0f;          // the last hit's f0, normalised
    float rumble_gain_ = 0.0f;         // RMB
    float rumble_slow_decay_ = 0.9999f;
    float rumble_fast_decay_ = 0.9994f;
    int hold_frames_amp_ = 0;          // HLD, in frames; 0 is the old envelope
    float hold_decay_ = 0.999f;        // DEC's time constant as a per-sample multiplier
    uint8_t tail_bytes_[3] = {0xFF, 0xFF, 0xFF};
    // TAPS (TAP TDV TFB TDC) and the tempo it divides.
    uint8_t taps_bytes_[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    float tick_frames_ = 0.0f;
    float taps_amount_ = 0.0f, taps_feedback_ = 0.5f, taps_decay_ = 0.999f;
    int taps_period_ = 1;
    float taps_ticks_ = 0.0f;          // TDV's division in ticks
    float taps_phase_ = 0.0f, taps_env_ = 0.0f, taps_level_ = 0.0f, taps_inc_ = 0.0f;
    int taps_count_ = 0;
    enaga::dsp::Random rumble_rng_{0x7A3C91E5u};   // the rumble's own noise (rendered into noise_)
    bool active_ = false;

public:
    void set_tick_frames(float frames) override;

private:
    void make_taps_period();
    float body_[kBlock] = {};
    float env_[kBlock] = {};
    float transient_env_[kBlock] = {};
    float click_[kBlock] = {};
    float noise_[kBlock] = {};
    float aux_[kBlock] = {};
};

}  // namespace kern::mach
