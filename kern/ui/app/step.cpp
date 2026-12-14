// KERN UI: STEP. The selected track's 32 steps large, as two bars of sixteen on one slab: notes,
// velocity, probability, conditions, retrigs, micro-timing, locks; the held step's detail as a
// floating card, and one lock lane per locked parameter (03 §3 "lock lanes"), in Graphite & Light:
// empty steps are recessed, trigs lit in the track colour, the playhead a beam, a trig white-hot,
// the held step (the hand) lifted with a white ring.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "machines.hpp"
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/feedback_fx.hpp"
#include "ui/app/knobs.hpp"
#include "ui/app/routing.hpp"
#include "ui/app/step_pages.hpp"
#include "ui/app/theme.hpp"
#include "ui/app/touch.hpp"

namespace kern::ui {
namespace {

// A step's note for the grid and the big readout: the lowest note, "+n" when a chord holds n more (SQ16).
void step_note_text(char* out, std::size_t n, const EngineView& ev, int s) {
    note_name(out, n, ev.step_note64[s]);
    if (ev.version < 52) return;
    int extra = 0;
    for (int k = 0; k < kViewChordMax; ++k) extra += ev.step_chord64[s][k] > 0;
    const std::size_t len = std::strlen(out);
    if (extra && len + 3 < n) std::snprintf(out + len, n - len, "+%d", extra);
}

// Grid frame (tokens): the first cell column, the gaps, the slab height at rest.
const float& kGridX = T.grid_x;
const float &kGap = T.grid_gap, &kGroupGap = T.grid_group_gap;
constexpr float kRowTop = 28, kRowGap = 44, kRowBottom = 24;   // inside the grid slab
constexpr float kTallRest = 44;                                // the hint row left in tall mode

// A white diamond: the lock mark (cells, lanes, the card).
void diamond(NVGcontext* vg, float cx, float cy, float r, NVGcolor c) {
    nvgBeginPath(vg);
    nvgMoveTo(vg, cx, cy - r);
    nvgLineTo(vg, cx + r, cy);
    nvgLineTo(vg, cx, cy + r);
    nvgLineTo(vg, cx - r, cy);
    nvgClosePath(vg);
    nvgFillColor(vg, c);
    nvgFill(vg);
}

class StepPage : public Widget {
public:
    bool hittable() const override { return true; }

    void layout() override { relayout(); }

    void update(Frame& f) override {
        const Model& m = f.m;
        const int t = m.ev.selected_track;
        const TrackView& tv = m.ev.tracks[m.ev.selected_track];
        if (tv.last_trig_frame != last_trig_) { last_trig_ = tv.last_trig_frame; flash_step_ = tv.playing_step; }
        rec_flash_.update(m, f.now);
        const int hs = f.act.app().held_step();
        if (hs >= 0) held_step_ = hs;
        held_.set(hs >= 0 ? 1.f : 0.f);
        if (held_.step(f.dt)) f.keep_alive();
        // Held on the TRIG bank: the card spreads over the lanes, one tile above each Q-Link.
        const bool big = hs >= 0 && m.trig_detail() && knob_target(m.sv) == KnobTarget::Trig;
        grow_.set(big ? 1.f : 0.f);
        if (grow_.step(f.dt)) f.keep_alive();
        // Nothing held and no locks in the pattern: the room below goes to the steps (taller
        // velocity bars, readable from further away).
        const uint64_t lmask = tv.length >= 64 ? ~0ull : (1ull << tv.length) - 1ull;
        tall_.set(hs < 0 && !(m.locks(t) & m.trigs(t) & lmask) ? 1.f : 0.f);
        // The page shown (step_pages.hpp): the playhead's, a tapped one, LAUNCH 1 / 2's.
        const int ps = m.ev.playing && tv.playing_step != 255 ? int(tv.playing_step) : -1;
        const int page = pager_.update(t, std::clamp(int(tv.length), 1, kTrackSteps), ps, m.sv.step_page,
                                       f.act.app().held_mask(t) != 0, m.edit_pattern(t));
        if (page * kStepPageSteps != base_) {
            page_dir_ = page * kStepPageSteps > base_ ? 1.f : -1.f;
            base_ = page * kStepPageSteps;
            page_k_.snap(0.f);
            page_k_.set(1.f);
        }
        if (page_k_.step(f.dt)) f.keep_alive();
        if (tall_.step(f.dt)) f.keep_alive();
        relayout();
        if (m.ev.arp_last_note != arp_last_ || m.ev.arp_index != arp_idx_) {
            arp_last_ = m.ev.arp_last_note; arp_idx_ = m.ev.arp_index; arp_t_ = f.now;
        }
        if (f.now - arp_t_ < 0.3) f.keep_alive();
        if (sel_ != m.ev.selected_track) { sel_ = m.ev.selected_track; swap_.snap(0); swap_.set(1); }
        if (swap_.step(f.dt)) f.keep_alive();
    }

    void draw(Frame& f) override {
        if (panel_look()) { draw_panel(f); return; }
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const int t = m.ev.selected_track;
        const TrackView& tv = m.ev.tracks[t];
        const NVGcolor tc = track_col(tv.colour);
        const int len = std::clamp(int(tv.length), 1, kTrackSteps);

        draw_title(f, tv, tc, len);

        // The grid slab, the bar numbers in its gutter.
        g.slab(grid_.x, grid_.y, grid_.w, grid_.h, T.r14);
        const float lp = m.lane_pos(t);
        const int cur = lp >= 0 && on_page(int(lp)) ? int(lp) : -1;
        for (int r = 0; r < 2; ++r) {
            const float gx = grid_.x + (kGridX - grid_.x) / 2, ry = row_y(r) + ch_ / 2;
            g.label(gx, ry - 10, T.fs10, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, hex(T.faint), "BAR");
            g.textf(gx, ry + 8, kMonoBold, T.fs18, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
                    hex(cur >= 0 && ((cur / 16) & 1) == r ? T.text2 : T.text3), "%d", base_ / 16 + r + 1);
        }

        // Step numbers: beats brighter, the playhead's white.
        const int hs = held_.x > 0.01f ? held_step_ : -1;
        for (int s = base_; s < base_ + kStepPageSteps; ++s) {
            const bool hot = s == cur || s == hs;
            const NVGcolor c = hot ? hex(T.light) : s >= len ? hex(T.faint, 0.5f) : hex(s % 4 == 0 ? T.text3 : T.faint);
            g.textf(cell_x(s) + cw_ / 2, row_y(s / 16) - 12 - (s == hs ? 4 * held_.x : 0.f), kMonoBold, T.fs12,
                    NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, c, "%02d", s + 1);
        }
        draw_slots(f, len);

        // Trigs; retrig ticks and micro marks under each bar may run past the slab: clipped.
        const bool detail = m.ev.detail_flags & kDetailSteps;
        const bool tdet = m.trig_detail();
        const float flash = decay(m.trig_age(t), th::kTrigTau);
        if (flash > 0.01f) f.keep_alive();
        nvgSave(vg);
        nvgScissor(vg, grid_.x, grid_.y, grid_.w, grid_.h);
        for (int s = base_; s < end_of(len); ++s) {
            if (!(m.trigs(t) >> s & 1u) || (s == hs && held_.x > 0.01f)) continue;
            draw_trig(f, s, tc, detail, tdet, s == flash_step_ ? flash : 0.f, false);
        }
        // Live recording: the steps written in this pass marked red over the cell, the one just
        // written red-hot.
        if (rec_target(m, t)) {
            const float rk = rec_flash_.k(f.now);
            if (rk > 0.01f) f.keep_alive();
            for (int s = base_; s < end_of(len); ++s) {
                if (!(m.ev.rec_written64 >> s & 1u)) continue;
                float bx = cell_x(s), bw = cw_;   // on the trig's body (micro-timing), like its flash
                if (m.trigs(t) >> s & 1u) body(s, tdet ? m.ev.step_micro64[s] : 0, bx, bw);
                draw_rec_step(g, bx, row_y(s / 16), bw, ch_, T.r9, row_y(s / 16) - 5, s == m.ev.rec_last_step ? rk : 0.f);
            }
        }
        nvgRestore(vg);
        // Action receipts on the steps (feedback_fx.hpp): entered, removed, cleared, pasted with the
        // ghost of the source step; COPY's source step glows.
        {
            const Feedback& fx = f.act.app().fx();
            auto cell = [&](int s) { return Cell{cell_x(s), row_y(s / 16), cw_, ch_, T.r9}; };
            if (fx.copy_held(m.sv) == CopyKind::Step && m.sv.copy_source < len && on_page(m.sv.copy_source)) fx_source(g, cell(m.sv.copy_source));
            fx_track_receipts(g, fx, t, tc, Cell{grid_.x, grid_.y, grid_.w, grid_.h, T.r14}, cell, end_of(len), nullptr, base_);
        }

        // Playhead: a beam through the row it is in, between the cell centres.
        if (cur >= 0) {
            const int c16 = cur % 16;
            const float a = cell_x(cur) + cw_ / 2;
            const float b = c16 < 15 ? cell_x(cur + 1) + cw_ / 2 : a + cw_ + kGap;
            g.beam(a + (b - a) * (lp - float(cur)), row_y(cur / 16) - 6, ch_ + 12);
        }

        // Held step: lifted, ringed in white (the hand).
        if (on_page(hs) && hs < len) {
            const float k = std::clamp(held_.x, 0.f, 1.2f);
            const bool on = m.trigs(t) >> hs & 1u;
            float x = cell_x(hs), w = cw_;
            if (on) body(hs, tdet ? m.ev.step_micro64[hs] : 0, x, w);
            const float y = row_y(hs / 16), cx = x + w / 2, cy = y + ch_ / 2;
            const float sc = 1.f + 0.06f * k;
            nvgSave(vg);
            nvgTranslate(vg, cx, cy - 3 * k);
            nvgScale(vg, sc, sc);
            nvgTranslate(vg, -cx, -cy);
            g.shadow(x, y, w, ch_, T.r9, T.glow18, 10 * k, T.float_a * std::min(k, 1.f));
            g.glow_rect(x, y, w, ch_, T.r9, T.glow18, hex(T.light, 0.35f * std::min(k, 1.f)));
            if (on) draw_trig(f, hs, tc, detail, tdet, hs == flash_step_ ? flash : 0.f, true);
            else g.recess(x, y, w, ch_, T.r9);
            g.rrect_stroke(x - 1, y - 1, w + 2, ch_ + 2, T.r9, T.sw2, hex(T.light, std::min(k, 1.f)));
            nvgRestore(vg);
            if (!(tdet && m.ev.step_retrig64[hs] > 1))
                g.label(cx, y + ch_ + 15, T.fs10, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, hex(T.text, std::min(k, 1.f)), "HOLD");
        }

        // Below the grid: the lock lanes and the held-step card, or (tall) a hint.
        const float tk = std::clamp(tall_.x, 0.f, 1.f);
        if (tk < 0.99f) {
            nvgSave(vg);
            nvgGlobalAlpha(vg, 1.f - tk);
            nvgScissor(vg, 0, below_.y - 4, th::W, rect.b() - below_.y + 4);
            draw_lanes(f, tv, tc, len);
            draw_card(f, tv, tc, len);
            nvgRestore(vg);
        }
        if (tk > 0.01f) {
            nvgSave(vg);
            nvgGlobalAlpha(vg, tk);
            const float hy = rect.b() - 8 - kTallRest;
            g.recess(below_.x, hy, below_.w, kTallRest, T.r10);
            float x = below_.x + 20;
            x += g.label(x, hy + kTallRest / 2, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text2), "HOLD A STEP") + 16;
            g.text(x, hy + kTallRest / 2 + 1, kSansSemi, T.fs14, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3),
                   "pad or long press, turn a Q-Link to lock a parameter  \xC2\xB7  TRIG bank: condition, retrig, micro");
            nvgRestore(vg);
        }
    }

    // Short condition glyphs that fit a step cell (03 §3 conditions; views.hpp trig_cond_name).
    static const char* cond_glyph(int c) {
        switch (c) {
        case 1: return "F";
        case 2: return "!F";
        case 3: return "P";
        case 4: return "!P";
        case 5: return "1ST";
        case 6: return "!1";
        default: return trig_cond_name(c);
        }
    }

    // Track title: colour chip, big name, machine and counts; the pattern chip, the ARP row (or the
    // legend), the track bank on the right.
    void draw_title(Frame& f, const TrackView& tv, NVGcolor tc, int len) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const int t = m.ev.selected_track;
        const float y = rect.y, cy = y + 27;
        int trigs = 0, locks = 0;
        for (int s = 0; s < len; ++s) { trigs += m.trigs(t) >> s & 1u; locks += m.locks(t) >> s & 1u; }

