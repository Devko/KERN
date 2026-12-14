// KERN UI: the pad map over the main area (BACKLOG UI22): the 64 pads as an 8 x 8 ruled grid, row 1
// at the top as on the Force, each cell naming what that pad does now (pad_map.hpp builds it from the
// binding table). Roland, 2026-12-13: on the pages the pads work as a menu "can we have an overlay on
// the screen that shows what the buttons will do?"
//
// When it shows:
//   - by itself when the pads turn into a menu whose page does not show them (MASTER, RESAMPLE's page;
//     not MENU: PROJECTS, SET LIST, SETTINGS and FIND are their own pages), for motion.padmap.linger s after that and after every pad press since, so it stays while the
//     hand works the menu and gets out of the way when it stops;
//   - after motion.padmap.hold s of a TRACK, LAUNCH 1 / 2 or LAUNCH 4 / 5 hold (they change what the
//     pads do: a clip, a length, a scene), until the button comes up (UIC1; the modifiers have their
//     own overlay, overlays.cpp);
//   - pinned by a tap on the header's MODE cell (what the pads do), in any mode, until MODE or
//     CLOSE again. CLOSE (or MODE) puts the map that came by itself away until the pads change again.
// With SHIFT, DELETE, COPY, SELECT or EDIT held it shows that layer on the pads (the fine print turns
// into the layer's word, pads the layer does nothing to dim) and the held-modifier overlay stays away.
//
// Not on a G3 peek (a mode button held): the peek is for working that mode's page, which the map
// would cover. The map shows the mode the pads are in (SurfaceView.peek) whenever it is up.
//
// A touch on a cell presses that pad (the same Control the panel sends, through Actions::pad_down),
// so the map is also a touch menu: tap SET LIST on the screen.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/pad_map.hpp"
#include "ui/app/routing.hpp"
#include "ui/app/theme.hpp"

namespace kern::ui {
namespace {

class PadMapOverlay : public Widget {
public:
    void update(Frame& f) override {
        const Model& m = f.m;
        const SurfaceView& sv = m.sv;
        App& app = f.act.app();
        const double t = f.now;
        if (!m.engine) { set_up(app, false); fade(f); return; }

        // A press anywhere (SurfaceView v13): a pad keeps the map that came by itself up and flashes.
        if (m.ev.version >= 13) {
            if (!press_seen_) { press_seq_ = sv.press_seq; press_seen_ = true; }
            else if (sv.press_seq != press_seq_) {
                press_seq_ = sv.press_seq;
                any_press_t_ = t;
                const int pad = int(sv.last_control) - int(Control::Pad0);
                if (pad >= 0 && pad < 64) {
                    press_pad_ = pad;
                    press_t_ = t;
                    if (auto_until_ > t) auto_until_ = t + T.padmap_linger;
                }
            }
        }
        // The pads changed meaning under the hand (a press just before: MENU, MASTER, a MENU page
        // pad): a menu brings the map by itself; CLOSE no longer holds. A change no press made (the
        // UI starting on MENU, the demo's script) brings nothing.
        const uint32_t key = pad_layout_key(sv);
        if (key != key_) {
            key_ = key;
            dismissed_ = false;
            if (sv.peek == Mode::Menu) pinned_ = false;   // MENU's pages are shown by themselves: no pinned map left over from before
            auto_until_ = pads_are_menu(sv) && t - any_press_t_ < kPressToChange ? t + T.padmap_linger : -1;
        }
        // MODE (header): pin, or put away what is up.
        if (app.pad_map_taps() != taps_) {   // (on MENU the header cell lists the MENU pages instead: header.cpp)
            taps_ = app.pad_map_taps();
            if (up_) { pinned_ = false; dismissed_ = true; auto_until_ = -1; hold_dismissed_ = true; }
            else { pinned_ = true; dismissed_ = false; }
        }
        const bool auto_up = !dismissed_ && t < auto_until_;
        if (auto_up) f.keep_alive();   // the linger runs out without new data
        // A hold that changes the pads (TRACK, LAUNCH 1 / 2, LAUNCH 4 / 5): the map comes up after
        // motion.padmap.hold s and goes when the button does (UIC1, the owner 2026-12-14: "yes").
        const bool hold_now = pad_hold_active(sv);
        if (!hold_now) { hold_since_ = -1; hold_dismissed_ = false; }
        else if (hold_since_ < 0) hold_since_ = t;
        const bool hold_wait = hold_now && !hold_dismissed_ && t - hold_since_ < T.padmap_hold;
        if (hold_wait) f.keep_alive();
        const bool hold_up = hold_now && !hold_dismissed_ && !hold_wait;
        // The preset browser's sheet owns the main area and the pads while it is open.
        const bool show = (pinned_ || auto_up || hold_up) && sv.peek != Mode::Menu && !(m.ev.version >= 18 && m.ev.preset_browsing);
        set_up(app, show);
        if (show) {
            const Modifier layer = held_layer(sv);
            if (!shown_ || sv.peek != map_.mode || layer != map_.layer || t - built_t_ > 0.1 || press_t_ == t) {
                build_pad_map(m, sv.peek, layer, map_);
                nblocks_ = pad_blocks(map_, blocks_, 64);
                built_t_ = t;
            }
            if (!shown_) in_.snap(0);
            shown_ = true;
            in_.set(1.f);
        }
        fade(f);
        if (t - press_t_ < 4 * T.pulse_hand) f.keep_alive();
    }

