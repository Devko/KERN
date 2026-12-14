// KERN UI: SETTINGS, the rig's settings and the system's readings (docs/concept/23-settings.md,
// core/settings.hpp, EngineView v36). Shown while MENU's SETTINGS page is up on the panel (pad 3,
// SurfaceView menu_page 2). The screen and the panel are one control: the section and the cursor
// are the panel's (SurfaceView settings_section / settings_cursor), and every touch goes through
// the panel's own gestures, so neither can disagree with the other.
//
// Left: the sections (AUDIO .. SYSTEM) as a ruled column; a tap is that section's pad (row 2). Right:
// the section's rows, Q1 .. Q6 as the Q-Links: a choice as segmented cells (a tap sets that value
// at once, the command the Q-Link would send), a reading as its text, an action as a cell to hold
// (0.9 s, as PROJECTS' DELETE; it then does the panel's two pushes on that row). The jog's row in
// crop marks, a next-start value that differs from what runs in an amber frame with what runs
// beside it. Under the rows: the cursor row's line of help; on NETWORK, where networks are joined.
//
// PADS (WM9): CURVE and MIN VEL as choices, PAD TEST's readings (the panel's hits, SurfaceView
// pad_hits) and CLEAR (a tap: nothing to lose). Right of the readings the test itself: the curve
// (the strike across, what it plays at up) with the last hits on it, and the last eight hits listed.
//
// Instrument panel only (both looks draw it). Sizes come from existing tokens (the PROJECTS and SET
// LIST rows); the words are core/settings.hpp's, the same as the OLEDs'.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "core/settings.hpp"
#include "platform/platform.hpp"
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/theme.hpp"

namespace kern::ui {
namespace {

constexpr float kHoldS = 0.9f;
constexpr int kMaxRows = 8;
constexpr int kSectionPad0 = 8;   // MENU's settings page: row 2 = the sections (settings_page.cpp)

bool shown_on_panel(const SurfaceView& sv) { return sv.peek == Mode::Menu && sv.menu_page == 2; }

bool net_ok(const EngineView& ev) {
    return ev.sys.seq == 0 || ev.sys.net_state == kNetOnline || ev.sys.net_state == kNetConnected;
}

}  // namespace

class SettingsPage : public Widget {
public:
    bool hittable() const override { return true; }

    void layout() override {
        const float M = T.grid_module;
        top_ = {rect.x, rect.y, rect.w, T.proj_top_h};
        secs_ = {rect.x, top_.b(), 3 * M, rect.b() - top_.b()};
        const float help_h = T.set_row_h;
        table_ = {secs_.r(), top_.b(), rect.r() - secs_.r(), rect.b() - top_.b() - help_h};
        help_ = {table_.x, table_.b(), table_.w, help_h};
        sec_h_ = std::min(T.set_btn_h, secs_.h / float(settings::kSections));
        row_h_ = std::min(T.set_btn_h, table_.h / float(kMaxRows));   // AUDIO has eight rows (they overran the help line at /7)
    }

    void update(Frame& f) override {
        const Model& m = f.m;
        if (m.sv.settings_section != section_) {   // a new section: the cells' flashes start over
            section_ = m.sv.settings_section;
            for (double& t : tap_t_) t = -10;
            holding_ = -1;
        }
        if (holding_ >= 0) {
            f.keep_alive();
            if (f.now - hold_t0_ >= kHoldS) {
                const int q = holding_;
                holding_ = -1;
                act_row(f, q);
            }
        }
        if (f.now - tap_any_ < 0.6 || m.sv.settings_armed != 255) f.keep_alive();
    }

    void draw(Frame& f) override {
        Gfx& g = f.g;
        const EngineView& ev = f.m.ev;
        draw_top(g, f);
        draw_sections(g, f, ev);
        if (ev.version < 36) {
            g.text_cap(table_.x + 4 * T.grid_unit, table_.y + 5 * T.grid_unit, kSansBold, T.fs30, NVG_ALIGN_LEFT, hex(T.text2),
                       "THIS ENGINE HAS NO SETTINGS PAGE");
            return;
        }
        for (int q = 0; q < settings::rows_in(section_); ++q) draw_row(g, f, ev, q);
        if (section_ == settings::kPads && ev.version >= settings::kPadsViewVersion) draw_pad_test(g, f, ev);
        draw_help(g, f, ev);
    }

    // ---------------------------------------------------------------- input

