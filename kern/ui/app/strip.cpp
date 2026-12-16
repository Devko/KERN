// KERN UI: the Q-Link strip, eight cells in the order of the knobs (08 §5). Mirrors what the knobs
// edit right now; a touched knob's cell rises and its ring enlarges while the rest dim (G9); a held
// step inverts the band and the cell headers (G1). A vertical drag on a cell changes its value, a
// double tap resets it, a long press opens its menu; a tap on a bank tab brings that bank.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "ui/app/app.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/hints.hpp"
#include "ui/app/knobs.hpp"
#include "ui/app/live_row.hpp"
#include "ui/app/perform_bank.hpp"
#include "ui/app/presets.hpp"
#include "ui/app/saved.hpp"
#include "ui/app/theme.hpp"
#include "ui/app/touch.hpp"

namespace kern::ui {
namespace {

const float& kBandH = T.strip_band_h;

class Strip : public Widget {
public:
    bool hittable() const override { return true; }

    void update(Frame& f) override {
        const Model& m = f.m;
        const uint8_t touched = uint8_t(m.sv.qlink_touched | screen_touch_);
        for (int i = 0; i < 8; ++i) {
            const bool t = touched >> i & 1u;
            const bool turning = m.sv.qlink_last_turn_s[i] < 0.25f;
            rise_[i].set(t ? 1.f : 0.f);
            dim_[i].set(touched && !t ? 0.6f : 1.f);
            glow_[i].set(t ? 1.f : turning ? 0.6f : 0.f);
            if (rise_[i].step(f.dt)) f.keep_alive();
            if (dim_[i].step(f.dt)) f.keep_alive();
            if (glow_[i].step(f.dt)) f.keep_alive();
        }
        const KnobTarget kt = knob_target(m.sv);
        const bool held = kt == KnobTarget::StepLocks || kt == KnobTarget::SceneEdit || kt == KnobTarget::Trig || kt == KnobTarget::Section ||
                          (kt == KnobTarget::TrackParams && f.act.app().screen_held_step() >= 0);
        invert_.set(held ? 1.f : 0.f);
        if (invert_.step(f.dt)) f.keep_alive();
        // What the knobs address changed (KNOBS, MIXER page, mode, track): the cells flip in, left
        // to right, so the change is seen even with the eyes on the pads.
        const int tab = tab_index(m);
        const int key = int(kt) * 64 + tab * 16 + (on_sound_bank(kt) ? m.ev.selected_track % 16 : 0);
        if (key != key_) {
            if (key_ >= 0) {
                swap_t_ = f.now;
                const bool fwd = kt != kt_ || (tab_ == 3 && tab == 0) || (tab > tab_ && !(tab_ == 0 && tab == 3));
                swap_dir_ = fwd ? 1.f : -1.f;
            }
            key_ = key;
            tab_ = tab;
            kt_ = kt;
        }
        if (f.now - swap_t_ < 0.5) f.keep_alive();
        tabs_on_ = has_tabs(m);
        n_tabs_ = tab_count(m);
        tab_x_.set(float(tab));
        if (tab_x_.step(f.dt)) f.keep_alive();
        // Band: a new content cross-fades in; a held control's pill appearing (or changing) flashes.
        const Band b = make_band(f);
        if (b.pill != band_.pill || std::strcmp(b.control, band_.control) || std::strcmp(b.text, band_.text) ||
            std::strcmp(b.context, band_.context) || b.dot != band_.dot) {
            const bool first = !band_.text[0];
            if (b.pill && std::strcmp(b.control, band_.control)) band_flash_t_ = f.now;
            band_prev_ = band_;
            band_ = b;
            band_xf_.snap(first ? 1.f : 0.f);
            band_xf_.set(1.f);
        }
        band_pw_.set(band_.pill ? pill_w(f.g, band_) : 0.f);
        if (band_xf_.step(f.dt)) f.keep_alive();
        if (band_pw_.step(f.dt)) f.keep_alive();
        if (f.now - band_flash_t_ < 4.0 * double(T.hint_flash)) f.keep_alive();
        rx_.update(m, f.now);   // D4: a restore (SHIFT + touch) answers on its cell
        if (rx_.live(f.now)) f.keep_alive();
    }

    // The band's tabs: sound banks on the track page, mixer pages in MIXER; -1 none.
    // FX5 (v45, the panel look): six tabs, the track's banks then INSERT 1 / 2, MIXER's LEVEL .. SEND D.
    static int tab_index(const Model& m) {
        const KnobTarget kt = knob_target(m.sv);
        if (on_sound_bank(kt)) return m.sv.qlink_bank & 3;
        if (insert_bank(m)) return 4 + m.sv.fx_bank;
        if (kt == KnobTarget::Mixer) return m.sv.mixer_page < 6 || tab_count(m) == 7 ? std::min<int>(m.sv.mixer_page, 6) : 0;   // FX11: GROUP is the seventh tab
        if (kt == KnobTarget::Trig) return m.sv.trig_page & 1;
        return 0;
    }
    static bool has_tabs(KnobTarget kt) { return on_sound_bank(kt) || kt == KnobTarget::Mixer; }
    static bool insert_bank(const Model& m) { return knob_target(m.sv) == KnobTarget::FxSlot && m.sv.fx_bank < 2; }
    static bool has_tabs(const Model& m) { return has_tabs(knob_target(m.sv)) || insert_bank(m); }
    // MIXER's seventh tab is GROUP (FX11, v47), reached by KNOBS past SEND D; the sound banks keep six.
    static int tab_count(const Model& m) {
        return panel_look() && m.ev.version >= 47 && knob_target(m.sv) == KnobTarget::Mixer ? 7 : panel_look() && m.ev.version >= 45 ? 6 : 4;
    }
    static const char* tab_name(const Model& m, int b) {
        static const char* const kSix[6] = {"SOUND", "FILTER", "FX", "TRIG", "INSERT 1", "INSERT 2"};
        if (knob_target(m.sv) == KnobTarget::Mixer) return mixer_page_name(b);
        return tab_count(m) >= 6 ? kSix[b % 6] : bank_name(b);
    }

