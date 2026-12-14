// KERN STEP: the visualizer on the panel (BACKLOG UI24, docs/concept/26-visualizer.md): the 8 x 8 pads
// and the eight Q-Link OLEDs, over what the mode drew, while it is up (MASTER pad 57; a pad or a mode
// button leaves). The model and the list of kinds are core/viz.hpp; the screen's drawings are
// ui/app/viz_view.cpp.
//
// The three pictures are not the same animation (the owner, 2026-12-14, after the first Force look):
// the screen draws the spectrum as bars, the pads show the bass as rings from the middle (a few pads
// lit at a time), the OLEDs together are one strip, each showing its own four bands.
//
// Budgets: the pads go out in the one 0x65 repaint per frame like any page. The OLEDs are redrawn
// every frame but the encoder sends only those that changed, whole, within the A47 budget (8 frames
// a second for all eight, round robin, a knob in the hand first), so with music playing each OLED is
// refreshed about once a second and the bars are drawn for that: held peaks, heights in 2 px steps
// (a still bar is not sent again). An OLED whose knob is touched or was turned in the last second
// shows its own card.
#include <cmath>
#include "../../surface/oled.hpp"
#include "step_map.hpp"

namespace kern::step {

namespace {

using palette::Rgb8;

Rgb8 mixc(Rgb8 a, Rgb8 b, float t) {
    auto m = [t](uint8_t x, uint8_t y) { return uint8_t(float(x) + (float(y) - float(x)) * t + 0.5f); };
    return {m(a.r, b.r), m(a.g, b.g), m(a.b, b.b)};
}
constexpr Rgb8 kWhite{255, 255, 255};
// Low to high: magenta to mint (palette 12 .. 5), by where the energy sits. Red stays record and delete (08 §6).
constexpr int kColumnHue[8] = {12, 11, 10, 9, 8, 7, 6, 5};
constexpr uint64_t kKnobNs = 1000 * kMs;    // a knob in the hand this recently: its own card
constexpr uint64_t kNameNs = 1200 * kMs;    // a new kind's name on the OLED this long

// ---------------------------------------------------------------- SPECTRUM

// The pads: rings. A bass hit (viz::Frame::onset) starts one at the middle; it widens and fades in
// about 0.7 s, in the hue of where the energy sits (a kick magenta, a hat mint). Pads under 20 %
// stay dark, so a ring is a thin arc: 4-20 pads, mostly 8-16, with the four of the middle.
// The four middle pads breathe with the bass, so the visualizer is seen to be up in silence.
void spectrum_pads(const viz::Frame& f, VizRings& r, float dt, Rgb* px) {
    constexpr float kLife = 0.7f, kSpeed = 8.f, kWidth = 0.6f, kFloor = 0.2f;
    for (int i = 0; i < VizRings::kN; ++i)
        if (r.age[i] >= 0.f) r.age[i] = r.age[i] + dt > kLife ? -1.f : r.age[i] + dt;
    if (f.onset > 0.f) {
        int slot = -1;
        for (int i = 0; i < VizRings::kN && slot < 0; ++i)
            if (r.age[i] < 0.f) slot = i;
        if (slot < 0) {   // all in the air: the oldest is taken over
            slot = 0;
            for (int i = 1; i < VizRings::kN; ++i)
                if (r.age[i] > r.age[slot]) slot = i;
        }
        r.age[slot] = 0.f;
        r.strength[slot] = f.onset;
        r.hue[slot] = uint8_t(kColumnHue[int(f.centroid * 7.f + 0.5f)]);
    }
    for (int row = 0; row < 8; ++row) {
        for (int col = 0; col < 8; ++col) {
            const float dx = float(col) - 3.5f, dy = float(row) - 3.5f, d = std::sqrt(dx * dx + dy * dy);
            float best = 0.f;
            Rgb8 hue = palette::kTrack[kColumnHue[0]];
            for (int i = 0; i < VizRings::kN; ++i) {
                if (r.age[i] < 0.f) continue;
                const float w = 1.f - std::fabs(d - r.age[i] * kSpeed) / kWidth;
                const float level = w * (1.f - r.age[i] / kLife) * r.strength[i];
                if (level > best) { best = level; hue = palette::kTrack[r.hue[i]]; }
            }
            const bool core = row >= 3 && row <= 4 && col >= 3 && col <= 4;
            if (core) {
                const float c = 0.1f + 0.45f * f.bass;
                if (c > best) { best = c; hue = palette::kTrack[kColumnHue[int(f.centroid * 7.f + 0.5f)]]; }
            }
            px[row * 8 + col] = best < kFloor && !core ? Rgb{0, 0, 0} : pad_light(mixc(hue, kWhite, 0.25f * best), best);
        }
    }
}

// OLED k of eight shows bands 4k .. 4k+3: four bars with held peaks. The bar is the level, the cap the
// highest the bar had in the last half second (viz::State peak), so a once-a-second frame still shows
// what happened in between.
void spectrum_oled(const viz::Frame& f, Oled& o, int k) {
    for (int i = 0; i < 4; ++i) {
        const int n = 4 * k + i, x = 4 + i * 31;
        const int h = int(f.band[n] * 16.f + 0.5f) * 2, p = int(f.peak[n] * 16.f + 0.5f) * 2;
        if (h > 0) o.fill(x, kOledH - h, 24, h);
        if (p > h + 1) {
            o.hline(x, kOledH - p, 24);
            o.hline(x, kOledH - p + 1, 24);
        }
    }
    if (!f.live) o.dotted_hline(0, kOledH - 1, kOledW);
}

// ---------------------------------------------------------------- SCOPE

// The pads: one dot a column tracing the wave, a second dim one beside it: 8 to 12 pads.
void scope_pads(const viz::Frame& f, VizRings&, float, Rgb* px) {
    const int span = 128, s0 = viz::wave_start(f, span);
    const float gain = viz::wave_gain(f, s0, span);
    const Rgb8 hue = palette::kTrack[6];
    for (int c = 0; c < 8; ++c) {
        float w = f.wave[s0 + c * span / 8] * gain;
        w = w < -1.f ? -1.f : (w > 1.f ? 1.f : w);
        const float y = (1.f - w) * 3.5f;             // 0 top .. 7 bottom
        for (int r = 0; r < 8; ++r) {
            const float d = std::fabs(float(r) - y);
            const float level = d < 0.75f ? 1.f - 0.5f * d / 0.75f : 0.f;
            px[r * 8 + c] = level > 0.f ? pad_light(d < 0.5f ? mixc(hue, kWhite, 0.3f) : hue, level) : Rgb{0, 0, 0};
        }
    }
}

// OLED k of eight shows the wave's samples 32k .. 32k+31, four pixels a sample: the eight together are
// the whole 256-sample wave across the Q-Link row.
void scope_oled(const viz::Frame& f, Oled& o, int k) {
    const float gain = viz::wave_gain(f, 0, 256);
    int prev = -1;
    for (int i = 0; i < 32; ++i) {
        float w = f.wave[32 * k + i] * gain;
        w = w < -1.f ? -1.f : (w > 1.f ? 1.f : w);
        const int y = int((1.f - w) * float(kOledH - 1) * 0.5f + 0.5f) & ~1;   // 2 px steps: a still wave is not resent
        if (prev < 0) prev = y;
        const int a = prev < y ? prev : y, b = prev < y ? y : prev;
        o.vline(4 * i, a, b - a + 1);
        o.hline(4 * i, y, 4);
        prev = y;
    }
}

// ---------------------------------------------------------------- the registry

// One entry per kind of core/viz.hpp, in its order: the pads' drawing and one OLED's (k of eight).
struct PanelKind {
    void (*pads)(const viz::Frame&, VizRings&, float dt, Rgb* px);
    void (*oled)(const viz::Frame&, Oled& o, int k);
};
constexpr PanelKind kPanel[] = {
    {spectrum_pads, spectrum_oled},   // Spectrum
    {scope_pads, scope_oled},         // Scope
};
static_assert(sizeof kPanel / sizeof kPanel[0] == size_t(viz::kKinds), "one panel entry per viz kind (core/viz.hpp)");

}  // namespace

void StepMap::render_viz(SurfaceOut& out, uint64_t now) {
    if (!viz_on()) { viz_t_ = 0; return; }
    const float dt = viz_t_ ? float(double(now - viz_t_) / 1e9) : 0.f;
    viz_t_ = now;
    viz_state_.step(view_, dt);
    const viz::Frame& f = viz_state_.frame();
    const PanelKind& k = kPanel[viz::clamp_kind(viz_kind_)];
    k.pads(f, viz_rings_, dt > 0.1f ? 0.1f : dt, out.pads);

    if (viz_kind_seen_ != viz_kind_) { viz_kind_seen_ = viz_kind_; viz_kind_t_ = now; }   // its name, briefly
    for (int q = 0; q < 8; ++q) {
        const uint64_t turned = knob_last_turn_[q];
        if ((touched_ & (1u << q)) || (turned && now - turned < kKnobNs)) continue;   // that knob's own card
        Oled o(out, q);
        o.clear();
        k.oled(f, o, q);
        if (q == 0 && now - viz_kind_t_ < kNameNs) o.chip(fonts::small, 0, 0, viz::info(viz_kind_).name);
    }
}

}  // namespace kern::step
