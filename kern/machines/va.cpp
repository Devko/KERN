// VA MONO, the bass voice. va.hpp has the topology and why the filter is on the SRC page.
//
// It also holds `VaVoice` and `VaSettings`, the voice and its control-rate block, which VA POLY
// (dsp/vapoly.cpp) holds six of. Everything below the "--- the voice" rule is therefore shared
// code: the cost accounting in this comment is per VOICE, so VA POLY's figure is six times it,
// except for `prepare`, which VA POLY pays once a block however many voices sound.
//
// --- what is expected to dominate -----------------------------------------------------------
//
// One voice, so this is per block of 64 frames, counting multiplies and adds in the hot loops
// only. The comparison that matters is Enaga's own measured VA voice -- `examples/synth`, 1,868
// cycles per voice per block, 0.377% of the 496,000-cycle block -- because this file is built
// on the same primitives and in the same shape, and because the whole of STRATA's budget is
// derived from that figure. These are the numbers the central measurement (docs/BUDGET.md,
// PLAN.md M0.5) should be compared against.
//
//   stage                expected to dominate                            flops/sample
//   OSC 2 (sync)         enaga_oscillator_sync_add: a PolyBLEP pulse      ~16   THE LARGEST
//   (OS2 64+ only)       PLUS a band-limited restart wherever OSC 1's           STAGE
//                        phase wraps, so it carries two corrections
//                        and runs a sample ahead of the block.
//   OSC 1 (saw)          enaga_oscillator_add: the ramp and one            ~9
//                        PolyBLEP correction per wrap.
//   filter               Svf::process: two one-pole integrators and        ~9 (12 dB)
//                        the output mix. 24 dB is Svf::cascade, two       ~12 (24 dB)
//                        poles for about the price of one, so LP24 is
//                        NOT twice LP12.
//   soft clip            enaga_soft_clip_buffer after the filter: a        ~7
//                        clamp and a cubic. This is what bounds the
//                        voice to +-1 however far resonance pushes it,
//                        and it is the 303's dirt as RES comes up.
//   SUB (triangle)       naive, piecewise linear: no PolyBLEP and no       ~5
//                        polynomial. A sine sub would cost ~13.
//   amp env + VCA        Envelope::render, enaga_multiply, and the         ~6
//   + output ramp        gain ramp into the caller's buffer.
//   noise                one xorshift to float and a mix. Always on,        ~3
//                        with no level test to skip it, because the
//                        trace is part of the voice: the level is a
//                        constant and is never 0.
//   control step         once per 16 frames: the glide, the filter        ~4.5
//   (1/16 rate)          envelope's step, one semitones() for the
//                        pitch, one tan_pi and three reciprocals for
//                        the coefficients. Per sample this would be
//                        the single costliest thing in the file.
//   prepare (1/64 rate)  four EnvelopeShape::make (twelve exp() in       ~2.5
//                        all, since accent has shapes of its own) and
//                        four exp2 for the knob curves. PER BLOCK, not
//                        per voice: VA POLY's six voices share one.
//
// So about 65 flops/sample with LP24. Against Enaga's measured VA voice (1,868 cycles per block
// = 29 cycles/sample for roughly 70-80 flops/sample, so ~2.5 flops per cycle on this core) that
// is **about 1,660 cycles per voice per block, ~0.89x a full VA voice, 0.33% of the block** --
// inside the target, which it should be: the reference carries three ADSRs, two LFOs and an
// eight-slot modulation matrix that this voice does not.
//
// **That derivation is wrong by a factor of eleven, and the table above is still here because
// the SHAPE of it is right.** Measured on the emulator, a voice costs about 18,900 cycles a
// block, not 1,660 (docs/BUDGET.md, "VA POLY costs 4.25 points per voice" and the optimisation
// loop after it). 2.5 flops per cycle was taken from Enaga's example and is far too generous
// for this code, which is branchier and, in the GCC-only build the figure was taken from, not
// pipelined at all. The ORDER of the stages has held up -- the synced pulse really is the
// largest, the control step really is about a fifth of a voice -- so read this table for what
// to attack and docs/BUDGET.md for what anything costs.
//
// All of the per-sample work is in C block functions that cl6x compiles and pipelines: Enaga's
// for the oscillators, the noise, the filter and the envelope, and `kmach_va_tail` in
// dsp/valoops.ti.c for the output tail -- the soft clip, the amplitude envelope and the ramped
// add into the bus, fused into one pass. That fusion is what this comment used to ask for; it
// replaced three passes over the slice and two round-trips of `work` through memory, and
// docs/BUDGET.md has what it was worth. There is no hand-written loop left in this file.
#include "va.hpp"

#include "lfo.hpp"         // SCN's SPD is the LFO's RAT: lfo_free_hz, lfo_sync_ticks
#include "wavetable.hpp"

#include "tihints.h"
#include "valoops.h"

