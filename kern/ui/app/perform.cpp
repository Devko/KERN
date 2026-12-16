// KERN UI: PERFORM, the home page. Answers at a glance, from a metre away: what is playing (lanes
// with the playhead, trig flashes, levels, mutes), what comes next (NOW / NEXT with the bars left,
// the pattern grid) and what the hand is on (selected lane, held step, scenes and crossfader; the
// Q-Link strip below).
//
// Graphite & Light (spikes/ui-look): every lane, card and pill is a raised slab; empty steps are
// recessed slots; steps with a trig are lit in the track colour and go white-hot on the trig; the
// playhead is a beam of light per lane. White = the hand (held), amber = will happen (queued).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "machines.hpp"
#include "ui/app/app.hpp"
#include "ui/app/clip_matrix.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/feedback_fx.hpp"
#include "ui/app/knobs.hpp"
#include "ui/app/live_row.hpp"
#include "ui/app/perform_bank.hpp"
#include "ui/app/perform_logic.hpp"
#include "ui/app/shift_map.hpp"
#include "personalities/step/bindings.hpp"
#include "personalities/step/song_view.hpp"
#include "ui/app/theme.hpp"
#include "ui/app/song_return_ui.hpp"
#include "ui/app/vary_logic.hpp"
#include "ui/app/touch.hpp"
#include "ui/kit/layer.hpp"

namespace kern::ui {
namespace {

const float &kLanesX = T.pad, &kLanesR = T.lanes_r;
const float& kHeadW = T.lane_head_w;
const float& kColX = T.col_x;   // right column
inline float kColW() { return th::W - T.pad - kColX; }
const float& kBanksH = T.banks_h;   // bank overview under the lanes
const float& kRulerH = T.perform_ruler_h;   // step numbers above the lanes
inline const Col &kSceneA = T.scene_a, &kSceneB = T.scene_b, &kQueue = T.queue;

// Lane header geometry: M and S badges, right-aligned in the header.
constexpr float kBadge = 28;
inline float badge_m_x() { return kHeadW - 66; }
inline float badge_s_x() { return kHeadW - 34; }
constexpr float kMeterW = 6, kMeterR = 20;   // meter width, its distance from the lane's right edge

// A slab's face without its shadow (the lanes' cached layer draws the shadows per band).
void slab_face(Gfx& g, float x, float y, float w, float h, float r, float lift) {
    const NVGpaint p = nvgLinearGradient(g.vg, x, y, x, y + h, brighten(hex(T.slab_hi), 0.06f * lift),
                                         brighten(hex(T.slab_lo), 0.04f * lift));
    nvgBeginPath(g.vg);
    nvgRoundedRect(g.vg, x, y, w, h, r);
    nvgFillPaint(g.vg, p);
    nvgFill(g.vg);
    g.sheen(x, y, w, h, r, T.sheen * (1.f + lift));
}

// A rounded rect filled with a paint.
void fill_paint(NVGcontext* vg, float x, float y, float w, float h, float r, NVGpaint p) {
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, w, h, r);
    nvgFillPaint(vg, p);
    nvgFill(vg);
}

// Step cell geometry inside a lane's step area: groups of four with a wider gap. The panel
// (look.panel) sets its steps on fixed pitches: layout.perform.panel.step_*; x is the first step.
// n is the lanes' column count: 32, or 64 when a track of the pattern is longer than 32 (SQ3; the
// panel then uses the *64 pitches, so all 64 steps of every lane fit the same width).
struct StepGrid {
    float x = 0, w = 0;
    bool panel = false;
    int n = 32;
    static inline const float &kGap = T.step_gap, &kGroupGap = T.step_group_gap;
    bool wide() const { return n > 32; }
    float cell_w() const {
        if (panel) return wide() ? T.pp_step_w64 : T.pp_step_w;
        return (w - kGroupGap * float(n / 4 - 1) - kGap * float(n - n / 4)) / float(n);
    }
    float cell_x(int s) const {
        if (panel) return x + float(s) * (wide() ? T.pp_step_pitch64 : T.pp_step_pitch) + float(s / 4) * (wide() ? T.pp_step_group64 : T.pp_step_group);
        return x + float(s) * (cell_w() + kGap) + float(s / 4) * (kGroupGap - kGap);
    }
    float end_x() const { return cell_x(n - 1) + cell_w(); }
    // Continuous position (sub-step) to x at the cell's centre line.
    float pos_x(float p) const {
        const int s = std::clamp(int(p), 0, n - 1);
        const float fr = p - float(s);
        const float a = cell_x(s) + cell_w() * .5f;
        const float b = s < n - 1 ? cell_x(s + 1) + cell_w() * .5f : a + cell_w() + kGap;
        return a + (b - a) * fr;
    }
    int step_at(float px) const {
        const float g = panel ? (wide() ? T.pp_step_pitch64 - T.pp_step_w64 : T.pp_step_pitch - T.pp_step_w) : kGap;
        for (int s = 0; s < n; ++s)
            if (px >= cell_x(s) - g && px < cell_x(s) + cell_w() + g) return s;
        return -1;
    }
};

// SQ4: a lane's speed and play mode after its length when they are not 1X FWD (" · 1/2X PING"),
// else empty: the columns are steps, so a 1/2X lane's trigs are twice as far apart in time.
inline void lane_timing(const Model& m, int t, char* out, std::size_t n) {
    const int sp = m.speed(t), md = m.play_mode(t);
    if (sp == kSpeedX1 && md == kPlayFwd) { out[0] = 0; return; }
    if (md == kPlayFwd) std::snprintf(out, n, " \xC2\xB7 %s", speed_name(sp));
    else if (sp == kSpeedX1) std::snprintf(out, n, " \xC2\xB7 %s", play_mode_name(md));
    else std::snprintf(out, n, " \xC2\xB7 %s %s", speed_name(sp), play_mode_name(md));
}

// The lanes' column count (SQ3): 64 while any track of the pattern is longer than 32 steps, so
// every lane keeps the same time scale; else 32 (a 16-step lane repeats as a ghost).
inline int lane_cols(const Model& m) {
    for (int t = 0; t < m.ev.track_count && t < kMaxTracks; ++t)
        if (m.ev.tracks[t].length > 32) return kTrackSteps;
    return 32;
}

// ------------------------------------------------------------------------------------ the panel

// The instrument panel's PERFORM (spikes/ui-look-2/panel/perform.html): lanes as ruled rows over
// [0, col_x), the right column NOW / NEXT, patterns, scenes and the perform buttons, the bottom row
// the pad bank and ARP. Every position is on the 8 px unit; type is set by its cap top.
namespace pn {
inline float U() { return T.grid_unit; }
inline float lanes_y() { return th::kMainY + T.pp_head_h; }                     // first lane's top
inline float foot_y() { return th::kMainY + th::kMainH - T.pp_foot_h; }          // the bottom row
inline NVGcolor ink(float a = 1.f) { return hex(T.text, a); }
inline NVGcolor ink2(float a = 1.f) { return hex(T.text2, a); }
inline NVGcolor ink3(float a = 1.f) { return hex(T.text3, a); }
inline NVGcolor ink4(float a = 1.f) { return hex(T.faint, a); }
inline NVGcolor ground(float a = 1.f) { return hex(T.bg, a); }
inline NVGcolor amber(float a = 1.f) { return hex(T.queue, a); }
inline NVGcolor red(float a = 1.f) { return hex(T.rec, a); }
// Cap top that centres a `size` cap height in the band y .. y + h.
inline float cap_mid(float y, float h, float size) { return y + (h - size * T.cap_h) * .5f; }
// The lane meter's dB-ish scale (as draw_meter): quiet tracks still move.
inline float meter_map(float l) { return l <= 0 ? 0.f : std::clamp(1.f + std::log10(std::max(l, 1e-4f)) / 2.4f, 0.f, 1.f); }

// Diagonal hatch ("/" lines layout.hatch.gap apart) over x, y, w, h as stroked lines, at the
// token's 5 px (Gfx::hatch's 8 x 8 image tile rounds the period to 4 px).
inline void hatch_lines(Gfx& g, float x, float y, float w, float h, NVGcolor c) {
    const float gap = std::max(3.f, T.hatch_gap);
    nvgSave(g.vg);
    nvgIntersectScissor(g.vg, x, y, w, h);
    nvgBeginPath(g.vg);
    for (float d = gap * .5f; d < w + h; d += gap) {
        nvgMoveTo(g.vg, x + d - h, y + h);
        nvgLineTo(g.vg, x + d, y);
    }
    nvgStrokeColor(g.vg, c);
    nvgStrokeWidth(g.vg, T.rule_heavy * .75f);
    nvgStroke(g.vg);
    nvgRestore(g.vg);
}

// The action receipts (feedback_fx.hpp) drawn flat and square for the panel: the same envelopes
// (motion.receipt.*, the receipt / collapse / ghost springs), rects and pixel frames instead of
// rounded strokes and glows. Entered: the block pops and flashes ink; removed: it collapses; DELETE:
// red, collapsing; pasted: it lands from larger with an ink frame; COPY's ghost flies as an ink
// outline; COPY's source an ink frame; cancelled: the amber frame draws in; a mute / solo landed: a
// frame bursts from the cell, amber turning ink when it waited, and the line it landed on flashes.
inline Cell scaled(const Cell& c, float sx, float sy) {
    const float w = c.w * sx, h = c.h * sy;
    return {c.x + (c.w - w) / 2, c.y + (c.h - h) / 2, w, h, 0};
}
inline void rx_pop_in(Gfx& g, const Cell& c, NVGcolor tc, float age) {
    if (age < 0) return;
    const Cell k = scaled(c, 1.f + T.rx_pop * spring_offset(age, T.sp_receipt), 1.f + T.rx_pop * spring_offset(age, T.sp_receipt));
    g.rect(k.x, k.y, k.w, k.h, tc);
    if (const float l = decay(age, T.rx_flash); l > 0.01f) g.rect(k.x, k.y, k.w, k.h, ink(0.55f * l));
}
inline void rx_pop_out(Gfx& g, const Cell& c, NVGcolor tc, float age) {
    if (age < 0) return;
    const float k = spring_offset(age, T.sp_collapse);
    if (k < 0.02f) return;
    const Cell b = scaled(c, 0.5f + 0.5f * k, k);
    g.rect(b.x, b.y, b.w, b.h, scale_alpha(tc, 0.75f * k));
    g.frame(c.x - 1, c.y - 1, c.w + 2, c.h + 2, T.rule_w, ink(0.45f * decay(age, T.rx_flash)));
}
inline void rx_clear(Gfx& g, const Cell& c, float age) {
    if (age < 0) return;
    const float k = spring_offset(age, T.sp_collapse), l = decay(age, T.rx_flash);
    if (k > 0.02f) {
        const Cell b = scaled(c, 1.f, k);
        g.rect(b.x, b.y, b.w, b.h, mix(red(), ink(), 0.5f * l));
    }
    g.frame(c.x - 1, c.y - 1, c.w + 2, c.h + 2, T.rule_heavy, red(0.9f * l));
}
inline void rx_land(Gfx& g, const Cell& c, NVGcolor tc, float age, bool lit = true) {
    if (age < 0) return;
    const float s = 1.f + T.rx_land * spring_offset(age, T.sp_receipt), l = decay(age, T.rx_flash);
    const Cell k = scaled(c, s, s);
    if (lit) g.rect(k.x, k.y, k.w, k.h, tc);
    if (l > 0.01f) g.rect(k.x, k.y, k.w, k.h, ink(0.35f * l));
    g.frame(k.x - 2, k.y - 2, k.w + 4, k.h + 4, T.rule_heavy, ink(0.9f * decay(age, T.rx_flash * 2)));
}
inline void rx_ghost(Gfx& g, const Cell& from, const Cell& to, float age) {
    if (age < 0) return;
    const float p = spring_offset(age, T.sp_ghost), a = T.rx_ghost * std::min(1.f, p * 3.f);
    if (a < 0.01f) return;
    const Cell c{lerp(to.x, from.x, p), lerp(to.y, from.y, p), lerp(to.w, from.w, p), lerp(to.h, from.h, p), 0};
    g.rect(c.x, c.y, c.w, c.h, ink(0.3f * a));
    g.frame(c.x, c.y, c.w, c.h, T.rule_heavy, ink(a));
}
inline void rx_source(Gfx& g, const Cell& c) { g.frame(c.x - 2, c.y - 2, c.w + 4, c.h + 4, T.rule_heavy, ink()); }
inline void rx_cancel(Gfx& g, const Cell& c, float age) {
    if (age < 0) return;
    const float l = decay(age, T.rx_flash * 2.f);
    if (l < 0.01f) return;
    const float d = std::round(T.rx_cancel_in * (1.f - spring_offset(age, T.sp_collapse)));
    g.frame(c.x + d, c.y + d, std::max(0.f, c.w - 2 * d), std::max(0.f, c.h - 2 * d), T.rule_heavy, amber(0.9f * l));
}
inline void rx_area(Gfx& g, const Cell& c, NVGcolor col, float age) {
    if (age < 0) return;
    const float l = decay(age, T.rx_flash * 1.5f);
    if (l < 0.01f) return;
    g.rect(c.x, c.y, c.w, c.h, scale_alpha(col, 0.16f * l));
    g.frame(c.x + 1, c.y + 1, c.w - 2, c.h - 2, T.rule_heavy, scale_alpha(col, 0.85f * l));
}
inline void rx_badge_land(Gfx& g, const Cell& b, bool quantized, float age, float line_x, float line_y, float line_h) {
    if (age < 0) return;
    const float l = decay(age, T.rx_flash * 1.5f);
    if (l < 0.01f) return;
    const NVGcolor c = quantized ? mix(amber(), ink(), smoothstep(0.f, 0.12f, age)) : ink();
    const float d = std::round(T.rx_burst * (1.f - spring_offset(age, T.sp_collapse)));
    g.frame(b.x - d, b.y - d, b.w + 2 * d, b.h + 2 * d, T.rule_heavy, scale_alpha(c, 0.9f * l));
    if (quantized && line_x >= 0) g.rect(Gfx::snap(line_x - 1), line_y, T.rule_heavy, line_h, scale_alpha(c, l));
}
}  // namespace pn

// ------------------------------------------------------------------------------------ lane

class Lane : public Widget {
public:
    explicit Lane(int slot) : slot_(slot) {}
    bool hittable() const override { return true; }

    int track(const Model& m) const { return m.bank_first_track() + slot_; }

    void update(Frame& f) override {
        const Model& m = f.m;
        const int t = track(m);
        const bool exists = t < m.ev.track_count;
        const TrackView& tv = m.ev.tracks[t];
        bool any_solo = false;
        for (int i = 0; i < m.ev.track_count; ++i) any_solo |= m.ev.tracks[i].solo != 0;
        const float target = !exists ? 0.15f : tv.mute ? 0.3f : (any_solo && !tv.solo) ? 0.3f : 1.f;
        fade_.retarget(target, float(f.now), th::kMuteFade);
        if (fade_.active(float(f.now))) f.keep_alive();
        sel_.set(m.ev.selected_track == t ? 1.f : 0.f);
        if (sel_.step(f.dt)) f.keep_alive();
        cols_ = lane_cols(m);
        const uint64_t hm = f.act.app().held_mask(t);
        held_.set(hm ? 1.f : 0.f);
        if (hm) held_mask_ = hm;
        if (held_.step(f.dt)) f.keep_alive();
        // Trig flash: the step that played when last_trig_frame changed.
        if (tv.last_trig_frame != last_trig_) {
            last_trig_ = tv.last_trig_frame;
            flash_step_ = tv.playing_step;
        }
        if (meter_.step(exists ? tv.meter : 0.f, f.dt)) f.keep_alive();
        rec_flash_.update(m, f.now);
    }

    // Everything that changes only on edits, mutes and selection: drawn into the page's layer.
    uint64_t static_key(const Model& m) const {
        const int t = track(m);
        struct K {
            TrackView tv;
            int exists, sel_q;
            float y, h;
            uint64_t trigs, locks, probs, cond, retrig, micro;
            uint8_t vel[kTrackSteps];
            int arp, cols, speed, mode;
        } k{};
        k.tv = m.ev.tracks[t];
        k.tv.playing_step = 0; k.tv.meter = 0; k.tv.last_trig_frame = 0; k.tv.audible = 0; k.tv.level = 0;
        k.exists = t < m.ev.track_count;
        k.sel_q = int(sel_.x * 48.f + .5f);
        k.y = rect.y;
        k.h = rect.h;
        k.trigs = m.trigs(t);
        k.locks = m.locks(t);
        k.probs = m.probs(t);
        std::memcpy(k.vel, m.ev.velocity64[t], sizeof k.vel);
        k.cols = lane_cols(m);
        k.speed = m.speed(t);
        k.mode = m.play_mode(t);
        if (m.v6()) {
            k.cond = m.ev.cond_mask64[t];
            k.retrig = m.ev.retrig_mask64[t];
            k.micro = m.ev.micro_mask64[t];
            k.arp = m.arp_on(t);
        }
        return fnv(&k, sizeof k);
    }

    // Steps sit 12 px in from the lane's top and bottom; the colour edge spans the same height.
    float step_y() const { return rect.y + 12; }
    float step_h() const { return rect.h - 24; }

    // The lane's shadow (drawn per band in the layer, with the neighbour's above).
    void draw_shadow(Gfx& g) const {
        const Rect r = rect;
        g.shadow(r.x, r.y, r.w, r.h, T.r12, T.shadow_blur, T.shadow_dy, T.shadow_a);
        g.shadow(r.x, r.y, r.w, r.h, T.r12, 3, 1, T.shadow_a);
    }

    // ---- the panel (look.panel): a ruled row. ID numeral in the track's ID colour, name, data
    // line; M and S as full-height cells (reversed when on); trigs as flat blocks of the ID colour,
    // hollow on a muted lane, at 32 % beyond the lane's length; the length stop an engraved rule;
    // the meter a printed well with an ink level.
    float ms_x(bool solo) const { return rect.x + T.pp_ms_x + (solo ? T.pp_ms_w : 0.f); }
    float panel_sy() const { return rect.y + T.pp_step_in; }
    float panel_sh() const { return rect.h - 2 * T.pp_step_in; }
    float meter_x() const { return rect.r() - 3 * pn::U(); }

    void draw_static_panel(Frame& f) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const int t = track(m);
        const bool exists = t < m.ev.track_count;
        const TrackView& tv = m.ev.tracks[t];
        const NVGcolor tc = track_col(tv.colour);
        const Rect r = rect;
        const float U = pn::U();
        const bool muted = exists && tv.mute, sel = exists && m.ev.selected_track == t;
        if (slot_ > 0) g.hrule(r.x, r.y, r.w, hex(T.rule_faint));
        // M and S columns ruled through every row, so the table reads as one.
        for (int i = 0; i < 3; ++i) g.vrule(r.x + T.pp_ms_x + T.pp_ms_w * float(i), r.y + 1, r.h - 1, hex(T.rule_faint));
        if (exists) {
            // The selected strip gets a solid number tab in its pad colour.
            if (sel) {
                g.rect(r.x + 1, r.y + 1, T.pp_ms_x - 1, r.h - 1, hex(T.field));
                g.rect(r.x + U, r.y + U, 3 * U, r.h - 2 * U, muted ? pn::ink3() : tc);
            }
            // A lane under 64 px (the live-state row's room) lifts its name; the data line keeps to
            // the foot.
            const float lift = std::clamp((8 * U - r.h) * .25f, 0.f, U);
            char id[4];
            std::snprintf(id, sizeof id, "%02d", (t + 1) % 100);
            g.text_cap(r.x + 2.5f * U, pn::cap_mid(r.y, r.h, T.fs18), kSansBold, T.fs18,
                       NVG_ALIGN_CENTER, sel ? pn::ground() : muted ? pn::ink4() : tc, id);
            const float nx = r.x + 5 * U, nw = T.pp_ms_x - 6 * U;
            g.text_fit(nx, r.y + 12 - lift + T.fs24 * T.cap_h, nw, sel ? kSansBold : kSansSemi, T.fs24,
                       NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, muted ? pn::ink4() : pn::ink(), tv.name);
            // Data line: machine and length; an ARP plate in front while the arp is on.
            float sx = nx;
            const float dy = r.y + r.h - 20;
            if (m.arp_on(t)) {
                const float aw = g.measure(kSansBold, T.fs11, "ARP") + U;
                g.rect(sx, dy - 3, aw, 15, muted ? pn::ink4() : pn::ink2());
                g.text_cap(sx + aw * .5f, pn::cap_mid(dy - 3, 15, T.fs11), kSansBold, T.fs11, NVG_ALIGN_CENTER, pn::ground(), "ARP");
                sx += aw + U * .5f;
            }
            char sub[48], tm[16];
            const char* mach = machine_label(tv.machine);
            const float room = r.x + T.pp_ms_x - U - sx;
            lane_timing(m, t, tm, sizeof tm);
            std::snprintf(sub, sizeof sub, "%s \xC2\xB7 %d%s", mach, tv.length, tm);
            if (g.measure(kSans, T.fs13, sub) > room) std::snprintf(sub, sizeof sub, "%d STEPS%s", tv.length, tm);
            if (g.measure(kSans, T.fs13, sub) > room) std::snprintf(sub, sizeof sub, "%d%s", tv.length, tm);
            g.text_cap(sx, dy, kSans, T.fs13, NVG_ALIGN_LEFT, muted ? pn::ink4() : pn::ink3(), sub);
            // M and S: on = the reversed cell (engaged), off = the letter in ink4.
            for (int i = 0; i < 2; ++i) {
                const bool on = i ? tv.solo : tv.mute;
                const float x = ms_x(i == 1);
                if (on) g.reversed(x + 1, r.y + 1, T.pp_ms_w - 1, r.h - 1);
                g.text_cap(x + T.pp_ms_w * .5f, pn::cap_mid(r.y, r.h, T.fs18), kSansBold, T.fs18, NVG_ALIGN_CENTER,
                           on ? hex(T.ink) : pn::ink3(), i ? "S" : "M");
            }
        }
        // Steps.
        const StepGrid sg = grid();
        const float cw = sg.cell_w(), sy = panel_sy(), sh = panel_sh();
        const int len = exists ? std::clamp(int(tv.length), 1, sg.n) : 0;
        const bool cond = exists && m.v6();
        // 64 columns: the knock-out marks shrink to the 6 px block (inset 1, lock 2 px square).
        const float in = sg.wide() ? 1.f : 4.f, lk = sg.wide() ? cw - 2 * in : 5.f, cut = std::min(6.f, cw);
        for (int s = 0; s < sg.n; ++s) {
            const float x = sg.cell_x(s);
            const bool ghost = s >= len;
            const int ss = len ? s % len : 0;
            const bool on = exists && (m.trigs(t) >> ss & 1u);
            const float ga = ghost ? 0.45f : 1.f;
            if (!on) {
                g.rect(x, sy, cw, sh, hex(s % 4 == 0 ? T.field_beat : T.field, exists ? ga : 0.45f));
                // A lock with no trig (EngineView v25): the lock square alone, in the ID colour.
                if (exists && !ghost && !muted && (m.locks(t) >> s & 1u)) g.rect(x + in, sy + in, lk, lk, tc);
                continue;
            }
            if (muted) {
                g.frame(x, sy, cw, sh, T.rule_w, pn::ink4(ga));
                continue;
            }
            g.rect(x, sy, cw, sh, ghost ? scale_alpha(tc, 0.32f) : tc);
            if (ghost) continue;
            // Marks knocked out of the block in the ground: a lock a square at the top, partial
            // probability hatched, a condition the corner cut, a retrig split, off-grid a notch.
            if (m.locks(t) >> s & 1u) g.rect(x + in, sy + in, lk, lk, pn::ground());
            if (m.probs(t) >> s & 1u) pn::hatch_lines(g, x, sy, cw, sh, pn::ground(0.8f));
            if (!cond) continue;
            if (m.ev.cond_mask64[t] >> s & 1u) {
                nvgBeginPath(f.vg);
                nvgMoveTo(f.vg, x + cw - cut, sy);
                nvgLineTo(f.vg, x + cw, sy);
                nvgLineTo(f.vg, x + cw, sy + cut);
                nvgClosePath(f.vg);
                nvgFillColor(f.vg, pn::ground());
                nvgFill(f.vg);
            }
            if (m.ev.retrig_mask64[t] >> s & 1u)
                for (int h = 1; h < 3; ++h) g.rect(Gfx::snap(x + cw * float(h) / 3.f), sy + sh * 0.35f, T.rule_w, sh * 0.65f, pn::ground());
            if (m.ev.micro_mask64[t] >> s & 1u) g.rect(x + in, sy + sh - 3, cw - 2 * in, 3, pn::ground());
        }
        // The lane's length: an engraved stop in the gap after its last step.
        if (exists && len < sg.n) {
            const float a = sg.cell_x(len - 1) + cw, b = sg.cell_x(len);
            g.rect(Gfx::snap((a + b) * .5f - T.rule_heavy * .5f), r.y + U, T.rule_heavy, r.h - 2 * U, pn::ink3());
        }
        // The meter's printed well.
        g.rect(meter_x(), sy, U - 2, sh, hex(T.field));
    }

