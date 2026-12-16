// The mixer, the two sends and the master chain. dsp/buses.hpp has the block protocol.
//
// --- what is expected to dominate -----------------------------------------------------------
//
// Delay and reverb measured 16% of the block together (docs/SPEC.md, "CPU and memory budget"),
// more than all 18 voices put together, and they are a FIXED tax: they cost the same whether
// one track sounds or eight. Two things here are aimed squarely at that:
//
//   * Both sends stop running once nothing has fed them for a whole tail. Feeding is tracked by
//     the send gains the chains report, which the app only sets on tracks that are sounding, so
//     a kit with the sends at zero pays nothing for either effect instead of 16%.
//   * The sends are mono, which is where a track's send cost goes from three bus passes to one.
//
// Expected order, per block: reverb (eight damped lines plus four all-passes, all per sample)
// first by a wide margin, then the delay (two interpolated taps and the tone filter), then the
// master's limiter (a cubic per sample per channel) and DJ filter (two cascades), then
// everything else. The master's glue compressor is deliberately NOT per sample: its detector is
// the block's peak and its gain is one value a block, ramped across the block with the output
// level in a single pass, which is 1.33 ms of attack quantisation and perhaps a twentieth of
// the cost of a per-sample detector.
//
// The master's four hand-written loops -- the peak detector, the gain ramp, the limiter and the
// interleave -- are the fixed tax that runs on every block however few tracks sound, so they
// live in dsp/masterloops.ti.c, which build_app.py sends to cl6x while this file goes through
// GCC (CLAUDE.md's *.ti.c rule; docs/archive/BUDGET_MILESTONES.md, M2, has the figures). The arithmetic moved
// unchanged.
#include <new>
#include "buses.hpp"

#include "masterloops.h"
#include "chainloops.h"
#include "filterloops.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>

