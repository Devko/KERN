// KICK, after Mutable Instruments Plaits `synthetic_bass_drum.h` (MIT licensed,
// Copyright 2016 Emilie Gillet). See kick.hpp and docs/SOUND.md.
//
// --- what is expected to dominate -----------------------------------------------------------
//
// Two voices, so this is per voice per 64-frame block, counting multiplies and adds in the hot
// loops only. These are the figures the central measurement (docs/archive/BUDGET_MILESTONES.md, PLAN.md M0.5)
// should be compared against.
//
//   stage              expected to dominate                            flops/sample
//   body shaper        reciprocal for the fold (~8) and sin_turns      ~26   THE LARGEST STAGE
//                      for the clean end (~12), both per sample
//                      because dirtiness blends between them.
//   phase + FM         one multiply-add and a cap. The FM envelope      3
//                      is one multiply.
//   amp env, VCA,      Envelope::render, a scale, a multiply and        7
//   output low-pass    the OnePole: all cl6x block functions.
//   click              the gate select, its slew, a one-pole           ~15   0 when CLK = 0
//                      high-pass, then Svf::process at 5 kHz Q 2.            (skipped, not
//   attack noise       one xorshift to float, two OnePole passes,      ~18    computed and
//                      the subtraction and the mix_product.                   thrown away)
//
// So about 71 flops/sample with the transient and 38 without. Against Enaga's measured VA voice
// (1,868 cycles per block = 29 cycles/sample for roughly 70-80 flops/sample, so ~2.5 flops per
// cycle on this core) that is **about 1,800 cycles per voice per block, ~1.0x a full VA voice**.
//
// Worth saying plainly, because it corrects the brief these were written to: a drum machine
// following a reference topology is NOT far simpler than a VA voice. The cost is in the shaper,
// which needs a reciprocal and a sine every sample. If the measurement disappoints, the cheap
// win is a polynomial fit for 1/(1+|t|) over [1, 2] in place of enaga_reciprocal.
//
// The two loops that dominate -- the body shaper and the click's gate and slew -- now live in
// dsp/drumloops.ti.c, which build_app.py sends to cl6x while this file goes through GCC
// (CLAUDE.md's *.ti.c rule; docs/archive/BUDGET_MILESTONES.md, M2, has what that bought). The arithmetic moved
// unchanged; what is left here is control rate, the Enaga block functions and the voice logic.
#include "kick.hpp"

#include "drumloops.h"
#include "filterloops.h"

