// KERN UI: overlays over the main area. The Q-Link callout (the parameter under the hand, large,
// anchored above its strip cell), the held-modifier overlays (G4 SHIFT: the secondary functions
// of the page; DELETE, COPY, SELECT, EDIT, KNOBS: their layers) and the start card after power-on.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/presets.hpp"
#include "ui/app/hints.hpp"
#include "ui/app/knobs.hpp"
#include "ui/app/shift_map.hpp"
#include "ui/app/theme.hpp"

namespace kern::ui {
namespace {

// -------------------------------------------------------------------------------- callout

// The knob under the hand, large, as a card that drops out of the header over the page tabs (the
// least needed thing while a knob is in the hand). It never covers a lane, the pattern column or
// the strip. On SOUND the page itself focuses the parameter, so the card stays away there.
class Callout : public Widget {
public:
    void update(Frame& f) override {
        const Model& m = f.m;
        // The knob the hand is on: touched wins, else the one turned most recently (< 0.9 s ago).
        int k = -1;
        float best = 0.9f;
        for (int i = 0; i < 8; ++i) {
            if (m.sv.qlink_touched >> i & 1u) { k = i; break; }
            if (m.sv.qlink_last_turn_s[i] < best) { best = m.sv.qlink_last_turn_s[i]; k = i; }
        }
        const KnobInfo ki = k >= 0 ? knob_info(m, k, f.act.app().screen_held_step()) : KnobInfo{};
        const bool show = k >= 0 && ki.name[0] && f.act.app().page() != Page::Sound;
        if (k >= 0 && k != knob_) {
            if (vis_.x > 0.3f) swap_.snap(0), swap_.set(1);
            knob_ = k;
        }
        vis_.set(show ? 1.f : 0.f);
        if (vis_.step(f.dt)) f.keep_alive();
        f.act.app().set_card(std::clamp(vis_.x, 0.f, 1.f));
        if (swap_.step(f.dt)) f.keep_alive();
        val_.set(ki.value);
        if (vis_.x < 0.02f) val_.snap(ki.value);
        if (val_.step(f.dt)) f.keep_alive();
        if (show) f.keep_alive();   // the turn timers in the surface view age
    }

    void draw(Frame& f) override {
        const float k = std::clamp(vis_.x, 0.f, 1.1f);
        if (k < 0.01f) return;
        if (panel_look()) { draw_panel(f, k); return; }
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const KnobInfo ki = knob_info(f.m, knob_, f.act.app().screen_held_step());
        const float x = kX, w = kW, h = th::kHeaderH - 4;
        const float y = 2 - (1.f - std::min(k, 1.f)) * (h + 8);
        nvgSave(vg);
        nvgScissor(vg, x - 40, 0, w + 80, th::kHeaderH + 40);
        g.float_panel(x, y, w, h, T.r12);
        g.glow_rect(x, y, w, h, T.r12, T.glow14, scale_alpha(ki.colour, 0.16f * std::min(k, 1.f)));
        g.rrect_stroke(x, y, w, h, T.r12, T.sw1, scale_alpha(ki.colour, 0.35f));
        g.glow_rect(x + 8, y + 10, 4, h - 20, T.r2, T.glow6, scale_alpha(ki.colour, 0.6f));
        g.rrect(x + 8, y + 10, 4, h - 20, T.r2, ki.colour);
        // Knob swap: the content slides in from the side of the new knob.
        nvgScissor(vg, x, y, w, h);
        nvgTranslate(vg, (1.f - swap_.x) * 18.f, 0);
        nvgGlobalAlpha(vg, std::clamp(swap_.x, 0.f, 1.f));
        char q[32];
        if (ki.what) std::snprintf(q, sizeof q, "Q%d \xC2\xB7 %s", knob_ + 1, ki.what);
        else std::snprintf(q, sizeof q, "Q%d", knob_ + 1);
        g.text_fit(x + 24, y + h / 2 - 9, 120, kSansBold, T.fs17, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text), ki.name);
        const char* sub = ki.locked ? "LOCK" : q;
        if (ki.locked) {
            g.rrect(x + 22, y + h / 2 + 3, 44, 18, T.r5, hex(T.light));
            g.text(x + 44, y + h / 2 + 12.5f, kSansBold, T.fs11, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, hex(T.ink), sub);
        } else {
            g.text(x + 24, y + h / 2 + 12, kSansBold, T.fs12, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), sub);
        }
        g.text_fit(x + 150, y + h / 2 + 2, 170, kMonoBold, T.fs38, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text), ki.text);
        // Value bar: fill from 0 (or the centre), stored value tick, scene marks.
        const float bx = x + 330, bw = w - 350, by = y + h / 2 - 3;
        g.rrect(bx, by, bw, 6, T.r3, hex(T.track_off));
        const float v = std::clamp(val_.x, 0.f, 1.f), from = ki.bipolar ? 0.5f : 0.f;
        g.rrect(bx + bw * std::min(from, v), by, bw * std::fabs(v - from), 6, T.r3, ki.colour);
        if (ki.bipolar) g.rect(bx + bw * .5f - 1, by - 5, 2, 16, hex(T.light, 0.35f));
        if (std::fabs(ki.base - v) > 0.01f) g.rect(bx + bw * ki.base - 1, by - 5, 2, 16, hex(T.light, 0.5f));
        for (int s = 0; s < 2; ++s) {
            if (ki.scene[s] < 0) continue;
            const float sx = bx + bw * std::clamp(ki.scene[s], 0.f, 1.f);
            nvgBeginPath(vg);
            nvgMoveTo(vg, sx, by - 3);
            nvgLineTo(vg, sx - 5, by - 11);
            nvgLineTo(vg, sx + 5, by - 11);
            nvgClosePath(vg);
            nvgFillColor(vg, hex(s == 0 ? T.scene_a : T.scene_b));
            nvgFill(vg);
        }
        g.glow_circle(bx + bw * v, by + 3, 7, T.glow10, scale_alpha(ki.colour, 0.6f));
        g.circle(bx + bw * v, by + 3, 7, hex(T.light));
        nvgRestore(vg);
    }

    // The instrument panel: the header's readout cell over the page tabs, held by the hand (crop
    // marks inside the cell): legend "Q2 · what", the name (a reversed LOCK tag while it locks), the
    // value large, and the engraved scale with the base value and the scene marks. It drops in
    // from above the header; a knob swap slides the content in.
    void draw_panel(Frame& f, float k) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const KnobInfo ki = knob_info(f.m, knob_, f.act.app().screen_held_step());
        const float x = kX, w = kW, h = th::kHeaderH - 1, U = T.grid_unit, in = 2 * U;
        const float y = -(1.f - std::min(k, 1.f)) * (h + U);
        nvgSave(vg);
        nvgScissor(vg, x, 0, w, h);
        nvgTranslate(vg, 0, y);
        g.rect(x + 1, 0, w - 1, h, hex(T.bg));
        g.hand(x + 1, 0, w - 2, h, 1.f, -1, T.hand_arm + 2, hex(T.light));
        nvgTranslate(vg, (1.f - swap_.x) * 18.f, 0);
        nvgGlobalAlpha(vg, std::clamp(swap_.x, 0.f, 1.f));
        char q[64];
        App& app = f.act.app();
        const int hs = app.held_step(), ht = app.held_track();
        if (ki.what) std::snprintf(q, sizeof q, "Q%d \xC2\xB7 %s", knob_ + 1, ki.what);
        else if (hs >= 0 && ht >= 0 && ki.track == ht)
            std::snprintf(q, sizeof q, "Q%d \xC2\xB7 %s STEP %02d", knob_ + 1, f.m.ev.tracks[ht & 63].name, hs + 1);
        else std::snprintf(q, sizeof q, "Q%d", knob_ + 1);
        g.legend(x + in, U + 2, q);
        const float nw = std::min(g.measure(kSansSemi, T.fs22, ki.name), w * .4f);
        g.text_fit(x + in, 3 * U + 2 + T.fs22 * T.cap_h, w * .4f, kSansSemi, T.fs22, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, hex(T.text), ki.name);
        if (ki.locked) {
            const float tx = x + in + nw + U + 2, tw = g.measure(kSansBold, T.fs12, "LOCK") + U * 1.5f;
            g.reversed(tx, 3 * U + 1, tw, 2 * U + 2);
            g.text_cap(tx + tw * .5f, 3 * U + 1 + (2 * U + 2 - T.fs12 * T.cap_h) * .5f, kSansBold, T.fs12, NVG_ALIGN_CENTER, hex(T.ink), "LOCK");
        }
        // The value, right-aligned on the module before the scale.
        const float sx = x + w - in - 16 * U, sw = 16 * U;
        char num[16], unit[16];
        value_unit(ki.text, num, sizeof num, unit, sizeof unit);
        const float vb = U + 5 + T.fs40 * T.cap_h;
        float vr = sx - in;
        if (unit[0]) {
            g.text(vr, vb, kSansSemi, T.fs16, NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE, hex(T.text2), unit);
            vr -= g.measure(kSansSemi, T.fs16, unit) + 3;
        }
        if (const char* full = value_name(f.m, ki.track, ki.param, ki.value, ki.text)) {   // POLYWERK's preset
            const float room = vr - (x + in + nw + 3 * U), wn = std::min(g.measure(kSansBold, T.fs30, full), room);
            draw_value_name(g, vr - wn, vb, room, T.fs30, 0.f, hex(T.text), full);
        } else {
            g.text_fit(vr, vb, vr - (x + in + nw + 9 * U), kMonoBold, T.fs40, NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE, hex(T.text), num);
        }
        Gfx::Scale sc;
        sc.value = std::clamp(val_.x, 0.f, 1.f);
        sc.base = std::fabs(ki.base - ki.value) > 0.01f ? std::clamp(ki.base, 0.f, 1.f) : -1.f;
        sc.bipolar = ki.bipolar;
        sc.scene_a = ki.scene[0];
        sc.scene_b = ki.scene[1];
        g.scale(sx, 4 * U + 6, sw, sc);
        nvgRestore(vg);
    }

