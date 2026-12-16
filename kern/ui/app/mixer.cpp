// KERN UI: MIXER. A channel strip per track of the current bank (fader, meter, M/S) and the master
// (stereo meter, master parameters, scope). Faders follow the Q-Links in MIXER mode; dragging a fader
// on the screen turns that Q-Link (the same path as the hardware).
//
// Graphite & Light (spikes/ui-look, mock mixer.html): each strip is a slab with a track-colour cap
// on its top edge that glows with the level; pan is a recessed bipolar bar with a centre detent,
// sends are two rings, the fader a light metal cap in a recessed slot on a console dB scale shared
// by every meter on the page. The Q-Link band lies across the eight strips at the addressed row.
//
// The instrument panel (look.panel; spikes/ui-look-2/panel/README.md), a console: eight 120 px
// columns, each a stack of ruled cells (ID numeral, name and machine; PAN as a bipolar scale; SEND
// A / B as scales; LEVEL as a vertical engraved dB scale with the fader cap as an ink mark beside
// two flat meters; the dB readout; M and S as full cells, reversed when on, amber framed while they
// wait for the line). The selected channel carries an ink tab on its top edge. The row the Q-Links
// address has its legend reversed in every column; a touched Q-Link or a finger is the hand (crop
// marks). The master column (MASTER BUS) on the right: peak readout, the stereo meter lying flat,
// the eight master FX as 160 x 88 cells in Q-Link order, MASTER 2 (WARMTH) and the scope. D4
// (saved.hpp): the saved value as a hollow box on the selected channel's scales and the master's.
//
// The effect slots (25 §6, FX5; EngineView v45): MIXER's KNOBS reaches SEND C and SEND D, and the
// strips' two send rows then show SEND C / D (the row on the Q-Links reversed). In MASTER, with a
// RETURN or MASTER FX bank on the Q-Links, the MASTER FX block shows that slot's knobs; the cell
// beside WARMTH lists the returns and master slots (type, LEVEL or MIX, BYP / FULL),
// the one on the Q-Links reversed, and a tap on one opens its type sheet (fx_view.cpp).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "machines.hpp"
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/feedback_fx.hpp"
#include "ui/app/fx_view.hpp"
#include "ui/app/knobs.hpp"
#include "ui/app/perform_bank.hpp"
#include "ui/app/saved.hpp"
#include "ui/app/theme.hpp"
#include "ui/app/touch.hpp"

namespace kern::ui {
namespace {

// Console dB scale: dB -> 0 (top) .. 1 (bottom) of the travel, piecewise like a printed fader
// scale, so -6 / -12 / -24 / -48 sit where a hand expects them. Faders and meters share it.
constexpr float kScaleDb[7] = {6, 0, -6, -12, -24, -48, -96};
constexpr float kScalePos[7] = {0, .13f, .29f, .45f, .65f, .87f, 1};
constexpr float kTicks[5] = {0, -6, -12, -24, -48};

float db_pos(float db) {
    if (db >= kScaleDb[0]) return 0;
    for (int i = 1; i < 7; ++i)
        if (db >= kScaleDb[i])
            return kScalePos[i - 1] + (kScalePos[i] - kScalePos[i - 1]) * (db - kScaleDb[i - 1]) / (kScaleDb[i] - kScaleDb[i - 1]);
    return 1;
}
float pos_db(float p) {
    if (p <= 0) return kScaleDb[0];
    for (int i = 1; i < 7; ++i)
        if (p <= kScalePos[i])
            return kScaleDb[i - 1] + (kScaleDb[i] - kScaleDb[i - 1]) * (p - kScalePos[i - 1]) / (kScalePos[i] - kScalePos[i - 1]);
    return kScaleDb[6];
}
// Fader value (0..1, level_text: 40 log10(v / 0.8) dB) <-> scale position; and meter peaks.
float fader_db(float v) { return v < 0.001f ? -120.f : 40.f * std::log10(v / 0.8f); }
float fader_pos(float v) { return db_pos(fader_db(v)); }
float pos_fader(float p) { return p >= 0.999f ? 0.f : std::clamp(0.8f * std::pow(10.f, pos_db(p) / 40.f), 0.f, 1.f); }
float peak_db(float a) { return a < 1e-5f ? -120.f : 20.f * std::log10(a); }
// How hot a peak is, 0 below -12 dB .. 1 at -3 dB: meters and caps give light from here.
float heat(float a) { return smoothstep(-12.f, -3.f, peak_db(a)); }

void db_text(char* out, std::size_t n, float db) {
    if (db < -90.f) std::snprintf(out, n, "-inf");
    else if (std::fabs(db) < 0.05f) std::snprintf(out, n, "0.0");
    else std::snprintf(out, n, db > 0 ? "+%.1f" : "%.1f", double(db));
}


// MIXER's page (SurfaceView.mixer_page: LEVEL, PAN, SEND A-D) and the strip row it addresses: SEND C
// and D (v45) take the send rows, which then show C / D.
inline int mix_page(const Model& m) { return m.sv.mixer_page < 6 ? m.sv.mixer_page : 0; }
inline int mix_row(int page) { return page >= 4 ? page - 2 : page; }
inline bool mix_cd(int page) { return page >= 4; }

// Rows of a channel strip, top to bottom; the row the Q-Links address (SurfaceView.mixer_page,
// KNOBS cycles it) is lit across all eight strips by a band that slides between rows.
struct Drag {
    int strip = -1, what = 0;
    float v0 = 0;
    DragTarget t;   // what it changes, and its Q-Link while the knobs address it (touch.hpp)
    DragAcc acc;    // past the slop: a drag, not a tap
};
Drag start(int strip, int what, float v0) {
    Drag d;
    d.strip = strip;
    d.what = what;
    d.v0 = v0;
    return d;
}

struct Rows {
    float pan_y, send_y, fader_y, fader_b;
    static inline const float &kPanH = T.mixer_pan_h, &kSendH = T.mixer_send_h;
};

// LV42, the clip indicator: a strip that went over 0 dBFS keeps a red cap on its meters until it is touched.
inline bool over_track(const Model& m, int t) { return m.ev.version >= 67 && t >= 0 && t < 64 && (m.ev.over_tracks >> t & 1u) != 0; }
inline bool over_master(const Model& m) { return m.ev.version >= 67 && m.ev.over_master != 0; }

class Mixer : public Widget {
public:
    Mixer() {
        for (auto& row : val_) for (Spring& v : row) v = Spring(0, T.sp_value);
        master_view_ = make_master_view(*this);
        master_view_->visible = false;
        group_view_ = make_group_view(*this);   // FX11: MIXER's GROUP page
        group_view_->visible = false;
        capture_view_ = make_capture_view(*this);   // RS3, IL3
        capture_view_->visible = false;
    }
    bool hittable() const override { return true; }
    void layout() override {
        // A dB scale column on the left of the strips, the master on the right.
        const float x0 = T.pad + T.mixer_scale_w;
        tracks_ = {x0, rect.y + T.pad, T.mixer_tracks_r - x0, rect.h - 2 * T.pad};
        master_ = {T.mixer_tracks_r + T.pad, rect.y + T.pad, rect.w - T.mixer_tracks_r - 2 * T.pad, rect.h - 2 * T.pad};
        master_view_->rect = group_view_->rect = capture_view_->rect = {rect.x, rect.y, 8 * T.mix_strip_w, rect.h};
    }
    // MASTER mode (the panel, an engine with the performance mixer): the strips give way to what
    // the MASTER pads and MASTER 2 do (master_view.cpp).
    static bool master_view_on(const Model& m) { return panel_look() && m.sv.peek == Mode::Master && perf_mixer_view(m.ev); }
    // MIXER's GROUP page (the seventh tab; v47): the group buses take the strips' columns (group_view.cpp).
    static bool group_view_on(const Model& m) { return panel_look() && m.ev.version >= 59 && m.sv.peek == Mode::Mixer && m.sv.mixer_page == 6; }
    // RESAMPLE's page (SHIFT + MASTER: knob_page 11) shows CAPTURE in MASTER's place (capture_view.cpp).
    static bool capture_view_on(const Model& m) { return master_view_on(m) && m.ev.version >= 59 && m.sv.knob_page == 11; }
    static bool reference_on(const Model& m) {
        return panel_look() && m.ev.version >= 72 && !master_view_on(m) && !group_view_on(m);
    }
    Rect strip(int i) const { return tracks_.col(i, 8, 8); }
    Rows rows() const {
        Rows r;
        r.pan_y = tracks_.y + 62;
        r.send_y = r.pan_y + Rows::kPanH;
        r.fader_y = r.send_y + Rows::kSendH + 36;
        r.fader_b = tracks_.b() - 124;
        return r;
    }
    // The fader's slot, centred 46 px into the strip; the cap travels over its height.
    Rect fader(int i) const {
        const Rect s = strip(i);
        const Rows r = rows();
        return {s.x + 26, r.fader_y, 40, r.fader_b - r.fader_y};
    }
    Rect pan_bar(int i) const {
        const Rect s = strip(i);
        return {s.x + 14, rows().pan_y + 28, s.w - 28, 6};
    }
    // The band behind row `page`: y and height; and where its "Q1-Q8 · ROW" label sits.
    // A master ring's cell (MIXER, the master column): two columns beside the stereo meter, four
    // rows over the fader's height; the cell is its hit area (about 54 x 73 px).
    Rect master_cell(int k) const {
        const Rows rw = rows();
        const float gx = master_.x + 52 + 2 * 14 + 20, colw = (master_.r() - 8 - gx) / 2;
        const float top = rw.fader_y - 16, pitch = (rw.fader_b + 8 - top) / 4;
        return {gx + colw * float(k % 2), top + pitch * float(k / 2), colw, pitch};
    }
    void band(int page, float& y, float& h) const {
        const Rows r = rows();
        switch (page & 3) {
        case 1: y = r.pan_y - 4; h = Rows::kPanH + 2; break;
        case 2: case 3: y = r.send_y - 2; h = Rows::kSendH + 2; break;
        default: y = r.fader_y - 36; h = r.fader_b - r.fader_y + 84; break;
        }
    }
    static float band_label_off(int page) {
        // On the band's top line; on the sends, the line of the SEND A / B labels.
        return (page & 3) >= 2 ? Rows::kSendH - 8 : 16;
    }
    void update(Frame& f) override {
        const Model& m = f.m;
        if (!reference_on(m)) ref_panel_ = false;
        for (int i = 0; i < 8; ++i) {
            const int t = m.bank_first_track() + i;
            if (meter_[i].step(t < m.ev.track_count ? m.ev.tracks[t].meter : 0.f, f.dt)) f.keep_alive();
            const bool cd = mix_cd(mix_page(m)) && m.ev.version >= 45;   // the send rows show SEND C / D
            const float target[4] = {m.ev.tracks[t].level, m.ev.pan[t], cd ? float(m.ev.send_cd[0][t]) / 127.f : m.ev.send[0][t],
                                     cd ? float(m.ev.send_cd[1][t]) / 127.f : m.ev.send[1][t]};
            for (int k = 0; k < 4; ++k) {
                val_[k][i].set(target[k]);
                if (val_[k][i].step(f.dt)) f.keep_alive();
            }
        }
        for (int c = 0; c < 2; ++c) if (mm_[c].step(m.ev.master_meter[c], f.dt)) f.keep_alive();
        const bool mixer_knobs = knob_target(m.sv) == KnobTarget::Mixer;
        const int page = mix_row(mix_page(m));
        float y, h;
        band(page, y, h);
        if (band_k_.x < 0.01f) {
            band_y_.snap(y); band_h_.snap(h); label_y_.snap(band_label_off(page));
            spot_x_.snap(page == 3 ? 1.f : 0.f);
        }
        band_y_.set(y);
        band_h_.set(h);
        label_y_.set(band_label_off(page));
        band_k_.set(mixer_knobs ? 1.f : 0.f);
        level_k_.set(page == 0 ? 1.f : 0.f);
        spot_k_.set(page >= 2 ? 1.f : 0.f);
        if (page >= 2) spot_x_.set(page == 3 ? 1.f : 0.f);
        bool moving = false;
        for (Spring* s : {&band_y_, &band_h_, &band_k_, &label_y_, &level_k_, &spot_k_, &spot_x_}) moving |= s->step(f.dt);
        if (moving) f.keep_alive();
        // The hand frame slides to the selected strip (TRACK SELECT); off this bank it fades.
        const int sel = int(m.ev.selected_track) - m.bank_first_track();
        const bool vis = sel >= 0 && sel < kBankTracks && m.ev.selected_track < m.ev.track_count;
        if (hand_.update(vis ? strip(sel) : Rect{}, vis, f.now, f.dt)) f.keep_alive();
        // The panel: the selected channel's ink tab slides; a restore answers where it landed.
        if (vis) { if (tab_k_.x < 0.01f) tab_x_.snap(float(sel)); tab_x_.set(float(sel)); }
        tab_k_.set(vis ? 1.f : 0.f);
        const bool tab_moving = tab_x_.step(f.dt);
        if (tab_k_.step(f.dt) || tab_moving) f.keep_alive();
        rx_.update(m, f.now);
        if (rx_.live(f.now)) f.keep_alive();
        capture_view_->visible = capture_view_on(m);
        master_view_->visible = master_view_on(m) && !capture_view_->visible;
        group_view_->visible = !master_view_->visible && !capture_view_->visible && group_view_on(m);
        Widget::update(f);
    }

