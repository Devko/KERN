// KERN UI: the pattern sheet. Long press a pattern (grid, CHAIN) -> "Name and colour": a sheet rises
// from the bottom with the name large in the pattern's colour, the sixteen palette swatches and a
// touch keyboard (keys >= 75 px: uppercase, digits, space, '-'; 8 characters, the engine's limit).
// A swatch applies at once (SetPatternColour: the pads, the grid and NOW / NEXT follow while the
// sheet is open); the name is sent on DONE (SetPatternName); CANCEL restores the colour.
//
// Naming is screen-only (08 §7: "things only the screen does"); nothing here is needed to play.
//
// The instrument panel (look.panel): a ruled sheet on the ground, the name large in ink with the
// pattern's ID swatch, DONE a reversed cell, the colours as one ruled row (the chosen one held by
// crop marks), the keyboard as a ruled key grid of ten columns (a pressed key reverses and decays).
//
// Track names (docs/concept/24-track-names.md, EngineView v38): the same sheet renames a track
// ("Rename" in a track lane's long-press menu on CLIP, a long press on a MIXER strip's name, a tap on
// the track's name on SOUND, which EDIT + track select opens from the panel). Track mode has no
// colours and no kits: the keys sit under the name field and the sheet starts lower. Up to 11
// characters; the field starts with the user's name, or empty with what the track shows now (its
// preset's name or T<n>) faint. DONE sends Cmd::SetTrackName; an empty name gives the track back
// its preset's name or number.
//
// KS3 (SQ10, EngineView v34; docs/concept/21-kits-and-sections.md): under the colours, the kit row:
// the 16 kits as ruled cells, the one the pattern's bank (its letter, A..P) plays reversed, the kit
// heard with the play mark, kits some bank plays in ink, the others faint (tapped, one starts as a
// copy of the bank's kit, as on the panel). A tap gives the bank that kit at once (KitSet; the
// playing bank's sound changes now); CANCEL gives it back its kit. The title line says what the
// bank plays and with how many banks it shares it.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/theme.hpp"
#include "personalities/step/song_view.hpp"

namespace kern::ui {
namespace {

constexpr int kPatternMax = kPatternNameLen - 1;   // 8
constexpr int kTrackMax = kNameLen - 1;            // 11
const float& kSheetY = T.sheet_y;                  // top of the sheet when open
const float &kKeyW = T.sheet_key_w, &kKeyH = T.sheet_key_h, &kKeyGap = T.sheet_key_gap;
const float &kSwatch = T.sheet_swatch, &kSwatchGap = T.sheet_swatch_gap;

// Keyboard rows. '<' = delete, '_' = space.
constexpr const char* kRows[4] = {"1234567890", "QWERTYUIOP", "ASDFGHJKL-", "ZXCVBNM_<"};

struct Key {
    Rect r;
    char c;
};

}  // namespace

class PatternSheet : public Widget {
public:
    bool hittable() const override { return open_; }

    void open(const Model& m, int p) {
        track_ = -1;
        kNameMax = kPatternMax;
        pattern_ = pattern_slot(p);
        std::snprintf(name_, sizeof name_, "%s", m.pattern_named(pattern_) ? m.pattern_name(pattern_) : "");
        len_ = int(std::strlen(name_));
        colour_ = colour0_ = seen_ = m.pattern_colour(pattern_);
        kit0_ = song_view::has_kits(m.ev) ? song_view::pattern_kit(m.ev, pattern_) : -1;
        open_ = true;
        visible = true;
        k_.set(1);
        layout_keys();
    }

    // Track mode: the track's name (24-track-names.md).
    void open_track(const Model& m, int t) {
        if (t < 0 || t >= m.ev.track_count || t >= kMaxTracks) return;
        const TrackView& tv = m.ev.tracks[t];
        track_ = t;
        kNameMax = kTrackMax;
        std::snprintf(shown_, sizeof shown_, "%s", tv.name);
        std::snprintf(name_, sizeof name_, "%s", tv.named ? tv.name : "");
        len_ = int(std::strlen(name_));
        colour_ = colour0_ = seen_ = tv.colour % 16;
        kit0_ = -1;
        open_ = true;
        visible = true;
        k_.set(1);
        layout_keys();
    }

