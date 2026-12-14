// The PERFORM bank's macros (the STRATA port, 2026-12-12; STRATA core/perform.hpp "4 macros of up to
// 4 targets", grown to 8 for the Force's eight Q-Links, docs/concept/10-force-workflow-study.md §2.6).
//
// A macro drives up to kMacroTargets parameters: track parameters on any track, or the MASTER page's
// two banks (kMacroMaster, kMacroMaster2 in core/project.hpp). Its knob (Project.macro_pos, 0..1)
// sweeps each target FROM ITS LIVE VALUE towards the target's stored end:
//
//     live + (high - live) * position
//
// So at 0 a macro writes exactly what is already there and the knob, a lock or the morph have the
// parameter back (Roland's decision for STRATA, 2026-11-22). The first detent up is a nudge from
// wherever the sound is, never a jump to a stored start. An end below the live value is how one
// knob opens a filter while it closes a send.
//
// Where it sits: after the scene morph, never over a step lock (a lock always wins), before the
// LFO and pad pressure. Control rate, once a block per track; nothing allocates.
//
// Learning (Cmd::MacroLearn) is the engine's: the parameters turned while it is on become the
// targets, their new values the ends, and they go back to where they were when it ends.
#pragma once
#include "params.hpp"
#include "project.hpp"

namespace kern {

inline float macro_sweep(float live, float high, float position) { return live + (high - live) * position; }

// Does this target name something this build has?
bool macro_target_usable(const MacroTarget& m, int track_count);

// How many usable targets, for the screen and the OLED.
int macro_count(const Macro& m, int track_count);

// Every macro's targets on track t, into the track's resolved values `v`, except the parameters
// in `locked` (bit = address: the machine's 32, then the inserts' 14, core/fx_addr.hpp). Later targets win over earlier ones on the same parameter. `skip`: a
// macro left out (the one learning, so its old targets do not colour what is being set up).
// `heard`: the 8 positions as heard (a recorded move, LV34, over the knob); null: macro_pos.
void macro_apply_track(const Project& p, int t, float v[kAddrs], uint64_t locked, int skip = -1,
                       const float* heard = nullptr);

// The MASTER targets, into copies of the two master banks.
void macro_apply_master(const Project& p, float master[kMasterParams], float master2[kMaster2Params], int skip = -1,
                        const float* heard = nullptr);

// Whether any macro is up and has a target (the common case is none: skip the work).
bool macros_active(const Project& p);

}  // namespace kern