    bool press(Frame& f, Pointer& p) override {
        const SurfaceView& sv = f.m.sv;
        if (!shown_on_panel(sv) || f.m.ev.version < 36) return false;   // only while the panel shows it
        pressed_ = -1;
        if (secs_.contains(p.x, p.y)) {
            const int s = int((p.y - secs_.y) / sec_h_);
            if (s >= 0 && s < settings::kSections) { pressed_ = 100 + s; return true; }
            return false;
        }
        const int q = row_index(p.y);
        const settings::Row* r = q >= 0 ? settings::row_at(section_, q) : nullptr;
        if (!r) return false;
        pressed_ = q;
        if (r->kind == settings::Kind::Action && r->id != settings::kPadClear && action_rect(q).contains(p.x, p.y) &&
            action_enabled(*r)) {
            holding_ = q;
            hold_t0_ = f.now;
        }
        return true;
    }

    void release(Frame& f, Pointer& p) override {
        const int was = pressed_;
        pressed_ = -1;
        if (was < 0) return;
        if (was >= 100) {   // a section: its pad
            const int s = was - 100;
            if (secs_.contains(p.x, p.y) && int((p.y - secs_.y) / sec_h_) == s) {
                f.act.pad_down(kSectionPad0 + s);
                f.act.pad_up(kSectionPad0 + s);
                tap(8 + s, f.now);
            }
            return;
        }
        const settings::Row* r = settings::row_at(section_, was);
        if (!r) return;
        if (holding_ == was) {   // let go before the hold ran out
            holding_ = -1;
            char s[64];
            std::snprintf(s, sizeof s, "Hold %s to do it", r->name);
            f.act.toast(s);
            return;
        }
        if (row_index(p.y) != was) return;
        cursor_to(f, was);   // the jog's row follows the finger, as a touched Q-Link
        if (r->id == settings::kPadClear && action_rect(was).contains(p.x, p.y)) {   // one push, no hold
            f.act.button(Control::JogPush);
            tap(was, f.now);
            return;
        }
        if (r->kind != settings::Kind::Choice) return;
        const int v = segment_at(*r, p.x);
        if (v < 0 || v == settings::value(f.m.ev, r->id)) return;
        f.act.send(settings::command(r->id, v));
        tap(was, f.now);
    }

private:
    // ---------------------------------------------------------------- actions

    // The panel's touch on Q-Link q: its row becomes the cursor (settings_page.cpp settings_touch).
    void cursor_to(Frame& f, int q) {
        f.act.control(qlink(q), EventKind::Touch, 0);
        f.act.control(qlink(q), EventKind::Untouch, 0);
    }
    // A held action: the cursor to its row, then the panel's two pushes (arm, confirm).
    void act_row(Frame& f, int q) {
        cursor_to(f, q);
        f.act.button(Control::JogPush);
        f.act.button(Control::JogPush);
        tap(q, f.now);
    }
    static bool action_enabled(const settings::Row& r) {
        return r.id != settings::kMpc || sys::mpc_switch_available();
    }
    void tap(int i, double now) {
        tap_t_[i] = now;
        tap_any_ = now;
    }

    // ---------------------------------------------------------------- geometry

    int row_index(float y) const {
        if (y < table_.y || y >= table_.b()) return -1;
        return std::min(kMaxRows - 1, int((y - table_.y) / row_h_));
    }
    Rect row_rect(int q) const { return {table_.x, table_.y + float(q) * row_h_, table_.w, row_h_}; }
    float value_x() const { return table_.x + 6 * T.grid_unit + 3 * T.grid_module; }
    // The choice's cells: as wide as two modules at most, across what the row leaves.
    Rect segment(const settings::Row& r, int i) const {
        const Rect rr = row_rect(r.q);
        const float x0 = value_x(), w = rr.r() - 2 * T.grid_unit - x0;
        const float sw = std::floor(std::min(2 * T.grid_module, w / float(std::max<int>(1, r.count))));
        return {x0 + float(i) * sw, rr.y + T.grid_unit, sw, rr.h - 2 * T.grid_unit};
    }
    int segment_at(const settings::Row& r, float x) const {
        for (int i = 0; i < r.count; ++i) {
            const Rect s = segment(r, i);
            if (x >= s.x && x < s.r()) return i;
        }
        return -1;
    }
    Rect action_rect(int q) const {
        const Rect rr = row_rect(q);
        return {value_x(), rr.y + T.grid_unit, 4 * T.grid_module, rr.h - 2 * T.grid_unit};
    }