private:
    static inline const float &kX = T.callout_x, &kW = T.callout_w;   // over the page tabs (header.cpp kTabX .. + 4 tabs)
    int knob_ = 0;
    Spring vis_{0, T.sp_panel};
    Spring swap_{1, T.sp_swap};
    Spring val_{0, T.sp_snap};
};

// -------------------------------------------------------------------------------- held modifiers

// What every control does while a modifier is held, generated from the control map's binding table
// (shift_map.hpp), so it always says what the panel does. SHIFT (G4) shows the whole map: a float
// panel over the dimmed page, the keys grouped into trays by panel area (08 §2), each a key cap
// with its printed name and the function under it. DELETE, COPY, SELECT, EDIT and KNOBS show their
// layer compactly, dropped from the header. Three tiers by brightness, as on the pads: bound only
// in this mode (bright cap with a ring of light), the personality (normal), global (dim).
//
// Shown only after the modifier has been held for motion.overlay.delay, so a quick SHIFT + PLAY
// or an EDIT tap flashes nothing. The panel springs in, the keys cascade, release fades fast. A key
// whose control the hand is on (as far as SurfaceView tells, shift_map.hpp line_in_hand) turns
// white while held and decays after.
class ModOverlay : public Widget {
public:
    void update(Frame& f) override {
        const SurfaceView& sv = f.m.sv;
        // The pad map up shows the held layer on the pads itself (pad_overlay.cpp): no second overlay.
        const Modifier held = f.act.app().pad_map_up() ? Modifier::None : held_layer(sv);
        const double t = f.now;
        if (held != Modifier::None) {
            if (held != pending_) { pending_ = held; since_ = t; }
            if (t - since_ < T.overlay_delay) f.keep_alive();
            else if (!up_ || layer_ != held || mode_ != sv.peek) show(held, sv.peek, t);
        } else {
            pending_ = Modifier::None;
            up_ = false;
        }
        watch_presses(f.m, t);
        if (in_.step(f.dt)) f.keep_alive();
        if (up_) {
            alpha_ = std::clamp(in_.x, 0.f, 1.f);
        } else if (alpha_ > 0) {
            alpha_ = std::max(0.f, alpha_ - f.dt / T.overlay_out);
            f.keep_alive();
        }
        if (alpha_ <= 0 && !up_) return;
        if (t - shown_t_ < double(n_) * T.overlay_stagger + T.overlay_key) f.keep_alive();
        for (int i = 0; i < n_; ++i) {
            const bool h = line_in_hand(lines_[i], sv);
            if (h != hand_[i]) { hand_[i] = h; hand_t_[i] = t; }
            if (!h && t - hand_t_[i] < 4 * T.pulse_hand) f.keep_alive();
            if (t - press_t_[i] < 4 * T.pulse_hand) f.keep_alive();
        }
    }

    // A press anywhere (SurfaceView.last_control, press_seq: v13): the key of the control just
    // pressed flashes while its overlay is up, also for buttons with no held state (PLAY, UNDO,
    // SAVE, the arrows). The first view after (re)attaching only adopts the count.
    void watch_presses(const Model& m, double t) {
        if (!m.engine || m.ev.version < 13) { press_seen_ = false; return; }
        const SurfaceView& sv = m.sv;
        if (!press_seen_) { press_seq_ = sv.press_seq; press_seen_ = true; return; }
        if (sv.press_seq == press_seq_) return;
        press_seq_ = sv.press_seq;
        if (!up_) return;
        for (int i = 0; i < n_; ++i)
            if (sv.last_control >= lines_[i].first && sv.last_control <= lines_[i].last &&
                (!lines_[i].pads || sv.last_control > uint16_t(Control::PadLast) || (lines_[i].pads >> sv.last_control & 1u)))
                press_t_[i] = t;
    }

    void draw(Frame& f) override {
        if (alpha_ < 0.01f || n_ <= 0) return;
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        if (dirty_) layout_keys(g);
        if (panel_look()) { draw_panel(f); return; }
        const bool full = layer_ == Modifier::Shift;
        g.rect(rect.x, rect.y, rect.w, rect.h, hex(T.overlay_scrim, (full ? T.overlay_dim : T.overlay_dim_compact) * alpha_));
        nvgSave(vg);
        nvgScissor(vg, rect.x, rect.y, rect.w, rect.h);
        nvgTranslate(vg, 0, -(1.f - std::min(in_.x, 1.f)) * T.overlay_slide);
        nvgGlobalAlpha(vg, alpha_);
        g.float_panel(px_, py_, pw_, ph_, T.r16);
        draw_title(f, full);
        if (full) {
            // Trays: one path, then their names.
            nvgBeginPath(vg);
            for (int a = 0; a < ntrays_; ++a) nvgRoundedRect(vg, trays_[a].x, trays_[a].y, trays_[a].w, trays_[a].h, T.r10);
            nvgFillColor(vg, hex(T.recess));
            nvgFill(vg);
            for (int a = 0; a < ntrays_; ++a)
                g.label(trays_[a].x + T.ov_tray_pad + 2, trays_[a].y + kTrayLabel / 2 + 1, T.fs11,
                        NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), area_name(trays_[a].area));
        }
        draw_keys(f);
        nvgRestore(vg);
    }