namespace kern::mach {
namespace {

// AU-1b: no NaN or inf in a[0..n). x - x is 0 for a finite x and NaN otherwise (the engine builds
// without -ffinite-math-only, so this is not folded away).
bool block_finite(const float *a, int n) {
    float s = 0.0f;
    for (int i = 0; i < n; i++) s += a[i] - a[i];
    return s == 0.0f;
}
void fix(float &x, float v) {
    if (!(x - x == 0.0f)) x = v;
}
bool line_finite(const enaga_delay_line &d) {
    if (d.buffer == nullptr) return true;
    float s = 0.0f;
    for (uint32_t i = 0; i <= d.mask; i++) s += d.buffer[i] - d.buffer[i];
    return s == 0.0f;
}
void clear_line(enaga_delay_line &d) {
    if (d.buffer != nullptr) std::memset(d.buffer, 0, sizeof(float) * (std::size_t(d.mask) + 1));
}

// The chorus's sweep range, and how many blocks it runs on unfed: its lines hold at most 13 ms
// (8 ms plus 5 ms of depth), which is 10 blocks of 64 at 48 kHz; 16 leaves room.
constexpr float kChorusRateLowHz = 0.05f;
constexpr float kChorusRateHighHz = 5.0f;
constexpr int kChorusTailBlocks = 16;

// RDR RLP, the reverb return's rumble stage: drive up to 16x (+24 dB), the 24 dB low-pass from
// 250 Hz (bright enough to keep a body) down to 60 Hz (the sub alone). The low-pass is two
// Butterworth stages (k = sqrt 2, a Linkwitz-Riley 24 dB), so it never rings.
constexpr float kReturnDriveMax = 16.0f;
constexpr float kReturnLowPassLowHz = 60.0f;
constexpr float kReturnLowPassHighHz = 250.0f;
constexpr float kReturnLowPassK = 1.41421356f;   // sqrt 2: Butterworth
// The drum bus: DRV's top (+12 dB) and its makeup (half the drive back, in dB), the BOM
// resonance's Q and its gain at the top, the bus's high-pass, and GLU's detector and curve
// (threshold -18 dB, up to 4:1 at the top, 10 ms attack and 120 ms release per block).
constexpr float kDrumDriveOctaves = 2.0f;
constexpr float kDrumAsymmetry = 0.8f;
constexpr float kDrumBoomK = 0.125f;          // 1 / Q, Q = 8
constexpr float kDrumBoomGain = 0.5f;
constexpr float kDrumHighPassHz = 27.0f;
// KERN's master additions (QUALITY.md, "Master"): WRM's drive range, bias and blocker, and the
// always-on subsonic high-pass.
constexpr float kWarmInput = 0.5f;      // full scale lands at u = 0.5 x drive: well inside the curve
constexpr float kWarmOctaves = 1.35f;   // up to x2.55 (+8 dB) more into it at WRM 1
constexpr float kWarmBias = 0.18f;      // the offset that gives the curve its second harmonic
constexpr float kWarmDcHz = 5.0f;
// KERN: WRM's curve glides by kWarmGlide of the gap a block (tau 1.7 blocks, 2.5 ms) and the
// stage fades in and out of its bypass over four blocks; the static master gain glides alike.
constexpr float kWarmGlide = 0.45f;
constexpr float kWarmFadeStep = 0.25f;
constexpr float kStaticGlide = 0.45f;
constexpr float kGlideSnap = 1.0e-4f;
constexpr float kSubsonicHz = 18.0f;
constexpr float kDrumDcPole = 0.998953f;      // the insert chain's (chain.cpp, kDcPole)
constexpr float kDrumGlueThreshold = 0.125f;  // -18 dB
constexpr float kDrumGlueSlopeMax = 0.75f;    // 1 - 1/4: 4:1
constexpr float kDrumGlueAttackS = 0.010f;
constexpr float kDrumGlueReleaseS = 0.120f;
// OTT: the band's corner, the level it lifts towards (-18 dB RMS), its ceiling (+12 dB), the
// level under which it does nothing (-60 dB: silence is not lifted), and how fast the lift rises
// as the band falls (100 ms) and drops as it rises (5 ms).
constexpr float kDrumLowHz = 120.0f;
constexpr float kDrumLowTarget = 0.125f;
constexpr float kDrumLowMaxGain = 4.0f;
constexpr float kDrumLowFloor = 0.001f;
constexpr float kDrumLowRiseS = 0.100f;
constexpr float kDrumLowFallS = 0.005f;
// Its detector: the band's mean square smoothed over 30 ms. A block is 1.3 ms, a fraction of a
// 50 Hz cycle, so one block's level alone swings from nothing to the peak and back.
constexpr float kDrumLowDetectS = 0.030f;
// MNO's span: 40 Hz (the kick's fundamental alone) to 200 Hz (a bass line's body too).
constexpr float kMonoLowLowHz = 40.0f;
constexpr float kMonoLowHighHz = 200.0f;

float clamp_to(float value, float low, float high) {
    const float lowered = value < low ? low : value;
    return lowered > high ? high : lowered;
}

// A fade's next block-end weight: `step` further in (or out), within 0..1.
float fade_toward(float wet, bool in, float step) {
    const float w = in ? wet + step : wet - step;
    return w > 1.0f ? 1.0f : (w < 0.0f ? 0.0f : w);
}

}  // namespace

// --- the send and master fields, by index ---------------------------------------------------
//
// Every setter CLAMPS to the range its field's comment in buses.hpp states, and that is the point
// of routing them through here rather than letting a caller assign: a reverb decay of 0 is a
// divide waiting to happen and a feedback of 1.0 is a delay that never stops growing. The UI
// clamps too, but the UI is not the only caller -- a loaded file is one, and a file can hold
// anything.

bool send_field_set(SendSettings &settings, uint8_t field, float value) {
    switch (SendField(field)) {
        case SendField::delay_seconds:
            // Up to the LONG delay's limit: the classic delay clamps to its own 2 s when it
            // resolves, so a slow 1/1 still lands there exactly as it always did.
            settings.delay_seconds = clamp_to(value, 0.001f, Mixer::kMaxLongDelaySeconds);
            return true;
        case SendField::delay_feedback:
            settings.delay_feedback = clamp_to(value, 0.0f, 0.95f);
            return true;
        case SendField::delay_tone:
            settings.delay_tone = clamp_to(value, 0.0f, 1.0f);
            return true;
        case SendField::delay_ping_pong:
            settings.delay_ping_pong = value >= 0.5f;
            return true;
        case SendField::delay_level:
            settings.delay_level = clamp_to(value, 0.0f, 1.0f);
            return true;
        case SendField::delay_to_reverb:
            settings.delay_to_reverb = clamp_to(value, 0.0f, 1.0f);
            return true;
        case SendField::reverb_decay_s:
            settings.reverb_decay_s = clamp_to(value, 0.2f, 30.0f);
            return true;
        case SendField::reverb_damping:
            settings.reverb_damping = clamp_to(value, 0.0f, 1.0f);
            return true;
        case SendField::reverb_high_pass_hz:
            settings.reverb_high_pass_hz = clamp_to(value, 20.0f, 2000.0f);
            return true;
        case SendField::reverb_level:
            settings.reverb_level = clamp_to(value, 0.0f, 1.0f);
            return true;
        case SendField::delay_mode:
            settings.delay_long = value >= 0.5f;
            return true;
        case SendField::delay_multiplier:
            settings.delay_multiplier = clamp_to(value, 1.0f, 8.0f);
            return true;
        case SendField::delay_wow:
            settings.delay_wow = clamp_to(value, 0.0f, 1.0f);
            return true;
        case SendField::delay_diffusion:
            settings.delay_diffusion = clamp_to(value, 0.0f, 1.0f);
            return true;
        case SendField::delay_low_cut_hz:
            settings.delay_low_cut_hz = clamp_to(value, 20.0f, 1000.0f);
            return true;
        case SendField::reverb_mode:
            settings.reverb_hall = value >= 0.5f;
            return true;
        case SendField::reverb_size:
            settings.reverb_size = clamp_to(value, HallReverb::kMinSize, HallReverb::kMaxSize);
            return true;
        case SendField::reverb_mod:
            settings.reverb_mod = clamp_to(value, 0.0f, 1.0f);
            return true;
        case SendField::reverb_shimmer:
            settings.reverb_shimmer = clamp_to(value, 0.0f, 1.0f);
            return true;
        case SendField::chorus_rate:
            settings.chorus_rate_hz = clamp_to(value, kChorusRateLowHz, kChorusRateHighHz);
            return true;
        case SendField::chorus_depth:
            settings.chorus_depth = clamp_to(value, 0.0f, 1.0f);
            return true;
        case SendField::chorus_level:
            settings.chorus_level = clamp_to(value, 0.0f, 1.0f);
            return true;
        case SendField::chorus_to_reverb:
            settings.chorus_to_reverb = clamp_to(value, 0.0f, 1.0f);
            return true;
        case SendField::reverb_duck:
            settings.reverb_duck = clamp_to(value, 0.0f, 1.0f);
            return true;
        case SendField::reverb_drive:
            settings.reverb_drive = clamp_to(value, 1.0f, kReturnDriveMax);
            return true;
        case SendField::reverb_low_pass:
            // 0 is off; anything else within the knob's span.
            settings.reverb_low_pass_hz =
                value <= 0.0f ? 0.0f : clamp_to(value, kReturnLowPassLowHz, kReturnLowPassHighHz);
            return true;
        default:
            return false;
    }
}

float send_field_get(const SendSettings &settings, uint8_t field) {
    switch (SendField(field)) {
        case SendField::delay_seconds:       return settings.delay_seconds;
        case SendField::delay_feedback:      return settings.delay_feedback;
        case SendField::delay_tone:          return settings.delay_tone;
        case SendField::delay_ping_pong:     return settings.delay_ping_pong ? 1.0f : 0.0f;
        case SendField::delay_level:         return settings.delay_level;
        case SendField::delay_to_reverb:     return settings.delay_to_reverb;
        case SendField::reverb_decay_s:      return settings.reverb_decay_s;
        case SendField::reverb_damping:      return settings.reverb_damping;
        case SendField::reverb_high_pass_hz: return settings.reverb_high_pass_hz;
        case SendField::reverb_level:        return settings.reverb_level;
        case SendField::delay_mode:          return settings.delay_long ? 1.0f : 0.0f;
        case SendField::delay_multiplier:    return settings.delay_multiplier;
        case SendField::delay_wow:           return settings.delay_wow;
        case SendField::delay_diffusion:     return settings.delay_diffusion;
        case SendField::delay_low_cut_hz:    return settings.delay_low_cut_hz;
        case SendField::reverb_mode:         return settings.reverb_hall ? 1.0f : 0.0f;
        case SendField::reverb_size:         return settings.reverb_size;
        case SendField::reverb_mod:          return settings.reverb_mod;
        case SendField::reverb_shimmer:      return settings.reverb_shimmer;
        case SendField::chorus_rate:         return settings.chorus_rate_hz;
        case SendField::chorus_depth:        return settings.chorus_depth;
        case SendField::chorus_level:        return settings.chorus_level;
        case SendField::chorus_to_reverb:    return settings.chorus_to_reverb;
        case SendField::reverb_duck:         return settings.reverb_duck;
        case SendField::reverb_drive:        return settings.reverb_drive;
        case SendField::reverb_low_pass:     return settings.reverb_low_pass_hz;
        default:                             return 0.0f;
    }
}

const char *send_field_name(uint8_t field) {
    static const char *const names[] = {"TIM", "FBK", "TON", "PNG", "LVL", "D>R", "DEC",
                                        "DMP", "HPF", "LVL", "TYP", "MUL", "WOW", "DIF",
                                        "LCT", "TYP", "SIZ", "MOD", "SHM", "RAT", "DEP",
                                        "LVL", "C>R", "RDK", "RDR", "RLP"};
    static_assert(sizeof(names) / sizeof(names[0]) == std::size_t(SendField::count),
                  "a send field without a name");
    return field < uint8_t(SendField::count) ? names[field] : "---";
}

bool master_field_set(MasterSettings &settings, uint8_t field, float value) {
    switch (MasterField(field)) {
        case MasterField::dj:
            settings.dj = clamp_to(value, -1.0f, 1.0f);      // signed: low-pass below 0
            return true;
        case MasterField::compressor:
            settings.compressor = clamp_to(value, 0.0f, 1.0f);
            return true;
        case MasterField::limit:
            // The same window `resolve_master` honours, not a wider one: a field that reads back
            // 0.05 while the limiter is running at 0.1 is a lie to whoever draws it. Not down to
            // 0, because a threshold of zero is a limiter that removes everything.
            settings.limit = clamp_to(value, 0.1f, 0.98f);
            return true;
        case MasterField::level:
            settings.level = clamp_to(value, 0.0f, 1.0f);
            return true;
        case MasterField::eq_low:
            settings.eq_low = clamp_to(value, 0.0f, 2.0f);
            return true;
        case MasterField::eq_mid:
            settings.eq_mid = clamp_to(value, 0.0f, 2.0f);
            return true;
        case MasterField::eq_high:
            settings.eq_high = clamp_to(value, 0.0f, 2.0f);
            return true;
        case MasterField::push:
            settings.push = clamp_to(value, 1.0f, 4.0f);
            return true;
        case MasterField::clip:
            settings.clip = clamp_to(value, 1.0f, 4.0f);
            return true;
        case MasterField::mono_low:
            settings.mono_low_hz =
                value <= 0.0f ? 0.0f : clamp_to(value, kMonoLowLowHz, kMonoLowHighHz);
            return true;
        case MasterField::drum_drive:
            settings.drum_drive = clamp_to(value, 0.0f, 1.0f);
            return true;
        case MasterField::drum_boom:
            settings.drum_boom = clamp_to(value, 0.0f, 1.0f);
            return true;
        case MasterField::drum_glue:
            settings.drum_glue = clamp_to(value, 0.0f, 1.0f);
            return true;
        case MasterField::drum_low:
            settings.drum_low = clamp_to(value, 0.0f, 1.0f);
            return true;
        case MasterField::warmth:
            settings.warmth = clamp_to(value, 0.0f, 1.0f);
            return true;
        default:
            return false;
    }
}

float master_field_get(const MasterSettings &settings, uint8_t field) {
    switch (MasterField(field)) {
        case MasterField::dj:         return settings.dj;
        case MasterField::compressor: return settings.compressor;
        case MasterField::limit:      return settings.limit;
        case MasterField::level:      return settings.level;
        case MasterField::eq_low:     return settings.eq_low;
        case MasterField::eq_mid:     return settings.eq_mid;
        case MasterField::eq_high:    return settings.eq_high;
        case MasterField::push:       return settings.push;
        case MasterField::clip:       return settings.clip;
        case MasterField::mono_low:   return settings.mono_low_hz;
        case MasterField::drum_drive: return settings.drum_drive;
        case MasterField::drum_boom:  return settings.drum_boom;
        case MasterField::drum_glue:  return settings.drum_glue;
        case MasterField::drum_low:   return settings.drum_low;
        case MasterField::warmth:     return settings.warmth;
        default:                      return 0.0f;
    }
}

const char *master_field_name(uint8_t field) {
    static const char *const names[] = {"DJ",  "CMP", "LIM", "LVL", "LOW",
                                        "MID", "HI",  "PSH", "CLP", "MNO",
                                        "DRV", "BOM", "GLU", "OTT", "WRM"};
    static_assert(sizeof(names) / sizeof(names[0]) == std::size_t(MasterField::count),
                  "a master field without a name");
    return field < uint8_t(MasterField::count) ? names[field] : "---";
}

// --- the encoder domain ---------------------------------------------------------------------
//
// A byte is what the encoder produces and what PROJECT.BIN stores (core/project.hpp says why).
// These turn one into the value the mixer runs on. They are CONTROL RATE at most -- a knob move
// or a project load -- so the two exponential fields are allowed their exp2.

namespace {

// 0..127 as 0..1. 1/127 rather than 1/128 so that 127 is exactly 1.0: a level knob at the top
// must be unity gain, not 0.992 of it.
constexpr float kByteScale = 1.0f / 127.0f;

float byte_unit(uint8_t byte) { return float(byte > 127 ? 127 : byte) * kByteScale; }

// Exponential, for the two fields where equal encoder steps should be equal musical steps: a
// reverb decay knob that is linear in seconds spends four fifths of its travel in cathedrals.
float byte_exponential(uint8_t byte, float low, float octaves) {
    return low * enaga::dsp::exp2(octaves * byte_unit(byte));
}

// The delay's divisions, in BEATS -- quarter notes, which is what a tempo in BPM counts.
// Straight, triplet and dotted, shortest first, so that turning the encoder up makes the delay
// longer. 1/1 is a bar of 4/4; at 130 BPM that is 1.85 s, just inside Mixer::kMaxDelaySeconds,
// and a slower tempo is clamped there by `send_field_set`.
constexpr float kDivisionBeats[kDelayDivisions] = {
    0.125f,          // 1/32
    1.0f / 6.0f,     // 1/16T
    0.25f,           // 1/16
    1.0f / 3.0f,     // 1/8T
    0.5f,            // 1/8
    0.75f,           // 1/8D
    1.0f,            // 1/4
    1.5f,            // 1/4D
    2.0f,            // 1/2
    4.0f,            // 1/1
};


}  // namespace

namespace {
constexpr int kMultipliers[kDelayMultipliers] = {1, 2, 3, 4, 6, 8};
}  // namespace

// The multiplier's bands, as the divisions' are: six of them across 0-127, each byte the middle.
int delay_multiplier_index(uint8_t byte) {
    const int index = int(byte > 127 ? 127 : byte) * kDelayMultipliers / 128;
    return index < kDelayMultipliers ? index : kDelayMultipliers - 1;
}

uint8_t delay_multiplier_byte(int index) {
    const int clamped =
        index < 0 ? 0 : (index >= kDelayMultipliers ? kDelayMultipliers - 1 : index);
    return uint8_t((clamped * 128 + 64) / kDelayMultipliers);
}

int delay_multiplier_value(uint8_t byte) { return kMultipliers[delay_multiplier_index(byte)]; }

int delay_division_index(uint8_t byte) {
    const int index = int(byte > 127 ? 127 : byte) * kDelayDivisions / 128;
    return index < kDelayDivisions ? index : kDelayDivisions - 1;
}

uint8_t delay_division_byte(int index) {
    const int clamped = index < 0 ? 0 : (index >= kDelayDivisions ? kDelayDivisions - 1 : index);
    // The MIDDLE of the band, not its edge. The bands are 12.8 bytes wide, not 12 -- 128 does
    // not divide by ten -- so this is (index + 1/2) * 128/10 in integers. Rounding it down to
    // twelve put the top division's byte in the band below it, and `delay_division_byte(9)`
    // read back as division 8.
    return uint8_t((clamped * 128 + 64) / kDelayDivisions);
}

const char *delay_division_name(uint8_t byte) {
    static const char *const names[kDelayDivisions] = {"1/32", "1/16T", "1/16", "1/8T", "1/8",
                                                       "1/8D", "1/4",   "1/4D", "1/2",  "1/1"};
    return names[delay_division_index(byte)];
}

float delay_division_seconds(uint8_t byte, float beat_seconds) {
    return kDivisionBeats[delay_division_index(byte)] * beat_seconds;
}

namespace {

uint8_t stepped(uint8_t byte, int delta) {
    const int value = int(byte) + delta;
    return uint8_t(value < 0 ? 0 : (value > 127 ? 127 : value));
}

}  // namespace

int send_field_click(uint8_t field) {
    switch (SendField(field)) {
        case SendField::delay_seconds:   return 1;    // a division
        case SendField::delay_ping_pong: return 1;    // a sign
        case SendField::delay_mode:      return 1;    // a sign
        case SendField::reverb_mode:     return 1;    // a sign
        case SendField::delay_multiplier: return 1;   // a multiplier
        default:                         return 2;    // a knob
    }
}

uint8_t send_byte_step(uint8_t field, uint8_t byte, int delta) {
    switch (SendField(field)) {
        case SendField::delay_seconds: {
            // One click is one DIVISION, and the ends HOLD rather than wrap: a delay that jumps
            // from a bar to a 32nd because the knob went one click too far is not a musical
            // control.
            const int index = delay_division_index(byte) + delta;
            return delay_division_byte(index < 0 ? 0
                                                 : (index >= kDelayDivisions ? kDelayDivisions - 1
                                                                             : index));
        }
        case SendField::delay_multiplier: {
            const int index = delay_multiplier_index(byte) + delta;
            return delay_multiplier_byte(index);
        }
        case SendField::delay_ping_pong:
        case SendField::delay_mode:
        case SendField::reverb_mode:
            // A switch, not a knob: either direction throws it.
            return delta > 0 ? 127 : (delta < 0 ? 0 : byte);
        default:
            return field < uint8_t(SendField::count) ? stepped(byte, delta) : byte;
    }
}

uint8_t master_byte_step(uint8_t field, uint8_t byte, int delta) {
    return field < uint8_t(MasterField::count) ? stepped(byte, delta) : byte;
}

float send_value_from_byte(uint8_t field, uint8_t byte, float beat_seconds) {
    switch (SendField(field)) {
        case SendField::delay_seconds:   return delay_division_seconds(byte, beat_seconds);
        case SendField::delay_feedback:  return byte_unit(byte) * 0.95f;
        case SendField::delay_tone:      return byte_unit(byte);
        // A switch, not a knob: the upper half of the encoder's travel is on.
        case SendField::delay_ping_pong: return byte >= 64 ? 1.0f : 0.0f;
        case SendField::delay_level:     return byte_unit(byte);
        case SendField::delay_to_reverb: return byte_unit(byte);
        // 0.2 s to 30 s: log2(150) octaves.
        case SendField::reverb_decay_s:  return byte_exponential(byte, 0.2f, 7.2288f);
        case SendField::reverb_damping:  return byte_unit(byte);
        // 20 Hz to 2 kHz: log2(100) octaves.
        case SendField::reverb_high_pass_hz: return byte_exponential(byte, 20.0f, 6.6439f);
        case SendField::reverb_level:    return byte_unit(byte);
        case SendField::delay_mode:      return byte >= 64 ? 1.0f : 0.0f;
        case SendField::delay_multiplier: return float(delay_multiplier_value(byte));
        case SendField::delay_wow:       return byte_unit(byte);
        case SendField::delay_diffusion: return byte_unit(byte);
        // 20 Hz to 1 kHz: log2(50) octaves.
        case SendField::delay_low_cut_hz: return byte_exponential(byte, 20.0f, 5.6439f);
        case SendField::reverb_mode:     return byte >= 64 ? 1.0f : 0.0f;
        // 0.35 to 1.8 times the hall's lines: log2(1.8 / 0.35) octaves.
        case SendField::reverb_size:     return byte_exponential(byte, 0.35f, 2.3626f);
        case SendField::reverb_mod:      return byte_unit(byte);
        case SendField::reverb_shimmer:  return byte_unit(byte);
        // 0.05 Hz to 5 Hz: log2(100) octaves, so the slow ensemble end has room.
        case SendField::chorus_rate:     return byte_exponential(byte, kChorusRateLowHz, 6.6439f);
        case SendField::chorus_depth:    return byte_unit(byte);
        case SendField::chorus_level:    return byte_unit(byte);
        case SendField::chorus_to_reverb: return byte_unit(byte);
        case SendField::reverb_duck:     return byte_unit(byte);
        // RDR: 0 off (1x), up to 16x (+24 dB) in equal dB steps.
        case SendField::reverb_drive:    return byte_exponential(byte, 1.0f, 4.0f);
        // RLP: 0 off; 1 is the knob's top corner and 127 its bottom, so turning it up darkens
        // the return into a rumble: 250 Hz down to 60 Hz, log2(250 / 60) octaves over 126 steps.
        case SendField::reverb_low_pass:
            return byte == 0 ? 0.0f
                             : kReturnLowPassHighHz *
                                   enaga::dsp::exp2(-2.0589f * float((byte > 127 ? 127 : byte) - 1) *
                                                    (1.0f / 126.0f));
        default:                         return 0.0f;
    }
}

float master_value_from_byte(uint8_t field, uint8_t byte) {
    switch (MasterField(field)) {
        // The one SIGNED field. 64 is exactly 0, which is the DJ filter's flat, bypassed centre,
        // so the two halves get 64 and 63 positions rather than a centre that is slightly on.
        case MasterField::dj:
            return byte <= 64 ? (float(byte) - 64.0f) * (1.0f / 64.0f)
                              : float(byte - 64) * (1.0f / 63.0f);
        case MasterField::compressor: return byte_unit(byte);
        case MasterField::limit:      return 0.1f + byte_unit(byte) * 0.88f;
        case MasterField::level:      return byte_unit(byte);
        // The kill EQ's bands: centred like the DJ filter, 64 exactly flat. Below it a square
        // law down to a kill at 0 (-12 dB half way down, which is where a DJ isolator's knob
        // starts to sound like a cut); above it up to +6 dB at 127.
        case MasterField::eq_low:
        case MasterField::eq_mid:
        case MasterField::eq_high: {
            if (byte >= 64) return 1.0f + float((byte > 127 ? 127 : byte) - 64) * (1.0f / 63.0f);
            const float u = float(byte) * (1.0f / 64.0f);
            return u * u;
        }
        // 0 to +12 dB in equal dB steps: 2^(2 * byte / 127), so 0 is exactly unity.
        case MasterField::push:       return enaga::dsp::exp2(2.0f * float(byte > 127 ? 127 : byte) * (1.0f / 127.0f));
        // CLP: the clipper's drive, the same 0 to +12 dB as PSH; 0 is off (unity, bypassed).
        case MasterField::clip:       return enaga::dsp::exp2(2.0f * float(byte > 127 ? 127 : byte) * (1.0f / 127.0f));
        // MNO: 0 off, then 40 Hz to 200 Hz, log2(5) octaves over 126 steps.
        case MasterField::mono_low:
            return byte == 0 ? 0.0f
                             : kMonoLowLowHz * enaga::dsp::exp2(2.3219f *
                                                                float((byte > 127 ? 127 : byte) - 1) *
                                                                (1.0f / 126.0f));
        case MasterField::drum_drive:
        case MasterField::drum_boom:
        case MasterField::drum_glue:
        case MasterField::drum_low:
        case MasterField::warmth:     return byte_unit(byte);
        default:                      return 0.0f;
    }
}

void sends_from_bytes(SendSettings &settings, const uint8_t *bytes, float beat_seconds) {
    if (bytes == nullptr) return;
    for (uint8_t f = 0; f < uint8_t(SendField::count); f++) {
        send_field_set(settings, f, send_value_from_byte(f, bytes[f], beat_seconds));
    }
}

float effective_delay_seconds(const SendSettings &settings) {
    if (!settings.delay_long) return clamp_to(settings.delay_seconds, 0.001f, Mixer::kMaxDelaySeconds);
    return clamp_to(settings.delay_seconds * settings.delay_multiplier, 0.001f,
                    Mixer::kMaxLongDelaySeconds);
}

void master_from_bytes(MasterSettings &settings, const uint8_t *bytes) {
    if (bytes == nullptr) return;
    for (uint8_t f = 0; f < uint8_t(MasterField::count); f++) {
        master_field_set(settings, f, master_value_from_byte(f, bytes[f]));
    }
}

namespace ed = enaga::dsp;

namespace {

// The reverb's right input. Its input is mono, the C block functions take restrict pointers, so
// the two inputs cannot be the same buffer; the network is linear, so a silent right channel
// with the mix doubled is exactly a mono feed into both.
const float kSilence[Mixer::kMaxFrames] = {};

// DJ filter: flat (and bypassed) inside the dead zone around the centre.
constexpr float kDjDeadZone = 0.03f;
constexpr float kDjSpan = 1.0f / (1.0f - kDjDeadZone);
constexpr float kDjLowTopHz = 20000.0f;     // the low-pass sweeps down from here...
constexpr float kDjLowOctaves = 8.0f;       // ...to 78 Hz
constexpr float kDjHighLowHz = 20.0f;       // the high-pass sweeps up from here...
constexpr float kDjHighOctaves = 8.6f;      // ...to 7.7 kHz
constexpr float kDjResonanceBase = 0.25f;
constexpr float kDjResonanceSpan = 0.35f;
// KERN: the filter's way in and out of the bypass, linear over four blocks (5.8 ms). Switched
// straight in, the cascade started from stale or empty state on a sounding mix (a step the size
// of the signal: +49 dB of splatter on a held bass, tests/test_engine_clicks.cpp), and crossing
// the centre swapped low-pass for high-pass output on the same state.
constexpr float kDjFadeStep = 0.25f;

// Glue compressor (KERN, 2026-12-12): COMP is one knob that moves the threshold, the ratio and
// the make-up together, a bus compressor's glue rather than a level cut. At COMP x: threshold
// -6 - 12 x dBFS, ratio 1 + 3 x (4:1 at the top), a 6 dB soft knee, and make-up of the gain
// reduction a -6 dBFS peak would get, so turning it up is denser, not quieter. The detector is
// the block's peak of the mono sum high-passed at 90 Hz (an SSL bus compressor's side-chain
// filter): the kick's sub no longer pumps the hats and pads, its click still drives the glue.
// 15 ms attack, so a hit's first milliseconds pass; 150 ms release; one gain a block, ramped.
// STRATA's: a 4:1 slope above -6 dBFS peak, no knee, no make-up, full-band detector -- the
// factory demo measured 0.4 dB quieter and 0.4 dB MORE crest with COMP at 1 than at 0.
constexpr float kCompressorThreshold = 0.5f;   // -6 dBFS: COMP's threshold at 0
constexpr float kCompressorThresholdSpanDb = 12.0f;
constexpr float kCompressorKneeDb = 6.0f;
constexpr float kCompressorMakeupRefDb = -6.0f;
constexpr float kCompressorSideChainHz = 90.0f;
constexpr float kCompressorAttackRate = 66.667f;     // 1 / 15 ms
constexpr float kCompressorReleaseRate = 6.6667f;    // 1 / 150 ms
// dB <-> log2: 20 log10(2).
constexpr float kDbPerOctave = 6.0205999f;

// Kill EQ: each band's gain moves this far to its target per block (64 frames), so a kill is
// -6 dB after 1.3 ms, -40 dB after 9 ms and gone after 13 ms -- quick enough to land on the one,
// smooth enough not to click on a full-scale kick. The stage fades in and out over four blocks
// (5.3 ms), and a gain this close to its target is taken as there.
constexpr float kKillEqGlide = 0.5f;
constexpr float kKillEqFadeStep = 0.25f;
constexpr float kKillEqSnap = 0.0001f;
constexpr float kButterworthK = 1.41421356f;   // 1 / Q for Q = 0.7071

static_assert(Mixer::kKillEqStates == KMACH_KILL_EQ_STATES,
              "the kill EQ's state size and its loop's have diverged");
static_assert(sizeof(enaga::dsp::SvfCoefficients) == 4 * sizeof(float),
              "kmach_kill_eq reads SvfCoefficients as a1 a2 a3 k");

float largest(float a, float b) { return a > b ? a : b; }

}  // namespace

bool Mixer::init(float sample_rate) {
    rate_ = sample_rate;
    for (int t = 0; t < kTracks; t++) track_gain_[t] = track_gain_now_[t] = 1.0f;   // LV38: THRU

    // Reserve all lines before the mixer can reach the audio thread.
    if (!delay_.init(kMaxDelaySeconds, sample_rate)) return false;
    // Two delay times: with ping-pong the echoes swap sides each pass and repeat every second.
    if (!freeze_.init(sample_rate, 2.0f * kMaxDelaySeconds)) return false;
    reverb_buffer_.reset(new (std::nothrow) float[enaga_reverb_memory(sample_rate)]());
    if (!reverb_buffer_) return false;
    enaga_reverb_init(&reverb_.state_, reverb_buffer_.get(), sample_rate);
    // The ambient modes' own lines (dsp/ambient.hpp): 4.4 MiB for 12 s of stereo, 0.55 MiB of hall.
    if (!long_delay_.init(sample_rate)) return false;
    if (!hall_.init(sample_rate)) return false;
    // The chorus's two lines: about 17 ms each, 2 x 1024 floats.
    if (!chorus_.init(sample_rate)) return false;

    duck_.init(sample_rate);
    // Allocate the effect pool before the audio callback can take a slot.
    if (!fx_pool_.init(sample_rate)) return false;
    for (int t = 0; t < kTracks; t++) {
        chains_[t].init(sample_rate);
        chains_[t].set_inserts(inserts_[t]);
        if (!chains_[t].allocate_width()) return false;   // WID on a mono track: 12 ms of line each
        // KERN: no SLAP line (0.66 s x 64 tracks); a chain without one ignores ChainMix::slap.
    }
    input_chain_.init(sample_rate);

    reverb_high_pass_.reset();
    dj_l_a_.reset();
    dj_l_b_.reset();
    dj_r_a_.reset();
    dj_r_b_.reset();
    dj_wet_ = 0.0f;
    for (int i = 0; i < kKillEqStates; i++) {
        eq_state_l_[i] = 0.0f;
        eq_state_r_[i] = 0.0f;
    }
    for (int b = 0; b < kKillBands; b++) {
        eq_target_[b] = 1.0f;
        eq_gain_[b] = 1.0f;
    }
    eq_wet_ = 0.0f;
    eq_low_split_ = ed::SvfCoefficients::from_g(ed::tan_pi(kKillLowHz * ed::reciprocal(sample_rate)),
                                                kButterworthK);
    eq_high_split_ = ed::SvfCoefficients::from_g(
        ed::tan_pi(kKillHighHz * ed::reciprocal(sample_rate)), kButterworthK);
    compressor_gain_ = 1.0f;
    master_gain_ = 1.0f;
    delay_tail_ = 0;
    reverb_tail_ = 0;
    long_tail_ = 0;
    hall_tail_ = 0;
    chorus_tail_ = 0;
    panic_ = Panic::off;
    master_in_ = kPanicFadeFrames;
    dirty_ = 0;

    prepare(SendSettings{}, MasterSettings{});
    return true;
}

void Mixer::prepare(const SendSettings &sends, const MasterSettings &master_settings) {
    // Everything either call below resolves is derived purely from its struct, so a knob that
    // has not moved costs one comparison instead of a biquad design, the eight exp2 calls
    // inside Reverb::set and the rest of it.
    if (!resolved_ || !(sends == last_sends_)) {
        last_sends_ = sends;
        resolve_sends(sends);
    }
    if (!resolved_ || !(master_settings == last_master_)) {
        last_master_ = master_settings;
        resolve_master(master_settings);
    }
    resolved_ = true;
}

void Mixer::resolve_sends(const SendSettings &sends) {
    // --- send A: the delay. Seconds in, because the app owns the tempo (CLAUDE.md). ----------
    const float seconds = ed::clamp(sends.delay_seconds, 0.001f, kMaxDelaySeconds);
    const float feedback = ed::clamp(sends.delay_feedback, 0.0f, 0.95f);
    // The feedback glides in finish_block (AU-2); the first resolve takes it as it is.
    delay_fb_ = feedback;
    if (!resolved_) delay_fb_now_ = feedback;
    delay_seconds_ = seconds;
    delay_tone_ = ed::clamp(sends.delay_tone, 0.0f, 1.0f);
    delay_ping_pong_ = sends.delay_ping_pong;
    delay_.set(seconds, delay_fb_now_, delay_tone_, delay_ping_pong_);
    delay_loop_frames_ = int(seconds * rate_) * (sends.delay_ping_pong ? 2 : 1);
    delay_level_ = ed::clamp(sends.delay_level, 0.0f, 4.0f);
    delay_to_reverb_ = ed::clamp(sends.delay_to_reverb, 0.0f, 1.0f);

    // --- send A's LONG mode ---------------------------------------------------------------------
    // Resolved whichever mode is on, so a switch to it finds the settings already in place. A
    // delay with nothing sounding jumps to its new time; one that is ringing glides there.
    long_mode_ = sends.delay_long;
    const float long_seconds = ed::clamp(sends.delay_seconds * sends.delay_multiplier, 0.001f,
                                         kMaxLongDelaySeconds);
    long_delay_.set(long_seconds, feedback, sends.delay_tone, sends.delay_low_cut_hz,
                    sends.delay_wow, sends.delay_diffusion, sends.delay_ping_pong,
                    long_tail_ == 0);

    // --- send B's HALL mode ----------------------------------------------------------------------
    hall_mode_ = sends.reverb_hall;
    hall_.set(sends.reverb_decay_s, sends.reverb_damping, sends.reverb_size, sends.reverb_mod,
              sends.reverb_shimmer, hall_tail_ == 0);

    // --- send C: the chorus --------------------------------------------------------------------
    chorus_.set(ed::clamp(sends.chorus_rate_hz, kChorusRateLowHz, kChorusRateHighHz),
                ed::clamp(sends.chorus_depth, 0.0f, 1.0f));
    chorus_level_ = ed::clamp(sends.chorus_level, 0.0f, 1.0f);
    chorus_to_reverb_ = ed::clamp(sends.chorus_to_reverb, 0.0f, 1.0f);
    reverb_duck_ = ed::clamp(sends.reverb_duck, 0.0f, 1.0f);
    // RDR RLP. The makeup is 1 / sqrt(drive): a drive that only squared the level would read
    // as louder rather than dirtier, and one with full makeup would lose the rumble's growl.
    return_drive_ = ed::clamp(sends.reverb_drive, 1.0f, kReturnDriveMax);
    return_makeup_ = ed::exp2(-0.5f * ed::log2(return_drive_));
    const bool lp_was_on = return_lp_on_;
    return_lp_on_ = sends.reverb_low_pass_hz > 0.0f;
    if (return_lp_on_) {
        const float hz =
            ed::clamp(sends.reverb_low_pass_hz, kReturnLowPassLowHz, kReturnLowPassHighHz);
        return_lp_coefficients_ =
            ed::SvfCoefficients::from_g(ed::tan_pi(hz * ed::reciprocal(rate_)), kReturnLowPassK);
        if (!lp_was_on) {
            return_lp_a_.reset();
            return_lp_b_.reset();
        }
    }
    return_shaped_ = return_drive_ > 1.0f || return_lp_on_;

    // --- send B: the reverb and the high-pass on its input -----------------------------------
    reverb_.set(sends.reverb_decay_s, sends.reverb_damping);
    reverb_level_ = ed::clamp(sends.reverb_level, 0.0f, 4.0f);
    reverb_high_pass_coefficients_ = ed::BiquadCoefficients::make(
        ed::BiquadCoefficients::high_pass, ed::clamp(sends.reverb_high_pass_hz, 20.0f, 2000.0f),
        0.7071f, rate_);

    // --- how long each send keeps running after it stops being fed ---------------------------
    //
    // Long enough for the tail to fall 60 dB, and no shorter. The send stops RUNNING when this
    // runs out, which freezes the delay line and the reverb tanks with what they held; so a
    // tail cut short was audible twice -- echoes still at -18 dB stopped dead (an 8 s cap, at
    // feedback 0.95 on a 2 s delay), and the frozen buffer played back the next time the send
    // was fed. At -60 dB neither is audible.
    //
    // The delay: one pass per repeat, and -60 dB after log(0.001) / log(feedback) repeats. The
    // reverb: its decay setting is the RT60 (dsp/buses.hpp), plus a margin for the pre-delay
    // and the diffusion. Neither changes the worst case docs/BUDGET.md measures, which already
    // has both sends running; this only decides how long they keep running after the last hit.
    const float blocks_per_second = rate_ * ed::reciprocal(float(kMaxFrames));
    constexpr float kLog2Of60dB = -9.9658f;          // log2(0.001)
    const float repeats = feedback > 0.001f ? kLog2Of60dB * ed::reciprocal(ed::log2(feedback))
                                            : 0.0f;
    const float delay_tail_s = ed::clamp(seconds * (repeats + 1.0f) + 0.05f, 0.05f, kMaxTailSeconds);
    delay_tail_blocks_ = int(delay_tail_s * blocks_per_second) + 1;
    const float reverb_tail_s = ed::clamp(sends.reverb_decay_s * 1.2f + 0.2f, 0.3f, kMaxTailSeconds);
    reverb_tail_blocks_ = int(reverb_tail_s * blocks_per_second) + 1;
    // The LONG delay: the same count over its own period, plus the all-passes' smear. The HALL:
    // its lines are longer than the classic's and the shimmer re-feeds the tail, so half again.
    const float long_tail_s =
        ed::clamp(long_seconds * (repeats + 1.0f) + 0.25f, 0.3f, kMaxTailSeconds);
    long_tail_blocks_ = int(long_tail_s * blocks_per_second) + 1;
    const float hall_tail_s = ed::clamp(
        sends.reverb_decay_s * (1.3f + 0.7f * ed::clamp(sends.reverb_shimmer, 0.0f, 1.0f)) + 0.5f,
        0.5f, kMaxTailSeconds);
    hall_tail_blocks_ = int(hall_tail_s * blocks_per_second) + 1;
}

void Mixer::resolve_master(const MasterSettings &master_settings) {
    // --- master: the one-knob DJ filter ------------------------------------------------------
    const float dj = ed::clamp(master_settings.dj, -1.0f, 1.0f);
    const float swing = dj < 0.0f ? -dj : dj;
    dj_on_ = swing > kDjDeadZone;
    if (dj_on_) {
        const float amount = (swing - kDjDeadZone) * kDjSpan;
        float cutoff;
        if (dj < 0.0f) {
            dj_output_ = ed::Svf::low_pass;
            cutoff = kDjLowTopHz * ed::exp2(-kDjLowOctaves * amount);
        } else {
            dj_output_ = ed::Svf::high_pass;
            cutoff = kDjHighLowHz * ed::exp2(kDjHighOctaves * amount);
        }
        dj_coefficients_ = ed::SvfCoefficients::make(
            cutoff, kDjResonanceBase + kDjResonanceSpan * amount, rate_);
    }

    // --- master: the glue compressor ---------------------------------------------------------
    const float compressor = ed::clamp(master_settings.compressor, 0.0f, 1.0f);
    compressor_on_ = compressor > 0.0f;
    // The ratio 1 + 3 x is a slope of 1 - 1 / (1 + 3 x).
    compressor_slope_ = 1.0f - ed::reciprocal(1.0f + 3.0f * compressor);
    compressor_inv_threshold_ = ed::reciprocal(kCompressorThreshold);
    compressor_threshold_db_ = kDbPerOctave * ed::log2(kCompressorThreshold) - kCompressorThresholdSpanDb * compressor;
    {
        const float over = kCompressorMakeupRefDb - compressor_threshold_db_;
        compressor_makeup_ = compressor_on_ && over > 0.0f
                                 ? ed::exp2(compressor_slope_ * over * (1.0f / kDbPerOctave)) : 1.0f;
    }
    compressor_sc_coefficients_ = ed::SvfCoefficients::from_g(
        ed::tan_pi(kCompressorSideChainHz * ed::reciprocal(rate_)), kButterworthK);
    const float block_s = float(kMaxFrames) * ed::reciprocal(rate_);
    compressor_attack_ = 1.0f - ed::exp(-block_s * kCompressorAttackRate);
    compressor_release_ = 1.0f - ed::exp(-block_s * kCompressorReleaseRate);
    if (!compressor_on_) compressor_gain_ = 1.0f;

    // --- master: the soft limiter and the output level ---------------------------------------
    // The threshold is what moves; the ceiling is always +-1, because the excess above the
    // threshold goes through enaga_soft_clip, which saturates at exactly 1.
    limit_threshold_ = ed::clamp(master_settings.limit, 0.1f, 0.98f);
    limit_headroom_ = 1.0f - limit_threshold_;
    limit_inv_headroom_ = ed::reciprocal(limit_headroom_);
    out_level_ = ed::clamp(master_settings.level, 0.0f, 1.0f);
    push_ = ed::clamp(master_settings.push, 1.0f, 4.0f);

    // --- the drum bus: on while any of its three is up -----------------------------------------
    const float drum_drive = ed::clamp(master_settings.drum_drive, 0.0f, 1.0f);
    const float drum_boom = ed::clamp(master_settings.drum_boom, 0.0f, 1.0f);
    const float drum_glue = ed::clamp(master_settings.drum_glue, 0.0f, 1.0f);
    const float drum_low = ed::clamp(master_settings.drum_low, 0.0f, 1.0f);
    const bool drum_was_on = drum_on_;
    drum_drive_on_ = drum_drive > 0.0f;
    drum_boom_on_ = drum_boom > 0.0f;
    drum_glue_on_ = drum_glue > 0.0f;
    drum_low_on_ = drum_low > 0.0f;
    drum_on_ = drum_drive_on_ || drum_boom_on_ || drum_glue_on_ || drum_low_on_;
    // OTT: the lift's exponent, 0 to 1 (the band pulled all the way to the target at the top).
    drum_low_amount_ = drum_low;
    drum_low_rise_ = 1.0f - ed::exp(-block_s * ed::reciprocal(kDrumLowRiseS));
    drum_low_fall_ = 1.0f - ed::exp(-block_s * ed::reciprocal(kDrumLowFallS));
    drum_low_detect_ = 1.0f - ed::exp(-block_s * ed::reciprocal(kDrumLowDetectS));
    drum_low_coefficients_ = ed::SvfCoefficients::from_g(
        ed::tan_pi(kDrumLowHz * ed::reciprocal(rate_)), kReturnLowPassK);
    // DRV: up to +12 dB into the asymmetric clip, half of it in dB taken back after.
    drum_drive_pos_ = ed::exp2(kDrumDriveOctaves * drum_drive);
    drum_drive_neg_ = drum_drive_pos_ * kDrumAsymmetry;
    drum_makeup_ = ed::exp2(-0.5f * kDrumDriveOctaves * drum_drive);
    drum_boom_ = kDrumBoomGain * drum_boom * drum_boom;
    drum_glue_slope_ = kDrumGlueSlopeMax * drum_glue;
    drum_glue_attack_ = 1.0f - ed::exp(-block_s * ed::reciprocal(kDrumGlueAttackS));
    drum_glue_release_ = 1.0f - ed::exp(-block_s * ed::reciprocal(kDrumGlueReleaseS));
    drum_hp_coefficients_ = ed::SvfCoefficients::from_g(
        ed::tan_pi(kDrumHighPassHz * ed::reciprocal(rate_)), kReturnLowPassK);
    if (drum_on_ && !drum_was_on) {
        // From silence, not from whatever the last use left behind.
        for (int i = 0; i < 4; i++) drum_dc_l_[i] = drum_dc_r_[i] = 0.0f;
        drum_boom_svf_.reset();
        drum_hp_l_.reset();
        drum_hp_r_.reset();
        drum_glue_gain_ = 1.0f;
        drum_gain_ = drum_makeup_;
        drum_low_gain_ = 1.0f;
        drum_low_state_[0] = drum_low_state_[1] = 0.0f;
        drum_low_env_ = 0.0f;
    }
    if (!drum_low_on_) drum_low_gain_ = 1.0f;
    if (!drum_glue_on_) drum_glue_gain_ = 1.0f;

    // --- master: CLP and MNO, each bypassed outright at 0 ------------------------------------
    clip_drive_ = ed::clamp(master_settings.clip, 1.0f, 4.0f);
    clip_inv_drive_ = ed::reciprocal(clip_drive_);
    const bool clip_was_on = clip_on_;
    clip_on_ = clip_drive_ > 1.0f;
    if (clip_on_ && !clip_was_on) clip_prev_[0] = clip_prev_[1] = 0.0f;
    // --- master: WRM and the subsonic filter (KERN) --------------------------------------------
    const float warmth = ed::clamp(master_settings.warmth, 0.0f, 1.0f);
    warm_on_ = warmth > 0.0f;
    if (warm_on_) {   // off, the stage fades out on the curve it had (master())
        warm_drive_ = kWarmInput * ed::exp2(kWarmOctaves * warmth);
        warm_bias_ = kWarmBias * warmth;
        // Unity small-signal gain: 1 / (drive * f'(bias)), f'(u) = 1 - (4/9) u^2.
        warm_out_ = ed::reciprocal(warm_drive_ * (1.0f - (4.0f / 9.0f) * warm_bias_ * warm_bias_));
    }
    warm_dc_r_ = 1.0f - 2.0f * 3.14159265f * kWarmDcHz * ed::reciprocal(rate_);
    subsonic_coefficients_ = ed::SvfCoefficients::from_g(
        ed::tan_pi(kSubsonicHz * ed::reciprocal(rate_)), kReturnLowPassK);

    const bool mono_was_on = mono_low_on_;
    mono_low_on_ = master_settings.mono_low_hz > 0.0f;
    if (mono_low_on_) {
        const float hz = ed::clamp(master_settings.mono_low_hz, kMonoLowLowHz, kMonoLowHighHz);
        mono_low_coefficients_ =
            ed::SvfCoefficients::from_g(ed::tan_pi(hz * ed::reciprocal(rate_)), kReturnLowPassK);
        if (!mono_was_on) {
            for (float &state : mono_low_state_) state = 0.0f;
        }
    }

    // --- master: the kill EQ's targets, with the switches over the knobs ----------------------
    const float knobs[kKillBands] = {master_settings.eq_low, master_settings.eq_mid,
                                     master_settings.eq_high};
    for (int b = 0; b < kKillBands; b++) {
        const bool killed = (master_settings.kills >> b & 1u) != 0;
        eq_target_[b] = killed ? 0.0f : ed::clamp(knobs[b], 0.0f, 2.0f);
    }
}

void Mixer::begin_block(int frames) {
    frames_ = frames < 0 ? 0 : (frames > kMaxFrames ? kMaxFrames : frames);
    if (frames_ == 0) return;
    for (float &p : group_peak_) p = 0.0f;
    enaga_clear(mix_l_, frames_);
    enaga_clear(mix_r_, frames_);
    enaga_clear(send_a_, frames_);
    enaga_clear(send_b_, frames_);
    enaga_clear(send_c_, frames_);
    enaga_clear(send_d_, frames_);
    if (drum_on_) {
        enaga_clear(drum_l_, frames_);
        enaga_clear(drum_r_, frames_);
    }
    // FX11: the buses are cleared (and run) while a track is grouped, one block after, and while an
    // insert on one still rings.
    group_run_ = group_any_ || group_prev_any_;
    for (const auto &g : group_fx_)
        for (const FxUnit &u : g) group_run_ = group_run_ || u.running();
    group_prev_any_ = group_any_;
    if (group_run_) {
        for (int g = 0; g < kGroups; g++) {
            enaga_clear(group_l_[g], frames_);
            enaga_clear(group_r_[g], frames_);
        }
    }
    routed_prev_ = routed_;
    routed_ = 0;
    if (stems_) std::memset(stems_, 0, sizeof(float) * std::size_t(kTracks) * 2u * std::size_t(kMaxFrames));
    // One duck envelope for the whole mixer; false means idle, and then no chain touches it.
    if (cue_tracks_ != 0) {
        enaga_clear(cue_l_, frames_);
        enaga_clear(cue_r_, frames_);
    }
    duck_active_ = duck_.render(duck_curve_, frames_);
    fx_pool_.set_sidechain(duck_active_ ? duck_curve_ : nullptr);   // COMP's SC (FX3)
}

void Mixer::add_track(int track, float *mono) { add_track_tapped(track, mono, nullptr); }

void Mixer::add_track_tapped(int track, float *mono, float *tap, float *tap_r) {
    add_any(track, mono, nullptr, tap, tap_r);
}

void Mixer::add_pair(int track, float *left, float *right, float *tap, float *tap_r) {
    add_any(track, left, right, tap, tap_r);
}

void Mixer::add_any(int track, float *mono, float *right, float *tap, float *tap_r, bool tail) {
    if (track < 0 || track >= kTracks || frames_ <= 0) return;
    process_track(track, mono, right, tap, tap_r, tail, serial_out_, serial_lane_);
    accumulate_track(track, serial_out_);
}

// The first half (any thread): the track's chain into `o`, then what acts on the chain's output
// alone: the project change's fade, the crossfader's gain, the stem copy, the finite check.
void Mixer::process_track(int track, float *mono, float *right, float *tap, float *tap_r, bool tail,
                          TrackOut &o, MixLane &lane, bool pre_bounced, const ChainBounceBlend* blend,
                          const float* pad_send, float pad_gain) {
    InsertChain &insert = chains_[track];
    const int n = frames_;
    ChainOut out;
    o.live = 0;
    o.cued = false;
    o.reset = false;
    enaga_clear(o.l, n);
    enaga_clear(o.r, n);
    out.dry_l = o.l;
    out.dry_r = o.r;
    o.peak = 0.0f;
    // Only a send with a gain (or still gliding to zero) is fed, and only those planes are cleared and
    // added: a track with no send costs nothing for them.
    float *dst[4] = {};
    for (int k = 0; k < 4; k++) {
        if (!insert.send_live(k)) continue;
        o.live = uint8_t(o.live | 1u << k);
        enaga_clear(o.send[k], n);
        dst[k] = o.send[k];
    }
    out.send_a = dst[0];
    out.send_b = dst[1];
    out.send_c = dst[2];
    out.send_d = dst[3];
    out.duck = duck_active_ ? duck_curve_ : nullptr;
    out.tap = tap;
    out.tap_r = tap_r;
    out.bounce_blend = blend;
    // An insert is stereo (25-effects.md §2): a mono track's block goes through as a pair while one
    // runs, the right side a copy of the left.
    if (right == nullptr && !tail && !pre_bounced && (insert.inserts_running() || (blend && blend->right))) {
        std::memcpy(lane.pair_r, mono, sizeof(float) * std::size_t(n));
        right = lane.pair_r;
    }
    if (pre_bounced) insert.process_bounce(mono, right, n, out);
    else if (tail) insert.process_tail(mono, n, out);
    else if (right != nullptr) insert.process_pair(mono, right, n, out);
    else insert.process(mono, n, out);

    // Independent mono pad send before inserts, with track level, mute,
    // project fade and crossfader. The owning render lane writes only to o.
    if (pad_send && pad_gain > 0.f) {
        if (!(o.live & 2)) enaga_clear(o.send[1], n);
        enaga_mix(o.send[1], pad_send, n, pad_gain);
        o.live |= 2;
    }
    if (bad_) {   // AU-1b: the chain's output checked
        bool finite = block_finite(o.l, n) && block_finite(o.r, n);
        for (int k = 0; k < 4; k++)
            if (o.live >> k & 1u) finite = finite && block_finite(o.send[k], n);
        if (!finite || !insert.lines_finite()) {   // the block, or an echo still in its lines
            insert.clear_all();
            enaga_clear(o.l, n);
            enaga_clear(o.r, n);
            o.live = 0;
            o.reset = true;
            return;
        }
    }
    // LV29: a project change's fade, from fade_from_ on the first frame to fade_to_ on the last.
    if (fade_on_) {
        const float step = n > 1 ? (fade_to_ - fade_from_) / float(n - 1) : 0.0f;
        scale_ramp(o, n, fade_from_, step);
    }
    o.peak = kmach_master_peak(o.l, o.r, n);   // LV42: the clip indicator's track peak
    if (stems_ != nullptr) {   // a stem is the chain's output, before the crossfader's gain (as before the fader)
        float *s = stems_ + std::size_t(track) * 2u * std::size_t(kMaxFrames);
        std::memcpy(s, o.l, sizeof(float) * std::size_t(n));
        std::memcpy(s + kMaxFrames, o.r, sizeof(float) * std::size_t(n));
    }
    // LV38: the crossfader's gain, a ramp from where the last block left it. AU9: the cue pair hears the
    // track as the chain made it, whatever the crossfader does.
    const float gain_from = track_gain_now_[track], gain_to = track_gain_[track];
    track_gain_now_[track] = gain_to;
    if ((cue_tracks_ >> track & 1u) != 0) {
        o.cued = true;
        std::memcpy(o.cue_l, o.l, sizeof(float) * std::size_t(n));
        std::memcpy(o.cue_r, o.r, sizeof(float) * std::size_t(n));
    }
    if (gain_from != 1.0f || gain_to != 1.0f) {
        const float step = n > 1 ? (gain_to - gain_from) / float(n - 1) : 0.0f;
        scale_ramp(o, n, gain_from, step);
    }
}

// Every plane of `o` times a gain that starts at `from` and moves `step` a frame.
void Mixer::scale_ramp(TrackOut &o, int n, float from, float step) {
    for (int i = 0; i < n; i++) {
        const float g = from + step * float(i);
        o.l[i] *= g;
        o.r[i] *= g;
    }
    for (int k = 0; k < 4; k++) {
        if ((o.live >> k & 1u) == 0) continue;
        for (int i = 0; i < n; i++) o.send[k][i] *= from + step * float(i);
    }
}

// The second half (the audio thread, tracks in order): the tails the sends feed, the cue, then the
// dry sound to the mix, a group bus or the drum bus, and the sends.
void Mixer::accumulate_track(int track, TrackOut &o) {
    if (track < 0 || track >= kTracks || frames_ <= 0) return;
    InsertChain &insert = chains_[track];
    const int n = frames_;
    // A non-zero send gain on a track the app is bothering to render is what "the send is being
    // fed" means here: it costs nothing to test, and the alternative (scanning the bus for a
    // non-zero sample) costs a pass over every block.
    // Only the mode that is on is fed; the other rings out what it holds.
    // A return with a slot (FX2) is fed through its bus: the stock effect is not kept running.
    if (insert.send_a_gain() > 0.0f && !custom_[0]) {
        if (long_mode_) long_tail_ = long_tail_blocks_;
        else delay_tail_ = delay_tail_blocks_;
    }
    if ((o.live & 2) || insert.send_b_gain() > 0.0f) keep_b();
    if (insert.send_c_gain() > 0.0f && !custom_[2]) chorus_tail_ = kChorusTailBlocks;
    if (o.reset) note_reset("chain", track);
    if (o.cued) {
        enaga_add(cue_l_, o.cue_l, n);
        enaga_add(cue_r_, o.cue_r, n);
    }
    for (int k = 0; k < 4; k++) {
        if ((o.live >> k & 1u) == 0) continue;
        float *const bus = k == 0 ? send_a_ : k == 1 ? send_b_ : k == 2 ? send_c_ : send_d_;
        enaga_add(bus, o.send[k], n);
    }
    // FX11: a grouped track's dry sound goes to its group's bus (and not the drum bus).
    const int grp = group_of_[track];
    const int was = (routed_prev_ >> track & 1u) != 0 ? grp_prev_[track] : grp;
    routed_ |= 1ull << track;
    grp_prev_[track] = uint8_t(grp);
    if (grp != was) {
        // A change of group: the track is cross-faded from the old destination (the mix, or a bus) to
        // the new one over this block. The drum bus's own glide takes over from the mix.
        float *const old_l = was > 0 ? group_l_[was - 1] : mix_l_, *const old_r = was > 0 ? group_r_[was - 1] : mix_r_;
        float *const new_l = grp > 0 ? group_l_[grp - 1] : mix_l_, *const new_r = grp > 0 ? group_r_[grp - 1] : mix_r_;
        const float step = inv_frames_for(n);
        for (int i = 0; i < n; i++) {
            const float g = float(i + 1) * step;
            new_l[i] += g * o.l[i];
            new_r[i] += g * o.r[i];
            old_l[i] += (1.0f - g) * o.l[i];
            old_r[i] += (1.0f - g) * o.r[i];
        }
        return;
    }
    if (grp > 0) {
        route_now_[track] = 0.0f;
        enaga_add(group_l_[grp - 1], o.l, n);
        enaga_add(group_r_[grp - 1], o.r, n);
        return;
    }
    // A drum track's dry sound goes to the drum bus while it is on; its sends stay its own.
    const bool to_bus = drum_on_ && (drum_tracks_ >> track & 1u) != 0;
    const float want = to_bus ? 1.0f : 0.0f;
    float &now = route_now_[track];
    // Nothing to move when the bus is off or the track was silent (not added) last block.
    if (!drum_on_ || (routed_prev_ >> track & 1u) == 0) now = want;
    if (now == want) {
        enaga_add(to_bus ? drum_l_ : mix_l_, o.l, n);
        enaga_add(to_bus ? drum_r_ : mix_r_, o.r, n);
        return;
    }
    // The share moves a quarter of the way a block (about 6 ms), ramped within the block.
    float next = now + 0.25f * (want - now);
    if (ed::abs(want - next) < 1e-3f) next = want;
    const float step = (next - now) * inv_frames_for(n);
    float g = now;
    for (int i = 0; i < n; i++) {
        g += step;
        drum_l_[i] += g * o.l[i];
        drum_r_[i] += g * o.r[i];
        mix_l_[i] += (1.0f - g) * o.l[i];
        mix_r_[i] += (1.0f - g) * o.r[i];
    }
    now = next;
}

void Mixer::add_tail(int track, float *silence) { add_any(track, silence, nullptr, nullptr, nullptr, true); }

void Mixer::add_input(const float *interleaved, int frames) {
    if (interleaved == nullptr || frames_ <= 0) return;
    const int n = frames < frames_ ? frames : frames_;
    // The codec's block is interleaved, the chain works on planes: one pass splits it into the
    // two scratch blocks, which the chain then consumes like a stereo track's pair.
    for (int i = 0; i < n; i++) {
        const float l = interleaved[2 * i], r = interleaved[2 * i + 1];
        scratch_[i] = std::isfinite(l) ? std::clamp(l, -1.0f, 1.0f) : 0.0f;
        scratch_r_[i] = std::isfinite(r) ? std::clamp(r, -1.0f, 1.0f) : 0.0f;
    }
    for (int i = n; i < frames_; i++) {
        scratch_[i] = 0.0f;
        scratch_r_[i] = 0.0f;
    }
    // The line input's strip is not a track: no group, drum bus, cue, crossfader, fade or stem, and it
    // goes straight into the mix, so it takes the same chain halves without them.
    InsertChain &insert = input_chain_;
    if (insert.send_a_gain() > 0.0f && !custom_[0]) {
        if (long_mode_) long_tail_ = long_tail_blocks_;
        else delay_tail_ = delay_tail_blocks_;
    }
    if (insert.send_b_gain() > 0.0f) keep_b();
    if (insert.send_c_gain() > 0.0f && !custom_[2]) chorus_tail_ = kChorusTailBlocks;
    ChainOut out;
    out.dry_l = mix_l_;
    out.dry_r = mix_r_;
    out.send_a = send_a_;
    out.send_b = send_b_;
    out.send_c = send_c_;
    out.send_d = send_d_;
    out.duck = duck_active_ ? duck_curve_ : nullptr;
    if (bad_) {   // AU-1b: the chain's output set aside, checked, then added
        for (auto &d : diag_) enaga_clear(d, frames_);
        out.dry_l = diag_[0];
        out.dry_r = diag_[1];
        out.send_a = diag_[2];
        out.send_b = diag_[3];
        out.send_c = diag_[4];
        out.send_d = diag_[5];
    }
    if (ring_meter_) {
        ring_input_ = true;
        std::copy_n(mix_l_, frames_, ring_l_);
        std::copy_n(mix_r_, frames_, ring_r_);
    }
    insert.process_pair(scratch_, scratch_r_, frames_, out);
    if (!bad_) return;
    bool finite = true;
    for (auto &d : diag_) finite = finite && block_finite(d, frames_);
    if (!finite || !insert.lines_finite()) {   // the block, or an echo still in its lines
        insert.clear_all();
        note_reset("chain");
        return;
    }
    enaga_add(mix_l_, diag_[0], frames_);
    enaga_add(mix_r_, diag_[1], frames_);
    enaga_add(send_a_, diag_[2], frames_);
    enaga_add(send_b_, diag_[3], frames_);
    enaga_add(send_c_, diag_[4], frames_);
    enaga_add(send_d_, diag_[5], frames_);
}

void Mixer::note_reset(const char *what, int track) {
    if (resets_++ > 0) return;   // the first one names it
    if (track >= 0) std::snprintf(reset_what_, sizeof reset_what_, "T%d %s", track + 1, what);
    else std::snprintf(reset_what_, sizeof reset_what_, "%s", what);
}

// `lines_finite`: the stage's delay lines hold no NaN still to come out (a delay's echo of the
// bad block is a delay time away; without this the stage passed and broke again later).
bool Mixer::stage_ok(const char *what, void (Mixer::*heal)(), bool lines_finite) {
    const int n = frames_;
    if (lines_finite && block_finite(mix_l_, n) && block_finite(mix_r_, n) && block_finite(send_a_, n) &&
        block_finite(send_b_, n) && block_finite(send_c_, n))
        return true;
    (this->*heal)();
    note_reset(what);
    enaga_clear(mix_l_, n);
    enaga_clear(mix_r_, n);
    enaga_clear(send_a_, n);
    enaga_clear(send_b_, n);
    enaga_clear(send_c_, n);
    return false;
}

void Mixer::heal_drum_bus() {
    drum_hp_l_.reset();
    drum_hp_r_.reset();
    drum_boom_svf_.reset();
    for (float &d : drum_dc_l_) d = 0.0f;
    for (float &d : drum_dc_r_) d = 0.0f;
    drum_boom_ = 0.0f;
    drum_low_env_ = 0.0f;
    drum_low_state_[0] = drum_low_state_[1] = 0.0f;
    fix(drum_low_gain_, 1.0f);
    fix(drum_glue_gain_, 1.0f);
    fix(drum_gain_, 1.0f);
}

void Mixer::heal_delay() {
    clear_line(delay_.state_.left);
    clear_line(delay_.state_.right);
    delay_.state_.damp_l = {};
    delay_.state_.damp_r = {};
    fix(delay_.state_.current, delay_.state_.target);
    fix(delay_fb_now_, delay_fb_);
    fix(throw_now_, 0.0f);
    freeze_.clear_ring();
}

void Mixer::heal_long_delay() { long_delay_.clear(); }

void Mixer::heal_chorus() {
    clear_line(chorus_.state_.left);
    clear_line(chorus_.state_.right);
}

void Mixer::heal_reverb() {
    for (auto &l : reverb_.state_.lines) clear_line(l);
    for (auto &l : reverb_.state_.diffusers) clear_line(l);
    for (auto &d : reverb_.state_.damp) d = {};
    hall_.clear();
    reverb_high_pass_.reset();
    return_lp_a_.reset();
    return_lp_b_.reset();
}

void Mixer::heal_master() {
    if (bad_)   // a NaN (AU-1b), not the panic: a master slot with a broken line is cleared whole
        for (FxUnit &u : master_fx_)
            if (!u.finite()) u.heal();
    dj_l_a_.reset();
    dj_l_b_.reset();
    dj_r_a_.reset();
    dj_r_b_.reset();
    compressor_sc_.reset();
    subsonic_l_.reset();
    subsonic_r_.reset();
    for (float &s : eq_state_l_) s = 0.0f;
    for (float &s : eq_state_r_) s = 0.0f;
    for (int b = 0; b < kKillBands; b++) fix(eq_gain_[b], eq_target_[b]);
    for (float &s : warm_state_) s = 0.0f;
    for (float &s : mono_low_state_) s = 0.0f;
    clip_prev_[0] = clip_prev_[1] = 0.0f;
    fix(compressor_gain_, 1.0f);
    fix(master_gain_, 1.0f);
    fix(static_gain_, 1.0f);
    fix(dj_wet_, 0.0f);
    fix(eq_wet_, 0.0f);
    fix(warm_wet_, 0.0f);
    fix(warm_drive_now_, warm_drive_);
    fix(warm_bias_now_, warm_bias_);
    fix(warm_out_now_, warm_out_);
    fix(peak_, 0.0f);
}


// The classic delay, its feedback gliding to delay_fb_ (review AU-2): XY Y and the perf FX push
// the feedback, and a step in it was recorded by the delay and clicked again in every echo. The
// delay holds its feedback for a 16-frame chunk, so while it moves the block runs in chunks of 16,
// 0.8 % of the gap a chunk (tau about 90 ms).
void Mixer::delay_process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n, float mix) {
    if (delay_fb_now_ == delay_fb_) {
        delay_.process(in_l, in_r, out_l, out_r, n, mix);
        return;
    }
    constexpr int kChunk = 16;
    for (int at = 0; at < n; at += kChunk) {
        const int m = n - at < kChunk ? n - at : kChunk;
        delay_fb_now_ += 0.008f * (delay_fb_ - delay_fb_now_);
        if (ed::abs(delay_fb_ - delay_fb_now_) < 1e-4f) delay_fb_now_ = delay_fb_;
        delay_.set(delay_seconds_, delay_fb_now_, delay_tone_, delay_ping_pong_);
        delay_.process(in_l + at, in_r + at, out_l + at, out_r + at, m, mix);
    }
}

