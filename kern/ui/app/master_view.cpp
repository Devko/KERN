// KERN UI: MIXER's MASTER view (the instrument panel, EngineView v14+). In MASTER mode the pads are
// the performance mixer in CLIP's live shape (personalities/step/bindings.cpp, WM10: row 1 columns 3-5
// KILL LOW / MID / HIGH, row 2 columns 3-6 LOOP 1 / 2 / 4 / 8 bars, columns 7-8 the effects in slot
// order, row 3 columns 3-4 MUTATE and GEN, row 1 column 1 JAM REC), so the eight
// channel strips give way to what those pads and MASTER's Q-Links do (engine/perfmix.hpp): the
// effect heard and where a glide takes it, the kill EQ's switches over their band gains, the master
// looper, ENERGY, TRANSPOSE and FX GLIDE. The master column (MASTER BUS, MASTER FX, MASTER 2) stays.
//
// The grammar: an effect heard is the reversed cell with its amount as a run along its foot; the
// glide's target is queued, an amber frame and amber name, until the ride gets there. A killed band
// is hatched with KILLED reversed (not red: nothing is recorded or deleted). The looper armed for
// the bar line is amber, recording carries the vermilion lamp and the take so far in vermilion,
// playing an ink lamp and the position through the loop. A glide under way draws how far it has
// come under its words, amber. ENERGY and TRANSPOSE run from the centre.
//
// Touch sends what the panel sends: a slot cell is its pad (PerfFx with FX GLIDE: held = while held,
// a tap latches, a tap on the effect up lets it go), a kill switch latches (KillEq toggle, as SHIFT +
// pad), a length key records or leaves (PerfLooper), the values drag like their Q-Links (WM7)
// (Master2Nudge, PerfLooper mix, PerfGlide, Energy, Transpose; touch.cpp) and a double tap resets
// them as SHIFT + touch does.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/knobs.hpp"
#include "ui/app/perform_bank.hpp"
#include "ui/app/theme.hpp"
#include "ui/app/touch.hpp"
#include "ui/app/vary_logic.hpp"

namespace kern::ui {
namespace {

inline NVGcolor ink(float a = 1.f) { return hex(T.text, a); }
inline NVGcolor ink2(float a = 1.f) { return hex(T.text2, a); }
inline NVGcolor ink3(float a = 1.f) { return hex(T.text3, a); }
inline NVGcolor ink4(float a = 1.f) { return hex(T.faint, a); }
inline NVGcolor amber() { return hex(T.queue); }

constexpr int kLoopKeys = 4;   // 1, 2, 4, 8 bars: row 2, pads 11-14 (WM10)

class MasterView : public Widget {
public:
    bool hittable() const override { return true; }

    // ---------------------------------------------------------------- geometry
    float U() const { return T.grid_unit; }
    float cw() const { return T.mix_strip_w; }                       // a column: 120
    float head() const { return T.snd_head_h; }                      // a section's legend row
    float y1() const { return rect.y + head() + 3 * T.mv_fx_h; }      // kill EQ and looper
    float y2() const { return y1() + T.mv_mid_h; }                   // ENERGY, TRANSPOSE, FX GLIDE
    Rect now_row() const { return {rect.x, rect.y + head(), rect.w, T.mv_fx_h}; }
    // Effect cells in pad order (perf_slot_of_cell): eight per row.
    Rect fx_cell(int i) const { return {rect.x + cw() * float(i % 8), rect.y + head() + T.mv_fx_h * float(1 + i / 8), cw(), T.mv_fx_h}; }
    Rect kill_switch(int b) const { return {rect.x + cw() * float(b), y1() + head(), cw(), T.mv_kill_h}; }
    Rect kill_gain(int b) const {
        const Rect s = kill_switch(b);
        return {s.x, s.b(), s.w, y2() - s.b()};
    }
    float loop_x() const { return rect.x + 3 * cw(); }
    Rect loop_state() const { return {loop_x(), y1() + head(), rect.r() - loop_x() - T.mv_mix_w, T.mv_fx_h}; }
    Rect loop_mix() const { return {rect.r() - T.mv_mix_w, y1() + head(), T.mv_mix_w, T.mv_fx_h}; }
    Rect loop_pos() const {
        const Rect s = loop_state();
        return {loop_x(), s.b(), rect.r() - loop_x(), kill_switch(0).b() - s.b()};
    }
    Rect loop_key(int k) const {   // 0..3 the lengths, 4 LEAVE
        const float y = kill_switch(0).b();
        return {loop_x() + cw() * float(k), y, k == kLoopKeys ? rect.r() - loop_x() - cw() * float(kLoopKeys) : cw(), y2() - y};
    }
    Rect energy_rect() const { return {rect.x, y2() + head(), T.mv_wide_w, rect.b() - y2() - head()}; }
    Rect transpose_rect() const { return {rect.x + T.mv_wide_w, y2() + head(), T.mv_wide_w, rect.b() - y2() - head()}; }
    Rect glide_rect() const {
        const float x = rect.x + 2 * T.mv_wide_w;
        return {x, y2() + head(), rect.r() - x, rect.b() - y2() - head()};
    }