    // The band's content: the next action while something is held or armed, else what the knobs
    // address (the title).
    struct Band {
        bool pill = false;
        HintTone tone = HintTone::Hand;
        uint8_t dot = 0;        // title: 0 none, 1 the track's colour, 2 record red
        char control[24] = {};
        char text[256] = {};
        char context[32] = {};
    };
    static Band make_band(Frame& f) {
        const Model& m = f.m;
        App& app = f.act.app();
        Band out;
        Hint h;
        const int ht = app.held_track();
        // No engine (WAITING FOR ENGINE): the views are empty or stale, so no prompt ("PLAY starts
        // A1 at 1.1" would promise what nothing can do).
        if (m.engine && next_action(m.sv, m.ev, app.held_step(), __builtin_popcountll(app.held_mask(ht)), ht, h)) {
            out.pill = true;
            out.tone = h.tone;
            std::snprintf(out.control, sizeof out.control, "%s", h.control);
            std::snprintf(out.text, sizeof out.text, "%s", h.text);
            std::snprintf(out.context, sizeof out.context, "%s", h.context);
            return out;
        }
        // A macro learning (SHIFT + KNOBS, on any knob page): which, how far, and how it ends.
        LearnPrompt lp;
        if (m.engine && (xy_learn_prompt(m.ev, lp) || macro_learn_prompt(m.ev, lp))) {
            out.pill = true;
            out.tone = HintTone::Hand;
            std::snprintf(out.control, sizeof out.control, "%s", lp.control);
            std::snprintf(out.text, sizeof out.text, "%s", lp.text);
            return out;
        }
        const KnobTarget kt = knob_target(m.sv);
        const int sel = m.ev.selected_track;
        const int hstep = app.held_step();
        char* band = out.text;
        switch (kt) {
        case KnobTarget::Mixer:
            std::snprintf(band, sizeof out.text, "MIXER  \xC2\xB7  TRACKS %d-%d", m.bank_first_track() + 1,
                          m.bank_first_track() + 8);
            break;
        case KnobTarget::FxSlot: {   // FX4 (v45): a slot bank; FX5 draws the slot itself
            if (m.sv.fx_bank == kFxPanelGroupsBank) {   // FX11
                std::snprintf(band, sizeof out.text, "GROUPS  \xC2\xB7  Q1-Q4 FADERS  \xC2\xB7  TOUCH Q5-Q8: MUTE");
                break;
            }
            if (m.sv.fx_bank == kFxPanelMasteringBank || m.sv.fx_bank == kFxPanelSidechainBank) {   // SN10 / SN11
                std::snprintf(band, sizeof out.text, "%s  \xC2\xB7  Q1-Q8  \xC2\xB7  %s",
                              m.sv.fx_bank == kFxPanelMasteringBank ? "MASTERING" : "SIDECHAIN",
                              m.sv.fx_bank == kFxPanelMasteringBank ? "THE MASTER CHAIN" : "WHAT DUCKS AND HOW LONG");
                break;
            }
            const int fs = m.sv.fx_bank % kFxPanelAll;
            std::snprintf(band, sizeof out.text, "%s  \xC2\xB7  %s  \xC2\xB7  %s", fx_panel_name(fs), fx_knob_at(m.ev, fs, 0).text,
                          m.sv.fx_picker ? "PADS: PICK A TYPE, ROW 8: BYPASS, PRESETS, OFF" : "HOLD Q1: TYPES ON THE PADS");
            break;
        }
        case KnobTarget::Master:
            std::snprintf(band, sizeof out.text, "%s", m.sv.master_bank ? "MASTER 2  \xC2\xB7  SET-UP  \xC2\xB7  KNOBS FLIPS" : "MASTER  \xC2\xB7  PLAYED LIVE  \xC2\xB7  KNOBS: SET-UP");
            break;
        case KnobTarget::NoteSettings:   // SQ4: Q6 SPEED, Q7 PLAY of the selected track; LV31: Q8 LAYOUT (v27)
            if (m.ev.version >= 40 && m.sv.note_page_bars)   // WM14: SHIFT + STEP SEQ
                std::snprintf(band, sizeof out.text, "STEP  \xC2\xB7  SCALE, ROOT, OCTAVE  \xC2\xB7  TRACK BARS, SPEED, PLAY");
            else
                std::snprintf(band, sizeof out.text, "NOTE  \xC2\xB7  SCALE, ROOT, OCTAVE%s%s", m.ev.version >= 23 ? "  \xC2\xB7  TRACK SPEED, PLAY" : "",
                              m.ev.version >= 27 ? ", LAYOUT" : "");
            break;
        case KnobTarget::Tempo:
            std::snprintf(band, sizeof out.text, "TAP TEMPO  \xC2\xB7  Q1 TEMPO%s", m.ev.version >= 61 ? ", Q2 RAMP TO, Q3 OVER (JOG PUSH RUNS IT), Q4 VARISPEED" : "");
            break;
        case KnobTarget::Click:
            // LV26: Q7 CLICK OUT (EngineView v24); LV29: Q8 TEMPO GLIDE (v28).
            std::snprintf(band, sizeof out.text, "CLICK  \xC2\xB7  LEVEL, SOUND, COUNT-IN, TEMPO, CLOCK%s%s  \xC2\xB7  SHIFT + TAP TEMPO CLOSES",
                          m.ev.version >= 24 ? ", OUT" : "", m.ev.version >= 28 ? ", GLIDE" : "");
            break;
        case KnobTarget::Settings:   // MENU's SETTINGS page (23 §4)
            std::snprintf(band, sizeof out.text, "SETTINGS  \xC2\xB7  %s  \xC2\xB7  PADS 9-16 SECTIONS, JOG ROWS, PUSH SETS",
                          settings::section_name(m.sv.settings_section));
            break;
        case KnobTarget::Record:
            // LV34 Q6 MOTION RES (v30), SQ11 Q7 SWING GRID and Q8 the track's SWING (v29).
            std::snprintf(band, sizeof out.text, "RECORD  \xC2\xB7  QUANTIZE, COUNT-IN, REC MODE, RECORD TO, LENGTH%s%s  \xC2\xB7  SHIFT + REC CLOSES",
                          m.ev.version >= 30 ? ", MOTION RES" : "", m.ev.version >= 29 ? ", SWING" : "");
            break;
        case KnobTarget::Trig: {
            const int n = __builtin_popcountll(app.held_mask(app.held_track()));
            if (n > 1) std::snprintf(band, sizeof out.text, "TRIG %d STEPS  \xC2\xB7  %s  \xC2\xB7  PAGE %d/2  \xC2\xB7  KNOBS FLIPS",
                                     n, m.ev.tracks[sel].name, m.sv.trig_page + 1);
            else std::snprintf(band, sizeof out.text, "TRIG STEP %02d  \xC2\xB7  %s  \xC2\xB7  PAGE %d/2  \xC2\xB7  KNOBS FLIPS",
                               hstep + 1, m.ev.tracks[sel].name, m.sv.trig_page + 1);
            break;
        }
        case KnobTarget::Arp:
            std::snprintf(band, sizeof out.text, "ARP  \xC2\xB7  %s  \xC2\xB7  %s", m.ev.tracks[sel].name,
                          m.ev.arp_on ? "ON" : "OFF (TAP ARP)");
            break;
        case KnobTarget::SceneEdit:
            std::snprintf(band, sizeof out.text, "SCENE %c  \xC2\xB7  %s", m.sv.held_scene == 0 ? 'A' : 'B', m.ev.tracks[sel].name);
            break;
        case KnobTarget::Perform: {
            // The macro the hand was last on (SHIFT + KNOBS learns it): what it drives.
            const int k = m.sv.perform_macro & 7;
            char list[200];
            if (macro_target_list(m.ev, k, list, sizeof list))
                std::snprintf(band, sizeof out.text, "PERFORM  \xC2\xB7  MACRO %d: %.120s", k + 1, list);
            else
                std::snprintf(band, sizeof out.text, "PERFORM  \xC2\xB7  MACRO %d: NO TARGETS  \xC2\xB7  SHIFT + KNOBS LEARNS", k + 1);
            break;
        }
        case KnobTarget::Section: {   // KS3: the held chain slot's section (the hint row says so first)
            const int slot = song_view::held_slot(m.ev, m.sv);
            if (slot < 0)   // an empty slot held: nothing to set yet
                std::snprintf(band, sizeof out.text, "SLOT %02d  \xC2\xB7  EMPTY  \xC2\xB7  TAP A PATTERN TO PUT IT THERE", (m.sv.held_slot & 63) + 1);
            else
                std::snprintf(band, sizeof out.text, "SECTION  \xC2\xB7  SLOT %02d", slot + 1);
            break;
        }
        case KnobTarget::Gen:   // the GEN SONG panel (v65, 50)
            std::snprintf(band, sizeof out.text, "GEN SONG  \xC2\xB7  %s%s", m.sv.gen_bank ? "HARMONY" : "SHAPE",
                          m.ev.gen_cand ? "  \xC2\xB7  PUSH: KEEP  \xC2\xB7  UNDO: REVERT" : "  \xC2\xB7  KNOBS: NEXT BANK");
            break;
        case KnobTarget::Vary:   // a MUTATE / GEN pad held (v32, 20)
            std::snprintf(band, sizeof out.text, "%s  \xC2\xB7  %s  \xC2\xB7  %s", m.sv.vary_held == 2 ? "GEN" : "MUTATE",
                          m.sv.vary_held == 2 ? "Q1 DENSITY" : "Q1 AMOUNT, Q2 EVOLVE, Q3 KIND", m.ev.tracks[sel].name);
            break;
        case KnobTarget::Resample:   // SHIFT + MASTER (page 11)
            std::snprintf(band, sizeof out.text, "RESAMPLE  \xC2\xB7  SOURCE, LENGTH, START  \xC2\xB7  Q5-Q7 INPUT LOOPER  \xC2\xB7  SHIFT + MASTER CLOSES");
            break;
        case KnobTarget::PerfFx: {   // an effect pad held (page 13)
            const int slot = m.sv.perf_held >= 1 && m.sv.perf_held <= 16 ? m.sv.perf_held : 1;
            std::snprintf(band, sizeof out.text, "%s  \xC2\xB7  Q1 DEPTH, Q2 %s", perf_name(slot), slot == 8 ? "STOP TIME" : "RIDE IN");
            break;
        }
        case KnobTarget::SampleEdit:   // SHIFT + EDIT (page 15)
            std::snprintf(band, sizeof out.text, "SAMPLE EDIT  \xC2\xB7  %s  \xC2\xB7  JOG PUSH APPLIES  \xC2\xB7  SHIFT + EDIT CLOSES", m.ev.tracks[sel].name);
            break;
        case KnobTarget::Mod:   // SHIFT + MIXER (page 16)
            std::snprintf(band, sizeof out.text, "MOD  \xC2\xB7  %s  \xC2\xB7  Q1-Q4 MOD 1, Q5-Q8 MOD 2  \xC2\xB7  SHIFT + MIXER CLOSES", m.ev.tracks[sel].name);
            break;
        case KnobTarget::Seq:   // EUCLID / LIVE RND held, COPY RANGE made (page 17)
            std::snprintf(band, sizeof out.text, "%s  \xC2\xB7  %s  \xC2\xB7  %s",
                          m.sv.seq_held == 1 ? "EUCLID" : m.sv.seq_held == 2 ? "LIVE RND" : "COPY RANGE", m.ev.tracks[sel].name,
                          m.sv.seq_held == 1 ? "Q1 HITS, Q2 ROTATE, Q3 STEPS, LET GO WRITES" : m.sv.seq_held == 2 ? "Q1 N STEPS" : "Q1 TRANSPOSE, Q2 NUDGE");
            break;
        default: {
            const int n = __builtin_popcountll(app.held_mask(app.held_track()));
            if (hstep >= 0 && n > 1)
                std::snprintf(band, sizeof out.text, "LOCK %d STEPS  \xC2\xB7  %s", n, m.ev.tracks[app.held_track() & 63].name);
            else if (hstep >= 0)
                std::snprintf(band, sizeof out.text, "LOCK STEP %02d  \xC2\xB7  %s", hstep + 1, m.ev.tracks[app.held_track() & 63].name);
            else
                std::snprintf(band, sizeof out.text, "%s", m.ev.tracks[sel].name);
            break;
        }
        }
        out.dot = !m.engine ? 0
                  : kt == KnobTarget::Record ? 2
                  : on_sound_bank(kt) || kt == KnobTarget::Trig || kt == KnobTarget::Arp ? 1 : 0;
        return out;
    }
    static NVGcolor tone_col(HintTone t) {
        switch (t) {
        case HintTone::Delete:
        case HintTone::Record: return hex(T.rec);
        case HintTone::SceneA: return hex(T.scene_a);
        case HintTone::SceneB: return hex(T.scene_b);
        case HintTone::Queue: return hex(T.queue);   // waits for the line: amber, not the hand
        default: return hex(T.invert);
        }
    }
    static float pill_w(Gfx& g, const Band& b) {
        if (panel_look())   // the held control in a block at type.size.live (LP19), two units each side
            return g.measure(kSansBold, T.fs_live, b.control) + 4 * T.grid_unit;
        return g.measure(kSansBold, T.fs13, b.control) + T.fs13 * T.track_label * float(std::strlen(b.control)) + 24;
    }
    // One band content at `alpha`, its baseline at `y`; `pw` is the pill's (springing) width.
    static void draw_band(Gfx& g, const Band& b, float x, float y, float alpha, float pw, NVGcolor tc) {
        if (alpha < 0.01f) return;
        NVGcontext* vg = g.vg;
        if (b.pill) {
            const bool light = b.tone == HintTone::Delete || b.tone == HintTone::Record;
            nvgSave(vg);
            nvgIntersectScissor(vg, x - 2, y - 14, pw, 28);
            nvgFontFaceId(vg, g.font[kSansBold]);
            nvgFontSize(vg, T.fs13);
            nvgTextLetterSpacing(vg, T.fs13 * T.track_label);
            nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
            nvgFillColor(vg, hex(light ? T.text : T.ink, alpha));
            nvgText(vg, x + 10, y + .5f, b.control, nullptr);
            nvgTextLetterSpacing(vg, 0);
            nvgRestore(vg);
            const float tx = x + pw + 8;
            const float adv = g.text(tx, y + .5f, kSansSemi, T.fs15, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text, alpha), b.text);
            if (b.context[0])
                g.label(tx + adv + 14, y + .5f, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text3, alpha), b.context);
            return;
        }
        const NVGcolor dc = b.dot == 2 ? hex(T.rec) : tc;
        if (b.dot) {
            g.glow_circle(x + 6, y, 4, T.glow6, scale_alpha(dc, 0.6f * alpha));
            g.circle(x + 6, y, 4, scale_alpha(dc, alpha));
        }
        nvgFontFaceId(vg, g.font[kSansBold]);
        nvgFontSize(vg, T.fs12);
        nvgTextLetterSpacing(vg, T.fs12 * T.track_label * 0.8f);
        nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
        nvgFillColor(vg, hex(T.text, alpha));
        nvgText(vg, x + (b.dot ? 18 : 0) + pw, y + .5f, b.text, nullptr);
        nvgTextLetterSpacing(vg, 0);
    }