    void draw(Frame& f) override {
        if (alpha_ < 0.01f || !shown_) return;
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const float M = T.ovp_margin, U = T.grid_unit;
        g.rect(rect.x, rect.y, rect.w, rect.h, hex(T.overlay_scrim, T.overlay_dim * alpha_));
        nvgSave(vg);
        nvgScissor(vg, rect.x, rect.y, rect.w, rect.h);
        nvgTranslate(vg, 0, Gfx::snap(-(1.f - std::min(in_.x, 1.f)) * T.overlay_slide));
        nvgGlobalAlpha(vg, alpha_);
        const Geo G = geo();
        g.rect(G.px, G.py, G.pw, G.ph, hex(T.bg));
        g.frame(G.px, G.py, G.pw, G.ph, T.rule_w, hex(T.rule));
        draw_title(f, G);
        // The grid: each block a ruled cell (left and top rules; the frame closes right and bottom).
        for (int b = 0; b < nblocks_; ++b) draw_block(f, G, blocks_[b]);
        g.frame(G.gx, G.gy, G.cw * 8, G.ch * 8, T.rule_w, hex(T.rule));
        draw_foot(f, G);
        (void)U;
        (void)M;
        nvgRestore(vg);
    }

    bool hittable() const override { return up_; }
    bool hit_test(float x, float y) const override { return up_ && rect.contains(x, y); }

    bool press(Frame& f, Pointer& p) override {
        if (!up_) return false;
        const Geo G = geo();
        if (p.x >= G.close_x && p.y >= G.py && p.y < G.py + T.padmap_title_h) return true;   // CLOSE, on release
        const int pad = pad_at(G, p.x, p.y);
        if (pad >= 0) {
            f.act.pad_down(pad);
            held_[p.id < 0 ? 0 : p.id % kPointers] = pad;
        }
        return true;   // the page under the map takes no touch while it is up
    }
    void release(Frame& f, Pointer& p) override {
        const int k = p.id < 0 ? 0 : p.id % kPointers;
        if (held_[k] >= 0) {
            f.act.pad_up(held_[k]);
            held_[k] = -1;
            return;
        }
        const Geo G = geo();
        if (!p.moved && p.x >= G.close_x && p.y >= G.py && p.y < G.py + T.padmap_title_h) {
            pinned_ = false;
            dismissed_ = true;
            auto_until_ = -1;
            hold_dismissed_ = true;
        }
    }

private:
    static constexpr int kPointers = 18;
    static constexpr double kPressToChange = 0.2;   // s from a press to the change it made (one view round trip)

