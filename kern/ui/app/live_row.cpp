// KERN UI: PERFORM's live-state row (UI12, live review LP10): every performance-only state in one
// ruled row, quiet at rest, lit when it changes the sound. The words come from live_row.hpp (pure,
// test_ui_live_row); this file draws them in the instrument panel's grammar:
//
//   rest       legend and reading in the faintest ink, nothing else
//   info       a fact in ink, not engaged (CLOCK OUT, FOLLOW with no clock, JAM saving)
//   on         reversed: an ink block, the type in the ground (an effect up, a band killed, the
//              loop playing, ENERGY or TRANSPOSE off zero, a macro up, MIDI clock in)
//   pending    amber frame and amber type (a glide riding to its target, the loop armed)
//   rec        the red lamp before the reading (the loop's take, JAM REC)
//
// A run along a cell's foot shows an amount (FX, macro), a position (loop) or a centred offset
// (ENERGY, TRANSPOSE). A tap on a cell the MASTER pads change (FX, KILL, LOOPER, ENERGY, TRANSPOSE,
// JAM REC) presses MASTER, as the panel's button does: the pads become those controls and MIXER
// shows MASTER's view. The macro and the clock live elsewhere (the PERFORM bank, SHIFT + TAP TEMPO)
// and take no tap.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/live_row.hpp"
#include "ui/app/theme.hpp"

namespace kern::ui {
namespace {

class LiveRow : public Widget {
public:
    bool hittable() const override { return true; }

    // Cell i's rect: widths in grid modules, the last one taking what is left.
    Rect cell(int i) const {
        float x = rect.x;
        for (int k = 0; k < i; ++k) x += float(live_cell_modules(LiveId(k))) * T.grid_module;
        const float w = i == kLiveCells - 1 ? rect.r() - x : float(live_cell_modules(LiveId(i))) * T.grid_module;
        return {x, rect.y, w, rect.h};
    }
    int at(float x, float y) const {
        if (y < rect.y || y >= rect.b()) return -1;
        for (int i = 0; i < kLiveCells; ++i) {
            const Rect c = cell(i);
            if (x >= c.x && x < c.r()) return i;
        }
        return -1;
    }

    bool press(Frame& f, Pointer& p) override {
        const int i = at(p.x, p.y);
        down_[p.id] = i >= 0 && live_cell(f.m.ev, f.m.sv, LiveId(i)).tap_master ? i : -1;
        if (down_[p.id] >= 0) f.keep_alive();
        return down_[p.id] >= 0;
    }
    void release(Frame& f, Pointer& p) override {
        const int i = down_[p.id];
        down_[p.id] = -1;
        if (i >= 0 && !p.moved && at(p.x, p.y) == i) f.act.button(Control::Master);
    }

