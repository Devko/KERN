// KERN UI: the visualizer over the main area (BACKLOG UI24, docs/concept/26-visualizer.md). Up while
// the control map says so (SurfaceView.viz, v46: MASTER pad 57; a pad or a mode button leaves, the
// jog picks the kind). The header and the Q-Link strip stay: the knobs still work under it.
//
// The model and the kinds are core/viz.hpp; the pads' and the OLEDs' drawings viz_panel.cpp. This
// file is the screen's table: one drawing per kind (kScreen), an empty entry draws SPECTRUM.
// A touch anywhere on it is a pad press, so it leaves the same way the pads do.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "core/viz.hpp"
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/theme.hpp"

namespace kern::ui {
namespace {

constexpr int kVizPad = 56;   // MASTER pad 57 (personalities/step/bindings.cpp): any pad would do

// The drawing area under the title, above the frequency scale.
struct Area {
    float x, y, w, h;
};

viz::Ballistics ballistics() {
    viz::Ballistics b;
    b.floor_db = T.viz_floor_db;
    b.top_db = T.viz_top_db;
    b.tilt_db_oct = T.viz_tilt;
    b.rise_s = T.viz_rise;
    b.fall_per_s = T.viz_fall;
    b.peak_hold_s = T.viz_peak_hold;
    b.peak_fall_per_s = T.viz_peak_fall;
    return b;
}

// x of frequency hz on the bands' log axis.
float freq_x(const Area& a, float hz) {
    return a.x + a.w * std::log(hz / viz::kLoHz) / std::log(viz::kHiHz / viz::kLoHz);
}

// A ladder of segments from the bottom of [y, y + h), `level` of it lit, the cap at `cap` (0: none).
void ladder(Gfx& g, float x, float y, float w, float h, float level, float cap) {
    const int n = std::max(1, int(h / T.viz_seg));
    const float pitch = h / float(n), seg = pitch - T.viz_seg_gap;
    const int lit = int(level * float(n) + 0.5f);
    const int capi = cap > 0.f ? std::min(n - 1, int(cap * float(n))) : -1;
    for (int i = 0; i < n; ++i) {
        const float sy = y + h - float(i + 1) * pitch + T.viz_seg_gap;
        NVGcolor c = hex(T.field);
        if (i < lit) c = float(i) >= T.viz_hot_from * float(n) ? hex(T.viz_hot) : hex(T.viz_bar);
        else if (i == capi) c = hex(T.viz_cap);
        g.rect(x, sy, w, seg, c);
    }
}

// ---------------------------------------------------------------- SPECTRUM

void spectrum_screen(Gfx& g, const viz::Frame& f, const Area& a) {
    const float gap = T.viz_bar_gap;
    const float bw = (a.w - gap * float(kVizBands - 1)) / float(kVizBands);
    for (int n = 0; n < kVizBands; ++n)
        ladder(g, Gfx::snap(a.x + float(n) * (bw + gap)), a.y, std::floor(bw), a.h, f.band[n], f.peak[n]);
    static const struct { float hz; const char* s; } kTicks[] = {
        {50, "50"}, {100, "100"}, {200, "200"}, {500, "500"}, {1000, "1K"}, {2000, "2K"}, {5000, "5K"}, {10000, "10K"}};
    for (const auto& t : kTicks) g.legend(freq_x(a, t.hz), a.y + a.h + T.grid_unit, t.s, hex(T.text3), NVG_ALIGN_CENTER);
}

// ---------------------------------------------------------------- SCOPE

void scope_screen(Gfx& g, const viz::Frame& f, const Area& a) {
    NVGcontext* vg = g.vg;
    const float mid = a.y + a.h * .5f;
    g.hrule(a.x, Gfx::snap(mid), a.w, hex(T.rule));
    const int span = 192, s0 = viz::wave_start(f, span);   // 768 samples: 17 ms at 44.1 kHz
    const float gain = viz::wave_gain(f, s0, span);
    nvgBeginPath(vg);
    for (int i = 0; i < span; ++i) {
        const float w = std::clamp(f.wave[s0 + i] * gain, -1.f, 1.f);
        const float x = a.x + a.w * float(i) / float(span - 1), y = mid - w * a.h * .5f;
        if (i == 0) nvgMoveTo(vg, x, y);
        else nvgLineTo(vg, x, y);
    }
    nvgStrokeColor(vg, hex(T.viz_cap));
    nvgStrokeWidth(vg, T.rule_heavy);
    nvgStroke(vg);
    g.legend(a.x, a.y + a.h + T.grid_unit, "17 MS", hex(T.text3), NVG_ALIGN_LEFT);
}

// ---------------------------------------------------------------- the registry

// One entry per kind of core/viz.hpp, in its order. nullptr: SPECTRUM's.
using ScreenDraw = void (*)(Gfx&, const viz::Frame&, const Area&);
constexpr ScreenDraw kScreen[] = {
    spectrum_screen,   // Spectrum
    scope_screen,      // Scope
};
static_assert(sizeof kScreen / sizeof kScreen[0] == size_t(viz::kKinds), "one screen entry per viz kind (core/viz.hpp)");

class VizView : public Widget {
public:
    void update(Frame& f) override {
        const Model& m = f.m;
        up_ = m.engine && m.ev.version >= 46 && m.sv.viz;
        if (up_ || alpha_ > 0.f) {
            state_.step(m.ev, float(f.dt), ballistics());
            kind_ = viz::clamp_kind(m.sv.viz_kind);
            const float k = float(f.dt) / std::max(T.overlay_out, 1e-3f);
            alpha_ = std::clamp(alpha_ + (up_ ? k : -k), 0.f, 1.f);
            f.keep_alive();
        }
    }

