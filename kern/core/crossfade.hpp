// KERN: the crossfader between tracks (docs/concept/37-crossfader-cue.md, BACKLOG LV38). A track
// sits on side A, side B or neither (THRU). The fader (Engine's crossfader value, 0 = A end, 1 = B
// end) opens side A by 1 - x and side B by x; the curve turns that opening into a gain. Header-only
// and constexpr-friendly: no allocation, safe on the audio thread and in tests.
#pragma once
#include <cmath>
#include <cstdint>

namespace kern {

constexpr uint8_t kXfThru = 0, kXfA = 1, kXfB = 2, kXfSides = 3;

// The curve, the rig's setting (SETTINGS > AUDIO > XF CURVE, session.cfg). KERN's own definitions
// of the Force's three names [V:S14 p.211, A107]: g is a side's gain, u its opening (1 at its own
// end, 0 at the far end).
//   LINEAR  g = u          the pair sums to a constant amplitude (two unrelated sounds dip 3 dB in
//                          power at the middle)
//   EXPO    g = u * u      a slow start: the middle is a deep cut, both sides near silent
//   LOG     g = sqrt(u)    a fast start: both sides loud over most of the throw (constant power at
//                          the middle for two unrelated sounds)
constexpr int kXfCurveLinear = 0, kXfCurveExpo = 1, kXfCurveLog = 2, kXfCurves = 3;
constexpr int kXfCurveDefault = kXfCurveLinear;
inline const char* xf_curve_name(int c) {
    static constexpr const char* k[kXfCurves] = {"LINEAR", "EXPO", "LOG"};
    return c >= 0 && c < kXfCurves ? k[c] : "LINEAR";
}
inline const char* xf_side_name(int s) {
    static constexpr const char* k[kXfSides] = {"THRU", "A", "B"};
    return s >= 0 && s < kXfSides ? k[s] : "THRU";
}

inline float xf_curve_gain(int curve, float u) {
    u = u < 0.0f ? 0.0f : (u > 1.0f ? 1.0f : u);
    switch (curve) {
    case kXfCurveExpo: return u * u;
    case kXfCurveLog: return std::sqrt(u);
    default: return u;
    }
}

// The gain of a track on `side` with the fader at x (0..1); 1 for THRU.
inline float xf_side_gain(int curve, int side, float x) {
    if (side != kXfA && side != kXfB) return 1.0f;
    x = x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x);
    return xf_curve_gain(curve, side == kXfA ? 1.0f - x : x);
}

}  // namespace kern