private:
    static constexpr int kMax = 32;
    static constexpr float kTitleH = 58, kTrayLabel = 24, kFuncGap = 7;
    static constexpr int kCompactCols = 5;
    static constexpr int kDensest = 2;
    struct Key { float x = 0, y = 0; int order = 0; int rows = 0; int tray = -1; NVGtextRow row[4]; };
    struct Tray { float x, y, w, h; Area area; int row; };
    static constexpr int kMaxTrays = 2 * int(Area::kCount);

    void show(Modifier l, Mode m, double t) {
        layer_ = l;
        mode_ = m;
        n_ = layer_lines(l, m, lines_, kMax);
        layer_note(l, note_, sizeof note_);
        up_ = n_ > 0;
        in_.snap(0);
        in_.set(up_ ? 1.f : 0.f);
        alpha_ = 0;
        shown_t_ = t;
        dirty_ = true;
        for (int i = 0; i < n_; ++i) { hand_[i] = false; hand_t_[i] = press_t_[i] = -100; }
    }

    // The overlay's geometry in the look in force: Graphite & Light (trays, rounded caps) or the
    // instrument panel (ruled areas, caps as ruled cells on the 8 px grid).
    struct Geo {
        float kw, gap, cap_h, func_gap, fs, title_h, tray_label, pad, area_gap;
        float inset, edge, top, foot, compact_lift;   // panel inset, keys' side margin, top, bottom margin
    };
    // dense_ (the SHIFT map only, when the map at full size runs past the main area's foot): 1
    // narrower keys and closer areas (eight keys a row), 2 also a smaller type for the functions.
    Geo geo() const {
        Geo G = panel_look() ? Geo{T.ovp_key_w, T.ovp_key_gap, T.ovp_cap_h, T.grid_unit, T.fs_ovp, T.ovp_title_h, T.ovp_area_h, 0.f,
                                   T.ovp_area_gap, T.ovp_margin, T.ovp_margin, T.grid_unit, T.ovp_margin, 0.f}
                             : Geo{T.ov_key_w, T.ov_key_gap, T.ov_cap_h, kFuncGap, T.fs15, kTitleH, kTrayLabel, T.ov_tray_pad,
                                   T.ov_area_gap, 12.f, 18.f, 10.f, 18.f, 4.f};
        if (dense_ >= 1) {
            G.kw = T.ovp_dense_key_w;
            G.area_gap = std::min(G.area_gap, T.ovp_dense_area_gap);
        }
        if (dense_ >= 2) G.fs = T.fs_ovp_dense;
        return G;
    }
    Font func_font() const { return panel_look() ? kSans : kSansSemi; }
    float key_h() const { const Geo G = geo(); return G.cap_h + G.func_gap + float(max_rows_) * G.fs * T.ov_line_h; }

    // Positions of the trays and keys; text rows broken once per content change, not per frame.
    void layout_keys(Gfx& g) {
        dirty_ = false;
        // The SHIFT map at full size first; denser while it would run past the main area's foot.
        for (dense_ = 0; dense_ <= kDensest; ++dense_)
            if (place_keys(g) || layer_ != Modifier::Shift) break;
        dense_ = std::min(dense_, kDensest);
    }
    // One layout at the density in dense_; false when the SHIFT map does not fit the main area.
    bool place_keys(Gfx& g) {
        NVGcontext* vg = g.vg;
        const Geo G = geo();
        nvgFontFaceId(vg, g.font[func_font()]);
        nvgFontSize(vg, G.fs);
        nvgTextLetterSpacing(vg, 0);
        max_rows_ = 1;
        const int cap_rows = std::clamp(int(T.ov_lines), 1, 4);
        for (int i = 0; i < n_; ++i) {
            Key& k = keys_[i];
            k.rows = nvgTextBreakLines(vg, lines_[i].function, nullptr, G.kw - 4, k.row, cap_rows);
            max_rows_ = std::max(max_rows_, k.rows);
        }
        const float kw = G.kw, gap = G.gap, kh = key_h();
        if (layer_ == Modifier::Shift) {
            // Trays in 08 §2's order of the panel areas, each into the first row with room for it
            // (first fit keeps the map compact). An area with more keys than a row holds is cut into
            // trays of a row each, placed first fit like the others (MODE BUTTONS has seven in STEP
            // SEQ since SHIFT + MENU = NEXT: a wrapped tray left ARP alone on a row of its own and
            // pushed OTHER BUTTONS off the panel).
            pw_ = rect.w - 2 * G.inset;
            px_ = rect.x + G.inset;
            py_ = rect.y + G.top;
            const float x0 = px_ + G.edge, x1 = px_ + pw_ - G.edge, pad = G.pad, ag = G.area_gap;
            const int per_row = std::max(1, int((x1 - x0 - 2 * pad + gap) / (kw + gap)));
            constexpr int kRows = kMaxTrays;
            float row_x[kRows], row_h[kRows];
            int rows_used = 0, order = 0;
            ntrays_ = 0;
            for (int i = 0; i < n_; ++i) keys_[i].tray = -1;
            for (int a = 0; a < int(Area::kCount); ++a) {
                int idx[kMax], c = 0;
                for (int i = 0; i < n_; ++i)
                    if (int(lines_[i].area) == a) idx[c++] = i;
                int first_row = 0;   // an area's second row of keys never goes above its first
                for (int s0 = 0; s0 < c && ntrays_ < kMaxTrays; s0 += per_row) {
                    const int cols = std::min(c - s0, per_row);
                    // A tray's keys are as tall as its own longest function text, so one long label
                    // (SHIFT + REC: four lines) does not make the whole map taller.
                    int tr = 1;
                    for (int j = 0; j < cols; ++j) tr = std::max(tr, keys_[idx[s0 + j]].rows);
                    const float kh = G.cap_h + G.func_gap + float(tr) * G.fs * T.ov_line_h;
                    const float tw = 2 * pad + float(cols) * kw + float(cols - 1) * gap;
                    const float th = G.tray_label + kh + pad;
                    int r = s0 > 0 ? first_row + 1 : 0;
                    while (r < rows_used && row_x[r] + tw > x1) ++r;
                    if (r >= rows_used) { r = rows_used; row_x[r] = x0; row_h[r] = 0; ++rows_used; }
                    if (s0 == 0) first_row = r;
                    float y = py_ + G.title_h;
                    for (int q = 0; q < r; ++q) y += row_h[q] + ag;
                    for (int j = 0; j < cols; ++j) {
                        Key& k = keys_[idx[s0 + j]];
                        k.x = row_x[r] + pad + float(j) * (kw + gap);
                        k.y = y + G.tray_label;
                        k.tray = ntrays_;
                    }
                    trays_[ntrays_++] = Tray{row_x[r], y, tw, th, Area(a), r};
                    row_x[r] += tw + ag;
                    row_h[r] = std::max(row_h[r], th);
                }
            }
            // A taller tray in a row above pushes the rows below: place them again by row.
            float y = py_ + G.title_h, row_y[kRows];
            for (int q = 0; q < rows_used; ++q) { row_y[q] = y; y += row_h[q] + ag; }
            for (int t = 0; t < ntrays_; ++t) {
                const float dy = row_y[trays_[t].row] - trays_[t].y;
                trays_[t].y += dy;
                for (int i = 0; i < n_; ++i)
                    if (keys_[i].tray == t) keys_[i].y += dy;
            }
            // Cascade order: reading order, row by row.
            for (int q = 0; q < rows_used; ++q)
                for (int t = 0; t < ntrays_; ++t)
                    if (trays_[t].row == q)
                        for (int i = 0; i < n_; ++i)
                            if (keys_[i].tray == t) keys_[i].order = order++;
            const float bottom = rows_used ? row_y[rows_used - 1] + row_h[rows_used - 1] : py_ + G.title_h;
            const bool fits = bottom + G.foot - py_ <= rect.h - 20;
            ph_ = std::min(bottom + G.foot - py_, rect.h - 20);
            if (panel_look()) ph_ = Gfx::snap(ph_ / T.grid_unit) * T.grid_unit;
            return fits;
        } else {
            // Rows of up to five keys under a title, centred on the page.
            const int cols = std::min(n_, kCompactCols), rows = (n_ + kCompactCols - 1) / kCompactCols;
            const float inner = float(cols) * kw + float(cols - 1) * gap;
            const float title = title_w(g);
            pw_ = std::max(inner, title) + 2 * (panel_look() ? G.inset : 20.f);
            px_ = std::round(rect.cx() - pw_ / 2);
            if (panel_look()) {   // on the grid
                pw_ = std::ceil(pw_ / T.grid_unit) * T.grid_unit;
                px_ = std::round((rect.cx() - pw_ / 2) / T.grid_unit) * T.grid_unit;
            }
            py_ = rect.y + G.top;
            const float x0 = px_ + (pw_ - inner) / 2;
            for (int i = 0; i < n_; ++i) {
                keys_[i].x = x0 + float(i % kCompactCols) * (kw + gap);
                keys_[i].y = py_ + G.title_h - G.compact_lift + float(i / kCompactCols) * (kh + gap);
                keys_[i].order = i;
            }
            ph_ = G.title_h - G.compact_lift + float(rows) * kh + float(rows - 1) * gap + G.foot;
            if (panel_look()) ph_ = std::ceil(ph_ / T.grid_unit) * T.grid_unit;
        }
        return true;
    }

    float cap_w(Gfx& g, const char* s) const {
        if (panel_look()) return std::ceil((g.measure(kSansSemi, T.fs_ovp, s) + 4 * T.grid_unit) / T.grid_unit) * T.grid_unit;
        return g.measure(kSansBold, T.fs15, s) + 32;
    }

    float title_w(Gfx& g) const {
        if (panel_look())
            return cap_w(g, layer_name(layer_)) + 2 * T.grid_unit + g.measure(kSans, T.fs20, note_) + 4 * T.grid_unit +
                   legend_w(g, mode_name(mode_));
        float w = cap_w(g, layer_name(layer_)) + 16 + g.measure(kSansSemi, T.fs17, note_);
        w += 32 + label_w(g, T.fs12, mode_name(mode_));   // drawn as a tracked caps label
        return w;
    }

    // The held modifier as a lit key cap (white: the hand; DELETE red), then the mode (SHIFT) or the
    // modifier's own function (the others), and on the right the tier legend or the mode.
    void draw_title(Frame& f, bool full) {
        Gfx& g = f.g;
        const char* name = layer_name(layer_);
        const float cw = cap_w(g, name), cx = px_ + 20, cy = py_ + 16, ch = T.ov_cap_h;
        const bool del = layer_ == Modifier::Delete;
        const NVGcolor face = hex(del ? T.rec : T.light);
        g.glow_rect(cx, cy, cw, ch, T.r6, T.glow16, scale_alpha(face, T.overlay_hand_glow * 0.6f));
        g.rrect(cx, cy, cw, ch, T.r6, face);
        g.text(cx + cw / 2, cy + ch / 2 + 1, kSansBold, T.fs15, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
               hex(del ? T.text : T.ink), name);
        const float tx = cx + cw + 16, my = cy + ch / 2 + 1;
        if (full) {
            g.text(tx, my, kSansBold, th::kTitle, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text), mode_name(mode_));
            draw_legend(f, my);
        } else {
            g.text(tx, my, kSansSemi, T.fs17, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text2), note_);
            g.label(px_ + pw_ - 20, my, T.fs12, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.text3), mode_name(mode_));
        }
    }

    // Right to left: the fine mark (when a line has one), then the three tiers as small caps.
    void draw_legend(Frame& f, float my) {
        Gfx& g = f.g;
        static const char* kTier[3] = {"THIS MODE", "STEP", "EVERYWHERE"};
        bool present[3] = {}, fine = false;
        for (int i = 0; i < n_; ++i) { present[lines_[i].group] = true; fine |= lines_[i].fine; }
        float x = px_ + pw_ - 22;
        const auto item = [&](const char* s, NVGcolor c) {
            const float w = label_w(g, T.fs11, s);
            g.label(x - w, my, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, c, s);
            x -= w;
        };
        if (fine) {
            item("FINE TURN", hex(T.text3));
            fine_mark(g, x - 26, my, hex(T.text2));
            x -= 26 + 24;
        }
        for (int tier = 2; tier >= 0; --tier) {
            if (!present[tier]) continue;
            item(kTier[tier], hex(tier_text(tier)));
            cap_face(g, x - 32, my - 8, 22, 16, tier, 0.f);
            x -= 32 + 24;
        }
    }

    // Width of a caps label (Gfx::label tracks each letter by type.tracking.label).
    static float label_w(Gfx& g, float size, const char* s) {
        return g.measure(kSansSemi, size, s) + float(std::strlen(s)) * size * T.track_label;
    }

    // Width of a legend (Gfx::legend: kLegend at type.size.legend, tracked).
    static float legend_w(Gfx& g, const char* s) {
        return g.measure(kLegend, T.fs_legend, s) + float(std::strlen(s)) * T.fs_legend * T.track_label;
    }

    static const Col& tier_text(int tier) { return tier == 0 ? T.text : tier == 1 ? T.text2 : T.text3; }

    // A key cap: a darker edge under it (a physical key), the face in the tier's tone, a highlight
    // along the top; the bright tier gets a ring and a little light; the hand (k) turns it white.
    static const Col& cap_col(int tier) { return tier == 0 ? T.cap_mode : tier == 1 ? T.cap : T.cap_dim; }
    static void cap_face(Gfx& g, float x, float y, float w, float h, int tier, float hand) {
        if (hand > 0.01f) g.glow_rect(x, y, w, h, T.r6, T.glow16, hex(T.light, T.overlay_hand_glow * hand));
        else if (tier == 0) g.glow_rect(x, y, w, h, T.r6, T.glow10, hex(T.light, T.overlay_mode_glow));
        g.rrect(x, y + 2, w, h, T.r6, hex(T.shadow, 0.6f));
        g.rrect(x, y, w, h, T.r6, mix(hex(cap_col(tier)), hex(T.light), hand));
        g.rect(x + T.r6, y, w - 2 * T.r6, 1, hex(T.light, tier == 2 ? T.sheen : T.sheen_float));
        if (tier == 0 && hand < 0.99f) g.rrect_stroke(x, y, w, h, T.r6, T.sw1, hex(T.light, T.overlay_mode_ring * (1 - hand)));
    }

    // Fine turn: five close ticks, a finer scale.
    static void fine_mark(Gfx& g, float x, float cy, NVGcolor c) {
        NVGcontext* vg = g.vg;
        nvgBeginPath(vg);
        for (int i = 0; i < 5; ++i) {
            const float tx = x + float(i) * 4, h = i == 2 ? 6.f : 3.5f;
            nvgMoveTo(vg, tx, cy - h);
            nvgLineTo(vg, tx, cy + h);
        }
        nvgStrokeWidth(vg, T.sw1);
        nvgStrokeColor(vg, c);
        nvgStroke(vg);
    }

    // Which of a group of controls: the pads (8 x 8, row 0 at the top), the launch column (8, top to
    // bottom) or a track row (8, left to right) as dots, the bound ones lit (controls.hpp order).
    // Adds the lit (or the unlit) dots, right-aligned at rx, to the current path.
    static void where_dots(NVGcontext* vg, const ShiftLine& l, float rx, float cy, bool lit) {
        int cols = 0, rows = 0, base = 0;
        if (l.area == Area::Pads) { cols = rows = 8; base = int(Control::Pad0); }
        else if (l.area == Area::Launch) { cols = 1; rows = 8; base = int(Control::Launch1); }
        else if (l.first >= uint16_t(Control::TrackSel1) && l.last < uint16_t(Control::Qlink1)) {
            cols = 8; rows = 1; base = l.first < uint16_t(Control::TrackAssign1) ? int(Control::TrackSel1) : int(Control::TrackAssign1);
        }
        constexpr float kDot = 2, kPitch = 3;
        const float x0 = rx - float(cols) * kPitch, y0 = cy - float(rows) * kPitch / 2;
        for (int r = 0; r < rows; ++r)
            for (int c = 0; c < cols; ++c) {
                const int id = base + r * cols + c;
                const bool on = l.pads && l.area == Area::Pads ? (l.pads >> (id - base) & 1u) != 0 : id >= l.first && id <= l.last;
                if (on == lit) nvgRect(vg, x0 + float(c) * kPitch, y0 + float(r) * kPitch, kDot, kDot);
            }
    }
    static bool has_dots(const ShiftLine& l) {
        return l.area == Area::Pads || l.area == Area::Launch ||
               (l.first >= uint16_t(Control::TrackSel1) && l.last < uint16_t(Control::Qlink1));
    }
    static void where_mark(NVGcontext* vg, const ShiftLine& l, float rx, float cy, NVGcolor on, NVGcolor off) {
        for (int lit = 0; lit < 2; ++lit) {
            nvgBeginPath(vg);
            where_dots(vg, l, rx, cy, lit);
            nvgFillColor(vg, lit ? on : off);
            nvgFill(vg);
        }
    }

    // Cascade: each key rises in after the one before it (motion.overlay.stagger), landing.
    float progress(const Frame& f, int i) const {
        return std::clamp(float(f.now - shown_t_ - double(keys_[i].order) * T.overlay_stagger) / T.overlay_key, 0.f, 1.f);
    }
    float hand_k(const Frame& f, int i) const {
        return std::max(hand_[i] ? 1.f : decay(float(f.now - hand_t_[i]), T.pulse_hand), press_k(f, i));
    }
    // The flash of a key just pressed (watch_presses).
    float press_k(const Frame& f, int i) const { return f.now >= press_t_[i] ? decay(float(f.now - press_t_[i]), T.pulse_hand) : 0.f; }

    // Key caps that have landed and are not under the hand are batched: one path for the edges,
    // one per tier for the faces, one for the highlights, one for the rings (draw calls are what
    // cost in a GLES driver, A37). Keys still rising or under the hand are drawn one by one.
    void draw_keys(Frame& f) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Geo G = geo();
        const float kw = G.kw, ch = G.cap_h;
        float p[kMax], hk[kMax];
        bool batch[kMax];
        int nbatch = 0;
        for (int i = 0; i < n_; ++i) {
            p[i] = progress(f, i);
            hk[i] = hand_k(f, i);
            batch[i] = p[i] >= 1.f && hk[i] <= 0.01f;
            nbatch += batch[i];
        }
        if (nbatch) {
            const auto path = [&](auto pick, float dy) {
                nvgBeginPath(vg);
                for (int i = 0; i < n_; ++i)
                    if (batch[i] && pick(i)) nvgRoundedRect(vg, keys_[i].x, keys_[i].y + dy, kw, ch, T.r6);
            };
            for (int i = 0; i < n_; ++i)
                if (batch[i] && lines_[i].group == 0)
                    g.glow_rect(keys_[i].x, keys_[i].y, kw, ch, T.r6, T.glow10, hex(T.light, T.overlay_mode_glow));
            path([](int) { return true; }, 2);
            nvgFillColor(vg, hex(T.shadow, 0.6f));
            nvgFill(vg);
            for (int tier = 0; tier < 3; ++tier) {
                path([&](int i) { return lines_[i].group == tier; }, 0);
                nvgFillColor(vg, hex(cap_col(tier)));
                nvgFill(vg);
            }
            nvgBeginPath(vg);
            for (int i = 0; i < n_; ++i)
                if (batch[i]) nvgRect(vg, keys_[i].x + T.r6, keys_[i].y, kw - 2 * T.r6, 1);
            nvgFillColor(vg, hex(T.light, T.sheen_float));
            nvgFill(vg);
            path([&](int i) { return lines_[i].group == 0; }, 0);
            nvgStrokeWidth(vg, T.sw1);
            nvgStrokeColor(vg, hex(T.light, T.overlay_mode_ring));
            nvgStroke(vg);
            for (int lit = 0; lit < 2; ++lit) {
                nvgBeginPath(vg);
                for (int i = 0; i < n_; ++i)
                    if (batch[i] && !lines_[i].fine && has_dots(lines_[i]))
                        where_dots(vg, lines_[i], keys_[i].x + kw - 10, keys_[i].y + ch / 2, lit);
                nvgFillColor(vg, lit ? hex(T.text2) : hex(T.text3, 0.45f));
                nvgFill(vg);
            }
        }
        for (int i = 0; i < n_; ++i) {
            if (p[i] <= 0) continue;
            const Key& k = keys_[i];
            const ShiftLine& l = lines_[i];
            const float y = k.y + (1.f - T.overlay_key_ease(p[i])) * T.overlay_rise;
            const float hand = hk[i];
            nvgSave(vg);
            if (p[i] < 1.f) nvgGlobalAlpha(vg, alpha_ * std::min(1.f, p[i] * 2.f));
            if (!batch[i]) cap_face(g, k.x, y, kw, ch, l.group, hand);
            const bool ink = hand > 0.5f;
            g.label(k.x + 12, y + ch / 2 + 1, T.fs12, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE,
                    ink ? hex(T.ink) : hex(l.group == 2 ? T.text2 : T.text), l.control);
            const NVGcolor mark = ink ? hex(T.ink) : hex(T.text2);
            if (l.fine) fine_mark(g, k.x + kw - 28, y + ch / 2, mark);
            else if (!batch[i] && has_dots(l)) where_mark(vg, l, k.x + kw - 10, y + ch / 2, mark, ink ? hex(T.ink, 0.25f) : hex(T.text3, 0.45f));
            // The function under the cap, in the tier's brightness.
            nvgFontFaceId(vg, g.font[kSansSemi]);
            nvgFontSize(vg, G.fs);
            nvgTextLetterSpacing(vg, 0);
            nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
            nvgFillColor(vg, hex(tier_text(l.group)));
            const float lh = G.fs * T.ov_line_h;
            for (int r = 0; r < k.rows; ++r)
                nvgText(vg, k.x + 2, y + ch + kFuncGap + float(r) * lh, k.row[r].start, k.row[r].end);
            nvgRestore(vg);
        }
    }

    // ---- The instrument panel: a ruled panel on the ground (1 px rule frame, no shadow), the areas
    // as legends over a section rule, each key a ruled cell with the printed name and the function
    // under it, three tiers by ink. The hand (held) and a press are crop marks round a reversed cap.
    static NVGcolor tier_ink(int tier, float a = 1.f) { return hex(tier_text(tier), a); }

    void draw_panel(Frame& f) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const bool full = layer_ == Modifier::Shift;
        const Geo G = geo();
        g.rect(rect.x, rect.y, rect.w, rect.h, hex(T.overlay_scrim, (full ? T.overlay_dim : T.overlay_dim_compact) * alpha_));
        nvgSave(vg);
        nvgScissor(vg, rect.x, rect.y, rect.w, rect.h);
        // Slides down from the header in whole pixels, so the rules stay crisp while it moves.
        nvgTranslate(vg, 0, Gfx::snap(-(1.f - std::min(in_.x, 1.f)) * T.overlay_slide));
        nvgGlobalAlpha(vg, alpha_);
        g.rect(px_, py_, pw_, ph_, hex(T.bg));
        g.frame(px_, py_, pw_, ph_, T.rule_w, hex(T.rule));
        draw_title_panel(f, full);
        g.hrule(px_ + G.inset, py_ + G.title_h - T.grid_unit, pw_ - 2 * G.inset);
        if (full) {
            // Each panel area: its name as a legend over a section rule the width of its keys.
            for (int a = 0; a < ntrays_; ++a) {
                const Tray& tr = trays_[a];
                g.legend(tr.x, tr.y + T.grid_unit * .5f, area_name(tr.area));   // a second row names its area too
                g.hrule(tr.x, tr.y + G.tray_label - T.grid_unit, tr.w, hex(T.rule_faint));
            }
        }
        draw_keys_panel(f);
        nvgRestore(vg);
    }

    // The held modifier as a key cap held by the hand (reversed, crop marks; DELETE a red cell), the
    // mode (SHIFT) or what the button itself does, and on the right the tiers or the mode.
    void draw_title_panel(Frame& f, bool full) {
        Gfx& g = f.g;
        const Geo G = geo();
        const char* name = layer_name(layer_);
        const float cw = cap_w(g, name), ch = G.cap_h, cx = px_ + G.inset, cy = py_ + G.inset;
        const bool del = layer_ == Modifier::Delete;
        if (del) g.rect(cx, cy, cw, ch, hex(T.rec));
        else g.reversed(cx, cy, cw, ch);
        g.hand(cx, cy, cw, ch);
        g.text_cap(cx + cw * .5f, cy + (ch - G.fs * T.cap_h) * .5f, kSansSemi, G.fs, NVG_ALIGN_CENTER, hex(T.ink), name);
        const float tx = cx + cw + 2 * T.grid_unit, mid = cy + ch * .5f;
        if (full) {
            g.text_cap(tx, mid - T.fs_ovp_title * T.cap_h * .5f, kSansBold, T.fs_ovp_title, NVG_ALIGN_LEFT, hex(T.text), mode_name(mode_));
            draw_legend_panel(f, mid);
        } else {
            g.text_cap(tx, mid - T.fs20 * T.cap_h * .5f, kSans, T.fs20, NVG_ALIGN_LEFT, hex(T.text2), note_);
            g.legend(px_ + pw_ - G.inset, mid - T.fs_legend * T.cap_h * .5f, mode_name(mode_), hex(T.text3), NVG_ALIGN_RIGHT);
        }
    }

    // Right to left: the fine mark (when a line has one), then a sample cap of each tier with its name.
    void draw_legend_panel(Frame& f, float mid) {
        Gfx& g = f.g;
        static const char* kTier[3] = {"THIS MODE", "STEP", "EVERYWHERE"};
        bool present[3] = {}, fine = false;
        for (int i = 0; i < n_; ++i) { present[lines_[i].group] = true; fine |= lines_[i].fine; }
        const float U = T.grid_unit, sw = 3 * U, sh = 2 * U, ly = mid - T.fs_legend * T.cap_h * .5f;
        float x = px_ + pw_ - geo().inset;
        if (fine) {
            g.legend(x, ly, "FINE TURN", hex(T.text3), NVG_ALIGN_RIGHT);
            x -= legend_w(g, "FINE TURN") + U;
            fine_mark_panel(g, x - 5 * 3, mid, hex(T.text2));
            x -= 5 * 3 + 3 * U;
        }
        for (int tier = 2; tier >= 0; --tier) {
            if (!present[tier]) continue;
            g.legend(x, ly, kTier[tier], tier_ink(tier), NVG_ALIGN_RIGHT);
            x -= legend_w(g, kTier[tier]) + U;
            cap_cell(g, x - sw, mid - sh * .5f, sw, sh, tier);
            x -= sw + 3 * U;
        }
    }

    // A key cap: a ruled cell; this mode's own (tier 0) on a printed field with a brighter rule.
    static void cap_cell(Gfx& g, float x, float y, float w, float h, int tier) {
        const NVGcolor rule = tier == 0 ? hex(T.text2) : tier == 1 ? hex(T.rule) : hex(T.rule_faint);
        g.ruled_cell(x, y, w, h, Gfx::kEdgeAll, rule, tier == 0 ? hex(T.field) : hex(T.bg, 0));
    }

    // Fine turn: five close ticks, the middle one longer (a finer scale).
    static void fine_mark_panel(Gfx& g, float x, float cy, NVGcolor c) {
        NVGcontext* vg = g.vg;
        nvgBeginPath(vg);
        for (int i = 0; i < 5; ++i) {
            const float h = i == 2 ? 12.f : 6.f;
            nvgRect(vg, Gfx::snap(x + float(i) * 3), Gfx::snap(cy - h * .5f), T.rule_w, h);
        }
        nvgFillColor(vg, c);
        nvgFill(vg);
    }

    void draw_keys_panel(Frame& f) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Geo G = geo();
        const float kw = G.kw, ch = G.cap_h, U = T.grid_unit;
        for (int i = 0; i < n_; ++i) {
            const float p = progress(f, i);
            if (p <= 0) continue;
            const Key& k = keys_[i];
            const ShiftLine& l = lines_[i];
            // Keys still cascading in rise by whole pixels; landed ones sit on the grid.
            const float y = k.y + Gfx::snap((1.f - T.overlay_key_ease(p)) * T.overlay_rise);
            const float hand = hand_k(f, i);
            nvgSave(vg);
            if (p < 1.f) nvgGlobalAlpha(vg, alpha_ * std::min(1.f, p * 2.f));
            cap_cell(g, k.x, y, kw, ch, l.group);
            g.reversed(k.x, y, kw, ch, hand);
            g.hand(k.x, y, kw, ch, hand);
            const NVGcolor ink = Gfx::rev_ink(tier_ink(l.group), hand);
            g.text_cap(k.x + U + 2, y + (ch - G.fs * T.cap_h) * .5f, kSansSemi, G.fs, NVG_ALIGN_LEFT, ink, l.control);
            if (l.fine) fine_mark_panel(g, k.x + kw - U - 13, y + ch * .5f, ink);
            else if (has_dots(l)) where_mark(vg, l, k.x + kw - U, y + ch * .5f, ink, Gfx::rev_ink(hex(T.faint), hand));
            // The function under the cap, in the tier's ink.
            nvgFontFaceId(vg, g.font[func_font()]);
            nvgFontSize(vg, G.fs);
            nvgTextLetterSpacing(vg, 0);
            nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
            nvgFillColor(vg, tier_ink(l.group));
            const float lh = G.fs * T.ov_line_h;
            for (int r = 0; r < k.rows; ++r)
                nvgText(vg, k.x + 1, y + ch + G.func_gap + float(r) * lh, k.row[r].start, k.row[r].end);
            nvgRestore(vg);
        }
    }

    Spring in_{0, T.sp_overlay};
    float alpha_ = 0;
    bool up_ = false, dirty_ = false;
    Modifier layer_ = Modifier::None, pending_ = Modifier::None;
    int dense_ = 0;   // the SHIFT map's density (geo())
    Mode mode_ = Mode::StepSeq;
    double since_ = 0, shown_t_ = 0;
    ShiftLine lines_[kMax];
    Key keys_[kMax];
    Tray trays_[kMaxTrays];
    bool hand_[kMax] = {};
    double hand_t_[kMax] = {};
    double press_t_[kMax] = {};
    uint32_t press_seq_ = 0;
    bool press_seen_ = false;
    char note_[96] = {};   // the modifier's own binding label (the longest in bindings.cpp: 66)
    int n_ = 0, ntrays_ = 0, max_rows_ = 1;
    float px_ = 0, py_ = 0, pw_ = 0, ph_ = 0;
};