    // ---------------------------------------------------------------- drawing

    void draw_top(Gfx& g, Frame& f) {
        const float U = T.grid_unit, M = T.grid_module;
        const float x0 = top_.x, y0 = top_.y, h = top_.h, ly = y0 + U + 2, vy = y0 + 3 * U + 2, in = 2 * U;
        g.vrule(secs_.r(), y0, h);
        g.hrule(x0, y0 + h, top_.w);
        g.legend(x0 + in, ly, "MENU");
        g.text_cap(x0 + in, vy, kSansSemi, T.fs20, NVG_ALIGN_LEFT, hex(T.text), "SETTINGS");
        const float dx = secs_.r() + in;
        g.legend(dx, ly, shown_on_panel(f.m.sv) ? "ON THE PANEL: MENU, PAD 3" : "MENU, PAD 3 ON THE PANEL OPENS IT");
        g.text_fit(dx, vy + T.fs17 * T.cap_h, top_.r() - dx - in - 3 * M, kSansSemi, T.fs17, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                   hex(T.text2), "PADS 9-16 SECTIONS \xC2\xB7 JOG ROWS \xC2\xB7 PUSH SETS \xC2\xB7 Q-LINK n = ROW n");
    }

    // The sections: name, and what is worth knowing without opening it (NETWORK's state, a value
    // waiting for the next start, the card's free space).
    void draw_sections(Gfx& g, Frame& f, const EngineView& ev) {
        const float U = T.grid_unit;
        const NVGcolor ink = hex(T.text), ink2 = hex(T.text2), ink3 = hex(T.text3);
        g.vrule(secs_.r(), secs_.y, secs_.h);
        for (int s = 0; s < settings::kSections; ++s) {
            const Rect r{secs_.x, secs_.y + float(s) * sec_h_, secs_.w, sec_h_};
            const bool sel = s == section_;
            if (sel) g.rect(r.x, r.y + 1, r.w, r.h - 1, hex(T.field));
            const float hit = decay(float(f.now - tap_t_[8 + s]), T.pulse_tap);
            if (hit > 0.01f) g.reversed(r.x + 1, r.y + 1, r.w - 2, r.h - 1, 0.25f * hit);
            if (pressed_ == 100 + s) g.hand(r.x + 1, r.y + 1, r.w - 2, r.h - 2, 1.f, -U * .5f, 2 * U, hex(T.light));
            char n[8];
            std::snprintf(n, sizeof n, "%d", kSectionPad0 + s + 1);
            g.legend(r.x + 2 * U, r.y + U + 2, n, ink3);
            g.text_cap(r.x + 5 * U, r.y + U + 2, sel ? kSansBold : kSansSemi, T.fs20, NVG_ALIGN_LEFT, sel ? ink : ink2,
                       settings::section_name(s));
            char st[40] = "";
            NVGcolor sc = ink3;
            if (ev.version >= 36) {
                if (s == settings::kNetwork) {
                    settings::text(ev, settings::kNetStatus, st, sizeof st);
                    if (!net_ok(ev)) sc = hex(T.set_missing);
                } else if (s == settings::kCard) {
                    settings::text(ev, settings::kFree, st, sizeof st);
                    if (ev.sys.upd_state == kUpdAvailable || ev.sys.upd_state == kUpdStaged) {   // a newer KERN is worth a glance
                        settings::text(ev, settings::kUpdate, st, sizeof st);
                        sc = hex(T.queue);
                    }
                } else {
                    for (int q = 0; q < settings::rows_in(s); ++q)
                        if (settings::pending(ev, settings::row_at(s, q)->id)) {
                            std::snprintf(st, sizeof st, "NEXT START");
                            sc = hex(T.queue);
                        }
                }
            }
            if (st[0]) g.legend(r.x + 5 * U, r.y + 4 * U + 2, st, sc);
            g.hrule(r.x, r.b(), r.w, hex(T.rule_faint));
            if (sel) g.hand(r.x + 1, r.y + 1, r.w - 2, r.h - 1, 1.f, -1.f, 2 * U, hex(T.light));
        }
    }

