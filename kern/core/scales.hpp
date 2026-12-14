// KERN: scales and the project key (WM1, docs/reviews/2026-12-13-workflow-music-review.md). The
// project stores its key as (root 0..11, scale index into kScales); the NOTE pads, GEN, MUTATE,
// TRANSPOSE IN KEY and the poly machines' IN KEY chords read it. The order of kScales is the file
// format's (projfile KEY chunk): append only.
#pragma once
#include <cstdint>

namespace kern {

struct Scale { const char* name; uint8_t n; uint8_t steps[12]; };

inline constexpr Scale kScales[] = {
    {"MAJOR", 7, {0, 2, 4, 5, 7, 9, 11}},
    {"MINOR", 7, {0, 2, 3, 5, 7, 8, 10}},
    {"DORIAN", 7, {0, 2, 3, 5, 7, 9, 10}},
    {"PHRYGIAN", 7, {0, 1, 3, 5, 7, 8, 10}},
    {"MIXOLYD", 7, {0, 2, 4, 5, 7, 9, 10}},
    {"HARM MIN", 7, {0, 2, 3, 5, 7, 8, 11}},
    {"PENT MAJ", 5, {0, 2, 4, 7, 9}},
    {"PENT MIN", 5, {0, 3, 5, 7, 10}},
    {"CHROMATC", 12, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}},
};
constexpr int kScaleCount = int(sizeof kScales / sizeof kScales[0]);

inline constexpr const char* kNoteNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

constexpr int kScaleMinor = 1;
constexpr int kScaleChromatic = kScaleCount - 1;

constexpr const Scale& scale_of(int i) { return kScales[i >= 0 && i < kScaleCount ? i : 0]; }

// The degree of a note in a key: the scale step at or below its pitch class (a note outside the
// key counts from the step below, `off` semitones above it), and its octave above the root's C.
struct KeyDegree { int degree; int offset; int octave; };
constexpr KeyDegree key_degree(int root, int scale, int note) {
    const Scale& s = scale_of(scale);
    const int rel = note - (root % 12);
    const int oct = rel >= 0 ? rel / 12 : -((11 - rel) / 12);
    const int pc = rel - 12 * oct;
    int i = 0;
    while (i + 1 < s.n && s.steps[i + 1] <= pc) ++i;
    return {i, pc - s.steps[i], oct};
}
// The note `by` scale degrees from `note` in the key (TRANSPOSE IN KEY): a note in the key lands
// on a note in the key; one outside keeps its distance to the degree below.
constexpr int key_move(int root, int scale, int note, int by) {
    const Scale& s = scale_of(scale);
    const KeyDegree k = key_degree(root, scale, note);
    int d = k.degree + by;
    int oct = k.octave;
    while (d < 0) { d += s.n; --oct; }
    while (d >= s.n) { d -= s.n; ++oct; }
    return (root % 12) + 12 * oct + s.steps[d] + k.offset;
}
// The key's pitch classes, bit 0 = C.
constexpr uint16_t key_mask(int root, int scale) {
    const Scale& s = scale_of(scale);
    uint16_t m = 0;
    for (int i = 0; i < s.n; ++i) m = uint16_t(m | (1u << ((root + s.steps[i]) % 12)));
    return m;
}
// WM2: a chord stacked in thirds of the key on `note` (a note in a seven-note key): `notes` 3, 4 or
// 5 (triad, seventh, ninth). Writes the intervals above `note` to out (notes - 1 of them) and
// returns their count; -1 where the key cannot say (another scale, a note outside the key, notes
// not 3-5): the caller plays its fixed shape.
constexpr int key_chord(int root, int scale, int note, int notes, int* out) {
    const Scale& s = scale_of(scale);
    if (s.n != 7 || notes < 3 || notes > 5 || key_degree(root, scale, note).offset != 0) return -1;
    for (int k = 1; k < notes; ++k) out[k - 1] = key_move(root, scale, note, 2 * k) - note;
    return notes - 1;
}

// LV40: the seven-note scale a chord progression is built in: a seven-note key itself; the pentatonics
// and the chromatic scale have no thirds to stack, so they borrow MAJOR (a major or chromatic key, a
// pentatonic major) or MINOR (a pentatonic minor) on the same root. Returns an index into kScales.
constexpr int harmony_scale(int scale) {
    const Scale& s = scale_of(scale);
    if (s.n == 7) return scale;
    return s.n == 5 && s.steps[1] == 3 ? kScaleMinor : 0;
}

// The project's harmony (Project::key_follow, WM1 / WM2 / VOICING): FREE (TRANSPOSE in semitones,
// fixed chord shapes), IN KEY (degrees, chords from the key), CLOSE (IN KEY, and each chord's upper
// notes move the least from the chord before: a pad changes chords smoothly). Bits: 1 in key, 2 close.
constexpr uint8_t kKeyFree = 0, kKeyIn = 1, kKeyClose = 3;
constexpr bool key_in(uint8_t f) { return (f & 1u) != 0; }
constexpr bool key_close(uint8_t f) { return (f & 2u) != 0; }
constexpr uint8_t key_follow_of(int v) { return v <= 0 ? kKeyFree : v == 1 ? kKeyIn : kKeyClose; }   // a value 0..2
constexpr int key_follow_step(uint8_t f) { return key_close(f) ? 2 : key_in(f) ? 1 : 0; }
inline constexpr const char* kHarmonyName[3] = {"FREE", "IN KEY", "CLOSE"};

// VOICING CLOSE: the chord's upper notes (intervals iv[0..n) above `note`), each moved by octaves to
// the pitch nearest `centre` (the last chord's upper notes' mean) and kept above `note` (the step's
// note stays the bass). centre < 0: the first chord, as written. Returns the new centre.
inline float close_voicing(int note, int* iv, int n, float centre) {
    if (n <= 0) return centre;
    if (centre >= 0.f) {
        for (int i = 0; i < n; ++i) {
            int p = note + iv[i];
            const float k = (centre - float(p)) / 12.f;
            p += 12 * int(k >= 0.f ? k + 0.5f : k - 0.5f);   // the octave nearest the centre
            while (p <= note) p += 12;                        // above the bass
            while (p > 127) p -= 12;
            iv[i] = p - note;
        }
    }
    float sum = 0.f;
    for (int i = 0; i < n; ++i) sum += float(note + iv[i]);
    return sum / float(n);
}

// "F MIN" for the header (short scale names, 3-4 letters).
inline constexpr const char* kScaleShort[] = {"MAJ", "MIN", "DOR", "PHR", "MIX", "HMIN", "PMAJ", "PMIN", "CHR"};
static_assert(sizeof kScaleShort / sizeof kScaleShort[0] == sizeof kScales / sizeof kScales[0]);

}  // namespace kern