// -------------------------------------------------------------------------------- start card

// After power-on (11-live-set-flow §2.1, §4 item 10): once the engine first answers and the
// transport is stopped, a float card over the lanes says the set is ready: the project, when it was
// saved, tempo and quantize, and what PLAY will start (hints.cpp start_card, from the views; each
// "how" line only when the control map has its bindings). It goes with the first PLAY, the first
// press anywhere on the panel (any change in the surface view), a touch on the screen, or after
// motion.start_card_s (longer when an autosave is on offer). A UI that comes back to a playing
// engine shows nothing: that is a set in progress, not a start. A thin line along the card's
// foot drains with the time left: the one moving thing on it says when it goes.
class StartCardOverlay : public Widget {
public:
    void update(Frame& f) override {
        App& app = f.act.app();
        const Model& m = f.m;
        // D7: an engine that restarted after a crash (the UI kept running, WAITING FOR ENGINE) waits
        // stopped for PLAY: the card again, as the restart card, until PLAY or a press.
        const bool restarted = m.engine && m.ev.seq_publish && m.ev.version >= 13 && m.ev.engine_restarted && !m.ev.playing;
        if (!m.engine || !m.ev.engine_restarted) restart_seen_ = false;
        if (restarted && !restart_seen_ && state_ != Shown && start_card(m.sv, m.ev, long(std::time(nullptr)), card_)) {
            state_ = Shown;
            restart_seen_ = true;
            t0_ = std::max(f.now, app.started() + kAfterSplash);
            sv0_ = quiet(m.sv);
            press0_ = m.sv.press_seq;
            touch0_ = app.touch_t();
            rise_started_ = false;
            app.set_start_card_seen();
        }
        if (state_ == Pending && m.engine && m.ev.seq_publish) {
            if (app.start_card_seen() || !start_card(m.sv, m.ev, long(std::time(nullptr)), card_)) {
                state_ = Done;
            } else {
                state_ = Shown;
                // Not under the splash: from the moment the screen has faded in.
                t0_ = std::max(f.now, app.started() + kAfterSplash);
                sv0_ = quiet(m.sv);
            }
            app.set_start_card_seen();
        }
        if (state_ == Shown && card_.restarted) {
            // The restart card has no timeout: it goes with PLAY (engine_restarted clears), a press
            // anywhere (press_seq), a Q-Link turn or a touch.
            bool turned = false;
            for (float s : m.sv.qlink_last_turn_s) turned |= s < 0.25f;
            if (!restarted || !start_card(m.sv, m.ev, long(std::time(nullptr)), card_) || m.sv.press_seq != press0_ ||
                app.touch_t() > touch0_ || turned)
                state_ = Done;
        } else if (state_ == Shown) {
            start_card(m.sv, m.ev, long(std::time(nullptr)), card_);   // live: a load or a tempo move shows
            const SurfaceView sv = quiet(m.sv);
            const double life = card_.recovery ? T.start_card_recover_s : T.start_card_s;
            bool turned = false;
            for (float s : m.sv.qlink_last_turn_s) turned |= s < 0.25f;
            if (m.ev.playing || app.touch_t() >= app.started() || std::memcmp(&sv, &sv0_, sizeof sv) || turned ||
                f.now - t0_ > life)
                state_ = Done;
        }
        const bool on = state_ == Shown && f.now >= t0_;
        if (on && !rise_started_) { rise_.snap(0); rise_.set(1); rise_started_ = true; }
        vis_.set(on ? 1.f : 0.f);
        if (vis_.step(f.dt)) f.keep_alive();
        if (rise_.step(f.dt)) f.keep_alive();
        if (state_ == Shown && !card_.restarted) f.keep_alive();   // the time line drains
    }