    void draw_static(Frame& f) {
        if (panel_look()) { draw_static_panel(f); return; }
        Gfx& g = f.g;
        const Model& m = f.m;
        const int t = track(m);
        const bool exists = t < m.ev.track_count;
        const TrackView& tv = m.ev.tracks[t];
        const NVGcolor tc = track_col(tv.colour);
        const float sel = sel_.x;
        const Rect r = rect;

        // The lane is a slab; the selected one lifts and takes a wash of its colour from the left.
        slab_face(g, r.x, r.y, r.w, r.h, T.r12, sel);
        if (sel > 0.01f && exists)
            fill_paint(f.vg, r.x, r.y, r.w, r.h, T.r12,
                       nvgLinearGradient(f.vg, r.x, r.y, r.x + r.w * 0.26f, r.y, scale_alpha(tc, 0.14f * sel),
                                         scale_alpha(tc, 0)));
        const float sy = step_y(), sh = step_h();
        // Colour edge (identity); it glows on every trig (draw_dynamic).
        g.rrect(r.x, sy, 4, sh, T.r2, exists ? scale_alpha(tc, 0.75f + 0.25f * sel) : hex(T.line));
        // Header: name, machine / length, M and S.
        const float ny = r.y + r.h * .5f;
        if (exists) {
            g.text_fit(r.x + 18, ny - 9, badge_m_x() - 24, kSansBold, T.fs18, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE,
                       mix(hex(T.text), hex(T.light), sel), tv.name);
            char sub[48], tm[16];
            const char* mach = machine_label(tv.machine);
            lane_timing(m, t, tm, sizeof tm);
            float sx = r.x + 18;
            if (m.arp_on(t)) {
                g.lit(sx, ny + 7, 30, 15, T.r4, tc, 0.9f);
                g.label(sx + 15, ny + 15, T.fs10, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, hex(T.ink), "ARP");
                sx += 36;
            }
            // Machine and length, the length alone when the name says the machine or room is short.
            const float room = r.x + badge_m_x() - 6 - sx;
            auto label_w = [&](const char* s) {
                return g.measure(kSansSemi, T.fs11, s) + float(std::strlen(s)) * T.fs11 * T.track_label;
            };
            std::snprintf(sub, sizeof sub, "%s \xC2\xB7 %d%s", mach, tv.length, tm);
            if (std::strncmp(tv.name, mach, 3) == 0 || label_w(sub) > room) std::snprintf(sub, sizeof sub, "%d STEPS%s", tv.length, tm);
            if (label_w(sub) > room) std::snprintf(sub, sizeof sub, "%s", mach);
            g.label(sx, ny + 15, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), sub);
            // Badges stay readable on a muted lane (the fade overlay leaves them out). On = bright
            // neutral, the same for mute and solo.
            draw_badge(g, r.x + badge_m_x(), ny - kBadge * .5f, kBadge, kBadge, "M", tv.mute, hex(T.control));
            draw_badge(g, r.x + badge_s_x(), ny - kBadge * .5f, kBadge, kBadge, "S", tv.solo, hex(T.control));
        }
        // Steps: recessed slots; a trig is a lit cell, brighter with velocity.
        const StepGrid sg = grid();
        const float cw = sg.cell_w();
        const int len = exists ? std::clamp(int(tv.length), 1, sg.n) : 0;
        for (int s = 0; s < sg.n; ++s) {
            const float x = sg.cell_x(s);
            if (s >= len) {
                // Beyond the track's length: its loop repeats, drawn as a ghost so the lane reads in
                // time with the other lanes (32 or 64 columns); the loop point is marked.
                const bool gt = len > 0 && (m.trigs(t) >> (s % len) & 1u);
                if (gt) g.lit(x, sy, cw, sh, T.r4, scale_alpha(tc, 0.32f), 0.6f);
                else g.rrect(x, sy, cw, sh, T.r4, hex(T.recess, 0.55f));
                if (s == len && len > 0)
                    g.rrect(x - StepGrid::kGroupGap * .5f - 1, r.y + 8, 2, r.h - 16, T.r1_5, hex(T.light, 0.2f));
                continue;
            }
            if (m.trigs(t) >> s & 1u) {
                g.lit(x, sy, cw, sh, T.r4, tc, 0.62f + 0.38f * float(m.velocity(t, s)) / 127.f);
            } else {
                g.recess(x, sy, cw, sh, T.r4);
                if (s % 4 == 0) g.rrect(x, sy, cw, sh, T.r4, hex(T.light, 0.022f));
            }
            if (m.locks(t) >> s & 1u) g.circle(x + cw * .5f, sy + 7, 2.5f, hex(T.light, 0.9f));
            if (m.probs(t) >> s & 1u) g.rect(x + std::min(3.f, cw * .25f), sy + sh - 5, std::max(1.f, cw - 6), 2, hex(T.ink, 0.8f));
            if (!m.v6() || !(m.trigs(t) >> s & 1u)) continue;
            // Performance depth, small enough for a lane: a condition is a white corner, a retrig
            // two slits, an off-grid trig a white notch at the floor.
            if (m.ev.cond_mask64[t] >> s & 1u) {
                nvgBeginPath(f.vg);
                nvgMoveTo(f.vg, x + cw - 9, sy);
                nvgLineTo(f.vg, x + cw - 3, sy);
                nvgArcTo(f.vg, x + cw, sy, x + cw, sy + 3, 3);
                nvgLineTo(f.vg, x + cw, sy + 9);
                nvgClosePath(f.vg);
                nvgFillColor(f.vg, hex(T.light, 0.95f));
                nvgFill(f.vg);
            }
            if (m.ev.retrig_mask64[t] >> s & 1u)
                for (int h = 1; h < 3; ++h) g.rect(x + cw * float(h) / 3.f - 1, sy + sh * 0.35f, 2, sh * 0.5f, hex(T.ink, 0.75f));
            if (m.ev.micro_mask64[t] >> s & 1u) g.rect(x + cw * 0.25f, sy + sh - 3, cw * 0.5f, 3, hex(T.light, 0.8f));
        }
    }

    // The panel, per frame over the cached row: the playing column (carets above and below, the
    // block in ink), a lane silenced by another's solo, pending mute / solo (amber), the record
    // target (red outline), steps written this pass, DELETE armed on the track (D2), the held track
    // and steps (crop marks), the meter's level, the receipts.
    void draw_dynamic_panel(Frame& f) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const int t = track(m);
        const bool exists = t < m.ev.track_count;
        if (!exists) return;
        const TrackView& tv = m.ev.tracks[t];
        const NVGcolor tc = track_col(tv.colour);
        const Rect r = rect;
        const float U = pn::U();
        const StepGrid sg = grid();
        const float cw = sg.cell_w(), sy = panel_sy(), sh = panel_sh();
        const int len = std::clamp(int(tv.length), 1, sg.n);
        const bool muted = tv.mute != 0;
        const float lp = m.lane_pos(t);
        const int cur = lp >= 0 ? int(lp) : -1;
        const float steps_x = sg.cell_x(0) - 2, steps_w = sg.end_x() + 2 - steps_x;

        // The playing column; on a row silenced by another track's solo everything sinks towards
        // the ground.
        const bool quiet = !muted && !tv.solo && m.any_solo();
        if (cur >= 0 && cur < len) {
            const float x = sg.cell_x(cur), cx = Gfx::snap(x + (cw - std::min(3.f, cw)) * .5f);
            const NVGcolor cc = muted ? pn::ink4() : quiet ? pn::ink3() : pn::ink();
            g.rect(cx, r.y + 4, 3, 7, cc);
            g.rect(cx, r.b() - 11, 3, 7, cc);
            if (!muted) {
                const bool on = m.trigs(t) >> cur & 1u;
                g.rect(x, sy, cw, sh, on ? pn::ink() : pn::ink3());
                const float in = sg.wide() ? 1.f : 4.f, lk = sg.wide() ? cw - 2 * in : 5.f;
                if (on && (m.locks(t) >> cur & 1u)) g.rect(x + in, sy + in, lk, lk, tc);
            }
        }
        if (quiet) g.rect(steps_x, sy - 2, steps_w, sh + 4, pn::ground(0.55f));
        // Quantized mute / solo waiting for its line: the amber frame, the letter amber.
        if ((m.ev.pending_mute | m.ev.pending_solo) >> t & 1u) {
            for (int i = 0; i < 2; ++i) {
                if (!((i ? m.ev.pending_solo : m.ev.pending_mute) >> t & 1u)) continue;
                const float x = ms_x(i == 1);
                const bool on = i ? tv.solo : tv.mute;
                g.pending(x + 1, r.y + 1, T.pp_ms_w - 1, r.h - 1);
                if (!on)
                    g.text_cap(x + T.pp_ms_w * .5f, pn::cap_mid(r.y, r.h, T.fs18), kSansBold, T.fs18, NVG_ALIGN_CENTER,
                               pn::amber(), i ? "S" : "M");
            }
        }
        if (song_return::mute_held(m.ev, t))
            g.text_cap(ms_x(false) + T.pp_ms_w * .5f, r.b() - 13, kSansBold, T.fs10,
                       NVG_ALIGN_CENTER, pn::ink2(), "HAND");
        // A MUTATE / GEN candidate on this row (20, v32): undecided until KEEP or REVERT, so pending:
        // the steps framed amber, and the kind in amber in place of the data line (draws counted).
        if (vary_on_track(m.ev, t)) {
            g.pending(steps_x, sy - 2, steps_w, sh + 4);
            const float nx = r.x + 5 * U, dy = r.y + r.h - 20, dw = T.pp_ms_x - 6 * U;
            const int draws = f.act.app().fx().vary_draws(m.ev);
            char tag[32];
            if (draws > 1) std::snprintf(tag, sizeof tag, "%s \xC2\xB7 DRAW %d", vary_kind_word(m.ev.vary_kind), draws);
            else std::snprintf(tag, sizeof tag, "%s \xC2\xB7 NOT KEPT", vary_kind_word(m.ev.vary_kind));
            g.rect(nx, dy - 3, dw, T.fs13 * T.cap_h + 6, pn::ground());
            g.text_cap(nx, dy, kSansBold, T.fs13, NVG_ALIGN_LEFT, pn::amber(), tag);
        }
        // The record target: a red outline round the row and a red tab.
        if (m.ev.recording && m.ev.rec_track == t) {
            g.frame(r.x + 1, r.y + 1, r.w - 2, r.h - 1, T.rule_heavy, pn::red());
            g.rect(r.x, r.y + U, U * .5f, r.h - 2 * U, pn::red());
        }
        // Steps written in this pass: a red rule under each, the newest red-hot.
        if (rec_target(m, t)) {
            const float rk = rec_flash_.k(f.now);
            if (rk > 0.01f) f.keep_alive();
            for (int s = 0; s < len; ++s)
                if (m.ev.rec_written64 >> s & 1u)
                    draw_rec_step(g, sg.cell_x(s), sy, cw, sh, 0, sy + sh + 2, s == m.ev.rec_last_step ? rk : 0.f);
        }
        // DELETE armed on this track (D2): what goes sinks, the row is framed red and says what the
        // second press does; a red rule drains with the arm's 3 s.
        if (del && del->track(t)) {
            const float k = del->left(f.now);
            g.rect(steps_x, sy - 2, steps_w, sh + 4, pn::ground(0.7f));
            g.frame(r.x + 1, r.y + 1, r.w - 2, r.h - 1, T.rule_heavy, pn::red());
            const char* say = "PRESS AGAIN TO CLEAR";
            const float tw = g.measure(kSansBold, T.fs22, say) + 4 * U, mid = steps_x + steps_w * .5f;
            g.rect(Gfx::snap(mid - tw * .5f), sy, std::round(tw), sh, pn::ground());
            g.text_cap(mid, pn::cap_mid(r.y, r.h, T.fs22), kSansBold, T.fs22, NVG_ALIGN_CENTER, pn::red(), say);
            g.rect(steps_x, r.b() - 5, steps_w * k, T.rule_heavy, pn::red());
            if (k > 0) f.keep_alive();
        }
        // A held track (G1 on the track select row): crop marks round its name.
        if (m.sv.held_track == t) g.hand(r.x + U, r.y + U * .5f, T.pp_ms_x - 2 * U, r.h - U, 1.f, 0, T.hand_arm, pn::ink());
        // Held steps (G1): crop marks round each (the hand).
        if (held_.x > 0.01f && held_mask_)
            for (int hs = 0; hs < len; ++hs)
                if (held_mask_ >> hs & 1u)
                    g.hand(sg.cell_x(hs), sy, cw, sh, std::clamp(held_.x, 0.f, 1.f), T.hand_off, T.pp_hand_arm, hex(T.light));
        // Meter: an ink level in the well, the peak a tick across it.
        const float mx = meter_x(), mw = U - 2;
        const float lv = pn::meter_map(meter_.level) * sh, pk = pn::meter_map(meter_.hold) * sh;
        if (lv > 0.5f) g.rect(mx, sy + sh - lv, mw, lv, pn::ink2());
        if (pk > 1) g.rect(mx - 2, Gfx::snap(sy + sh - pk), mw + 4, T.rule_w, pn::ink());
        draw_receipts(f, t, tc, lp);
    }

    // Per frame, over the cached layer: mute/solo fade, current step, trig flash, playhead, held
    // step, meter.
    void draw_dynamic(Frame& f) {
        if (panel_look()) { draw_dynamic_panel(f); return; }
        Gfx& g = f.g;
        const Model& m = f.m;
        const int t = track(m);
        const bool exists = t < m.ev.track_count;
        const TrackView& tv = m.ev.tracks[t];
        const NVGcolor tc = track_col(tv.colour);
        const Rect r = rect;
        const StepGrid sg = grid();
        const float cw = sg.cell_w();
        const float sy = step_y(), sh = step_h();
        const int len = exists ? std::clamp(int(tv.length), 1, sg.n) : 0;
        const float alpha = fade_.value(float(f.now));
        const float flash = exists ? decay(m.trig_age(t), th::kTrigTau) : 0.f;
        if (flash > 0.01f) f.keep_alive();
        const float lp = exists ? m.lane_pos(t) : -1.f;
        const int cur = lp >= 0 ? int(lp) : -1;
        const float ny = r.y + r.h * .5f;

        if (cur >= 0 && cur < len && !(m.trigs(t) >> cur & 1u))
            g.rrect(sg.cell_x(cur), sy, cw, sh, T.r4, hex(T.step_cur, 0.8f));
        // The trig: white-hot, fading into the track colour and back to the lit cell.
        if (flash > 0.01f && flash_step_ < len && (m.trigs(t) >> flash_step_ & 1u))
            g.hot(sg.cell_x(flash_step_), sy, cw, sh, T.r4, scale_alpha(tc, std::min(1.f, flash * 4.f)), flash);
        // Mute / solo: the lane fades towards its slab (80 ms), badges stay.
        if (alpha < 0.999f) {
            const float k = 1.f - alpha;
            nvgShapeAntiAlias(f.vg, 0);
            for (int pass = 0; pass < 2; ++pass) {
                if (pass == 1 && (sel_.x < 0.01f || !exists)) break;
                nvgBeginPath(f.vg);
                nvgRect(f.vg, r.x, sy - 2, badge_m_x() - 4, sh + 4);
                nvgRect(f.vg, sg.x - 3, r.y + 4, r.r() - kMeterR - 4 - sg.x, r.h - 8);
                nvgFillPaint(f.vg, pass == 0 ? nvgLinearGradient(f.vg, r.x, r.y, r.x, r.b(), hex(T.slab_hi, k), hex(T.slab_lo, k))
                                             : nvgLinearGradient(f.vg, r.x, r.y, r.x + r.w * 0.26f, r.y,
                                                                 scale_alpha(tc, 0.14f * sel_.x * k), scale_alpha(tc, 0)));
                nvgFill(f.vg);
            }
            nvgShapeAntiAlias(f.vg, 1);
        }
        // Activity: the colour edge lights up on every trig, so hits read from across the room.
        if (flash > 0.01f && tv.audible) {
            g.glow_rect(r.x, sy, 4, sh, T.r2, T.glow14, scale_alpha(tc, 0.9f * flash));
            g.rrect(r.x, sy, 4, sh, T.r2, scale_alpha(brighten(tc, 0.5f), flash));
        }
        // Quantized mute / solo waiting for its grid line: the badge turns amber (outline, letter,
        // light) and pulses on the beat.
        if (exists && ((m.ev.pending_mute | m.ev.pending_solo) >> t & 1u)) {
            const float beat_s = 60.f / std::max(20.f, m.ev.bpm);
            const float pl = 0.45f + 0.55f * (m.ev.playing ? decay(m.beat_phase() * beat_s, T.pulse_lane) : 1.f);
            const bool pm = m.ev.pending_mute >> t & 1u;
            const float bx = r.x + (pm ? badge_m_x() : badge_s_x()), by = ny - kBadge * .5f;
            const bool on = pm ? tv.mute : tv.solo;
            g.glow_rect(bx, by, kBadge, kBadge, T.r8, T.glow10, hex(kQueue, 0.35f * pl));
            if (!on) {
                g.rrect(bx, by, kBadge, kBadge, T.r8, hex(T.badge_off));
                g.text(bx + kBadge / 2, by + kBadge / 2 + 1, kSansBold, T.fs13, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
                       hex(kQueue, 0.6f + 0.4f * pl), pm ? "M" : "S");
            }
            g.rrect_stroke(bx + .75f, by + .75f, kBadge - 1.5f, kBadge - 1.5f, T.r8, T.sw1_5, hex(kQueue, pl));
            f.keep_alive();
        }
        if (exists && song_return::mute_held(m.ev, t))
            g.label(r.x + badge_m_x() + kBadge * .5f, r.b() - 6, T.fs10,
                    NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, hex(T.text2), "HAND");
        // Recording: the record target (the selected track) is marked red, readable from afar.
        if (exists && m.ev.recording && m.ev.rec_track == t) {   // the Record To track (v10)
            const float beat_s = 60.f / std::max(20.f, m.ev.bpm);
            const float pl = m.ev.playing ? decay(m.beat_phase() * beat_s, T.pulse_held) : 0.5f;
            g.glow_rect(r.x, sy, 4, sh, T.r2, T.glow12, hex(T.rec, 0.5f + 0.4f * pl));
            g.rrect(r.x, sy, 4, sh, T.r2, hex(T.rec));
            g.rrect_stroke(r.x + 1, r.y + 1, r.w - 2, r.h - 2, T.r12, T.sw1_5, hex(T.rec, 0.5f + 0.4f * pl));
            f.keep_alive();
        }
        // Live recording: the steps written in this pass underlined red, the one just written red-hot.
        if (exists && rec_target(m, t)) {
            const float rk = rec_flash_.k(f.now);
            if (rk > 0.01f) f.keep_alive();
            for (int s = 0; s < len; ++s)
                if (m.ev.rec_written64 >> s & 1u)
                    draw_rec_step(g, sg.cell_x(s), sy, cw, sh, T.r4, sy + sh + 3, s == m.ev.rec_last_step ? rk : 0.f);
        }
        // A held track (G1 on the track select row): its header is ringed white (the hand).
        if (m.sv.held_track == t) g.rrect_stroke(r.x + 2, r.y + 2, kHeadW - 2, r.h - 4, T.r10, T.sw2, hex(T.light));
        // Playhead: a beam of light at the lane's own position, sub-step smooth.
        if (lp >= 0) g.beam(sg.pos_x(lp), r.y + 4, r.h - 8, 0.3f + 0.7f * alpha);
        // Held steps (G1): each lifts, white, with a light ring (the hand).
        if (held_.x > 0.01f && held_mask_) {
            const float k = held_.x;
            for (int hs = 0; hs < len; ++hs) {
                if (!(held_mask_ >> hs & 1u)) continue;
                const float x = sg.cell_x(hs), lift = 1.f + 0.22f * k;
                const float hw = cw * lift, hh = sh * lift;
                const float hx = x + cw * .5f - hw * .5f, hy = sy + sh * .5f - hh * .5f - 3 * k;
                g.shadow(hx, hy, hw, hh, T.r4, T.shadow_blur * .5f, T.shadow_dy * k, T.shadow_a * k);
                g.glow_rect(hx, hy, hw, hh, T.r4, T.glow14, hex(T.light, 0.45f * k));
                g.rrect(hx, hy, hw, hh, T.r4, mix(hex(T.step_cur), brighten(tc, 0.3f), (m.trigs(t) >> hs & 1u) ? 1.f : 0.3f));
                g.rrect_stroke(hx - 2, hy - 2, hw + 4, hh + 4, T.r5, T.sw2, hex(T.light, k));
            }
        }
        draw_meter(g, r.r() - kMeterR, sy, kMeterW, sh, meter_.level, meter_.hold, tc);
        if (exists) draw_receipts(f, t, tc, lp);
    }

    // Action receipts on this lane (feedback_fx.hpp): steps entered, removed, cleared or pasted (the
    // ghost of the source step flying in), the lane cleared or pasted, COPY's source glowing, a
    // quantized mute or solo landing on the line.
    // The panel's receipts on this row: the same as below, flat and square (pn::rx_*).
    void draw_receipts_panel(Frame& f, int t, NVGcolor tc, float lp) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const Feedback& fx = f.act.app().fx();
        const StepGrid sg = grid();
        const float cw = sg.cell_w(), sy = panel_sy(), sh = panel_sh();
        const int len = std::clamp(int(m.ev.tracks[t].length), 1, sg.n);
        auto cell = [&](int s) { return Cell{sg.cell_x(s), sy, cw, sh, 0}; };
        auto badge = [&](bool solo) { return Cell{ms_x(solo) + 1, rect.y + 1, T.pp_ms_w - 1, rect.h - 1, 0}; };
        const Cell lane{rect.x, rect.y, rect.w, rect.h, 0};
        const CopyKind ck = fx.copy_held(m.sv);
        if (ck == CopyKind::Step && t == m.ev.selected_track && m.sv.copy_source < len) pn::rx_source(g, cell(m.sv.copy_source));
        if (ck == CopyKind::Track && t == m.sv.copy_source) pn::rx_source(g, Cell{lane.x + 2, lane.y + 2, lane.w - 4, lane.h - 4, 0});
        for (int i = 0; i < fx.count(); ++i) {
            const Receipt& r = fx.at(i);
            if (r.track != t || !fx.live(r)) continue;
            const float age = fx.age(r);
            switch (r.kind) {
            case Rx::MuteLand:
            case Rx::SoloLand: {
                // The line it landed on: where the playhead was then (it has moved on since).
                float at = lp >= 0 ? lp - age * float(m.ph.rate16()) : -1.f;
                if (lp >= 0 && at < 0) at += float(len);
                pn::rx_badge_land(g, badge(r.kind == Rx::SoloLand), r.quantized, age, at >= 0 ? sg.pos_x(at) : -1.f,
                                  rect.y + 2, rect.h - 4);
                break;
            }
            case Rx::MuteCancel:
            case Rx::SoloCancel: pn::rx_cancel(g, badge(r.kind == Rx::SoloCancel), age); break;
            case Rx::StepOn:
            case Rx::StepOff:
            case Rx::StepClear:
            case Rx::TrackClear:
                if (r.kind == Rx::TrackClear) pn::rx_area(g, lane, pn::red(), age);
                for (int s = 0; s < len; ++s) {
                    if (!(r.mask >> s & 1u)) continue;
                    if (r.kind == Rx::StepOn) pn::rx_pop_in(g, cell(s), tc, age);
                    else if (r.kind == Rx::StepOff) pn::rx_pop_out(g, cell(s), tc, age);
                    else pn::rx_clear(g, cell(s), age);
                }
                break;
            case Rx::StepCopy:
                for (int s = 0; s < len; ++s) {
                    if (!(r.mask >> s & 1u)) continue;
                    if (r.a < len) pn::rx_ghost(g, cell(r.a), cell(s), age);
                    pn::rx_land(g, cell(s), tc, age - T.rx_arrive);
                }
                break;
            case Rx::TrackCopy: {
                pn::rx_area(g, lane, pn::ink(), age);
                const int src = int(r.a) - m.bank_first_track();   // the source row, when it is on this bank
                const bool on_bank = src >= 0 && src < kBankTracks;
                if (on_bank) {
                    Cell from = lane;
                    from.y += float(src - slot_) * rect.h;
                    pn::rx_ghost(g, from, lane, age);
                }
                for (int s = 0; s < len; ++s)
                    if (r.mask >> s & 1u)
                        pn::rx_land(g, cell(s), tc, age - (on_bank ? T.rx_arrive : 0.f) - T.rx_stagger * float(s));
                break;
            }
            case Rx::VaryChange:   // MUTATE / GEN (20): a step that kept its trig and changed lands again
                for (int s = 0; s < len; ++s)
                    if (r.mask >> s & 1u) pn::rx_land(g, cell(s), tc, age);
                break;
            case Rx::VaryKeep: pn::rx_area(g, lane, pn::ink(), age); break;   // KEEP: the row rings in ink
            default: break;
            }
        }
    }

    void draw_receipts(Frame& f, int t, NVGcolor tc, float lp) {
        if (panel_look()) { draw_receipts_panel(f, t, tc, lp); return; }
        Gfx& g = f.g;
        const Model& m = f.m;
        const Feedback& fx = f.act.app().fx();
        const StepGrid sg = grid();
        const float cw = sg.cell_w(), sy = step_y(), sh = step_h(), ny = rect.cy();
        const int len = std::clamp(int(m.ev.tracks[t].length), 1, sg.n);
        auto cell = [&](int s) { return Cell{sg.cell_x(s), sy, cw, sh, T.r4}; };
        const Cell lane{rect.x, rect.y, rect.w, rect.h, T.r12};
        const CopyKind ck = fx.copy_held(m.sv);
        if (ck == CopyKind::Step && t == m.ev.selected_track && m.sv.copy_source < len) fx_source(g, cell(m.sv.copy_source));
        if (ck == CopyKind::Track && t == m.sv.copy_source) fx_source(g, lane);
        Cell src;
        const Cell* srcp = nullptr;
        for (int i = 0; i < fx.count(); ++i) {
            const Receipt& r = fx.at(i);
            if (r.track != t || !fx.live(r)) continue;
            if (r.kind == Rx::TrackCopy) {
                const int s = int(r.a) - m.bank_first_track();   // the source lane, when it is on this bank
                if (s >= 0 && s < kBankTracks) {
                    src = lane;
                    src.y += float(s - slot_) * (rect.h + T.lane_gap);
                    srcp = &src;
                }
            } else if (r.kind == Rx::MuteLand || r.kind == Rx::SoloLand) {
                const float bx = rect.x + (r.kind == Rx::MuteLand ? badge_m_x() : badge_s_x());
                // The line it landed on: where the playhead was then (it has moved on since).
                float at = lp >= 0 ? lp - fx.age(r) * float(m.ph.rate16()) : -1.f;
                if (lp >= 0 && at < 0) at += float(len);
                fx_badge_land(g, Cell{bx, ny - kBadge * .5f, kBadge, kBadge, T.r8}, r.quantized, fx.age(r),
                              at >= 0 ? sg.pos_x(at) : -1.f, rect.y + 4, rect.h - 8);
            } else if (r.kind == Rx::MuteCancel || r.kind == Rx::SoloCancel) {
                // Pressed again before the line: the amber of the waiting badge collapses.
                const float bx = rect.x + (r.kind == Rx::MuteCancel ? badge_m_x() : badge_s_x());
                fx_cancel(g, Cell{bx, ny - kBadge * .5f, kBadge, kBadge, T.r8}, fx.age(r));
            }
        }
        fx_track_receipts(g, fx, t, tc, lane, cell, len, srcp);
    }

    // Without a layer (no FBO): everything, every frame.
    void draw(Frame& f) override {
        draw_shadow(f.g);
        draw_static(f);
        draw_dynamic(f);
    }

    uint64_t cached_key = 0;

    StepGrid grid() const {
        if (panel_look()) return StepGrid{rect.x + T.pp_step_x, 0, true, cols_};
        return StepGrid{rect.x + kHeadW + 8, rect.w - kHeadW - 8 - kMeterR - 10, false, cols_};
    }
    const DelArmClock* del = nullptr;   // the page's: DELETE armed on a track (D2)

    // Steps: through the pad that shows the step (routing.hpp step_pad), so a touch is a pad press
    // to the control map. A lane whose steps no pad shows right now: tap toggles by command; long
    // press selects the track (TRACK SELECT, STEP SEQ) and then holds through the pad, or, where no
    // pad can, holds on the screen (fallback, the strip locks by command).
    bool press(Frame& f, Pointer& p) override {
        const int i = p.id;
        pad_[i] = -1;
        const Model& m = f.m;
        const int t = track(m);
        if (t >= m.ev.track_count || p.x < grid().x - StepGrid::kGap) return true;
        const int s = grid().step_at(p.x);
        if (s < 0 || s >= m.ev.tracks[t].length) return true;
        const int pad = step_pad(m.sv, m.ev.selected_track, t, s);
        if (pad >= 0) {
            f.act.pad_down(pad);
            pad_[i] = pad;
            pad_t_[i] = f.now;
        }
        return true;
    }
    void release(Frame& f, Pointer& p) override {
        const int i = p.id;
        if (pad_[i] >= 0) {
            f.act.pad_up(pad_[i], pad_late_[i] ? pad_t_[i] + 0.55 : 0.0);
            pad_[i] = -1;
            pad_late_[i] = false;
            return;
        }
        if (screen_hold_) { f.act.release_step(); screen_hold_ = false; return; }
        if (p.moved || p.long_fired) return;
        const Model& m = f.m;
        const int t = track(m);
        if (t >= m.ev.track_count) return;
        const TrackView& tv = m.ev.tracks[t];
        if (p.x < grid().x - StepGrid::kGap) {
            // The badges' hit areas fill the lane's height; across they split the gap between them,
            // M grows to touch.min into the name (the rest of the header selects), S reaches the
            // first step (41 px: the steps start there).
            // The panel: M and S are their full-height cells, S reaching to the first step.
            const bool pl = panel_look();
            const float split = pl ? ms_x(true) : rect.x + (badge_m_x() + kBadge + badge_s_x()) * .5f;
            const float m0 = pl ? ms_x(false) : split - T.touch_min;
            if (p.x >= m0 && p.x < split) f.act.mute(t, !tv.mute);
            else if (p.x >= split) f.act.solo(t, !tv.solo);
            else f.act.cmd(Cmd::SelectTrack, t);
            return;
        }
        const int s = grid().step_at(p.x);
        if (s >= 0 && s < tv.length) f.act.cmd(Cmd::ToggleStep, t, s);
    }
    void long_press(Frame& f, Pointer& p) override {
        const int i = p.id;
        if (pad_[i] >= 0) return;   // the control map holds it already (G1)
        const Model& m = f.m;
        const int t = track(m);
        if (t >= m.ev.track_count) return;
        const TrackView& tv = m.ev.tracks[t];
        if (p.x < grid().x - StepGrid::kGap) {
            const MenuItem items[] = {
                {tv.mute ? "Unmute" : "Mute", Command{Cmd::SetMute, uint8_t(t), 0, 0, int16_t(tv.mute ? 0 : 1), 0, 0}},
                {tv.solo ? "Unsolo" : "Solo", Command{Cmd::SetSolo, uint8_t(t), 0, 0, int16_t(tv.solo ? 0 : 1), 0, 0}},
                {"Select", Command{Cmd::SelectTrack, uint8_t(t), 0, 0, 0, 0, 0}},
                {"Rename", Command{}, false, Local::TrackName, t},   // 24-track-names.md
                {"Clear track", Command{Cmd::ClearTrack, uint8_t(t), 0, 0, 0, 0, 0}, true},
            };
            float ox, oy;
            origin(ox, oy);
            f.act.menu(p.x + ox, p.y + oy, tv.name, items, 5);
            return;
        }
        const int s = grid().step_at(p.x);
        if (s < 0 || s >= tv.length) return;
        // Another lane: select it the panel's way (TRACK SELECT press / release, in order on the
        // same ring), then hold its step on its pad, or where the pads show no steps (CLIP, XYFX,
        // MATRIX elsewhere) as the screen's step (Control::ScreenStep): a G1 target either way.
        // STEP SEQ's pads show one page of 32 (LAUNCH 1 / 2): a step on it holds there.
        const int pad = m.sv.peek == Mode::StepSeq && s / 32 == (m.sv.step_page & 1) ? s % 32 : kScreenStepPad + s;
        f.act.button(track_sel(slot_));
        f.act.pad_down(pad);
        pad_[i] = pad;
        pad_t_[i] = f.now;
        pad_late_[i] = true;
    }

