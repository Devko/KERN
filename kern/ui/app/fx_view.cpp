// KERN UI: the effect slots on the screen (25 §6, FX5): the small pictures and the type sheet.
//
// The type sheet lays the types out as the pads do while Q1 is held on a slot bank
// (personalities/step/fx_pick.hpp): a row a category (DELAY, REVERB, MOD, DRIVE, FILTER, DYNAMICS,
// SPECIAL), its types left to right, row 8 BYPASS on the left and OFF (STOCK on RETURN A-C) on the
// right; so the screen names what the lit pads are. The current type is reversed (blinking while the
// pool refuses it, FULL), the types the slot can hold are in ink, the others faint. A tap sends what
// the pad sends (Cmd::FxSet). Opened from the screen (a tap on a slot's TYPE), a tap that picks
// closes it; shown because Q1 is held, it stays until Q1 lifts.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "personalities/step/fx_pick.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/fx_view.hpp"
#include "ui/app/theme.hpp"

namespace kern::ui {

void draw_fx_picture(Gfx& g, const Rect& r, int cat, const ParamView* k, NVGcolor ink, NVGcolor dim) {
    NVGcontext* vg = g.vg;
    auto kv = [&](int i) { return k ? std::clamp(k[i].value, 0.f, 1.f) : .5f; };
    const float x0 = r.x, y1 = r.b(), w = r.w, h = r.h;
    const float sw = h > 30 ? T.sw1_5 : T.rule_w;
    g.hrule(x0, Gfx::snap(y1 - T.rule_w), w, dim);   // the ground line
    if (cat < 0) return;
    nvgSave(vg);
    nvgIntersectScissor(vg, r.x, r.y - 1, r.w, r.h + 2);
    nvgBeginPath(vg);
    switch (cat) {
    case 0: {   // DELAY: the dry hit, then the repeats TIME apart, each FDBK of the one before
        const float gap = w * (0.08f + 0.22f * kv(1)), fb = 0.25f + 0.7f * kv(2);
        float a = 1.f;
        for (float x = x0 + 2; x < x0 + w - 1 && a > 0.04f; x += gap, a *= fb) {
            const float bh = std::max(2.f, (h - 2) * a);
            nvgRect(vg, Gfx::snap(x), y1 - bh, std::max(T.rule_w, sw * 1.5f), bh);
        }
        nvgFillColor(vg, ink);
        nvgFill(vg);
        nvgRestore(vg);
        return;
    }
    case 1: {   // REVERB: a gap (PRE), then the tail falling away over DECAY
        const float pre = w * 0.12f * kv(2), len = 0.15f + 0.85f * kv(1);
        nvgMoveTo(vg, x0, y1);
        nvgLineTo(vg, x0 + 2 + pre, y1);
        nvgLineTo(vg, x0 + 2 + pre, y1 - (h - 2));
        for (int i = 1; i <= 40; ++i) {
            const float t = float(i) / 40.f, x = x0 + 2 + pre + t * (w - 4 - pre);
            nvgLineTo(vg, x, y1 - (h - 2) * std::exp(-4.5f * t / len));
        }
        nvgLineTo(vg, x0 + w, y1);
        nvgClosePath(vg);
        nvgFillColor(vg, scale_alpha(ink, 0.22f));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgMoveTo(vg, x0 + 2 + pre, y1 - (h - 2));
        for (int i = 1; i <= 40; ++i) {
            const float t = float(i) / 40.f, x = x0 + 2 + pre + t * (w - 4 - pre);
            nvgLineTo(vg, x, y1 - (h - 2) * std::exp(-4.5f * t / len));
        }
        break;
    }
    case 2: {   // MOD: two voices swept against each other (RATE, DEPTH)
        const float cyc = 1.f + 3.f * kv(1), amp = (h - 4) * (0.15f + 0.35f * kv(2)), mid = r.y + h * .5f;
        for (int v = 0; v < 2; ++v) {
            for (int i = 0; i <= 48; ++i) {
                const float t = float(i) / 48.f;
                const float y = mid + amp * std::sin(6.2831853f * (cyc * t + 0.25f * float(v)));
                if (i == 0) nvgMoveTo(vg, x0 + t * w, y); else nvgLineTo(vg, x0 + t * w, y);
            }
        }
        break;
    }
    case 3: {   // DRIVE: the transfer curve, steeper with DRIVE
        const float d = 1.f + 9.f * kv(1), n = std::tanh(d);
        for (int i = 0; i <= 32; ++i) {
            const float t = float(i) / 32.f, x = 2.f * t - 1.f;
            const float y = std::tanh(d * x) / n;
            const float px = x0 + t * w, py = r.y + h * .5f - y * (h * .5f - 1);
            if (i == 0) nvgMoveTo(vg, px, py); else nvgLineTo(vg, px, py);
        }
        break;
    }
    case 4: {   // FILTER: a response with its corner at the first knob and a peak from the second
        const float fc = 0.15f + 0.75f * kv(1), q = kv(2);
        for (int i = 0; i <= 40; ++i) {
            const float t = float(i) / 40.f;
            float y = t < fc ? 0.65f : 0.65f - 2.2f * (t - fc);
            y += q * 0.3f * std::exp(-std::pow((t - fc) * 14.f, 2.f));
            const float py = y1 - 1 - std::clamp(y, 0.f, 1.f) * (h - 2);
            if (i == 0) nvgMoveTo(vg, x0 + t * w, py); else nvgLineTo(vg, x0 + t * w, py);
        }
        break;
    }
    case 5: {   // DYNAMICS: out over in, flat 1:1 up to the threshold, then the ratio's slope
        const float th = 0.3f + 0.6f * (1.f - kv(1)), slope = 1.f / (1.f + 9.f * kv(2));
        const float side = std::min(w, h);
        const float bx = x0 + (w - side) * .5f;
        nvgMoveTo(vg, bx, y1 - 1);
        nvgLineTo(vg, bx + side * th, y1 - 1 - side * th);
        nvgLineTo(vg, bx + side, y1 - 1 - side * (th + (1.f - th) * slope));
        break;
    }
    default: {   // SPECIAL: a staircase
        const int steps = 3 + int(5.f * (1.f - kv(1)));
        for (int i = 0; i <= steps; ++i) {
            const float t0 = float(i) / float(steps + 1), t1 = float(i + 1) / float(steps + 1);
            const float y = y1 - 1 - (h - 2) * t1;
            if (i == 0) nvgMoveTo(vg, x0, y); else nvgLineTo(vg, x0 + t0 * w, y);
            nvgLineTo(vg, x0 + t1 * w, y);
        }
        break;
    }
    }
    nvgStrokeColor(vg, ink);
    nvgStrokeWidth(vg, sw);
    nvgStroke(vg);
    nvgRestore(vg);
}

namespace {

constexpr int kCols = 8, kRows = 8;

class FxSheet : public Widget {
public:
    bool hittable() const override { return open_; }

