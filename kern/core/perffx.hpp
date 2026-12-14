// The performance mixer: sixteen effects on VALUE (push VALUE + STEP 1-16).
//
// Roland, 2026-11-23, after modbang's Octatrack Performance Mixer: a template whose crossfader
// blends the dry mix into one of sixteen effect "scenes", the sixteenth being a master looper.
// STRATA's VALUE becomes that crossfader. Push VALUE + a STEP picks an effect, VALUE turns its
// AMOUNT (0 dry ... 127 the whole effect), and only one effect plays at a time. Slot 16 is the
// looper (dsp/looper.hpp), which keeps its mix when an effect is picked over it.
//
// This file is the pure half: which effect a slot is, its name, and what an amount means as a
// set of overrides on things the engine already has (the DJ filter, the sends, the kill EQ,
// the track faders, the tape stop, the delay freeze) plus the depths of the master effects
// dsp/masterfx.hpp adds. Slot 13, the scene morph, is no effect at all: the app turns the morph
// with it, the one PERFORM's VALUE turns (backlog D2), so it plans nothing here. The engine applies the plan at control rate, over the kit and under
// nothing: none of it touches the project, so letting go needs no memory of what was there.
//
// ## At rest it lets go
//
// Amount 0 is a plan that overrides nothing, the same rule as the scene morph and the macros
// (docs/CONTROLS.md): turning VALUE back to 0 is the dry mix, and the knobs own the sound.
//
// core/ includes no Enaga header; the units here are the project's bytes and plain floats.
#pragma once

#include <cstdint>

namespace kern {

// The sixteen slots, as STEP 1-16. Serialized nowhere (the mixer is live state, and no project
// file holds a slot or an amount), so free to renumber and an old project loads the same; but
// docs/CONTROLS.md and the help list them in this order. Slot 7 was STUTTER (the REPEAT pad
// keeps it) and 13 FLANGER until 2026-11-25 (backlog D2, CHANGELOG "Gestures that moved").
enum class PerfFx : uint8_t {
    none = 0,
    lp_sweep,       //  1 the DJ filter's low-pass side
    hp_sweep,       //  2 its high-pass side
    hp_riser,       //  3 a resonant high-pass into the reverb
    echo_riser,     //  4 every track into the delay (half send), feedback climbing, dry mix dipping
    echo_freeze,    //  5 into the delay, which freezes near the top
    reverb_wash,    //  6 every track into a longer reverb, dry mix dipping
    mute_bus,       //  7 every track faded out, the delay and reverb ringing on
    tape_stop,      //  8 the tape stop, past a quarter of the way
    bass_kill,      //  9 the kill EQ's LOW band
    pump,           // 10 a sidechain-style dip on every beat
    crush,          // 11 bit and rate reduction
    noise_riser,    // 12 white noise, rising in level and pitch
    morph,          // 13 the scene morph (the app's, not a plan)
    gate,           // 14 a sixteenth-note chopper
    build,          // 15 high-pass, echo and noise together
    looper,         // 16 the master looper (dsp/looper.hpp)
    count
};

constexpr int kPerfSlots = 16;
constexpr uint8_t kPerfAmountMax = 127;
// Which slot is the looper, 1-based like the STEP keys.
constexpr int kLooperSlot = int(PerfFx::looper);

// The slot a STEP key (0-15) picks, and back.
constexpr PerfFx perf_fx_for_step(int step) {
    return step >= 0 && step < kPerfSlots ? PerfFx(step + 1) : PerfFx::none;
}

// Up to 12 characters for the screen, in Enaga's font ("ECHO RISER"). "OFF" for none.
const char *perf_fx_name(PerfFx fx);
// Five characters, for the help and the STEP-key legend ("ECHO").
const char *perf_fx_short(PerfFx fx);

// What one effect at one amount does. Every field's "leave it" value is the default, so a
// default-constructed plan is the dry mix and the engine applies a plan without asking which
// effect made it.
struct PerfPlan {
    // The DJ filter, -1 full low-pass ... +1 full high-pass. Used when `dj_on`.
    bool dj_on = false;
    float dj = 0.0f;
    // Every track's send A (delay) and send B (reverb) raised to at least this byte (0-127).
    uint8_t send_delay = 0;
    uint8_t send_reverb = 0;
    // The delay's feedback raised to at least this (0-0.95); 0 leaves it.
    float delay_feedback = 0.0f;
    // The reverb's decay raised to at least this, in seconds; 0 leaves it.
    float reverb_decay_s = 0.0f;
    // The delay freeze held (dsp/freeze.hpp).
    bool delay_freeze = false;
    // The tape stop held (dsp/tapestop.hpp).
    bool tape_stop = false;
    // Every track's fader scaled by this (1 as set ... 0 silent). The sends are post-fader, so
    // their feeds fade with it and the delay and reverb ring out what they already hold: the
    // MUTE BUS (CyDrums' P5).
    float tracks = 1.0f;
    // The kill EQ's LOW band lowered to at most this gain (1 flat ... 0 a kill).
    float eq_low = 1.0f;
    // The master effects (dsp/masterfx.hpp), each 0 off ... 1 the whole effect.
    float pump = 0.0f;
    float crush = 0.0f;
    float noise = 0.0f;
    float gate = 0.0f;

