// KERN UI: the header. Left: what the hardware is in (mode) and which page the screen shows (tabs,
// touch to pin a page; touch MODE for the pad map, pad_overlay.cpp; on MENU it lists the MENU pages). Right: what is playing: position, tempo pulsing on the beat, transport,
// CPU and xruns. The panel adds two badges: REPEAT over MODE while NOTE REPEAT is on (quiet while
// latched with nothing rolling, reversed while a note rolls), JAM beside the wordmark while JAM REC
// records the set.
#include "core/scales.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/hints.hpp"
#include "ui/app/perform_bank.hpp"
#include "ui/app/setlist_logic.hpp"
#include "personalities/step/song_view.hpp"
#include "ui/app/theme.hpp"
#include "machines/repeat.hpp"
#include "ipc/commands.hpp"

namespace kern::ui {
namespace {

// machines/repeat.hpp repeat_length_name() in RepeatLength order (machines/ is not linked into
// kern-ui): EngineView.roll_rate.
constexpr const char* kRollRates[] = {"1/4", "1/8", "1/16", "1/32", "1/4T", "1/8T", "1/16T"};
static_assert(sizeof kRollRates / sizeof kRollRates[0] == size_t(mach::RepeatLength::count), "a RepeatLength has no name");
const char* roll_rate_name(int r) { return r >= 0 && r < int(mach::RepeatLength::count) ? kRollRates[r] : "?"; }

// Tracks whose note repeat is rolling (EngineView v17); none before.
uint64_t rolling(const EngineView& ev) {
    return ev.version >= 17 ? uint64_t(ev.rolling_hi) << 32 | ev.rolling_lo : 0;
}

// Width of `s` as Gfx::legend / Gfx::label set it (kLegend, tracked by type.tracking.label).
float legend_w(Gfx& g, float size, const char* s) {
    return g.measure(kLegend, size, s) + size * T.track_label * float(std::strlen(s));
}

const float &kTabX = T.tab_x, &kTabW = T.tab_w;
const float &kPlayX = T.play_x, &kPlayW = T.play_w;

// The mode pill's content: the mode and what the pads do (hints.cpp mode_line), or a held modifier
// with the mode under it, or a held mode button with the mode it returns to.
struct Pill {
    char name[24];
    char sub[32];
    uint8_t kind;   // 0 mode, 1 mode button held (peek), 2 SELECT / COPY, 3 DELETE
};

Pill make_pill(const Model& m) {
    const ModeLine l = mode_line(m.sv);
    Pill p{};
    std::snprintf(p.name, sizeof p.name, "%s", l.name);
    if (l.peek) {
        std::snprintf(p.sub, sizeof p.sub, "\xE2\x86\xA9 %s", l.back);   // returns to the latched mode
        p.kind = 1;
    } else {
        std::snprintf(p.sub, sizeof p.sub, "%s", l.pads);
    }
    const uint8_t md = m.sv.modifier;
    const char* mod = md & 1 ? "DELETE" : md & 2 ? "COPY" : md & 4 ? "SELECT" : nullptr;
    if (mod) {
        std::snprintf(p.sub, sizeof p.sub, "%s", l.name);
        std::snprintf(p.name, sizeof p.name, "%s", mod);
        p.kind = md & 1 ? 3 : 2;
    }
    return p;
}
Col pill_bg(uint8_t kind) {
    return kind == 3 ? T.mode_delete_bg : kind == 2 ? T.mode_select_bg : kind == 1 ? T.mode_peek_bg : T.chip;
}
Col pill_accent(uint8_t kind) { return kind == 3 ? T.rec : kind == 2 ? T.cyan : kind == 1 ? T.warn : T.text; }

float pill_width(Gfx& g, const Pill& p) {
    const float nw = g.measure(kSansBold, T.fs14, p.name) + T.fs14 * T.track_label * float(std::strlen(p.name));
    const float sw = g.measure(kSansSemi, T.fs9, p.sub) + T.fs9 * T.track_label * float(std::strlen(p.sub));
    return std::max(nw, sw) + 26 + 10;
}

// One pill's content at `alpha`, centred on cy: a dot and the name, under it what the pads do (with
// a small 2 x 2 pad mark) or the mode a held button returns to.
void draw_pill_content(Gfx& g, const Pill& p, float x, float cy, float alpha) {
    if (alpha < 0.01f || !p.name[0]) return;
    NVGcontext* vg = g.vg;
    const float l1 = cy - 7, l2 = cy + 10;
    const NVGcolor ac = hex(pill_accent(p.kind), alpha);
    if (p.kind) g.glow_circle(x + 14, l1, 3, T.glow6, hex(pill_accent(p.kind), 0.5f * alpha));
    g.circle(x + 14, l1, 3, p.kind ? ac : hex(T.text2, alpha));
    nvgFontFaceId(vg, g.font[kSansBold]);
    nvgFontSize(vg, T.fs14);
    nvgTextLetterSpacing(vg, T.fs14 * T.track_label);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, p.kind ? ac : hex(T.text, alpha));
    nvgText(vg, x + 26, l1 + .5f, p.name, nullptr);
    nvgTextLetterSpacing(vg, 0);
    if (p.kind == 0)
        for (int i = 0; i < 4; ++i)
            g.rrect(x + 11 + float(i % 2) * 4, l2 - 4 + float(i / 2) * 4, 3, 3, T.r1_5, hex(T.text3, alpha));
    g.label(x + 26, l2, T.fs9, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE,
            hex(p.kind == 1 ? T.warn : T.text2, (p.kind == 1 ? 0.85f : 1.f) * alpha), p.sub);
}

// Width of the project's name at `size` (kSansSemi, tracked by type.tracking.project of its size).
float name_w(Gfx& g, float size, const char* s) {
    return g.measure(kSansSemi, size, s) + size * T.track_project * float(std::strlen(s));
}

// The project's name at x, cy in at most max_w px (the dot included), caps.
void draw_project(Gfx& g, const Model& m, float x, float cy, float max_w, float dirty_k) {
    char name[kProjectNameLen + 4];
    std::snprintf(name, sizeof name, "%.*s", kProjectNameLen, m.ev.project_name[0] ? m.ev.project_name : "UNTITLED");
    for (char* p = name; *p; ++p) *p = char(*p >= 'a' && *p <= 'z' ? *p - 32 : *p);
    const float dot = m.ev.project_dirty ? T.project_dot_r * 2 + 4 : 0.f, room = max_w - dot;
    float size = T.fs_project, w = name_w(g, size, name);
    if (w > room) {
        size = std::max(T.project_min, size * room / w);
        w = name_w(g, size, name);
        // Still too long: cut, with an ellipsis.
        for (std::size_t n = std::strlen(name); w > room && n > 1; --n) {
            std::snprintf(name + n - 1, sizeof name - (n - 1), "\xE2\x80\xA6");
            w = name_w(g, size, name);
        }
    }
    NVGcontext* vg = g.vg;
    nvgFontFaceId(vg, g.font[kSansSemi]);
    nvgFontSize(vg, size);
    nvgTextLetterSpacing(vg, size * T.track_project);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, hex(T.text3));
    const float adv = nvgText(vg, x, cy, name, nullptr) - x;
    nvgTextLetterSpacing(vg, 0);
    // The dot fades in and out with the state (saved: it goes).
    if (dirty_k > 0.01f) {
        const float dx = x + adv + 3 + T.project_dot_r;
        g.glow_circle(dx, cy, T.project_dot_r, T.glow6, hex(T.queue, 0.45f * dirty_k));
        g.circle(dx, cy, T.project_dot_r, hex(T.queue, dirty_k));
    }
}

