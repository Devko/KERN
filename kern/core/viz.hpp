// KERN: the visualizer's model (BACKLOG UI24, docs/concept/26-visualizer.md). The master out as
// moving bars on the pads, Q8's OLED and the screen. Shared by the panel (personalities/step/
// viz_panel.cpp, the surface thread) and the screen (ui/app/viz_view.cpp): both read the same
// EngineView fields (viz_band, master_meter, scope) through the same ballistics, so the three
// pictures move together.
//
// The kinds are a registry. A new animation is:
//   1. a line in KERN_VIZ_KINDS below (its id, the name the screen and the OLED print, one line
//      on what it shows);
//   2. its drawing in the panel's table (viz_panel.cpp kPanel: pads, OLED) and the screen's
//      (viz_view.cpp kScreen). Both tables have one entry per kind (static_assert); an entry left
//      empty draws SPECTRUM on that target.
// Nothing else changes: the jog steps through the kinds, the view carries the kind's number.
//
// The idle saver (BACKLOG UI35, docs/concept/46-idle-saver.md) is a second registry of the same shape,
// KERN_SAVER_KINDS, drawn by the same two tables files (kSaverPanel in viz_panel.cpp, kSaverScreen in
// viz_view.cpp). A saver kind is generative: nothing plays while it is up, so its drawings get the
// time since it started (SaverGen) and nothing else.
//
// Header only, no allocation: the surface thread runs it every frame.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include "../ipc/views.hpp"

