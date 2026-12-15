// KERN UI: the MOD page (docs/concept/41-sequencer-extras.md §5; UI39, the owner 2026-12-15: "we need proper screens for
// everything"). SHIFT + MIXER latches knob page 16 on the Q-Links and the eight OLEDs; this is what the screen shows
// while it is up: the selected track's two LFOs side by side, each with its wave drawn over two cycles and the
// settings the eight Q-Links change, as ruled cells (the one that is set reversed). Display only: the Q-Links, the strip's
// cells and the jog edit; the header, the strip and the pads stay as they are.
//
// MOD 1 is the FX bank's LFO: its RATE (synced) and DEPTH and DEST are the bank's own knobs, so they are named here,
// not drawn. MOD 2 has every setting in this page.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "core/mod.hpp"
#include "core/params.hpp"
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/theme.hpp"

namespace kern::ui {
namespace {

inline NVGcolor ink(float a = 1.f) { return hex(T.text, a); }
inline NVGcolor ink2(float a = 1.f) { return hex(T.text2, a); }
inline NVGcolor ink3(float a = 1.f) { return hex(T.text3, a); }
inline NVGcolor ink4(float a = 1.f) { return hex(T.faint, a); }
inline float U() { return T.grid_unit; }

constexpr int kKnobPageMod = 16;   // KnobPage::Mod (personalities/step/step_map.hpp)

class ModView : public Widget {
public:
    bool hittable() const override { return false; }   // the page is for looking: touches reach what is under it

    float title_h() const { return 7 * U(); }
    float col_w() const { return (rect.w - 12 * U()) * .5f; }
    float col_x(int slot) const { return rect.x + 4 * U() + float(slot) * (col_w() + 4 * U()); }
    Rect wave(int slot) const { return {col_x(slot), rect.y + title_h() + 7 * U(), col_w(), 21 * U()}; }
    float rows_y() const { return rect.y + title_h() + 7 * U() + 21 * U() + 3 * U(); }
    // Row r of a column: a legend line and a cell row under it.
    Rect cell(int slot, int r, int i, int n) const {
        const float cw = col_w() / float(n);
        return {col_x(slot) + cw * float(i), rows_y() + float(r) * 9 * U() + 3 * U(), cw, 6 * U()};
    }
    float legend_y(int r) const { return rows_y() + float(r) * 9 * U() + U(); }

    void update(Frame&) override {}

    void draw(Frame& f) override {
        Gfx& g = f.g;
        const Model& m = f.m;
        const EngineView& v = m.ev;
        const float u = U();
        const int sel = v.selected_track < kMaxTracks ? v.selected_track : 0;
        g.rect(rect.x, rect.y, rect.w, rect.h, hex(T.bg));
        // Title.
        const float ty = rect.y + (title_h() - T.fs30 * T.cap_h) * .5f;
        const float adv = g.text_cap(rect.x + 4 * u, ty, kSansBold, T.fs30, NVG_ALIGN_LEFT, ink(), "MOD");
        char s[96];
        std::snprintf(s, sizeof s, "T%d \xC2\xB7 %s", sel + 1, v.tracks[sel].name);
        g.legend(rect.x + 4 * u + adv + 3 * u, rect.y + title_h() * .5f - u * .5f, s, ink2());
        g.legend(rect.r() - 4 * u, rect.y + title_h() * .5f - u * .5f, "SHIFT + MIXER CLOSES  \xC2\xB7  Q1-Q4 MOD 1  \xC2\xB7  Q5-Q8 MOD 2", ink3(), NVG_ALIGN_RIGHT);
        g.hrule(rect.x, rect.y + title_h() - 1, rect.w);
        for (int slot = 0; slot < 2; ++slot) draw_slot(f, slot);
    }

private:
    static void rate_text(const uint8_t* md, int slot, char* out, size_t n) {
        if (md[1] & kModFree) std::snprintf(out, n, "%.2f HZ", double(mod_free_hz(md[2])));
        else if (slot == 0) std::snprintf(out, n, "FX BANK RATE");
        else {
            const float bars = lfo_rate_bars(int(md[2]) * kLfoRates / 128);
            if (bars < 1.f) std::snprintf(out, n, "1/%d BAR", int(1.f / bars + .5f));
            else std::snprintf(out, n, "%d BAR%s", int(bars + .5f), bars > 1.f ? "S" : "");
        }
    }

    void cell_text(Gfx& g, const Rect& c, bool on, bool dim, const char* t, float size) {
        g.ruled_cell(c.x, c.y, c.w, c.h);
        if (on) g.reversed(c.x + 1, c.y + 1, c.w - 1, c.h - 1);
        g.text_cap(c.cx(), c.cy() - size * T.cap_h * .5f, kSansBold, size, NVG_ALIGN_CENTER, on ? hex(T.ink) : dim ? ink4() : ink(), t);
    }

    void draw_slot(Frame& f, int slot) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const EngineView& v = m.ev;
        const float u = U();
        const int sel = v.selected_track < kMaxTracks ? v.selected_track : 0;
        const uint8_t* md = v.sel_mod[slot];   // shape, mode, rate, depth (int8), dest
        const int shape = md[0] < kModShapes ? md[0] : 0;
        const bool free_r = (md[1] & kModFree) != 0, retrig = (md[1] & kModRetrig) != 0;
        const int q0 = slot ? 5 : 1;
        char lg[48], tx[32];

