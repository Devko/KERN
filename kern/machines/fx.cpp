// The effect slots: registry, engines, pool, FxUnit (fx.hpp; docs/concept/25-effects.md).
#include <new>
#include "fx.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "../core/scales.hpp"
#include "buses.hpp"
#include "filterloops.h"
#include "fxdsp.hpp"

namespace kern::mach {

namespace ed = enaga::dsp;

namespace {

constexpr uint8_t F(SendField f) { return uint8_t(f); }
constexpr uint8_t kNoField = 0xFF;

constexpr uint8_t C(FxCurve c) { return uint8_t(c); }

// The registry (25 §3), in TYPE's order. The standard places within a category: delays TIME FDBK
// TONE, reverbs DECAY PRE TONE MOD, modulation RATE DEPTH. Defaults: the delays a dotted eighth, as
// send A sounds in a new project; the HALL 3 s, the PLATE 2.5 s, SPACE 12 s.
// Pending Force measurements, the new effects reserve 50, 200 or 800 basis points (25 §§13–14).
const FxDesc kDescs[kFxTypes] = {
    {"off", "OFF", "", kFxInsert | kFxReturn | kFxMaster, 0, false, 0,
     {}, {kNoField, kNoField, kNoField, kNoField, kNoField, kNoField}, {}, 0},
    {"digital", "DIGITAL", "DELAY", kFxInsert | kFxReturn | kFxMaster, 53, false, 4,
     {"TIME", "FDBK", "TONE", "PING", "", ""},
     {F(SendField::delay_seconds), F(SendField::delay_feedback), F(SendField::delay_tone),
      F(SendField::delay_ping_pong), kNoField, kNoField},
     {70, 54, 60, 127, 0, 0}, 64},
    {"tape", "TAPE", "DELAY", kFxInsert | kFxReturn | kFxMaster, 59, false, 6,
     {"TIME", "FDBK", "TONE", "WOW", "SAT", "AGE"},
     {F(SendField::delay_seconds), C(FxCurve::tape_feedback), C(FxCurve::tone_hz), C(FxCurve::unit),
      C(FxCurve::unit), C(FxCurve::unit)},
     {70, 60, 64, 40, 50, 30}, 64},
    {"long", "LONG", "DELAY", kFxInsert | kFxReturn, 97, true, 6,
     {"TIME", "FDBK", "TONE", "MULT", "WOW", "DIFF"},
     {F(SendField::delay_seconds), F(SendField::delay_feedback), F(SendField::delay_tone),
      F(SendField::delay_multiplier), F(SendField::delay_wow), F(SendField::delay_diffusion)},
     {83, 70, 56, 32, 57, 64}, 64},
    // FX13: up to eight taps over TIME in a pattern, the last tap fed back; the taps are panned out by SPREAD.
    {"multitap", "MULTITAP", "DELAY", kFxInsert | kFxReturn | kFxMaster, 292, false, 6,
     {"TIME", "FDBK", "TONE", "TAPS", "PATTERN", "SPREAD"},
     {F(SendField::delay_seconds), F(SendField::delay_feedback), F(SendField::delay_tone), C(FxCurve::taps),
      C(FxCurve::pattern4), C(FxCurve::unit)},
     {70, 40, 60, 64, 16, 80}, 64},
    // FX9: a bucket-brigade echo: band-limited, saturating feedback that can self-oscillate, ping-pong,
    // wobbled by MOD; SPRING adds a dispersive chain in the loop.
    {"dub", "DUB", "DELAY", kFxInsert | kFxReturn, 150, false, 6,
     {"TIME", "FDBK", "TONE", "DRIVE", "MOD", "SPRING"},
     {F(SendField::delay_seconds), C(FxCurve::tape_feedback), C(FxCurve::tone_hz), C(FxCurve::unit),
      C(FxCurve::unit), C(FxCurve::unit)},
     {70, 70, 50, 50, 40, 30}, 64},
    // FX9: the last TIME played backwards, two crossfaded heads.
    {"reverse", "REVERSE", "DELAY", kFxInsert | kFxReturn, 156, false, 4,
     {"TIME", "FDBK", "TONE", "WIDTH", "", ""},
     {F(SendField::delay_seconds), C(FxCurve::unit), C(FxCurve::tone_hz), C(FxCurve::width), kNoField, kNoField},
     {70, 40, 90, 85, 0, 0}, 64},
    {"mosaic", "MOSAIC", "DELAY", kFxReturn, 800, true, 6,
     {"RATE", "MODE", "SPAN", "PITCH", "SPREAD", "FDBK"},
     {C(FxCurve::slice_s), C(FxCurve::slices), C(FxCurve::unit), C(FxCurve::pitch_st),
      C(FxCurve::unit), C(FxCurve::unit)},
     {74, 89, 80, 64, 65, 24}, 64},
    {"hall", "HALL", "REVERB", kFxInsert | kFxReturn | kFxMaster, 131, true, 6,
     {"DECAY", "PRE", "TONE", "MOD", "SIZE", "SHIM"},
     {F(SendField::reverb_decay_s), C(FxCurve::pre_ms), C(FxCurve::unit), F(SendField::reverb_mod),
      F(SendField::reverb_size), F(SendField::reverb_shimmer)},
     {69, 0, 77, 57, 54, 0}, 48},
    {"plate", "PLATE", "REVERB", kFxInsert | kFxReturn | kFxMaster, 129, true, 6,
     {"DECAY", "PRE", "TONE", "MOD", "DIFF", "WIDTH"},
     {F(SendField::reverb_decay_s), C(FxCurve::pre_ms), C(FxCurve::tone_hz), C(FxCurve::unit),
      C(FxCurve::unit), C(FxCurve::width)},
     {64, 36, 102, 64, 110, 85}, 48},
    {"space", "SPACE", "REVERB", kFxReturn, 128, true, 6,
     {"DECAY", "PRE", "TONE", "MOD", "SHIM", "FREEZE"},
     {C(FxCurve::space_decay_s), C(FxCurve::pre_ms), C(FxCurve::tone_hz), C(FxCurve::unit),
      C(FxCurve::unit), C(FxCurve::on_off)},
     {67, 51, 82, 80, 0, 0}, 48},
    // FX9: a short room (early reflections, six damped combs a side), a dub spring, and a gated tail.
    {"room", "ROOM", "REVERB", kFxInsert | kFxReturn | kFxMaster, 179, true, 6,
     {"DECAY", "PRE", "TONE", "SIZE", "ER", "WIDTH"},
     {F(SendField::reverb_decay_s), C(FxCurve::pre_ms), C(FxCurve::tone_hz), C(FxCurve::unit), C(FxCurve::unit),
      C(FxCurve::width)},
     {40, 10, 90, 50, 60, 85}, 48},
    {"spring", "SPRING", "REVERB", kFxInsert | kFxReturn | kFxMaster, 144, true, 5,
     {"DECAY", "TONE", "TENSION", "DRIP", "WIDTH", ""},
     {F(SendField::reverb_decay_s), C(FxCurve::tone_hz), C(FxCurve::unit), C(FxCurve::unit), C(FxCurve::width),
      kNoField},
     {50, 70, 50, 60, 85, 0}, 48},
    {"gated", "GATED", "REVERB", kFxInsert | kFxReturn | kFxMaster, 197, true, 6,
     {"HOLD", "CLOSE", "THRESH", "SIZE", "TONE", "WIDTH"},
     {C(FxCurve::release_s), C(FxCurve::release_s), C(FxCurve::thresh_db), C(FxCurve::unit), C(FxCurve::tone_hz),
      C(FxCurve::width)},
     {95, 30, 50, 60, 90, 85}, 48},
    {"huge", "HUGE", "REVERB", kFxReturn, 800, true, 6,
     {"DECAY", "PRE", "DARK", "MOD", "FREEZE", "WIDTH"},
     {C(FxCurve::huge_decay_s), C(FxCurve::pre_ms), C(FxCurve::unit), C(FxCurve::unit),
      C(FxCurve::on_off), C(FxCurve::width)},
     {80, 34, 30, 65, 0, 85}, 48},
    {"shimmer", "SHIMMER", "REVERB", kFxReturn, 800, true, 6,
     {"DECAY", "PITCH", "DARK", "AMOUNT", "FREEZE", "MOD"},
     {C(FxCurve::huge_decay_s), C(FxCurve::lift), C(FxCurve::unit), C(FxCurve::unit),
      C(FxCurve::on_off), C(FxCurve::unit)},
     {65, 127, 22, 74, 0, 40}, 48},
    {"chorus", "CHORUS", "MOD", kFxInsert | kFxReturn | kFxMaster, 92, false, 2,
     {"RATE", "DEPTH", "", "", "", ""},
     {F(SendField::chorus_rate), F(SendField::chorus_depth), kNoField, kNoField, kNoField, kNoField},
     {64, 70, 0, 0, 0, 0}, 64},
    {"ensemble", "ENSEMBLE", "MOD", kFxInsert | kFxReturn | kFxMaster, 81, false, 4,
     {"RATE", "DEPTH", "VOICES", "TONE", "", ""},
     {F(SendField::chorus_rate), C(FxCurve::unit), C(FxCurve::voices), C(FxCurve::tone_hz), kNoField,
      kNoField},
     {64, 70, 127, 100, 0, 0}, 64},
    // FX3: the standard inserts. Processors (MIX crossfades), defaults a moderate setting that is
    // heard at once.
    {"flanger", "FLANGER", "MOD", kFxInsert | kFxReturn, 61, false, 4,
     {"RATE", "DEPTH", "FDBK", "MANUAL", "", ""},
     {F(SendField::chorus_rate), C(FxCurve::unit), C(FxCurve::bipolar), C(FxCurve::flange_s), kNoField,
      kNoField},
     {40, 80, 96, 50, 0, 0}, 64, true},
    {"phaser", "PHASER", "MOD", kFxInsert | kFxReturn, 132, false, 4,
     {"RATE", "DEPTH", "FDBK", "STAGES", "", ""},
     {F(SendField::chorus_rate), C(FxCurve::unit), C(FxCurve::unit), C(FxCurve::stages), kNoField, kNoField},
     {50, 90, 60, 40, 0, 0}, 64, true},
    {"tremolo", "TREMOLO", "MOD", kFxInsert, 17, false, 4,
     {"RATE", "DEPTH", "SHAPE", "PAN", "", ""},
     {F(SendField::delay_seconds), C(FxCurve::unit), C(FxCurve::unit), C(FxCurve::unit), kNoField, kNoField},
     {57, 100, 0, 0, 0, 0}, 127, true},
    // FX12: two short detuned, slowly drifting copies, one a side: the sound of a part played twice.
    {"doubler", "DOUBLER", "MOD", kFxInsert | kFxReturn, 145, false, 5,
     {"DELAY", "DETUNE", "SMEAR", "WIDTH", "TONE", ""},
     {C(FxCurve::double_s), C(FxCurve::unit), C(FxCurve::unit), C(FxCurve::width), C(FxCurve::tone_hz), kNoField},
     {40, 50, 60, 85, 110, 0}, 64},
    {"night", "NIGHT", "MOD", kFxReturn, 800, true, 6,
     {"DECAY", "RATE", "DARK", "MOTION", "FREEZE", "AMOUNT"},
     {C(FxCurve::huge_decay_s), F(SendField::delay_seconds), C(FxCurve::unit), C(FxCurve::motion),
      C(FxCurve::on_off), C(FxCurve::unit)},
     {67, 109, 52, 0, 0, 90}, 48},
    {"rotary", "ROTARY", "MOD", kFxInsert | kFxMaster, 200, false, 5,
     {"SPEED", "DEPTH", "HORN", "WIDTH", "DRIVE", ""},
     {C(FxCurve::rotor), C(FxCurve::unit), C(FxCurve::unit), C(FxCurve::width),
      C(FxCurve::unit), kNoField},
     {64, 87, 64, 96, 23, 0}, 127, true},
    {"drive", "DRIVE", "DRIVE", kFxInsert | kFxMaster, 36, false, 4,
     {"DRIVE", "TONE", "CHAR", "BIAS", "", ""},
     {C(FxCurve::drive_gain), C(FxCurve::tone_hz), C(FxCurve::unit), C(FxCurve::bipolar), kNoField, kNoField},
     {40, 110, 40, 64, 0, 0}, 127, true},
    {"distort", "DISTORT", "DRIVE", kFxInsert | kFxMaster, 190, false, 4,
     {"DRIVE", "TONE", "CHAR", "GATE", "", ""},
     {C(FxCurve::drive_gain), C(FxCurve::tone_hz), C(FxCurve::mode4), C(FxCurve::unit), kNoField, kNoField},
     {70, 90, 0, 0, 0, 0}, 127, true},
    {"crush", "CRUSH", "DRIVE", kFxInsert | kFxMaster, 24, false, 4,
     {"BITS", "RATE", "JITTER", "TONE", "", ""},
     {C(FxCurve::bits), C(FxCurve::crush_rate_hz), C(FxCurve::unit), C(FxCurve::tone_hz), kNoField, kNoField},
     {68, 40, 0, 127, 0, 0}, 127, true},
    // FX13: preamp, tone stack and cabinet at twice the rate.
    {"amp", "AMP", "DRIVE", kFxInsert | kFxMaster, 355, false, 6,
     {"GAIN", "BASS", "MID", "TREB", "CAB", "CHAR"},
     {C(FxCurve::drive_gain), C(FxCurve::gain_db), C(FxCurve::gain_db), C(FxCurve::gain_db), C(FxCurve::cab4),
      C(FxCurve::unit)},
     {50, 64, 64, 64, 48, 50}, 127, true},
    // FX9: tape saturation: a head bump, an asymmetric curve, the head's loss, a flutter.
    {"tapesat", "TAPE SAT", "DRIVE", kFxInsert | kFxMaster, 123, false, 4,
     {"DRIVE", "TONE", "BUMP", "FLUTTER", "", ""},
     {C(FxCurve::unit), C(FxCurve::tone_hz), C(FxCurve::unit), C(FxCurve::unit), kNoField, kNoField},
     {50, 100, 40, 20, 0, 0}, 127, true},
    {"folder", "FOLDER", "DRIVE", kFxInsert | kFxMaster, 200, false, 4,
     {"DRIVE", "BIAS", "TONE", "SYMMETRY", "", ""},
     {C(FxCurve::drive_gain), C(FxCurve::bipolar), C(FxCurve::tone_hz), C(FxCurve::unit),
      kNoField, kNoField},
     {41, 64, 88, 0, 0, 0}, 110, true},
    {"cassette", "CASSETTE", "DRIVE", kFxInsert | kFxMaster, 200, false, 6,
     {"WOW", "FLUTTER", "DROP", "HISS", "WEAR", "DRIVE"},
     {C(FxCurve::unit), C(FxCurve::unit), C(FxCurve::unit), C(FxCurve::unit),
      C(FxCurve::unit), C(FxCurve::unit)},
     {38, 29, 22, 25, 48, 40}, 127, true},
    {"eq", "EQ", "FILTER", kFxInsert | kFxMaster, 41, false, 6,
     {"LOW", "MID", "FREQ", "HIGH", "LOCUT", "HICUT"},
     {C(FxCurve::gain_db), C(FxCurve::gain_db), C(FxCurve::mid_hz), C(FxCurve::gain_db), C(FxCurve::low_cut_hz),
      C(FxCurve::high_cut_hz)},
     {64, 64, 64, 64, 0, 127}, 127, true},
    {"autofilt", "AUTOFILT", "FILTER", kFxInsert | kFxMaster, 44, false, 6,
     {"CUT", "RES", "MODE", "RATE", "ENV", "DEPTH"},
     {C(FxCurve::cutoff_hz), C(FxCurve::unit), C(FxCurve::mode3), F(SendField::delay_seconds), C(FxCurve::bipolar),
      C(FxCurve::unit)},
     {70, 40, 0, 121, 64, 0}, 127, true},
    // FX9: a feedback comb tuned to a note (negative feedback: odd harmonics only).
    {"comb", "COMB", "FILTER", kFxInsert | kFxReturn, 61, false, 4,
     {"NOTE", "FDBK", "TONE", "SPREAD", "", ""},
     {C(FxCurve::note61), C(FxCurve::bipolar), C(FxCurve::tone_hz), C(FxCurve::unit), kNoField, kNoField},
     {45, 96, 110, 20, 0, 0}, 100, true},
    {"resonator", "RESONATOR", "FILTER", kFxInsert | kFxReturn, 200, false, 5,
     {"DEGREE", "VOICES", "DECAY", "TONE", "WIDTH", ""},
     {C(FxCurve::degree), C(FxCurve::chord_size), C(FxCurve::release_s), C(FxCurve::tone_hz),
      C(FxCurve::width), kNoField},
     {64, 0, 85, 111, 85, 0}, 68, true},
    {"vocoder", "VOCODER", "FILTER", kFxInsert | kFxReturn, 800, true, 5,
     {"NOTE", "RELEASE", "SHIFT", "NOISE", "BRIGHT", ""},
     {C(FxCurve::note61), C(FxCurve::release_s), C(FxCurve::bipolar), C(FxCurve::unit),
      C(FxCurve::unit), kNoField},
     {26, 52, 64, 15, 80, 0}, 127, true},
    {"vowel", "VOWEL", "FILTER", kFxInsert | kFxReturn, 200, false, 4,
     {"VOWEL", "RES", "RATE", "SWEEP", "", ""},
     {C(FxCurve::vowel), C(FxCurve::unit), F(SendField::delay_seconds), C(FxCurve::unit),
      kNoField, kNoField},
     {0, 85, 109, 91, 0, 0}, 106, true},
    {"barber", "BARBER", "FILTER", kFxInsert | kFxReturn, 200, false, 4,
     {"RATE", "DEPTH", "FDBK", "WIDTH", "", ""},
     {C(FxCurve::bipolar), C(FxCurve::unit), C(FxCurve::unit), C(FxCurve::unit),
      kNoField, kNoField},
     {92, 104, 53, 58, 0, 0}, 127, true},
    {"spectral", "SPECTRAL", "FILTER", kFxInsert | kFxReturn, 800, true, 5,
     {"BLUR", "SMEAR", "DARK", "WIDTH", "FREEZE", ""},
     {C(FxCurve::unit), C(FxCurve::unit), C(FxCurve::unit), C(FxCurve::width),
      C(FxCurve::on_off), kNoField},
     {75, 40, 25, 100, 0, 0}, 100, true},
    {"comp", "COMP", "DYNAMICS", kFxInsert | kFxMaster, 25, false, 6,
     {"THRESH", "RATIO", "ATTACK", "RELEASE", "GAIN", "SC"},
     {C(FxCurve::thresh_db), C(FxCurve::ratio), C(FxCurve::attack_s), C(FxCurve::release_s), C(FxCurve::makeup_db),
      C(FxCurve::unit)},
     {79, 59, 85, 65, 0, 0}, 127, true},
    // FX9: a level gate, or a 16-step trance gate in one of eight patterns.
    {"gate", "GATE", "DYNAMICS", kFxInsert, 19, false, 6,
     {"THRESH", "RELEASE", "PAT", "RATE", "DEPTH", "SMOOTH"},
     {C(FxCurve::thresh_db), C(FxCurve::release_s), C(FxCurve::gate_pat), F(SendField::delay_seconds),
      C(FxCurve::unit), C(FxCurve::unit)},
     {60, 55, 0, 60, 127, 20}, 127, true},
    {"transient", "TRANSIENT", "DYNAMICS", kFxInsert | kFxMaster, 26, false, 4,
     {"ATTACK", "SUSTAIN", "SPEED", "GAIN", "", ""},
     {C(FxCurve::bipolar), C(FxCurve::bipolar), C(FxCurve::release_s), C(FxCurve::gain_db), kNoField, kNoField},
     {96, 64, 60, 64, 0, 0}, 127, true},
    {"squash", "SQUASH", "DYNAMICS", kFxInsert | kFxMaster, 200, false, 1,
     {"AMOUNT", "", "", "", "", ""},
     {C(FxCurve::unit), kNoField, kNoField, kNoField,
      kNoField, kNoField},
     {40, 0, 0, 0, 0, 0}, 127, true},
    {"trance", "TRANCE", "DYNAMICS", kFxInsert | kFxMaster, 50, false, 5,
     {"PAT", "RATE", "DEPTH", "FILTER", "SMOOTH", ""},
     {C(FxCurve::trance_pat), F(SendField::delay_seconds), C(FxCurve::unit), C(FxCurve::unit),
      C(FxCurve::unit), kNoField},
     {8, 32, 115, 62, 18, 0}, 127, true},
    {"midside", "MID SIDE", "DYNAMICS", kFxInsert | kFxMaster, 50, false, 5,
     {"WIDTH", "MONO", "LOW", "MID", "SIDE", ""},
     {C(FxCurve::width), C(FxCurve::low_cut_hz), C(FxCurve::unit), C(FxCurve::gain_db),
      C(FxCurve::gain_db), kNoField},
     {110, 61, 127, 64, 64, 0}, 127, true},
    // FX13: the signal replayed at a half, a quarter or an eighth of its speed, an octave down each time.
    {"half", "HALF", "SPECIAL", kFxInsert | kFxReturn | kFxMaster, 129, false, 5,
     {"SPEED", "SIZE", "TONE", "WOW", "FDBK", ""},
     {C(FxCurve::speed3), F(SendField::delay_seconds), C(FxCurve::tone_hz), C(FxCurve::unit), C(FxCurve::unit),
      kNoField},
     {21, 70, 100, 30, 0, 0}, 127, true},
    // FX13: a worn record: dust, pops that return each turn, hiss, wow, rumble, and the band a groove keeps.
    {"vinyl", "VINYL", "SPECIAL", kFxInsert | kFxMaster, 122, false, 6,
     {"DUST", "POPS", "HISS", "WOW", "RUMBLE", "AGE"},
     {C(FxCurve::unit), C(FxCurve::unit), C(FxCurve::unit), C(FxCurve::unit), C(FxCurve::unit), C(FxCurve::unit)},
     {50, 30, 30, 30, 30, 50}, 127, true},
    // FX12: pitch correction to a key (the project's, or one set here).
    {"tune", "TUNE", "SPECIAL", kFxInsert, 324, false, 4,
     {"KEY", "SCALE", "SPEED", "AMOUNT", "", ""},
     {C(FxCurve::key13), C(FxCurve::scale_sel), C(FxCurve::retune_s), C(FxCurve::unit), kNoField, kNoField},
     {127, 7, 20, 127, 0, 0}, 127, true},
    // FX12: two voices a third and a fifth up (or what V1 and V2 say), in key.
    {"harmony", "HARMONY", "SPECIAL", kFxInsert | kFxReturn, 362, false, 6,
     {"KEY", "SCALE", "V1", "V2", "WIDTH", "GLIDE"},
     {C(FxCurve::key13), C(FxCurve::scale_sel), C(FxCurve::interval15), C(FxCurve::interval15), C(FxCurve::width),
      C(FxCurve::retune_s)},
     {127, 7, 81, 98, 85, 30}, 64},
    // FX9: ring modulation, a single-sideband frequency shifter, a slice stutter, a grain delay.
    {"ring", "RING", "SPECIAL", kFxInsert | kFxReturn, 69, false, 4,
     {"FREQ", "SHAPE", "TONE", "DRIFT", "", ""},
     {C(FxCurve::ring_hz), C(FxCurve::wave4), C(FxCurve::tone_hz), C(FxCurve::unit), kNoField, kNoField},
     {60, 0, 110, 10, 0, 0}, 100, true},
    {"shift", "SHIFT", "SPECIAL", kFxInsert | kFxReturn, 177, false, 4,
     {"SHIFT", "FDBK", "TONE", "SPREAD", "", ""},
     {C(FxCurve::shift_hz), C(FxCurve::unit), C(FxCurve::tone_hz), C(FxCurve::unit), kNoField, kNoField},
     {80, 0, 110, 0, 0, 0}, 100, true},
    {"stutter", "STUTTER", "SPECIAL", kFxInsert, 45, false, 5,
     {"RATE", "REPEATS", "GATE", "DECAY", "PITCH", ""},
     {F(SendField::delay_seconds), C(FxCurve::taps), C(FxCurve::unit), C(FxCurve::unit), C(FxCurve::pitch_st),
      kNoField},
     {50, 37, 120, 30, 64, 0}, 127, true},
    {"grain", "GRAIN", "SPECIAL", kFxInsert | kFxReturn, 228, false, 6,
     {"SIZE", "DENSITY", "PITCH", "SPREAD", "TIME", "FDBK"},
     {C(FxCurve::grain_s), C(FxCurve::unit), C(FxCurve::pitch_st), C(FxCurve::unit), F(SendField::delay_seconds),
      C(FxCurve::unit)},
     {60, 70, 64, 40, 60, 20}, 64},
};

float curve_unit(uint8_t b) { return float(b > 127 ? 127 : b) * (1.0f / 127.0f); }

float value(const uint8_t *bytes, const FxDesc &d, int i, float beat_s) {
    return fx_param_value(d.field[i], bytes[i], beat_s);
}

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

int blocks_for(float seconds, float rate) {
    return int(seconds * rate * (1.0f / float(KERN_BLOCK_FRAMES))) + 1;
}

// The delay's ring: -60 dB after log(0.001) / log(feedback) repeats (buses.cpp resolve_sends).
float delay_tail_seconds(float seconds, float feedback) {
    constexpr float kLog2Of60dB = -9.9658f;
    const float repeats = feedback > 0.001f ? kLog2Of60dB * ed::reciprocal(ed::log2(feedback)) : 0.0f;
    return clampf(seconds * (repeats + 1.0f) + 0.05f, 0.05f, Mixer::kMaxTailSeconds);
}

bool line_ok(const enaga_delay_line &d) {
    if (d.buffer == nullptr) return true;
    float s = 0.0f;
    for (uint32_t i = 0; i <= d.mask; i++) s += d.buffer[i] - d.buffer[i];
    return s == 0.0f;
}

int line_span(const enaga_delay_line &d, RingSpan *out) {
    if (d.buffer == nullptr) return 0;
    *out = {d.buffer, std::size_t(d.mask) + 1};
    return 1;
}

void line_zero(const enaga_delay_line &d) {
    if (d.buffer != nullptr) std::memset(d.buffer, 0, sizeof(float) * (std::size_t(d.mask) + 1));
}

void to_mono(const float *l, const float *r, float *mono, int n) {
    for (int i = 0; i < n; i++) mono[i] = 0.5f * (l[i] + r[i]);
}

// --- DIGITAL: today's send A (StockDelay, stockfx.hpp), with the feedback glide of AU-2 ------------------
class DigitalFx final : public FxEngine {
public:
    bool init(float rate) override {
        rate_ = rate;
        if (!delay_.init(Mixer::kMaxDelaySeconds, rate)) return false;
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool quiet) override {
        const FxDesc &d = kDescs[int(FxType::digital)];
        seconds_ = clampf(value(b, d, 0, beat_s), 0.001f, Mixer::kMaxDelaySeconds);
        fb_ = clampf(value(b, d, 1, beat_s), 0.0f, 0.95f);
        if (quiet) fb_now_ = fb_;
        tone_ = clampf(value(b, d, 2, beat_s), 0.0f, 1.0f);
        ping_ = value(b, d, 3, beat_s) > 0.5f;
        delay_.set(seconds_, fb_now_, tone_, ping_);
        // Quiet (just taken, or rung out): the time jumps there. enaga's delay starts at 0.25 s and
        // glides, which a fresh slot would play as an echo sliding into place.
        if (quiet) delay_.state_.current = delay_.state_.target;
        tail_ = blocks_for(delay_tail_seconds(seconds_ * (ping_ ? 2.0f : 1.0f), fb_), rate_);
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n,
                 float level) override {
        if (fb_now_ == fb_) {
            delay_.process(in_l, in_r, out_l, out_r, n, level);
            return;
        }
        constexpr int kChunk = 16;
        for (int at = 0; at < n; at += kChunk) {
            const int m = n - at < kChunk ? n - at : kChunk;
            fb_now_ += 0.008f * (fb_ - fb_now_);
            if (ed::abs(fb_ - fb_now_) < 1e-4f) fb_now_ = fb_;
            delay_.set(seconds_, fb_now_, tone_, ping_);
            delay_.process(in_l + at, in_r + at, out_l + at, out_r + at, m, level);
        }
    }
    int tail_blocks() const override { return tail_; }
    int rings(RingSpan *out) const override {
        int k = line_span(delay_.state_.left, out);
        return k + line_span(delay_.state_.right, out + k);
    }
    void reset_state() override {
        delay_.state_.damp_l = {};
        delay_.state_.damp_r = {};
        fb_now_ = fb_;
    }
    bool finite() const override { return line_ok(delay_.state_.left) && line_ok(delay_.state_.right); }
    void clear() override {
        line_zero(delay_.state_.left);
        line_zero(delay_.state_.right);
        reset_state();
    }

private:
    StockDelay delay_;
    float rate_ = 44100.0f, seconds_ = 0.375f, fb_ = 0.4f, fb_now_ = 0.4f, tone_ = 0.5f;
    bool ping_ = true;
    int tail_ = 1;
};

// --- LONG: STRATA's long delay (ambient.hpp), mono in, stereo out ----------------------------------
class LongFx final : public FxEngine {
public:
    bool init(float rate) override {
        rate_ = rate;
        if (!long_.init(rate)) return false;
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool quiet) override {
        const FxDesc &d = kDescs[int(FxType::long_delay)];
        const float seconds =
            clampf(value(b, d, 0, beat_s) * value(b, d, 3, beat_s), 0.001f, LongDelay::kMaxSeconds);
        const float fb = clampf(value(b, d, 1, beat_s), 0.0f, 0.95f);
        long_.set(seconds, fb, value(b, d, 2, beat_s), kLowCutHz, value(b, d, 4, beat_s),
                  value(b, d, 5, beat_s), true, quiet);
        tail_ = blocks_for(delay_tail_seconds(seconds, fb) + 0.2f, rate_);
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n,
                 float level) override {
        to_mono(in_l, in_r, mono_, n);
        long_.process(mono_, out_l, out_r, n, level);
    }
    int tail_blocks() const override { return tail_; }
    int rings(RingSpan *out) const override { return long_.rings(out); }
    void reset_state() override { long_.reset_state(); }
    bool finite() const override { return long_.finite(); }
    void clear() override { long_.clear(); }

private:
    static constexpr float kLowCutHz = 120.0f;   // the send's default (buses.hpp SendSettings)
    LongDelay long_;
    float rate_ = 44100.0f;
    int tail_ = 1;
    float mono_[FxUnit::kMaxFrames] = {};
};

// --- HALL: STRATA's modulated hall (ambient.hpp, SN20), high-passed in as send B is ----------------
class HallFx final : public FxEngine {
public:
    bool init(float rate) override {
        rate_ = rate;
        if (!hall_.init(rate)) return false;
        if (!arena_.reserve(fxdsp::PreDelay::floats(rate))) return false;
        pre_.attach(arena_, rate);
        // Send B's input cut, 180 Hz (SendSettings::reverb_high_pass_hz).
        hp_coefficients_ = ed::BiquadCoefficients::make(ed::BiquadCoefficients::high_pass, 180.0f, 0.7071f, rate);
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool quiet) override {
        const FxDesc &d = kDescs[int(FxType::hall)];
        const float decay = value(b, d, 0, beat_s), shimmer = clampf(value(b, d, 5, beat_s), 0.0f, 1.0f);
        pre_.set(value(b, d, 1, beat_s), rate_);
        // TONE: bright up, the hall's damping the other way round.
        hall_.set(decay, 1.0f - clampf(value(b, d, 2, beat_s), 0.0f, 1.0f), value(b, d, 4, beat_s),
                  value(b, d, 3, beat_s), shimmer, quiet);
        tail_ = blocks_for(clampf(decay * (1.3f + 0.7f * shimmer) + 0.5f, 0.5f, Mixer::kMaxTailSeconds), rate_);
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n,
                 float level) override {
        to_mono(in_l, in_r, mono_, n);
        kmach_biquad_inplace(&hp_.state_, &hp_coefficients_, mono_, n);
        for (int i = 0; i < n; i++) mono_[i] = pre_.tick(mono_[i]);
        hall_.process(mono_, out_l, out_r, n, level);
    }
    int tail_blocks() const override { return tail_; }
    int rings(RingSpan *out) const override {
        const int k = hall_.rings(out);
        return k + arena_.rings(out + k);
    }
    void reset_state() override {
        hall_.reset_state();
        hp_.reset();
    }
    bool finite() const override { return hall_.finite() && arena_.finite(); }
    void clear() override {
        hall_.clear();
        arena_.zero();
        hp_.reset();
    }

private:
    HallReverb hall_;
    fxdsp::Arena arena_;
    fxdsp::PreDelay pre_;
    ed::Biquad hp_;
    ed::BiquadCoefficients hp_coefficients_{};
    float rate_ = 44100.0f;
    int tail_ = 1;
    float mono_[FxUnit::kMaxFrames] = {};
};

// --- CHORUS: today's send C, enaga's two-line chorus -------------------------------------------------
class ChorusFx final : public FxEngine {
public:
    bool init(float rate) override { return chorus_.init(rate); }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxDesc &d = kDescs[int(FxType::chorus)];
        chorus_.set(value(b, d, 0, beat_s), clampf(value(b, d, 1, beat_s), 0.0f, 1.0f));
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n,
                 float level) override {
        chorus_.process(in_l, in_r, out_l, out_r, n, level);
    }
    int tail_blocks() const override { return 16; }   // 13 ms of line at the most (buses.cpp)
    int rings(RingSpan *out) const override {
        int k = line_span(chorus_.state_.left, out);
        return k + line_span(chorus_.state_.right, out + k);
    }
    void reset_state() override {}
    bool finite() const override { return line_ok(chorus_.state_.left) && line_ok(chorus_.state_.right); }
    void clear() override {
        line_zero(chorus_.state_.left);
        line_zero(chorus_.state_.right);
    }

private:
    StockChorus chorus_;
};

}  // namespace