    void draw(Frame& f) override {
        if (panel_look()) { draw_panel(f); return; }
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        App& app = f.act.app();
        const float x0 = rect.x, y0 = rect.y;

        // Band: what the knobs address; while something is held or armed, the next action instead
        // (hints.cpp): the held control in a pill (white = the hand, red = DELETE / record, the scene's
        // colour), then what the next press does. A change cross-fades (old up and out, new in from
        // below) while the pill's width springs; a new held control flashes white.
        const KnobTarget kt = knob_target(m.sv);
        const int sel = m.ev.selected_track;
        const NVGcolor tc = track_col(m.ev.tracks[sel].colour);
        const float inv = invert_.x;
        const float cx_l = x0 + T.pad, by = y0 + 2 + kBandH / 2;
        {
            const float tabs_x = has_tabs(kt) ? rect.r() - T.pad - 4 * 104 : rect.r() - T.pad;
            const float k = std::clamp(band_xf_.x, 0.f, 1.f), pw = std::max(0.f, band_pw_.x);
            const float flash = decay(float(f.now - band_flash_t_), T.hint_flash);
            const float pa = (band_prev_.pill ? 1.f - k : 0.f) + (band_.pill ? k : 0.f);
            if (pw > 1.f && pa > 0.01f) {
                const NVGcolor pc = band_prev_.pill ? mix(tone_col(band_prev_.tone), tone_col(band_.tone), band_.pill ? k : 0.f)
                                                    : tone_col(band_.tone);
                const float ph = T.strip_pill_h, pr = ph * 0.5f;   // a full pill
                g.glow_rect(cx_l - 2, by - pr, pw, ph, pr, T.glow10, scale_alpha(pc, 0.3f * pa + 0.6f * flash));
                g.rrect(cx_l - 2, by - pr, pw, ph, pr, scale_alpha(mix(pc, hex(T.light), 0.4f * flash), pa));
            }
            nvgSave(vg);
            nvgIntersectScissor(vg, cx_l - 4, y0, tabs_x - 12 - cx_l, kBandH + 4);
            if (k < 0.99f) draw_band(g, band_prev_, cx_l, by - 6.f * k, 1.f - smoothstep(0.f, 0.6f, k), pw, tc);
            draw_band(g, band_, cx_l, by + 6.f * (1.f - k), smoothstep(0.25f, 1.f, k), pw, tc);
            nvgRestore(vg);
        }
        // Tabs (KNOBS): the four banks or mixer pages by name; a short line of light slides to the
        // current one.
        if (has_tabs(kt)) {
            const float tw = 104, tx = rect.r() - T.pad - 4 * tw;
            const float lx = tx + tab_x_.x * tw;
            const NVGcolor lc = kt == KnobTarget::Mixer ? hex(T.text) : tc;
            g.glow_rect(lx + 22, by + 9, tw - 44, 2, T.r1_5, T.glow6, scale_alpha(lc, 0.5f));
            g.rrect(lx + 22, by + 9, tw - 44, 2, T.r1_5, lc);
            nvgFontFaceId(vg, g.font[kSansBold]);
            nvgFontSize(vg, T.fs11);
            nvgTextLetterSpacing(vg, T.fs11 * T.track_label * 0.8f);
            nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
            for (int b = 0; b < 4; ++b) {
                const bool on = b == tab_index(m);
                const char* name = kt == KnobTarget::Mixer ? mixer_page_name(b) : bank_name(b);
                nvgFillColor(vg, hex(on ? T.text : T.faint));
                nvgText(vg, tx + tw * (float(b) + .5f), by, name, nullptr);
            }
            nvgTextLetterSpacing(vg, 0);
        }

        // Cells: raised tiles in the order of the knobs; the touched one rises further and lights its
        // edge in the value colour while the others dim (G9).
        const float pitch = (rect.w - 2 * T.pad + 8) / 8, cw = pitch - 8, ch = rect.h - kBandH - 10;
        const bool oled = app.oled_mirror();
        for (int i = 0; i < 8; ++i) {
            const KnobInfo k = knob_info(m, i, app.screen_held_step());
            const float rise = rise_[i].x, glow = glow_[i].x;
            const float cx0 = cx_l + pitch * float(i), cy0 = y0 + kBandH + 2 - rise * T.strip_rise;
            const float w = cw, h = ch;
            // Flip-in after a bank change: staggered 22 ms per cell, 160 ms each.
            const float sp = clamp01(float(f.now - swap_t_ - 0.022 * double(i)) / 0.16f);
            const float sk = ease::out_cubic(sp);
            nvgSave(vg);
            nvgGlobalAlpha(vg, dim_[i].x);
            g.shadow(cx0, cy0, w, h, T.r12, T.shadow_blur * (0.7f + 0.6f * rise), T.shadow_dy * (0.7f + rise), T.shadow_a);
            if (glow > 0.01f) g.glow_rect(cx0, cy0, w, h, T.r12, T.glow18, scale_alpha(k.colour, 0.22f * glow));
            const float lift = std::max(rise, glow * 0.5f);
            NVGpaint cp = nvgLinearGradient(vg, 0, cy0, 0, cy0 + h, mix(hex(T.qlink_cell), hex(T.qlink_cell_hi), lift),
                                            mix(hex(T.slab_lo), hex(T.qlink_cell), lift));
            nvgBeginPath(vg);
            nvgRoundedRect(vg, cx0, cy0, w, h, T.r12);
            nvgFillPaint(vg, cp);
            nvgFill(vg);
            g.sheen(cx0, cy0, w, h, T.r12, T.sheen * (1.f + lift));
            if (sp < 1.f) g.rrect(cx0, cy0, w, h, T.r12, scale_alpha(k.colour, 0.16f * (1.f - sk)));
            if (rise > 0.01f) g.rrect_stroke(cx0, cy0, w, h, T.r12, T.sw1, scale_alpha(k.colour, 0.4f * rise));
            nvgScissor(vg, cx0, cy0, w, h);
            nvgTranslate(vg, 0, (1.f - sk) * 22.f * swap_dir_);
            nvgGlobalAlpha(vg, dim_[i].x * (0.15f + 0.85f * sk));
            const char* name = k.name[0] ? k.name : "\xE2\x80\x94";
            if (oled) {
                g.label(cx0 + 12, cy0 + 14, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, hex(T.text2), name);
                draw_oled(g, m.so, i, cx0 + (w - 128) / 2, cy0 + 32);
            } else if (k.name[0]) {
                // Ring on the left, name and value on the right.
                const float scale = 1.f + 0.12f * rise;
                RingStyle rs;
                rs.value = k.value; rs.base = k.base; rs.bipolar = k.bipolar; rs.locked = k.locked;
                rs.scene_a = k.scene[0]; rs.scene_b = k.scene[1]; rs.colour = k.colour; rs.emphasis = glow;
                const float rr = std::min(23.f, h / 2 - 9);
                draw_ring(g, cx0 + rr + 14, cy0 + h / 2 + 1, rr * scale, T.sw4, rs);
                const float nx = cx0 + 2 * rr + 28;
                if (inv > 0.01f) {
                    nvgFontFaceId(vg, g.font[kSansSemi]);
                    nvgFontSize(vg, T.fs10);
                    nvgTextLetterSpacing(vg, T.fs10 * T.track_label);
                    const float nw = nvgTextBounds(vg, 0, 0, name, nullptr, nullptr);
                    nvgTextLetterSpacing(vg, 0);
                    g.rrect(nx - 5, cy0 + h / 2 - 27, std::min(nw + 10, cx0 + w - nx), 17, T.r4, hex(T.invert, inv));
                }
                nvgScissor(vg, nx - 5, cy0, cx0 + w - nx, h);
                g.label(nx, cy0 + h / 2 - 18, T.fs10, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE,
                        mix(mix(hex(T.text2), hex(T.text), rise), hex(T.ink), inv), name);
                g.text_fit(nx, cy0 + h / 2 + 9, cx0 + w - nx - 8, kMonoBold, T.fs20, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE,
                           hex(T.text), k.text);
            } else {
                g.text(cx0 + w / 2, cy0 + h / 2, kSansBold, T.fs14, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, hex(T.faint), name);
            }
            nvgRestore(vg);
            // Knob number, dim, so screen and hardware read as one row.
            g.textf(cx0 + w - 10, cy0 + h - 10, kMono, T.fs9, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, hex(T.faint), "Q%d", i + 1);
            // Live recording: this parameter's moves are recorded (REC), or its locks erased; the tag
            // sits in the ring's opening, under the knob.
            {
                bool rec = !oled && lane_motion(m.ev, k.lane) == KnobMotion::Recording, erase = false;   // LV34
                if (k.param >= 0 && !oled && rec_target(m, k.track)) {
                    rec = rec || (m.ev.rec_motion >> k.param & 1u);
                    erase = m.ev.rec_motion_erase >> k.param & 1u;
                }
                const float rr = std::min(23.f, h / 2 - 9);
                if (rec || erase) draw_rec_motion(g, cx0, cy0, w, h, T.r12, cx0 + rr + 14, cy0 + h - 10, erase && !rec);
            }
        }
    }

