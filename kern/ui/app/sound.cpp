// KERN UI: SOUND. The selected track's 32 parameters as four bank rows; the bank on the Q-Links is
// the tall row (the rows re-proportion with a spring when KNOBS changes the bank). Right: the filter
// response and the envelope drawn live from the parameters, and the output scope.
// The machine beside the track name is a button: a tap opens the browser sheet (preset_sheet.cpp,
// 14-machines.md §7: category tabs, the machines, their presets or samples) on the track, where a
// tap on a machine changes it at once (Cmd::SetMachine: the sound starts from that machine's
// defaults; UNDO brings the old one back; steps, locks and the track's name and colour stay). An
// engine without the browser (EngineView before v18) gets the machine tiles instead.
// A tap on the track's name opens the rename sheet (sheet.cpp, docs/concept/24-track-names.md): EDIT +
// track select on the panel brings this page up on that track, the name is one tap away.
// Every parameter cell takes a vertical drag (touch.hpp: up = more; on its Q-Link when its bank is
// on the knobs, else by command); a double tap resets it; a tap brings its bank to the Q-Links.
//
// The instrument panel (look.panel; spikes/ui-look-2/panel/README.md): the four banks are ruled
// sections of eight cells (legend name, value with its unit, engraved scale) on the left 880 px; the
// bank on the Q-Links has a reversed legend block and the tall row, like the strip below it. The
// track column on the right: ID numeral and name, the machine as a whole ruled 400 x 80 button, the
// filter response, the amp envelope and the output, drawn as ink lines over flat fields; a machine
// that has none of those draws what it has instead: MIDI its channel, port, program, bend and CC
// lanes, a sample machine (SAMPLER) its zone map over keys and velocity, the slices and the amp
// envelope, with a SAMPLES key to the browser's sample level; GRAIN the file's places (POSITION,
// SPRAY, SCAN), its grains, CLOUD and STREAM; FM4 its algorithm and the index envelope; WAVE MONO
// and WAVE POLY the table's scan and WARP (machine_views.hpp works them out). The fallback picker is a ruled table
// of the engine's machines (machines.hpp: its catalogue; 2 columns). FX / SENDS says where the
// sends go and where the master FX are set. D4 (saved.hpp): the saved value as a hollow box on the
// scale where the value differs, SAVED on the cell a restore sent back.
//
// The inserts (25 §6, FX5; EngineView v45): sections 5 INSERT 1 and 6 INSERT 2 under the four banks.
// Off the Q-Links an insert is its legend row only: the type, a small picture of it, MIX, BYP and
// FULL. KNOBS (or a tap on the row) brings it to the Q-Links: the four banks fold to their legend
// rows, the insert takes the page, its TYPE cell shows the type with a large picture, and a tap on
// TYPE opens the type sheet (fx_view.cpp). Its cells drag as its Q-Links turn.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "machines.hpp"
#include "ui/app/browser.hpp"
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/fx_view.hpp"
#include "ui/app/knobs.hpp"
#include "ui/app/machine_views.hpp"
#include "ui/app/preset_sheet.hpp"
#include "ui/app/presets.hpp"
#include "ui/app/saved.hpp"
#include "ui/app/theme.hpp"
#include "ui/app/touch.hpp"
#include "ui/kit/layer.hpp"

namespace kern::ui {
namespace {

const float& kLeftW = T.sound_left_w;

int find_param(const Model& m, const char* name) {
    for (int p = 0; p < kTrackParams; ++p) if (!std::strcmp(m.ev.params[p].name, name)) return p;
    return -1;
}
float pval(const Model& m, const char* name, float dflt) {
    const int p = find_param(m, name);
    return p >= 0 ? m.ev.params[p].value : dflt;
}
// A parameter's text as the engine formats it ("CC 74", "DIN+USB"); "" when the machine has none.
const char* ptext(const Model& m, const char* name) {
    const int p = find_param(m, name);
    return p >= 0 ? m.ev.params[p].text : "";
}
// What the track column draws right of the banks: the filter and envelope most machines have, a
// MIDI machine's setup (no sound: no filter, no envelope), a sample machine's zones.
// GRAIN (18 GR3), FM4 and the WAVE pair (19 FW2) draw their own: the file's places and the grains,
// the algorithm and the index envelope, the table's scan (machine_views.hpp works them out).
enum class Side : uint8_t { Plots, Midi, Samples, Grain, Fm4, Wave };
Side side_kind(int machine) {
    if ((machine_tags(machine) & kTagMidi) || (machine == int(MachineId::Midi) && !published_catalog())) return Side::Midi;
    if (machine == int(MachineId::Grain)) return Side::Grain;
    if (machine == int(MachineId::Fm4)) return Side::Fm4;
    if (machine == int(MachineId::Wave) || machine == int(MachineId::WavePoly)) return Side::Wave;
    if (mbrowse::takes_samples(machine)) return Side::Samples;
    return Side::Plots;
}

// A vertical engraved scale (the panel's tall bank row, where a cell is dragged like a fader): the
// baseline at x from `top` (1) down to `bot` (0), ticks to its right with fine-print numerals at the
// majors, the run from 0 (or the centre) up to the value, the needle across; the stored value (lock,
// scene) as a hollow triangle and scenes A / B as ticks with their letter on the left; the saved
// value (D4) as the hollow box on the baseline.
void vscale(Gfx& g, float x, float top, float bot, const Gfx::Scale& s, float saved, NVGcolor ground) {
    const float t = T.rule_w, x0 = Gfx::snap(x), y0 = Gfx::snap(top), y1 = Gfx::snap(bot), h = y1 - y0;
    const float U = T.grid_unit;
    auto ypos = [&](float v) { return Gfx::snap(y1 - h * std::clamp(v, 0.f, 1.f)); };
    NVGcontext* vg = g.vg;
    nvgBeginPath(vg);
    nvgRect(vg, x0, y0, t, h + t);
    for (int i = 0; i <= s.divs; ++i) {
        const float ty = Gfx::snap(y1 - h * float(i) / float(s.divs));
        nvgRect(vg, x0 + t, ty, i % s.major == 0 ? T.scale_major : T.scale_minor, t);
    }
    nvgFillColor(vg, s.dim);
    nvgFill(vg);
    static const char* kUni[3] = {"0", "50", "100"};
    static const char* kBi[3] = {"-", "0", "+"};
    for (int i = 0; i <= s.divs; i += s.major) {
        const int n = std::min(2, i / s.major);
        if (n == 1 && !s.bipolar) continue;   // 0 and 100; a bipolar scale marks its centre
        g.text(x0 + T.scale_needle + U * .5f, Gfx::snap(y1 - h * float(i) / float(s.divs)) + t * .5f, kMono, T.fs11,
               NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, s.dim, s.bipolar ? kBi[n] : kUni[n]);
    }
    const float sv[2] = {s.scene_a, s.scene_b};
    for (int i = 0; i < 2; ++i) {
        if (sv[i] < 0) continue;
        const float sy = ypos(sv[i]);
        // Left of the stored value's triangle, so the two never meet.
        const float sx = x0 - 2 - T.scale_base * 1.5f - 2;
        g.rect(sx - T.scale_major, sy, T.scale_major, t, s.dim);
        g.text(sx - T.scale_major - 2, sy + t * .5f, kMono, T.fs9, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, s.dim, i ? "B" : "A");
    }
    if (s.base >= 0) {
        const float by = y1 - h * std::clamp(s.base, 0.f, 1.f), b = T.scale_base, lx = x0 - 2;
        nvgBeginPath(vg);
        nvgMoveTo(vg, lx, by);
        nvgLineTo(vg, lx - b * 1.5f, by - b);
        nvgLineTo(vg, lx - b * 1.5f, by + b);
        nvgClosePath(vg);
        nvgStrokeWidth(vg, t);
        nvgStrokeColor(vg, s.ink);
        nvgStroke(vg);
    }
    const float org = s.bipolar ? .5f : 0.f, v = std::clamp(s.value, 0.f, 1.f);
    const float ra = ypos(std::max(org, v)), rb = ypos(std::min(org, v));
    const float run = T.scale_run, nw = T.scale_needle_w;
    const float ny = Gfx::snap(y1 - h * v - nw * .5f + .01f);
    nvgBeginPath(vg);
    nvgRect(vg, x0 - std::floor((run - t) * .5f), ra, run, std::max(t * 2, rb - ra));
    nvgRect(vg, x0 - std::ceil(run * .5f), ny, T.scale_needle + std::ceil(run * .5f) + t, nw);
    nvgFillColor(vg, s.ink);
    nvgFill(vg);
    if (saved >= 0) draw_saved_mark(g, x0 + t * .5f, ypos(saved) + t * .5f, s.ink, ground);
}

class Sound : public Widget {
public:
    static constexpr int kSections = 6;   // SOUND, FILTER / AMP, FX / SENDS, TRIG, INSERT 1, INSERT 2
    bool hittable() const override { return true; }
    int sections() const { return fx_ok_ ? kSections : 4; }
    // The insert (0, 1) on the Q-Links on this page, -1 none (FX5).
    static int active_insert(const Model& m) {
        if (!panel_look() || !fx_view_ok(m.ev)) return -1;
        return knob_target(m.sv) == KnobTarget::FxSlot && m.sv.fx_bank < 2 ? int(m.sv.fx_bank) : -1;
    }
    void layout() override {
        left_ = {16, rect.y + 12, kLeftW - 16, rect.h - 24};
        right_ = {kLeftW + 16, rect.y + 12, rect.w - kLeftW - 32, rect.h - 24};
    }
    void update(Frame& f) override {
        const int bank = f.m.sv.qlink_bank & 3;
        fx_ok_ = panel_look() && fx_view_ok(f.m.ev);
        const int ins = active_insert(f.m);
        // The panel: the bank on the Q-Links takes what the other three rows leave (row_h each).
        // With the inserts (FX5) their legend rows take room too; an insert on the Q-Links folds the
        // four banks to their legend rows and takes the page, the other insert one row.
        const float heads = float(sections()) * T.snd_head_h;
        const float tall = panel_look() ? std::max(1.f, (rect.h - heads - 3 * T.snd_row_h) / T.snd_row_h) : 2.1f;
        const float tall_ins = std::max(1.f, (rect.h - heads - T.snd_row_h) / T.snd_row_h);
        for (int b = 0; b < kSections; ++b) {
            float w = b < 4 ? (b == bank ? tall : 1.f) : 0.f;
            if (ins >= 0) w = b < 4 ? 0.f : b - 4 == ins ? tall_ins : 1.f;
            if (b >= 4 && !fx_ok_) w = 0.f;
            weight_[b].set(w);
            if (weight_[b].step(f.dt)) f.keep_alive();
        }
        for (int i = 0; i < 8; ++i) {
            focus_[i].set((f.m.sv.qlink_touched >> i & 1u) || f.m.sv.qlink_last_turn_s[i] < 0.4f ? 1.f : 0.f);
            if (focus_[i].step(f.dt)) f.keep_alive();
            touch_[i].set(f.m.sv.qlink_touched >> i & 1u ? 1.f : 0.f);
            if (touch_[i].step(f.dt)) f.keep_alive();
        }
        rx_.update(f.m, f.now);
        if (rx_.live(f.now)) f.keep_alive();
        // The preset row (EngineView v18): the panel's track column, under the machine button.
        preset_ok_ = panel_look() && psheet::has_view(f.m.ev);
        // The track row (SQ4, EngineView v23): SPEED and PLAY under the preset.
        track_ok_ = panel_look() && f.m.ev.version >= 23;
        // The browser (v18, 14 §7) changes machines; without it the tiles do.
        browser_ok_ = psheet::has_view(f.m.ev);
        if (browser_ok_) picker_ = false;
        side_ = panel_look() ? side_kind(f.m.ev.tracks[f.m.ev.selected_track].machine) : Side::Plots;
    }
    Rect row_rect(int b) const {
        if (panel_look()) return section(b);
        float total = 0;
        for (auto& w : weight_) total += w.x;
        const float avail = left_.h - 3 * 8;
        float y = left_.y;
        for (int i = 0; i < b; ++i) y += avail * weight_[i].x / total + 8;
        return {left_.x, y, left_.w, avail * weight_[b].x / total};
    }