private:
    int slot_;
    Tween fade_{1, 1, 0, 0, T.mute_ease};
    Spring sel_{0, T.sp_ui};
    Spring held_{0, th::kLand};
    uint64_t held_mask_ = 0;
    int cols_ = 32;   // lane_cols: 32 or 64, the same for every lane
    PerPointer<int> pad_{-1};
    PerPointer<double> pad_t_;
    PerPointer<bool> pad_late_;
    Meter meter_;
    uint32_t last_trig_ = 0;
    int flash_step_ = -1;
    RecFlash rec_flash_;
    bool screen_hold_ = false;
};

// ------------------------------------------------------------------------------------ now / next

// Pattern identity: the engine's name and palette colour per pattern (EngineView v5), the same in
// NOW / NEXT, the grid and on the CLIP pads, so the eye finds the queued pattern without reading.
// An arc from angle a0 to a1 (radians, NanoVG: 0 = 3 o'clock, clockwise).
void arc(NVGcontext* vg, float cx, float cy, float r, float a0, float a1, float w, NVGcolor c) {
    if (a1 - a0 < 1e-3f) return;
    nvgBeginPath(vg);
    nvgArc(vg, cx, cy, r, a0, a1, NVG_CW);
    nvgStrokeWidth(vg, w);
    nvgStrokeColor(vg, c);
    nvgStroke(vg);
}

class NowNext : public Widget {
public:
    Rect return_row() const { return {rect.x, rect.b() - song_return::kHeight, rect.w, song_return::kHeight}; }
    bool hittable() const override { return true; }
    bool hit_test(float x, float y) const override { return song_return::button(return_row()).contains(x, y); }
    bool press(Frame& f, Pointer&) override { return song_return::available(f.m.ev); }
    void release(Frame& f, Pointer& p) override {
        if (!p.moved && !p.long_fired && hit_test(p.x, p.y)) song_return::tap(f);
    }

    void update(Frame& f) override {
        const Model& m = f.m;
        const int np = m.next_pattern();
        const bool q = np != 255;
        if (q) queued_seen_ = uint8_t(np);
        // Land exactly on the switch: the UI clock crosses the end of the cycle (the engine switches
        // there) on the frame nearest to it, before the view that reports the switch arrives.
        if (q && m.ev.playing && !early_) {
            const double rem = m.to_switch16(), half_frame = m.ph.rate16() * double(f.dt) * 0.5;
            if (rem <= std::max(half_frame, 0.002)) { land(f, queued_seen_); early_ = true; }
        }
        if (m.ev.pattern != pattern_) {
            const bool expected = early_ && m.ev.pattern == shown_;
            if (pattern_ != 255 && !expected) land(f, m.ev.pattern);
            pattern_ = m.ev.pattern;
            early_ = false;
        }
        if (early_ && f.now - land_t_ > 0.3) early_ = false;   // the view never confirmed: follow it
        // A project that waited for the line has landed (D1): NOW lands like a pattern.
        const bool pw = proj_waiting(m.ev);
        if (panel_look() && proj_was_ && !pw && m.ev.proj_undo_back) land(f, m.ev.pattern);
        proj_was_ = pw;
        if (!early_) shown_ = m.ev.pattern;
        if (land_.step(f.dt)) f.keep_alive();
        if (fly_.step(f.dt)) f.keep_alive();
        queued_.set(q ? 1.f : 0.f);
        if (queued_.step(f.dt)) f.keep_alive();
        if (f.now - land_t_ < 0.6) f.keep_alive();
    }
    void land(Frame& f, uint8_t p) {
        shown_ = p;
        land_t_ = f.now;
        land_.snap(1.16f);
        land_.set(1.f);
        fly_.snap(1.f);
        fly_.set(0.f);
    }

    // ---- the panel: NOW's name in 96 px ink, NEXT's in 44 px amber under the bar it lands on, the
    // countdown a 96 px amber numeral over cells of the beats (or bars) still to play. At the switch
    // NEXT's name rises into NOW and lands. A project waiting for the line takes NEXT (D1); after
    // it landed, UNDO's way back is the data line.
    void draw_panel(Frame& f) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const bool returning = song_return::available(m.ev);
        const Rect r = rect;
        const float U = pn::U();
        const float x0 = r.x + 2 * U, xr = r.r() - 2 * U;
        const float cd_x = r.r() - 14 * U;                    // the countdown column's rule
        const float cd_w = r.r() - 2 * U - cd_x - U;          // its words' room
        const float name_w = cd_x - 2 * U - x0;
        // LP19: NEXT's legend line and the data line in type.size.live, the name in type.size.next
        // (never fitted below type.live_min), the countdown's unit in type.size.live.
        const float now_cap = r.y + 4.5f * U;
        const float next_leg = r.y + (returning ? 12 : 15) * U;
        const float next_cap = r.y + (returning ? 14.5f : 18.f) * U + 2;
        const float data_cap = r.y + (returning ? 18.5f : 23.f) * U;
        const float now_fs = T.fs96 * (returning ? .69f : .94f);
        const float next_fs = T.fs_next * (returning ? .80f : 1.f);
        const float next_min = T.live_min, words_min = T.live_min_text;
        const bool count_in = m.ev.count_in_left > 0;
        ProjNext pj;
        const bool proj = proj_next_text(m.ev, pj);
        // A waiting STOP ALL takes NEXT's place (LP19): it is the next thing that happens.
        const bool stop_all = stop_all_waiting(m.ev);
        const int qp = m.next_pattern();
        const bool q = !proj && !stop_all && qp != 255 && !early_;
        const int L = m.cycle_len();
        const double pos = m.cycle_pos();
        const double rem = stop_all ? std::max(0.0, double(m.ev.launch_steps))
                           : proj ? proj_steps_left(m.ev, m.ph.pos()) : double(L) - pos;
        const NVGcolor now_c = pattern_col(m, shown_);

        // NOW: the pattern's colour as a swatch beside the legend, the name in ink.
        char slot[8], leg[64];
        pattern_label(slot, sizeof slot, shown_);
        g.rect(x0, r.y + 2 * U, U, U, now_c);
        std::snprintf(leg, sizeof leg, "NOW  %s", slot);
        int pass = 0, passes = 0, after = -1;
        const bool repeat = song_view::repeat_prediction(m.ev, pass, passes, after);
        if (repeat) std::snprintf(leg, sizeof leg, "NOW  %s  \xC2\xB7  PASS %d/%d", slot, pass, passes);
        g.legend(x0 + 2 * U, r.y + 2 * U, leg);
        const float fk = std::clamp(fly_.x, 0.f, 1.f);   // 1: still at NEXT's place (the switch)
        const char* now_name = m.pattern_name(shown_);
        const float now_size = fit_size(g, kSansBold, now_fs, name_w, now_name);
        const float next_size_of_now = live_size(g, name_w, kSansBold, next_fs, T.live_min, now_name);
        nvgSave(vg);
        nvgTranslate(vg, lerp(x0 - 4, x0 - 2, fk), lerp(now_cap, next_cap, fk));
        nvgScale(vg, land_.x, land_.x);
        g.text_cap(0, 0, kSansBold, lerp(now_size, next_size_of_now, fk), NVG_ALIGN_LEFT, mix(pn::ink(), pn::amber(), fk), now_name);
        nvgRestore(vg);

        // A queue cancelled (Rx::PatternCancel): NEXT's name struck through in amber, dropping as
        // it fades; the legend says what plays on; what comes next now fades in once it has gone.
        const Feedback& fx = f.act.app().fx();
        const Receipt* cancel = nullptr;
        for (int i = 0; i < fx.count(); ++i)
            if (fx.at(i).kind == Rx::PatternCancel && fx.live(fx.at(i))) cancel = &fx.at(i);
        const float cage = cancel ? fx.age(*cancel) : 0.f;
        const float na = cancel ? smoothstep(T.rx_life * 0.55f, T.rx_life, cage) : 1.f;
        if (cancel) {
            const float ck = std::clamp(cage / T.rx_life, 0.f, 1.f), ca = 1.f - smoothstep(0.45f, 1.f, ck);
            std::snprintf(leg, sizeof leg, "CANCELLED \xC2\xB7 %s PLAYS ON", m.pattern_name(cancel->b));
            live_text(g, x0, next_leg, name_w, kSansSemi, T.fs_live, words_min, NVG_ALIGN_LEFT, pn::amber(ca), leg);
            const char* cn = m.pattern_name(cancel->a);
            const float cs = live_size(g, name_w, kSansBold, next_fs, next_min, cn);
            const float cw = g.measure(kSansBold, cs, cn), cy = next_cap + T.rx_cancel_drop * ease::out_cubic(ck);
            g.text_cap(x0 - 2, cy, kSansBold, cs, NVG_ALIGN_LEFT, pn::amber(0.75f * ca), cn);
            g.rect(x0 - 6, Gfx::snap(cy + cs * T.cap_h * .5f - 1), (cw + 8) * smoothstep(0.f, 0.2f, ck), 3, pn::amber(ca));
            f.keep_alive();
        }

        // NEXT: amber says when and what; a project waiting for the line takes the place (D1).
        if (cancel && na < 0.01f) {
            // The cancel speaks for NEXT until it has gone.
        } else if (stop_all) {
            char at[48];
            line_at_text(m.ph.pos(), rem, at, sizeof at, m.bar16(), m.beat16());
            std::snprintf(leg, sizeof leg, "EVERY TRACK STOPS  \xC2\xB7  %.40s", at);
            live_text(g, x0, next_leg, name_w, kSansSemi, T.fs_live, words_min, NVG_ALIGN_LEFT, pn::amber(na), leg);
            live_text(g, x0 - 2, next_cap, name_w + 2, kSansBold, next_fs, next_min, NVG_ALIGN_LEFT, pn::amber(na), "STOP ALL");
        } else if (proj) {
            live_text(g, x0, next_leg, name_w, kSansSemi, T.fs_live, words_min, NVG_ALIGN_LEFT, pn::amber(na), pj.legend);
            live_text(g, x0 - 2, next_cap, name_w + 2, kSansBold, next_fs, next_min, NVG_ALIGN_LEFT, pn::amber(na), pj.name);
            if (pj.sub[0]) live_text(g, x0, data_cap, name_w, kSansSemi, T.fs_live, words_min, NVG_ALIGN_LEFT, pn::amber(na), pj.sub);
        } else if (q) {
            pattern_label(slot, sizeof slot, qp);
            const int at_bar = int((m.ph.pos() + rem) / double(m.bar16()) + 1e-6) + 1;
            if (m.next_from_chain())
                std::snprintf(leg, sizeof leg, "SONG %02d/%02d  \xC2\xB7  %s  \xC2\xB7  AT BAR %d", m.ev.chain_next + 1,
                              int(m.ev.chain_len), slot, at_bar);
            else std::snprintf(leg, sizeof leg, "NEXT  %s  \xC2\xB7  AT BAR %d", slot, at_bar);
            live_text(g, x0, next_leg, name_w, kSansSemi, T.fs_live, words_min, NVG_ALIGN_LEFT, pn::amber(na), leg);
            live_text(g, x0 - 2, next_cap, name_w + 2, kSansBold, next_fs, next_min, NVG_ALIGN_LEFT, pn::amber(na),
                      m.pattern_name(qp));
        } else {
            g.legend(x0, next_leg + (T.fs_live - T.fs_legend) * T.cap_h, "NEXT  \xE2\x80\x94", pn::ink4(na));
        }
        // After a project switch: UNDO brings the previous one back (D1).
        char ub[96];
        if (!proj && !stop_all && proj_undo_text(m.ev, ub, sizeof ub))
            live_text(g, x0, data_cap, name_w, kSansSemi, T.fs_live, words_min, NVG_ALIGN_LEFT, pn::ink2(), ub);
        // LV23: with a set list and nothing waiting, where the set is and what NEXT (SHIFT + MENU)
        // opens, quiet: a fact, not a decision yet (UNDO's way back wins the line).
        else if (!proj && !stop_all && set_where_line(m.ev, ub, sizeof ub))
            live_text(g, x0, data_cap, name_w, kSansSemi, T.fs_live, words_min, NVG_ALIGN_LEFT, pn::ink3(), ub);
        else if (repeat) {
            const int next_pattern = m.ev.chain[after] % kPatternSlots;
            std::snprintf(ub, sizeof ub, "THEN %02d %.24s AFTER PASS %d", after + 1, m.pattern_name(next_pattern), passes);
            live_text(g, x0, data_cap, name_w, kSansSemi, T.fs_live, words_min, NVG_ALIGN_LEFT, pn::ink3(), ub);
        }

