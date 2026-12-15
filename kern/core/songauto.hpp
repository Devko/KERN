// KERN: song automation (backlog SQ14, docs/concept/27-song-automation.md): a knob that moves over
// the chain, not only inside one pattern.
//
// What it is for. The performance lanes of a pattern (core/motion.hpp, LV34) repeat with their
// pattern; a section (core/song.hpp) sets a field once when its slot starts. A filter that opens
// over eight bars, a macro that rises through a build and drops at the next slot, a delay time
// that sits on a value for one section: that is a lane over the song, kept here.
//
// Targets. The lanes of core/motion.hpp that a knob owns: the PERFORM bank's 8 macros and the
// MASTER page's knobs (lane ids 0..17, kLanePerfFx not included). Track parameters are the step
// sequencer's (locks, parameter slide); they do not get a song lane.
//
// Time. A point sits in a chain slot at `pos` of kAutoPos along the slot's whole play (its
// pattern x REPEAT, so a slot played four times is one line of four bars, not four short ones).
// A slot's length is not stored, only the fraction: changing a REPEAT or a pattern's length
// stretches the line, and the points stay on the same musical place.
//
// Playback (Engine::auto_block). While the chain plays, a lane is heard from its first point on:
// linear between points, the last value held to the end of the chain (a loop starts the chain
// again: before the first point the knob has the parameter). A pattern's own motion point wins
// over a song lane; a knob moved by hand while the chain plays is the hand's (BACK TO SONG gives
// it back), as every performance field is (21 §5).
//
// Storage. kAutoLanes lanes of up to kAutoPoints points in the Project, ~1.6 KB; plain data, safe
// on the audio thread.
#pragma once
#include <cstdint>

#include "motion.hpp"

namespace kern {

constexpr int kAutoLanes = 8;
constexpr int kAutoPoints = 48;
constexpr int kAutoPos = 4096;                 // positions along a slot: 0 its start, 4095 its end
constexpr int kAutoTargets = kLanePerfFx;      // targets: the motion lanes 0..17 (macros, MASTER)

struct AutoPoint {
    uint8_t slot;                              // chain slot
    uint8_t v;                                 // 0..255 for 0..1, as a step lock
    uint16_t pos;                              // 0..kAutoPos - 1
};
static_assert(sizeof(AutoPoint) == 4);

struct AutoLane {
    uint8_t target1;                           // target + 1; 0: unused
    uint8_t n;                                 // points, sorted by auto_key
    uint8_t pad_[2];
    AutoPoint pt[kAutoPoints];
    bool used() const { return target1 != 0; }
};

struct SongAuto {
    AutoLane lane[kAutoLanes];
};

inline uint32_t auto_key(int slot, int pos) { return uint32_t(slot) * kAutoPos + uint32_t(pos); }
inline uint32_t auto_key(const AutoPoint& p) { return auto_key(p.slot, p.pos); }

// The lane of `target`, or null.
const AutoLane* auto_find(const SongAuto& a, int target);
AutoLane* auto_find(SongAuto& a, int target);
// The lane of `target`, taken when there is none; null when kAutoLanes others are in use.
AutoLane* auto_take(SongAuto& a, int target);
// Bit per target with a lane (and so a line).
uint32_t auto_targets(const SongAuto& a);

// Puts a point at `key` (a point there is replaced). False when the lane is full of other points.
bool auto_put(AutoLane& l, uint32_t key, uint8_t v);
// Takes out the point at `key`; false when there is none.
bool auto_remove(AutoLane& l, uint32_t key);
// Takes out the points with key in [k0, k1]; returns how many.
int auto_erase(AutoLane& l, uint32_t k0, uint32_t k1);
// The line at `key` as 0..1; false before the first point (the knob has the parameter).
bool auto_value(const AutoLane& l, uint32_t key, float* v);
// A move recorded as samples in ascending key order replaces the lane's points from the first
// sample's key to the last's: the samples reduced to the points that keep the line within `tol`
// (0..255 units), the ends always kept. When that would overflow the lane, the tolerance doubles until it fits; false
// only when even the ends do not fit (the lane is unchanged then).
bool auto_record(AutoLane& l, const AutoPoint* s, int n, int tol);
// The lane of `target` becomes `d` (undo): no points frees it. False when no lane is free.
bool auto_lane_put(SongAuto& a, int target, const AutoLane& d);
// Frees a lane left with no points.
void auto_trim(SongAuto& a);
// The chain lost slot `slot` (later slots move down): its points go, the others follow.
void auto_slot_removed(SongAuto& a, int slot);
// A slot was put in at `slot` (later slots move up): the points of slots >= `slot` follow.
void auto_slot_inserted(SongAuto& a, int slot);
// Every point of slots >= `first` goes (the chain was cleared: first = 0).
void auto_drop_from(SongAuto& a, int first);
bool auto_valid(const SongAuto& a);            // sorted, counted, targets unique (tests)

}  // namespace kern
