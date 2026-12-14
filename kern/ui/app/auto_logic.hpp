// KERN UI: the song automation lines' arithmetic (SQ14a, auto_lines.cpp), kept apart from the drawing so the
// tests can run it without a GL context. A point sits in a chain slot at a position 0..4095 along the slot's
// whole play with a value 0..255 (core/songauto.hpp AutoPoint, EngineView.auto_pt); a key is
// slot * 4096 + position, the number Cmd::Song kSongAutoPoint and kSongAutoRemove take.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include "ipc/views.hpp"

namespace kern::ui::autoline {

constexpr int kPos = 4096;       // positions along a slot (core/songauto.hpp kAutoPos)
constexpr int kTargets = 18;     // macros 0-7, MASTER knobs 8-17 (core/motion.hpp lanes)
constexpr int kSnap = 128;       // a dragged or tapped point lands on 1/32 of a slot

inline int key_of(int slot, int pos) { return slot * kPos + std::clamp(pos, 0, kPos - 1); }
inline int key_of(const AutoPointView& p) { return key_of(p.slot, p.pos); }
inline float value_of(const AutoPointView& p) { return float(p.v) / 255.f; }

// The key under x on a row whose slot 0 starts at `x0` and whose slots are `pitch` wide (a scrolled chain: x0
// negative). Snapped to kSnap; clamped to the first and last slot of a chain of `len` slots.
inline int key_at(float x, float x0, float pitch, int len) {
    if (len < 1) return -1;
    const float slots = (x - x0) / pitch;
    const int pos = int(std::lround(std::clamp(slots, 0.f, float(len) - 1.f / float(kPos)) * float(kPos) / float(kSnap))) * kSnap;
    return std::clamp(pos, 0, len * kPos - kSnap);
}
// And back: the x of a key.
inline float x_of(int key, float x0, float pitch) { return x0 + float(key) / float(kPos) * pitch; }

// The value (0..1) of the line at `key`: straight between points, the last value held, -1 before the first.
inline float line_at(const AutoPointView* pt, int n, int key) {
    if (n < 1 || key < key_of(pt[0])) return -1.f;
    for (int i = 1; i < n; ++i) {
        const int k0 = key_of(pt[i - 1]), k1 = key_of(pt[i]);
        if (key < k1) {
            const float t = k1 == k0 ? 1.f : float(key - k0) / float(k1 - k0);
            return value_of(pt[i - 1]) + (value_of(pt[i]) - value_of(pt[i - 1])) * t;
        }
    }
    return value_of(pt[n - 1]);
}

// The point nearest to (x, y) within `reach` px on a lane drawn from x0 / pitch with its value 0..1 mapped by
// y_of; -1 when none.
template <class YOf>
inline int nearest(const AutoPointView* pt, int n, float x, float y, float x0, float pitch, YOf y_of, float reach) {
    int best = -1;
    float bd = reach * reach;
    for (int i = 0; i < n; ++i) {
        const float dx = x_of(key_of(pt[i]), x0, pitch) - x, dy = y_of(value_of(pt[i])) - y, d = dx * dx + dy * dy;
        if (d <= bd) { bd = d; best = i; }
    }
    return best;
}

// The name of a target (core/motion.cpp lane_name); `n` bytes of `buf`.
inline const char* target_name(int target, char* buf, int n) {
    static constexpr const char* kMaster[] = {"FILTER", "COMP", "DLY TIME", "DLY FB", "REV SIZE", "REV TONE", "WARMTH", "LOW", "MID", "HIGH"};
    if (target >= 0 && target < 8) std::snprintf(buf, size_t(n), "MACRO %d", target + 1);
    else if (target >= 8 && target < kTargets) std::snprintf(buf, size_t(n), "%s", kMaster[target - 8]);
    else std::snprintf(buf, size_t(n), "?");
    return buf;
}

// The line of `target` in the view, -1 when it has none.
inline int line_of(const EngineView& v, int target) {
    for (int k = 0; k < kAutoViewLines; ++k)
        if (v.auto_target[k] == target + 1) return k;
    return -1;
}

}  // namespace kern::ui::autoline