        // Countdown: the beats (or bars) left before the switch, amber; a count-in takes it in red;
        // with nothing waiting it is the bar of the cycle, quiet.
        g.vrule(cd_x, r.y + 2 * U, r.h - 4 * U, hex(T.rule_faint));
        const bool hot = q || proj || stop_all || count_in;
        char big[16];
        const char* unit = "";
        float size = now_fs;
        NVGcolor bc = pn::amber();
        const int bars = std::max(1, (L + m.bar16() - 1) / m.bar16());
        if (count_in) {
            std::snprintf(big, sizeof big, "%d", int(m.ev.count_in_left));
            unit = "COUNT-IN";
            bc = pn::red();
        } else if (hot && rem > double(m.bar16())) {
            const int b = bars_left(rem, m.bar16());
            std::snprintf(big, sizeof big, "%d", b);
            unit = b == 1 ? "BAR" : "BARS";
        } else if (hot) {
            const int b = beats_left(rem, m.beat16());
            std::snprintf(big, sizeof big, "%d", b);
            unit = b == 1 ? "BEAT" : "BEATS";
        } else {
            std::snprintf(big, sizeof big, "%d/%d", std::min(bars, int(pos / double(m.bar16())) + 1), bars);
            unit = "BAR";
            size = T.fs64;
            bc = pn::ink3();
        }
        // Keep the landing beat fixed in the right column. Invert only the
        // countdown, leaving the beat divisions and the song-return row clear.
        const float cx = cd_x + (r.r() - cd_x) * .5f;
        const float box_h = (returning ? 15 : 20) * U;
        if (hot) g.rect(cd_x + U, r.y + U, r.r() - cd_x - 2 * U, box_h, bc);
        const auto count_ink = hot ? pn::ground() : pn::ink3();
        const float unit_fs = live_size(g, cd_w, kSansSemi, T.fs_live, words_min, unit);
        g.text_cap(cx, r.y + 2.5f * U, kSansSemi, unit_fs, NVG_ALIGN_CENTER, count_ink, unit);
        const float count_fs = fit_size(g, kMonoBold, size, cd_w, big);
        g.text_cap(cx, pn::cap_mid(r.y + 5 * U, box_h - 4 * U, count_fs), kMonoBold, count_fs, NVG_ALIGN_CENTER, count_ink, big);
        // Cells under it: one per beat of the launch bar (or per bar), the ones still to play lit,
        // the one playing draining with the clock.
        const float cells_w = r.r() - cd_x - 2 * U, cell_y = r.y + (returning ? 134 : 176), ch = 12, gap = U * .5f;
        int n = beat_dots(m.beats_per_bar());   // SQ13: a cell a beat of the bar (4 in 4/4)
        float ahead = 0;
        if (count_in) ahead = float(std::min(n, int(m.ev.count_in_left)));
        else if (hot && rem > double(m.bar16())) { n = std::clamp(bars_left(rem, m.bar16()), 1, 8); ahead = float(rem / double(m.bar16())); }
        else if (hot) ahead = float(rem / double(m.beat16()));
        else n = std::min(bars, 8);
        const float cw = (cells_w - gap * float(n - 1)) / float(n);
        for (int i = 0; i < n; ++i) {
            const float x = Gfx::snap(xr + U - cells_w + float(i) * (cw + gap)), w = std::floor(cw);
            g.rect(x, cell_y, w, ch, hex(T.field));
            if (hot) {
                const float a = std::clamp(ahead - float(n - 1 - i), 0.f, 1.f);   // this cell's share still ahead
                if (a > 0) g.rect(x + w * (1 - a), cell_y, w * a, ch, bc);
            } else {
                const float done = std::clamp(float(pos / double(m.bar16())) - float(i), 0.f, 1.f);
                if (done > 0) g.rect(x, cell_y, w * done, ch, pn::ink3());
            }
        }
        song_return::draw(f, return_row());
    }

    void draw(Frame& f) override {
        if (panel_look()) { draw_panel(f); return; }
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const Rect r = rect;
        const bool returning = song_return::available(m.ev);
        const bool q = m.next_pattern() != 255 && !early_;
        const bool count_in = m.ev.count_in_left > 0;
        const float beat_s = 60.f / std::max(20.f, m.ev.bpm);
        const float pulse = m.ev.playing ? decay(m.beat_phase() * beat_s, T.pulse_beat) : 0.f;
        const int L = m.cycle_len();
        const double pos = m.cycle_pos(), rem = double(L) - pos;
        const NVGcolor now_c = pattern_col(m, shown_);

        // The card: a slab washed with the playing pattern's colour from the upper left.
        g.slab(r.x, r.y, r.w, r.h, T.r16);
        fill_paint(vg, r.x, r.y, r.w, r.h, T.r16,
                   nvgRadialGradient(vg, r.x + r.w * .2f, r.y + r.h * .32f, 0, r.w * .62f, scale_alpha(now_c, 0.11f),
                                     scale_alpha(now_c, 0)));

        // NOW: the pattern's name, large, fitted to the space left of the ring; the slot ("A1")
        // beside the label when the pattern has a name of its own. NEXT sits under it, so a name
        // of eight letters stays readable from a metre away; at the switch it rises into NOW.
        char slot[8];
        const float name_w = r.w - 40 - 124;                 // left of the countdown ring
        const float now_y = r.y + (returning ? 62 : 74), next_y = r.y + (returning ? 124 : 166);
        const float next_leg = r.y + (returning ? 99 : 138);
        const float nx = r.x + 20, tx = nx + 30;            // NEXT: arrow, then the name
        pattern_label(slot, sizeof slot, shown_);
        const float lw = g.label(r.x + 22, r.y + 26, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "NOW");
        if (m.pattern_named(shown_))
            g.text(r.x + 22 + lw + 8, r.y + 26, kMonoBold, T.fs12, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text2), slot);
        const float age = float(f.now - land_t_);
        // The NEXT name flies up into NOW at the switch (fly_ 1 -> 0) and lands with an overshoot.
        const float fk = std::clamp(fly_.x, 0.f, 1.f);
        const char* now_name = m.pattern_name(shown_);
        const float now_size = fit_size(g, kSansBold, T.fs52, name_w, now_name);
        const float next_w = r.w - (tx - r.x) - 132;        // left of the bars under the ring
        const float next_size_of_now = fit_size(g, kSansBold, T.fs30, next_w, now_name);
        const float now_tw = std::min(name_w, g.measure(kSansBold, now_size, now_name));
        // Light of the name's colour behind it (stronger as it lands).
        const float land_k = age < 0.6f ? (1.f - age / 0.6f) * (1.f - age / 0.6f) : 0.f;
        g.glow_rect(r.x + 18, now_y - 18, now_tw + 4, 36, T.r10, T.glow26, scale_alpha(now_c, 0.10f + 0.4f * land_k));
        nvgSave(vg);
        const float sc = land_.x;
        nvgTranslate(vg, nx + fk * (tx - nx), now_y + fk * (next_y - now_y));
        nvgScale(vg, sc, sc);
        g.text(0, 0, kSansBold, now_size + (next_size_of_now - now_size) * fk, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE,
               mix(hex(T.light), now_c, fk), now_name);
        nvgRestore(vg);
        // The colour underline.
        const float ul = 72 * (1.f - fk);
        if (ul > 1) {
            g.glow_rect(r.x + 22, r.y + 110, ul, 4, T.r2, T.glow10, scale_alpha(now_c, 0.6f));
            g.rrect(r.x + 22, r.y + 110, ul, 4, T.r2, now_c);
        }

        // A queue cancelled (feedback_fx Rx::PatternCancel, 11 §4 item 6): NEXT's name is struck
        // through in amber and drops as it fades, the label says what plays on; what comes next now
        // (the chain's next slot, or nothing) fades in once it has gone.
        const Feedback& fx = f.act.app().fx();
        const Receipt* cancel = nullptr;
        for (int i = 0; i < fx.count(); ++i)
            if (fx.at(i).kind == Rx::PatternCancel && fx.live(fx.at(i))) cancel = &fx.at(i);
        const float cage = cancel ? fx.age(*cancel) : 0.f;
        const float na = cancel ? smoothstep(T.rx_life * 0.55f, T.rx_life, cage) : 1.f;   // the NEXT that follows
        if (cancel) {
            const float ck = std::clamp(cage / T.rx_life, 0.f, 1.f), ca = 1.f - smoothstep(0.45f, 1.f, ck);
            char tag[48];
            std::snprintf(tag, sizeof tag, "CANCELLED \xC2\xB7 %s PLAYS ON", m.pattern_name(cancel->b));
            g.label(r.x + 22, next_leg, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(kQueue, ca), tag);
            const char* cn = m.pattern_name(cancel->a);
            const float cs = fit_size(g, kSansBold, T.fs30, next_w, cn);
            const float cw = g.measure(kSansBold, cs, cn), cy_ = next_y + T.rx_cancel_drop * ease::out_cubic(ck);
            g.text(tx, cy_, kSansBold, cs, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, pattern_col(m, cancel->a, 0.75f * ca), cn);
            g.line(tx - 4, cy_, tx - 4 + (cw + 8) * smoothstep(0.f, 0.2f, ck), cy_, T.sw3, hex(kQueue, ca));
            f.keep_alive();
        }

        // NEXT: the amber line says when, the name in its own colour says what.
        const NVGcolor qc = hex(kQueue);
        const int qp = m.next_pattern();
        if (cancel && na < 0.01f) {
            // The cancel speaks for NEXT until it has gone.
        } else if (q) {
            char tag[48];
            pattern_label(slot, sizeof slot, qp);
            const int at_bar = int((m.ph.pos() + rem) / double(m.bar16()) + 1e-6) + 1;
            if (m.next_from_chain())
                std::snprintf(tag, sizeof tag, "SONG %02d/%02d \xC2\xB7 %s \xC2\xB7 AT BAR %d", m.ev.chain_next + 1,
                              int(m.ev.chain_len), slot, at_bar);
            else std::snprintf(tag, sizeof tag, "NEXT \xC2\xB7 %s \xC2\xB7 AT BAR %d", slot, at_bar);
            g.label(r.x + 22, next_leg, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, scale_alpha(mix(qc, hex(T.light), 0.3f * pulse), na), tag);
        } else {
            g.label(r.x + 22, next_leg, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.faint, na), "NEXT  \xE2\x80\x94");
        }
        const NVGcolor pc = scale_alpha(q ? pattern_col(m, qp) : hex(T.faint), na);
        nvgBeginPath(vg);
        nvgMoveTo(vg, nx, next_y);
        nvgLineTo(vg, nx + 18, next_y);
        nvgMoveTo(vg, nx + 10, next_y - 8);
        nvgLineTo(vg, nx + 18, next_y);
        nvgLineTo(vg, nx + 10, next_y + 8);
        nvgStrokeColor(vg, q ? mix(pc, hex(T.light, na), 0.25f * pulse) : pc);
        nvgStrokeWidth(vg, T.sw3);
        nvgLineCap(vg, NVG_ROUND);
        nvgLineJoin(vg, NVG_ROUND);
        nvgStroke(vg);
        nvgLineCap(vg, NVG_BUTT);
        if (q && na > 0.01f) {
            const char* next_name = m.pattern_name(qp);
            const float size = fit_size(g, kSansBold, T.fs30, next_w, next_name);
            const float tw = g.measure(kSansBold, size, next_name);
            g.glow_rect(tx - 6, next_y - 16, tw + 12, 32, T.r10, T.glow18, scale_alpha(pc, 0.16f + 0.25f * pulse));
            g.text(tx, next_y, kSansBold, size, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, mix(pc, hex(T.light, na), 0.25f * pulse), next_name);
        }

        // Countdown ring: one segment per beat of the pattern cycle; the beats still to play before
        // the switch are lit amber, the current one drains with the clock. Without a queue it is the
        // cycle's own progress, grey. A count-in takes it over in red.
        const float cx = r.r() - 72, cy = r.y + (returning ? 75 : 84), rr = 44;
        const int beats = std::max(1, (L + m.beat16() - 1) / m.beat16());
        const float gap = beats > 1 ? std::min(0.15f, 1.2f / float(beats)) : 0.f, seg = 2.f * 3.14159265f / float(beats);
        const float a_top = -3.14159265f / 2;
        const NVGcolor live = count_in ? hex(T.rec) : q ? qc : hex(T.progress);
        const bool hot = q || count_in;
        if (hot) g.glow_circle(cx, cy, rr, T.glow14, scale_alpha(live, 0.08f + 0.2f * pulse));
        nvgLineCap(vg, NVG_ROUND);
        for (int b = 0; b < beats; ++b) {
            const float a0 = a_top + seg * float(b) + gap * .5f, a1 = a0 + seg - gap;
            const double b0 = double(b) * m.beat16(), b1 = std::min(double(L), b0 + m.beat16());
            // Fraction of this beat still ahead.
            const float ahead = float(std::clamp((b1 - std::max(pos, b0)) / (b1 - b0), 0.0, 1.0));
            const bool current = ahead > 0.f && ahead < 1.f;
            arc(vg, cx, cy, rr, a0, a1, T.sw7, current ? scale_alpha(live, hot ? 0.3f : 0.12f) : hex(T.ring_track));
            if (ahead <= 0.f) continue;
            const float from = a1 - (a1 - a0) * ahead;
            if (hot) arc(vg, cx, cy, rr, from, a1, T.sw7 * 2.2f, scale_alpha(live, 0.16f + 0.1f * pulse));
            arc(vg, cx, cy, rr, from, a1, T.sw7, scale_alpha(live, hot ? 1.f : 0.4f));
        }
        nvgLineCap(vg, NVG_BUTT);
        char big[16];
        const char* unit = "";
        if (count_in) {
            std::snprintf(big, sizeof big, "%d", int(m.ev.count_in_left));
            unit = "COUNT-IN";
        } else if (q) {
            if (rem > double(m.bar16())) { std::snprintf(big, sizeof big, "%d", bars_left(rem, m.bar16())); unit = "BARS"; }
            else { const int b = beats_left(rem, m.beat16()); std::snprintf(big, sizeof big, "%d", b); unit = b == 1 ? "BEAT" : "BEATS"; }
        } else {
            const int bars = std::max(1, (L + m.bar16() - 1) / m.bar16());
            std::snprintf(big, sizeof big, "%d/%d", std::min(bars, int(pos / double(m.bar16())) + 1), bars);
            unit = "BAR";
        }
        const NVGcolor bc = count_in ? hex(T.rec) : q ? mix(qc, hex(T.light), 0.4f * pulse) : hex(T.text2);
        g.text(cx, cy - 4, kMonoBold, hot ? T.fs36 : T.fs22, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, bc, big);
        g.label(cx, cy + 22, T.fs10, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, scale_alpha(bc, 0.75f), unit);
        // Switch burst: a ring of light expanding from the countdown at the switch.
        if (age < 0.5f) {
            const float k = age / 0.5f;
            arc(vg, cx, cy, rr + 30 * ease::out_cubic(k), 0, 6.2831f, 3 * (1 - k), scale_alpha(now_c, 1 - k));
        }

        // Bars of the cycle, filling; amber while a pattern waits for the end.
        const int bars = std::max(1, (L + m.bar16() - 1) / m.bar16());
        const float ph = float(pos / double(L));
        const float bx = cx - 44, bw = 88, by = returning ? return_row().y - 17 : r.b() - 24;
        for (int b = 0; b < bars; ++b) {
            const float sx = bx + bw * float(b) / float(bars) + (b ? 3 : 0), sw = bw / float(bars) - 3;
            g.recess(sx, by, sw, 6, T.r3);
            const float fill = std::clamp(ph * float(bars) - float(b), 0.f, 1.f);
            if (fill > 0) g.rrect(sx, by, sw * fill, 6, T.r3, q ? qc : hex(T.progress, 0.7f));
        }
        song_return::draw(f, return_row());
    }

private:
    uint8_t pattern_ = 255, shown_ = 0, queued_seen_ = 0;
    bool early_ = false, proj_was_ = false;
    double land_t_ = -10;
    Spring land_{1, T.sp_land_soft};
    Spring fly_{0, T.sp_follow};
    Spring queued_{0, T.sp_ui};
};

// ------------------------------------------------------------------------------------ patterns

// One pattern letter (eight slots, A1-A8 .. P1-P8 of the 128, SQ4) as 2 x 4 tiles big enough for
// names. The letter shown follows the music: the letter of a newly queued pattern, else of the
// playing one; in NAVIGATE the bank of 16 the pads show (SurfaceView.pattern_bank), in CLIP the
// page of 64 (pattern_page) when the letter shown is not on it. At the top
// right the two letter tabs of the bank (A / B .. O / P) switch it by hand, the bank arrows step a
// bank (in NAVIGATE as LEFT / RIGHT, so the pads go there too); a tab or an arrow marks where NOW
// (ink) and NEXT (amber) are.
class Patterns : public Widget {
public:
    float alpha = 1;   // set by the page (XYFX cross-fade)
    bool hittable() const override { return true; }
    void update(Frame& f) override {
        const Model& m = f.m;
        const int np = m.next_pattern();
        if (m.ev.pattern != cur_) {
            land_.snap(1.12f);
            land_.set(1.f);
            if (np == 255 || cur_ == 255) show(pattern_letter(m.ev.pattern));
            cur_ = m.ev.pattern;
        }
        if (np != next_) {
            if (np != 255) show(pattern_letter(np));
            next_ = np;
        }
        // NAVIGATE: the pads' bank of 16; the letter shown stays when it is in that bank.
        const bool nav = m.sv.peek == Mode::Navigate;
        if (nav && (m.sv.pattern_bank != nav_seen_ || !nav_was_) && letter_ / 2 != m.sv.pattern_bank)
            show(int(m.sv.pattern_bank) * 2);
        nav_seen_ = m.sv.pattern_bank;
        nav_was_ = nav;
        // CLIP: the pads' page of 64 (SurfaceView.pattern_page, UP / DOWN: A1-H8, I1-P8); the letter
        // shown stays when it is on that page, else the page's first letter.
        const bool clip = m.sv.peek == Mode::Clip;
        const int cp = std::min<int>(m.sv.pattern_page, kPatternSlots / 64 - 1);
        if (clip && (cp != clip_seen_ || !clip_was_) && letter_ / 8 != cp) show(cp * 8);
        clip_seen_ = uint8_t(cp);
        clip_was_ = clip;
        if (land_.step(f.dt)) f.keep_alive();
        if (swap_.step(f.dt)) f.keep_alive();
        if (np != 255) f.keep_alive();
    }
    void show(int letter) {
        letter = std::clamp(letter, 0, kPatternSlots / 8 - 1);
        if (letter == letter_) return;
        dir_ = letter > letter_ ? 1.f : -1.f;
        letter_ = letter;
        swap_.snap(0.f);
        swap_.set(1.f);
    }
    int letter() const { return letter_; }
    Rect grid() const { return {rect.x, rect.y + 24, rect.w, rect.h - 24}; }
    // The panel: a 4 x 2 table of pp_pat_w x pp_pat_ch cells from 2 units in, 5 units down.
    Rect cell(int i) const {
        if (panel_look())
            return {rect.x + 2 * pn::U() + float(i % 4) * T.pp_pat_w, rect.y + 5 * pn::U() + float(i / 4) * T.pp_pat_ch,
                    T.pp_pat_w, T.pp_pat_ch};
        return grid().row(i / 4, 2, 8).col(i % 4, 4, 8);
    }
    // The title row's keys, left to right: 0 the bank arrow back, 1 and 2 the bank's two letter
    // tabs, 3 the arrow on. key_hit splits a touch.min wide band each, at the midpoints.
    Rect key(int k) const {
        const float U = pn::U();
        if (panel_look()) {
            const float e = rect.r() - 2 * U;   // the table's right edge
            static constexpr float kAt[4] = {23, 17, 11, 3}, kW[4] = {3, 5, 5, 3};
            return {e - kAt[k] * U, rect.y + U, kW[k] * U, 3 * U};
        }
        const float c = rect.r() - 4 * T.touch_min + (float(k) + .5f) * T.touch_min, w = k == 1 || k == 2 ? 36.f : 20.f;
        return {std::round(c - w * .5f), rect.y, w, 20};
    }
    Rect tab(int b) const { return key(1 + b); }
    int tab_letter(int b) const { return (letter_ & ~1) + b; }
    int bank() const { return letter_ / 2; }
    const DelArmClock* del = nullptr;   // the page's: DELETE armed on a pattern (D2)

    // LV28: in CLIP with the live layout (the table's pad columns, Binding::cols) the pads hold these
    // patterns in columns 1-2 only; the legend says where the rest went.
    static const char* clip_live_legend(Gfx& g, const Model& m, float room) {
        if (m.sv.peek != Mode::Clip || !clip_live_layout()) return "PATTERNS";
        static constexpr const char* kLong = "PATTERNS \xC2\xB7 PAD COLUMNS 1-2 \xC2\xB7 3-8 KILLS LOOP FX";
        const float tracking = T.fs_legend * T.track_label * float(std::strlen(kLong));   // legends are tracked
        if (g.measure(kLegend, T.fs_legend, kLong) + tracking <= room) return kLong;
        static constexpr const char* kMid = "PATTERNS \xC2\xB7 PAD COLUMNS 1-2";
        const float mid_tracking = T.fs_legend * T.track_label * float(std::strlen(kMid));
        return g.measure(kLegend, T.fs_legend, kMid) + mid_tracking <= room ? kMid : "PATTERNS \xC2\xB7 COLUMNS 1-2";
    }