        // Slides in a little when the selection changes.
        nvgSave(vg);
        nvgTranslate(vg, (1 - swap_.x) * -24, 0);
        nvgGlobalAlpha(vg, std::clamp(swap_.x, 0.f, 1.f));
        const float bx = T.pad;
        g.glow_rect(bx, y + 7, 5, 40, T.r3, T.glow10, scale_alpha(tc, 0.7f));
        g.rrect(bx, y + 7, 5, 40, T.r3, tc);
        g.text(bx + 16, y + 20, kSansBold, T.fs28, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text), tv.name);
        const float name_w = g.measure(kSansBold, T.fs28, tv.name);
        float sx = bx + 18;
        const float sy = y + 45;
        auto dot = [&] { sx += g.text(sx + 6, sy, kSansBold, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.faint), "\xC2\xB7") + 12; };
        auto num = [&](int v, const char* l) {
            char b[16];
            std::snprintf(b, sizeof b, "%d", v);
            sx += g.text(sx, sy, kMonoBold, T.fs12, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text2), b) + 4;
            sx += g.label(sx, sy, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), l);
        };
        sx += g.label(sx, sy, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), machine_label(tv.machine));
        dot(); num(len, "STEPS");
        dot(); num(trigs, "TRIGS");
        dot(); num(locks, locks == 1 ? "LOCK" : "LOCKS");
        nvgRestore(vg);

        // Pattern chip, tinted in the pattern's colour.
        float x = std::max(234.f, std::max(bx + 16 + name_w, sx) + 28);
        {
            const int ep = m.edit_pattern(t);   // CL2: the clip this track plays
            const NVGcolor pc = pattern_col(m, ep);
            char lab[4], slot[12];
            pattern_label(lab, sizeof lab, ep);
            std::snprintf(slot, sizeof slot, "%s%s", ep != m.ev.pattern ? "CLIP " : "", lab);   // off the playing row: say so
            const char* pn = m.pattern_name(ep);
            const float lw = g.measure(kSansSemi, T.fs10, slot) + T.fs10 * T.track_label * 2;
            const float w = 23 + lw + 8 + g.measure(kMonoBold, T.fs13, pn) + 14;
            g.rrect(x, cy - 15, w, 30, T.r9, scale_alpha(pc, 0.12f));
            g.rrect_stroke(x + 0.5f, cy - 14.5f, w - 1, 29, T.r9, T.sw1, scale_alpha(pc, 0.3f));
            g.rrect(x + 12, cy - 7, 3, 14, T.r1_5, pc);
            g.label(x + 23, cy, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, scale_alpha(pc, 0.75f), slot);
            g.text(x + 23 + lw + 8, cy + 1, kMonoBold, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, pc, pn);
            x += w + 24;
        }
        if (m.arp_on(t)) {
            const float fl = decay(float(f.now - arp_t_), T.pulse_arp);
            draw_arp_row(g, x, cy - 17, 34, m, tc, fl, 1.f);
        } else {
            // Legend of the cell marks.
            const NVGcolor lc = hex(T.text3), mc = hex(T.text2);
            diamond(vg, x + 4, cy, 4, mc);
            x += 14 + g.label(x + 14, cy, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, lc, "LOCK") + 20;
            dots(vg, x, cy - 6, 12, 12, 3, mc);
            x += 18 + g.label(x + 18, cy, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, lc, "PROB") + 20;
            x += g.text(x, cy + 1, kMonoBold, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, mc, "1:2") + 6;
            g.label(x, cy, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, lc, "COND");
        }

        // The bank: every track's colour, the selected one raised and ringed.
        const int n = std::clamp(int(m.ev.track_count), 1, 16);
        const float sw = n > 8 ? 8 : 10, sg = 4;
        float rx = rect.r() - T.pad;
        for (int i = n - 1; i >= 0; --i) {
            const bool sel = i == t;
            const float w = sel ? sw + 6 : sw, h = sel ? 22 : 16;
            rx -= w;
            const NVGcolor c = track_col(m.ev.tracks[i].colour);
            if (sel) {
                g.glow_rect(rx, cy - h / 2, w, h, T.r3, T.glow10, scale_alpha(c, 0.5f));
                g.rrect_stroke(rx - 2.5f, cy - h / 2 - 2.5f, w + 5, h + 5, T.r5, T.sw1_5, hex(T.light, 0.5f));
            }
            g.rrect(rx, cy - h / 2, w, h, T.r3, sel ? c : scale_alpha(c, 0.32f));
            rx -= sg;
        }
        rx -= 8;
        char tn[16];
        std::snprintf(tn, sizeof tn, "%d", t + 1);
        g.text(rx, cy + 1, kMonoBold, T.fs13, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.text), tn);
        rx -= g.measure(kMonoBold, T.fs13, tn) + 8;
        g.label(rx, cy, T.fs10, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.text3), "TRACK");
    }

    // A dotted outline: small squares every `step` px along a rect's edges, one path.
    static void dots(NVGcontext* vg, float x, float y, float w, float h, float step, NVGcolor c) {
        nvgBeginPath(vg);
        const float d = 2;
        const int nx = std::max(1, int((w - d) / step)), ny = std::max(1, int((h - d) / step));
        const float ex = (w - d) / float(nx), ey = (h - d) / float(ny);
        for (int i = 0; i <= nx; ++i) {
            nvgRect(vg, x + float(i) * ex, y, d, d);
            nvgRect(vg, x + float(i) * ex, y + h - d, d, d);
        }
        for (int i = 1; i < ny; ++i) {
            nvgRect(vg, x, y + float(i) * ey, d, d);
            nvgRect(vg, x + w - d, y + float(i) * ey, d, d);
        }
        nvgFillColor(vg, c);
        nvgFill(vg);
    }

    // Every slot recessed: batched per row (one path per fill: draw calls are the cost, DESIGN.md);
    // the vertical shading is the same for every cell of a row. Past the length: a faint outline.
    void draw_slots(Frame& f, int len) {
        NVGcontext* vg = f.vg;
        for (int r = 0; r < 2; ++r) {
            const float y = row_y(r);
            const int a = base_ + r * 16, b = std::min(len, a + 16);
            if (b > a) {
                for (int beat = 0; beat < 2; ++beat) {
                    nvgBeginPath(vg);
                    int n = 0;
                    for (int s = a; s < b; ++s)
                        if ((s % 4 == 0) == bool(beat)) { nvgRoundedRect(vg, cell_x(s), y, cw_, ch_, T.r9); ++n; }
                    if (!n) continue;
                    // The inner shadow at the top folded into the fill: one pass per kind and row.
                    const NVGcolor bg = hex(beat ? T.step_bg_1 : T.step_bg_0);
                    nvgFillPaint(vg, nvgLinearGradient(vg, 0, y, 0, y + 8, mix(bg, hex(T.shadow), T.recess_shade), bg));
                    nvgFill(vg);
                }
                nvgBeginPath(vg);
                for (int s = a; s < b; ++s) nvgRect(vg, cell_x(s) + T.r9, y + ch_ - 1, cw_ - 2 * T.r9, 1);
                nvgFillColor(vg, hex(T.light, 0.045f));
                nvgFill(vg);
            }
            if (b < a + 16) {
                nvgBeginPath(vg);
                for (int s = std::max(a, len); s < a + 16; ++s) nvgRoundedRect(vg, cell_x(s) + .5f, y + .5f, cw_ - 1, ch_ - 1, T.r9);
                nvgStrokeWidth(vg, T.sw1);
                nvgStrokeColor(vg, hex(T.line));
                nvgStroke(vg);
            }
        }
    }

    // One trig: the cell lit in the track colour (offset by the micro-timing, in true time), the
    // note name, condition and probability as chips, a lock as a white diamond, velocity filling
    // from the bottom, retrig hits as slits in the fill and as ticks under the bar in true time.
    // Probability under 100 %: a fainter body and a dotted edge. `flash`: the trig, white-hot.
    void draw_trig(Frame& f, int s, NVGcolor tc, bool detail, bool tdet, float flash, bool lifted) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const int t = m.ev.selected_track;
        const float x = cell_x(s), y = row_y(s / 16), cw = cw_, ch = ch_;
        const int micro = tdet ? m.ev.step_micro64[s] : 0;
        const float pitch = cw + kGap;
        float bx, bw;
        body(s, micro, bx, bw);
        const float mo = bx - x - (cw - bw) / 2;
        const bool prob = detail && m.ev.step_prob64[s] < 100;
        const float a = prob ? 0.62f : 1.f;
        const float k0 = std::clamp(flash, 0.f, 1.f), k = k0 * (2.f - k0);   // white-hot a little longer

        // Body: the track colour over the recess, a top highlight, a little light under it.
        g.glow_rect(bx, y, bw, ch, T.r9, T.glow8, scale_alpha(tc, T.lit_glow * a));
        nvgBeginPath(vg);
        nvgRoundedRect(vg, bx, y, bw, ch, T.r9);
        nvgFillPaint(vg, nvgLinearGradient(vg, 0, y, 0, y + ch, mix(hex(T.recess), tc, 0.34f * a), mix(hex(T.recess), tc, 0.2f * a)));
        nvgFill(vg);
        g.rect(bx + T.r9 * .6f, y + 1, bw - T.r9 * 1.2f, 1, scale_alpha(tc, 0.5f * a));
        if (k > 0.01f) g.hot(bx, y, bw, ch, T.r9, tc, k);

        // Velocity from the floor.
        const float vt = y + 52, vb = y + ch - 6, vx = bx + 6, vw = bw - 12;
        const float vh = std::max(2.f, (vb - vt) * float(m.velocity(t, s)) / 127.f);
        g.rrect(vx, vt, vw, vb - vt, T.r5, hex(T.ink, 0.3f * (1.f - 0.6f * k)));
        {
            // The fill lit like a cell (kit lit() without its light: the body already glows).
            const float la = prob ? 0.7f : 1.f;
            nvgBeginPath(vg);
            nvgRoundedRect(vg, vx, vb - vh, vw, vh, T.r5);
            nvgFillPaint(vg, nvgLinearGradient(vg, 0, vb - vh, 0, vb, scale_alpha(tc, 0.95f * la), scale_alpha(tc, 0.72f * la)));
            nvgFill(vg);
            if (vh > 3) g.rect(vx + T.r5 * .6f, vb - vh + 1, vw - T.r5 * 1.2f, 1, hex(T.light, T.lit_sheen * la));
        }
        if (k > 0.01f) g.rrect(vx, vb - vh, vw, vh, T.r5, hex(T.light, 0.85f * k));

        if (micro) {
            // The grid line the step belongs to, and where the trig really is.
            const float gc = x + cw / 2, tcx = bx + bw / 2;
            g.rect(std::min(gc, tcx), y + ch + 3, std::fabs(tcx - gc), 2, hex(T.light, 0.7f));
            g.circle(gc, y + ch + 4, 2.5f, hex(T.light, 0.7f));
        }
        if (tdet && m.ev.step_retrig64[s] > 1) {
            const int n = std::min(16, int(m.ev.step_retrig64[s]));
            const float sp = float(kRetrigTicks[std::min(int(m.ev.step_retrig_rate64[s]), kRetrigRates - 1)]) / 24.f * pitch;
            const int ramp = m.ev.step_retrig_ramp64[s];
            nvgBeginPath(vg);
            for (int h = 1; h < n; ++h) {
                const float hx = bx + float(h) * sp * bw / pitch;   // hits across the cell, as heard
                if (hx < bx + bw - 6) nvgRect(vg, hx - 1, vb - vh, 2, vh);
            }
            nvgFillColor(vg, hex(T.ink, 0.8f));
            nvgFill(vg);
            if (!lifted) {
                nvgBeginPath(vg);
                for (int h = 0; h < n; ++h) {
                    const float hx = x + cw / 2 + mo - pitch / 2 + float(h) * sp;
                    const float kk = n > 1 ? float(h) / float(n - 1) : 0.f;
                    const float hh = ramp == 1 ? 4 + 8 * kk : ramp == 2 ? 12 - 8 * kk : 9;
                    nvgRect(vg, hx, y + ch + 20 - hh, 3, hh);
                }
                nvgFillColor(vg, tc);
                nvgFill(vg);
            }
        }

        // Note, chips, lock.
        const NVGcolor ink = k > 0.5f ? hex(T.ink) : hex(T.text);
        if (detail) {
            char nn[12];
            step_note_text(nn, sizeof nn, m.ev, s);
            g.text(bx + 8, y + 16, kMonoBold, T.fs17, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, ink, nn);
        }
        float tx = bx + 7, ty = y + 32;
        auto chip = [&](const char* t, NVGcolor fg) {
            const float w = g.measure(kMonoBold, T.fs12, t) + 8;
            if (tx + w > bx + bw - 4 && tx > bx + 7) { tx = bx + 7; ty += 19; }
            g.rrect(tx, ty, w, 17, T.r4, hex(T.ink, k > 0.5f ? 0.18f : 0.45f));
            g.text(tx + w / 2, ty + 9, kMonoBold, T.fs12, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, fg, t);
            tx += w + 4;
        };
        if (tdet && m.ev.step_cond64[s]) chip(cond_glyph(m.ev.step_cond64[s]), k > 0.5f ? hex(T.ink) : hex(T.text));
        if (prob) {
            char pb[8];
            std::snprintf(pb, sizeof pb, "%d%%", m.ev.step_prob64[s]);
            chip(pb, k > 0.5f ? hex(T.ink) : brighten(tc, 0.2f));
        }
        if (m.locks(t) >> s & 1u) diamond(vg, bx + bw - 13, y + 16, 4.5f, k > 0.5f ? hex(T.ink) : hex(T.light));
        if (prob && !lifted) dots(vg, bx, y, bw, ch, 5, scale_alpha(tc, 0.95f));
    }

    // The lock lanes: one recessed lane per locked parameter, the stored value as a base line, each
    // lock a bar from it to the locked value (automation lanes); 32 columns of their own.
    void draw_lanes(Frame& f, const TrackView&, NVGcolor tc, int len) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const int t = m.ev.selected_track;
        const Rect r = lanes_;
        g.slab(r.x, r.y, r.w, r.h, T.r14);
        const float hy = r.y + 20;
        float lx = r.x + 20;
        lx += g.label(lx, hy, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "LOCK LANES");
        if (!(m.ev.detail_flags & kDetailSteps)) {
            g.text(r.x + 20, r.y + 56, kSansSemi, T.fs15, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3),
                   "Lock lanes appear when the engine publishes step detail");
            return;
        }
        // Distinct locked parameters, in parameter order. Fixed arrays: no allocation per frame.
        int cnt[kTrackParams] = {};
        for (int s = 0; s < len; ++s)
            for (int l = 0; l < kMaxLocks; ++l) {
                const int p = m.ev.lock_param64[s][l];
                if (p >= 0 && p < kTrackParams) ++cnt[p];
            }
        int ids[kTrackParams], n = 0;
        for (int p = 0; p < kTrackParams; ++p) if (cnt[p]) ids[n++] = p;
        char nb[16];
        std::snprintf(nb, sizeof nb, "%d", n);
        lx += g.text(lx + 8, hy, kSansBold, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.faint), "\xC2\xB7") + 16;
        g.text(lx, hy + 1, kMonoBold, T.fs12, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text2), nb);
        if (n == 0) {
            g.text(r.x + 20, r.y + 56, kSansSemi, T.fs15, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3),
                   "None in this pattern: hold a step and turn a Q-Link");
            return;
        }
        // Columns.
        const float x0 = r.x + 148, x1 = r.r() - 20;
        const float pp = (x1 - x0 - 7 * 7) / 32, pcw = pp - 2;
        auto px = [&](int s) { const int c = s - base_; return x0 + float(c) * pp + float(c / 4) * 7; };
        for (int s = base_; s < base_ + kStepPageSteps; s += 4)
            g.textf(px(s) + pcw / 2, hy, kMonoBold, T.fs12, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
                    hex(s % 16 == 0 ? T.text3 : T.faint), "%d", s + 1);
        const int shown = std::min(n, 5);
        const float top = r.y + 38, avail = r.b() - 12 - top;
        const float lh = std::min(T.step_lane_h, (avail - float(shown - 1) * 8) / float(shown));
        const int hs = held_.x > 0.5f ? held_step_ : -1;
        const float lp = m.lane_pos(m.ev.selected_track);
        const float flash = decay(m.trig_age(m.ev.selected_track), th::kTrigTau);
        for (int i = 0; i < shown; ++i) {
            const int p = ids[i];
            const float y = top + float(i) * (lh + 8);
            const bool focus = (m.sv.qlink_touched >> (p % 8) & 1u) && (p / 8) == (m.sv.qlink_bank & 3);
            // Name and count.
            const float ny = lh >= 56 ? y + lh / 2 - 9 : y + lh / 2;
            diamond(vg, r.x + 24, ny, 4, hex(focus ? T.light : T.text2));
            g.text_fit(r.x + 36, ny + 1, x0 - r.x - 52, kSansBold, T.fs15, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE,
                       hex(focus ? T.light : T.text), m.ev.params[p].name);
            if (lh >= 56) {
                char cb[16];
                std::snprintf(cb, sizeof cb, "%d", cnt[p]);
                const float w = g.text(r.x + 20, ny + 22, kMonoBold, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text2), cb);
                g.label(r.x + 24 + w, ny + 22, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), cnt[p] == 1 ? "LOCK" : "LOCKS");
            }
            // The lane.
            const float rx = x0 - 8, rw = x1 - x0 + 16;
            g.recess(rx, y, rw, lh, T.r10);
            if (focus) {
                g.glow_rect(rx, y, rw, lh, T.r10, T.glow10, hex(T.light, 0.12f));
                g.rrect_stroke(rx + .5f, y + .5f, rw - 1, lh - 1, T.r10, T.sw1, hex(T.light, 0.35f));
            }
            const float pad = std::min(14.f, lh * 0.16f);
            auto vy = [&](float v) { return y + pad + (1.f - std::clamp(v, 0.f, 1.f)) * (lh - 2 * pad); };
            const float by = vy(m.ev.params[p].base);
            // Column guides under the trigs; the held step's column lit.
            nvgBeginPath(vg);
            for (int s = base_; s < end_of(len); ++s)
                if (m.trigs(t) >> s & 1u) nvgRoundedRect(vg, px(s), y + 5, pcw, lh - 10, T.r3);
            nvgFillColor(vg, hex(T.light, 0.03f));
            nvgFill(vg);
            if (on_page(hs) && hs < len) {
                g.rrect(px(hs), y + 5, pcw, lh - 10, T.r3, hex(T.light, 0.07f));
                g.rrect_stroke(px(hs) + .5f, y + 5.5f, pcw - 1, lh - 11, T.r3, T.sw1, hex(T.light, 0.12f));
            }
            g.rect(rx + 6, by - .5f, rw - 12, 1, hex(T.light, 0.14f));
            // Bars from the base, caps at the value; trigs without a lock here: a dot on the base.
            nvgBeginPath(vg);
            int lock_at[kTrackSteps];
            for (int s = 0; s < kTrackSteps; ++s) lock_at[s] = -1;
            for (int s = base_; s < end_of(len); ++s)
                for (int l = 0; l < kMaxLocks; ++l)
                    if (m.ev.lock_param64[s][l] == p) lock_at[s] = l;
            for (int s = base_; s < end_of(len); ++s)
                if ((m.trigs(t) >> s & 1u) && lock_at[s] < 0) nvgRect(vg, px(s) + pcw / 2 - 1.5f, by - 1.5f, 3, 3);
            nvgFillColor(vg, scale_alpha(tc, 0.55f));
            nvgFill(vg);
            const float bw = std::min(12.f, pcw - 6);
            nvgBeginPath(vg);
            for (int s = base_; s < end_of(len); ++s) {
                if (lock_at[s] < 0 || s == hs) continue;
                const float v = vy(m.ev.lock_value64[s][lock_at[s]]);
                nvgRoundedRect(vg, px(s) + pcw / 2 - bw / 2, std::min(v, by), bw, std::max(2.f, std::fabs(v - by)), T.r2);
            }
            nvgFillColor(vg, scale_alpha(tc, 0.85f));
            nvgFill(vg);
            nvgBeginPath(vg);
            for (int s = base_; s < end_of(len); ++s) {
                if (lock_at[s] < 0 || s == hs) continue;
                nvgRect(vg, px(s) + pcw / 2 - bw / 2 - 3, vy(m.ev.lock_value64[s][lock_at[s]]) - 1, bw + 6, 2);
            }
            nvgFillColor(vg, hex(T.text));
            nvgFill(vg);
            // The trig that just played: its bar glows.
            if (flash > 0.01f && flash_step_ >= 0 && flash_step_ < len && lock_at[flash_step_] >= 0 && flash_step_ != hs) {
                const float v = vy(m.ev.lock_value64[flash_step_][lock_at[flash_step_]]);
                g.glow_rect(px(flash_step_) + pcw / 2 - bw / 2, std::min(v, by), bw, std::max(2.f, std::fabs(v - by)), T.r2,
                            T.glow10, scale_alpha(tc, 0.9f * flash));
            }
            // The held step's lock: white, with its value.
            if (on_page(hs) && hs < len && lock_at[hs] >= 0) {
                const float v = vy(m.ev.lock_value64[hs][lock_at[hs]]), bx = px(hs) + pcw / 2 - bw / 2;
                g.glow_rect(bx, std::min(v, by), bw, std::max(2.f, std::fabs(v - by)), T.r2, T.glow10, hex(T.light, 0.45f));
                g.rrect(bx, std::min(v, by), bw, std::max(2.f, std::fabs(v - by)), T.r2, hex(T.light, 0.9f));
                g.rect(bx - 3, v - 1, bw + 6, 2, hex(T.light));
                char vt[16];
                lock_text(m, p, m.ev.lock_value64[hs][lock_at[hs]], vt, sizeof vt);
                const bool above = v <= by;
                const float ty = std::clamp(above ? v - 10 : v + 11, y + 8, y + lh - 8);
                g.text(bx + bw + 8, ty, kMonoBold, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.light), vt);
            }
            if (lp >= 0) {
                const int c = std::clamp(int(lp), base_, base_ + kStepPageSteps - 1);
                const float a = px(c) + pcw / 2, b = c < base_ + kStepPageSteps - 1 ? px(c + 1) + pcw / 2 : a + pp;
                const float phx = a + (b - a) * (lp - float(c));
                g.rect(phx - .5f, y + 4, 1, lh - 8, hex(T.light, 0.55f));
            }
        }
        if (n > shown)
            g.textf(r.r() - 20, hy, kSansBold, T.fs13, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.text3), "+%d MORE", n - shown);
    }

    // A lock's value as text: the engine's own when it publishes the held step's (locked_here),
    // else the position 0..100.
    static void lock_text(const Model& m, int p, float v, char* out, std::size_t n) {
        if (m.ev.params[p].locked_here && m.ev.params[p].text[0]) std::snprintf(out, n, "%s", m.ev.params[p].text);
        else std::snprintf(out, n, "%d", int(std::lround(std::clamp(v, 0.f, 1.f) * 100.f)));
    }

    // The held step's card: a floating card beside the lanes (note, velocity, probability,
    // condition, micro, length, retrig, its locks). Held on the TRIG bank it spreads over the lanes:
    // one tile per field, each above the Q-Link that turns it. Nothing held: a quiet hint.
    void draw_card(Frame& f, const TrackView&, NVGcolor tc, int len) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const int t = m.ev.selected_track;
        const float hk = std::clamp(held_.x, 0.f, 1.f), gk = std::clamp(grow_.x, 0.f, 1.f);
        const bool held = held_step_ >= 0 && held_step_ < len;
        Rect c = card_;
        if (hk < 0.99f || !held) {
            // At rest: a slab with the hint.
            nvgSave(vg);
            nvgGlobalAlpha(vg, held ? 1.f - hk : 1.f);
            g.slab(c.x, c.y, c.w, c.h, T.r14);
            g.label(c.x + 20, c.y + 26, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text2), "HOLD A STEP");
            static const char* kHint[] = {"Pad or long press on a step,", "then turn a Q-Link to lock", "a parameter to it.", "",
                                          "TRIG bank: condition, retrig,", "micro-timing, probability."};
            for (int i = 0; i < 6; ++i)
                g.text(c.x + 20, c.y + 60 + float(i) * 22, kSansSemi, T.fs15, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), kHint[i]);
            nvgRestore(vg);
            if (!held || hk < 0.01f) return;
        }
        const int s = held_step_;
        const bool trig = m.trigs(t) >> s & 1u;
        // Spread: from beside the lanes to the width of the Q-Link strip (plus a margin).
        const Rect wide{T.pad - 8, below_.y, below_.w + 16, below_.h};
        c = {lerp(c.x, wide.x, gk), c.y, lerp(c.w, wide.w, gk), c.h};
        nvgSave(vg);
        nvgGlobalAlpha(vg, hk);
        g.float_panel(c.x, c.y + (1 - hk) * 10, c.w, c.h, T.r14);
        const float y0 = c.y + (1 - hk) * 10;
        g.rrect_stroke(c.x + .5f, y0 + .5f, c.w - 1, c.h - 1, T.r14, T.sw1, hex(T.light, 0.1f));
        // Header: the hand, the step, the trig.
        const float hy = y0 + 25;
        g.glow_circle(c.x + 24, hy, 4, T.glow6, hex(T.light, 0.6f));
        g.circle(c.x + 24, hy, 4, hex(T.light));
        float hx = c.x + 36;
        hx += g.label(hx, hy, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text2), "HELD STEP") + 10;
        char sb[16];
        std::snprintf(sb, sizeof sb, "%02d", s + 1);
        hx += g.text(hx, hy + 1, kMonoBold, T.fs15, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.light), sb) + 24;
        int nlocks = 0;
        for (int l = 0; l < kMaxLocks; ++l) nlocks += m.ev.lock_param64[s][l] >= 0;
        {
            const char* tt = trig ? "TRIG ON" : "NO TRIG";
            const float w = g.measure(kSansBold, T.fs11, tt) + T.fs11 * T.track_label * 7 + 18;
            const float tx = c.r() - 18 - w;
            if (trig) {
                g.rrect(tx, hy - 11, w, 22, T.r6, scale_alpha(tc, 0.14f));
                g.rrect_stroke(tx + .5f, hy - 10.5f, w - 1, 21, T.r6, T.sw1, scale_alpha(tc, 0.4f));
            } else {
                g.rrect(tx, hy - 11, w, 22, T.r6, hex(T.recess));
            }
            g.label(tx + w / 2, hy, T.fs11, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, trig ? tc : hex(T.text3), tt);
        }

        const bool detail = m.ev.detail_flags & kDetailSteps;
        if (gk > 0.05f && m.trig_detail()) {
            // Every trig setting large, one tile above each Q-Link (the TRIG bank's order); the field
            // a touched Q-Link turns is ringed white, fields that differ from a plain trig are lit.
            nvgSave(vg);
            nvgGlobalAlpha(vg, hk * gk);
            char lb[16];
            std::snprintf(lb, sizeof lb, "%d", nlocks);
            hx += g.text(hx, hy + 1, kMonoBold, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text2), lb) + 5;
            g.label(hx, hy, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), nlocks == 1 ? "LOCK" : "LOCKS");
            const int page = m.sv.trig_page & 1;
            const StepField* kShow = kTrigPage[page];
            const bool trig_knobs = knob_target(m.sv) == KnobTarget::Trig;
            const float pitch = (th::W - 2 * T.pad + 8) / 8, tw = pitch - 8;
            const float ty = y0 + 50, th_ = c.h - 50 - 14;
            for (int i = 0; i < 8; ++i) {
                FieldInfo fi = step_field(m, s, kShow[i]);
                if (kShow[i] == StepField::RetrigCount && m.ev.step_retrig64[s] > 1)
                    std::snprintf(fi.text, sizeof fi.text, "%dx%s", m.ev.step_retrig64[s],
                                  m.ev.step_retrig_ramp64[s] == 1 ? "\xE2\x86\x91" : m.ev.step_retrig_ramp64[s] == 2 ? "\xE2\x86\x93" : "");
                const float tx = T.pad + float(i) * pitch;
                const bool focus = (trig_knobs && ((m.sv.qlink_touched >> i & 1u) || m.sv.qlink_last_turn_s[i] < 0.6f)) ||
                                   drags_.holds(knob_drag(m, i));
                if (fi.set) {
                    g.rrect(tx, ty, tw, th_, T.r10, mix(hex(T.recess), tc, 0.22f));
                    g.rect(tx + T.r10, ty + 1, tw - 2 * T.r10, 1, scale_alpha(tc, 0.5f));
                } else {
                    g.recess(tx, ty, tw, th_, T.r10);
                }
                if (focus) {
                    g.glow_rect(tx, ty, tw, th_, T.r10, T.glow14, hex(T.light, 0.3f));
                    g.rrect_stroke(tx - 1, ty - 1, tw + 2, th_ + 2, T.r10, T.sw2, hex(T.light));
                }
                g.label(tx + 12, ty + 18, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(focus ? T.text : T.text3), fi.name);
                if (trig_knobs)
                    g.textf(tx + tw - 10, ty + 18, kMonoBold, T.fs11, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.faint), "Q%d", i + 1);
                g.text_fit(tx + 12, ty + th_ / 2 + 8, tw - 22, kMonoBold, T.fs32, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE,
                           focus ? hex(T.light) : fi.set ? brighten(tc, 0.35f) : hex(T.text), fi.text);
                // Value bar along the bottom.
                const float vb = std::clamp(fi.value, 0.f, 1.f), from = fi.bipolar ? 0.5f : 0.f;
                g.rrect(tx + 12, ty + th_ - 16, tw - 24, 4, T.r2, hex(T.ink));
                g.rrect(tx + 12 + (tw - 24) * std::min(from, vb), ty + th_ - 16, (tw - 24) * std::fabs(vb - from), 4, T.r2,
                        focus ? hex(T.light) : tc);
            }
            nvgRestore(vg);
        }
        if (gk < 0.95f) {
            nvgSave(vg);
            nvgGlobalAlpha(vg, hk * (1.f - gk));
            nvgScissor(vg, c.x, y0, c.w, c.h);
            // Note large; the fields in a grid beside it.
            const float lx = c.x + 20;
            char v[16];
            if (detail) {
                g.label(lx, y0 + 56, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "NOTE");
                step_note_text(v, sizeof v, m.ev, s);
            } else {
                g.label(lx, y0 + 56, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "VEL");
                std::snprintf(v, sizeof v, "%d", m.velocity(t, s));
            }
            g.text_fit(lx - 2, y0 + 94, 104, kMonoBold, T.fs52, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(trig ? T.light : T.text3), v);
            if (drags_.holds(note_target(m)))
                g.rrect_stroke(lx - 8, y0 + 44, 112, 74, T.r8, T.sw1_5, hex(T.light, T.touch_ring));
            struct Fld { const char* n; char t[16]; };
            Fld fl[6];
            int nf = 0;
            auto add = [&](const char* n, const char* t) { if (nf < 6) { fl[nf].n = n; std::snprintf(fl[nf].t, sizeof fl[nf].t, "%s", t); ++nf; } };
            if (detail) { std::snprintf(v, sizeof v, "%d", m.velocity(t, s)); add("VEL", v); }
            if (detail) { std::snprintf(v, sizeof v, "%d%%", m.ev.step_prob64[s]); add("PROB", v); }
            if (m.trig_detail()) {
                step_length_text(v, sizeof v, m.ev.step_length64[s]);
                add("LENGTH", v);
                add("COND", m.ev.step_cond64[s] ? trig_cond_name(m.ev.step_cond64[s]) : "NONE");
                std::snprintf(v, sizeof v, "%+d", m.ev.step_micro64[s]);
                add("MICRO", m.ev.step_micro64[s] ? v : "0");
                if (m.ev.step_retrig64[s] > 1) std::snprintf(v, sizeof v, "%dx", m.ev.step_retrig64[s]);
                else std::snprintf(v, sizeof v, "OFF");
                add("RETRIG", v);
            }
            const float gx0 = c.x + 128, gcw = (c.r() - 16 - gx0) / 3;
            StepField sf[6];
            compact_fields(m, sf);
            for (int i = 0; i < nf; ++i) {
                const float fx = gx0 + float(i % 3) * gcw, fy = y0 + 52 + float(i / 3) * 40;
                if (drags_.holds(field_drag(sf[i])))
                    g.rrect_stroke(fx - 8, fy - 14, gcw - 2, 40, T.r8, T.sw1_5, hex(T.light, T.touch_ring));
                g.label(fx, fy, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), fl[i].n);
                g.text_fit(fx, fy + 18, gcw - 6, kMonoBold, T.fs18, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text), fl[i].t);
            }
            // Its locks: name, the move from the stored value, the value.
            const float dy = y0 + 132;
            g.rect(lx, dy, c.w - 40, 1, hex(T.light, 0.06f));
            char lb[16];
            std::snprintf(lb, sizeof lb, "%d", nlocks);
            const float lw = g.label(lx, dy + 16, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "LOCKS");
            g.text(lx + lw + 6, dy + 17, kMonoBold, T.fs12, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text2), lb);
            if (!detail || nlocks == 0) {
                g.text(lx, dy + 46, kSansSemi, T.fs14, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3),
                       detail ? "Turn a Q-Link to lock it here" : "");
            } else {
                const int rows = std::max(1, int((c.b() - 10 - (dy + 30)) / 30));
                int row = 0, extra = 0;
                for (int l = 0; l < kMaxLocks; ++l) {
                    const int p = m.ev.lock_param64[s][l];
                    if (p < 0 || p >= kTrackParams) continue;
                    if (row >= rows) { ++extra; continue; }
                    const float ry = dy + 44 + float(row++) * 30;
                    const float val = std::clamp(m.ev.lock_value64[s][l], 0.f, 1.f), base = std::clamp(m.ev.params[p].base, 0.f, 1.f);
                    diamond(vg, lx + 4, ry, 4, hex(T.light));
                    g.text_fit(lx + 16, ry + 1, 86, kSansBold, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text), m.ev.params[p].name);
                    const float bx = c.x + 122, bw = c.w - 122 - 86;
                    g.rrect(bx, ry - 4, bw, 8, T.r4, hex(T.recess));
                    const float a = std::min(val, base) * bw, b = std::max(val, base) * bw;
                    g.rrect(bx + a, ry - 4, std::max(4.f, b - a), 8, T.r4, tc);
                    g.rrect(bx + base * bw - 1, ry - 7, 2, 14, T.r1_5, hex(T.text3));
                    g.circle(bx + val * bw, ry, 5, hex(T.light));
                    lock_text(m, p, val, v, sizeof v);
                    g.text_fit(c.r() - 20, ry + 1, 62, kMonoBold, T.fs18, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.light), v);
                }
                if (extra) g.textf(c.r() - 20, dy + 16, kSansBold, T.fs11, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.text3), "+%d MORE", extra);
            }
            nvgRestore(vg);
        }
        nvgRestore(vg);
    }

    // As on PERFORM: through the step's pad when one shows it (STEP SEQ, a pinned STEP page); in
    // NOTE mode the pads are keys, so the touch is Control::ScreenStep: the control map holds the
    // step as a G1 target (Q-Links lock it, a key sets its note) and a tap toggles it.
    // The held step's card: each value takes a vertical drag (touch.hpp): on the TRIG bank the tiles
    // are their Q-Links (Touch, Turn), else the fields change by NudgeStepField; a double tap resets
    // a field to a plain trig's value.
    bool press(Frame& f, Pointer& p) override {
        if (const int k = vary_key_at(f.m, p.x, p.y)) { vary_down_[p.id] = k; return true; }   // KEEP / REVERT (20)
        if (roll_key_at(p.x, p.y)) { roll_down_[p.id] = 1; return true; }   // ROLL: the note grid (SQ15)
        if (quant_key_at(p.x, p.y)) { roll_down_[p.id] = 2; return true; }   // QUANT: the sheet (SQ17b)
        bar_down_[p.id] = bar_at(p.x, p.y);
        if (bar_down_[p.id] >= 0) return true;
        const DragTarget ct = card_target(f.m, p.x, p.y);
        if (ct.kind != DragKind::None) { drags_.press(f, p, ct); return true; }
        if (!grid_.contains(p.x, p.y)) return false;
        const int i = p.id, s = step_at(p.x, p.y), t = f.m.ev.selected_track;
        pad_[i] = s >= 0 && s < f.m.ev.tracks[t].length ? step_pad(f.m.sv, t, t, s) : -1;
        if (pad_[i] >= 0) f.act.pad_down(pad_[i]);
        return true;
    }
    void drag(Frame& f, Pointer& p) override { drags_.drag(f, p); }
    void release(Frame& f, Pointer& p) override {
        if (const int k = vary_down_[p.id]; k > 0) {   // KEEP (a = 1) / REVERT (a = 0): Cmd::VaryEnd, as the jog push / UNDO
            vary_down_[p.id] = 0;
            if (!p.moved && vary_key_at(f.m, p.x, p.y) == k) f.act.cmd(Cmd::VaryEnd, 0, 0, 0, k == 1 ? 1 : 0);
            return;
        }
        if (const int k = roll_down_[p.id]) {
            roll_down_[p.id] = 0;
            if (!p.moved && k == 1 && roll_key_at(p.x, p.y)) f.act.app().set_roll_up(true);
            if (!p.moved && k == 2 && quant_key_at(p.x, p.y)) f.act.app().set_quant_up(!f.act.app().quant_up());
            return;
        }
        if (const int b = bar_down_[p.id]; b >= 0) {   // the page strip: that bar's page
            bar_down_[p.id] = -1;
            const int t = f.m.ev.selected_track;
            if (!p.moved && bar_at(p.x, p.y) == b) pager_.tap_bar(b, std::clamp(int(f.m.ev.tracks[t].length), 1, kTrackSteps));
            return;
        }
        if (drags_.target(p.id)) { drags_.release(f, p); return; }
        const int i = p.id;
        if (pad_[i] >= 0) { f.act.pad_up(pad_[i]); pad_[i] = -1; return; }
        if (screen_hold_) { f.act.release_step(); screen_hold_ = false; return; }
        if (p.moved || p.long_fired) return;
        const int s = step_at(p.x, p.y);
        const int t = f.m.ev.selected_track;
        if (s >= 0 && s < f.m.ev.tracks[t].length) f.act.cmd(Cmd::ToggleStep, t, s);
    }
    void long_press(Frame& f, Pointer& p) override {
        if (pad_[p.id] >= 0 || drags_.target(p.id) || bar_down_[p.id] >= 0 || vary_down_[p.id] > 0 || roll_down_[p.id]) return;
        const int s = step_at(p.x, p.y);
        const int t = f.m.ev.selected_track;
        if (s < 0 || s >= f.m.ev.tracks[t].length) return;
        f.act.hold_step(t, s);
        screen_hold_ = true;
    }

    // ============================================================================================
    // The instrument panel (look.panel; spikes/ui-look-2/panel/step.html). A title row on the
    // module (ID numeral and name, machine and counts | PATTERN | ARP with its keys | TRACK bank);
    // the two bars of sixteen as a ruled grid with the bar numeral in the gutter; under it the lock
    // lanes as stem plots on the same sixteen columns, each lane two rows (bar 1 over bar 2) like
    // the grid, so every stem sits under its step; and a band over the Q-Link strip: the
    // instruction plate, or the held step's eight TRIG fields, each over the Q-Link that turns it
    // on the TRIG bank (held on the TRIG bank the band grows over the lanes).

    // The held step's fields: the TRIG bank's page (page 0 off the TRIG bank) and whether the view
    // carries each one (note and probability with the step detail, the rest with the trig detail).
    static bool trig_knobs(const Model& m) { return m.trig_detail() && knob_target(m.sv) == KnobTarget::Trig; }
    static bool field_avail(const Model& m, StepField fld) {
        if (fld >= StepField::Count) return false;
        if (fld == StepField::Velocity) return true;
        if (fld == StepField::Note || fld == StepField::Prob) return m.ev.detail_flags & kDetailSteps;
        return m.trig_detail();
    }

    // Two short lines on what a TRIG field does (the grown band).
    static const char* const* field_doc(StepField fld) {
        static const char* const kDoc[][2] = {
            {"Pitch of the trig;", "a key sets it too"},   // Note
            {"How hard it plays", ""},                     // Velocity
            {"Gate length,", "in steps"},                  // Length
            {"Chance it plays", "on each pass"},           // Prob
            {"Early or late, in", "1/24 of a step"},       // Micro
            {"When it plays: 1:2,", "FILL, PRE, 1ST ..."}, // Cond
            {"Spacing of the", "retrig hits"},             // RetrigRate
            {"Hits in the step;", "OFF plays it once"},    // RetrigCount
            {"Hits rise or fall", "in level"},             // RetrigRamp
            {"Glide from the", "note before"},             // Slide
            {"Plays it louder", ""},                       // Accent
            {"", ""},
        };
        const int i = std::min(int(fld), int(StepField::Count));
        return kDoc[i];
    }

    void relayout_panel() {
        const float tk = std::clamp(tall_.x, 0.f, 1.f), gk = std::clamp(grow_.x, 0.f, 1.f);
        const float gy = rect.y + T.stp_title_h + T.stp_pages_h;
        lanes_top_ = gy + T.stp_grid_h;
        band_rest_ = rect.b() - T.stp_band_h;
        // Tall: the lanes' room goes to the cells, half to each row.
        const float extra = tk * std::max(0.f, band_rest_ - lanes_top_);
        cw_ = T.stp_col_w;
        ch_ = T.stp_cell_h + extra * .5f;
        pitch_ = T.stp_row_pitch + extra * .5f;
        grid_ = {rect.x, gy, rect.w, T.stp_grid_h + extra};
        band_top_ = lerp(band_rest_, lanes_top_, gk);
        below_ = {rect.x, lanes_top_, rect.w, band_rest_ - lanes_top_};
    }

    void draw_panel(Frame& f) {
        const Model& m = f.m;
        const int t = m.ev.selected_track;
        const TrackView& tv = m.ev.tracks[t];
        const NVGcolor tc = track_col(tv.colour);
        const int len = std::clamp(int(tv.length), 1, kTrackSteps);
        panel_title(f, tv, tc, len);
        panel_pages(f, tv, tc, len);
        // A new page slides in from its side (step_pages.hpp: the playhead's, a tapped one).
        const float pk = std::clamp(page_k_.x, 0.f, 1.f), dx = (1.f - pk) * page_dir_ * 3 * T.grid_unit;
        nvgSave(f.vg);
        nvgIntersectScissor(f.vg, rect.x, grid_.y, rect.w, band_rest_ - grid_.y);
        nvgTranslate(f.vg, std::round(dx), 0);
        panel_grid(f, tv, tc, len);
        const float tk = std::clamp(tall_.x, 0.f, 1.f);
        if (tk < 0.99f) {
            nvgSave(f.vg);
            nvgGlobalAlpha(f.vg, 1.f - tk);
            nvgIntersectScissor(f.vg, rect.x - dx, lanes_top_ + 1, rect.w, band_rest_ - lanes_top_ - 1);
            panel_lanes(f, tv, tc, len);
            nvgRestore(f.vg);
        }
        nvgRestore(f.vg);
        panel_band(f, tv, tc);
    }

    // ---- the page strip [title_h, + pages_h): the four bars of 64 steps, one cell over each group
    // of four columns. In each: its numeral and its sixteen steps as small marks (trig: the ID
    // colour; empty: a field; past the length: nothing; the playing step: ink). The page on the
    // grid (two bars) has an ink rule along its foot; shown by a tap or LAUNCH 1 / 2 rather than
    // following the playhead (pinned), crop marks round it. A tap on a bar shows its page.
    float bar_left(int b) const {
        if (b <= 0) return cell_x(0) - (T.stp_col_pitch - cw_) * .5f;
        if (b >= kStepBars) return cell_x(15) + cw_ + (T.stp_col_pitch - cw_) * .5f;
        return (cell_x(4 * b - 1) + cw_ + cell_x(4 * b)) * .5f;
    }
    float pages_y() const { return rect.y + T.stp_title_h; }
    // The ROLL and QUANT keys: the strip's first cell, left of the bars, the two stacked (ROLL on the
    // top half, QUANT under it: the QUANTIZE / HUMANIZE sheet, SQ17b). Each touch area is its half of
    // the cell's column (28 px) and the ruled key inside it.
    Rect key_cell(int k) const {   // 0 ROLL, 1 QUANT
        const float U = T.grid_unit, h = T.stp_pages_h * .5f;
        return {rect.x + U, pages_y() + float(k) * h + 4, bar_left(0) - rect.x - 2 * U, h - 8};
    }
    Rect roll_key() const { return key_cell(0); }
    Rect quant_key() const { return key_cell(1); }
    bool key_col_at(int k, float x, float y) const {
        if (!panel_look()) return false;
        const float h = T.stp_pages_h * .5f, y0 = pages_y() + float(k) * h;
        return x >= rect.x && x < bar_left(0) && y >= y0 && y < y0 + h;
    }
    bool roll_key_at(float x, float y) const { return key_col_at(0, x, y); }
    bool quant_key_at(float x, float y) const { return key_col_at(1, x, y); }
    int bar_at(float x, float y) const {
        if (!panel_look()) return -1;
        const float grow = std::max(0.f, (T.touch_min - T.stp_pages_h) * .5f);
        if (y < pages_y() - grow || y >= pages_y() + T.stp_pages_h + grow) return -1;
        for (int b = 0; b < kStepBars; ++b)
            if (x >= bar_left(b) && x < bar_left(b + 1)) return b;
        return -1;
    }
    void panel_pages(Frame& f, const TrackView& tv, NVGcolor tc, int len) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const int t = m.ev.selected_track;
        const float U = T.grid_unit, y0 = pages_y(), h = T.stp_pages_h;
        g.hrule(rect.x, y0 + h, rect.w);
        g.vrule(rect.x + T.stp_col_x - 2 * U, y0, h, hex(T.rule_faint));
        // ROLL (SQ15): the key that opens the note grid, where the strip's name used to stand.
        {
            const Rect k = roll_key();
            g.frame(k.x, k.y, k.w, k.h, T.rule_w, hex(T.text3));
            g.text_cap(k.cx(), k.cy() - T.fs12 * T.cap_h * .5f, kSansBold, T.fs12, NVG_ALIGN_CENTER, hex(T.text), "ROLL");
            const Rect q = quant_key();
            const bool qon = f.act.app().quant_up();
            g.frame(q.x, q.y, q.w, q.h, T.rule_w, hex(T.text3));
            if (qon) g.reversed(q.x + 1, q.y + 1, q.w - 1, q.h - 1);
            g.text_cap(q.cx(), q.cy() - T.fs12 * T.cap_h * .5f, kSansBold, T.fs12, NVG_ALIGN_CENTER, qon ? hex(T.ink) : hex(T.text), "QUANT");
        }
        const float lp = m.lane_pos(t);
        const int pcur = lp >= 0 ? std::clamp(int(lp), 0, len - 1) : -1;
        const uint64_t trigs = m.trigs(t);
        const int shown = base_ / kStepPageSteps;
        const float mh = 2 * U - 2, my = Gfx::snap(y0 + (h - mh) * .5f);
        // The marks: one path per fill (fields, beats, trigs), then the playing step.
        for (int kind = 0; kind < 3; ++kind) {
            nvgBeginPath(vg);
            for (int b = 0; b < kStepBars; ++b) {
                const float x0 = bar_left(b) + 5 * U, x1 = bar_left(b + 1) - 2 * U, mp = (x1 - x0) / 16.f;
                for (int i = 0; i < 16; ++i) {
                    const int st = b * 16 + i;
                    if (st >= len || st == pcur) continue;
                    const bool on = trigs >> st & 1u;
                    const int k = on ? 2 : (st % m.beat16() == 0 ? 1 : 0);
                    if (k != kind || (on && tv.mute)) continue;
                    nvgRect(vg, Gfx::snap(x0 + float(i) * mp), my, std::max(3.f, std::round(mp) - 3), mh);
                }
            }
            nvgFillColor(vg, kind == 2 ? tc : hex(kind ? T.field_beat : T.field));
            nvgFill(vg);
        }
        for (int b = 0; b < kStepBars; ++b) {
            const float xa = bar_left(b), xb = bar_left(b + 1);
            const float x0 = xa + 5 * U, mp = (xb - 2 * U - x0) / 16.f, mw = std::max(3.f, std::round(mp) - 3);
            if (b) g.vrule(Gfx::snap(xa), y0, h, hex(T.rule_faint));
            const bool in = b * 16 < len, on_page_b = b / 2 == shown;
            char nb[4] = {char('1' + b), 0, 0, 0};
            g.text_cap(xa + 2 * U, y0 + (h - T.fs20 * T.cap_h) * .5f, kSansSemi, T.fs20, NVG_ALIGN_LEFT,
                       !in ? hex(T.faint) : on_page_b ? hex(T.text) : hex(T.text3), nb);
            for (int i = 0; i < 16 && tv.mute; ++i) {   // a muted lane: the trigs hollow
                const int st = b * 16 + i;
                if (st < len && st != pcur && (trigs >> st & 1u)) g.frame(Gfx::snap(x0 + float(i) * mp), my, mw, mh, T.rule_w, hex(T.faint));
            }
            if (pcur >= b * 16 && pcur < b * 16 + 16) {
                const bool on = trigs >> pcur & 1u;
                g.rect(Gfx::snap(x0 + float(pcur - b * 16) * mp), my, mw, mh, on ? hex(T.invert) : hex(T.text3));
            }
        }
        // The page on the grid: an ink rule under its two bars; pinned: crop marks (the hand).
        const float sa = bar_left(2 * shown), sb = bar_left(2 * shown + 2);
        g.rect(Gfx::snap(sa + U), y0 + h - T.rule_heavy - 2, std::round(sb - sa - 2 * U), T.rule_heavy + 1, hex(T.light));
        if (pager_.pinned() && step_pages(len) > 1) g.hand(sa + 2, y0 + 2, sb - sa - 4, h - 4, 1.f);
    }

    // ---- MUTATE and GEN (20, EngineView v32): while a candidate plays in the pattern on screen, the
    // band's plate says what it is and how it ends: KEEP (the jog push: one undo step) and REVERT
    // (UNDO: the steps as they were) as keys the full band tall over Q-Links 7 and 8, the screen's
    // own way to end it. Undecided, so amber (the candidate, EVOLVE's next bar line), never the hand.
    static bool vary_plate(const Model& m) { return vary_plays(m.ev) && m.ev.vary_pattern == m.ev.pattern; }
    Rect vary_key(int k) const {   // 0 KEEP, 1 REVERT
        const float cw = rect.w / 8;
        return {rect.x + float(6 + k) * cw, band_rest_, cw, rect.b() - band_rest_};
    }
    // The key under (x, y): 1 KEEP, 2 REVERT, 0 none (the plate shows: nothing held, the panel look).
    int vary_key_at(const Model& m, float x, float y) const {
        if (!panel_look() || !vary_plate(m) || held_step_ >= 0) return 0;
        for (int k = 0; k < 2; ++k)
            if (vary_key(k).contains(x, y)) return k + 1;
        return 0;
    }
    void panel_vary_plate(Frame& f, float alpha) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const EngineView& ev = m.ev;
        const float U = T.grid_unit, x0 = rect.x, y0 = band_top_, cy = y0 + T.stp_band_head, cw = rect.w / 8;
        const float ly = y0 + (T.stp_band_head - T.fs_legend * T.cap_h) * .5f;
        const NVGcolor amb = hex(T.queue);
        const int kind = ev.vary_kind, draws = f.act.app().fx().vary_draws(ev);
        nvgSave(vg);
        nvgGlobalAlpha(vg, alpha);
        // Legend row: what it is and how many draws so far; what KEEP leaves behind.
        char lg[64];
        if (draws > 1) std::snprintf(lg, sizeof lg, "%s CANDIDATE \xC2\xB7 DRAW %d \xC2\xB7 NOT KEPT YET", vary_kind_word(kind), draws);
        else std::snprintf(lg, sizeof lg, "%s CANDIDATE \xC2\xB7 NOT KEPT YET", vary_kind_word(kind));
        g.legend(x0 + 2 * U, ly, lg, amb);
        g.legend(x0 + 6 * cw - 2 * U, ly, "KEEP: ONE UNDO STEP", hex(T.text3), NVG_ALIGN_RIGHT);
        for (int i = 1; i < 3; ++i) g.vrule(x0 + float(i) * 2 * cw, cy, rect.b() - cy, hex(T.rule_faint));
        const float l1 = cy + U + 2, l2 = l1 + T.fs_live * T.cap_h + U + 2;
        // 1-2: the candidate (amber, the stage floor) and its setting.
        {
            char title[40], sub[48];
            vary_title(ev, title, sizeof title);
            for (char* c = title; *c; ++c) *c = char(*c >= 'a' && *c <= 'z' ? *c - 32 : *c);
            g.text_fit(x0 + 2 * U, l1 + T.fs_live * T.cap_h, 2 * cw - 4 * U, kSansBold, T.fs_live, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                       amb, title);
            if (kind == 2) std::snprintf(sub, sizeof sub, "DENSITY %d %% \xC2\xB7 A %s PART", vary_amount(ev, 2), vary_role_word(ev.vary_role));
            else std::snprintf(sub, sizeof sub, "AMOUNT %d %%", vary_amount(ev, 1));
            g.text_cap(x0 + 2 * U, l2, kSans, T.fs15, NVG_ALIGN_LEFT, hex(T.text2), sub);
        }
        // 3-4: EVOLVE, its next bar line pending (amber), or off.
        {
            const float x = x0 + 2 * cw + 2 * U;
            if (const int b = vary_evolve_bar(ev)) {
                char e[32];
                std::snprintf(e, sizeof e, "EVOLVES AT BAR %d", b);
                g.text_fit(x, l1 + T.fs_live * T.cap_h, 2 * cw - 4 * U, kSansBold, T.fs_live, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, amb, e);
                std::snprintf(e, sizeof e, "EVERY %s, HALF THE AMOUNT", vary_evolve_word(ev.evolve));
                g.text_cap(x, l2, kSans, T.fs15, NVG_ALIGN_LEFT, hex(T.text2), e);
            } else {
                g.text_cap(x, l1 + 2, kSansSemi, T.fs18, NVG_ALIGN_LEFT, hex(T.text3), ev.evolve ? "EVOLVE WAITS FOR PLAY" : "EVOLVE OFF");
                g.text_cap(x, l2, kSans, T.fs15, NVG_ALIGN_LEFT, hex(T.text3), "HOLD MUTATE + TURN Q2");
            }
        }
        // 5-6: the pad again.
        {
            const float x = x0 + 4 * cw + 2 * U;
            g.text_cap(x, l1 + 2, kSansSemi, T.fs18, NVG_ALIGN_LEFT, hex(T.text2), "AGAIN: ANOTHER DRAW");
            g.text_cap(x, l2, kSans, T.fs15, NVG_ALIGN_LEFT, hex(T.text3), "FROM THE SAME STEPS");
        }
        // 7-8: KEEP and REVERT, the band tall; the panel's control on the key's foot.
        for (int k = 0; k < 2; ++k) {
            const Rect r = vary_key(k);
            g.rect(r.x, r.y, r.w, r.h, hex(T.bg));
            g.vrule(r.x, r.y, r.h);
            const bool down = vary_down_any(k + 1);
            if (down) g.reversed(r.x + 1, r.y + 1, r.w - 1, r.h - 1);
            const NVGcolor ink = Gfx::rev_ink(hex(T.text), down ? 1.f : 0.f), ink3 = Gfx::rev_ink(hex(T.text3), down ? 1.f : 0.f);
            g.text_cap(r.x + 2 * U, r.y + 2 * U, kSansBold, T.fs_live, NVG_ALIGN_LEFT, ink, k ? "REVERT" : "KEEP");
            g.legend(r.x + 2 * U, r.b() - 3 * U, k ? "UNDO \xC2\xB7 AS IT WAS" : "JOG PUSH \xC2\xB7 AS HEARD", ink3);
            if (down) g.hand(r.x + 1, r.y + 1, r.w - 2, r.h - 2, 1.f, -2.f, U, hex(T.ink));
        }
        nvgRestore(vg);
    }
    bool vary_down_any(int key) const {
        for (int v : vary_down_) if (v == key) return true;
        return false;
    }

    // DELETE asked once for this track (D2): it waits for the second press.
    static bool del_track_armed(const Model& m) {
        return m.sv.del_armed == 2 && m.sv.del_armed_index == m.ev.selected_track;
    }

    // ---- title row [y, y + title_h): cells on the module, rules between them.
    void panel_title(Frame& f, const TrackView& tv, NVGcolor tc, int len) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const int t = m.ev.selected_track;
        const float U = T.grid_unit, M = T.grid_module;
        const float y0 = rect.y, h = T.stp_title_h, x0 = rect.x;
        const float ly = y0 + 2 * U - 2;          // legend cap tops
        const float base = y0 + 5 * U + 4;        // value baselines (the name's too)
        const float xp = x0 + 4 * M, xa = x0 + 6 * M, xt = x0 + 11 * M;
        for (float x : {xp, xa, xt}) g.vrule(x, y0, h);
        g.hrule(x0, y0 + h, rect.w);
        for (float x : {xp, xa, xt}) g.reg_cross(x, y0 + h, U * .5f, hex(T.text3));

        // ID numeral in the track's ID colour (a vermilion block while DELETE waits on this track),
        // the name at 40.
        int trigs = 0, locks = 0;
        for (int s = 0; s < len; ++s) { trigs += m.trigs(t) >> s & 1u; locks += m.locks(t) >> s & 1u; }
        char id[8];
        std::snprintf(id, sizeof id, "%02d", t + 1);
        const float idy = base - T.fs40 * T.cap_h;
        if (del_track_armed(m)) {
            g.rect(x0 + U, idy - U * .5f, 3 * U, 2 * U + 4, hex(T.rec));
            g.text_cap(x0 + U * 2.5f, idy, kSansBold, T.fs14, NVG_ALIGN_CENTER, hex(T.ink), id);
        } else {
            g.text_cap(x0 + 2 * U, idy, kSansBold, T.fs14, NVG_ALIGN_LEFT, tc, id);
        }
        const float nx = x0 + 5 * U, mx = x0 + 19 * U;
        nvgSave(f.vg);
        nvgGlobalAlpha(f.vg, std::clamp(swap_.x, 0.f, 1.f));
        g.text_fit(nx, base, mx - nx - U, kSansBold, T.fs40, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, hex(T.text), tv.name);
        nvgRestore(f.vg);
        g.legend(mx, ly, machine_label(tv.machine));
        // SQ3: the project's step pool running low (EngineView.pool_free), quiet at the column's
        // right, as SOUND's chip: new steps are refused once it is full.
        if (m.pool_low()) {
            char pool[40];
            if (m.pool_full()) std::snprintf(pool, sizeof pool, "STEP MEMORY FULL");
            else std::snprintf(pool, sizeof pool, "%u STEPS LEFT", unsigned(m.ev.pool_free) * 16u);
            g.legend(xp - 2 * U, ly, pool, hex(T.warn), NVG_ALIGN_RIGHT);
        }
        // SQ4: the track's speed and play mode after its length when they are not 1X FWD.
        char shape[24] = "";
        if (m.speed(t) != kSpeedX1 || m.play_mode(t) != kPlayFwd)
            std::snprintf(shape, sizeof shape, " \xC2\xB7 %s%s%s", m.speed(t) != kSpeedX1 ? speed_name(m.speed(t)) : "",
                          m.speed(t) != kSpeedX1 && m.play_mode(t) != kPlayFwd ? " " : "",
                          m.play_mode(t) != kPlayFwd ? play_mode_name(m.play_mode(t)) : "");
        char counts[96];
        std::snprintf(counts, sizeof counts, "%d STEPS%s \xC2\xB7 %d TRIGS \xC2\xB7 %d %s", len, shape, trigs, locks, locks == 1 ? "LOCK" : "LOCKS");
        g.text_fit(mx, base, xp - mx - U, kSans, T.fs15, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, hex(T.text2), counts);

        // PATTERN: the slot and name after a swatch of its colour; a queued pattern in amber.
        {
            const float px = xp + 2 * U;
            g.legend(px, ly, "PATTERN");
            const int p = m.edit_pattern(t);   // CL2: the clip this track plays
            char pn[40], lab[4], slot[12];
            pattern_label(lab, sizeof lab, p);
            std::snprintf(slot, sizeof slot, "%s%s", p != m.ev.pattern ? "CLIP " : "", lab);
            if (m.pattern_named(p)) std::snprintf(pn, sizeof pn, "%s %s", slot, m.pattern_name(p));
            else std::snprintf(pn, sizeof pn, "%s", slot);
            g.rect(px, base - U - 6, U, U, pattern_col(m, p));
            g.text_fit(px + 2 * U, base, xa - px - 3 * U, kSansSemi, T.fs20, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, hex(T.text), pn);
            const int q = m.ev.queued_pattern;
            if (q != 255 && q != p) {
                char qn[8];
                pattern_label(lab, sizeof lab, q);
                std::snprintf(qn, sizeof qn, "\xE2\x86\x92 %s", lab);
                g.legend(xa - 2 * U, ly, qn, hex(T.queue), NVG_ALIGN_RIGHT);
            }
            if (m.sv.del_armed == 1 && m.sv.del_armed_index == p)
                g.frame(xp + 2, y0 + 2, xa - xp - 3, h - 3, T.rule_heavy, hex(T.rec));
        }

        // ARP: mode, rate, octaves, LATCH and the keys (the note just played in ink); OFF when off.
        // ARP held (its settings on the Q-Links): the cell is the hand.
        {
            const float ax = xa + 2 * U;
            g.legend(ax, ly, "ARP");
            if (m.arp_on(t)) {
                const EngineView& ev = m.ev;
                float x = ax;
                char oct[12];
                std::snprintf(oct, sizeof oct, "%d OCT", std::max(1, int(ev.arp_octaves)));
                for (const char* w : {arp_mode_name(ev.arp_mode), arp_rate_name(ev.arp_rate), static_cast<const char*>(oct)})
                    x += g.text(x, base, kSansSemi, T.fs20, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, hex(T.text), w) + U * 1.5f;
                if (ev.arp_latch) g.text(x, base, kSansSemi, T.fs15, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, hex(T.text2), "LATCH");
                const float kw = 14 * T.stp_key_w, kx = xt - 2 * U - kw;
                panel_keys(g, kx, y0 + 2 * U - 2, m, tc, decay(float(f.now - arp_t_), T.pulse_arp));
            } else {
                g.text(ax, base, kSansSemi, T.fs20, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, hex(T.faint), "OFF");
            }
            if (m.sv.arp_held) g.hand(xa + U, y0 + U, xt - xa - 2 * U, h - 2 * U, 1.f);
        }

        // TRACK: every track as a swatch, the selected one taller with an ink bar under it; the
        // tracks outside the bank on the track row printed at half strength.
        {
            const int n = std::clamp(int(m.ev.track_count), 1, 16), first = (t / 16) * 16;
            const float tx = xt + 2 * U;
            char tl[24];
            std::snprintf(tl, sizeof tl, "TRACK  %d / %d", t + 1, int(m.ev.track_count));
            g.legend(tx, ly, tl);
            const float sp = std::min(T.stp_swatch_pitch, (rect.r() - 2 * U - tx) / float(n)), sw = sp - U;
            const int bank = m.sv.track_bank;
            for (int i = 0; i < n && first + i < kMaxTracks; ++i) {
                const int ti = first + i;
                const bool sel = ti == t, in_bank = ti / 8 == bank;
                const float x = tx + float(i) * sp;
                const NVGcolor c = track_col(m.ev.tracks[ti].colour, in_bank || sel ? 1.f : 0.45f);
                const float sb = y0 + 6 * U + 4;   // the swatches' foot
                if (sel) {
                    g.rect(x, sb - 3 * U - 4, sw, 3 * U + 4, c);
                    g.rect(x - 2, sb + 3, sw + 4, T.rule_heavy + 1, hex(T.light));
                } else {
                    g.rect(x, sb - 2 * U - 6, sw, 2 * U + 6, c);
                }
            }
        }
    }

    // ARP keys, printed: two octaves of white keys ruled in ink3, black keys in ink2, the held
    // notes in the ID colour, the note the arp just played in ink (`flash`).
    void panel_keys(Gfx& g, float x, float y, const Model& m, NVGcolor tc, float flash) const {
        const EngineView& ev = m.ev;
        NVGcontext* vg = g.vg;
        const float W = T.stp_key_w, H = T.stp_key_h, bw = W - 3, bh = H * 0.62f;
        int lo = 127;
        for (int i = 0; i < ev.arp_held_count && i < 16; ++i) lo = std::min(lo, int(ev.arp_notes[i]));
        if (lo == 127) lo = 60;
        const int root = (lo / 12) * 12;
        auto held = [&](int n) {
            for (int i = 0; i < ev.arp_held_count && i < 16; ++i) if (ev.arp_notes[i] == n) return true;
            return false;
        };
        const int last = flash > 0.01f ? int(ev.arp_last_note) : -1;
        static constexpr int kWhite[7] = {0, 2, 4, 5, 7, 9, 11};
        static constexpr int kBlack[5] = {1, 3, 6, 8, 10};
        static constexpr int kAfter[5] = {1, 2, 4, 5, 6};   // the white key a black key sits before
        // White keys: held fills, then the ruling (one path), then the black keys over them.
        nvgBeginPath(vg);
        for (int o = 0; o < 2; ++o)
            for (int i = 0; i < 7; ++i)
                if (held(root + o * 12 + kWhite[i])) nvgRect(vg, Gfx::snap(x + float(o * 7 + i) * W), y, W, H);
        nvgFillColor(vg, tc);
        nvgFill(vg);
        nvgBeginPath(vg);
        const float x1 = Gfx::snap(x + 14 * W);
        nvgRect(vg, Gfx::snap(x), y, x1 - Gfx::snap(x) + 1, 1);
        nvgRect(vg, Gfx::snap(x), y + H - 1, x1 - Gfx::snap(x) + 1, 1);
        for (int i = 0; i <= 14; ++i) nvgRect(vg, Gfx::snap(x + float(i) * W), y, 1, H);
        nvgFillColor(vg, hex(T.text3));
        nvgFill(vg);
        for (int pass = 0; pass < 2; ++pass) {
            nvgBeginPath(vg);
            for (int o = 0; o < 2; ++o)
                for (int i = 0; i < 5; ++i) {
                    const float kx = Gfx::snap(x + float(o * 7 + kAfter[i]) * W - bw * .5f);
                    if (pass == 0) nvgRect(vg, kx - 1, y, bw + 2, bh + 1);
                    else if (!held(root + o * 12 + kBlack[i])) nvgRect(vg, kx, y, bw, bh);
                }
            nvgFillColor(vg, pass == 0 ? hex(T.bg) : hex(T.text2));
            nvgFill(vg);
        }
        for (int o = 0; o < 2; ++o)
            for (int i = 0; i < 5; ++i)
                if (held(root + o * 12 + kBlack[i])) g.rect(Gfx::snap(x + float(o * 7 + kAfter[i]) * W - bw * .5f), y, bw, bh, tc);
        if (last >= root && last < root + 24) {
            const int o = (last - root) / 12, n = (last - root) % 12;
            for (int i = 0; i < 7; ++i)
                if (kWhite[i] == n) g.rect(Gfx::snap(x + float(o * 7 + i) * W) + 1, y + bh + 1, W - 1, H - bh - 2, hex(T.light, flash));
            for (int i = 0; i < 5; ++i)
                if (kBlack[i] == n) g.rect(Gfx::snap(x + float(o * 7 + kAfter[i]) * W - bw * .5f), y, bw, bh, hex(T.light, flash));
        }
    }

    // Probability hatch: diagonal hairlines in c over x, y, w, h, layout.hatch.gap apart (a scissor
    // and one path; Gfx::hatch's 8 x 8 image tile rounds the period to 4 px).
    static void panel_hatch(Gfx& g, float x, float y, float w, float h, NVGcolor c) {
        NVGcontext* vg = g.vg;
        const float gap = std::max(3.f, T.hatch_gap), lw = T.sw1_5;
        nvgSave(vg);
        nvgIntersectScissor(vg, x, y, w, h);
        nvgBeginPath(vg);
        for (float d = -h; d < w; d += gap) {
            nvgMoveTo(vg, x + d, y + h);
            nvgLineTo(vg, x + d + h, y);
            nvgLineTo(vg, x + d + h + lw, y);
            nvgLineTo(vg, x + d + lw, y + h);
            nvgClosePath(vg);
        }
        nvgFillColor(vg, c);
        nvgFill(vg);
        nvgRestore(vg);
    }

    // ---- the step grid: numerals over the columns, fields, trigs, the playhead, the hand.
    void panel_grid(Frame& f, const TrackView& tv, NVGcolor tc, int len) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const int t = m.ev.selected_track;
        const float U = T.grid_unit;
        const float lp = m.lane_pos(t);
        const int cur = lp >= 0 && on_page(int(lp)) ? int(lp) : -1;
        const int hs = held_.x > 0.01f ? held_step_ : -1;
        const bool detail = m.ev.detail_flags & kDetailSteps, tdet = m.trig_detail();
        const float gb = grid_.b();

        // The gutter: BAR and its numeral; the row the playhead is in in ink.
        g.vrule(rect.x + T.stp_col_x - 2 * U, grid_.y, grid_.h, hex(T.rule_faint));
        for (int r = 0; r < 2; ++r) {
            const float ry = row_y(r);
            g.legend(rect.x + 2 * U, ry + 4, "BAR");
            char bn[4] = {char('1' + base_ / 16 + r), 0, 0, 0};
            const NVGcolor c = base_ + r * 16 >= len ? hex(T.faint) : hex(cur >= 0 && ((cur / 16) & 1) == r ? T.text : T.text3);
            g.text_cap(rect.x + 2 * U, ry + 3 * U - 2, kSansSemi, T.fs40, NVG_ALIGN_LEFT, c, bn);
        }
        g.hrule(rect.x, gb, rect.w);
        g.reg_cross(rect.x + T.stp_col_x - 2 * U, gb, U * .5f, hex(T.text3));

        // Step numerals: B612 fine print, the beats in ink2, the playhead's and the hand's in ink.
        for (int s = base_; s < base_ + kStepPageSteps; ++s) {
            const bool hot = s == cur || s == hs;
            const NVGcolor c = hot ? hex(T.text) : s >= len ? hex(T.faint, 0.5f) : hex(s % m.beat16() == 0 ? T.text2 : T.faint);
            char sn[12];
            std::snprintf(sn, sizeof sn, "%02d", s + 1);
            g.text_cap(cell_x(s) + cw_ * .5f, row_y(s / 16) - 2 * U - 2, hot ? kFineBold : kMono, T.fs11, NVG_ALIGN_CENTER, c, sn);
        }

        // Fields: one path per fill (off beat, on the beat); past the length a faint ruled outline,
        // the length stop a heavy ink3 rule after the last step.
        for (int beat = 0; beat < 2; ++beat) {
            nvgBeginPath(vg);
            for (int s = base_; s < end_of(len); ++s)
                if ((s % m.beat16() == 0) == bool(beat)) nvgRect(vg, cell_x(s), row_y(s / 16), cw_, ch_);
            nvgFillColor(vg, hex(beat ? T.field_beat : T.field));
            nvgFill(vg);
        }
        if (len < base_ + kStepPageSteps) {
            nvgBeginPath(vg);
            for (int s = std::max(len, base_); s < base_ + kStepPageSteps; ++s) {
                const float x = Gfx::snap(cell_x(s)), y = Gfx::snap(row_y(s / 16)), w = cw_, h = Gfx::snap(ch_);
                nvgRect(vg, x, y, w, 1); nvgRect(vg, x, y + h - 1, w, 1);
                nvgRect(vg, x, y + 1, 1, h - 2); nvgRect(vg, x + w - 1, y + 1, 1, h - 2);
            }
            nvgFillColor(vg, hex(T.rule_faint));
            nvgFill(vg);
            const int e = len - 1;
            g.rect(Gfx::snap(cell_x(e) + cw_ + (e % 4 == 3 ? T.stp_col_group : 0.f) + (T.stp_col_pitch - cw_) * .5f) - 1,
                   row_y(e / 16) - U, T.rule_heavy, ch_ + 2 * U, hex(T.text3));
        }

        // The playing step: an ink block (ink3 when it holds no trig), carets over and under it.
        if (cur >= 0 && cur < len) {
            const float x = cell_x(cur), y = row_y(cur / 16), cx = Gfx::snap(x + cw_ * .5f) - 1;
            const bool on = m.trigs(t) >> cur & 1u;
            g.rect(x, y, cw_, ch_, on ? hex(T.invert) : hex(T.text3));
            g.rect(cx, y - 6, 3, 4, hex(T.light));
            g.rect(cx, y + ch_ + 2, 3, 4, hex(T.light));
        }

        // Trigs.
        panel_trigs(f, tv, tc, detail, tdet, cur, len);

        // Lock-only steps (EngineView v25: a lock with no trig): the lock mark hollow on the empty
        // cell, where a trig's lock sits.
        if (const uint64_t lo = m.locks(t) & ~m.trigs(t)) {
            for (int s = base_; s < end_of(len); ++s)
                if (lo >> s & 1u)
                    g.frame(cell_x(s) + cw_ - U - 6, row_y(s / 16) + U + 2, 7, 7, T.rule_w, s == cur ? hex(T.ink) : hex(T.text2));
        }

        // Live recording: the steps written in this pass carry a vermilion rule along their top
        // edge; the one just written flashes vermilion.
        if (rec_target(m, t)) {
            const float rk = rec_flash_.k(f.now);
            if (rk > 0.01f) f.keep_alive();
            nvgBeginPath(vg);
            for (int s = base_; s < end_of(len); ++s)
                if (m.ev.rec_written64 >> s & 1u) nvgRect(vg, cell_x(s), row_y(s / 16), cw_, T.rule_heavy + 1);
            nvgFillColor(vg, hex(T.rec));
            nvgFill(vg);
            const int ls = m.ev.rec_last_step;
            if (rk > 0.01f && ls < len && on_page(ls)) {
                g.rect(cell_x(ls), row_y(ls / 16), cw_, ch_, hex(T.rec, 0.45f * rk));
                g.frame(cell_x(ls), row_y(ls / 16), cw_, ch_, T.rule_heavy, hex(T.rec, rk));
            }
        }

        // Receipts (feedback_fx.hpp): entered, removed, cleared, pasted with the ghost of the source;
        // COPY's source framed.
        {
            const Feedback& fx = f.act.app().fx();
            auto cell = [&](int s) { return Cell{cell_x(s), row_y(s / 16), cw_, ch_, 0.f}; };
            if (fx.copy_held(m.sv) == CopyKind::Step && m.sv.copy_source < len && on_page(m.sv.copy_source)) fx_source(g, cell(m.sv.copy_source));
            fx_track_receipts(g, fx, t, tc, Cell{rect.x + T.stp_col_x - U, grid_.y + U, rect.w - T.stp_col_x, grid_.h - 2 * U, 0.f},
                              cell, end_of(len), nullptr, base_);
        }

        // The held step: crop marks (the hand).
        if (on_page(hs)) g.hand(cell_x(hs), row_y(hs / 16), cw_, ch_, std::clamp(held_.x, 0.f, 1.f));

        // DELETE waits for a second press on this track: the grid framed in vermilion.
        if (del_track_armed(m)) g.frame(rect.x + 2, grid_.y + 2, rect.w - 4, grid_.h - 3, T.rule_heavy, hex(T.rec));
        // A MUTATE / GEN candidate on this track (20): undecided until KEEP or REVERT, the grid framed amber.
        else if (vary_on_track(m.ev, t)) g.pending(rect.x + 2, grid_.y + 2, rect.w - 4, grid_.h - 3);
    }

    // The trigs: the note name, a lock mark, the condition / probability; velocity as a flat level
    // in the ID colour from the floor of the cell (hatched under 100 %; split into the retrig hits,
    // their heights following the ramp); micro-timing as an engraved scale under the cell. On the
    // playing step the cell is reversed. Muted: the level hollow. Past the length: 32 %. The
    // common marks are batched into one path per fill (draw calls are the cost, DESIGN.md).
    void panel_trigs(Frame& f, const TrackView& tv, NVGcolor tc, bool detail, bool tdet, int cur, int len) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const int t = m.ev.selected_track;
        const float U = T.grid_unit;
        const float vh_max = T.stp_vel_h + (ch_ - T.stp_cell_h), ww = cw_ - U;
        enum Kind { kWell, kLevel, kLock, kRule, kTick, kNeedle, kKinds };
        auto pass = [&](Kind kind) {
            nvgBeginPath(vg);
            for (int s = base_; s < end_of(len); ++s) {
                if (!(m.trigs(t) >> s & 1u)) continue;
                const bool play = s == cur;
                const float x = cell_x(s), y = row_y(s / 16), wx = x + U * .5f, wb = y + ch_ - U * .5f;
                switch (kind) {
                case kWell: if (!play) nvgRect(vg, wx, wb - vh_max, ww, vh_max); break;
                case kLevel: {
                    if (play || tv.mute || (detail && m.ev.step_prob64[s] < 100)) break;   // drawn one by one
                    const float vh = std::max(2.f, std::round(vh_max * float(m.velocity(t, s)) / 127.f));
                    const int hits = tdet ? int(m.ev.step_retrig64[s]) : 0;
                    const int nb = hits > 1 ? std::min(hits, int((ww + 3) / 9)) : 1, ramp = tdet ? m.ev.step_retrig_ramp64[s] : 0;
                    const float gap = nb > 1 ? 3.f : 0.f, bw = (ww - gap * float(nb - 1)) / float(nb);
                    for (int k = 0; k < nb; ++k) {
                        const float kk = nb > 1 ? float(k + 1) / float(nb) : 1.f;
                        const float h = std::max(2.f, std::round(vh * (ramp == 1 ? kk : ramp == 2 ? 1.f - kk + 1.f / float(nb) : 1.f)));
                        const float bx = Gfx::snap(wx + float(k) * (bw + gap)), bx1 = Gfx::snap(wx + float(k) * (bw + gap) + bw);
                        nvgRect(vg, bx, wb - h, bx1 - bx, h);
                    }
                    break;
                }
                case kLock: if (!play && (m.locks(t) >> s & 1u)) nvgRect(vg, x + cw_ - U - 6, y + U + 2, 7, 7); break;
                default: {
                    const int micro = tdet ? m.ev.step_micro64[s] : 0;
                    if (!micro) break;
                    const float sy = Gfx::snap(y + ch_ + U + 2), sw = cw_ - U, sx = Gfx::snap(x + U * .5f), mid = Gfx::snap(sx + sw * .5f);
                    const float nx = Gfx::snap(mid + float(micro) / 24.f * sw * .5f);
                    if (kind == kRule) { nvgRect(vg, sx, sy, sw + 1, 1); nvgRect(vg, mid, sy - 3, 1, 7); }
                    else if (kind == kTick) { nvgRect(vg, sx, sy - 2, 1, 5); nvgRect(vg, Gfx::snap(sx + sw), sy - 2, 1, 5); }
                    else { nvgRect(vg, std::min(nx, mid), sy - 1, std::max(1.f, std::fabs(nx - mid)), 3); nvgRect(vg, nx - 1, sy - 5, 3, 10); }
                    break;
                }
                }
            }
            const NVGcolor c = kind == kWell ? hex(T.rule_faint) : kind == kLevel ? tc : kind == kLock ? hex(T.text)
                             : kind == kRule ? hex(T.text3) : kind == kTick ? hex(T.faint) : hex(T.light);
            nvgFillColor(vg, c);
            nvgFill(vg);
        };
        for (int k = 0; k < kKinds; ++k) pass(Kind(k));

        // One by one: the playing step's marks (reversed), hatched or hollow levels, the trigs past
        // the length (at 32 %), and the type.
        for (int s = base_; s < base_ + kStepPageSteps; ++s) {
            if (!(m.trigs(t) >> s & 1u)) continue;
            const bool play = s == cur && s < len, past = s >= len;
            const float x = cell_x(s), y = row_y(s / 16), wx = x + U * .5f, wb = y + ch_ - U * .5f;
            const bool prob = detail && m.ev.step_prob64[s] < 100;
            nvgSave(vg);
            if (past) nvgGlobalAlpha(vg, 0.32f);
            const NVGcolor ink = play ? hex(T.ink) : hex(T.text), ink2 = play ? hex(T.ink) : hex(T.text2);
            if (play || past) g.rect(wx, wb - vh_max, ww, vh_max, play ? mix(hex(T.invert), hex(T.bg), 0.14f) : hex(T.rule_faint));
            if (play || past || prob || tv.mute) {
                const float vh = std::max(2.f, std::round(vh_max * float(m.velocity(t, s)) / 127.f));
                const int hits = tdet ? int(m.ev.step_retrig64[s]) : 0;
                const int nb = hits > 1 ? std::min(hits, int((ww + 3) / 9)) : 1, ramp = tdet ? m.ev.step_retrig_ramp64[s] : 0;
                const float gap = nb > 1 ? 3.f : 0.f, bw = (ww - gap * float(nb - 1)) / float(nb);
                for (int k = 0; k < nb; ++k) {
                    const float kk = nb > 1 ? float(k + 1) / float(nb) : 1.f;
                    const float h = std::max(2.f, std::round(vh * (ramp == 1 ? kk : ramp == 2 ? 1.f - kk + 1.f / float(nb) : 1.f)));
                    const float bx = Gfx::snap(wx + float(k) * (bw + gap)), bx1 = Gfx::snap(wx + float(k) * (bw + gap) + bw);
                    if (tv.mute) g.frame(bx, wb - h, bx1 - bx, h, T.rule_w, tc);
                    else if (prob) { panel_hatch(g, bx, wb - h, bx1 - bx, h, tc); g.frame(bx, wb - h, bx1 - bx, h, T.rule_w, tc); }
                    else if (play || past) g.rect(bx, wb - h, bx1 - bx, h, tc);
                }
            }
            if ((play || past) && (m.locks(t) >> s & 1u)) g.rect(x + cw_ - U - 6, y + U + 2, 7, 7, ink);
            if (detail) {
                char nn[12];
                step_note_text(nn, sizeof nn, m.ev, s);
                g.text_cap(x + U, y + U + 2, kSansSemi, T.fs22, NVG_ALIGN_LEFT, tv.mute ? hex(T.text3) : ink, nn);
            }
            char tag[24] = {};
            if (tdet && m.ev.step_cond64[s]) std::snprintf(tag, sizeof tag, "%s", cond_glyph(m.ev.step_cond64[s]));
            if (prob) {
                const std::size_t n = std::strlen(tag);
                std::snprintf(tag + n, sizeof tag - n, "%s%d%%", n ? " " : "", m.ev.step_prob64[s]);
            }
            if (tag[0]) g.text_cap(x + U, y + 4 * U + 4, kSansBold, fit_size(g, kSansBold, T.fs13, cw_ - 2 * U + 4, tag),
                                   NVG_ALIGN_LEFT, ink2, tag);
            nvgRestore(vg);
        }
    }

    // ---- lock lanes: one per locked parameter, the stored value as a base level, each lock a stem
    // from it to the locked value with a bar head (a stem plot). The lanes are ruled to the grid's
    // sixteen columns and, like the grid, each has two rows, bar 1 over bar 2: a stem sits under its
    // step. The playhead's column a hairline; the held step's column crop-marked, its stem in ink
    // with the value beside it. The marks of every lane go into one path per fill.
    void panel_lanes(Frame& f, const TrackView&, NVGcolor tc, int len) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const int t = m.ev.selected_track;
        const float U = T.grid_unit, x0 = rect.x, top = lanes_top_ + U * .5f;
        const float c0 = cell_x(0), c1 = cell_x(15) + cw_;
        const int hs = held_.x > 0.5f ? held_step_ : -1;
        if (!(m.ev.detail_flags & kDetailSteps)) {
            g.legend(x0 + 2 * U, top + U, "LOCK LANES");
            g.text_cap(c0, top + U, kSans, T.fs16, NVG_ALIGN_LEFT, hex(T.text3), "Lock lanes appear when the engine publishes step detail");
            return;
        }
        int cnt[kTrackParams] = {};
        for (int s = 0; s < len; ++s)
            for (int l = 0; l < kMaxLocks; ++l) {
                const int p = m.ev.lock_param64[s][l];
                if (p >= 0 && p < kTrackParams) ++cnt[p];
            }
        int ids[kTrackParams], n = 0;
        for (int p = 0; p < kTrackParams; ++p) if (cnt[p]) ids[n++] = p;
        if (n == 0) {
            g.legend(x0 + 2 * U, top + U, "LOCK LANES");
            char msg[64];
            if (hs >= 0) std::snprintf(msg, sizeof msg, "Turn a Q-Link: the value locks to step %02d", hs + 1);
            else std::snprintf(msg, sizeof msg, "None in this pattern: hold a step and turn a Q-Link");
            g.text_cap(c0, top + U, kSans, T.fs16, NVG_ALIGN_LEFT, hex(T.text3), msg);
            return;
        }
        const int shown = std::min(n, int(T.stp_lanes_shown));
        const float lh = std::floor(std::min(T.stp_lane_max, (band_rest_ - top) / float(shown)));
        const float rh = std::floor(lh * .5f), pad = 2;
        const float lp = m.lane_pos(m.ev.selected_track);
        const int cur = lp >= 0 && on_page(int(lp)) ? int(lp) : -1;
        // Which lock slot of step s holds lane i's parameter (-1 none).
        int8_t at[12][kTrackSteps];
        const int nl = std::min(shown, 12);
        for (int i = 0; i < nl; ++i)
            for (int s = base_; s < base_ + kStepPageSteps; ++s) {
                at[i][s] = -1;
                if (s < len)
                    for (int l = 0; l < kMaxLocks; ++l)
                        if (m.ev.lock_param64[s][l] == ids[i]) at[i][s] = int8_t(l);
            }
        auto row_top = [&](int i, int r) { return top + float(i) * lh + float(r) * rh + 1; };
        const float rhh = rh - 2;
        auto vy = [&](int i, int r, float v) { return Gfx::snap(row_top(i, r) + pad + (1.f - std::clamp(v, 0.f, 1.f)) * (rhh - 2 * pad)); };
        auto cxs = [&](int s) { return Gfx::snap(cell_x(s) + cw_ * .5f); };

        enum Kind { kField, kRule, kBase, kMark, kStem, kInk, kKinds };
        for (int k = 0; k < kKinds; ++k) {
            nvgBeginPath(vg);
            for (int i = 0; i < nl; ++i) {
                const int p = ids[i];
                const float y = top + float(i) * lh;
                if (k == kRule) {
                    if (i) nvgRect(vg, x0, Gfx::snap(y), rect.w, T.rule_w);
                    if (rhh >= 10) nvgRect(vg, c0, Gfx::snap(y + rh), c1 - c0, T.rule_w);
                    continue;
                }
                for (int r = 0; r < 2; ++r) {
                    const int a = base_ + r * 16, b = std::min(len, a + 16);
                    if (b <= a) continue;
                    const float ry = row_top(i, r), by = vy(i, r, m.ev.params[p].base);
                    switch (k) {
                    case kField: for (int s = a; s < b; ++s) nvgRect(vg, cell_x(s), ry, cw_, rhh); break;
                    case kBase: nvgRect(vg, c0, by, cell_x(b - 1) + cw_ - c0, T.rule_w); break;
                    case kMark:   // a tick on the base under each trig without a lock here; the playhead
                        for (int s = a; s < b; ++s)
                            if ((m.trigs(t) >> s & 1u) && at[i][s] < 0) nvgRect(vg, cxs(s) - 1, by - 2, 3, 5);
                        if (cur >= a && cur < b) nvgRect(vg, cxs(cur), ry, T.rule_w, rhh);
                        break;
                    default:      // stems with a bar head: ID colour, or ink at the playhead / the hand
                        for (int s = a; s < b; ++s) {
                            if (at[i][s] < 0 || (s == cur || s == hs) != (k == kInk)) continue;
                            const float v = vy(i, r, m.ev.lock_value64[s][at[i][s]]), cx = cxs(s);
                            nvgRect(vg, cx - 1, std::min(v, by), 3, std::max(1.f, std::fabs(by - v)));
                            nvgRect(vg, cx - U, v - 1, 2 * U + 1, 3);
                        }
                        if (k == kInk && hs >= a && hs < b) {   // the hand: crop marks round the column
                            const float hx0 = Gfx::snap(cell_x(hs)), hx1 = Gfx::snap(cell_x(hs) + cw_), y0 = Gfx::snap(ry),
                                        y1 = Gfx::snap(ry + rhh), t = T.rule_heavy, arm = U * .75f;
                            nvgRect(vg, hx0, y0, arm, t); nvgRect(vg, hx0, y0, t, arm);
                            nvgRect(vg, hx1 - arm, y0, arm, t); nvgRect(vg, hx1 - t, y0, t, arm);
                            nvgRect(vg, hx0, y1 - t, arm, t); nvgRect(vg, hx0, y1 - arm, t, arm);
                            nvgRect(vg, hx1 - arm, y1 - t, arm, t); nvgRect(vg, hx1 - t, y1 - arm, t, arm);
                        }
                        break;
                    }
                }
            }
            const NVGcolor c = k == kField ? hex(T.field) : k == kRule ? hex(T.rule_faint) : k == kBase ? hex(T.faint)
                             : k == kMark ? hex(T.text3) : k == kStem ? tc : hex(T.light);
            nvgFillColor(vg, c);
            nvgFill(vg);
        }

        // Type: name and count in the gutter (engaged: reversed), the bar beside each row, the held
        // step's locked value beside its stem.
        for (int i = 0; i < nl; ++i) {
            const int p = ids[i];
            const float y = top + float(i) * lh, gw = T.stp_col_x - 3 * U;
            const bool focus = (m.sv.qlink_touched >> (p % 8) & 1u) && (p / 8) == (m.sv.qlink_bank & 3);
            if (focus) g.reversed(x0 + U, y + 3, gw + 2 * U - 2, 2 * U + 4);
            g.text_fit(x0 + 2 * U, y + 3 + U * 2, gw, kSansSemi, T.fs16, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                       focus ? hex(T.ink) : hex(T.text), m.ev.params[p].name);
            const bool more = i == nl - 1 && n > nl;
            char cb[24];
            if (more) std::snprintf(cb, sizeof cb, "+%d MORE", n - nl);
            else std::snprintf(cb, sizeof cb, "%d %s", cnt[p], cnt[p] == 1 ? "LOCK" : "LOCKS");
            g.text_fit(x0 + 2 * U, y + 3 * U + 14, gw, kSans, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                       hex(more ? T.text2 : T.text3), cb);
            for (int r = 0; r < 2; ++r) {
                char bn[4] = {char('1' + base_ / 16 + r), 0, 0, 0};
                g.text_cap(c1 + 2 * U, row_top(i, r) + (rhh - T.fs11 * T.cap_h) * .5f, kMono, T.fs11, NVG_ALIGN_CENTER, hex(T.faint), bn);
            }
            if (on_page(hs) && hs < len && at[i][hs] >= 0) {
                const int r = (hs / 16) & 1;
                const float v = vy(i, r, m.ev.lock_value64[hs][at[i][hs]]), ry = row_top(i, r);
                char vt[16];
                lock_text(m, p, m.ev.lock_value64[hs][at[i][hs]], vt, sizeof vt);
                const float ty = std::clamp(v - T.fs13 * T.cap_h * .5f, ry + 1, ry + rhh - T.fs13 * T.cap_h - 1);
                g.text_cap(cell_x(hs) + cw_ + U, ty, kSansBold, T.fs13, NVG_ALIGN_LEFT, hex(T.text), vt);
            }
        }
    }

    // ---- the band over the Q-Link strip: the instruction plate, or the held step's fields.
    void panel_band(Frame& f, const TrackView&, NVGcolor tc) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const int t = m.ev.selected_track;
        const float U = T.grid_unit, x0 = rect.x, y0 = band_top_, cy = y0 + T.stp_band_head, ch = rect.b() - cy;
        const float cw = rect.w / 8;
        const float hk = std::clamp(held_.x, 0.f, 1.f), gk = std::clamp(grow_.x, 0.f, 1.f);
        const bool held = held_step_ >= 0 && held_step_ < kTrackSteps && hk > 0.01f;
        g.rect(x0, y0, rect.w, rect.b() - y0, hex(T.bg));
        g.hrule(x0, y0, rect.w);
        g.hrule(x0, cy, rect.w, hex(T.rule_faint));
        const float ly = y0 + (T.stp_band_head - T.fs_legend * T.cap_h) * .5f;

        // A MUTATE / GEN candidate plays (20): its plate, KEEP and REVERT in place of the instructions.
        if ((!held || hk < 0.99f) && vary_plate(m)) {
            panel_vary_plate(f, held ? 1.f - hk : 1.f);
            if (!held) return;
        } else
        // At rest: HOLD A STEP, three numbered lines and the key to the marks, two cells each.
        if (!held || hk < 0.99f) {
            nvgSave(vg);
            nvgGlobalAlpha(vg, held ? 1.f - hk : 1.f);
            g.legend(x0 + 2 * U, ly, "HOLD A STEP");
            g.legend(x0 + 6 * cw + 2 * U, ly, "KEY");
            for (int i = 1; i < 4; ++i) g.vrule(x0 + float(i) * 2 * cw, cy, ch, hex(T.rule_faint));
            static const char* kLines[3][2] = {{"Hold a pad, or press a step", ""},
                                               {"Turn a Q-Link: the value", "locks to that step"},
                                               {"TRIG bank: condition, retrig,", "micro-timing, probability"}};
            const float l1 = cy + U + 4, l2 = l1 + 3 * U + 2;
            for (int i = 0; i < 3; ++i) {
                const float x = x0 + float(i) * 2 * cw + 2 * U;
                char nb[4] = {char('1' + i), 0, 0, 0};
                g.text_cap(x, l1, kSansBold, T.fs18, NVG_ALIGN_LEFT, hex(T.text), nb);
                g.text_cap(x + 3 * U, l1, kSans, T.fs18, NVG_ALIGN_LEFT, hex(T.text2), kLines[i][0]);
                if (kLines[i][1][0]) g.text_cap(x + 3 * U, l2, kSans, T.fs18, NVG_ALIGN_LEFT, hex(T.text2), kLines[i][1]);
            }
            // Key: LOCK, RETRIG, PROB, MICRO.
            const float kx = x0 + 6 * cw + 2 * U, kx2 = kx + cw, k1 = cy + U + 2, k2 = k1 + 3 * U + 2;
            const NVGcolor lc = hex(T.text2);
            auto lab = [&](float x, float y, const char* s) { g.text_cap(x + 4 * U, y + 2, kSans, T.fs13, NVG_ALIGN_LEFT, lc, s); };
            g.rect(kx + 4, k1 + 3, 7, 7, hex(T.light));
            lab(kx, k1, "LOCK");
            g.rect(kx2, k1, 9, 14, tc);
            g.rect(kx2 + 12, k1, 9, 14, tc);
            lab(kx2, k1, "RETRIG");
            panel_hatch(g, kx, k2, 20, 14, tc);
            g.frame(kx, k2, 20, 14, T.rule_w, tc);
            lab(kx, k2, "PROB");
            g.rect(kx2, k2 + 7, 21, 1, hex(T.text3));
            g.rect(kx2 + 10, k2 + 4, 1, 7, hex(T.text3));
            g.rect(kx2 + 5, k2 + 2, 3, 10, hex(T.light));
            lab(kx2, k2, "MICRO");
            nvgRestore(vg);
            if (!held) return;
        }

        // Held: the step and what it is, then its eight TRIG fields, each over its Q-Link. The field
        // a touched or turning Q-Link (or a finger) is on is the hand: reversed, crop-marked.
        const int s = held_step_;
        const bool trig = m.trigs(t) >> s & 1u, tk = trig_knobs(m);
        int nlocks = 0;
        for (int l = 0; l < kMaxLocks; ++l) nlocks += m.ev.lock_param64[s][l] >= 0;
        nvgSave(vg);
        nvgGlobalAlpha(vg, hk);
        {
            float x = x0 + 2 * U;
            x += g.legend(x, ly, "HELD STEP") + U;
            char sb[16];
            std::snprintf(sb, sizeof sb, "%02d", s + 1);
            x += g.text_cap(x, ly - 2, kMonoBold, T.fs15, NVG_ALIGN_LEFT, hex(T.text), sb) + 2 * U;
            x += g.legend(x, ly, trig ? "TRIG" : "NO TRIG", trig ? hex(T.text2) : hex(T.text3)) + 2 * U;
            char lb[16];
            std::snprintf(lb, sizeof lb, "%d %s", nlocks, nlocks == 1 ? "LOCK" : "LOCKS");
            g.legend(x, ly, lb, hex(T.text2));
            const char* hint = tk ? (m.sv.trig_page & 1 ? "TRIG BANK PAGE 2 \xC2\xB7 THE Q-LINKS BELOW TURN THESE"
                                                         : "TRIG BANK \xC2\xB7 THE Q-LINKS BELOW TURN THESE")
                                  : "DRAG A FIELD \xC2\xB7 ON THE TRIG BANK THE Q-LINKS TURN THEM";
            g.legend(rect.r() - 2 * U, ly, hint, hex(T.text3), NVG_ALIGN_RIGHT);
        }
        const int page = tk ? (m.sv.trig_page & 1) : 0;
        const float vs = lerp(T.fs26, T.fs64, gk);
        for (int i = 0; i < 8; ++i) {
            const float x = x0 + float(i) * cw;
            if (i) g.vrule(x, cy, ch);
            const StepField fld = kTrigPage[page][i];
            const bool ok = field_avail(m, fld);
            const DragTarget dt = tk ? knob_drag(m, i) : ok ? field_drag(fld) : DragTarget{};
            const bool focus = ok && ((tk && ((m.sv.qlink_touched >> i & 1u) || m.sv.qlink_last_turn_s[i] < 0.6f)) ||
                                      (dt.kind != DragKind::None && drags_.holds(dt)));
            if (focus) g.reversed(x + 1, cy + 1, cw - 1, ch - 1);
            const NVGcolor ink = Gfx::rev_ink(hex(T.text), focus), ink2 = Gfx::rev_ink(hex(T.text2), focus),
                           ink3 = Gfx::rev_ink(hex(T.text3), focus);
            const float lx = x + 2 * U, rx = x + cw - 2 * U;
            if (tk) {
                char qn[4] = {'Q', char('1' + i), 0, 0};
                g.text_cap(rx, cy + U + 1, kMono, T.fs11, NVG_ALIGN_RIGHT, ink3, qn);
            }
            if (!ok) {
                g.legend(lx, cy + U, "\xE2\x80\x94", hex(T.faint));
                continue;
            }
            FieldInfo fi = step_field(m, s, fld);
            g.legend(lx, cy + U, fi.name, focus ? ink : hex(T.text3));
            char num[16], unit[16];
            value_unit(fi.text, num, sizeof num, unit, sizeof unit);
            if (!std::strcmp(unit, "T")) { std::snprintf(num, sizeof num, "%s", fi.text); unit[0] = 0; }   // 1/16T
            const bool strong = fi.set || fld == StepField::Note || fld == StepField::Velocity;
            const float vb = cy + lerp(2 * U + 4, 7 * U, gk) + vs * T.cap_h;
            const float vw = std::min(g.measure(kMonoBold, vs, num), rx - lx - (unit[0] ? 3 * U : 0));
            g.text_fit(lx, vb, rx - lx - (unit[0] ? 3 * U : 0), kMonoBold, vs, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                       strong ? ink : ink2, num);
            if (unit[0]) g.text(lx + vw + 3, vb, kSans, lerp(T.fs13, T.fs22, gk), NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink2, unit);
            Gfx::Scale sc;
            sc.value = fi.value;
            sc.bipolar = fi.bipolar;
            sc.ink = ink;
            sc.dim = ink3;
            const float sy = lerp(rect.b() - U, vb + 6 * U, gk);
            if (gk > 0.5f) sc.needle = T.scale_needle * 1.5f;
            g.scale(lx, sy, rx - lx, sc);
            // Grown (held on the TRIG bank): what the field does, under its scale.
            if (gk > 0.01f) {
                const char* const* d = field_doc(fld);
                for (int k = 0; k < 2 && d[k][0]; ++k)
                    g.text_cap(lx, sy + 4 * U + float(k) * (3 * U - 2), kSans, T.fs15, NVG_ALIGN_LEFT,
                               scale_alpha(focus ? ink2 : hex(T.text3), gk), d[k]);
            }
            if (focus) g.hand(x + 1, cy + 1, cw - 1, ch - 1, 1.f, -2.f, U, hex(T.ink));
        }
        nvgRestore(vg);
    }