    // The instrument panel (spikes/ui-look-2/panel): a legend line and eight 160 px ruled cells in
    // the order of the knobs, the OLED at 5x: name and Q-number, the value large with its unit, an
    // engraved scale (needle, run from 0 or the centre, the unlocked base value hollow under it,
    // scene A / B ticks). The touched cell is the hand: reversed, with crop marks; the others dim.
    // The band: what the knobs address in legend type after an ID swatch, or, while something is
    // held or armed, the held control as a block (reversed = the hand, red = DELETE / record, amber
    // frame and type = waits for the line) and the next action after it; the bank tabs on the right
    // with a heavy ink bar on the rule under the current one.
    void draw_panel(Frame& f) {
        Gfx& g = f.g;
        NVGcontext* vg = f.vg;
        const Model& m = f.m;
        App& app = f.act.app();
        const float x0 = rect.x, y0 = rect.y, U = T.grid_unit;
        const KnobTarget kt = knob_target(m.sv);
        const NVGcolor tc = track_col(m.ev.tracks[m.ev.selected_track].colour);
        const float inv = std::clamp(invert_.x, 0.f, 1.f);
        g.rect(x0, y0, rect.w, rect.h, hex(T.bg));
        g.hrule(x0, y0, rect.w);
        g.hrule(x0, y0 + kBandH, rect.w, hex(T.rule_faint));

        // Band.
        {
            const float tabs_l = has_tabs(m) ? tabs_x() : rect.r();
            const float k = std::clamp(band_xf_.x, 0.f, 1.f);
            const float flash = decay(float(f.now - band_flash_t_), T.hint_flash);
            const float bx = x0 + 1, by = y0 + 1, bh = kBandH - 1;
            const float pw = std::max(0.f, band_pw_.x);
            nvgSave(vg);
            nvgIntersectScissor(vg, x0, y0 + 1, tabs_l - U - x0, kBandH - 1);
            if (k < 0.99f) draw_band_panel(g, band_prev_, bx, by, bh, -6.f * k, 1.f - smoothstep(0.f, 0.6f, k), pw, tc);
            draw_band_panel(g, band_, bx, by, bh, 6.f * (1.f - k), smoothstep(0.25f, 1.f, k), pw, tc);
            nvgRestore(vg);
            if (band_.pill && flash > 0.01f) g.hand(bx, by, pw, bh, flash, 2, U, hex(T.light));
        }
        if (has_tabs(m)) {
            const float tw = tab_w(), tx = tabs_x();
            g.rect(Gfx::snap(tx + tab_x_.x * tw + 1.5f * U), y0 - 1, tw - 3 * U, T.rule_heavy + 1, hex(T.light));
            for (int b = 0; b < n_tabs_; ++b) {
                const bool on = b == tab_index(m);
                const char* name = tab_name(m, b);
                g.legend(tx + tw * (float(b) + .5f), y0 + (kBandH - T.fs13 * T.cap_h) * .5f, name, on ? hex(T.text) : hex(T.text3),
                         NVG_ALIGN_CENTER);
            }
        }

        // Cells.
        const bool oled = app.oled_mirror();
        for (int i = 0; i < 8; ++i) {
            const Rect c = cell_rect(i);
            const KnobInfo k = knob_info(m, i, app.screen_held_step());
            const float hand = std::clamp(std::max(rise_[i].x, glow_[i].x), 0.f, 1.f);
            const float rev = std::clamp(rise_[i].x, 0.f, 1.f);
            if (i) g.vrule(c.x, c.y, c.h);
            const float sp = clamp01(float(f.now - swap_t_ - 0.022 * double(i)) / 0.16f), sk = ease::out_cubic(sp);
            nvgSave(vg);
            nvgGlobalAlpha(vg, dim_[i].x);
            g.reversed(c.x + 1, c.y + 1, c.w - 1, c.h - 1, rev);
            nvgScissor(vg, c.x + 1, c.y + 1, c.w - 1, c.h - 1);
            nvgTranslate(vg, 0, (1.f - sk) * 22.f * swap_dir_);
            nvgGlobalAlpha(vg, dim_[i].x * (0.15f + 0.85f * sk));
            const NVGcolor ink = Gfx::rev_ink(hex(T.text), rev), ink2 = Gfx::rev_ink(hex(T.text2), rev),
                           ink3 = Gfx::rev_ink(hex(T.text3), rev);
            const float lx = c.x + 2 * U, rx = c.r() - 2 * U, ly = c.y + U + 3;
            const char* name = k.name[0] ? k.name : "\xE2\x80\x94";
            // Name (ink, not ink2, while a held step makes the knobs lock: the band's block says so),
            // lock mark, Q-number.
            const float nw = g.measure(rev > 0.5f ? kSansBold : kSansSemi, T.fs14, name);
            g.text_cap(lx, ly, rev > 0.5f ? kSansBold : kSansSemi, T.fs14, NVG_ALIGN_LEFT, k.name[0] ? mix(ink2, ink, inv) : ink3, name);
            if (k.locked) g.rect(lx + nw + U, ly + 1, T.lock_mark, T.lock_mark, ink);
            const float rk = restored_knob(m, rx_) == i ? rx_.k(f.now) : 0.f;
            char qn[4] = {'Q', char('1' + i), 0, 0};
            // A macro learning has caught this parameter: its tag (M4) where the Q-number was.
            const int caught = !oled && rk < 0.5f && kt != KnobTarget::Perform ? knob_caught(m, i) : 0;
            if (caught) {
                char tag[8];
                caught_tag_text(m.ev, tag, sizeof tag);
                draw_ink_tag(g, rx, ly, 1.f, tag, true, rev);
            } else if (rk < 0.5f) {
                g.text_cap(rx, ly + 1, kMono, T.fs11, NVG_ALIGN_RIGHT, ink3, qn);
            }
            // LV34: the knob's motion lane has recorded moves (MOTION under the Q-number; a macro's on
            // its value line, under the fine print of its targets; ink while one plays, with the
            // lock mark after the name).
            const KnobMotion mo = oled ? KnobMotion::None : lane_motion(m.ev, k.lane);
            if (mo == KnobMotion::Recorded || mo == KnobMotion::Heard)
                draw_motion_mark(g, rx, kt == KnobTarget::Perform ? c.b() - 3 * U - T.fs11 * T.cap_h : ly + T.fs14 * T.cap_h + 3,
                                 mo == KnobMotion::Heard ? ink : ink2);
            if (oled) {
                draw_oled(g, m.so, i, c.x + (c.w - 128) / 2, c.y + 4 * U);
            } else if (kt == KnobTarget::Perform) {
                draw_macro_cell(g, m, i, c, rev, k);
            } else if (k.name[0]) {
                char num[16], unit[16];
                value_unit(k.text, num, sizeof num, unit, sizeof unit);
                // The value sits over the scale's needle (U + 1 above its baseline): the cell is 80 px
                // under the 32 px band (LP19).
                const float vb = c.b() - 3 * U;
                if (k.keep) {
                    // KS3: a section field that keeps: the slot leaves that state as it is; no scale.
                    g.text(lx, vb, kSansSemi, T.fs30, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink3, k.text);
                    g.legend(lx, c.b() - 2 * U, "AS LEFT", ink3);
                } else if (const char* full = value_name(m, k.track, k.param, k.value, k.text)) {
                    draw_value_name(g, lx, vb, rx - lx, T.fs30, T.fs20, ink, full);   // POLYWERK's preset
                } else {
                    const float vw = std::min(g.measure(kMonoBold, T.fs30, num), rx - lx - (unit[0] ? 3 * U : 0));
                    g.text_fit(lx, vb, rx - lx - (unit[0] ? 3 * U : 0), kMonoBold, T.fs30, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                               k.queued ? Gfx::rev_ink(hex(T.queue), rev) : ink, num);
                    if (unit[0]) g.text(lx + vw + 3, vb, kSansSemi, T.fs15, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink2, unit);
                }
                if (!k.plain) {   // a fact or a key (20: the role, PUSH: KEEP) has no scale
                    Gfx::Scale sc;
                    sc.value = k.value;
                    sc.base = std::fabs(k.base - k.value) > 0.01f ? std::clamp(k.base, 0.f, 1.f) : -1.f;
                    sc.bipolar = k.bipolar;
                    sc.scene_a = k.scene[0];
                    sc.scene_b = k.scene[1];
                    sc.needle = U + 1;
                    sc.ink = ink;
                    sc.dim = ink3;
                    const float sy = c.b() - 2 * U + 3;
                    if (!k.keep) g.scale(lx, sy, rx - lx, sc);   // KS3: a field that keeps has no scale
                    // D4: where SHIFT + touch takes it (the saved value), a hollow box on the baseline
                    // while the value differs; after a restore, the box under the needle and SAVED.
                    const NVGcolor ground = mix(hex(T.bg), hex(T.invert), rev);
                    const float saved = knob_saved(m, i, app.screen_held_step());
                    if (saved_differs(saved, k.value)) draw_saved_on_scale(g, lx, sy, rx - lx, saved, ink, ground);
                    if (rk > 0.01f) {
                        draw_saved_on_scale(g, lx, sy, rx - lx, k.value, scale_alpha(ink, rk), scale_alpha(ground, rk));
                        draw_saved_tag(g, rx, ly, rk, true, rev);
                    }
                }
            }
            nvgRestore(vg);
            if (hand > 0.01f) g.hand(c.x + 1, c.y + 1, c.w - 2, c.h - 1, hand, 3, T.hand_arm + 2, hex(T.light));
            // Live recording: this parameter's moves are recorded (a red frame and a red REC tag), or
            // its locks erased (red frame and type, no fill); a MASTER / PERFORM knob's motion lane
            // being written (LV34, rec_lanes) the same.
            {
                bool rec = !oled && lane_motion(m.ev, k.lane) == KnobMotion::Recording, erase = false;
                if (k.param >= 0 && !oled && rec_target(m, k.track)) {
                    rec = rec || (m.ev.rec_motion >> k.param & 1u);
                    erase = m.ev.rec_motion_erase >> k.param & 1u;
                }
                if (rec || erase) {
                    const bool er = erase && !rec;
                    g.frame(c.x + 1, c.y + 1, c.w - 1, c.h - 1, T.rule_heavy, hex(T.rec));
                    const char* tag = er ? "ERASE" : "REC";
                    const float tw = g.measure(kSansBold, T.fs11, tag) + U, tx = c.r() - 2 * U - tw - 3 * U, ty = c.y + U - 1;
                    if (!er) g.rect(tx, ty, tw, 2 * U, hex(T.rec));
                    g.text_cap(tx + tw * .5f, ty + (2 * U - T.fs11 * T.cap_h) * .5f, kSansBold, T.fs11, NVG_ALIGN_CENTER,
                               er ? hex(T.rec) : hex(T.ink), tag);
                }
            }
        }
        // PERFORM: the macro the hand was last on (SHIFT + KNOBS learns it) carries an ink tab on
        // its top edge, as MIXER's selected channel.
        if (kt == KnobTarget::Perform && m.ev.version >= 16) {
            const Rect c = cell_rect(m.sv.perform_macro & 7);
            g.rect(Gfx::snap(c.x + 1), c.y, c.w - 1, 2 * T.rule_heavy, hex(T.light));
        }
        for (int i = 1; i < 8; ++i) g.reg_cross(cell_rect(i).x, y0 + kBandH, U * .5f, hex(T.text3));
    }