    void draw_row(Gfx& g, Frame& f, const EngineView& ev, int q) {
        const settings::Row* r = settings::row_at(section_, q);
        if (!r) return;
        const float U = T.grid_unit;
        const Rect rr = row_rect(q);
        const SurfaceView& sv = f.m.sv;
        const bool cur = shown_on_panel(sv) && sv.settings_cursor == q;
        const NVGcolor ink = hex(T.text), ink2 = hex(T.text2), ink3 = hex(T.text3), amber = hex(T.queue);
        if (cur) g.rect(rr.x, rr.y + 1, rr.w, rr.h - 1, hex(T.field));
        g.hrule(rr.x, rr.b(), rr.w, hex(T.rule_faint));
        // Q-Link number and the row's name; under it how it applies.
        char s[64];
        std::snprintf(s, sizeof s, "Q%d", q + 1);
        g.legend(rr.x + 2 * U, rr.y + 2 * U, s, ink3);
        const float nx = rr.x + 6 * U, ny = rr.y + 2 * U - 2;
        g.text_cap(nx, ny, cur ? kSansBold : kSansSemi, T.fs20, NVG_ALIGN_LEFT, cur ? ink : ink2, r->name);
        const bool pend = settings::pending(ev, r->id);
        if (r->kind == settings::Kind::Choice && r->apply == settings::Apply::NextStart) {
            const int run = settings::running(ev, r->id);
            if (pend) std::snprintf(s, sizeof s, "NEXT START \xC2\xB7 NOW %s", settings::value_name(r->id, run));
            else std::snprintf(s, sizeof s, "AT THE NEXT START");
            g.legend(nx, rr.y + 5 * U, s, pend ? amber : ink3);
        } else if (r->id == settings::kPadClear) {
            g.legend(nx, rr.y + 5 * U, "TAP, OR PUSH", ink3);
        } else if (r->kind == settings::Kind::Action) {
            g.legend(nx, rr.y + 5 * U, "HOLD THE CELL, OR PUSH JOG TWICE", ink3);
        }
        switch (r->kind) {
        case settings::Kind::Choice: draw_choice(g, f, ev, *r, pend); break;
        case settings::Kind::Reading: {
            if (r->section == settings::kPads) settings::pad_text(sv.pad_hits, sv.pad_hit_seq, r->id, s, sizeof s);
            else settings::text(ev, r->id, s, sizeof s);
            NVGcolor c = ink;
            if (r->id == settings::kNetStatus && !net_ok(ev)) c = hex(T.set_missing);
            if (std::strcmp(s, "-") == 0) c = ink3;
            const float vr = r->section == settings::kPads ? test_rect().x : rr.r();
            g.text_fit(value_x(), rr.y + (rr.h + T.fs24 * T.cap_h) * .5f, vr - value_x() - 2 * U, kMonoBold, T.fs24,
                       NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, c, s);
            break;
        }
        case settings::Kind::Action: draw_action(g, f, *r); break;
        }
        if (cur) g.hand(rr.x + 1, rr.y + 1, rr.w - 2, rr.h - 1, 1.f, -1.f, 2 * U, hex(T.light));
    }

    // The values as ruled cells: the stored one reversed (amber frame when the next start changes
    // it), what runs now marked under its cell.
    void draw_choice(Gfx& g, Frame& f, const EngineView& ev, const settings::Row& r, bool pend) {
        const float U = T.grid_unit;
        const int v = settings::value(ev, r.id), run = pend ? settings::running(ev, r.id) : -1;
        const float hit = decay(float(f.now - tap_t_[r.q]), T.pulse_tap);
        for (int i = 0; i < r.count; ++i) {
            const Rect c = segment(r, i);
            if (i > 0) g.vrule(c.x, c.y, c.h, hex(T.rule_faint));
            const bool on = i == v;
            if (on) {
                g.reversed(c.x + 1, c.y, c.w - 2, c.h, 1.f);
                if (pend) g.pending(c.x + 1, c.y, c.w - 2, c.h);
                if (hit > 0.01f) g.hand(c.x + 1, c.y, c.w - 2, c.h, hit, -U * .5f, 2 * U, hex(T.light));
            }
            if (i == run) g.rect(c.x + 2 * U, c.b() - U * .5f, c.w - 4 * U, T.rule_heavy, hex(T.text3));
            g.text_fit(c.x + c.w * .5f, c.y + (c.h + T.fs17 * T.cap_h) * .5f, c.w - 2 * U, on ? kSansBold : kSansSemi, T.fs17,
                       NVG_ALIGN_CENTER | NVG_ALIGN_BASELINE, on ? hex(T.ink) : hex(T.text2), r.values[i]);
        }
    }