    void layout() override { layout_keys(); }

    void update(Frame& f) override {
        if (!visible) return;
        // The colour can change from elsewhere while the sheet is open (hold the pattern pad + jog):
        // follow it.
        if (open_ && track_ >= 0) {
            if (track_ >= f.m.ev.track_count) close(f, false);   // the bank went away under it
            else colour_ = f.m.ev.tracks[track_].colour % 16;
        } else if (open_ && f.m.pattern_colour(pattern_) != seen_) {
            seen_ = f.m.pattern_colour(pattern_);
            if (seen_ != colour_) { colour_ = seen_; sw_.snap(0); sw_.set(1); }
        }
        if (k_.step(f.dt)) f.keep_alive();
        if (pop_.step(f.dt)) f.keep_alive();
        if (sw_.step(f.dt)) f.keep_alive();
        if (!open_ && k_.x < 0.01f) visible = false;
        if (open_) f.keep_alive();   // the cursor blinks
    }

    void draw(Frame& f) override {
        if (!visible) return;
        if (panel_look()) { draw_panel(f); return; }
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const float k = std::clamp(k_.x, 0.f, 1.05f);
        const float oy = (1.f - k) * (th::H - top() + 20);
        g.rect(0, 0, th::W, th::H, hex(T.shadow, 0.55f * std::min(k, 1.f)));
        nvgSave(vg);
        nvgTranslate(vg, 0, oy);
        const NVGcolor pc = track_col(colour_);
        const float y0 = top();
        g.glow_rect(0, y0, th::W, th::H - y0 + 40, T.r18, T.glow30, scale_alpha(pc, 0.18f));
        g.rrect(0, y0, th::W, th::H - y0 + 40, T.r18, hex(T.sheet_bg));
        g.rect(0, y0 + 18, th::W, 1, hex(T.light, 0.0f));
        g.rrect(th::W / 2 - 30, y0 + 8, 60, 4, T.r2, hex(T.faint));   // grabber

        // Title and the name field.
        char slot[kNameLen + 4];
        if (track_ >= 0) std::snprintf(slot, sizeof slot, "%s", shown_);
        else pattern_label(slot, sizeof slot, pattern_);
        if (track_ >= 0) g.textf(24, y0 + 38, kSansBold, T.fs14, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "TRACK %d", track_ + 1);
        else g.textf(24, y0 + 38, kSansBold, T.fs14, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "PATTERN %s", slot);
        const Rect field{24, y0 + 54, 640, 84};
        g.rrect(field.x, field.y, field.w, field.h, T.r12, hex(T.well));
        g.rrect_stroke(field.x, field.y, field.w, field.h, T.r12, T.sw2, scale_alpha(pc, 0.7f));
        g.rrect(field.x + 16, field.y + 16, 8, field.h - 32, T.r4, pc);
        const char* shown = len_ ? name_ : slot;
        const float tx = field.x + 44;
        nvgSave(vg);
        // The last character typed pops in.
        const float tw_before = len_ > 1 ? g.measure(kMonoBold, T.fs52, name_, name_ + len_ - 1) : 0.f;
        if (len_) {
            g.text(tx, field.cy() + 2, kMonoBold, T.fs52, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, pc, name_, name_ + len_ - 1);
            const float s = pop_.x;
            const float cx = tx + tw_before;
            nvgTranslate(vg, cx, field.cy() + 2);
            nvgScale(vg, s, s);
            g.text(0, 0, kMonoBold, T.fs52, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, pc, name_ + len_ - 1, name_ + len_);
        } else {
            g.text(tx, field.cy() + 2, kMonoBold, T.fs52, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), shown);
        }
        nvgRestore(vg);
        const float tw = len_ ? g.measure(kMonoBold, T.fs52, name_) : 0.f;
        const bool blink = std::fmod(f.now, 1.0) < 0.6;
        if (blink && len_ < kNameMax) g.rect(tx + tw + 4, field.y + 18, 4, field.h - 36, hex(T.text));
        g.textf(field.r() - 18, field.cy(), kMonoBold, T.fs16, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE,
                hex(len_ >= kNameMax ? T.warn : T.text3), "%d/%d", len_, kNameMax);
        // CANCEL and DONE.
        button(g, cancel_, "CANCEL", hex(T.raised), hex(T.text));
        g.glow_rect(done_.x, done_.y, done_.w, done_.h, T.r12, T.glow16, scale_alpha(pc, 0.35f));
        button(g, done_, "DONE", pc, hex(T.ink));