    // WM7: the Q-Link (0-7) that turns a value on the MASTER bank on the knobs now, -1 when the knobs
    // are elsewhere or on the other bank (core/params.hpp kMasterKnobs).
    static int knob_now(const Model& m, MasterKnob kind, int id = 0) {
        if (knob_target(m.sv) != KnobTarget::Master) return -1;
        return master_knob_of(m.sv.master_bank ? 1 : 0, kind, id);
    }
    static bool on_knobs(const Model& m, MasterKnob kind, int id = 0) { return knob_now(m, kind, id) >= 0; }
    static bool touched(const Model& m, MasterKnob kind, int id = 0) {
        const int q = knob_now(m, kind, id);
        return q >= 0 && (m.sv.qlink_touched >> q & 1u);
    }
    // The knob's tag: which Q-Link, on which bank, whether on the knobs now or not.
    static int knob_tag(MasterKnob kind, int id = 0) {
        for (int b = 0; b < kMasterKnobBanks; ++b)
            if (const int q = master_knob_of(b, kind, id); q >= 0) return q;
        return 0;
    }
    static DragTarget gain_drag(const Model& m, int b) {
        DragTarget t;
        t.kind = DragKind::Master2;
        t.index = 1 + b;   // kM2Low + band
        t.qlink = knob_now(m, MasterKnob::Master2, 1 + b);
        return t;
    }

    // ---------------------------------------------------------------- draw
    void section_head(Gfx& g, float x, float y, float w, const char* name, bool on, const char* hint, const char* on_hint = nullptr) {
        const float cap = T.fs_legend * T.cap_h, ly = y + (head() - cap) * .5f;
        g.hrule(x + 1, y, w - 1);
        const float tw = g.measure(kLegend, T.fs_legend, name) + T.fs_legend * T.track_label * float(std::strlen(name)) + 4 * U();
        if (on) g.reversed(x + 1, y + 1, tw, head() - 1);
        g.legend(x + 2 * U(), ly, name, on ? hex(T.ink) : ink2());
        if (hint && hint[0]) g.legend(x + w - 2 * U(), ly, on && on_hint ? on_hint : hint, on ? ink() : ink3(), NVG_ALIGN_RIGHT);
        g.hrule(x + 1, y + head(), w - 1, hex(T.rule_faint));
    }
    void qtag(Gfx& g, float rx, float y, int q, NVGcolor c) {
        char qn[4] = {'Q', char('1' + q), 0, 0};
        g.text_cap(rx, y, kMono, T.fs11, NVG_ALIGN_RIGHT, c, qn);
    }

    void draw(Frame& f) override {
        Gfx& g = f.g;
        const Model& m = f.m;
        const PerfNow pn = perf_now(m.ev);
        draw_fx(g, m, pn);
        draw_kills(g, m);
        draw_looper(g, m);
        draw_values(g, m);
    }

