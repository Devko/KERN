// KERN UI: what SOUND's right column draws for GRAIN, FM4 and the WAVE pair (docs/concept/18-grain.md
// GR3, 19-fm4-wave.md FW2), worked out from the parameters the view publishes. Pure (no GL, no
// App): host-tested in tests/test_ui_machine_views.cpp; app/sound.cpp draws.
//
// Everything here mirrors the machine's own arithmetic so the picture says what is heard:
// GRAIN's SPRAY range, SCAN, DENSITY with SPRAY's loose timing and its three windows
// (machines/grain.cpp prepare, start, render); FM4's eight algorithms (machines/fm4.cpp run<A>,
// kCarrierMask); WAVE's scan travel and WARP's phase bend (machines/va.cpp va_scan_travel,
// make_wave). The view carries no sample data, grain places, voice phases or table frames (the
// engine needs in kern/ui/DESIGN.md "Open"), so these are the settings' pictures, not the sound's.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace kern::ui::mview {

// ---------------------------------------------------------------- shared

// A Hz / Ms / Sec parameter's value: lo * 2^(oct * v) (core/params.hpp ParamDef).
inline float curve(float lo, float oct, float v) { return lo * std::exp2(oct * std::clamp(v, 0.f, 1.f)); }
// The index of `text` in `names` (the engine's own words for a discrete knob); else the index the
// value selects, as param_index does for n equal bins.
inline int index_by_name(const char* text, const char* const* names, int n, float value) {
    if (text && text[0])
        for (int i = 0; i < n; ++i)
            if (!std::strcmp(text, names[i])) return i;
    return std::clamp(int(std::clamp(value, 0.f, 1.f) * float(n)), 0, n - 1);
}
// A repeatable draw in [-1, 1) for picture k (the grains' loose timing, the random scan).
inline float hash_unit(uint32_t k) {
    uint32_t h = k * 2654435761u + 0x9E3779B9u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    return float(h >> 8) * (1.0f / 8388608.0f) - 1.0f;
}

// ---------------------------------------------------------------- FM4

constexpr int kFmOps = 4;
constexpr int kFmAlgos = 8;
// As core/params.cpp kFm4Algos prints them (the ALGO knob's text).
inline constexpr const char* kFmAlgoNames[kFmAlgos] = {"4>3>2>1", "3+4>2>1", "3>2+4>1", "4>3+2>1",
                                                       "4>3, 2>1", "4>1,2,3", "4>3, 1, 2", "1+2+3+4"};
// One algorithm's wiring and its diagram. Operators 0-3 are the screen's 1-4. `mods[i]` has bit j
// when operator j modulates operator i; `carriers` bit i when operator i is heard. The diagram puts
// the carriers on row 0 (on the output rule), each modulator one row above what it modulates, at
// x / 8 of the width.
struct FmAlgo {
    uint8_t mods[kFmOps];
    uint8_t carriers;
    uint8_t x[kFmOps];
    uint8_t row[kFmOps];
};
inline constexpr FmAlgo kFmAlgo[kFmAlgos] = {
    {{0x2, 0x4, 0x8, 0}, 0x1, {4, 4, 4, 4}, {0, 1, 2, 3}},   // 4>3>2>1: one stack
    {{0x2, 0xC, 0, 0}, 0x1, {4, 4, 3, 5}, {0, 1, 2, 2}},     // 3+4>2>1: 3 and 4 into 2
    {{0xA, 0x4, 0, 0}, 0x1, {4, 3, 3, 5}, {0, 1, 2, 1}},     // 3>2+4>1: 3>2 and 4 into 1
    {{0x6, 0, 0x8, 0}, 0x1, {4, 5, 3, 3}, {0, 1, 1, 2}},     // 4>3+2>1: 4>3 and 2 into 1
    {{0x2, 0, 0x8, 0}, 0x5, {3, 3, 5, 5}, {0, 1, 0, 1}},     // 4>3, 2>1: two pairs
    {{0x8, 0x8, 0x8, 0}, 0x7, {2, 4, 6, 4}, {0, 0, 0, 1}},   // 4>1,2,3: one under three
    {{0, 0, 0x8, 0}, 0x7, {2, 4, 6, 6}, {0, 0, 0, 1}},       // 4>3, 1, 2: a pair and two
    {{0, 0, 0, 0}, 0xF, {1, 3, 5, 7}, {0, 0, 0, 0}},         // 1+2+3+4: four carriers
};
constexpr int kFmFeedbackOp = 3;   // operator 4 feeds back on itself in every algorithm
inline int fm_algo(const char* text, float value) { return index_by_name(text, kFmAlgoNames, kFmAlgos, value); }
inline int fm_carriers(int a) {
    const uint8_t c = kFmAlgo[std::clamp(a, 0, kFmAlgos - 1)].carriers;
    return (c & 1) + (c >> 1 & 1) + (c >> 2 & 1) + (c >> 3 & 1);
}
inline bool fm_is_carrier(int a, int op) { return op >= 0 && op < kFmOps && (kFmAlgo[std::clamp(a, 0, kFmAlgos - 1)].carriers >> op & 1); }
// Which side of its box an operator's ratio is printed on, so no two labels share the gap between
// two boxes of a row: right, unless a box stands right beside it (x + 2) and the gap on the left
// is free (no box there, or that box prints its own on its left). Worked left to right.
inline bool fm_label_left(int a, int op) {
    const FmAlgo& g = kFmAlgo[std::clamp(a, 0, kFmAlgos - 1)];
    auto at = [&](int x, int row) {
        for (int i = 0; i < kFmOps; ++i)
            if (g.x[i] == x && g.row[i] == row) return i;
        return -1;
    };
    bool left[kFmOps] = {};
    for (int x = 0; x <= 8; ++x)
        for (int row = 0; row < kFmOps; ++row) {
            const int i = at(x, row);
            if (i < 0) continue;
            const int l = at(x - 2, row);
            left[i] = at(x + 2, row) >= 0 && (l < 0 || left[l]);
        }
    return op >= 0 && op < kFmOps && left[op];
}
// Whether a label shares its gap with a box on that side (it is then set smaller).
inline bool fm_label_between(int a, int op) {
    const FmAlgo& g = kFmAlgo[std::clamp(a, 0, kFmAlgos - 1)];
    if (op < 0 || op >= kFmOps) return false;
    const int nx = g.x[op] + (fm_label_left(a, op) ? -2 : 2);
    for (int i = 0; i < kFmOps; ++i)
        if (g.x[i] == nx && g.row[i] == g.row[op]) return true;
    return false;
}
// Rows the diagram needs (1 for four carriers, 4 for the stack).
inline int fm_rows(int a) {
    const FmAlgo& g = kFmAlgo[std::clamp(a, 0, kFmAlgos - 1)];
    int r = 0;
    for (int i = 0; i < kFmOps; ++i) r = std::max(r, int(g.row[i]));
    return r + 1;
}