namespace kern::viz {

// id, name (upper case, at most 12 characters: an OLED line), what it shows
#define KERN_VIZ_KINDS(X)                                                    \
    X(Spectrum, "SPECTRUM", "32 bands, low to high, with peak caps")         \
    X(Scope, "SCOPE", "the wave, held still on its rising zero crossing")

enum class Kind : uint8_t {
#define KERN_VIZ_ENUM(id, name, what) id,
    KERN_VIZ_KINDS(KERN_VIZ_ENUM)
#undef KERN_VIZ_ENUM
    kCount
};
constexpr int kKinds = int(Kind::kCount);

struct KindInfo {
    const char* name;
    const char* what;
};
inline constexpr KindInfo kKindInfo[] = {
#define KERN_VIZ_INFO(id, name, what) {name, what},
    KERN_VIZ_KINDS(KERN_VIZ_INFO)
#undef KERN_VIZ_INFO
};
static_assert(sizeof kKindInfo / sizeof kKindInfo[0] == size_t(kKinds), "one KindInfo per kind");

inline int clamp_kind(int k) { return k >= 0 && k < kKinds ? k : 0; }
inline const KindInfo& info(int k) { return kKindInfo[clamp_kind(k)]; }
// The kind `d` steps from k (the jog: one a click), round the list.
inline int step_kind(int k, int d) { return ((clamp_kind(k) + d) % kKinds + kKinds) % kKinds; }

// ---------------------------------------------------------------- the idle saver

// id, name (upper case, at most 12 characters), what it shows on the pads / the OLEDs / the screen
#define KERN_SAVER_KINDS(X)                                                                          \
    X(Aurora, "AURORA", "pads: a dim plasma; OLEDs: one ribbon across the eight; screen: drifting curtains")   \
    X(Fireflies, "FIREFLIES", "pads: a few warm lights wandering; OLEDs: twinkling stars; screen: a slow swarm") \
    X(Tide, "TIDE", "pads: rings from a drifting centre; OLEDs: one waterline across the eight; screen: layered swells")

enum class SaverKind : uint8_t {
#define KERN_SAVER_ENUM(id, name, what) id,
    KERN_SAVER_KINDS(KERN_SAVER_ENUM)
#undef KERN_SAVER_ENUM
    kCount
};
constexpr int kSaverKinds = int(SaverKind::kCount);
inline constexpr KindInfo kSaverInfo[] = {
#define KERN_SAVER_INFO(id, name, what) {name, what},
    KERN_SAVER_KINDS(KERN_SAVER_INFO)
#undef KERN_SAVER_INFO
};
static_assert(sizeof kSaverInfo / sizeof kSaverInfo[0] == size_t(kSaverKinds), "one KindInfo per saver kind");
inline int clamp_saver(int k) { return k >= 0 && k < kSaverKinds ? k : 0; }
inline const KindInfo& saver_info(int k) { return kSaverInfo[clamp_saver(k)]; }
// The kind after k: each start of the saver shows the next one.
inline int next_saver(int k) { return (clamp_saver(k) + 1) % kSaverKinds; }

// What a saver drawing gets: seconds since it started (a drawing is a pure function of it, so a
// still can be rendered at any time) and 0..1 fade-in. Never audio.
struct SaverGen {
    float t = 0.f;
    float fade = 1.f;
};
inline float saver_fade(float t) { return t >= 2.f ? 1.f : (t <= 0.f ? 0.f : t * 0.5f); }
// A smooth 0..1 hash of two integers (stars, fireflies: fixed places and phases without state).
inline float saver_hash(int a, int b) {
    uint32_t h = uint32_t(a) * 0x9E3779B1u ^ (uint32_t(b) + 0x7F4A7C15u) * 0x85EBCA6Bu;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    return float(h & 0xFFFFFFu) / float(0x1000000);
}

// ---------------------------------------------------------------- bands

// The bands are log-spaced from kLoHz to kHiHz: about a third of an octave each. Edge n, n = 0..32.
constexpr float kLoHz = 40.f, kHiHz = 16000.f;
inline float band_edge_hz(int n) { return kLoHz * std::pow(kHiHz / kLoHz, float(n) / float(kVizBands)); }
inline float band_hz(int n) { return std::sqrt(band_edge_hz(n) * band_edge_hz(n + 1)); }   // its centre

// How a band's dB becomes a bar, and how bars move. Every value has a default the panel uses; the
// screen takes them from the theme (motion.viz.*).
struct Ballistics {
    float floor_db = -60.f;      // a bar starts here (0) ...
    float top_db = -12.f;        // ... and is full here (1), after the tilt
    float tilt_db_oct = 3.f;     // music falls about 3 dB an octave: lifted round 1 kHz, the bars sit level
    float rise_s = 0.015f;       // a bar goes up with this time constant (near instant: a kick is a jump)
    float fall_per_s = 1.6f;     // and falls this much of the full height a second
    float peak_hold_s = 0.5f;    // a peak cap stays this long at the top ...
    float peak_fall_per_s = 0.7f;   // ... then falls this much a second
    float meter_floor_db = -48.f;   // the L / R meter: 0 here, 1 at full scale
};

// What a drawing gets. Every value 0..1 except the wave (-1..1).
struct Frame {
    float band[kVizBands];       // the band's bar
    float peak[kVizBands];       // its peak cap (>= band)
    float level[2];              // the master's L / R peak meter
    float energy;                // the bands' mean: for a drawing that pulses with the whole
    float bass;                  // the low bands' mean (bands 0-7, below 170 Hz)
    float onset;                 // 0, or 0.6-1 on the one frame a bass hit rises (a kick): its strength
    float centroid;              // where the energy sits, 0 lowest band .. 1 highest (0.5 when silent)
    float wave[256];             // EngineView.scope: the master's last 1024 samples, every 4th, oldest first
    bool live;                   // the engine analyses (viz_seq moves): else the bars rest at 0
};

// Maps a band's dB (EngineView.viz_band) to 0..1 with the tilt.
inline float band_level(int n, float db, const Ballistics& b) {
    const float t = db + b.tilt_db_oct * std::log2(band_hz(n) / 1000.f);
    const float k = (t - b.floor_db) / (b.top_db - b.floor_db);
    return k < 0.f ? 0.f : (k > 1.f ? 1.f : k);
}

// The ballistics over time: one per drawing target (each steps at its own frame rate).
class State {
public:
    // dt: seconds since the last step (capped: a stall does not throw the bars).
    void step(const EngineView& v, float dt, const Ballistics& b = Ballistics{}) {
        if (dt < 0.f) dt = 0.f;
        if (dt > 0.1f) dt = 0.1f;
        const bool has = v.version >= 46 && v.viz_seq != 0;
        f_.live = has;
        const float rise = 1.f - std::exp(-dt / (b.rise_s > 1e-4f ? b.rise_s : 1e-4f));
        float sum = 0.f;
        for (int n = 0; n < kVizBands; ++n) {
            const float target = has ? band_level(n, v.viz_band[n], b) : 0.f;
            float& x = f_.band[n];
            if (target > x) x += (target - x) * rise;
            else x = x - b.fall_per_s * dt < target ? target : x - b.fall_per_s * dt;
            float& p = f_.peak[n];
            if (x >= p) { p = x; hold_[n] = b.peak_hold_s; }
            else if (hold_[n] > 0.f) hold_[n] -= dt;
            else p = p - b.peak_fall_per_s * dt < x ? x : p - b.peak_fall_per_s * dt;
            sum += x;
        }
        f_.energy = sum / float(kVizBands);
        // Bass onset: the low bands jump 0.1 above where they were a tenth of a second ago (a kick on
        // a bass line counts, a held bass does not: it catches up with itself), and are above 0.2.
        // At most one a 0.2 s.
        float bass = 0.f, wsum = 0.f, wpos = 0.f;
        for (int n = 0; n < 8; ++n) bass += f_.band[n];
        bass *= 1.f / 8.f;
        for (int n = 0; n < kVizBands; ++n) { wsum += f_.band[n]; wpos += f_.band[n] * float(n); }
        since_onset_ += dt;
        f_.onset = 0.f;
        const float jump = bass - bass_lag_;
        if (has && bass > 0.2f && jump > 0.1f && since_onset_ > 0.2f) {
            f_.onset = 0.5f + jump * 1.5f > 1.f ? 1.f : 0.5f + jump * 1.5f;
            since_onset_ = 0.f;
        }
        bass_lag_ += (bass - bass_lag_) * (1.f - std::exp(-dt / 0.06f));
        f_.bass = bass;
        f_.centroid = wsum > 1e-3f ? wpos / (wsum * float(kVizBands - 1)) : 0.5f;
        for (int c = 0; c < 2; ++c) {
            const float a = v.master_meter[c];
            const float db = a > 1e-6f ? 20.f * std::log10(a) : -120.f;
            float k = 1.f - db / b.meter_floor_db;
            k = k < 0.f ? 0.f : (k > 1.f ? 1.f : k);
            float& m = f_.level[c];
            m = k > m ? k : (m - b.fall_per_s * dt < k ? k : m - b.fall_per_s * dt);
        }
        std::memcpy(f_.wave, v.scope, sizeof f_.wave);
    }
    const Frame& frame() const { return f_; }

private:
    Frame f_{};
    float hold_[kVizBands] = {};
    float since_onset_ = 1.f, bass_lag_ = 0.f;
};
static_assert(sizeof(EngineView::scope) == sizeof(Frame::wave), "Frame::wave holds EngineView.scope");

// The 32 bands over n columns (n <= 32): each column the loudest of its bands. out_peak may be null.
inline void columns(const Frame& f, int n, float* out, float* out_peak = nullptr) {
    for (int c = 0; c < n; ++c) {
        const int a = c * kVizBands / n, z = (c + 1) * kVizBands / n;
        float m = 0.f, p = 0.f;
        for (int i = a; i < z; ++i) {
            m = f.band[i] > m ? f.band[i] : m;
            p = f.peak[i] > p ? f.peak[i] : p;
        }
        out[c] = m;
        if (out_peak) out_peak[c] = p;
    }
}

// SCOPE: where to start `span` samples of the wave so a steady tone stands still: the first rising
// zero crossing in the first half, else 0.
inline int wave_start(const Frame& f, int span) {
    const int n = int(sizeof f.wave / sizeof f.wave[0]);
    for (int i = 1; i + span <= n && i < n / 2; ++i)
        if (f.wave[i - 1] <= 0.f && f.wave[i] > 0.f) return i;
    return 0;
}

// SCOPE: the gain that fills the height with the span's loudest sample, at most 8x (quiet noise
// stays small).
inline float wave_gain(const Frame& f, int s0, int span) {
    float m = 0.f;
    for (int i = s0; i < s0 + span && i < int(sizeof f.wave / sizeof f.wave[0]); ++i)
        m = std::fabs(f.wave[i]) > m ? std::fabs(f.wave[i]) : m;
    return 0.9f / (m > 0.9f / 8.f ? m : 0.9f / 8.f);
}

}  // namespace kern::viz
