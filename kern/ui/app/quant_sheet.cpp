// KERN UI: the QUANTIZE / HUMANIZE sheet (SQ17b, docs/concept/44-quantize-humanize.md; UIC8). The panel's
// SELECT + REC and EDIT + REC run fixed values (STEP grid, 100 %; +-6 ticks, +-10 velocity); here the
// choices are the hand's: the grid (STEP, 2 STEPS, 4 STEPS), the strength 0..100 %, the timing 0..23
// ticks and the velocity 0..63 either way. QUANTIZE and HUMANIZE send Cmd::Quantize / Cmd::Humanize for
// the selected track (the whole track, one undo step, as the panel's). The sheet opens from the QUANT key
// on the STEP page (step.cpp), and closes with CLOSE, a tap outside, or leaving STEP.
//
// The grammar of the panel look: ruled cells, the choice made reversed, a value slider a flat block in
// one ink with its handle a line; nothing here is needed to quantize: the panel does it.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "core/quantize.hpp"
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/theme.hpp"
#include "ui/app/touch.hpp"

namespace kern::ui {
namespace {

enum Slider { kStrength, kTiming, kVelocity, kSliders };

class QuantSheet : public Widget {
public:
    bool hittable() const override { return true; }
    bool hit_test(float, float) const override { return true; }   // a tap outside the panel closes it

    // ---- geometry: a panel centred in the main area; rows of 72 px under a 56 px title
    static float U() { return T.grid_unit; }
    float pw() const { return 720.f; }
    float ph() const { return 56.f + 4 * 72.f + 40.f; }
    Rect panel() const { return {rect.x + (rect.w - pw()) * .5f, rect.y + (rect.h - ph()) * .5f, pw(), ph()}; }
    Rect close_cell() const { const Rect p = panel(); return {p.r() - 144.f, p.y, 144.f, 56.f}; }
    float row_y(int r) const { return panel().y + 56.f + 72.f * float(r); }
    Rect grid_cell(int i) const { return {panel().x + 168.f + 120.f * float(i), row_y(0) + 8.f, 120.f, 56.f}; }
    Rect slider(int s) const { return {panel().x + 168.f, row_y(s + 1) + 8.f, 360.f, 56.f}; }
    Rect go(bool human) const {
        const Rect p = panel();
        return {p.r() - 168.f, row_y(human ? 2 : 0) + 8.f, 144.f, 136.f};
    }

    void update(Frame& f) override {
        App& app = f.act.app();
        if (app.page() != Page::Step || !f.m.engine) app.set_quant_up(false);
        if (drag_ >= 0 || flash_ > 0) f.keep_alive();
        flash_ = std::max(0.f, flash_ - f.dt * 4.f);
    }

    void draw(Frame& f) override {
        Gfx& g = f.g;
        const Model& m = f.m;
        const float u = U();
        g.rect(rect.x, rect.y, rect.w, rect.h, hex(T.overlay_scrim, T.overlay_dim));
        const Rect p = panel();
        g.rect(p.x, p.y, p.w, p.h, hex(T.bg));
        g.frame(p.x, p.y, p.w, p.h, T.rule_w, hex(T.rule));
        // Title
        const int t = m.ev.selected_track;
        char title[48];
        std::snprintf(title, sizeof title, "QUANTIZE  \xC2\xB7  %s", t < m.ev.track_count ? m.ev.tracks[t].name : "");
        g.text_cap(p.x + 4 * u, p.y + 3 * u, kSansBold, T.fs22, NVG_ALIGN_LEFT, hex(T.text), title);
        const Rect cl = close_cell();
        g.ruled_cell(cl.x, cl.y, cl.w, cl.h);
        g.text_cap(cl.cx(), cl.cy() - T.fs14 * T.cap_h * .5f, kSansBold, T.fs14, NVG_ALIGN_CENTER, hex(T.text2), "CLOSE");
        g.hrule(p.x, p.y + 56.f, p.w, hex(T.rule));
        // QUANTIZE: the grid and the strength
        g.legend(p.x + 4 * u, row_y(0) + 8.f + 22.f, "GRID", hex(T.text2));
        for (int i = 0; i < kQuantGrids; ++i) {
            const Rect c = grid_cell(i);
            g.ruled_cell(c.x, c.y, c.w, c.h);
            const bool on = i == grid_;
            if (on) g.reversed(c.x + 1, c.y + 1, c.w - 1, c.h - 1);
            g.text_cap(c.cx(), c.cy() - T.fs17 * T.cap_h * .5f, kSansBold, T.fs17, NVG_ALIGN_CENTER, on ? hex(T.ink) : hex(T.text), quant_grid_name(i));
        }
        draw_slider(g, kStrength, "STRENGTH", "%d %%", strength_);
        draw_slider(g, kTiming, "TIMING", "\xC2\xB1%d TICKS", timing_);
        draw_slider(g, kVelocity, "VELOCITY", "\xC2\xB1%d", vel_);
        draw_go(g, false, "QUANTIZE", "THE WHOLE TRACK");
        draw_go(g, true, "HUMANIZE", "TIMING AND VELOCITY");
        g.legend(p.x + 4 * u, p.b() - 28.f, "UNDO TAKES IT BACK  \xC2\xB7  SELECT + REC AND EDIT + REC RUN THE FIXED VALUES", hex(T.text3));
    }