    // A PERFORM macro (v16) under the name row: its targets as pips (filled = used, of four) before
    // the Q-number, the first target and how many more in fine print, the knob's position large on
    // an engraved scale. EMPTY: no targets (the scale stays, faint: the knob still turns). Learning:
    // the cell is engaged (reversed), the turns so far as filled pips and n/4.
    void draw_macro_cell(Gfx& g, const Model& m, int i, const Rect& c, float rev, const KnobInfo& k) {
        const float U = T.grid_unit, lx = c.x + 2 * U, rx = c.r() - 2 * U, ly = c.y + U + 3;
        const MacroState st = macro_state(m.ev, i);
        const float r = st == MacroState::Learning ? 1.f : rev;
        if (st == MacroState::Learning && rev < 0.99f) {   // engaged: the whole cell, under the type
            g.reversed(c.x + 1, c.y + 1, c.w - 1, c.h - 1, 1.f - rev);
            g.text_cap(lx, ly, kSansBold, T.fs14, NVG_ALIGN_LEFT, hex(T.ink), k.name);
            char qn[4] = {'Q', char('1' + i), 0, 0};
            g.text_cap(rx, ly + 1, kMono, T.fs11, NVG_ALIGN_RIGHT, Gfx::rev_ink(hex(T.text3), 1.f), qn);
        }
        const NVGcolor ink = Gfx::rev_ink(hex(T.text), r), ink2 = Gfx::rev_ink(hex(T.text2), r), ink3 = Gfx::rev_ink(hex(T.text3), r);
        const NVGcolor faint = Gfx::rev_ink(hex(T.faint), r);
        // Pips: four squares before the Q-number.
        {
            const int n = st == MacroState::Learning ? std::min<int>(m.ev.macro_learn_count, kMacroTargets) : macro_targets(m.ev, i);
            const float pw = T.pb_pip, pg = T.pb_pip_gap, qw = g.measure(kMono, T.fs11, "Q8");
            float px = rx - qw - 2 * U - float(kMacroTargets) * (pw + pg) + pg;
            const float py = ly + 1;
            for (int p = 0; p < kMacroTargets; ++p, px += pw + pg) {
                if (p < n) g.rect(px, py, pw, pw, ink2);
                else g.frame(px, py, pw, pw, T.rule_w, faint);
            }
        }
        // The first target and the rest as a count, or what the cell waits for.
        char line[64];
        const float fy = ly + T.fs14 * T.cap_h + 3;
        if (st == MacroState::Learning) {
            // What it has caught so far (v21): the first and how many more, as a set macro.
            char first[40] = {};
            const int got = learn_known(m.ev);
            if (got > 1 && learn_target_text(m.ev, 0, first, sizeof first))
                std::snprintf(line, sizeof line, "%.40s +%d", first, got - 1);
            else if (got && learn_target_text(m.ev, 0, first, sizeof first))
                std::snprintf(line, sizeof line, "%.40s", first);
            else
                std::snprintf(line, sizeof line, "LEARNING \xC2\xB7 TURN KNOBS");
        } else if (st == MacroState::Empty) {
            std::snprintf(line, sizeof line, "%s", (m.sv.perform_macro & 7) == i ? "SHIFT + KNOBS LEARNS" : "NO TARGETS");
        } else {
            char first[40] = {};
            int j = 0;
            while (j < kMacroTargets && !macro_target_text(m.ev, i, j, first, sizeof first)) ++j;
            const int more = macro_targets(m.ev, i) - 1;
            if (more > 0) std::snprintf(line, sizeof line, "%.40s +%d", first, more);
            else std::snprintf(line, sizeof line, "%.40s", first);
        }
        g.text_fit(lx, fy + T.fs11 * T.cap_h, rx - lx, kFineBold, T.fs11, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE,
                   st == MacroState::Set ? ink2 : ink3, line);
        // The value: the knob's position (n/4 while learning).
        const float vb = c.b() - 3 * U;   // over the scale's needle (U + 1 above its baseline)
        if (st == MacroState::Empty) {
            g.text(lx, vb, kSansSemi, T.fs20, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink3, "EMPTY");
        } else {
            char num[16], unit[16];
            if (st == MacroState::Learning) {
                std::snprintf(num, sizeof num, "%d", std::min<int>(m.ev.macro_learn_count, kMacroTargets));
                std::snprintf(unit, sizeof unit, "/ %d", kMacroTargets);
            } else {
                value_unit(k.text, num, sizeof num, unit, sizeof unit);
            }
            const float vw = g.measure(kMonoBold, T.fs30, num);
            g.text(lx, vb, kMonoBold, T.fs30, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink, num);
            if (unit[0]) g.text(lx + vw + 3, vb, kSansSemi, T.fs15, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, ink2, unit);
        }
        Gfx::Scale sc;
        sc.value = k.value;
        sc.needle = U + 1;
        sc.ink = st == MacroState::Empty ? ink3 : ink;
        sc.dim = st == MacroState::Empty ? faint : ink3;
        g.scale(lx, c.b() - 2 * U + 3, rx - lx, sc);
    }