    // PERFORMANCE FX: what is heard, the amount on a scale, the glide; the fourteen pad effects.
    void draw_fx(Gfx& g, const Model& m, const PerfNow& pn) {
        char hint[128];
        // 13 is MORPH (the crossfader) and 16 the LOOPER (below): no cells; 23-24 are MUTATE and GEN (20).
        std::snprintf(hint, sizeof hint, "COLUMNS 7-8: HOLD  \xC2\xB7  SHIFT + PAD: LATCH  \xC2\xB7  GLIDE %s  \xC2\xB7  13 MORPH: CROSSFADER",
                      perf_glide_text(m.ev.perf_glide));
        section_head(g, rect.x, rect.y, rect.w, "PERFORMANCE FX", false, hint);
        if (panel_look() && m.ev.version >= 35) {   // RS3, IL3: the CAPTURE page (SHIFT + MASTER on the panel)
            const Rect t = capture_tab();
            g.rect(t.x, t.y, t.w, t.h, hex(T.bg));
            g.ruled_cell(t.x, t.y, t.w, t.h);
            g.legend(t.cx(), t.cy() - T.fs_legend * T.cap_h * .5f, "CAPTURE", cap_down_ ? ink() : ink2(), NVG_ALIGN_CENTER);
        }
        // LV34: the perf FX lanes (slot and amount): MOTION after the name when the pattern has moves
        // (ink while they play), REC in vermilion while a pass writes them.
        if (const KnobMotion mo = perf_fx_motion(m.ev); mo != KnobMotion::None) {
            const char* name = "PERFORMANCE FX";
            const float x = rect.x + 2 * U() + g.measure(kLegend, T.fs_legend, name) +
                            T.fs_legend * T.track_label * float(std::strlen(name)) + 2 * U();
            const float ly = rect.y + (head() - T.fs_legend * T.cap_h) * .5f;
            const bool rec = mo == KnobMotion::Recording;
            g.legend(x, ly, rec ? "REC" : "MOTION", rec ? hex(T.rec) : mo == KnobMotion::Heard ? ink() : ink2());
        }
        const Rect r = now_row();
        const float lx = r.x + 2 * U();
        // Heard: the name (DRY when none) and the amount.
        const float cap = r.y + 2 * U() - 2;
        g.text_cap(lx, cap, kSansBold, T.fs30, NVG_ALIGN_LEFT, pn.on ? ink() : ink3(), pn.on ? perf_name(pn.fx) : "DRY");
        char sub[64];
        NVGcolor sc = ink3();
        if (pn.gliding && pn.target_amount > 0 && pn.target_fx != pn.fx) {
            std::snprintf(sub, sizeof sub, "\xE2\x86\x92 %s  \xC2\xB7  RIDES IN OVER %s", perf_name(pn.target_fx), perf_glide_text(m.ev.perf_glide));
            sc = amber();
        } else if (pn.gliding && pn.target_amount > pn.amount) {
            std::snprintf(sub, sizeof sub, "\xE2\x86\x92 %d %%  \xC2\xB7  RIDING UP OVER %s", pn.target_amount * 100 / kPerfAmountMax,
                          perf_glide_text(m.ev.perf_glide));
            sc = amber();
        } else if (pn.gliding) {
            std::snprintf(sub, sizeof sub, "%s", "LETTING GO");
        } else if (m.ev.tape_stopping) {
            std::snprintf(sub, sizeof sub, "%s", "TAPE STOP HELD");
        } else {
            std::snprintf(sub, sizeof sub, "%s", pn.on ? "LET GO: THE DRY MIX" : "ONE EFFECT AT A TIME, AT REST: THE DRY MIX");
        }
        const float sy0 = r.y + 5 * U() + 2;
        const float sw = g.text_cap(lx, sy0, kSansSemi, T.fs13, NVG_ALIGN_LEFT, sc, sub);
        // How far the glide has come (v21 perf_glide_pos): a thin rule under the words, amber up to
        // where the ride is (pending until it lands), faint for the rest.
        if (pn.gliding && m.ev.version >= 21) {
            const float k = std::clamp(m.ev.perf_glide_pos, 0.f, 1.f), gy = Gfx::snap(sy0 + T.fs13 * T.cap_h + U() * .75f + 1);
            g.rect(lx, gy, sw, T.mv_glide_h, hex(T.rule));
            g.rect(lx, gy, Gfx::snap(sw * k), T.mv_glide_h, amber());
        }
        // The amount: numeral and an engraved scale, the target as an amber tick.
        const float ax = r.x + T.mv_amount_x, sx0 = ax + 2 * U(), sx1 = r.r() - 2 * U(), sy = r.b() - 2 * U() + 3;
        char num[16];
        std::snprintf(num, sizeof num, "%d", pn.amount * 100 / kPerfAmountMax);
        const float nb = r.y + 2 * U() - 2 + T.fs30 * T.cap_h;
        g.text(ax, nb, kMonoBold, T.fs30, NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE, pn.on ? ink() : ink3(), num);
        g.text(ax + 3, nb, kSansSemi, T.fs15, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink2(), "%");
        g.legend(sx0, r.y + U() + 3, "AMOUNT");
        Gfx::Scale s;
        s.value = float(pn.amount) / float(kPerfAmountMax);
        s.needle = U() + 1;
        s.ink = pn.on ? ink() : ink3();
        g.scale(sx0, sy, sx1 - sx0, s);
        if (pn.gliding && pn.target_amount > 0) {
            const float tx = Gfx::snap(sx0 + (sx1 - sx0) * float(pn.target_amount) / float(kPerfAmountMax));
            g.rect(tx - 1, sy - T.mv_target_h, T.rule_heavy, T.mv_target_h + 1, amber());
        }
        // The pad effects.
        for (int i = 0; i < kPerfPadSlots; ++i) {
            const Rect c = fx_cell(i);
            const int slot = perf_slot_of_cell(i);
            const PerfCell st = perf_cell(pn, slot);
            const bool heard = st == PerfCell::Heard || st == PerfCell::HeardAndTarget;
            const bool target = st == PerfCell::Target || st == PerfCell::HeardAndTarget;
            g.hrule(c.x + 1, c.y, c.w - 1, hex(T.rule_faint));
            if (i % 8) g.vrule(c.x, c.y + 1, c.h - 1, hex(T.rule_faint));
            const float rv = heard ? 1.f : 0.f;
            g.reversed(c.x + 1, c.y + 1, c.w - 1, c.h - 1, rv);
            const float cl = c.x + 2 * U(), cr = c.r() - 2 * U();
            char n2[16];
            std::snprintf(n2, sizeof n2, "%02d", slot);
            g.text_cap(cl, c.y + U() + 3, kMono, T.fs11, NVG_ALIGN_LEFT, Gfx::rev_ink(ink3(), rv), n2);
            g.text_fit(cl, c.y + 4 * U() + T.fs15 * T.cap_h, cr - cl, kSansSemi, T.fs15, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                       target && !heard ? amber() : Gfx::rev_ink(heard ? ink() : ink2(), rv), perf_name(slot));
            if (heard) {   // the amount as a run along the foot, in the ground on the reversed cell
                const float bw = (c.w - 4 * U()) * float(pn.amount) / float(kPerfAmountMax);
                g.rect(cl, c.b() - U() - 3, cr - cl, T.rule_w, Gfx::rev_ink(ink3(), 1.f));
                g.rect(cl, c.b() - U() - 4, bw, T.mv_run_h, hex(T.ink));
            }
            if (target) g.pending(c.x + 1, c.y + 1, c.w - 1, c.h - 1);
            if (down_fx_slot(slot)) g.hand(c.x + 1, c.y + 1, c.w - 2, c.h - 2, 1.f, -2, T.hand_arm, hex(T.light));
        }
        for (int k = 1; k <= 2; ++k) draw_vary(g, m, k);
    }