// --- the registry ---------------------------------------------------------------------------------

const FxDesc &fx_desc(FxType type) {
    const int i = int(type);
    return kDescs[i >= 0 && i < kFxTypes ? i : 0];
}

FxType fx_type_from_key(const char *key, std::size_t len) {
    for (int i = 0; i < kFxTypes; i++)
        if (std::strlen(kDescs[i].key) == len && std::memcmp(kDescs[i].key, key, len) == 0) return FxType(i);
    return FxType::count;
}

FxType fx_type_step(FxType type, int delta, uint8_t where) {
    int t = int(type) < kFxTypes ? int(type) : 0;
    const int dir = delta > 0 ? 1 : -1;
    for (int moved = 0; moved < (delta > 0 ? delta : -delta); moved++) {
        int next = t;
        for (int k = 0; k < kFxTypes; k++) {
            next += dir;
            if (next < 0 || next >= kFxTypes) { next = t; break; }   // the ends stop, as a knob does
            if (kDescs[next].where & where) break;
        }
        t = next;
    }
    return FxType(t);
}

static int slice_index(uint8_t b) { return int(b > 127 ? 127 : b) * 6 / 128; }

float fx_param_value(uint8_t field, uint8_t byte, float beat_seconds) {
    if (field < kFxCurveFirst) return send_value_from_byte(field, byte, beat_seconds);
    const float u = curve_unit(byte);
    switch (FxCurve(field)) {
        case FxCurve::unit:          return u;
        case FxCurve::chord_size:    return 3 + int(byte > 127 ? 127 : byte) * 3 / 128;
        case FxCurve::trance_pat:    return 1 + int(byte > 127 ? 127 : byte) / 16;
        case FxCurve::vowel:         return 4 * u;
        case FxCurve::rotor:         return int(byte > 127 ? 127 : byte) * 3 / 128;
        case FxCurve::huge_decay_s:  return 4.0f * ed::exp2(4.9069f * u);
        case FxCurve::lift:          return byte < 64 ? 7.0f : 12.0f;
        case FxCurve::motion:        return byte < 64 ? 0.0f : 1.0f;
        case FxCurve::slices:        return float(int(byte > 127 ? 127 : byte) * 5 / 128);
        case FxCurve::slice_s: {
            const int i = slice_index(byte);
            return i == 0 ? beat_seconds / 16.0f : delay_division_seconds(delay_division_byte(i - 1), beat_seconds);
        }
        case FxCurve::pre_ms:        return 0.25f * u * u;                       // seconds
        case FxCurve::tone_hz:       return 500.0f * ed::exp2(5.1699f * u);      // log2(36) octaves
        case FxCurve::space_decay_s: return 2.0f * ed::exp2(4.9069f * u);        // log2(30) octaves
        case FxCurve::voices:        return float(1 + (int(byte > 127 ? 127 : byte) * 3) / 128);
        case FxCurve::width:
            return byte <= 85 ? float(byte) * (1.0f / 85.0f) : 1.0f + float((byte > 127 ? 127 : byte) - 85) * (0.5f / 42.0f);
        case FxCurve::tape_feedback: return 1.05f * u;
        case FxCurve::on_off:        return byte >= 64 ? 1.0f : 0.0f;
        case FxCurve::gain_db: {
            const int b = byte > 127 ? 127 : byte;
            return b <= 64 ? float(b - 64) * (15.0f / 64.0f) : float(b - 64) * (15.0f / 63.0f);
        }
        case FxCurve::mid_hz:        return 100.0f * ed::exp2(6.6439f * u);      // log2(100) octaves
        case FxCurve::low_cut_hz:    return byte == 0 ? 0.0f : 20.0f * ed::exp2(5.6439f * float(byte - 1) * (1.0f / 126.0f));
        case FxCurve::high_cut_hz:   return byte >= 127 ? 0.0f : 1000.0f * ed::exp2(4.3219f * float(byte) * (1.0f / 126.0f));
        case FxCurve::cutoff_hz:     return 30.0f * ed::exp2(9.2288f * u);       // log2(600) octaves
        case FxCurve::mode3:         return float((int(byte > 127 ? 127 : byte) * 3) / 128);
        case FxCurve::mode4:         return float((int(byte > 127 ? 127 : byte) * 4) / 128);
        case FxCurve::stages:        return float(4 + 2 * ((int(byte > 127 ? 127 : byte) * 5) / 128));
        case FxCurve::drive_gain:    return ed::exp2(7.9727f * u);               // +48 dB: 2^(48 / 6.0206)
        case FxCurve::bits:          return 16.0f - 15.0f * u;
        case FxCurve::crush_rate_hz: return 44100.0f * ed::exp2(-7.2f * u);
        case FxCurve::bipolar: {
            const int b = byte > 127 ? 127 : byte;
            return b <= 64 ? float(b - 64) * (1.0f / 64.0f) : float(b - 64) * (1.0f / 63.0f);
        }
        case FxCurve::thresh_db:     return -48.0f + 48.0f * u;
        case FxCurve::ratio:         return ed::exp2(4.3219f * u);               // 1 to 20
        case FxCurve::attack_s:      return 0.0001f * ed::exp2(9.9658f * u);     // 0.1 ms to 100 ms
        case FxCurve::release_s:     return 0.02f * ed::exp2(5.6439f * u);       // 20 ms to 1 s
        case FxCurve::makeup_db:     return 24.0f * u;
        case FxCurve::flange_s:      return 0.0002f * ed::exp2(5.3219f * u);     // 0.2 ms to 8 ms
        case FxCurve::key13:         return float((int(byte > 127 ? 127 : byte) * 13) / 128);
        case FxCurve::scale_sel:     return float((int(byte > 127 ? 127 : byte) * kScaleCount) / 128);
        case FxCurve::degree:
        case FxCurve::interval15:    return float((int(byte > 127 ? 127 : byte) * 15) / 128 - 7);
        case FxCurve::taps:          return float(2 + (int(byte > 127 ? 127 : byte) * 7) / 128);
        case FxCurve::pattern4:
        case FxCurve::cab4:          return float((int(byte > 127 ? 127 : byte) * 4) / 128);
        case FxCurve::speed3:        return float((int(byte > 127 ? 127 : byte) * 3) / 128);
        case FxCurve::double_s:      return 0.008f * ed::exp2(2.9069f * u);      // 8 ms to 60 ms
        case FxCurve::retune_s:      return 0.001f * ed::exp2(8.6439f * u);      // 1 ms to 400 ms
        case FxCurve::ring_hz:       return 20.0f * ed::exp2(7.9658f * u);       // 20 Hz to 5 kHz
        case FxCurve::shift_hz: {
            const int b = byte > 127 ? 127 : byte;
            const float t = b <= 64 ? float(b - 64) * (1.0f / 64.0f) : float(b - 64) * (1.0f / 63.0f);
            return 2000.0f * t * (t < 0.0f ? -t : t);                            // +-2 kHz, fine near 0
        }
        case FxCurve::grain_s:       return 0.015f * ed::exp2(4.7370f * u);      // 15 ms to 400 ms
        case FxCurve::pitch_st:      return float((int(byte > 127 ? 127 : byte) * 49) / 128 - 24);
        case FxCurve::gate_pat:      return float((int(byte > 127 ? 127 : byte) * 9) / 128);
        case FxCurve::wave4:         return float((int(byte > 127 ? 127 : byte) * 4) / 128);
        case FxCurve::note61:        return float(36 + (int(byte > 127 ? 127 : byte) * 61) / 128);
    }
    return 0.0f;
}