class Header : public Widget {
public:
    bool hittable() const override { return true; }

    void update(Frame& f) override {
        App& app = f.act.app();
        const int p = int(app.page());
        // PROJECTS: under the mode chip (Graphite & Light), under the wordmark cell (the panel).
        ul_x_.set(kTabX + kTabW * float(int(p) < kTabPages ? float(int(p)) : panel_look() ? -kTabX / kTabW + 0.5f : -1.55f));
        f.alive[0] |= ul_x_.step(f.dt);
        const float cpu = f.m.ev.cpu_load;
        cpu_.set(cpu);
        f.alive[0] |= cpu_.step(f.dt);
        if (f.m.ev.xruns != xruns_) { xruns_ = f.m.ev.xruns; xrun_t_ = f.now; }
        if (f.now - xrun_t_ < 3.0) f.keep_alive();
        // Tempo moves (nudge, jog, TAP, Q1 on the tempo page): the number pops and the change since
        // the gesture began shows next to it until 1.5 s after the last move.
        const float bpm = f.m.ev.bpm;
        if (bpm_ <= 0) bpm_ = bpm;
        if (std::fabs(bpm - bpm_) > 0.004f) {
            if (f.now - bpm_t_ > 1.5) bpm_from_ = bpm_;
            bpm_ = bpm;
            bpm_t_ = f.now;
            if (!(f.m.ev.version >= 28 && f.m.ev.tempo_gliding)) {   // LV29: a glide is not a gesture
                pop_.snap(1.08f);
                pop_.set(1.f);
            }
        }
        if (pop_.step(f.dt)) f.keep_alive();
        if (f.now - bpm_t_ < 1.8 || f.m.ev.tap_count) f.keep_alive();
        rec_.set(f.m.ev.recording || f.m.ev.count_in_left ? 1.f : 0.f);
        if (rec_.step(f.dt)) f.keep_alive();
        // Mode pill: a new content cross-fades in; a held control taking the pill flashes white.
        const Pill np = make_pill(f.m);
        if (std::strcmp(np.name, pill_.name) || std::strcmp(np.sub, pill_.sub) || np.kind != pill_.kind) {
            const bool first = !pill_.name[0];
            if (np.kind && (np.kind != pill_.kind || std::strcmp(np.name, pill_.name))) pill_t_ = f.now;
            pill_prev_ = pill_;
            pill_ = np;
            pill_xf_.snap(first ? 1.f : 0.f);
            pill_xf_.set(1.f);
            if (first) pill_w_.snap(std::clamp(pill_width(f.g, np), 86.f, kTabX - 12 - T.mode_x));
        }
        pill_w_.set(std::clamp(pill_width(f.g, pill_), 86.f, kTabX - 12 - T.mode_x));
        if (pill_xf_.step(f.dt)) f.keep_alive();
        if (pill_w_.step(f.dt)) f.keep_alive();
        if (f.now - pill_t_ < 4.0 * double(T.hint_flash)) f.keep_alive();
        // Waiting for the launch line: the count pops when it grows, the badge fades with the last.
        const int pend = launch_pending(f.m.ev);
        if (pend != pend_) {
            if (pend > pend_) { pend_pop_.snap(1.35f); pend_pop_.set(1.f); }
            pend_ = pend;
            if (pend) pend_shown_ = pend;
        }
        pend_a_.set(pend ? 1.f : 0.f);
        if (pend_a_.step(f.dt)) f.keep_alive();
        if (pend_pop_.step(f.dt)) f.keep_alive();
        dirty_.set(f.m.ev.project_dirty ? 1.f : 0.f);
        if (dirty_.step(f.dt)) f.keep_alive();
    }