    // MUTATE and GEN (20, v32): the two cells past the effects are row 3's columns 3 and 4 (WM10). At rest the
    // pad's number, the name, its setting and the track it works on; its candidate playing is pending
    // (an amber frame and name, what ends it); with DELETE held its press reverts (vermilion); its pad
    // held on the panel (the Q-Links set it) or a finger on the cell: crop marks.
    Rect vary_cell(int kind) const { return fx_cell(kPerfPadSlots + kind - 1); }
    void draw_vary(Gfx& g, const Model& m, int kind) {
        const Rect c = vary_cell(kind);
        const EngineView& ev = m.ev;
        g.hrule(c.x + 1, c.y, c.w - 1, hex(T.rule_faint));
        g.vrule(c.x, c.y + 1, c.h - 1, hex(T.rule_faint));
        if (!vary_known(ev)) {   // an engine before v32: nothing on these pads
            g.legend(c.x + 2 * U(), c.y + U() + 3, kind == 1 ? "19 \xE2\x80\x94" : "20 \xE2\x80\x94", ink4());
            return;
        }
        const bool plays = vary_plays(ev) && ev.vary_kind == kind;
        const bool del = (m.sv.modifier & 1u) && vary_plays(ev);
        const float cl = c.x + 2 * U(), cr = c.r() - 2 * U();
        char n2[8], amt[16];
        std::snprintf(n2, sizeof n2, "%d", 18 + kind);   // pads 19, 20 (WM10)
        std::snprintf(amt, sizeof amt, "%d %%", vary_amount(ev, kind));
        g.text_cap(cl, c.y + U() + 3, kMono, T.fs11, NVG_ALIGN_LEFT, ink3(), n2);
        g.text_cap(cr, c.y + U() + 3, kMono, T.fs11, NVG_ALIGN_RIGHT, plays ? amber() : ink3(), amt);
        g.text_fit(cl, c.y + 4 * U() + T.fs15 * T.cap_h, cr - cl, kSansSemi, T.fs15, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                   del ? hex(T.rec) : plays ? amber() : ink2(), del ? "REVERT" : vary_kind_word(kind));
        char foot[24];
        const int sel = ev.selected_track < kMaxTracks ? ev.selected_track : 0;
        if (del) std::snprintf(foot, sizeof foot, "DELETE + PAD");
        else if (plays) std::snprintf(foot, sizeof foot, "PUSH KEEPS");
        else if (kind == 2) std::snprintf(foot, sizeof foot, "%s", vary_role_word(ev.vary_role));
        else std::snprintf(foot, sizeof foot, "%.*s", kNameLen, ev.tracks[sel].name);
        g.legend(cl, c.b() - U() - 6, foot, del ? hex(T.rec) : plays ? amber() : ink3());
        if (plays) g.pending(c.x + 1, c.y + 1, c.w - 1, c.h - 1);
        if (m.sv.vary_held == kind || down_vary(kind)) g.hand(c.x + 1, c.y + 1, c.w - 2, c.h - 2, 1.f, -2, T.hand_arm, hex(T.light));
    }

    // KILL EQ: three switches over the band gains (MASTER Q6-Q8, WM7).
    void draw_kills(Gfx& g, const Model& m) {
        section_head(g, rect.x, y1(), 3 * cw(), "KILL EQ", on_knobs(m, MasterKnob::Master2, kM2Low), "PADS 3-5  \xC2\xB7  GAINS: MASTER Q6-Q8", "PADS 3-5  \xC2\xB7  GAINS ON Q6-Q8");
        for (int b = 0; b < 3; ++b) {
            const Rect s = kill_switch(b), gr = kill_gain(b);
            if (b) g.vrule(s.x, s.y + 1, gr.b() - s.y - 1, hex(T.rule_faint));
            const bool k = killed(m.ev, b);
            const float cl = s.x + 2 * U(), cr = s.r() - 2 * U();
            if (k) g.hatch(s.x + 1, s.y + 1, s.w - 1, s.h - 1, ink3());
            g.text_cap(cl, s.y + 2 * U(), kSansBold, T.fs30, NVG_ALIGN_LEFT, k ? ink() : ink2(), kill_band_name(b));
            char pd[16];
            std::snprintf(pd, sizeof pd, "PAD %d", b + 3);   // row 1, columns 3-5 (WM10)
            g.legend(cr, s.y + U() + 3, pd, ink3(), NVG_ALIGN_RIGHT);
            const float kh = T.mv_kill_tag_h, ky = s.b() - 2 * U() - kh;
            if (k) {
                g.reversed(cl, ky, cr - cl, kh);
                g.text_cap(s.cx(), ky + (kh - T.fs15 * T.cap_h) * .5f, kSansBold, T.fs15, NVG_ALIGN_CENTER, hex(T.ink), "KILLED");
            } else {
                g.frame(cl, ky, cr - cl, kh, T.rule_w, hex(T.rule));
                g.text_cap(s.cx(), ky + (kh - T.fs13 * T.cap_h) * .5f, kSansSemi, T.fs13, NVG_ALIGN_CENTER, ink3(), "TAP: KILL");
            }
            if (kill_down_[b]) g.hand(s.x + 1, s.y + 1, s.w - 2, s.h - 2, 1.f, -2, T.hand_arm, hex(T.light));
            // The band's gain (0 kill .. 0.5 flat .. 1 +6 dB).
            const ParamView& pv = m.ev.master2[1 + b];
            g.hrule(gr.x + 1, gr.y, gr.w - 1, hex(T.rule_faint));
            g.legend(cl, gr.y + U() + 3, "GAIN");
            qtag(g, cr, gr.y + U() + 4, knob_tag(MasterKnob::Master2, 1 + b), on_knobs(m, MasterKnob::Master2, 1 + b) ? ink() : ink3());
            char num[16], unit[16];
            value_unit(pv.name[0] ? pv.text : "-", num, sizeof num, unit, sizeof unit);
            const float vb = gr.y + 3 * U() + 2 + T.fs22 * T.cap_h;
            const float vw = g.measure(kMonoBold, T.fs22, num);
            g.text(cl, vb, kMonoBold, T.fs22, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, k ? ink3() : ink(), num);
            if (unit[0]) g.text(cl + vw + 3, vb, kSansSemi, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink2(), unit);
            Gfx::Scale sc;
            sc.value = std::clamp(pv.value, 0.f, 1.f);
            sc.bipolar = true;
            sc.needle = U() + 1;
            g.scale(cl, gr.b() - 2 * U() + 3, cr - cl, sc);
            if (drags_.holds(gain_drag(m, b)) || touched(m, MasterKnob::Master2, 1 + b))
                g.hand(gr.x + 1, gr.y + 1, gr.w - 2, gr.h - 2, 1.f, -2, T.hand_arm, hex(T.light));
        }
    }