    // An action: a cell to hold; the hold fills it from the left. RESET in vermilion's neighbour,
    // the text; AKAI MPC greyed without the starter (the desktop).
    void draw_action(Gfx& g, Frame& f, const settings::Row& r) {
        const float U = T.grid_unit;
        const Rect c = action_rect(r.q);
        const bool en = action_enabled(r);
        const bool armed = f.m.sv.settings_armed == r.q;
        g.frame(c.x, c.y, c.w, c.h, T.rule_w, hex(en ? T.text2 : T.faint));
        const char* label = !en ? "NOT HERE: NEEDS THE STARTER"
                            : r.id == settings::kPadClear ? "FORGET THE HITS"
                            : armed ? "PUSH AGAIN"
                            : r.id == settings::kExGo ? (f.m.ev.version >= settings::kExViewVersion && f.m.ev.ex_state == 1
                                                             ? "CANCEL THE EXPORT" : "EXPORT TO KERN-DATA/EXPORT")
                            : r.id == settings::kMidiMapClear ? "FORGET EVERY CONTROLLER"
                            : r.id == settings::kUpdCheck ? (f.m.ev.version >= 70 && f.m.ev.sys.upd_channel ? "ASK THE SERVER: DEV LINE" : "ASK THE SERVER: STABLE LINE")
                            : r.id == settings::kUpdGet ? "DOWNLOAD IT TO THE CARD"
                            : r.id == settings::kUpdInstall ? "INSTALL AND RESTART KERN"
                            : r.id == settings::kUpdPrev ? "GO BACK TO THE PREVIOUS BUILD"
                            : r.id == settings::kUpdLocal ? "TAKE ONE FROM A STICK OR THE CARD"
                            : r.id == settings::kMpc ? "SWITCH TO AKAI MPC" : "ALL SETTINGS TO DEFAULTS";
        NVGcolor fg = hex(en ? T.text : T.faint);
        if (armed) {
            g.pending(c.x, c.y, c.w, c.h);
            fg = hex(T.queue);
        }
        if (holding_ == r.q) {
            const float k = std::clamp(float(f.now - hold_t0_) / kHoldS, 0.f, 1.f);
            g.rect(c.x + 1, c.y + 1, (c.w - 2) * k, c.h - 2, hex(T.text));
            label = "HOLD\xE2\x80\xA6";
            fg = k > 0.5f ? hex(T.ink) : hex(T.text);
        }
        const float hit = decay(float(f.now - tap_t_[r.q]), T.pulse_tap);
        if (hit > 0.01f) g.reversed(c.x + 1, c.y + 1, c.w - 2, c.h - 2, 0.25f * hit);
        g.text_fit(c.x + 2 * U, c.y + (c.h + T.fs17 * T.cap_h) * .5f, c.w - 4 * U, kSansSemi, T.fs17,
                   NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, fg, label);
    }

    // ---------------------------------------------------------------- PAD TEST (WM9)

    // Right of PADS' readings (Q3 .. Q7): the curve and the hits.
    Rect test_rect() const {
        const Rect a = row_rect(2), b = row_rect(6);
        const float x = value_x() + 4 * T.grid_module + 2 * T.grid_unit;
        return {x, a.y + T.grid_unit, table_.r() - 2 * T.grid_unit - x, b.b() - a.y - 2 * T.grid_unit};
    }