    struct Geo {
        float px, py, pw, ph;   // the panel
        float gx, gy, cw, ch;   // the grid and one cell
        float close_x;          // CLOSE's left edge
    };
    Geo geo() const {
        const float M = T.ovp_margin, U = T.grid_unit;
        Geo G{};
        G.px = rect.x + M;
        G.py = rect.y + U;
        G.pw = rect.w - 2 * M;
        G.ph = rect.h - 2 * U;
        G.cw = std::floor((G.pw - 2 * M) / 8);
        G.gx = Gfx::snap(G.px + (G.pw - 8 * G.cw) * .5f);
        G.gy = G.py + T.padmap_title_h;
        G.ch = std::floor((G.ph - T.padmap_title_h - T.padmap_foot_h) / 8);
        G.close_x = G.px + G.pw - T.padmap_close_w;
        return G;
    }
    int pad_at(const Geo& G, float x, float y) const {
        const int c = int(std::floor((x - G.gx) / G.cw)), r = int(std::floor((y - G.gy) / G.ch));
        return c >= 0 && c < 8 && r >= 0 && r < 8 ? r * 8 + c : -1;
    }

    void set_up(App& app, bool up) {
        up_ = up;
        app.set_pad_map_up(up);
        if (!up) in_.set(0.f);
    }
    void fade(Frame& f) {
        if (in_.step(f.dt)) f.keep_alive();
        if (up_) alpha_ = std::clamp(in_.x, 0.f, 1.f);
        else if (alpha_ > 0) { alpha_ = std::max(0.f, alpha_ - f.dt / T.overlay_out); f.keep_alive(); }
        if (!up_ && alpha_ <= 0) shown_ = false;
    }

    // PADS as a reversed key cap (the held layer's key instead: DELETE red), the page, its one line,
    // CLOSE on the right.
    void draw_title(Frame& f, const Geo& G) {
        Gfx& g = f.g;
        const float U = T.grid_unit, M = T.ovp_margin;
        const bool layer = map_.layer != Modifier::None;
        const char* key = layer ? layer_name(map_.layer) : "PADS";
        const float kw = std::ceil((g.measure(kSansSemi, T.fs_ovp, key) + 4 * U) / U) * U, kh = T.ovp_cap_h;
        const float kx = G.px + M, ky = G.py + (T.padmap_title_h - kh) * .5f;
        if (map_.layer == Modifier::Delete) g.rect(kx, ky, kw, kh, hex(T.rec));
        else g.reversed(kx, ky, kw, kh);
        if (layer) g.hand(kx, ky, kw, kh);
        g.text_cap(kx + kw * .5f, ky + (kh - T.fs_ovp * T.cap_h) * .5f, kSansSemi, T.fs_ovp, NVG_ALIGN_CENTER, hex(T.ink), key);
        const float mid = ky + kh * .5f, tx = kx + kw + 2 * U;
        const float adv = g.text_cap(tx, mid - T.fs_ovp_title * T.cap_h * .5f, kSansBold, T.fs_ovp_title, NVG_ALIGN_LEFT,
                                     hex(T.text), map_.title);
        const float nx = tx + adv + 3 * U, nw = G.close_x - 2 * U - nx;
        if (nw > 40) {
            nvgSave(f.vg);
            nvgScissor(f.vg, nx, G.py, nw, T.padmap_title_h);
            g.text_fit(nx, mid, nw, kSans, T.fs16, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text2), map_.note);
            nvgRestore(f.vg);
        }
        // CLOSE: a ruled cell, a touch target the height of the title row.
        g.vrule(G.close_x, G.py + U, T.padmap_title_h - 2 * U);
        g.legend(G.close_x + T.padmap_close_w * .5f, mid - T.fs_legend * T.cap_h * .5f, pinned_ ? "UNPIN" : "CLOSE",
                 hex(T.text2), NVG_ALIGN_CENTER);
    }