        // The wave: two cycles, columns of four pixels (three drawn) from the middle line to the value.
        const Rect w = wave(slot);
        g.ruled_cell(w.x, w.y, w.w, w.h);
        g.hrule(w.x, w.cy(), w.w, hex(T.rule_faint));
        const bool off = slot == 1 && md[4] == 0;   // MOD 2 with no destination does nothing
        const float depth = slot == 1 ? mod_depth(int8_t(md[3])) : 1.f;
        const int cols = std::max(1, int(w.w / 4.f));
        const float half = w.h * .5f - u;
        for (int c = 0; c < cols; ++c) {
            const double ph2 = (double(c) + .5) / double(cols) * 2.0;
            const uint32_t cyc = uint32_t(ph2);
            const float wv = mod_wave(shape, ph2 - double(cyc), cyc, uint32_t(sel * 2 + slot + 1)) * depth;
            const float y1 = w.cy() - wv * half;
            const float y0 = wv >= 0.f ? y1 : w.cy();
            g.rect(w.x + float(c) * 4.f, y0, 3.f, std::max(2.f, std::fabs(y1 - w.cy())), off ? ink4() : ink());
        }
        std::snprintf(lg, sizeof lg, "MOD %d%s", slot + 1, slot == 0 ? "  \xC2\xB7  THE FX BANK'S LFO" : "");
        g.legend(w.x, w.y - 3 * u, lg, ink2());
        if (off) g.legend(w.r(), w.y - 3 * u, "NO DESTINATION", ink3(), NVG_ALIGN_RIGHT);

        // SHAPE.
        std::snprintf(lg, sizeof lg, "SHAPE  \xC2\xB7  Q%d", q0);
        g.legend(col_x(slot), legend_y(0), lg, ink2());
        for (int i = 0; i < kModShapes; ++i) cell_text(g, cell(slot, 0, i, kModShapes), i == shape, false, mod_shape_name(i), T.fs13);
        // RATE.
        rate_text(md, slot, tx, sizeof tx);
        std::snprintf(lg, sizeof lg, "RATE  \xC2\xB7  Q%d", slot ? 6 : 4);
        g.legend(col_x(slot), legend_y(1), lg, ink2());
        {
            const Rect c = cell(slot, 1, 0, 1);
            g.ruled_cell(c.x, c.y, c.w, c.h);
            const bool bank = slot == 0 && !free_r;
            g.text_cap(c.cx(), c.cy() - T.fs17 * T.cap_h * .5f, kSansBold, T.fs17, NVG_ALIGN_CENTER, bank ? ink3() : ink(), tx);
            if (!bank) {   // where the rate sits in its range
                const float fr = float(md[2]) / 127.f;
                g.rect(c.x + 1, c.b() - 2, (c.w - 2) * fr, 2, ink2());
            }
        }
        // FREE and RETRIG: MOD 1 Q2, Q3; MOD 2 SHIFT + Q6, SHIFT + Q5.
        std::snprintf(lg, sizeof lg, "FREE  \xC2\xB7  %s", slot ? "SHIFT + Q6" : "Q2");
        g.legend(col_x(slot), legend_y(2), lg, ink2());
        std::snprintf(lg, sizeof lg, "RETRIG  \xC2\xB7  %s", slot ? "SHIFT + Q5" : "Q3");
        g.legend(col_x(slot) + col_w() * .5f, legend_y(2), lg, ink2());
        {
            Rect a = cell(slot, 2, 0, 2), b = cell(slot, 2, 1, 2);
            cell_text(g, a, free_r, false, free_r ? "ON" : "OFF", T.fs17);
            cell_text(g, b, retrig, false, retrig ? "ON" : "OFF", T.fs17);
        }
        // DEPTH and DEST.
        if (slot == 1) {
            const int d = int(int8_t(md[3]));
            std::snprintf(lg, sizeof lg, "DEPTH  \xC2\xB7  Q7");
            g.legend(col_x(slot), legend_y(3), lg, ink2());
            std::snprintf(lg, sizeof lg, "DEST  \xC2\xB7  Q8");
            g.legend(col_x(slot) + col_w() * .5f, legend_y(3), lg, ink2());
            const Rect a = cell(slot, 3, 0, 2), b = cell(slot, 3, 1, 2);
            std::snprintf(tx, sizeof tx, "%+d%%", d * 100 / 64);
            g.ruled_cell(a.x, a.y, a.w, a.h);
            g.rect(a.cx(), a.b() - 2, (a.w - 2) * .5f * float(d) / 64.f, 2, ink2());   // from the middle: the sign inverts
            g.text_cap(a.cx(), a.cy() - T.fs17 * T.cap_h * .5f, kSansBold, T.fs17, NVG_ALIGN_CENTER, d ? ink() : ink4(), tx);
            const MachineId mid = MachineId(v.tracks[sel].machine);
            const int dest = md[4];
            const char* dn = dest > 0 && dest <= kLfoDests - 1 ? param_def(mid, dest - 1).name : "OFF";
            cell_text(g, b, dest > 0, false, dn, T.fs17);
        } else {
            g.legend(col_x(slot), legend_y(3), "DEPTH AND DEST ARE THE FX BANK'S OWN KNOBS", ink3());
        }
    }
};

}  // namespace

Widget* make_mod_view(Widget& parent) { return parent.add<ModView>(); }

bool mod_view_up(const Model& m) {
    return panel_look() && m.ev.version >= 57 && m.sv.knob_page == kKnobPageMod && !m.sv.viz;
}

}  // namespace kern::ui