    void draw(Frame& f) override {
        if (panel_look()) { draw_panel(f); return; }
        Gfx& g = f.g;
        const Model& m = f.m;
        const int sel = m.ev.selected_track;
        const TrackView& tv = m.ev.tracks[sel];
        const NVGcolor tc = track_col(tv.colour);
        const int bank = m.sv.qlink_bank & 3;
        const KnobTarget kt = knob_target(m.sv);
        const bool knobs_here = kt == KnobTarget::TrackParams || kt == KnobTarget::StepLocks || kt == KnobTarget::SceneEdit;

        for (int b = 0; b < 4; ++b) {
            const Rect r = row_rect(b);
            const bool active = b == bank && knobs_here;
            g.rrect(r.x, r.y, r.w, r.h, T.r10, active ? mix(hex(T.surface_hi), tc, 0.06f) : hex(T.surface));
            if (active) g.rrect_stroke(r.x, r.y, r.w, r.h, T.r10, T.sw1, scale_alpha(tc, 0.4f));
            g.textf(r.x + 14, r.y + 15, kSansBold, T.fs12, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(active ? T.text : T.text3),
                    "%d  %s", b + 1, bank_name(b));
            if (active)
                g.text(r.r() - 14, r.y + 15, kSansBold, T.fs12, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, scale_alpha(tc, 1), "ON Q-LINKS");
            else if (knobs_here)   // the way to put this bank (FX / SENDS ...) on the Q-Links
                g.text(r.r() - 14, r.y + 15, kSansBold, T.fs12, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.text3), "TAP FOR Q-LINKS");
            const float th_ = r.h - 28;
            for (int k = 0; k < 8; ++k) {
                const Rect c = Rect{r.x + 8, r.y + 26, r.w - 16, th_}.col(k, 8, 6);
                const int p = b * 8 + k;
                const ParamView& pv = m.ev.params[p];
                const bool hand = drags_.holds(param_drag(m, p));   // a finger on it: the hand
                const float fo = std::max(active ? focus_[k].x : 0.f, hand ? 1.f : 0.f);
                if (fo > 0.01f) {
                    g.glow_rect(c.x, c.y, c.w, c.h - 2, T.r8, T.glow12, scale_alpha(tc, 0.3f * fo));
                    g.rrect(c.x, c.y, c.w, c.h - 2, T.r8, mix(hex(T.surface_hi), hex(T.row_hi), fo));
                }
                if (hand) g.rrect_stroke(c.x + .5f, c.y + .5f, c.w - 1, c.h - 3, T.r8, T.sw1_5, hex(T.light, T.touch_ring));
                RingStyle rs;
                rs.value = pv.value; rs.base = pv.base; rs.bipolar = pv.bipolar; rs.locked = pv.locked_here;
                if (m.ev.detail_flags & kDetailScenes) { rs.scene_a = m.ev.scene_value[0][p]; rs.scene_b = m.ev.scene_value[1][p]; }
                rs.colour = active ? tc : scale_alpha(tc, 0.75f);
                rs.emphasis = fo;
                const bool big = th_ > 76;
                if (big) {
                    // Name on top, value at the bottom, the ring as large as the space between.
                    const float top = c.y + 24, bot = c.b() - 30;
                    const float rad = std::clamp(std::min((bot - top) * .5f - 6, c.w * .5f - 12), 12.f, 40.f);
                    g.text_fit(c.cx(), c.y + 10, c.w - 8, kSansBold, T.fs14, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
                               hex(active ? T.text2 : T.text3), pv.name);
                    draw_ring(g, c.cx(), (top + bot) * .5f + 2, rad * (1.f + 0.08f * fo), rad > 26 ? T.sw6 : T.sw4, rs);
                    g.text_fit(c.cx(), c.b() - 14, c.w - 8, kMonoBold, rad > 26 ? 18 : 15, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE,
                               hex(T.text), pv.text);
                } else {
                    const float rad = std::clamp(th_ * .5f - 6, 8.f, 16.f);
                    draw_ring(g, c.x + rad + 6, c.cy(), rad, T.sw3_5, rs);
                    g.text_fit(c.x + 2 * rad + 14, c.cy() - 9, c.w - 2 * rad - 16, kSansBold, T.fs12,
                               NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), pv.name);
                    g.text_fit(c.x + 2 * rad + 14, c.cy() + 9, c.w - 2 * rad - 16, kMonoBold, T.fs13,
                               NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text2), pv.text);
                }
            }
        }
        draw_right(f, tc, tv);
    }

    void draw_right(Frame& f, NVGcolor tc, const TrackView& tv) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const Rect r = right_;
        const Rect mc = chip_rect();
        g.rrect(r.x, mc.cy() - 20, 8, 40, T.r4, tc);
        g.text_fit(r.x + 22, mc.cy(), mc.x - r.x - 34, kSansBold, T.fs26, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text), tv.name);
        // The machine: a raised button beside the name (a key to press, not a caption): MACHINE over
        // the machine's name, a chevron; open, it is lit in the track's colour and says CLOSE.
        g.slab(mc.x, mc.y, mc.w, mc.h, T.r10, chip_down_ ? 1.f : 0.f);
        if (picker_) {
            g.rrect(mc.x, mc.y, mc.w, mc.h, T.r10, scale_alpha(tc, 0.18f));
            g.rrect_stroke(mc.x + .5f, mc.y + .5f, mc.w - 1, mc.h - 1, T.r10, T.sw1_5, tc);
        }
        if (chip_down_) g.rrect_stroke(mc.x + .5f, mc.y + .5f, mc.w - 1, mc.h - 1, T.r10, T.sw1_5, hex(T.light, T.touch_ring));
        g.label(mc.x + 16, mc.y + 15, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "MACHINE");
        g.text_fit(mc.x + 16, mc.y + 34, mc.w - 100, kSansBold, T.fs18, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text),
                   machine_label(tv.machine));
        g.label(mc.r() - 34, mc.cy(), T.fs11, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, picker_ ? tc : hex(T.text2),
                picker_ ? "CLOSE" : "CHANGE");
        // Chevron: down (opens the tiles), up while they are open.
        {
            NVGcontext* cv = f.vg;
            const float cx = mc.r() - 20, cy = mc.cy(), d = picker_ ? -1.f : 1.f;
            nvgBeginPath(cv);
            nvgMoveTo(cv, cx - 5, cy - 2.5f * d);
            nvgLineTo(cv, cx, cy + 2.5f * d);
            nvgLineTo(cv, cx + 5, cy - 2.5f * d);
            nvgStrokeColor(cv, picker_ ? tc : hex(T.text2));
            nvgStrokeWidth(cv, T.sw2);
            nvgLineCap(cv, NVG_ROUND);
            nvgLineJoin(cv, NVG_ROUND);
            nvgStroke(cv);
        }

        // Filter response.
        const Rect fr{r.x, r.y + 64, r.w, 190};
        g.rrect(fr.x, fr.y, fr.w, fr.h, T.r10, hex(T.surface));
        const float cut = pval(m, "CUTOFF", 0.6f), res = pval(m, "RESO", 0.2f), type = pval(m, "TYPE", 0.f);
        const int ft = std::min(2, int(type * 3.f));
        static const char* tn[3] = {"LOW PASS 24", "BAND PASS 12", "HIGH PASS 24"};
        g.text(fr.x + 14, fr.y + 18, kSansBold, T.fs12, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "FILTER");
        g.text(fr.r() - 14, fr.y + 18, kSansBold, T.fs12, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.text2), tn[ft]);
        const Rect plot{fr.x + 12, fr.y + 34, fr.w - 24, fr.h - 46};
        for (int i = 1; i < 4; ++i) g.rect(plot.x + plot.w * float(i) / 4, plot.y, 1, plot.h, hex(T.plot_grid));
        const float zero_db_y = plot.y + plot.h * (18.f / 54.f);
        g.rect(plot.x, zero_db_y, plot.w, 1, hex(T.plot_zero));
        const float fc = 20.f * std::pow(1000.f, cut), q = 0.6f + res * 9.f;
        constexpr int N = 96;
        float ys[N];
        for (int i = 0; i < N; ++i) {
            const float fx = 20.f * std::pow(1000.f, float(i) / float(N - 1));
            const float w = fx / fc;
            const float den = std::sqrt((1 - w * w) * (1 - w * w) + (w / q) * (w / q));
            float mag = ft == 0 ? 1.f / den : ft == 1 ? (w / q) / den : (w * w) / den;
            if (ft != 1) mag *= mag;   // 24 dB: two stages
            const float db = std::clamp(20.f * std::log10(std::max(mag, 1e-5f)), -36.f, 18.f);
            ys[i] = plot.y + plot.h * (18.f - db) / 54.f;
        }
        nvgBeginPath(vg);
        nvgMoveTo(vg, plot.x, plot.b());
        for (int i = 0; i < N; ++i) nvgLineTo(vg, plot.x + plot.w * float(i) / float(N - 1), ys[i]);
        nvgLineTo(vg, plot.r(), plot.b());
        nvgClosePath(vg);
        nvgFillPaint(vg, nvgLinearGradient(vg, 0, plot.y, 0, plot.b(), scale_alpha(tc, 0.45f), scale_alpha(tc, 0.02f)));
        nvgFill(vg);
        nvgBeginPath(vg);
        for (int i = 0; i < N; ++i) {
            const float x = plot.x + plot.w * float(i) / float(N - 1);
            if (i == 0) nvgMoveTo(vg, x, ys[i]); else nvgLineTo(vg, x, ys[i]);
        }
        nvgStrokeColor(vg, brighten(tc, 0.2f));
        nvgStrokeWidth(vg, T.sw2_5);
        nvgLineJoin(vg, NVG_ROUND);
        nvgStroke(vg);
        const float cx = plot.x + plot.w * cut;
        g.rect(cx, plot.y, 1, plot.h, hex(T.light, 0.25f));

        // Envelope.
        const Rect er{r.x, fr.b() + 12, r.w, 150};
        g.rrect(er.x, er.y, er.w, er.h, T.r10, hex(T.surface));
        g.text(er.x + 14, er.y + 18, kSansBold, T.fs12, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "AMP ENVELOPE");
        const float a = pval(m, "ATTACK", 0.05f), d = pval(m, "DECAY", 0.3f), s = pval(m, "SUSTAIN", 0.6f),
                    rl = pval(m, "RELEASE", 0.3f);
        const Rect ep{er.x + 14, er.y + 34, er.w - 28, er.h - 46};
        const float wa = 0.05f + a * 0.9f, wd = 0.1f + d * 0.9f, ws = 0.45f, wr = 0.1f + rl * 0.9f;
        const float tot = wa + wd + ws + wr;
        const float x1 = ep.x + ep.w * wa / tot, x2 = x1 + ep.w * wd / tot, x3 = x2 + ep.w * ws / tot;
        const float sy = ep.b() - ep.h * s;
        nvgBeginPath(vg);
        nvgMoveTo(vg, ep.x, ep.b());
        nvgLineTo(vg, x1, ep.y);
        nvgBezierTo(vg, x1 + (x2 - x1) * 0.3f, sy - (sy - ep.y) * 0.1f, x1 + (x2 - x1) * 0.5f, sy, x2, sy);
        nvgLineTo(vg, x3, sy);
        nvgBezierTo(vg, x3 + (ep.r() - x3) * 0.3f, ep.b() - (ep.b() - sy) * 0.1f, x3 + (ep.r() - x3) * 0.5f, ep.b(), ep.r(), ep.b());
        nvgClosePath(vg);
        nvgFillPaint(vg, nvgLinearGradient(vg, 0, ep.y, 0, ep.b(), scale_alpha(tc, 0.35f), scale_alpha(tc, 0.02f)));
        nvgFill(vg);
        nvgStrokeColor(vg, brighten(tc, 0.2f));
        nvgStrokeWidth(vg, T.sw2_5);
        nvgStroke(vg);
        g.circle(x1, ep.y, 4, hex(T.light));
        g.circle(x2, sy, 4, hex(T.light));
        g.circle(x3, sy, 4, hex(T.light));
        if (picker_) draw_picker(f, tc, tv);

        // Scope.
        const Rect sr{r.x, er.b() + 12, r.w, r.b() - er.b() - 12};
        g.rrect(sr.x, sr.y, sr.w, sr.h, T.r10, hex(T.surface));
        g.text(sr.x + 14, sr.y + 18, kSansBold, T.fs12, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "OUTPUT");
        const float mid = sr.y + 18 + (sr.h - 18) / 2, amp = (sr.h - 30) / 2;
        g.rect(sr.x + 12, mid, sr.w - 24, 1, hex(T.groove));
        nvgBeginPath(vg);
        for (int i = 0; i < 256; ++i) {
            const float x = sr.x + 12 + (sr.w - 24) * float(i) / 255.f;
            const float y = mid - std::clamp(m.ev.scope[i], -1.f, 1.f) * amp;
            if (i == 0) nvgMoveTo(vg, x, y); else nvgLineTo(vg, x, y);
        }
        nvgStrokeColor(vg, hex(T.control, 0.85f));
        nvgStrokeWidth(vg, T.sw1_6);
        nvgStroke(vg);
    }

    // Over the filter: the six machines as tiles, the current one lit in the track's colour.
    void draw_picker(Frame& f, NVGcolor tc, const TrackView& tv) {
        Gfx& g = f.g;
        const Rect pr = picker_rect();
        g.glow_rect(pr.x, pr.y, pr.w, pr.h, T.r10, T.glow16, hex(T.ink, 0.5f));
        g.rrect(pr.x, pr.y, pr.w, pr.h, T.r10, hex(T.surface_hi));
        g.rrect_stroke(pr.x, pr.y, pr.w, pr.h, T.r10, T.sw1, scale_alpha(tc, 0.6f));
        g.text(pr.x + 14, pr.y + 16, kSansBold, T.fs12, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "MACHINE");
        g.text(pr.r() - 14, pr.y + 16, kSansBold, T.fs11, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.text3),
               "NEW SOUND FROM ITS DEFAULTS  /  UNDO TAKES IT BACK");
        for (int i = 0, n = machine_tiles(); i < n; ++i) {
            const Rect t = tile_rect(i);
            const bool cur = i == int(tv.machine);
            g.rrect(t.x, t.y, t.w, t.h, T.r8, cur ? scale_alpha(tc, 0.3f) : hex(T.surface));
            if (cur) g.rrect_stroke(t.x, t.y, t.w, t.h, T.r8, T.sw2, tc);
            g.text(t.cx(), t.cy(), kSansBold, T.fs15, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, hex(cur ? T.text : T.text2),
                   machine_label(i));
        }
    }
    // ---------------------------------------------------------------- the instrument panel

    // Geometry: the banks on the left (layout.sound.banks_w), the track column on the right.
    Rect banks() const { return {rect.x, rect.y, T.snd_banks_w, rect.h}; }
    Rect side() const { return {rect.x + T.snd_banks_w, rect.y, rect.w - T.snd_banks_w, rect.h}; }
    // Bank b's section: its legend row (layout.sound.head_h) and its cells; the heights spring.
    Rect section(int b) const {
        float total = 0;
        const int n = sections();
        for (int i = 0; i < n; ++i) total += std::max(0.f, weight_[i].x);
        const float avail = rect.h - float(n) * T.snd_head_h;
        float y = rect.y;
        for (int i = 0; i < b; ++i) y += T.snd_head_h + avail * std::max(0.f, weight_[i].x) / total;
        return {rect.x, y, T.snd_banks_w, T.snd_head_h + avail * std::max(0.f, weight_[b].x) / total};
    }
    // Parameter cell k of bank b: a whole eighth of the section under its legend row; the cell is
    // the touch target.
    Rect cell(int b, int k) const {
        const Rect s = section(b);
        return {s.x + s.w / 8 * float(k), s.y + T.snd_head_h, s.w / 8, s.h - T.snd_head_h};
    }
    Rect machine_rect() const { const Rect r = side(); return {r.x, r.y + T.snd_title_h, r.w, T.snd_machine_h}; }
    // The track's preset under the machine (13 §5): a tap opens the preset browser sheet.
    Rect preset_rect() const { const Rect m = machine_rect(); return {m.x, m.b(), m.w, preset_ok_ ? T.snd_preset_h : 0.f}; }
    // The track row under the preset (SQ4): SPEED left, PLAY right; each half is one target.
    Rect track_rect() const { const Rect p = preset_rect(); return {p.x, p.b(), p.w, track_ok_ ? T.snd_track_h : 0.f}; }
    Rect track_cell(int i) const { const Rect r = track_rect(); return {r.x + r.w * .5f * float(i), r.y, r.w * .5f, r.h}; }
    int track_cell_at(float x, float y) const {
        if (!track_ok_) return -1;
        for (int i = 0; i < 2; ++i) if (track_cell(i).contains(x, y)) return i;
        return -1;
    }
    Rect picker_area() const {
        const Rect r = side();
        const float y = track_rect().b();
        return {r.x, y, r.w, r.b() - y};
    }
    // A DRUM RACK (55 section 6, RK5): the zone map is a 4 x 4 block of pad tiles (pad 1 bottom left, as the hardware's pads), and under
    // it the selected pad's values, a cell each; a tap on a cell's left half turns it down, on its right half up.
    struct RackGeo { Rect map, strip; };
    RackGeo rack_geo() const {
        const float U = T.grid_unit;
        const Rect a = picker_area();
        const float env_h = (track_ok_ ? 14 : preset_ok_ ? 17 : 19) * U;
        const Rect zr{a.x, a.y, a.w, a.h - env_h};
        const float strip_h = 8 * U;
        return {Rect{zr.x + 2 * U, zr.y + T.snd_zone_head_h + 2 * U, zr.w - 4 * U, zr.h - T.snd_zone_head_h - strip_h - 4 * U},
                Rect{a.x, zr.b() - strip_h, a.w, strip_h}};
    }
    Rect rack_tile(int i) const { return rack_geo().map.row(3 - i / 4, 4, T.grid_unit).col(i % 4, 4, T.grid_unit); }
    Rect rack_cell(int k) const { return rack_geo().strip.col(k, kRackCells + 1); }   // the 8th is SPLIT
    // What a point on a RACK's panel is: a pad tile (0..15), a value cell's lower half (16 + 2k) or upper half (17 + 2k), -1 nothing.
    int rack_at(float x, float y) const {
        for (int i = 0; i < kRackPads; ++i)
            if (rack_tile(i).contains(x, y)) return i;
        for (int k = 0; k <= kRackCells; ++k) {   // k == kRackCells: SPLIT
            const Rect c = rack_cell(k);
            if (c.contains(x, y)) return 16 + 2 * k + (x >= c.cx() ? 1 : 0);
        }
        return -1;
    }
    static constexpr int kRackCells = 7;
    static int rack_field(int k) {
        static const int f[kRackCells] = {kPadFTune, kPadFLevel, kPadFPan, kPadFDecay, kPadFChoke, kPadFPlay, kPadFStart};
        return f[k];
    }

    // A sample machine's SAMPLES key: the right of the zone map's head, as wide as the machine key.
    Rect samples_key() const {
        const Rect a = picker_area();
        const float kw = 2 * T.grid_module * .75f;
        return {a.r() - kw, a.y, kw, T.snd_zone_head_h};
    }
    // Machine i in the picker's table: two columns, as many rows as it takes (6: 3, 7: 4).
    Rect pick_cell(int i) const {
        const Rect a = picker_area();
        const float w = a.w / 2;
        return {a.x + w * float(i % 2), a.y + T.snd_head_h + T.snd_pick_h * float(i / 2), w, T.snd_pick_h};
    }

    // What the bank rows depend on beyond each cell's own parameter.
    struct PanelCtx {
        int bank;
        bool knobs_here, saved_ok;
        int ins;   // the insert on the Q-Links (0, 1), -1 none
    };
    PanelCtx panel_ctx(Frame& f) const {
        const Model& m = f.m;
        const KnobTarget kt = knob_target(m.sv);
        // SHIFT + touch returns a value to the saved one only on the plain track page (held steps
        // clear their locks, a held scene has no restore).
        return {m.sv.qlink_bank & 3, on_sound_bank(kt) || active_insert(m) >= 0,
                kt == KnobTarget::TrackParams && f.act.app().screen_held_step() < 0 && m.sv.held_track == 255,
                active_insert(m)};
    }
    bool bank_active(const PanelCtx& cx, int b) const { return b == cx.bank && cx.knobs_here && b < 4 && cx.ins < 0; }
    // Cell state that is not in its ParamView: the hand's reversal, a restore receipt, the saved value.
    float cell_rev(const Model& m, int b, int k, bool active) const {
        return std::clamp(std::max(active ? touch_[k].x : 0.f, drags_.holds(param_drag(m, b * 8 + k)) ? 1.f : 0.f), 0.f, 1.f);
    }
    float cell_receipt(Frame& f, int p) const { return rx_.is_param(f.m.ev.selected_track, p) ? rx_.k(f.now) : 0.f; }

    // The bank rows (32 cells, ~250 draw calls) live in a layer: a cell is re-rendered only when
    // what it shows changes; the hand's crop marks are drawn over it each frame.
    uint64_t head_key(const PanelCtx& cx, int b) const {
        struct K { Rect s; int active, knobs; } k{section(b), bank_active(cx, b), cx.knobs_here};   // ins: in active
        return fnv(&k, sizeof k);
    }
    uint64_t cell_key(Frame& f, const PanelCtx& cx, int b, int k) const {
        const Model& m = f.m;
        const int p = b * 8 + k;
        const bool active = bank_active(cx, b);
        struct K {
            Rect c;
            ParamView pv;
            int active;
            float rev, rk, saved, sa, sb;
        } key{};
        key.c = cell(b, k);
        key.pv = m.ev.params[p];
        key.active = active;
        key.rev = cell_rev(m, b, k, active);
        key.rk = cell_receipt(f, p);
        key.saved = cx.saved_ok ? saved_param(m, p) : -1.f;
        key.sa = key.sb = -1.f;
        if (m.ev.detail_flags & kDetailScenes) { key.sa = m.ev.scene_value[0][p]; key.sb = m.ev.scene_value[1][p]; }
        uint64_t h = fnv(&key, sizeof key);
        if (b == kBankFx && fx_ok_)   // the returns' types under the sends (FX5)
            for (int r = 0; r < 3; ++r) h ^= fnv(m.ev.fx_knob[kFxPanelReturnA + r][0].text, kNameLen) * uint64_t(r + 3);
        return h;
    }
    void prepare(Frame& f) override {
        if (!panel_look()) return;
        const PanelCtx cx = panel_ctx(f);
        const uint64_t tk = fnv(&g_theme, sizeof g_theme);
        const bool all = tk != theme_key_ || f.px_scale != layer_scale_;
        uint64_t keys[kSections][9];
        bool any = all;
        const int n = sections();
        for (int b = 0; b < n; ++b) {
            keys[b][0] = b < 4 ? head_key(cx, b) : fx_head_key(f, cx, b - 4);
            for (int k = 0; k < 8; ++k) keys[b][k + 1] = b < 4 ? cell_key(f, cx, b, k) : fx_cell_key(f, b - 4, k);
            for (int i = 0; i < 9; ++i) any |= keys[b][i] != keys_[b][i];
        }
        if (!any) return;
        NVGcontext* vg = f.vg;
        if (!layer_.begin(vg, T.snd_banks_w, rect.h, f.px_scale)) { layer_scale_ = 0; return; }
        const bool redo = all || layer_.resized();
        theme_key_ = tk;
        layer_scale_ = f.px_scale;
        for (int b = 0; b < n; ++b)
            for (int i = 0; i < 9; ++i) {
                if (!redo && keys[b][i] == keys_[b][i]) continue;
                const Rect s = section(b);
                const Rect r = i ? cell(b, i - 1) : Rect{s.x, s.y, s.w, T.snd_head_h};
                layer_.clear(r.x - rect.x, r.y - rect.y, r.w, r.h);
                nvgSave(vg);
                nvgScissor(vg, r.x - rect.x, r.y - rect.y, r.w, r.h);
                nvgTranslate(vg, -rect.x, -rect.y);
                if (b >= 4) {
                    if (i) draw_fx_cell(f, b - 4, i - 1);
                    else draw_fx_head(f, b - 4, cx);
                } else if (i) {
                    draw_cell(f, b, i - 1, bank_active(cx, b), cx.saved_ok);
                } else {
                    draw_head(f, b, cx);
                }
                nvgRestore(vg);
                keys_[b][i] = keys[b][i];
            }
        layer_.end();
    }


    // ---------------------------------------------------------------- the inserts (FX5)

    uint64_t fx_head_key(Frame& f, const PanelCtx& cx, int slot) const {
        const EngineView& v = f.m.ev;
        struct K {
            Rect s;
            int active, knobs, type, byp, full;
            ParamView k[8];
        } key{};
        key.s = section(4 + slot);
        key.active = cx.ins == slot;
        key.knobs = cx.knobs_here;
        key.type = v.fx_type[slot];
        key.byp = fx_slot_bypassed(v, slot);
        key.full = fx_slot_refused(v, slot);
        for (int k = 0; k < 8; ++k) key.k[k] = v.fx_knob[slot][k];
        return fnv(&key, sizeof key);
    }
    uint64_t fx_cell_key(Frame& f, int slot, int k) const {
        const EngineView& v = f.m.ev;
        struct K {
            Rect c;
            int active, type;
            float rev;
            ParamView pv, p1, p2;
        } key{};
        key.c = cell(4 + slot, k);
        key.active = active_insert(f.m) == slot;
        key.type = v.fx_type[slot];
        key.rev = key.active ? std::clamp(touch_[k].x, 0.f, 1.f) : 0.f;
        key.pv = v.fx_knob[slot][k];
        if (k == 0) { key.p1 = v.fx_knob[slot][1]; key.p2 = v.fx_knob[slot][2]; }   // the picture
        return fnv(&key, sizeof key);
    }

    // An insert's legend row: "5  INSERT 1", reversed on the Q-Links; then the type, its picture,
    // MIX, and BYP / FULL; on the right what puts it on the Q-Links.
    void draw_fx_head(Frame& f, int slot, const PanelCtx& cx) {
        Gfx& g = f.g;
        const EngineView& v = f.m.ev;
        const float U = T.grid_unit, cap = T.fs_legend * T.cap_h;
        const Rect s = section(4 + slot);
        const bool active = cx.ins == slot;
        g.hrule(s.x, s.y, s.w);
        const float ly = s.y + (T.snd_head_h - cap) * .5f;
        char title[24];
        std::snprintf(title, sizeof title, "%d  %s", 5 + slot, fx_panel_name(slot));
        const float tw = g.measure(kLegend, T.fs_legend, title) + T.fs_legend * T.track_label * float(std::strlen(title)) + 4 * U;
        if (active) g.reversed(s.x, s.y + 1, tw, T.snd_head_h - 1);
        g.legend(s.x + 2 * U, ly, title, active ? hex(T.ink) : hex(T.text2));
        const int cat = fx_slot_category(v, slot);
        const bool on = v.fx_type[slot] != 0;
        float x = s.x + tw + 2 * U;
        x += g.legend(x, ly, v.fx_knob[slot][0].text, hex(on ? T.text : T.text3)) + 2 * U;
        if (on) {
            const Rect pic{x, s.y + U, 6 * U, T.snd_head_h - 2 * U};
            draw_fx_picture(g, pic, cat, v.fx_knob[slot], hex(T.text2), hex(T.rule_faint));
            x = pic.r() + 2 * U;
            char mix[40];
            std::snprintf(mix, sizeof mix, "%s %s", v.fx_knob[slot][7].name, v.fx_knob[slot][7].text);
            x += g.legend(x, ly, mix, hex(T.text2)) + 2 * U;
            if (fx_slot_bypassed(v, slot)) x += g.legend(x, ly, "BYP", hex(T.queue)) + 2 * U;
            if (fx_slot_refused(v, slot)) g.legend(x, ly, "FULL", hex(T.rec));
        }
        if (active) g.legend(s.r() - 2 * U, ly, "ON THE Q-LINKS  \xC2\xB7  HOLD Q1: TYPES", hex(T.text), NVG_ALIGN_RIGHT);
        else if (cx.knobs_here) g.legend(s.r() - 2 * U, ly, "TAP: TO THE Q-LINKS", hex(T.text3), NVG_ALIGN_RIGHT);
    }

    // An insert's knob cell (only while the insert has rows): as a bank's cell, the value from the
    // engine's text; TYPE shows the type and its picture where the scale would be.
    void draw_fx_cell(Frame& f, int slot, int k) {
        Gfx& g = f.g;
        const EngineView& v = f.m.ev;
        const float U = T.grid_unit;
        const Rect c = cell(4 + slot, k);
        if (c.h < 8) return;
        const bool active = active_insert(f.m) == slot;
        const ParamView& pv = v.fx_knob[slot][k];
        g.hrule(c.x, c.y, c.w, hex(T.rule_faint));
        if (k) g.vrule(c.x, c.y + 1, c.h - 1, hex(T.rule_faint));
        const float rev = active ? std::clamp(touch_[k].x, 0.f, 1.f) : 0.f;
        g.reversed(c.x + 1, c.y + 1, c.w - 1, c.h - 1, rev);
        const NVGcolor ink = Gfx::rev_ink(hex(active ? T.text : T.text2), rev), ink2 = Gfx::rev_ink(hex(T.text2), rev),
                       ink3 = Gfx::rev_ink(hex(T.text3), rev);
        const bool tall = c.h > 1.5f * T.snd_row_h;
        const float lx = c.x + 2 * U, rx = c.r() - 2 * U, ny = c.y + U + (tall ? 3 : 1);
        if (!pv.name[0]) {
            g.text_cap(lx, ny, kSansSemi, T.fs14, NVG_ALIGN_LEFT, ink3, "\xE2\x80\x94");
            return;
        }
        const float qw = active ? 3 * U : 0.f;
        g.text_fit(lx, ny + T.fs14 * T.cap_h, rx - lx - qw, kSansSemi, T.fs14, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                   active ? ink2 : ink3, pv.name);
        if (active) {
            char qn[4] = {'Q', char('1' + k), 0, 0};
            g.text_cap(rx, ny + 1, kMono, T.fs11, NVG_ALIGN_RIGHT, ink3, qn);
        }
        char num[16], unit[16];
        if (k == 0) { std::snprintf(num, sizeof num, "%s", pv.text); unit[0] = 0; }
        else value_unit(pv.text, num, sizeof num, unit, sizeof unit);
        const bool touched = active && ((f.m.sv.qlink_touched >> k) & 1u);
        const float vs = (tall ? T.fs40 : T.fs22) * (touched ? 1.2f : 1.f), us = tall ? T.fs15 : T.fs13;
        const float vb = c.y + (tall ? 5 * U + 2 : 3 * U + 3) + vs * T.cap_h;
        const float uw = unit[0] ? g.measure(kSansSemi, us, unit) + 3 : 0.f;
        const float vw = std::min(g.measure(kMonoBold, vs, num), rx - lx - uw);
        g.text_fit(lx, vb, rx - lx - uw, k == 0 ? kSansBold : kMonoBold, vs, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink, num);
        if (unit[0]) g.text(lx + vw + 3, vb, kSansSemi, us, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink2, unit);
        if (k == 0) {   // the type: its picture, and the way to every type
            const int cat = fx_slot_category(v, slot);
            const float top = vb + 3 * U, bot = c.b() - (tall ? 5 * U : 2 * U);
            const float ph = std::min(bot - top, 0.8f * (rx - lx));   // no taller than it is wide
            if (ph > 6) draw_fx_picture(g, {lx, top, rx - lx, ph}, cat, v.fx_knob[slot], ink, ink3);
            if (tall) g.legend(lx, c.b() - 3 * U, "TAP: ALL TYPES", ink3);
            return;
        }
        Gfx::Scale sc;
        sc.value = pv.value;
        sc.bipolar = pv.bipolar;
        sc.needle = tall ? -1.f : U + 1;
        sc.ink = ink;
        sc.dim = ink3;
        if (tall) {
            const NVGcolor ground = mix(hex(T.bg), hex(T.invert), rev);
            vscale(g, lx + 2 * U, vb + 3 * U, c.b() - 2 * U, sc, -1.f, ground);
            return;
        }
        g.scale(lx, c.b() - 2 * U + 3, rx - lx, sc);
    }
    // The insert cell under a point: slot * 8 + knob, -1 none.
    int fx_cell_at(float x, float y) const {
        if (!fx_ok_) return -1;
        for (int s = 0; s < 2; ++s)
            for (int k = 0; k < 8; ++k) {
                const Rect c = cell(4 + s, k);
                if (c.h > 8 && c.contains(x, y)) return s * 8 + k;
            }
        return -1;
    }

    // A bank's legend row: number and name, reversed while the bank is on the Q-Links.
    void draw_head(Frame& f, int b, const PanelCtx& cx) {
        Gfx& g = f.g;
        const float U = T.grid_unit;
        const float cap = T.fs_legend * T.cap_h;
        const Rect s = section(b);
        const bool active = bank_active(cx, b);
        if (b) g.hrule(s.x, s.y, s.w);
        const float ly = s.y + (T.snd_head_h - cap) * .5f;
        char title[24];
        std::snprintf(title, sizeof title, "%d  %s", b + 1, bank_name(b));
        const float tw = g.measure(kLegend, T.fs_legend, title) + T.fs_legend * T.track_label * float(std::strlen(title)) + 4 * U;
        if (active) g.reversed(s.x, s.y + 1, tw, T.snd_head_h - 1);
        g.legend(s.x + 2 * U, ly, title, active ? hex(T.ink) : hex(T.text2));
        if (b == kBankFx)   // how the FX are set: the sends here, the effects on the master
            g.legend(s.x + tw + 2 * U, ly, fx_ok_ ? "DELAY, REVERB, CHORUS: SENDS TO RETURNS A-C  \xC2\xB7  THE RETURNS: MASTER, KNOBS  \xC2\xB7  INSERTS: ROWS 5, 6"
                                                  : "DELAY, REVERB: SENDS TO THE MASTER FX  \xC2\xB7  SET THE FX ON MASTER (PRESS MASTER, OR MIXER)",
                     hex(T.text3));
        if (active) g.legend(s.r() - 2 * U, ly, "ON THE Q-LINKS  Q1\xE2\x80\x93Q8", hex(T.text), NVG_ALIGN_RIGHT);
        else if (cx.knobs_here) g.legend(s.r() - 2 * U, ly, "TAP: TO THE Q-LINKS", hex(T.text3), NVG_ALIGN_RIGHT);
    }

    void draw_panel(Frame& f) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const TrackView& tv = m.ev.tracks[m.ev.selected_track];
        const PanelCtx cx = panel_ctx(f);
        if (layer_.valid() && layer_scale_ > 0) {
            layer_.draw_region(f.vg, 0, 0, T.snd_banks_w, rect.h, rect.x, rect.y);
        } else {
            for (int b = 0; b < 4; ++b) {
                draw_head(f, b, cx);
                for (int k = 0; k < 8; ++k) draw_cell(f, b, k, bank_active(cx, b), cx.saved_ok);
            }
            for (int s = 0; s < 2 && fx_ok_; ++s) {
                draw_fx_head(f, s, cx);
                for (int k = 0; k < 8; ++k) draw_fx_cell(f, s, k);
            }
        }
        // The hand over the cells: crop marks round a touched Q-Link's cell and a finger's.
        for (int b = 0; b < 4; ++b)
            for (int k = 0; k < 8; ++k) {
                const float crop = std::max(bank_active(cx, b) ? focus_[k].x : 0.f, drags_.holds(param_drag(m, b * 8 + k)) ? 1.f : 0.f);
                const Rect c = cell(b, k);
                if (crop > 0.01f) g.hand(c.x + 1, c.y + 1, c.w - 2, c.h - 2, std::min(crop, 1.f), 3, T.hand_arm + 2, hex(T.light));
            }
        if (const int ins = active_insert(m); ins >= 0)   // the insert on the Q-Links: the hand as on a bank
            for (int k = 0; k < 8; ++k) {
                const float crop = std::max(focus_[k].x, drags_.holds(knob_drag(m, k)) ? 1.f : 0.f);
                const Rect c = cell(4 + ins, k);
                if (crop > 0.01f && c.h > 8) g.hand(c.x + 1, c.y + 1, c.w - 2, c.h - 2, std::min(crop, 1.f), 3, T.hand_arm + 2, hex(T.light));
            }
        g.vrule(rect.x + T.snd_banks_w, rect.y, rect.h);
        draw_panel_side(f, tv);
    }

    void draw_cell(Frame& f, int b, int k, bool active, bool saved_ok) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const float U = T.grid_unit;
        const Rect c = cell(b, k);
        if (c.h < 8) return;   // folded to its legend row (an insert on the Q-Links)
        const int p = b * 8 + k;
        const ParamView& pv = m.ev.params[p];
        g.hrule(c.x, c.y, c.w, hex(T.rule_faint));   // under the legend row
        if (k) g.vrule(c.x, c.y + 1, c.h - 1, hex(T.rule_faint));
        // Reversed under a touching hand (a Q-Link touched, a finger on the cell).
        const float rev = cell_rev(m, b, k, active);
        g.reversed(c.x + 1, c.y + 1, c.w - 1, c.h - 1, rev);
        const NVGcolor ink = Gfx::rev_ink(hex(active ? T.text : T.text2), rev), ink2 = Gfx::rev_ink(hex(T.text2), rev),
                       ink3 = Gfx::rev_ink(hex(T.text3), rev);
        const NVGcolor ground = mix(hex(T.bg), hex(T.invert), rev);
        const bool tall = c.h > 1.5f * T.snd_row_h;
        const float lx = c.x + 2 * U, rx = c.r() - 2 * U, ny = c.y + U + (tall ? 3 : 1);
        if (!pv.name[0]) {
            g.text_cap(lx, ny, kSansSemi, T.fs14, NVG_ALIGN_LEFT, ink3, "\xE2\x80\x94");
            return;
        }
        // Name, the lock mark, the Q-number on the bank the knobs turn (SAVED there after a restore).
        const float qw = active ? 3 * U : 0.f;
        g.text_fit(lx, ny + T.fs14 * T.cap_h, rx - lx - qw, kSansSemi, T.fs14, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                   active ? ink2 : ink3, pv.name);
        if (pv.locked_here) g.rect(Gfx::snap(lx + std::min(g.measure(kSansSemi, T.fs14, pv.name), rx - lx - qw) + U), ny + 1, 5, 5, ink);
        const float rk = cell_receipt(f, p);
        if (learn_caught(m.ev, m.ev.selected_track, p)) {   // a macro learning has caught it: its tag (M4)
            char tag[8];
            caught_tag_text(m.ev, tag, sizeof tag);
            draw_ink_tag(g, rx, ny, 1.f, tag, true, rev);
        } else if (active) {
            char qn[4] = {'Q', char('1' + k), 0, 0};
            g.text_cap(rx, ny + 1, kMono, T.fs11, NVG_ALIGN_RIGHT, ink3, qn);
        }
        // The value: large on the bank the knobs turn.
        char num[16], unit[16];
        value_unit(pv.text, num, sizeof num, unit, sizeof unit);
        const bool touched = active && ((m.sv.qlink_touched >> k) & 1u);
        const float vs = (tall ? T.fs40 : T.fs22) * (touched ? 1.2f : 1.f), us = tall ? T.fs15 : T.fs13;
        const float vb = c.y + (tall ? 5 * U + 2 : 3 * U + 3) + vs * T.cap_h;
        const float uw = unit[0] ? g.measure(kSansSemi, us, unit) + 3 : 0.f;
        if (const char* full = value_name(m, m.ev.selected_track, p, pv.value, pv.text)) {
            // A name (POLYWERK's preset): the whole of it, on two lines in the tall cell.
            draw_value_name(g, lx, vb, rx - lx, vs, tall ? T.fs22 : 0.f, ink, full);
        } else {
            const float vw = std::min(g.measure(kMonoBold, vs, num), rx - lx - uw);
            g.text_fit(lx, vb, rx - lx - uw, kMonoBold, vs, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink, num);
            if (unit[0]) g.text(lx + vw + 3, vb, kSansSemi, us, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink2, unit);
        }
        // FX / SENDS: where a send goes.
        if (b == kBankFx && fx_ok_) {   // FX5: the return the send feeds, and what it holds
            const int ret = !std::strcmp(pv.name, "DELAY") ? 0 : !std::strcmp(pv.name, "REVERB") ? 1 : !std::strcmp(pv.name, "CHORUS") ? 2 : -1;
            if (ret >= 0) {
                char to[32];
                std::snprintf(to, sizeof to, "TO %c  \xC2\xB7  %s", char('A' + ret), m.ev.fx_knob[kFxPanelReturnA + ret][0].text);
                g.legend(lx, vb + U, to, ink3);
            }
        } else if (b == kBankFx && (!std::strcmp(pv.name, "DELAY") || !std::strcmp(pv.name, "REVERB"))) {
            g.legend(lx, vb + U, !std::strcmp(pv.name, "DELAY") ? "TO MASTER DLY" : "TO MASTER REV", ink3);
        }
        // The engraved scale: the stored value (a lock, a scene) hollow under it, scenes A / B, the
        // saved value as a hollow box where the value differs (D4).
        Gfx::Scale sc;
        sc.value = pv.value;
        sc.base = std::fabs(pv.base - pv.value) > 0.01f ? std::clamp(pv.base, 0.f, 1.f) : -1.f;
        sc.bipolar = pv.bipolar;
        if (m.ev.detail_flags & kDetailScenes) { sc.scene_a = m.ev.scene_value[0][p]; sc.scene_b = m.ev.scene_value[1][p]; }
        sc.needle = tall ? -1.f : U + 1;
        sc.ink = ink;
        sc.dim = ink3;
        const float sv = saved_ok ? saved_param(m, p) : -1.f;
        if (tall) {   // on the Q-Links: a vertical scale under the value, dragged like a fader
            const float top = vb + 3 * U, bot = c.b() - 2 * U;
            vscale(g, lx + 2 * U, top, bot, sc, saved_differs(sv, pv.value) ? sv : -1.f, ground);
            if (rk > 0.01f) {   // a restore landed here: the box at the needle and SAVED
                const float h = Gfx::snap(bot) - Gfx::snap(top);
                draw_saved_mark(g, Gfx::snap(lx + 2 * U) + T.rule_w * .5f,
                                Gfx::snap(Gfx::snap(bot) - h * std::clamp(pv.value, 0.f, 1.f)) + T.rule_w * .5f,
                                scale_alpha(ink, rk), scale_alpha(ground, rk));
                draw_saved_tag(g, lx, vb + U * .5f + 2, rk, false, rev);   // clear of the scale's top figure
            }
            return;
        }
        const float sy = c.b() - 2 * U + 3;
        g.scale(lx, sy, rx - lx, sc);
        if (saved_differs(sv, pv.value)) draw_saved_on_scale(g, lx, sy, rx - lx, sv, ink, ground);
        if (rk > 0.01f) {   // a restore landed here: the box under the needle and SAVED
            draw_saved_on_scale(g, lx, sy, rx - lx, pv.value, scale_alpha(ink, rk), scale_alpha(ground, rk));
            draw_saved_tag(g, lx, vb + U + 2, rk, false, rev);
        }
    }

    // The track column: ID numeral and name, the machine button, then the filter response, the amp
    // envelope and the output; the picker table over them while it is open.
    void draw_panel_side(Frame& f, const TrackView& tv) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const float U = T.grid_unit;
        const Rect r = side();
        const NVGcolor tc = track_col(tv.colour);
        // Title.
        {
            const float base = r.y + (T.snd_title_h + T.fs40 * T.cap_h) * .5f;
            char id[4];
            std::snprintf(id, sizeof id, "%02d", int(m.ev.selected_track) + 1);
            const float iw = g.text(r.x + 2 * U, base, kFineBold, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, tc, id);
            float chip = m.pool_low() ? draw_pool_chip(f, r) + U : 0.f;
            if (chip == 0.f) {   // 24: the name is a key (a tap renames); its legend on the right
                chip = g.legend(r.r() - 2 * U, r.y + 2 * U, "RENAME", hex(T.text3), NVG_ALIGN_RIGHT) + 2 * U;
            }
            g.text_fit(r.x + 2 * U + iw + U, base, r.r() - 4 * U - iw - chip, kSansBold, T.fs40, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                       hex(T.text), tv.name);
        }
        // The machine: a whole ruled cell. MACHINE over the machine's name; on the right a key,
        // CHANGE with a chevron (reversed CLOSE while the picker is open). Pressed: the hand.
        const Rect mb = machine_rect();
        const float kw = 2 * T.grid_module * .75f;   // the key: 120 px
        g.hrule(mb.x, mb.y, mb.w);
        g.hrule(mb.x, mb.b(), mb.w);
        g.legend(mb.x + 2 * U, mb.y + 2 * U - 2, "MACHINE");
        g.text_fit(mb.x + 2 * U, mb.y + 4 * U + T.fs30 * T.cap_h, mb.w - kw - 4 * U, kSansBold, T.fs30,
                   NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, hex(T.text), machine_label(tv.machine));
        {
            // With the browser (v18) CHANGE opens it over the page (the chevron points right, OPEN
            // reversed while it is up on this track); without, the tiles below (down, CLOSE up).
            const bool open = picker_ || (browser_ok_ && psheet::open(m.ev));
            const Rect key{mb.r() - kw, mb.y + 1, kw, mb.h - 1};
            g.vrule(key.x, key.y, key.h);
            if (open) g.reversed(key.x + 1, key.y, key.w - 1, key.h);
            else g.rect(key.x + 1, key.y, key.w - 1, key.h, hex(T.field));
            if (!open) g.frame(key.x + U, key.y + U, key.w - 2 * U, key.h - 2 * U, T.rule_w, hex(T.text3));
            const NVGcolor kc = open ? hex(T.ink) : hex(T.text);
            const char* word = browser_ok_ ? (open ? "OPEN" : "CHANGE") : picker_ ? "CLOSE" : "CHANGE";
            const float ww = g.measure(kSansBold, T.fs15, word);
            const float cx = key.cx() - (ww + 2 * U) * .5f, ky = key.cy() - T.fs15 * T.cap_h * .5f;
            g.text_cap(cx, ky, kSansBold, T.fs15, NVG_ALIGN_LEFT, kc, word);
            const float tx = cx + ww + U + U * .75f, ty = key.cy(), d = picker_ ? -1.f : 1.f, hw = U * .75f;
            nvgBeginPath(vg);
            if (browser_ok_) {   // right: the sheet opens over the page
                nvgMoveTo(vg, tx - hw * .5f, ty - hw);
                nvgLineTo(vg, tx + hw * .5f, ty);
                nvgLineTo(vg, tx - hw * .5f, ty + hw);
            } else {             // down (opens the table) or up
                nvgMoveTo(vg, tx - hw, ty - hw * .5f * d);
                nvgLineTo(vg, tx + hw, ty - hw * .5f * d);
                nvgLineTo(vg, tx, ty + hw * .5f * d);
            }
            nvgClosePath(vg);
            nvgFillColor(vg, kc);
            nvgFill(vg);
        }
        if (chip_down_) g.hand(mb.x + 1, mb.y + 1, mb.w - 1, mb.h - 1, 1.f, -3, T.hand_arm + 2, hex(T.light));
        if (preset_ok_) draw_panel_preset(f, kw);
        if (track_ok_) draw_panel_track(f);
        switch (side_kind(tv.machine)) {
        case Side::Midi: draw_panel_midi(f); break;
        case Side::Samples: draw_panel_samples(f); break;
        case Side::Grain: draw_panel_grain(f, tc); break;
        case Side::Fm4: draw_panel_fm4(f); break;
        case Side::Wave: draw_panel_wave(f, tc); break;
        default: draw_panel_plots(f, tc); break;
        }
        if (picker_) draw_panel_picker(f, tv);
    }

    // MIDI (docs/concept/16-midi-machine.md): no sound, so no filter, envelope or output; what the
    // track sends instead. CHANNEL, PORT, PROGRAM (quiet while PRG SEND is OFF: nothing is sent) and
    // BEND as ruled cells, then the four CC lanes: the lane's number (OFF, or CC 0-119) and its value
    // on an engraved scale; an OFF lane sends nothing and reads in the quiet ink. The texts are the
    // engine's (param_text: Fmt::CcVal, CcNum).
    void draw_panel_midi(Frame& f) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const float U = T.grid_unit, cap = T.fs_legend * T.cap_h;
        const NVGcolor ink = hex(T.text), ink2 = hex(T.text2), ink3 = hex(T.text3), faint = hex(T.rule_faint);
        const Rect a = picker_area();
        auto head = [&](float y, const char* l, const char* rt) {
            if (y > a.y) g.hrule(a.x, y, a.w);
            g.legend(a.x + 2 * U, y + (T.snd_head_h - cap) * .5f, l);
            if (rt) g.legend(a.r() - 2 * U, y + (T.snd_head_h - cap) * .5f, rt, ink3, NVG_ALIGN_RIGHT);
        };
        head(a.y, "MIDI OUT", "NO SOUND HERE \xC2\xB7 IT PLAYS YOUR GEAR");
        // The setup cells.
        const bool prg_on = std::strcmp(ptext(m, "PRG SEND"), "ON") == 0;
        struct Cell { const char* legend; const char* value; const char* note; bool quiet; };
        const Cell cells[4] = {
            {"CHANNEL", ptext(m, "CHANNEL"), nullptr, false},
            {"PORT", ptext(m, "PORT"), nullptr, false},
            {"PROGRAM", ptext(m, "PROGRAM"), prg_on ? "SENT" : "NOT SENT", !prg_on},
            {"BEND", ptext(m, "BEND"), nullptr, false},
        };
        const float cy = a.y + T.snd_head_h, cw = a.w / 4;
        g.hrule(a.x, cy, a.w);
        for (int i = 0; i < 4; ++i) {
            const float x = a.x + cw * float(i);
            if (i) g.vrule(x, cy, T.snd_midi_cell_h, faint);
            g.legend(x + 2 * U, cy + U + 2, cells[i].legend);
            const float vb = cy + 4 * U + T.fs30 * T.cap_h;
            g.text_fit(x + 2 * U, vb, cw - 3 * U, kSansBold, T.fs30, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                       cells[i].quiet ? ink3 : ink, cells[i].value[0] ? cells[i].value : "\xE2\x80\x94");
            if (cells[i].note) g.legend(x + 2 * U, vb + U + 2, cells[i].note, cells[i].quiet ? ink3 : ink2);
        }
        // The CC lanes.
        const float ly = cy + T.snd_midi_cell_h;
        head(ly, "CC LANES", "VALUES: BANK 1  \xC2\xB7  NUMBERS: BANK 2");
        g.hrule(a.x, ly + T.snd_head_h, a.w);
        static const char* const kLane[4] = {"A", "B", "C", "D"};
        for (int i = 0; i < 4; ++i) {
            const float y = ly + T.snd_head_h + T.snd_midi_lane_h * float(i), h = T.snd_midi_lane_h;
            if (i) g.hrule(a.x, y, a.w, faint);
            char vn[8], nn[12];
            std::snprintf(vn, sizeof vn, "CC %s", kLane[i]);
            std::snprintf(nn, sizeof nn, "CC %s NUM", kLane[i]);
            const char* num = ptext(m, nn);
            const bool off = !num[0] || std::strcmp(num, "OFF") == 0;
            const float base = y + (h + T.fs20 * T.cap_h) * .5f;
            g.text(a.x + 2 * U, base, kMonoBold, T.fs17, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, off ? ink3 : ink, kLane[i]);
            g.text_fit(a.x + 5 * U, base, 10 * U, kSansBold, T.fs20, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, off ? ink3 : ink,
                       num[0] ? num : "OFF");
            if (off) {
                g.legend(a.x + 16 * U, base - cap, "SENDS NOTHING", ink3);
                continue;
            }
            const int p = find_param(m, vn);
            if (p < 0) continue;
            const ParamView& pv = m.ev.params[p];
            g.text(a.r() - 2 * U, base, kMonoBold, T.fs17, NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE, ink, pv.text);
            Gfx::Scale sc;
            sc.value = pv.value;
            sc.base = std::fabs(pv.base - pv.value) > 0.01f ? std::clamp(pv.base, 0.f, 1.f) : -1.f;
            sc.needle = U + 1;
            sc.ink = ink;
            sc.dim = ink3;
            g.scale(a.x + 16 * U, base - 2, a.w - 24 * U, sc);
        }
        // What the panel does for MIDI that the screen does not show.
        const float fy = ly + T.snd_head_h + 4 * T.snd_midi_lane_h;
        g.hrule(a.x, fy, a.w);
        if (fy + 4 * U < a.b()) g.legend(a.x + 2 * U, fy + 2 * U, "STOP TWICE: ALL NOTES OFF ON EVERY CHANNEL", ink2);
        if (fy + 6 * U < a.b()) g.legend(a.x + 2 * U, fy + 4 * U, "VOLUME (BANK 2): NO EFFECT ON MIDI YET", ink3);
    }

    // A sample machine (SAMPLER, 15-sampler.md): the zones (EngineView v25) as a map, keys across
    // (C-1 .. G9) and velocity up, each zone a ruled block with its number, a missing file hatched
    // in the warn ink; the head counts them and holds SAMPLES (the browser's sample level). Under it
    // the play mode and, in SLICE, zone 1's slices (onsets found in the audio, else an even grid),
    // then the amp envelope.
    void draw_panel_samples(Frame& f) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const EngineView& ev = m.ev;
        const float U = T.grid_unit, cap = T.fs_legend * T.cap_h;
        const NVGcolor ink = hex(T.text), ink2 = hex(T.text2), ink3 = hex(T.text3), warn = hex(T.warn), faint = hex(T.rule_faint);
        const Rect a = picker_area();
        const int t = ev.selected_track, nz = mbrowse::zones(ev, t), miss = mbrowse::missing_count(ev, t);
        const bool rack = ev.tracks[t].machine == uint8_t(MachineId::Rack);
        const float env_h = (track_ok_ ? 14 : preset_ok_ ? 17 : 19) * U;
        const Rect zr{a.x, a.y, a.w, a.h - env_h};
        // The head: ZONES n / 16, the missing chip, the SAMPLES key (the whole row tall).
        draw_samples_key(f);
        g.legend(a.x + 2 * U, a.y + U + 2, rack ? "PADS" : "ZONES");
        {
            char cnt[8];
            std::snprintf(cnt, sizeof cnt, "%d", nz);
            const float hb = a.y + T.snd_zone_head_h - 2 * U;
            const float cw = g.text(a.x + 2 * U, hb, kMonoBold, T.fs30, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, nz ? ink : ink3, cnt);
            float x = a.x + 2 * U + cw + U;
            x += g.text(x, hb, kMono, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink3, "/ 16") + 2 * U;
            if (miss) {   // a quiet chip in the warn ink, as the step pool's
                char mt[24];
                std::snprintf(mt, sizeof mt, "%d MISSING", miss);
                const float w = g.measure(kLegend, T.fs_legend, mt) + float(std::strlen(mt)) * T.fs_legend * T.track_label + 2 * U;
                g.frame(x, hb - 3 * U + 2, w, 3 * U, T.rule_w, warn);
                g.legend(x + U, hb - 3 * U + 2 + (3 * U - cap) * .5f, mt, warn);
            } else if (!nz) {
                g.legend(x, hb - cap, "SILENT: NO SAMPLES", ink2);
            }
        }
        g.hrule(a.x, a.y + T.snd_zone_head_h, a.w);
        if (rack) {
            draw_rack_pads(f);
            draw_env(f, Rect{a.x, zr.b(), a.w, env_h}, a.y);
            return;
        }
        // The map: keys across, velocity up; octave ticks under it.
        const float mode_h = 5 * U;
        const Rect map{zr.x + 2 * U, zr.y + T.snd_zone_head_h + 2 * U, zr.w - 4 * U, zr.h - T.snd_zone_head_h - mode_h - 5 * U};
        g.rect(map.x, map.y, map.w, map.h, hex(T.field));
        g.hrule(map.x, map.b(), map.w, hex(T.rule));
        for (int oct = 0; oct <= 10; ++oct) {
            const float x = Gfx::snap(map.x + map.w * float(oct * 12) / 128.f);
            g.vrule(x, map.y, map.h, faint);
            if (oct % 2 == 0 && oct < 10) {
                char nn[8];
                kern::note_name(oct * 12, nn, int(sizeof nn));
                g.text_cap(x, map.b() + U, kMono, T.fs11, NVG_ALIGN_LEFT, ink3, nn);
            }
        }
        if (!nz) {
            g.legend(map.x + 2 * U, map.y + 2 * U, "SAMPLES \xE2\x96\xB8 : A FILE OVER ALL KEYS, OR A FOLDER AS ZONES", ink3);
        }
        for (int z = 0; z < nz; ++z) {
            const float x0 = Gfx::snap(map.x + map.w * float(ev.sample_zone_key_lo[z]) / 128.f);
            const float x1 = Gfx::snap(map.x + map.w * float(int(ev.sample_zone_key_hi[z]) + 1) / 128.f);
            const float y0 = Gfx::snap(map.b() - map.h * float(ev.sample_zone_vel_hi[z]) / 127.f);
            const float y1 = Gfx::snap(map.b() - map.h * float(std::max(0, int(ev.sample_zone_vel_lo[z]) - 1)) / 127.f);
            const bool ms = mbrowse::zone_missing(ev, z);
            const float w = std::max(2.f, x1 - x0), h = std::max(2.f, y1 - y0);
            if (ms) g.hatch(x0, y0, w, h, scale_alpha(warn, 0.5f));
            else g.rect(x0, y0, w, h, scale_alpha(ink, 0.16f));
            g.frame(x0, y0, w, h, T.rule_w, ms ? warn : ink2);
            char zn[8];
            std::snprintf(zn, sizeof zn, "%d", z + 1);
            if (w > 3 * U && h > 3 * U) g.text_cap(x0 + U * .5f, y0 + U * .5f, kMono, T.fs11, NVG_ALIGN_LEFT, ms ? warn : ink, zn);
        }
        // Mode and slices.
        const float my = zr.b() - mode_h;
        g.hrule(a.x, my, a.w);
        {
            const char* mode = ptext(m, "MODE");
            char line[64];
            const float lb = my + (mode_h + T.fs17 * T.cap_h) * .5f;
            const float mw = g.text(a.x + 2 * U, lb, kSansBold, T.fs17, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink, mode[0] ? mode : "\xE2\x80\x94");
            if (!std::strcmp(mode, "SLICE") && nz) {
                std::snprintf(line, sizeof line, "ZONE 1: %d SLICES  \xC2\xB7  %s", int(ev.sample_slices),
                              ev.sample_cues_found ? "ONSETS FOUND" : "EVEN GRID");
                g.legend(a.x + 3 * U + mw, lb - cap, line, ink2);
                // The slices as an even strip (the view carries their count, not their places).
                const int n = std::clamp(int(ev.sample_slices), 1, 64);
                const float sx = a.r() - 2 * U - 16 * U, sw = 16 * U;
                for (int i = 0; i <= n; ++i) g.vrule(Gfx::snap(sx + sw * float(i) / float(n)), lb - 2 * U, 2 * U, i % 4 ? ink3 : ink);
            } else {
                std::snprintf(line, sizeof line, "PLAY %s", ptext(m, "PLAY"));
                g.legend(a.x + 3 * U + mw, lb - cap, line, ink2);
            }
        }
        draw_env(f, Rect{a.x, zr.b(), a.w, env_h}, a.y);
    }

    // The DRUM RACK's pad tiles and the selected pad's values (see rack_geo).
    void draw_rack_pads(Frame& f) {
        Gfx& g = f.g;
        const EngineView& ev = f.m.ev;
        const float U = T.grid_unit, cap = T.fs_legend * T.cap_h;
        const NVGcolor ink = hex(T.text), ink2 = hex(T.text2), ink3 = hex(T.text3), faint = hex(T.rule_faint);
        const RackGeo geo = rack_geo();
        const int sel = std::clamp(rack_sel_, 0, kRackPads - 1);
        for (int i = 0; i < kRackPads; ++i) {
            const Rect r = rack_tile(i);
            const bool has = (ev.rack_have >> i) & 1u;
            char nm[16], no[8];
            std::snprintf(no, sizeof no, "%d", i + 1);
            if (ev.rack_name[i][0]) std::snprintf(nm, sizeof nm, "%.7s", ev.rack_name[i]);
            else std::snprintf(nm, sizeof nm, "%s", has ? "" : "\xE2\x80\x94");
            if (i == sel) g.reversed(r.x, r.y, r.w, r.h);
            else {
                g.rect(r.x, r.y, r.w, r.h, hex(T.field));
                g.frame(r.x, r.y, r.w, r.h, T.rule_w, has ? ink2 : faint);
            }
            const NVGcolor tc = i == sel ? hex(T.ink) : has ? ink : ink3;
            g.text_cap(r.x + U, r.y + U, kMono, T.fs11, NVG_ALIGN_LEFT, tc, no);
            g.text_fit(r.x + U, r.cy() + T.fs15 * T.cap_h * .5f, r.w - 2 * U, kSansBold, T.fs15, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, tc, nm);
        }
        // The selected pad's values, and SPLIT (the pad and its steps to a track of its own) at the right.
        g.hrule(geo.strip.x, geo.strip.y, geo.strip.w);
        {
            const Rect c = rack_cell(kRackCells);
            const bool can = (ev.rack_have >> sel) & 1u;
            g.vrule(c.x, c.y + U, c.h - 2 * U, faint);
            g.frame(c.x + 2 * U, c.y + 2 * U, c.w - 4 * U, c.h - 4 * U, T.rule_w, can ? ink2 : faint);
            g.text_fit(c.x + 3 * U, c.cy() + T.fs15 * T.cap_h * .5f, c.w - 6 * U, kSansBold, T.fs15, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                       can ? ink : ink3, "SPLIT");
        }
        const uint8_t* o = ev.rack_pad[sel];
        const bool has = (ev.rack_have >> sel) & 1u;
        for (int k = 0; k < kRackCells; ++k) {
            const Rect c = rack_cell(k);
            static const char* const kName[kRackCells] = {"TUNE", "LEVEL", "PAN", "DECAY", "CHOKE", "PLAY", "START"};
            char v[24] = "\xE2\x80\x94";
            if (has) {
                const int tune = int8_t(o[0]), level = int8_t(o[2]), pan = int8_t(o[3]), flags = o[5] ;
                switch (k) {
                case 0: std::snprintf(v, sizeof v, "%+d", tune); break;
                case 1: std::snprintf(v, sizeof v, "%+d dB", level); break;
                case 2:
                    if (pan == 0) std::snprintf(v, sizeof v, "C");
                    else std::snprintf(v, sizeof v, "%c%d", pan < 0 ? 'L' : 'R', pan < 0 ? -pan : pan);
                    break;
                case 3:
                    if (o[4] == 0) std::snprintf(v, sizeof v, "OFF");
                    else std::snprintf(v, sizeof v, "%d", int(o[4]));
                    break;
                case 4:
                    if ((flags & kPadChokeMask) == 0) std::snprintf(v, sizeof v, "-");
                    else std::snprintf(v, sizeof v, "%d", flags & kPadChokeMask);
                    break;
                case 5: std::snprintf(v, sizeof v, "%s", (flags & kPadReverse) ? "REVERSE" : (flags & kPadGate) ? "GATE" : "ONE SHOT"); break;
                default: std::snprintf(v, sizeof v, "%d", int(o[6])); break;
                }
            }
            if (k) g.vrule(c.x, c.y + U, c.h - 2 * U, faint);
            g.legend(c.x + 2 * U, c.y + 2 * U, kName[k], ink3);
            g.text_fit(c.x + 2 * U, c.b() - 2 * U, c.w - 4 * U, kMonoBold, T.fs17, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, has ? ink : ink3, v);
            if (has) {
                g.text_cap(c.x + U * .5f, c.cy() - cap * .5f, kMono, T.fs11, NVG_ALIGN_LEFT, faint, "-");
                g.text_cap(c.r() - U * .5f, c.cy() - cap * .5f, kMono, T.fs11, NVG_ALIGN_RIGHT, faint, "+");
            }
        }
        if (rack_hit_ >= 0) {
            const Rect r = rack_hit_ < 16 ? rack_tile(rack_hit_) : rack_cell((rack_hit_ - 16) / 2);
            g.hand(r.x + 1, r.y + 1, r.w - 2, r.h - 2, 1.f, -3, T.hand_arm + 2, hex(T.light));
        }
    }

    // The SAMPLES key at the right of a sample machine's head (the whole row tall): the browser's
    // sample level on the track; reversed while the browser is up, the hand while pressed.
    void draw_samples_key(Frame& f) {
        Gfx& g = f.g;
        const float U = T.grid_unit;
        const NVGcolor ink = hex(T.text), ink3 = hex(T.text3);
        const Rect key = samples_key();
        g.vrule(key.x, key.y, key.h);
        const bool open = psheet::open(f.m.ev);
        if (open) g.reversed(key.x + 1, key.y, key.w - 1, key.h);
        else {
            g.rect(key.x + 1, key.y, key.w - 1, key.h, hex(T.field));
            g.frame(key.x + U, key.y + U, key.w - 2 * U, key.h - 2 * U, T.rule_w, ink3);
        }
        const NVGcolor kc = open ? hex(T.ink) : ink;
        const float ww = g.measure(kSansBold, T.fs15, "SAMPLES");
        const float kx = key.cx() - (ww + 2 * U) * .5f;
        g.text_cap(kx, key.cy() - T.fs15 * T.cap_h * .5f, kSansBold, T.fs15, NVG_ALIGN_LEFT, kc, "SAMPLES");
        const float tx = kx + ww + U + U * .5f, ty = key.cy(), hw = U * .75f;
        nvgBeginPath(f.vg);
        nvgMoveTo(f.vg, tx - hw * .5f, ty - hw);
        nvgLineTo(f.vg, tx + hw * .5f, ty);
        nvgLineTo(f.vg, tx - hw * .5f, ty + hw);
        nvgClosePath(f.vg);
        nvgFillColor(f.vg, kc);
        nvgFill(f.vg);
        if (samples_down_) g.hand(key.x + 1, key.y + 1, key.w - 2, key.h - 2, 1.f, -3, T.hand_arm + 2, hex(T.light));
    }

    // A section's legend row in the machine columns: the legend left, a reading right.
    void sect_head(Gfx& g, const Rect& s, float top, const char* l, const char* rt, NVGcolor rc) {
        const float U = T.grid_unit, cap = T.fs_legend * T.cap_h;
        if (s.y > top) g.hrule(s.x, s.y, s.w);
        g.legend(s.x + 2 * U, s.y + (T.snd_head_h - cap) * .5f, l);
        if (rt) g.legend(s.r() - 2 * U, s.y + (T.snd_head_h - cap) * .5f, rt, rc, NVG_ALIGN_RIGHT);
    }
    // A parameter's value on its curve (Hz, Ms: lo * 2^(oct * v)), by name; `dflt` without one.
    float preal(const Model& m, const char* name, float dflt) {
        const int p = find_param(m, name);
        if (p < 0) return dflt;
        const ParamDef& d = param_def(MachineId(m.ev.tracks[m.ev.selected_track].machine), p);
        return mview::curve(d.lo, d.oct, m.ev.params[p].value);
    }
    // A dashed horizontal rule (a stored or target value on a plot): U-long dashes.
    void dash_h(Gfx& g, float x, float y, float w, NVGcolor c) {
        const float U = T.grid_unit;
        for (float d = 0; d < w; d += 2 * U) g.rect(Gfx::snap(x + d), Gfx::snap(y), std::min(U, w - d), T.rule_w, c);
    }

    // GRAIN (18-grain.md, GR3): the head names the file (zone 1) with the SAMPLES key; THE FILE
    // shows where grains start, POSITION as a needle in the track colour and SPRAY's range round it
    // (wrapping at the ends, as the machine wraps), SCAN in words; GRAINS one stream's launches
    // over a short lane, each grain its WINDOW's shape SIZE long, SPRAY loosening the timing, and how
    // many sound at once; CLOUD where grains land (SPREAD across, PITCH RND up); STREAM the note's
    // ATTACK and RELEASE with PLAY. No waveform, stream places or live grains: the view has none.
    void draw_panel_grain(Frame& f, NVGcolor tc) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const EngineView& ev = m.ev;
        const float U = T.grid_unit, cap = T.fs_legend * T.cap_h;
        const NVGcolor ink = hex(T.text), ink2 = hex(T.text2), ink3 = hex(T.text3), warn = hex(T.warn), faint = hex(T.rule_faint);
        const Rect a = picker_area();
        const int t = ev.selected_track, nz = mbrowse::zones(ev, t);
        const bool missing = nz > 0 && mbrowse::zone_missing(ev, 0);
        // The head: SAMPLE, the file's name (or why it is silent), the SAMPLES key.
        draw_samples_key(f);
        {
            const float kw = samples_key().w;
            float lx = a.x + 2 * U + g.legend(a.x + 2 * U, a.y + U + 2, "SAMPLE");
            if (missing) g.legend(lx + U, a.y + U + 2, "MISSING ON THE CARD: SILENT", warn);
            else if (!nz) g.legend(lx + U, a.y + U + 2, "SILENT", ink2);
            char nm[kSampleEntryLen];
            std::snprintf(nm, sizeof nm, "%s", nz ? ev.sample_zone_name[0] : "NO SAMPLE");
            if (char* dot = std::strrchr(nm, '.')) if (!strcasecmp(dot, ".wav")) *dot = 0;
            g.text_fit(a.x + 2 * U, a.y + T.snd_zone_head_h - 2 * U, a.w - kw - 4 * U, kSansBold, T.fs22,
                       NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, missing ? warn : nz ? ink : ink3, nm);
        }
        const float body = a.y + T.snd_zone_head_h, low_h = T.snd_mach_low_h;
        const float rest = a.b() - low_h - body, file_h = std::floor(rest * .56f);
        const Rect fr{a.x, body, a.w, file_h}, gr{a.x, fr.b(), a.w, rest - file_h}, lr{a.x, gr.b(), a.w, low_h};
        // THE FILE.
        const float pos = pval(m, "POSITION", 0.f), spray = pval(m, "SPRAY", 0.f);
        const float scan = mview::grain_scan(pval(m, "SCAN", .5f));
        char words[48], line[72];
        mview::scan_words(scan, words, sizeof words);
        std::snprintf(line, sizeof line, "SCAN %s", words);
        sect_head(g, fr, a.y, "THE FILE", line, std::fabs(scan) < .005f ? ink : ink2);
        const Rect fld{fr.x + 2 * U, fr.y + T.snd_head_h, fr.w - 4 * U, fr.h - T.snd_head_h - 3 * U};
        g.rect(fld.x, fld.y, fld.w, fld.h, hex(T.field));
        for (int i = 1; i < 4; ++i) g.vrule(Gfx::snap(fld.x + fld.w * float(i) / 4.f), fld.y, fld.h, faint);
        g.hrule(fld.x, Gfx::snap(fld.cy()), fld.w, faint);
        g.hrule(fld.x, fld.b(), fld.w, hex(T.rule));
        static const char* kPct[3] = {"0", "50 %", "100 %"};
        for (int i = 0; i < 3; ++i)
            g.text_cap(fld.x + fld.w * float(i) * .5f, fld.b() + U, kMono, T.fs11,
                       i == 0 ? NVG_ALIGN_LEFT : i == 1 ? NVG_ALIGN_CENTER : NVG_ALIGN_RIGHT, ink3, kPct[i]);
        mview::Span sp[2];
        const int ns = nz ? mview::spray_spans(pos, spray, sp) : 0;
        for (int i = 0; i < ns; ++i) {
            const float x0 = Gfx::snap(fld.x + fld.w * sp[i].lo), x1 = Gfx::snap(fld.x + fld.w * sp[i].hi);
            g.rect(x0, fld.y, std::max(T.rule_w, x1 - x0), fld.h, scale_alpha(ink, .2f));
            if (sp[i].lo > 0.f) g.vrule(x0, fld.y, fld.h, ink2);
            if (sp[i].hi < 1.f) g.vrule(x1, fld.y, fld.h, ink2);
        }
        {
            const float px = Gfx::snap(fld.x + fld.w * pos);
            g.rect(px - 1, fld.y, T.scale_needle_w, fld.h, nz ? tc : ink3);
            // SCAN: an arrow from the needle the way the place moves, as long as it is fast.
            if (nz && std::fabs(scan) >= .005f) {
                const float len = std::max(2 * U, fld.w * .25f * std::fabs(scan)), d = scan > 0 ? 1.f : -1.f;
                const float ay = Gfx::snap(fld.y + fld.h * .25f), tip = px + d * len, hw = U * .75f;
                g.rect(std::min(px, tip), ay, std::fabs(tip - px), T.rule_heavy, ink);
                nvgBeginPath(vg);
                nvgMoveTo(vg, tip + d * hw, ay + T.rule_heavy * .5f);
                nvgLineTo(vg, tip - d * hw * .5f, ay + T.rule_heavy * .5f - hw);
                nvgLineTo(vg, tip - d * hw * .5f, ay + T.rule_heavy * .5f + hw);
                nvgClosePath(vg);
                nvgFillColor(vg, ink);
                nvgFill(vg);
            }
            char pt[24];
            std::snprintf(pt, sizeof pt, "POS %d %%", int(std::lround(pos * 100.f)));
            const float tw = g.measure(kMono, T.fs11, pt);
            const bool left = px + U + tw > fld.r() - U;
            g.text_cap(left ? px - U : px + U, fld.b() - U - T.fs11 * T.cap_h, kMono, T.fs11, left ? NVG_ALIGN_RIGHT : NVG_ALIGN_LEFT,
                       nz ? ink : ink3, pt);
        }
        // GRAINS: one stream's launches over the lane.
        const float size_s = preal(m, "SIZE", 100.f) * .001f, dens = preal(m, "DENSITY", 20.f);
        const int win = mview::index_by_name(ptext(m, "WINDOW"), mview::kWindowNames, mview::kGrainWindows, pval(m, "WINDOW", 0.f));
        const int play = mview::index_by_name(ptext(m, "PLAY"), mview::kPlayNames, mview::kGrainPlays, pval(m, "PLAY", 0.f));
        {
            std::snprintf(line, sizeof line, "%s  \xC2\xB7  %s  \xC2\xB7  %.1f AT ONCE", ptext(m, "SIZE"), ptext(m, "DENSITY"),
                          double(mview::overlap(size_s, dens)));
            sect_head(g, gr, a.y, "GRAINS", line, ink2);
            g.legend(gr.x + 2 * U + g.measure(kLegend, T.fs_legend, "GRAINS") + 3 * U, gr.y + (T.snd_head_h - cap) * .5f,
                     mview::kWindowNames[win], ink);
            const Rect ln{gr.x + 2 * U, gr.y + T.snd_head_h + U, gr.w - 4 * U, gr.h - T.snd_head_h - 4 * U};
            const float span = mview::lane_span(size_s, dens);
            float st[48];
            const int n = mview::grain_starts(dens, spray, span, st, 48);
            constexpr int kPts = 24;
            for (int k = 0; k < n; ++k) {
                const float x0 = ln.x + ln.w * st[k] / span, gw = ln.w * size_s / span;
                nvgBeginPath(vg);
                nvgMoveTo(vg, x0, ln.b());
                for (int i = 1; i <= kPts; ++i) {
                    const float u = float(i) / float(kPts), x = x0 + gw * u;
                    if (x > ln.r()) { nvgLineTo(vg, ln.r(), ln.b() - ln.h * mview::window_at(mview::Window(win), (ln.r() - x0) / gw)); break; }
                    nvgLineTo(vg, x, ln.b() - ln.h * mview::window_at(mview::Window(win), u));
                }
                nvgLineTo(vg, std::min(x0 + gw, ln.r()), ln.b());
                nvgClosePath(vg);
                nvgFillColor(vg, scale_alpha(ink, .08f));
                nvgFill(vg);
                nvgStrokeColor(vg, k == 0 ? ink : ink2);
                nvgStrokeWidth(vg, k == 0 ? T.rule_heavy : T.rule_w);
                nvgStroke(vg);
            }
            g.hrule(ln.x, ln.b(), ln.w, hex(T.rule));
            char sp_t[16];
            if (span < 1.f) std::snprintf(sp_t, sizeof sp_t, "%d ms", int(std::lround(span * 1000.f)));
            else std::snprintf(sp_t, sizeof sp_t, "%.1f s", double(span));
            g.text_cap(ln.x, ln.b() + U, kMono, T.fs11, NVG_ALIGN_LEFT, ink3, "NOTE");
            g.text_cap(ln.r(), ln.b() + U, kMono, T.fs11, NVG_ALIGN_RIGHT, ink3, sp_t);
            if (mview::play_reverse(play)) g.text_cap(ln.cx(), ln.b() + U, kMono, T.fs11, NVG_ALIGN_CENTER, ink2, "EACH GRAIN READ BACKWARDS");
        }
        // CLOUD (left half) and STREAM (right half).
        const Rect cl{lr.x, lr.y, lr.w * .5f, lr.h}, sr{lr.x + lr.w * .5f, lr.y, lr.w * .5f, lr.h};
        g.hrule(lr.x, lr.y, lr.w);
        g.vrule(Gfx::snap(sr.x), lr.y + 1, lr.h - 1);
        {
            const float pr = pval(m, "PITCH RND", 0.f), semis = 12.f * pr * pr, spread = pval(m, "SPREAD", 0.f);
            std::snprintf(line, sizeof line, "\xC2\xB1%.1f ST", double(semis));
            sect_head(g, cl, lr.y, "CLOUD", line, ink2);
            const Rect pl{cl.x + 2 * U, cl.y + T.snd_head_h + U, cl.w - 4 * U, cl.h - T.snd_head_h - 4 * U};
            g.rect(pl.x, pl.y, pl.w, pl.h, hex(T.field));
            g.vrule(Gfx::snap(pl.cx()), pl.y, pl.h, faint);
            g.hrule(pl.x, Gfx::snap(pl.cy()), pl.w, faint);
            // The range grains land in: SPREAD across (pan +-u), PITCH RND up and down (+-12 u^2 st
            // of +-12 full scale), and a cloud of repeatable draws in it.
            const float rw = std::max(T.rule_w, pl.w * .5f * spread), rh = std::max(T.rule_w, pl.h * .5f * semis / 12.f);
            g.frame(Gfx::snap(pl.cx() - rw), Gfx::snap(pl.cy() - rh), Gfx::snap(2 * rw), Gfx::snap(2 * rh), T.rule_w, ink2);
            const float dot = T.scale_needle_w + 1;
            for (uint32_t k = 0; k < 40; ++k) {
                const float dx = mview::hash_unit(k * 2 + 7) * rw, dy = mview::hash_unit(k * 2 + 8) * rh;
                g.rect(Gfx::snap(pl.cx() + dx - dot * .5f), Gfx::snap(pl.cy() + dy - dot * .5f), dot, dot, ink);
            }
            g.text_cap(pl.x, pl.b() + U, kMono, T.fs11, NVG_ALIGN_LEFT, ink3, "L");
            g.text_cap(pl.r(), pl.b() + U, kMono, T.fs11, NVG_ALIGN_RIGHT, ink3, "R");
            std::snprintf(line, sizeof line, "SPREAD %s", ptext(m, "SPREAD"));
            g.text_cap(pl.cx(), pl.b() + U, kMono, T.fs11, NVG_ALIGN_CENTER, ink3, line);
        }
        {
            const bool hold = mview::play_hold(play);
            sect_head(g, sr, lr.y, "STREAM", mview::kPlayNames[play], ink);
            const Rect ep{sr.x + 2 * U, sr.y + T.snd_head_h + U, sr.w - 4 * U, sr.h - T.snd_head_h - 4 * U};
            const float at = pval(m, "ATTACK", .3f), rl = pval(m, "RELEASE", .4f);
            const float wa = .05f + at * .9f, wr = .1f + rl * .9f, wh = .6f, tot = wa + wh + wr;
            const float x1 = ep.x + ep.w * wa / tot, x2 = x1 + ep.w * wh / tot;
            auto path = [&] {
                nvgBeginPath(vg);
                nvgMoveTo(vg, ep.x, ep.b());
                nvgLineTo(vg, x1, ep.y);
                nvgLineTo(vg, x2, ep.y);
                nvgBezierTo(vg, x2 + (ep.r() - x2) * .3f, ep.y + ep.h * .9f, x2 + (ep.r() - x2) * .5f, ep.b(), ep.r(), ep.b());
            };
            path();
            nvgClosePath(vg);
            nvgFillColor(vg, hex(T.field));
            nvgFill(vg);
            path();
            nvgStrokeColor(vg, ink);
            nvgStrokeWidth(vg, T.rule_heavy);
            nvgStroke(vg);
            g.hrule(ep.x, ep.b(), ep.w, hex(T.rule));
            g.text_cap(ep.x, ep.b() + U, kMono, T.fs11, NVG_ALIGN_LEFT, ink3, "A");
            g.text_cap((x1 + x2) * .5f, ep.b() + U, kMono, T.fs11, NVG_ALIGN_CENTER, ink3, hold ? "UNTIL STOP" : "THE NOTE");
            g.text_cap(ep.r(), ep.b() + U, kMono, T.fs11, NVG_ALIGN_RIGHT, ink3, "R");
        }
    }

    // FM4 (19-fm4-wave.md §3): ALGORITHM draws the wiring, operator 1 at the note and 2-4 with
    // their RATIO, each modulator above what it modulates, the carriers on the OUT rule (framed
    // heavy), operator 4's feedback loop (quiet at 0); then the shared INDEX envelope (INDEX its
    // peak, MOD DECAY its fall; MOD ATTACK and MOD SUS are the voice's, not in the view, so the
    // default's instant rise and fall to 0) beside the amp envelope.
    void draw_panel_fm4(Frame& f) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const float U = T.grid_unit;
        const NVGcolor ink = hex(T.text), ink2 = hex(T.text2), ink3 = hex(T.text3), faint = hex(T.rule_faint);
        const Rect a = picker_area();
        const int al = mview::fm_algo(ptext(m, "ALGO"), pval(m, "ALGO", 0.f));
        const mview::FmAlgo& A = mview::kFmAlgo[al];
        const int nc = mview::fm_carriers(al);
        const Rect dr{a.x, a.y, a.w, a.h - T.snd_mach_low_h}, lr{a.x, dr.b(), a.w, T.snd_mach_low_h};
        char line[48];
        std::snprintf(line, sizeof line, "%s  \xC2\xB7  %d CARRIER%s", mview::kFmAlgoNames[al], nc, nc == 1 ? "" : "S");
        sect_head(g, dr, a.y, "ALGORITHM", line, ink);
        // The diagram: the carriers on row 0 over the OUT rule, each row as tall as four fill the
        // area (so the boxes keep their size from one algorithm to the next), the rows used centred.
        const float ow = T.snd_fm_op_w, oh = T.snd_fm_op_h;
        const float top = dr.y + T.snd_head_h + 2 * U, bot = dr.b() - 3 * U;
        const float pitch = std::max(oh + 2 * U, (bot - top - 2 * U) / 4.f);
        const float out_y = Gfx::snap(std::min(bot, top + (bot - top + float(mview::fm_rows(al)) * pitch) * .5f));
        auto box = [&](int i) {
            const float cx = dr.x + 2 * U + (dr.w - 4 * U) * float(A.x[i]) / 8.f;
            const float y = out_y - 2 * U - oh - pitch * float(A.row[i]);
            return Rect{Gfx::snap(cx - ow * .5f), Gfx::snap(y), ow, oh};
        };
        g.hrule(dr.x + 2 * U, out_y, dr.w - 4 * U, ink, T.rule_heavy);
        g.text_cap(dr.x + 2 * U, out_y + U, kMono, T.fs11, NVG_ALIGN_LEFT, ink3, "OUT");
        // The wires first, under the boxes: modulator bottom to its target's top, carrier to OUT.
        for (int i = 0; i < mview::kFmOps; ++i) {
            const Rect b = box(i);
            if (mview::fm_is_carrier(al, i)) g.vrule(Gfx::snap(b.cx()), b.b(), out_y - b.b(), ink);
            for (int j = 0; j < mview::kFmOps; ++j) {
                if (!(A.mods[i] >> j & 1)) continue;
                const Rect s = box(j);
                // Each wire lands on the target's top on its own side, so two into one stay apart.
                const float tx = b.cx() + std::clamp(s.cx() - b.cx(), -ow / 3, ow / 3);
                g.line(s.cx(), s.b(), tx, b.y, T.rule_heavy, ink2);
                const float hw = U * .6f;
                nvgBeginPath(vg);   // the arrowhead on the target's top, along the wire
                const float dx = tx - s.cx(), dy = b.y - s.b(), l = std::max(1.f, std::sqrt(dx * dx + dy * dy));
                const float ux = dx / l, uy = dy / l;
                nvgMoveTo(vg, tx, b.y);
                nvgLineTo(vg, tx - ux * 2 * hw - uy * hw, b.y - uy * 2 * hw + ux * hw);
                nvgLineTo(vg, tx - ux * 2 * hw + uy * hw, b.y - uy * 2 * hw - ux * hw);
                nvgClosePath(vg);
                nvgFillColor(vg, ink2);
                nvgFill(vg);
            }
        }
        // Operator 4's feedback: a loop over its right side, quiet while FEEDBACK is 0.
        {
            const Rect b = box(mview::kFmFeedbackOp);
            const float fb = pval(m, "FEEDBACK", 0.f);
            const NVGcolor c = fb > .005f ? ink : ink3;
            const float x0 = b.r(), x1 = b.r() + 1.5f * U, y0 = b.cy(), y1 = b.y - U;
            nvgBeginPath(vg);
            nvgMoveTo(vg, x0, y0);
            nvgLineTo(vg, x1, y0);
            nvgLineTo(vg, x1, y1);
            nvgLineTo(vg, b.cx() + U, y1);
            nvgLineTo(vg, b.cx() + U, b.y);
            nvgStrokeColor(vg, c);
            nvgStrokeWidth(vg, T.rule_w);
            nvgStroke(vg);
            std::snprintf(line, sizeof line, "FB %s", ptext(m, "FEEDBACK"));
            g.text_cap(x1, y1 - U * .5f - T.fs11 * T.cap_h, kMono, T.fs11, NVG_ALIGN_RIGHT, c, line);
        }
        static const char* kRatio[4] = {nullptr, "RATIO A", "RATIO B", "RATIO C"};
        for (int i = 0; i < mview::kFmOps; ++i) {
            const Rect b = box(i);
            const bool car = mview::fm_is_carrier(al, i);
            g.rect(b.x, b.y, b.w, b.h, hex(car ? T.field : T.bg));
            g.frame(b.x, b.y, b.w, b.h, car ? T.rule_heavy : T.rule_w, car ? ink : ink2);
            char n[16];
            std::snprintf(n, sizeof n, "%d", i + 1);
            g.text(b.cx(), b.cy() + T.fs20 * T.cap_h * .5f, kMonoBold, T.fs20, NVG_ALIGN_CENTER | NVG_ALIGN_BASELINE, ink, n);
            const char* r = i ? ptext(m, kRatio[i]) : "x1";
            // The ratio beside the box at its foot, on the side machine_views.hpp picks.
            const bool lft = mview::fm_label_left(al, i);
            const float fs = mview::fm_label_between(al, i) ? T.fs11 : T.fs13, gap = U * .5f;
            g.text_cap(lft ? b.x - gap : b.r() + gap, b.b() - fs * T.cap_h, kMono, fs, lft ? NVG_ALIGN_RIGHT : NVG_ALIGN_LEFT,
                       i ? ink : ink2, r[0] ? r : "\xE2\x80\x94");
        }
        (void)faint;
        // INDEX envelope (left half) and the amp envelope (right half).
        const Rect ir{lr.x, lr.y, lr.w * .5f, lr.h}, er{lr.x + lr.w * .5f, lr.y, lr.w * .5f, lr.h};
        g.hrule(lr.x, lr.y, lr.w);
        g.vrule(Gfx::snap(er.x), lr.y + 1, lr.h - 1);
        {
            std::snprintf(line, sizeof line, "%s", ptext(m, "INDEX"));
            sect_head(g, ir, lr.y, "INDEX ENVELOPE", line, ink2);
            const Rect ep{ir.x + 2 * U, ir.y + T.snd_head_h + U, ir.w - 4 * U, ir.h - T.snd_head_h - 4 * U};
            const float peak = pval(m, "INDEX", .5f), d = pval(m, "MOD DECAY", .5f);
            const float py = ep.b() - ep.h * std::clamp(peak, 0.f, 1.f), xd = ep.x + ep.w * (.1f + .85f * d);
            auto path = [&] {
                nvgBeginPath(vg);
                nvgMoveTo(vg, ep.x, ep.b());
                nvgLineTo(vg, ep.x, py);
                nvgBezierTo(vg, ep.x + (xd - ep.x) * .25f, ep.b() - (ep.b() - py) * .25f, ep.x + (xd - ep.x) * .5f, ep.b(), xd, ep.b());
                nvgLineTo(vg, ep.r(), ep.b());
            };
            path();
            nvgClosePath(vg);
            nvgFillColor(vg, hex(T.field));
            nvgFill(vg);
            path();
            nvgStrokeColor(vg, ink);
            nvgStrokeWidth(vg, T.rule_heavy);
            nvgStroke(vg);
            g.hrule(ep.x, ep.b(), ep.w, hex(T.rule));
            const float sq = T.scale_saved - 2;
            g.rect(Gfx::snap(ep.x - sq * .5f), Gfx::snap(py - sq * .5f), sq, sq, ink);
            g.text_cap(ep.x, ep.b() + U, kMono, T.fs11, NVG_ALIGN_LEFT, ink3, "PEAK");
            std::snprintf(line, sizeof line, "DECAY %s", ptext(m, "MOD DECAY"));
            g.text_cap(ep.r(), ep.b() + U, kMono, T.fs11, NVG_ALIGN_RIGHT, ink3, line);
        }
        draw_env(f, er, lr.y);
    }

    // WAVE MONO and WAVE POLY (19-fm4-wave.md §2): the table's name and number; SCAN as the
    // table position over two cycles of SCAN RATE after a note, the 16 frames up the side,
    // POSITION as a rule in the track colour and SCAN END dashed, the travel in ink (OFF: the
    // position stays); WARP's phase bend beside DETUNE; the amp envelope. The frames' shapes and
    // each voice's place are not in the view.
    void draw_panel_wave(Frame& f, NVGcolor tc) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const float U = T.grid_unit, cap = T.fs_legend * T.cap_h;
        const NVGcolor ink = hex(T.text), ink2 = hex(T.text2), ink3 = hex(T.text3), faint = hex(T.rule_faint);
        const Rect a = picker_area();
        const Rect tr{a.x, a.y, a.w, T.snd_head_h + 5 * U};
        const Rect sr{a.x, tr.b(), a.w, a.h - tr.h - T.snd_mach_low_h}, lr{a.x, sr.b(), a.w, T.snd_mach_low_h};
        // The table.
        {
            const int p = find_param(m, "TABLE");
            char num[40];
            std::snprintf(num, sizeof num, "TABLE %d / %d", p >= 0 ? param_index(param_def(MachineId(m.ev.tracks[m.ev.selected_track].machine), p), m.ev.params[p].value) + 1 : 0,
                          mview::kWaveTables);
            sect_head(g, tr, a.y, "WAVETABLE", num, ink2);
            const char* tn = ptext(m, "TABLE");
            g.text_fit(tr.x + 2 * U, tr.b() - 2 * U, tr.w - 4 * U, kSansBold, T.fs30, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink,
                       tn[0] ? tn : "\xE2\x80\x94");
        }
        // SCAN.
        const mview::Scan mode = mview::scan_mode(ptext(m, "SCAN"), pval(m, "SCAN", 0.f));
        const float pos = pval(m, "POSITION", 0.f), end = pval(m, "SCAN END", 1.f);
        {
            char line[48];
            if (mode == mview::Scan::Off) std::snprintf(line, sizeof line, "OFF: THE POSITION STAYS");
            else std::snprintf(line, sizeof line, "%s  \xC2\xB7  %s A CYCLE", ptext(m, "SCAN"), ptext(m, "SCAN RATE"));
            sect_head(g, sr, a.y, "SCAN", line, mode == mview::Scan::Off ? ink3 : ink);
            const float fx = 4 * U;   // the frame axis' numerals
            const Rect pl{sr.x + 2 * U + fx, sr.y + T.snd_head_h + U, sr.w - 4 * U - fx - 4 * U, sr.h - T.snd_head_h - 4 * U};
            g.rect(pl.x, pl.y, pl.w, pl.h, hex(T.field));
            auto ypos = [&](float v) { return pl.b() - pl.h * std::clamp(v, 0.f, 1.f); };
            // The 16 frames up the left: a tick each, numerals at 1, 8 and 16.
            for (int i = 0; i < mview::kWaveFrames; ++i) {
                const float y = Gfx::snap(ypos(float(i) / float(mview::kWaveFrames - 1)));
                const bool major = i == 0 || i == 7 || i == mview::kWaveFrames - 1;
                g.rect(pl.x - (major ? T.scale_major : T.scale_minor), y, major ? T.scale_major : T.scale_minor, T.rule_w, ink3);
                if (major) {
                    char n[16];
                    std::snprintf(n, sizeof n, "%d", i + 1);
                    g.text_cap(pl.x - T.scale_major - U * .5f, y - T.fs11 * T.cap_h * .5f, kMono, T.fs11, NVG_ALIGN_RIGHT, ink3, n);
                }
            }
            g.vrule(Gfx::snap(pl.cx()), pl.y, pl.h, faint);   // one cycle
            g.hrule(pl.x, pl.b(), pl.w, hex(T.rule));
            // POSITION and SCAN END, then the travel.
            const float py = Gfx::snap(ypos(pos)), ey = Gfx::snap(ypos(end));
            g.rect(pl.x, py, pl.w, T.rule_w, tc);
            g.text_cap(pl.r() + U * .5f, py - T.fs11 * T.cap_h * .5f, kMono, T.fs11, NVG_ALIGN_LEFT, ink, "POS");
            if (mode != mview::Scan::Off) {
                dash_h(g, pl.x, ey, pl.w, ink2);
                if (std::fabs(ey - py) >= T.fs11) g.text_cap(pl.r() + U * .5f, ey - T.fs11 * T.cap_h * .5f, kMono, T.fs11, NVG_ALIGN_LEFT, ink2, "END");
            }
            constexpr int kPts = 120;
            nvgBeginPath(vg);
            for (int i = 0; i <= kPts; ++i) {
                const float ph = 2.f * float(i) / float(kPts);
                const float x = pl.x + pl.w * float(i) / float(kPts), y = ypos(mview::scan_position(mode, pos, end, ph));
                if (i == 0) nvgMoveTo(vg, x, y); else nvgLineTo(vg, x, y);
            }
            nvgStrokeColor(vg, mode == mview::Scan::Off ? ink2 : ink);
            nvgStrokeWidth(vg, T.rule_heavy);
            nvgLineJoin(vg, NVG_MITER);
            nvgStroke(vg);
            g.text_cap(pl.x, pl.b() + U, kMono, T.fs11, NVG_ALIGN_LEFT, ink3, "NOTE");
            if (mode != mview::Scan::Off) {
                g.text_cap(pl.cx(), pl.b() + U, kMono, T.fs11, NVG_ALIGN_CENTER, ink3, ptext(m, "SCAN RATE"));
                if (mview::scan_once(mode)) g.text_cap(pl.r(), pl.b() + U, kMono, T.fs11, NVG_ALIGN_RIGHT, ink3, "ONCE A NOTE");
            }
        }
        // WARP and DETUNE (left half), the amp envelope (right half).
        const Rect wr{lr.x, lr.y, lr.w * .5f, lr.h}, er{lr.x + lr.w * .5f, lr.y, lr.w * .5f, lr.h};
        g.hrule(lr.x, lr.y, lr.w);
        g.vrule(Gfx::snap(er.x), lr.y + 1, lr.h - 1);
        {
            const float warp = pval(m, "WARP", 0.f);
            sect_head(g, wr, lr.y, "WARP", ptext(m, "WARP"), ink2);
            const float sz = wr.h - T.snd_head_h - 3 * U;
            const Rect sq{wr.x + 2 * U, wr.y + T.snd_head_h + U, sz, sz};
            g.rect(sq.x, sq.y, sq.w, sq.h, hex(T.field));
            g.line(sq.x, sq.b(), sq.r(), sq.y, T.rule_w, faint);   // no bend
            nvgBeginPath(vg);
            for (int i = 0; i <= 32; ++i) {
                const float u = float(i) / 32.f, x = sq.x + sq.w * u, y = sq.b() - sq.h * mview::warp_phase(warp, u);
                if (i == 0) nvgMoveTo(vg, x, y); else nvgLineTo(vg, x, y);
            }
            nvgStrokeColor(vg, ink);
            nvgStrokeWidth(vg, T.rule_heavy);
            nvgStroke(vg);
            g.frame(sq.x, sq.y, sq.w, sq.h, T.rule_w, hex(T.rule));
            // DETUNE: a second reader split round the pitch.
            const float dx = sq.r() + 2 * U;
            g.legend(dx, sq.y, "DETUNE");
            const char* dt = ptext(m, "DETUNE");
            g.text(dx, sq.y + cap + 2 * U + T.fs22 * T.cap_h, kSansBold, T.fs22, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                   pval(m, "DETUNE", 0.f) > .005f ? ink : ink3, dt[0] ? dt : "\xE2\x80\x94");
            g.legend(dx, sq.b() - cap, pval(m, "DETUNE", 0.f) > .005f ? "TWO READERS, SPLIT" : "ONE READER", ink3);
        }
        draw_env(f, er, lr.y);
    }

    // The preset row: PRESET, its place in the list and MODIFIED (the D4 hollow box: the sound is not
    // the preset any more), the name; on the right a key, BROWSE with a chevron (reversed OPEN while
    // the browser is up on this track). The whole row is the target; pressed: the hand.
    void draw_panel_preset(Frame& f, float kw) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const EngineView& ev = f.m.ev;
        const float U = T.grid_unit;
        const Rect pr = preset_rect();
        const NVGcolor ink = hex(T.text), ink3 = hex(T.text3);
        g.hrule(pr.x, pr.b(), pr.w);
        const float ly = pr.y + 2 * U - 2;
        float lx = pr.x + 2 * U + g.legend(pr.x + 2 * U, ly, "PRESET");
        char cnt[24];
        psheet::counter(ev, cnt, sizeof cnt);
        if (psheet::current(ev) >= 0) lx += U + g.legend(lx + U, ly, cnt, ink3);
        if (ev.preset_modified && psheet::current(ev) >= 0) {
            const float sb = T.scale_saved, cap = T.fs_legend * T.cap_h, by = Gfx::snap(ly + (cap - sb) * .5f), bx = Gfx::snap(lx + 2 * U);
            g.frame(bx, by, sb, sb, T.rule_w, ink);
            g.legend(bx + sb + U, ly, "MODIFIED", ink);
        }
        char nm[kPresetNameLen + 1] = {};
        std::snprintf(nm, sizeof nm, "%.*s", int(kPresetNameLen - 1), ev.preset_name);
        g.text_fit(pr.x + 2 * U, pr.y + 4 * U + T.fs22 * T.cap_h, pr.w - kw - 4 * U, kSansBold, T.fs22,
                   NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, nm[0] ? ink : ink3, nm[0] ? nm : "NONE");
        const bool open = psheet::open(ev);
        const Rect key{pr.r() - kw, pr.y + 1, kw, pr.h - 1};
        g.vrule(key.x, key.y, key.h);
        if (open) g.reversed(key.x + 1, key.y, key.w - 1, key.h);
        else {
            g.rect(key.x + 1, key.y, key.w - 1, key.h, hex(T.field));
            g.frame(key.x + U, key.y + U, key.w - 2 * U, key.h - 2 * U, T.rule_w, hex(T.text3));
        }
        const NVGcolor kc = open ? hex(T.ink) : ink;
        const char* word = open ? "OPEN" : "BROWSE";
        const float ww = g.measure(kSansBold, T.fs15, word);
        const float cx = key.cx() - (ww + 2 * U) * .5f, ky = key.cy() - T.fs15 * T.cap_h * .5f;
        g.text_cap(cx, ky, kSansBold, T.fs15, NVG_ALIGN_LEFT, kc, word);
        // The chevron points right: the list opens over the page.
        const float tx = cx + ww + U + U * .5f, ty = key.cy(), hw = U * .75f;
        nvgBeginPath(vg);
        nvgMoveTo(vg, tx - hw * .5f, ty - hw);
        nvgLineTo(vg, tx + hw * .5f, ty);
        nvgLineTo(vg, tx - hw * .5f, ty + hw);
        nvgClosePath(vg);
        nvgFillColor(vg, kc);
        nvgFill(vg);
        if (preset_down_) g.hand(pr.x + 1, pr.y + 1, pr.w - 1, pr.h - 1, 1.f, -3, T.hand_arm + 2, hex(T.light));
    }

    // The project's step pool running low (pool_free, EngineView v23): a quiet ruled chip at the
    // title row's right, in the warn ink the header's CPU uses (full ink, not amber: nothing waits);
    // STEP MEMORY FULL at 0, where new steps are refused. Returns its width.
    float draw_pool_chip(Frame& f, const Rect& r) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const float U = T.grid_unit, h = 3 * U;
        char v[40];
        if (m.pool_full()) std::snprintf(v, sizeof v, "STEP MEMORY FULL");
        else std::snprintf(v, sizeof v, "%u STEPS LEFT", unsigned(m.ev.pool_free) * 16u);
        const float lw = g.measure(kSansBold, T.fs11, v) + float(std::strlen(v)) * T.fs11 * T.track_label;
        const float w = std::round(lw + 2 * U), x = r.r() - 2 * U - w, y = std::round(r.y + (T.snd_title_h - h) * .5f);
        const NVGcolor ink = hex(T.warn);
        g.frame(x, y, w, h, m.pool_full() ? T.rule_heavy : T.rule_w, ink);
        g.legend(x + U, y + (h - T.fs_legend * T.cap_h) * .5f, v, ink);
        return w;
    }

    // The track row (SQ4): SPEED and PLAY as two ruled cells, the value large over an engraved
    // four-position scale (SPEED slow to fast as the Q-Link turns: 1/4X 1/2X 1X 2X; PLAY FWD REV
    // PING RND), the position in ink. A tap steps to the next (as a tap on the strip's switch
    // cell); the Q-Links turn them on NOTE's settings page (Q6, Q7). Pressed: the hand.
    void draw_panel_track(Frame& f) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const int t = m.ev.selected_track;
        const float U = T.grid_unit;
        const Rect tr = track_rect();
        g.hrule(tr.x, tr.b(), tr.w);
        g.vrule(track_cell(1).x, tr.y + 1, tr.h - 1);
        for (int i = 0; i < 2; ++i) {
            const Rect c = track_cell(i);
            const int sp = m.speed(t), mode = m.play_mode(t);
            int pos = 0;
            for (int k = 0; k < kSpeeds; ++k) if (kSpeedOrder[k] == sp) pos = k;
            if (i) pos = mode;
            const bool plain = i ? mode == kPlayFwd : sp == kSpeedX1;
            g.legend(c.x + 2 * U, c.y + 2 * U - 2, i ? "PLAY" : "SPEED");
            g.text(c.x + 2 * U, c.y + 4 * U + T.fs22 * T.cap_h, kSansBold, T.fs22, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                   hex(plain ? T.text2 : T.text), i ? play_mode_name(mode) : speed_name(sp));
            // The scale: four ticks a unit and a half apart, the position a heavy ink block.
            const float x0 = c.r() - 2 * U - 3 * 1.5f * U, y0 = c.y + 4 * U, th = 2 * U;
            for (int k = 0; k < 4; ++k) {
                const float x = Gfx::snap(x0 + float(k) * 1.5f * U);
                if (k == pos) g.rect(x - 2, y0, 4, th, hex(T.text));
                else g.rect(x, y0 + U, T.rule_w, U, hex(T.text3));
            }
            g.hrule(x0 - U * .5f, y0 + th, 3 * 1.5f * U + U, hex(T.text3));
            if (track_down_ == i) g.hand(c.x + 1, c.y + 1, c.w - 1, c.h - 1, 1.f, -3, T.hand_arm + 2, hex(T.light));
        }
    }

    void draw_panel_plots(Frame& f, NVGcolor tc) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const float U = T.grid_unit, cap = T.fs_legend * T.cap_h;
        const Rect a = picker_area();
        // Three ruled sections: filter (the rest), envelope, output (shorter under the preset row).
        const float env_h = (track_ok_ ? 14 : preset_ok_ ? 17 : 19) * U, out_h = (track_ok_ ? 11 : preset_ok_ ? 15 : 17) * U;
        const Rect fr{a.x, a.y, a.w, a.h - env_h - out_h}, er{a.x, fr.b(), a.w, env_h}, sr{a.x, er.b(), a.w, out_h};
        auto head = [&](const Rect& s, const char* l, const char* rt) {
            if (s.y > a.y) g.hrule(s.x, s.y, s.w);
            g.legend(s.x + 2 * U, s.y + (T.snd_head_h - cap) * .5f, l);
            if (rt) g.legend(s.r() - 2 * U, s.y + (T.snd_head_h - cap) * .5f, rt, hex(T.text2), NVG_ALIGN_RIGHT);
        };
        const NVGcolor line = hex(T.text), faint = hex(T.rule_faint);
        // Filter response on a log axis, 20 Hz .. 20 kHz, +18 .. -36 dB.
        const float cut = pval(m, "CUTOFF", 0.6f), res = pval(m, "RESO", 0.2f), type = pval(m, "TYPE", 0.f);
        const int ft = std::min(2, int(type * 3.f));
        static const char* tn[3] = {"LOW PASS 24", "BAND PASS 12", "HIGH PASS 24"};
        head(fr, "FILTER", tn[ft]);
        const Rect plot{fr.x + 2 * U, fr.y + T.snd_head_h + U, fr.w - 4 * U, fr.h - T.snd_head_h - 4 * U};
        static const float kHz[3] = {100, 1000, 10000};
        static const char* kHzName[3] = {"100", "1k", "10k"};
        for (int i = 0; i < 3; ++i) {
            const float x = plot.x + plot.w * std::log(kHz[i] / 20.f) / std::log(1000.f);
            g.vrule(x, plot.y, plot.h, faint);
            g.text_cap(x, plot.b() + U, kMono, T.fs11, NVG_ALIGN_CENTER, hex(T.text3), kHzName[i]);
        }
        const float zero_db_y = Gfx::snap(plot.y + plot.h * (18.f / 54.f));
        g.hrule(plot.x, zero_db_y, plot.w, hex(T.rule));
        g.hrule(plot.x, plot.b(), plot.w, hex(T.rule));
        const float fc = 20.f * std::pow(1000.f, cut), q = 0.6f + res * 9.f;
        constexpr int N = 96;
        float ys[N];
        for (int i = 0; i < N; ++i) {
            const float fx = 20.f * std::pow(1000.f, float(i) / float(N - 1));
            const float w = fx / fc;
            const float den = std::sqrt((1 - w * w) * (1 - w * w) + (w / q) * (w / q));
            float mag = ft == 0 ? 1.f / den : ft == 1 ? (w / q) / den : (w * w) / den;
            if (ft != 1) mag *= mag;
            const float db = std::clamp(20.f * std::log10(std::max(mag, 1e-5f)), -36.f, 18.f);
            ys[i] = plot.y + plot.h * (18.f - db) / 54.f;
        }
        nvgBeginPath(vg);
        nvgMoveTo(vg, plot.x, plot.b());
        for (int i = 0; i < N; ++i) nvgLineTo(vg, plot.x + plot.w * float(i) / float(N - 1), ys[i]);
        nvgLineTo(vg, plot.r(), plot.b());
        nvgClosePath(vg);
        nvgFillColor(vg, hex(T.field));
        nvgFill(vg);
        nvgBeginPath(vg);
        for (int i = 0; i < N; ++i) {
            const float x = plot.x + plot.w * float(i) / float(N - 1);
            if (i == 0) nvgMoveTo(vg, x, ys[i]); else nvgLineTo(vg, x, ys[i]);
        }
        nvgStrokeColor(vg, line);
        nvgStrokeWidth(vg, T.rule_heavy);
        nvgLineJoin(vg, NVG_MITER);
        nvgStroke(vg);
        // The cutoff: a needle on the axis, in the track's colour.
        const float cx = Gfx::snap(plot.x + plot.w * cut);
        g.rect(cx - 1, plot.b() - T.scale_needle, T.scale_needle_w, T.scale_needle + 1, tc);
        g.text_cap(plot.x - U, zero_db_y - T.fs11 * T.cap_h * .5f, kMono, T.fs11, NVG_ALIGN_RIGHT, hex(T.text3), "0");

        draw_env(f, er, a.y);

        // Output: the master scope, a thin ink trace on a centre rule.
        head(sr, "OUTPUT", nullptr);
        const Rect op{sr.x + 2 * U, sr.y + T.snd_head_h, sr.w - 4 * U, sr.h - T.snd_head_h - U};
        const float mid = Gfx::snap(op.cy()), amp = op.h * .5f - 2;
        g.hrule(op.x, mid, op.w, faint);
        nvgBeginPath(vg);
        for (int i = 0; i < 256; ++i) {
            const float x = op.x + op.w * float(i) / 255.f;
            const float y = mid - std::clamp(m.ev.scope[i], -1.f, 1.f) * amp;
            if (i == 0) nvgMoveTo(vg, x, y); else nvgLineTo(vg, x, y);
        }
        nvgStrokeColor(vg, hex(T.text2));
        nvgStrokeWidth(vg, T.sw1_5);
        nvgStroke(vg);
    }

    // The amp envelope (ATTACK, DECAY, SUSTAIN, RELEASE) in section er (a rule over it below `top`):
    // straight attack, curved decay and release, the stages' corners as ink squares.
    void draw_env(Frame& f, const Rect& er, float top) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        const float U = T.grid_unit, cap = T.fs_legend * T.cap_h;
        const NVGcolor line = hex(T.text);
        if (er.y > top) g.hrule(er.x, er.y, er.w);
        g.legend(er.x + 2 * U, er.y + (T.snd_head_h - cap) * .5f, "AMP ENVELOPE");
        const float at = pval(m, "ATTACK", 0.05f), d = pval(m, "DECAY", 0.3f), s = pval(m, "SUSTAIN", 0.6f),
                    rl = pval(m, "RELEASE", 0.3f);
        const Rect ep{er.x + 2 * U, er.y + T.snd_head_h + U, er.w - 4 * U, er.h - T.snd_head_h - 4 * U};
        const float wa = 0.05f + at * 0.9f, wd = 0.1f + d * 0.9f, ws = 0.45f, wr = 0.1f + rl * 0.9f;
        const float tot = wa + wd + ws + wr;
        const float x1 = ep.x + ep.w * wa / tot, x2 = x1 + ep.w * wd / tot, x3 = x2 + ep.w * ws / tot;
        const float sy = ep.b() - ep.h * s;
        auto env_path = [&] {
            nvgBeginPath(vg);
            nvgMoveTo(vg, ep.x, ep.b());
            nvgLineTo(vg, x1, ep.y);
            nvgBezierTo(vg, x1 + (x2 - x1) * 0.3f, sy - (sy - ep.y) * 0.1f, x1 + (x2 - x1) * 0.5f, sy, x2, sy);
            nvgLineTo(vg, x3, sy);
            nvgBezierTo(vg, x3 + (ep.r() - x3) * 0.3f, ep.b() - (ep.b() - sy) * 0.1f, x3 + (ep.r() - x3) * 0.5f, ep.b(), ep.r(), ep.b());
        };
        env_path();
        nvgClosePath(vg);
        nvgFillColor(vg, hex(T.field));
        nvgFill(vg);
        env_path();
        nvgStrokeColor(vg, line);
        nvgStrokeWidth(vg, T.rule_heavy);
        nvgStroke(vg);
        g.hrule(ep.x, ep.b(), ep.w, hex(T.rule));
        const float sq = T.scale_saved - 2;
        for (const float* pt : {&x1, &x2, &x3}) {
            const float py = pt == &x1 ? ep.y : sy;
            g.rect(Gfx::snap(*pt - sq * .5f), Gfx::snap(py - sq * .5f), sq, sq, line);
        }
        static const char* stage[4] = {"A", "D", "S", "R"};
        const float mids[4] = {(ep.x + x1) * .5f, (x1 + x2) * .5f, (x2 + x3) * .5f, (x3 + ep.r()) * .5f};
        for (int i = 0; i < 4; ++i) g.text_cap(mids[i], ep.b() + U, kMono, T.fs11, NVG_ALIGN_CENTER, hex(T.text3), stage[i]);
    }

    // The machine table over the plots: every MachineId, two columns; the current one reversed.
    void draw_panel_picker(Frame& f, const TrackView& tv) {
        Gfx& g = f.g;
        const float U = T.grid_unit, cap = T.fs_legend * T.cap_h;
        const Rect a = picker_area();
        g.rect(a.x + 1, a.y + 1, a.w - 1, a.h - 1, hex(T.bg));
        const float ly = a.y + (T.snd_head_h - cap) * .5f;
        g.legend(a.x + 2 * U, ly, "PICK A MACHINE", hex(T.text));
        g.legend(a.r() - 2 * U, ly, "TAP OUTSIDE: CLOSE", hex(T.text3), NVG_ALIGN_RIGHT);
        const int tiles = machine_tiles(), rows = (tiles + 1) / 2;
        for (int i = 0; i < 2 * rows; ++i) {
            const Rect c = pick_cell(i);
            if (i % 2 == 0) g.hrule(a.x, c.y, a.w);
            else g.vrule(c.x, c.y, c.h);
            if (i >= tiles) continue;
            const bool cur = i == int(tv.machine);
            if (cur) g.reversed(c.x + (i % 2 ? 1 : 0), c.y + 1, c.w - (i % 2 ? 1 : 0), c.h - 1);
            char n[16];
            std::snprintf(n, sizeof n, "%d", i + 1);
            g.text_cap(c.x + 2 * U, c.y + U + 2, kMono, T.fs11, NVG_ALIGN_LEFT, Gfx::rev_ink(hex(T.text3), cur ? 1.f : 0.f), n);
            g.text_fit(c.x + 2 * U, c.y + 3 * U + 2 + T.fs22 * T.cap_h, c.w - 4 * U, kSansBold, T.fs22,
                       NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, Gfx::rev_ink(hex(T.text), cur ? 1.f : 0.f), machine_label(i));
            if (cur) g.legend(c.r() - 2 * U, c.y + U + 2, "NOW", hex(T.ink), NVG_ALIGN_RIGHT);
        }
        const float ty = pick_cell(2 * rows - 1).b();
        g.hrule(a.x, ty, a.w);
        g.legend(a.x + 2 * U, ty + 2 * U, "A NEW SOUND FROM THE MACHINE'S DEFAULTS", hex(T.text2));
        g.legend(a.x + 2 * U, ty + 4 * U, "STEPS, LOCKS, NAME AND COLOUR STAY  \xC2\xB7  UNDO TAKES IT BACK", hex(T.text3));
    }

    // ---------------------------------------------------------------- geometry and touch

    // Beside the name, right-aligned, in the 64 px above the filter; its hit area grows to
    // touch.primary (touch.hpp). The panel: the whole 400 x 80 machine cell.
    Rect chip_rect() const { return panel_look() ? machine_rect() : Rect{right_.r() - 224, right_.y + 4, 224, 52}; }
    Rect chip_hit() const { return grow_to(chip_rect(), 0, T.touch_primary); }
    // The track's ID and name over the side column (panel), beside the machine chip (Graphite).
    Rect name_rect() const {
        if (panel_look()) { const Rect r = side(); return {r.x, r.y, r.w, T.snd_title_h}; }
        const Rect mc = chip_rect();
        return {right_.x, mc.y, mc.x - right_.x - 12, mc.h};
    }
    Rect left_area() const { return panel_look() ? banks() : left_; }
    Rect right_area() const { return panel_look() ? side() : right_; }
    // A parameter cell's hit area: its column of the row, from under the bank's title to the row's
    // foot (the gaps between cells and rows count, nearest first). The panel: the ruled cell.
    int cell_at(float x, float y) const {
        if (panel_look()) {
            for (int b = 0; b < 4; ++b)
                for (int k = 0; k < 8; ++k)
                    if (cell(b, k).contains(x, y)) return b * 8 + k;
            return -1;
        }
        for (int b = 0; b < 4; ++b) {
            const Rect r = row_rect(b);
            if (y < r.y + 20 || y >= r.b() + 4 || x < r.x || x >= r.r()) continue;
            const Rect cells{r.x + 8, r.y, r.w - 16, r.h};
            const int k = std::clamp(int((x - cells.x + 3) / ((cells.w + 6) / 8)), 0, 7);
            return b * 8 + k;
        }
        return -1;
    }
    Rect picker_rect() const { return {right_.x, right_.y + 64, right_.w, 150}; }
    Rect tile_rect(int i) const {
        if (panel_look()) return pick_cell(i);
        const Rect pr = picker_rect();
        const Rect grid{pr.x + 12, pr.y + 32, pr.w - 24, pr.h - 44};
        const int cols = (machine_tiles() + 1) / 2;   // two rows: 6 machines 2 x 3, 7-8 machines 2 x 4
        return grid.row(i / cols, 2, 8).col(i % cols, cols, 8);
    }

    bool press(Frame& f, Pointer& p) override {
        chip_down_ = chip_hit().contains(p.x, p.y);
        if (chip_down_) return true;
        samples_down_ = (side_ == Side::Samples || side_ == Side::Grain) && browser_ok_ && !picker_ && samples_key().contains(p.x, p.y);
        if (samples_down_) return true;
        rack_hit_ = -1;
        if (side_ == Side::Samples && !picker_ && f.m.ev.tracks[f.m.ev.selected_track].machine == uint8_t(MachineId::Rack)) {
            rack_hit_ = rack_at(p.x, p.y);
            if (rack_hit_ >= 0 && rack_hit_ < kRackPads) {   // a pad tile: select it and sound it (not while REC would write it)
                rack_sel_ = rack_hit_;
                if (!f.m.ev.recording) f.act.cmd(Cmd::NoteOn, f.m.ev.selected_track, 0, 0, kRackFirstNote + rack_hit_, 100);
                else rack_hit_ = -1;
            }
            if (rack_hit_ >= 0) return true;
        }
        preset_down_ = preset_ok_ && !picker_ && preset_rect().contains(p.x, p.y);
        if (preset_down_) return true;
        name_down_ = !picker_ && name_rect().contains(p.x, p.y);
        if (name_down_) return true;
        track_down_ = picker_ ? -1 : track_cell_at(p.x, p.y);
        if (track_down_ >= 0) return true;
        fx_down_ = -1;
        if (!picker_) {
            const int param = cell_at(p.x, p.y);
            if (param >= 0) drags_.press(f, p, param_drag(f.m, param));
            const int fc = param < 0 ? fx_cell_at(p.x, p.y) : -1;
            if (fc >= 0 && fc / 8 == active_insert(f.m)) {   // the insert on the Q-Links: its cells turn them
                fx_down_ = fc;
                drags_.press(f, p, knob_drag(f.m, fc % 8));
            }
        }
        return left_area().contains(p.x, p.y) || (picker_ && right_area().contains(p.x, p.y));
    }
    void drag(Frame& f, Pointer& p) override { drags_.drag(f, p); }
    void release(Frame& f, Pointer& p) override {
        if (rack_hit_ >= 0) {
            const int h = rack_hit_;
            rack_hit_ = -1;
            const int t = f.m.ev.selected_track;
            if (h < kRackPads) {
                f.act.cmd(Cmd::NoteOff, t, 0, 0, kRackFirstNote + h);
            } else if (!p.moved && rack_at(p.x, p.y) == h && (f.m.ev.rack_have >> std::clamp(rack_sel_, 0, kRackPads - 1)) & 1u) {
                const int k = (h - 16) / 2, up = (h - 16) % 2;   // a value cell: one step down or up on the selected pad
                const int note = kRackFirstNote + std::clamp(rack_sel_, 0, kRackPads - 1);
                if (k == kRackCells) f.act.cmd(Cmd::RackSplit, t, 0, note, -1);   // SPLIT: the pad and its steps to a track of its own
                else f.act.cmd(Cmd::RackPad, t, rack_field(k), note, 1, up ? 1 : -1);
            }
            return;
        }
        const bool chip = chip_down_, preset = preset_down_, samples = samples_down_, name = name_down_;
        const int track = track_down_;
        chip_down_ = preset_down_ = samples_down_ = name_down_ = false;
        if (name) {   // 24: rename the track
            if (!p.moved && name_rect().contains(p.x, p.y)) f.act.app().open_local(Local::TrackName, f.m.ev.selected_track);
            return;
        }
        if (samples) {   // the browser on the track, at its sample level (15 SP7)
            if (!p.moved && samples_key().contains(p.x, p.y)) {
                mbrowse::open_request() = 1;
                f.act.cmd(Cmd::PresetBrowse, f.m.ev.selected_track, 0, 0, 1);
            }
            return;
        }
        track_down_ = -1;
        if (track >= 0) {   // SPEED / PLAY: the next value (SetTrackSpeed / SetPlayMode, direct)
            if (p.moved || track_cell_at(p.x, p.y) != track) return;
            const int t = f.m.ev.selected_track;
            if (track == 0) f.act.cmd(Cmd::SetTrackSpeed, t, 0, 0, next_speed(f.m.speed(t)));
            else f.act.cmd(Cmd::SetPlayMode, t, 0, 0, (f.m.play_mode(t) + 1) % kPlayModes);
            return;
        }
        if (preset) {   // the preset browser on the selected track (PresetBrowse a = 1, as SHIFT + LOAD)
            if (!p.moved && preset_rect().contains(p.x, p.y)) f.act.cmd(Cmd::PresetBrowse, f.m.ev.selected_track, 0, 0, 1);
            return;
        }
        const int fx_down = fx_down_;
        fx_down_ = -1;
        if (drags_.target(p.id)) {
            const ValueDrags::End e = drags_.release(f, p);
            if (e != ValueDrags::End::Tap) return;   // dragged, or a double tap that reset it
        }
        if (p.moved) return;
        if (fx_down >= 0) {   // FX5: a tap on TYPE opens the type sheet; the other cells only turn
            if (fx_down % 8 == 0) f.act.app().open_fx_sheet(fx_down / 8);
            return;
        }
        if (chip) {
            if (!chip_hit().contains(p.x, p.y)) return;
            // The browser on the track (14 §7): category tabs, machines, their presets or samples.
            if (browser_ok_) {
                mbrowse::open_request() = -1;
                f.act.cmd(Cmd::PresetBrowse, f.m.ev.selected_track, 0, 0, 1);
            } else {
                picker_ = !picker_;
            }
            return;
        }
        if (picker_) {
            picker_ = false;
            for (int i = 0, n = machine_tiles(); i < n; ++i) {
                if (!tile_rect(i).contains(p.x, p.y)) continue;
                const int sel = f.m.ev.selected_track;
                if (i != int(f.m.ev.tracks[sel].machine)) f.act.cmd(Cmd::SetMachine, sel, 0, 0, i);
                return;
            }
            if (right_area().contains(p.x, p.y)) return;   // a tap beside the tiles only closes
        }
        // Tap a bank row: bring it to the Q-Links (KNOBS presses, the hardware path), only while the
        // Q-Links address the track's banks (elsewhere KNOBS steps the MIXER rows or MASTER banks).
        // With the inserts (FX5) KNOBS cycles six: the four banks, INSERT 1, INSERT 2.
        const int ins = active_insert(f.m);
        if (!on_sound_bank(knob_target(f.m.sv)) && ins < 0) return;
        const int n_sec = panel_look() ? sections() : 4;
        for (int b = 0; b < n_sec; ++b) {
            if (!row_rect(b).contains(p.x, p.y)) continue;
            const int cur = ins >= 0 ? 4 + ins : f.m.sv.qlink_bank & 3;
            for (int n = (b - cur + n_sec) % n_sec; n > 0; --n) f.act.button(Control::Knobs);
            return;
        }
    }