    void draw_block(Frame& f, const Geo& G, const PadBlock& b) {
        Gfx& g = f.g;
        const float U = T.grid_unit;
        const float x = G.gx + float(b.col) * G.cw, y = G.gy + float(b.row) * G.ch;
        const float w = float(b.w) * G.cw, h = float(b.h) * G.ch;
        const int pad = b.row * 8 + b.col;
        const PadCell& c = map_.cell[pad];
        g.ruled_cell(x, y, w, h, Gfx::kEdgeL | Gfx::kEdgeT, hex(T.rule_faint), hex(T.bg, 0.f));
        const bool dim = c.layer_dim || c.tone == PadTone::Greyed;
        const bool layer = map_.layer != Modifier::None;
        const NVGcolor layer_ink = hex(map_.layer == Modifier::Delete ? T.rec : T.text);
        if (c.tone == PadTone::Field) {   // one surface over many pads: a printed field, its word large
            g.rect(x + 1, y + 1, w - 1, h - 1, hex(T.field, dim ? 0.4f : 1.f));
            g.text_cap(x + 2 * U, y + 2 * U, kSansBold, T.fs_padmap_field, NVG_ALIGN_LEFT, hex(dim ? T.faint : T.text2), c.name);
            g.text_fit(x + 2 * U, y + 2 * U + T.fs_padmap_field + U, w - 4 * U, kSans, T.fs16, NVG_ALIGN_LEFT | NVG_ALIGN_TOP,
                       layer && c.layer_act ? layer_ink : hex(T.text3), c.sub);
            return;
        }
        if (c.tone == PadTone::Empty) {
            pad_number(g, x, y, w, pad, hex(T.faint, 0.6f));
            return;
        }
        const bool rec = c.tone == PadTone::Record;
        float rev = c.on && !dim ? 1.f : 0.f;
        if (rev > 0) {
            if (rec) g.rect(x + 1, y + 1, w - 1, h - 1, hex(T.rec));
            else g.reversed(x + 1, y + 1, w - 1, h - 1);
        }
        if (c.colour >= 0 && !dim) g.rect(x + 1, y + 1, T.padmap_swatch, h - 1, track_col(c.colour));
        NVGcolor ink = dim ? hex(T.faint) : rec ? hex(T.rec) : c.tone == PadTone::Page ? hex(T.text) : hex(T.text);
        NVGcolor fine = dim ? hex(T.faint) : hex(T.text3);
        if (rev > 0) { ink = hex(T.ink); fine = hex(T.ink, 0.7f); }
        // Room for the pad's number in the top right corner beside the name.
        const float tx = x + T.padmap_swatch + 2 * U, tw = w - T.padmap_swatch - 5 * U;
        g.text_fit(tx, y + 1.5f * U + T.fs_padmap_name * .5f, tw, kSansSemi, T.fs_padmap_name, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, ink,
                   c.name);
        if (c.sub[0]) {
            const bool word = layer && c.layer_act && !c.layer_dim;
            g.text_fit(tx, y + h - 1.5f * U - T.fs_padmap_sub * .5f, tw, word ? kSansSemi : kSans, T.fs_padmap_sub,
                       NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, word && rev <= 0 ? layer_ink : fine, c.sub);
        }
        pad_number(g, x, y, w, pad, rev > 0 ? hex(T.ink, 0.5f) : hex(T.faint));
        if (c.queued && !dim) g.pending(x + 1, y + 1, w - 1, h - 1);
        float hand = c.cursor ? 1.f : 0.f;
        if (press_pad_ == pad) hand = std::max(hand, decay(float(f.now - press_t_), T.pulse_hand));
        if (hand > 0.01f) g.hand(x + 1, y + 1, w - 1, h - 1, hand);
    }