int fx_curve_steps(uint8_t field) {
    switch (FxCurve(field)) {
        case FxCurve::lift: case FxCurve::motion: case FxCurve::on_off: return 2;
        case FxCurve::slices: return 5;
        case FxCurve::trance_pat: return 8;
        case FxCurve::chord_size: case FxCurve::rotor: return 3;
        case FxCurve::slice_s: return 6;
        case FxCurve::voices: case FxCurve::mode3: case FxCurve::speed3: return 3;
        case FxCurve::mode4: case FxCurve::pattern4: case FxCurve::cab4: case FxCurve::wave4: return 4;
        case FxCurve::pitch_st: return 49;
        case FxCurve::gate_pat: return 9;
        case FxCurve::note61: return 61;
        case FxCurve::stages: return 5;
        case FxCurve::taps: return 7;
        case FxCurve::key13: return 13;
        case FxCurve::scale_sel: return kScaleCount;
        case FxCurve::degree: case FxCurve::interval15: return 15;
        default: return 0;
    }
}

namespace {
// One click of a parameter: a switch either way, VOICES a voice, a knob a unit; SendField bytes
// step as the sends' do (a TIME a division).
uint8_t fx_byte_step(uint8_t field, uint8_t byte, int delta) {
    if (field < kFxCurveFirst) return send_byte_step(field, byte, delta);
    if (field == uint8_t(FxCurve::on_off)) return delta > 0 ? 127 : (delta < 0 ? 0 : byte);
    if (const int steps = fx_curve_steps(field)) {
        // A value a click, each held at the middle of its share of the travel.
        int v = int(byte > 127 ? 127 : byte) * steps / 128 + (delta > 0 ? 1 : (delta < 0 ? -1 : 0));
        v = v < 0 ? 0 : (v >= steps ? steps - 1 : v);
        return uint8_t(v == steps - 1 ? 127 : (v * 128 + 64) / steps);
    }
    const int v = int(byte) + delta;
    return uint8_t(v < 0 ? 0 : (v > 127 ? 127 : v));
}
}  // namespace