    // ---- the panel: a ruled 4 x 2 table. NOW is the reversed cell, NEXT an amber frame and amber
    // name; the slot in fine print, the pattern's colour a swatch. The A / B tabs: reversed for the
    // bank shown, ruled for the other (amber framed when the queued pattern is there). DELETE armed
    // on a tile (D2): a red frame with a red rule draining over the arm's 3 s; the legend says it.
    void draw_panel(Frame& f) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const float U = pn::U(), x0 = rect.x + 2 * U, PW = T.pp_pat_w, PH = T.pp_pat_ch;
        const int np = m.next_pattern();
        const bool armed = del && del->kind == 1;
        if (armed) {
            char sl[8], a[48], b[48];
            pattern_label(sl, sizeof sl, del->index);
            del_pattern_text(sl, m.pattern_name(del->index), m.sv.del_armed_playing, a, sizeof a, b, sizeof b);
            g.legend(x0, rect.y + 10, a, pn::red());
            g.legend(x0, rect.y + 25, b, pn::red());
        } else {
            g.legend(x0, rect.y + 2 * U, clip_live_legend(g, m, key(0).x - x0 - 2 * U));
        }
        for (int b = 0; b < 2; ++b) {
            const Rect t = tab(b);
            const int l = tab_letter(b);
            const bool on = l == letter_;
            if (on) g.reversed(t.x, t.y, t.w, t.h);
            else g.frame(t.x, t.y, t.w, t.h, T.rule_w, hex(T.rule));
            const NVGcolor lc = on ? hex(T.ink) : pattern_letter(m.ev.pattern) == l ? pn::ink() : pn::ink3();
            const char name[2] = {char('A' + l), 0};
            g.text_cap(t.cx(), pn::cap_mid(t.y, t.h, T.fs13), kSansBold, T.fs13, NVG_ALIGN_CENTER, lc, name);
            if (!on && np != 255 && pattern_letter(np) == l) g.pending(t.x, t.y, t.w, t.h);
        }
        // The bank arrows: ruled keys with a flat triangle; ink where NOW's bank lies that way,
        // amber framed where NEXT's does, faint at the ends.
        for (int d = 0; d < 2; ++d) {
            const Rect a = key(d ? 3 : 0);
            const int to = bank() + (d ? 1 : -1);
            const bool can = to >= 0 && to < kPatternBanks;
            const int nb = pattern_bank_of(m.ev.pattern);
            const bool now = d ? nb > bank() : nb < bank();
            const bool next = np != 255 && (d ? pattern_bank_of(np) > bank() : pattern_bank_of(np) < bank());
            g.frame(a.x, a.y, a.w, a.h, T.rule_w, hex(can ? T.rule : T.rule_faint));
            arrow(vg, a, d ? 1.f : -1.f, !can ? pn::ink4() : now ? pn::ink() : pn::ink3());
            if (next) g.pending(a.x, a.y, a.w, a.h);
        }
        const float k = std::clamp(swap_.x, 0.f, 1.f);
        nvgSave(vg);
        nvgGlobalAlpha(vg, alpha * (0.25f + 0.75f * k));
        nvgTranslate(vg, (1.f - k) * 28.f * dir_, 0);
        const Rect c0 = cell(0);
        for (int r = 0; r <= 2; ++r) g.hrule(c0.x, c0.y + float(r) * PH, 4 * PW + 1);
        for (int c = 0; c <= 4; ++c) g.vrule(c0.x + float(c) * PW, c0.y, 2 * PH + 1);
        for (int i = 0; i < 8; ++i) {
            const int p = letter_ * 8 + i;
            const Rect c = cell(i);
            char lbl[8];
            pattern_label(lbl, sizeof lbl, p);
            const bool cur = p == m.ev.pattern, q = p == np;
            const bool used = m.pattern_used(p);
            const NVGcolor pc = pattern_col(m, p);
            auto content = [&](NVGcolor name_c, NVGcolor slot_c) {
                if (!m.pattern_named(p)) {
                    g.text_cap(c.x + 10, c.y + 10, kMono, T.fs11, NVG_ALIGN_LEFT, slot_c, lbl);
                    if (used) g.rect(c.r() - 16, c.y + 10, 6, 6, pc);
                    return;
                }
                const char* name = m.pattern_name(p);
                g.text_cap(c.x + 10, c.y + 10, kMono, T.fs11, NVG_ALIGN_LEFT, slot_c, lbl);
                g.rect(c.r() - 16, c.y + 10, 6, 6, pc);
                g.text_cap(c.x + 10, c.y + 28, kSansSemi, fit_size(g, kSansSemi, T.fs20, c.w - 20, name), NVG_ALIGN_LEFT,
                           name_c, name);
            };
            // A paste landing on this tile: the tile springs (feedback_fx.hpp).
            const float ls = fx_pattern_land(f.act.app().fx(), p);
            if (ls != 1.f) {
                nvgSave(vg);
                nvgTranslate(vg, c.cx(), c.cy());
                nvgScale(vg, ls, ls);
                nvgTranslate(vg, -c.cx(), -c.cy());
            }
            if (cur) {
                nvgSave(vg);
                const float s = land_.x;
                nvgTranslate(vg, c.cx(), c.cy());
                nvgScale(vg, s, s);
                nvgTranslate(vg, -c.cx(), -c.cy());
                g.reversed(c.x, c.y, c.w + 1, c.h + 1);
                content(hex(T.ink), hex(T.ink));
                nvgRestore(vg);
            } else if (q) {
                g.pending(c.x, c.y, c.w + 1, c.h + 1);
                content(pn::amber(), pn::ink3());
            } else if (used) {
                content(pn::ink(), pn::ink3());
            } else {
                g.text_cap(c.x + 10, c.y + 10, kMono, T.fs11, NVG_ALIGN_LEFT, pn::ink4(), lbl);
            }
            if (armed && del->pattern(p)) {
                g.frame(c.x + 1, c.y + 1, c.w - 1, c.h - 1, T.rule_heavy, pn::red());
                g.rect(c.x + 3, c.b() - 5, (c.w - 5) * del->left(f.now), T.rule_heavy, pn::red());
                f.keep_alive();
            }
            if (ls != 1.f) nvgRestore(vg);
        }
        auto tile = [&](int p, Cell& out) {
            if (p < 0 || p >= kPatternSlots || p / 8 != letter_) return false;
            const Rect c = cell(p % 8);
            out = {c.x, c.y, c.w + 1, c.h + 1, 0};
            return true;
        };
        // COPY's source framed; a paste lands with the source's ghost (from its letter's tab, or the
        // bank arrow its way, when the source is not shown); a clear flashes red and collapses; a
        // cancel draws in.
        const Feedback& fx = f.act.app().fx();
        const Rect other = source_key(fx);
        const Cell from_tab{other.x, other.y, other.w, other.h, 0};
        Cell c, src;
        if (fx.copy_held(m.sv) == CopyKind::Pattern && tile(int(m.sv.copy_source), c)) pn::rx_source(g, c);
        for (int i = 0; i < fx.count(); ++i) {
            const Receipt& r = fx.at(i);
            if (!fx.live(r)) continue;
            const float age = fx.age(r);
            if (r.kind == Rx::PatternCopy && tile(int(r.b), c)) {
                pn::rx_ghost(g, tile(int(r.a), src) ? src : from_tab, c, age);
                pn::rx_land(g, c, pn::ink(), age - T.rx_arrive, false);
            } else if (r.kind == Rx::PatternClear && tile(int(r.a), c)) {
                pn::rx_clear(g, c, age);
            } else if (r.kind == Rx::PatternCancel && tile(int(r.a), c)) {
                pn::rx_cancel(g, c, age);
            }
        }
        nvgRestore(vg);
    }

    void draw(Frame& f) override {
        if (panel_look()) { draw_panel(f); return; }
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        g.label(rect.x + 4, rect.y + 10, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "PATTERNS");
        const float beat_s = 60.f / std::max(20.f, m.ev.bpm);
        const float pulse = m.ev.playing ? decay(m.beat_phase() * beat_s, T.pulse_beat) : 0.5f;
        const int np = m.next_pattern();
        // Letter tabs: the letter shown raised; a dot for where NOW and NEXT are.
        for (int b = 0; b < 2; ++b) {
            const Rect t = tab(b);
            const int l = tab_letter(b);
            const bool on = l == letter_;
            if (on) g.slab(t.x, t.y, t.w, t.h, T.r6, 0.6f);
            else g.recess(t.x, t.y, t.w, t.h, T.r6);
            const char name[2] = {char('A' + l), 0};
            g.text(t.cx() - 3, t.cy() + .5f, kMonoBold, T.fs12, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
                   hex(on ? T.light : T.text3), name);
            const float dx = t.r() - 7;
            if (np != 255 && pattern_letter(np) == l) {
                g.glow_circle(dx, t.cy(), 2.5f, T.glow6, hex(kQueue, 0.4f + 0.4f * pulse));
                g.circle(dx, t.cy(), 2.5f, hex(kQueue));
            } else if (pattern_letter(m.ev.pattern) == l) {
                g.circle(dx, t.cy(), 2.5f, pattern_col(m, m.ev.pattern));
            }
        }
        // Bank arrows: recessed keys; light where NOW's bank lies, amber where NEXT's does.
        for (int d = 0; d < 2; ++d) {
            const Rect a = key(d ? 3 : 0);
            const int to = bank() + (d ? 1 : -1);
            const bool can = to >= 0 && to < kPatternBanks;
            const int nb = pattern_bank_of(m.ev.pattern);
            const bool now = d ? nb > bank() : nb < bank();
            const bool next = np != 255 && (d ? pattern_bank_of(np) > bank() : pattern_bank_of(np) < bank());
            g.recess(a.x, a.y, a.w, a.h, T.r6);
            arrow(vg, a, d ? 1.f : -1.f, next ? hex(kQueue) : hex(!can ? T.faint : now ? T.light : T.text3));
        }
        const float k = std::clamp(swap_.x, 0.f, 1.f);
        nvgSave(vg);
        nvgGlobalAlpha(vg, alpha * (0.25f + 0.75f * k));
        nvgTranslate(vg, (1.f - k) * 28.f * dir_, 0);
        for (int i = 0; i < 8; ++i) {
            const int p = letter_ * 8 + i;
            Rect c = cell(i);
            char lbl[8];
            pattern_label(lbl, sizeof lbl, p);
            const bool cur = p == m.ev.pattern, q = p == np;
            const bool used = m.pattern_used(p);
            const NVGcolor pc = pattern_col(m, p);
            // A named pattern shows its slot small at the top and its name large under it; an
            // unnamed one its slot, large.
            auto label = [&](NVGcolor tc, NVGcolor sc) {
                if (!m.pattern_named(p)) {
                    g.text(c.x + 12, c.cy() + 1, kSansBold, T.fs17, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, tc, lbl);
                    return;
                }
                const char* name = m.pattern_name(p);
                const float size = fit_size(g, kSansBold, T.fs15, c.w - 18, name, T.fs12);
                g.text(c.x + 12, c.y + 13, kMonoBold, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, sc, lbl);
                g.text(c.x + 12, c.y + 32, kSansBold, size, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, tc, name);
            };
            auto edge = [&](float a) {
                g.glow_rect(c.x, c.y + 10, 3, c.h - 20, T.r1_5, T.glow6, scale_alpha(pc, 0.5f * a));
                g.rrect(c.x, c.y + 10, 3, c.h - 20, T.r1_5, scale_alpha(pc, a));
            };
            // A paste landing on this tile: the tile springs (feedback_fx.hpp).
            const float ls = fx_pattern_land(f.act.app().fx(), p);
            if (ls != 1.f) {
                nvgSave(vg);
                nvgTranslate(vg, c.cx(), c.cy());
                nvgScale(vg, ls, ls);
                nvgTranslate(vg, -c.cx(), -c.cy());
            }
            if (cur) {
                // Playing: lit in its own colour, dark ink on it.
                nvgSave(vg);
                const float s = land_.x;
                nvgTranslate(vg, c.cx(), c.cy());
                nvgScale(vg, s, s);
                nvgTranslate(vg, -c.cx(), -c.cy());
                g.glow_rect(c.x, c.y, c.w, c.h, T.r10, T.glow16, scale_alpha(pc, 0.4f));
                g.lit(c.x, c.y, c.w, c.h, T.r10, pc, 1.f);
                label(hex(T.ink), hex(T.ink, 0.5f));
                nvgRestore(vg);
            } else if (q) {
                // Queued: amber outline and light pulsing on the beat (queued = amber), NEXT tag.
                g.glow_rect(c.x, c.y, c.w, c.h, T.r10, T.glow16, hex(kQueue, 0.2f + 0.3f * pulse));
                g.slab(c.x, c.y, c.w, c.h, T.r10, 0.5f);
                g.rrect(c.x, c.y, c.w, c.h, T.r10, scale_alpha(pc, 0.06f + 0.14f * pulse));
                g.rrect_stroke(c.x + 1, c.y + 1, c.w - 2, c.h - 2, T.r10, T.sw2, hex(kQueue, 0.65f + 0.35f * pulse));
                edge(1.f);
                label(hex(T.light), hex(T.text3));
                g.text(c.r() - 9, c.y + 13, kMonoBold, T.fs10, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(kQueue), "NEXT");
            } else if (used) {
                g.slab(c.x, c.y, c.w, c.h, T.r10);
                edge(0.9f);
                label(hex(T.text), hex(T.text3));
            } else {
                g.recess(c.x, c.y, c.w, c.h, T.r10);
                g.text(c.x + 12, c.cy() + 1, kMonoBold, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.faint), lbl);
            }
            if (ls != 1.f) nvgRestore(vg);
        }
        // COPY's source glows; a paste lands with the source's ghost flying in (from the bank tab
        // when the source is in the other bank); a clear flashes red and collapses.
        auto tile = [&](int p, Cell& out) {
            if (p < 0 || p >= kPatternSlots || p / 8 != letter_) return false;
            const Rect c = cell(p % 8);
            out = {c.x, c.y, c.w, c.h, T.r10};
            return true;
        };
        const Rect other = source_key(f.act.app().fx());
        const Cell from_tab{other.x, other.y, other.w, other.h, T.r6};
        fx_pattern_receipts(g, f.act.app().fx(), m.sv, tile, &from_tab);
        nvgRestore(vg);
    }
    int at(float x, float y) const {
        for (int i = 0; i < 8; ++i) if (cell(i).inset(-3).contains(x, y)) return letter_ * 8 + i;
        return -1;
    }
    // The keys are small (panel 24 / 40 x 24, graphite 20 / 36 x 20); their hit areas take the title
    // row and the gap above it, touch.min tall, split at the midpoints between the keys (the first
    // reaching touch.min left of its midpoint, the last to the screen's edge); the cells below win
    // where they are nearer.
    Rect key_hit(int k) const {
        auto mid = [&](int i) { return (key(i).cx() + key(i + 1).cx()) * .5f; };
        const float l = k == 0 ? mid(0) - T.touch_min : mid(k - 1), r = k == 3 ? float(th::W) : mid(k);
        const float y = panel_look() ? key(k).y - 2 * pn::U() : rect.y - 18;
        return {l, y, r - l, T.touch_min};
    }
    bool hit_test(float x, float y) const override {
        if (rect.contains(x, y)) return true;
        for (int k = 0; k < 4; ++k) if (key_hit(k).contains(x, y)) return true;
        return false;
    }
    int key_at(float x, float y) const {
        for (int k = 0; k < 4; ++k) {
            if (!key_hit(k).contains(x, y)) continue;
            const int c = at(x, y);
            if (c >= 0 && std::fabs(y - cell(c % 8).cy()) < std::fabs(y - key(k).cy())) return -1;
            return k;
        }
        return -1;
    }
    bool press(Frame&, Pointer& p) override { return at(p.x, p.y) >= 0 || key_at(p.x, p.y) >= 0; }
    void release(Frame& f, Pointer& p) override {
        if (p.moved || p.long_fired) return;
        if (const int k = key_at(p.x, p.y); k == 1 || k == 2) { show(tab_letter(k - 1)); return; }
        else if (k == 0 || k == 3) {
            const int to = bank() + (k == 3 ? 1 : -1);
            if (to < 0 || to >= kPatternBanks) return;
            // NAVIGATE: the pads follow (LEFT / RIGHT step pattern_bank, as on the panel).
            if (f.m.sv.peek == Mode::Navigate) f.act.button(k == 3 ? Control::Right : Control::Left);
            show(to * 2 + (letter_ & 1));
            return;
        }
        const int i = at(p.x, p.y);
        if (i >= 0) f.act.cmd(Cmd::QueuePattern, 0, 0, 0, i);
    }
    void long_press(Frame& f, Pointer& p) override {
        const int i = at(p.x, p.y);
        if (i < 0) return;
        static char title[32];
        char lbl[8];
        pattern_label(lbl, sizeof lbl, i);
        if (f.m.pattern_named(i)) std::snprintf(title, sizeof title, "%s (%s)", f.m.pattern_name(i), lbl);
        else std::snprintf(title, sizeof title, "PATTERN %s", lbl);
        const MenuItem items[] = {
            {"Switch now", Command{Cmd::SwitchPattern, 0, 0, 0, int16_t(i), 0, 0}},
            {"Queue at bar", Command{Cmd::QueuePattern, 0, 0, 0, int16_t(i), 0, 0}},
            {"Name and colour", Command{}, false, Local::PatternEdit, i},
            {"Append to chain", Command{Cmd::ChainAppend, 0, 0, 0, int16_t(i), 0, 0}},
            {"Clear pattern", Command{Cmd::ClearPattern, 0, 0, 0, int16_t(i), 0, 0}, true},
        };
        float ox, oy;
        origin(ox, oy);
        f.act.menu(p.x + ox, p.y + oy, title, items, 5);
    }

private:
    // A flat triangle in the key, pointing d (-1 left, +1 right).
    static void arrow(NVGcontext* vg, const Rect& a, float d, NVGcolor c) {
        const float hw = pn::U() * .5f, cx = a.cx(), cy = a.cy();
        nvgBeginPath(vg);
        nvgMoveTo(vg, cx - hw * d, cy - hw);
        nvgLineTo(vg, cx - hw * d, cy + hw);
        nvgLineTo(vg, cx + hw * d, cy);
        nvgClosePath(vg);
        nvgFillColor(vg, c);
        nvgFill(vg);
    }
    // Where a paste's source flies in from when it is not on a tile: its letter's tab in this bank,
    // else the bank arrow towards it.
    Rect source_key(const Feedback& fx) const {
        int src = -1;
        for (int i = 0; i < fx.count(); ++i)
            if (fx.at(i).kind == Rx::PatternCopy && fx.live(fx.at(i))) src = int(fx.at(i).a) % kPatternSlots;
        if (src < 0) return tab(1 - (letter_ & 1));
        const int b = pattern_bank_of(src);
        if (b == bank()) return tab(pattern_letter(src) & 1);
        return key(b > bank() ? 3 : 0);
    }
    uint8_t cur_ = 255, next_ = 255;
    int letter_ = 0;   // 0..15: patterns letter_ * 8 .. + 7 shown
    uint8_t nav_seen_ = 0;
    bool nav_was_ = false;
    uint8_t clip_seen_ = 0;   // SurfaceView.pattern_page last seen in CLIP
    bool clip_was_ = false;
    float dir_ = 1;
    Spring land_{1, T.sp_land_soft};
    Spring swap_{1, T.sp_ui};
};

// ------------------------------------------------------------------------------------ scenes

class Scenes : public Widget {
public:
    bool hittable() const override { return true; }
    void update(Frame& f) override {
        xf_.set(f.m.ev.crossfader);
        if (xf_.step(f.dt)) f.keep_alive();
    }
    static constexpr float kTileW = 96, kInset = 16, kTop = 42;
    // The panel: the letters' columns either side of the scale (A from the rule, B to the edge),
    // the scale's touch band between them, both 5 units down to 1 unit from the bottom.
    Rect tile_rect(int b) const {
        if (panel_look()) {
            const Rect tr = track_rect();
            return b ? Rect{tr.r(), rect.y, th::W - tr.r(), xf_h()} : Rect{rect.x, rect.y, tr.x - rect.x, xf_h()};
        }
        return {b ? rect.r() - kInset - kTileW : rect.x + kInset, rect.y + kTop, kTileW, rect.h - kTop - 18};
    }
    // The panel: the crossfader row (legend line, letters, scale) over the slots' 4 x 2 table.
    float xf_h() const { return rect.h - 2 * T.pp_scn_slot_h; }
    Rect slot_rect(int i) const {
        const float w = rect.w / 4;
        return {rect.x + w * float(i % 4), rect.y + xf_h() + T.pp_scn_slot_h * float(i / 4), w, T.pp_scn_slot_h};
    }
    int slot_at(float x, float y) const {
        for (int i = 0; i < kSceneSlots; ++i)
            if (slot_rect(i).contains(x, y)) return i;
        return -1;
    }
    Rect track_rect() const {
        if (panel_look()) return {rect.x + 10 * pn::U(), rect.y + 3 * pn::U(), T.pp_xf_w, xf_h() - 3 * pn::U()};
        const float x0 = rect.x + kInset + kTileW + 18;
        return {x0, rect.y + kTop, rect.r() - kInset - kTileW - 18 - x0, rect.h - kTop - 18};
    }