    void draw(Frame& f) override {
        if (panel_look()) { draw_panel(f); return; }
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const bool any_solo = m.any_solo();
        const bool mixer_knobs = knob_target(m.sv) == KnobTarget::Mixer;
        const int page = mix_row(mix_page(m));
        const uint8_t touched = mixer_knobs ? m.sv.qlink_touched : 0;
        const Rows rw = rows();
        const float bk = band_k_.x;
        const float fh = rw.fader_b - rw.fader_y;
        auto scale_y = [&](float db) { return rw.fader_y + fh * db_pos(db); };

        // Layer 1: the strip slabs (muted / not soloed strips recede). One shadow under the whole
        // bank (the gaps are dark anyway), then each strip's face.
        g.shadow(tracks_.x, tracks_.y, tracks_.w, tracks_.h, T.r14, T.shadow_blur, T.shadow_dy, T.shadow_a);
        for (int i = 0; i < 8; ++i) {
            const int t = m.bank_first_track() + i;
            const Rect s = strip(i);
            if (t >= m.ev.track_count) { g.recess(s.x, s.y, s.w, s.h, T.r14); continue; }
            const TrackView& tv = m.ev.tracks[t];
            const bool sel = m.ev.selected_track == t;
            nvgSave(vg);
            nvgGlobalAlpha(vg, dim(tv, any_solo));
            {
                const float lift = sel ? 0.4f : 0.f;
                const NVGpaint p = nvgLinearGradient(vg, 0, s.y, 0, s.b(), brighten(hex(T.slab_hi), 0.06f * lift),
                                                     brighten(hex(T.slab_lo), 0.04f * lift));
                nvgBeginPath(vg);
                nvgRoundedRect(vg, s.x, s.y, s.w, s.h, T.r14);
                nvgFillPaint(vg, p);
                nvgFill(vg);
                g.sheen(s.x, s.y, s.w, s.h, T.r14, T.sheen * (1.f + lift));
            }
            if (sel) {   // the selected strip: the track's light falls in from the top
                const NVGcolor tc = track_col(tv.colour);
                const float th = s.h * .22f;
                const NVGpaint p = nvgLinearGradient(vg, 0, s.y, 0, s.y + th, scale_alpha(tc, 0.15f), scale_alpha(tc, 0));
                nvgBeginPath(vg);
                nvgRoundedRect(vg, s.x, s.y, s.w, th, T.r14);
                nvgFillPaint(vg, p);
                nvgFill(vg);
            }
            nvgRestore(vg);
        }

        // Layer 2: the Q-Link band at the addressed row, across the bank and the dB scale; the
        // touched strips light their part of it.
        if (bk > 0.01f) {
            const float bx = T.pad, bw = tracks_.r() + 6 - bx, by = band_y_.x, bh = band_h_.x;
            const NVGpaint p = nvgLinearGradient(vg, 0, by, 0, by + std::min(bh, 44.f), hex(T.light, 0.10f * bk),
                                                 hex(T.light, 0.045f * bk));
            nvgBeginPath(vg);
            nvgRoundedRect(vg, bx, by, bw, bh, T.r14);
            nvgFillPaint(vg, p);
            nvgFill(vg);
            g.sheen(bx, by, bw, bh, T.r14, 0.10f * bk);
            for (int i = 0; i < 8; ++i) {
                const int t = m.bank_first_track() + i;
                if (t >= m.ev.track_count) continue;
                const Rect s = strip(i);
                const NVGcolor tc = track_col(m.ev.tracks[t].colour);
                // SEND A / B share a row: a spot slides to the addressed ring.
                if (spot_k_.x > 0.01f) {
                    const float sw = s.w / 2 - 4;
                    g.rrect(s.x + 4 + spot_x_.x * sw, by + 3, sw, bh - 6, T.r10, hex(T.light, 0.05f * bk * spot_k_.x));
                }
                if (touched >> i & 1u) {
                    g.glow_rect(s.x, by, s.w, bh, T.r14, T.glow14, scale_alpha(tc, 0.20f * bk));
                    g.rrect(s.x, by, s.w, bh, T.r14, hex(T.light, 0.05f * bk));
                    g.rrect_stroke(s.x, by, s.w, bh, T.r14, T.sw1_5, hex(T.light, 0.5f * bk));
                }
                if (level_k_.x > 0.01f)
                    g.textf(s.r() - 12, by + 16, kMonoBold, T.fs10, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE,
                            hex(T.text2, bk * level_k_.x), "Q%d", i + 1);
            }
        }

        // The console dB scale, left of the first strip.
        const float sx = tracks_.x - 6;
        for (float d : kTicks) {
            char txt[8];
            std::snprintf(txt, sizeof txt, "%d", int(d));
            g.text(sx, scale_y(d), kMono, T.fs10, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(d == 0 ? T.text2 : T.text3), txt);
        }
        g.label(sx, rw.fader_b + 12, T.fs10, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.text3), "dB");

        // The recessed slots of every strip (pan bars, fader slots, meter tracks) and the scale
        // ticks, batched: one fill each instead of a few per strip.
        nvgBeginPath(vg);
        for (int i = 0; i < 8; ++i) {
            if (m.bank_first_track() + i >= m.ev.track_count) continue;
            const Rect pb = pan_bar(i), fr = fader(i);
            nvgRoundedRect(vg, pb.x, pb.y, pb.w, pb.h, T.r3);
            nvgRoundedRect(vg, fr.cx() - 3, fr.y - 4, 6, fr.h + 8, T.r3);
            for (int c = 0; c < 2; ++c) nvgRoundedRect(vg, strip(i).x + 78 + float(c) * 7, fr.y, 5, fr.h, T.r2_5);
        }
        nvgFillColor(vg, hex(T.recess));
        nvgFill(vg);
        for (int zero = 0; zero < 2; ++zero) {
            nvgBeginPath(vg);
            for (int i = 0; i < 8; ++i) {
                if (m.bank_first_track() + i >= m.ev.track_count) continue;
                const float fx = fader(i).cx();
                for (float d : kTicks) {
                    if ((d == 0) != (zero == 1)) continue;
                    const float y = scale_y(d);
                    nvgRect(vg, fx - 16, y, 7, 1);
                    nvgRect(vg, fx + 9, y, 7, 1);
                }
            }
            nvgFillColor(vg, hex(zero ? T.text3 : T.tick));
            nvgFill(vg);
        }

        // Layer 3: strip contents.
        for (int i = 0; i < 8; ++i) {
            const int t = m.bank_first_track() + i;
            if (t >= m.ev.track_count) continue;
            const Rect s = strip(i);
            const TrackView& tv = m.ev.tracks[t];
            const NVGcolor tc = track_col(tv.colour);
            const bool sel = m.ev.selected_track == t, hot = touched >> i & 1u;
            const bool muted = tv.mute || (any_solo && !tv.solo);
            const float pan = std::clamp(val_[1][i].x, 0.f, 1.f);
            // The meter pair: the track's peak (post fader) split by the pan (balance law).
            const float pk = meter_[i].level;
            const float lr[2] = {pk * std::min(1.f, 2.f * (1.f - pan)), pk * std::min(1.f, 2.f * pan)};
            const float heat_k = heat(pk);
            char txt[16];
            nvgSave(vg);
            nvgGlobalAlpha(vg, dim(tv, any_solo));

            // Colour cap on the top edge: glows with the signal.
            {
                const float cx = s.x + 14, cw = 34, ch = 4;
                if (!muted && pk > 1e-3f)
                    g.glow_rect(cx, s.y, cw, ch, T.r2, T.glow12, scale_alpha(tc, 0.25f + 0.6f * heat_k));
                g.rrect(cx, s.y, cw, ch, T.r2, mix(tc, hex(T.light), 0.25f * heat_k));
            }
            g.textf(s.r() - 12, s.y + 18, kMonoBold, T.fs10, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.text3), "%d", t + 1);
            g.text_fit(s.x + 14, s.y + 27, s.w - 40, kSansBold, T.fs18, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE,
                       hex(sel ? T.light : T.text), tv.name);
            g.label(s.x + 14, s.y + 47, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), machine_label(tv.machine));
            if (const int gi = m.ev.group_of[t]; gi > 0)   // FX11: the group bus the track plays into
                g.textf(s.r() - 12, s.y + 47, kMonoBold, T.fs10, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.text2), "G%d", gi);

            // PAN: a recessed bipolar bar from the centre detent. The first strip gives its row
            // label to the band's while the band is on that row.
            const bool band_on0 = i == 0 && bk > 0.5f;
            const float ly = rw.pan_y + 12;
            if (!(band_on0 && page == 1)) g.label(s.x + 14, ly, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "PAN");
            pan_text(txt, sizeof txt, pan);
            g.text(s.r() - 14, ly, kMonoBold, T.fs13, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE,
                   hex(std::fabs(pan - .5f) > 0.003f || (mixer_knobs && page == 1) ? T.text : T.text3), txt);
            const Rect pb = pan_bar(i);
            const float pv = (pan - .5f) * pb.w, pcx = pb.cx();
            if (std::fabs(pv) > 0.5f) {
                const NVGpaint p = nvgLinearGradient(vg, 0, pb.y + 1, 0, pb.b() - 1, tc, scale_alpha(tc, 0.7f));
                nvgBeginPath(vg);
                nvgRoundedRect(vg, pcx + std::min(0.f, pv), pb.y + 1, std::fabs(pv), pb.h - 2, T.r2);
                nvgFillPaint(vg, p);
                nvgFill(vg);
            }
            g.rrect(pcx - 1, pb.y - 5, 2, pb.h + 10, T.r1_5, hex(T.badge_off_text));
            {
                const float hx = pcx + pv - 2.5f, hy = pb.y - 4, hw = 5, hh = pb.h + 8;
                g.shadow(hx, hy, hw, hh, T.r2_5, T.shadow_blur * .25f, T.shadow_dy * .25f, T.float_a);
                if (hot && page == 1) g.glow_rect(hx, hy, hw, hh, T.r2_5, T.glow8, hex(T.light, 0.5f));
                const NVGpaint p = nvgLinearGradient(vg, 0, hy, 0, hy + hh, hex(T.light), hex(T.key_white));
                nvgBeginPath(vg);
                nvgRoundedRect(vg, hx, hy, hw, hh, T.r2_5);
                nvgFillPaint(vg, p);
                nvgFill(vg);
            }

            // SEND A / B: rings in the track colour, the value inside.
            for (int k = 0; k < 2; ++k) {
                const float v = std::clamp(val_[2 + k][i].x, 0.f, 1.f);
                const float rcx = k == 0 ? s.x + 31 : s.r() - 31, rcy = rw.send_y + 26;
                RingStyle rs;
                rs.value = rs.base = v;
                rs.colour = tc;
                rs.emphasis = hot && page == 2 + k ? 1.f : 0.f;
                draw_ring(g, rcx, rcy, 18, T.sw3, rs);
                std::snprintf(txt, sizeof txt, "%d", int(std::lround(v * 100.f)));
                g.text(rcx, rcy + 1, kMonoBold, T.fs12, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
                       hex(mixer_knobs && page == 2 + k ? T.text : T.text2), txt);
                if (!(band_on0 && page >= 2))
                    g.label(rcx, rw.send_y + band_label_off(2) - 2, T.fs10, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
                            hex(mixer_knobs && page == 2 + k ? T.text2 : T.text3), k == 0 ? "SEND A" : "SEND B");
            }