void fx_slot_set_type(FxSlot &slot, FxType type) {
    const FxDesc &d = fx_desc(type);
    const uint8_t feed = slot.feed;   // the routing stays: FEED belongs to the return, not the type
    slot = FxSlot{};
    slot.feed = feed;
    slot.type = uint8_t(int(type) < kFxTypes ? type : FxType::off);
    slot.mix = d.mix_def;
    for (int i = 0; i < kFxParams; i++) slot.p[i] = i < d.nparams ? d.def[i] : 0;
}

bool fx_slot_edit(FxSlot &slot, int field, int v, bool absolute, uint8_t where) {
    const auto clamp127 = [](int x) { return uint8_t(x < 0 ? 0 : (x > 127 ? 127 : x)); };
    switch (field) {
        case int(FxField::type): {
            FxType t = absolute ? FxType(v >= 0 && v < kFxTypes ? v : 0)
                                : fx_type_step(FxType(slot.type < kFxTypes ? slot.type : 0), v, where);
            if (!(fx_desc(t).where & where)) t = FxType::off;
            if (uint8_t(t) != slot.type) fx_slot_set_type(slot, t);
            return true;
        }
        case int(FxField::bypass):
            slot.bypass = absolute ? uint8_t(v != 0) : uint8_t(v != 0 ? !slot.bypass : slot.bypass);
            return true;
        case int(FxField::mix):
            slot.mix = clamp127(absolute ? v : int(slot.mix) + v);
            return true;
        case int(FxField::feed):
            slot.feed = clamp127(absolute ? v : int(slot.feed) + v);
            return true;
        default: break;
    }
    const int i = field - int(FxField::p0);
    if (i < 0 || i >= kFxParams) return false;
    const FxDesc &d = fx_desc(slot.type);
    if (i >= d.nparams) return false;
    slot.p[i] = absolute ? clamp127(v) : fx_byte_step(d.field[i], slot.p[i], v);
    return true;
}

