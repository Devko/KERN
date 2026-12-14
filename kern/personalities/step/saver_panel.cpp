// KERN STEP: the idle saver on the panel (BACKLOG UI35, docs/concept/46-idle-saver.md): the 8 x 8 pads
// and the eight Q-Link OLEDs, after the idle time without input while the transport is stopped.
//
// Two parts:
//   - the state (saver_gate, saver_tick): when it starts, and how an input wakes it. The first input
//     only wakes it: the event and the rest of its gesture (the release, a knob's turns while it is
//     touched) never reach the control map. Control::ScreenTouch is kern-ui's "the screen was
//     touched": it counts as input and is never acted on.
//   - the drawings (kSaverPanel): one entry per kind of core/viz.hpp KERN_SAVER_KINDS, a pure
//     function of the seconds since the start, so nothing is kept between frames. The screen's
//     drawings are ui/app/saver_view.cpp, the registry's recipe is core/viz.hpp.
//
// The OLEDs take whole frames only, 8 a second for all eight together [V:S18], so each is refreshed
// about once a second: their drawings move slowly in 2 px steps (a still image is not sent again)
// and are one picture across the eight (the strip). The pads go out in the one repaint per frame;
// they step 20 times a second, not 60.
#include <cmath>
#include "../../core/settings.hpp"
#include "../../surface/oled.hpp"
#include "step_map.hpp"

