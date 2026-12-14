// KERN STEP: scales and the scale-locked key layout (08 §6: in-key notes only, rows a fourth apart).
//
// Owner: surface agent.
#pragma once
#include <cstdint>
#include "../../core/scales.hpp"

namespace kern::step {

using kern::Scale;
using kern::kScales;
using kern::kScaleCount;
using kern::kNoteNames;

// Degrees per row so that rows are a perfect fourth (5 semitones) apart, or the nearest below it in
// the scale: 3 for 7-note scales, 2 for pentatonic, 5 for chromatic. Fourths keep the shapes of
// chords and intervals the same on every row, the same reasoning as a bass or guitar neck.
constexpr int row_degrees(const Scale& s) {
    int k = 0;
    while (k < s.n && s.steps[k] < 5) ++k;
    return k;
}

// The MIDI note of key (row_from_bottom, col). Octave 3 + root C = note 48.
constexpr int key_note(const Scale& s, int root, int octave, int row_from_bottom, int col) {
    const int deg = col + row_from_bottom * row_degrees(s);
    const int n = 12 * (octave + 1) + root + s.steps[deg % s.n] + 12 * (deg / s.n);
    return n < 0 ? 0 : n > 127 ? 127 : n;
}
// WM2: NOTE's CHORDS layout: a row is one octave of the key's degrees (col 7: the root an octave
// up), so a pad is a chord's root and the track's CHORD (KEY 3 / 7 / 9 IN KEY) builds the chord.
constexpr int chord_pad_note(const Scale& s, int root, int octave, int row_from_bottom, int col) {
    const int deg = col + row_from_bottom * s.n;
    const int n = 12 * (octave + 1) + root + s.steps[deg % s.n] + 12 * (deg / s.n);
    return n < 0 ? 0 : n > 127 ? 127 : n;
}
constexpr bool key_is_root(const Scale& s, int row_from_bottom, int col) {
    return (col + row_from_bottom * row_degrees(s)) % s.n == 0;
}

}  // namespace kern::step