// --- the panel (FX4) ------------------------------------------------------------------------------

bool fx_field_stepped(uint8_t field) {
    if (field >= kFxCurveFirst) return fx_curve_steps(field) > 0;
    switch (SendField(field)) {
        case SendField::delay_seconds: case SendField::delay_ping_pong: case SendField::delay_mode:
        case SendField::delay_multiplier: case SendField::reverb_mode:
            return true;
        default: return false;
    }
}

bool fx_field_bipolar(uint8_t field) {
    return field == uint8_t(FxCurve::gain_db) || field == uint8_t(FxCurve::bipolar) ||
           field == uint8_t(FxCurve::interval15) || field == uint8_t(FxCurve::shift_hz) ||
             field == uint8_t(FxCurve::degree) || field == uint8_t(FxCurve::pitch_st);
}

bool fx_slot_turn(FxSlot &slot, int field, int detents, float size, uint8_t where) {
    if (detents == 0) return true;
    const int dir = detents > 0 ? 1 : -1;   // the direction is the detents', the size only how far
    int fine = dir * int(std::fabs(size) * 127.0f + 0.5f);
    if (fine == 0) fine = dir;
    if (field == int(FxField::type)) return fx_slot_edit(slot, field, detents, false, where);
    if (field == int(FxField::bypass)) return fx_slot_edit(slot, field, 1, false, where);
    if (field == int(FxField::mix) || field == int(FxField::feed)) return fx_slot_edit(slot, field, fine, false, where);
    const int i = field - int(FxField::p0);
    if (i < 0 || i >= kFxParams) return false;
    const FxDesc &d = fx_desc(slot.type);
    if (i >= d.nparams) return false;
    if (fx_field_stepped(d.field[i])) return fx_slot_edit(slot, field, detents, false, where);
    // A knob: raw counts (a SendField knob's unit is a count, so its step is the same move).
    const int v = int(slot.p[i]) + fine;
    slot.p[i] = uint8_t(v < 0 ? 0 : (v > 127 ? 127 : v));
    return true;
}