            // LEVEL: the recessed slot on the console scale, the track-colour groove under the cap.
            const Rect fr = fader(i);
            const float fx = fr.cx();
            const float lv = std::clamp(val_[0][i].x, 0.f, 1.f);
            const float cy = fr.y + fr.h * fader_pos(lv);
            if (fr.b() - cy > 1) {
                const NVGpaint p = nvgLinearGradient(vg, 0, cy, 0, fr.b(), scale_alpha(tc, 0.55f), scale_alpha(tc, 0.18f));
                nvgBeginPath(vg);
                nvgRoundedRect(vg, fx - 2, cy, 4, fr.b() - cy + 2, T.r2);
                nvgFillPaint(vg, p);
                nvgFill(vg);
            }
            // The meter pair, light when hot, with a peak-hold tick across both.
            const float mx = s.x + 78;
            for (int c = 0; c < 2; ++c) {
                const float bx = mx + float(c) * 7;
                if (lr[c] < 1e-4f) continue;
                const float top = scale_y(peak_db(lr[c]));
                if (fr.b() - top < 1) continue;
                const float hk = heat(lr[c]);
                if (hk > 0.01f) g.glow_rect(bx, top, 5, fr.b() - top, T.r2_5, T.glow10, scale_alpha(tc, 0.6f * hk));
                const NVGpaint p = nvgLinearGradient(vg, 0, top, 0, top + std::max(12.f, (fr.b() - top) * .5f),
                                                     mix(tc, hex(T.light), 0.7f * hk), scale_alpha(tc, 0.55f + 0.2f * hk));
                nvgBeginPath(vg);
                nvgRoundedRect(vg, bx, top, 5, fr.b() - top, T.r2_5);
                nvgFillPaint(vg, p);
                nvgFill(vg);
            }
            if (meter_[i].hold > 1e-4f) {
                const float hy = scale_y(peak_db(meter_[i].hold));
                const float hh = heat(meter_[i].hold);
                if (hh > 0.01f) g.glow_rect(mx - 1, hy - 1, 14, 2, T.r1_5, T.glow6, hex(T.light, 0.6f * hh));
                g.rrect(mx - 1, hy - 1, 14, 2, T.r1_5, mix(hex(T.key_white), hex(T.light), hh));
            }
            if (over_track(m, t)) {   // LV42: it went over 0 dBFS; a touch on the strip clears it
                g.glow_rect(mx - 1, fr.y - 8, 14, 5, T.r1_5, T.glow6, hex(T.clip, 0.7f));
                g.rrect(mx - 1, fr.y - 8, 14, 5, T.r1_5, hex(T.clip));
            }
            // The cap: light metal, a groove line in the track colour.
            {
                const float kx = fx - 19, ky = cy - 13, kw = 38, kh = 26;
                g.shadow(kx, ky, kw, kh, T.r7, T.shadow_blur * .6f, T.shadow_dy * .9f, T.float_a);
                if (hot && page == 0) g.glow_rect(kx, ky, kw, kh, T.r7, T.glow12, scale_alpha(tc, 0.6f));
                const NVGpaint p = nvgLinearGradient(vg, 0, ky, 0, ky + kh, hex(T.invert), brighten(hex(T.control), -0.12f));
                nvgBeginPath(vg);
                nvgRoundedRect(vg, kx, ky, kw, kh, T.r7);
                nvgFillPaint(vg, p);
                nvgFill(vg);
                g.sheen(kx, ky, kw, kh, T.r7, 0.9f);
                g.rect(kx + 3, ky + kh - 2, kw - 6, 1, hex(T.shadow, 0.15f));
                g.rrect(fx - 11, cy - 1.5f, 22, 3, T.r1_5, tc);
            }
            // dB value under the fader.
            {
                db_text(txt, sizeof txt, fader_db(lv));
                const float vw = g.measure(kMonoBold, T.fs18, txt), uw = g.measure(kSansSemi, T.fs10, "dB");
                const float x0 = s.cx() - (vw + 4 + uw) / 2, y = rw.fader_b + 27;
                g.text(x0, y, kMonoBold, T.fs18, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE,
                       hex(sel || (mixer_knobs && page == 0) ? T.light : T.text), txt);
                g.text(x0 + vw + 4, y + 2, kSansSemi, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "dB");
            }
            nvgRestore(vg);