    // The curve as a square graph: the strike's velocity across, what it plays at up (CURVE and
    // MIN VEL as stored: settings::pad_curve, the control map's own), the last 16 hits as dots on
    // it, the newest large; beside it the last eight hits, newest first.
    void draw_pad_test(Gfx& g, Frame& f, const EngineView& ev) {
        const float U = T.grid_unit;
        const SurfaceView& sv = f.m.sv;
        const Rect r = test_rect();
        if (r.w < 8 * U || r.h < 8 * U) return;
        const NVGcolor ink = hex(T.text), ink2 = hex(T.text2), ink3 = hex(T.text3), amber = hex(T.queue);
        const float side = std::min(r.h - 3 * U, r.w * .45f);
        const Rect gr{r.x + U, r.y + 2 * U, side, side};
        g.legend(gr.x, r.y + U * .5f, "CURVE: STRIKE ACROSS, PLAYS UP", ink3);
        g.frame(gr.x, gr.y, gr.w, gr.h, T.rule_w, hex(T.rule_faint));
        g.line(gr.x, gr.b(), gr.r(), gr.y, T.rule_w, hex(T.rule_faint));   // LINEAR for reference
        const int c = settings::value(ev, settings::kPadCurve), fl = settings::value(ev, settings::kPadFloor);
        auto px = [&](int v) { return gr.x + gr.w * float(v - 1) / 126.f; };
        auto py = [&](int v) { return gr.b() - gr.h * float(v - 1) / 126.f; };
        for (int v = 1; v < 127; v += 3) {
            const int w = std::min(127, v + 3);
            g.line(px(v), py(settings::pad_curve(v, c, fl)), px(w), py(settings::pad_curve(w, c, fl)), T.rule_heavy, ink2);
        }
        const unsigned seq = sv.pad_hit_seq;
        const int count = int(std::min<unsigned>(seq, settings::kPadHits));
        for (int k = count - 1; k >= 0; --k) {   // oldest first, so the newest is on top
            const PadHit& h = sv.pad_hits[(seq - 1u - unsigned(k)) % settings::kPadHits];
            const int out = settings::pad_curve(h.vel, c, fl);   // on today's curve
            g.circle(px(h.vel), py(out), k == 0 ? 1.5f * U : .75f * U, k == 0 ? ink : h.vel >= 127 ? amber : ink2);
        }
        // the list
        const float lx = gr.r() + 3 * U, lw = r.r() - lx;
        if (lw < 10 * U) return;
        g.legend(lx, r.y + U * .5f, "PAD: STRIKE > PLAYS, PRESSURE FIRST / MAX", ink3);
        const float lh = (r.h - 2 * U) / 8.f;
        if (count == 0) {
            g.text_fit(lx, r.y + 2 * U + lh, lw, kSansSemi, T.fs17, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink3,
                       "HIT PADS IN ROWS 3-8");
            return;
        }
        for (int k = 0; k < std::min(count, 8); ++k) {
            const PadHit& h = sv.pad_hits[(seq - 1u - unsigned(k)) % settings::kPadHits];
            char s[64];
            if (h.press_first)
                std::snprintf(s, sizeof s, "%u: %u > %u, %u / %u AFTER %u MS", unsigned(h.pad) + 1, unsigned(h.vel), unsigned(h.out),
                              unsigned(h.press_first), unsigned(h.press_max), unsigned(h.first_ms));
            else
                std::snprintf(s, sizeof s, "%u: %u > %u, NO PRESSURE", unsigned(h.pad) + 1, unsigned(h.vel), unsigned(h.out));
            g.text_fit(lx, r.y + 2 * U + lh * float(k + 1) - lh * .25f, lw, kMonoBold, T.fs17, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                       k == 0 ? ink : h.vel >= 127 ? amber : ink2, s);
        }
    }

    // The cursor row's help line; NETWORK adds where networks are joined (owner, 2026-12-13).
    void draw_help(Gfx& g, Frame& f, const EngineView& ev) {
        const float U = T.grid_unit;
        g.hrule(help_.x, help_.y, help_.w);
        const SurfaceView& sv = f.m.sv;
        const settings::Row* r = settings::row_at(section_, shown_on_panel(sv) ? sv.settings_cursor : 0);
        if (r) {
            g.legend(help_.x + 2 * U, help_.y + U + 2, r->name, hex(T.text3));
            g.text_fit(help_.x + 2 * U, help_.y + 3 * U + 2 + T.fs17 * T.cap_h, help_.w - 4 * U, kSansSemi, T.fs17,
                       NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, hex(T.text2), r->help);
        }
        if (section_ == settings::kNetwork) {
            const char* t = net_ok(ev) ? "JOIN OTHER NETWORKS IN MPC'S WI-FI SETTINGS: KERN REUSES THEM"
                                       : "NOT ONLINE: JOIN A NETWORK IN MPC'S WI-FI SETTINGS, KERN REUSES IT";
            g.legend(help_.r() - 2 * U, help_.y + U + 2, t, net_ok(ev) ? hex(T.text3) : hex(T.set_missing), NVG_ALIGN_RIGHT);
        }
    }

    Rect top_, secs_, table_, help_;
    float sec_h_ = 1, row_h_ = 1;
    int section_ = 0;
    int pressed_ = -1, holding_ = -1;
    double hold_t0_ = 0, tap_any_ = -10;
    double tap_t_[16] = {-10, -10, -10, -10, -10, -10, -10, -10, -10, -10, -10, -10, -10, -10, -10, -10};
};

Widget* make_settings(Widget& parent) { return parent.add<SettingsPage>(); }

}  // namespace kern::ui