    // ---- the panel: the crossfader row over the eight stored scenes (v16; before it, the two
    // scene letters as they were). The row: SCENES and the morph in the legend line, the letters A
    // and B either side of an engraved scale (minor ticks every 5 %, majors at 0 / 50 / 100), each
    // with the stored scene it holds; the fader cap a flat ink block with a ground index line. A held
    // scene (LAUNCH 4 / 5: the knobs edit it) carries crop marks; a recall waiting for the line an
    // amber frame. After a snap the physical fader picks up (D3): a hollow amber cap where it is, an
    // amber rule to the morph it must reach, the words in the legend line. The slots: a ruled 4 x 2
    // table (pads 1-8 while a scene is held), the number, A / B as a reversed tag on the slot that
    // sits there, EMPTY faint; a ScenePick waiting for the launch line is queued: an amber frame, a
    // hollow amber tag for the side and AT THE LINE until it lands; the slot it replaces says so.
    void draw_panel(Frame& f) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const float U = pn::U(), x0 = rect.x + 2 * U, xr = rect.r() - 2 * U;
        const float xf = std::clamp(xf_.x, 0.f, 1.f);
        const uint8_t held = m.sv.held_scene;
        const int pend = m.ev.version >= 11 ? int(m.ev.scene_pending) : 255;
        const Pickup pk = fader_pickup(m.ev);
        // Legend line: SCENES (or the pickup's words, amber), MORPH and the morph.
        const float ly = rect.y + 2 * U;
        if (pk.active) g.text_cap(x0, ly, kSansSemi, T.fs13, NVG_ALIGN_LEFT, pn::amber(), pk.text);
        else g.legend(x0, ly, held != 255 ? (held ? "SCENES  \xC2\xB7  PADS 1-8: SCENE AT B" : "SCENES  \xC2\xB7  PADS 1-8: SCENE AT A") : "SCENES");
        // MORPH and its readout end over the scale's right end: B's column stays clear.
        const Rect tr = track_rect();
        char pct[16];
        std::snprintf(pct, sizeof pct, "%d%%", int(std::lround(xf * 100)));
        const float pw = g.measure(kMonoBold, T.fs20, pct);
        g.text_cap(tr.r(), ly - 2, kMonoBold, T.fs20, NVG_ALIGN_RIGHT, pn::ink(), pct);
        if (!pk.active) g.legend(tr.r() - pw - U, ly, "MORPH", pn::ink3(), NVG_ALIGN_RIGHT);
        // The letters, each with the stored scene it holds.
        const float by = tr.b() - 2 * U;   // the scale's baseline
        const float lcap = by - T.fs44 * T.cap_h;
        for (int sc = 0; sc < 2; ++sc) {
            const int slot = scene_at(m.ev, sc);
            const bool used = m.ev.scene_slots_used >> slot & 1u, edit = held == sc;
            const float near = sc ? xf : 1.f - xf;
            const NVGcolor lc = !used ? pn::ink4() : mix(pn::ink2(), pn::ink(), near);
            const char* letter = sc ? "B" : "A";
            const float lw = g.measure(kSansBold, T.fs44, letter);
            char num[16];
            std::snprintf(num, sizeof num, "%d", slot + 1);
            const float nw = g.measure(kMonoBold, T.fs20, num);
            // A: letter then number from the left; B: number then letter to the right.
            const float lx = sc ? xr - lw : x0, nx = sc ? lx - U - nw : x0 + lw + U;
            g.text_cap(lx, lcap, kSansBold, T.fs44, NVG_ALIGN_LEFT, lc, letter);
            g.text_cap(nx, by - T.fs20 * T.cap_h, kMonoBold, T.fs20, NVG_ALIGN_LEFT, used ? pn::ink2() : pn::ink4(), num);
            const Rect box{lx - U * .5f, lcap - U * .5f, lw + U, T.fs44 * T.cap_h + U};
            if (edit) g.hand(box.x, box.y, box.w, box.h, 1.f, 0, T.hand_arm, pn::ink());
            else if (pend == sc) g.pending(box.x - 2, box.y - 2, box.w + 4, box.h + 4);
        }
        // The scale: baseline, ticks hanging under it.
        const float sx = tr.x, w = tr.w;
        g.hrule(sx, by, w + 1, pn::ink3());
        for (int maj = 1; maj >= 0; --maj) {   // ticks in two paths: the majors, then the rest
            nvgBeginPath(vg);
            for (int i = 0; i <= 20; ++i)
                if ((i % 10 == 0) == bool(maj))
                    nvgRect(vg, Gfx::snap(sx + std::round(w * float(i) / 20.f)), by + 4, T.rule_w, maj ? 10.f : i % 5 == 0 ? 7.f : 4.f);
            nvgFillColor(vg, maj ? pn::ink2() : pn::ink3());
            nvgFill(vg);
        }
        const float capw = 15, cap_top = by - T.pp_scn_cap_h + 8, cap_h = T.pp_scn_cap_h;
        if (pk.active && pk.fader >= 0) {
            const float px = Gfx::snap(sx + w * pk.fader), cx = Gfx::snap(sx + w * xf);
            g.rect(std::min(px, cx), by - 9, std::fabs(cx - px), T.rule_w, pn::amber());
            g.frame(px - 7, cap_top, capw, cap_h, T.rule_heavy, pn::amber());
        }
        const float cx = Gfx::snap(sx + w * xf);
        g.rect(cx - 7, cap_top, capw, cap_h, pn::ink());
        g.rect(cx - 7, by - 1, capw, T.rule_heavy, pn::ground());
        // The stored scenes.
        g.hrule(rect.x + 1, slot_rect(0).y, rect.w - 1, hex(T.rule_faint));
        for (int i = 0; i < kSceneSlots; ++i) {
            const Rect c = slot_rect(i);
            if (i % 4) g.vrule(c.x, c.y + 1, c.h - 1, hex(T.rule_faint));
            if (i >= 4) g.hrule(c.x + 1, c.y, c.w - 1, hex(T.rule_faint));
            const SceneSlot ss = scene_slot_info(m.ev, i);
            // Two lines: the number and the side tag, then the word under the number.
            const float cl = c.x + 2 * U, cr = c.r() - 2 * U, ny = c.y + U;
            char num[16];
            std::snprintf(num, sizeof num, "%d", i + 1);
            const bool any_side = ss.at[0] || ss.at[1];
            g.text_cap(cl, ny, kSansBold, T.fs22, NVG_ALIGN_LEFT, ss.used ? (any_side ? pn::ink() : pn::ink2()) : pn::ink4(), num);
            // Right: the side it sits at (a reversed tag; hollow while it leaves), and the side a
            // pick waits for (a hollow amber tag).
            float tr_x = cr;
            const float ts = T.pp_scn_tag, tyy = ny - 4;
            for (int sc = 1; sc >= 0; --sc) {
                const bool pick_here = ss.pick == sc;
                if (!ss.at[sc] && !pick_here) continue;
                const bool going = ss.leaving && m.ev.scene_pick_side == sc;
                NVGcolor ink = hex(T.ink);
                if (pick_here) { g.frame(tr_x - ts, tyy, ts, ts, T.rule_heavy, pn::amber()); ink = pn::amber(); }
                else if (going) { g.frame(tr_x - ts, tyy, ts, ts, T.rule_w, pn::ink3()); ink = pn::ink3(); }
                else g.reversed(tr_x - ts, tyy, ts, ts);
                g.text_cap(tr_x - ts * .5f, pn::cap_mid(tyy, ts, T.fs15), kSansBold, T.fs15, NVG_ALIGN_CENTER, ink, sc ? "B" : "A");
                tr_x -= ts + U;
            }
            const char* word = nullptr;
            NVGcolor wc = pn::ink3();
            if (ss.pick >= 0) {
                word = "AT THE LINE";
                wc = pn::amber();
            } else if (ss.leaving) {
                word = "LEAVES AT THE LINE";
            } else if (!ss.used) {
                word = "EMPTY";
                wc = pn::ink4();
            }
            if (word) g.text_fit(cl, c.b() - U, cr - cl, kLegend, T.fs_legend, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, wc, word);
            if (ss.pick >= 0) g.pending(c.x + 1, c.y + 1, c.w - 1, c.h - 1);
            if (down_slot_ == i) g.hand(c.x + 1, c.y + 1, c.w - 2, c.h - 2, 1.f, -2, T.hand_arm, hex(T.light));
        }
    }

    void draw(Frame& f) override {
        if (panel_look()) { draw_panel(f); return; }
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const float xf = std::clamp(xf_.x, 0.f, 1.f);
        g.slab(rect.x, rect.y, rect.w, rect.h, T.r16);
        g.label(rect.x + 20, rect.y + 22, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "SCENES");
        char pct[16];
        std::snprintf(pct, sizeof pct, "%d%%", int(std::lround(xf * 100)));
        const float pw = g.measure(kMonoBold, T.fs13, pct);
        g.text(rect.r() - 20, rect.y + 22, kMonoBold, T.fs13, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.light), pct);
        g.label(rect.r() - 26 - pw, rect.y + 22, T.fs11, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.text2), "MORPH");
        const uint8_t held = m.sv.held_scene;
        // Parameters each scene sets on the selected track (the rings below carry the same marks).
        int counts[2] = {-1, -1};
        if (m.ev.detail_flags & 1u)
            for (int sc = 0; sc < 2; ++sc) {
                counts[sc] = 0;
                for (int p = 0; p < kTrackParams; ++p) counts[sc] += m.ev.scene_value[sc][p] >= 0.f;
            }
        auto tile = [&](int sc, float k) {
            const Rect t = tile_rect(sc);
            const Col& c = sc ? kSceneB : kSceneA;
            const bool edit = held == sc;
            // Glass of the scene's colour: brighter and glowing the more the morph sits on it.
            g.glow_rect(t.x, t.y, t.w, t.h, T.r12, T.glow26, hex(c, 0.3f * k + (edit ? 0.15f : 0)));
            g.rrect(t.x, t.y, t.w, t.h, T.r12, hex(T.slab_lo));
            fill_paint(vg, t.x, t.y, t.w, t.h, T.r12,
                       nvgLinearGradient(vg, t.x, t.y, t.x, t.b(), hex(c, 0.30f * k + 0.06f), hex(c, 0.12f * k + 0.03f)));
            g.rrect_stroke(t.x + .5f, t.y + .5f, t.w - 1, t.h - 1, T.r12, T.sw1, hex(c, 0.3f + 0.2f * k));
            g.sheen(t.x, t.y, t.w, t.h, T.r12, 0.12f);
            if (k > 0.05f) g.glow_circle(t.cx(), t.cy() - 8, 18, T.glow26, hex(c, 0.25f * k));
            g.text(t.cx(), t.cy() - 8, kSansBold, T.fs44, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
                   mix(hex(c), hex(T.light), 0.3f * k), sc ? "B" : "A");
            char sub[24];
            const char* s = sub;
            if (edit) s = "EDIT";
            else if (!(m.ev.scene_used >> sc & 1u)) s = "EMPTY";
            else if (counts[sc] > 0) std::snprintf(sub, sizeof sub, "%d PARAM%s", counts[sc], counts[sc] == 1 ? "" : "S");
            else if (counts[sc] == 0) s = "OTHER TRACKS";
            else s = "STORED";
            g.label(t.cx(), t.b() - 16, T.fs10, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, edit ? hex(T.light) : hex(c, 0.85f), s);
            // Held (LAUNCH 4 / 5): the knobs edit this scene; ringed white (the hand).
            if (edit) {
                g.glow_rect(t.x - 3, t.y - 3, t.w + 6, t.h + 6, T.r14, T.glow10, hex(T.light, 0.25f));
                g.rrect_stroke(t.x - 3, t.y - 3, t.w + 6, t.h + 6, T.r14, T.sw2, hex(T.light));
            }
        };
        tile(0, 1.f - xf);
        tile(1, xf);
        // Crossfader: a recessed track with the A -> B gradient, ticks, and a light cap.
        const Rect tr = track_rect();
        const float ty = tr.cy();
        g.recess(tr.x, ty - 3, tr.w, 6, T.r3);
        fill_paint(vg, tr.x, ty - 3, tr.w, 6, T.r3,
                   nvgLinearGradient(vg, tr.x, ty, tr.r(), ty, hex(kSceneA, 0.6f), hex(kSceneB, 0.6f)));
        for (int i = 0; i <= 4; ++i) g.rect(tr.x + tr.w * float(i) / 4 - .5f, ty + 16, 1, 6, hex(T.text3, 0.6f));
        const float cx = tr.x + tr.w * xf, capw = 28, caph = 42;
        g.shadow(cx - capw / 2, ty - caph / 2, capw, caph, T.r7, T.shadow_blur * .6f, 6, 0.7f);
        fill_paint(vg, cx - capw / 2, ty - caph / 2, capw, caph, T.r7,
                   nvgLinearGradient(vg, cx, ty - caph / 2, cx, ty + caph / 2, brighten(hex(T.control), 0.4f),
                                     brighten(hex(T.control), -0.14f)));
        g.rect(cx - capw / 2 + 4, ty + caph / 2 - 3, capw - 8, 1, hex(T.shadow, 0.15f));
        g.rect(cx - 8, ty - 1, 16, 2, hex(T.text3));
    }
    bool press(Frame& f, Pointer& p) override {
        if (panel_look()) {   // a slot (4 x 2, 100 x 52), else the crossfader row (its full height)
            down_slot_ = slot_at(p.x, p.y);
            if (down_slot_ >= 0) return true;
            if (p.y >= rect.y + xf_h()) return false;
            if (track_rect().inset(-10, 0).contains(p.x, std::max(p.y, track_rect().y))) drag(f, p);
            return true;
        }
        if (track_rect().inset(-10, -6).contains(p.x, p.y)) { drag(f, p); return true; }
        return p.y > rect.y + 30;
    }
    void drag(Frame& f, Pointer& p) override {
        if (panel_look() && (down_slot_ >= 0 || p.y0 >= rect.y + xf_h())) return;
        const Rect tr = track_rect();
        if (p.x0 < tr.x - 10 || p.x0 > tr.r() + 10) return;
        f.act.cmd(Cmd::Crossfader, 0, 0, 0, 0, 0, std::clamp((p.x - tr.x) / tr.w, 0.f, 1.f));
    }
    // A slot held: where it can go (ScenePick: at the line, or now, as SHIFT does on the panel).
    void long_press(Frame& f, Pointer& p) override {
        if (!panel_look() || down_slot_ < 0 || p.moved) return;
        static const char* const kTitle[kSceneSlots] = {"SCENE 1", "SCENE 2", "SCENE 3", "SCENE 4",
                                                        "SCENE 5", "SCENE 6", "SCENE 7", "SCENE 8"};
        const int i = down_slot_;
        down_slot_ = -1;
        MenuItem items[4] = {
            {"At A, at the line", Command{Cmd::ScenePick, 0, 0, 0, 0, i, 0.f}},
            {"At B, at the line", Command{Cmd::ScenePick, 0, 0, 0, 1, i, 0.f}},
            {"At A now", Command{Cmd::ScenePick, 0, 0, 1, 0, i, 0.f}},
            {"At B now", Command{Cmd::ScenePick, 0, 0, 1, 1, i, 0.f}},
        };
        f.act.menu(p.x, p.y - 160, kTitle[i], items, 4);
    }
    void release(Frame& f, Pointer& p) override {
        if (panel_look() && down_slot_ >= 0) {
            // Tap: the scene to the side the morph is farther from (not heard: no line to wait for);
            // a slot already at a side stays (picking it for the other side would swap what is heard).
            const int i = down_slot_;
            down_slot_ = -1;
            if (p.moved || slot_at(p.x, p.y) != i) return;
            const SceneSlot ss = scene_slot_info(f.m.ev, i);
            if (ss.at[0] || ss.at[1]) return;
            f.act.cmd(Cmd::ScenePick, 0, 0, 0, scene_tap_side(f.m.ev.crossfader), i);
            return;
        }
        if (p.moved) return;
        // Tap on a tile: jump the morph to that scene.
        if (p.x < tile_rect(0).r() + 8) f.act.cmd(Cmd::Crossfader, 0, 0, 0, 0, 0, 0.f);
        else if (p.x > tile_rect(1).x - 8) f.act.cmd(Cmd::Crossfader, 0, 0, 0, 0, 0, 1.f);
    }

private:
    Spring xf_{0, T.sp_snap};
    int down_slot_ = -1;   // the panel: the slot under the finger (crop marks), -1 none
};

// ------------------------------------------------------------------------------------ XY field

class XyField : public Widget {
public:
    bool hittable() const override { return true; }
    enum ControlId : int { None = -1, Pad, Options, Slot0, LearnX = Slot0 + 4, LearnY, Release,
                           AxisX, AxisY, Target0, Endpoint = Target0 + 8, Curve, Range, Remove };

    void update(Frame& f) override {
        const Model& m = f.m;
        if (m.ev.xy_slot != slot_seen_) {
            slot_seen_ = m.ev.xy_slot;
            target_ = -1;
            for (auto& point : trail_) point = {};
        }
        if (m.ev.xy_learning && m.ev.xy_learning != learning_seen_) {
            axis_ = m.ev.xy_learning == 2 ? 1 : 0;
            target_ = -1;
        }
        learning_seen_ = m.ev.xy_learning;
        if (target_ >= 0 && !m.ev.xy_target[axis_][target_].on) target_ = -1;
        if (m.ev.xy_on) {
            trail_[head_] = {m.ev.xy_x, m.ev.xy_y};
            head_ = (head_ + 1) % kTrail;
            f.keep_alive();
        }
    }
    Rect field() const {
        if (panel_look()) return {rect.x + 2 * pn::U(), rect.y + 5 * pn::U(), rect.w - 4 * pn::U(), rect.h - 7 * pn::U()};
        return {rect.x + 12, rect.y + 40, rect.w - 24, rect.h - 52};
    }
    bool can_edit(const EngineView& v) const { return v.version >= 74; }
    bool custom(const EngineView& v) const { return can_edit(v) && v.xy_slot > 0 && v.xy_slot < 4; }
    const char* name(const EngineView& v) const {
        static constexpr const char* names[] = {"FILTER + DELAY", "CUSTOM 1", "CUSTOM 2", "CUSTOM 3"};
        return custom(v) ? (v.xy_name[0] ? v.xy_name : names[v.xy_slot]) : names[0];
    }
    Rect options() const { return {rect.r() - 112, rect.y + 2, 96, 36}; }
    Rect editor_row(float top, float height) const { return {rect.x + 16, rect.y + top, rect.w - 32, height}; }
    Rect slots() const { return editor_row(42, 36); }
    Rect learn() const { return editor_row(82, 36); }
    Rect axes() const { return editor_row(122, 36); }
    Rect grid() const { return editor_row(164, rect.h - 180); }
    Rect endpoint() const { return editor_row(198, 48); }
    Rect details() const { return editor_row(rect.h - 52, 36); }
    Rect cell(int index) const { return grid().row(index / 2, 4, 4).col(index % 2, 2, 4); }

    void chip(Gfx& g, Rect r, const char* label, bool active = false, bool enabled = true) const {
        const NVGcolor ink = enabled ? hex(T.text) : hex(T.text3);
        if (active) g.reversed(r.x + 1, r.y + 1, r.w - 2, r.h - 2);
        else g.frame(r.x, r.y, r.w, r.h, T.rule_w, hex(T.rule));
        g.text_fit(r.cx(), r.cy(), r.w - 12, kSansBold, T.fs15, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
                   active ? hex(T.ink) : ink, label);
    }