    // MASTER LOOPER: lamp, state and length, MIX (Q5), where it is, the lengths and LEAVE.
    void draw_looper(Gfx& g, const Model& m) {
        const float x = loop_x(), w = rect.r() - x;
        g.vrule(x, y1(), y2() - y1());
        section_head(g, x, y1(), w, "MASTER LOOPER", false, "PADS 11-14: LOOP 1 \xC2\xB7 2 \xC2\xB7 4 \xC2\xB7 8 BARS  \xC2\xB7  AGAIN: LEAVE");
        const LoopLamp lamp = loop_lamp(m.ev);
        const LoopText lt = loop_text(m.ev);
        const Rect s = loop_state();
        const float lx = s.x + 2 * U(), r = T.lamp_r, cy = s.y + s.h * .5f;
        // The lamp: hollow (faint) idle, amber frame armed, vermilion recording, ink playing.
        switch (lamp) {
        case LoopLamp::Recording: g.rec_lamp(lx + r, cy, true); break;
        case LoopLamp::Playing: g.rect(lx, cy - r, 2 * r, 2 * r, ink()); break;
        case LoopLamp::Armed: g.frame(lx, cy - r, 2 * r, 2 * r, T.rule_heavy, amber()); break;
        case LoopLamp::Idle: g.frame(lx, cy - r, 2 * r, 2 * r, T.rule_w, ink4()); break;
        }
        const float tx = lx + 2 * r + 2 * U();
        const NVGcolor stc = lamp == LoopLamp::Armed ? amber() : lamp == LoopLamp::Idle ? ink3() : ink();
        g.text_cap(tx, s.y + 2 * U() - 2, kSansBold, T.fs30, NVG_ALIGN_LEFT, stc, lt.state);
        g.text_cap(tx, s.y + 5 * U() + 2, kSansSemi, T.fs13, NVG_ALIGN_LEFT, lamp == LoopLamp::Armed ? amber() : ink2(), lt.detail);
        if (lamp == LoopLamp::Armed) g.pending(s.x + 1, s.y + 1, s.w - 1, s.h - 1);
        // MIX: 0 live .. 127 only the loop (Q7 on MASTER 2, WM7).
        {
            const Rect c = loop_mix();
            g.vrule(c.x, c.y + 1, c.h - 1, hex(T.rule_faint));
            const float cl = c.x + 2 * U(), cr = c.r() - 2 * U();
            g.text_cap(cl, c.y + U() + 3, kSansSemi, T.fs14, NVG_ALIGN_LEFT, ink2(), "LOOP MIX");
            qtag(g, cr, c.y + U() + 4, knob_tag(MasterKnob::LoopMix), on_knobs(m, MasterKnob::LoopMix) ? ink() : ink3());
            const int mix = std::min<int>(m.ev.looper_mix, kPerfAmountMax);
            char num[16];
            std::snprintf(num, sizeof num, "%d", mix * 100 / kPerfAmountMax);
            const float vb = c.y + 3 * U() + 2 + T.fs22 * T.cap_h, vw = g.measure(kMonoBold, T.fs22, num);
            g.text(cl, vb, kMonoBold, T.fs22, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink(), num);
            g.text(cl + vw + 3, vb, kSansSemi, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink2(), "%");
            g.legend(cr, vb - T.fs_legend * T.cap_h, mix >= kPerfAmountMax ? "LOOP" : mix == 0 ? "LIVE" : "LIVE + LOOP", ink3(),
                     NVG_ALIGN_RIGHT);
            Gfx::Scale sc;
            sc.value = float(mix) / float(kPerfAmountMax);
            sc.needle = U() + 1;
            g.scale(cl, c.b() - 2 * U() + 3, cr - cl, sc);
            if (drags_.holds(perf_drag(m, DragKind::LoopMix)) || touched(m, MasterKnob::LoopMix))
                g.hand(c.x + 1, c.y + 1, c.w - 2, c.h - 2, 1.f, -2, T.hand_arm, hex(T.light));
        }
        // Where the loop is: a field ruled into its bars, the run to the position while it plays.
        {
            const Rect p = loop_pos();
            g.hrule(p.x + 1, p.y, p.w - 1, hex(T.rule_faint));
            const float fx = p.x + 2 * U(), fw = p.w - 4 * U(), fh = T.mv_pos_h, fy = p.y + (p.h - fh) * .5f;
            g.rect(fx, fy, fw, fh, hex(T.field));
            const int bars = std::max<int>(1, m.ev.looper_bars);
            // Recording (v21: looper_pos runs through the take): the take so far in vermilion, its
            // head a vermilion line; an engine before v21 has no position: hatched.
            const bool take = lamp == LoopLamp::Recording && m.ev.version >= 21;
            const float pos = std::clamp(m.ev.looper_pos, 0.f, 1.f);
            if (lamp == LoopLamp::Playing) g.rect(fx, fy, fw * pos, fh, ink2());
            else if (take) g.rect(fx, fy, fw * pos, fh, hex(T.rec, T.mv_take_a));
            else if (lamp == LoopLamp::Recording) g.hatch(fx, fy, fw, fh, ink3());
            for (int b = 1; b < bars; ++b) g.rect(Gfx::snap(fx + fw * float(b) / float(bars)), fy, T.rule_w, fh, hex(T.bg));
            if (lamp == LoopLamp::Playing || take) {
                const float px = Gfx::snap(fx + fw * pos);
                g.rect(px - 1, fy - U() * .5f, T.rule_heavy, fh + U(), take ? hex(T.rec) : ink());
            }
        }
        // The lengths (the pads' order) and LEAVE.
        for (int k = 0; k <= kLoopKeys; ++k) {
            const Rect c = loop_key(k);
            g.hrule(c.x + 1, c.y, c.w - 1, hex(T.rule_faint));
            if (k) g.vrule(c.x, c.y + 1, c.h - 1, hex(T.rule_faint));
            const float cl = c.x + 2 * U();
            if (k == kLoopKeys) {
                const bool live = lamp != LoopLamp::Idle;
                g.text_cap(cl, c.y + 2 * U(), kSansBold, T.fs22, NVG_ALIGN_LEFT, live ? ink() : ink4(), "LEAVE");
                g.text_cap(cl, c.y + 6 * U(), kSansSemi, T.fs13, NVG_ALIGN_LEFT, live ? ink3() : ink4(), "FADES THE LOOP OUT");
            } else {
                const int bars = 1 << k;
                const bool cur = loop_key_is_current(m.ev, bars);
                const bool rev = cur && lamp == LoopLamp::Playing;
                g.reversed(c.x + 1, c.y + 1, c.w - 1, c.h - 1, rev ? 1.f : 0.f);
                char num[16];
                std::snprintf(num, sizeof num, "%d", bars);
                const float nb = c.y + 2 * U() + T.fs30 * T.cap_h;
                const float nw = g.measure(kMonoBold, T.fs30, num);
                g.text(cl, nb, kMonoBold, T.fs30, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, rev ? hex(T.ink) : cur ? ink() : ink2(), num);
                g.text(cl + nw + 4, nb, kSansSemi, T.fs15, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, rev ? hex(T.ink) : ink3(),
                       bars == 1 ? "BAR" : "BARS");
                char pd[16];
                std::snprintf(pd, sizeof pd, "PAD %d", 11 + k);   // row 2, columns 3-6 (WM10)
                g.legend(cl, c.b() - 3 * U(), cur && lamp != LoopLamp::Idle ? "AGAIN: LEAVE" : pd, rev ? hex(T.ink) : ink3());
                if (cur && lamp == LoopLamp::Armed) g.pending(c.x + 1, c.y + 1, c.w - 1, c.h - 1);
                if (cur && lamp == LoopLamp::Recording) g.rec_lamp(c.r() - 2 * U() - T.lamp_r, c.y + 2 * U() + T.lamp_r, true);
            }
            if (key_down_ == k) g.hand(c.x + 1, c.y + 1, c.w - 2, c.h - 2, 1.f, -2, T.hand_arm, hex(T.light));
        }
    }