void Mixer::finish_block(float *out, int frames) {
    const int n = frames_;

    // Isolate only the dry monitor contribution, before drum and group sums.
    if (ring_meter_ && ring_input_) {
        for (int i = 0; i < n; ++i) {
            ring_l_[i] = mix_l_[i] - ring_l_[i];
            ring_r_[i] = mix_r_[i] - ring_r_[i];
        }
    }
    const auto measure_ring = [&] {
        ring_peak_ = 0.f;
        for (int i = 0; i < n; ++i) {
            const float l = mix_l_[i] - (ring_input_ ? ring_l_[i] : 0.f);
            const float r = mix_r_[i] - (ring_input_ ? ring_r_[i] : 0.f);
            ring_peak_ = std::max(ring_peak_, std::max(std::abs(l), std::abs(r)));
        }
    };

    // AU-1b: the chains were checked one by one (process_track), so the buses start clean; each
    // stage below is checked in turn while diagnosing.
    const bool diag = bad_ && n > 0;

    // The panic: while the lines are cleared, no send runs (their feeds this block are dropped).
    if (panic_ == Panic::clearing) panic_clear_step();
    const bool muted = panic_ == Panic::clearing;
    if (muted) delay_tail_ = reverb_tail_ = long_tail_ = hall_tail_ = chorus_tail_ = 0;

    // --- the group buses (FX11): inserts on each sum, the fader, into the mix ----------------------
    if (group_run_ && n > 0) groups_bus(n);
    if (diag) stage_ok("group bus", &Mixer::heal_groups);

    // --- the drum bus, into the mix before the returns join it -------------------------------
    if (drum_on_ && n > 0) drum_bus(n);
    if (diag) stage_ok("drum bus", &Mixer::heal_drum_bus);

    // Shared returns cannot be separated from an active input send. In that case
    // meter after groups and drums, and let the wet tails carry over the handoff.
    if (ring_meter_ && ring_shared_) measure_ring();

    // FX2 (25-effects.md): RETURN A-C are slots. OFF is STOCK, the mixer's own effects below, set
    // from MASTER as before; any other type takes the bus instead, and the stock effect, fed
    // silence, rings out what it holds. FEED (a return's wet into the next one's bus) and the
    // slots cost nothing while unset, so a project without them renders as it did.
    if (listen_return_ == 0) listen_.before(mix_l_, mix_r_, n);
    const bool custom_a = custom_[0], custom_b = custom_[1];
    const float feed_a = feed_[0], feed_b = feed_[1], feed_c = feed_[2];

    // --- KERN: the XY pad's throw, the dry mix into send A ---------------------------------------
    // A performance move: the whole mix echoes while the pad is held. Mono, as every send is.
    // The throw ramps to its target (0.1 of the gap a block, tau 14 ms; faster still clicks) instead of
    // stepping when the pad lands or lifts (AU-2).
    if ((throw_ > 0.0f || throw_now_ > 0.0f) && n > 0 && (!long_mode_ || custom_a) && !muted) {
        float next = throw_now_ + 0.1f * (throw_ - throw_now_);
        if (ed::abs(throw_ - next) < 1e-4f) next = throw_;
        const float step = (next - throw_now_) * inv_frames_for(n);
        float g = throw_now_;
        for (int i = 0; i < n; i++) {
            g += step;
            send_a_[i] += g * 0.5f * (mix_l_[i] + mix_r_[i]);
        }
        throw_now_ = next;
        if (!custom_a) delay_tail_ = delay_tail_blocks_;
    } else if (long_mode_ && !custom_a) {
        throw_now_ = 0.0f;
    }

    // The panic's fade: the mix as it is before any return joins it, to fade the returns against.
    const bool fading = panic_ == Panic::fading && n > 0;
    if (fading) {
        std::memcpy(panic_dry_l_, mix_l_, sizeof(float) * std::size_t(n));
        std::memcpy(panic_dry_r_, mix_r_, sizeof(float) * std::size_t(n));
    }

    // A stock return bypassed: its feed stops and what it holds rings out, as a slot's does.
    if (stock_cut_[0] && n > 0) enaga_clear(send_a_, n);

    // --- send A: the delay -------------------------------------------------------------------
    // A freeze keeps the delay running whatever its tail says, and while held cuts its feed.
    const bool freezing = freeze_.active() && !muted && !custom_a;
    if (freezing) delay_tail_ = delay_tail_ > 1 ? delay_tail_ : 1;
    // What the delay sends on into B: its own "to reverb" and FEED A.
    const float a_to_b = delay_to_reverb_ + feed_a;
    if (n > 0 && delay_tail_ > 0) {
        delay_tail_--;
        dirty_ |= kDirtyDelay;
        // In LONG mode (or with a slot on A) the classic delay only rings out: its feed is
        // silence, and the bus is left alone for the long delay or the slot below.
        const bool fed = !long_mode_ && !custom_a;
        const float *feed = fed ? send_a_ : kSilence;
        if (!fed) {
            enaga_clear(send_a_right_, n);
        } else {
            if (freeze_.held()) enaga_clear(send_a_, n);
            // The send bus is mono and the delay's two inputs must not alias, so the feed is
            // copied once per block: 64 floats against the delay's own cost is nothing.
            for (int i = 0; i < n; i++) send_a_right_[i] = send_a_[i];
        }
        if (a_to_b > 0.0f || freezing) {
            // The wet signal on its own: the reverb wants it, or the freeze records or replaces it.
            enaga_clear(wet_l_, n);
            enaga_clear(wet_r_, n);
            delay_process(feed, send_a_right_, wet_l_, wet_r_, n, 1.0f);
            if (freezing) freeze_.process(wet_l_, wet_r_, n);
            enaga_mix(mix_l_, wet_l_, n, delay_level_);
            enaga_mix(mix_r_, wet_r_, n, delay_level_);
            if (a_to_b > 0.0f) {
                const float into_reverb = a_to_b * 0.5f;
                enaga_mix(send_b_, wet_l_, n, into_reverb);
                enaga_mix(send_b_, wet_r_, n, into_reverb);
                keep_b();   // the delay is feeding it: keep it running
            }
        } else {
            // Nothing needs the wet signal on its own, so the delay writes straight into the mix.
            delay_process(feed, send_a_right_, mix_l_, mix_r_, n, delay_level_);
        }
    }

    if (diag)
        stage_ok("delay", &Mixer::heal_delay,
                 line_finite(delay_.state_.left) && line_finite(delay_.state_.right) && freeze_.ring_finite());

    // --- send A's LONG mode -------------------------------------------------------------------
    // Held, it keeps running whatever its tail says: the loop is the sound.
    if (long_delay_.held() && !muted) long_tail_ = long_tail_ > long_tail_blocks_ ? long_tail_ : long_tail_blocks_;
    if (n > 0 && long_tail_ > 0) {
        long_tail_--;
        dirty_ |= kDirtyLong;
        const float *feed = long_mode_ && !custom_a ? send_a_ : kSilence;
        if (a_to_b > 0.0f) {
            enaga_clear(wet_l_, n);
            enaga_clear(wet_r_, n);
            long_delay_.process(feed, wet_l_, wet_r_, n, 1.0f);
            enaga_mix(mix_l_, wet_l_, n, delay_level_);
            enaga_mix(mix_r_, wet_r_, n, delay_level_);
            const float into_reverb = a_to_b * 0.5f;
            enaga_mix(send_b_, wet_l_, n, into_reverb);
            enaga_mix(send_b_, wet_r_, n, into_reverb);
            keep_b();
        } else {
            long_delay_.process(feed, mix_l_, mix_r_, n, delay_level_);
        }
    }

    if (diag) stage_ok("long delay", &Mixer::heal_long_delay, long_delay_.finite());

    // --- RETURN A's slot ----------------------------------------------------------------------
    if (n > 0 && !muted) slot_return(0, send_a_, send_b_, feed_a, n);
    if (diag) stage_ok("return A", &Mixer::heal_returns, returns_[0].finite());

    if (listen_return_ == 0) listen_.after(mix_l_, mix_r_, n);
    // C runs before B (its "to reverb" feeds B), unless FEED B sends B into C.
    const bool b_first = feed_b > 0.0f;
    if (!b_first) return_c(n, muted, diag, feed_c);
    if (listen_return_ == 1) listen_.before(mix_l_, mix_r_, n);

    // --- send B: the reverb, high-passed first ------------------------------------------------
    if (stock_cut_[1] && n > 0) enaga_clear(send_b_, n);
    // The high-pass runs once for whichever mode is fed; a mode ringing out unfed takes silence.
    const bool fed_b = !custom_b && (hall_mode_ ? hall_tail_ > 0 : reverb_tail_ > 0);
    if (n > 0 && fed_b) {
        kmach_biquad_inplace(&reverb_high_pass_.state_, &reverb_high_pass_coefficients_, send_b_, n);
    }
    // RDK: with the duck running, the return is rendered aside and added under 1 - RDK x duck,
    // the curve every ducked track rides (dsp/chain.hpp). RDK 0, or the duck idle, adds straight
    // into the mix as before: no extra pass.
    // RDR RLP: the return rendered aside too, then summed to mono, driven and low-passed (the
    // rumble chain), before the duck. Off, no extra pass. FEED B renders it aside for C as well.
    // A slot on B goes through the same duck and rumble as the stock reverb.
    const bool duck_return = reverb_duck_ > 0.0f && duck_active_;
    const bool slot_b = !muted && returns_[1].running();
    const bool running_b = reverb_tail_ > 0 || hall_tail_ > 0 || slot_b;
    const bool aside = duck_return || return_shaped_ || b_first;
    float *rev_l = aside ? wet_l_ : mix_l_;
    float *rev_r = aside ? wet_r_ : mix_r_;
    if (aside && n > 0 && running_b) {
        enaga_clear(wet_l_, n);
        enaga_clear(wet_r_, n);
    }
    const float *stock_b = hall_mode_ || custom_b ? kSilence : send_b_;
    if (n > 0 && reverb_tail_ > 0) {
        reverb_tail_--;
        dirty_ |= kDirtyReverb;
        reverb_.process(stock_b, kSilence, rev_l, rev_r, n,
                        reverb_level_ * 2.0f);
    }
    // --- send B's HALL mode -------------------------------------------------------------------
    if (n > 0 && hall_tail_ > 0) {
        hall_tail_--;
        dirty_ |= kDirtyHall;
        hall_.process(hall_mode_ && !custom_b ? send_b_ : kSilence, rev_l, rev_r, n, reverb_level_);
    }
    // --- RETURN B's slot ----------------------------------------------------------------------
    if (n > 0 && slot_b) returns_[1].process_add(send_b_, send_b_, rev_l, rev_r, n);
    if (b_first && n > 0 && running_b) {
        // FEED B: the return before its duck and rumble, into C's bus.
        const float into = 0.5f * feed_b;
        enaga_mix(send_c_, wet_l_, n, into);
        enaga_mix(send_c_, wet_r_, n, into);
        if (!custom_[2]) chorus_tail_ = kChorusTailBlocks;
    }
    if (return_shaped_ && n > 0 && running_b) {
        // One mono block in scratch_ (free: every track has been added by now).
        kmach_return_drive(wet_l_, wet_r_, scratch_, n, return_drive_, return_makeup_);
        if (return_lp_on_) {
            kmach_svf_cascade_inplace(&return_lp_a_.state_, &return_lp_coefficients_,
                                       &return_lp_b_.state_, &return_lp_coefficients_,
                                       ed::Svf::low_pass, scratch_, n);
        }
        if (duck_return) {
            kmach_duck_mix(mix_l_, scratch_, duck_curve_, reverb_duck_, n);
            kmach_duck_mix(mix_r_, scratch_, duck_curve_, reverb_duck_, n);
        } else {
            enaga_add(mix_l_, scratch_, n);
            enaga_add(mix_r_, scratch_, n);
        }
    } else if (duck_return && n > 0 && running_b) {
        kmach_duck_mix(mix_l_, wet_l_, duck_curve_, reverb_duck_, n);
        kmach_duck_mix(mix_r_, wet_r_, duck_curve_, reverb_duck_, n);
    } else if (aside && n > 0 && running_b) {
        enaga_add(mix_l_, wet_l_, n);   // aside only for FEED B
        enaga_add(mix_r_, wet_r_, n);
    }

    if (diag) {
        bool lines = hall_.finite() && returns_[1].finite();
        for (const auto &l : reverb_.state_.lines) lines = lines && line_finite(l);
        for (const auto &l : reverb_.state_.diffusers) lines = lines && line_finite(l);
        stage_ok(hall_mode_ ? "hall" : "reverb", &Mixer::heal_reverb, lines);
    }

    if (listen_return_ == 1) listen_.after(mix_l_, mix_r_, n);
    if (b_first) return_c(n, muted, diag, feed_c);

    // --- RETURN D: the fourth send's slot (fx.hpp, 25-effects.md FX1), wet only, as A-C are ------
    if (listen_return_ == 3) listen_.before(mix_l_, mix_r_, n);
    if (n > 0 && !muted) slot_return(3, send_d_, nullptr, 0.0f, n);
    if (listen_return_ == 3) listen_.after(mix_l_, mix_r_, n);
    if (diag) stage_ok("return D", &Mixer::heal_returns, returns_[3].finite());
    // Engines given back holding sound: zeroed a share a block before any slot takes them again.
    if (!muted) fx_pool_.clear_step(kPanicClearFloats / 4);

    if (fading) panic_fade(n);

    // --- master ------------------------------------------------------------------------------
    if (pre_l_ != nullptr && n > 0) {   // EXPORT: the mix before the master chain
        std::memcpy(pre_l_, mix_l_, sizeof(float) * std::size_t(n));
        std::memcpy(pre_r_, mix_r_, sizeof(float) * std::size_t(n));
    }
    if (ring_meter_ && !ring_shared_) measure_ring();
    if (n > 0) master(n);
    if (diag) stage_ok("master", &Mixer::heal_master);
    if (fading || master_in_ < kPanicFadeFrames) panic_master(n);
    // A clean block ends the check; a NaN starts one for the next block.
    bad_ = !(block_finite(mix_l_, n) && block_finite(mix_r_, n));

    // --- interleave, once, at the end --------------------------------------------------------
    // audio()'s buffer is L R L R (CLAUDE.md); everything above worked in planes because that
    // is the layout every Enaga block function wants.
    kmach_interleave(out, mix_l_, mix_r_, n, frames);
}