        // Swatches: the selected one rises with a white ring.
        if (track_ < 0) g.text(24, swatch_y_ - 16, kSansBold, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "COLOUR");
        for (int i = 0; i < 16 && track_ < 0; ++i) {
            const Rect r = swatch(i);
            const bool on = i == colour_;
            const float lift = on ? sw_.x : 0.f;
            if (on) g.glow_rect(r.x, r.y - 6 * lift, r.w, r.h, T.r10, T.glow14, scale_alpha(track_col(i), 0.5f));
            g.rrect(r.x + 3, r.y + 3 - 6 * lift, r.w - 6, r.h - 6, T.r10, track_col(i));
            if (on) g.rrect_stroke(r.x, r.y - 6 * lift, r.w, r.h, T.r12, T.sw3, hex(T.light));
        }

        // Keys.
        const double now = f.now;
        for (int i = 0; i < nkeys_; ++i) {
            const Key& key = keys_[i];
            const float hit = decay(float(now - key_t_[i]), T.pulse_key);
            const Rect r = key.r;
            const bool wide = key.c == '_' || key.c == '<';
            const bool disabled = key.c != '<' && len_ >= kNameMax;
            NVGcolor bgc = wide ? hex(T.raised) : hex(T.key_bg);
            bgc = mix(bgc, pc, 0.55f * hit);
            const float s = 1.f - 0.05f * hit;
            nvgSave(vg);
            nvgTranslate(vg, r.cx(), r.cy());
            nvgScale(vg, s, s);
            nvgTranslate(vg, -r.cx(), -r.cy());
            if (hit > 0.02f) g.glow_rect(r.x, r.y, r.w, r.h, T.r10, T.glow14, scale_alpha(pc, 0.4f * hit));
            g.rrect(r.x, r.y, r.w, r.h, T.r10, bgc);
            const NVGcolor tc = disabled ? hex(T.text3) : hex(T.text);
            if (key.c == '_') g.text(r.cx(), r.cy() + 1, kSansBold, T.fs17, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, tc, "SPACE");
            else if (key.c == '<') g.text(r.cx(), r.cy() + 1, kSansBold, T.fs17, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, tc, "DELETE");
            else {
                const char str[2] = {key.c, 0};
                g.text(r.cx(), r.cy() + 2, kSansBold, T.fs30, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, tc, str);
            }
            nvgRestore(vg);
        }
        nvgRestore(vg);
        if (hit_any(now)) f.keep_alive();
    }