    // One band content at `alpha`, shifted by dy. The title: an ID swatch (or the record lamp's
    // red) and what the knobs address in legend caps. The next action: the held control as a block
    // `pw` wide in its tone, then what the next press does and the context.
    static void draw_band_panel(Gfx& g, const Band& b, float x, float y, float h, float dy, float alpha, float pw, NVGcolor tc) {
        if (alpha < 0.01f) return;
        const float U = T.grid_unit, cap = T.fs13 * T.cap_h, ty = y + (h - cap) * .5f + dy;
        if (b.pill) {
            const bool red = b.tone == HintTone::Delete || b.tone == HintTone::Record;
            const bool queue = b.tone == HintTone::Queue;
            NVGcolor tcol = hex(T.ink, alpha);
            if (queue) {
                g.frame(x, y + dy, pw, h, T.rule_heavy, hex(T.queue, alpha));
                tcol = hex(T.queue, alpha);
            } else {
                g.rect(x, y + dy, pw, h, red ? hex(T.rec, alpha) : hex(T.invert, alpha));
            }
            // LP19: the held control and what the next press does carry a live decision (a queue
            // and its cancel, what PLAY starts): type.size.live, cap >= type.live_min_text; the
            // context stays a legend on the same baseline.
            const float lcap = T.fs_live * T.cap_h, ly = y + (h - lcap) * .5f + dy;
            live_text(g, x + 2 * U, ly, std::max(0.f, pw - 4 * U), kSansBold, T.fs_live, T.live_min_text, NVG_ALIGN_LEFT, tcol, b.control);
            const float tx = x + pw + 2 * U;
            const float adv = g.measure(kSansSemi, T.fs_live, b.text);
            g.text_cap(tx, ly, kSansSemi, T.fs_live, NVG_ALIGN_LEFT, hex(T.text, alpha), b.text);
            if (b.context[0]) g.legend(tx + adv + 2 * U, ly + lcap - T.fs_legend * T.cap_h, b.context, hex(T.text3, alpha));
            return;
        }
        float tx = x + 2 * U - 1;
        if (b.dot) {
            g.rect(tx, y + (h - U) * .5f + dy, U, U, b.dot == 2 ? hex(T.rec, alpha) : scale_alpha(tc, alpha));
            tx += U + U;
        }
        g.legend(tx, ty, b.text, hex(T.text, alpha));
    }

