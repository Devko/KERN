// KERN: clips and follow actions (docs/concept/30-clip-launch.md; BACKLOG LV37, WM17).
//
// A clip is one track's slot in one pattern (TrackSlot): the 128 patterns are the rows of the
// launch matrix, the tracks its columns, as on the Force. A pattern launch starts every track's
// clip of that row; a track launch swaps one track onto another row's clip while the rest play on.
//
// A clip's follow action says what its track does after the clip has played N bars: the next
// clip, the previous one, a random one, the first, or stop. It lives in TrackSlot::follow (the byte
// that was padding): bits 0-2 the action, bits 3-5 an index into kFollowBars. Zero is OFF, which
// is what every older file and a cleared clip hold. No allocation; safe on the audio thread.
#pragma once
#include <cstdint>
#include "project.hpp"
#include "song.hpp"

namespace kern {

enum : uint8_t {
    kFollowOff = 0, kFollowNext, kFollowPrev, kFollowRandom, kFollowFirst, kFollowStop,
    kFollowActions
};
constexpr uint8_t kFollowBars[] = {1, 2, 4, 8, 16, 32};
constexpr int kFollowBarsN = 6;
constexpr int kFollowBarsDefault = 2;    // 4 bars, what a clip gets when its action is first set

inline int follow_action(uint8_t f) { const int a = f & 7; return a < kFollowActions ? a : kFollowOff; }
inline int follow_bars_index(uint8_t f) { const int i = (f >> 3) & 7; return i < kFollowBarsN ? i : kFollowBarsDefault; }
inline int follow_bars(uint8_t f) { return kFollowBars[follow_bars_index(f)]; }
inline uint8_t follow_make(int action, int bars_index) {
    if (action <= 0 || action >= kFollowActions) return 0;   // OFF holds nothing, so zero is OFF
    if (bars_index < 0) bars_index = 0;
    if (bars_index >= kFollowBarsN) bars_index = kFollowBarsN - 1;
    return uint8_t(action | (bars_index << 3));
}
inline const char* follow_name(int a) {
    static constexpr const char* k[kFollowActions] = {"OFF", "NEXT", "PREV", "RANDOM", "FIRST", "STOP"};
    return a >= 0 && a < kFollowActions ? k[a] : "OFF";
}

// The patterns a track's follow action chooses among: the clips of track t that hold steps, in the
// 16 patterns of the bank the pad columns show (A-B, C-D ...) and with the same kit as `from` (one
// kit is live at a time), in pattern order. `from` is always among them, empty or not.
// out[] takes 16 entries; returns the count.
inline int follow_candidates(const Project& p, int t, int from, int* out) {
    const int base = (from / 16) * 16;
    const int kit = pattern_kit(p, from);
    int n = 0;
    for (int i = 0; i < 16; i++) {
        const int c = base + i;
        if (c >= kPatternSlots || pattern_kit(p, c) != kit) continue;
        if (c == from || !track_empty(p, c, t)) out[n++] = c;
    }
    return n;
}

// What a follow action does at the end of its bars: the pattern the track plays next (`from` when
// it has nowhere else to go: it plays again), or -1 for STOP. `rnd`: a random number for RANDOM.
inline int follow_pick(const Project& p, int t, int from, int action, uint32_t rnd) {
    if (action == kFollowStop) return -1;
    int c[16];
    const int n = follow_candidates(p, t, from, c);
    int at = 0;
    while (at < n && c[at] != from) at++;
    if (n == 0 || at == n) return from;
    switch (action) {
        case kFollowNext: return c[(at + 1) % n];
        case kFollowPrev: return c[(at + n - 1) % n];
        case kFollowFirst: return c[0];
        case kFollowRandom: {
            if (n == 1) return c[0];
            int k = int(rnd % uint32_t(n - 1));   // any but `from`
            if (k >= at) k++;
            return c[k];
        }
        default: return from;
    }
}

}  // namespace kern