    void draw(Frame& f) override {
        Gfx& g = f.g;
        const Model& m = f.m;
        const float U = T.grid_unit;
        g.hrule(rect.x, rect.y, rect.w);
        for (int i = 0; i < kLiveCells; ++i) {
            const Rect c = cell(i);
            const LiveCell lc = live_cell(m.ev, m.sv, LiveId(i));
            if (i) g.vrule(c.x, c.y + 1, c.h - 1, hex(T.rule_faint));
            draw_cell(g, c, LiveId(i), lc, U);
            for (int id = 0; id < kPointerIds; ++id)
                if (down_[id] == i) g.hand(c.x + 1, c.y + 1, c.w - 1, c.h - 1);
        }
        for (int i = 1; i < kLiveCells; ++i) g.reg_cross(cell(i).x, rect.y);
    }

private:
    static void draw_cell(Gfx& g, const Rect& c, LiveId id, const LiveCell& lc, float U) {
        const bool on = lc.tone == LiveTone::On, pend = lc.tone == LiveTone::Pending, rest = lc.tone == LiveTone::Rest;
        if (on) g.reversed(c.x + 1, c.y + 1, c.w - 1, c.h - 1);
        if (pend) g.pending(c.x + 1, c.y + 1, c.w - 1, c.h - 1);
        const NVGcolor ground = hex(T.ink), amber = hex(T.queue), red = hex(T.rec);
        const NVGcolor leg = on ? ground : rest ? hex(T.faint) : hex(T.text3);
        const NVGcolor val = on ? ground : pend ? amber : rest ? hex(T.faint) : hex(T.text);
        const NVGcolor aside = lc.alert ? red : on ? ground : pend ? amber : hex(T.text2);
        const float lx = c.x + 2 * U, rx = c.r() - 2 * U, ly = c.y + U + 4;
        const float vy = c.y + 4 * U - 2;   // the reading's cap top
        const float vcap = T.fs_live_row * T.cap_h;

        // Legend line: the name left, the aside right (fitted to what the legend leaves).
        const float la = g.legend(lx, ly, lc.legend, leg);
        if (lc.aside[0]) {
            const float room = rx - (lx + la + U);
            const float w = g.measure(kLegend, T.fs_legend, lc.aside);
            if (w <= room) g.legend(rx, ly, lc.aside, aside, NVG_ALIGN_RIGHT);
            else g.text_fit(rx - room, ly + T.fs_legend * T.cap_h, room, kLegend, T.fs_legend, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                            aside, lc.aside);
        }

        // The reading: a lamp before it (the looper, JAM REC), the KILL switches, or words.
        float x = lx;
        const float lr = T.lamp_r, cy = vy + vcap * .5f;
        switch (lc.lamp) {
        case LiveLamp::Recording: g.rec_lamp(x + lr, cy, true); x += 2 * lr + U; break;
        case LiveLamp::Armed: g.frame(x, cy - lr, 2 * lr, 2 * lr, T.rule_heavy, amber); x += 2 * lr + U; break;
        case LiveLamp::Playing: g.rect(x, cy - lr, 2 * lr, 2 * lr, ground); x += 2 * lr + U; break;
        case LiveLamp::None: break;
        }
        if (id == LiveId::Kill) {
            // L M H across the cell: a killed band in full type on the reversed cell, a band that
            // plays faint.
            static const char* const kLetter[3] = {"L", "M", "H"};
            const float sw = (c.w - 2 * U) / 3.f;
            for (int b = 0; b < 3; ++b) {
                const bool k = lc.kills >> b & 1u;
                const NVGcolor kc = k ? ground : on ? scale_alpha(ground, 0.3f) : hex(T.faint);
                g.text_cap(c.x + U + sw * (float(b) + .5f), vy, kSansBold, T.fs_live_row, NVG_ALIGN_CENTER, kc, kLetter[b]);
            }
        } else {
            const float room = rx - x - (lc.num[0] ? g.measure(kSansSemi, T.fs_live, lc.num) + U : 0.f);
            const float vw = std::min(g.measure(kSansBold, T.fs_live_row, lc.value), room);
            g.text_fit(x, vy + vcap, room, kSansBold, T.fs_live_row, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, val, lc.value);
            if (lc.num[0])
                g.text(x + vw + U, vy + vcap, kSansSemi, T.fs_live, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, on ? ground : val, lc.num);
        }

        // The run along the foot: from 0, or from the centre (a tick marks it).
        if (lc.run >= 0.f) {
            const float fy = c.b() - U - T.rule_heavy, fw = rx - lx;
            const NVGcolor rc = on ? ground : pend ? amber : lc.tone == LiveTone::Rec ? red : hex(T.text2);
            const float v = std::clamp(lc.run, 0.f, 1.f);
            g.rect(lx, fy, fw, T.rule_w, on ? scale_alpha(ground, 0.3f) : hex(T.rule_faint));
            if (lc.bipolar) {
                const float mid = Gfx::snap(lx + fw * .5f), vx = lx + fw * v;
                g.rect(std::min(mid, vx), fy, std::fabs(vx - mid), T.rule_heavy, rc);
            } else {
                g.rect(lx, fy, fw * v, T.rule_heavy, rc);
            }
        }
    }

    PerPointer<int> down_{-1};
};

}  // namespace

float live_size(Gfx& g, float w, Font f, float size, float min_cap, const char* s) {
    const float floor = min_cap / std::max(T.cap_h, 0.1f);
    const float tw = g.measure(f, size, s);
    if (tw <= w || tw <= 0.f) return size;
    return std::max(std::min(size, floor), size * w / tw);
}

float live_text(Gfx& g, float x, float y, float w, Font f, float size, float min_cap, int halign, NVGcolor c, const char* s) {
    if (!s || !s[0] || w <= 0.f) return 0.f;
    const float sz = live_size(g, w, f, size, min_cap, s);
    const float tw = g.measure(f, sz, s);
    const float sx = tw > w ? std::max(w / tw, T.live_squeeze) : 1.f;
    const bool right = (halign & NVG_ALIGN_RIGHT) != 0;
    NVGcontext* vg = g.vg;
    nvgSave(vg);
    nvgIntersectScissor(vg, right ? x - w : x, y - sz, w, sz * 2.f);
    nvgTranslate(vg, x, y);
    nvgScale(vg, sx, 1.f);
    g.text_cap(0, 0, f, sz, right ? NVG_ALIGN_RIGHT : NVG_ALIGN_LEFT, c, s);
    nvgRestore(vg);
    return std::min(w, tw * sx);
}

Widget* make_live_row(Widget& parent) { return parent.add<LiveRow>(); }

}  // namespace kern::ui