// --- send C: the chorus, and RETURN C's slot (finish_block) --------------------------------------
// Wet only, as the other sends are: the track's dry sound is already on the bus, and the two
// together are the chorus. Run while fed and for a few blocks after, until its lines (13 ms at
// the most) have emptied; idle, it costs nothing. One mono feed into both lines -- they read
// a quarter turn apart, which is the width.
void Mixer::return_c(int n, bool muted, bool diag, float feed_c) {
    if (listen_return_ == 2) listen_.before(mix_l_, mix_r_, n);
    if (chorus_tail_ <= 0 && (custom_[2] || stock_cut_[2])) chorus_feed_now_ = 0.0f;   // rung out unfed: closed
    if (n > 0 && chorus_tail_ > 0) {
        chorus_tail_--;
        dirty_ |= kDirtyChorus;
        // A type on C, or the stock return bypassed: the feed fades out (and in again) as a slot's input
        // does (FxUnit::engine_input), not a cut; the lines ring out silent after.
        const float feed_to = custom_[2] || stock_cut_[2] ? 0.0f : 1.0f;
        const float feed_from = chorus_feed_now_;
        float feed_next = feed_from + 0.45f * (feed_to - feed_from);
        if (ed::abs(feed_next - feed_to) < 1.0e-4f) feed_next = feed_to;
        chorus_feed_now_ = feed_next;
        const float *feed = send_c_;
        if (feed_from == 0.0f && feed_next == 0.0f) {
            feed = kSilence;
        } else if (feed_from != 1.0f || feed_next != 1.0f) {
            const float step = (feed_next - feed_from) * inv_frames_for(n);
            float g = feed_from;
            for (int i = 0; i < n; i++) {
                g += step;
                chorus_feed_[i] = g * send_c_[i];
            }
            feed = chorus_feed_;
        }
        if (chorus_to_reverb_ > 0.0f || feed_c > 0.0f) {
            enaga_clear(wet_l_, n);
            enaga_clear(wet_r_, n);
            chorus_.process(feed, feed, wet_l_, wet_r_, n, 1.0f);
            enaga_mix(mix_l_, wet_l_, n, chorus_level_);
            enaga_mix(mix_r_, wet_r_, n, chorus_level_);
            if (chorus_to_reverb_ > 0.0f) {
                const float into_reverb = chorus_to_reverb_ * 0.5f;
                enaga_mix(send_b_, wet_l_, n, into_reverb);
                enaga_mix(send_b_, wet_r_, n, into_reverb);
                keep_b();
            }
            if (feed_c > 0.0f) {   // FEED C: on into RETURN D
                const float into = feed_c * 0.5f * chorus_level_;
                enaga_mix(send_d_, wet_l_, n, into);
                enaga_mix(send_d_, wet_r_, n, into);
            }
        } else {
            chorus_.process(feed, feed, mix_l_, mix_r_, n, chorus_level_);
        }
    }
    if (diag) stage_ok("chorus", &Mixer::heal_chorus, line_finite(chorus_.state_.left) && line_finite(chorus_.state_.right));
    if (n > 0 && !muted) slot_return(2, send_c_, send_d_, feed_c, n);
    if (listen_return_ == 2) listen_.after(mix_l_, mix_r_, n);
    if (diag) stage_ok("return C", &Mixer::heal_returns, returns_[2].finite());
}

