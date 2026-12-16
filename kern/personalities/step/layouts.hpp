// KERN STEP: NOTE's pad layouts beyond KEYS, DRUMS and CHORDS (docs/concept/42-pad-play-modes.md):
// 16 LEVELS (LV39), PROGRESSION and TONNETZ (LV40). Pure functions of the key, the octave and the
// pad's place, so the tests and the pad overlay read what the pads do without a surface.
//
// A layout is NOTE's Q-Link 8 value (StepMap::note_layout, SurfaceView::note_layout).
#pragma once
#include <cstdint>
#include <cstring>
#include "../../core/params.hpp"
#include "../../core/scales.hpp"

namespace kern::step {

enum NoteLayout : int {
    kLayKeys = 0,       // scale-locked keys, rows a fourth apart
    kLayDrums,          // a column a track, rows = velocity (LV31)
    kLayChords,         // a pad is a chord's root, the track's CHORD builds it (WM2)
    kLayVelocity,       // 16 LEVELS: one note, 16 velocities
    kLayTune,           // 16 LEVELS: one note, 16 pitches
    kLayFilter,         // 16 LEVELS: one note, the track's CUTOFF at 16 values
    kLayDecay,          // 16 LEVELS: one note, the track's DECAY at 16 values
    kLayProgression,    // a row a chord progression, a column a chord (LV40)
    kLayTonnetz,        // fifths along a row, major thirds up a column (LV40)
    kLayoutCount,
};

constexpr bool layout_levels(int l) { return l >= kLayVelocity && l <= kLayDecay; }

inline const char* layout_name(int l) {   // <= 8 characters (the OLED's choice card)
    static const char* const k[kLayoutCount] = {"KEYS", "DRUMS", "CHORDS", "16 VEL", "16 TUNE", "16 CUT", "16 DECAY", "PROG", "TONNETZ"};
    return l >= 0 && l < kLayoutCount ? k[l] : k[0];
}

// ---- 16 LEVELS: the 4 x 4 block of pads at the bottom left, repeated over the grid so that any pad
// plays and both hands have a block. Level 0 is the bottom left pad, 15 the top right of a block.
constexpr int level_index(int row_from_bottom, int col) { return (row_from_bottom & 3) * 4 + (col & 3); }
// Expansion kits assign each 4x4 quadrant its own bank, starting bottom left.
constexpr int program_slot(int page, int row_from_bottom, int col) {
    return (page & 1) * 64 + (row_from_bottom / 4 * 2 + col / 4) * 16 + level_index(row_from_bottom, col);
}
constexpr int level_velocity(int i) { return 8 + (i * 119 + 7) / 15; }   // 8 .. 127, even steps
constexpr int level_semitones(int i) { return i - 8; }                   // -8 .. +7: level 8 is the note itself
constexpr float level_value(int i) { return 0.05f + 0.95f * float(i) / 15.f; }   // CUTOFF, DECAY: 0.05 .. 1

// The track's parameter a FILTER or DECAY level sets: the first one of that name on the machine
// (CUTOFF, DECAY), -1 where it has none (the pad then plays the level's velocity instead).
inline int level_param(int machine, int layout) {
    const char* want = layout == kLayFilter ? "CUTOFF" : layout == kLayDecay ? "DECAY" : nullptr;
    if (!want || machine < 0 || machine >= int(MachineId::Count)) return -1;
    for (int id = 0; id < 16; ++id)
        if (std::strcmp(param_def(MachineId(machine), id).name, want) == 0) return id;
    return -1;
}

// ---- PROGRESSION: row r (from the bottom) is progression r, columns 1-4 its four chords as triads,
// 5-8 the same four as sevenths. Degrees are 0-based steps of the key's seven-note scale.
struct Progression { const char* name; uint8_t degree[4]; };
inline constexpr Progression kProgressions[8] = {
    {"I V vi IV", {0, 4, 5, 3}},
    {"vi IV I V", {5, 3, 0, 4}},
    {"I vi IV V", {0, 5, 3, 4}},
    {"ii V I vi", {1, 4, 0, 5}},
    {"I IV V IV", {0, 3, 4, 3}},
    {"I iii IV V", {0, 2, 3, 4}},
    {"i VII VI V", {0, 6, 5, 4}},
    {"IV V iii vi", {3, 4, 2, 5}},
};

// The chord of the progression pad (row from bottom, column) in the key's octave: writes the notes
// low to high into out[0..4) and returns their count (3 or 4; 0 when the chord falls off the top).
// The chord is dropped by octaves while its top note is more than 19 semitones above the tonic,
// so vi and VII stay near I instead of climbing.
inline int progression_chord(int root, int scale, int octave, int row_from_bottom, int col, int* out) {
    const int sc = harmony_scale(scale);
    const int tonic = 12 * (octave + 1) + (root % 12);
    const int degree = kProgressions[row_from_bottom & 7].degree[col & 3];
    const int count = (col & 7) >= 4 ? 4 : 3;
    for (int k = 0; k < count; ++k) out[k] = key_move(root, sc, tonic, degree + 2 * k);
    while (out[count - 1] > tonic + 19 && out[0] >= 12)
        for (int k = 0; k < count; ++k) out[k] -= 12;
    int n = 0;
    for (int k = 0; k < count; ++k)
        if (out[k] >= 0 && out[k] <= 127) out[n++] = out[k];
    return n;
}

// ---- TONNETZ: a pad's pitch is 7 semitones above its left neighbour and 4 above the pad below
// (mod 24, so a row stays within two octaves). Any three pads that touch as a triangle are a major
// or minor triad: (c, r), (c + 1, r), (c, r + 1) is major, (c + 1, r), (c, r + 1), (c + 1, r + 1) minor.
constexpr int tonnetz_offset(int row_from_bottom, int col) { return (7 * col + 4 * row_from_bottom) % 24; }
constexpr int tonnetz_note(int root, int octave, int row_from_bottom, int col) {
    const int n = 12 * (octave + 1) + (root % 12) + tonnetz_offset(row_from_bottom, col);
    return n > 127 ? 127 : n;
}

}  // namespace kern::step