    // ENERGY, TRANSPOSE (from the centre; MASTER Q3, Q4) and FX GLIDE (MASTER 2 Q8), WM7.
    void draw_values(Gfx& g, const Model& m) {
        const Rect e = energy_rect(), t = transpose_rect(), gl = glide_rect();
        section_head(g, e.x, y2(), e.w, "ENERGY", on_knobs(m, MasterKnob::Energy), "MASTER: Q3", "ON THE KNOBS: Q3");
        g.vrule(t.x, y2(), rect.b() - y2());
        section_head(g, t.x, y2(), t.w, "TRANSPOSE", on_knobs(m, MasterKnob::Transpose), "MASTER: Q4", "ON THE KNOBS: Q4");
        g.vrule(gl.x, y2(), rect.b() - y2());
        section_head(g, gl.x, y2(), gl.w, "FX GLIDE", on_knobs(m, MasterKnob::Glide), "MASTER 2: Q8", "KNOB Q8");
        const int en = energy_of(m.ev), tr = transpose_of(m.ev);
        big_centred(g, e, en, 64, 32, "DOWN: THE TRACKS THIN, HATS FIRST", "UP: GHOST NOTES, PROBABILITIES LIFT", "",
                    drags_.holds(perf_drag(m, DragKind::Energy)) || touched(m, MasterKnob::Energy));
        big_centred(g, t, tr, 12, 6, "MELODIC TRACKS: STEPS, KEYS, ARP", "THE DRUMS STAY", "ST",
                    drags_.holds(perf_drag(m, DragKind::Transpose)) || touched(m, MasterKnob::Transpose));
        // FX GLIDE: four positions.
        {
            const int gv = std::clamp<int>(m.ev.perf_glide, 0, 3);
            const float cl = gl.x + 2 * U(), cr = gl.r() - 2 * U();
            g.text_cap(cl, gl.y + 2 * U(), kSansBold, T.fs30, NVG_ALIGN_LEFT, ink(), perf_glide_text(gv));
            g.text_cap(cl, gl.y + 7 * U(), kSansSemi, T.fs13, NVG_ALIGN_LEFT, ink3(), "PAD EFFECTS RIDE");
            g.text_cap(cl, gl.y + 9 * U(), kSansSemi, T.fs13, NVG_ALIGN_LEFT, ink3(), "IN OVER IT");
            Gfx::Scale sc;
            sc.value = float(gv) / 3.f;
            sc.divs = 3;
            sc.major = 1;
            sc.needle = U() + 1;
            const float sy = gl.b() - 5 * U();
            g.scale(cl, sy, cr - cl, sc);
            static const char* const kG[4] = {"OFF", "1/16", "BEAT", "BAR"};
            for (int i = 0; i < 4; ++i)
                g.text_cap(cl + (cr - cl) * float(i) / 3.f, sy + 2 * U(), kMono, T.fs11, i == 0 ? NVG_ALIGN_LEFT : i == 3 ? NVG_ALIGN_RIGHT : NVG_ALIGN_CENTER,
                           i == gv ? ink() : ink3(), kG[i]);
            if (drags_.holds(perf_drag(m, DragKind::Glide)) || touched(m, MasterKnob::Glide))
                g.hand(gl.x + 1, gl.y + 1, gl.w - 2, gl.h - 2, 1.f, -2, T.hand_arm, hex(T.light));
        }
    }
    // A centred value: the numeral large, what it does, a scale from the centre with numerals at
    // -range, -range / 2, 0, +range / 2, +range.
    void big_centred(Gfx& g, const Rect& r, int v, int range, int half, const char* l1, const char* l2, const char* unit, bool hand) {
        const float cl = r.x + 2 * U(), cr = r.r() - 2 * U();
        char num[16];
        signed_text(num, sizeof num, v);
        const float nb = r.y + 2 * U() + T.fs58 * T.cap_h;
        const float nw = g.measure(kMonoBold, T.fs58, num);
        g.text(cl, nb, kMonoBold, T.fs58, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, v ? ink() : ink3(), num);
        if (unit[0] && v) g.text(cl + nw + 4, nb, kSansSemi, T.fs20, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink2(), unit);
        const float wx = cl + T.mv_words_x;
        g.text_cap(wx, r.y + 3 * U(), kSansSemi, T.fs13, NVG_ALIGN_LEFT, ink3(), l1);
        g.text_cap(wx, r.y + 5 * U(), kSansSemi, T.fs13, NVG_ALIGN_LEFT, ink3(), l2);
        Gfx::Scale sc;
        sc.value = (float(std::clamp(v, -range, range)) + float(range)) / float(2 * range);
        sc.bipolar = true;
        sc.divs = 16;
        sc.major = 4;
        sc.needle = U() + 2;
        const float sy = r.b() - 5 * U();
        g.scale(cl, sy, cr - cl, sc);
        for (int i = 0; i < 5; ++i) {
            const int n = -range + i * half;
            char t[16];
            signed_text(t, sizeof t, n);
            g.text_cap(cl + (cr - cl) * float(i) / 4.f, sy + 2 * U(), kMono, T.fs11, i == 0 ? NVG_ALIGN_LEFT : i == 4 ? NVG_ALIGN_RIGHT : NVG_ALIGN_CENTER,
                       n == 0 ? ink2() : ink3(), t);
        }
        if (hand) g.hand(r.x + 1, r.y + 1, r.w - 2, r.h - 2, 1.f, -2, T.hand_arm, hex(T.light));
    }