    bool press(Frame& f, Pointer& p) override {
        if (!open_) return false;
        if (p.y < top()) { close(f, false); return true; }   // outside: cancel
        if (track_ < 0 && panel_look() && kit0_ >= 0 && song_view::has_kits(f.m.ev))
            for (int i = 0; i < kKits; ++i)
                if (kit_cell(i).contains(p.x, p.y)) {   // KS3: the bank plays kit i
                    kit_t_[i] = f.now;
                    f.act.cmd(Cmd::KitSet, 0, 0, 0, pattern_kit_bank(pattern_), i);
                    return true;
                }
        for (int i = 0; i < 16 && track_ < 0; ++i)
            if (swatch(i).contains(p.x, p.y)) {
                colour_ = i;
                sw_.snap(0);
                sw_.set(1);
                f.act.cmd(Cmd::SetPatternColour, 0, 0, 0, pattern_, i);
                return true;
            }
        const float reach = panel_look() ? 0.f : kKeyGap / 2;   // the panel's keys abut: the cell is the target
        for (int i = 0; i < nkeys_; ++i)
            if (keys_[i].r.inset(-reach).contains(p.x, p.y)) { type(f, i); return true; }
        if (done_.contains(p.x, p.y)) { close(f, true); return true; }
        if (cancel_.contains(p.x, p.y)) { close(f, false); return true; }
        return true;   // the sheet swallows touches
    }

private:
    void type(Frame& f, int i) {
        key_t_[i] = f.now;
        const char c = keys_[i].c;
        if (c == '<') {
            if (len_ > 0) name_[--len_] = 0;
            return;
        }
        if (len_ >= kNameMax) return;
        if (c == '_' && len_ == 0) return;   // no leading space
        name_[len_++] = c == '_' ? ' ' : c;
        name_[len_] = 0;
        pop_.snap(1.35f);
        pop_.set(1.f);
    }

    void close(Frame& f, bool commit) {
        open_ = false;
        k_.set(0);
        if (commit && track_ >= 0) {   // 24: "" gives the track back its preset's name or number
            while (len_ > 0 && name_[len_ - 1] == ' ') name_[--len_] = 0;
            f.act.send(track_name_command(track_, name_));
            char t[48];
            if (len_) std::snprintf(t, sizeof t, "Track %d is %s", track_ + 1, name_);
            else std::snprintf(t, sizeof t, "Track %d: name cleared", track_ + 1);
            f.act.toast(t);
            return;
        }
        if (track_ >= 0) return;   // CANCEL: nothing was sent
        if (commit) {
            // Trailing spaces are not part of a name. An empty name returns the slot's default.
            while (len_ > 0 && name_[len_ - 1] == ' ') name_[--len_] = 0;
            uint8_t b[8] = {};
            for (int i = 0; i < len_ && i < 8; ++i) b[i] = uint8_t(name_[i]);
            const uint32_t lo = uint32_t(b[0]) | uint32_t(b[1]) << 8 | uint32_t(b[2]) << 16 | uint32_t(b[3]) << 24;
            const uint32_t hi = uint32_t(b[4]) | uint32_t(b[5]) << 8 | uint32_t(b[6]) << 16 | uint32_t(b[7]) << 24;
            float hf;
            std::memcpy(&hf, &hi, 4);
            f.act.cmd(Cmd::SetPatternName, 0, 0, 0, pattern_, int(lo), hf);
            char t[48];
            char slot[8];
            pattern_label(slot, sizeof slot, pattern_);
            std::snprintf(t, sizeof t, "%s is %s", slot, len_ ? name_ : slot);
            f.act.toast(t);
        } else {
            if (colour_ != colour0_) f.act.cmd(Cmd::SetPatternColour, 0, 0, 0, pattern_, colour0_);
            if (kit0_ >= 0 && song_view::pattern_kit(f.m.ev, pattern_) != kit0_)   // KS3: its kit back
                f.act.cmd(Cmd::KitSet, 0, 0, 0, pattern_kit_bank(pattern_), kit0_);
        }
    }

    static void button(Gfx& g, const Rect& r, const char* label, NVGcolor bg, NVGcolor fg) {
        g.rrect(r.x, r.y, r.w, r.h, T.r12, bg);
        g.text(r.cx(), r.cy() + 1, kSansBold, T.fs20, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, fg, label);
    }