int fx_category_index(FxType type) {
    static constexpr const char *kCats[] = {"DELAY", "REVERB", "MOD", "DRIVE", "FILTER", "DYNAMICS", "SPECIAL"};
    const char *c = fx_desc(type).category;
    for (int i = 0; i < int(sizeof kCats / sizeof kCats[0]); i++)
        if (std::strcmp(c, kCats[i]) == 0) return i;
    return -1;
}

namespace {
void hz_text(float hz, char *out, int n) {
    if (hz >= 999.5f) std::snprintf(out, std::size_t(n), "%.1fkHz", double(hz) * 0.001);
    else std::snprintf(out, std::size_t(n), "%.0fHz", double(hz));
}
void seconds_text(float s, char *out, int n) {
    if (s < 0.9995f) std::snprintf(out, std::size_t(n), "%.0fms", double(s) * 1000.0);
    else if (s < 9.95f) std::snprintf(out, std::size_t(n), "%.1fs", double(s));
    else std::snprintf(out, std::size_t(n), "%.0fs", double(s));
}
void pct_text(float u, char *out, int n) { std::snprintf(out, std::size_t(n), "%d%%", int(u * 100.0f + 0.5f)); }
}  // namespace

void fx_param_text(uint8_t field, uint8_t byte, float beat_seconds, char *out, int n) {
    if (n <= 0) return;
    const float v = fx_param_value(field, byte, beat_seconds);
    if (field < kFxCurveFirst) {
        switch (SendField(field)) {
            case SendField::delay_seconds: std::snprintf(out, std::size_t(n), "%s", delay_division_name(byte)); return;
            case SendField::delay_ping_pong: case SendField::delay_mode: case SendField::reverb_mode:
                std::snprintf(out, std::size_t(n), "%s", v > 0.5f ? "ON" : "OFF");
                return;
            case SendField::delay_multiplier: std::snprintf(out, std::size_t(n), "x%d", int(v)); return;
            case SendField::reverb_decay_s: seconds_text(v, out, n); return;
            case SendField::reverb_high_pass_hz: case SendField::delay_low_cut_hz: hz_text(v, out, n); return;
            case SendField::reverb_size: std::snprintf(out, std::size_t(n), "x%.2f", double(v)); return;
            case SendField::chorus_rate: std::snprintf(out, std::size_t(n), "%.2fHz", double(v)); return;
            case SendField::reverb_drive: std::snprintf(out, std::size_t(n), "x%.1f", double(v)); return;
            case SendField::reverb_low_pass:
                if (byte == 0) std::snprintf(out, std::size_t(n), "OFF");
                else hz_text(v, out, n);
                return;
            default: pct_text(v, out, n); return;   // feedback, tone, levels, wow, diffusion, mod ...
        }
    }
    switch (FxCurve(field)) {
        case FxCurve::unit: case FxCurve::width: case FxCurve::tape_feedback: pct_text(v, out, n); return;
        case FxCurve::pre_ms: case FxCurve::attack_s: case FxCurve::release_s: case FxCurve::flange_s:
            std::snprintf(out, std::size_t(n), v < 0.00995f ? "%.1fms" : "%.0fms", double(v) * 1000.0);
            return;
        case FxCurve::tone_hz: case FxCurve::mid_hz: case FxCurve::cutoff_hz: hz_text(v, out, n); return;
        case FxCurve::huge_decay_s: case FxCurve::space_decay_s: seconds_text(v, out, n); return;
        case FxCurve::lift: std::snprintf(out, std::size_t(n), "+%dst", int(v)); return;
        case FxCurve::motion: std::snprintf(out, std::size_t(n), "%s", v > 0 ? "RANDOM" : "STEPS"); return;
        case FxCurve::slices: {
            constexpr const char *names[] = {"LOOP", "GLITCH", "REVERSE", "MOSAIC", "CLOUD"};
            std::snprintf(out, std::size_t(n), "%s", names[int(v)]);
            return;
        }
        case FxCurve::slice_s: {
            const int i = slice_index(byte);
            std::snprintf(out, std::size_t(n), "%s", i == 0 ? "1/64" : delay_division_name(delay_division_byte(i - 1)));
            return;
        }
        case FxCurve::voices: case FxCurve::stages: std::snprintf(out, std::size_t(n), "%d", int(v)); return;
        case FxCurve::on_off: std::snprintf(out, std::size_t(n), "%s", v > 0.5f ? "ON" : "OFF"); return;
        case FxCurve::gain_db: case FxCurve::thresh_db:
            std::snprintf(out, std::size_t(n), v > -0.05f && v < 0.05f ? "0.0dB" : "%+.1fdB", double(v));
            return;
        case FxCurve::makeup_db: std::snprintf(out, std::size_t(n), "+%.1fdB", double(v)); return;
        case FxCurve::low_cut_hz: case FxCurve::high_cut_hz:
            if (v <= 0.0f) std::snprintf(out, std::size_t(n), "OFF");
            else hz_text(v, out, n);
            return;
        case FxCurve::mode3: {
            static constexpr const char *k[3] = {"LP", "BP", "HP"};
            std::snprintf(out, std::size_t(n), "%s", k[int(v) < 0 ? 0 : (int(v) > 2 ? 2 : int(v))]);
            return;
        }
        case FxCurve::mode4: {
            static constexpr const char *k[4] = {"FUZZ", "CLIP", "FOLD", "RECT"};
            std::snprintf(out, std::size_t(n), "%s", k[int(v) < 0 ? 0 : (int(v) > 3 ? 3 : int(v))]);
            return;
        }
        case FxCurve::drive_gain: std::snprintf(out, std::size_t(n), "+%.0fdB", double(20.0f * std::log10(v > 1.0f ? v : 1.0f))); return;
        case FxCurve::bits: std::snprintf(out, std::size_t(n), "%.1fBIT", double(v)); return;
        case FxCurve::crush_rate_hz:
            if (byte == 0) std::snprintf(out, std::size_t(n), "OFF");
            else hz_text(v, out, n);
            return;
        case FxCurve::bipolar: std::snprintf(out, std::size_t(n), "%+d", int(v * 100.0f + (v < 0.0f ? -0.5f : 0.5f))); return;
        case FxCurve::ratio: std::snprintf(out, std::size_t(n), "%.1f:1", double(v)); return;
        case FxCurve::key13:
            std::snprintf(out, std::size_t(n), "%s", int(v) >= 12 ? "PROJ" : kNoteNames[int(v) < 0 ? 0 : int(v)]);
            return;
        case FxCurve::scale_sel:
            std::snprintf(out, std::size_t(n), "%s", kScaleShort[int(v) < 0 ? 0 : (int(v) >= kScaleCount ? kScaleCount - 1 : int(v))]);
            return;
        case FxCurve::degree: case FxCurve::interval15:
            if (int(v) == 0) std::snprintf(out, std::size_t(n), "%s", field == C(FxCurve::degree) ? "ROOT" : "OFF");
            else std::snprintf(out, std::size_t(n), "%+d", int(v));
            return;
        case FxCurve::taps: std::snprintf(out, std::size_t(n), "%d", int(v)); return;
        case FxCurve::pattern4: {
            static constexpr const char *k[4] = {"EVEN", "RIT", "ACCEL", "RANDOM"};
            std::snprintf(out, std::size_t(n), "%s", k[int(v) < 0 ? 0 : (int(v) > 3 ? 3 : int(v))]);
            return;
        }
        case FxCurve::cab4: {
            static constexpr const char *k[4] = {"OFF", "1X12", "4X12", "BASS"};
            std::snprintf(out, std::size_t(n), "%s", k[int(v) < 0 ? 0 : (int(v) > 3 ? 3 : int(v))]);
            return;
        }
        case FxCurve::speed3: {
            static constexpr const char *k[3] = {"1/2", "1/4", "1/8"};
            std::snprintf(out, std::size_t(n), "%s", k[int(v) < 0 ? 0 : (int(v) > 2 ? 2 : int(v))]);
            return;
        }
        case FxCurve::double_s: std::snprintf(out, std::size_t(n), "%.0fms", double(v) * 1000.0); return;
        case FxCurve::retune_s: seconds_text(v, out, n); return;
        case FxCurve::ring_hz: hz_text(v, out, n); return;
        case FxCurve::shift_hz: std::snprintf(out, std::size_t(n), v > -0.5f && v < 0.5f ? "0Hz" : "%+.0fHz", double(v)); return;
        case FxCurve::grain_s: std::snprintf(out, std::size_t(n), "%.0fms", double(v) * 1000.0); return;
        case FxCurve::pitch_st: std::snprintf(out, std::size_t(n), int(v) == 0 ? "0st" : "%+dst", int(v)); return;
        case FxCurve::chord_size: std::snprintf(out, std::size_t(n), "%d", int(v)); return;
        case FxCurve::vowel: {
            constexpr char names[] = "AEIOU";
            const int a = int(v);
            if (a == 4 || v - a < 0.02f) std::snprintf(out, std::size_t(n), "%c", names[a]);
            else std::snprintf(out, std::size_t(n), "%c-%c %d%%", names[a], names[a+1], int((v-a)*100));
            return;
        }
        case FxCurve::rotor: {
            constexpr const char *names[] = {"BRAKE", "SLOW", "FAST"};
            std::snprintf(out, std::size_t(n), "%s", names[int(v)]);
            return;
        }
        case FxCurve::trance_pat:
        case FxCurve::gate_pat:
            if (int(v) == 0) std::snprintf(out, std::size_t(n), "GATE");
            else std::snprintf(out, std::size_t(n), "PAT %d", int(v));
            return;
        case FxCurve::wave4: {
            static constexpr const char *k[4] = {"SINE", "TRI", "SQR", "SAW"};
            std::snprintf(out, std::size_t(n), "%s", k[int(v) < 0 ? 0 : (int(v) > 3 ? 3 : int(v))]);
            return;
        }
        case FxCurve::note61: std::snprintf(out, std::size_t(n), "%s%d", kNoteNames[int(v) % 12], int(v) / 12 - 1); return;
    }
    pct_text(curve_unit(byte), out, n);
}