private:
    // The fallback tiles (an engine without the browser), in MachineId order: the engine's catalogue,
    // as many as the table has room for (panel: two columns down the track column; Graphite: two
    // rows of five).
    int machine_tiles() const {
        const int n = machines_known();
        if (!panel_look()) return std::min(n, 10);
        const float rows = std::floor((picker_area().h - T.snd_head_h - 6 * T.grid_unit) / T.snd_pick_h);
        return std::min(n, 2 * std::max(1, int(rows)));
    }
    bool picker_ = false, chip_down_ = false, preset_down_ = false, preset_ok_ = false, track_ok_ = false;
    bool browser_ok_ = false, samples_down_ = false, name_down_ = false;
    int rack_sel_ = 0, rack_hit_ = -1;   // the DRUM RACK's selected pad (0..15) and what the finger is on (rack_at)
    Side side_ = Side::Plots;
    int track_down_ = -1;
    ValueDrags drags_;
    Rect left_, right_;
    Spring weight_[kSections] = {Spring(1, T.sp_ui), Spring(2.1f, T.sp_ui), Spring(1, T.sp_ui), Spring(1, T.sp_ui),
                                 Spring(0, T.sp_ui), Spring(0, T.sp_ui)};
    bool fx_ok_ = false;          // the inserts' rows (EngineView v45, the panel look)
    int fx_down_ = -1;            // an insert cell pressed: slot * 8 + knob
    Spring focus_[8] = {Spring(0, T.sp_ui), Spring(0, T.sp_ui), Spring(0, T.sp_ui), Spring(0, T.sp_ui),
                        Spring(0, T.sp_ui), Spring(0, T.sp_ui), Spring(0, T.sp_ui), Spring(0, T.sp_ui)};
    Spring touch_[8] = {Spring(0, th::kLand), Spring(0, th::kLand), Spring(0, th::kLand), Spring(0, th::kLand),
                        Spring(0, th::kLand), Spring(0, th::kLand), Spring(0, th::kLand), Spring(0, th::kLand)};
    RestoreRx rx_;
    Layer layer_;                 // the bank rows (instrument panel)
    float layer_scale_ = 0;       // 0: nothing cached
    uint64_t theme_key_ = 0;
    uint64_t keys_[kSections][9] = {};   // per section: the legend row, then the eight cells
};

}  // namespace

Widget* make_sound(Widget& parent) { return parent.add<Sound>(); }

}  // namespace kern::ui