    void draw_editor(Frame& f) {
        Gfx& g = f.g;
        const EngineView& v = f.m.ev;
        const bool available = custom(v), learning = v.xy_learning != 0;
        g.rect(rect.x, rect.y, rect.w, rect.h, hex(T.bg));
        g.text_fit(rect.x + 16, rect.y + 20, options().x - rect.x - 24, kSansBold, T.fs18,
                   NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text), name(v));
        chip(g, options(), "CLOSE");
        static constexpr const char* slot_labels[] = {"BUILT-IN", "CUSTOM 1", "CUSTOM 2", "CUSTOM 3"};
        for (int i = 0; i < 4; ++i) chip(g, slots().col(i, 4, 4), slot_labels[i], v.xy_slot == i);
        chip(g, learn().col(0, 3, 4), v.xy_learning == 1 ? "DONE X" : "LEARN X", v.xy_learning == 1, available);
        chip(g, learn().col(1, 3, 4), v.xy_learning == 2 ? "DONE Y" : "LEARN Y", v.xy_learning == 2, available);
        chip(g, learn().col(2, 3, 4), learning ? "CANCEL" : v.xy_release ? "RELEASE: STAY" : "RELEASE: BACK",
             false, available);
        if (!available) {
            g.legend(slots().x, grid().y, "X  MASTER FILTER   \xC2\xB7   Y  DELAY THROW", hex(T.text));
            g.legend(slots().x, grid().y + 24, "PICK A CUSTOM LAYOUT TO LEARN TARGETS", hex(T.text2));
            return;
        }
        for (int axis = 0; axis < 2; ++axis) {
            int count = 0;
            for (const XyTargetView& target : v.xy_target[axis]) count += target.on != 0;
            char label[22];
            std::snprintf(label, sizeof label, "%c TARGETS  %d/8", 'X' + axis, count);
            chip(g, axes().col(axis, 2, 4), label, axis == axis_);
        }
        if (learning) {
            bool prior = false;
            if (v.version >= 77) for (const auto& label : v.xy_replaced) prior |= label[0] != 0;
            if (prior) {
                const Rect area = grid();
                g.legend(area.x, area.y, "NEW PASS REPLACES THESE TARGETS", hex(T.queue));
                for (int i = 0; i < 8; ++i) {
                    const Rect r = editor_row(186, area.h - 22).row(i / 2, 4, 4).col(i % 2, 2, 4);
                    if (v.xy_replaced[i][0]) {
                        char prior_label[24];
                        std::snprintf(prior_label, sizeof prior_label, "%.23s", v.xy_replaced[i]);
                        live_text(g, r.x, r.cy() - 5, r.w - 6, kSansSemi, T.fs15, T.fs12, NVG_ALIGN_LEFT, hex(T.text), prior_label);
                    }
                }
                return;
            }
            g.legend(slots().x, grid().y + 12, xy_caught(v) == 8 ? "AXIS FULL" : "TURN THE CONTROLS TO LEARN", hex(T.text));
            g.legend(slots().x, grid().y + 35, "SOUND, MIXER, INSERTS OR MASTER", hex(T.text2));
            return;
        }
        if (target_ < 0) {
            for (int i = 0; i < 8; ++i) {
                const XyTargetView& target = v.xy_target[axis_][i];
                chip(g, cell(i), target.on ? target.label : "EMPTY", false, target.on != 0);
            }
            return;
        }
        const XyTargetView& target = v.xy_target[axis_][target_];
        const Rect label = editor_row(164, 32);
        g.text_fit(label.x, label.cy(), label.w, kSansBold, T.fs17, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE,
                   hex(T.text), target.label);
        const Rect range = endpoint();
        char amount[32];
        std::snprintf(amount, sizeof amount, target.mode ? "OFFSET  %+d%%" : "END  %d%%", int(std::lround(100.f * target.high)));
        g.legend(range.x, range.y, amount, hex(T.text2));
        const float u = std::clamp(target.mode ? (target.high + 1.f) * .5f : target.high, 0.f, 1.f);
        g.hrule(range.x, range.cy() + 8, range.w, hex(T.rule));
        g.rect(range.x + u * (range.w - 4), range.cy() + 2, 4, 13, hex(T.text));
        chip(g, details().col(0, 3, 4), target.curve ? "CURVE: EXP" : "CURVE: LIN");
        chip(g, details().col(1, 3, 4), target.mode ? "MODE: ADD" : "MODE: SET");
        chip(g, details().col(2, 3, 4), "REMOVE");
    }

    // ---- the panel: a printed field ruled in eighths; the point a flat ink square (hollow while
    // no finger is on it) on hairline cross-wires, the trail of the last frames as fading ink dots.
    void draw_panel(Frame& f) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const float U = pn::U();
        g.legend(rect.x + 2 * U, rect.y + 2 * U, "XYFX");
        g.legend(can_edit(m.ev) ? options().x - U : rect.r() - 2 * U, rect.y + 2 * U,
                 custom(m.ev) ? name(m.ev) : "X FILTER  \xC2\xB7  Y DELAY", pn::ink3(), NVG_ALIGN_RIGHT);
        if (can_edit(m.ev)) chip(g, options(), m.ev.xy_learning ? "LEARNING" : "LAYOUT");
        const Rect r = field();
        g.rect(r.x, r.y, r.w, r.h, hex(T.field));
        for (int i = 1; i < 8; ++i) {
            g.vrule(Gfx::snap(r.x + r.w * float(i) / 8), r.y, r.h, hex(T.rule_faint));
            g.hrule(r.x, Gfx::snap(r.y + r.h * float(i) / 8), r.w, hex(T.rule_faint));
        }
        g.frame(r.x, r.y, r.w, r.h, T.rule_w, hex(T.rule));
        for (int i = 1; i < kTrail; ++i) {
            const auto& a = trail_[(head_ + i) % kTrail];
            if (a.x < 0) continue;
            const float k = float(i) / kTrail;
            g.rect(r.x + a.x * r.w - 1.5f, r.y + (1 - a.y) * r.h - 1.5f, 3, 3, pn::ink(0.6f * k * k));
        }
        const float px = Gfx::snap(r.x + m.ev.xy_x * r.w), py = Gfx::snap(r.y + (1 - m.ev.xy_y) * r.h);
        if (m.ev.xy_on) {
            g.vrule(px, r.y, r.h, pn::ink2());
            g.hrule(r.x, py, r.w, pn::ink2());
            g.rect(px - U, py - U, 2 * U, 2 * U, pn::ink());
        } else {
            g.frame(px - U, py - U, 2 * U, 2 * U, T.rule_heavy, pn::ink3());
        }
    }

    void draw(Frame& f) override {
        if (editor_ && can_edit(f.m.ev)) { draw_editor(f); return; }
        if (panel_look()) { draw_panel(f); return; }
        Gfx& g = f.g;
        const Model& m = f.m;
        g.slab(rect.x, rect.y, rect.w, rect.h, T.r16);
        g.label(rect.x + 20, rect.y + 21, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "XYFX");
        g.label(can_edit(m.ev) ? options().x - 8 : rect.r() - 20, rect.y + 21,
                T.fs11, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.text2),
                custom(m.ev) ? name(m.ev) : "X FILTER  \xC2\xB7  Y DELAY");
        if (can_edit(m.ev)) chip(g, options(), m.ev.xy_learning ? "LEARNING" : "LAYOUT");
        const Rect r = field();
        g.recess(r.x, r.y, r.w, r.h, T.r10);
        for (int i = 1; i < 8; ++i) {
            g.rect(r.x + r.w * float(i) / 8, r.y + 6, 1, r.h - 12, hex(T.grid_line));
            g.rect(r.x + 6, r.y + r.h * float(i) / 8, r.w - 12, 1, hex(T.grid_line));
        }
        const NVGcolor c = hex(T.xy);
        // Trail: the last 24 frames as a tapering line.
        for (int i = 1; i < kTrail; ++i) {
            const auto& a = trail_[(head_ + i - 1) % kTrail];
            const auto& b = trail_[(head_ + i) % kTrail];
            if (a.x < 0 || b.x < 0) continue;
            const float k = float(i) / kTrail;
            g.line(r.x + a.x * r.w, r.y + (1 - a.y) * r.h, r.x + b.x * r.w, r.y + (1 - b.y) * r.h, 1 + 7 * k,
                   scale_alpha(c, 0.5f * k * k));
        }
        const float px = r.x + m.ev.xy_x * r.w, py = r.y + (1 - m.ev.xy_y) * r.h;
        if (m.ev.xy_on) {
            g.rect(px, r.y + 4, 1, r.h - 8, scale_alpha(c, 0.4f));
            g.rect(r.x + 4, py, r.w - 8, 1, scale_alpha(c, 0.4f));
            g.glow_circle(px, py, 14, T.glow26, scale_alpha(c, 0.55f));
        }
        g.circle(px, py, 14, m.ev.xy_on ? c : hex(T.faint));
        g.circle(px, py, 5, hex(T.ink));
    }
    int item(const EngineView& v, float x, float y) const {
        if (can_edit(v) && options().contains(x, y)) return Options;
        if (!editor_ || !can_edit(v)) return field().contains(x, y) ? Pad : None;
        for (int i = 0; i < 4; ++i) if (slots().col(i, 4, 4).contains(x, y)) return Slot0 + i;
        if (!custom(v)) return None;
        for (int i = 0; i < 3; ++i) if (learn().col(i, 3, 4).contains(x, y)) return LearnX + i;
        for (int i = 0; i < 2; ++i) if (axes().col(i, 2, 4).contains(x, y)) return AxisX + i;
        if (v.xy_learning) return None;
        if (target_ >= 0) {
            if (endpoint().contains(x, y)) return Endpoint;
            for (int i = 0; i < 3; ++i) if (details().col(i, 3, 4).contains(x, y)) return Curve + i;
        } else {
            for (int i = 0; i < 8; ++i) if (v.xy_target[axis_][i].on && cell(i).contains(x, y)) return Target0 + i;
        }
        return None;
    }

    bool press(Frame& f, Pointer& p) override {
        if (f.m.sv.peek != Mode::XyFx) return false;
        const EngineView& v = f.m.ev;
        const int id = item(v, p.x, p.y);
        if (id == None || (id == Pad && pad_pointer_ != -1)) return false;
        const XyTargetView* target = target_ >= 0 ? &v.xy_target[axis_][target_] : nullptr;
        touch_[p.id] = {id, v.xy_slot, axis_, target_, target ? target->track : -1, target ? target->param : -1};
        if (id == Pad) { pad_pointer_ = p.id; drag(f, p); }
        if (id == Endpoint) drag(f, p);
        return true;
    }
    void drag(Frame& f, Pointer& p) override {
        const Touch& touch = touch_[p.id];
        const EngineView& v = f.m.ev;
        if (touch.id == Endpoint && same_target(v, touch)) {
            const Rect r = endpoint();
            const float u = std::clamp((p.x - r.x) / r.w, 0.f, 1.f);
            const float value = v.xy_target[touch.axis][touch.target].mode ? 2.f * u - 1.f : u;
            f.act.cmd(Cmd::XyLayout, touch.axis, touch.target, 5, 0, touch.slot, value);
        }
        if (touch.id != Pad || p.id != pad_pointer_ || f.m.sv.peek != Mode::XyFx) return;
        const Rect r = field();
        const float x = std::clamp((p.x - r.x) / r.w, 0.f, 1.f), y = std::clamp(1.f - (p.y - r.y) / r.h, 0.f, 1.f);
        f.act.cmd(Cmd::XyFx, 0, 0, 0, 1, int(y * 1000), x);
    }
    void release(Frame& f, Pointer& p) override {
        const Touch touch = touch_[p.id];
        touch_[p.id] = {};
        if (touch.id == Pad && p.id == pad_pointer_) {
            pad_pointer_ = -1;
            f.act.cmd(Cmd::XyFx);
            return;
        }
        const EngineView& v = f.m.ev;
        const int id = touch.id;
        if (f.m.sv.peek != Mode::XyFx || p.moved || p.long_fired || item(v, p.x, p.y) != id ||
            touch.slot != v.xy_slot || id == None || id == Endpoint) return;
        if (id == Options) { editor_ = !editor_; target_ = -1; }
        else if (id >= Slot0 && id < LearnX) {
            target_ = -1;
            f.act.cmd(Cmd::XyLayout, 0, 0, 0, id - Slot0);
        } else if (id == LearnX || id == LearnY) {
            const int axis = id == LearnX ? 1 : 2;
            axis_ = axis - 1;
            target_ = -1;
            f.act.cmd(Cmd::XyLayout, 0, 0, 1, v.xy_learning == axis ? 0 : axis);
        } else if (id == Release) {
            if (v.xy_learning) f.act.cmd(Cmd::XyLayout, 0, 0, 1, 3);
            else f.act.cmd(Cmd::XyLayout, 0, 0, 2, v.xy_release ? 0 : 1);
        } else if (id == AxisX || id == AxisY) { axis_ = id - AxisX; target_ = -1; }
        else if (id >= Target0 && id < Endpoint && touch.axis == axis_) { target_ = id - Target0; }
        else if (same_target(v, touch)) {
            const int param = id == Curve ? 3 : id == Range ? 4 : 6;
            f.act.cmd(Cmd::XyLayout, touch.axis, touch.target, param, 0, touch.slot);
            if (id == Remove) target_ = -1;
        }
        f.keep_alive();
    }

private:
    struct Touch { int id = None, slot = 0, axis = 0, target = -1, track = -1, param = -1; };
    bool same_target(const EngineView& v, const Touch& touch) const {
        if (!editor_ || !custom(v) || touch.slot != v.xy_slot || v.xy_learning || touch.target < 0 ||
            touch.axis != axis_ || touch.target != target_) return false;
        const XyTargetView& target = v.xy_target[touch.axis][touch.target];
        return target.on && target.track == touch.track && target.param == touch.param;
    }
    PerPointer<Touch> touch_;
    bool editor_ = false;
    int axis_ = 0, target_ = -1, slot_seen_ = -1, learning_seen_ = 0, pad_pointer_ = -1;
    static constexpr int kTrail = 24;
    struct Pt { float x = -1, y = -1; } trail_[kTrail];
    int head_ = 0;
};

// ------------------------------------------------------------------------------------ perform pills

// FILL, beat repeat and REC as raised tiles. On, a tile lights in its colour; only REC is red.
class PerfPills : public Widget {
public:
    bool hittable() const override { return true; }
    Rect pill(int i) const { return panel_look() ? rect.col(i, 5, 0) : rect.col(i, 5, 8); }

    // ---- the panel: five ruled cells on the 80 px module. Held = the reversed cell; REC carries
    // the record lamp (hollow, filled while recording).
    void draw_panel(Frame& f) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const float U = pn::U();
        const char* labels[5] = {"FILL", "1/8", "1/16", "1/32", "REC"};
        const bool on[5] = {m.ev.fill != 0, m.ev.repeat == 8, m.ev.repeat == 16, m.ev.repeat == 32, m.ev.recording != 0};
        for (int i = 0; i < 5; ++i) {
            const Rect r = pill(i);
            if (i) g.vrule(r.x, r.y, r.h);
            if (i == 4) {
                const bool rec = on[4] && m.ev.count_in_left == 0;
                g.rec_lamp(r.cx(), r.y + 3 * U + 4, rec);
                g.text_cap(r.cx(), r.y + 50, kSansBold, T.fs16, NVG_ALIGN_CENTER, on[4] ? pn::ink() : pn::ink2(), labels[i]);
                continue;
            }
            if (on[i]) g.reversed(r.x + 1, r.y + 1, r.w - 1, r.h - 1);
            const NVGcolor lc = Gfx::rev_ink(pn::ink2(), on[i] ? 1.f : 0.f);
            if (i > 0 && on[i]) g.legend(r.cx(), r.y + 2 * U, "REPEAT", hex(T.ink), NVG_ALIGN_CENTER);
            g.text_cap(r.cx(), pn::cap_mid(r.y, r.h, T.fs20), i ? kSansSemi : kSansBold, T.fs20, NVG_ALIGN_CENTER, lc, labels[i]);
        }
    }

    void draw(Frame& f) override {
        if (panel_look()) { draw_panel(f); return; }
        Gfx& g = f.g;
        const Model& m = f.m;
        struct P { const char* l; bool on; Col c; } ps[5] = {
            {"FILL", m.ev.fill != 0, T.fill},
            {"1/8", m.ev.repeat == 8, T.cyan},
            {"1/16", m.ev.repeat == 16, T.cyan},
            {"1/32", m.ev.repeat == 32, T.cyan},
            {"REC", m.ev.recording != 0, T.rec},
        };
        const float beat_s = 60.f / std::max(20.f, m.ev.bpm);
        const float pulse = m.ev.playing ? decay(m.beat_phase() * beat_s, T.pulse_beat) : 0.5f;
        for (int i = 0; i < 5; ++i) {
            const Rect r = pill(i);
            const bool rec = i == 4, rep = i >= 1 && i <= 3;
            const NVGcolor c = hex(ps[i].c);
            float tx = r.cx();
            if (ps[i].on) {
                g.glow_rect(r.x, r.y, r.w, r.h, T.r12, T.glow16, scale_alpha(c, rec ? 0.35f + 0.3f * pulse : 0.45f));
                g.lit(r.x, r.y, r.w, r.h, T.r12, c, 1.f);
            } else {
                g.slab(r.x, r.y, r.w, r.h, T.r12);
                if (rec) {
                    g.rrect(r.x, r.y, r.w, r.h, T.r12, hex(T.rec, 0.05f));
                    g.rrect_stroke(r.x + .5f, r.y + .5f, r.w - 1, r.h - 1, T.r12, T.sw1, hex(T.rec, 0.28f));
                }
            }
            if (rec) {
                // The record dot: red with light when armed, white on the red tile while recording.
                const float dw = 9 + 8 + g.measure(kSansBold, T.fs13, "REC") * (1.f + T.track_label * 0.6f);
                const float dx = r.cx() - dw * .5f + 4.5f;
                const NVGcolor dc = ps[i].on ? hex(T.light) : c;
                g.glow_circle(dx, r.cy(), 4.5f, T.glow6, scale_alpha(dc, 0.7f));
                g.circle(dx, r.cy(), 4.5f, dc);
                tx = dx + 12;
            }
            const NVGcolor lc = ps[i].on ? (rec ? hex(T.light) : hex(T.ink)) : rec ? brighten(c, 0.3f) : hex(T.text2);
            const int al = (rec ? NVG_ALIGN_LEFT : NVG_ALIGN_CENTER) | NVG_ALIGN_MIDDLE;
            if (rep && ps[i].on) {
                g.label(r.cx(), r.y + 14, T.fs10, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, hex(T.ink, 0.6f), "REPEAT");
                g.text(r.cx(), r.cy() + 7, kMonoBold, T.fs15, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, lc, ps[i].l);
            } else if (rep) {
                g.text(tx, r.cy() + 1, kMonoBold, T.fs15, al, lc, ps[i].l);
            } else {
                g.label(tx, r.cy() + 1, T.fs13, al, lc, ps[i].l);
            }
        }
    }
    // Momentary, like the launch buttons: FILL and beat repeat hold while touched.
    // REC is the panel's REC button (press and release through the control map).
    bool press(Frame& f, Pointer& p) override {
        for (int i = 0; i < 5; ++i)
            if (pill(i).contains(p.x, p.y)) {
                held_[p.id] = i;
                if (i == 0) f.act.cmd(Cmd::Fill, 0, 0, 0, 1);
                else if (i == 4) f.act.control(Control::Rec, EventKind::Press, 127);
                else f.act.cmd(Cmd::BeatRepeat, 0, 0, 0, i == 1 ? 8 : i == 2 ? 16 : 32);
                return true;
            }
        return false;
    }
    void release(Frame& f, Pointer& p) override {
        const int i = held_[p.id];
        if (i == 0) f.act.cmd(Cmd::Fill, 0, 0, 0, 0);
        else if (i == 4) f.act.control(Control::Rec, EventKind::Release);
        else if (i > 0) f.act.cmd(Cmd::BeatRepeat, 0, 0, 0, 0);
        held_[p.id] = -1;
    }

private:
    PerPointer<int> held_{-1};
};

// ------------------------------------------------------------------------------------ other banks

// Every track bank as a thin strip: eight cells per bank that light on each trig, hollow when muted,
// a bright cap when soloed, amber outline while a quantized mute or solo waits. The bank on the lanes
// is raised; tap another bank to bring it to the lanes and the track rows (the panel's arrows); "+"
// adds a bank of eight tracks.
class BankOverview : public Widget {
public:
    bool hittable() const override { return true; }
    int banks(const Model& m) const { return std::max(1, (int(m.ev.track_count) + 7) / 8); }
    float box_w(const Model& m) const {
        if (panel_look()) return std::min(T.pp_bank_w, (region(m) - 16 * pn::U()) / float(banks(m)));
        return std::min(174.f, (rect.w - kPlusW - 12) / float(banks(m)));
    }
    Rect box(const Model& m, int b) const {
        if (panel_look()) return {rect.x + 2 * pn::U() + box_w(m) * float(b), rect.y, box_w(m), rect.h};
        return {rect.x + box_w(m) * float(b), rect.y, box_w(m) - 10, rect.h};
    }
    Rect plus(const Model& m) const {
        if (panel_look()) return {rect.x + 2 * pn::U() + box_w(m) * float(banks(m)), rect.y, 10 * pn::U(), rect.h};
        return {rect.x + box_w(m) * float(banks(m)), rect.y, kPlusW, rect.h};
    }
    // The panel: the row's width the banks may use; ARP takes the rest up to 16 tracks.
    float region(const Model& m) const { return m.ev.track_count <= 16 ? T.pp_arp_x - rect.x : rect.w; }

    // ---- the panel: per bank its number (a reversed cell for the bank on the lanes, ruled for
    // the others) and eight swatches in the tracks' ID colours: ink on a trig, ink4 when muted,
    // dim when silenced by a solo, an ink cap when soloed, an amber frame while a mute or solo
    // waits. "+ BANK" a ruled cell.
    void draw_panel(Frame& f) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const float U = pn::U(), cy = rect.y + 4 * U, ch = 5 * U;
        const int nb = banks(m);
        const bool any_solo = m.any_solo();
        char editing[80];
        const bool off_bank = editing_bank_text(m.ev, m.sv, editing, sizeof editing);
        g.legend(rect.x + 2 * U, rect.y + U + 2, off_bank ? editing : "PAD BANK", off_bank ? pn::amber() : pn::ink3());
        for (int b = 0; b < nb; ++b) {
            const Rect r = box(m, b);
            const bool cur = b == m.sv.track_bank;
            if (cur) g.reversed(r.x, cy, 4 * U, ch);
            else g.frame(r.x, cy, 4 * U, ch, T.rule_w, hex(T.rule));
            char num[4];
            std::snprintf(num, sizeof num, "%d", b + 1);
            g.text_cap(r.x + 2 * U, pn::cap_mid(cy, ch, T.fs18), kSansBold, T.fs18, NVG_ALIGN_CENTER,
                       cur ? hex(T.ink) : pn::ink3(), num);
            const float sx = r.x + 4 * U + 10, pitch = std::min(12.f, (r.w - 4 * U - 10 - 2 * U) / 8.f);
            const float sw = std::max(2.f, pitch - 4);
            for (int i = 0; i < 8; ++i) {
                const int t = b * 8 + i;
                if (t >= m.ev.track_count) break;
                const TrackView& tv = m.ev.tracks[t];
                const float x = Gfx::snap(sx + float(i) * pitch);
                const NVGcolor tc = track_col(tv.colour);
                const bool quiet = tv.mute || (any_solo && !tv.solo);
                const float fl = quiet ? 0.f : decay(m.trig_age(t), T.pulse_bank);
                if (fl > 0.02f) f.keep_alive();
                NVGcolor c = tv.mute ? pn::ink4() : scale_alpha(tc, quiet ? 0.3f : cur ? 1.f : 0.45f);
                if (fl > 0.02f) c = mix(c, pn::ink(), fl);
                g.rect(x, cy, sw, ch, c);
                if (tv.solo) g.rect(x, cy - 4, sw, T.rule_heavy, pn::ink());
                if ((m.ev.pending_mute | m.ev.pending_solo) >> t & 1u) g.frame(x - 2, cy - 2, sw + 4, ch + 4, T.rule_w, pn::amber());
            }
        }
        if (m.ev.track_count + kBankTracks <= kMaxTracks) {
            const Rect p = plus(m);
            const bool wait = pending_ >= 0;
            if (wait) g.pending(p.x, cy, p.w, ch);
            else g.frame(p.x, cy, p.w, ch, T.rule_w, hex(T.rule));
            g.text_cap(p.cx(), pn::cap_mid(cy, ch, T.fs15), kSansSemi, T.fs15, NVG_ALIGN_CENTER, wait ? pn::amber() : pn::ink3(), "+ BANK");
        }
    }

    void update(Frame& f) override {
        const Model& m = f.m;
        cur_.set(float(m.sv.track_bank));
        if (cur_.step(f.dt)) f.keep_alive();
        // "+" pressed: once the engine reports the new bank, walk the panel to it.
        if (pending_ >= 0 && banks(m) > pending_) {
            for (int i = int(m.sv.track_bank); i < pending_; ++i) f.act.button(bank_next(m));
            pending_ = -1;
        }
    }
    static Control bank_next(const Model& m) { return m.sv.peek == Mode::Matrix ? Control::Down : Control::Right; }
    static Control bank_prev(const Model& m) { return m.sv.peek == Mode::Matrix ? Control::Up : Control::Left; }

    void draw(Frame& f) override {
        if (panel_look()) { draw_panel(f); return; }
        Gfx& g = f.g;
        const Model& m = f.m;
        const int nb = banks(m);
        const bool any_solo = m.any_solo();
        const float beat_s = 60.f / std::max(20.f, m.ev.bpm);
        const float pulse = m.ev.playing ? decay(m.beat_phase() * beat_s, T.pulse_lane) : 0.6f;
        // Other banks sit flat on the ground; the one on the lanes is a raised slab sliding between.
        for (int b = 0; b < nb; ++b) {
            const Rect r = box(m, b);
            g.rrect(r.x, r.y, r.w, r.h, T.r10, hex(T.slab_lo, 0.8f));
        }
        const Rect c0 = box(m, 0);
        const float fx = c0.x + box_w(m) * cur_.x;
        g.slab(fx, rect.y, c0.w, rect.h, T.r10, 0.8f);
        g.rrect_stroke(fx + .5f, rect.y + .5f, c0.w - 1, rect.h - 1, T.r10, T.sw1, hex(T.light, 0.14f));
        for (int b = 0; b < nb; ++b) {
            const Rect r = box(m, b);
            const bool cur = b == m.sv.track_bank;
            int mutes = 0, solos = 0;
            g.textf(r.x + 12, r.cy() + .5f, kMonoBold, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(cur ? T.light : T.text3),
                    "%d", b + 1);
            const float cx = r.x + 30, cw = std::min(12.f, (r.w - 38 - 30) / 8.f - 4);
            for (int i = 0; i < 8; ++i) {
                const int t = b * 8 + i;
                if (t >= m.ev.track_count) break;
                const TrackView& tv = m.ev.tracks[t];
                mutes += tv.mute;
                solos += tv.solo;
                const float x = cx + float(i) * (cw + 4), y = r.y + 9, h = r.h - 18;
                const NVGcolor tc = track_col(tv.colour);
                const bool quiet = tv.mute || (any_solo && !tv.solo);
                const float fl = quiet ? 0.f : decay(m.trig_age(t), T.pulse_bank);
                if (fl > 0.02f) f.keep_alive();
                if (tv.mute) g.rrect_stroke(x + .75f, y + .75f, cw - 1.5f, h - 1.5f, T.r3, T.sw1_5, scale_alpha(tc, 0.45f));
                else g.rrect(x, y, cw, h, T.r3, mix(scale_alpha(tc, quiet ? 0.2f : cur ? 0.85f : 0.4f), brighten(tc, 0.5f), fl));
                if (fl > 0.2f) g.glow_rect(x, y, cw, h, T.r3, T.glow6, scale_alpha(tc, 0.7f * fl));
                if (tv.solo) g.rect(x, y - 5, cw, 2, hex(T.control));
                if ((m.ev.pending_mute | m.ev.pending_solo) >> t & 1u) {
                    g.rrect_stroke(x - 2, y - 2, cw + 4, h + 4, T.r3, T.sw1_5, hex(kQueue, 0.4f + 0.6f * pulse));
                    f.keep_alive();
                }
            }
            // Mute / solo counts, so a bank with a muted track reads as such from a distance.
            char ms[16] = "";
            if (mutes && solos) std::snprintf(ms, sizeof ms, "M%d S%d", mutes, solos);
            else if (mutes) std::snprintf(ms, sizeof ms, "M%d", mutes);
            else if (solos) std::snprintf(ms, sizeof ms, "S%d", solos);
            if (ms[0])
                g.text(r.r() - 8, r.cy() + .5f, kMonoBold, T.fs11, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.control), ms);
        }
        if (m.ev.track_count + kBankTracks <= kMaxTracks) {
            const Rect p = plus(m);
            const bool wait = pending_ >= 0;
            g.rrect_stroke(p.x + .5f, p.y + .5f, p.w - 1, p.h - 1, T.r10, T.sw1, wait ? hex(kQueue) : hex(T.light, 0.08f));
            g.label(p.cx(), p.cy() + .5f, T.fs11, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, hex(wait ? kQueue : T.text3), "+ BANK");
        }
    }
    // 36 px drawn; the hit area takes the gaps above and below (48 px).
    bool hit_test(float x, float y) const override { return panel_look() ? rect.contains(x, y) : rect.inset(0, -6).contains(x, y); }
    bool press(Frame& f, Pointer& p) override {
        if (panel_look()) return rect.contains(p.x, p.y) && p.x < rect.x + region(f.m);
        return rect.inset(0, -6).contains(p.x, p.y);
    }
    void release(Frame& f, Pointer& p) override {
        if (p.moved) return;
        const Model& m = f.m;
        char editing[80];
        if (panel_look() && p.y < rect.y + 4 * pn::U() && editing_bank_text(m.ev, m.sv, editing, sizeof editing)) {
            const int d = int(m.ev.selected_track / 8) - int(m.sv.track_bank);
            for (int i = 0; i < std::abs(d); ++i) f.act.button(d > 0 ? bank_next(m) : bank_prev(m));
            return;
        }
        if (m.ev.track_count + kBankTracks <= kMaxTracks && plus(m).inset(-4, -6).contains(p.x, p.y)) {
            if (pending_ < 0) { f.act.cmd(Cmd::AddBank); pending_ = banks(m); }
            return;
        }
        for (int b = 0; b < banks(m); ++b) {
            if (!box(m, b).inset(-4, -6).contains(p.x, p.y)) continue;
            const int d = b - int(m.sv.track_bank);
            for (int i = 0; i < (d < 0 ? -d : d); ++i) f.act.button(d > 0 ? bank_next(m) : bank_prev(m));
        }
    }

