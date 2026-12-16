// KERN UI: the settings pages' screens (UI40, the owner 2026-12-15: "we need proper screens for everything"). The
// panel's latched or held Q-Link pages had the strip and the OLEDs only. This draws, over the main area while one is
// up: NOTE settings (SHIFT + NOTE / SHIFT + STEP SEQ, or NOTE held), TEMPO (TAP TEMPO held), CLICK (SHIFT + TAP TEMPO),
// ARP (ARP held, SHIFT + ARP), RECORD (SHIFT + REC) and the GEN SONG panel. Each is a header, one picture of what the
// settings mean (the key on a keyboard, the tempo and its ramp, the arpeggio's order, the bar's grid, the song's parts
// by section) and the eight Q-Links as ruled cells, named, valued and scaled by `knob_info`, so the cells say exactly
// what the strip and the OLEDs say. Display only: the Q-Links, the strip's cells and the jog edit.
//
// A page that is only held (TAP TEMPO, NOTE, ARP: a tap on those buttons does something else) shows after kHeldDwell;
// a latched page, and the GEN panel, at once.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "core/scales.hpp"
#include "core/spine.hpp"
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/knobs.hpp"
#include "ui/app/theme.hpp"

namespace kern::ui {
namespace {

inline NVGcolor ink(float a = 1.f) { return hex(T.text, a); }
inline NVGcolor ink2(float a = 1.f) { return hex(T.text2, a); }
inline NVGcolor ink3(float a = 1.f) { return hex(T.text3, a); }
inline NVGcolor ink4(float a = 1.f) { return hex(T.faint, a); }
inline float U() { return T.grid_unit; }

constexpr double kHeldDwell = 0.35;   // seconds a held page waits: a tap on NOTE, TAP TEMPO or ARP is not a visit

bool page_target(KnobTarget t) {
    switch (t) {
    case KnobTarget::NoteSettings: case KnobTarget::Tempo: case KnobTarget::Click: case KnobTarget::Arp:
    case KnobTarget::Record: case KnobTarget::Gen:
        return true;
    default: return false;
    }
}

class PageView : public Widget {
public:
    bool hittable() const override { return false; }   // the page is for looking: touches reach what is under it

    void update(Frame& f) override {
        const KnobTarget kt = knob_target(f.m.sv);
        if (kt != kt_) {
            kt_ = kt;
            since_ = f.now;
        }
        const bool held_only = kt == KnobTarget::Tempo || (!f.m.sv.settings_latched && kt != KnobTarget::Gen);
        shown_ = !held_only || f.now - since_ >= kHeldDwell;
        if (!shown_) f.keep_alive();
    }

    void draw(Frame& f) override {
        if (!shown_) return;
        Gfx& g = f.g;
        const Model& m = f.m;
        const float u = U();
        const KnobTarget kt = knob_target(m.sv);
        g.rect(rect.x, rect.y, rect.w, rect.h, hex(T.bg));
        // Title, what it is about on the right, how it closes.
        char title[40], about[96], close[64];
        header(m, kt, title, sizeof title, about, sizeof about, close, sizeof close);
        const float ty = rect.y + (title_h() - T.fs30 * T.cap_h) * .5f;
        const float adv = g.text_cap(rect.x + 4 * u, ty, kSansBold, T.fs30, NVG_ALIGN_LEFT, ink(), title);
        g.legend(rect.x + 4 * u + adv + 3 * u, rect.y + title_h() * .5f - u * .5f, about, ink2());
        g.legend(rect.r() - 4 * u, rect.y + title_h() * .5f - u * .5f, close, ink3(), NVG_ALIGN_RIGHT);
        g.hrule(rect.x, rect.y + title_h() - 1, rect.w);
        // The picture, then the Q-Links.
        const Rect hero = hero_rect(kt);
        switch (kt) {
        case KnobTarget::NoteSettings: draw_note(f, hero); break;
        case KnobTarget::Tempo: draw_tempo(f, hero); break;
        case KnobTarget::Click: draw_click(f, hero); break;
        case KnobTarget::Arp: draw_arp(f, hero); break;
        case KnobTarget::Record: draw_record(f, hero); break;
        case KnobTarget::Gen: draw_gen(f, hero); break;
        default: break;
        }
        draw_cells(f, kt);
    }

private:
    KnobTarget kt_ = KnobTarget::TrackParams;
    double since_ = 0;
    bool shown_ = false;

