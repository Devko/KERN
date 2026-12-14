// KERN: the motion lane (backlog LV34, performance capture, 2026-12-12).
//
// What it is for. Knob moves on a TRACK are recorded as parameter locks on the steps the playhead
// passes (engine/record.cpp; the owner's steer of 2026-12-12: knob moves belong to the
// Elektron-style step sequencer). Some moves have no step to hold a lock: the PERFORM bank's 8
// macros, the MASTER page's knobs and the performance mixer's effect. Those go into a per-pattern
// motion lane, kept here.
//
// Time. A lane has kMotionSub points a sixteenth of the pattern's cycle (1/64 notes), over the
// longest cycle (kMaxCycle16 sixteenths: 16 bars). Recording writes one point a sixteenth, a 1/32
// or a 1/64 (MotionStore::res, the record page's MOTION RES). Playback: a point holds until the
// next point, at most one sixteenth, then the knob has the parameter back; a run of points written
// while a knob moved therefore plays as one unbroken move, and the knob returns after it, as a
// step lock lets go at the next trig.
//
// Storage. Like the step pool (core/project.hpp, SQ3): a Project is copied whole (live, storage,
// scratch) and snapshotted for every save, so lanes live in pages of one bar (16 sixteenths x 4
// points) in a pool shared by the project. A pattern holds at most kPatternLanes lanes, each a
// lane id and one page number per bar (0: no points in that bar). ~72 KB a Project.
//
// Values. One byte a point. Macros and MASTER knobs: 0..255 for 0..1 (as a step lock). The
// performance effect is two lanes written together: its slot (core/perffx.hpp PerfFx, 0 none) and
// its amount 0..127.
//
// Everything here is plain data and safe on the audio thread (no allocation).
#pragma once
#include <cstdint>

#include "params.hpp"

namespace kern {

struct Project;

enum : uint8_t {
    kLaneMacro0 = 0,                     // 0..7: the PERFORM bank's macros (Project::macro_pos)
    kLaneMaster0 = 8,                    // 8..13: master FILTER, COMP, DELAY TIME, DELAY FB, REVERB SIZE, REVERB TONE
    kLaneMaster2 = 14,                   // 14..17: master2 WARMTH, LOW, MID, HIGH
    kLanePerfFx = 18,                    // the performance effect's slot (0 none)
    kLanePerfAmount = 19,                // its amount 0..127
    kMotionLanes = 20
};
// VOLUME and SWING are not recorded: a level ride on the master is a mix move that should stay
// under the hand, and swing is the pattern's groove (SQ11), not a gesture.
constexpr int kLaneFirstMaster = 2;      // master param of lane kLaneMaster0 (kMFilter)
inline int lane_of_master(int param) {
    return param >= kLaneFirstMaster && param < kMasterParams ? kLaneMaster0 + (param - kLaneFirstMaster) : -1;
}
inline int lane_of_master2(int param) { return param >= 0 && param < kMaster2Params ? kLaneMaster2 + param : -1; }
inline bool lane_is_macro(int lane) { return lane >= kLaneMacro0 && lane < kLaneMacro0 + 8; }
// A short name for toasts and the screen ("MACRO 3", "FILTER", "WARMTH", "PERF FX").
const char* lane_name(int lane, char* buf, int n);

constexpr int kMotionSub = 4;                              // points a sixteenth
constexpr int kMotionPageSlots = 16 * kMotionSub;          // one bar
constexpr int kMotionBars = kTrackSteps * 4 / 16;            // kMaxCycle16 / 16: 16 bars
constexpr int kMotionSlots = kMotionBars * kMotionPageSlots;   // 1024
constexpr int kPatternLanes = 8;
constexpr int kMotionPages = 512;
// Recording resolution (MotionStore::res): 0 a sixteenth (the default; what zeroed memory means),
// 1 a 1/32, 2 a 1/64.
constexpr int kMotionRes = 3;
inline int motion_res_slots(int res) { return res == 2 ? 1 : (res == 1 ? 2 : 4); }
inline const char* motion_res_name(int res) { return res == 2 ? "1/64" : (res == 1 ? "1/32" : "1/16"); }

struct MotionPage {
    uint64_t has;                        // bit: a point at that slot
    uint8_t v[kMotionPageSlots];
};
static_assert(sizeof(MotionPage) == 72);

struct MotionRef {
    uint8_t lane1;                       // lane + 1; 0: unused
    uint8_t pad_;
    uint16_t page[kMotionBars];          // 0: none, else 1 + the pool index
};

struct MotionStore {
    uint8_t res;                         // recording resolution (kMotionRes); a project setting
    uint8_t pad_[3];
    uint32_t used;                       // pages taken
    uint32_t fails;                      // points lost to a full pool
    uint64_t map[kMotionPages / 64];
    MotionRef ref[kPatternSlots][kPatternLanes];
    MotionPage page[kMotionPages];
};

// One lane of one pattern by value: what undo records and the file hold.
struct MotionLaneData {
    uint64_t has[kMotionSlots / 64];
    uint8_t v[kMotionSlots];
    bool empty() const {
        for (uint64_t w : has)
            if (w) return false;
        return true;
    }
};

// Reading never takes a page. False: no point at `slot`.
bool motion_get(const Project& p, int pattern, int lane, int slot, uint8_t* v);
// The value heard at `slot`: the newest point at or up to kMotionSub - 1 slots before it.
bool motion_value_at(const Project& p, int pattern, int lane, int slot, uint8_t* v);
// Writes a point (takes the lane and its page). False when the pattern has kPatternLanes other
// lanes or the pool is full (MotionStore::fails counts it).
bool motion_set(Project& p, int pattern, int lane, int slot, uint8_t v);
// Bit per lane with any point in the pattern.
uint32_t motion_lanes(const Project& p, int pattern);
void motion_lane_get(const Project& p, int pattern, int lane, MotionLaneData& out);
bool motion_lane_put(Project& p, int pattern, int lane, const MotionLaneData& d);   // empty: frees it
void motion_lane_clear(Project& p, int pattern, int lane);
void motion_pattern_clear(Project& p, int pattern);
bool motion_pattern_copy(Project& p, int src, int dst);   // dst's lanes replaced by src's
int motion_free_pages(const Project& p);
bool motion_valid(const Project& p);                       // map, count and refs agree (tests)

}  // namespace kern