private:
    static constexpr float kPlusW = 92;
    Spring cur_{0, T.sp_glide};
    int pending_ = -1;
};

// ------------------------------------------------------------------------------------ page

// ARP of the selected track, right of the bank overview: mode, rate, octaves, held notes on keys;
// the key the arp plays lights up. Hidden while the bank overview needs the room (3+ banks).
class ArpBar : public Widget {
public:
    void update(Frame& f) override {
        const Model& m = f.m;
        const bool on = m.arp_on(m.ev.selected_track) && m.ev.track_count <= 16;
        k_.set(on ? 1.f : 0.f);
        if (k_.step(f.dt)) f.keep_alive();
        if (m.ev.arp_last_note != last_ || m.ev.arp_index != idx_) { last_ = m.ev.arp_last_note; idx_ = m.ev.arp_index; t_ = f.now; }
        if (on && f.now - t_ < 0.3) f.keep_alive();
    }
    // ---- the panel: the ARP section of the bottom row (up to 16 tracks; more, and the pad banks
    // need the row): the selected track's legend, then mode, rate and octaves as readings, LATCH,
    // and the held notes on a printed two-octave keyboard (held keys in the track's ID colour, the
    // note the arp just played in ink). OFF when the track has no arp.
    void draw_panel(Frame& f) {
        const Model& m = f.m;
        if (m.ev.track_count > 16) return;
        Gfx& g = f.g;
        const float U = pn::U(), x0 = rect.x + 2 * U;
        const int st = m.ev.selected_track;
        const TrackView& tv = m.ev.tracks[st];
        char leg[32];
        std::snprintf(leg, sizeof leg, "ARP  \xC2\xB7  %s", tv.name);
        g.legend(x0, rect.y + U + 2, leg);
        const float vy = rect.y + 4 * U + 5;
        const float k = std::clamp(k_.x, 0.f, 1.f);
        if (k < 0.99f) g.text_cap(x0, vy, kSansSemi, T.fs24, NVG_ALIGN_LEFT, pn::ink4(1.f - k), "OFF");
        if (k < 0.01f) return;
        const EngineView& ev = m.ev;
        nvgSave(f.vg);
        nvgGlobalAlpha(f.vg, k);
        float x = x0;
        char oct[12];
        std::snprintf(oct, sizeof oct, "%d OCT", std::max(1, int(ev.arp_octaves)));
        for (const char* v : {arp_mode_name(ev.arp_mode), arp_rate_name(ev.arp_rate), (const char*)oct})
            x += g.text_cap(x, vy, kSansSemi, T.fs24, NVG_ALIGN_LEFT, pn::ink(), v) + 2 * U;
        if (ev.arp_latch) x += g.text_cap(x, vy + 3, kSansSemi, T.fs15, NVG_ALIGN_LEFT, pn::ink2(), "LATCH") + 2 * U;
        // The keyboard: 14 white keys of 10 px, right-aligned in the section.
        const float kw = 10, kh = 36, kx = std::max(x, rect.r() - 2 * U - 14 * kw), ky = rect.y + 4 * U;
        const NVGcolor tc = track_col(tv.colour);
        const float flash = decay(float(f.now - t_), T.pulse_arp);
        int lo = 127;
        for (int i = 0; i < ev.arp_held_count && i < 16; ++i) lo = std::min(lo, int(ev.arp_notes[i]));
        if (lo == 127) lo = 60;
        const int base = (lo / 12) * 12, last = flash > 0.01f ? int(ev.arp_last_note) : -1;
        auto held = [&](int n) {
            for (int i = 0; i < ev.arp_held_count && i < 16; ++i) if (ev.arp_notes[i] == n) return true;
            return false;
        };
        auto key_col = [&](int n, NVGcolor idle) {
            NVGcolor c = held(n) ? tc : idle;
            return n == last ? mix(c, pn::ink(), flash) : c;
        };
        static constexpr int kWhite[7] = {0, 2, 4, 5, 7, 9, 11};
        static constexpr int kBlack[5][2] = {{1, 1}, {3, 2}, {6, 4}, {8, 5}, {10, 6}};   // semitone, white key it follows
        // Held white keys filled, then the printed outline in one path (top, bottom, 15 dividers).
        for (int o = 0; o < 2; ++o)
            for (int i = 0; i < 7; ++i) {
                const int n = base + o * 12 + kWhite[i];
                const NVGcolor c = key_col(n, with_alpha(pn::ground(), 0.f));
                if (c.a > 0) g.rect(kx + float(o * 7 + i) * kw, ky, kw, kh, c);
            }
        NVGcontext* vg = f.vg;
        nvgBeginPath(vg);
        nvgRect(vg, kx, ky, 14 * kw + 1, T.rule_w);
        nvgRect(vg, kx, ky + kh - T.rule_w, 14 * kw + 1, T.rule_w);
        for (int i = 0; i <= 14; ++i) nvgRect(vg, kx + float(i) * kw, ky, T.rule_w, kh);
        nvgFillColor(vg, pn::ink3());
        nvgFill(vg);
        // Black keys: their ground plates and the idle keys in two paths, held or played ones each.
        for (int pass = 0; pass < 2; ++pass) {
            nvgBeginPath(vg);
            for (int o = 0; o < 2; ++o)
                for (const auto& bk : kBlack) {
                    const float bx = kx + float(o * 7 + bk[1]) * kw - 3;
                    if (pass == 0) nvgRect(vg, bx - 1, ky, 9, 23);
                    else if (key_col(base + o * 12 + bk[0], pn::ink2()).a > 0) nvgRect(vg, bx, ky, 7, 22);
                }
            nvgFillColor(vg, pass ? pn::ink2() : pn::ground());
            nvgFill(vg);
        }
        for (int o = 0; o < 2; ++o)
            for (const auto& bk : kBlack) {
                const int n = base + o * 12 + bk[0];
                if (held(n) || n == last) g.rect(kx + float(o * 7 + bk[1]) * kw - 3, ky, 7, 22, key_col(n, pn::ink2()));
            }
        nvgRestore(f.vg);
    }

    void draw(Frame& f) override {
        if (panel_look()) { draw_panel(f); return; }
        const float k = std::clamp(k_.x, 0.f, 1.f);
        if (k < 0.01f) return;
        const Model& m = f.m;
        nvgSave(f.vg);
        nvgGlobalAlpha(f.vg, k);
        nvgTranslate(f.vg, (1 - k) * 20, 0);
        const NVGcolor tc = track_col(m.ev.tracks[m.ev.selected_track].colour);
        f.g.slab(rect.x, rect.y, rect.w, rect.h, T.r10);
        draw_arp_row(f.g, rect.x + 8, rect.y, rect.h, m, tc, decay(float(f.now - t_), T.pulse_arp), 0.8f);
        nvgRestore(f.vg);
    }

private:
    Spring k_{0, T.sp_ui};
    uint8_t last_ = 255, idx_ = 255;
    double t_ = -10;
};

// The panel's hand on the selected lane (TRACK SELECT): crop marks at the row's corners that
// slide to the new row and are ink just after a select, then rest faint (motion.hand.*).
struct LaneHand {
    Spring y{0, T.sp_hand}, vis{0, T.sp_ui};
    double moved_t = -100;
    float last = -1;
    bool init = false;
    bool update(float target_y, bool visible, double now, float dt) {
        if (!init || (visible && vis.x < 0.02f)) {
            y.snap(target_y);
            last = target_y;
            init = true;
        } else if (visible && std::fabs(target_y - last) > 0.5f) {
            moved_t = now;
            last = target_y;
        }
        if (visible) y.set(target_y);
        vis.set(visible ? 1.f : 0.f);
        bool mv = vis.step(dt);
        mv |= y.step(dt);   // both springs step every frame
        return mv || now - moved_t < double(T.hand_tau) * 5;
    }
    void draw(Gfx& g, float w, float h, double now) const {
        const float v = std::clamp(vis.x, 0.f, 1.f);
        if (v < 0.01f) return;
        const float hot = decay(float(now - moved_t), T.hand_tau);
        const float a = v * (T.hand_rest + (1.f - T.hand_rest) * hot);
        g.hand(pn::U(), y.x + 2, w - 2 * pn::U(), h - 4, a, 0, T.hand_arm, hex(T.light));
    }
};

class Perform : public Widget {
public:
    Perform() {
        for (int i = 0; i < kBankTracks; ++i) {
            lanes_[i] = add<Lane>(i);
            lanes_[i]->del = &del_;
        }
        nownext_ = add<NowNext>();
        patterns_ = add<Patterns>();
        patterns_->del = &del_;
        scenes_ = add<Scenes>();
        xy_ = add<XyField>();
        pills_ = add<PerfPills>();
        banks_ = add<BankOverview>();
        arp_ = add<ArpBar>();
        live_ = make_live_row(*this);
        clips_ = make_clip_matrix(*this);
        clips_tab_ = make_clips_tab(*this);
    }
    void layout() override {
        if (panel_look()) { layout_panel(); return; }
        // Page 632 px: ruler, eight lanes, the bank overview; right column NOW / NEXT, patterns,
        // scenes (or the XY field), pills.
        const float top = rect.y + kRulerH;
        const float lanes_h = rect.h - kRulerH - kBanksH - 12;
        for (int i = 0; i < kBankTracks; ++i)
            lanes_[i]->rect = Rect{kLanesX, top, kLanesR - kLanesX, lanes_h}.row(i, 8, T.lane_gap);
        nownext_->rect = {kColX, rect.y + 16, kColW(), 196};
        patterns_->rect = {kColX, rect.y + 224, kColW(), 128};
        scenes_->rect = {kColX, rect.y + 368, kColW(), 176};
        xy_->rect = {kColX, rect.y + 228, kColW(), 316};
        pills_->rect = {kColX, rect.b() - 16 - 56, kColW(), 56};
        banks_->rect = {kLanesX, rect.b() - 12 - (kBanksH - 8), kLanesR - kLanesX, kBanksH - 8};
        arp_->rect = {kLanesR - 362, rect.b() - 12 - (kBanksH - 8), 362, kBanksH - 8};
        live_->visible = false;   // the live-state row is the panel's (graphite keeps its layout)
        clips_->visible = clips_tab_->visible = false;   // CL3 is the panel's too
    }
    // The panel (perform.html): the head row (legends, step ruler), eight 64 px rows and the bottom
    // row over [0, col_x); the right column NOW / NEXT, patterns, scenes (or the XY field over both)
    // and the perform buttons, divided by rules on the 8 px unit.
    void layout_panel() {
        const float cx = T.pp_col_x, cw = th::W - cx, foot = pn::foot_y();
        for (int i = 0; i < kBankTracks; ++i) lanes_[i]->rect = {0, pn::lanes_y() + float(i) * T.pp_lane_h, cx, T.pp_lane_h};
        nownext_->rect = {cx, rect.y, cw, T.pp_now_h};
        patterns_->rect = {cx, rect.y + T.pp_now_h, cw, T.pp_pat_h};
        scenes_->rect = {cx, rect.y + T.pp_now_h + T.pp_pat_h, cw, foot - rect.y - T.pp_now_h - T.pp_pat_h};
        xy_->rect = {cx, rect.y + T.pp_now_h, cw, foot - rect.y - T.pp_now_h};
        pills_->rect = {cx, foot, cw, T.pp_foot_h};
        banks_->rect = {0, foot, cx, T.pp_foot_h};
        arp_->rect = {T.pp_arp_x, foot, cx - T.pp_arp_x, T.pp_foot_h};
        // UI12: the live-state row between the lanes and the bottom row (live_row.cpp).
        live_->rect = {0, foot - T.pp_live_h, cx, T.pp_live_h};
        live_->visible = T.pp_live_h > 0;
        // CL3: the clip matrix takes the lanes' place while CLIP is the mode; its tab sits on the head row's right end.
        clips_->rect = {0, rect.y, cx, foot - T.pp_live_h - rect.y};
        clips_tab_->rect = {cx - T.touch_primary - 2 * pn::U(), rect.y, T.touch_primary, T.pp_head_h};
    }
    void update(Frame& f) override {
        const Model& m = f.m;
        // XYFX swaps the pattern grid and scenes for the XY field, crossfading.
        xyk_.set(m.sv.peek == Mode::XyFx ? 1.f : 0.f);
        if (xyk_.step(f.dt)) f.keep_alive();
        xy_->visible = xyk_.x > 0.01f;
        patterns_->visible = scenes_->visible = xyk_.x < 0.99f;
        // CL3: the clip matrix replaces the lanes in CLIP (LANES asks for them back until CLIP is left).
        if (m.sv.peek != Mode::Clip) clip_matrix_clear_lanes(clips_);
        clips_view_ = panel_look() && m.ev.version >= 59 && m.sv.peek == Mode::Clip && !clip_matrix_wants_lanes(clips_);
        clips_->visible = clips_view_;
        clips_tab_->visible = panel_look() && m.ev.version >= 59 && !clips_view_;
        for (int i = 0; i < kBankTracks; ++i) lanes_[i]->visible = !clips_view_;
        Widget::update(f);
        // The hand frame slides to the selected lane (TRACK SELECT); off this bank it fades.
        const int sel = int(m.ev.selected_track) - m.bank_first_track();
        const bool vis = !clips_view_ && sel >= 0 && sel < kBankTracks && m.ev.selected_track < m.ev.track_count;
        if (hand_.update(vis ? lanes_[sel]->rect : Rect{}, vis, f.now, f.dt)) f.keep_alive();
        if (panel_look()) {
            del_.observe(m.sv, f.now);
            if (phand_.update(vis ? lanes_[sel]->rect.y : 0.f, vis, f.now, f.dt)) f.keep_alive();
        }
    }
    // Lanes' static content lives in a layer; only lanes whose key changed are re-rendered.
    void prepare(Frame& f) override {
        bool dirty[kBankTracks];
        bool any = false;
        for (int i = 0; i < kBankTracks; ++i) {
            const uint64_t k = lanes_[i]->static_key(f.m);
            dirty[i] = k != lanes_[i]->cached_key || f.px_scale != layer_scale_;
            any |= dirty[i];
        }
        if (!any) return;
        NVGcontext* vg = f.vg;
        if (!layer_.begin(vg, panel_look() ? T.pp_col_x : kLanesR + 8, rect.h, f.px_scale)) return;
        if (layer_.resized()) for (bool& d : dirty) d = true;
        layer_scale_ = f.px_scale;
        for (int i = 0; i < kBankTracks; ++i) {
            if (!dirty[i]) continue;
            const Rect band = band_of(i);
            layer_.clear(band.x, band.y - rect.y, band.w, band.h);
            nvgSave(vg);
            nvgScissor(vg, band.x, band.y - rect.y, band.w, band.h);
            nvgTranslate(vg, 0, -rect.y);
            // The shadows that fall into this band: the lane above's and its own.
            if (i > 0) lanes_[i - 1]->draw_shadow(f.g);
            lanes_[i]->draw_shadow(f.g);
            lanes_[i]->draw_static(f);
            nvgRestore(vg);
            lanes_[i]->cached_key = lanes_[i]->static_key(f.m);
        }
        layer_.end();
    }
    // A lane's slice of the layer: up to half the gap to its neighbours, so glows fit.
    Rect band_of(int i) const {
        const Rect& r = lanes_[i]->rect;
        if (panel_look()) return r;   // the panel's rows abut and nothing spills
        return {0, r.y - 3, kLanesR + 8, r.h + 6};
    }

    // ---- the panel: the head row (TRACK, MUTE · SOLO, the step ruler as an engraved scale: a
    // tick per step, the beats longer with their numeral, the bars' numerals stronger), the rules
    // that divide the sections, registration crosses where they meet.
    void draw_panel(Frame& f) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const float U = pn::U(), cx = T.pp_col_x, foot = pn::foot_y(), ly = pn::lanes_y();
        const float hy = rect.y + U + 2;   // legends' cap top in the head row
        if (!clips_view_) {
        g.legend(2 * U, hy, "TRACK");
        g.legend(T.pp_ms_x, hy, "MUTE  \xC2\xB7  SOLO");
        const StepGrid sg = lanes_[0]->grid();
        for (int beat = 1; beat >= 0; --beat) {   // the ticks in two paths: beats, then the rest
            nvgBeginPath(vg);
            for (int s = 0; s < sg.n; ++s)
                if ((s % 4 == 0) == bool(beat))
                    nvgRect(vg, Gfx::snap(sg.cell_x(s) + std::floor(sg.cell_w() * .5f)), beat ? ly - 12 : ly - 8, T.rule_w,
                            beat ? U : U * .5f);
            nvgFillColor(vg, beat ? pn::ink3() : pn::ink4());
            nvgFill(vg);
        }
        for (int s = 0; s < sg.n; s += 4) {
            char n[16];
            std::snprintf(n, sizeof n, "%d", s + 1);
            g.text_cap(Gfx::snap(sg.cell_x(s) + std::floor(sg.cell_w() * .5f)), hy, kMono, T.fs11, NVG_ALIGN_CENTER,
                       s % 16 == 0 ? pn::ink2() : pn::ink3(), n);
        }
        g.hrule(0, ly - 1, cx);
        }
        g.vrule(cx, rect.y, rect.h);
        g.hrule(0, foot, th::W);
        g.hrule(cx, rect.y + T.pp_now_h, th::W - cx);
        const bool xy = xyk_.x > 0.5f;
        if (!xy) g.hrule(cx, rect.y + T.pp_now_h + T.pp_pat_h, th::W - cx);
        const bool arp_row = m.ev.track_count <= 16;
        if (arp_row) g.vrule(T.pp_arp_x, foot, T.pp_foot_h);
        if (clips_view_) {
            clips_->draw(f);
        } else {
            for (int i = 0; i < kBankTracks; ++i) {
                if (layer_.valid()) {
                    const Rect band = band_of(i);
                    layer_.draw_region(vg, band.x, band.y - rect.y, band.w, band.h, band.x, band.y);
                    lanes_[i]->draw_dynamic(f);
                } else {
                    lanes_[i]->draw(f);
                }
            }
            phand_.draw(g, cx, T.pp_lane_h, f.now);
            if (clips_tab_->visible) clips_tab_->draw(f);
        }
        if (live_->visible) live_->draw(f);
        nownext_->draw(f);
        pills_->draw(f);
        banks_->draw(f);
        arp_->draw(f);
        const float k = std::clamp(xyk_.x, 0.f, 1.f);
        if (k < 0.99f) {
            nvgSave(vg);
            nvgGlobalAlpha(vg, 1 - k);
            patterns_->alpha = 1 - k;
            patterns_->draw(f);
            scenes_->draw(f);
            nvgRestore(vg);
        }
        if (k > 0.01f) {
            nvgSave(vg);
            nvgGlobalAlpha(vg, k);
            xy_->draw(f);
            nvgRestore(vg);
        }
        // Registration crosses where the section rules meet.
        for (const float y : {rect.y, foot, rect.b()}) g.reg_cross(cx, y);
        g.reg_cross(cx, rect.y + T.pp_now_h);
        if (!xy) g.reg_cross(cx, rect.y + T.pp_now_h + T.pp_pat_h);
        if (arp_row) { g.reg_cross(T.pp_arp_x, foot); g.reg_cross(T.pp_arp_x, rect.b()); }
    }

    // Step ruler over the lanes: 1, 5, 9 ... over the first step of each group of four.
    void draw_ruler(Frame& f) {
        Gfx& g = f.g;
        const Lane& l = *lanes_[0];
        const StepGrid sg = l.grid();
        const float y = rect.y + kRulerH * .5f + 1;
        g.label(l.rect.x + 18, y, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.faint), "TRACK");
        for (int s = 0; s < sg.n; s += 4) {
            char n[16];
            std::snprintf(n, sizeof n, "%d", s + 1);
            g.text(sg.cell_x(s), y, kMonoBold, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE,
                   hex(s % 16 == 0 ? T.text3 : T.faint), n);
        }
    }

    void draw(Frame& f) override {
        if (panel_look()) { draw_panel(f); return; }
        NVGcontext* vg = f.vg;
        draw_ruler(f);
        for (int i = 0; i < kBankTracks; ++i) {
            if (layer_.valid()) {
                const Rect band = band_of(i);
                layer_.draw_region(vg, band.x, band.y - rect.y, band.w, band.h, band.x, band.y);
                lanes_[i]->draw_dynamic(f);
            } else {
                lanes_[i]->draw(f);
            }
        }
        hand_.draw(f.g, T.r12, f.now);
        nownext_->draw(f);
        pills_->draw(f);
        banks_->draw(f);
        arp_->draw(f);
        const float k = std::clamp(xyk_.x, 0.f, 1.f);
        if (k < 0.99f) {
            nvgSave(vg);
            nvgGlobalAlpha(vg, 1 - k);
            patterns_->alpha = 1 - k;
            patterns_->draw(f);
            scenes_->draw(f);
            nvgRestore(vg);
        }
        if (k > 0.01f) {
            nvgSave(vg);
            nvgGlobalAlpha(vg, k);
            xy_->draw(f);
            nvgRestore(vg);
        }
    }

private:
    Lane* lanes_[kBankTracks] = {};
    Patterns* patterns_;
    Widget *nownext_, *scenes_, *xy_, *pills_, *banks_, *arp_, *live_, *clips_, *clips_tab_;
    bool clips_view_ = false;
    Spring xyk_{0, T.sp_ui};
    HandFrame hand_;
    LaneHand phand_;
    DelArmClock del_;
    Layer layer_;
    float layer_scale_ = 0;
};

}  // namespace

Widget* make_perform(Widget& parent) { return parent.add<Perform>(); }

}  // namespace kern::ui