// One return's slot: the bus in, LEVEL x its wet into the mix, and FEED x the wet before LEVEL
// into the next bus (as the stock delay's "to reverb" is: LEVEL 0 with FEED up is a delay heard
// only through the reverb).
void Mixer::slot_return(int k, const float *bus, float *next, float feed, int n) {
    FxUnit &u = returns_[k];
    if (!u.process_add(bus, bus, mix_l_, mix_r_, n) || next == nullptr || feed <= 0.0f) return;
    const float into = 0.5f * feed;
    enaga_mix(next, u.wet_l(), n, into);
    enaga_mix(next, u.wet_r(), n, into);
}

// Something feeds B: the stock reverb's mode that is on keeps running (a slot on B sees its bus).
void Mixer::keep_b() {
    if (custom_[1]) return;
    if (hall_mode_) hall_tail_ = hall_tail_blocks_;
    else reverb_tail_ = reverb_tail_blocks_;
}

void Mixer::set_return(int k, const FxSlot &s, float beat_seconds) {
    if (k < 0 || k >= kReturns) return;
    if (k == kReturns - 1) {   // D: no stock effect, no FEED on
        returns_[k].set(s, beat_seconds, fx_pool_, true);
        return;
    }
    const bool custom = s.type != 0 && s.type < kFxTypes;
    custom_[k] = custom;
    stock_cut_[k] = !custom && s.bypass != 0;
    feed_[k] = float(s.feed > 127 ? 127 : s.feed) * (1.0f / 127.0f);
    returns_[k].set(custom ? s : FxSlot{}, beat_seconds, fx_pool_, true);
}