    void draw_oled(Gfx& g, const SurfaceOut& so, int n, float x, float y) {
        NVGcontext* vg = g.vg;
        g.rrect(x - 4, y - 3, 128 + 8, 32 + 6, T.r4, hex(T.shadow));
        if (oled_img_ < 0) {
            oled_img_ = nvgCreateImageRGBA(vg, kOledW, kOledH * kOledCount, NVG_IMAGE_NEAREST, oled_px_);
            oled_frame_ = ~0u;
        }
        if (oled_img_ < 0) return;
        if (so.frame != oled_frame_) {
            oled_frame_ = so.frame;
            for (int o = 0; o < kOledCount; ++o)
                for (int yy = 0; yy < kOledH; ++yy)
                    for (int xx = 0; xx < kOledW; ++xx) {
                        const bool on = so.oled[o][yy][xx >> 3] & (0x80u >> (xx & 7));
                        uint8_t* p = &oled_px_[((o * kOledH + yy) * kOledW + xx) * 4];
                        p[0] = on ? 0xE8 : 0; p[1] = on ? 0xF0 : 0; p[2] = on ? 0xFF : 0; p[3] = 255;
                    }
            nvgUpdateImage(vg, oled_img_, oled_px_);
        }
        const NVGpaint pt = nvgImagePattern(vg, x, y - float(n * kOledH), 128, float(kOledH * kOledCount), 0, oled_img_, 1.f);
        nvgBeginPath(vg);
        nvgRect(vg, x, y, 128, 32);
        nvgFillPaint(vg, pt);
        nvgFill(vg);
    }

