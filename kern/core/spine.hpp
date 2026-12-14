// SPINE: the composer behind GEN SONG in STEP (BACKLOG PS3, docs/concept/50-gen-song.md). A pure,
// deterministic `spine_generate(params) -> score`: the same parameters give the same score to the
// bit, so a generation is a few dozen bytes of parameters and "previous generation" never needs a
// stored song.
//
// KERN's SPINE is written for KERN from the concept ([03 §5](../../docs/concept/03-personalities.md)):
// STRATA's track-level GEN (core/vary) is one part at a time; SPINE writes a whole arrangement of
// six parts over up to seven sections from a handful of macro dials. The composer the owner wrote
// for RackForce (spine.h) was out of reach, so this is a new one with the same dials and parts
// (docs/concept/50 §5, A138); nothing of that code is copied.
//
// Everything here is integer, allocation-free and a few microseconds long (7 sections x 6 parts x
// 64 steps), so the engine runs it on its own thread like MUTATE (A28's 100 ms budget is met
// by orders of magnitude; test_spine prints the time).
//
// **Parts** (columns of the panel): KICK, BASS, HAT, CHORD, ARP, LEAD. KICK and HAT write the
// track's own note (a drum); the others write notes in the key.
// **Sections** (rows): an arrangement arc by length (INTRO, BUILD, GROOVE, DROP, BREAK, OUTRO), each
// section SECTION BARS long (1, 2 or 4: it becomes one pattern of 16, 32 or 64 steps) and each part
// present or not in it (the arc decides, the player toggles).
// **Harmony**: one chord a bar (four-chord progression, AUTO picks one from the seed), chords stacked
// in thirds of the scale, voiced near a centre that rises with BRIGHTNESS.
// **Dials** (all 0..100): DENSITY how many of the optional hits play; VARIATION how often a bar draws
// again instead of repeating the first; BRIGHTNESS register, chord extensions, arp range; TENSION
// non-chord tones, fills at the end of a section, ghost notes; MUTATION how often a section draws
// again instead of repeating the last; SWING (off-beat sixteenths late, as micro-timing); HUMANIZE
// (timing and velocity noise); SPACE (rests and longer notes in the melodic parts).
#pragma once

#include <cstdint>

#include "project.hpp"   // TrackPattern, Step