            // M / S: on = bright neutral, pending = amber outline and light.
            const float by = s.b() - 52, bw = 44, bh = 36;
            badge(g, s.x + 12, by, bw, bh, "M", tv.mute, m.ev.pending_mute >> t & 1u, muted);
            badge(g, s.r() - 12 - bw, by, bw, bh, "S", tv.solo, m.ev.pending_solo >> t & 1u, muted);
            // A mute or solo landing (on the line when it waited): a ring of light bursts from its badge.
            const Feedback& rx = f.act.app().fx();
            for (int k = 0; k < rx.count(); ++k) {
                const Receipt& r = rx.at(k);
                if (r.track != t || !rx.live(r)) continue;
                const bool m_ = r.kind == Rx::MuteLand || r.kind == Rx::MuteCancel;
                const float bx = m_ ? s.x + 12 : s.r() - 12 - bw;
                if (r.kind == Rx::MuteLand || r.kind == Rx::SoloLand)
                    fx_badge_land(g, Cell{bx, by, bw, bh, T.r10}, r.quantized, rx.age(r), -1.f, 0, 0);
                else if (r.kind == Rx::MuteCancel || r.kind == Rx::SoloCancel)
                    fx_cancel(g, Cell{bx, by, bw, bh, T.r10}, rx.age(r));   // the amber pending mark collapses
            }
        }
        hand_.draw(g, T.r14, f.now);

        // The band's label, on top: "Q1-Q8 · ROW".
        if (bk > 0.01f) {
            const float lx = T.pad + 10, ly = band_y_.x + label_y_.x;
            g.glow_circle(lx + 3, ly, 3, T.glow6, hex(T.light, 0.6f * bk));
            g.circle(lx + 3, ly, 3, hex(T.light, bk));
            float x = lx + 12;
            x += g.text(x, ly + 0.5f, kMonoBold, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text, bk), "Q1\xE2\x80\x93Q8");
            x += g.text(x + 4, ly, kSansBold, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3, bk), "\xC2\xB7") + 8;
            g.label(x, ly, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text, bk), mixer_page_name(page));
        }

        draw_master(f, scale_y);
        draw_input_monitor(f);
    }

    template <class ScaleY>
    void draw_master(Frame& f, ScaleY scale_y) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const Rows rw = rows();
        const Rect r = master_;
        g.slab(r.x, r.y, r.w, r.h, T.r14, 0.f);
        {   // a little light from the top: the brightest slab on the page
            const NVGpaint p = nvgRadialGradient(vg, r.cx(), r.y, 0, r.w * .9f, hex(T.light, 0.05f), hex(T.light, 0));
            nvgBeginPath(vg);
            nvgRoundedRect(vg, r.x, r.y, r.w, r.w * .9f, T.r14);
            nvgFillPaint(vg, p);
            nvgFill(vg);
        }
        const float pk = std::max(mm_[0].level, mm_[1].level), hk = heat(pk);
        if (pk > 1e-3f) g.glow_rect(r.x + 16, r.y, 44, 4, T.r2, T.glow12, hex(T.light, 0.3f + 0.4f * hk));
        g.rrect(r.x + 16, r.y, 44, 4, T.r2, hex(T.invert));
        g.text(r.x + 16, r.y + 27, kSansBold, T.fs18, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.light), "MASTER");
        g.label(r.x + 16, r.y + 47, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "OUT 1\xC2\xB7" "2 \xC2\xB7 STEREO");
        draw_input_entry(f);

        // Scope, in a recess.
        const Rect sc{r.x + 14, r.y + 70, r.w - 28, 92};
        g.recess(sc.x, sc.y, sc.w, sc.h, T.r10);
        g.rect(sc.x + 4, sc.cy(), sc.w - 8, 1, hex(T.line));
        for (int q = 1; q < 4; ++q) g.rect(sc.x + sc.w * float(q) / 4, sc.y + 6, 1, sc.h - 12, hex(T.cell));
        g.label(sc.x + 8, sc.y + 11, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.faint), "SCOPE");
        // The trace with a soft halo; the halo follows every fourth point (cheap, it is blurred).
        auto trace = [&](int stride) {
            nvgBeginPath(vg);
            for (int i = 0; i < 256; i += stride) {
                const float x = sc.x + 6 + (sc.w - 12) * float(i) / 255.f;
                const float y = sc.cy() - std::clamp(m.ev.scope[i], -1.f, 1.f) * (sc.h / 2 - 10);
                if (i == 0) nvgMoveTo(vg, x, y); else nvgLineTo(vg, x, y);
            }
        };
        trace(4);
        nvgStrokeColor(vg, hex(T.light, 0.12f));
        nvgStrokeWidth(vg, T.sw6);
        nvgStroke(vg);
        trace(1);
        nvgStrokeColor(vg, hex(T.control));
        nvgStrokeWidth(vg, T.sw1_6);
        nvgStroke(vg);

        // The big stereo meter on the page's dB scale.
        const float fy = rw.fader_y, fb = rw.fader_b, mx = r.x + 52, bw = 14;
        for (float d : kTicks) {
            char txt[8];
            std::snprintf(txt, sizeof txt, "%d", int(d));
            const float y = scale_y(d);
            g.text(r.x + 42, y, kMono, T.fs10, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(d == 0 ? T.text2 : T.text3), txt);
            g.rect(mx - 7, y, 4, 1, hex(d == 0 ? T.text3 : T.faint));
        }
        for (int c = 0; c < 2; ++c) {
            const float bx = mx + float(c) * (bw + 4);
            g.recess(bx, fy, bw, fb - fy, T.r5);
            const float lv = mm_[c].level;
            if (lv > 1e-4f) {
                const float top = scale_y(peak_db(lv));
                if (fb - top > 1) {
                    g.glow_rect(bx, top, bw, fb - top, T.r5, T.glow12, hex(T.light, 0.12f + 0.2f * heat(lv)));
                    const NVGpaint p = nvgLinearGradient(vg, 0, top, 0, fb, hex(T.light), hex(T.control, 0.28f));
                    nvgBeginPath(vg);
                    nvgRoundedRect(vg, bx, top, bw, fb - top, T.r5);
                    nvgFillPaint(vg, p);
                    nvgFill(vg);
                }
            }
            if (mm_[c].hold > 1e-4f) {
                const float hy = scale_y(peak_db(mm_[c].hold));
                g.glow_rect(bx - 1, hy - 1, bw + 2, 2, T.r1_5, T.glow6, hex(T.light, 0.7f));
                g.rrect(bx - 1, hy - 1, bw + 2, 2, T.r1_5, hex(T.light));
            }
            g.label(bx + bw / 2, fb + 12, T.fs10, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, hex(T.text3), c ? "R" : "L");
        }
        if (over_master(m)) {   // LV42: the limiter took 5.5 dB or more off a block; a touch on the column clears it
            g.glow_rect(mx - 1, fy - 8, 2 * bw + 6, 5, T.r1_5, T.glow6, hex(T.clip, 0.7f));
            g.rrect(mx - 1, fy - 8, 2 * bw + 6, 5, T.r1_5, hex(T.clip));
        }
        if (m.ev.version >= 41) {   // WM15: the limiter's gain reduction, hanging from the top, 0-12 dB
            const float bx = mx + 2.f * (bw + 4) + 4, gw = 8;
            g.recess(bx, fy, gw, fb - fy, T.r5);
            const float gr = std::clamp(m.ev.master_gr, 0.f, 12.f);
            if (gr > 0.05f) {
                const float hgt = (fb - fy) * gr / 12.f;
                g.rrect(bx, fy, gw, hgt, T.r5, hex(m.ev.master_gr_warn ? T.rec : T.text2));
            }
            g.label(bx + gw / 2, fb + 12, T.fs10, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
                    hex(m.ev.master_gr_warn ? T.rec : T.text3), "GR");
        }

        // Master parameters (the master FX: delay, reverb, filter, comp ...), two columns in Q-Link
        // order beside the meter. Over them, where their Q-Links are: lit "ON Q-LINKS" in MASTER,
        // else the button that puts them there.
        const bool master_knobs = m.sv.peek == Mode::Master;
        const Rect c0 = master_cell(0);
        if (master_knobs)
            g.label(r.r() - 16, c0.y - 10, T.fs10, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.knob_master), "ON Q-LINKS");
        else
            g.label(r.r() - 16, c0.y - 10, T.fs10, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.text3), "PRESS MASTER: Q-LINKS");
        for (int k = 0; k < 8; ++k) {
            const ParamView& pv = m.ev.master[k];
            const Rect cell = master_cell(k);
            const float colw = cell.w, cx = cell.cx(), cy = cell.y + 18;
            const bool hand = drags_.holds(master_drag(m, k));
            const int q = master_knobs ? master_knob_of(m.sv.master_bank ? 1 : 0, MasterKnob::Master, k) : -1;   // WM7
            const bool touched = hand || (q >= 0 && (m.sv.qlink_touched >> q & 1u));
            if (hand) g.rrect_stroke(cell.x + .5f, cell.y - 4.5f, cell.w - 1, cell.h - 1, T.r8, T.sw1_5, hex(T.light, T.touch_ring));
            RingStyle rs;
            rs.value = pv.value; rs.base = pv.base; rs.bipolar = pv.bipolar;
            rs.colour = hex(T.knob_master);
            rs.emphasis = touched ? 1.f : 0.f;
            draw_ring(g, cx, cy, 16, T.sw3, rs);
            g.text_fit(cx, cy + 29, colw - 2, kMonoBold, T.fs12, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
                       hex(touched ? T.light : T.text), pv.text);
            g.text_fit(cx, cy + 43, colw - 2, kSansSemi, T.fs10, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, hex(T.text3), pv.name);
        }

        // Readouts on the strips' value line: the held peak, then L and R.
        char txt[16];
        const float hold = std::max(mm_[0].hold, mm_[1].hold);
        const float y = fb + 27;
        g.label(r.x + 16, y, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "PEAK");
        db_text(txt, sizeof txt, peak_db(hold));
        const float uw = g.measure(kSansSemi, T.fs10, "dB");
        g.text(r.r() - 16, y + 2, kSansSemi, T.fs10, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.text3), "dB");
        g.text(r.r() - 20 - uw, y, kMonoBold, T.fs22, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(hold > 0.89f ? T.light : T.text), txt);
        for (int c = 0; c < 2; ++c) {
            const float x = r.x + 16 + float(c) * (r.w - 32) / 2, yy = y + 40;
            g.label(x, yy, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), c ? "R" : "L");
            db_text(txt, sizeof txt, peak_db(mm_[c].level));
            g.text(x + 16, yy, kMonoBold, T.fs14, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text2), txt);
        }
    }

    static float dim(const TrackView& tv, bool any_solo) {
        return tv.mute || (any_solo && !tv.solo) ? 0.4f : 1.f;
    }
    // M / S: off = a dark raised key; on = bright neutral with a little light; pending = amber
    // outline and light (over either).
    static void badge(Gfx& g, float x, float y, float w, float h, const char* l, bool on, bool pending, bool muted) {
        NVGcontext* vg = g.vg;
        nvgSave(vg);
        if (muted && !on && !pending) nvgGlobalAlpha(vg, 0.4f);
        if (on) {
            g.glow_rect(x, y, w, h, T.r10, T.glow14, hex(T.light, 0.3f));
            const NVGpaint p = nvgLinearGradient(vg, 0, y, 0, y + h, hex(T.invert), brighten(hex(T.control), -0.05f));
            nvgBeginPath(vg);
            nvgRoundedRect(vg, x, y, w, h, T.r10);
            nvgFillPaint(vg, p);
            nvgFill(vg);
            g.rect(x + 4, y + h - 2, w - 8, 1, hex(T.shadow, 0.12f));
        } else {
            g.shadow(x, y, w, h, T.r10, T.shadow_blur * .45f, T.shadow_dy * .5f, T.shadow_a);
            const NVGpaint p = nvgLinearGradient(vg, 0, y, 0, y + h, hex(T.slab_hi), hex(T.slab_lo));
            nvgBeginPath(vg);
            nvgRoundedRect(vg, x, y, w, h, T.r10);
            nvgFillPaint(vg, p);
            nvgFill(vg);
            g.sheen(x, y, w, h, T.r10, T.sheen);
        }
        if (pending) {
            g.glow_rect(x, y, w, h, T.r10, T.glow14, hex(T.queue, 0.35f));
            if (!on) g.rrect(x, y, w, h, T.r10, hex(T.queue, 0.06f));
            g.rrect_stroke(x + .75f, y + .75f, w - 1.5f, h - 1.5f, T.r10, T.sw1_5, hex(T.queue));
        }
        g.text(x + w / 2, y + h / 2 + 1, kSansBold, T.fs14, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
               hex(on ? T.ink : pending ? T.queue : T.badge_off_text), l);
        nvgRestore(vg);
    }

    // Touch: the fader, the pan bar and the send rings are dragged directly (SetLevel, SetPan,
    // SetSend: the commands the MIXER pads send), whatever the knobs address: the fader cap follows
    // the finger on the dB scale, a send moves like a knob (up = more), the pan follows the finger
    // across, or like a knob when the drag goes up or down. While the Q-Links address that row and
    // track the finger touches its Q-Link (G9: the knob card, the OLED). A double tap resets (level
    // to unity, pan to the centre, a send to 0). Tap the top to select, the badges to mute / solo.
    // The master rings drag like knobs (MasterNudge, touch.hpp).
    // LV42: a finger on a strip or on the master column forgets its clip flag (whatever else the touch does).
    void over_touch(Frame& f, const Pointer& p) {
        const Model& m = f.m;
        if (m.ev.version < 67 || master_view_on(m) || group_view_on(m)) return;
        for (int i = 0; i < 8; ++i) {
            const int t = m.bank_first_track() + i;
            if (t < m.ev.track_count && over_track(m, t) && strip(i).contains(p.x, p.y)) f.act.cmd(Cmd::OverClear, t, 0, kOverTrack);
        }
        if (over_master(m) && master_.contains(p.x, p.y)) f.act.cmd(Cmd::OverClear, 0, 0, kOverMaster);
    }
    bool press(Frame& f, Pointer& p) override {
        ref_touch_[p.id] = -1;
        if (press_input_monitor(f, p)) return true;
        over_touch(f, p);
        if (panel_look()) return press_panel(f, p);
        const int id = p.id;
        drag_[id] = {};
        const Model& m = f.m;
        for (int k = 0; k < 8; ++k)
            if (master_cell(k).contains(p.x, p.y)) { drags_.press(f, p, master_drag(m, k)); return true; }
        const Rows rw = rows();
        for (int i = 0; i < 8; ++i) {
            const int t = m.bank_first_track() + i;
            if (t >= m.ev.track_count) continue;
            const Rect s = strip(i);
            if (p.x < s.x || p.x >= s.r()) continue;
            // The pan row and the send row grow to touch.min, splitting their overlap.
            const float pan_mid = rw.pan_y + Rows::kPanH / 2, send_mid = rw.send_y + Rows::kSendH / 2;
            const float pan_lo = std::min(rw.pan_y, pan_mid - T.touch_min / 2), split = (pan_mid + send_mid) / 2;
            if (fader(i).inset(-20, -16).contains(p.x, p.y)) drag_[id] = start(i, 0, m.ev.tracks[t].level);
            else if (p.y >= pan_lo && p.y < split) drag_[id] = start(i, 1, m.ev.pan[t]);
            else if (p.y >= split && p.y < rw.send_y + Rows::kSendH) {
                const int k = p.x < s.cx() ? 0 : 1;   // SEND A on the left, SEND B on the right
                drag_[id] = start(i, 2 + k, m.ev.send[k][t]);
            }
            Drag& d = drag_[id];
            if (d.strip >= 0) {
                d.t = mixer_drag(m, t, d.what);
                if (d.t.qlink >= 0) f.act.control(qlink(d.t.qlink), EventKind::Touch);
                if (d.what == 1) { set(f, d, (p.x - pan_bar(i).x) / pan_bar(i).w); d.v0 = std::clamp((p.x - pan_bar(i).x) / pan_bar(i).w, 0.f, 1.f); }
                d.acc.begin(p.y, f.now);
            }
            return true;
        }
        return tracks_.contains(p.x, p.y);
    }
    void drag(Frame& f, Pointer& p) override {
        if (ref_touch_[p.id] >= 0) return;
        const int input = input_touch_[p.id];
        if (input >= 0) {
            if (input < kInputMonitorEnabled) set_input_control(f, p, input);
            return;
        }
        if (drags_.target(p.id)) { drags_.drag(f, p); return; }
        Drag& d = drag_[p.id];
        if (d.strip < 0) return;
        d.acc.cont(p.y, f.now);   // tracks the slop, for the tap test
        if (d.what == 1) {
            // Across: the pan follows the finger; up or down: like a knob from where it was.
            const Rect pb = panel_look() ? p_pan_scale(d.strip) : pan_bar(d.strip);
            if (std::fabs(p.x - p.x0) >= std::fabs(p.y - p.y0)) set(f, d, (p.x - pb.x) / pb.w);
            else set(f, d, d.v0 - (p.y - p.y0) / T.drag_range);
            return;
        }
        if (d.what == 0) {   // the cap stays under the finger on the dB scale
            const float travel = panel_look() ? p_travel(d.strip).h : fader(d.strip).h;
            set(f, d, pos_fader(std::clamp(fader_pos(d.v0) + (p.y - p.y0) / travel, 0.f, 1.f)));
            return;
        }
        set(f, d, d.v0 - (p.y - p.y0) / T.drag_range);
    }
    void set(Frame& f, const Drag& d, float v) {
        const int t = f.m.bank_first_track() + d.strip;
        v = std::clamp(v, 0.f, 1.f);
        if (d.what == 1 && std::fabs(v - .5f) < 0.025f) v = .5f;   // centre detent
        switch (d.what) {
        case 0: f.act.cmd(Cmd::SetLevel, t, 0, 0, 0, 0, v); break;
        case 1: f.act.cmd(Cmd::SetPan, t, 0, 0, 0, 0, v); break;
        case 4: f.act.cmd(Cmd::SetSend, t, 0, 0, 2, 0, v); break;                                   // SEND C (v45)
        case 5: f.act.cmd(Cmd::FxSet, t, 0, kFxTgtSendD, int(v * 127.f + 0.5f), 0); break;          // SEND D (v45)
        default: f.act.cmd(Cmd::SetSend, t, 0, 0, d.what - 2, 0, v); break;
        }
    }
    void release(Frame& f, Pointer& p) override {
        const int reference = ref_touch_[p.id];
        ref_touch_[p.id] = -1;
        if (reference >= 0) {
            if (p.moved || p.long_fired || reference != reference_at(f.m, p.x, p.y)) return;
            if (reference == kRefOpen) ref_panel_ = true;
            else if (reference == 4) ref_panel_ = false;
            else if (reference < 4) f.act.cmd(Cmd::MixReference, f.m.ev.selected_track, 0, 0, reference);
            return;
        }
        const int input = input_touch_[p.id];
        input_touch_[p.id] = -1;
        if (input >= 0) {
            if (!p.moved && !p.long_fired) {
                if (input == kInputOpen && input_entry().contains(p.x, p.y)) {
                    input_panel_ = true;
                    ref_panel_ = false;
                } else if (input == kInputClose && input_close().contains(p.x, p.y)) {
                    input_panel_ = false;
                } else if (input == kInputMonitorEnabled && input_toggle().contains(p.x, p.y)) {
                    f.act.cmd(Cmd::InputMonitor, 0, 0, kInputMonitorEnabled, 0, 0,
                              f.m.ev.input_monitor_enabled ? 0.f : 1.f);
                }
            }
            return;
        }
        if (drags_.target(p.id)) { drags_.release(f, p); return; }
        Drag& d = drag_[p.id];
        const bool on = d.strip >= 0, dragged = on && (d.acc.active() || p.moved);
        const DragTarget t = d.t;
        if (on && t.qlink >= 0) f.act.control(qlink(t.qlink), EventKind::Untouch);
        d = {};
        if (on) {
            if (dragged) { taps_.clear(); return; }
            if (taps_.tap(t.key(), p.x, p.y, f.now)) {
                DragMsg msg[2];
                const int n = reset_msgs(f.m, Held{}, t, msg, 2);
                for (int i = 0; i < n; ++i) f.act.send(msg[i].cmd);
            }
            return;
        }
        if (p.moved || p.long_fired) return;   // a long press renamed (or reset): no select on the lift
        if (panel_look()) { release_panel(f, p); return; }
        for (int k = 0; k < 8; ++k) {
            const Rect s = strip(k);
            const int t = f.m.bank_first_track() + k;
            if (!s.contains(p.x, p.y) || t >= f.m.ev.track_count) continue;
            const TrackView& tv = f.m.ev.tracks[t];
            if (p.y > s.b() - 60) {
                if (p.x < s.cx()) f.act.mute(t, !tv.mute);
                else f.act.solo(t, !tv.solo);
            } else if (p.y < s.y + 56) {
                f.act.cmd(Cmd::SelectTrack, t);
            }
        }
    }
    void long_press(Frame& f, Pointer& p) override {
        if (input_touch_[p.id] >= 0 || ref_touch_[p.id] >= 0) return;
        // Long press on a strip's name: rename the track (24-track-names.md, the pattern sheet's keys).
        if (!p.moved && drag_[p.id].strip < 0 && !drags_.target(p.id)) {
            for (int k = 0; k < 8; ++k) {
                const int t = f.m.bank_first_track() + k;
                if (t >= f.m.ev.track_count) continue;
                const Rect s = strip(k);
                if (panel_look() ? p_id(k).contains(p.x, p.y) : s.contains(p.x, p.y) && p.y < s.y + 56) {
                    f.act.app().open_local(Local::TrackName, t);
                    return;
                }
            }
        }
        // Long press on pan or a send: back to centre / zero.
        Drag& d = drag_[p.id];
        if (d.strip < 0 || p.moved || d.acc.active() || d.what == 0) return;
        set(f, d, d.what == 1 ? .5f : 0.f);
    }

    // ---------------------------------------------------------------- the instrument panel

    // Geometry: eight columns of layout.mixer.strip_w from the left, the master column after them.
    Rect p_strip(int i) const { return {rect.x + T.mix_strip_w * float(i), rect.y, T.mix_strip_w, rect.h}; }
    Rect p_master() const { const float x = rect.x + 8 * T.mix_strip_w; return {x, rect.y, rect.r() - x, rect.h}; }
    Rect ref_button(int i) const {
        const Rect r = p_master();
        return {r.x + 12, r.y + 144 + i * 56.f, r.w - 24, 48};
    }
    static constexpr int kRefOpen = 5, kRefBlank = 6;
    int reference_at(const Model& m, float x, float y) const {
        if (!reference_on(m)) return -1;
        const Rect r = p_master();
        if (!r.contains(x, y)) return -1;
        if (ref_panel_) {
            for (int i = 0; i < 5; ++i) if (ref_button(i).contains(x, y)) return i;
            return kRefBlank;
        }
        return x < r.x + r.w * .43f && y < r.y + T.mix_id_h ? kRefOpen : -1;
    }
    static constexpr int kInputOpen = kInputMonitorEnabled + 1, kInputClose = kInputOpen + 1, kInputBlank = kInputClose + 1;
    Rect input_column() const { return panel_look() ? p_master() : master_; }
    Rect input_entry() const {
        const Rect r = input_column();
        if (panel_look()) return {r.x + r.w * .43f, r.y + 4, r.w * .33f, T.mix_id_h - 8};
        return {r.r() - 112, r.y + 4, 96, 48};
    }
    Rect input_close() const {
        const Rect r = input_column();
        return {r.r() - 70, r.y + 10, 58, 44};
    }
    Rect input_toggle() const {
        const Rect r = input_column();
        return {r.x + 12, r.y + 118, r.w - 24, 48};
    }
    Rect input_control(int field) const {
        const Rect r = input_column();
        return {r.x + 12, r.y + 180 + field * 60.f, r.w - 24, 56};
    }
    Rect input_scale(int field) const {
        const Rect r = input_control(field);
        return {r.x + 12, r.b() - 14, r.w - 24, 3};
    }
    void set_input_control(Frame& f, const Pointer& p, int field) {
        const Rect scale = input_scale(field);
        float u = std::clamp((p.x - scale.x) / scale.w, 0.f, 1.f);
        if (field == kInputMonitorLevel) u = pos_fader(1.f - u);
        if (field == kInputMonitorPan && std::fabs(u - .5f) < .035f) u = .5f;
        f.act.cmd(Cmd::InputMonitor, 0, 0, field, 0, 0, u);
    }
    bool press_input_monitor(Frame& f, Pointer& p) {
        int& touch = input_touch_[p.id];
        touch = -1;
        if (f.m.ev.version < 73 || !input_column().contains(p.x, p.y)) return false;
        if (!input_panel_) {
            if ((reference_on(f.m) && ref_panel_) || !input_entry().contains(p.x, p.y)) return false;
            touch = kInputOpen;
            return true;
        }
        touch = kInputBlank;
        if (input_close().contains(p.x, p.y)) touch = kInputClose;
        else if (input_toggle().contains(p.x, p.y)) touch = kInputMonitorEnabled;
        else for (int field = 0; field < kInputMonitorEnabled; ++field) {
            if (!input_control(field).contains(p.x, p.y)) continue;
            touch = field;
            set_input_control(f, p, field);
            break;
        }
        return true;
    }
    void draw_input_entry(Frame& f) {
        if (f.m.ev.version < 73) return;
        Gfx& g = f.g;
        const Rect r = input_entry();
        const auto& v = f.m.ev;
        const bool looper = (v.input_monitor_status & kInputMonitorLooperLive) != 0;
        const bool mixer = v.input_monitor_enabled != 0;
        g.frame(r.x, r.y, r.w, r.h, T.rule_w, hex(T.rule));
        g.text(r.cx(), r.y + (panel_look() ? 14.f : 13.f), kSansSemi, T.fs15, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
               hex(T.text), "INPUT 1/2");
        const char* status = looper ? (mixer ? "BOTH MONITORS" : "LOOPER LIVE")
                                    : mixer ? "MIXER LIVE" : v.rs_input ? "MONITOR OFF" : "NO INPUT";
        g.text_fit(r.cx(), r.b() - 10, r.w - 8, kLegend, T.fs_legend, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
                   hex(looper || mixer ? T.queue : T.text3), status);
    }
    void draw_input_monitor(Frame& f) {
        if (!input_panel_ || f.m.ev.version < 73) return;
        Gfx& g = f.g;
        const EngineView& v = f.m.ev;
        const Rect r = input_column();
        const float x = r.x + 24, right = r.r() - 24;
        g.rect(r.x + 1, r.y, r.w - 1, r.h, hex(T.bg));
        g.text(x, r.y + 33, kSansBold, T.fs22, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, hex(T.text), "INPUT 1/2");
        auto button = [&](Rect b, const char* text, NVGcolor ink) {
            g.frame(b.x, b.y, b.w, b.h, T.rule_w, ink);
            g.text(b.cx(), b.cy(), kSansSemi, T.fs15, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, ink, text);
        };
        button(input_close(), "CLOSE", hex(T.text2));
        g.legend(x, r.y + 67, v.rs_input ? "INPUT PEAK" : "INPUT UNAVAILABLE");
        if (v.rs_input) {
            char text[24];
            db_text(text, sizeof text, peak_db(v.rs_in_peak));
            g.legend(right, r.y + 67, text, hex(T.text2), NVG_ALIGN_RIGHT);
        }
        g.rect(x, r.y + 88, right - x, 5, hex(T.field));
        const float peak = std::clamp((peak_db(v.rs_in_peak) + 60.f) / 60.f, 0.f, 1.f);
        g.rect(x, r.y + 88, (right - x) * peak, 5, hex(peak > .98f ? T.rec : T.text2));
        if (v.input_monitor_status & kInputMonitorLooperLive) {
            g.legend(x, r.y + 101, v.input_monitor_enabled ? "BOTH INPUT ROUTES LIVE" : "LOOPER DIRECT IS LIVE", hex(T.queue));
        } else if (v.input_monitor_status & kInputMonitorLooperPaused) {
            g.legend(x, r.y + 101, "LOOPER DIRECT PAUSED", hex(T.text2));
        }
        button(input_toggle(), v.input_monitor_enabled ? "MUTE MIXER MONITOR" : "ENABLE MIXER MONITOR",
               hex(v.input_monitor_enabled ? T.queue : v.rs_input ? T.text : T.text3));
        const char* const names[] = {"LEVEL", "PAN", "SEND A", "SEND B", "SEND C", "SEND D"};
        for (int field = 0; field < kInputMonitorEnabled; ++field) {
            const Rect a = input_control(field), b = input_scale(field);
            const float value = field == kInputMonitorLevel ? v.input_monitor_level : field == kInputMonitorPan ?
                                v.input_monitor_pan : v.input_monitor_send[field - kInputMonitorSendA];
            char text[24];
            if (field == kInputMonitorLevel) db_text(text, sizeof text, fader_db(value));
            else if (field == kInputMonitorPan) {
                const int pan = int(std::lround((value - .5f) * 100.f));
                if (pan) std::snprintf(text, sizeof text, "%c %d", pan < 0 ? 'L' : 'R', std::abs(pan));
                else std::snprintf(text, sizeof text, "C");
            } else std::snprintf(text, sizeof text, "%d%%", int(std::lround(value * 100.f)));
            g.frame(a.x, a.y, a.w, a.h, T.rule_w, hex(T.rule));
            g.legend(x, a.y + 12, names[field]);
            g.legend(right, a.y + 12, text, hex(T.text), NVG_ALIGN_RIGHT);
            g.rect(b.x, b.y, b.w, b.h, hex(T.rule));
            const float u = field == kInputMonitorLevel ? 1.f - fader_pos(value) : value;
            g.rect(b.x + std::clamp(u, 0.f, 1.f) * (b.w - 3), b.y - 4, 3, 11, hex(T.text));
        }
    }
    void draw_reference(Frame& f) {
        if (!ref_panel_ || !reference_on(f.m)) return;
        Gfx& g = f.g;
        const Rect r = p_master();
        g.rect(r.x + 1, r.y, r.w - 1, r.h, hex(T.bg));
        g.legend(r.x + 16, r.y + 20, "TEMPORARY FADER REFERENCE");
        char scope[40];
        if (!f.m.ev.mix_ref_valid) std::snprintf(scope, sizeof scope, "NO REFERENCE CAPTURED");
        else if (f.m.ev.mix_ref_scope == 255) std::snprintf(scope, sizeof scope, "SCOPE: BASE + SCENE");
        else if (f.m.ev.mix_ref_scope) std::snprintf(scope, sizeof scope, "SCOPE: SCENE %d", f.m.ev.mix_ref_scope);
        else std::snprintf(scope, sizeof scope, "SCOPE: BASE FADERS");
        g.legend(r.x + 16, r.y + 46, scope);
        g.legend(r.x + 16, r.y + 72, "SONG MODULATION STILL APPLIES");
        g.legend(r.x + 16, r.y + 98, "RECALL: 50 MS / HAND TAKES OVER");
        const char* labels[5] = {"CAPTURE REFERENCE", "RECALL SELECTED STRIP", "RECALL ALL STRIPS", "CLEAR REFERENCE", "CLOSE"};
        for (int i = 0; i < 5; ++i) {
            const Rect b = ref_button(i);
            g.frame(b.x, b.y, b.w, b.h, T.rule_w, hex(T.rule));
            g.text_cap(b.cx(), b.cy() - T.fs15 * T.cap_h * .5f, kSansSemi, T.fs15, NVG_ALIGN_CENTER,
                       hex(T.text), labels[i]);
        }
    }
    Rect p_id(int i) const { const Rect s = p_strip(i); return {s.x, s.y, s.w, T.mix_id_h}; }
    // Row 1 PAN, 2 SEND A, 3 SEND B (the MIXER pages' order).
    Rect p_row(int i, int what) const {
        const Rect s = p_strip(i);
        return {s.x, s.y + T.mix_id_h + T.mix_row_h * float(what - 1), s.w, T.mix_row_h};
    }
    // LEVEL: from under SEND B to the M / S cells (the readout included): the fader's cell.
    Rect p_level(int i) const {
        const Rect s = p_strip(i);
        const float y = s.y + T.mix_id_h + 3 * T.mix_row_h;
        return {s.x, y, s.w, s.b() - T.mix_ms_h - y};
    }
    // The fader's travel inside it: +6 dB at the top, -inf at the bottom.
    Rect p_travel(int i) const {
        const Rect l = p_level(i);
        const float U = T.grid_unit;
        return {l.x, l.y + 4 * U, l.w, l.h - T.mix_readout_h - 5 * U};
    }
    Rect p_ms(int i, bool solo) const {
        const Rect s = p_strip(i);
        return {s.x + (solo ? s.w * .5f : 0.f), s.b() - T.mix_ms_h, s.w * .5f, T.mix_ms_h};
    }
    // The x range of a row's scale.
    Rect p_pan_scale(int i) const {
        const Rect r = p_row(i, 1);
        const float U = T.grid_unit;
        return {r.x + 2 * U, r.y, r.w - 4 * U, r.h};
    }
    float p_slot_x(int i) const { return Gfx::snap(p_strip(i).x + 7.5f * T.grid_unit); }
    // The master column's parts.
    float p_mhead() const { return T.mix_id_h; }
    Rect p_mcell(int k) const {   // master FX k: two columns in Q-Link order
        const Rect r = p_master();
        const float y = r.y + T.mix_id_h + T.mix_row_h + T.snd_head_h;
        return {r.x + r.w * .5f * float(k % 2), y + T.mix_master_h * float(k / 2), r.w * .5f, T.mix_master_h};
    }
    Rect p_m2cell() const {   // MASTER 2: WARMTH
        const Rect c = p_mcell(6), r = p_master();
        return {r.x, c.b() + T.snd_head_h, r.w * .5f, T.mix_master_h};
    }
    DragTarget warmth_drag(const Model& m) const {
        DragTarget t;
        t.kind = DragKind::Master2;
        t.index = 0;
        if (knob_target(m.sv) == KnobTarget::Master) t.qlink = int8_t(master_knob_of(m.sv.master_bank ? 1 : 0, MasterKnob::Master2, kM2Warmth));   // WM7
        return t;
    }


    // FX5: the RETURN / MASTER FX slot on the Q-Links (2..7), -1 none.
    static int ret_slot(const Model& m) {
        if (!fx_view_ok(m.ev) || knob_target(m.sv) != KnobTarget::FxSlot) return -1;
        return m.sv.fx_bank >= kFxPanelReturnA && m.sv.fx_bank < kFxPanelSlots ? int(m.sv.fx_bank) : -1;
    }
    // The returns' list: beside WARMTH, where the scope was.
    Rect returns_rect() const { const Rect w = p_m2cell(), r = p_master(); return {w.r(), w.y, r.r() - w.r(), w.h}; }
    Rect return_row(int i) const {   // i 0..5: RETURN A-D, MASTER FX 1-2
        const Rect a = returns_rect();
        const float h = a.h / 6.f;
        return {a.x, a.y + h * float(i), a.w, h};
    }
    // A line a slot: its letter, the type, LEVEL or MIX as a run; BYP amber, FULL red;
    // the slot on the Q-Links reversed.
    void draw_returns(Frame& f, const Rect& a) {
        Gfx& g = f.g;
        const EngineView& v = f.m.ev;
        const float U = T.grid_unit;
        const int on_knobs = ret_slot(f.m);
        g.vrule(a.x, a.y + 1, a.h - 1, hex(T.rule_faint));
        for (int i = 0; i < 6; ++i) {
            const int s = kFxPanelReturnA + i;
            const Rect r = return_row(i);
            if (i) g.hrule(r.x + 1, r.y, r.w - 1, hex(T.rule_faint));
            const bool rev = s == on_knobs;
            if (rev) g.reversed(r.x + 1, r.y + 1, r.w - 1, r.h - 1);
            const NVGcolor ink = Gfx::rev_ink(hex(T.text), rev ? 1.f : 0.f), ink3 = Gfx::rev_ink(hex(T.text3), rev ? 1.f : 0.f);
            const float by = r.cy() + T.fs11 * T.cap_h * .5f;
            const bool off = v.fx_type[s] == 0 && !fx_panel_has_stock(s);
            g.text(r.x + U, by, kMonoBold, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink3, fx_slot_letter(s));
            const float nx = r.x + 5 * U;
            g.text_fit(nx, by, 8 * U, kSansBold, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, off ? ink3 : ink, v.fx_knob[s][0].text);
            if (off) continue;
            const float bx = nx + 8.5f * U, bw = r.r() - U - bx;
            const float lv = std::clamp(v.fx_knob[s][7].value, 0.f, 1.f);
            if (fx_slot_refused(v, s)) g.legend(r.r() - U, r.cy() - T.fs_legend * T.cap_h * .5f, "FULL", hex(T.rec), NVG_ALIGN_RIGHT);
            else if (fx_slot_bypassed(v, s)) g.legend(r.r() - U, r.cy() - T.fs_legend * T.cap_h * .5f, "BYP", hex(T.queue), NVG_ALIGN_RIGHT);
            else if (bw > 4) {
                g.rect(bx, r.cy() - 1, bw, T.rule_w, ink3);
                g.rect(bx, r.cy() - 2, Gfx::snap(bw * lv), 4, ink);
            }
        }
    }
    int return_at(float x, float y) const {
        for (int i = 0; i < 6; ++i)
            if (return_row(i).contains(x, y)) return kFxPanelReturnA + i;
        return -1;
    }

    void draw_panel(Frame& f) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const float U = T.grid_unit, cap = T.fs_legend * T.cap_h;
        const bool any_solo = m.any_solo();
        const bool mixer_knobs = knob_target(m.sv) == KnobTarget::Mixer;
        const int page = mix_row(mix_page(m));
        const uint8_t touched = mixer_knobs ? m.sv.qlink_touched : 0;
        const Feedback& fx = f.act.app().fx();
        const bool cd = mix_cd(mix_page(m)) && m.ev.version >= 45;
        static const char* kRowAb[4] = {"LEVEL", "PAN", "SEND A", "SEND B"};
        static const char* kRowCd[4] = {"LEVEL", "PAN", "SEND C", "SEND D"};
        const char* const* kRow = cd ? kRowCd : kRowAb;
        if (master_view_->visible || group_view_->visible || capture_view_->visible) {
            Widget::draw(f);   // the MASTER view or the groups over the strips' columns
            draw_panel_master(f);
            draw_input_monitor(f);
            return;
        }
        for (int i = 0; i < 8; ++i) {
            const int t = m.bank_first_track() + i;
            const Rect s = p_strip(i);
            if (i) g.vrule(s.x, s.y, s.h);
            if (t >= m.ev.track_count) continue;
            const TrackView& tv = m.ev.tracks[t];
            const NVGcolor tc = track_col(tv.colour);
            const bool sel = m.ev.selected_track == t;
            const float dim = dim_k(tv, any_solo);
            const float lx = s.x + 2 * U, rx = s.r() - 2 * U;
            char txt[16];
            nvgSave(vg);
            nvgGlobalAlpha(vg, dim);
            // ID: numeral in the track's colour, name, machine.
            {
                const float base = s.y + 2 * U + T.fs22 * T.cap_h;
                const float iw = g.textf(lx, base, kFineBold, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, tc, "%02d", t + 1);
                g.text_fit(lx + iw + U * .5f, base, rx - lx - iw - U * .5f, kSansBold, T.fs22, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                           hex(T.text), tv.name);
                g.legend(lx, base + U + 2, machine_label(tv.machine));
                if (m.ev.mix_ref_changed >> t & 1u) g.rect(s.r() - 7, s.y + 4, 4, 12, hex(T.queue));
                // The crossfader side and the cue (LV38, LV22; UIC2): "A" / "B" and "CUE" on the machine's line, left
                // of the group tag.
                if (m.ev.version >= 53) {
                    const bool cue = m.ev.cue_mask >> t & 1u;
                    const uint8_t side = m.ev.xf_side[t];
                    const float ly = base + U + 2, ph = cap + U;
                    auto lw = [&](const char* w) { return g.measure(kLegend, T.fs_legend, w) + T.fs_legend * T.track_label * float(std::strlen(w)) + 2 * U; };
                    float tx = m.ev.group_of[t] > 0 ? rx - lw("G1") - U * .5f : rx;
                    if (cue) {
                        const float cw = lw("CUE");
                        g.reversed(tx - cw, ly - U * .5f, cw, ph);
                        g.legend(tx - cw + U, ly, "CUE", hex(T.ink));
                        tx -= cw + U * .5f;
                    }
                    if (side == 1 || side == 2) {
                        const float sw = lw(side == 1 ? "A" : "B");
                        g.frame(tx - sw, ly - U * .5f, sw, ph, T.rule_w, hex(T.text2));
                        g.legend(tx - sw + U, ly, side == 1 ? "A" : "B", hex(T.text));
                    }
                }
                if (const int gi = m.ev.group_of[t]; gi > 0) {   // FX11
                    char gt[4] = {'G', char('0' + (gi & 7)), 0, 0};
                    g.legend(rx, base + U + 2, gt, hex(T.text2), NVG_ALIGN_RIGHT);
                }
            }
            // A row's legend: reversed when the Q-Links address that row.
            auto row_legend = [&](float x, float y, int what) {
                const bool on = mixer_knobs && page == what;
                if (on) {
                    const float w = g.measure(kLegend, T.fs_legend, kRow[what]) + T.fs_legend * T.track_label * float(std::strlen(kRow[what])) + U;
                    g.reversed(x - U * .5f, y - U * .5f, w, cap + U);
                }
                g.legend(x, y, kRow[what], on ? hex(T.ink) : hex(T.text3));
            };
            // PAN, SEND A, SEND B: legend and value on a line, the scale under them.
            for (int what = 1; what <= 3; ++what) {
                const Rect r = p_row(i, what);
                g.hrule(s.x + 1, r.y, s.w - 1, hex(T.rule_faint));
                const float v = std::clamp(val_[what][i].x, 0.f, 1.f);
                const bool on = mixer_knobs && page == what;
                row_legend(lx, r.y + U + 2, what);
                if (what == 1) pan_text(txt, sizeof txt, v);
                else std::snprintf(txt, sizeof txt, "%d", int(std::lround(v * 100.f)));
                g.text_cap(rx, r.y + U + 1, kMonoBold, T.fs15, NVG_ALIGN_RIGHT, hex(on || sel ? T.text : T.text2), txt);
                Gfx::Scale sc;
                sc.value = v;
                sc.bipolar = what == 1;
                sc.needle = U;
                const float sy = r.b() - U - 3;
                g.scale(lx, sy, rx - lx, sc);
                const float sv = cd && what >= 2 ? -1.f : saved_mixer(m, t, what);   // no D4 on SEND C / D
                if (saved_differs(sv, what == 1 ? m.ev.pan[t] : m.ev.send[what - 2][t]))
                    draw_saved_on_scale(g, lx, sy, rx - lx, sv, hex(T.text), hex(T.bg));
                const float rk = !(cd && what >= 2) && rx_.is_param(t, mixer_param(what)) ? rx_.k(f.now) : 0.f;
                if (rk > 0.01f) {
                    draw_saved_on_scale(g, lx, sy, rx - lx, v, hex(T.text, rk), hex(T.bg, rk));
                    draw_saved_tag(g, rx - 4 * U, r.y + U + 2, rk, true);
                }
            }
            // LEVEL: the console scale, the slot with its run, the cap mark, the meter pair.
            {
                const Rect l = p_level(i), tr = p_travel(i);
                g.hrule(s.x + 1, l.y, s.w - 1, hex(T.rule_faint));
                row_legend(lx, l.y + U + 2, 0);
                const float sx = p_slot_x(i);
                auto ypos = [&](float db) { return Gfx::snap(tr.y + tr.h * db_pos(db)); };
                // Ticks both sides of the slot, numerals on the left.
                static const float kMaj[6] = {6, 0, -6, -12, -24, -48};
                static const float kMin[5] = {3, -3, -9, -18, -36};
                nvgBeginPath(vg);
                for (float d : kMaj) {
                    const float y = ypos(d);
                    nvgRect(vg, sx - 2 - T.scale_major, y, T.scale_major, T.rule_w);
                    nvgRect(vg, sx + 3, y, T.scale_major, T.rule_w);
                }
                for (float d : kMin) {
                    const float y = ypos(d);
                    nvgRect(vg, sx - 2 - T.scale_minor, y, T.scale_minor, T.rule_w);
                    nvgRect(vg, sx + 3, y, T.scale_minor, T.rule_w);
                }
                nvgRect(vg, sx, tr.y, T.rule_w, tr.h + T.rule_w);
                nvgFillColor(vg, hex(T.text3));
                nvgFill(vg);
                for (float d : kMaj) {
                    std::snprintf(txt, sizeof txt, d > 0 ? "+%d" : "%d", int(d));
                    g.text(sx - 2 - T.scale_major - U * .75f, ypos(d) + T.rule_w * .5f, kMono, T.fs11, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE,
                           hex(d == 0 ? T.text2 : T.text3), txt);
                }
                const float lv = std::clamp(val_[0][i].x, 0.f, 1.f);
                const float cy = Gfx::snap(tr.y + tr.h * fader_pos(lv));
                // The meter pair: flat levels on printed wells, the held peak as an ink tick.
                const float pan = std::clamp(val_[1][i].x, 0.f, 1.f), pk = meter_[i].level;
                const float lr[2] = {pk * std::min(1.f, 2.f * (1.f - pan)), pk * std::min(1.f, 2.f * pan)};
                const float mw = T.mix_meter_w, mx = Gfx::snap(s.x + 10 * U);
                for (int c = 0; c < 2; ++c) {
                    const float bx = mx + float(c) * (mw + 2);
                    g.rect(bx, tr.y, mw, tr.h + T.rule_w, hex(T.field));
                    if (lr[c] > 1e-4f) {
                        const float top = ypos(peak_db(lr[c]));
                        if (tr.b() - top >= 1) g.rect(bx, top, mw, tr.b() - top + T.rule_w, hex(heat(lr[c]) > 0.5f ? T.text : T.text2));
                    }
                }
                if (meter_[i].hold > 1e-4f) g.rect(mx, ypos(peak_db(meter_[i].hold)), 2 * mw + 2, T.rule_heavy, hex(T.text));
                if (over_track(m, t)) g.rect(mx, tr.y, 2 * mw + 2, 6, hex(T.clip));   // LV42: over 0 dBFS until touched
                // D4: the selected channel's saved level, hollow on the slot.
                const float sv = saved_mixer(m, t, 0);
                if (saved_differs(sv, tv.level)) draw_saved_mark(g, sx + T.rule_w * .5f, ypos(fader_db(sv)) + T.rule_w * .5f, hex(T.text), hex(T.bg));
                // The cap: an ink mark across the slot with an index line, in the track's colour
                // on the selected channel.
                const float cw = T.mix_cap_w, ch = T.mix_cap_h;
                g.rect(Gfx::snap(sx - cw * .5f), cy - std::floor(ch * .5f), cw, ch, hex(T.text));
                g.rect(Gfx::snap(sx - cw * .5f) + 2, cy, cw - 4, T.rule_w, sel ? tc : hex(T.bg));
                const float rk = rx_.is_param(t, kPVolume) ? rx_.k(f.now) : 0.f;
                if (rk > 0.01f) {
                    draw_saved_mark(g, sx + T.rule_w * .5f, cy + T.rule_w * .5f + ch, hex(T.text, rk), hex(T.bg, rk));
                    draw_saved_tag(g, rx, l.y + U + 2, rk, true);
                }
                // The readout.
                db_text(txt, sizeof txt, fader_db(lv));
                const float vw = g.measure(kMonoBold, T.fs22, txt), uw = g.measure(kLegend, T.fs_legend, "DB");
                const float x0 = s.cx() - (vw + 3 + uw) * .5f, yb = l.b() - U * 1.5f;
                g.text(x0, yb, kMonoBold, T.fs22, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                       hex(sel || (mixer_knobs && page == 0) ? T.text : T.text2), txt);
                g.text(x0 + vw + 3, yb, kLegend, T.fs_legend, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, hex(T.text3), "dB");
            }
            nvgRestore(vg);
            // M / S: whole cells. On: reversed; waiting for the line: amber frame and type.
            const bool muted = tv.mute || (any_solo && !tv.solo);
            for (int k = 0; k < 2; ++k) {
                const Rect c = p_ms(i, k == 1);
                const bool on = k ? tv.solo : tv.mute, pend = (k ? m.ev.pending_solo : m.ev.pending_mute) >> t & 1u;
                g.hrule(c.x + (k ? 0 : 1), c.y, c.w - (k ? 0 : 1));
                if (k) g.vrule(c.x, c.y, c.h);
                if (on) g.reversed(c.x + 1, c.y + 1, c.w - 1, c.h - 1);
                if (pend) g.pending(c.x + 1, c.y + 1, c.w - 1, c.h - 1);
                const NVGcolor lc = on ? hex(T.ink) : pend ? hex(T.queue) : hex(muted ? T.faint : T.text3);
                g.text_cap(c.cx(), c.cy() - T.fs22 * T.cap_h * .5f, kSansBold, T.fs22, NVG_ALIGN_CENTER, lc, k ? "S" : "M");
            }
            for (int k = 0; k < fx.count(); ++k) {
                const Receipt& r = fx.at(k);
                if (r.track != t || !fx.live(r)) continue;
                const bool m_ = r.kind == Rx::MuteLand || r.kind == Rx::MuteCancel;
                const Rect c = p_ms(i, !m_);
                const Cell cell{c.x + 1, c.y + 1, c.w - 1, c.h - 1, 0};
                if (r.kind == Rx::MuteLand || r.kind == Rx::SoloLand) fx_badge_land(g, cell, r.quantized, fx.age(r), -1.f, 0, 0);
                else if (r.kind == Rx::MuteCancel || r.kind == Rx::SoloCancel) fx_cancel(g, cell, fx.age(r));
            }
            // The hand: the touched Q-Link's cell in the row they address, a finger's cell.
            for (int what = 0; what < 4; ++what) {
                const bool finger = drag_on(t, what);
                const bool q = (touched >> i & 1u) && page == what;
                if (!finger && !q) continue;
                const Rect c = what == 0 ? p_level(i) : p_row(i, std::min(what, 3));
                g.hand(c.x + 1, c.y + 1, c.w - 2, c.h - 2, 1.f, -2, T.hand_arm + 2, hex(T.light));
            }
        }
        // The selected channel: an ink tab on its top edge.
        if (tab_k_.x > 0.01f) {
            const float x = rect.x + T.mix_strip_w * tab_x_.x;
            g.rect(Gfx::snap(x + 1), rect.y, T.mix_strip_w - 1, 2 * T.rule_heavy, hex(T.light, std::min(tab_k_.x, 1.f)));
        }
        draw_panel_master(f);
        draw_reference(f);
        draw_input_monitor(f);
    }

    // The master column: MASTER BUS, its peak and stereo meter, MASTER FX (Q1-Q8 in MASTER),
    // MASTER 2 (WARMTH, KNOBS in MASTER) and the scope.
    void draw_panel_master(Frame& f) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const float U = T.grid_unit, cap = T.fs_legend * T.cap_h;
        const Rect r = p_master();
        const float lx = r.x + 2 * U, rx = r.r() - 2 * U;
        char txt[16];
        g.vrule(r.x, r.y, r.h);
        // Head: the section's name, what it is, the held peak.
        {
            const float base = r.y + 2 * U + T.fs22 * T.cap_h;
            g.text(lx, base, kSansBold, T.fs22, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, hex(T.text), "MASTER BUS");
            if (reference_on(m)) g.legend(lx, base + U + 2, "FADER REFERENCE", hex(T.queue));
            const float hold = std::max(mm_[0].hold, mm_[1].hold);
            db_text(txt, sizeof txt, peak_db(hold));
            const float uw = g.measure(kLegend, T.fs_legend, "dB");
            g.text(rx, base, kLegend, T.fs_legend, NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE, hex(T.text3), "dB");
            g.text(rx - uw - 3, base, kMonoBold, T.fs22, NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE, hex(hold > 0.89f ? T.text : T.text2), txt);
            if (m.ev.version >= 41 && m.ev.master_gr >= 0.5f) {   // WM15: what the limiter takes off
                std::snprintf(txt, sizeof txt, m.ev.master_gr_warn ? "PEAK  \xC2\xB7  GR %d dB!" : "PEAK  \xC2\xB7  GR %d dB",
                              int(m.ev.master_gr + 0.5f));
                g.legend(rx, base + U + 2, txt, hex(m.ev.master_gr_warn ? T.rec : T.text3), NVG_ALIGN_RIGHT);
            } else {
                g.legend(rx, base + U + 2, "PEAK", hex(T.text3), NVG_ALIGN_RIGHT);
            }
        }
        draw_input_entry(f);
        // The stereo meter, lying flat on the page's dB scale (0 dB at the right).
        {
            const float y0 = r.y + T.mix_id_h;
            g.hrule(r.x + 1, y0, r.w - 1, hex(T.rule_faint));
            const float mx = lx + 2 * U, mw = rx - mx, bh = T.mix_meter_w;
            auto xpos = [&](float db) { return Gfx::snap(mx + mw * (1.f - db_pos(db) / db_pos(-60.f))); };
            for (int c = 0; c < 2; ++c) {
                const float by = y0 + U + float(c) * (bh + 3);
                g.legend(lx, by + bh * .5f - cap * .5f, c ? "R" : "L");
                g.rect(mx, by, mw, bh, hex(T.field));
                const float lv = mm_[c].level;
                if (lv > 1e-4f) {
                    const float x = xpos(std::max(-60.f, peak_db(lv)));
                    if (x > mx) g.rect(mx, by, x - mx, bh, hex(heat(lv) > 0.5f ? T.text : T.text2));
                }
                if (mm_[c].hold > 1e-4f) g.rect(xpos(std::max(-60.f, peak_db(mm_[c].hold))), by, T.rule_heavy, bh, hex(T.text));
            }
            if (over_master(m)) g.rect(mx + mw - 8, y0 + U, 8, 2 * bh + 3, hex(T.clip));   // LV42: the limiter worked hard; until touched
            const float sy = y0 + U + 2 * bh + 3 + U;
            static const float kDb[6] = {-48, -24, -12, -6, 0, 6};
            nvgBeginPath(vg);
            nvgRect(vg, mx, sy, mw, T.rule_w);
            for (float d : kDb) nvgRect(vg, xpos(d), sy, T.rule_w, T.scale_minor);
            nvgFillColor(vg, hex(T.text3));
            nvgFill(vg);
            for (float d : kDb) {
                std::snprintf(txt, sizeof txt, d > 0 ? "+%d" : "%d", int(d));
                g.text_cap(xpos(d), sy + T.scale_minor + 2, kMono, T.fs11, NVG_ALIGN_CENTER, hex(d == 0 ? T.text2 : T.text3), txt);
            }
        }
        // MASTER FX: the eight master knobs in Q-Link order. Over them, where their Q-Links are:
        // reversed ON THE Q-LINKS in MASTER, else the way to put them there.
        const bool master_knobs = knob_target(m.sv) == KnobTarget::Master;
        auto section_head = [&](float y, const char* name, bool on, const char* hint) {
            g.hrule(r.x + 1, y, r.w - 1);
            const float ly = y + (T.snd_head_h - cap) * .5f;
            const float tw = g.measure(kLegend, T.fs_legend, name) + T.fs_legend * T.track_label * float(std::strlen(name)) + 4 * U;
            if (on) g.reversed(r.x + 1, y + 1, tw, T.snd_head_h - 1);
            g.legend(lx, ly, name, on ? hex(T.ink) : hex(T.text2));
            g.legend(rx, ly, on ? "ON THE Q-LINKS" : hint, on ? hex(T.text) : hex(T.text3), NVG_ALIGN_RIGHT);
            g.hrule(r.x + 1, y + T.snd_head_h, r.w - 1, hex(T.rule_faint));
        };
        const int fs = ret_slot(m);
        if (fs >= 0) {   // FX5: a RETURN or MASTER FX bank on the Q-Links: its knobs here
            char name[40];
            std::snprintf(name, sizeof name, "%s  \xC2\xB7  %s", fx_panel_name(fs), m.ev.fx_knob[fs][0].text);
            section_head(p_mcell(0).y - T.snd_head_h, name, true, "");
            for (int k = 1; k < 8; ++k)
                draw_master_cell(f, p_mcell(k), m.ev.fx_knob[fs][k], k, false, m.sv.qlink_touched >> k & 1u, -1.f, 0.f, 2);
            // TYPE: the type and its picture (no scale: TYPE is a list).
            const Rect c = p_mcell(0);
            const bool t0 = m.sv.qlink_touched & 1u;
            g.reversed(c.x + 1, c.y + 1, c.w - 1, c.h - 1, t0 ? 1.f : 0.f);
            const NVGcolor ink = Gfx::rev_ink(hex(T.text), t0 ? 1.f : 0.f), ink3 = Gfx::rev_ink(hex(T.text3), t0 ? 1.f : 0.f);
            const float ly = c.y + U + 3;
            g.text(lx, ly + T.fs14 * T.cap_h, kSansSemi, T.fs14, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, Gfx::rev_ink(hex(T.text2), t0 ? 1.f : 0.f), "TYPE");
            g.text_cap(c.r() - 2 * U, ly + 1, kMono, T.fs11, NVG_ALIGN_RIGHT, ink3, "Q1");
            const float vb = c.y + 4 * U + 3 + T.fs22 * T.cap_h;
            g.text_fit(lx, vb, c.w - 4 * U, kSansBold, T.fs22, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink, m.ev.fx_knob[fs][0].text);
            draw_fx_picture(g, {lx, vb + U, c.w - 4 * U, c.b() - vb - 2 * U}, fx_slot_category(m.ev, fs), m.ev.fx_knob[fs], ink, ink3);
        } else {
        section_head(p_mcell(0).y - T.snd_head_h, "MASTER FX", master_knobs, "PRESS MASTER: Q-LINKS");
        for (int k = 0; k < 8; ++k) {   // WM7: lit when this bank's Q-Link that turns it is touched
            const int q = master_knobs ? master_knob_of(m.sv.master_bank ? 1 : 0, MasterKnob::Master, k) : -1;
            const bool touched = q >= 0 && (m.sv.qlink_touched >> q & 1u);
            draw_master_cell(f, p_mcell(k), m.ev.master[k], k, drags_.holds(master_drag(m, k)), touched,
                             saved_master(m, 0, k), rx_.is_master(0, k) ? rx_.k(f.now) : 0.f);
        }
        }
        // MASTER 2: WARMTH, and the scope beside it (FX5: the returns' list in its place).
        const Rect w = p_m2cell();
        section_head(w.y - T.snd_head_h, "MASTER 2", master_knobs && m.sv.master_bank, "MASTER, THEN KNOBS: Q2");
        if (m.ev.master2[0].name[0]) {
            const int q = master_knobs ? master_knob_of(m.sv.master_bank ? 1 : 0, MasterKnob::Master2, kM2Warmth) : -1;   // WM7
            const bool touched = q >= 0 && (m.sv.qlink_touched >> q & 1u);
            draw_master_cell(f, w, m.ev.master2[0], 0, drags_.holds(warmth_drag(m)), touched, saved_master(m, 1, 0),
                             rx_.is_master(1, 0) ? rx_.k(f.now) : 0.f, 1);
        }
        if (fx_view_ok(m.ev)) {
            draw_returns(f, returns_rect());
        } else {
            const Rect sc{w.r(), w.y, r.r() - w.r(), w.h};
            g.vrule(sc.x, sc.y + 1, sc.h - 1, hex(T.rule_faint));
            g.legend(sc.x + 2 * U, sc.y + U + 3, "SCOPE");
            const float mid = Gfx::snap(sc.y + sc.h * .5f + U), amp = sc.h * .5f - 3 * U;
            g.hrule(sc.x + 2 * U, mid, sc.w - 4 * U, hex(T.rule_faint));
            nvgBeginPath(vg);
            for (int i = 0; i < 256; ++i) {
                const float x = sc.x + 2 * U + (sc.w - 4 * U) * float(i) / 255.f;
                const float y = mid - std::clamp(m.ev.scope[i], -1.f, 1.f) * amp;
                if (i == 0) nvgMoveTo(vg, x, y); else nvgLineTo(vg, x, y);
            }
            nvgStrokeColor(vg, hex(T.text2));
            nvgStrokeWidth(vg, T.sw1_5);
            nvgStroke(vg);
        }
        g.hrule(r.x + 1, w.b(), r.w - 1);
    }

    // A master parameter as a Q-Link cell: name and Q-number, the value with its unit, the
    // engraved scale; reversed under the hand, the saved value hollow on the scale (D4).
    void draw_master_cell(Frame& f, const Rect& c, const ParamView& pv, int k, bool finger, bool touched, float saved, float rk,
                          int bank = 0) {   // bank 2: an effect slot's knob (FX5): no macro tag, no motion lane
        Gfx& g = f.g;
        const float U = T.grid_unit;
        const float rev = finger || touched ? 1.f : 0.f;
        if (k % 2) g.vrule(c.x, c.y + 1, c.h - 1, hex(T.rule_faint));
        if (k >= 2) g.hrule(c.x + 1, c.y, c.w - 1, hex(T.rule_faint));
        g.reversed(c.x + 1, c.y + 1, c.w - 1, c.h - 1, rev);
        const NVGcolor ink = Gfx::rev_ink(hex(T.text), rev), ink2 = Gfx::rev_ink(hex(T.text2), rev), ink3 = Gfx::rev_ink(hex(T.text3), rev);
        const NVGcolor ground = mix(hex(T.bg), hex(T.invert), rev);
        const float lx = c.x + 2 * U, rx = c.r() - 2 * U, ly = c.y + U + 3;
        if (bank == 2 && !pv.name[0]) {   // an effect slot's unused knob
            g.text_cap(lx, ly, kSansSemi, T.fs14, NVG_ALIGN_LEFT, ink3, "\xE2\x80\x94");
            return;
        }
        g.text_fit(lx, ly + T.fs14 * T.cap_h, rx - lx - 3 * U, kSansSemi, T.fs14, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink2, pv.name);
        char qn[4] = {'Q', char('1' + k), 0, 0};
        if (bank < 2 && rk < 0.5f && learn_caught(f.m.ev, bank ? kMacroTrackMaster2 : kMacroTrackMaster, k)) {   // a macro learning caught it
            char tag[8];
            caught_tag_text(f.m.ev, tag, sizeof tag);
            draw_ink_tag(g, rx, ly, 1.f, tag, true, rev);
        } else if (rk < 0.5f) {
            g.text_cap(rx, ly + 1, kMono, T.fs11, NVG_ALIGN_RIGHT, ink3, qn);
        }
        // LV34: the knob's motion lane: MOTION under the Q-number (ink while a recorded move plays,
        // with the lock mark after the name: ParamView.locked_here); written now: a vermilion frame
        // and REC, as on the strip.
        const KnobMotion mo = bank < 2 ? lane_motion(f.m.ev, master_lane(bank, k)) : KnobMotion::None;
        if (pv.locked_here)
            g.rect(lx + std::min(g.measure(kSansSemi, T.fs14, pv.name), rx - lx - 3 * U) + U, ly + 1, T.lock_mark, T.lock_mark, ink);
        if (mo == KnobMotion::Recorded || mo == KnobMotion::Heard)
            draw_motion_mark(g, rx, ly + T.fs14 * T.cap_h + 3, mo == KnobMotion::Heard ? ink : ink2);
        char num[16], unit[16];
        value_unit(pv.text, num, sizeof num, unit, sizeof unit);
        const float vb = c.y + 4 * U + 3 + T.fs30 * T.cap_h;
        const float uw = unit[0] ? g.measure(kSansSemi, T.fs15, unit) + 3 : 0.f;
        const float vw = std::min(g.measure(kMonoBold, T.fs30, num), rx - lx - uw);
        g.text_fit(lx, vb, rx - lx - uw, kMonoBold, T.fs30, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink, num);
        if (unit[0]) g.text(lx + vw + 3, vb, kSansSemi, T.fs15, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink2, unit);
        Gfx::Scale sc;
        sc.value = pv.value;
        sc.base = std::fabs(pv.base - pv.value) > 0.01f ? std::clamp(pv.base, 0.f, 1.f) : -1.f;
        sc.bipolar = pv.bipolar;
        sc.needle = U + 1;
        sc.ink = ink;
        sc.dim = ink3;
        const float sy = c.b() - 2 * U + 3;
        g.scale(lx, sy, rx - lx, sc);
        if (saved_differs(saved, pv.value)) draw_saved_on_scale(g, lx, sy, rx - lx, saved, ink, ground);
        if (rk > 0.01f) {
            draw_saved_on_scale(g, lx, sy, rx - lx, pv.value, scale_alpha(ink, rk), scale_alpha(ground, rk));
            draw_saved_tag(g, rx, ly, rk, true, rev);
        }
        if (finger || touched) g.hand(c.x + 1, c.y + 1, c.w - 2, c.h - 2, 1.f, -2, T.hand_arm + 2, hex(T.light));
        if (mo == KnobMotion::Recording) {
            g.frame(c.x + 1, c.y + 1, c.w - 1, c.h - 1, T.rule_heavy, hex(T.rec));
            const float tw = g.measure(kSansBold, T.fs11, "REC") + U, tx = rx - tw - 3 * U, ty = c.y + U - 1;
            g.rect(tx, ty, tw, 2 * U, hex(T.rec));
            g.text_cap(tx + tw * .5f, ty + (2 * U - T.fs11 * T.cap_h) * .5f, kSansBold, T.fs11, NVG_ALIGN_CENTER, hex(T.ink), "REC");
        }
    }

    // A finger drags track t's row `what` (0 level, 1 pan, 2 / 3 sends).
    bool drag_on(int t, int what) const {
        for (const Drag& d : drag_) {
            if (d.strip < 0 || (d.what >= 4 ? d.what - 2 : d.what) != what) continue;   // SEND C / D on the send rows
            if (d.t.track == t) return true;
        }
        return false;
    }
    float dim_k(const TrackView& tv, bool any_solo) const { return dim(tv, any_solo); }

    // Touch (the panel): every ruled cell is its target. ID: select; PAN, SEND A / B: the row (pan
    // follows the finger across, or like a knob up / down; a send like a knob); LEVEL with the
    // readout: the fader (the cap stays under the finger); M / S; a master cell drags like its knob.
    bool press_panel(Frame& f, Pointer& p) {
        const int reference = reference_at(f.m, p.x, p.y);
        if (reference >= 0) {
            ref_touch_[p.id] = reference;
            drag_[p.id] = {};
            ret_down_[p.id & 7] = -1;
            return true;
        }
        const int id = p.id;
        drag_[id] = {};
        const Model& m = f.m;
        const int fs = ret_slot(m);
        for (int k = 0; k < 8; ++k)
            if (p_mcell(k).contains(p.x, p.y)) { drags_.press(f, p, fs >= 0 ? knob_drag(m, k) : master_drag(m, k)); return true; }
        ret_down_[id & 7] = fx_view_ok(m.ev) ? return_at(p.x, p.y) : -1;
        if (ret_down_[id & 7] >= 0) return true;
        if (m.ev.master2[0].name[0] && p_m2cell().contains(p.x, p.y)) { drags_.press(f, p, warmth_drag(m)); return true; }
        for (int i = 0; i < 8; ++i) {
            const int t = m.bank_first_track() + i;
            if (t >= m.ev.track_count) continue;
            if (!p_strip(i).contains(p.x, p.y)) continue;
            if (p_level(i).contains(p.x, p.y)) drag_[id] = start(i, 0, m.ev.tracks[t].level);
            const bool cd = mix_cd(mix_page(m)) && m.ev.version >= 45;
            for (int what = 1; what <= 3; ++what) {
                if (!p_row(i, what).contains(p.x, p.y)) continue;
                if (cd && what >= 2) drag_[id] = start(i, what + 2, float(m.ev.send_cd[what - 2][t]) / 127.f);   // 4 SEND C, 5 SEND D
                else drag_[id] = start(i, what, what == 1 ? m.ev.pan[t] : m.ev.send[what - 2][t]);
            }
            Drag& d = drag_[id];
            if (d.strip >= 0 && d.what >= 4) {   // SEND C / D: set directly; the Q-Link touched where it addresses the row
                d.t = {};
                d.t.kind = DragKind::Send;
                d.t.track = t;
                d.t.index = d.what - 2;
                if (knob_target(m.sv) == KnobTarget::Mixer && mix_page(m) == d.what) d.t.qlink = i;
                if (d.t.qlink >= 0) f.act.control(qlink(d.t.qlink), EventKind::Touch);
                d.acc.begin(p.y, f.now);
            } else if (d.strip >= 0) {
                d.t = mixer_drag(m, t, d.what);
                if (d.t.qlink >= 0) f.act.control(qlink(d.t.qlink), EventKind::Touch);
                if (d.what == 1) {
                    const Rect pb = p_pan_scale(i);
                    set(f, d, (p.x - pb.x) / pb.w);
                    d.v0 = std::clamp((p.x - pb.x) / pb.w, 0.f, 1.f);
                }
                d.acc.begin(p.y, f.now);
            }
            return true;
        }
        return p_master().contains(p.x, p.y);
    }
    void release_panel(Frame& f, Pointer& p) {
        const int rd = ret_down_[p.id & 7];
        ret_down_[p.id & 7] = -1;
        if (rd >= 0) {   // FX5: a tap on a return's line opens its type sheet
            if (return_at(p.x, p.y) == rd) f.act.app().open_fx_sheet(rd);
            return;
        }
        for (int k = 0; k < 8; ++k) {
            const int t = f.m.bank_first_track() + k;
            if (t >= f.m.ev.track_count) continue;
            const TrackView& tv = f.m.ev.tracks[t];
            if (p_ms(k, false).contains(p.x, p.y)) f.act.mute(t, !tv.mute);
            else if (p_ms(k, true).contains(p.x, p.y)) f.act.solo(t, !tv.solo);
            else if (p_id(k).contains(p.x, p.y)) f.act.cmd(Cmd::SelectTrack, t);
        }
    }