namespace kern::mach {
namespace {

using enaga::dsp::EnvelopeShape;
using enaga::dsp::Svf;
using enaga::dsp::SvfCoefficients;
using enaga::dsp::Wave;
using enaga::dsp::clamp;
using enaga::dsp::exp;
using enaga::dsp::exp2;
using enaga::dsp::reciprocal;
using enaga::dsp::semitones;
using enaga::dsp::tan_pi;

// --- the oscillator levels ----------------------------------------------------------------
//
// The OSC page picks the waves and what OSC 2 does; these are the levels each choice runs at,
// set so every choice is about as loud as a lone saw (two detuned saws add in power, so each
// is 1/sqrt(2) of one), and so the sum runs the post-filter soft clip slightly into its curve.
// KERN: RES, the clip's drive and DRV's input glide over this time constant (run()).
constexpr float kToneGlideS = 0.006f;
constexpr float kToneSnap = 1.0e-4f;
constexpr float kLevelOsc1 = 0.60f;        // OSC 1 alone
constexpr float kLevelDetune = 0.43f;      // each of the two in DET's zone
constexpr float kLevelSync1 = 0.28f;       // SYN: OSC 1 is the body underneath ...
constexpr float kLevelSync2 = 0.46f;       // ... and the synced OSC 2 is the voice
constexpr float kLevelSyncAccent = 0.16f;  // an accent brings the sync forward
constexpr float kLevelSubMax = 0.50f;      // SUB at 127: triangle, an octave down
constexpr float kLevelNoise = 0.016f;      // a trace of grit
constexpr float kLevelNoiseAccent = 0.050f;

// OS2's zones: 0 OFF, 1-63 DET, 64-127 SYN.
constexpr float kDetuneMaxSemis = 0.60f;   // DET at 63: 60 cents between the two (square law)
constexpr float kSyncMaxSemis = 24.0f;     // SYN at 127: OSC 2 two octaves above OSC 1
// WAV: 0-31 the saw, 32-127 a pulse from square (50%) to thin (8%).
constexpr uint8_t kPulseFirst = 32;
constexpr float kPulseNarrowest = 0.08f;

// LP24's first stage is a gentle, Butterworth-damped pole pair (Q 0.71); only the second
// resonates. That keeps the 4-pole knee sharp and the resonance one controllable peak.
constexpr float kStageOneK = 1.414f;

// RES's curve: k = 2 x (kResFloorK / 2)^r, so the resonant peak rises by about the same number
// of dB for every count (va_resonance_k), minus a last push that takes k just below zero over
// the top few counts, where the filter self-oscillates at the level the resonance limiter in
// run() allows (kResLimitSq).
[[maybe_unused]] constexpr float kResFloorK = 0.03f;   // documents kResFloorOctaves
constexpr float kResOscillate = 0.04f;
constexpr float kResFloorOctaves = -6.0589f;   // log2(kResFloorK / 2)
// The resonance limiter (VaVoice::run): above this amplitude, squared, of the resonant stage,
// k rises by kResLimitDamp per unit of excess.
constexpr float kResLimitSq = 0.4f;
constexpr float kResLimitDamp = 0.08f;

// DRV: the gain into the filter's input clip, 0.6 at 0 (the oscillator sum stays almost clean)
// to 6 at 127, and how much of it also lifts the post-filter clip.
constexpr float kPreDriveLow = 0.7f;
constexpr float kPreDriveOctaves = 3.1f;   // 0.7 x 2^3.1 = 6
constexpr float kPostDriveFromDrv = 0.6f;
// A driven voice is denser: LVL loses up to 0.9 dB. STRATA trimmed 0.45 (-5.2 dB), which the
// machine tour measured as DRV turning every VA 5 dB quieter end to end (KERN, 2026-12-12).
constexpr float kDriveLevelTrim = 0.1f;

// --- the knob curves ------------------------------------------------------------------------
constexpr float kTuneStep = 24.0f / 64.0f;     // +-24 semitones, exactly 0 at knob 64
constexpr float kCutoffLowHz = 35.0f;
constexpr float kCutoffOctaves = 8.4214f;      // log2(12000 / 35)
constexpr float kEnvSemitones = 66.0f;         // 5.5 octaves of cutoff at ENV 127
constexpr float kDecayLowS = 0.015f;
constexpr float kDecayOctaves = 7.3219f;       // log2(2.4 / 0.015): 15 ms to 2.4 s
constexpr float kAttackOctaves = 10.9658f;     // log2(5 / 0.0025): ATK, 2.5 ms to 5 s
constexpr float kReleaseOctaves = 7.0589f;     // log2(8 / 0.06): REL, 60 ms to 8 s
constexpr float kGlideScaleS = 0.004f;
constexpr float kGlideOctaves = 7.0f;          // 0 to 0.5 s, and 0 means 0
// The soft clip bounds the voice to +-1, so this times the accent's gain is the machine's hard
// ceiling: 0.72 x 1.4 = 1.008. It is calibrated on the LOUDEST case (accent, full resonance,
// velocity 127), which means a plain note at LVL 127 peaks nearer 0.5 -- a bass sitting a few
// dB under the kick, which is where a bass belongs, and MIXER mode has the fader for the rest.
constexpr float kHeadroom = 0.72f;

// Filter character (run(), KERN SN22): the resonant stage's integrator saturates as u - sat u^3
// (valoops.h). sat rises from 0 at k = kSatFromK (RES about 45 %) to kSatMax at self-oscillation,
// on a square law. machines/QUALITY.md "Sound pass 2" has the measurements behind the numbers.
constexpr float kSatFromK = 0.5f;
constexpr float kSatMax = 0.12f;
constexpr float kSatNoLimit = 1.0e30f;

// Drift (run(), "Drift", KERN SN21): how far, how fast, how long each target holds.
constexpr float kDriftSemis = 0.04f;
constexpr float kDriftGlideS = 0.4f;
constexpr float kDriftHoldMinS = 0.25f;
constexpr float kDriftHoldSpanS = 0.75f;

// --- the amplitude and filter envelopes -----------------------------------------------------
//
// EnvelopeShape::make wants a time to within 1% of the target, NOT a time constant
// (docs/ENAGA_API.md, "Gotchas"). Every time below is already a time to 1%, which is what DEC
// is defined as, so there is no ln(100) factor here -- contrast dsp/kick.cpp, which converts
// published time constants and therefore has to multiply by it.
constexpr float kAttackS = 0.0025f;            // short, but not a step: a step clicks
constexpr float kAttackAccentS = 0.0015f;      // an accent snaps, but 0.6 ms ticked on a low note
constexpr float kReleaseS = 0.060f;            // what STOP-once leaves behind
constexpr float kFilterAttackS = 0.0005f;      // the sweep starts at once
constexpr float kFilterReleaseS = 0.040f;
constexpr float kFilterDecayRatio = 0.55f;     // the sweep is shorter than the note: the "wow"
constexpr float kAccentDecayRatio = 0.82f;     // an accented note is a little shorter
constexpr float kAccentFilterRatio = 0.5f;     // and its sweep is a lot shorter
// With ATK up, the accent's attack keeps the proportion the two fixed attacks above have, and the
// filter's release keeps its proportion to the amplitude's, so it closes as the note fades.
constexpr float kAccentAttackRatio = kAttackAccentS / kAttackS;
constexpr float kFilterReleaseRatio = kFilterReleaseS / kReleaseS;

// --- accent ---------------------------------------------------------------------------------
constexpr float kAccentGain = 1.40f;           // louder, but that is the least of it
constexpr float kAccentCutSemis = 10.0f;       // the base cutoff opens
constexpr float kAccentEnvScale = 1.5f;        // and the sweep above it reaches further
// But never more than this far above where the plain note's sweep is at that moment. Uncapped,
// an acid patch (CUT 26, ENV 100) swept from 115 Hz to about 18 kHz in a few milliseconds on an
// accent, which is heard as a tick on every accented note rather than a brighter one (the sound
// review, 2026-11-27). Capped, the same patch peaks near 6.5 kHz. Where the plain sweep is under
// 16 semitones, x1.5 + 10 stays inside the cap and the accent is what it always was.
constexpr float kAccentMaxSemis = 18.0f;
constexpr float kVelocityFloor = 0.25f;        // velocity 1 is a quarter the level, not silence
// Velocity to cutoff (D15), per machine: semitones per unit of velocity (0-1) away from 100.
// VA MONO the most, because velocity is how a line breathes; at 24, velocity 127 opens a bass
// by 5 semitones and velocity 40 closes it by 11. The polys less, since a chord's voices share
// it; WAVE POLY least, its tables carry their own brightness.
constexpr float kVelocityRef = 100.0f * (1.0f / 127.0f);
constexpr float kVelCutVaMono = 24.0f;
constexpr float kVelCutWaveMono = 18.0f;
// (VA POLY 18 and WAVE POLY 14 are in dsp/vapoly.cpp.)
// FDE's slot (core/project.hpp, kSlotFdec: dsp/ reads the slot number, not the header).
constexpr int kSlotFilterDecay = 4;

// A one-pole coefficient that reaches its target to within 1% in `seconds`, stepped at `rate`.
// The same arithmetic EnvelopeShape::make uses, which is why glide and the envelopes agree
// about what a time means. Returns 1 (arrive at once) for anything under one step.
float to_target(float seconds, float rate) {
    const float steps = seconds * rate;
    return steps < 1.0f ? 1.0f : 1.0f - exp(-EnvelopeShape::kSpan * reciprocal(steps));
}

// The longest gate a note may carry, in frames: five minutes at 48 kHz, the same cap as VA
// POLY's (vapoly.cpp says why).
constexpr uint32_t kGateMax = 14400000u;

}  // namespace

// --- parameters -----------------------------------------------------------
//
// SRC -- the voice: its tuning and its filter. The filter is here rather than on AMP because it
// IS this machine's source character; the insert chain's FLTR page is the track's utility
// filter and is a different thing (see va.hpp).
//   0  TUN  tune, (knob - 64) * 24/64 semitones: +-24, exactly 0 at 64, exactly +12 at 96 and
//           -12 at 32. The trig note transposes on top of it, so note 60 sounds at TUN.
//   1  MOD  voice filter mode, in four zones that are deliberately NOT equal:
//              0-63   LP24    two poles cascaded: the acid filter, and half the knob because
//                             that is where a bass lives
//              64-95  LP12    one pole, the gentler roll-off
//              96-111 BP12    nasal, hollow: the one for mid-bass and reese-ish tones
//              112-127 HP12   for a bass layer that leaves the kick its own room
//           The default kit leaves every knob at 64, so the untouched default is LP12 rather
//           than a band-pass, which is what the weighting is for.
//   2  CUT  base cutoff, 35 Hz to 12 kHz exponential (8.42 octaves), so about 650 Hz at 64.
//           The filter envelope and the accent open it from there; nothing closes it, which is
//           why the knob's bottom end has to be genuinely closed.
//   3  RES  resonance, k = 2 x (kResFloorK / 2)^r less a small term at the very top, so each
//           count adds about the same number of dB to the peak (the old linear-in-k knob did
//           nothing for its first three quarters). Around 124 k crosses zero and the filter
//           self-oscillates, held at a fixed level by the control-rate limiter in run(). It
//           also drops the oscillator level by up to 30% and raises the post-filter soft
//           clip's drive by up to 30%, which is how the squelch gets dirty rather than just loud.
//           LP24's first stage stays at Butterworth damping, so the resonance is the second
//           stage's alone and LP24 squelches as hard as LP12 (it peaked at +4.6 dB before).
// AMP -- the envelopes and the output. Slot 0 is the decay and slot 3 the level on every STRATA
// machine, which this one keeps.
//   8  DEC  decay, 15 ms to 2.4 s exponential (about 190 ms at 64). ONE knob for both
//           envelopes, 303-style: the amplitude falls over DEC and the filter over 0.55 x DEC,
//           so the sweep always lands at the front of the note. With SUS (the ASR page) at 0
//           this is also the note's length; with SUS up it is the fall to the sustain level.
//   9  ENV  how much of the filter envelope reaches the cutoff, 0 to +66 semitones (5.5
//           octaves). At 0 the filter is static -- a dub bass; wide open with RES up it is the
//           acid squelch. The only knob an accent multiplies rather than replaces.
//  10  GLD  glide time, 0 to 0.5 s as 0.004 * (2^(7u) - 1), so 0 really is 0 and 64 is a
//           usable 42 ms. Portamento on every note; a slid step glides too, but never faster
//           than 55 ms (see start()). MONO's own knob: VA POLY spends this slot on DET.
//  11  LVL  output level, square law. Square gives usable control over the quiet end.

// ASR -- the note envelope, a page of its own after the arp (dsp/track.hpp: SRC and AMP are full).
// Every knob at 0 is EXACTLY the envelope this machine had before the page existed -- the same
// constants, not a curve that happens to land near them -- so an older kit, which loads with
// the four bytes at 0, keeps its envelope.
//  24  ATK  attack, 2.5 ms to 5 s exponential. The accent's attack scales with it (0.6 ms at
//           0), and above 0 the filter envelope's attack follows it too, so a slow pad swells
//           open as it fades in rather than arriving bright.
//  25  SUS  sustain, 0 to 1 of the peak, linear. At 0 the note is a one-shot whose length is
//           DEC, as it always was. Above 0 the note holds at SUS for as long as the KEYS pad is
//           held, or for the step's LEN; DEC becomes the fall from the peak to it. On VA MONO the
//           step's LEN only counts once SUS is up (va.hpp, gate_).
//  26  REL  release, 60 ms to 8 s exponential: the tail after the key comes up or LEN ends.
//           The filter's release keeps its old 2:3 proportion to it.
//  27  FSU  filter sustain, 0 to 1 of the filter envelope's sweep (ENV). At 0 the sweep
//           closes back to CUT over 0.55 x DEC, the 303 shape; up, it holds open, so a long pad
//           does not dull while it sustains.
//
// OSC -- the oscillators and the drive, the eighth page. An older kit loads WAV 0, OS2 0, SUB 102,
// DRV 0 (core/project.hpp, kKitOscLegacy): a saw and the old sub, without the old engine's
// always-on synced pulse, which is the closest thing the new page can play.
//  28  WAV  OSC 1's wave: 0-31 saw; 32-127 pulse, a square at 32 narrowing to 8% at 127.
//  29  OS2  OSC 2: 0 off; 1-63 a detuned second saw, 0.6 x u^2 semitones apart, the pair split
//           around the pitch so the note stays in tune; 64-127 a pulse hard-synced to OSC 1,
//           +0 at 64 to +24 semitones at 127. An accent lifts the synced pulse.
//  30  SUB  the triangle sub an octave down, level 0 to 0.5 linear. 0 skips it.
//  31  DRV  drive: a soft clip before the filter, 0.7 x 2^(3.1 x drv) into the clip, plus up to
//           60% more post-filter drive. The output is trimmed by 0.1 x drv^2 (KERN; STRATA 0.45,
//           which made the knob a 5 dB fade) so turning it thickens the sound at a level. 0 skips the pre-filter clip.
//
// SCN -- the WAVE pair's wavetable scan, the ninth page, at 40 past a hole (dsp/track.hpp). Each
// note moves its own position from POS towards END, with no LFO and no envelope: the voice keeps
// a phase in cycles that gate_on() restarts (not on a slid WAVE MONO note, which carries on), and
// every control step turns it into a travel u, 0-1, and the position into POS + (END - POS) x u,
// before MOT adds the filter envelope. A chord's voices start together and so scan together.
// An older kit loads MOD 0, SPD 28, END 127, CRV 64 (core/project.hpp, kKitScnDefault).
//  40  MOD  the mode, a number 0-9 (ScanMode): OFF FWD REV LOOP LREV PING RET SINE RAND DRFT.
//           OFF is the page away: nothing below is computed and the voice is the one it was.
//  41  SPD  one cycle's length, as the LFO's RAT: 0-63 free, 16 s to 31 ms (0.0625 to 32 Hz);
//           64-127 synced to the clock, 8 bars down to a 1/32. A one-shot mode's sweep is one
//           cycle; PING and RET go there and back in one.
//  42  END  where the scan heads, frames 0-15 as POS. END below POS scans downwards.
//  43  CRV  the travel's curve, u^c with c = 8^((crv - 64) / 64): 64 straight, down to 0 a fast
//           start that slows into END, up to 127 a slow start that rushes there.
//
// Control rate only: a phase add, a compare or two and at most an exp2 and a log2 for CRV per
// voice per control step. The per-sample loop reads the frames it read before, so the scan
// costs the same as turning POS by hand, which a moving position already did cheaply
// (waveloops.h: the crossfade ramps across the slice).

float va_attack_seconds(uint8_t value) {
    return value == 0 ? kAttackS : kAttackS * exp2(kAttackOctaves * float(value) * (1.0f / 127.0f));
}

float va_release_seconds(uint8_t value) {
    return value == 0 ? kReleaseS
                      : kReleaseS * exp2(kReleaseOctaves * float(value) * (1.0f / 127.0f));
}

VaOsc2 va_osc2_mode(uint8_t value) {
    if (value == 0) return VaOsc2::off;
    return value < 64 ? VaOsc2::detune : VaOsc2::sync;
}

float va_osc2_detune_cents(uint8_t value) {
    if (va_osc2_mode(value) != VaOsc2::detune) return 0.0f;
    const float u = float(value) * (1.0f / 63.0f);
    return 100.0f * kDetuneMaxSemis * u * u;
}

float va_osc2_sync_semitones(uint8_t value) {
    if (va_osc2_mode(value) != VaOsc2::sync) return 0.0f;
    return kSyncMaxSemis * float(value - 64) * (1.0f / 63.0f);
}

int va_pulse_percent(uint8_t value) {
    if (value < kPulseFirst) return 0;
    const float u = float(value - kPulseFirst) * (1.0f / float(127 - kPulseFirst));
    return int(100.0f * (0.5f - (0.5f - kPulseNarrowest) * u) + 0.5f);
}

float va_resonance_k(uint8_t value) {
    const float r = float(value) * (1.0f / 127.0f);
    const float r2 = r * r;
    const float r8 = r2 * r2 * r2 * r2;
    return 2.0f * exp2(r * kResFloorOctaves) - kResOscillate * r8;
}

int va_wave_table(uint8_t value) { return int(value) >> 3; }

float va_wave_position(uint8_t value) {
    return float(value) * (float(kWaveFrames - 1) / 127.0f);
}

float va_wave_motion(uint8_t value) {
    const float u = clamp((float(value) - 64.0f) * (1.0f / 63.0f), -1.0f, 1.0f);
    return u * float(kWaveFrames - 1);
}

float va_wave_detune_cents(uint8_t value) {
    const float u = float(value) * (1.0f / 127.0f);
    return 100.0f * kDetuneMaxSemis * u * u;
}

static_assert(kScanModes == kKitScanModes, "core/project.hpp counts the scan modes too");

const char *va_scan_mode_name(ScanMode mode) {
    switch (mode) {
        case ScanMode::fwd: return "FWD";
        case ScanMode::rev: return "REV";
        case ScanMode::loop: return "LOOP";
        case ScanMode::loop_rev: return "LREV";
        case ScanMode::ping: return "PING";
        case ScanMode::ret: return "RET";
        case ScanMode::sine: return "SINE";
        case ScanMode::random: return "RAND";
        case ScanMode::drift: return "DRFT";
        default: return "OFF";
    }
}

float va_scan_end(uint8_t value) { return va_wave_position(value); }

float va_scan_curve(uint8_t value) {
    return value == 64 ? 1.0f : exp2(3.0f * (float(value) - 64.0f) * (1.0f / 64.0f));
}

float va_scan_travel(ScanMode mode, float phase, float curve) {
    const float whole = float(int(phase));
    const float t = phase - whole;
    const auto tri = [](float x) { return x < 0.5f ? 2.0f * x : 2.0f - 2.0f * x; };
    // The random modes' picture: a fixed frame a cycle, from a hash of the cycle's number.
    const auto frame = [](float cycle) {
        uint32_t h = uint32_t(int(cycle)) * 2654435761u + 0x9E3779B9u;
        h ^= h >> 15;
        h *= 2246822519u;
        h ^= h >> 13;
        return float(h >> 8) * (1.0f / 16777216.0f);
    };
    float u = 0.0f;
    switch (mode) {
        case ScanMode::fwd: u = phase < 1.0f ? phase : 1.0f; break;
        case ScanMode::rev: u = phase < 1.0f ? 1.0f - phase : 0.0f; break;
        case ScanMode::loop: u = t; break;
        case ScanMode::loop_rev: u = 1.0f - t; break;
        case ScanMode::ping: u = tri(t); break;
        case ScanMode::ret: u = phase >= 1.0f ? 0.0f : tri(t); break;
        case ScanMode::sine: u = 0.5f - 0.5f * enaga::dsp::cos_turns(t); break;
        case ScanMode::random: u = frame(whole); break;
        case ScanMode::drift: {
            const float a = frame(whole - 1.0f), b = frame(whole);
            u = a + (b - a) * (t * t * (3.0f - 2.0f * t));
            break;
        }
        default: break;
    }
    if (curve != 1.0f && u > 0.0f && u < 1.0f) u = exp2(curve * enaga::dsp::log2(u));
    return u;
}

float va_scan_increment(uint8_t value, float inv_rate, float tick_frames) {
    const uint32_t ticks = lfo_sync_ticks(value);
    if (ticks == 0) return lfo_free_hz(value) * inv_rate;
    return tick_frames > 0.0f ? reciprocal(float(ticks) * tick_frames) : 0.0f;
}

VaMode va_mode_from(uint8_t value) {
    // Three compares, no division: the C674x has no integer divide instruction at all, so even
    // at control rate a `/` is a libgcc call rather than one cycle.
    if (value < 64) return VaMode::lp24;
    if (value < 96) return VaMode::lp12;
    if (value < 112) return VaMode::bp12;
    return VaMode::hp12;
}

VaSettings VaSettings::make(const TrackParams &params, float rate, float inv_rate) {
    VaSettings s;
    s.rate = rate;
    s.inv_rate = inv_rate;
    const float control_rate = rate * (1.0f / float(VaVoice::kControl));

    s.tune = (float(params.get(0)) - 64.0f) * kTuneStep;
    s.mode = va_mode_from(params.get(1));
    s.cutoff_hz = kCutoffLowHz * exp2(kCutoffOctaves * params.unit(2));

    const float resonance = params.unit(3);
    s.k_res = va_resonance_k(params.get(3));
    const float makeup = 1.0f - 0.3f * resonance;  // keep the filter's input out of the clip
    const float drv = params.unit(Page::osc, 3);
    s.drive = (1.0f + 0.3f * resonance) * (1.0f + kPostDriveFromDrv * drv);  // the clip's dirt
    // DRV 0 is no input stage at all (Enaga's filter alone); above it, the gain into the clip.
    s.pre_drive = drv > 0.0f ? kPreDriveLow * exp2(kPreDriveOctaves * drv) : 0.0f;
    s.inv_pre_drive = drv > 0.0f ? reciprocal(s.pre_drive) : 0.0f;

    // The OSC page.
    const uint8_t wav = params.get(Page::osc, 0);
    const uint8_t os2 = params.get(Page::osc, 1);
    s.wave = wav < kPulseFirst ? Wave::saw : Wave::pulse;
    s.width = wav < kPulseFirst ? 0.5f : float(va_pulse_percent(wav)) * 0.01f;
    s.osc2 = va_osc2_mode(os2);
    float level1 = kLevelOsc1, level2 = 0.0f, accent2 = 0.0f;
    s.ratio1 = 1.0f;
    s.ratio2 = 1.0f;
    if (s.osc2 == VaOsc2::detune) {
        const float half = va_osc2_detune_cents(os2) * 0.005f;   // semitones each way
        s.ratio1 = semitones(-half);
        s.ratio2 = semitones(half);
        level1 = kLevelDetune;
        level2 = kLevelDetune;
    } else if (s.osc2 == VaOsc2::sync) {
        s.ratio2 = semitones(va_osc2_sync_semitones(os2));
        level1 = kLevelSync1;
        level2 = kLevelSync2;
        accent2 = kLevelSyncAccent;
    }
    const float level_sub = kLevelSubMax * params.unit(Page::osc, 2);

    s.decay_s = kDecayLowS * exp2(kDecayOctaves * params.unit(8));
    // FDE (D8): 0 keeps the 303 tie, a sweep 0.55 x DEC long; above it the sweep has its own
    // time on DEC's curve, so a short squelch can sit on a long note and a slow bloom on a pluck.
    const uint8_t fde = params.get(kSlotFilterDecay);
    s.filter_decay_s = fde == 0 ? s.decay_s * kFilterDecayRatio
                                : kDecayLowS * exp2(kDecayOctaves * params.unit(kSlotFilterDecay));
    s.env_semis = params.unit(9) * kEnvSemitones;

    const float level = params.unit(11);
    s.out_gain = kHeadroom * level * level * (1.0f - kDriveLevelTrim * drv * drv);

    // The ASR page. Each 0 takes the old constant itself rather than the curve's value at 0, so
    // a kit from before the page renders bit-identically (the table above).
    const uint8_t atk = params.get(Page::asr, 0);
    const uint8_t rel = params.get(Page::asr, 2);
    s.attack_s = va_attack_seconds(atk);
    s.release_s = va_release_seconds(rel);
    s.sustain = params.unit(Page::asr, 1);
    s.filter_sustain = params.unit(Page::asr, 3);
    const float attack_accent = atk == 0 ? kAttackAccentS : s.attack_s * kAccentAttackRatio;
    const float filter_attack = atk == 0 ? kFilterAttackS : s.attack_s;
    const float filter_release = rel == 0 ? kFilterReleaseS : s.release_s * kFilterReleaseRatio;

    // Accent has shapes of its own rather than scaling a shape, because an envelope shape is a
    // set of one-pole coefficients: there is nothing linear to scale.
    s.amp_shape = EnvelopeShape::make(s.attack_s, s.decay_s, s.sustain, s.release_s, rate);
    s.amp_shape_accent = EnvelopeShape::make(attack_accent, s.decay_s * kAccentDecayRatio,
                                             s.sustain, s.release_s, rate);
    s.fenv_shape = EnvelopeShape::make(filter_attack, s.filter_decay_s,
                                       s.filter_sustain, filter_release, control_rate);
    s.fenv_shape_accent =
        EnvelopeShape::make(filter_attack, s.filter_decay_s * kAccentFilterRatio,
                            s.filter_sustain, filter_release, control_rate);

    s.level_osc1 = level1 * makeup;
    s.level_osc2 = level2 * makeup;
    s.level_sub = level_sub * makeup;
    s.level_noise = kLevelNoise * makeup;
    s.accent_osc2 = accent2 * makeup;
    s.accent_noise = kLevelNoiseAccent * makeup;
    s.drift_semis = kDriftSemis;
    return s;
}

VaSettings VaSettings::make_wave(const TrackParams &params, float rate, float inv_rate, bool mono) {
    // The VA's own mapping for everything the two share, with the slots the WAVE pair spends
    // differently set to what makes `make` leave them out: no TUN, LP24, OSC 2 off, and on WAVE
    // MONO no drive (its fourth OSC slot is GLD).
    TrackParams p = params;
    p.set(0, 64);
    p.set(1, 0);
    p.set(page_first(Page::osc) + 0, 0);
    p.set(page_first(Page::osc) + 1, 0);
    if (mono) p.set(page_first(Page::osc) + 3, 0);
    VaSettings s = make(p, rate, inv_rate);

    s.table = va_wave_table(params.get(0));
    s.position = va_wave_position(params.get(1));
    s.motion = va_wave_motion(params.get(10));

    // WRP: the phase bend's knee moves from the middle (none) to 2% of the cycle.
    const float wrp = params.unit(Page::osc, 0);
    s.warped = wrp > 0.0f;
    const float knee = 0.5f - 0.48f * wrp;
    s.warp.knee = knee;
    s.warp.k1 = 0.5f * reciprocal(knee);
    s.warp.k2 = 0.5f * reciprocal(1.0f - knee);
    s.warp_speed = s.warp.k1 > s.warp.k2 ? s.warp.k1 : s.warp.k2;

    // SCN. A synced SPD leaves scan_inc for the machine, which knows the tempo.
    s.scan = va_scan_mode(params.get(Page::scn, 0));
    if (s.scan != ScanMode::off) {
        const uint8_t spd = params.get(Page::scn, 1);
        s.scan_sync_ticks = lfo_sync_ticks(spd);
        s.scan_inc = s.scan_sync_ticks == 0 ? lfo_free_hz(spd) * inv_rate : 0.0f;
        s.scan_end = va_scan_end(params.get(Page::scn, 2));
        s.scan_curve = va_scan_curve(params.get(Page::scn, 3));
    }

    // DET: a second reader of the same frames, the pair split around the pitch.
    const uint8_t det = params.get(Page::osc, 1);
    const float makeup = 1.0f - 0.3f * params.unit(3);
    if (det > 0) {
        const float half = va_wave_detune_cents(det) * 0.005f;
        s.osc2 = VaOsc2::detune;
        s.ratio1 = semitones(-half);
        s.ratio2 = semitones(half);
        s.level_osc1 = kLevelDetune * makeup;
        s.level_osc2 = kLevelDetune * makeup;
    }
    return s;
}

// --- the voice ------------------------------------------------------------

void VaVoice::reset_phases() {
    tone_fresh_ = true;
    wave_phase1_ = 0;
    wave_phase2_ = 0;
    wave_pos_ = -1.0f;
    scan_phase_ = 0.0f;
    scan_u_ = 0.0f;
    scan_to_ = -1.0f;
    scan_left_ = -1;
    osc1_.reset();
    osc2_.reset();
    sub_.reset();
    sync_carry_ = 0.0f;
    drive_prev_ = 0.0f;
    svf_a_.reset();
    svf_b_.reset();
}

void VaVoice::kill() {
    tone_fresh_ = true;
    amp_.kill();
    fenv_.kill();
    svf_a_.reset();
    svf_b_.reset();
    sync_carry_ = 0.0f;
    drive_prev_ = 0.0f;
    gain_ = 0.0f;
    choke_left_ = 0;
}

void VaVoice::reset() {
    reset_phases();
    kill();
    pitch_ = 60.0f;
    target_ = 60.0f;
    velocity_ = 1.0f;
    accent_ = false;
    slide_ = false;
}

void VaVoice::set_note(float velocity, bool accent, bool slide) {
    velocity_ = velocity;
    accent_ = accent;
    slide_ = slide;
}

void VaVoice::gate_on() {
    choke_left_ = 0;       // a choked voice taken for a new note is a new note, not a fade
    amp_.gate_on();        // from the level it is at: resetting it under a note is a click
    fenv_.gate_on(true);   // the sweep always starts from closed, however loud the old note was
    // SCN starts again from POS, unless the note slid: then it is the old note carrying on.
    if (!slide_) {
        scan_phase_ = 0.0f;
        scan_u_ = 0.0f;
        scan_from_ = 0.0f;
        scan_to_ = -1.0f;      // the random modes draw their first frame on the first step
        scan_left_ = -1;       // and every mode works its shape out afresh
    }
}

// SCN's shape at `phase`, 0-1, after CRV (va.cpp's header, "SCN"). The random modes draw from
// their own generator, never the noise's, so a scan leaves the noise stream as it was; they draw
// as the phase passes each whole cycle, so `phase` only ever moves forward between notes.
float VaVoice::scan_shape(const VaSettings &s, float phase) {
    const float whole = float(int(phase));
    const float t = phase - whole;                 // where in this cycle
    float u = 0.0f;
    if (s.scan == ScanMode::random || s.scan == ScanMode::drift) {
        // A new frame each cycle: scan_to_ is the frame this cycle heads for (RAND jumps to it at
        // once, DRFT glides from scan_from_ over the cycle), scan_from_ the one before.
        // scan_cycle_ counts the cycles drawn, and scan_to_ < 0 is a fresh note.
        const auto draw = [this]() {
            scan_seed_ = scan_seed_ * 1664525u + 1013904223u;
            return float(scan_seed_ >> 8) * (1.0f / 16777216.0f);
        };
        if (scan_to_ < 0.0f) {
            scan_from_ = draw();
            scan_to_ = scan_from_;
            scan_cycle_ = whole;
        }
        while (scan_cycle_ < whole) {
            scan_from_ = scan_to_;
            scan_to_ = draw();
            scan_cycle_ += 1.0f;
        }
        if (s.scan == ScanMode::random) {
            u = scan_to_;
        } else {
            const float e = t * t * (3.0f - 2.0f * t);     // smoothstep: no corner at a cycle
            u = scan_from_ + (scan_to_ - scan_from_) * e;
        }
    } else {
        u = va_scan_travel(s.scan, phase, 1.0f);
    }
    if (s.scan_curve != 1.0f && u > 0.0f && u < 1.0f) {
        u = exp2(s.scan_curve * enaga::dsp::log2(u));
    }
    return u;
}

// `phase` moved on by `by` cycles. The one-shot modes stop counting at their end; the others are
// held below 2^20 cycles, so a note held for days keeps its float resolution.
float VaVoice::scan_advance(const VaSettings &s, float phase, float by) const {
    float next = phase + by;
    if (s.scan == ScanMode::fwd || s.scan == ScanMode::rev || s.scan == ScanMode::ret) {
        return next > 1.0f ? 1.0f : next;
    }
    return next;
}

// SCN's travel for this control step, 0-1, and the phase moved on by the slice. The shape is
// worked out at the start of each stretch of kScanEvery steps and where the phase will be at its
// end, and ramped between: a block's worth of scan costs two shapes, not four. Any change -- a
// knob, a jump of RAND, LOOP going round -- is at most one stretch (1.3 ms) late and is ramped
// over it.
float VaVoice::scan_travel_step(const VaSettings &s, int n) {
    if (scan_left_ <= 0) {
        // A fresh note starts from its shape now; a running one (a slid note too) from where the
        // last stretch ended, so the ramp never jumps.
        const float now = scan_left_ < 0 ? scan_shape(s, scan_phase_) : scan_key_ + scan_slope_ * kScanEvery;
        const float ahead = scan_advance(s, scan_phase_, s.scan_inc * float(kControl * kScanEvery));
        scan_key_ = now;
        scan_slope_ = (scan_shape(s, ahead) - now) * (1.0f / float(kScanEvery));
        scan_left_ = kScanEvery;
    }
    const float u = scan_key_ + scan_slope_ * float(kScanEvery - scan_left_);
    scan_left_--;
    float next = scan_advance(s, scan_phase_, s.scan_inc * float(n));
    if (next >= 1048576.0f) {
        const float whole = float(int(scan_phase_));
        next -= whole;
        scan_cycle_ -= whole;
    }
    scan_phase_ = next;
    scan_u_ = u;
    return u;
}

// --- Drift (KERN, SN21, 2026-12-13) ---------------------------------------------------------
//
// An analogue oscillator is never quite on its note: its pitch wanders a few cents with heat and
// supply, slowly, and two of them wander apart. Locked digital oscillators are what made a held
// VA chord or a detuned bass sound static next to the Werk synths. Each oscillator heads for a
// random offset, held 0.25 to 1 s, through a 0.4 s one-pole: at kDriftSemis the pitch is within
// about 2 cents of the note most of the time and never more than 4 away (rms 1.4 cents,
// machines/QUALITY.md "Drift"). Deterministic per voice (its seed), so a render repeats exactly.
// (the constants are with kHeadroom, above)

float VaVoice::drift_next() {
    drift_seed_ = drift_seed_ * 1664525u + 1013904223u;
    return float(int32_t(drift_seed_) >> 8) * (1.0f / 8388608.0f);   // -1 .. 1
}

void VaVoice::drift_step(const VaSettings &s) {
    if (--drift_left_ > 0) return;
    drift_left_ = kDriftEvery;
    const float step_s = float(kControl * kDriftEvery) * s.inv_rate;
    if (--drift_hold_ <= 0) {
        drift1_to_ = drift_next();
        drift2_to_ = drift_next();
        const float hold_s = kDriftHoldMinS + kDriftHoldSpanS * (0.5f + 0.5f * drift_next());
        drift_hold_ = 1 + int(hold_s / step_s);
    }
    const float a = step_s * (1.0f / kDriftGlideS);
    drift1_ += a * (drift1_to_ - drift1_);
    drift2_ += a * (drift2_to_ - drift2_);
}

void VaVoice::run(const VaSettings &s, float *out, int n, float *work, float *env,
                  VaFilterCache *shared) {
    if (!sounding()) return;

    // --- one control step --------------------------------------------------------------
    // Everything transcendental in the voice is here, at a sixteenth of the sample rate: the
    // pitch, the filter envelope and one set of SVF coefficients. Per sample this would be the
    // costliest thing in the file by a wide margin.
    const float coef = slide_ && s.slide_coef < s.glide_coef ? s.slide_coef : s.glide_coef;
    pitch_ += coef * (target_ - pitch_);

    const float fenv = fenv_.step(accent_ ? s.fenv_shape_accent : s.fenv_shape);

    // The oscillators' increments, recomputed only when the pitch has moved: a semitones() and
    // two reciprocals a control step per voice, for a value that is constant for the whole of a
    // held note. Same inputs, same arithmetic, so the cached bits are the computed ones. The
    // LFO on TUN (s.pitch_mod) is added here, so a held note follows it; at 0 the sum is
    // pitch_ exactly and nothing is recomputed that was not before.
    float pitch = pitch_ + s.pitch_mod;
    float ratio2 = s.ratio2;
    if (s.drift_semis > 0.0f) {
        drift_step(s);
        pitch += s.drift_semis * drift1_;
        // OSC 2's own wander, relative to OSC 1's: 2^(x/12) to first order, which at a few cents
        // is within 0.01 cent. Only where OSC 2 sounds, so OSC 2 off keeps its cache hits.
        if (s.osc2 != VaOsc2::off) ratio2 *= 1.0f + 0.05776227f * s.drift_semis * (drift2_ - drift1_);
    }
    if (pitch != osc_pitch_ || s.inv_rate != osc_inv_rate_ || s.ratio1 != osc_ratio1_ ||
        ratio2 != osc_ratio2_) {
        osc_pitch_ = pitch;
        osc_inv_rate_ = s.inv_rate;
        osc_ratio1_ = s.ratio1;
        osc_ratio2_ = ratio2;
        const float hz = 440.0f * semitones(pitch - 69.0f);
        dt0_ = clamp(hz * s.inv_rate, 1e-5f, 0.45f);
        inv0_ = reciprocal(dt0_);
        if (s.ratio1 == 1.0f) {
            dt1_ = dt0_;
            inv1_ = inv0_;
        } else {
            dt1_ = clamp(dt0_ * s.ratio1, 1e-5f, 0.45f);
            inv1_ = reciprocal(dt1_);
        }
        dt2_ = clamp(dt0_ * ratio2, 1e-5f, 0.45f);
        inv2_ = reciprocal(dt2_);
    }
    const float dt1 = dt1_;
    const float inv1 = inv1_;
    const float dt2 = dt2_;
    const float inv2 = inv2_;

    // Accent opens the filter two ways: the base cutoff lifts, and the sweep above it reaches
    // further. No key tracking, deliberately -- the machine this follows has a fixed-frequency
    // filter, and a bass line wants the same squelch at every note of a pattern.
    //
    // That is also what lets `shared` work: nothing below depends on the NOTE, so the voices of
    // a chord -- whose filter envelopes run bit-identically, being gated together with the same
    // shapes -- all arrive at the same `g` and `k`. The first of them computes the `semitones`
    // and the `tan_pi`; the rest read them back (va.hpp, VaFilterCache). A hit is bit-exact by
    // construction: same inputs, same outputs.
    // RES, the clip's drive and DRV's input gain glide (va.hpp, tone_fresh_): a one-pole of
    // kToneGlideS a slice; DRV leaving or reaching 0 switches the input stage in or out at once
    // (a step from its lowest gain, under the measure).
    if (tone_fresh_) {
        tone_fresh_ = false;
        mode_now_ = s.mode;
        mode_fade_ = 0;
        k_now_ = s.k_res;
        out_now_ = s.out_gain;
        drive_now_ = s.drive;
        pre_now_ = s.pre_drive;
        inv_pre_now_ = s.inv_pre_drive;
        width_now_ = s.width;
    } else if (k_now_ != s.k_res || drive_now_ != s.drive || pre_now_ != s.pre_drive ||
               out_now_ != s.out_gain || width_now_ != s.width) {
        float a = float(n) * s.inv_rate * (1.0f / kToneGlideS);
        a = a > 1.0f ? 1.0f : a;
        const auto toward = [a](float now, float to) {
            const float moved = now + a * (to - now);
            const float gap = moved - to;
            return gap < kToneSnap && gap > -kToneSnap ? to : moved;
        };
        k_now_ = toward(k_now_, s.k_res);
        out_now_ = toward(out_now_, s.out_gain);
        width_now_ = toward(width_now_, s.width);
        drive_now_ = toward(drive_now_, s.drive);
        // DRV in or out: the input stage switches at its lowest gain (DRV 0+, under the measure)
        // and glides from or to there.
        const float to = s.pre_drive > 0.0f ? s.pre_drive : kPreDriveLow;
        if (pre_now_ == 0.0f && s.pre_drive > 0.0f) pre_now_ = kPreDriveLow;
        if (pre_now_ > 0.0f) {
            pre_now_ = toward(pre_now_, to);
            if (s.pre_drive == 0.0f && pre_now_ == kPreDriveLow) pre_now_ = 0.0f;
            inv_pre_now_ = pre_now_ == 0.0f ? 0.0f
                           : (pre_now_ == s.pre_drive ? s.inv_pre_drive : reciprocal(pre_now_));
        }
    }

    float g;
    float k;
    // Velocity opens the filter (D15), around 100 so the default note is bit-exact: there the
    // offset is exactly 0, and adding 0 changes no float.
    const float vel = s.vel_cut_semis * (velocity_ - kVelocityRef);
    const int hit = shared != nullptr ? shared->find(fenv, accent_, vel) : -1;
    if (hit >= 0) {
        g = shared->entries[hit].g;
        k = shared->entries[hit].k;
    } else {
        float semis = s.env_semis * fenv;
        if (accent_) {
            const float opened = semis * kAccentEnvScale + kAccentCutSemis;
            const float most = semis + kAccentMaxSemis;
            semis = opened < most ? opened : most;
        }
        semis += vel;
        const float cutoff = clamp(s.cutoff_hz * semitones(semis), 20.0f, 0.45f * s.rate);
        g = tan_pi(cutoff * s.inv_rate);
        // Not more resonance: with RES's new range that rang the body of an accented note on
        // and pushed its weight back, where an accent wants it forward (tests/test_va.cpp).
        k = s.k_res;
        if (shared != nullptr) shared->add(fenv, accent_, vel, g, k);
    }
    k = k_now_;

    // Not cached: `from_g` is one reciprocal and three multiplies, which is not worth a lookup,
    // and leaving it out keeps an entry to one key and two values.
    // The resonant stage's coefficients. k may be just below zero at RES's top, so 1 + g(g + k)
    // is floored well clear of zero.
    //
    // The resonance limiter: RES's top takes k just below zero, where the filter would ring up
    // without bound. Instead the resonant stage's own level, read from its two integrator
    // states at the end of the last slice (band and low-pass are in quadrature at the resonant
    // frequency, so s1^2 + s2^2 is its amplitude squared whatever the phase), adds damping
    // above kResLimit^2. So the filter self-oscillates at that level, and a loud resonant peak
    // compresses like an analogue one, at the cost of two multiplies a slice rather than a
    // nonlinearity in the per-sample recurrence (docs/BUDGET.md, "VA sound pass").
    const enaga_svf &st = svf_b_.state_;
    const float level = st.s1 * st.s1 + st.s2 * st.s2;
    const float over = level - kResLimitSq;
    const float k_live = over > 0.0f ? k + kResLimitDamp * over : k;
    const SvfCoefficients c2 = SvfCoefficients::from_g(g, k_live);
    // The resonant stage's saturation (SN22, "Filter character"): from the resonance as it runs
    // (k_now_, before the limiter), 0 below kSatFromK, and scaled by g: the state is squashed
    // once a sample, so its loss a cycle of the resonance would otherwise grow with the samples
    // in a cycle (a low cutoff damped far more than a high one). Times g it is a fixed extra
    // damping, about 0.75 x sat_base_ x amplitude^2 on k, at every cutoff. The limit is the
    // cubic's turning point, worked out only while the saturation is on.
    if (k != sat_k_) {
        sat_k_ = k;
        const float r = clamp(1.0f - k * (1.0f / kSatFromK), 0.0f, 1.0f);
        sat_base_ = kSatMax * r * r;
    }
    if (sat_base_ > 0.0f) {
        sat_ = sat_base_ * g;
        sat_lim_ = 1.0f / enaga::dsp::sqrt(3.0f * sat_);
    } else {
        sat_ = 0.0f;
        sat_lim_ = kSatNoLimit;
    }

    // --- the slice ---------------------------------------------------------------------
    // OSC 2 is rendered first, because sync reads OSC 1's phase without moving it on: it has to
    // see the phase this slice starts from.
    const float level2 = accent_ ? s.level_osc2 + s.accent_osc2 : s.level_osc2;
    const float noise = accent_ ? s.level_noise + s.accent_noise : s.level_noise;
    enaga_clear(work, n);
    if (s.table >= 0) {
        render_wave(s, work, n, fenv, level2);
    } else {
        if (s.osc2 == VaOsc2::sync) {
            osc2_.sync_add(work, n, osc1_, dt1, inv1, sync_carry_, s.wave, dt2, inv2, level2, width_now_);
        }
        osc1_.render_add(work, n, s.wave, dt1, inv1, s.level_osc1, width_now_);
        if (s.osc2 == VaOsc2::detune) osc2_.render_add(work, n, s.wave, dt2, inv2, level2, width_now_);
    }
    if (s.level_sub > 0.0f) sub_.render_add(work, n, Wave::triangle, 0.5f * dt0_, 2.0f * inv0_, s.level_sub);
    rng_.add_noise(work, n, noise);

    float target = out_now_ * (kVelocityFloor + (1.0f - kVelocityFloor) * velocity_) *
                   (accent_ ? kAccentGain : 1.0f);
    // A choked voice ramps its output gain to zero over kChokeFrames instead (choke(), below).
    if (choke_left_ > 0) {
        const float lowered = gain_ - choke_step_ * float(n);
        target = choke_left_ <= n || lowered < 0.0f ? 0.0f : lowered;
    }

    // The whole tail in ONE pass: the soft clip, the amplitude envelope and the ramped add.
    //
    // The soft clip sits AFTER the filter, which is what bounds the voice to +-1 however far
    // resonance pushes the peak, and is the right place for the dirt a driven bass wants. It
    // used to be `enaga_soft_clip_buffer`, then `enaga_multiply`, then a `mix_ramp` written out
    // in this file -- three passes over the slice with `work` round-tripped through memory. This
    // file's header has named the fusion as the thing to do since M2, and docs/BUDGET.md's
    // measurement is why it is worth doing: VA POLY runs this tail six times a block, four
    // slices each, and 82% of its 4.3 points per voice is the per-sample loop.
    //
    // Bit-exact, deliberately: same expressions, same order, same associations (dsp/valoops.h).
    if (n != ramp_n_) {
        ramp_n_ = n;
        inv_n_ = reciprocal(float(n));
    }
    if (s.mode != mode_now_) {
        // A second change inside a crossfade restarts it from the mode that was fading in; the
        // one still fading out drops with what weight it had left.
        mode_old_ = mode_now_;
        mode_now_ = s.mode;
        mode_fade_ = kModeFade;
        ghost_a_ = svf_a_;
        ghost_b_ = svf_b_;
        ghost_prev_ = drive_prev_;
    }
    // LP24's first stage only: the 12 dB modes never read c1, so they skip its reciprocal.
    const SvfCoefficients c1 =
        s.mode == VaMode::lp24 || (mode_fade_ > 0 && mode_old_ == VaMode::lp24)
            ? SvfCoefficients::from_g(g, kStageOneK) : c2;
    if (mode_fade_ > 0) {
        // The crossfade's slices take the separate passes, which are bit-exact with the fused
        // loop, with the old mode run beside the new one on the ghost state.
        for (int i = 0; i < n; i++) ghost_work_[i] = work[i];
        filter(mode_old_, ghost_a_, ghost_b_, c1, c2, ghost_work_, n, &ghost_prev_);
        filter(s.mode, svf_a_, svf_b_, c1, c2, work, n, &drive_prev_);
        const float step = 1.0f / float(kModeFade);
        float w = float(kModeFade - mode_fade_) * step;
        for (int i = 0; i < n; i++) {
            w += step;
            work[i] = ghost_work_[i] + (w > 1.0f ? 1.0f : w) * (work[i] - ghost_work_[i]);
        }
        mode_fade_ = mode_fade_ > n ? mode_fade_ - n : 0;
        amp_.render(env, n, accent_ ? s.amp_shape_accent : s.amp_shape);
        kmach_va_tail(out, work, env, n, drive_now_, gain_, (target - gain_) * inv_n_);
    } else {
#if KMACH_VA_FUSED
        // The filter, the amplitude envelope and the tail in ONE loop (valoops.h): three
        // recurrences that each kept this core's units mostly idle, overlapped. Bit-exact against
        // the passes below, which tests/test_va.cpp checks in every mode and envelope stage.
        kmach_va_back(out, work, n, int(s.mode), &svf_a_.state_, &c1, &svf_b_.state_, &c2,
                       pre_now_, inv_pre_now_, &drive_prev_, &amp_.state_,
                       accent_ ? &s.amp_shape_accent : &s.amp_shape, drive_now_, gain_,
                       (target - gain_) * inv_n_, sat_, sat_lim_);
        (void)env;
#else
        filter(s.mode, svf_a_, svf_b_, c1, c2, work, n, &drive_prev_);
        amp_.render(env, n, accent_ ? s.amp_shape_accent : s.amp_shape);
        kmach_va_tail(out, work, env, n, drive_now_, gain_, (target - gain_) * inv_n_);
#endif
    }
    gain_ = target;

    if (choke_left_ > 0) {
        choke_left_ -= n;
        if (choke_left_ <= 0) {
            choke_left_ = 0;
            kill();            // the ramp has reached zero: nothing is cut that can be heard
        }
    }
}

// The voice filter as the separate passes run it: DRV's input stage, when in, fused with it.
void VaVoice::filter(VaMode mode, Svf &a, Svf &b, const SvfCoefficients &c1,
                     const SvfCoefficients &c2, float *work, int n, float *prev) const {
    if (pre_now_ > 0.0f) {
        kmach_va_drive_filter(work, n, int(mode), &a.state_, &c1, &b.state_, &c2, pre_now_,
                               inv_pre_now_, prev, sat_, sat_lim_);
        return;
    }
    kmach_va_filter(work, n, int(mode), &a.state_, &c1, &b.state_, &c2, sat_, sat_lim_);
}

// The fastest WRP's squeezed half is read, in turns a sample. tests/test_wave_machine.cpp: at
// 1,760 Hz with WRP at the top, what falls between the harmonics is 32 dB down; with the mip
// level from the note alone it was 10 dB down, and easing only to the tables' own 0.625, 18.
constexpr float kWarpFastest = 0.2f;

// The WAVE pair's oscillator: one or two readers of the same two neighbouring frames, the
// position ramping across the slice from where the last slice left it. A position crossing a
// frame boundary inside one slice is held at the boundary for the rest of that slice, and the
// next slice carries on from the next pair: at most one control step (a third of a millisecond)
// behind, which only the fastest LFO on POS could ever reach.
void VaVoice::render_wave(const VaSettings &s, float *work, int n, float fenv, float level2) {
    const WaveLibrary *lib = wave_library();
    // No library, or the table not built yet (it is built on demand, Engine::step_waves): the
    // sub and the noise alone. The slot is read once, so the whole slice reads one mapping.
    const int slot = lib != nullptr ? lib->slot_of(s.table) : -1;
    // SCN moves on whether or not the table is in yet, so the scan keeps time with the note.
    float from = s.position;
    if (s.scan != ScanMode::off) from += (s.scan_end - s.position) * scan_travel_step(s, n);
    if (slot < 0) return;

    const float top = float(kWaveFrames - 1);
    const float end = clamp(from + s.motion * fenv, 0.0f, top);
    const float start = wave_pos_ < 0.0f ? end : wave_pos_;
    wave_pos_ = end;
    const float low = start < end ? start : end;
    int base = int(low);
    base = base > kWaveFrames - 2 ? kWaveFrames - 2 : base;
    const float f0 = clamp(start - float(base), 0.0f, 1.0f);
    const float f1 = clamp(end - float(base), 0.0f, 1.0f);
    const float sa = lib->scale_at(slot, base), sb = lib->scale_at(slot, base + 1);
    if (n != ramp_n_) {
        ramp_n_ = n;
        inv_n_ = reciprocal(float(n));
    }

    const float dts[2] = {dt1_, dt2_};
    const float invs[2] = {inv1_, inv2_};
    const float levels[2] = {s.level_osc1, level2};
    uint32_t *phases[2] = {&wave_phase1_, &wave_phase2_};
    const int readers = s.osc2 == VaOsc2::detune ? 2 : 1;
    for (int r = 0; r < readers; r++) {
        // The mip level for the fastest the cycle is read: WRP's squeezed half, not the note
        // alone. And the squeeze itself is eased on a high note: the bent cycle has corners at
        // the knee, whose harmonics no table level removes, so the squeezed half is held to at
        // most kWarpFastest of a turn a sample (its half cycle spread over 2.5 samples at least). A high
        // note bends less rather than aliasing; below about 1 kHz WRP keeps its full range.
        // Control rate, and only with WRP up: two reciprocals a reader.
        kmach_wave_warp warp = s.warp;
        float speed = s.warp_speed;
        if (s.warped) {
            const float most = kWarpFastest * invs[r];
            if (speed > most) {
                speed = most > 1.0f ? most : 1.0f;
                warp.knee = 0.5f * reciprocal(speed);
                warp.k1 = speed;
                warp.k2 = 0.5f * reciprocal(1.0f - warp.knee);
            }
        }
        const int mip = wave_mip_for(dts[r] * speed);
        const int16_t *a = lib->frame_at(slot, base, mip);
        const int16_t *b = lib->frame_at(slot, base + 1, mip);
        const uint32_t inc = uint32_t(dts[r] * 4294967296.0f);
        const float ga0 = levels[r] * sa * (1.0f - f0), gb0 = levels[r] * sb * f0;
        const float ga1 = levels[r] * sa * (1.0f - f1), gb1 = levels[r] * sb * f1;
        const float dga = (ga1 - ga0) * inv_n_, dgb = (gb1 - gb0) * inv_n_;
        if (s.warped) {
            kmach_wave_add_warp(work, n, a, b, kWaveMipBits[mip], phases[r], inc, ga0, gb0, dga, dgb,
                                 &warp);
        } else {
            kmach_wave_add(work, n, a, b, kWaveMipBits[mip], phases[r], inc, ga0, gb0, dga, dgb);
        }
    }
}

// The shared voice budget's way out (app/engine.cpp, make_room_for_poly_voice): a fade of the
// output gain to zero over kChokeFrames, then a kill. A kill on its own would put a step the
// size of the voice's level into the mix; a release would keep the voice -- and its cost --
// running for another 60 ms, which is the cost the budget exists to bound. 64 frames is 1.3 ms:
// short enough that the budget is back within a block, long enough not to click.
void VaVoice::choke() {
    if (!sounding() || choke_left_ > 0) return;
    choke_left_ = kChokeFrames;
    choke_step_ = gain_ * (1.0f / float(kChokeFrames));
}

// --- the machine ----------------------------------------------------------

void VaMono::init(float sample_rate) {
    rate_ = sample_rate > 1.0f ? sample_rate : 44100.0f;
    inv_rate_ = reciprocal(rate_);
    control_rate_ = rate_ * (1.0f / float(VaVoice::kControl));

    voice_.reset();
    first_note_ = true;
    pending_ = false;
    wait_ = 0;
    active_ = false;

    // A machine must be safe to trigger before the first prepare(), so derive from mid values.
    TrackParams defaults{};
    for (int i = 0; i < kParams; i++) defaults.set(i, 64);
    prepare(defaults);
}

void VaMono::prepare(const TrackParams &params) {
    settings_ = wave_ ? VaSettings::make_wave(params, rate_, inv_rate_, true)
                      : VaSettings::make(params, rate_, inv_rate_);
    settings_.vel_cut_semis = wave_ ? kVelCutWaveMono : kVelCutVaMono;
    cutoff_.set(settings_.cutoff_hz, !active_);
    settings_.cutoff_hz = cutoff_.now;
    settings_.pitch_mod = pitch_mod_;

    // GLD is this machine's own: VaSettings::make leaves slot 10 alone because VA POLY spends
    // it on DET. A slid note never jumps, so its coefficient has a floor of its own. WAVE MONO
    // spends slot 10 on MOT and has GLD on the OSC page's fourth knob instead.
    const float gld = wave_ ? params.unit(Page::osc, 3) : params.unit(10);
    glide_s_ = kGlideScaleS * (exp2(kGlideOctaves * gld) - 1.0f);
    settings_.glide_coef = to_target(glide_s_, control_rate_);
    settings_.slide_coef = to_target(kSlideFloorS, control_rate_);
    // A synced SCN SPD, at the tempo the engine last gave.
    if (settings_.scan_sync_ticks != 0) {
        settings_.scan_inc = reciprocal(float(settings_.scan_sync_ticks) * tick_frames_);
        if (tick_frames_ <= 0.0f) settings_.scan_inc = 0.0f;
    }
}

void VaMono::set_tick_frames(float frames) {
    tick_frames_ = frames;
    if (settings_.scan_sync_ticks != 0) {
        settings_.scan_inc =
            frames > 0.0f ? reciprocal(float(settings_.scan_sync_ticks) * frames) : 0.0f;
    }
}

void VaMono::trigger(const Trig &trig) {
    // Monophonic: one voice, so this always takes it. The note starts on trig.frame, which is
    // what makes micro-timing and ratchets land on an exact sample. A trig arriving while
    // another is still waiting for its frame REPLACES it: with one voice the earlier note would
    // have nothing to sound through, and at any sane tempo two ratchet hits are hundreds of
    // frames apart, so this only bites at the far end of the ratchet range.
    next_ = trig;
    wait_ = int(trig.frame);
    pending_ = true;
    release_on_start_ = false;
    active_ = true;
    // A slid note is the previous one carrying on, so the previous one's gate must not let it go
    // before the slide arrives: its own LEN takes over from its start.
    if (trig.slide) gate_ = -1;
}

void VaMono::release(uint8_t note) {
    // `next_` is the note sounding once it has started, and the one waiting before that. A
    // different note has taken the voice since (legato playing): leave it alone.
    if (next_.note != note) return;
    if (pending_) release_on_start_ = true;
    else voice_.gate_off();
    gate_ = -1;
    one_shot_ = false;
}

void VaMono::release_all() {
    // STOP once: let the note go with its release tail. Both envelopes, so the filter closes as
    // the level falls rather than leaving a bright ghost behind.
    voice_.gate_off();
    gate_ = -1;
    one_shot_ = false;
}

void VaMono::kill_all() {
    pending_ = false;
    release_on_start_ = false;
    gate_ = -1;
    one_shot_ = false;
    wait_ = 0;
    voice_.kill();
    active_ = false;
}

void VaMono::render_add(float *out, int frames) {
    if (!active_) return;   // nothing sounding and nothing pending: an idle voice costs a test
    settings_.cutoff_hz = cutoff_.step(frames, rate_);
    int i = 0;
    while (i < frames) {
        if (pending_ && wait_ <= 0) {
            start();        // sample-accurate: the note begins on trig.frame
            continue;
        }
        int n = frames - i;
        if (n > VaVoice::kControl) n = VaVoice::kControl;
        if (pending_ && wait_ < n) n = wait_;    // cut the slice short at the trig's frame
        if (gate_ > 0 && gate_ < n) n = gate_;   // and at the gate's end: released on its frame
        // A one-shot whose SUS was raised under it: let it go now, or it would never end.
        if (one_shot_ && settings_.sustain > 0.0f) {
            voice_.gate_off();
            one_shot_ = false;
        }
        voice_.run(settings_, out + i, n, work_, env_);
        if (pending_) wait_ -= n;
        if (gate_ > 0) {
            gate_ -= n;
            if (gate_ <= 0) {
                voice_.gate_off();               // LEN is over: into the release, no click
                gate_ = -1;
            }
        }
        i += n;
    }
    active_ = pending_ || voice_.sounding();
}

const char *VaMono::param_name(int index) const {
    static const char *const wave[kParams] = {
        "TBL", "POS", "CUT", "RES",      // SRC: the wavetable and the filter (LP24)
        "FDE", "TON", "---", "---",      // filter decay, and the chain's TON (D8)
        "DEC", "ENV", "MOT", "LVL",      // AMP: MOT, the filter envelope moving POS
        "---", "---", "---", "---",
    };
    if (wave_) return index >= 0 && index < kParams ? wave[index] : "---";
    static const char *const names[kParams] = {
        "TUN", "MOD", "CUT", "RES",      // SRC: the voice and its filter
        "FDE", "TON", "---", "---",      // filter decay, and the chain's TON (D8)
        "DEC", "ENV", "GLD", "LVL",      // AMP: the envelopes and the output
        "---", "---", "---", "---",      // FX: the insert chain's
    };
    return index >= 0 && index < kParams ? names[index] : "---";
}

// SLIDE and GLIDE, which are not the same thing.
//
// GLD is portamento: every note's pitch slews to the new note over GLD seconds, and GLD 0
// arrives at once. SLIDE is per step (docs/SPEC.md: MONO tracks only) and does two things more:
// it suppresses the envelope retrigger, so the note bends into the next pitch instead of
// starting again -- the 303 behaviour that makes an acid line move -- and it forces the glide
// to take at least kSlideFloorS, so a slid step is always audibly a slide even with GLD at 0.
//
// `Trig::slide` is read as "this step slides IN from the one before it", which is also what the
// flag has to mean for a slid step to be the thing whose envelope does not restart. A slide
// arriving when nothing is sounding has nothing to slide from, so it starts normally.
void VaMono::start() {
    const Trig t = next_;
    pending_ = false;
    wait_ = 0;

    const bool was_sounding = voice_.sounding();
    // A new note lands on its step's cutoff (a lock is heard from the note's start); a slid one
    // keeps gliding, legato.
    if (!t.slide) settings_.cutoff_hz = cutoff_.now = cutoff_.target;
    const float target = clamp(float(t.note) + settings_.tune, 0.0f, 132.0f);
    voice_.set_note(float(t.velocity) * (1.0f / 127.0f), t.accent, t.slide);
    voice_.set_target(target);

    // Nothing to glide from on the first note; and with GLD at 0 a plain note arrives at once.
    // A slid note never jumps: slide_coef is below 1 whatever GLD says.
    if (first_note_ || (!t.slide && settings_.glide_coef >= 1.0f)) voice_.set_pitch(target);
    first_note_ = false;

    // This note's own LEN, counted from now (va.hpp, gate_). Only with SUS up: at SUS 0 the
    // envelope ends the note by itself, as it always has. Long enough to outlast any pattern
    // (vapoly.cpp's kGateMax), so a held LEN rings across the pattern's end like a tie.
    gate_ = settings_.sustain > 0.0f && t.gate_frames > 0
                ? int(t.gate_frames > kGateMax ? kGateMax : t.gate_frames)
                : -1;
    one_shot_ = gate_ < 0 && !t.held;

    // A slid note bends the sounding one into its pitch: the envelopes and the phases carry on
    // untouched. Not one already let go, though -- a voice in its release tail has nothing held
    // to carry on, so the slide starts a note (gliding into it) rather than bending a fade.
    // At SUS 0 a release tail is only ever the 60 ms after a key-up, and a slide has always
    // bent it, so that stays as it was.
    if (t.slide && was_sounding && (settings_.sustain <= 0.0f || !voice_.released())) return;

    // A voice taken while still sounding keeps its oscillator phases and its filter state, and
    // its amplitude envelope goes on from the level it is at: resetting any of them under a
    // sounding note puts a step in the output, which is a click.
    if (!was_sounding) voice_.reset_phases();
    voice_.gate_on();
    if (release_on_start_) {
        voice_.gate_off();
        release_on_start_ = false;
        gate_ = -1;
        one_shot_ = false;
    }
}

}  // namespace kern::mach