    // Touch. A cell is its Q-Link: touch = Q-Link touch (G9); a vertical drag changes the value it
    // shows (touch.hpp: up = more, the commands a turn sends in this state); a double tap resets it;
    // a long press opens the menu (reset, clear lock). The bank tabs in the band take a tap (KNOBS
    // presses, the panel's way), their hit area grown into the gap above the strip.
    // Graphite & Light: rounded tiles inside the page margin; the panel: 8 x 160 ruled cells.
    Rect cell_rect(int i) const {
        if (panel_look()) return {rect.x + rect.w / 8 * float(i), rect.y + kBandH, rect.w / 8, rect.h - kBandH};
        const float pitch = (rect.w - 2 * T.pad + 8) / 8;
        return {rect.x + T.pad + pitch * float(i) - 4, rect.y + kBandH, pitch, rect.h - kBandH};
    }
    int cell_at(float x) const {
        const Rect c0 = cell_rect(0);
        return std::clamp(int((x - c0.x) / c0.w), 0, 7);
    }
    // The band's bank tabs: width and left edge.
    float tab_w() const { return panel_look() ? T.grid_module * (n_tabs_ > 4 ? 1.f : 1.25f) : 104.f; }
    float tabs_x() const { return panel_look() ? rect.r() - float(n_tabs_) * tab_w() : rect.r() - T.pad - 4 * tab_w(); }
    Rect tab_rect(int b) const {
        const float tw = tab_w(), tx = tabs_x();
        return {tx + tw * float(b), rect.y - T.touch_min / 2 + kBandH / 2, tw, T.touch_min};
    }
    // Over the strip and the band, and the tabs' area above it.
    bool hit_test(float x, float y) const override {
        if (rect.contains(x, y)) return true;
        for (int b = 0; b < n_tabs_; ++b)
            if (tabs_on_ && tab_rect(b).contains(x, y)) return true;
        return false;
    }
    int tab_at(float x, float y) const {
        if (!tabs_on_) return -1;
        for (int b = 0; b < n_tabs_; ++b) {
            if (!tab_rect(b).contains(x, y)) continue;
            // The tab's hit area reaches into the cells' top: the nearer centre wins.
            const Rect c = cell_rect(cell_at(x));
            return std::fabs(y - tab_rect(b).cy()) <= std::fabs(y - c.cy()) ? b : -1;
        }
        return -1;
    }
    bool press(Frame& f, Pointer& p) override {
        const int s = p.id;
        knob_[s] = -1;
        tab_down_[s] = tab_at(p.x, p.y);
        if (tab_down_[s] >= 0) return true;
        if (p.y < rect.y + kBandH) return false;
        const int i = cell_at(p.x);
        knob_[s] = i;
        screen_touch_ |= uint8_t(1u << i);
        DragTarget t = knob_drag(f.m, i);
        if (t.kind == DragKind::None) t.qlink = i;   // nothing to change here: still a Q-Link touch
        // A step held by the screen's fallback (no pad shows it): the surface thread does not know
        // it, so its Q-Link is not touched (the OLED would show the plain parameter); the drag locks
        // by command (touch.cpp drag_msgs).
        if (screen_lock(f)) t.qlink = -1;
        drags_.press(f, p, t);
        return true;
    }
    void drag(Frame& f, Pointer& p) override {
        if (knob_[p.id] >= 0) drags_.drag(f, p);
    }
    void long_press(Frame& f, Pointer& p) override {
        const int i = knob_[p.id];
        if (i < 0 || drags_.dragging(p.id)) return;
        const KnobInfo k = knob_info(f.m, i, f.act.app().screen_held_step());
        if (knob_target(f.m.sv) == KnobTarget::Perform) {   // a macro: SHIFT + touch, DELETE + touch
            MenuItem items[2];
            items[0] = {"Back to rest (0 %)", Command{Cmd::MacroSet, 0, 0, 0, int16_t(i), 0, 0.f}};
            items[1] = {"Clear its targets", Command{Cmd::MacroClear, 0, 0, 0, int16_t(i), 0, 0.f}, true};
            f.act.menu(p.x, p.y - 120, k.name, items, macro_targets(f.m.ev, i) ? 2 : 1);
            return;
        }
        if (k.param < 0) return;
        MenuItem items[2];
        int n = 0;
        items[n++] = {"Reset to default", Command{Cmd::ResetParam, uint8_t(k.track), 0, int16_t(k.param), 0, 0, 0}};
        const int hs = f.act.app().held_step();
        if (hs >= 0 && k.locked)
            items[n++] = {"Clear lock", Command{Cmd::ClearLock, uint8_t(k.track), uint8_t(hs), int16_t(k.param), 0, 0, 0}, true};
        f.act.menu(p.x, p.y - 120, k.name, items, n);
    }
    void release(Frame& f, Pointer& p) override {
        const int s = p.id, i = knob_[s];
        if (tab_down_[s] >= 0) {
            const int b = tab_down_[s];
            tab_down_[s] = -1;
            if (p.moved || tab_at(p.x, p.y) != b) return;
            // KNOBS steps the banks (or the MIXER rows) forward, as on the panel.
            const int cur = tab_index(f.m);
            for (int n = (b - cur + n_tabs_) % n_tabs_; n > 0; --n) f.act.button(Control::Knobs);
            return;
        }
        if (i < 0) return;
        screen_touch_ &= uint8_t(~(1u << i));
        // A tap on a switch with a command of its own steps it (CLICK OUT, SPEED, PLAY: touch.hpp).
        const ValueDrags::End end = drags_.release(f, p);
        Command c;
        if ((end == ValueDrags::End::Tap || end == ValueDrags::End::Reset) && switch_tap(f.m, i, c)) f.act.send(c);
        knob_[s] = -1;
    }

private:
    static bool screen_lock(Frame& f) {
        return f.m.sv.held_step == 255 && f.act.app().screen_held_step() >= 0 &&
               knob_target(f.m.sv) == KnobTarget::TrackParams;
    }
    Spring rise_[8] = {Spring(0, th::kLand), Spring(0, th::kLand),
                       Spring(0, th::kLand), Spring(0, th::kLand),
                       Spring(0, th::kLand), Spring(0, th::kLand),
                       Spring(0, th::kLand), Spring(0, th::kLand)};
    Spring dim_[8] = {Spring(1, T.sp_ui), Spring(1, T.sp_ui), Spring(1, T.sp_ui), Spring(1, T.sp_ui),
                      Spring(1, T.sp_ui), Spring(1, T.sp_ui), Spring(1, T.sp_ui), Spring(1, T.sp_ui)};
    Spring glow_[8] = {Spring(0, T.sp_glow), Spring(0, T.sp_glow), Spring(0, T.sp_glow), Spring(0, T.sp_glow),
                       Spring(0, T.sp_glow), Spring(0, T.sp_glow), Spring(0, T.sp_glow), Spring(0, T.sp_glow)};
    Spring invert_{0, T.sp_snap};
    Spring tab_x_{0, T.sp_panel};
    Band band_, band_prev_;
    Spring band_xf_{1, T.sp_hint};
    Spring band_pw_{0, T.sp_hint_w};
    double band_flash_t_ = -100;
    double swap_t_ = -10;
    float swap_dir_ = 1.f;
    int key_ = -1, tab_ = 0;
    KnobTarget kt_ = KnobTarget::TrackParams;
    int oled_img_ = -1;
    uint32_t oled_frame_ = ~0u;
    uint8_t oled_px_[kOledW * kOledH * kOledCount * 4] = {};
    PerPointer<int> knob_{-1};
    PerPointer<int> tab_down_{-1};
    bool tabs_on_ = false;   // the band shows the bank tabs (they take taps)
    int n_tabs_ = 4;         // 6 with the inserts / SEND C, D (v45, FX5)
    ValueDrags drags_;
    uint8_t screen_touch_ = 0;
    RestoreRx rx_;
};

}  // namespace

Widget* make_strip(Widget& parent) { return parent.add<Strip>(); }

}  // namespace kern::ui