    // The pad's number (1-64, as the docs count them), small in the corner.
    static void pad_number(Gfx& g, float x, float y, float w, int pad, NVGcolor c) {
        char n[12];
        std::snprintf(n, sizeof n, "%d", pad + 1);
        g.text(x + w - T.grid_unit, y + T.grid_unit, kMono, T.fs11, NVG_ALIGN_RIGHT | NVG_ALIGN_TOP, c, n);
    }

    // The other layers on these pads ("SHIFT + PAD  latch the kill (again: off)") and the holds that
    // change them ("HOLD TRACK + PAD  launch its clip"; the one held now in ink), one after another,
    // wrapping onto a second line. The foot is two lines high; one line is centred in it.
    void draw_foot(Frame& f, const Geo& G) {
        Gfx& g = f.g;
        const float U = T.grid_unit;
        const float top = G.gy + 8 * G.ch, end = G.gx + 8 * G.cw, lh = T.padmap_foot_h * .5f;
        struct Item { char key[40]; const char* what; NVGcolor kc, wc; };
        Item items[12];
        int n = 0;
        for (int i = 0; i < map_.nlayers && n < 12; ++i) {
            Item& it = items[n++];
            std::snprintf(it.key, sizeof it.key, "%s + PAD", layer_name(map_.layers[i].mod));
            it.what = map_.layers[i].what;
            it.kc = hex(map_.layers[i].mod == Modifier::Delete ? T.rec : T.text3);
            it.wc = hex(T.text2);
        }
        for (int i = 0; i < map_.nholds && n < 12; ++i) {
            Item& it = items[n++];
            std::snprintf(it.key, sizeof it.key, "HOLD %s + PAD", map_.holds[i].key);
            it.what = map_.holds[i].what;
            it.kc = hex(map_.holds[i].active ? T.text : T.text3);
            it.wc = hex(map_.holds[i].active ? T.text : T.text2);
        }
        // Measure first: how many lines.
        float x = G.gx, widths[12];
        int line_of[12], lines = 1;
        for (int i = 0; i < n; ++i) {
            widths[i] = g.measure(kLegend, T.fs_legend, items[i].key) + U + g.measure(kSans, T.fs14, items[i].what) + 3 * U;
            if (x > G.gx && x + widths[i] > end) { ++lines; x = G.gx; }
            line_of[i] = lines - 1;
            x += widths[i];
        }
        nvgSave(f.vg);
        nvgScissor(f.vg, G.gx, top, end - G.gx, T.padmap_foot_h);
        x = G.gx;
        int cur = 0;
        for (int i = 0; i < n; ++i) {
            if (line_of[i] != cur) { cur = line_of[i]; x = G.gx; }
            if (cur > 1) break;   // a third line does not fit
            const float y = lines > 1 ? top + lh * (float(cur) + .5f) : top + T.padmap_foot_h * .5f;
            x += g.legend(x, y - T.fs_legend * T.cap_h * .5f, items[i].key, items[i].kc) + U;
            x += g.text(x, y, kSans, T.fs14, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, items[i].wc, items[i].what) + 3 * U;
        }
        nvgRestore(f.vg);
    }

    PadMap map_;
    PadBlock blocks_[64];
    int nblocks_ = 0;
    double built_t_ = -100;
    bool up_ = false, shown_ = false;
    float alpha_ = 0;
    Spring in_{0, T.sp_overlay};
    uint32_t key_ = 0;
    bool dismissed_ = false, pinned_ = false, hold_dismissed_ = false;
    double hold_since_ = -1;
    double auto_until_ = -1;
    bool press_seen_ = false;
    uint32_t press_seq_ = 0;
    int press_pad_ = -1;
    double press_t_ = -100, any_press_t_ = -100;
    uint32_t taps_ = 0;
    int held_[kPointers] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
};

}  // namespace

Widget* make_pad_map(Widget& parent) { return parent.add<PadMapOverlay>(); }

}  // namespace kern::ui