namespace kern::mach {
namespace {

using enaga::dsp::Envelope;
using enaga::dsp::EnvelopeShape;
using enaga::dsp::Svf;
using enaga::dsp::SvfCoefficients;
using enaga::dsp::clamp;
using enaga::dsp::exp;
using enaga::dsp::exp2;
using enaga::dsp::reciprocal;
using enaga::dsp::semitones;

// The reference's transient filter: 5 kHz at Q 2, so k = 1/Q = 0.5.
constexpr float kClickHz = 5000.0f;
constexpr float kClickK = 0.5f;
// The reference's transient envelope time constant.
constexpr float kTransientTau = 0.005f;
// Below this the transient envelope stops the click path (Kick::run): what the click and its
// noise would still add is under 3e-6 of full scale per unit of CLK, -110 dB, under the last
// bit of a 16-bit file. About 64 ms after the hit at tau = 5 ms; the body rings on far longer.
constexpr float kTransientFloor = 3.0e-6f;
// PNCH (kick.hpp). KNK at the top adds 15 x f0 to the increment at the hit: with TUN's 49 Hz the
// knock starts near 780 Hz, the top of the references' 250 Hz-1 kHz punch. Its time constant
// runs 1-16 ms (KND), against FMD's 8-128 ms: the knock is over before the body's sweep is.
constexpr float kKnockMax = 15.0f;
constexpr float kKnockTauLow = 0.001f;
constexpr float kKnockTauOctaves = 4.0f;
// The tick: noise high-passed at 3 kHz under a 1.5 ms envelope, kTickGain at TCK's top, set by
// measurement against the benchmark's references (kick.hpp).
constexpr float kTickHz = 3000.0f;
constexpr float kTickK = 1.4f;
constexpr float kTickTau = 0.0015f;
constexpr float kTickGain = 2.0f;
constexpr float kTickFloor = 1.0e-4f;
// The tick at CLK's top is kTickGain x this x (1 + TCK): 0.85 of STRATA's TCK top at TCK 0.
constexpr float kClickTick = 0.85f;
// DRT's drive into the body's soft clip at the top: 3 octaves, +18 dB.
constexpr float kBodyDriveOctaves = 3.0f;
// TON's low-pass at the knob's bottom: 1.5 x f0, as a one-pole coefficient (2 pi x 1.5).
constexpr float kToneBase = 9.42477796f;
// TAIL's rumble (kick.hpp): the noise's low-pass (two one-poles near 90 Hz, fm1-HYP1's 0.012 at
// 48 kHz), the swell's fast half (35 ms), and its gain at RMB's top.
constexpr float kRumbleLpCoef = 0.012f;
constexpr float kRumbleFastTau = 0.035f;
constexpr float kRumbleGain = 1.0f;
constexpr float kRumbleFloor = 1.0e-4f;
// HLD's top: 400 ms.
constexpr float kHoldMaxSeconds = 0.4f;
// TAPS: TDV's divisions in clock ticks (96 PPQN): 1/32, 1/16, 1/8T, 1/8, 1/4, so the default
// byte 28 (kKitScnDefault) is 1/16. The run stops once a ghost is under this.
constexpr int kTapTicks[5] = {12, 24, 32, 48, 96};
constexpr float kTapFloor = 1.0e-3f;
constexpr float kTapGain = 0.7f;

// ln(100): EnvelopeShape::make wants the time to reach 1% of the target, where the reference
// gives time constants. One is ln(100) of the other, and the per-sample coefficient comes out
// the same as Plaits' 1 / (tau * rate).
constexpr float kToOnePercent = 4.60517019f;

// Plaits' distorted sine, which is lerp(clean sine, rational soft sine, dirtiness):
//
//     triangle = (phase < 0.5 ? phase : 1 - phase) * 4 - 1
//     fold     = 2 * triangle / (1 + |triangle|)      the dirty end
//     clean    = sin(phase + 0.75)                    the clean end
//     out      = clean + (fold - clean) * dirtiness
//
// So dirtiness 0 is a pure sine and dirtiness 1 is the fold. The bare triangle is only the
// intermediate the fold is computed from and is never the output. The 0.75 turn puts the clean
// sine in phase with the fold: both are zero and rising at phase 0.25, which is where a hit
// starts. The fold costs a reciprocal, which on the C674x is a short run of multiplies and not
// a division.
//
// It is the hot loop, so it lives in drumloops.ti.c as kmach_kick_body, where cl6x compiles it;
// the declick ramp a stolen voice fades out with is kmach_mix_ramp in the same file.

}  // namespace

// --- parameters -----------------------------------------------------------
//
// SRC
//   0  TUN  f0, 25-120 Hz exponential, exactly 55 Hz at knob 64 (STRATA's range; the reference
//           takes f0 from pitch CV). The trig note transposes it from note 60, so note 60 sounds
//           exactly at TUN and a kick written into a pattern follows the key.
//   1  FMA  fm_envelope_amount, 0-1 linear. The increment is f0 * (1 + 3.5 * FMA * fm_envelope),
//           so full FMA starts the hit 4.5x above f0: about +26 semitones of sweep.
//   2  FMD  fm_envelope_decay: time constant 8-128 ms exponential, from the reference's 8 ms
//           base. The production sweet spot for the trademark click is 20-70 ms, which is the
//           middle of the knob.
//   3  CLK  transient level, 0-1 linear: the 1 ms click plus the attack noise. The reference
//           ties this to `tone`; docs/SPEC.md wants a click control, so it is its own knob.
// AMP
//   8  DEC  decay, squared and then used as 20 ms * 2^(5 * decay^2): a time constant of 20 ms to
//           640 ms, which reaches 808 territory at the top.
//   9  TON  output low-pass on the body, coefficient min(2 pi x 1.5 f0 x 2^(TON * 4), 1): 1.5 x f0
//           at the bottom (round, the fundamental kept), 24 x f0 (1.2 kHz at 49 Hz) at the top,
//           where the knock and DRT's harmonics live
//           (KERN; STRATA ran 0.64-330 x f0, which cut the body at the bottom and did nothing over
//           64). The click and the tick come after it, so TON never dulls the beater.
//  10  DRT  drive (KERN, 2026-12-12): the clean body through a soft clip, 0 to +18 dB, scaled
//           back to full scale, before the VCA and TON: the fundamental grows its 3rd and 5th
//           harmonics, which is what carries a kick on small speakers. STRATA's DRT was Plaits'
//           dirtiness (a blend to the rational soft sine), within 1 dB of the sine at any setting.
//   3  CLK  (KERN) also sets TCK's 3 kHz tick, square law: 0 no beater at all, 127 the click and
//           a tick of kTickGain x 0.85 x (1 + TCK). TCK alone no longer sounds.
//  11  LVL  output level, square law, 0-1. Square gives usable control over the quiet end.

float kick_knock_seconds(uint8_t value) {
    return kKnockTauLow * exp2(kKnockTauOctaves * float(value) * (1.0f / 127.0f));
}

int kick_drop_cents(uint8_t value) { return -int((int(value) * 1200 + 63) / 127); }

float kick_choke_seconds(uint8_t value) {
    // 60 ms at 1 down to 1 ms at 127, exponential: log2(60) = 5.907 octaves.
    return value == 0 ? 0.0f : 0.060f * exp2(-5.9069f * float(value - 1) * (1.0f / 126.0f));
}

void Kick::init(float sample_rate) {
    rate_ = sample_rate > 1.0f ? sample_rate : 44100.0f;
    inv_rate_ = reciprocal(rate_);
    hold_frames_ = int(0.0013f * rate_);
    gate_frames_ = int(0.0010f * rate_);
    transient_shape_ =
        EnvelopeShape::make(0.0002f, kTransientTau * kToOnePercent, 0.0f, 0.001f, rate_);
    click_coefficients_ =
        SvfCoefficients::from_g(enaga::dsp::tan_pi(kClickHz * inv_rate_), kClickK);
    tick_coefficients_ = SvfCoefficients::from_g(enaga::dsp::tan_pi(kTickHz * inv_rate_), kTickK);
    tick_decay_ = exp(-inv_rate_ * reciprocal(kTickTau));
    for (uint8_t &b : punch_bytes_) b = 0xFF;   // a new rate: PNCH's coefficients are made again
    for (uint8_t &b : tail_bytes_) b = 0xFF;
    for (uint8_t &b : taps_bytes_) b = 0xFF;
    taps_env_ = taps_level_ = 0.0f;
    rumble_lp_[0] = rumble_lp_[1] = 0.0f;
    rumble_slow_ = rumble_fast_ = 0.0f;
    choke_byte_ = 0;
    choke_frames_ = 0;
    for (Voice &v : voices_) {
        v = Voice{};
        v.click_band.reset();
        v.noise_lp.reset();
        v.noise_hp.reset();
        v.tone_lp.reset();
        v.tick_hp.reset();
    }
    active_ = false;
    // A machine must be safe to trigger before the first prepare(), so derive from mid values.
    TrackParams defaults{};
    for (int i = 0; i < kParams; i++) defaults.set(i, 64);
    prepare(defaults);
}

void Kick::prepare(const TrackParams &params) {
    // 25-120 Hz, with the exponent chosen so that knob 64 is exactly 55 Hz.
    base_hz_ = 25.0f * exp2(2.2572390f * params.unit(0));
    fm_amount_ = params.unit(1);
    const float fm_tau = 0.008f * exp2(4.0f * params.unit(2));       // 8-128 ms
    fm_decay_ = exp(-inv_rate_ * reciprocal(fm_tau));
    click_level_ = params.unit(3);

    const float decay = params.unit(8);
    const float amp_tau = 0.020f * exp2(5.0f * decay * decay);       // 20 ms to 640 ms
    // The reference holds the amplitude envelope for 1 ms before it decays; a 1 ms attack is the
    // same length and also keeps the start of a hit from being a step.
    amp_shape_ = EnvelopeShape::make(0.001f, amp_tau * kToOnePercent, 0.0f, 0.001f, rate_);
    // TON (KERN, 2026-12-12): 1.5 x f0 to 24 x f0 (4 octaves), so the knob's bottom keeps the
    // fundamental (STRATA's 0.64 x f0 took 7 dB of the body away) and its top half is not dead.
    tone_ratio_ = semitones(params.unit(9) * 48.0f);
    // DRT (KERN, 2026-12-12): a real drive on the body, before the VCA, 0 to +18 dB into the
    // soft clip: from a clean sine to an 808-through-a-pedal square, steady over the decay.
    // Plaits' rational soft sine, which is what DRT ran before, measured within 1 dB of the sine.
    dirtiness_ = params.unit(10);
    body_drive_ = dirtiness_ > 0.0f ? exp2(kBodyDriveOctaves * dirtiness_) : 0.0f;
    body_norm_ = dirtiness_ > 0.0f ? reciprocal(enaga_soft_clip(body_drive_)) : 1.0f;
    // CLK is the beater: the reference's 1 ms click and TCK's 3 kHz tick together, the tick on a
    // square law so the knob's bottom is no click at all and its top a hard beater. TCK (the PNCH
    // page) now only shades how hard that top is.
    tick_click_ = click_level_ * click_level_;
    const float level = params.unit(11);
    out_gain_ = level * level;

    // CUT (kick.hpp): CHK, the OSC page's first slot. One byte, read every block, no exponential
    // unless it moved.
    {
        const uint8_t chk = params.get(kOscFirst);
        if (chk != choke_byte_) {
            choke_byte_ = chk;
            const float t = kick_choke_seconds(chk);
            choke_frames_ = chk == 0 ? 0 : (int(t * rate_) > 0 ? int(t * rate_) : 1);
        }
        // RMB RLN HLD, made again only when one moves (or DEC, which HLD's decay follows).
        const uint8_t tb[3] = {params.get(kOscFirst + 1), params.get(kOscFirst + 2),
                               params.get(kOscFirst + 3)};
        if (tb[0] != tail_bytes_[0] || tb[1] != tail_bytes_[1] || tb[2] != tail_bytes_[2] ||
            params.get(8) != punch_bytes_[4]) {
            const float decay_u = params.unit(8);
            const float hold_tau = 0.020f * exp2(5.0f * decay_u * decay_u);
            for (int i = 0; i < 3; i++) tail_bytes_[i] = tb[i];
            const float level = float(tb[0]) * (1.0f / 127.0f);
            rumble_gain_ = kRumbleGain * level * level;
            const float rln = 0.1f * exp2(3.585f * float(tb[1]) * (1.0f / 127.0f));   // 0.1-1.2 s
            rumble_slow_decay_ = exp(-inv_rate_ * reciprocal(rln));
            rumble_fast_decay_ = exp(-inv_rate_ * reciprocal(kRumbleFastTau));
            hold_frames_amp_ = int(kHoldMaxSeconds * float(tb[2]) * (1.0f / 127.0f) * rate_);
            hold_decay_ = exp(-inv_rate_ * reciprocal(hold_tau));
        }
    }
    // TAPS (kick.hpp): TAP TDV TFB TDC, the SCN page's four slots; made again when one moves.
    // The tempo reaches the period through set_tick_frames().
    {
        const uint8_t tb[4] = {params.get(kScnFirst), params.get(kScnFirst + 1),
                               params.get(kScnFirst + 2), params.get(kScnFirst + 3)};
        if (tb[0] != taps_bytes_[0] || tb[1] != taps_bytes_[1] || tb[2] != taps_bytes_[2] ||
            tb[3] != taps_bytes_[3]) {
            for (int i = 0; i < 4; i++) taps_bytes_[i] = tb[i];
            const float amount = float(tb[0]) * (1.0f / 127.0f);
            taps_amount_ = kTapGain * amount * amount;
            const int division = int(tb[1]) * 5 / 128;
            taps_ticks_ = float(kTapTicks[division < 5 ? division : 4]);
            make_taps_period();
            taps_feedback_ = 0.2f + 0.55f * float(tb[2]) * (1.0f / 127.0f);
            const float length = 0.010f * exp2(3.585f * float(tb[3]) * (1.0f / 127.0f));   // 10-120 ms
            taps_decay_ = exp(-inv_rate_ * reciprocal(length));
        }
    }
    tick_gain_ = tick_own_ * tick_click_;
    // PNCH (kick.hpp): KNK KND TCK DRP, the ASR page's four slots. Made again only when one of
    // them, or DEC, has moved: a kick with the page at 0 pays one compare a block.
    const uint8_t bytes[5] = {params.get(kAsrFirst + 0), params.get(kAsrFirst + 1),
                              params.get(kAsrFirst + 2), params.get(kAsrFirst + 3), params.get(8)};
    bool same = true;
    for (int i = 0; i < 5; i++) same = same && bytes[i] == punch_bytes_[i];
    if (same) return;
    for (int i = 0; i < 5; i++) punch_bytes_[i] = bytes[i];
    // KNK on a square law (KERN): the knock's effect is about its log, so linear put the whole
    // change in the knob's first half. 110 (STRATA's factory 909) is 11x f0 where it was 13x.
    const float knock = params.unit(kAsrFirst + 0);
    knock_amount_ = kKnockMax * knock * knock;
    knock_decay_ = bytes[0] == 0 ? 0.0f : exp(-inv_rate_ * reciprocal(kick_knock_seconds(bytes[1])));
    tick_own_ = kTickGain * kClickTick * (1.0f + params.unit(kAsrFirst + 2));
    // The fall: down to 2^-DRP of f0 (an octave at the top), on the amplitude's own time
    // constant, so the pitch has fallen most of the way by the time the body has.
    drop_target_ = bytes[3] == 0 ? 1.0f : exp2(-params.unit(kAsrFirst + 3));
    drop_rate_ = -inv_rate_ * reciprocal(amp_tau);
}

void Kick::trigger(const Trig &trig) {
    level_.snap();   // a new hit sounds at LVL as it stands (a p-lock), only tails glide
    // Prefer a free voice; otherwise steal the quieter one, which is the older hit.
    int pick = -1;
    for (int i = 0; i < kVoices; i++) {
        if (!voices_[i].busy()) {
            pick = i;
            break;
        }
    }
    if (pick < 0) pick = voices_[0].level() <= voices_[1].level() ? 0 : 1;

    Voice &v = voices_[pick];
    // CHK: every other voice still sounding is faded out over the choke time, from the new
    // hit's frame on, so a long kick is cut at the next one as a one-beat sample is. A voice
    // already fading keeps the shorter of its fade and this one.
    if (choke_frames_ > 0) {
        for (int i = 0; i < kVoices; i++) {
            Voice &o = voices_[i];
            if (i == pick || !o.sounding() || o.pending) continue;
            const int frames = int(trig.frame) + choke_frames_;
            if (o.fade == 0 || frames < o.fade) {
                if (o.fade == 0) o.gain = 1.0f;
                o.fade = frames;
                o.fade_step = o.gain * reciprocal(float(frames));
            }
        }
    }
    // A voice that is still loud is faded out first and the new hit starts at the end of the
    // fade. Below kFadeFloor the splice is inaudible, so it starts straight away instead.
    if (v.fade == 0 && v.sounding() && v.level() > kFadeFloor) {
        v.fade = kFadeFrames;
        v.fade_step = kFadeStep;
        v.gain = 1.0f;
    }
    v.next = trig;
    v.wait = int(trig.frame);
    if (v.wait < v.fade) v.wait = v.fade;
    v.pending = true;
    active_ = true;
}

void Kick::release_all() {
    // A one-shot percussion voice has no sustain: its decay IS its release, so STOP once has
    // nothing to let go of and the tail finishes by itself. kill_all() is the hard cut.
}

void Kick::kill_all() {
    level_.snap();
    for (Voice &v : voices_) {
        v.pending = false;
        v.wait = 0;
        silence(v);
        // HLD's body is not on the envelope silence() kills: it would ring under the next hit.
        v.held = false;
        v.hold_level = 0.0f;
        v.hold_left = 0;
    }
    // And the swells beside the voices: TAIL's rumble and the TAPS run.
    rumble_slow_ = rumble_fast_ = 0.0f;
    taps_env_ = taps_level_ = 0.0f;
    taps_count_ = 0;
    active_ = false;
}

// The TAPS division in frames, from the tempo. Its own call because the engine memoises
// prepare() on the parameters alone, so a tempo change reaches the kick only through
// set_tick_frames().
void Kick::make_taps_period() {
    const int period = int(taps_ticks_ * tick_frames_);
    taps_period_ = period > 64 ? period : 64;
}

void Kick::set_tick_frames(float frames) {
    tick_frames_ = frames;
    make_taps_period();
}

void Kick::render_add(float *out, int frames) {
    if (!active_) return;   // nothing sounding and nothing pending: an idle machine costs a test
    int done = 0;
    while (done < frames) {
        const int n = frames - done < kBlock ? frames - done : kBlock;
        level_.step(out_gain_);
        for (Voice &v : voices_) render_voice(v, out + done, n);
        // TAIL's rumble, on top of the voices, before the chain's drive.
        if (rumble_slow_ > kRumbleFloor) {
            // noise_ is the click's scratch, free once the voices are done: a block of its own
            // would grow every Kick by 256 bytes for nothing.
            enaga_clear(noise_, n);
            rumble_rng_.add_noise(noise_, n, 1.0f);
            kmach_kick_rumble(out + done, noise_, n, kRumbleLpCoef, &rumble_lp_[0],
                               &rumble_lp_[1], &rumble_slow_, &rumble_fast_, rumble_slow_decay_,
                               rumble_fast_decay_, &rumble_phase_, rumble_inc_, level_.to);
        }
        // TAPS: the ghost hits, while the run lasts.
        if (taps_level_ > kTapFloor || taps_env_ > kTapFloor) {
            kmach_kick_taps(out + done, n, &taps_phase_, taps_inc_, &taps_env_, taps_decay_,
                             &taps_level_, taps_feedback_, &taps_count_, taps_period_, level_.to);
        }
        done += n;
    }
    bool busy = false;
    for (const Voice &v : voices_) busy = busy || v.busy();
    active_ = busy || rumble_slow_ > kRumbleFloor || taps_level_ > kTapFloor || taps_env_ > kTapFloor;
}

const char *Kick::param_name(int index) const {
    static const char *const names[kParams] = {
        "TUN", "FMA", "FMD", "CLK",      // SRC
        "---", "---", "---", "---",      // FLTR: the insert chain's
        "DEC", "TON", "DRT", "LVL",      // AMP
        "---", "---", "---", "---",      // FX: the insert chain's
    };
    return index >= 0 && index < kParams ? names[index] : "---";
}

// --- voices ---------------------------------------------------------------

void Kick::start(Voice &v) {
    const Trig &t = v.next;
    v.pending = false;
    v.wait = 0;
    v.fade = 0;
    v.gain = 1.0f;
    v.note_ratio = clamp(semitones(float(t.note) - 60.0f), 0.05f, 12.0f);
    // The reference's trigger level, 0.3 + 0.7 * accent. It scales the FM envelope as well as the
    // amplitude, so a hard hit sweeps further and brightens rather than only getting louder.
    const float velocity = float(t.velocity) * (1.0f / 127.0f);
    const float accent = clamp(velocity * (t.accent ? 1.25f : 1.0f), 0.0f, 1.0f);
    v.trigger_level = 0.3f + 0.7f * accent;
    v.phase = 0.25f;           // pinned here for the next 1.3 ms
    v.hold = hold_frames_;
    v.gate = gate_frames_;
    v.fm_env = v.trigger_level;
    v.knock_env = v.trigger_level;
    v.tick_env = v.trigger_level;
    v.drop_env = 1.0f;
    v.tick_hp.reset();
    // TAIL: the rumble's swell starts again from this hit, on its note; HLD holds the body.
    if (rumble_gain_ > 0.0f) {
        rumble_slow_ = rumble_gain_ * v.trigger_level;
        rumble_fast_ = rumble_slow_;
        rumble_inc_ = clamp(base_hz_ * v.note_ratio * inv_rate_, 0.0f, 0.25f);
    }
    // TAPS: the run starts again from this hit, its first ghost a division later.
    if (taps_amount_ > 0.0f && tick_frames_ > 0.0f) {
        taps_level_ = taps_amount_ * v.trigger_level;
        taps_count_ = taps_period_;
        taps_inc_ = clamp(base_hz_ * v.note_ratio * inv_rate_, 0.0f, 0.25f);
    }
    v.held = hold_frames_amp_ > 0;
    v.hold_level = v.trigger_level;
    v.hold_left = hold_frames_amp_;
    v.slew = 0.0f;
    v.click_hp = 0.0f;
    v.click_band.reset();
    v.noise_lp.reset();
    v.noise_hp.reset();
    v.tone_lp.reset();
    v.amp.gate_on(true);
    v.transient.gate_on(true);
}

void Kick::silence(Voice &v) {
    v.amp.kill();
    v.transient.kill();
    v.hold = 0;
    v.gate = 0;
    v.fade = 0;
    v.gain = 1.0f;
}

void Kick::render_voice(Voice &v, float *out, int n) {
    int i = 0;
    while (i < n) {
        if (v.pending && v.wait == 0) {
            start(v);   // sample-accurate: the hit begins on trig.frame
            continue;
        }
        int k = n - i;
        if (v.pending && v.wait < k) k = v.wait;
        if (v.fade > 0 && v.fade < k) k = v.fade;
        run(v, out + i, k);
        if (v.pending) v.wait -= k;
        if (v.fade > 0) {
            v.fade -= k;
            if (v.fade == 0) silence(v);   // faded to zero: drop whatever was sounding
        }
        i += k;
    }
}

void Kick::run(Voice &v, float *out, int n) {
    if (!v.sounding()) return;

    // Note-dependent coefficients: still control rate, just once per voice per block rather than
    // once per machine, because the trig note moves f0 and three of these follow f0.
    // DRP: f0 falls from itself towards drop_target_ of itself along drop_env. Control rate: a
    // fall over hundreds of ms in 1.3 ms steps is a smooth glide on a low sine.
    const float drop = drop_target_ + (1.0f - drop_target_) * v.drop_env;
    if (drop_target_ < 1.0f) v.drop_env *= exp(float(n) * drop_rate_);
    const float f0 = clamp(base_hz_ * v.note_ratio * pitch_mod_ratio_ * drop, 10.0f, 2000.0f);
    const float f0_norm = f0 * inv_rate_;
    // The body is a clean sine (dirtiness 0): DRT is the drive below.
    const float dirtiness = 0.0f;
    const float tone_coefficient = clamp(kToneBase * f0_norm * tone_ratio_, 0.0f, 1.0f);

    // The body. While the phase is pinned at 0.25 the shaper reads 0, so those samples are
    // silence -- handled by clearing the buffer and starting the oscillator after the hold.
    enaga_clear(body_, n);
    const int held = v.hold < n ? v.hold : n;
    v.hold -= held;
    // The phase accumulator, the FM envelope (which runs through the pinned samples too) and the
    // shaper, in one cl6x-built pass over the block.
    if (knock_amount_ > 0.0f) {
        kmach_kick_body_knock(body_, held, n, f0_norm, fm_amount_, fm_decay_, knock_amount_,
                               knock_decay_, dirtiness, &v.phase, &v.fm_env, &v.knock_env);
    } else {
        kmach_kick_body(body_, held, n, f0_norm, fm_amount_, fm_decay_, dirtiness, &v.phase,
                         &v.fm_env);
    }

    if (body_drive_ > 0.0f) kmach_kick_drive(body_, n, body_drive_, body_norm_);

    if (v.held) {
        // HLD: the level held, then DEC's decay (the hold envelope already carries the trigger
        // level, so no scale).
        kmach_kick_hold_env(env_, n, &v.hold_level, &v.hold_left, hold_decay_);
    } else {
        v.amp.render(env_, n, amp_shape_);
        enaga_scale(env_, n, v.trigger_level);
    }
    enaga_multiply(body_, env_, n);
    kmach_one_pole_inplace(&v.tone_lp.state_, tone_coefficient, body_, n);

    // The transient: a 1 ms gate, slewed, high-passed and band-limited, plus attack noise. Both
    // ride the transient envelope. The gate and the slew are one pass, which keeps the state
    // out of a second loop.
    // Once the transient has decayed under kTransientFloor (it only falls after its attack), the
    // click path would add nothing audible for the rest of the note: skip it, and the
    // envelope with it, until the next hit resets both (start() gates the transient on from
    // zero). The shared noise generator still steps n times, so later hits on either voice draw
    // the same noise they would have. Not bit-exact: the skipped tail was under -110 dB.
    const bool transient_spent = v.transient.stage() != Envelope::attack &&
                                 v.transient.level() < kTransientFloor;
    if (transient_spent) {
        v.gate = v.gate > n ? v.gate - n : 0;
        if (click_level_ > 0.0f) kmach_rng_skip(rng_.state(), n);
    } else if (click_level_ > 0.0f) {
        v.transient.render(transient_env_, n, transient_shape_);
        const int gate = v.gate < n ? v.gate : n;
        v.gate -= gate;
        kmach_kick_click(click_, n, gate, &v.slew, &v.click_hp);
        kmach_svf_inplace(&v.click_band.state_, &click_coefficients_, Svf::low_pass, click_, n);

        enaga_clear(noise_, n);
        rng_.add_noise(noise_, n, 1.0f);
        kmach_one_pole_inplace(&v.noise_lp.state_, 0.05f, noise_, n);
        v.noise_hp.process(noise_, aux_, n, 0.005f);
        enaga_mix(noise_, aux_, n, -1.0f);         // the band between the two one-poles
        enaga_add(click_, noise_, n);
        enaga_mix_product(body_, click_, transient_env_, n, click_level_ * v.trigger_level);
    } else {
        v.transient.render(transient_env_, n, transient_shape_);
        v.gate = 0;
    }

    // TCK: high-passed noise under its own 1.5 ms envelope, after the tone low-pass so TON
    // never dulls it. Skipped once the envelope is spent (under -80 dB), and entirely at TCK 0.
    if (tick_gain_ > 0.0f && v.tick_env > kTickFloor) {
        enaga_clear(aux_, n);
        tick_rng_.add_noise(aux_, n, 1.0f);
        kmach_svf_inplace(&v.tick_hp.state_, &tick_coefficients_, Svf::band_pass, aux_, n);
        kmach_kick_tick(body_, aux_, n, tick_gain_, tick_decay_, &v.tick_env);
    }

    if (v.fade > 0) {
        level_.mix_fade(out, body_, n, v.gain, v.fade_step);
        v.gain -= v.fade_step * float(n);
        if (v.gain < 0.0f) v.gain = 0.0f;
    } else {
        level_.mix(out, body_, n);
    }
}

}  // namespace kern::mach
