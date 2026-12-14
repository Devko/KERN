// MUTATE and GEN: a variation of a track's steps, and new steps for a track from its role. The
// STRATA port's second part (2026-12-13; STRATA FEATURES.md "MUTATE (OK keeps, CLR reverts)",
// "GEN, EVOLVE, GEN ALL"). First written from STRATA's feature list and ENERGY's port while
// STRATA's source was out of reach, then compared with STRATA's core/mutate and core/generate
// (db936ae, read-only) and given what STRATA did better: the mutation kinds, GEN's velocity ranges,
// the snare fill, the line's root on the one, more chord progressions, GEN keeping locks and
// conditioned steps, EVOLVE's ORBIT and DRIFT. The design is docs/concept/20-mutate-gen.md [A83].
//
// Both are pure functions of a TrackPattern, a role, a seed and one amount, so the engine can run
// them on the audio thread (no allocation, a few thousand integer operations for 64 steps) and a
// test can pin what they do. The engine (engine/vary.cpp) keeps the steps as they were, plays the
// result as a candidate, and KEEP or REVERT ends it.
//
// **MUTATE** keeps the groove and moves its details. Per plain trig (a trig with no condition): a
// move to a free neighbouring step (its locks travel with it), a drop (weak positions first), a
// velocity nudge, a note from the track's own notes or an octave (melodic roles), an accent
// flipped, a short roll on hats. Per empty step: a new trig copying the plain trig before it, with
// a ghost's velocity on drums, most often on the off-beats. What is never touched: steps with a
// condition (FILL, 1:4 ... are programmed structure), steps with locks and no trig (a programmed
// sweep), the length, speed and play mode, and the anchors: the one of every bar on every track,
// the beats of a kick, the backbeat (steps 5 and 13) of a snare. At amount 0 the output is the
// input to the bit; a track with trigs never comes out silent.
//
// **GEN** writes one bar from the role's recipe at a density, then each further bar of the track as
// a light MUTATE of the first (the last bar of two or more a little more: the turnaround). Chords
// follow a short progression instead; a snare's last bar of two or more may end in a fill. Melodic
// roles take their notes from the key the NOTE pads play in (scale and root, carried by the
// command), around the track's NOTE; drums play the track's NOTE. Every new trig starts from the
// track's new-step defaults (step_make_trig). What was programmed stays, as in STRATA: a step with
// a condition is kept as it was, locks stay on their step (on the new hit, or as a lock-only step
// when no hit lands there), and a new hit where a plain trig was keeps its micro and probability.
//
// Everything is integer and drawn from a hash of (seed, step, what): the same seed gives the same
// result, so a test, and the engine's EVOLVE, can rely on it.
#pragma once

#include <cstdint>

#include "energy.hpp"    // EnergyTier
#include "project.hpp"   // TrackPattern, Step