// --- the pool -------------------------------------------------------------------------------------

FxPool::FxPool() {
    int k = 0;
    const auto put = [&](FxEngine *engine, FxType type) {
        engines_[k++] = engine;
        if (engine) engine->type = type;
    };
    for (int i = 0; i < kDigital; i++) put(new (std::nothrow) DigitalFx, FxType::digital);
    for (int i = 0; i < kLong; i++) put(new (std::nothrow) LongFx, FxType::long_delay);
    for (int i = 0; i < kHall; i++) put(new (std::nothrow) HallFx, FxType::hall);
    for (int i = 0; i < kChorus; i++) put(new (std::nothrow) ChorusFx, FxType::chorus);
    for (int i = 0; i < kTape; i++) put(make_tape_fx(), FxType::tape);
    for (int i = 0; i < kPlate; i++) put(make_plate_fx(), FxType::plate);
    for (int i = 0; i < kSpace; i++) put(make_space_fx(), FxType::space);
    for (int i = 0; i < kEnsemble; i++) put(make_ensemble_fx(), FxType::ensemble);
    const auto add = [&](int count, FxType t) {
        for (int i = 0; i < count; i++) put(make_insert_fx(t), t);
    };
    add(kFlanger, FxType::flanger);
    add(kPhaser, FxType::phaser);
    add(kTremolo, FxType::tremolo);
    add(kDrive, FxType::drive);
    add(kDistort, FxType::distort);
    add(kCrush, FxType::crush);
    add(kEq, FxType::eq);
    add(kAutofilt, FxType::autofilt);
    add(kComp, FxType::comp);
    const auto add_colour = [&](int count, FxType t) {
        for (int i = 0; i < count; i++) put(make_colour_fx(t), t);
    };
    add_colour(kMultitap, FxType::multitap);
    add_colour(kAmp, FxType::amp);
    add_colour(kHalf, FxType::half);
    add_colour(kVinyl, FxType::vinyl);
    const auto add_vocal = [&](int count, FxType t) {
        for (int i = 0; i < count; i++) put(make_vocal_fx(t), t);
    };
    add_vocal(kDoubler, FxType::doubler);
    add_vocal(kTune, FxType::tune);
    add_vocal(kHarmony, FxType::harmony);
    const auto add_p2 = [&](int count, FxType t) {
        for (int i = 0; i < count; i++) put(make_phase2_fx(t), t);
    };
    add_p2(kDub, FxType::dub);
    add_p2(kReverse, FxType::reverse_delay);
    add_p2(kRoom, FxType::room);
    add_p2(kSpring, FxType::spring);
    add_p2(kGated, FxType::gated);
    add_p2(kTapeSat, FxType::tape_sat);
    add_p2(kComb, FxType::comb);
    add_p2(kGate, FxType::gate);
    add_p2(kTransient, FxType::transient);
    add_p2(kRing, FxType::ring);
    add_p2(kShift, FxType::shifter);
    add_p2(kStutter, FxType::stutter);
    add_p2(kGrain, FxType::grain);
    for (FxType t : {FxType::huge, FxType::shimmer, FxType::night, FxType::mosaic})
        for (int i = 0; i < kAtmosPerType; ++i) put(make_atmos_fx(t), t);
    for (FxType t : {FxType::rotary, FxType::folder, FxType::cassette, FxType::resonator, FxType::vocoder,
                     FxType::vowel, FxType::barber, FxType::spectral, FxType::squash, FxType::trance, FxType::midside}) {
        const int copies = t == FxType::spectral ? kSpectral : t == FxType::vocoder ? kVocoder : kStudioPerType;
        for (int i = 0; i < copies; ++i) put(make_studio_fx(t), t);
    }
    for (FxEngine *e : engines_) {
        if (!e) continue;   // init reports an incomplete pool
        e->sidechain = &sidechain_;
        e->key = key_;
        e->clock = &clock_;
    }
}

FxPool::~FxPool() {
    for (FxEngine *e : engines_) delete e;
}

bool FxPool::init(float sample_rate) {
    bytes_ = 0;
    RingSpan spans[16];
    for (FxEngine *e : engines_) {
        if (!e || !e->init(sample_rate)) return false;
        e->taken = false;
        const int n = e->rings(spans);
        for (int i = 0; i < n; i++) bytes_ += spans[i].floats * sizeof(float);
    }
    return true;
}

FxEngine *FxPool::take(FxType type) {
    for (FxEngine *e : engines_) {
        if (e->type != type || e->taken || e->dirty) continue;
        e->taken = true;
        return e;
    }
    return nullptr;
}

void FxPool::give(FxEngine *engine, bool dirty) {
    if (engine == nullptr) return;
    engine->taken = false;
    engine->dirty = engine->dirty || dirty;
}

bool FxPool::clear_step(std::size_t budget) {
    while (budget > 0) {
        if (clearing_ < 0) {
            for (int i = 0; i < kEngines && clearing_ < 0; i++)
                if (engines_[i]->dirty && !engines_[i]->taken) clearing_ = i;
            if (clearing_ < 0) return false;
            span_ = 0;
            off_ = 0;
        }
        FxEngine *e = engines_[clearing_];
        RingSpan spans[16];
        const int n = e->rings(spans);
        if (span_ >= n) {
            e->reset_state();
            e->dirty = false;
            clearing_ = -1;
            continue;
        }
        const RingSpan &sp = spans[span_];
        const std::size_t left = sp.floats - off_;
        const std::size_t m = left < budget ? left : budget;
        std::memset(sp.data + off_, 0, sizeof(float) * m);
        off_ += m;
        budget -= m;
        if (off_ >= sp.floats) {
            span_++;
            off_ = 0;
        }
    }
    return true;
}

int FxPool::free_of(FxType type) const {
    int n = 0;
    for (const FxEngine *e : engines_) n += e->type == type && !e->taken && !e->dirty ? 1 : 0;
    return n;
}

// --- one slot ------------------------------------------------------------------------------------
//
// An engine goes back to the pool only once its wet is out and its tail has run (so it comes back
// quiet: a slot never takes an engine that still rings with another slot's sound). The lines hold
// sound below -60 dB then, as a send's do when it stops (buses.cpp, "how long each send keeps
// running").

namespace {
// A block's parameter change that is dipped through (FxUnit::set) rather than given to the engine at
// once: a preset or a drag, not a Q-Link's turn.
constexpr int kJump = 24;
constexpr float kGlide = 0.45f, kSnap = 1.0e-4f;   // InsertChain::glide's: about 20 ms to settle
float glide(float now, float to) {
    const float moved = now + kGlide * (to - now);
    const float gap = moved - to;
    return gap < kSnap && gap > -kSnap ? to : moved;
}
// How far a slot's parameters move in one block: the counts of the continuous bytes added up. A stepped
// byte of an FxCurve (a mode, a count of voices or taps, a switch) that changes counts a whole kJump: the
// engines cut from one to the other. A division of TIME counts nothing: the engines glide a time themselves.
int param_jump(FxType type, const uint8_t *to, const uint8_t *from) {
    const FxDesc &d = fx_desc(type);
    int jump = 0;
    for (int i = 0; i < d.nparams && i < kFxParams; i++) {
        if (i == 4 && fx_has_hold(type)) continue;   // latch the current tail without a wet dip
        const int delta = to[i] > from[i] ? to[i] - from[i] : from[i] - to[i];
        if (d.field[i] >= kFxCurveFirst && fx_field_stepped(d.field[i])) jump += delta != 0 ? kJump : 0;
        else if (!fx_field_stepped(d.field[i])) jump += delta;
    }
    return jump;
}
bool block_silent(const float *x, int n) {
    for (int i = 0; i < n; i++)
        if (x[i] != 0.0f) return false;
    return true;
}
}  // namespace