private:
    // The compact card's six fields in drawing order (VEL, PROB with the step detail; LENGTH, COND,
    // MICRO, RETRIG with the trig detail). Returns how many.
    static int compact_fields(const Model& m, StepField out[6]) {
        int n = 0;
        if (m.ev.detail_flags & kDetailSteps) { out[n++] = StepField::Velocity; out[n++] = StepField::Prob; }
        if (m.trig_detail()) {
            out[n++] = StepField::Length; out[n++] = StepField::Cond;
            out[n++] = StepField::Micro; out[n++] = StepField::RetrigCount;
        }
        return n;
    }
    DragTarget note_target(const Model& m) const {
        return field_drag((m.ev.detail_flags & kDetailSteps) ? StepField::Note : StepField::Velocity);
    }
    // The value of the held step's card under (x, y), at rest (the card's resting place).
    DragTarget card_target(const Model& m, float x, float y) const {
        if (held_step_ < 0 || held_.x < 0.5f || !m.v6()) return {};
        if (panel_look()) {
            // The band's eight cells, each over its Q-Link: on the TRIG bank the Q-Link itself (Touch,
            // Turn), else the field (NudgeStepField).
            if (y < band_top_ + T.stp_band_head || y >= rect.b()) return {};
            const int i = std::clamp(int((x - rect.x) / (rect.w / 8)), 0, 7);
            if (trig_knobs(m)) return knob_drag(m, i);
            const StepField fld = kTrigPage[0][i];
            return field_avail(m, fld) ? field_drag(fld) : DragTarget{};
        }
        const float y0 = card_.y;
        if (grow_.x > 0.5f) {   // spread over the lanes: one tile per Q-Link
            if (!m.trig_detail() || knob_target(m.sv) != KnobTarget::Trig || !below_.contains(x, y) || y < y0 + 44) return {};
            const float pitch = (th::W - 2 * T.pad + 8) / 8;
            return knob_drag(m, std::clamp(int((x - T.pad + 4) / pitch), 0, 7));
        }
        if (grow_.x > 0.05f || !card_.contains(x, y)) return {};
        const Rect c = card_;
        if (x < c.x + 120 && y >= y0 + 40 && y < y0 + 124) return note_target(m);
        StepField sf[6];
        const int nf = compact_fields(m, sf);
        const float gx0 = c.x + 120, gcw = (c.r() - 16 - (c.x + 128)) / 3;
        if (x < gx0 || y < y0 + 36 || y >= y0 + 124) return {};
        const int col = std::clamp(int((x - gx0) / gcw), 0, 2), row = y < y0 + 80 ? 0 : 1;
        const int i = row * 3 + col;
        return i < nf ? field_drag(sf[i]) : DragTarget{};
    }

    // Frame of the page: the grid grows into the room below when nothing needs it (tall).
    void relayout() {
        if (panel_look()) { relayout_panel(); return; }
        const float tk = std::clamp(tall_.x, 0.f, 1.f);
        const float rest_below = rect.b() - 8 - (rect.y + 60 + T.step_grid_h + 12);
        const float gh = T.step_grid_h + tk * std::max(0.f, rest_below - kTallRest);
        grid_ = {T.pad, rect.y + 60, rect.w - 2 * T.pad, gh};
        ch_ = (gh - kRowTop - kRowGap - kRowBottom) / 2;
        cw_ = (grid_.r() - 14 - kGridX - kGroupGap * 3 - kGap * 12) / 16.f;
        const float by = rect.y + 60 + T.step_grid_h + 12;
        below_ = {T.pad, by, rect.w - 2 * T.pad, rect.b() - 8 - by};
        card_ = {below_.r() - T.step_card_w, by, T.step_card_w, below_.h};
        lanes_ = {below_.x, by, below_.w - T.step_card_w - 12, below_.h};
    }
    // A trig's body: offset from its slot by the micro-timing, in true time (24 ticks per step).
    void body(int s, int micro, float& bx, float& bw) const {
        bw = micro ? cw_ - 6 : cw_;
        bx = cell_x(s) + (cw_ - bw) / 2 + float(micro) / 24.f * (cw_ + kGap);
    }
    // Row r of the page (a step's row is (s / 16) & 1: the page holds two bars).
    float row_y(int r) const {
        r &= 1;
        if (panel_look()) return grid_.y + T.stp_row_top + float(r) * pitch_;
        return grid_.y + kRowTop + float(r) * (ch_ + kRowGap);
    }
    // The page shown (step_pages.hpp): its first step, its end for a track `len` long, a step on it.
    int end_of(int len) const { return std::min(len, base_ + kStepPageSteps); }
    bool on_page(int s) const { return s >= base_ && s < base_ + kStepPageSteps; }
    float cell_x(int s) const {
        const int c = s % 16;
        if (panel_look()) return rect.x + T.stp_col_x + float(c) * T.stp_col_pitch + float(c / 4) * T.stp_col_group;
        return kGridX + float(c) * (cw_ + kGap) + float(c / 4) * (kGroupGap - kGap);
    }
    int step_at(float x, float y) const {
        if (panel_look()) {
            // The whole ruled column is the target: from the middle of the gap on the left to the
            // middle of the gap on the right; the rows split half way between them.
            const int r = y < row_y(1) - (pitch_ - ch_) * .5f ? 0 : 1;
            const float g = T.stp_col_pitch - cw_;
            for (int c = 0; c < 16; ++c) {
                const float lo = c ? (cell_x(c - 1) + cw_ + cell_x(c)) * .5f : cell_x(0) - g * .5f;
                const float hi = c < 15 ? (cell_x(c) + cw_ + cell_x(c + 1)) * .5f : cell_x(15) + cw_ + g * .5f;
                if (x >= lo && x < hi) return base_ + r * 16 + c;
            }
            return -1;
        }
        const int r = y < row_y(1) - kRowGap / 2 ? 0 : 1;
        for (int c = 0; c < 16; ++c) {
            const float cx = cell_x(c);
            const float lo = cx - (c % 4 == 0 && c ? kGroupGap : kGap) * .5f, hi = cx + cw_ + (c % 4 == 3 ? kGroupGap : kGap) * .5f;
            if (x >= lo && x < hi) return base_ + r * 16 + c;
        }
        return -1;
    }

    Rect grid_, below_, lanes_, card_;
    StepPager pager_;
    int base_ = 0;              // the first step of the page shown (0 or 32)
    Spring page_k_{1, T.sp_ui}; // a new page comes in (0 -> 1) from the side it lies on
    float page_dir_ = 1.f;
    float cw_ = 0, ch_ = 0;
    float pitch_ = 0, lanes_top_ = 0, band_rest_ = 0, band_top_ = 0;   // the panel layout
    Spring grow_{0, T.sp_glide};
    Spring tall_{0, T.sp_follow};
    uint8_t arp_last_ = 255, arp_idx_ = 255;
    double arp_t_ = -10;
    uint32_t last_trig_ = 0;
    int flash_step_ = -1, held_step_ = -1;
    RecFlash rec_flash_;
    uint8_t sel_ = 255;
    Spring held_{0, th::kLand};
    Spring swap_{1, T.sp_ui};
    bool screen_hold_ = false;
    PerPointer<int> pad_{-1};
    PerPointer<int> bar_down_{-1};
    PerPointer<int> roll_down_{0};   // SQ15: the ROLL key under this finger
    PerPointer<int> vary_down_{0};   // 20: 1 KEEP, 2 REVERT under this finger
    ValueDrags drags_;
};

}  // namespace

Widget* make_step(Widget& parent) { return parent.add<StepPage>(); }

}  // namespace kern::ui