// --- the panic (buses.hpp, Mixer::panic) ------------------------------------------------------

void Mixer::panic() {
    if (panic_ != Panic::off || master_in_ < kPanicFadeFrames) return;   // one runs: nothing new
    panic_ = Panic::fading;
    panic_frames_ = 0;
    panic_peak_bytes_ = 0;
    panic_bytes_ = 0;
}

// Every return in the mix is mix - dry: it goes out along a straight line from 1 to 0, a frame at
// a time, and is 0 from the fade's last frame on.
void Mixer::panic_fade(int frames) {
    const float inv = 1.0f / float(kPanicFadeFrames);
    for (int i = 0; i < frames; i++) {
        const int k = panic_frames_ + i + 1;
        const float g = k >= kPanicFadeFrames ? 0.0f : 1.0f - float(k) * inv;
        panic_gain_[i] = g;
        mix_l_[i] = panic_dry_l_[i] + g * (mix_l_[i] - panic_dry_l_[i]);
        mix_r_[i] = panic_dry_r_[i] + g * (mix_r_[i] - panic_dry_r_[i]);
    }
    panic_frames_ += frames;
}

// The master's output, after master(): down along the returns' line while they fade, then (once it
// is silent and its state reset) back up along a line of the same length.
void Mixer::panic_master(int frames) {
    if (panic_ == Panic::fading) {
        for (int i = 0; i < frames; i++) {
            mix_l_[i] *= panic_gain_[i];
            mix_r_[i] *= panic_gain_[i];
        }
        if (panic_frames_ >= kPanicFadeFrames) panic_bottom();
        return;
    }
    const float inv = 1.0f / float(kPanicFadeFrames);
    for (int i = 0; i < frames; i++) {
        const int k = master_in_ + i + 1;
        const float g = k >= kPanicFadeFrames ? 1.0f : float(k) * inv;
        mix_l_[i] *= g;
        mix_r_[i] *= g;
    }
    master_in_ += frames;
}