    void open(int slot, bool held) {
        if (slot < 0 || slot >= kFxPanelAll) return;
        slot_ = slot;
        held_ = held;
        open_ = true;
        visible = true;
        k_.set(1);
    }

    void update(Frame& f) override {
        const Model& m = f.m;
        // Q1 held on a slot bank: the sheet names what the pads offer, while it is held.
        const bool hw = fx_view_ok(m.ev) && m.sv.fx_picker && m.sv.fx_bank < kFxPanelAll;
        if (hw && (!open_ || slot_ != m.sv.fx_bank)) open(m.sv.fx_bank, true);
        if (!hw && open_ && held_) close();
        if (open_ && !fx_view_ok(m.ev)) close();
        if (finger_ >= 0) {
            if (!open_ || slot_ != listening_ || m.ev.selected_track != track_) end_compare(f);
            else if (f.now >= refresh_) {
                f.act.cmd(Cmd::FxListen, track_, 0, listening_, 2);
                refresh_ = f.now + .25;
            }
            f.keep_alive();
        }
        if (k_.step(f.dt)) f.keep_alive();
        if (open_ && fx_slot_refused(m.ev, slot_)) f.keep_alive();   // the blink
        if (!open_ && k_.x < 0.01f) visible = false;
    }

    void draw(Frame& f) override {
        if (!visible || slot_ < 0) return;
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const EngineView& v = m.ev;
        const float k = std::clamp(k_.x, 0.f, 1.05f), U = T.grid_unit;
        const float y0 = top(), oy = Gfx::snap((1.f - k) * (th::H - y0 + 2 * U));
        // Over the main area only: the strip under it still shows what the Q-Links turn.
        const float yb = th::kMainY + th::kMainH;
        nvgSave(vg);
        nvgScissor(vg, 0, y0, th::W, yb - y0);
        nvgTranslate(vg, 0, oy);
        g.rect(0, y0, th::W, yb - y0, hex(T.bg));
        g.hrule(0, y0, th::W);
        const int cur = fx_type_at(v, slot_);
        const bool stock = fx_panel_has_stock(slot_), byp = fx_slot_bypassed(v, slot_), full = fx_slot_refused(v, slot_);
        const bool blink_off = full && std::fmod(f.now, 0.25) < 0.125;
        // The title: the slot, whose it is, what it holds; the way out on the right.
        char title[96];
        if (fx_panel_is_group(slot_))
            std::snprintf(title, sizeof title, "%s  \xC2\xB7  G%d  \xC2\xB7  TYPE", fx_panel_name(slot_), v.group_edit);
        else if (fx_panel_is_insert(slot_))
            std::snprintf(title, sizeof title, "%s  \xC2\xB7  %02d %s  \xC2\xB7  TYPE", fx_panel_name(slot_), v.selected_track + 1,
                          v.tracks[v.selected_track].name);
        else
            std::snprintf(title, sizeof title, "%s  \xC2\xB7  TYPE", fx_panel_name(slot_));
        const float ty = y0 + 2 * U + T.fs22 * T.cap_h;
        const float tw = g.text(T.ovp_margin, ty, kSansBold, T.fs22, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, hex(T.text), title);
        g.text(T.ovp_margin + tw + 2 * U, ty, kSansBold, T.fs22, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, hex(T.text),
               fx_knob_at(v, slot_, 0).text);
        g.legend(T.ovp_margin, ty + U + 2,
                 held_ ? "Q1 HELD: A PAD OR A TAP PICKS  \xC2\xB7  LIFT Q1 TO CLOSE" : "A TAP PICKS AND CLOSES  \xC2\xB7  THE PADS DO THE SAME WITH Q1 HELD",
                 hex(T.text3));
        if (!held_) {
            const Rect c = close_rect();
            g.ruled_cell(c.x, c.y, c.w, c.h);
            g.legend(c.cx(), c.cy() - T.fs_legend * T.cap_h * .5f, "CLOSE", hex(T.text2), NVG_ALIGN_CENTER);
        }
        if ((!byp && !full && (cur || stock)) || finger_ >= 0) {
            const Rect a = compare_rect();
            char label[32];
            if (finger_ < 0) std::snprintf(label, sizeof label, "HOLD DRY / MATCH");
            else if (v.fx_listen == slot_ + 1 && v.fx_listen_ready)
                std::snprintf(label, sizeof label, "DRY %+.1f dB", double(v.fx_listen_db));
            else std::snprintf(label, sizeof label, "MEASURING");
            g.ruled_cell(a.x, a.y, a.w, a.h);
            g.text_fit(a.x + U, a.cy(), a.w - 2 * U, kSansBold, T.fs17,
                       NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(finger_ < 0 ? T.text : T.queue), label);
        }
        // The grid: the category's name and hue down the left, the types in the pads' places.
        for (int row = 0; row < kRows; ++row) {
            const Rect lr = label_rect(row);
            g.hrule(0, lr.y, th::W, hex(row ? T.rule_faint : T.rule));
            if (row < kFxCategories) {
                g.rect(lr.x, lr.y + 2 * U, U, lr.h - 4 * U, track_col(fx_category_hue(row)));
                g.legend(lr.x + 2 * U, lr.cy() - T.fs_legend * T.cap_h * .5f, fx_category_name(row), hex(T.text2));
            } else {
                g.legend(lr.x + 2 * U, lr.cy() - T.fs_legend * T.cap_h * .5f, "SLOT", hex(T.text3));
            }
            for (int col = 0; col < kCols; ++col) {
                const Rect c = cell(row, col);
                g.vrule(c.x, c.y + 1, c.h - 1, hex(T.rule_faint));
                const int pad = row * kCols + col;
                const char* name = nullptr;
                bool on = false, can = false, amber = false;
                if (row < kFxCategories) {
                    const int t = step::fxpick::type_of_pad(v, pad);
                    if (t < 0) continue;
                    name = v.fx_type_name[t];
                    can = step::fxpick::allowed(v, slot_, t);
                    on = t == cur && !blink_off;
                } else if (pad == kFxPickBypassPad) {
                    if (cur == 0 && !stock) continue;
                    name = byp ? "BYPASSED" : "BYPASS";
                    can = true;
                    on = byp;
                    amber = byp;
                } else if (pad == kFxPickOffPad) {
                    name = stock ? "STOCK" : "OFF";
                    can = true;
                    on = cur == 0;
                } else {
                    continue;
                }
                if (on && amber) g.pending(c.x + 1, c.y + 1, c.w - 1, c.h - 1);
                else if (on) g.reversed(c.x + 1, c.y + 1, c.w - 1, c.h - 1);
                if (down_ == pad) g.hand(c.x + 1, c.y + 1, c.w - 2, c.h - 2, 1.f, -2, T.hand_arm + 2, hex(T.light));
                const NVGcolor ink = on && !amber ? hex(T.ink) : amber ? hex(T.queue) : hex(can ? T.text : T.faint);
                g.text_fit(c.x + 2 * U, c.cy() + T.fs15 * T.cap_h * .5f, c.w - 4 * U, kSansBold, T.fs15,
                           NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink, name);
                if (row < kFxCategories && on && full)
                    g.legend(c.r() - 2 * U, c.y + U + 2, "FULL", hex(T.rec), NVG_ALIGN_RIGHT);
            }
        }
        g.hrule(0, cell(kRows - 1, 0).b(), th::W);
        nvgRestore(vg);
        (void)k;
    }