private:
    int ret_down_[8] = {-1, -1, -1, -1, -1, -1, -1, -1};   // per pointer: the return line pressed (FX5)
    Rect tracks_, master_;
    Widget* master_view_ = nullptr;
    Widget* group_view_ = nullptr;
    Widget* capture_view_ = nullptr;
    Meter meter_[8], mm_[2];
    Spring val_[4][8];   // level, pan, send A, send B per strip
    Spring band_y_{0, T.sp_band}, band_h_{0, T.sp_band}, band_k_{0, T.sp_ui};
    Spring label_y_{0, T.sp_band}, level_k_{0, T.sp_ui}, spot_k_{0, T.sp_ui}, spot_x_{0, T.sp_band};
    PerPointer<Drag> drag_;
    PerPointer<int> input_touch_{-1};
    PerPointer<int> ref_touch_{-1};
    ValueDrags drags_;   // the master rings
    DoubleTap taps_;
    HandFrame hand_;
    Spring tab_x_{0, T.sp_hand}, tab_k_{0, T.sp_ui};   // the panel's ink tab on the selected channel
    RestoreRx rx_;
    bool ref_panel_ = false;
    bool input_panel_ = false;
};

}  // namespace

Widget* make_mixer(Widget& parent) { return parent.add<Mixer>(); }

}  // namespace kern::ui