namespace kern {

constexpr int kMutateAmountDefault = 30;   // % (hold MUTATE + Q-Link 1)
constexpr int kGenDensityDefault = 50;     // % (hold GEN + Q-Link 1)
// EVOLVE (hold MUTATE + Q-Link 2): while a candidate plays, a further light MUTATE every n bars.
// ORBIT draws each turn from the candidate as the last press made it, so the part moves around it
// and never wanders off; DRIFT draws from what plays, so the changes add up (STRATA's two modes).
constexpr int kEvolveChoices = 9;
constexpr uint8_t kEvolveBars[kEvolveChoices] = {0, 1, 2, 4, 8, 1, 2, 4, 8};
constexpr bool evolve_drift(int i) { return i >= 5 && i < kEvolveChoices; }
inline const char* evolve_name(int i) {
    static constexpr const char* k[kEvolveChoices] = {"OFF",          "ORBIT 1 BAR",  "ORBIT 2 BARS",
                                                       "ORBIT 4 BARS", "ORBIT 8 BARS", "DRIFT 1 BAR",
                                                       "DRIFT 2 BARS", "DRIFT 4 BARS", "DRIFT 8 BARS"};
    return i >= 0 && i < kEvolveChoices ? k[i] : "OFF";
}

// What a MUTATE press changes (hold MUTATE + Q-Link 3; STRATA's mutation kinds). MIX is the
// variation below (a press again draws again from the same steps); the others do one thing, and a
// press again goes on from what plays (ROTATE twice: two steps).
//   ROTATE <, >   the track's steps one step earlier / later, wrapping at its length
//   DENSER        new hits on the strongest free positions, copies of the trig before (ghosts on drums)
//   SPARSER       the weakest hits go; anchors stay, one hit always stays
//   VELOCITY      every plain trig's velocity moved, up to +-48 at amount 100
//   MICRO         every plain trig's timing moved, up to +-23 ticks (96 PPQN) at amount 100
//   CHANCE        every plain trig's probability moved, up to +-40 points at amount 100; not anchors
//   NOTES         every plain trig's note moved in the key, up to +-3 degrees at amount 100
// DENSER and SPARSER move 1 + amount * bars * 3 / 100 hits. Steps with a condition are never
// touched, except by ROTATE, which moves the whole part.
enum class MutateKind : uint8_t { mix = 0, rotate_l, rotate_r, denser, sparser, velocity, micro, chance, notes, count };
constexpr int kMutateKinds = int(MutateKind::count);
inline const char* mutate_kind_name(int k) {
    static constexpr const char* n[kMutateKinds] = {"MIX",     "ROTATE <", "ROTATE >", "DENSER", "SPARSER",
                                                    "VELOCITY", "MICRO",    "CHANCE",   "NOTES"};
    return k >= 0 && k < kMutateKinds ? n[k] : "MIX";
}

// What a track plays in the groove: its machine's ENERGY tier, a line split by its note (below
// E3, 52: bass). MID (external gear) plays as a lead.
enum class VaryRole : uint8_t { kick = 0, snare, hats, perc, bass, lead, chord, count };
VaryRole vary_role(EnergyTier tier, int note);
const char* vary_role_name(VaryRole r);   // "KICK", "SNARE", "HATS", "PERC", "BASS", "LEAD", "CHORDS"

// A key: bit n of `mask` is pitch class n (0 = C) in the key, `root` the root's pitch class. A
// mask without the root's bit, or 0, is read as natural minor on the root.
struct GenKey {
    uint16_t mask = 0;
    uint8_t root = 0;
};
// The key as a Generate or Mutate command carries it in Command::b: bits 0-11 the mask, bits 12-15
// the root (a Mutate's bits 16-19: the MutateKind).
constexpr int32_t gen_key_pack(const GenKey& k) { return int32_t(k.mask & 0xFFF) | (int32_t(k.root % 12) << 12); }
constexpr GenKey gen_key_unpack(int32_t b) { return GenKey{uint16_t(b & 0xFFF), uint8_t(((b >> 12) & 15) % 12)}; }

// `out` = a variation of `in` at `amount` 0..100 (MIX). `out` may not be `in`.
void mutate_track(const TrackPattern& in, TrackPattern& out, VaryRole role, uint32_t seed, int amount);
// `out` = `in` changed by one MutateKind at `amount`; NOTES move in `key`. `out` may not be `in`.
void mutate_kind(const TrackPattern& in, TrackPattern& out, VaryRole role, MutateKind kind, const GenKey& key,
                 uint32_t seed, int amount);

// `out` = new steps for a track of `role`: `shape` gives the length, speed and play mode (its steps
// are ignored), `tmpl` the track's new-step defaults (note, velocity, length, probability, slide,
// accent), `density` 0..100. `out` may be `shape`.
void generate_track(const TrackPattern& shape, const Step& tmpl, VaryRole role, const GenKey& key,
                    uint32_t seed, int density, TrackPattern& out);

// Is `step` an anchor of `role` (never moved or dropped by MUTATE)?
bool vary_anchor(VaryRole role, int step);

// The note of scale degree `degree` (any integer; 0 the root) of `key`, in the octave whose root is
// at or below `near`. Held to 0..127.
int gen_key_note(const GenKey& key, int near, int degree);

}  // namespace kern