    // Track mode drops the sheet by the colour (and panel: kit) rows it does not have.
    float top() const {
        if (panel_look()) return T.sheetp_y + (track_ >= 0 ? T.sheetp_swatch_h + T.sheetp_kit_h + 3 * T.grid_unit : 0.f);
        return kSheetY + (track_ >= 0 ? kSwatch + 36 : 0.f);
    }

    Rect swatch(int i) const {
        if (panel_look()) {
            const float m = T.ovp_margin, w = (th::W - 2 * m) / 16;
            return {m + float(i) * w, swatch_y_, w, T.sheetp_swatch_h};
        }
        const float total = 16 * kSwatch + 15 * kSwatchGap;
        const float x = (th::W - total) / 2 + float(i) * (kSwatch + kSwatchGap);
        return {x, swatch_y_, kSwatch, kSwatch};
    }

    // KS3: the kit row (panel), 16 cells on the colour row's columns.
    Rect kit_cell(int i) const {
        const float m = T.ovp_margin, w = (th::W - 2 * m) / kKits;
        return {m + float(i) * w, kits_y_, w, T.sheetp_kit_h};
    }

    bool hit_any(double now) const {
        for (int i = 0; i < nkeys_; ++i) if (now - key_t_[i] < 0.4) return true;
        return false;
    }

    void layout_keys() {
        if (panel_look()) { layout_panel(); return; }
        const float y0 = top();
        cancel_ = {th::W - 24 - 2 * 170 - 12, y0 + 58, 170, 76};
        done_ = {th::W - 24 - 170, y0 + 58, 170, 76};
        swatch_y_ = y0 + 174;
        const float ky = track_ >= 0 ? y0 + 160 : swatch_y_ + kSwatch + 22;
        nkeys_ = 0;
        for (double& t : key_t_) t = -10;
        for (int r = 0; r < 4; ++r) {
            const char* row = kRows[r];
            const int n = int(std::strlen(row));
            float w = 0;
            for (int i = 0; i < n; ++i) w += (row[i] == '_' ? 2.2f * kKeyW : row[i] == '<' ? 1.6f * kKeyW : kKeyW) + kKeyGap;
            w -= kKeyGap;
            float x = (th::W - w) / 2;
            for (int i = 0; i < n && nkeys_ < kMaxKeys; ++i) {
                const float kw = row[i] == '_' ? 2.2f * kKeyW : row[i] == '<' ? 1.6f * kKeyW : kKeyW;
                keys_[nkeys_++] = Key{{x, ky + float(r) * (kKeyH + kKeyGap), kw, kKeyH}, row[i]};
                x += kw + kKeyGap;
            }
        }
    }

    // The panel: name field and CANCEL / DONE on one row, the colour row, then the ten-column key
    // grid (the last row: Z..M, SPACE over two columns, DELETE), all on the 8 px grid.
    void layout_panel() {
        const float U = T.grid_unit, m = T.ovp_margin, y0 = top(), bw = T.sheetp_btn_w, rh = 10 * U;
        done_ = {th::W - m - bw, y0 + 5 * U, bw, rh};
        cancel_ = {done_.x - bw, y0 + 5 * U, bw, rh};
        field_ = {m, y0 + 5 * U, cancel_.x - 2 * m, rh};
        swatch_y_ = field_.b() + 2 * U;
        kits_y_ = swatch_y_ + T.sheetp_swatch_h + U;   // KS3: the kit row under the colours
        const float kw = T.sheetp_key_w, kh = T.sheetp_key_h;
        const float ky = track_ >= 0 ? field_.b() + 2 * U : kits_y_ + T.sheetp_kit_h + 2 * U;
        const float x0 = std::round((th::W - 10 * kw) / 2 / U) * U;
        nkeys_ = 0;
        for (double& t : key_t_) t = -10;
        for (int r = 0; r < 4; ++r) {
            const char* row = kRows[r];
            float x = x0;
            for (int i = 0; row[i] && nkeys_ < kMaxKeys; ++i) {
                const float w = row[i] == '_' ? 2 * kw : kw;
                keys_[nkeys_++] = Key{{x, ky + float(r) * kh, w, kh}, row[i]};
                x += w;
            }
        }
    }

