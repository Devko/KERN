// KERN: quantize and humanize a recorded track (SQ17, docs/concept/44-quantize-humanize.md). Pure
// functions of one track's pattern; the engine applies them as one undo step.
#pragma once
#include <cstdint>
#include "project.hpp"

namespace kern {

// QUANTIZE grids, in the track's own steps: each trig is pulled towards the nearest line of the grid.
constexpr int kQuantGrids = 3;
constexpr int kQuantGridSteps[kQuantGrids] = {1, 2, 4};   // a 16-step bar at 1X: 1/16, 1/8, 1/4
inline const char* quant_grid_name(int g) {
    static constexpr const char* k[kQuantGrids] = {"STEP", "2 STEPS", "4 STEPS"};
    return g >= 0 && g < kQuantGrids ? k[g] : k[0];
}

// Pulls the trigs of steps [from, to) (to <= 0: to the track's end) towards the grid's lines:
// strength 100 puts them on the lines, 50 halfway, 0 leaves them. A step's place is its step line
// plus its micro-timing in 96 PPQN ticks; the result is the nearest step line and what is left as
// micro-timing (at most 23 ticks, 11 at 2X). A trig whose new step is not free (a trig or a lock
// there that does not move away) stays on its step with the micro-timing it can take. The
// destination wraps at the track's end. Locks and the rest of a step move with it. Returns how many
// trigs changed.
int quantize_pattern(TrackPattern& tp, int grid, int strength, int from = 0, int to = 0);

// Moves each trig of steps [from, to) by a random amount: timing within +-ticks (0..23) of micro-timing
// and velocity within +-spread (0..63), seeded so a given seed gives the same result. Returns how many
// trigs changed.
int humanize_pattern(TrackPattern& tp, int ticks, int spread, uint32_t seed, int from = 0, int to = 0);

}  // namespace kern