    float title_h() const { return 7 * U(); }
    // Eight cells in two rows of four (TEMPO: one row of four) under the picture.
    int cell_rows(KnobTarget kt) const { return kt == KnobTarget::Tempo ? 1 : 2; }
    float cell_h() const { return 13 * U(); }
    float cells_y(KnobTarget kt) const { return rect.b() - 4 * U() - float(cell_rows(kt)) * cell_h(); }
    Rect hero_rect(KnobTarget kt) const {
        const float y = rect.y + title_h() + 6 * U();
        return {rect.x + 4 * U(), y, rect.w - 8 * U(), cells_y(kt) - 5 * U() - y};
    }

    static void header(const Model& m, KnobTarget kt, char* title, size_t tn, char* about, size_t an, char* close, size_t cn) {
        const int sel = m.ev.selected_track < kMaxTracks ? m.ev.selected_track : 0;
        const bool latched = m.sv.settings_latched != 0;
        const bool bars = m.ev.version >= 40 && m.sv.note_page_bars;
        about[0] = close[0] = 0;
        switch (kt) {
        case KnobTarget::NoteSettings:
            std::snprintf(title, tn, "%s", bars ? "STEP" : "NOTE");
            std::snprintf(about, an, "T%d \xC2\xB7 %s \xC2\xB7 %s, ROOT, OCTAVE", sel + 1, m.ev.tracks[sel].name, "SCALE");
            std::snprintf(close, cn, "%s", latched ? (bars ? "SHIFT + STEP SEQ CLOSES" : "SHIFT + NOTE CLOSES") : "LET GO OF NOTE");
            break;
        case KnobTarget::Tempo:
            std::snprintf(title, tn, "TEMPO");
            std::snprintf(about, an, "Q1 TEMPO \xC2\xB7 Q2-Q3 RAMP \xC2\xB7 JOG PUSH RUNS IT \xC2\xB7 Q4 VARISPEED");
            std::snprintf(close, cn, "LET GO OF TAP TEMPO");
            break;
        case KnobTarget::Click:
            std::snprintf(title, tn, "CLICK");
            std::snprintf(about, an, "LEVEL, SOUND, COUNT-IN, TEMPO, CLOCK");
            std::snprintf(close, cn, "SHIFT + TAP TEMPO CLOSES");
            break;
        case KnobTarget::Arp:
            std::snprintf(title, tn, "ARP");
            std::snprintf(about, an, "T%d \xC2\xB7 %s \xC2\xB7 %s", sel + 1, m.ev.tracks[sel].name, m.ev.arp_on ? "ON" : "OFF (TAP ARP)");
            std::snprintf(close, cn, "%s", latched ? "SHIFT + ARP CLOSES" : "LET GO OF ARP");
            break;
        case KnobTarget::Record:
            std::snprintf(title, tn, "RECORD");
            std::snprintf(about, an, "WHAT REC DOES AND WHERE IT WRITES");
            std::snprintf(close, cn, "SHIFT + REC CLOSES");
            break;
        case KnobTarget::Gen:
            std::snprintf(title, tn, "GEN SONG");
            std::snprintf(about, an, "%s \xC2\xB7 KNOBS: NEXT BANK", m.sv.gen_bank ? "HARMONY" : "SHAPE");
            std::snprintf(close, cn, "%s", m.ev.gen_cand ? "PUSH KEEPS \xC2\xB7 UNDO REVERTS \xC2\xB7 A MODE BUTTON LEAVES" : "A MODE BUTTON LEAVES");
            break;
        default: title[0] = 0; break;
        }
    }

    // ---- the Q-Link cells ----