// ---------------------------------------------------------------- GRAIN

enum class Window : uint8_t { Smooth, Perc, Flat };
constexpr int kGrainWindows = 3;
inline constexpr const char* kWindowNames[kGrainWindows] = {"SMOOTH", "PERC", "FLAT"};
constexpr int kGrainPlays = 4;
inline constexpr const char* kPlayNames[kGrainPlays] = {"GATE", "HOLD", "GATE REV", "HOLD REV"};
inline bool play_reverse(int play) { return play == 2 || play == 3; }
inline bool play_hold(int play) { return play == 1 || play == 3; }

// A grain's window at x (0..1 of the grain), machines/grain.cpp window_tables: SMOOTH Hann, PERC a
// 1/16 rise then (1 - t)^2, FLAT Tukey with 1/8 edges. A reversed grain reads its window forwards
// (the shape is the same in time); `reverse` only flips the PERC picture's file direction.
inline float window_at(Window w, float x) {
    if (x <= 0.f || x >= 1.f) return 0.f;
    auto sin2 = [](float u) { const float s = std::sin(1.5707963f * u); return s * s; };
    switch (w) {
    case Window::Smooth: return sin2(2.f * x);
    case Window::Perc: {
        constexpr float kRise = 1.f / 16.f;
        if (x < kRise) return sin2(x / kRise);
        const float t = (x - kRise) / (1.f - kRise);
        return (1.f - t) * (1.f - t);
    }
    case Window::Flat: {
        constexpr float kEdge = 0.125f;
        if (x < kEdge) return sin2(x / kEdge);
        if (x > 1.f - kEdge) return sin2((1.f - x) / kEdge);
        return 1.f;
    }
    }
    return 0.f;
}

