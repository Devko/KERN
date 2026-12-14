// KERN machine SDK: the one header a machine includes (docs/concept/52-machine-sdk.md, ADR-0012
// stage B). Read the how-to first; this file is the reference for what a machine may use and the
// rules it keeps.
//
// A machine is a class behind `mach::Machine` (machines/track.hpp) plus a descriptor in the
// registry (core/machines.hpp). Machines are compiled into KERN: there are no binary plugins
// (ADR-0012), so every machine is reviewed, built with the card and measured by the harness
// (tests/test_machine_contract.cpp) before it merges.
//
// --- the rules -------------------------------------------------------------------------------
//
// These hold for every method the engine calls on the audio thread: prepare, trigger, release,
// release_all, kill_all, set_pitch_mod, set_tick_frames, render_add, render_add_stereo, active.
//
//   1. No allocation, no file, no lock, no system call, no exception, no RTTI. All memory is
//      taken in init(), which the engine calls once, before audio starts (engine/machine_bank.cpp).
//      The harness replaces operator new and fails the machine if render calls it.
//   2. No division in a per-sample loop (take a reciprocal in prepare, or enaga::dsp::reciprocal
//      once a block), no `std::` math in a per-sample loop (use enaga::dsp::exp2, sin_turns,
//      tanh, ...: they are fast and the same on x86 and ARM, so goldens do not move).
//   3. render_add ADDS into the buffer. It never clears it, and it writes only [0, frames).
//   4. A machine that is not sounding costs nothing measurable: render_add returns at once, and
//      active() says false as soon as the last voice and its tail are silent. The mixer skips an
//      inactive track.
//   5. Every output is finite for every parameter byte 0-127 and every note 0-127, and bounded
//      (the harness drives 16 random parameter sets at full velocity). Clamp what a knob can
//      push to infinity: feedback, resonance, a delay time, a phase increment.
//   6. The same trigs and parameters give the same samples (no clock, no address-dependent
//      state, a private seeded noise source), so a render is reproducible and goldens work.
//   7. Parameters are read once a block, in prepare(): turn the 16 bytes (TrackParams) into the
//      numbers the voices use (Settings::make). A note already sounding keeps what it started
//      with unless the knob is meant to move it (a filter cutoff does, a pluck's pick position
//      does not).
//   8. A note arrives as a Trig: `frame` is where in the block it starts, `gate_frames` how long
//      it is held (0 none), `held` that a release() will come. A machine with no sustain ignores
//      the gate and lets its own envelope end the note.
//
// --- what a machine returns to the engine ----------------------------------------------------
//
//   used_params()    how many of the 16 knobs are real (the UI greys the rest), usually 8
//   param_name(i)    three characters for each of the 16, "---" for an unused one; the font has
//                    upper case and digits only
//   envelope_now()   optional: the loudest note's stage and level, for the EDIT page's dot
//   set_pitch_mod    optional: semitones from the track's LFO or VariSpeed; the default keeps a
//                    ratio for machines that scale a frequency by it
//
// A polyphonic machine derives from `PolyPool<Derived, Voice>` (polypool.hpp), which does the slot
// bookkeeping (allocate, retrigger, steal the quietest, gates, pending trigs, WID's spread and
// unison) once for every machine; it asks the machine for `begin`, `step` and `sustains`. A mono
// machine derives from `Machine` directly (machines/acid.hpp is the short example), and a machine
// that is not a voice pool (SAMPLER, LOOP, GRAIN, NOISE) derives from `PolyMachine` and answers
// the budget questions itself.
#pragma once

#include <cstdint>

#include <enaga/dsp.hpp>

#include "../kern_abi.h"   // KERN_BLOCK_FRAMES, KERN_CLOCK_PPQN
#include "../polypool.hpp"
#include "../track.hpp"

namespace kern::mach {

// The machine API's version. A change that makes an existing machine fail to build (a method
// added to Machine without a default, a field renamed) raises it, and docs/concept/52 says what
// moved. Machines written against 1 need nothing else.
constexpr int kMachineApiVersion = 1;

// Small helpers machines kept rewriting. Header-only, no state, no allocation; the same results
// on every target. (KEYS has older copies of a few in `keys::`; they stay as they are.)
namespace sdk {

// An exponential knob: lo at byte 0, lo * 2^octaves at byte 127.
inline float curve(float lo, float octaves, uint8_t value) {
    return lo * enaga::dsp::exp2(octaves * float(value) * (1.0f / 127.0f));
}
inline float clamp01(float x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); }

// Hz of a MIDI note, fractional notes allowed (pitch bend, tuning, unison).
inline float note_hz(float note) { return 440.0f * enaga::dsp::semitones(note - 69.0f); }

// One-pole low-pass coefficient for a corner in Hz: y += k (x - y).
inline float lp_coef(float hz, float rate) {
    const float c = 1.0f - enaga::dsp::exp2(-9.0647f * hz / rate);   // 1 - e^(-2 pi fc / fs)
    return c < 0.0f ? 0.0f : (c > 1.0f ? 1.0f : c);
}

// A per-sample multiplier that takes a decaying amplitude down 60 dB in `seconds`.
inline float t60_mul(float seconds, float rate) {
    const float n = seconds * rate;
    return n < 1.0f ? 0.0f : enaga::dsp::exp2(-9.9658f / n);
}

// White noise, -1 .. 1 (xorshift32 on a state the voice owns; never 0).
inline float noise(uint32_t &s) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return float(int32_t(s)) * (1.0f / 2147483648.0f);
}

// A PolyBLEP saw at phase `p` (0..1) advanced by `dt` (frequency / rate; keep it below 0.5):
// -1 .. 1, band-limited.
inline float blep_saw(float &p, float dt) {
    float y = 2.0f * p - 1.0f;
    if (p < dt) {
        const float t = p / dt;
        y -= t + t - t * t - 1.0f;
    } else if (p > 1.0f - dt) {
        const float t = (p - 1.0f) / dt;
        y -= t * t + t + t + 1.0f;
    }
    p += dt;
    p -= p >= 1.0f ? 1.0f : 0.0f;
    return y;
}

// Flushes what would become a denormal (a decaying filter or delay state) to 0. Call it on the
// state a loop feeds back, once a sample or once a block.
inline float flush(float x) { return (x > -1e-20f && x < 1e-20f) ? 0.0f : x; }

}  // namespace sdk

}  // namespace kern::mach