namespace kern::step {

// ---------------------------------------------------------------- state

bool StepMap::saver_gate(const ControlEvent& e, uint64_t now) {
    const unsigned c = unsigned(e.control);
    static_assert(unsigned(Control::kControlCount) <= 192, "saver_swallow_ holds a bit per control");
    if (c >= unsigned(Control::kControlCount)) return false;   // kern-ui (re)attached: not an input
    const int w = int(c / 64);
    const uint64_t bit = 1ull << (c % 64);
    const bool down = e.kind == EventKind::Press || e.kind == EventKind::Touch;
    const bool up = e.kind == EventKind::Release || e.kind == EventKind::Untouch;
    const bool screen = e.control == Control::ScreenTouch;
    saver_input_ = now;
    if (saver_swallow_[w] & bit) {   // the rest of the gesture that woke it
        if (up) saver_swallow_[w] &= ~bit;
        return true;
    }
    if (saver_) {
        saver_ = false;
        if (up && !screen) return false;   // a release of something held before it started: let it end
        if (down) saver_swallow_[w] |= bit;
        return true;
    }
    return screen;   // a touch of the screen restarts the idle time and nothing else
}

void StepMap::saver_tick(uint64_t now) {
    if (saver_input_ == 0) saver_input_ = now;
    const bool allowed = have_view_ && view_.version >= 62 && view_.set_saver == 1;
    // Running means in use: the idle time counts from the stop. The visualizer is an animation of its own.
    const bool busy = view_.playing || view_.recording || viz_on();
    if (!allowed || busy) {
        saver_ = false;
        saver_input_ = now;
        return;
    }
    if (saver_) return;
    const uint64_t idle = uint64_t(settings::saver_minutes(view_.set_saver_time)) * 60ull * 1000ull * kMs;
    if (now - saver_input_ < idle) return;
    saver_ = true;
    saver_t0_ = now;
    saver_kind_ = uint8_t(viz::clamp_saver(saver_next_));
    saver_next_ = uint8_t(viz::next_saver(saver_kind_));
}

// ---------------------------------------------------------------- drawings

namespace {

using palette::Rgb8;
constexpr float kTau = 6.2831853f;
constexpr float kPadStep = 1.f / 20.f;   // the pads' time step

Rgb8 mixc(Rgb8 a, Rgb8 b, float t) {
    t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
    auto m = [t](uint8_t x, uint8_t y) { return uint8_t(float(x) + (float(y) - float(x)) * t + 0.5f); };
    return {m(a.r, b.r), m(a.g, b.g), m(a.b, b.b)};
}
float clamp01(float x) { return x < 0.f ? 0.f : (x > 1.f ? 1.f : x); }
Rgb8 hue(int i) { return palette::kTrack[i % palette::kCount]; }
// A pad: colour at perceived level (0..1), dark under the floor so the picture has a shape.
Rgb pad_px(Rgb8 c, float level, float floor = 0.1f) {
    return level < floor ? Rgb{0, 0, 0} : pad_light(mixc(c, {255, 255, 255}, 0.15f * level), clamp01(level));
}
// The OLED strip: x across the eight (0..1023) of OLED k's column x.
inline int strip_x(int k, int x) { return 128 * k + x; }

// ---------------------------------------------------------------- AURORA

// Pads: a plasma, four slow waves added, mint through indigo to magenta, about half of the pads dark.
void aurora_pads(const viz::SaverGen& g, Rgb* px) {
    const float t = g.t;
    for (int r = 0; r < 8; ++r)
        for (int c = 0; c < 8; ++c) {
            const float dx = float(c) - 3.5f, dy = float(r) - 3.5f;
            const float n = std::sin(float(c) * 0.75f + t * 0.31f) + std::sin(float(r) * 0.62f - t * 0.23f) +
                            std::sin(float(c + r) * 0.41f + t * 0.17f) + std::sin(std::sqrt(dx * dx + dy * dy) * 0.7f - t * 0.2f);
            const float u = clamp01((n + 4.f) * 0.125f);
            const Rgb8 col = u < 0.5f ? mixc(hue(5), hue(9), u * 2.f) : mixc(hue(9), hue(12), (u - 0.5f) * 2.f);
            px[r * 8 + c] = pad_px(col, (0.06f + 0.44f * u * u) * g.fade, 0.15f);
        }
}

// OLEDs: two ribbons across the eight, the lower one dotted; a dithered veil under the upper one.
void aurora_oled(const viz::SaverGen& g, Oled& o, int k) {
    const float t = g.t;
    for (int x = 0; x < 128; x += 2) {
        const float X = float(strip_x(k, x));
        const float a = 13.f + 7.f * std::sin(X * 0.0095f + t * 0.05f) + 3.f * std::sin(X * 0.027f - t * 0.04f);
        const float b = 19.f + 6.f * std::sin(X * 0.0072f - t * 0.045f + 2.f) + 2.f * std::sin(X * 0.031f + t * 0.05f);
        const int ya = int(a) & ~1, yb = int(b) & ~1;
        o.fill(x, ya, 2, 2);
        o.dither(x, ya + 2, 2, 4);
        o.px(x, yb);
    }
}

// ---------------------------------------------------------------- FIREFLIES

constexpr int kFlies = 5;
constexpr int kFlyHue[kFlies] = {3, 1, 5, 2, 0};   // lime, amber, mint, yellow, orange

// Pads: five warm lights wandering on slow Lissajous paths, each blinking on its own beat.
void fireflies_pads(const viz::SaverGen& g, Rgb* px) {
    const float t = g.t;
    float fx[kFlies], fy[kFlies], fb[kFlies];
    for (int i = 0; i < kFlies; ++i) {
        const float h1 = viz::saver_hash(i, 1), h2 = viz::saver_hash(i, 2), h3 = viz::saver_hash(i, 3);
        fx[i] = 3.5f + 3.3f * std::sin(t * (0.10f + 0.10f * h1) + h2 * kTau);
        fy[i] = 3.5f + 3.3f * std::sin(t * (0.08f + 0.10f * h2) + h3 * kTau);
        const float s = 0.5f + 0.5f * std::sin(t * (0.5f + 0.5f * h3) + h1 * kTau);
        fb[i] = 0.25f + 0.75f * s * s;
    }
    for (int r = 0; r < 8; ++r)
        for (int c = 0; c < 8; ++c) {
            float best = 0.f;
            int who = 0;
            for (int i = 0; i < kFlies; ++i) {
                const float dx = float(c) - fx[i], dy = float(r) - fy[i];
                const float l = std::exp(-(dx * dx + dy * dy) / 0.55f) * fb[i];
                if (l > best) { best = l; who = i; }
            }
            px[r * 8 + c] = pad_px(hue(kFlyHue[who]), best * 0.85f * g.fade, 0.1f);
        }
}

// OLEDs: stars at fixed places, each twinkling on a period of 25 to 60 s: a point, then a small
// cross at its brightest. A picture changes a few times a minute, so it is rarely sent.
void fireflies_oled(const viz::SaverGen& g, Oled& o, int k) {
    constexpr int kStars = 4;
    for (int i = 0; i < kStars; ++i) {
        const int id = k * 16 + i;
        const int x = 3 + (int(viz::saver_hash(id, 1) * 120.f) & ~1), y = 3 + (int(viz::saver_hash(id, 2) * 26.f) & ~1);
        const float w = kTau / (25.f + 35.f * viz::saver_hash(id, 3));
        const float s = std::sin(g.t * w + viz::saver_hash(id, 4) * kTau);
        if (s > 0.8f) {
            o.hline(x - 2, y, 5);
            o.vline(x, y - 2, 5);
        } else if (s > 0.35f) {
            o.hline(x - 1, y, 3);
            o.vline(x, y - 1, 3);
        } else if (s > -0.2f) {
            o.px(x, y);
        }
    }
}

// ---------------------------------------------------------------- TIDE

// Pads: rings widening from a centre that drifts slowly about the middle, cyan to blue.
void tide_pads(const viz::SaverGen& g, Rgb* px) {
    const float t = g.t;
    const float cx = 3.5f + 2.4f * std::sin(t * 0.11f), cy = 3.5f + 2.4f * std::cos(t * 0.083f);
    for (int r = 0; r < 8; ++r)
        for (int c = 0; c < 8; ++c) {
            const float dx = float(c) - cx, dy = float(r) - cy, d = std::sqrt(dx * dx + dy * dy);
            const float ring = 0.5f + 0.5f * std::cos(d * 1.5f - t * 0.9f);
            const float l = ring * ring * ring * (0.6f - d * 0.045f);
            px[r * 8 + c] = pad_px(mixc(hue(6), hue(8), d / 6.f), l * g.fade, 0.1f);
        }
}

// OLEDs: one waterline across the eight, a dithered body under it that rises and falls over minutes.
void tide_oled(const viz::SaverGen& g, Oled& o, int k) {
    const float t = g.t;
    for (int x = 0; x < 128; x += 2) {
        const float X = float(strip_x(k, x));
        const float y = 13.f + 4.f * std::sin(t * 0.03f) + 3.f * std::sin(X * 0.02f - t * 0.12f) + 1.5f * std::sin(X * 0.055f + t * 0.09f);
        const int yi = int(y) & ~1;
        o.fill(x, yi, 2, 2);
        o.dither(x, yi + 2, 2, 8);
        if (((x / 2) & 7) == 0) o.px(x, yi + 14);   // a spark of light on the deep
    }
}

// ---------------------------------------------------------------- the registry

// One entry per kind of core/viz.hpp KERN_SAVER_KINDS, in its order: the pads' drawing (all 64) and one
// OLED's (k of eight).
struct SaverPanelKind {
    void (*pads)(const viz::SaverGen&, Rgb* px);
    void (*oled)(const viz::SaverGen&, Oled& o, int k);
};
constexpr SaverPanelKind kSaverPanel[] = {
    {aurora_pads, aurora_oled},         // Aurora
    {fireflies_pads, fireflies_oled},   // Fireflies
    {tide_pads, tide_oled},             // Tide
};
static_assert(sizeof kSaverPanel / sizeof kSaverPanel[0] == size_t(viz::kSaverKinds), "one panel entry per saver kind (core/viz.hpp)");

}  // namespace

void StepMap::render_saver(SurfaceOut& out, uint64_t now) {
    if (!saver_) return;
    viz::SaverGen g;
    g.t = float(double(now - saver_t0_) / 1e9);
    g.fade = viz::saver_fade(g.t);
    const SaverPanelKind& k = kSaverPanel[viz::clamp_saver(saver_kind_)];
    viz::SaverGen gp = g;
    gp.t = std::floor(g.t / kPadStep) * kPadStep;
    k.pads(gp, out.pads);
    for (int q = 0; q < 8; ++q) {
        Oled o(out, q);
        o.clear();
        k.oled(g, o, q);
    }
}

}  // namespace kern::step