    bool press(Frame& f, Pointer& p) override {
        if (!open_) return false;
        if (finger_ >= 0) return true;
        if (compare_rect().contains(p.x, p.y)) {
            const auto& v = f.m.ev;
            down_ = -1;
            if (fx_slot_bypassed(v, slot_) || fx_slot_refused(v, slot_) ||
                (!fx_type_at(v, slot_) && !fx_panel_has_stock(slot_))) return true;
            track_ = v.selected_track;
            listening_ = slot_;
            finger_ = p.id;
            refresh_ = f.now + .25;
            f.act.cmd(Cmd::FxListen, track_, 0, slot_, 1);
            return true;
        }
        if (!held_ && close_rect().contains(p.x, p.y)) { close(); return true; }
        down_ = pad_at(p.x, p.y);
        (void)f;
        return true;   // the sheet swallows touches
    }
    void release(Frame& f, Pointer& p) override {
        if (finger_ >= 0) {
            if (p.id == finger_) end_compare(f);
            return;
        }
        const int pad = down_;
        down_ = -1;
        if (!open_ || pad < 0 || pad_at(p.x, p.y) != pad) return;
        const EngineView& v = f.m.ev;
        const int tgt = fx_panel_target(slot_), track = v.selected_track;
        // What the pad sends (personalities/step/fx_panel.cpp fx_pick_pad).
        if (pad == kFxPickBypassPad) {
            if (fx_type_at(v, slot_) != 0 || fx_panel_has_stock(slot_)) f.act.cmd(Cmd::FxSet, track, kFxFieldBypass, tgt, 1, 1);
            return;   // BYPASS keeps the sheet: the type is still to hear
        }
        if (pad == kFxPickOffPad) {
            f.act.cmd(Cmd::FxSet, track, kFxFieldType, tgt, 0, 0);
        } else {
            const int type = step::fxpick::type_of_pad(v, pad);
            if (!step::fxpick::allowed(v, slot_, type)) return;
            f.act.cmd(Cmd::FxSet, track, kFxFieldType, tgt, type, 0);
        }
        if (!held_) close();
    }

private:
    int finger_ = -1, listening_ = -1, track_ = 0;
    double refresh_ = 0;
    void end_compare(Frame& f) {
        f.act.cmd(Cmd::FxListen, track_, 0, listening_, 0);
        finger_ = -1;
    }
    Rect compare_rect() const {
        const auto r = close_rect();
        return {r.x - 3 * T.grid_module, r.y, 3 * T.grid_module - T.grid_unit, r.h};
    }
    void close() { open_ = false; k_.set(0); down_ = -1; }
    static float top() { return th::kMainY; }
    Rect close_rect() const { return {th::W - T.ovp_margin - 2 * T.grid_module, top() + T.grid_unit, 2 * T.grid_module, T.touch_min}; }
    float grid_y() const { return top() + T.touch_min + 3 * T.grid_unit; }
    float row_h() const { return (th::kMainY + th::kMainH - T.grid_unit - grid_y()) / float(kRows); }
    Rect label_rect(int row) const { return {T.ovp_margin, grid_y() + row_h() * float(row), kLabelW, row_h()}; }
    Rect cell(int row, int col) const {
        const float x = T.ovp_margin + kLabelW, w = (th::W - T.ovp_margin - x) / float(kCols);
        return {x + w * float(col), grid_y() + row_h() * float(row), w, row_h()};
    }
    int pad_at(float x, float y) const {
        for (int row = 0; row < kRows; ++row)
            for (int col = 0; col < kCols; ++col)
                if (cell(row, col).contains(x, y)) return row * kCols + col;
        return -1;
    }
    static constexpr float kLabelW = 128;
    int slot_ = -1, down_ = -1;
    bool open_ = false, held_ = false;
    Spring k_{0, T.sp_sheet};
};

}  // namespace

Widget* make_fx_sheet(Widget& parent) {
    FxSheet* s = parent.add<FxSheet>();
    s->rect = {0, th::kMainY, th::W, th::kMainH};   // the header and the strip stay live under it
    s->visible = false;
    return s;
}

void open_fx_sheet_widget(Widget* sheet, int slot) {
    if (sheet) static_cast<FxSheet*>(sheet)->open(slot, false);
}

}  // namespace kern::ui