// The bottom of the fade, everything silent: what would ring on is reset (it is not heard), the
// lines that held sound are listed for the clear, and the freeze and the LONG hold let go (a loop
// held would play a line being zeroed).
void Mixer::panic_bottom() {
    heal_master();      // the filters' state; the gains only if not finite
    heal_drum_bus();
    compressor_gain_ = 1.0f;
    for (auto &c : chains_) c.clear_ring();
    input_chain_.clear_ring();
    master_in_ = 0;

    panic_spans_ = 0;
    panic_at_ = 0;
    panic_off_ = 0;
    const auto line = [this](const enaga_delay_line &d) {
        if (d.buffer != nullptr) panic_span_[panic_spans_++] = {d.buffer, std::size_t(d.mask) + 1};
    };
    if (dirty_ & kDirtyDelay) {
        line(delay_.state_.left);
        line(delay_.state_.right);
    }
    if (dirty_ & kDirtyReverb) {
        for (const auto &l : reverb_.state_.lines) line(l);
        for (const auto &l : reverb_.state_.diffusers) line(l);
    }
    if (dirty_ & kDirtyChorus) {
        line(chorus_.state_.left);
        line(chorus_.state_.right);
    }
    if (dirty_ & kDirtyLong) panic_spans_ += long_delay_.rings(panic_span_ + panic_spans_);
    if (dirty_ & kDirtyHall) panic_spans_ += hall_.rings(panic_span_ + panic_spans_);
    // The effect slots that ran since their last clear; held (a wire) until their lines are clear.
    each_fx([this](FxUnit &u) {
        if (panic_spans_ + 16 <= kPanicSpans) panic_spans_ += u.rings(panic_span_ + panic_spans_);
        u.hold(true);
    });
    fx_held_ = true;
    dirty_ = 0;
    freeze_.reset();
    long_delay_.hold(false);
    delay_tail_ = reverb_tail_ = long_tail_ = hall_tail_ = chorus_tail_ = 0;
    panic_ = Panic::clearing;
}

// At most kPanicClearFloats a block, span after span. The last block resets what the lines fed
// (the delay's tone filters, the reverb's damping, its input high-pass and the return's low-pass,
// the ambient modes' state), and the returns open from the next send that runs.
void Mixer::panic_clear_step() {
    std::size_t budget = kPanicClearFloats;
    while (budget > 0 && panic_at_ < panic_spans_) {
        const RingSpan &sp = panic_span_[panic_at_];
        const std::size_t left = sp.floats - panic_off_;
        const std::size_t m = left < budget ? left : budget;
        std::memset(sp.data + panic_off_, 0, sizeof(float) * m);
        panic_off_ += m;
        budget -= m;
        if (panic_off_ >= sp.floats) {
            panic_at_++;
            panic_off_ = 0;
        }
    }
    const uint32_t bytes = uint32_t(sizeof(float) * (kPanicClearFloats - budget));
    panic_bytes_ += bytes;
    if (bytes > panic_peak_bytes_) panic_peak_bytes_ = bytes;
    if (panic_at_ < panic_spans_) return;
    delay_.state_.damp_l = {};
    delay_.state_.damp_r = {};
    for (auto &d : reverb_.state_.damp) d = {};
    reverb_high_pass_.reset();
    return_lp_a_.reset();
    return_lp_b_.reset();
    long_delay_.reset_state();
    hall_.reset_state();
    each_fx([](FxUnit &u) {
        u.after_clear();
        u.hold(false);
    });
    fx_held_ = false;
    delay_fb_now_ = delay_fb_;
    throw_now_ = 0.0f;
    panic_ = Panic::off;
}

void Mixer::set_track_groups(const uint8_t *of_track) {
    bool any = false;
    for (int t = 0; t < kTracks; t++) {
        const uint8_t g = of_track != nullptr && of_track[t] <= kGroups ? of_track[t] : 0;
        group_of_[t] = g;
        any = any || g != 0;
    }
    group_any_ = any;
}

void Mixer::set_group(int g, float gain, const FxSlot *fx2, float beat_seconds) {
    if (g < 0 || g >= kGroups) return;
    group_target_[g] = gain < 0.0f ? 0.0f : gain;
    for (int k = 0; k < 2; k++) group_fx_[g][k].set(fx2 != nullptr ? fx2[k] : FxSlot{}, beat_seconds, fx_pool_, false);
}

// Each group's sum: INSERT 1, INSERT 2 in place on the pair (stereo, like a track's), then the fader
// ramped across the block (a mute is a gain of 0), then into the mix. A group nothing feeds, with
// nothing ringing, is skipped. The fader moves 0.3 of the gap a block (tau about 4 blocks), so a
// mute is gone in 10 ms and a held bass does not click.
void Mixer::groups_bus(int n) {
    for (int g = 0; g < kGroups; g++) {
        FxUnit *fx = group_fx_[g];
        float *l = group_l_[g], *r = group_r_[g];
        const float target = group_target_[g];
        const bool fx_on = fx[0].running() || fx[1].running();
        if (!fx_on && group_now_[g] == target && target == 1.0f) {   // unity, no inserts: a wire
            group_peak_[g] = kmach_master_peak(l, r, n);   // LV42
            enaga_add(mix_l_, l, n);
            enaga_add(mix_r_, r, n);
            continue;
        }
        if (!group_done_[g]) {   // (group_process may have run them already)
            fx[0].process_insert(l, r, n);   // (a wire while the panic holds it)
            fx[1].process_insert(l, r, n);
        }
        group_done_[g] = false;
        float now = group_now_[g];
        float next = now + 0.3f * (target - now);
        if (ed::abs(target - next) < 1e-3f) next = target;
        const float step = (next - now) * inv_frames_for(n);
        group_peak_[g] = kmach_master_peak(l, r, n) * (now > next ? now : next);   // LV42: after its inserts and fader
        float gain = now;
        for (int i = 0; i < n; i++) {
            gain += step;
            mix_l_[i] += gain * l[i];
            mix_r_[i] += gain * r[i];
        }
        group_now_[g] = next;
    }
}

int Mixer::group_jobs(uint8_t *list) const {
    if (!group_run_ || frames_ <= 0 || panic_ == Panic::clearing) return 0;
    int n = 0;
    for (int g = 0; g < kGroups; g++)
        if (group_fx_[g][0].running() || group_fx_[g][1].running()) list[n++] = uint8_t(g);
    return n;
}

void Mixer::group_process(int g) {
    FxUnit *fx = group_fx_[g];
    fx[0].process_insert(group_l_[g], group_r_[g], frames_);
    fx[1].process_insert(group_l_[g], group_r_[g], frames_);
    group_done_[g] = true;
}

void Mixer::heal_groups() {
    for (auto &g : group_fx_)
        for (FxUnit &u : g)
            if (!u.finite()) u.heal();
    for (int g = 0; g < kGroups; g++) {
        enaga_clear(group_l_[g], kMaxFrames);
        enaga_clear(group_r_[g], kMaxFrames);
    }
}

bool Mixer::fx_refused() const {
    bool r = master_fx_[0].refused() || master_fx_[1].refused();
    for (const auto &g : group_fx_) r = r || g[0].refused() || g[1].refused();
    for (const FxUnit &u : returns_) r = r || u.refused();
    for (const auto &t : inserts_)
        for (const auto &u : t) r = r || u.refused();
    return r;
}

void Mixer::freeze_delay(bool held) {
    if (held) {
        if (delay_frozen()) return;
        freeze_on_long_ = long_mode_;
        if (freeze_on_long_) long_delay_.hold(true);
        else freeze_.hold(true, delay_loop_frames_);
        return;
    }
    if (freeze_on_long_) long_delay_.hold(false);
    else freeze_.hold(false, delay_loop_frames_);
}

float Mixer::inv_frames_for(int n) {
    if (n != ramp_frames_) {
        ramp_frames_ = n;
        inv_frames_ = ed::reciprocal(float(n));
    }
    return inv_frames_;
}