    void draw(Frame& f) override {
        const float k = std::clamp(vis_.x, 0.f, 1.f);
        if (k < 0.01f) return;
        if (panel_look()) { draw_panel(f, k); return; }
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const kern::ui::StartCard& c = card_;
        const float x = T.start_card_x, w = T.start_card_w;
        const float y = T.start_card_y + T.start_card_rise * (1.f - rise_.x);
        const bool rec = c.recovery_line[0] != 0;
        int lines = 0;
        for (const char* line : c.how) lines += line[0] != 0;
        const float lines_y = 262 + (rec ? 30.f : 0.f), h = lines_y + 22 * float(std::max(lines, 1) - 1) + 30;
        nvgSave(vg);
        nvgGlobalAlpha(vg, k);
        g.float_panel(x, y, w, h, T.r16);
        // Status: READY in green; an unclean end in amber (something waits: the autosave).
        const Col sc = rec ? T.queue : T.ok;
        g.glow_circle(x + 36, y + 34, T.project_dot_r + 1, T.glow8, hex(sc, 0.5f));
        g.circle(x + 36, y + 34, T.project_dot_r + 1, hex(sc));
        g.label(x + 48, y + 34.5f, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(sc),
                c.restarted ? c.restart_line : rec ? "RECOVERY ON OFFER" : "READY");
        // The project, large.
        const float ns = fit_size(g, kSansBold, T.fs_start_name, w - 64, c.project);
        g.text(x + 32, y + 78, kSansBold, ns, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text), c.project);
        // Saved, tempo, tracks, the song; the quantize in amber (it says when queued things land).
        {
            float tx = x + 32;
            const float ty = y + 116;
            const NVGcolor t2 = hex(T.text2), t3 = hex(T.text3);
            tx += g.text(tx, ty, kSans, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, t2, c.saved);
            tx += g.text(tx, ty, kSans, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, t3, "  \xC2\xB7  ");
            tx += g.text(tx, ty, kMono, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, t2, c.facts);
            if (m.ev.version >= 9) {
                tx += g.text(tx, ty, kSans, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, t3, "  \xC2\xB7  Q ");
                tx += g.text(tx, ty, kMonoBold, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.queue),
                             launch_quantize_name(m.ev.launch_quantize));
            }
            if (c.unsaved) {
                tx += g.text(tx, ty, kSans, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, t3, "  \xC2\xB7  ");
                g.label(tx, ty, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.queue), "UNSAVED EDITS");
            }
        }
        // What PLAY does: the PLAY key, the verb, the pattern in its own colour, the position.
        {
            const float bx = x + 24, by = y + 142, bw = w - 48, bh = 92, cy = by + bh / 2;
            g.recess(bx, by, bw, bh, T.r12);
            const float kx = bx + 20, kw = 72, kh = 40;
            g.glow_rect(kx, cy - kh / 2, kw, kh, T.r10, T.glow14, hex(T.play, 0.18f));
            g.rrect(kx, cy - kh / 2, kw, kh, T.r10, hex(T.play_bg));
            g.sheen(kx, cy - kh / 2, kw, kh, T.r10, T.sheen_float);
            g.label(kx + kw / 2, cy + .5f, T.fs12, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, hex(T.play), "PLAY");
            const float px = kx + kw + 22;
            g.text(px, cy - 18, kSans, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), c.verb);
            char pw[24];
            if (c.name[0]) std::snprintf(pw, sizeof pw, "%s %s", c.slot, c.name);
            else std::snprintf(pw, sizeof pw, "%s", c.slot);
            const NVGcolor pc = pattern_col(m, c.pattern);
            const float aw = g.measure(kMonoBold, T.fs28, "at 00.0");
            const float ps = fit_size(g, kSansBold, T.fs30, bx + bw - 24 - aw - px - 16, pw);
            const float pa = g.measure(kSansBold, ps, pw);
            g.glow_rect(px - 4, cy - 2, pa + 8, 28, T.r10, T.glow18, scale_alpha(pc, 0.14f));
            g.text(px, cy + 12, kSansBold, ps, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, pc, pw);
            char at[24];
            std::snprintf(at, sizeof at, "at %s", c.at);
            g.text(bx + bw - 24, cy + 2, kMonoBold, T.fs28, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.text), at);
        }
        // The other ways in, in the panel's words: the controls bright, what they do quieter.
        float ly = y + 262;
        const float last_y = y + lines_y + 22 * float(std::max(lines, 1) - 1);
        if (rec) {
            g.label(x + 32, ly, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.queue), c.recovery_line);
            ly += 30;
        }
        for (const char* line : c.how) {
            if (!line[0]) continue;
            // Split where the words start: "SHIFT + PLAY" | " from the top".
            int cut = 0;
            for (int i = 0; line[i]; ++i)
                if (line[i] >= 'a' && line[i] <= 'z') { cut = i; break; }
            while (cut > 0 && line[cut - 1] != ' ') --cut;
            const float adv = g.text(x + 32, ly, kSansBold, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text), line, line + cut);
            g.text(x + 32 + adv, ly, kSans, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text2), line + cut);
            ly += 22;
        }
        g.text(x + w - 32, last_y, kSans, T.fs11, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.text3), "goes with the first press");
        // Time left: drains along the foot of the card.
        const double life = c.recovery ? T.start_card_recover_s : T.start_card_s;
        const float left = state_ == Shown ? float(std::clamp(1.0 - (f.now - t0_) / life, 0.0, 1.0)) : 0.f;
        if (left > 0) {
            g.glow_rect(x + 16, y + h - 4, (w - 32) * left, 2, T.r1_5, T.glow6, hex(sc, 0.4f));
            g.rrect(x + 16, y + h - 4, (w - 32) * left, 2, T.r1_5, hex(sc, 0.8f));
        }
        nvgRestore(vg);
    }

    // The instrument panel: a ruled card on the ground (1 px rule frame). Status as a legend (READY
    // in ink; RECOVERY ON OFFER and ENGINE RESTARTED in amber: something waits), the project large,
    // the facts with the quantize in amber, then a ruled row: the PLAY key, what it starts (the
    // pattern's ID swatch, slot and name) and where; the other ways in below; a 2 px ink rule along
    // the foot drains with the time left (none on the restart card, which waits for PLAY).
    void draw_panel(Frame& f, float k) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const kern::ui::StartCard& c = card_;
        const float U = T.grid_unit, in = 2 * U;
        const float x = T.card_px, w = T.card_pw;
        const float y = Gfx::snap(T.card_py + T.start_card_rise * (1.f - rise_.x));
        const bool rec = c.recovery_line[0] != 0;
        int lines = 0;
        for (const char* line : c.how) lines += line[0] != 0;
        const float row_y = y + 15 * U, row_h = T.card_play_h, lines_y = row_y + row_h + in;
        const float h = lines_y - y + (rec ? 3 * U : 0.f) + 3 * U * float(lines) + U;
        nvgSave(vg);
        nvgGlobalAlpha(vg, k);
        g.rect(x, y, w, h, hex(T.bg));
        g.frame(x, y, w, h, T.rule_w, hex(T.rule));
        // Status: READY in ink; something waiting (the autosave on offer, PLAY after a restart) in amber.
        const bool wait = rec || c.restarted;
        const NVGcolor sc = hex(wait ? T.queue : T.text);
        g.label(x + in, y + in + T.fs16 * T.cap_h, T.fs16, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, sc,
                c.restarted ? c.restart_line : rec ? "RECOVERY ON OFFER" : "READY");
        if (!c.restarted) g.legend(x + w - in, y + in + 2, "GOES WITH THE FIRST PRESS", hex(T.text3), NVG_ALIGN_RIGHT);
        // The project, large.
        const float ns = fit_size(g, kSansBold, T.fs_start_name, w - 2 * in, c.project);
        g.text_cap(x + in, y + 5 * U, kSansBold, ns, NVG_ALIGN_LEFT, hex(T.text), c.project);
        // Saved, tempo, tracks, the song; the quantize in amber (it says when queued things land).
        {
            float tx = x + in;
            const float ty = y + 11 * U;
            const NVGcolor t2 = hex(T.text2), t3 = hex(T.text3);
            tx += g.text_cap(tx, ty, kSans, T.fs18, NVG_ALIGN_LEFT, t2, c.saved);
            tx += g.text_cap(tx, ty, kSans, T.fs18, NVG_ALIGN_LEFT, t3, "  \xC2\xB7  ");
            tx += g.text_cap(tx, ty, kSans, T.fs18, NVG_ALIGN_LEFT, t2, c.facts);
            if (m.ev.version >= 9) {
                tx += g.text_cap(tx, ty, kSans, T.fs18, NVG_ALIGN_LEFT, t3, "  \xC2\xB7  ");
                tx += g.text_cap(tx, ty, kSansSemi, T.fs18, NVG_ALIGN_LEFT, hex(T.queue), "Q ");
                tx += g.text_cap(tx, ty, kSansSemi, T.fs18, NVG_ALIGN_LEFT, hex(T.queue), launch_quantize_name(m.ev.launch_quantize));
            }
            if (c.unsaved) {
                tx += g.text_cap(tx, ty, kSans, T.fs18, NVG_ALIGN_LEFT, t3, "  \xC2\xB7  ");
                g.text_cap(tx, ty, kSansSemi, T.fs18, NVG_ALIGN_LEFT, hex(T.queue), "UNSAVED");
            }
        }
        // The PLAY row: the key (a ruled module with its legend and the triangle), what it starts,
        // the pattern in ink with its ID swatch, and where.
        g.hrule(x, row_y, w);
        g.hrule(x, row_y + row_h, w);
        const float kw = T.grid_module;
        g.vrule(x + kw, row_y, row_h);
        g.legend(x + in, row_y + in, "PLAY");
        {
            const float tw = 2 * U + 2, th = 3 * U, tx = x + in, ty = row_y + row_h - in - th;
            nvgBeginPath(vg);
            nvgMoveTo(vg, tx, ty);
            nvgLineTo(vg, tx + tw, ty + th * .5f);
            nvgLineTo(vg, tx, ty + th);
            nvgClosePath(vg);
            nvgFillColor(vg, hex(T.text));
            nvgFill(vg);
        }
        char verb[16];
        std::snprintf(verb, sizeof verb, "%s", c.verb);
        for (char* p = verb; *p; ++p) *p = char(*p >= 'a' && *p <= 'z' ? *p - 32 : *p);
        const float px = x + kw + in, vy = row_y + 5 * U;
        g.legend(px, row_y + in, verb);
        g.legend(x + w - in, row_y + in, "AT", hex(T.text3), NVG_ALIGN_RIGHT);
        const float big = T.fs_start_name, cap = big * T.cap_h;
        const float aw = g.measure(kMonoBold, big, c.at);
        g.text_cap(x + w - in, vy, kMonoBold, big, NVG_ALIGN_RIGHT, hex(T.text), c.at);
        const float sw = 2 * U;
        g.rect(px, vy + cap - sw, sw, sw, pattern_col(m, c.pattern));
        float nx = px + sw + U;
        nx += g.text_cap(nx, vy + cap - T.fs22 * T.cap_h, kSansSemi, T.fs22, NVG_ALIGN_LEFT, hex(T.text2), c.slot) + U;
        if (c.name[0]) {
            const float ps = fit_size(g, kSansBold, big, x + w - in - aw - 3 * U - nx, c.name);
            g.text_cap(nx, vy + cap - ps * T.cap_h, kSansBold, ps, NVG_ALIGN_LEFT, hex(T.text), c.name);
        }
        // The other ways in, in the panel's words: the controls in ink, what they do quieter.
        float ly = lines_y;
        if (rec) {
            g.legend(x + in, ly, c.recovery_line, hex(T.queue));
            ly += 3 * U;
        }
        for (const char* line : c.how) {
            if (!line[0]) continue;
            int cut = 0;   // where the words start: "SHIFT + PLAY" | " from the top"
            for (int i = 0; line[i]; ++i)
                if (line[i] >= 'a' && line[i] <= 'z') { cut = i; break; }
            while (cut > 0 && line[cut - 1] != ' ') --cut;
            const float adv = g.text(x + in, ly + T.fs16 * T.cap_h, kSansSemi, T.fs16, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                                     hex(T.text), line, line + cut);
            g.text_cap(x + in + adv, ly, kSans, T.fs16, NVG_ALIGN_LEFT, hex(T.text2), line + cut);
            ly += 3 * U;
        }
        // Time left: a 2 px ink rule along the foot, draining.
        const double life = c.recovery ? T.start_card_recover_s : T.start_card_s;
        const float left = state_ == Shown && !c.restarted ? float(std::clamp(1.0 - (f.now - t0_) / life, 0.0, 1.0)) : 0.f;
        if (left > 0) g.rect(x + 1, y + h - 1 - T.rule_heavy, Gfx::snap((w - 2) * left), T.rule_heavy, hex(T.text));
        nvgRestore(vg);
    }

private:
    enum State : uint8_t { Pending, Shown, Done };
    static constexpr double kAfterSplash = 0.9;   // app.cpp draw_splash: the screen is in by then
    // The surface view without what changes by itself (publish count, knob timers).
    static SurfaceView quiet(const SurfaceView& sv) {
        SurfaceView q = sv;
        q.seq_publish = 0;
        std::memset(q.qlink_last_turn_s, 0, sizeof q.qlink_last_turn_s);
        return q;
    }
    State state_ = Pending;
    kern::ui::StartCard card_{};
    double t0_ = 0, touch0_ = 0;
    uint32_t press0_ = 0;
    bool restart_seen_ = false;
    SurfaceView sv0_{};
    bool rise_started_ = false;
    Spring vis_{0, T.sp_ui};
    Spring rise_{0, T.sp_start_card};
};

}  // namespace

Widget* make_start_card(Widget& parent) { return parent.add<StartCardOverlay>(); }
Widget* make_callout(Widget& parent) { return parent.add<Callout>(); }

Widget* make_shift_overlay(Widget& parent) { return parent.add<ModOverlay>(); }

}  // namespace kern::ui