    bool operator==(const PerfPlan &) const = default;
};

// The plan for `fx` at `amount` (0-127). The looper, the morph and none give the dry plan: the
// looper's mix and the morph's position are not overrides, they are their own.
PerfPlan perf_plan(PerfFx fx, uint8_t amount);

// The panic (STOP twice, engine/panic.cpp) lets go of an effect that keeps sound going after its
// input stops: one that feeds or lengthens the sends (the risers, the echo freeze, the wash, the
// build), adds noise, or holds the tape stop. The filters, the kill, the mute bus, the pump, the
// crush and the gate only shape what plays, so they stay. Read off the effect's plan at full
// amount, so a new effect is sorted without a list to keep.
bool perf_fx_panic_off(PerfFx fx);

// A slot VALUE turns that is not an effect: the looper (its mix) and the morph (its position).
// Picking one leaves the effect that was up where it is.
constexpr bool perf_fx_is_control(PerfFx fx) {
    return fx == PerfFx::looper || fx == PerfFx::morph;
}

// --- FX GLIDE: a button's jump rides instead of cutting ----------------------------------
//
// The engine smooths every depth over about 11 ms (dsp/masterfx.cpp): click-free, but a cut.
// A jump that comes from a BUTTON (a tap on VALUE, push VALUE + CLR, a slot change, leaving
// the looper, a LOCK jump) rides there over a musical length instead, the FUNC menu's FX GLIDE.
// Turning VALUE is already a ride the hand makes, so it never glides. FUNC held makes any of
// them a hard cut again, for a drop.

enum class PerfGlide : uint8_t { off = 0, sixteenth, beat, bar, count };
constexpr PerfGlide kPerfGlideDefault = PerfGlide::beat;

// "OFF", "1/16", "1 BEAT", "1 BAR".
const char *perf_glide_name(PerfGlide glide);

// The glide's length in ms at `bpm` (clamped to 20-300). 0 for OFF.
uint32_t perf_glide_ms(PerfGlide glide, float bpm, float bar_beats = 4.0f);   // SQ13: bar_beats = the bar in quarter notes (bar16 / 4)

// A ride back to rest (to amount 0: a let-go, a reset, a new slot over the old one) is shorter:
// FX GLIDE but at most a 1/16 at `bpm`, so a release clears in time for the next beat while a
// ride in keeps its length (Roland on the unit, 2026-11-25). 0 for OFF, as above.
uint32_t perf_release_ms(PerfGlide glide, float bpm, float bar_beats = 4.0f);

// One ride, from the effect and amount the engine has now to a target. Rides run in the UI
// (it owns the amount, as it owns the morph), which posts each new value as it comes.
struct PerfRide {
    PerfFx from_fx = PerfFx::none;
    uint8_t from_amount = 0;
    PerfFx to_fx = PerfFx::none;
    uint8_t to_amount = 0;
    uint32_t length_ms = 0;
};

// Where a ride is `elapsed_ms` in. The rule, so a slot change never jumps:
//   - to amount 0 (a let-go, or a new slot picked at 0): the old effect rides down over the
//     whole length, and the new slot is set, at 0, only at the end;
//   - from amount 0: the new effect is up at once and rides up from 0;
//   - the same effect: straight from one amount to the other;
//   - two effects, both up (a slot walk keeping the amount): the old rides out over the first
//     half and the new rides in over the second -- a crossfade with one effect at a time.
// At or past the length (and for a length of 0) it is the target exactly.
void perf_ride_at(const PerfRide &ride, uint32_t elapsed_ms, PerfFx &fx, uint8_t &amount);

// --- DEPTH and TIME: each effect's own (Roland on the unit, 2026-12-13) -----------------------
//
// A pad always asks for the whole effect, and the Force's pad pressure is too uneven to set how
// much of it. So each effect keeps a DEPTH and a TIME, set on Q-Links 1 and 2 while its pad is
// held (personalities/step/step_map.cpp KnobPage::PerfFx); live state like FX GLIDE, saved nowhere.
//
// DEPTH (0..127, all of it by default) scales every amount the effect is asked for, from a pad,
// the screen or a ride: a pad at DEPTH 64 rides to 64, not 127. TIME is how long a press rides
// in: AUTO follows FX GLIDE, the rest is the effect's own length, up to 4 bars; the ride back to
// rest stays at most a 1/16, as perf_release_ms. The tape stop's TIME is the stop itself (how long
// it takes to stand still; AUTO two beats, as before); it rides in over FX GLIDE.

enum class PerfTime : uint8_t { automatic = 0, off, sixteenth, eighth, beat, two_beats, bar, two_bars, four_bars, count };
constexpr uint8_t kPerfDepthDefault = kPerfAmountMax;

// "AUTO", "OFF", "1/16", "1/8", "1 BEAT", "2 BEATS", "1 BAR", "2 BARS", "4 BARS".
const char *perf_time_name(PerfTime time);
// The length in beats; -1 for AUTO.
float perf_time_beats(PerfTime time, float bar_beats = 4.0f);   // SQ13: the bar-based times scale with the bar

// `amount` as DEPTH lets it: amount * depth / 127, rounded; never 0 from a nonzero amount at a
// nonzero depth, so a turned-down effect still plays a little.
constexpr uint8_t perf_depth_amount(uint8_t amount, uint8_t depth) {
    const int a = amount > kPerfAmountMax ? kPerfAmountMax : amount;
    const int d = depth > kPerfAmountMax ? kPerfAmountMax : depth;
    const int v = (a * d + int(kPerfAmountMax) / 2) / int(kPerfAmountMax);
    return uint8_t(v == 0 && a > 0 && d > 0 ? 1 : v);
}

// How long a press of `fx` rides in (to a nonzero amount) or out (to 0), in ms at `bpm`: its
// TIME, or FX GLIDE for AUTO and for the tape stop.
uint32_t perf_ride_ms(PerfFx fx, PerfTime time, PerfGlide glide, float bpm, bool to_rest, float bar_beats = 4.0f);

// The tape stop's length in beats for its TIME: AUTO 2, OFF 0 (the shortest stop).
float perf_tape_stop_beats(PerfTime time, float bar_beats = 4.0f);

// The amount the tape stop starts at: under it it is not held, so a VALUE turned back down lets
// go before it reaches 0.
constexpr uint8_t kPerfHoldThreshold = 16;
// The echo freeze holds from here up.
constexpr uint8_t kPerfFreezeThreshold = 112;

}  // namespace kern
