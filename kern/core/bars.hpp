// BARS (workflow review WM14, 2026-12-13): a track's length in bars, set as one value. A track's
// length lives in two places, its step count (STEPS, 1..64) and its speed (SPEED, 2X .. 1/4X); eight
// bars needs 64 steps at 1/2X, which is two controls and some arithmetic. BARS sets both:
//
//   speed  the track's own speed when the bars fit in 64 of its steps, else the next slower one
//          that fits (1 / 2 bars: any speed; 4: 1X or slower; 8: 1/2X or slower; 16: 1/4X). Going
//          shorter, a track that was slowed down by BARS speeds up again, up to 1X (never to 2X
//          unless it was 2X): eighths become sixteenths without loss.
//   steps  bars x 16 sixteenths at that speed.
//
// What it does to the steps:
//   - same speed, longer: when the new bars hold nothing (steps beyond the old length may hold
//     what a shorter setting hid), the old cycle is copied into them, so a one-bar idea becomes an
//     eight-bar part to vary. Otherwise the hidden steps come back as they were.
//   - same speed, shorter: only the length moves; the steps past it stay, hidden.
//   - another speed: the cycle that plays is moved onto the new grid by time (the hidden steps are
//     dropped; undo has them). Going slower, a trig between two new steps lands on the earlier one
//     with its offset in MICRO when that fits (+-23 ticks), else on the nearer; two trigs on one
//     step keep the first and the second counts as merged. Then the copy as above.
//
// SQ13: a bar is the project's (core/meter.hpp bar16: 16 in 4/4, 14 in 7/8, 12 in 3/4); the `bar16`
// arguments default to 4/4. A bar count whose sixteenths do not land on a step at any speed, or
// do not fit 64 steps at 1/4X (7/4 is 28 sixteenths: up to 9 bars), is refused (bars_speed -1).
//
// A pure function of the TrackPattern, safe on the audio thread (no allocation).
#pragma once
#include "project.hpp"

namespace kern {

constexpr int kBarsChoices = 5;
constexpr uint8_t kBarsList[kBarsChoices] = {1, 2, 4, 8, 16};
constexpr int kBarsMax = 16;

// The track's length in whole bars (0: not a whole number of bars). Inline: the surface map (also
// in kern-vsurface, which has no core/bars.cpp) reads it for the OLED.
inline int track_bars(const TrackSlot& ts, int bar16 = 16) {
    const int t16 = track_time16(ts);
    return t16 % bar16 == 0 ? t16 / bar16 : 0;
}
// The knob's position for a shape: the index into kBarsList at or below its length in time.
inline int bars_choice(const TrackSlot& ts, int bar16 = 16) {
    const int t16 = track_time16(ts);
    int i = 0;
    while (i < kBarsChoices - 1 && kBarsList[i + 1] * bar16 <= t16) i++;
    return i;
}
// The speed BARS picks for `bars` on a track now at `speed` (kSpeed*), -1 when none fits.
int bars_speed(int bars, int speed, int bar16 = 16);

struct BarsResult {
    bool changed = false;
    int merged = 0;    // trigs that met another on the slower grid (dropped)
    int copied = 0;    // copies of the old cycle written into the new bars
};
// `out` = `in` set to `bars` (1..16) bars. `out` may not alias `in`.
BarsResult track_set_bars(const TrackPattern& in, int bars, TrackPattern& out, int bar16 = 16);

}  // namespace kern