    void draw(Frame& f) override {
        if (panel_look()) { draw_panel(f); return; }
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        App& app = f.act.app();
        const float h = th::kHeaderH, cy = h * .5f;
        // No bar: the header sits on the ground; the pages below separate by elevation.

        // Wordmark.
        nvgFontFaceId(vg, g.font[kSansBold]);
        nvgFontSize(vg, T.fs15);
        nvgTextLetterSpacing(vg, T.track_wordmark);
        nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
        nvgFillColor(vg, hex(T.text));
        const bool named = m.ev.version >= 7 && m.engine;
        char learn[24];
        if (named && learn_badge(m.ev, learn, sizeof learn)) {
            nvgTextLetterSpacing(vg, 0);
            g.text_fit(8, cy - 5, T.mode_x - 12, kSansBold, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.queue), learn);
        } else nvgText(vg, 24, named || m.demo ? cy - 5 : cy, "KERN", nullptr);
        nvgTextLetterSpacing(vg, 0);
        // The open project under the wordmark (11 §4 item 5): identity, so quiet (tertiary text, the
        // caption size), with an amber dot after it while there are unsaved edits (amber: something
        // waits, here to be saved; SAVE's LED says the same on the panel). A tap on it opens
        // PROJECTS (release() below). A long name shrinks a little, then is cut.
        if (named) draw_project(g, m, 25, cy + 11, T.mode_x - 25 - 6, std::clamp(dirty_.x, 0.f, 1.f));
        else if (m.demo) g.label(25, cy + 11, T.fs9, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.faint), "DEMO");

        // Hardware mode pill: the mode the pads are in and what they do there (hints.cpp). A held
        // modifier takes it over (DELETE red, COPY, SELECT), a held mode button (G3) turns it amber
        // with the mode it returns to; content changes cross-fade and the width springs. Recording,
        // a red REC badge stands in for it (REPLACE / OVERDUB, record quantize, notes written).
        if ((m.sv.modifier && !m.ev.rec_erase_count && !m.ev.count_in_left) || !draw_rec_badge(g, m, T.mode_x, cy)) {
            const float mx = T.mode_x, mh = 40, my = cy - mh / 2;
            const float w = std::max(1.f, pill_w_.x);
            const float k = std::clamp(pill_xf_.x, 0.f, 1.f);
            const float flash = decay(float(f.now - pill_t_), T.hint_flash);
            const Col pb = pill_bg(pill_prev_.kind), cb = pill_bg(pill_.kind);
            const float lit = pill_.kind ? k : 1.f - k;   // a modifier / peek glows
            if (pill_.kind || pill_prev_.kind)
                g.glow_rect(mx, my, w, mh, T.r13, T.glow10, hex(pill_accent(pill_.kind ? pill_.kind : pill_prev_.kind), 0.3f * lit));
            if (flash > 0.01f) g.glow_rect(mx, my, w, mh, T.r13, T.glow14, hex(T.light, 0.45f * flash));
            g.rrect(mx, my, w, mh, T.r13, mix(mix(hex(pb), hex(cb), k), hex(T.light), 0.18f * flash));
            g.sheen(mx, my, w, mh, T.r13, T.sheen);
            nvgSave(vg);
            nvgIntersectScissor(vg, mx, my, w, mh);
            // The old content leaves first, so the two never read as one.
            if (k < 0.99f) draw_pill_content(g, pill_prev_, mx, cy - 8.f * k, 1.f - smoothstep(0.f, 0.6f, k));
            draw_pill_content(g, pill_, mx, cy + 8.f * (1.f - k), smoothstep(0.25f, 1.f, k));
            nvgRestore(vg);
        }

        // Page tabs: a raised pill slides to the page shown, outlined amber when the screen is pinned
        // away from the hardware's page. They fade out under the knob card.
        nvgSave(vg);
        nvgGlobalAlpha(vg, 1.f - app.card());
        const bool pinned = app.page() != app.hw_page();
        const float tx0 = ul_x_.x, ty = cy - 16, th_ = 32;
        if (int(app.page()) < kTabPages) {
            g.shadow(tx0, ty, kTabW, th_, T.r10, T.glow10, 4, T.shadow_a);
            NVGpaint tp = nvgLinearGradient(vg, 0, ty, 0, ty + th_, hex(T.float_hi), hex(T.float_lo));
            nvgBeginPath(vg);
            nvgRoundedRect(vg, tx0, ty, kTabW, th_, T.r10);
            nvgFillPaint(vg, tp);
            nvgFill(vg);
            g.sheen(tx0, ty, kTabW, th_, T.r10, T.sheen_float);
            if (pinned) {
                g.glow_rect(tx0, ty, kTabW, th_, T.r10, T.glow8, hex(T.warn, 0.25f));
                g.rrect_stroke(tx0, ty, kTabW, th_, T.r10, T.sw1_5, hex(T.warn));
            }
        }
        for (int i = 0; i < kTabPages; ++i) {
            const bool on = int(app.page()) == i;
            nvgFontFaceId(vg, g.font[kSansSemi]);
            nvgFontSize(vg, T.fs12);
            nvgTextLetterSpacing(vg, T.fs12 * T.track_label * 0.7f);
            nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
            nvgFillColor(vg, hex(on ? T.text : T.text3));
            nvgText(vg, kTabX + kTabW * (float(i) + .5f), cy + .5f, page_name(Page(i)), nullptr);
        }
        nvgTextLetterSpacing(vg, 0);
        nvgRestore(vg);

        // Launch quantization (08 §4, §7): the grid queued patterns, mutes and solos land on, set with
        // SHIFT + track select (printed labels). Amber, because it says when queued things happen.
        // Anything waiting for the line (a queued pattern, pending mutes and solos, STOP ALL) shows as
        // an amber count on the chip's corner, the chip pulses on the beat and a thin line inside fills
        // towards the line. A publisher before v9 shows its mute quantize.
        {
            static const char* q[3] = {"OFF", "BEAT", "BAR"};
            const bool v9 = m.ev.version >= 9;
            const char* qs = v9 ? launch_quantize_name(m.ev.launch_quantize) : q[std::min<int>(m.ev.mute_quantize, 2)];
            const float qw = g.measure(kMonoBold, T.fs11, qs) + 40, qx = 790 - qw;
            const float bp = m.ev.playing ? decay(m.beat_phase() * 60.f / std::max(20.f, m.ev.bpm), T.pulse_header) : 0.f;
            const float pa = std::clamp(pend_a_.x, 0.f, 1.f);
            const float sp = std::max(v9 && m.ev.stop_all_pending ? 0.5f + 0.5f * bp : 0.f, pa * (0.25f + 0.35f * bp));
            if (sp > 0) g.glow_rect(qx, cy - 13, qw, 26, T.r13, T.glow10, hex(T.queue, 0.35f * sp));
            g.rrect(qx, cy - 13, qw, 26, T.r13, hex(T.queue, 0.08f + 0.2f * sp));
            g.rrect_stroke(qx, cy - 13, qw, 26, T.r13, T.sw1, hex(T.queue, 0.2f + 0.6f * sp));
            g.text(qx + 12, cy + .5f, kMonoBold, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "Q");
            g.text(qx + 26, cy + .5f, kMonoBold, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.queue), qs);
            if (pa > 0.01f) {
                const float prog = launch_progress(m.ev);
                if (prog >= 0) g.rrect(qx + 12, cy + 8, (qw - 24) * prog, 2, T.r1_5, hex(T.queue, 0.9f * pa));
                const float r = 9.f * pend_pop_.x * (0.6f + 0.4f * pa), bx = qx + qw - 3, by = cy - 13;
                g.glow_circle(bx, by, r, T.glow8, hex(T.queue, pa * (0.35f + 0.35f * bp)));
                g.circle(bx, by, r, hex(T.queue, pa));
                g.textf(bx, by + .5f, kMonoBold, T.fs11, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, hex(T.ink, pa), "%d", pend_shown_);
            }
        }

        // Position: bar.beat and four beat dots.
        const float beat_s = 60.f / std::max(20.f, m.ev.bpm);
        const float phase = m.beat_phase();
        const float pulse = m.ev.playing ? decay(phase * beat_s, T.pulse_header) : 0.f;
        const double pos = m.ph.pos();
        const BarBeat bb = bar_beat_at(pos, m.bar16(), m.beat16());   // SQ13
        const int bar = bb.bar, beat = bb.beat, beats = m.beats_per_bar();
        g.label(868, cy - 12, T.fs9, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.text3), "BAR");
        g.textf(868, cy + 8, kMonoBold, T.fs18, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.tempo), "%03d.%d", bar, beat);
        const int ndots = beat_dots(beats);
        for (int b = 0; b < ndots; ++b) {
            const bool lit = m.ev.playing && b == beat_dot_lit(beat, beats);
            const float x = 888 + float(b) * (beats > 4 ? 48.f / float(ndots) : 12.f);
            const NVGcolor bc = hex(b == 0 ? T.warn : T.text, 0.55f + 0.45f * pulse);
            if (lit) g.glow_circle(x, cy, 3, T.glow8, scale_alpha(bc, 0.5f + 0.3f * pulse));
            g.circle(x, cy, 3, lit ? bc : hex(T.faint));
        }

        // Tempo: a soft glow that brightens on the beat; pops and turns amber when it moves.
        const NVGcolor tc = mix(hex(T.tempo), hex(T.light), pulse);
        const float moved = f.now - bpm_t_ < 1.5 ? 1.f - smoothstep(1.2f, 1.5f, float(f.now - bpm_t_)) : 0.f;
        const float tempo_r = 1082;
        nvgSave(vg);
        nvgTranslate(vg, tempo_r, cy + 1);
        nvgScale(vg, pop_.x, pop_.x);
        if (m.ev.bpm > 0) {
            nvgFontBlur(vg, T.glow10);
            g.textf(0, 0, kMonoBold, th::kTempo, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.light, 0.12f + 0.3f * pulse),
                    "%5.1f", double(m.ev.bpm));
            nvgFontBlur(vg, 0);
            const bool gliding = m.ev.version >= 28 && m.ev.tempo_gliding;   // LV29: a queued project's tempo glides in
            g.textf(0, 0, kMonoBold, th::kTempo, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, gliding ? hex(T.queue) : mix(tc, hex(T.warn), moved),
                    "%5.1f", double(m.ev.bpm));
        } else {
            g.text(0, 0, kMonoBold, th::kTempo, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.text3), "---.-");
        }
        nvgRestore(vg);
        g.label(tempo_r + 6, cy + 7, T.fs9, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "BPM");
        if (moved > 0.01f && std::fabs(m.ev.bpm - bpm_from_) > 0.04f) {
            const float d = m.ev.bpm - bpm_from_;
            g.textf(tempo_r + 6, cy - 8, kMonoBold, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.warn, moved), "%s%.1f",
                    d > 0 ? "+" : "\xE2\x88\x92", double(std::fabs(d)));
        } else if (m.ev.tap_count) {
            g.textf(tempo_r + 6, cy - 8, kSansBold, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.warn), "TAP %d",
                    int(m.ev.tap_count));
        } else if (m.ev.version >= 44) {   // WM1: the project's key over BPM ("F MIN")
            g.textf(tempo_r + 6, cy - 8, kSansBold, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text2), "%s %s",
                    kNoteNames[m.ev.key_root % 12], kScaleShort[m.ev.key_scale < kScaleCount ? m.ev.key_scale : 0]);
        }

        // Transport.
        const float px = kPlayX, ph = 36, py = cy - ph / 2, pw = kPlayW;
        if (m.ev.playing) {
            g.glow_rect(px, py, pw, ph, T.r10, T.glow14, hex(T.play, 0.16f + 0.25f * pulse));
            NVGpaint pp = nvgLinearGradient(vg, 0, py, 0, py + ph, brighten(hex(T.play_bg), 0.04f), brighten(hex(T.play_bg), -0.25f));
            nvgBeginPath(vg);
            nvgRoundedRect(vg, px, py, pw, ph, T.r10);
            nvgFillPaint(vg, pp);
            nvgFill(vg);
            g.sheen(px, py, pw, ph, T.r10, T.sheen_float);
            g.glow_circle(px + pw / 2, cy, 5, T.glow6, hex(T.play, 0.18f));
            nvgBeginPath(vg);
            nvgMoveTo(vg, px + pw / 2 - 5, cy - 8);
            nvgLineTo(vg, px + pw / 2 + 8, cy);
            nvgLineTo(vg, px + pw / 2 - 5, cy + 8);
            nvgClosePath(vg);
            nvgFillColor(vg, hex(T.play));
            nvgFill(vg);
        } else {
            g.slab(px, py, pw, ph, T.r10);
            g.rrect(px + pw / 2 - 6, cy - 6, 12, 12, T.r2, hex(T.text2));
        }
        // Recording (or counting in): the play key gets a red ring and dot, and a red line runs
        // along the top edge of the screen, pulsing on the beat, so it reads from across the room.
        if (rec_.x > 0.01f) {
            const float k = std::clamp(rec_.x, 0.f, 1.f);
            const float rp = 0.55f + 0.45f * pulse;
            g.rrect_stroke(px - 1, py - 1, pw + 2, ph + 2, T.r11, T.sw2, hex(T.rec, k));
            g.glow_circle(px + pw - 5, py + 5, 6, T.glow10, hex(T.rec, 0.6f * k));
            g.circle(px + pw - 5, py + 5, 6, hex(T.rec, k));
            g.rect(0, 0, th::W * k, 3, hex(T.rec, rp));
            g.glow_rect(0, 0, th::W * k, 3, 0, T.glow10, hex(T.rec, 0.35f * rp));
        }

        // CPU and xruns.
        const float cpu = std::max(0.f, cpu_.x);
        const Col cc = cpu > 0.9f ? T.rec : cpu > 0.7f ? T.warn : T.text2;
        const float cx0 = 1186, cw = 70;
        g.label(cx0, cy - 10, T.fs9, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3), "CPU");
        g.textf(cx0 + cw, cy - 10, kMono, T.fs11, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(cc), "%d%%", int(std::lround(cpu * 100)));
        g.recess(cx0, cy - 1, cw, 4, T.r2);
        g.rrect(cx0, cy - 1, cw * std::min(1.f, cpu), 4, T.r2, hex(cc));
        const bool fresh = f.now - xrun_t_ < 3.0 && xruns_ > 0;
        if (xruns_ > 0)
            g.textf(cx0, cy + 14, kMono, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(fresh ? T.rec : T.warn),
                    "XRUN %u", xruns_);
        else if (m.online && m.ev.version >= 82 && m.ev.poly_voices)
            g.textf(cx0, cy + 14, kMono, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE,
                    hex(m.ev.poly_load >= 90 ? T.warn : T.text2), "POLY %u%%", unsigned(m.ev.poly_load));
        else
            g.text(cx0, cy + 14, kMono, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.faint),
                   m.online ? "XRUN 0" : (m.engine ? "STALLED" : "OFFLINE"));
    }

    // The instrument panel (spikes/ui-look-2/panel): nine ruled cells on the 80 px module. Wordmark
    // and project, MODE (what the pads do, the mode; a held modifier or mode button takes the cell),
    // the five page tabs (the knob card covers them, overlays.cpp), LAUNCH (amber frame and count
    // while things wait for the line), BAR, BEAT, TEMPO, PLAY (reversed while running), CPU.
    // Legends sit with their cap tops on unit 10 px, readings on 26 px.
    void draw_panel(Frame& f) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        App& app = f.act.app();
        const float h = th::kHeaderH, M = T.grid_module, U = T.grid_unit;
        const float ly = U + 2, vy = 3 * U + 2, in = 2 * U;   // legend and value cap tops, cell inset
        const NVGcolor ink = hex(T.text), ink2 = hex(T.text2), ink3 = hex(T.text3);
        const float beat_s = 60.f / std::max(20.f, m.ev.bpm);
        const float pulse = m.ev.playing ? decay(m.beat_phase() * beat_s, T.pulse_header) : 0.f;
        const float mode_x = T.mode_x, tabs_r = kTabX + kTabW * float(kTabPages);
        const float launch_x = tabs_r, bar_x = launch_x + M, beat_x = bar_x + M, tempo_x = beat_x + M;
        const float cpu_x = kPlayX + kPlayW;

        // Rules: the cell dividers and the header's foot.
        for (const float x : {mode_x, kTabX, launch_x, bar_x, beat_x, tempo_x, kPlayX, cpu_x}) g.vrule(x, 0, h - 1);
        g.hrule(0, h - 1, th::W);

        // Wordmark and the open project (11 §4 item 5): identity, quiet, with an amber dot while
        // there are unsaved edits (something waits to be saved). A tap opens PROJECTS (release()).
        nvgFontFaceId(vg, g.font[kSansBold]);
        nvgFontSize(vg, T.fs26);
        nvgTextLetterSpacing(vg, T.track_wordmark);
        nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE);
        nvgFillColor(vg, ink);
        const bool named = m.ev.version >= 7 && m.engine;
        const float wm_base = (named || m.demo ? U + 6 : 2 * U + 4) + T.fs26 * T.cap_h;
        char learn[24];
        if (named && learn_badge(m.ev, learn, sizeof learn)) {
            nvgTextLetterSpacing(vg, 0);
            g.text_fit(in, wm_base - 6, 72, kSansBold, T.fs12, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.queue), learn);
        } else nvgText(vg, in, wm_base, "KERN", nullptr);
        nvgTextLetterSpacing(vg, 0);
        if (named && m.ev.version >= 13 && m.ev.proj_queued) draw_queued_panel(g, m, in + 1, 5 * U + 1, mode_x - in - U);
        else if (named) draw_project_panel(g, m, in + 1, 5 * U + 1, mode_x - in - U, std::clamp(dirty_.x, 0.f, 1.f));
        else if (m.demo) g.legend(in + 1, 5 * U - 1, "DEMO");
        // JAM REC (EngineView v19): the set recorded to the card (MASTER row 1 pad 4; SHIFT + pad 4
        // stops it). Beside the wordmark, in the cell's room right of KERN.
        if (m.engine && m.ev.version >= 19 && m.ev.jam_state) draw_jam_panel(g, m.ev, mode_x - in, mode_x, ly, wm_base);
        // LV23: where the set list is ("SET 3/12"), quiet, in the same room when JAM REC is off;
        // "NEXT 4/12" in amber while the set's change waits (the name line: "→ NAME · 44").
        else if (named) draw_set_tag_panel(g, m.ev, mode_x - in, ly);
        // KS3 (SQ10): the kit heard, on the wordmark's line in the same room (JAM REC wins it); amber
        // "1 → 2" while the next pattern brings another kit (it swaps at that pattern's line).
        if (m.engine && !(m.ev.version >= 19 && m.ev.jam_state) && song_view::kits_shown(m.ev))
            draw_kit_panel(g, m.ev, mode_x - in, wm_base);

        // MODE: the legend says what the pads do (or the mode a held button returns to), the reading
        // is the mode. A held mode button is the hand (crop marks), SELECT / COPY reverse the cell,
        // DELETE reverses it in red. Recording, the cell is the record readout instead.
        RecBadgeText rt;
        if ((m.sv.modifier && !m.ev.rec_erase_count && !m.ev.count_in_left) || !rec_badge_text(m, rt)) {
            const float k = std::clamp(pill_xf_.x, 0.f, 1.f);
            const float flash = decay(float(f.now - pill_t_), T.hint_flash);
            const float cx = mode_x + 1, cw = kTabX - mode_x - 1;
            const float rev_old = pill_prev_.kind >= 2 ? 1.f - k : 0.f, rev_new = pill_.kind >= 2 ? k : 0.f;
            const float rev = rev_old + rev_new;
            if (rev > 0.01f) {
                const bool red = (pill_.kind == 3 && k > 0.5f) || (pill_prev_.kind == 3 && k <= 0.5f);
                g.rect(cx, 0, cw, h - 1, red ? hex(T.rec, rev) : hex(T.invert, rev));
            }
            if (flash > 0.01f) g.reversed(cx, 0, cw, h - 1, 0.18f * flash);
            if (pill_.kind == 1) g.hand(cx, 0, cw, h - 1, k, -3, T.hand_arm, ink);
            // NOTE REPEAT on (SurfaceView v21 note_repeat: latched or held) in a plain mode: the
            // legend line says what the pads do now, REPEAT and its rate; a hollow tag while nothing
            // rolls yet, reversed (engaged) while a note rolls (EngineView v17).
            const bool rolls = rolling(m.ev) != 0;
            const bool roll = (rolls || (m.ev.version >= 21 && m.sv.note_repeat)) && pill_.kind == 0;
            nvgSave(vg);
            nvgIntersectScissor(vg, cx, 0, cw, h - 1);
            if (k < 0.99f) draw_mode_cell(g, pill_prev_, mode_x + in, ly, vy, -8.f * k, 1.f - smoothstep(0.f, 0.6f, k), rev, !roll);
            draw_mode_cell(g, pill_, mode_x + in, ly, vy, 8.f * (1.f - k), smoothstep(0.25f, 1.f, k), rev, !roll);
            nvgRestore(vg);
            if (roll) draw_repeat_tag(g, m.ev, mode_x + in, ly, rolls);
        } else {
            // Record: the lamp (hollow while counting in, filled while recording), what REC does
            // and its count; the legend line carries the record quantize and the notes of the pass.
            const NVGcolor rc = hex(T.rec);
            g.rec_lamp(mode_x + in + T.lamp_r, vy + T.fs20 * T.cap_h * .5f, !rt.count_in);
            const float tx = mode_x + in + 2 * T.lamp_r + U;
            const float adv = g.text_cap(tx, vy, kSansBold, T.fs20, NVG_ALIGN_LEFT, ink, rt.what);
            if (rt.num[0]) g.text_cap(tx + adv + U * .5f, vy, kMonoBold, T.fs20, NVG_ALIGN_LEFT, rc, rt.num);
            if (rt.erased) {
                g.text_cap(mode_x + in, ly, kMono, T.fs_legend, NVG_ALIGN_LEFT, rc, rt.sub);
            } else {
                char q[64];   // "REC · Q " + sub[40]
                std::snprintf(q, sizeof q, "REC \xC2\xB7 Q %s", rt.sub);
                g.legend(mode_x + in, ly, q, ink3);
                if (rt.notes[0]) g.text_cap(kTabX - in, ly, kSansSemi, T.fs_legend, NVG_ALIGN_RIGHT, rc, rt.notes);
            }
        }

        // Page tabs: five module cells; the page shown in ink with a heavy bar on the foot rule that
        // slides to it; pinned away from the hardware's page, the hand holds it (crop marks). They
        // fade out under the knob card.
        nvgSave(vg);
        nvgGlobalAlpha(vg, 1.f - app.card());
        const bool pinned = app.page() != app.hw_page();
        for (int i = 1; i < kTabPages; ++i) g.vrule(kTabX + kTabW * float(i), U, h - 2 * U, hex(T.rule_faint));
        for (int i = 0; i < kTabPages; ++i) {
            const bool on = int(app.page()) == i;
            g.text_cap(kTabX + kTabW * (float(i) + .5f), (h - T.fs15 * T.cap_h) * .5f, on ? kSansBold : kSansSemi, T.fs15,
                       NVG_ALIGN_CENTER, on ? ink : ink3, page_name(Page(i)));
        }
        g.rect(Gfx::snap(ul_x_.x + U * 1.5f), h - 1 - T.rule_heavy, kTabW - 3 * U, T.rule_heavy + 1, ink);
        if (pinned && int(app.page()) < kTabPages) g.hand(ul_x_.x + 1, 0, kTabW - 1, h - 1, 1.f, -3, T.hand_arm, ink);
        nvgRestore(vg);

        // LAUNCH (08 §4, §7): the grid queued patterns, mutes and solos land on. Anything waiting for
        // the line (a queued pattern, pending mutes / solos, STOP ALL) frames the cell in amber with
        // the count in amber type and a rule filling towards the line; STOP ALL pulses on the beat.
        {
            static const char* q[3] = {"OFF", "BEAT", "BAR"};
            const bool v9 = m.ev.version >= 9;
            const char* qs = v9 ? launch_quantize_name(m.ev.launch_quantize) : q[std::min<int>(m.ev.mute_quantize, 2)];
            const float pa = std::clamp(pend_a_.x, 0.f, 1.f);
            const bool stop_all = v9 && m.ev.stop_all_pending;
            const float fa = std::max(pa, stop_all ? 0.55f + 0.45f * pulse : 0.f);
            g.legend(launch_x + in, ly, "LAUNCH", fa > 0.5f ? hex(T.queue) : ink3);
            g.text_cap(launch_x + in, vy, kSansSemi, T.fs20, NVG_ALIGN_LEFT, fa > 0.5f ? hex(T.queue) : ink, qs);
            g.pending(launch_x + 1, 0, M - 1, h - 1, fa);
            if (pa > 0.01f) {
                const float prog = launch_progress(m.ev);
                if (prog >= 0) g.rect(launch_x + in, h - U - 1, (M - 2 * in) * prog, T.rule_heavy, hex(T.queue, pa));
                nvgSave(vg);
                nvgTranslate(vg, launch_x + M - in * .75f, ly + T.fs_legend * T.cap_h * .5f);
                nvgScale(vg, pend_pop_.x, pend_pop_.x);
                g.textf(0, 0, kSansBold, T.fs15, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.queue, pa), "%d", pend_shown_);
                nvgRestore(vg);
            }
        }

        // BAR: bar.beat; BEAT: four printed squares, the current one inked while playing.
        const double pos = m.ph.pos();
        const BarBeat bb = bar_beat_at(pos, m.bar16(), m.beat16());   // SQ13
        const int bar = bb.bar, beat = bb.beat, beats = m.beats_per_bar();
        g.legend(bar_x + in, ly, "BAR");
        g.textf(bar_x + in, vy + T.fs20 * T.cap_h, kMonoBold, T.fs20, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink, "%03d.%d", bar, beat);
        g.legend(beat_x + in, ly, "BEAT");
        const int ndots = beat_dots(beats);
        const float pitch = ndots > 4 ? 4.f * (U + 6) / float(ndots) : float(U + 6), dw = ndots > 4 ? pitch - 2 : float(U + 2);
        for (int b = 0; b < ndots; ++b) {
            const bool lit = m.ev.playing && b == beat_dot_lit(beat, beats);
            g.rect(beat_x + in + float(b) * pitch, vy + 2, dw, 2 * U - 2, lit ? hex(T.light, 0.8f + 0.2f * pulse) : hex(T.field));
        }

        // TEMPO: the number pops when it moves; while it moves the hand holds the cell (crop marks)
        // and the change since the gesture began shows on the legend line; TAP counts there too.
        // LV29 (v28 tempo_gliding): a queued project's tempo glides in over its bars: the number and
        // GLIDE -> its tempo in amber (it waits for the line, the hand is not on it).
        const bool gliding = m.ev.version >= 28 && m.ev.tempo_gliding;
        const float moved = !gliding && f.now - bpm_t_ < 1.5 ? 1.f - smoothstep(1.2f, 1.5f, float(f.now - bpm_t_)) : 0.f;
        g.legend(tempo_x + in, ly, "TEMPO");
        if (gliding) {
            if (m.ev.proj_queued_bpm > 0)
                g.textf(kPlayX - in, ly + T.fs_legend * T.cap_h, kSansSemi, T.fs_legend, NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE,
                        hex(T.queue), "GLIDE \xE2\x86\x92 %.1f", double(m.ev.proj_queued_bpm));
            else
                g.text(kPlayX - in, ly + T.fs_legend * T.cap_h, kSansSemi, T.fs_legend, NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE,
                       hex(T.queue), "GLIDE");
        } else if (moved > 0.01f && std::fabs(m.ev.bpm - bpm_from_) > 0.04f) {
            const float d = m.ev.bpm - bpm_from_;
            g.textf(kPlayX - in, ly + T.fs_legend * T.cap_h, kSansSemi, T.fs_legend, NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE,
                    hex(T.text2, moved), "%s%.1f", d > 0 ? "+" : "\xE2\x88\x92", double(std::fabs(d)));
        } else if (m.ev.tap_count) {
            g.textf(kPlayX - in, ly + T.fs_legend * T.cap_h, kSansSemi, T.fs_legend, NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE,
                    ink2, "TAP %d", int(m.ev.tap_count));
        } else if (m.ev.clock_mode != kClockInternal) {
            // MIDI clock (ST7): following a clock that arrives = the tempo and transport come from
            // outside (the panel's are refused), so it reads in ink; following with none arriving, or
            // only sending, stays quiet.
            const bool follow = (m.ev.clock_mode & kClockFollow) != 0;
            const char* what = follow ? (m.ev.clock_in ? "MIDI CLOCK IN" : "FOLLOW \xC2\xB7 NO CLOCK") : "CLOCK OUT";
            g.text(kPlayX - in, ly + T.fs_legend * T.cap_h, kSansSemi, T.fs_legend, NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE,
                   follow && m.ev.clock_in ? ink : ink3, what);
        } else if (m.ev.version >= 44) {   // WM1: the project's key on the legend line ("F MIN")
            g.textf(kPlayX - in, ly + T.fs_legend * T.cap_h, kSansSemi, T.fs_legend, NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE,
                    ink2, "%s %s", kNoteNames[m.ev.key_root % 12], kScaleShort[m.ev.key_scale < kScaleCount ? m.ev.key_scale : 0]);
        }
        if (moved > 0.01f || m.ev.tap_count) g.hand(tempo_x + 1, 0, kPlayX - tempo_x - 1, h - 1, m.ev.tap_count ? 1.f : moved, -3, T.hand_arm, ink);
        nvgSave(vg);
        const float tbase = vy - U * .5f + th::kTempo * T.cap_h;
        nvgTranslate(vg, tempo_x + in, tbase);
        nvgScale(vg, pop_.x, pop_.x);
        const float tw = m.ev.bpm > 0 ? g.textf(0, 0, kMonoBold, th::kTempo, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, gliding ? hex(T.queue) : ink,
                                                "%.1f", double(m.ev.bpm))
                                      : g.text(0, 0, kMonoBold, th::kTempo, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink3, "---.-");
        nvgRestore(vg);
        g.text(tempo_x + in + tw + U * .75f, tbase, kSansSemi, T.fs13, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink3, "BPM");

        // PLAY: running = the reversed cell with a ground triangle; stopped = an ink2 square.
        // Recording (or counting in): the red lamp in the cell's corner and a red rule along the top
        // edge of the screen, pulsing on the beat, so it reads from across the room.
        const float pcx = kPlayX + kPlayW * .5f, pcy = h * .5f;
        if (m.ev.playing) {
            g.reversed(kPlayX + 1, 0, kPlayW - 1, h - 1);
            nvgBeginPath(vg);
            nvgMoveTo(vg, pcx - U, pcy - 12);
            nvgLineTo(vg, pcx + 12, pcy);
            nvgLineTo(vg, pcx - U, pcy + 12);
            nvgClosePath(vg);
            nvgFillColor(vg, hex(T.ink));
            nvgFill(vg);
        } else {
            g.rect(pcx - 7, pcy - 7, 14, 14, ink2);
        }
        if (rec_.x > 0.01f) {
            const float k = std::clamp(rec_.x, 0.f, 1.f);
            g.rec_lamp(kPlayX + kPlayW - in + 2, in - 2, true, k);
            g.rect(0, 0, th::W * k, T.rule_heavy + 1, hex(T.rec, 0.55f + 0.45f * pulse));
        }

        // CPU: percentage and a 2 px meter; xruns in fine print on the legend line (red while fresh).
        const float cpu = std::max(0.f, cpu_.x);
        const NVGcolor cc = cpu > 0.9f ? hex(T.rec) : cpu > 0.7f ? ink : ink2;
        g.legend(cpu_x + in, ly, "CPU");
        const bool fresh = f.now - xrun_t_ < 3.0 && xruns_ > 0;
        if (xruns_ > 0)
            g.textf(th::W - in * .5f, ly + T.fs_legend * T.cap_h, kMono, T.fs9, NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE,
                    fresh ? hex(T.rec) : ink3, "X%u", xruns_);
        else if (m.online && m.ev.version >= 82 && m.ev.poly_voices)
            g.textf(th::W - in * .5f, ly + T.fs_legend * T.cap_h, kMono, T.fs9, NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE,
                    m.ev.poly_load >= 90 ? hex(T.warn) : ink2, "V%u%%", unsigned(m.ev.poly_load));
        if (m.online) g.textf(cpu_x + in, vy + T.fs16 * T.cap_h, kSansSemi, T.fs16, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, cc, "%d%%",
                              int(std::lround(cpu * 100)));
        else g.text(cpu_x + in, vy + T.fs16 * T.cap_h, kSansSemi, T.fs16, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink3,
                    m.engine ? "STALLED" : "OFFLINE");
        const float bw = M - 2 * in;
        g.rect(cpu_x + in, h - U * 1.5f, bw, T.rule_heavy, hex(T.field));
        g.rect(cpu_x + in, h - U * 1.5f, bw * std::min(1.f, cpu), T.rule_heavy, cc);
    }

    // One MODE cell content at `alpha`, shifted by dy: legend (what the pads do, or the mode a held
    // button returns to, or under a modifier the mode) and the reading (the mode, or the modifier).
    static void draw_mode_cell(Gfx& g, const Pill& p, float x, float ly, float vy, float dy, float alpha, float rev,
                               bool legend = true) {
        if (alpha < 0.01f || !p.name[0]) return;
        const NVGcolor ink = Gfx::rev_ink(hex(T.text, alpha), rev), ink3 = Gfx::rev_ink(hex(T.text3, alpha), rev);
        if (legend) g.legend(x, ly + dy, p.sub, p.kind == 1 ? hex(T.text2, alpha) : ink3);
        g.text_cap(x, vy + dy, kSansSemi, T.fs20, NVG_ALIGN_LEFT, ink, p.name);
    }

    // NOTE REPEAT on: "REPEAT 1/16" set on the MODE cell's legend line (cap top ly), in place of
    // what the pads do; the rate is EngineView.roll_rate. A note rolling: a reversed tag (engaged);
    // latched with nothing rolling: the same tag hollow, ruled in ink3 (ready, quiet).
    static void draw_repeat_tag(Gfx& g, const EngineView& ev, float x, float ly, bool rolls) {
        char s[24];
        std::snprintf(s, sizeof s, "REPEAT %s", roll_rate_name(ev.roll_rate));
        const float pad = T.badge_pad, cap = T.fs_legend * T.cap_h, w = legend_w(g, T.fs_legend, s) + 2 * pad;
        if (rolls) {
            g.reversed(x - pad, ly - pad, w, cap + 2 * pad);
            g.legend(x, ly, s, Gfx::rev_ink(hex(T.text), 1.f));
        } else {
            g.frame(x - pad, ly - pad, w, cap + 2 * pad, T.rule_w, hex(T.text3));
            g.legend(x, ly, s, hex(T.text2));
        }
    }

    // JAM REC (engine/jamrec.hpp) right-aligned at r, its block reaching the cell's rule at x1:
    // legend JAM and the file's number (Jams/jam-NNN.wav) over the running time after a filled lamp,
    // vermilion (it records), the time's baseline on the wordmark's (base). SAVING in ink2 while the
    // file closes. Frames lost because the card fell behind (jam_dropped): the block reverses in
    // vermilion and the legend reads GAPS, for the rest of the jam.
    static void draw_jam_panel(Gfx& g, const EngineView& ev, float r, float x1, float ly, float base) {
        const float U = T.grid_unit, lr = T.jam_lamp_r, size = T.fs16;
        const bool saving = ev.jam_state == 2, gaps = ev.jam_dropped > 0;
        char legend[16], value[16];
        if (gaps) std::snprintf(legend, sizeof legend, "JAM GAPS");
        else if (ev.jam_number) std::snprintf(legend, sizeof legend, "JAM %03u", unsigned(ev.jam_number % 1000));
        else std::snprintf(legend, sizeof legend, "JAM");
        if (saving) std::snprintf(value, sizeof value, "SAVING");
        else std::snprintf(value, sizeof value, "%u:%02u", unsigned(std::min<uint32_t>(ev.jam_seconds / 60, 999)), unsigned(ev.jam_seconds % 60));
        const Font vf = saving ? kSansSemi : kMonoBold;
        const float vw = g.measure(vf, size, value), lamp = saving ? 0.f : 2 * lr + U * .5f;
        const float w = std::max(legend_w(g, T.fs_legend, legend), vw + lamp);
        const NVGcolor red = hex(T.rec), ground = hex(T.ink);
        if (gaps) g.rect(r - w - U, 0, x1 - (r - w - U), base + U, red);
        const NVGcolor lc = gaps ? ground : red;
        g.legend(r, ly, legend, lc, NVG_ALIGN_RIGHT);
        g.text(r, base, vf, size, NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE, gaps ? ground : saving ? hex(T.text2) : red, value);
        if (!saving) g.circle(r - vw - U * .5f - lr, base - size * T.cap_h * .5f, lr, lc);
    }

    // KS3: KIT and the live kit's number right-aligned at r on the wordmark's baseline; the next kit
    // after an amber arrow while it waits for its pattern's line. The number at type.size.live: the
    // waiting change is part of a live decision (what comes next).
    static void draw_kit_panel(Gfx& g, const EngineView& ev, float r, float base) {
        const float U = T.grid_unit, size = T.fs_live;
        const int live = song_view::kit_live(ev), next = song_view::kit_next(ev);
        char a[8], b[16];
        std::snprintf(a, sizeof a, "%d", live + 1);
        if (next >= 0) std::snprintf(b, sizeof b, "\xE2\x86\x92%d", next + 1);
        else b[0] = 0;
        const float bw = b[0] ? g.measure(kMonoBold, size, b) + U * .5f : 0.f, aw = g.measure(kMonoBold, size, a);
        const NVGcolor amber = hex(T.queue);
        if (b[0]) g.text(r, base, kMonoBold, size, NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE, amber, b);
        g.text(r - bw, base, kMonoBold, size, NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE, hex(T.text), a);
        g.legend(r - bw - aw - U * .5f, base - T.fs_legend * T.cap_h, "KIT", b[0] ? amber : hex(T.text3), NVG_ALIGN_RIGHT);
    }

    // The project's name (caps, legend face) in at most max_w px, then the unsaved dot.
    static void draw_project_panel(Gfx& g, const Model& m, float x, float y, float max_w, float dirty_k) {
        char name[kProjectNameLen + 4];
        std::snprintf(name, sizeof name, "%.*s", kProjectNameLen, m.ev.project_name[0] ? m.ev.project_name : "UNTITLED");
        for (char* p = name; *p; ++p) *p = char(*p >= 'a' && *p <= 'z' ? *p - 32 : *p);
        const float dot = m.ev.project_dirty ? T.project_dot_r * 2 + 4 : 0.f, room = max_w - dot;
        float size = T.fs_project;
        auto width = [&](float sz) { return g.measure(kLegend, sz, name) + sz * T.track_label * float(std::strlen(name)); };
        float w = width(size);
        if (w > room) {
            size = std::max(T.project_min, size * room / w);
            w = width(size);
            for (std::size_t n = std::strlen(name); w > room && n > 1; --n) {
                std::snprintf(name + n - 1, sizeof name - (n - 1), "\xE2\x80\xA6");
                w = width(size);
            }
        }
        const float adv = g.label(x, y + size * T.cap_h, size, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, hex(T.text3), name);
        if (dirty_k > 0.01f) g.circle(x + adv + 3 + T.project_dot_r, y + size * T.cap_h * .5f, T.project_dot_r, hex(T.queue, dirty_k));
    }

    // The set list's place (setlist_logic.hpp set_header_tag), right-aligned at x1 on the legend line.
    static void draw_set_tag_panel(Gfx& g, const EngineView& ev, float x1, float ly) {
        char tag[32];
        bool pending = false;
        if (!set_header_tag(ev, tag, sizeof tag, &pending)) return;
        g.legend(x1, ly, tag, hex(pending ? T.queue : T.text3), NVG_ALIGN_RIGHT);
    }

    // D1 (v13): a project load waits for the launch line (or UNDO's swap back does): the project
    // that comes, "-> NAME", in amber (queued), and the bar it lands on, in place of the name.
    static void draw_queued_panel(Gfx& g, const Model& m, float x, float y, float max_w) {
        char name[kProjectNameLen + 8], bar[32];
        std::snprintf(name, sizeof name, "\xE2\x86\x92 %.*s", kProjectNameLen,
                      m.ev.proj_queued_name[0] ? m.ev.proj_queued_name : "UNTITLED");
        for (char* p = name; *p; ++p) *p = char(*p >= 'a' && *p <= 'z' ? *p - 32 : *p);
        char when[24];
        if (launch_feedback(m.ev, when, sizeof when))
            std::snprintf(bar, sizeof bar, " / %s", when);
        else std::snprintf(bar, sizeof bar, " \xC2\xB7 %u", unsigned(m.ev.proj_queued_bar + 1));
        auto width = [&](float sz, const char* s) { return g.measure(kLegend, sz, s) + sz * T.track_label * float(std::strlen(s)); };
        float size = T.fs_project;
        const float room = max_w - width(size, bar);
        float w = width(size, name);
        if (w > room) {
            size = std::max(T.project_min, size * room / w);
            w = width(size, name);
            for (std::size_t n = std::strlen(name); w > max_w - width(size, bar) && n > 4; --n) {
                std::snprintf(name + n - 1, sizeof name - (n - 1), "\xE2\x80\xA6");
                w = width(size, name);
            }
        }
        const NVGcolor q = hex(T.queue);
        const float adv = g.label(x, y + size * T.cap_h, size, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, q, name);
        g.label(x + adv, y + size * T.cap_h, size, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, q, bar);
    }

    bool press(Frame&, Pointer& p) override { return p.y < th::kHeaderH + 8; }
    void release(Frame& f, Pointer& p) override {
        if (p.moved) return;
        if (p.x >= kTabX && p.x < kTabX + kTabW * float(kTabPages)) {
            f.act.pin(Page(int((p.x - kTabX) / kTabW)));
        } else if (p.x >= T.mode_x && p.x < kTabX - 8) {
            if (f.m.sv.peek == Mode::Menu) {   // MENU is one set of pages: this cell lists them (no pad map over them)
                static const MenuItem kPages[] = {
                    {"PROJECTS", Command{}, false, Local::MenuPage, 0},
                    {"SET LIST", Command{}, false, Local::MenuPage, 4},
                    {"SETTINGS", Command{}, false, Local::MenuPage, 2},
                    {"FIND", Command{}, false, Local::MenuPage, 56},
                };
                f.act.menu(T.mode_x, th::kHeaderH, "MENU PAGES", kPages, 4);
            } else {
                f.act.app().toggle_pad_map();   // the MODE cell (what the pads do): the pad map, or away
            }
        } else if (p.x < T.mode_x) {
            f.act.pin(Page::Projects);   // the KERN mark: the project list
        } else if (p.x >= kPlayX - 8 && p.x < kPlayX + kPlayW + 8) {
            f.act.button(f.m.ev.playing ? Control::Stop : Control::Play);
        }
    }

private:
    Spring ul_x_{kTabX, th::kNav};
    Spring cpu_{0, T.sp_cpu};
    uint32_t xruns_ = 0;
    double xrun_t_ = -100;
    float bpm_ = 0, bpm_from_ = 0;
    double bpm_t_ = -100;
    Spring pop_{1, T.sp_pop};
    Spring rec_{0, T.sp_ui};
    Pill pill_{}, pill_prev_{};
    Spring pill_xf_{1, T.sp_hint};
    Spring pill_w_{0, T.sp_hint_w};
    double pill_t_ = -100;
    int pend_ = 0, pend_shown_ = 0;
    Spring pend_a_{0, T.sp_ui};
    Spring pend_pop_{1, T.sp_pop};
    Spring dirty_{0, T.sp_ui};
};

}  // namespace

Widget* make_header(Widget& parent) { return parent.add<Header>(); }

}  // namespace kern::ui