    bool press(Frame&, Pointer& p) override {
        const int id = p.id < 0 ? 0 : p.id % kPtr;
        down_[id] = Hit{};
        if (close_cell().contains(p.x, p.y)) { down_[id].kind = Hit::Close; return true; }
        if (go(false).contains(p.x, p.y)) { down_[id].kind = Hit::Quantize; return true; }
        if (go(true).contains(p.x, p.y)) { down_[id].kind = Hit::Humanize; return true; }
        for (int i = 0; i < kQuantGrids; ++i)
            if (grid_cell(i).contains(p.x, p.y)) { down_[id] = {Hit::Grid, i}; return true; }
        for (int s = 0; s < kSliders; ++s) {
            const Rect r = slider(s);
            if (grow_to(r, 0, T.touch_min).contains(p.x, p.y)) {
                down_[id] = {Hit::Slide, s};
                drag_ = s;
                set_slider(s, p.x);
                return true;
            }
        }
        if (!panel().contains(p.x, p.y)) down_[id].kind = Hit::Outside;
        return true;
    }
    void drag(Frame&, Pointer& p) override {
        const Hit& h = down_[p.id < 0 ? 0 : p.id % kPtr];
        if (h.kind == Hit::Slide) set_slider(h.i, p.x);
    }
    void release(Frame& f, Pointer& p) override {
        Hit& h = down_[p.id < 0 ? 0 : p.id % kPtr];
        const Hit k = h;
        h = Hit{};
        if (k.kind == Hit::Slide) { drag_ = -1; return; }
        if (p.moved) return;
        App& app = f.act.app();
        const int t = f.m.ev.selected_track;
        switch (k.kind) {
        case Hit::Close: case Hit::Outside: app.set_quant_up(false); break;
        case Hit::Grid: if (grid_cell(k.i).contains(p.x, p.y)) grid_ = k.i; break;
        case Hit::Quantize:
            if (go(false).contains(p.x, p.y)) { f.act.cmd(Cmd::Quantize, t, 0, 0, grid_, strength_); flash_ = 1.f; flash_human_ = false; }
            break;
        case Hit::Humanize:
            if (go(true).contains(p.x, p.y)) { f.act.cmd(Cmd::Humanize, t, 0, 0, timing_, vel_); flash_ = 1.f; flash_human_ = true; }
            break;
        default: break;
        }
    }

private:
    static constexpr int kPtr = 18;
    struct Hit {
        enum Kind : uint8_t { None, Close, Outside, Grid, Slide, Quantize, Humanize } kind = None;
        int i = 0;
    };

    int* value(int s) { return s == kStrength ? &strength_ : s == kTiming ? &timing_ : &vel_; }
    static int max_of(int s) { return s == kStrength ? 100 : s == kTiming ? 23 : 63; }
    static int step_of(int s) { return s == kStrength ? 5 : 1; }
    void set_slider(int s, float x) {
        const Rect r = slider(s);
        const float k = std::clamp((x - r.x) / r.w, 0.f, 1.f);
        const int st = step_of(s);
        *value(s) = std::clamp(int(std::lround(k * float(max_of(s)) / float(st))) * st, 0, max_of(s));
    }
    void draw_slider(Gfx& g, int s, const char* name, const char* fmt, int v) {
        const Rect r = slider(s);
        const float u = U();
        g.legend(panel().x + 4 * u, r.y + 22.f, name, hex(T.text2));
        g.ruled_cell(r.x, r.y, r.w, r.h);
        const float k = float(v) / float(max_of(s));
        g.rect(r.x + 1, r.y + 1, std::max(0.f, (r.w - 2) * k), r.h - 2, hex(T.text2, .4f));
        g.rect(Gfx::snap(r.x + (r.w - 2) * k), r.y + 1, 3, r.h - 2, hex(drag_ == s ? T.light : T.text));
        char t[24];
        std::snprintf(t, sizeof t, fmt, v);
        g.text_cap(r.r() - 16.f, r.cy() - T.fs17 * T.cap_h * .5f, kMonoBold, T.fs17, NVG_ALIGN_RIGHT, hex(T.text), t);
    }
    void draw_go(Gfx& g, bool human, const char* name, const char* note) {
        const Rect c = go(human);
        g.ruled_cell(c.x, c.y, c.w, c.h);
        const bool fl = flash_ > 0 && flash_human_ == human;
        if (fl) g.reversed(c.x + 1, c.y + 1, c.w - 1, c.h - 1, flash_);
        g.text_cap(c.cx(), c.cy() - T.fs17 * T.cap_h - 4.f, kSansBold, T.fs17, NVG_ALIGN_CENTER, hex(T.text), name);
        g.legend(c.cx(), c.cy() + 8.f, note, hex(T.text3), NVG_ALIGN_CENTER);
    }

    int grid_ = 0, strength_ = 100, timing_ = 6, vel_ = 10;   // the panel's fixed values at the start
    int drag_ = -1;
    float flash_ = 0;
    bool flash_human_ = false;
    Hit down_[kPtr];
};

}  // namespace

Widget* make_quant_sheet(Widget& parent) { return parent.add<QuantSheet>(); }

}  // namespace kern::ui