// Where in the file grains start: POSITION (0..1, 1 the last frame), moved at random by up to
// +-SPRAY^2 / 2 of the file; past an end the place wraps round (grain.cpp start: wrap, then moved
// inwards to fit). Up to two spans in 0..1; 0 spans without SPRAY; one span of the whole file
// once the range covers it.
struct Span { float lo, hi; };
inline float spray_half(float spray) { const float u = std::clamp(spray, 0.f, 1.f); return 0.5f * u * u; }
inline int spray_spans(float pos, float spray, Span* out) {
    const float half = spray_half(spray), p = std::clamp(pos, 0.f, 1.f);
    if (half <= 0.f) return 0;
    if (half >= 0.5f) { out[0] = {0.f, 1.f}; return 1; }
    const float lo = p - half, hi = p + half;
    if (lo < 0.f) { out[0] = {0.f, hi}; out[1] = {1.f + lo, 1.f}; return 2; }
    if (hi > 1.f) { out[0] = {lo, 1.f}; out[1] = {0.f, hi - 1.f}; return 2; }
    out[0] = {lo, hi};
    return 1;
}
// SCAN, -1 .. +1 of the file's own speed, from the knob's 0..1 (grain.cpp prepare: the byte, 64 is
// exactly 0, 63 steps up and 64 down).
inline float grain_scan(float v) {
    const int sc = int(std::lround(std::clamp(v, 0.f, 1.f) * 127.f)) - 64;
    return sc >= 0 ? float(sc) / 63.f : float(sc) / 64.f;
}
// What SCAN does, in words: "FREEZE" at 0; "STRETCHED 4.0X" (and "BACKWARDS, ...") between; "THE
// FILE'S OWN TIME" at +-1.
inline void scan_words(float scan, char* out, std::size_t n) {
    const float a = std::fabs(scan);
    if (a < 0.005f) std::snprintf(out, n, "FREEZE: THE PLACE HOLDS STILL");
    else if (a > 0.995f) std::snprintf(out, n, "%s", scan > 0 ? "THE FILE'S OWN TIME" : "BACKWARDS IN THE FILE'S TIME");
    else std::snprintf(out, n, "%sSTRETCHED %.1fX", scan > 0 ? "" : "BACKWARDS, ", double(1.f / a));
}
// Grains sounding at once on average (SIZE x DENSITY, grain.cpp's overlap before the window).
inline float overlap(float size_s, float density) { return std::max(0.f, size_s) * std::max(0.f, density); }
// The time the grain lane shows: a few launches and a whole grain, 20 ms .. 2 s.
inline float lane_span(float size_s, float density) {
    return std::clamp(std::max(1.25f * size_s, 6.f / std::max(density, 0.5f)), 0.02f, 2.f);
}
// One stream's launch times from 0 within `span` s: every 1 / DENSITY, each gap stretched or
// shortened at random by up to SPRAY^2 / 2 (grain.cpp render: interval x (1 + jitter x rnd));
// repeatable draws, so the picture holds still. Returns how many (at most `max`).
inline int grain_starts(float density, float spray, float span, float* out, int max) {
    const float interval = 1.f / std::max(density, 0.01f), jit = spray_half(spray);
    float t = 0.f;
    int n = 0;
    for (uint32_t k = 0; n < max && t < span; ++k) {
        out[n++] = t;
        t += interval * (1.f + jit * hash_unit(k));
    }
    return n;
}

// ---------------------------------------------------------------- WAVE MONO, WAVE POLY

constexpr int kWaveFrames = 16;     // machines/wavetable.hpp kWaveFrames
constexpr int kWaveTables = 16;
constexpr int kScanModes = 10;
enum class Scan : uint8_t { Off, Fwd, Rev, Loop, LoopRev, Ping, Ret, Sine, Random, Drift };
// As core/params.cpp kScanModeNames prints them (the SCAN knob's text).
inline constexpr const char* kScanNames[kScanModes] = {"OFF", "FORWARD", "REVERSE", "LOOP", "LOOP REV",
                                                       "PING-PONG", "RETURN", "SINE", "RANDOM", "DRIFT"};
inline Scan scan_mode(const char* text, float value) { return Scan(index_by_name(text, kScanNames, kScanModes, value)); }
// A one-shot mode stops at its end; the rest go round every cycle.
inline bool scan_once(Scan s) { return s == Scan::Fwd || s == Scan::Rev || s == Scan::Ret; }
// The scan's travel u (0 at POSITION, 1 at SCAN END) `phase` cycles after a note, straight curve
// (the preset's CRV left at 64): machines/va.cpp va_scan_travel. The random modes' frames are the
// picture's own draws (the voice draws its own each note).
inline float scan_travel(Scan s, float phase) {
    const float whole = std::floor(phase), t = phase - whole;
    auto tri = [](float x) { return x < .5f ? 2.f * x : 2.f - 2.f * x; };
    auto frame = [](float cycle) { return .5f + .5f * hash_unit(uint32_t(int(cycle) + 1000)); };
    switch (s) {
    case Scan::Off: return 0.f;
    case Scan::Fwd: return phase < 1.f ? phase : 1.f;
    case Scan::Rev: return phase < 1.f ? 1.f - phase : 0.f;
    case Scan::Loop: return t;
    case Scan::LoopRev: return 1.f - t;
    case Scan::Ping: return tri(t);
    case Scan::Ret: return phase >= 1.f ? 0.f : tri(t);
    case Scan::Sine: return .5f - .5f * std::cos(6.2831853f * t);
    case Scan::Random: return frame(whole);
    case Scan::Drift: {
        const float a = frame(whole - 1.f), b = frame(whole);
        return a + (b - a) * (t * t * (3.f - 2.f * t));
    }
    }
    return 0.f;
}
// The table position (0..1 of the 16 frames) `phase` cycles after a note: POSITION + (SCAN END -
// POSITION) x travel (before MOTION, the preset's filter envelope, adds to it).
inline float scan_position(Scan s, float pos, float end, float phase) {
    return std::clamp(pos + (end - pos) * scan_travel(s, phase), 0.f, 1.f);
}
// WARP's phase bend: the knee moves from the middle (no bend) to 2 % of the cycle; the first half
// of the wave is read in the knee, the second in the rest (va.cpp make_wave, kmach_wave_warp).
inline float warp_knee(float warp) { return 0.5f - 0.48f * std::clamp(warp, 0.f, 1.f); }
inline float warp_phase(float warp, float x) {
    const float k = warp_knee(warp), u = std::clamp(x, 0.f, 1.f);
    return u < k ? 0.5f * u / k : 0.5f + 0.5f * (u - k) / (1.f - k);
}

}  // namespace kern::ui::mview