    void draw_panel(Frame& f) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const float k = std::clamp(k_.x, 0.f, 1.05f), U = T.grid_unit, y0 = top();
        const float oy = Gfx::snap((1.f - k) * (th::H - y0 + 2 * U));
        g.rect(0, 0, th::W, th::H, hex(T.overlay_scrim, T.overlay_dim * std::min(k, 1.f)));
        nvgSave(vg);
        nvgTranslate(vg, 0, oy);
        g.rect(0, y0, th::W, th::H - y0 + 4 * U, hex(T.bg));
        g.hrule(0, y0, th::W);
        const NVGcolor pc = track_col(colour_), ink = hex(T.text), ink2 = hex(T.text2), ink3 = hex(T.text3);
        char slot[kNameLen + 4];
        if (track_ >= 0) std::snprintf(slot, sizeof slot, "%s", shown_);
        else pattern_label(slot, sizeof slot, pattern_);
        char title[64];   // SQ3: the bank of 16 (A-B .. O-P) the slot is in, as the grids' selectors
        const int bk = pattern_bank_of(pattern_);
        std::snprintf(title, sizeof title, "PATTERN %s \xC2\xB7 BANK %c%c \xC2\xB7 NAME, COLOUR%s", slot, char('A' + 2 * bk), char('B' + 2 * bk),
                      song_view::has_kits(f.m.ev) ? " AND KIT" : "");
        if (track_ >= 0)   // 24: what an empty name gives back
            std::snprintf(title, sizeof title, "TRACK %02d \xC2\xB7 NAME \xC2\xB7 EMPTY: %s", track_ + 1,
                          f.m.ev.tracks[track_].named ? "PRESET OR NUMBER" : shown_);
        g.legend(T.ovp_margin, y0 + 2 * U, title);
        if (track_ < 0 && song_view::has_kits(f.m.ev)) {   // KS3: what the pattern's letter plays
            const int letter = pattern_kit_bank(pattern_), kit = song_view::bank_kit(f.m.ev, letter);
            const int shared = song_view::banks_on_kit(f.m.ev, kit) - 1;
            char kt[64];
            if (shared > 0) std::snprintf(kt, sizeof kt, "%c PLAYS KIT %d \xC2\xB7 WITH %d MORE BANK%s", char('A' + letter), kit + 1, shared, shared == 1 ? "" : "S");
            else std::snprintf(kt, sizeof kt, "%c PLAYS KIT %d", char('A' + letter), kit + 1);
            g.legend(th::W - T.ovp_margin, y0 + 2 * U, kt, ink2, NVG_ALIGN_RIGHT);
        }
        // The name field: a ruled cell, the ID swatch, the name large in ink, the cursor, the count.
        const Rect& fr = field_;
        g.ruled_cell(fr.x, fr.y, fr.w, fr.h, Gfx::kEdgeAll, hex(T.rule), hex(T.field));
        const float big = T.fs_sheet_name, cap = big * T.cap_h, cy = fr.y + (fr.h - cap) * .5f;
        g.rect(fr.x + 2 * U, cy, 2 * U, cap, pc);
        const float tx = fr.x + 6 * U;
        if (len_) {
            const float before = len_ > 1 ? g.measure(kSansBold, big, name_, name_ + len_ - 1) : 0.f;
            g.text(tx, cy + cap, kSansBold, big, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink, name_, name_ + len_ - 1);
            nvgSave(vg);   // the last character typed pops in
            nvgTranslate(vg, tx + before, cy + cap);
            nvgScale(vg, pop_.x, pop_.x);
            g.text(0, 0, kSansBold, big, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink, name_ + len_ - 1, name_ + len_);
            nvgRestore(vg);
        } else {
            g.text_cap(tx, cy, kSansBold, big, NVG_ALIGN_LEFT, hex(T.faint), slot);
        }
        const float tw = len_ ? g.measure(kSansBold, big, name_) : 0.f;
        if (std::fmod(f.now, 1.0) < 0.6 && len_ < kNameMax) g.rect(Gfx::snap(tx + tw + U / 2), cy, T.rule_heavy * 2, cap, ink);
        char count[8];
        std::snprintf(count, sizeof count, "%d/%d", len_, kNameMax);
        g.text(fr.r() - 2 * U, fr.b() - 2 * U, kMono, T.fs13, NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE, len_ >= kNameMax ? ink : ink3, count);
        // CANCEL a ruled cell, DONE reversed (the action that commits).
        g.ruled_cell(cancel_.x, cancel_.y, cancel_.w, cancel_.h, Gfx::kEdgeT | Gfx::kEdgeB | Gfx::kEdgeL);
        g.text_cap(cancel_.cx(), cancel_.cy() - T.fs22 * T.cap_h * .5f, kSansSemi, T.fs22, NVG_ALIGN_CENTER, ink2, "CANCEL");
        g.reversed(done_.x, done_.y, done_.w, done_.h);
        g.text_cap(done_.cx(), done_.cy() - T.fs22 * T.cap_h * .5f, kSansSemi, T.fs22, NVG_ALIGN_CENTER, hex(T.ink), "DONE");
        // Colours: one ruled row of ID swatches; the chosen one held by crop marks.
        for (int i = 0; i < 16 && track_ < 0; ++i) {
            const Rect r = swatch(i);
            g.ruled_cell(r.x, r.y, r.w, r.h, Gfx::kEdgeT | Gfx::kEdgeB | Gfx::kEdgeL | (i == 15 ? Gfx::kEdgeR : 0));
            g.rect(Gfx::snap(r.x + 2 * U), r.y + 2 * U, Gfx::snap(r.r() - 2 * U) - Gfx::snap(r.x + 2 * U), r.h - 4 * U, track_col(i));
            if (i == colour_) g.hand(r.x + U, r.y + U, r.w - 2 * U, r.h - 2 * U, std::clamp(sw_.x, 0.f, 1.f), 0.f, T.hand_arm, ink);
        }
        if (track_ < 0) draw_kits_panel(f);
        // The key grid: each key a ruled cell; a key just pressed reverses and decays.
        const double now = f.now;
        for (int i = 0; i < nkeys_; ++i) {
            const Key& key = keys_[i];
            const Rect r = key.r;
            const bool last_col = r.r() >= keys_[nkeys_ - 1].r.r() - 1, last_row = i >= nkeys_ - 9;
            g.ruled_cell(r.x, r.y, r.w, r.h, Gfx::kEdgeL | Gfx::kEdgeT | (last_col ? Gfx::kEdgeR : 0) | (last_row ? Gfx::kEdgeB : 0));
            const float hit = decay(float(now - key_t_[i]), T.pulse_key);
            g.reversed(r.x + 1, r.y + 1, r.w - 1, r.h - 1, hit);
            const bool disabled = key.c != '<' && len_ >= kNameMax;
            const NVGcolor tc = Gfx::rev_ink(disabled ? hex(T.faint) : key.c == '_' || key.c == '<' ? ink2 : ink, hit);
            if (key.c == '_' || key.c == '<') {
                g.text_cap(r.cx(), r.cy() - T.fs20 * T.cap_h * .5f, kSansSemi, T.fs20, NVG_ALIGN_CENTER, tc, key.c == '_' ? "SPACE" : "DELETE");
            } else {
                const char str[2] = {key.c, 0};
                g.text_cap(r.cx(), r.cy() - T.fs30 * T.cap_h * .5f, kSansSemi, T.fs30, NVG_ALIGN_CENTER, tc, str);
            }
        }
        nvgRestore(vg);
        if (hit_any(now)) f.keep_alive();
    }

    // KS3: the kit row. The bank's kit reversed, the heard one with the play mark, kits in use in
    // ink, the rest faint (the title says NAME, COLOUR AND KIT).
    void draw_kits_panel(Frame& f) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const float U = T.grid_unit;
        const bool ok = song_view::has_kits(m.ev);
        const int mine = ok ? song_view::pattern_kit(m.ev, pattern_) : -1, live = song_view::kit_live(m.ev);
        for (int i = 0; i < kKits; ++i) {
            const Rect r = kit_cell(i);
            g.ruled_cell(r.x, r.y, r.w, r.h, Gfx::kEdgeB | Gfx::kEdgeL | (i == kKits - 1 ? Gfx::kEdgeR : 0));
            const float hit = decay(float(f.now - kit_t_[i]), T.pulse_key);
            const float rev = i == mine ? 1.f : hit;
            g.reversed(r.x + 1, r.y, r.w - 1, r.h - 1, rev);
            const bool used = ok && song_view::kit_used(m.ev, i);
            const NVGcolor c = Gfx::rev_ink(hex(!ok ? T.faint : used ? T.text : T.text3), rev);
            char n[8];
            std::snprintf(n, sizeof n, "%d", i + 1);
            const float adv = g.text_cap(r.x + 2 * U, r.cy() - T.fs20 * T.cap_h * .5f, kMonoBold, T.fs20, NVG_ALIGN_LEFT, c, n);
            if (ok && i == live) play_mark(f.vg, r.x + 2 * U + adv + U + 2, r.cy(), c);
        }
        if (ok) for (int i = 0; i < kKits; ++i) if (f.now - kit_t_[i] < 0.4) f.keep_alive();
    }
    static void play_mark(NVGcontext* vg, float x, float y, NVGcolor c) {
        nvgBeginPath(vg);
        nvgMoveTo(vg, x - 3, y - 4);
        nvgLineTo(vg, x + 4, y);
        nvgLineTo(vg, x - 3, y + 4);
        nvgClosePath(vg);
        nvgFillColor(vg, c);
        nvgFill(vg);
    }

    static constexpr int kMaxKeys = 48;
    Key keys_[kMaxKeys];
    double key_t_[kMaxKeys] = {};
    int nkeys_ = 0;
    Rect cancel_, done_, field_;
    float swatch_y_ = 0, kits_y_ = 0;
    int kit0_ = -1;                 // KS3: the bank's kit when the sheet opened (-1: an engine without kits)
    double kit_t_[kKits] = {};      // a kit cell just tapped (reverses and decays)
    bool open_ = false;
    int pattern_ = 0, colour_ = 0, colour0_ = 0, seen_ = 0, len_ = 0;
    int track_ = -1;                // 24: >= 0 renames this track (no colours, no kits)
    int kNameMax = kPatternMax;     // the mode's limit: 8 (pattern) or 11 (track)
    char name_[kNameLen + 1] = {};
    char shown_[kNameLen] = {};     // what the track shows now (the empty field's faint text)
    Spring k_{0, T.sp_sheet};
    Spring pop_{1, T.sp_pop_sheet};
    Spring sw_{1, T.sp_pop};
};

Widget* make_pattern_sheet(Widget& parent) {
    PatternSheet* s = parent.add<PatternSheet>();
    s->rect = {0, 0, th::W, th::H};
    s->visible = false;
    s->layout();
    return s;
}

void open_pattern_sheet(Widget* sheet, const Model& m, int pattern) {
    static_cast<PatternSheet*>(sheet)->open(m, pattern);
}

void open_track_sheet(Widget* sheet, const Model& m, int track) {
    static_cast<PatternSheet*>(sheet)->open_track(m, track);
}

}  // namespace kern::ui