void FxUnit::set(const FxSlot &slot, float beat_seconds, FxPool &pool, bool return_slot) {
    const bool type_ok = slot.type != 0 && slot.type < kFxTypes;
    const FxType want = type_ok ? FxType(slot.type) : FxType::off;
    // A bypassed insert is inaudible after its wet fade. Reclaim it even if the
    // slot keeps its type. Returns deliberately keep playing their wet tails.
    const bool bypassed_insert = slot.bypass && !return_slot && !held_;
    if (engine_ != nullptr && (engine_->type != want || bypassed_insert) && wet_now_ == 0.0f) {
        pool.give(engine_, dirty_);   // faded out: back, cleared over the next blocks if it holds sound
        engine_ = nullptr;
        heard_ = false;
        dirty_ = false;
        tail_ = 0;
    }
    refused_ = false;
    if (engine_ == nullptr && want != FxType::off && slot.bypass == 0) {
        engine_ = pool.take(want);
        refused_ = engine_ == nullptr;
        if (engine_ != nullptr) {
            engine_->set(slot.p, beat_seconds, true);
            std::memcpy(heard_p_, slot.p, sizeof heard_p_);
            heard_ = true;
            wet_now_ = 0.0f;
            dry_now_ = 1.0f;
            in_now_ = 0.0f;   // a new engine's lines are empty: its input fades in, so a delayed copy
                              // of it starts from nothing rather than at the signal's level
            tail_ = 0;
        }
    }
    on_ = engine_ != nullptr && engine_->type == want && slot.bypass == 0;
    if (engine_ != nullptr && on_) {
        if (dip_) {
            // The wet is out: the new bytes go in all at once, unheard, and the wet comes back.
            if (wet_now_ == 0.0f) {
                engine_->set(slot.p, beat_seconds, true);
                std::memcpy(heard_p_, slot.p, sizeof heard_p_);
                dip_ = false;
            }
        } else if (heard_ && param_jump(want, slot.p, heard_p_) >= kJump) {
            dip_ = true;   // a preset, or a drag across the knob: not to be given to the engine in one block
        } else if (!heard_ || !(slot == want_) || beat_seconds != beat_s_) {
            engine_->set(slot.p, beat_seconds, tail_ == 0);
            std::memcpy(heard_p_, slot.p, sizeof heard_p_);
            heard_ = true;
            // A shorter decay, or a FREEZE let go: the ring left is at most the new one.
            if (tail_ > engine_->tail_blocks()) tail_ = engine_->tail_blocks();
        }
    } else {
        dip_ = false;
    }
    want_ = slot;
    beat_s_ = beat_seconds;
    const int mix = slot.mix > 127 ? 127 : slot.mix;
    if (!on_ && engine_ != nullptr && engine_->type == want && fx_has_hold(want) && heard_p_[4]) {
        heard_p_[4] = 0;   // let the frozen tail decay, keeping the project's switch
        engine_->set(heard_p_, beat_seconds, false);
    }
    if (!on_ && return_slot && engine_ != nullptr && engine_->type == want) {
        // A return bypassed: its feed stops and what it holds rings out at its LEVEL.
        dry_to_ = 1.0f;
        wet_to_ = float(mix) * (1.0f / 127.0f);
    } else if (!on_) {
        dry_to_ = 1.0f;
        wet_to_ = 0.0f;
    } else if (return_slot) {
        dry_to_ = 1.0f;   // unused: a return adds its wet
        wet_to_ = float(mix) * (1.0f / 127.0f);
    } else if (fx_desc(want).processor) {
        // A processor: MIX crossfades, 127 the effect alone.
        wet_to_ = float(mix) * (1.0f / 127.0f);
        dry_to_ = 1.0f - wet_to_;
    } else {
        // MIX: dry and wet both full at 64 (exactly), the dry going out above it, the wet below.
        dry_to_ = mix <= 64 ? 1.0f : float(127 - mix) * (1.0f / 63.0f);
        wet_to_ = mix >= 64 ? 1.0f : float(mix) * (1.0f / 64.0f);
    }
    // A dip: the wet goes out (the dry in, on an insert), the bytes change unheard, the wet comes back.
    if (dip_) {
        wet_to_ = 0.0f;
        if (!return_slot) dry_to_ = 1.0f;
    }
}

// The input of the engine for this block. `feeding`: the input is to be heard (a type on, or an insert
// whose wet is still fading out); else it fades to nothing. The gain moves as the others do (ramp_gains)
// and is a straight wire while it is 1, so a slot that has settled costs nothing.
void FxUnit::engine_input(const float *&in_l, const float *&in_r, bool feeding, int n) {
    const float to = feeding ? 1.0f : 0.0f;
    const float from = in_now_;
    const float next = glide(from, to);
    in_now_ = next;
    if (from == 1.0f && next == 1.0f) return;
    const float step = (next - from) * ed::reciprocal(float(n));
    float g = from;
    for (int i = 0; i < n; i++) {
        g += step;
        in_a_[i] = g * in_l[i];
        in_b_[i] = g * in_r[i];
    }
    in_l = in_a_;
    in_r = in_b_;
}

void FxUnit::ramp_gains(int n, float &dry_from, float &dry_step, float &wet_from, float &wet_step) {
    if (n != ramp_n_) {
        ramp_n_ = n;
        inv_n_ = ed::reciprocal(float(n));
    }
    const float dry_next = glide(dry_now_, dry_to_), wet_next = glide(wet_now_, wet_to_);
    dry_from = dry_now_;
    wet_from = wet_now_;
    dry_step = (dry_next - dry_now_) * inv_n_;
    wet_step = (wet_next - wet_now_) * inv_n_;
    dry_now_ = dry_next;
    wet_now_ = wet_next;
}

void FxUnit::process_insert(float *left, float *right, int n) {
    if (!running() || n <= 0 || held_) {
        dry_now_ = 1.0f;   // nothing runs: a straight wire
        return;
    }
    // Fed while it is the type wanted, not bypassed, and the block holds sound; else it rings out
    // on silence, and once rung out and settled it is skipped.
    // An insert leaving (OFF, bypass, another type) goes on being fed while its wet fades out: a
    // processor's wet is the signal itself (DRIVE, EQ, COMP ...), so cutting its input would cut the
    // signal in the blocks of the fade, a click. The fade is the 20 ms of ramp_gains; once the wet is
    // out the engine is given back (FxUnit::set), cleared over the next blocks.
    const bool leaving = !on_ && wet_now_ > 0.0f && wet_to_ == 0.0f;
    const bool fed = (on_ || leaving) && (!block_silent(left, n) || !block_silent(right, n));
    const bool feeding = on_ || leaving;
    // Silence in: the input's gain still moves, so a hit after a quiet start is not faded in.
    if (!fed) in_now_ = glide(in_now_, feeding ? 1.0f : 0.0f);
    if (!fed && tail_ == 0 && wet_now_ == wet_to_ && dry_now_ == dry_to_) {
        if (dry_now_ != 1.0f) {
            for (int i = 0; i < n; i++) {
                left[i] *= dry_now_;
                right[i] *= dry_now_;
            }
        }
        return;
    }
    std::memset(wet_l_, 0, sizeof(float) * std::size_t(n));
    std::memset(wet_r_, 0, sizeof(float) * std::size_t(n));
    if (fed) {
        const float *il = left, *ir = right;
        engine_input(il, ir, feeding, n);
        engine_->process(il, ir, wet_l_, wet_r_, n, 1.0f);
        tail_ = engine_->tail_blocks();
        dirty_ = true;
    } else {
        std::memset(in_r_, 0, sizeof(float) * std::size_t(n));
        engine_->process(in_r_, in_r_, wet_l_, wet_r_, n, 1.0f);
        if (tail_ > 0 && !engine_->holds()) tail_--;
    }
    float dg, ds, wg, ws;
    ramp_gains(n, dg, ds, wg, ws);
    if (listen_) listen_->before(left, right, n);
    for (int i = 0; i < n; i++) {
        dg += ds;
        wg += ws;
        left[i] = dg * left[i] + wg * wet_l_[i];
        right[i] = dg * right[i] + wg * wet_r_[i];
    }
    if (listen_) listen_->after(left, right, n);
}

bool FxUnit::process_add(const float *in_l, const float *in_r, float *out_l, float *out_r, int n) {
    if (!running() || n <= 0 || held_) return false;
    // A slot let go (bypass, another type) hears its input fade out over the glide rather than stop: a
    // type with no tail (FLANGER, COMB, RING ...) would otherwise cut off.
    const bool fed = (on_ || in_now_ > 0.0f) && (!block_silent(in_l, n) || !block_silent(in_r, n));
    if (!fed) in_now_ = glide(in_now_, on_ ? 1.0f : 0.0f);   // silence in: the gain still moves
    if (!fed && tail_ == 0 && wet_now_ == wet_to_) return false;
    std::memset(wet_l_, 0, sizeof(float) * std::size_t(n));
    std::memset(wet_r_, 0, sizeof(float) * std::size_t(n));
    if (fed) {
        // The engines want two inputs that do not alias (enaga's delay): a mono bus is copied.
        const float *l = in_l, *r = in_r;
        if (in_r == in_l) {
            std::memcpy(in_r_, in_l, sizeof(float) * std::size_t(n));
            r = in_r_;
        }
        engine_input(l, r, on_, n);
        engine_->process(l, r, wet_l_, wet_r_, n, 1.0f);
        tail_ = engine_->tail_blocks();
        dirty_ = true;
    } else {
        std::memset(in_r_, 0, sizeof(float) * std::size_t(n));
        engine_->process(in_r_, in_r_, wet_l_, wet_r_, n, 1.0f);
        if (tail_ > 0 && !engine_->holds()) tail_--;
    }
    float dg, ds, wg, ws;
    ramp_gains(n, dg, ds, wg, ws);
    for (int i = 0; i < n; i++) {
        wg += ws;
        out_l[i] += wg * wet_l_[i];
        out_r[i] += wg * wet_r_[i];
    }
    return true;
}

int FxUnit::rings(RingSpan *out) {
    if (engine_ == nullptr || !dirty_) return 0;
    dirty_ = false;
    tail_ = 0;
    return engine_->rings(out);
}

void FxUnit::after_clear() {
    if (engine_ != nullptr) engine_->reset_state();
}

void FxUnit::heal() {
    if (engine_ != nullptr) engine_->clear();
    if (!(dry_now_ == dry_now_)) dry_now_ = dry_to_;
    if (!(wet_now_ == wet_now_)) wet_now_ = 0.0f;
    tail_ = 0;
}

void FxUnit::release(FxPool &pool) {
    if (engine_ != nullptr) pool.give(engine_, dirty_);
    engine_ = nullptr;
    heard_ = false;
    want_ = FxSlot{};
    on_ = refused_ = dirty_ = false;
    dry_now_ = dry_to_ = 1.0f;
    wet_now_ = wet_to_ = 0.0f;
    tail_ = 0;
}

}  // namespace kern::mach