namespace kern {

enum class SpinePart : uint8_t { kick = 0, bass, hat, chord, arp, lead, count };
constexpr int kSpineParts = int(SpinePart::count);
constexpr int kSpineSections = 7;     // the panel's rows 1-7
constexpr int kSpineMaxBars = 4;      // a section is one pattern: 64 steps at most
constexpr int kSpineLaneSteps = kSpineMaxBars * 16;
constexpr int kSpineVibes = 4;
constexpr int kSpineProgs = 7;        // AUTO and six progressions
constexpr int kSpineHistory = 8;      // generations the engine keeps for PREVIOUS

// Names on the screens and OLEDs (header-only: the UI links no core object).
inline const char* spine_vibe_name(int vibe) {
    static constexpr const char* k[kSpineVibes] = {"DRIVE", "HOUSE", "BROKEN", "DRIFT"};
    return vibe >= 0 && vibe < kSpineVibes ? k[vibe] : "?";
}
inline const char* spine_prog_name(int prog) {
    static constexpr const char* k[kSpineProgs] = {"AUTO", "1", "2", "3", "4", "5", "6"};
    return prog >= 0 && prog < kSpineProgs ? k[prog] : "?";
}

enum class SpineSection : uint8_t { intro = 0, build, groove, drop, brk, outro, count };
inline const char* spine_part_name(int part) {
    static constexpr const char* k[kSpineParts] = {"KICK", "BASS", "HAT", "CHORD", "ARP", "LEAD"};
    return part >= 0 && part < kSpineParts ? k[part] : "?";
}
inline const char* spine_section_name(int kind) {
    static constexpr const char* k[int(SpineSection::count)] = {"INTRO", "BUILD", "GROOVE", "DROP", "BREAK", "OUTRO"};
    return kind >= 0 && kind < int(SpineSection::count) ? k[kind] : "?";
}

// One step of a lane. flags: bit 0 a hit, bit 1 accent. note 0 on a drum part: the track's own note.
// len: steps (1..64). micro: ticks (96 PPQN). chord: semitones above `note`, ascending, 0 unused.
struct SpineStep {
    uint8_t flags = 0;
    uint8_t note = 0;
    uint8_t vel = 0;
    uint8_t len = 1;
    int8_t micro = 0;
    int8_t chord[kStepChordMax] = {0, 0, 0, 0};
    bool hit() const { return (flags & 1u) != 0; }
};
constexpr uint8_t kSpineHit = 1, kSpineAccent = 2;

struct SpineLane {
    uint8_t length = 16;             // steps: section bars * 16
    SpineStep step[kSpineLaneSteps];
    int hits() const {
        int n = 0;
        for (int i = 0; i < length; i++) n += step[i].hit() ? 1 : 0;
        return n;
    }
};

struct SpineParams {
    uint32_t seed = 1;
    uint8_t root = 0;                // pitch class of the key's root, 0 = C
    uint8_t scale = 1;               // core/scales.hpp kScales index (MINOR); the chromatic scale reads as MINOR
    uint8_t vibe = 0;                // DRIVE, HOUSE, BROKEN, DRIFT
    uint8_t density = 60, variation = 40, brightness = 50, tension = 40;
    uint8_t mutation = 30, swing = 0, humanize = 20, space = 30;
    uint8_t progression = 0;         // 0 AUTO (from the seed), 1..6
    uint8_t section_bars = 2;        // 1, 2 or 4
    uint8_t sections = 4;            // 1..7
    uint16_t reroll[kSpineParts] = {0, 0, 0, 0, 0, 0};   // a part's own draw counter: a re-roll changes only it
};

// A generated song. Plain data, ~24 KB: the engine keeps a few.
struct SpineScore {
    SpineParams params;              // what made it (a locked part may come from an older generation)
    uint8_t sections = 0;            // used rows
    uint8_t bars = 0;                // bars a section
    uint8_t kind[kSpineSections] = {};     // SpineSection of each row
    uint8_t present[kSpineSections] = {};  // bit p: part p plays in the section (the arc, then the player)
    uint8_t chord_degree[kSpineSections][kSpineMaxBars] = {};   // the chord of each bar: its root's scale degree
    SpineLane lane[kSpineSections][kSpineParts];
};

// The composer. `out` = a score for `p`. A part in `locked` (bit p) that `keep` also has, with the
// same number of sections and bars, is copied from `keep` (a locked part stays through a new
// generation; the arc's presence of it is generated as usual). `keep` may be nullptr or `out`.
void spine_generate(const SpineParams& p, const SpineScore* keep, uint8_t locked, SpineScore& out);
// One part drawn again from its own counter (reroll[part] + 1): every other part is untouched.
void spine_reroll_part(SpineScore& s, int part);
// The chord of bar `bar` of section `sec` as MIDI notes, ascending (n in 3..5), near the key's
// register for `p`. Returns n. For the screen and the tests.
int spine_chord_notes(const SpineParams& p, int sec, int bar, int* out);

// The arrangement arc: what section `i` of `n` is, and which parts it has.
SpineSection spine_arc_kind(int n, int i);
uint8_t spine_arc_parts(SpineSection k);

// A lane as a track's steps. `tmpl` is the track's new-step defaults (a drum part keeps its note,
// length, probability); the length is the lane's, speed 1x, mode FORWARD. `drum`: note 0 = tmpl's.
void spine_lane_to_track(const SpineLane& lane, const Step& tmpl, bool drum, TrackPattern& out);

constexpr int spine_bars_of(int choice) { return choice <= 1 ? 1 : choice == 2 ? 2 : 4; }

}  // namespace kern