void Mixer::drum_bus(int n) {
    // The sub's rumble out first, so it does not drive the clip.
    kmach_svf_inplace(&drum_hp_l_.state_, &drum_hp_coefficients_, ed::Svf::high_pass, drum_l_, n);
    kmach_svf_inplace(&drum_hp_r_.state_, &drum_hp_coefficients_, ed::Svf::high_pass, drum_r_, n);

    // OTT: the low band's level this block, and the lift that would bring it to the target,
    // ramped from the last block's. Loud blocks fall back fast; quiet ones rise slowly.
    if (drum_low_on_) {
        const float energy = kmach_low_band(drum_l_, drum_r_, drum_low_, n,
                                             &drum_low_coefficients_.a1, drum_low_state_);
        drum_low_env_ += drum_low_detect_ * (energy * inv_frames_for(n) - drum_low_env_);
        const float rms = drum_low_env_ > 1e-12f ? ed::exp2(0.5f * ed::log2(drum_low_env_)) : 0.0f;
        float target = 1.0f;
        if (rms > kDrumLowFloor && rms < kDrumLowTarget) {
            target = ed::exp2(drum_low_amount_ * ed::log2(kDrumLowTarget * ed::reciprocal(rms)));
            target = target < kDrumLowMaxGain ? target : kDrumLowMaxGain;
        }
        const float from = drum_low_gain_;
        const float coefficient = target > from ? drum_low_rise_ : drum_low_fall_;
        drum_low_gain_ = from + coefficient * (target - from);
        if (from != 1.0f || drum_low_gain_ != 1.0f) {
            kmach_low_lift(drum_l_, drum_r_, drum_low_, n, from,
                            (drum_low_gain_ - from) * inv_frames_for(n));
        }
    }

    // BOM: the bus's middle through a resonance at the kick's note, added back to both sides.
    // The coefficients follow the note only when it has moved.
    if (drum_boom_on_) {
        if (boom_hz_ != boom_hz_made_) {
            boom_hz_made_ = boom_hz_;
            drum_boom_coefficients_ = ed::SvfCoefficients::from_g(
                ed::tan_pi(ed::clamp(boom_hz_, 20.0f, 200.0f) * ed::reciprocal(rate_)), kDrumBoomK);
        }
        for (int i = 0; i < n; i++) scratch_[i] = 0.5f * (drum_l_[i] + drum_r_[i]);
        kmach_svf_inplace(&drum_boom_svf_.state_, &drum_boom_coefficients_, ed::Svf::band_pass,
                           scratch_, n);
        enaga_mix(drum_l_, scratch_, n, drum_boom_);
        enaga_mix(drum_r_, scratch_, n, drum_boom_);
    }

    // DRV: the asymmetric clip with its DC blocker, the insert chain's own loop.
    if (drum_drive_on_) {
        // (Anti-aliased since 2026-12-12; no level change and no low-pass here: makeup is below.)
        kmach_chain_drive(drum_l_, n, drum_drive_pos_, drum_drive_neg_, kDrumDcPole, drum_dc_l_, 1.0f, 1.0f);
        kmach_chain_drive(drum_r_, n, drum_drive_pos_, drum_drive_neg_, kDrumDcPole, drum_dc_r_, 1.0f, 1.0f);
    }

    // GLU: one gain a block from the bus's peak, as the master's compressor, and DRV's makeup,
    // as one ramp from the last block's gain.
    if (drum_glue_on_) {
        const float peak = kmach_master_peak(drum_l_, drum_r_, n);
        const float over = peak * (1.0f / kDrumGlueThreshold);
        const float target = over > 1.0f ? ed::exp2(-drum_glue_slope_ * ed::log2(over)) : 1.0f;
        const float coefficient = target < drum_glue_gain_ ? drum_glue_attack_ : drum_glue_release_;
        drum_glue_gain_ += coefficient * (target - drum_glue_gain_);
    }
    const float to = drum_glue_gain_ * drum_makeup_;
    if (n != ramp_frames_) {
        ramp_frames_ = n;
        inv_frames_ = ed::reciprocal(float(n));
    }
    kmach_master_ramp(drum_l_, drum_r_, n, drum_gain_, (to - drum_gain_) * inv_frames_);
    drum_gain_ = to;
    enaga_add(mix_l_, drum_l_, n);
    enaga_add(mix_r_, drum_r_, n);
}

void Mixer::master(int n) {
    // --- the one-knob DJ filter: 24 dB per channel, and bypassed in the dead zone -------------
    // It fades in from bypass (from empty state) and out to it; a change of mode (the knob
    // across the centre, the XY pad) fades the running mode out first and the new one in.
    {
        const bool same = dj_run_output_ == dj_output_;
        const bool in = dj_on_ && (same || dj_wet_ == 0.0f);
        const float wet_to = fade_toward(dj_wet_, in, kDjFadeStep);
        if (dj_wet_ > 0.0f || wet_to > 0.0f) {
            if (dj_wet_ == 0.0f) {
                dj_l_a_.reset();
                dj_l_b_.reset();
                dj_r_a_.reset();
                dj_r_b_.reset();
                dj_run_output_ = dj_output_;
            }
            if (dj_run_output_ == dj_output_ && dj_on_) dj_run_coefficients_ = dj_coefficients_;
            const bool fading = dj_wet_ != 1.0f || wet_to != 1.0f;
            if (fading) {
                for (int i = 0; i < n; i++) {
                    wet_l_[i] = mix_l_[i];
                    wet_r_[i] = mix_r_[i];
                }
            }
            // Both channels in one loop: two independent recurrences side by side, which is what
            // fills this core's units (filterloops.h). Bit-identical to two Svf::cascade calls.
            kmach_svf_cascade_stereo_inplace(&dj_l_a_.state_, &dj_l_b_.state_, &dj_r_a_.state_,
                                              &dj_r_b_.state_, &dj_run_coefficients_,
                                              &dj_run_coefficients_, dj_run_output_, mix_l_,
                                              mix_r_, n);
            if (fading) {
                if (n != ramp_frames_) {
                    ramp_frames_ = n;
                    inv_frames_ = ed::reciprocal(float(n));
                }
                const float step = (wet_to - dj_wet_) * inv_frames_;
                float w = dj_wet_;
                for (int i = 0; i < n; i++) {
                    w += step;
                    mix_l_[i] = wet_l_[i] + w * (mix_l_[i] - wet_l_[i]);
                    mix_r_[i] = wet_r_[i] + w * (mix_r_[i] - wet_r_[i]);
                }
            }
        }
        dj_wet_ = wet_to;
    }

    // --- the kill EQ, after the filter and before the detector, so the compressor sees the cut -
    kill_eq(n);

    // --- MASTER FX 1 and 2 (fx.hpp, 25-effects.md FX1): before MNO and the detector, so the glue
    // and the limiter catch what they add.
    for (FxUnit &u : master_fx_) u.process_master(mix_l_, mix_r_, n);

    // --- MNO: the lows mono, before the detector too ------------------------------------------
    if (mono_low_on_) {
        kmach_master_mono_low(mix_l_, mix_r_, n, &mono_low_coefficients_.a1, mono_low_state_);
    }

    // --- the subsonic filter (KERN), before the detector, so nothing under 20 Hz pumps it -------
    kmach_svf_inplace(&subsonic_l_.state_, &subsonic_coefficients_, ed::Svf::high_pass, mix_l_, n);
    kmach_svf_inplace(&subsonic_r_.state_, &subsonic_coefficients_, ed::Svf::high_pass, mix_r_, n);

    // --- the block's peak: the compressor's detector and the limiter's skip test --------------
    const float peak = kmach_master_peak(mix_l_, mix_r_, n);
    peak_ = peak;

    // --- the glue compressor: one gain a block, smoothed ---------------------------------------
    // The detector is the high-passed mono sum's peak (above); the curve has a soft knee.
    if (compressor_on_) {
        for (int i = 0; i < n; i++) scratch_[i] = 0.5f * (mix_l_[i] + mix_r_[i]);
        kmach_svf_inplace(&compressor_sc_.state_, &compressor_sc_coefficients_, ed::Svf::high_pass,
                           scratch_, n);
        float sc = 0.0f;
        for (int i = 0; i < n; i++) sc = largest(sc, scratch_[i] < 0.0f ? -scratch_[i] : scratch_[i]);
        const float over = kDbPerOctave * ed::log2(largest(sc, 1.0e-6f)) - compressor_threshold_db_;
        const float half = 0.5f * kCompressorKneeDb;
        const float reduce = over <= -half ? 0.0f
                             : over >= half ? compressor_slope_ * over
                                            : compressor_slope_ * (over + half) * (over + half) * (0.5f / kCompressorKneeDb);
        const float target = ed::exp2(-reduce * (1.0f / kDbPerOctave));
        const float coefficient = target < compressor_gain_ ? compressor_attack_ : compressor_release_;
        compressor_gain_ += coefficient * (target - compressor_gain_);
    } else {
        compressor_gain_ = 1.0f;
    }

    // --- that gain, its make-up and the output level, as one ramped pass ----------------------
    // The static part (make-up, LVL, PSH) glides (kStaticGlide a block, as a chain's fader): a
    // step over one block was a kink at each end that a held bass let through.
    {
        const float target = (compressor_on_ ? compressor_makeup_ : 1.0f) * out_level_ * push_;
        const float moved = static_gain_ + kStaticGlide * (target - static_gain_);
        const float gap = moved - target;
        static_gain_ = gap < kGlideSnap && gap > -kGlideSnap ? target : moved;
    }
    const float from = master_gain_;
    const float to = compressor_gain_ * static_gain_;
    if (from != 1.0f || to != 1.0f) {
        if (n != ramp_frames_) {
            ramp_frames_ = n;
            inv_frames_ = ed::reciprocal(float(n));
        }
        const float step = (to - from) * inv_frames_;
        kmach_master_ramp(mix_l_, mix_r_, n, from, step);
    }
    master_gain_ = to;

    // --- WRM (KERN): the saturation, after PSH and before CLP ---------------------------------
    // It can move a peak (the bias, the blocker's overshoot), so the limiter's skip test reads
    // the block again rather than trusting the detector's figure.
    float reach = peak * largest(from, to);
    {
        const float wet_to = fade_toward(warm_wet_, warm_on_, kWarmFadeStep);
        if (warm_wet_ > 0.0f || wet_to > 0.0f) {
            if (warm_wet_ == 0.0f) {   // from bypass: from rest, on the curve the knob asks for
                for (float &state : warm_state_) state = 0.0f;
                warm_drive_now_ = warm_drive_;
                warm_bias_now_ = warm_bias_;
                warm_out_now_ = warm_out_;
            }
            const bool fading = warm_wet_ != 1.0f || wet_to != 1.0f;
            if (fading) {
                for (int i = 0; i < n; i++) {
                    wet_l_[i] = mix_l_[i];
                    wet_r_[i] = mix_r_[i];
                }
            }
            const auto glide = [](float now, float target) {
                const float moved = now + kWarmGlide * (target - now);
                const float gap = moved - target;
                return gap < kGlideSnap && gap > -kGlideSnap ? target : moved;
            };
            const float drive = glide(warm_drive_now_, warm_drive_);
            const float bias = glide(warm_bias_now_, warm_bias_);
            const float gain = glide(warm_out_now_, warm_out_);
            if (drive == warm_drive_now_ && bias == warm_bias_now_ && gain == warm_out_now_) {
                kmach_master_warmth(mix_l_, mix_r_, n, drive, bias, gain, warm_dc_r_, warm_state_);
            } else {
                if (n != ramp_frames_) {
                    ramp_frames_ = n;
                    inv_frames_ = ed::reciprocal(float(n));
                }
                kmach_master_warmth_ramp(mix_l_, mix_r_, n, warm_drive_now_,
                                          (drive - warm_drive_now_) * inv_frames_, warm_bias_now_,
                                          (bias - warm_bias_now_) * inv_frames_, warm_out_now_,
                                          (gain - warm_out_now_) * inv_frames_, warm_dc_r_,
                                          warm_state_);
            }
            warm_drive_now_ = drive;
            warm_bias_now_ = bias;
            warm_out_now_ = gain;
            if (fading) {
                const float step = (wet_to - warm_wet_) * inv_frames_for(n);
                float w = warm_wet_;
                for (int i = 0; i < n; i++) {
                    w += step;
                    mix_l_[i] = wet_l_[i] + w * (mix_l_[i] - wet_l_[i]);
                    mix_r_[i] = wet_r_[i] + w * (mix_r_[i] - wet_r_[i]);
                }
            }
            reach = kmach_master_peak(mix_l_, mix_r_, n);
        }
        warm_wet_ = wet_to;
    }

    // --- CLP: the soft clipper, after PSH and before the limiter ------------------------------
    // It rounds the peaks and passes the rest at unity, so the limiter after it has less to do.
    // Each output sample is at most the larger of this input and the one before it, so the
    // limiter's skip test below is still a test of what reaches it.
    if (clip_on_) {
        kmach_master_clip(mix_l_, mix_r_, n, clip_drive_, clip_inv_drive_, clip_prev_);
    }

    // --- the soft limiter --------------------------------------------------------------------
    // Unity below the threshold, so a quiet master is bit-exact and the stage is skipped
    // outright when the block cannot reach the threshold even at the louder end of the ramp.
    const bool limiting = reach > limit_threshold_;
    if (limiting) {
        kmach_master_limit(mix_l_, mix_r_, n, limit_threshold_, limit_headroom_,
                            limit_inv_headroom_);
    }

    // --- gain reduction (WM15): what CLP and the limiter took off this block's peak, in dB ------
    // `reach` is the peak going into CLP (or a little above it on a gain ramp); one more pass over
    // the block only while a stage can have changed it.
    gr_db_ = 0.0f;
    if ((limiting || clip_on_) && reach > 1e-6f) {
        const float out = kmach_master_peak(mix_l_, mix_r_, n);
        if (out > 1e-6f && reach > out) gr_db_ = kDbPerOctave * ed::log2(reach / out);
    }
}

void Mixer::kill_eq(int n) {
    // This block's gains: halfway to the targets, and exactly there once close.
    bool flat = true;
    float next[kKillBands];
    for (int b = 0; b < kKillBands; b++) {
        const float moved = eq_gain_[b] + kKillEqGlide * (eq_target_[b] - eq_gain_[b]);
        const float gap = moved - eq_target_[b];
        next[b] = (gap < kKillEqSnap && gap > -kKillEqSnap) ? eq_target_[b] : moved;
        flat = flat && next[b] == 1.0f && eq_gain_[b] == 1.0f;
    }

    // Fade the stage in while any band is off flat, and out again once all three are back and
    // have been for a block. The fade is what makes the bypass safe: the crossovers' sum is an
    // all-pass, not a wire, so switching straight between them would click on a loud low end.
    const float wet_to = flat ? (eq_wet_ - kKillEqFadeStep < 0.0f ? 0.0f : eq_wet_ - kKillEqFadeStep)
                              : (eq_wet_ + kKillEqFadeStep > 1.0f ? 1.0f : eq_wet_ + kKillEqFadeStep);
    if (eq_wet_ == 0.0f && wet_to == 0.0f) {
        // Bypassed, and staying so: nothing runs, nothing is touched.
        for (int b = 0; b < kKillBands; b++) eq_gain_[b] = next[b];
        return;
    }
    if (eq_wet_ == 0.0f) {
        // Starting from bypass: from silence, not from whatever the last use left behind.
        for (int i = 0; i < kKillEqStates; i++) {
            eq_state_l_[i] = 0.0f;
            eq_state_r_[i] = 0.0f;
        }
    }

    if (n != ramp_frames_) {
        ramp_frames_ = n;
        inv_frames_ = ed::reciprocal(float(n));
    }
    float steps[kKillBands];
    for (int b = 0; b < kKillBands; b++) steps[b] = (next[b] - eq_gain_[b]) * inv_frames_;
    kmach_kill_eq(mix_l_, mix_r_, n, eq_state_l_, eq_state_r_, &eq_low_split_.a1,
                   &eq_high_split_.a1, eq_gain_, steps, eq_wet_, (wet_to - eq_wet_) * inv_frames_);
    for (int b = 0; b < kKillBands; b++) eq_gain_[b] = next[b];
    eq_wet_ = wet_to;
}

}  // namespace kern::mach