    // ---------------------------------------------------------------- touch
    Rect capture_tab() const { return {rect.r() - 2 * T.touch_primary, rect.y, 2 * T.touch_primary, head()}; }
    bool press(Frame& f, Pointer& p) override {
        const Model& m = f.m;
        Down& d = down_[p.id];
        d = {};
        d.t0 = f.now;
        if (panel_look() && m.ev.version >= 35 && capture_tab().contains(p.x, p.y)) { d.cap = true; cap_down_ = true; return true; }
        for (int i = 0; i < kPerfPadSlots; ++i) {
            if (!fx_cell(i).contains(p.x, p.y)) continue;
            // The pad: up at once (riding in over FX GLIDE); on the effect already up, it lets go.
            const int slot = perf_slot_of_cell(i);
            const PerfCell st = perf_cell(perf_now(m.ev), slot);
            d.fx = slot;
            d.fx_off = st != PerfCell::Off;
            f.act.cmd(Cmd::PerfFx, 0, 0, 1, slot, d.fx_off ? 0 : kPerfAmountMax);
            return true;
        }
        // MUTATE / GEN (20): the cell is its pad, sent on the press as the panel does (SHIFT: ALL;
        // with DELETE held: REVERT); GEN carries the NOTE pads' key.
        for (int k = 1; k <= 2 && vary_known(m.ev); ++k) {
            if (!vary_cell(k).contains(p.x, p.y)) continue;
            d.vary = k;
            const int sel = m.ev.selected_track < kMaxTracks ? m.ev.selected_track : 0, all = m.sv.shift ? 1 : 0;
            if (m.sv.modifier & 1u) f.act.cmd(Cmd::VaryEnd, 0, 0, 0, 0);
            else if (k == 1) f.act.cmd(Cmd::Mutate, sel, 0, 0, all);
            else f.act.cmd(Cmd::Generate, sel, 0, 0, all, vary_gen_key(m.sv));
            return true;
        }
        for (int b = 0; b < 3; ++b)
            if (kill_switch(b).contains(p.x, p.y)) { d.kill = b; kill_down_[b] = true; return true; }
        for (int k = 0; k <= kLoopKeys; ++k)
            if (loop_key(k).contains(p.x, p.y)) { d.key = k; key_down_ = k; return true; }
        DragTarget t;
        for (int b = 0; b < 3; ++b)
            if (kill_gain(b).contains(p.x, p.y)) t = gain_drag(m, b);
        if (loop_mix().contains(p.x, p.y)) t = perf_drag(m, DragKind::LoopMix);
        if (energy_rect().contains(p.x, p.y)) t = perf_drag(m, DragKind::Energy);
        if (transpose_rect().contains(p.x, p.y)) t = perf_drag(m, DragKind::Transpose);
        if (glide_rect().contains(p.x, p.y)) t = perf_drag(m, DragKind::Glide);
        if (t.kind != DragKind::None) { d.value = true; drags_.press(f, p, t); }
        return true;
    }
    void drag(Frame& f, Pointer& p) override {
        if (down_[p.id].value) drags_.drag(f, p);
    }
    void release(Frame& f, Pointer& p) override {
        Down& d = down_[p.id];
        if (d.cap) {   // SHIFT + MASTER, as the panel opens RESAMPLE's page
            cap_down_ = false;
            if (!p.moved && capture_tab().contains(p.x, p.y)) {
                f.act.control(Control::Shift, EventKind::Press, 127);
                f.act.button(Control::Master);
                f.act.control(Control::Shift, EventKind::Release);
            }
            return;
        }
        if (d.value) drags_.release(f, p);
        // A held effect pad lets go with the finger (momentary); a tap leaves it up (latched).
        if (d.fx > 0 && !d.fx_off && f.now - d.t0 >= double(T.mv_hold_s))
            f.act.cmd(Cmd::PerfFx, 0, 0, 1, d.fx, 0);
        if (d.kill >= 0) {
            kill_down_[d.kill] = false;
            if (!p.moved && kill_switch(d.kill).contains(p.x, p.y)) f.act.cmd(Cmd::KillEq, 0, 0, 0, 1 << d.kill, 2);   // a latch
        }
        if (d.key >= 0) {
            key_down_ = -1;
            if (!p.moved && loop_key(d.key).contains(p.x, p.y)) {
                if (d.key == kLoopKeys) {
                    if (loop_lamp(f.m.ev) != LoopLamp::Idle) f.act.cmd(Cmd::PerfLooper, 0, 0, 0, 2);
                } else {
                    const int bars = 1 << d.key;
                    f.act.cmd(Cmd::PerfLooper, 0, 0, 0, loop_key_action(f.m.ev, bars), bars);
                }
            }
        }
        d = {};
    }
    void update(Frame& f) override {
        if (drags_.any()) f.keep_alive();
    }

private:
    struct Down {
        double t0 = 0;
        int fx = 0;           // the effect slot a pad cell holds
        bool fx_off = false;  // the press let the effect go
        int kill = -1, key = -1;
        int vary = 0;         // 20: 1 MUTATE, 2 GEN under this finger
        bool value = false;   // a value drag (ValueDrags)
        bool cap = false;     // the CAPTURE tab
    };
    bool cap_down_ = false;
    bool down_vary(int kind) const {
        for (const Down& d : down_)
            if (d.vary == kind) return true;
        return false;
    }
    bool down_fx_slot(int slot) const {
        for (const Down& d : down_)
            if (d.fx == slot && slot > 0) return true;
        return false;
    }
    PerPointer<Down> down_;
    ValueDrags drags_;
    bool kill_down_[3] = {};
    int key_down_ = -1;
};

}  // namespace

Widget* make_master_view(Widget& parent) { return parent.add<MasterView>(); }

}  // namespace kern::ui
