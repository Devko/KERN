// KERN UI: the idle saver over the whole screen (BACKLOG UI35, docs/concept/46-idle-saver.md). Up while
// the control map says so (SurfaceView.saver, v62: after the idle time without input with the
// transport stopped). Any touch wakes it: the touch is also sent as Control::ScreenTouch (app.cpp
// pointer_down), which the map counts as input and never acts on, and this widget takes the touch so
// nothing under it sees it.
//
// The kinds are core/viz.hpp KERN_SAVER_KINDS; this file is the screen's table (kSaverScreen), the
// pads' and the OLEDs' drawings are personalities/step/saver_panel.cpp. Each drawing is a pure
// function of the seconds since the start (viz::SaverGen), so a still can be rendered at any time
// (ui/tools). Colours are the track palette on a near-black ground, in both themes.
#include <algorithm>
#include <cmath>
#include "core/viz.hpp"
#include "ipc/palette.hpp"
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/theme.hpp"

namespace kern::ui {
namespace {

constexpr float kTau = 6.2831853f;
constexpr float kFadeOut = 0.25f;   // seconds, on a touch

NVGcolor col(int i, float a) { return track_col(i % palette::kCount, a); }   // the track colours (themed)
NVGcolor ground(float k) { return nvgLerpRGBA(hex(T.saver_ground0), hex(T.saver_ground1), k); }

void backdrop(NVGcontext* vg, float W, float H, float top, float bottom) {
    nvgBeginPath(vg);
    nvgRect(vg, 0, 0, W, H);
    nvgFillPaint(vg, nvgLinearGradient(vg, 0, 0, 0, H, ground(top), ground(bottom)));
    nvgFill(vg);
}

// ---------------------------------------------------------------- AURORA

// Curtains: four soft bands, each lit along a slowly bending upper edge that fades downwards.
void aurora_screen(NVGcontext* vg, const viz::SaverGen& g, float W, float H) {
    backdrop(vg, W, H, 0.2f, 1.f);
    constexpr int kCurtains = 4, kHue[kCurtains] = {5, 9, 12, 6};
    constexpr float kStep = 24.f;
    for (int i = 0; i < kCurtains; ++i) {
        const float fi = float(i);
        auto edge = [&](float x) {
            return H * (0.30f + 0.09f * fi) + 0.11f * H * std::sin(x * 0.0042f * (1.f + 0.3f * fi) + g.t * 0.06f * (1.f + 0.2f * fi) + fi * 1.7f) +
                   0.045f * H * std::sin(x * 0.011f - g.t * 0.08f + fi);
        };
        const float depth = H * 0.34f;
        nvgBeginPath(vg);
        float top = H, bot = 0.f;
        for (float x = 0.f; x <= W + kStep; x += kStep) {
            const float y = edge(x);
            top = std::min(top, y);
            bot = std::max(bot, y);
            if (x == 0.f) nvgMoveTo(vg, x, y);
            else nvgLineTo(vg, x, y);
        }
        for (float x = W + kStep; x >= 0.f; x -= kStep) nvgLineTo(vg, x, edge(x) + depth);
        nvgClosePath(vg);
        nvgFillPaint(vg, nvgLinearGradient(vg, 0, top, 0, bot + depth, col(kHue[i], 0.34f * g.fade), col(kHue[i], 0.f)));
        nvgFill(vg);
    }
}

// ---------------------------------------------------------------- FIREFLIES

// A slow swarm: forty lights on wide Lissajous paths, each with a halo and its own blink.
void fireflies_screen(NVGcontext* vg, const viz::SaverGen& g, float W, float H) {
    backdrop(vg, W, H, 0.6f, 0.2f);
    constexpr int kN = 40, kHue[5] = {3, 1, 5, 2, 0};
    for (int i = 0; i < kN; ++i) {
        const float h1 = viz::saver_hash(i, 11), h2 = viz::saver_hash(i, 12), h3 = viz::saver_hash(i, 13), h4 = viz::saver_hash(i, 14);
        const float x = W * (0.5f + 0.46f * std::sin(g.t * (0.025f + 0.05f * h1) + h2 * kTau)) + 14.f * std::sin(g.t * 0.4f * h3 + h4 * kTau);
        const float y = H * (0.5f + 0.44f * std::sin(g.t * (0.02f + 0.05f * h2) + h3 * kTau)) + 10.f * std::sin(g.t * 0.33f * h1 + h3 * kTau);
        const float s = std::max(0.f, std::sin(g.t * (0.35f + 0.5f * h4) + h1 * kTau));
        const float b = (0.12f + 0.88f * s * s) * g.fade;
        const float r = 10.f + 30.f * h3;
        nvgBeginPath(vg);
        nvgCircle(vg, x, y, r);
        nvgFillPaint(vg, nvgRadialGradient(vg, x, y, 0.f, r, col(kHue[i % 5], 0.55f * b), col(kHue[i % 5], 0.f)));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgCircle(vg, x, y, 1.6f);
        NVGcolor core = hex(T.saver_spark);
        core.a = 0.9f * b;
        nvgFillColor(vg, core);
        nvgFill(vg);
    }
}

// ---------------------------------------------------------------- TIDE

// A moon and five layers of swell, cyan to deep blue, rising and falling over minutes.
void tide_screen(NVGcontext* vg, const viz::SaverGen& g, float W, float H) {
    backdrop(vg, W, H, 0.3f, 0.9f);
    const float mx = W * (0.70f + 0.08f * std::sin(g.t * 0.01f)), my = H * (0.26f + 0.03f * std::sin(g.t * 0.013f));
    nvgBeginPath(vg);
    nvgCircle(vg, mx, my, H * 0.34f);
    nvgFillPaint(vg, nvgRadialGradient(vg, mx, my, H * 0.04f, H * 0.34f, col(15, 0.30f * g.fade), col(15, 0.f)));
    nvgFill(vg);
    nvgBeginPath(vg);
    nvgCircle(vg, mx, my, H * 0.045f);
    nvgFillColor(vg, col(15, 0.75f * g.fade));
    nvgFill(vg);
    constexpr int kLayers = 5;
    constexpr float kStep = 20.f;
    const float rise = 0.04f * H * std::sin(g.t * 0.03f);
    for (int i = 0; i < kLayers; ++i) {
        const float fi = float(i);
        const float base = H * (0.52f + 0.09f * fi) + rise * (1.f + 0.3f * fi);
        const float amp = H * (0.018f + 0.008f * fi);
        nvgBeginPath(vg);
        nvgMoveTo(vg, 0, H);
        for (float x = 0.f; x <= W + kStep; x += kStep)
            nvgLineTo(vg, x, base + amp * std::sin(x * (0.006f + 0.0012f * fi) - g.t * (0.16f + 0.05f * fi) + fi * 2.1f) +
                                 0.4f * amp * std::sin(x * 0.019f + g.t * 0.1f + fi));
        nvgLineTo(vg, W + kStep, H);
        nvgClosePath(vg);
        nvgFillPaint(vg, nvgLinearGradient(vg, 0, base - amp, 0, H, col(i < 2 ? 6 : 7 + (i - 2), (0.26f - 0.03f * fi) * g.fade), col(8, 0.05f * g.fade)));
        nvgFill(vg);
    }
}

// ---------------------------------------------------------------- the registry

// One entry per kind of core/viz.hpp KERN_SAVER_KINDS, in its order.
using SaverDraw = void (*)(NVGcontext*, const viz::SaverGen&, float W, float H);
constexpr SaverDraw kSaverScreen[] = {
    aurora_screen,      // Aurora
    fireflies_screen,   // Fireflies
    tide_screen,        // Tide
};
static_assert(sizeof kSaverScreen / sizeof kSaverScreen[0] == size_t(viz::kSaverKinds), "one screen entry per saver kind (core/viz.hpp)");

class SaverView : public Widget {
public:
    void update(Frame& f) override {
        const Model& m = f.m;
        const bool was = up_;
        up_ = m.engine && m.ev.version >= 62 && m.sv.saver;
        if (up_ && !was) t_ = 0.f;
        if (up_) t_ += float(f.dt);
        if (up_ || alpha_ > 0.f) {
            kind_ = viz::clamp_saver(m.sv.saver_kind);
            alpha_ = std::clamp(alpha_ + (up_ ? float(f.dt) * 2.f : -float(f.dt) / kFadeOut), 0.f, 1.f);
            f.keep_alive();
        }
    }

    void draw(Frame& f) override {
        if (alpha_ <= 0.f) return;
        NVGcontext* vg = f.vg;
        nvgSave(vg);
        nvgScissor(vg, rect.x, rect.y, rect.w, rect.h);
        nvgGlobalAlpha(vg, alpha_);
        nvgTranslate(vg, rect.x, rect.y);
        viz::SaverGen g;
        g.t = t_;
        g.fade = viz::saver_fade(t_);
        kSaverScreen[kind_](vg, g, rect.w, rect.h);
        nvgRestore(vg);
    }

    // The whole screen while it is up: the touch that wakes it goes no further.
    bool hittable() const override { return up_; }
    bool hit_test(float x, float y) const override { return up_ && rect.contains(x, y); }
    bool press(Frame&, Pointer&) override { return up_; }

private:
    int kind_ = 0;
    bool up_ = false;
    float alpha_ = 0.f, t_ = 0.f;
};

}  // namespace

Widget* make_saver(Widget& parent) { return parent.add<SaverView>(); }

}  // namespace kern::ui