    void draw(Frame& f) override {
        if (alpha_ <= 0.f) return;
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const float U = T.grid_unit;
        nvgSave(vg);
        nvgScissor(vg, rect.x, rect.y, rect.w, rect.h);
        nvgGlobalAlpha(vg, alpha_);
        g.rect(rect.x, rect.y, rect.w, rect.h, hex(T.bg));
        // Title: the kind, MASTER OUT, and how to leave.
        const float ty = rect.y + (T.viz_title_h - T.fs_viz_title * T.cap_h) * .5f;
        const float adv = g.text_cap(rect.x + 3 * U, ty, kSansBold, T.fs_viz_title, NVG_ALIGN_LEFT, hex(T.text),
                                     viz::info(kind_).name);
        g.legend(rect.x + 3 * U + adv + 2 * U, rect.y + T.viz_title_h * .5f - U, "MASTER OUT", hex(T.text3), NVG_ALIGN_LEFT);
        g.legend(rect.x + rect.w - 3 * U, rect.y + T.viz_title_h * .5f - U, "JOG: NEXT KIND    ANY PAD: BACK", hex(T.text2),
                 NVG_ALIGN_RIGHT);
        g.hrule(rect.x, rect.y + T.viz_title_h, rect.w, hex(T.rule));
        // The L / R meters on the right, the kind's drawing beside them.
        const float meters = 2 * T.viz_meter_w + 3 * U;
        const Area a{rect.x + 3 * U, rect.y + T.viz_title_h + 2 * U, rect.w - 6 * U - meters,
                     rect.h - T.viz_title_h - T.viz_foot_h - 3 * U};
        const viz::Frame& fr = state_.frame();
        (kScreen[kind_] ? kScreen[kind_] : kScreen[0])(g, fr, a);
        const char* lr[2] = {"L", "R"};
        for (int c = 0; c < 2; ++c) {
            const float mx = rect.x + rect.w - 3 * U - float(2 - c) * T.viz_meter_w - float(1 - c) * U;
            ladder(g, mx, a.y, T.viz_meter_w, a.h, fr.level[c], 0.f);
            g.legend(mx + T.viz_meter_w * .5f, a.y + a.h + U, lr[c], hex(T.text3), NVG_ALIGN_CENTER);
        }
        nvgRestore(vg);
    }

    bool hittable() const override { return up_; }
    bool hit_test(float x, float y) const override { return up_ && rect.contains(x, y); }
    // A touch is a pad press: the control map leaves the visualizer, the press plays nothing.
    bool press(Frame& f, Pointer&) override {
        if (!up_) return false;
        f.act.pad_down(kVizPad);
        down_ = true;
        return true;
    }
    void release(Frame& f, Pointer&) override {
        if (down_) f.act.pad_up(kVizPad);
        down_ = false;
    }

private:
    viz::State state_;
    int kind_ = 0;
    bool up_ = false, down_ = false;
    float alpha_ = 0.f;
};

}  // namespace

Widget* make_viz(Widget& parent) { return parent.add<VizView>(); }

}  // namespace kern::ui
