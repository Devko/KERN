// KERN: Euclidean rhythms (docs/concept/35-sequencer-extras.md, SQ5): `hits` spread as evenly as
// they go over `steps`, then moved `rot` steps to the right. 3 of 8 is the tresillo x..x..x.
#pragma once

namespace kern {

inline bool euclid_hit(int i, int hits, int steps, int rot) {
    if (steps < 1 || hits < 1) return false;
    if (hits > steps) hits = steps;
    int k = (i - rot) % steps;
    if (k < 0) k += steps;
    return (k * hits) % steps < hits;
}

}  // namespace kern