    void draw_cells(Frame& f, KnobTarget kt) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const float u = U();
        const int rows = cell_rows(kt);
        const float cw = (rect.w - 8 * u) / 4.f, ch = cell_h(), y0 = cells_y(kt);
        for (int i = 0; i < 4 * rows; ++i) {
            const KnobInfo k = knob_info(m, i, -1);
            const float x = rect.x + 4 * u + cw * float(i % 4), y = y0 + ch * float(i / 4);
            g.ruled_cell(x, y, cw, ch);
            if (!k.name[0]) continue;
            char lg[48];
            std::snprintf(lg, sizeof lg, "%s  \xC2\xB7  Q%d", k.name, i + 1);
            g.legend(x + 2 * u, y + 2 * u, lg, ink2());
            char num[16], unit[16];
            value_unit(k.text, num, sizeof num, unit, sizeof unit);
            const float vy = y + 5 * u;
            const float adv = g.text_cap(x + 2 * u, vy, kSansBold, T.fs24, NVG_ALIGN_LEFT, k.queued ? hex(T.queue) : ink(), num);
            if (unit[0]) g.text_cap(x + 2 * u + adv + u, vy + (T.fs24 - T.fs12) * T.cap_h, kSansBold, T.fs12, NVG_ALIGN_LEFT, ink3(), unit);
            if (!k.plain && !k.keep) {
                Gfx::Scale s;
                s.value = k.value;
                s.base = k.base;
                s.bipolar = k.bipolar;
                g.scale(x + 2 * u, y + ch - 3 * u, cw - 4 * u, s);
            }
        }
    }

    // ---- NOTE: the key ----

    void draw_note(Frame& f, const Rect& r) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const float u = U();
        const int sc = m.sv.scale < kScaleCount ? m.sv.scale : 0, root = m.sv.root % 12;
        const Scale& s = kScales[sc];
        bool in[12] = {};
        for (int i = 0; i < s.n; ++i) in[s.steps[i] % 12] = true;
        char lg[96];
        std::snprintf(lg, sizeof lg, "KEY  \xC2\xB7  %s %s  \xC2\xB7  %d NOTES  \xC2\xB7  PADS PLAY OCTAVE %d", kNoteNames[root], s.name, s.n, int(m.sv.note_octave));
        g.legend(r.x, r.y, lg, ink2());
        const float y = r.y + 4 * u, h = std::min(r.h - 4 * u, 16 * u), cw = r.w / 12.f;
        for (int i = 0; i < 12; ++i) {
            const Rect c{r.x + cw * float(i), y, cw, h};
            g.ruled_cell(c.x, c.y, c.w, c.h);
            const bool on = in[i];
            if (on) g.reversed(c.x + 1, c.y + 1, c.w - 1, c.h - 1);
            const char* nn = kNoteNames[(root + i) % 12];
            g.text_cap(c.cx(), c.cy() - T.fs20 * T.cap_h * .5f, kSansBold, T.fs20, NVG_ALIGN_CENTER, on ? hex(T.ink) : ink4(), nn);
            if (i == 0) g.hand(c.x + 2, c.y + 2, c.w - 4, c.h - 4, 1.f, -2, 6, on ? hex(T.ink) : ink());   // the root
        }
    }

    // ---- TEMPO and CLICK ----

