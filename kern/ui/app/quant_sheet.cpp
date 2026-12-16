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
    Rect create_tab() const { const Rect p = panel(); return {p.r() - 288.f, p.y, 144.f, 56.f}; }
    Rect action(int i) const { return {panel().x + 12.f + 232.f * float(i % 3), row_y(i / 3) + 8.f, 232.f, 56.f}; }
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
        std::snprintf(title, sizeof title, "%s  T%d  %s", create_ ? "CREATE" : "QUANTIZE", t + 1, t < m.ev.track_count ? m.ev.tracks[t].name : "");
        g.text_fit(p.x + 4 * u, p.y + 28, 380, kSansBold, T.fs22, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text), title);
        const Rect tab = create_tab();
        g.ruled_cell(tab.x, tab.y, tab.w, tab.h);
        g.text_cap(tab.cx(), tab.cy() - T.fs14 * T.cap_h * .5f, kSansBold, T.fs14, NVG_ALIGN_CENTER,
                   hex(T.queue), create_ ? "QUANTIZE" : "CREATE");
        const Rect cl = close_cell();
        g.ruled_cell(cl.x, cl.y, cl.w, cl.h);
        g.text_cap(cl.cx(), cl.cy() - T.fs14 * T.cap_h * .5f, kSansBold, T.fs14, NVG_ALIGN_CENTER, hex(T.text2), "CLOSE");
        g.hrule(p.x, p.y + 56.f, p.w, hex(T.rule));
        if (create_) {
            char source[48], amount[32];
            const int src = source_ < m.ev.track_count ? source_ : 0;
            if (source_ == 255) std::snprintf(source, sizeof source, "CLIPBOARD");
            else std::snprintf(source, sizeof source, "T%d  %.24s", src + 1, m.ev.tracks[src].name);
            std::snprintf(amount, sizeof amount, "GROOVE  %d%%", amount_);
            const char* labels[] = {"SOURCE -", "SOURCE +", amount, "APPLY GROOVE", "WRITE BASS", "+ 16 BARS",
                                    "VARY SUBTLE", "VARY MEDIUM", "VARY DRAMATIC", "A  BEFORE", "B  WITH TAKE", "COPY GROOVE"};
            const char* notes[] = {source, source, "TAP FOR 25 / 50 / 75 / 100", "TIMING AND VELOCITY",
                                   "FOLLOW SOURCE CHORDS", "APPEND 4 SONG SECTIONS", "TOUCH AND TIMING", "ADD ROLLS",
                                   "DEEPER SHIFTS AND ROLLS", "LAST RECORDING", "RESTORE RECORDING", "FROM CURRENT TRACK"};
            for (int i = 0; i < 12; ++i) {
                const Rect c = action(i);
                g.ruled_cell(c.x, c.y, c.w, c.h);
                if (i == last_ && flash_ > 0) g.reversed(c.x + 1, c.y + 1, c.w - 1, c.h - 1, flash_);
                g.text_fit(c.cx(), c.cy() - 9, c.w - 16, kSansBold, T.fs17, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, hex(T.text), labels[i]);
                g.text_fit(c.cx(), c.cy() + 12, c.w - 16, kSans, T.fs13, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, hex(T.text2), notes[i]);
            }
            g.legend(p.x + 4 * u, p.b() - 28, "VARY PROTECTS DOWNBEATS AND HELD STEPS  /  A AND B CHANGE THE CURRENT EDIT", hex(T.text2));
            return;
        }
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

    bool press(Frame& f, Pointer& p) override {
        const int id = p.id < 0 ? 0 : p.id % kPtr;
        down_[id] = Hit{};
        if (close_cell().contains(p.x, p.y)) { down_[id].kind = Hit::Close; return true; }
        if (create_tab().contains(p.x, p.y)) { down_[id].kind = Hit::Tab; return true; }
        if (create_) {
            for (int i = 0; i < 12; ++i) if (action(i).contains(p.x, p.y)) {
                const int t = f.m.ev.selected_track;
                down_[id] = {Hit::Action, i, t, f.m.ev.pattern, f.act.app().held_mask(t)};
                return true;
            }
            if (!panel().contains(p.x, p.y)) down_[id].kind = Hit::Outside;
            return true;
        }
        const int t = f.m.ev.selected_track;
        if (go(false).contains(p.x, p.y)) { down_[id] = {Hit::Quantize, 0, t, f.m.edit_pattern(t)}; return true; }
        if (go(true).contains(p.x, p.y)) { down_[id] = {Hit::Humanize, 0, t, f.m.edit_pattern(t)}; return true; }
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
        if ((k.kind == Hit::Quantize || k.kind == Hit::Humanize) &&
            (create_ || !visible || inert || k.track != t || t >= f.m.ev.track_count || k.pat != f.m.edit_pattern(t))) return;
        if (k.kind == Hit::Tab && create_tab().contains(p.x, p.y)) {
            create_ = !create_;
            if (create_ && source_ != 255 && (source_ == t || source_ >= f.m.ev.track_count)) source_ = t == 0 ? 1 : 0;
            for (Hit& other : down_) other = {};
            drag_ = -1;
            flash_ = 0;
            return;
        }
        switch (k.kind) {
        case Hit::Action: {
            const int n = f.m.ev.track_count;
            if (!create_ || k.track != t || t >= n || k.pat != f.m.ev.pattern || !action(k.i).contains(p.x, p.y)) break;
            last_ = k.i;
            flash_ = 1.f;
            const int src = source_ == 255 || source_ < n ? source_ : 0;
            if (k.i < 2) {
                const int next = ((src == 255 ? n : src) + (k.i == 0 ? n : 1)) % (n + 1);
                source_ = next == n ? 255 : next;
            }
            else if (k.i == 2) amount_ = amount_ % 100 + 25;
            else if (k.i == 3) f.act.cmd(Cmd::MusicCreate, t, amount_, kMusicGroove, src);
            else if (k.i == 4) f.act.cmd(Cmd::MusicCreate, t, 0, kMusicBass, src);
            else if (k.i == 5) f.act.cmd(Cmd::MusicCreate, t, 0, kMusicPhrase);
            else if (k.i <= 8) f.act.cmd(Cmd::MusicCreate, t, k.i - 5, kMusicVary, int16_t(k.held),
                                        int32_t(k.held >> 16), float(k.held >> 48));
            else if (k.i <= 10) f.act.cmd(Cmd::MusicCreate, t, 0, k.i == 9 ? kMusicBefore : kMusicAfter);
            else { f.act.cmd(Cmd::MusicCreate, t, 0, kMusicCopyGroove); source_ = 255; }
            break;
        }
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
        enum Kind : uint8_t { None, Close, Outside, Grid, Slide, Quantize, Humanize, Tab, Action } kind = None;
        int i = 0, track = 0, pat = 0;
        uint64_t held = 0;
    };
    bool create_ = false;
    int amount_ = 100, source_ = 0, last_ = -1;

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