    void draw_tempo(Frame& f, const Rect& r) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const float u = U();
        const EngineView& ev = m.ev;
        char num[24];
        std::snprintf(num, sizeof num, "%.1f", double(ev.bpm));
        const float size = std::min(T.fs34 * 3.f, r.h * .7f / T.cap_h);
        const float adv = g.text_cap(r.x, r.y + 3 * u, kSansBold, size, NVG_ALIGN_LEFT, ink(), num);
        g.legend(r.x + adv + 2 * u, r.y + 3 * u + size * T.cap_h - 2 * u, "BPM", ink3());
        // The ramp: from the tempo now to its target over its bars, how far it has run.
        const float to = float(ev.tramp_bars_left_x10 > 0 ? ev.tramp_target : float(m.sv.ramp_to_lo | m.sv.ramp_to_hi << 8) / 10.f);
        const bool run = ev.tramp_bars_left_x10 > 0;
        const float bx = r.x + r.w * .55f, bw = r.w * .45f, by = r.y + 3 * u;
        char lg[64];
        if (to >= 30.f) std::snprintf(lg, sizeof lg, "RAMP  \xC2\xB7  %s  %.1f BPM  \xC2\xB7  %d BAR%s", run ? "RUNNING TO" : "TO", double(to), int(m.sv.ramp_bars), m.sv.ramp_bars == 1 ? "" : "S");
        else std::snprintf(lg, sizeof lg, "RAMP  \xC2\xB7  NOT SET  \xC2\xB7  Q2 SETS THE TARGET");
        g.legend(bx, by, lg, run ? hex(T.queue) : ink2());
        g.ruled_cell(bx, by + 3 * u, bw, 4 * u);
        if (run && m.sv.ramp_bars > 0) {
            const float left = float(ev.tramp_bars_left_x10) / 10.f / float(m.sv.ramp_bars);
            g.rect(bx + 1, by + 3 * u + 1, (bw - 2) * (1.f - std::min(left, 1.f)), 4 * u - 2, hex(T.queue));
        }
        g.legend(bx, by + 9 * u, !run ? "JOG PUSH WITH TAP TEMPO HELD RUNS IT" : "JOG PUSH WITH TAP TEMPO HELD STOPS IT", ink3());
        // The beat.
        const int beats = ev.meter_num ? ev.meter_num : 4;
        const float cw = std::min(8 * u, bw / float(std::max(beats, 1)));
        for (int b = 0; b < beats; ++b) {
            const Rect c{bx + cw * float(b), by + 13 * u, cw - u, 3 * u};
            g.ruled_cell(c.x, c.y, c.w, c.h);
            if (ev.playing && int(ev.beat) % beats == b) g.reversed(c.x + 1, c.y + 1, c.w - 1, c.h - 1);
        }
    }

    void draw_click(Frame& f, const Rect& r) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const float u = U();
        const EngineView& ev = m.ev;
        const float cw = std::min(28 * u, r.w / 3.f);
        const bool on = ev.metronome != 0;
        Rect a{r.x, r.y + 3 * u, cw, 10 * u};
        g.ruled_cell(a.x, a.y, a.w, a.h);
        if (on) g.reversed(a.x + 1, a.y + 1, a.w - 1, a.h - 1);
        g.text_cap(a.cx(), a.cy() - T.fs30 * T.cap_h * .5f, kSansBold, T.fs30, NVG_ALIGN_CENTER, on ? hex(T.ink) : ink3(), on ? "CLICK ON" : "CLICK OFF");
        char lg[64];
        std::snprintf(lg, sizeof lg, "COUNT-IN  \xC2\xB7  %s", ev.count_in ? (ev.count_in > 1 ? "2 BARS" : "1 BAR") : "OFF");
        g.legend(r.x + cw + 4 * u, r.y + 3 * u, lg, ink2());
        std::snprintf(lg, sizeof lg, "%.1f BPM  \xC2\xB7  %s", double(ev.bpm), ev.tempo_gliding ? "GLIDING TO A QUEUED PROJECT'S" : "MIDI CLOCK AND TEMPO ARE IN THE CELLS BELOW");
        g.legend(r.x + cw + 4 * u, r.y + 7 * u, lg, ink3());
    }

    // ---- ARP: the order it plays ----

    void draw_arp(Frame& f, const Rect& r) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const float u = U();
        const EngineView& ev = m.ev;
        const int sel = ev.selected_track < kMaxTracks ? ev.selected_track : 0;
        const int mode = ev.arp_mode < kArpModes ? ev.arp_mode : 0, octs = std::clamp<int>(ev.arp_octaves, 1, 4);
        char lg[96];
        std::snprintf(lg, sizeof lg, "ORDER  \xC2\xB7  %s  \xC2\xB7  %s  \xC2\xB7  %d OCTAVE%s  \xC2\xB7  GATE %d%%%s", arp_mode_name(mode), arp_rate_name(ev.arp_rate), octs,
                      octs == 1 ? "" : "S", int(ev.arp_gate), ev.arp_latch ? "  \xC2\xB7  LATCH" : "");
        g.legend(r.x, r.y, lg, ink2());
        // Four held notes, as degrees 0..3, over the octaves; the order the mode plays them in.
        const int held = 4, n = held * octs;
        int seq[64], len = 0;
        if (mode == 0 || mode == 4) {   // UP; PLAYED: the order they were played in (shown as the notes 1 3 2 4)
            static const int played[4] = {0, 2, 1, 3};
            for (int i = 0; i < n; ++i) seq[len++] = mode == 4 ? (i / held) * held + played[i % held] : i;
        } else if (mode == 1) {         // DOWN
            for (int i = n - 1; i >= 0; --i) seq[len++] = i;
        } else if (mode == 2) {         // UPDOWN: up, then down without repeating the ends
            for (int i = 0; i < n; ++i) seq[len++] = i;
            for (int i = n - 2; i >= 1; --i) seq[len++] = i;
        } else {                        // RANDOM: a fixed scatter, only to show it has no order
            for (int i = 0; i < n; ++i) seq[len++] = (i * 5 + 3) % n;
        }
        const int cols = std::min(len, 32);
        const float y = r.y + 4 * u, h = r.h - 4 * u, cw = r.w / float(std::max(cols, 1));
        g.ruled_cell(r.x, y, r.w, h);
        const float gate = float(std::clamp<int>(ev.arp_gate, 5, 100)) / 100.f;
        for (int i = 0; i < cols; ++i) {
            const float v = (float(seq[i]) + 1.f) / float(std::max(n, 1));
            const float bh = std::max(2.f, (h - 2 * u) * v);
            const bool now = ev.arp_on && ev.arp_last_note > 0 && int(ev.arp_index) % std::max(cols, 1) == i;
            g.rect(r.x + cw * float(i) + 1.f, y + h - u - bh, std::max(2.f, (cw - 2.f) * gate), bh, now ? hex(T.queue) : track_col(ev.tracks[sel].colour));
        }
    }

    // ---- RECORD: the bar and its grid ----

    void draw_record(Frame& f, const Rect& r) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const float u = U();
        const EngineView& ev = m.ev;
        const bool over = m.sv.rec_overdub != 0;
        const float cw = std::min(36 * u, r.w * .35f);
        const Rect a{r.x, r.y + 3 * u, cw, 10 * u};
        g.ruled_cell(a.x, a.y, a.w, a.h);
        RecBadgeText state;
        const bool active = rec_badge_text(m, state);
        const char* next = over ? "OVERDUB" : "REPLACE";
        g.legend(a.x, r.y, active ? "NOW" : "NEXT REC", active ? hex(T.rec) : ink2());
        if (active) g.reversed(a.x + 1, a.y + 1, a.w - 1, a.h - 1);
        g.rec_lamp(a.x + 4 * u, a.cy(), active);
        g.text_cap(a.cx() + 2 * u, a.cy() - T.fs24 * T.cap_h * .5f, kSansBold, T.fs24, NVG_ALIGN_CENTER, active ? hex(T.ink) : ink(), active ? state.what : next);
        char lg[96];
        if (active) std::snprintf(lg, sizeof lg, "NEXT REC   %s", next);
        else std::snprintf(lg, sizeof lg, "%s", over ? "ADD NOTES TO THE LOOP" : "CLEAR ONE CYCLE, THEN ADD NOTES");
        g.legend(a.x, a.b() + 2 * u, lg, ink3());
        // The bar's sixteenths, and where a played note lands: the record quantize.
        const int q = std::min<int>(ev.rec_quantize, 2);   // 0 OFF, 1 1/16, 2 1/32
        const float gx = r.x + cw + 6 * u, gw = r.r() - gx, gy = r.y + 3 * u;
        std::snprintf(lg, sizeof lg, "A NOTE LANDS ON  \xC2\xB7  %s", q == 0 ? "NOTHING: TO THE TICK" : q == 1 ? "THE NEAREST 1/16" : "THE NEAREST 1/32");
        g.legend(gx, r.y, lg, ink2());
        g.ruled_cell(gx, gy, gw, 10 * u);
        const int lines = q == 2 ? 32 : 16;
        for (int i = 0; i < lines; ++i) {
            const float lx = gx + gw * float(i) / float(lines);
            const bool beat = i % (lines / 4) == 0;
            g.rect(lx, gy + (beat ? 0.f : 3 * u), 1.f, beat ? 10 * u : 7 * u, q == 0 ? ink4() : beat ? ink() : ink2());
        }
        if (q == 0) g.legend(gx + gw * .5f, gy + 4 * u, "FREE", ink3(), NVG_ALIGN_CENTER);
        const int t = record_lane(ev);
        const float y = r.b() - 9 * u;
        if (t < 0) {
            if (state.erase) g.text_cap(r.x, y, kSansBold, T.fs24, NVG_ALIGN_LEFT, hex(T.rec), state.sub);
            return;
        }
        const auto& tr = ev.tracks[t];
        const int len = std::clamp(int(tr.length), 1, kTrackSteps);
        const auto tc = track_col(tr.colour);
        const char* role = state.erase ? "ERASING" : ev.rec_to ? "PINNED TRACK" : "FOLLOW";
        std::snprintf(lg, sizeof lg, "%s    %02d", role, t + 1);
        g.legend(r.x, y, lg, state.erase ? hex(T.rec) : ink2());
        g.text_fit(r.x, y + 6 * u, cw, kSansBold, T.fs30, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, tc, tr.name);
        std::snprintf(lg, sizeof lg, "%d STEPS", len);
        g.legend(gx, y, lg, ink2());
        if (active && !state.erase) {
            if (ev.rec_replace_left) std::snprintf(lg, sizeof lg, "%d STEPS TO OVERDUB", int(ev.rec_replace_left));
            else std::snprintf(lg, sizeof lg, "%d NOTES THIS PASS", int(ev.rec_pass_notes));
            g.legend(r.r(), y, lg, ink2(), NVG_ALIGN_RIGHT);
        }
        // The real destination, at its own length. A red underline includes
        // edits to locks and cleared steps, even where no note now remains.
        const float step = gw / float(len);
        const float pos = m.lane_pos(t);
        const uint64_t trigs = m.trigs(t);
        for (int i = 0; i < len; ++i) {
            const float x = gx + i * step;
            const float w = step - (i % 4 == 3 ? 4 : 2);
            const bool hit = (trigs >> i) & 1u;
            g.rect(x, y + 3 * u, w, 5 * u, hit ? tc : hex(i % 4 ? T.field : T.field_beat));
            if (pos >= 0 && int(pos) == i) g.rect(x, y + 2 * u, w, u * .5f, ink());
            if (active && t == ev.rec_track && ((ev.rec_written64 >> i) & 1u))
                g.rect(x, y + 8.5f * u, w, u * .5f, hex(T.rec));
        }
    }

    // ---- GEN SONG: the parts by section ----

    void draw_gen(Frame& f, const Rect& r) {
        Gfx& g = f.g;
        const Model& m = f.m;
        const float u = U();
        const EngineView& ev = m.ev;
        const int sections = std::clamp<int>(ev.gen_have ? ev.gen_sections : ev.gen_dial[kSpineDialSections], 1, kSpineSections);
        char lg[96];
        if (ev.gen_have) std::snprintf(lg, sizeof lg, "%d SECTIONS \xC2\xB7 %d BARS \xC2\xB7 FROM PATTERN %d%s", int(ev.gen_sections), int(ev.gen_bars), int(ev.gen_block) + 1,
                                       ev.gen_cand ? "  \xC2\xB7  A CANDIDATE PLAYS" : "");
        else std::snprintf(lg, sizeof lg, "NOT GENERATED YET  \xC2\xB7  PAD 8 OF ROW 8 GENERATES");
        g.legend(r.x, r.y, lg, ev.gen_cand ? hex(T.queue) : ink2());
        const float lw = 12 * u, y0 = r.y + 4 * u, rh = std::min(4 * u, (r.h - 8 * u) / float(sections));
        const float cw = std::min(12 * u, (r.w - lw) / float(kSpineParts));
        for (int p = 0; p < kSpineParts; ++p) {
            g.legend(r.x + lw + cw * float(p) + cw * .5f, y0 - 1 * u, spine_part_name(p), (ev.gen_locked >> p) & 1 ? ink() : ink3(), NVG_ALIGN_CENTER);
            if ((ev.gen_locked >> p) & 1) g.hrule(r.x + lw + cw * float(p) + 1, y0 + 1, cw - 2, ink());
        }
        for (int s = 0; s < sections; ++s) {
            const float y = y0 + 2 * u + rh * float(s);
            g.legend(r.x, y + rh * .5f - u * .5f, spine_section_name(ev.gen_have ? ev.gen_kind[s] : s), ink2());
            for (int p = 0; p < kSpineParts; ++p) {
                const Rect c{r.x + lw + cw * float(p), y, cw, rh};
                g.ruled_cell(c.x, c.y, c.w, c.h);
                if (ev.gen_have && ((ev.gen_present[s] >> p) & 1)) g.reversed(c.x + 1, c.y + 1, c.w - 1, c.h - 1);
            }
        }
    }
};

}  // namespace

Widget* make_page_view(Widget& parent) { return parent.add<PageView>(); }

bool page_view_up(const Model& m) {
    return panel_look() && m.ev.version >= 57 && page_target(knob_target(m.sv)) && !m.sv.viz && !m.sv.saver;
}

}  // namespace kern::ui
