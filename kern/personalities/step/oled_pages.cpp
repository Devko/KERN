// KERN STEP: the Q-Link OLED pages (see oled_pages.hpp for the grammar). draw_card draws one card;
// StepMap::render_oleds and StepMap::render_menu_oled derive the cards from the map's state.
#include "ipc/launch_feedback.hpp"
#include "oled_pages.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include "../../core/bars.hpp"
#include "../../core/follow.hpp"
#include "../../core/mod.hpp"
#include "../../core/motion.hpp"
#include "../../core/sample_edit.hpp"
#include "../../core/setlist.hpp"
#include "../../core/vary.hpp"
#include "../../core/spine.hpp"
#include "../../core/scales.hpp"
#include "browse_pads.hpp"
#include "layouts.hpp"
#include "menu_pads.hpp"
#include "scales.hpp"
#include "song_view.hpp"
#include "step_map.hpp"

namespace kern::step {

namespace {

using namespace oled_layout;

float clamp01(float v) { return v < 0.f ? 0.f : v > 1.f ? 1.f : v; }

// Bar position of a value: the left column of the 2 px cap, so 0 and 1 both land inside the bar.
int bar_x(float v) { return kBarX + int(clamp01(v) * float(kBarW - 2) + 0.5f); }

// 3x5 letters for the scene marks (bit 2 = left column).
constexpr uint8_t kMicroA[5] = {0b010, 0b101, 0b111, 0b101, 0b101};
constexpr uint8_t kMicroB[5] = {0b110, 0b101, 0b110, 0b101, 0b110};

// A scene letter centred on the cap position x: a 5x7 box in the colour under it (fill or not),
// the letter in the other colour, so it reads inside the fill and on the rail alike. `hot` (the
// scene is held): always a lit box with a dark letter.
void scene_mark(Oled& o, int x, int s, bool hot) {
    const bool bg = hot || o.get(x + 1, kBarY + 1) || o.get(x, kBarY + 1);   // row 26: fill, not rail
    o.fill(x - 1, kBarY, 5, kBarH, bg);
    const uint8_t* g = s == 0 ? kMicroA : kMicroB;
    for (int j = 0; j < 5; ++j)
        for (int i = 0; i < 3; ++i)
            if (g[j] & (4u >> i)) o.px(x + i, kBarY + 1 + j, !bg);
}

void draw_bar(Oled& o, const OledCard& c) {
    const bool bip = c.bar == OledBar::Bipolar;
    const int pos = bar_x(c.val), mid = bar_x(0.5f);
    o.dotted_hline(kBarX, kBarY + 3, kBarW, 2);             // the rail: the range, quietly
    int a = kBarX, b = pos + 1;                             // fill columns a..b
    if (bip) { a = pos < mid ? pos : mid; b = pos < mid ? mid + 1 : pos + 1; }
    if (c.greyed) {
        o.fill(a, kBarY + 1, b - a + 1, kBarH - 2, false);
        o.dither(a, kBarY + 1, b - a + 1, kBarH - 2);
    } else {
        o.fill(a, kBarY + 1, b - a + 1, kBarH - 2);
    }
    if (bip) {                                              // centre notches above and below the fill
        o.fill(mid, kBarY, 2, 1);
        o.fill(mid, kBarY + kBarH - 1, 2, 1);
    }
    if (c.saved >= 0.f && std::fabs(c.saved - c.val) > 0.01f) {   // D4: the saved value, a hollow box
        const int sx = bar_x(c.saved);
        o.fill(sx - 1, kBarY, 4, kBarH, false);
        o.rect(sx - 1, kBarY, 4, kBarH);
    }
    o.fill(pos, kBarY, 2, kBarH);                           // the position: a full-height cap
    if (c.meter >= 0.f) {                                   // MIXER: the meter as the bottom row
        const int m = int(clamp01(c.meter) * float(kBarW) + 0.5f);
        o.hline(kBarX, kBarY + kBarH - 1, m);
    }
    if (c.base >= 0.f && std::fabs(c.base - c.val) > 0.01f) {   // stored value: a caret above
        const int bx = bar_x(c.base);
        o.hline(bx - 1, kCaretY, 4);
        o.hline(bx, kCaretY + 1, 2);
    }
    for (int s = 0; s < 2; ++s)
        if (c.scene[s] >= 0.f) scene_mark(o, bar_x(c.scene[s]), s, c.scene_hot == s);
}

void draw_choice(Oled& o, const OledCard& c) {
    const int n = c.choices < 1 ? 1 : c.choices;
    const int idx = c.index < 0 ? 0 : c.index >= n ? n - 1 : c.index;
    // A list when every name fits its slot with a 2 px margin each side.
    if (c.choice_name) {
        const int slot = kBarW / n;
        bool fits = true;
        for (int i = 0; i < n && fits; ++i)
            fits = Oled::text_width(fonts::small, c.choice_name(i)) + 4 <= slot;
        if (fits) {
            for (int i = 0; i < n; ++i) {
                const char* s = c.choice_name(i);
                const int w = Oled::text_width(fonts::small, s);
                const int x = kBarX + i * slot + (slot - w) / 2;
                if (i == idx) o.chip(fonts::small, x - 2, kBarY + 1, s, 2);
                else o.text(fonts::small, x, kBarY + 1, s);
            }
            return;
        }
    }
    if (n > 24) {                                           // too many for pips: a plain bar
        OledCard b = c;
        b.bar = OledBar::Unipolar;
        b.val = n > 1 ? float(idx) / float(n - 1) : 0.f;
        b.base = -1.f;
        draw_bar(o, b);
        return;
    }
    // Pips: the current one tall and filled, the others a short dash on the baseline.
    const int gap = n <= 8 ? 4 : 2;
    const int pw = (kBarW - (n - 1) * gap) / n;
    const int total = n * pw + (n - 1) * gap;
    int x = kBarX + (kBarW - total) / 2;
    for (int i = 0; i < n; ++i, x += pw + gap) {
        if (i == idx) o.fill(x, kBarY, pw, kBarH);
        else o.fill(x, kBarY + 4, pw, 2);
    }
}

// The large font with a column between the bold glyphs (they touch without it); a text too wide
// for `room` px drops the gap, then is cut.
void large_text(Oled& o, int x, int y, const char* s, bool on, int room) {
    const BitmapFont& f = fonts::large;
    const int sp = Oled::text_width(f, s, 64, kLargeGap) <= room ? kLargeGap : 0;
    o.text(f, x, y, s, on, (room + sp) / (f.w + sp), sp);
}

}  // namespace

void draw_card(Oled& o, const OledCard& c) {
    o.clear();
    if (!c.name || !c.name[0]) {                            // unused knob: a quiet dash
        o.hline(kOledW / 2 - 4, kOledH / 2, 8);
        return;
    }
    const BitmapFont& sm = fonts::small;

    // Header: name left (large), tag right (small). Held: the band inverts; touched: the tag inverts.
    if (c.held) o.fill(0, 0, kOledW, kHeaderH);
    const bool ink = !c.held;
    int tag_x = kRight;
    if (c.tag && c.tag[0]) {
        const int tw = Oled::text_width(sm, c.tag);
        tag_x = kRight - 1 - tw;
        if (c.touched) {
            o.fill(tag_x - 1, kTagY - 1, tw + 2, sm.h + 1, ink);
            o.text(sm, tag_x, kTagY, c.tag, !ink);
        } else {
            o.text(sm, tag_x, kTagY, c.tag, ink);
        }
    }
    large_text(o, kX, kNameY, c.name, ink, tag_x - 4 - kX);

    // Value row: the value (large), a chip right of it.
    int chip_x = kRight;
    if (c.chip && c.chip[0]) {
        const int cw = Oled::text_width(sm, c.chip) + 4;
        chip_x = kRight - cw;
        if (c.chip_outline) {
            o.rect(chip_x, kChipY, cw, kChipH - 1);
            o.text(sm, chip_x + 2, kChipY + 1, c.chip);
        } else {
            o.chip(sm, chip_x, kChipY + 1, c.chip, 2);
        }
    }
    large_text(o, kX, kValueY, c.value, true, chip_x - 3 - kX);

    switch (c.bar) {
    case OledBar::None:
        if (c.foot) o.text(sm, kX, kBarY, c.foot, true, (kRight - kX) / sm.w);
        break;
    case OledBar::Choice: draw_choice(o, c); break;
    default: draw_bar(o, c); break;
    }
    if (c.touched) o.rect(0, 0, kOledW, kOledH);            // G9: the touched knob is framed
    if (c.inverse) o.invert(0, 0, kOledW, kOledH);
}

// ---------------------------------------------------------------- the pages

namespace {

const char* off_on(int i) { return i ? "ON" : "OFF"; }
const char* low_high(int i) { return i ? "HIGH" : "LOW"; }
// LV28's START (STEP SEQ, CLIP): its knob (tempo page Q8) went to TEMPO GLIDE (LV29); kept for its new place.
[[maybe_unused]] const char* start_mode_name(int i) { return i ? "CLIP" : "STEP SEQ"; }
const char* count_in_name(int i) { return i == 0 ? "OFF" : i == 1 ? "1 BAR" : "2 BARS"; }
const char* rec_q_name(int i) { return i == 0 ? "OFF" : i == 1 ? "1/16" : "1/32"; }
const char* rec_mode_name(int i) { return i ? "OVERDUB" : "REPLACE"; }
const char* octave_name(int i) {
    static constexpr const char* k[9] = {"0", "1", "2", "3", "4", "5", "6", "7", "8"};
    return k[i < 0 ? 0 : i > 8 ? 8 : i];
}
const char* octaves_name(int i) { return octave_name(i + 1); }   // ARP OCTAVES 1..4
const char* scale_name(int i) { return kScales[i < 0 ? 0 : i >= kScaleCount ? kScaleCount - 1 : i].name; }
const char* root_name(int i) { return kNoteNames[((i % 12) + 12) % 12]; }

// The bank names of the screen's Q-Link strip (ui/app/routing.hpp bank_name), without spaces.
constexpr const char* kBankTag[4] = {"SOUND", "FILTER/AMP", "FX/SENDS", "TRIG"};
// MIXER pages: the screen's names (routing.hpp mixer_page_name).
constexpr const char* kMixTag[kMixPages] = {"LEVEL", "PAN", "SEND A", "SEND B", "SEND C", "SEND D", "GROUP", "CHOKE"};

// The engine's text for a fader and a pan value (core/params.cpp Fmt::Db, Fmt::Pan), so MIXER and the
// VOLUME / PAN knobs of the track banks read alike.
void db_text(char* out, int n, float v) {
    const float g = 2.f * v * v;
    const float db = g < 0.0001f ? -99.f : 20.f * std::log10(g);
    if (g < 0.0001f) std::snprintf(out, size_t(n), "-inf");
    else if (db > -0.05f && db < 0.05f) std::snprintf(out, size_t(n), "0.0dB");
    else std::snprintf(out, size_t(n), "%+.1fdB", double(db));
}
void pan_text(char* out, int n, float v) {
    const int p = int(std::lround((v - 0.5f) * 100.f));
    if (p == 0) std::snprintf(out, size_t(n), "C");
    else std::snprintf(out, size_t(n), "%c%d", p < 0 ? 'L' : 'R', p < 0 ? -p : p);
}
void bpm_text(char* out, int n, float bpm) { std::snprintf(out, size_t(n), "%.1f BPM", double(bpm)); }

const char* rs_source_name(int i) {   // RESAMPLE's SOURCE (resample.hpp)
    static char t[8];
    if (i == kResampleMaster) return "MASTER";
    if (i == kResampleInput) return "INPUT";
    std::snprintf(t, sizeof t, "T%d", i - kResampleTrack0 + 1);
    return t;
}
const char* rec_len_name(int i) { return rec_length_name(kRecLengthBars[i < 0 ? 0 : i >= kRecLengths ? kRecLengths - 1 : i]); }

const char* ed_op_name(int i) { return sample_edit_op_name(SampleEditOp(i < 0 ? 0 : (i >= kSampleEditOps ? kSampleEditOps - 1 : i))); }
const char* ed_chop_name(int i) { return sample_chop_mode_name(ChopMode(i < 0 ? 0 : (i >= kChopModes ? kChopModes - 1 : i))); }

const char* rack_play_name(int i) { return i == 1 ? "GATE" : i == 2 ? "REVERSE" : "ONE SHOT"; }
const char* rack_choke_name(int i) {
    static const char* const k[kPadChokeGroups + 1] = {"NONE", "GROUP 1", "GROUP 2", "GROUP 3", "GROUP 4", "GROUP 5", "GROUP 6", "GROUP 7", "GROUP 8"};
    return k[i < 0 ? 0 : i > kPadChokeGroups ? kPadChokeGroups : i];
}

const char* speed_order_name(int i) { return speed_name(kSpeedOrder[i < 0 ? 0 : (i >= kSpeeds ? kSpeeds - 1 : i)]); }

OledCard choice(const char* name, const char* value, int n, int index, const char* (*names)(int) = nullptr) {
    OledCard c;
    c.name = name;
    c.value = value;
    c.bar = OledBar::Choice;
    c.choices = n;
    c.index = index;
    c.choice_name = names;
    return c;
}

int first_bit(uint64_t m) {
    for (int s = 0; s < kTrackSteps; ++s)
        if (m & (1ull << s)) return s;
    return 0;
}

}  // namespace

// Track parameter ids (core/params.hpp; step_map.cpp keeps the same): the mix and STEPS.
constexpr int kIdVolume = 15, kIdDelay = 16, kIdReverb = 17, kIdChorus = 18, kIdPan = 19, kIdSteps = 30;

// D4: the views carry saved values (v13 and a tempo; an older or zeroed view has none).
bool saved_valid(const EngineView& v) { return v.version >= 13 && v.saved_bpm > 0.f; }
float bpm01(float bpm) { return clamp01((bpm - 30.f) / 270.f); }

// ---------------------------------------------------------------- the LIVE card (UI12)
//
// The live state (live review LP10): the performance-only states that change the sound without
// being in the pattern. When one changes (an effect up, a glide, a kill, the looper, ENERGY,
// TRANSPOSE, the clock, JAM REC), Q8's OLED shows a LIVE card for kLiveCardNs: what changed as the
// name, its new state as the value (a chip for ARMED / REC / GLIDE), and every state away from rest
// on the foot line ("ALL AT REST" when none is). It yields to Q8: not while Q8 is touched or was
// turned within the card's time, and only on the plain knob pages (a track's bank with nothing held,
// MIXER, MASTER, PERFORM). ENERGY and TRANSPOSE turned on MASTER's Q3 / Q4 (WM7) show on their own
// cards, so they do not raise it there. One frame when it comes, one when it goes, one per change
// in between: inside the 8 frames/s budget [A47].

namespace {

// core/perffx.hpp PerfFx names (perf_fx_name / perf_fx_short), mirrored: personalities/ links
// without core/ (the screen mirrors them too, ui/app/perform_bank.hpp, and its test compares).
constexpr int kPerfFxCount = 17;
const char* live_fx_name(int fx) {
    static const char* const n[kPerfFxCount] = {"DRY", "LP SWEEP", "HP SWEEP", "HP RISER", "ECHO RISER", "ECHO FREEZE",
                                                "REVERB WASH", "MUTE BUS", "TAPE STOP", "BASS KILL", "PUMP", "CRUSH",
                                                "NOISE RISER", "MORPH", "GATE", "BUILD", "LOOPER"};
    return fx >= 0 && fx < kPerfFxCount ? n[fx] : "DRY";
}
const char* live_fx_short(int fx) {
    static const char* const n[kPerfFxCount] = {"DRY", "LP", "HP", "HPRIS", "ECHO", "FREEZ", "WASH", "MUTE", "TAPE",
                                                "BASS", "PUMP", "CRUSH", "NOISE", "MORPH", "GATE", "BUILD", "LOOP"};
    return fx >= 0 && fx < kPerfFxCount ? n[fx] : "DRY";
}
constexpr uint64_t kLiveCardNs = 2000 * kMs;
constexpr int kLiveCardKnob = 7;   // Q8

enum LiveWhat : uint8_t { kLiveFx, kLiveKill, kLiveLoop, kLiveEnergy, kLiveTranspose, kLiveClock, kLiveJam };
// The snapshot's fields: 0 the effect heard, 1 a glide's target, 2 kills, 3 looper state, 4 its
// bars, 5 ENERGY, 6 TRANSPOSE, 7 clock (mode, + 16 with a clock arriving), 8 JAM REC state, 9 JAM
// frames lost, 10 tape stop.
constexpr int kLiveFields = 11;
constexpr uint8_t kLiveFieldWhat[kLiveFields] = {kLiveFx,     kLiveFx,        kLiveKill,  kLiveLoop, kLiveLoop, kLiveEnergy,
                                                 kLiveTranspose, kLiveClock, kLiveJam, kLiveJam, kLiveFx};

bool live_mixer(const EngineView& v) { return v.version >= 14; }
int live_fx_heard(const EngineView& v) {
    return live_mixer(v) && v.perf_fx < kPerfFxCount && v.perf_amount > 0 ? int(v.perf_fx) : 0;
}
bool live_gliding(const EngineView& v) {
    return live_mixer(v) && (v.perf_target_fx != v.perf_fx || v.perf_target_amount != v.perf_amount);
}
void live_snapshot(const EngineView& v, uint8_t (&s)[12]) {
    for (uint8_t& b : s) b = 0;
    if (!live_mixer(v)) return;
    s[0] = uint8_t(live_fx_heard(v));
    s[1] = live_gliding(v) ? uint8_t(v.perf_target_amount ? v.perf_target_fx + 1 : 0x80) : 0;
    s[2] = uint8_t(v.kills & 7);
    s[3] = v.looper_state;
    s[4] = v.looper_state ? v.looper_bars : 0;
    s[5] = uint8_t(v.energy);
    s[6] = uint8_t(v.transpose);
    if (v.version >= 20) s[7] = uint8_t((v.clock_mode & 3) | (v.clock_in ? 16 : 0));
    if (v.version >= 19) { s[8] = v.jam_state; s[9] = v.jam_dropped ? 1 : 0; }
    if (v.version >= 47) s[9] = uint8_t(s[9] | ((v.il_state & 7) << 1) | ((v.il_flags & kInLoopFlagMuted) ? 16 : 0));   // the input looper (SM19)
    s[10] = v.tape_stopping ? 1 : 0;
    if (v.version >= 35) s[11] = v.rs_state;   // RESAMPLE (SM2)
}

// The foot line (24 small glyphs): every state away from rest, short ("ECHO>GATE KILL LH LOOP 4 E+24").
void live_summary(const EngineView& v, char* out, int n) {
    out[0] = 0;
    int len = 0;
    auto add = [&](const char* t) {
        if (len >= n - 1) return;
        const int w = std::snprintf(out + len, size_t(n - len), "%s%s", len ? " " : "", t);
        len = w < 0 ? len : std::min(n - 1, len + w);
    };
    char t[24];
    if (live_mixer(v)) {
        const int heard = live_fx_heard(v);
        if (live_gliding(v)) {
            std::snprintf(t, sizeof t, "%s>%s", heard ? live_fx_short(heard) : "DRY",
                          v.perf_target_amount ? live_fx_short(v.perf_target_fx < kPerfFxCount ? v.perf_target_fx : 0) : "DRY");
            add(t);
        } else if (heard) {
            add(live_fx_short(heard));
        } else if (v.tape_stopping) {
            add("TAPE");
        }
        if (v.kills & 7) {
            std::snprintf(t, sizeof t, "KILL %s%s%s", v.kills & 1 ? "L" : "", v.kills & 2 ? "M" : "", v.kills & 4 ? "H" : "");
            add(t);
        }
        if (v.looper_state) {
            static const char* const st[4] = {"", "ARM", "REC", "LOOP"};
            std::snprintf(t, sizeof t, "%s %d", st[v.looper_state & 3], int(v.looper_bars));
            add(t);
        }
        if (v.energy) { std::snprintf(t, sizeof t, "E%+d", int(v.energy)); add(t); }
        if (v.transpose) { std::snprintf(t, sizeof t, "T%+d", int(v.transpose)); add(t); }
    }
    if (v.version >= 16) {
        int up = 0;
        for (int k = 0; k < kMacros; ++k) up += v.macro_count[k] && v.macro_pos[k] > 0.005f;
        if (up) { std::snprintf(t, sizeof t, "MAC %d", up); add(t); }
    }
    if (v.version >= 20 && (v.clock_mode & kClockFollow)) add(v.clock_in ? "MIDI" : "NO CLK");
    if (v.version >= 19 && v.jam_state == 1) add("JAM");
    if (v.version >= 35 && v.rs_state == 1) add("RS ARM");
    if (v.version >= 35 && v.rs_state == 2) add("RS REC");
    if (v.version >= 47 && v.il_state) {   // the input looper (SM19)
        if (v.il_state == 1) add("LP ARM");
        else if (v.il_state == 2) add("LP REC");
        else if (v.il_state == 4) add("LP DUB");
        else { std::snprintf(t, sizeof t, "LP%d%s", int(v.il_layers), (v.il_flags & kInLoopFlagMuted) ? " MUTE" : ""); add(t); }
    }
    if (!len) std::snprintf(out, size_t(n), "ALL AT REST");
}

// The card for what changed last.
OledCard live_card(const EngineView& v, int what, char* val, int vn, char* chip, int cn, char* foot, int fn) {
    OledCard c;
    c.tag = "LIVE";
    c.bar = OledBar::None;
    c.value = val;
    val[0] = chip[0] = 0;
    switch (what) {
    case kLiveFx: {
        c.name = "PERF FX";
        const int heard = live_fx_heard(v);
        if (live_gliding(v)) {
            const int to = v.perf_target_amount && v.perf_target_fx < kPerfFxCount ? int(v.perf_target_fx) : 0;
            std::snprintf(val, size_t(vn), "%s", live_fx_name(to));
            std::snprintf(chip, size_t(cn), "GLIDE");
            c.chip_outline = true;
        } else if (heard) {
            std::snprintf(val, size_t(vn), "%s", live_fx_name(heard));
            std::snprintf(chip, size_t(cn), "%d%%", (int(v.perf_amount) * 100 + 63) / 127);
        } else {
            std::snprintf(val, size_t(vn), "%s", v.tape_stopping ? "TAPE STOP" : "DRY");
        }
        break;
    }
    case kLiveKill:
        c.name = "KILL";
        if (v.kills & 7)
            std::snprintf(val, size_t(vn), "%s%s%s%s%s", v.kills & 1 ? "LOW" : "", (v.kills & 1) && (v.kills & 6) ? " " : "",
                          v.kills & 2 ? "MID" : "", (v.kills & 2) && (v.kills & 4) ? " " : "", v.kills & 4 ? "HIGH" : "");
        else std::snprintf(val, size_t(vn), "NONE");
        break;
    case kLiveLoop:
        c.name = "LOOPER";
        if (v.looper_state && v.looper_bars) std::snprintf(val, size_t(vn), "%d BAR%s", int(v.looper_bars), v.looper_bars == 1 ? "" : "S");
        else std::snprintf(val, size_t(vn), "%s", v.looper_state ? "LOOP" : "NO LOOP");
        if (v.looper_state == 1) { std::snprintf(chip, size_t(cn), "ARMED"); c.chip_outline = true; }
        else if (v.looper_state == 2) std::snprintf(chip, size_t(cn), "REC");
        else if (v.looper_state == 3) std::snprintf(chip, size_t(cn), "PLAY");
        break;
    case kLiveEnergy:
        c.name = "ENERGY";
        if (v.energy) std::snprintf(val, size_t(vn), "%+d", int(v.energy));
        else std::snprintf(val, size_t(vn), "REST");
        break;
    case kLiveTranspose:
        c.name = "TRANSPOSE";
        if (v.transpose) std::snprintf(val, size_t(vn), "%+d ST", int(v.transpose));
        else std::snprintf(val, size_t(vn), "0");
        break;
    case kLiveClock: {
        c.name = "MIDI CLOCK";
        const int m = v.clock_mode & 3;
        const bool follow = m & kClockFollow, send = m & kClockSend;
        std::snprintf(val, size_t(vn), "%s", follow ? (v.clock_in ? "IN" : "NO CLOCK") : send ? "OUT" : "INTERNAL");
        if (follow && send) { std::snprintf(chip, size_t(cn), "OUT"); c.chip_outline = true; }
        break;
    }
    case kLiveJam:
        c.name = "JAM REC";
        if (v.jam_state == 1) std::snprintf(val, size_t(vn), "JAM %03d", int(v.jam_number % 1000));
        else std::snprintf(val, size_t(vn), "%s", v.jam_state == 2 ? "SAVING" : "OFF");
        if (v.jam_dropped && v.jam_state) std::snprintf(chip, size_t(cn), "GAPS");
        else if (v.jam_state == 1) std::snprintf(chip, size_t(cn), "REC");
        break;
    default: break;
    }
    if (chip[0]) c.chip = chip;
    live_summary(v, foot, fn);
    c.foot = foot;
    return c;
}

// ---------------------------------------------------------------- kits and song sections (KS3)
//
// A chain slot held in NAVIGATE (SQ7): the Q-Links edit its section, so each OLED shows its field
// in Q-Link order (REPEAT, SCN A, SCN B, MORPH, ENERGY, TEMPO, TRANSP, MUTES), the held band
// inverted, tag SLOT nn. A field that keeps (the slot leaves that state as the performer left it)
// reads KEEP with "AS LEFT" on the foot and no bar: nothing is set, so there is nothing to place.
// The playing slot's REPEAT carries which play this is ("2 OF 4", outlined: a state now). MUTES
// lists the muted tracks on the foot. A pattern pad held in CLIP or NAVIGATE (SQ10): Q1's OLED is
// the bank's kit (pips of the 16 kits), HEARD outlined when it is the kit playing. Both change only when a field changes: one frame per turn, well inside the
// 8 frames/s budget [A47].

const char* scene_digit(int i) {
    static const char* const d[kSceneSlots] = {"1", "2", "3", "4", "5", "6", "7", "8"};
    return d[i < 0 ? 0 : i >= kSceneSlots ? kSceneSlots - 1 : i];
}

OledCard section_card(const EngineView& v, int slot, int k, char* tag, int tn, char* val, int vn, char* chip, int cn,
                      char* foot, int fn) {
    namespace sv = song_view;
    OledCard c;
    const Section& s = v.section[slot];
    const SectionField f = SectionField(k);
    std::snprintf(tag, size_t(tn), "SLOT %02d", (slot & 63) + 1);
    c.tag = tag;
    c.name = sv::field_name(f);
    c.held = true;
    val[0] = chip[0] = foot[0] = 0;
    c.value = val;
    if (!sv::field_set(s, f)) {
        std::snprintf(val, size_t(vn), "KEEP");
        std::snprintf(foot, size_t(fn), "AS LEFT");
        c.bar = OledBar::None;
        c.foot = foot;
        return c;
    }
    sv::field_text(s, f, val, vn);
    switch (f) {
    case SectionField::Repeats: {
        c.bar = OledBar::Choice;
        c.choices = kSectionRepeats;
        c.index = sv::repeats(s) - 1;
        int play = 0, of = 0;
        if (slot == v.chain_pos && sv::slot_play(v, play, of)) {
            std::snprintf(chip, size_t(cn), "%d OF %d", play, of);
            c.chip = chip;
            c.chip_outline = true;
        }
        break;
    }
    case SectionField::SceneA:
    case SectionField::SceneB:
        c.bar = OledBar::Choice;
        c.choices = kSceneSlots;
        c.index = sv::field_value(s, f);
        c.choice_name = scene_digit;
        break;
    case SectionField::Tempo:
        std::snprintf(val, size_t(vn), "%.1f BPM", double(s.bpm));
        c.val = sv::field_pos(s, f);
        break;
    case SectionField::Mutes: {
        c.bar = OledBar::None;
        int n = 0;
        for (int t = 0; t < kMaxTracks && n + 4 < fn; ++t)
            if ((s.mutes >> t) & 1u) n += std::snprintf(foot + n, size_t(fn - n), "%s%d", n ? " " : "", t + 1);
        if (!n) std::snprintf(foot, size_t(fn), "ALL PLAY");
        c.foot = foot;
        break;
    }
    default:
        c.bar = sv::field_def(f).bipolar ? OledBar::Bipolar : OledBar::Unipolar;
        c.val = sv::field_pos(s, f);
        if ((f == SectionField::Morph || f == SectionField::Energy) && s.ramp) {   // WM3: SHIFT + turn
            c.chip = "RAMP";
            c.chip_outline = true;
        }
        break;
    }
    return c;
}

OledCard kit_card(const EngineView& v, int pattern, char* tag, int tn, char* val, int vn) {
    namespace sv = song_view;
    OledCard c;
    const int bank = pattern_kit_bank(pattern), kit = sv::bank_kit(v, bank);
    std::snprintf(tag, size_t(tn), "BANK %c", char('A' + bank));
    std::snprintf(val, size_t(vn), "KIT %d", kit + 1);
    c.name = "KIT";
    c.tag = tag;
    c.value = val;
    c.held = true;
    c.bar = OledBar::Choice;
    c.choices = kKits;
    c.index = kit;
    if (kit == sv::kit_live(v)) { c.chip = "HEARD"; c.chip_outline = true; }
    return c;
}

// LV37: a pattern pad held, Q-Links 2 and 3: what the selected track's clip in that pattern does after
// N bars. k = 1 FOLLOW (the action), 2 AFTER (the bars; "--" while the action is OFF).
OledCard follow_card(const EngineView& v, int pattern, int track, int k, char* tag, int tn, char* val, int vn) {
    OledCard c;
    const uint8_t f = v.clip_follow[pattern % kPatternSlots];
    const int act = follow_action(f);
    std::snprintf(tag, size_t(tn), "%c%d T%d", char('A' + (pattern / 8) % 16), pattern % 8 + 1, track + 1);
    c.tag = tag;
    c.held = true;
    c.bar = OledBar::Choice;
    if (k == 1) {
        c.name = "FOLLOW";
        std::snprintf(val, size_t(vn), "%s", follow_name(act));
        c.choices = kFollowActions;
        c.index = act;
    } else {
        c.name = "AFTER";
        if (act == kFollowOff) std::snprintf(val, size_t(vn), "--");
        else std::snprintf(val, size_t(vn), "%d BAR%s", follow_bars(f), follow_bars(f) == 1 ? "" : "S");
        c.choices = kFollowBarsN;
        c.index = act == kFollowOff ? 0 : follow_bars_index(f);
        c.greyed = act == kFollowOff;
    }
    c.value = val;
    return c;
}

}  // namespace

void StepMap::render_oleds(SurfaceOut& out, uint64_t now) {
    const EngineView& v = view_;
    const KnobPage page = knob_page();
    char tag[24], val[24], name[kNameLen + 8];
    // D4: a restore (restore_seq moved) shows SAVED on its knob for kSavedRxNs.
    constexpr uint64_t kSavedRxNs = 1500 * kMs;
    if (v.version >= 13) {
        if (restore_init_ && v.restore_seq != restore_seen_) restore_t_ = now;
        restore_seen_ = v.restore_seq;
        restore_init_ = true;
    }
    const bool rx_live = restore_t_ && now - restore_t_ < kSavedRxNs;
    const bool sv_ok = saved_valid(v);
    // UI12: the LIVE card on Q8 after a change of the live state (see live_card above).
    {
        uint8_t snap[12];
        live_snapshot(v, snap);
        const bool et_shown = page == KnobPage::Master && master_bank_ == 0;   // ENERGY / TRANSPOSE on Q3 / Q4 (WM7)
        if (live_init_) {
            for (int i = 0; i < kLiveFields; ++i) {
                if (snap[i] == live_prev_[i]) continue;
                const uint8_t w = kLiveFieldWhat[i];
                if (et_shown && (w == kLiveEnergy || w == kLiveTranspose)) continue;
                live_what_ = w;
                live_t_ = now;
                break;
            }
        }
        for (int i = 0; i < 12; ++i) live_prev_[i] = snap[i];
        live_init_ = true;
    }
    const bool plain_page = page == KnobPage::Mixer || page == KnobPage::Master || page == KnobPage::Perform ||
                            (page == KnobPage::Track && !held_steps_ && held_scene_ < 0 && held_track_ < 0 && held_slot_ < 0);
    const uint64_t q8_turn = knob_last_turn_[kLiveCardKnob];
    const bool live_on = live_t_ && now - live_t_ < kLiveCardNs && plain_page && peek_ != Mode::Menu && !(touched_ & (1u << kLiveCardKnob)) &&
                         !(q8_turn && now - q8_turn < kLiveCardNs);
    // KS3: a chain slot held in NAVIGATE (SQ7) shows its section; a pattern pad held in CLIP or
    // NAVIGATE (SQ10) shows its bank's kit on Q1. Only on the track page (a settings page held over
    // them keeps its knobs, as the control map does).
    const bool track_pg = page == KnobPage::Track;
    const bool held_sec = track_pg && peek_ == Mode::Navigate && held_slot_ >= 0 && song_view::slot_section(v, held_slot_);
    const bool held_kit = track_pg && !held_sec && held_pattern_ >= 0 && (peek_ == Mode::Clip || peek_ == Mode::Navigate) &&
                          song_view::has_kits(v);
    for (int k = 0; k < kOledCount; ++k) {
        Oled o(out, k);
        const bool touched = touched_ & (1u << k);
        if (peek_ == Mode::Menu && page == KnobPage::Track) {
            render_menu_oled(k, out, now);
            continue;
        }
        if (page == KnobPage::Settings) {   // MENU's SETTINGS page (settings_page.cpp, 23)
            render_settings_oled(k, out, now);
            continue;
        }
        if (page == KnobPage::FxSlot) {   // a slot bank (fx_panel.cpp, FX4)
            render_fx_oled(k, out, now);
            continue;
        }
        if (render_samples_oled(k, out)) continue;   // the browser's SAMPLES level (browse_samples.cpp, WM8)
        if (browse_ && k == 0 && v.preset_track == selected_ && v.preset_count > 0) {
            // The preset browser (13 §5): OLED 1 names the preset the jog is on, its place and category.
            OledCard c;
            // The cursor (LV27): while the track is heard the jog moves it without loading.
            const int cur = v.preset_cursor >= 0 && v.preset_cursor < v.preset_count ? v.preset_cursor : v.preset_current;
            const bool pending = cur >= 0 && cur != v.preset_current;
            c.name = cur >= 0 ? v.preset[cur].name : (v.preset_name[0] ? v.preset_name : "INIT");
            std::snprintf(tag, sizeof tag, "%d/%d", cur + 1, int(v.preset_count));
            c.tag = tag;
            const int cat = cur >= 0 ? v.preset[cur].category : -1;
            c.value = cat >= 0 && cat < v.preset_ncat ? v.preset_cat[cat] : "";
            if (pending) { c.chip = "PUSH"; c.chip_outline = true; }   // jog push loads it
            else if (cur >= 0 && (v.preset[cur].flags & kPresetEntryFav)) c.chip = "FAV";   // 14 §7, v33
            else if (cur >= 0 && (v.preset[cur].flags & kPresetEntryUser)) c.chip = "USER";
            else if (v.preset_modified) { c.chip = "EDIT"; c.chip_outline = true; }
            c.val = v.preset_count > 1 && cur >= 0 ? float(cur) / float(v.preset_count - 1) : 0.f;
            c.held = true;
            c.touched = touched;
            draw_card(o, c);
            continue;
        }
        if (browse_ && k == 1 && v.preset_track == selected_) {
            // The machine browser (14 §7 MR6): OLED 2 names the track's machine, the pads' open list
            // and the machine's place in it; FAV when starred. A machine without presets says so.
            OledCard c;
            const int m = v.tracks[selected_ < kMaxTracks ? selected_ : 0].machine;
            const bpads::Lists l = bpads::lists_of(v);
            const int tab = browse_tab();
            uint8_t ms[64];
            const int n = bpads::machines_of(tab, l, ms, 64);
            int at = -1;
            for (int i = 0; i < n; ++i) if (ms[i] == m) at = i;
            c.name = machine_desc(MachineId(m < kMachineCount ? m : 0)).name;
            const int nn = n < 64 ? n : 64, a1 = at >= 0 && at < 64 ? at + 1 : 0;
            if (a1 > 0) std::snprintf(tag, sizeof tag, "%.8s %d/%d", bpads::tab_name(tab), a1, nn);
            else std::snprintf(tag, sizeof tag, "%.8s %d", bpads::tab_name(tab), nn);
            c.tag = tag;
            c.value = v.preset_machine == m && v.preset_count == 0 ? "NO PRESETS" : "PADS: MACHINES";
            if (bpads::bit(l.fav, m)) c.chip = "FAV";
            if (bpads::bit(l.full, m)) { c.chip = "FULL"; c.chip_outline = true; }
            c.val = n > 1 && at >= 0 ? float(at) / float(n - 1) : 0.f;
            c.held = true;
            c.touched = touched;
            draw_card(o, c);
            continue;
        }
        if (held_sec) {   // KS3: a chain slot held, its section on the Q-Links
            char stag[12], sval[24], schip[12], sfoot[64];
            OledCard c = section_card(v, held_slot_, k, stag, sizeof stag, sval, sizeof sval, schip, sizeof schip, sfoot, sizeof sfoot);
            c.touched = touched;
            draw_card(o, c);
            continue;
        }
        if (held_kit && k == 0) {   // KS3: a pattern pad held, Q1 turns its bank's kit
            char ktag[12], kval[12];
            OledCard c = kit_card(v, held_pattern_, ktag, sizeof ktag, kval, sizeof kval);
            c.touched = touched;
            draw_card(o, c);
            continue;
        }
        if (held_kit && v.version >= 48 && (k == 1 || k == 2)) {   // LV37: the same pad, Q2 / Q3: its clip's follow action
            char ftag[24], fval[24];
            OledCard c = follow_card(v, held_pattern_, selected_, k, ftag, sizeof ftag, fval, sizeof fval);
            c.touched = touched;
            draw_card(o, c);
            continue;
        }
        if (live_on && k == kLiveCardKnob) {
            char lval[24], lchip[12], lfoot[64];
            draw_card(o, live_card(v, live_what_, lval, sizeof lval, lchip, sizeof lchip, lfoot, sizeof lfoot));
            continue;
        }
        OledCard c;
        tag[0] = 0;
        val[0] = 0;
        switch (page) {
        case KnobPage::Track: {
            // The selected track's bank. Held: steps (their locks), a scene (its stored values), a
            // track (that track's value). Playing: a lock on the playing step is an outlined LOCK.
            const int param = qlink_bank_ * 8 + k;
            const ParamView& p = v.params[param];
            c.name = p.name;
            c.value = p.text;
            c.val = p.value;
            c.base = p.base;
            c.bar = p.bipolar ? OledBar::Bipolar : OledBar::Unipolar;
            if (v.detail_flags & kDetailScenes) {
                c.scene[0] = v.scene_value[0][param];
                c.scene[1] = v.scene_value[1][param];
            }
            const bool steps_held = held_steps_ && held_steps_track_ == selected_;
            if (steps_held) {
                const int s0 = first_bit(held_steps_);
                bool locked = p.locked_here;
                if (v.detail_flags & kDetailSteps) {
                    // The view's lock lanes: valid even before the engine saw the hold.
                    locked = false;
                    for (int l = 0; l < kMaxLocks; ++l)
                        if (v.lock_param64[s0][l] == param) { locked = true; c.val = v.lock_value64[s0][l]; }
                    if (locked && !p.locked_here) {
                        std::snprintf(val, sizeof val, "%d", int(c.val * 100.f + 0.5f));
                        c.value = val;
                    }
                }
                if (locked) c.chip = "LOCK";
                std::snprintf(tag, sizeof tag, "STEP %d%s", s0 + 1, (held_steps_ & (held_steps_ - 1)) ? "+" : "");
            } else if (held_scene_ >= 0) {
                const int s = held_scene_;
                c.scene_hot = s;
                const float sv = (v.detail_flags & kDetailScenes) ? v.scene_value[s][param] : -1.f;
                if (sv >= 0.f) {
                    // What the scene stores; the heard text only when it is that value.
                    c.val = sv;
                    if (std::fabs(sv - p.value) > 0.005f) {
                        std::snprintf(val, sizeof val, "%d", int(sv * 100.f + 0.5f));
                        c.value = val;
                    }
                } else {
                    c.greyed = true;   // the scene does not set it: grey; a turn stores it
                }
                std::snprintf(tag, sizeof tag, "SCENE %c", 'A' + s);
            } else if (held_track_ >= 0) {
                std::snprintf(tag, sizeof tag, "TRACK %d", held_track_ + 1);
            } else {
                std::snprintf(tag, sizeof tag, "%s", kBankTag[qlink_bank_ & 3]);
                if (p.locked_here) { c.chip = "LOCK"; c.chip_outline = true; }
            }
            if (recording_ && ((v.rec_motion >> param) & 1u)) { c.chip = "REC"; c.chip_outline = false; }
            else if (recording_ && ((v.rec_motion_erase >> param) & 1u)) { c.chip = "ERASE"; c.chip_outline = false; }
            c.held = steps_held || held_scene_ >= 0 || held_track_ >= 0;
            if (sv_ok && !c.held && param != kIdSteps) c.saved = v.saved_value[param];
            if (rx_live && v.restore_kind == 1 && v.restore_track == selected_ && v.restore_param == param && held_track_ < 0) {
                c.chip = "SAVED";
                c.chip_outline = false;
            }
            break;
        }
        case KnobPage::Mixer: {
            const int t = track_bank_ * 8 + k;
            if (t >= (v.track_count ? v.track_count : kBankTracks)) break;   // no track: a dash
            const TrackView& tv = v.tracks[t];
            if (tv.name[0]) std::snprintf(name, sizeof name, "%s", tv.name);
            else std::snprintf(name, sizeof name, "TRACK %d", t + 1);
            c.name = name;
            switch (mix_page()) {
            case MixPage::Level: c.val = tv.level; db_text(val, sizeof val, c.val); break;
            case MixPage::Pan: c.val = v.pan[t]; c.bar = OledBar::Bipolar; pan_text(val, sizeof val, c.val); break;
            case MixPage::SendA: case MixPage::SendB: case MixPage::SendC: case MixPage::SendD:
                c.val = mix_send_value(t);
                std::snprintf(val, sizeof val, "%d%%", int(c.val * 100.f + 0.5f));
                break;
            case MixPage::Group: {   // FX11: the track's group, G1 .. G4 or NONE
                const int g = v.version >= 47 ? v.group_of[t] : 0;
                c.val = float(g) / float(kGroupBuses);
                c.bar = OledBar::None;
                if (g) std::snprintf(val, sizeof val, "G%d", g);
                else std::snprintf(val, sizeof val, "NONE");
                break;
            }
            case MixPage::Choke: {   // SN11: the track's choke group, 1 .. 4 or NONE: a trig cuts the others of it
                const int g = v.version >= 60 ? v.choke_of[t] : 0;
                c.val = float(g) / float(kChokeGroups);
                c.bar = OledBar::None;
                if (g) std::snprintf(val, sizeof val, "CHOKE %d", g);
                else std::snprintf(val, sizeof val, "NONE");
                break;
            }
            }
            c.value = val;
            c.tag = kMixTag[mix_page_ < kMixPages ? mix_page_ : 0];
            c.meter = tv.meter;
            if (solo_target(t)) c.chip = "SOLO";
            else if (mute_target(t)) { c.chip = "MUTE"; c.greyed = true; }
            c.held = held_track_ == t;
            {   // D4: the view saves the selected track's mix only
                static constexpr int kMixParam[kMixPages] = {kIdVolume, kIdPan, kIdDelay, kIdReverb, kIdChorus, -1, -1, -1};
                const int mp = kMixParam[mix_page_ < kMixPages ? mix_page_ : 0];
                if (mp < 0) break;   // SEND D, GROUP: no saved value (a slot byte, routing)
                if (sv_ok && t == selected_) c.saved = v.saved_value[mp];
                if (rx_live && v.restore_kind == 1 && v.restore_track == t && v.restore_param == mp) c.chip = "SAVED";
            }
            break;
        }
        case KnobPage::Master: {
            // WM7: core/params.hpp kMasterKnobs. Bank 1 (MASTER): VOLUME, FILTER, ENERGY, TRANSPOSE,
            // SWING, LOW, MID, HIGH; bank 2 (KNOBS): COMP, WARMTH, the delay and reverb, LOOP MIX,
            // FX GLIDE.
            const MasterSlot ms = master_knob(master_bank_, k);
            const char* tag = peek_ == Mode::XyFx ? "XYFX" : master_bank_ ? "MASTER 2" : "MASTER";
            if (ms.kind == MasterKnob::Energy || ms.kind == MasterKnob::Transpose) {
                const bool en = ms.kind == MasterKnob::Energy;
                const int e = en ? int(v.energy) : int(v.transpose);
                const float span = en ? 64.f : 12.f;
                c.name = en ? "ENERGY" : "TRANSPOSE";
                if (e == 0) std::snprintf(val, sizeof val, en ? "REST" : "0");
                else std::snprintf(val, sizeof val, "%+d", e);
                c.value = val;
                c.val = 0.5f + 0.5f * float(e) / span;
                c.base = 0.5f;
                c.bar = OledBar::Bipolar;
                c.tag = tag;
                if (!en && v.version >= 44) c.tag = kHarmonyName[key_follow_step(v.key_follow)];   // WM1: SHIFT + turn
                break;
            }
            if (ms.kind == MasterKnob::LoopMix || ms.kind == MasterKnob::Glide) {
                static constexpr const char* kGlide[4] = {"OFF", "1/16", "1 BEAT", "1 BAR"};
                if (ms.kind == MasterKnob::LoopMix) {
                    c.name = "LOOP MIX";
                    std::snprintf(val, sizeof val, "%d%%", int(float(v.looper_mix) * 100.f / 127.f + 0.5f));
                    c.val = float(v.looper_mix) / 127.f;
                } else {
                    c.name = "FX GLIDE";
                    std::snprintf(val, sizeof val, "%s", kGlide[v.perf_glide & 3]);
                    c.val = float(v.perf_glide & 3) / 3.f;
                }
                c.value = val;
                c.bar = OledBar::Unipolar;
                c.tag = tag;
                break;
            }
            if (ms.kind != MasterKnob::Master && ms.kind != MasterKnob::Master2) break;
            const bool m2 = ms.kind == MasterKnob::Master2;
            const ParamView& p = m2 ? v.master2[ms.id & 7] : v.master[ms.id & 7];
            if (!p.name[0]) break;   // an unused knob (dash)
            c.name = p.name;
            c.value = p.text;
            c.val = p.value;
            c.base = p.base;
            c.bar = p.bipolar ? OledBar::Bipolar : OledBar::Unipolar;
            c.tag = tag;
            if (sv_ok) {
                const float sv = m2 ? v.saved_master2[ms.id & 7] : v.saved_master[ms.id & 7];
                if (sv >= 0.f) c.saved = sv;
            }
            if (rx_live && v.restore_kind == (m2 ? 3 : 2) && v.restore_param == ms.id) c.chip = "SAVED";
            else if (!m2 && ms.id == kMVolume && v.version >= 41 && peek_ != Mode::XyFx) {
                // WM15: VOLUME carries the limiter's gain reduction, in whole dB (so the card only
                // changes a dB at a time): a meter under the fill over 0-12 dB, a chip from 1 dB,
                // filled once the warning is up (above 6 dB through 8 bars).
                const int gr = int(v.master_gr + 0.5f);
                if (gr >= 1) {
                    static char grt[12];
                    std::snprintf(grt, sizeof grt, v.master_gr_warn ? "GR %d!" : "GR %d", gr > 99 ? 99 : gr);
                    c.chip = grt;
                    c.chip_outline = !v.master_gr_warn;
                    c.meter = float(gr > 12 ? 12 : gr) / 12.f;
                }
            }
            break;
        }
        case KnobPage::FxSlot: break;   // drawn by render_fx_oled above (fx_panel.cpp)
        case KnobPage::PerfFx: {
            // An effect pad held (2026-12-13): Q1 its DEPTH, Q2 its TIME (core/perffx.hpp PerfTime,
            // mirrored); the tape stop's TIME is how long it takes to stop.
            static constexpr int kTimes = 9;
            static constexpr const char* kTime[kTimes] = {"AUTO",    "OFF",   "1/16",   "1/8",   "1 BEAT",
                                                          "2 BEATS", "1 BAR", "2 BARS", "4 BARS"};
            const int slot = held_perf_ > 0 && held_perf_ <= 16 ? held_perf_ : 1;
            const bool ok = v.version >= 37;
            const bool tape = slot == 8;   // PerfFx::tape_stop
            if (k == 0) {
                const int d = ok ? v.perf_depth[slot - 1] : 127;
                c.name = "DEPTH";
                std::snprintf(val, sizeof val, "%d%%", int(float(d) * 100.f / 127.f + 0.5f));
                c.value = val;
                c.val = float(d) / 127.f;
                c.bar = OledBar::Unipolar;
                c.foot = "SHIFT+TOUCH: 100%";
            } else if (k == 1) {
                const int t = ok && v.perf_time[slot - 1] < kTimes ? v.perf_time[slot - 1] : 0;
                c = choice(tape ? "STOP TIME" : "RIDE IN", kTime[t], kTimes, t);
                if (t == 0) c.foot = tape ? "2 BEATS" : "AS FX GLIDE";
            }
            c.tag = live_fx_name(slot);
            c.held = true;
            break;
        }
        case KnobPage::Vary: {
            // A MUTATE / GEN pad held (20): Q1 its amount, Q2 EVOLVE and Q3 the kind of the next
            // press (MUTATE), Q4 the role of the selected track, Q8 what ends a candidate.
            static constexpr const char* kEvolve[kEvolveChoices] = {"OFF",     "ORBIT 1", "ORBIT 2", "ORBIT 4", "ORBIT 8",
                                                                    "DRIFT 1", "DRIFT 2", "DRIFT 4", "DRIFT 8"};
            static constexpr const char* kRole[7] = {"KICK", "SNARE", "HATS", "PERC", "BASS", "LEAD", "CHORDS"};
            const bool gen = held_vary_ == 2;
            const char* who = gen ? "GEN" : "MUTATE";
            if (k == 0) {
                const int pct = gen ? v.gen_density : v.mutate_amount;
                c.name = gen ? "DENSITY" : "AMOUNT";
                std::snprintf(val, sizeof val, "%d%%", pct);
                c.value = val;
                c.val = float(pct) / 100.f;
            } else if (k == 1 && !gen) {
                const int e = v.evolve < kEvolveChoices ? v.evolve : 0;
                c = choice("EVOLVE", kEvolve[e], kEvolveChoices, e);
                if (e != 0) c.foot = evolve_drift(e) ? "BARS, ADDS UP" : "BARS, AROUND IT";
            } else if (k == 2 && !gen) {
                c = choice("KIND", mutate_kind_name(mutate_kind_), kMutateKinds, mutate_kind_);
                c.foot = "NEXT PRESS";
            } else if (k == 3) {
                c.name = "TRACK";
                std::snprintf(val, sizeof val, "T%d %s", selected_ + 1, kRole[v.vary_role < 7 ? v.vary_role : 5]);
                c.value = val;
                c.bar = OledBar::None;
            } else if (k == 7 && v.vary_kind != 0) {
                c.name = v.vary_kind == 2 ? "GEN" : "MUTATE";
                c.value = "PUSH: KEEP";
                c.chip = "UNDO";
                c.chip_outline = true;
                c.bar = OledBar::None;
                c.foot = "UNDO / DEL: REVERT";
            }
            c.tag = who;
            c.held = true;
            break;
        }
        case KnobPage::Gen: {
            // The GEN panel (gen_panel.cpp, 46): bank 1 the eight SHAPE dials, bank 2 HARMONY (KNOBS).
            static constexpr const char* kShape[8] = {"DENSITY", "VARIATION", "BRIGHTNESS", "TENSION", "MUTATION", "SWING", "HUMANIZE", "SPACE"};
            c.tag = gen_bank_ == 0 ? "GEN SHAPE" : "GEN HARMONY";
            if (gen_bank_ == 0) {
                const int pct = v.gen_dial[k];
                c.name = kShape[k];
                std::snprintf(val, sizeof val, "%d%%", pct);
                c.value = val;
                c.val = float(pct) / 100.f;
            } else if (k == 0) {
                const int r = v.key_root % 12;
                c = choice("KEY", kNoteNames[r], 12, r, [](int i) { return kNoteNames[i % 12]; });
                c.foot = "THE PROJECT'S";
            } else if (k == 1) {
                const int sc = std::min<int>(v.key_scale, kScaleCount - 2);
                c = choice("SCALE", kScales[sc].name, kScaleCount - 1, sc);
                c.foot = "THE PROJECT'S";
            } else if (k == 2) {
                const int vb = v.gen_dial[kSpineDialVibe] % kSpineVibes;
                c = choice("VIBE", spine_vibe_name(vb), kSpineVibes, vb, spine_vibe_name);
            } else if (k == 3) {
                const int pg = v.gen_dial[kSpineDialProg] % kSpineProgs;
                c = choice("PROG", spine_prog_name(pg), kSpineProgs, pg);
                c.foot = "AUTO: FROM THE SEED";
            } else if (k == 4) {
                const int b = std::min<int>(v.gen_dial[kSpineDialBars], 2);
                static constexpr const char* kBars[3] = {"1 BAR", "2 BARS", "4 BARS"};
                c = choice("BARS", kBars[b], 3, b);
                c.foot = "A SECTION = A PATTERN";
            } else if (k == 5) {
                const int n = v.gen_dial[kSpineDialSections];
                c.name = "SECTIONS";
                std::snprintf(val, sizeof val, "%d", n);
                c.value = val;
                c.val = float(n - 1) / 6.f;
            } else if (k == 6) {
                const int t = v.gen_dial[kSpineDialTarget];
                c.name = "TARGET";
                if (t >= kSpineTargetAuto) {
                    c.value = "AUTO";
                    c.foot = "FIRST FREE BLOCK";
                } else {
                    std::snprintf(val, sizeof val, "%c%d", 'A' + (t / 8) % 16, t % 8 + 1);
                    c.value = val;
                }
                c.val = float(std::min(t, 127)) / 127.f;
            } else {
                const int to = v.gen_dial[kSpineDialTo] ? 1 : 0;
                c = choice("TO", to ? "CLIP" : "STEP", 2, to);
                c.foot = to ? "PATTERNS + CHAIN" : "THE PATTERNS ONLY";
                if (v.gen_cand) { c.chip = "KEEP"; c.chip_outline = true; }
            }
            c.held = true;
            break;
        }
        case KnobPage::Seq: {
            // The sequencer extras (docs/concept/41 §9): EUCLID held (Q1 HITS, Q2 ROTATE, Q3 STEPS, the
            // release writes), LIVE RND held (Q1 N), COPY RANGE made (Q1 TRANSPOSE, Q2 NUDGE).
            if (held_ext_ == 1) {
                c.tag = "EUCLID";
                if (k == 0) {
                    std::snprintf(val, sizeof val, "%d", eu_hits_);
                    c.name = "HITS";
                    c.value = val;
                    c.val = float(eu_hits_) / 64.f;
                } else if (k == 1) {
                    std::snprintf(val, sizeof val, "%d", eu_rot_);
                    c.name = "ROTATE";
                    c.value = val;
                    c.val = float(eu_rot_) / 63.f;
                } else if (k == 2) {
                    if (eu_steps_) std::snprintf(val, sizeof val, "%d", eu_steps_);
                    else std::snprintf(val, sizeof val, "LENGTH");
                    c.name = "STEPS";
                    c.value = val;
                    c.val = float(eu_steps_) / 63.f;
                } else if (k == 7) {
                    c.name = "LET GO";
                    c.value = "WRITES";
                    c.bar = OledBar::None;
                    c.foot = "SHIFT AT PRESS: ADD";
                }
            } else if (held_ext_ == 2) {
                c.tag = "LIVE RND";
                if (k == 0) {
                    const int n = selected_ >= 0 && selected_ < kMaxTracks ? int(v.live_rnd[selected_]) : 0;
                    if (n) std::snprintf(val, sizeof val, "%d STEPS", n);
                    else std::snprintf(val, sizeof val, "OFF");
                    c.name = "N";
                    c.value = val;
                    c.val = float(n) / float(kLiveRndMax);
                    c.foot = "FIRST N, AT RANDOM";
                }
            } else {
                c.tag = "COPY RANGE";
                if (k == 0) {
                    std::snprintf(val, sizeof val, "%+d", copy_tr_);
                    c.name = "TRANSPOSE";
                    c.value = val;
                    c.bar = OledBar::Bipolar;
                    c.val = 0.5f + float(copy_tr_) / 48.f;
                } else if (k == 1) {
                    std::snprintf(val, sizeof val, "%+d", copy_nudge_);
                    c.name = "NUDGE";
                    c.value = val;
                    c.bar = OledBar::Bipolar;
                    c.val = 0.5f + float(copy_nudge_) / 46.f;
                    c.foot = "TICKS";
                } else if (k == 7) {
                    const int lo = copy_src_ < copy_end_ ? copy_src_ : copy_end_, hi = copy_src_ < copy_end_ ? copy_end_ : copy_src_;
                    std::snprintf(val, sizeof val, "%d-%d", lo + 1, hi + 1);
                    c.name = "RANGE";
                    c.value = val;
                    c.bar = OledBar::None;
                    c.foot = "PRESS A STEP";
                }
            }
            c.held = true;
            break;
        }
        case KnobPage::Mod: {
            // SHIFT + MIXER (latched): MOD 1 (the FX bank's LFO) Q1 SHAPE, Q2 FREE, Q3 RETRIG, Q4 RATE (FREE
            // Hz); MOD 2 Q5 SHAPE, Q6 RATE, Q7 DEPTH, Q8 DEST. SHIFT + Q5 RETRIG, SHIFT + Q6 FREE (MOD 2).
            const int slot = k < 4 ? 0 : 1;
            const uint8_t* m = v.sel_mod[slot];   // shape, mode, rate, depth (int8), dest
            const bool shift = shift_;
            const bool free_r = (m[1] & kModFree) != 0;
            ModField f = k == 0 || k == 4 ? ModField::Shape : k == 1 ? ModField::Free : k == 2 ? ModField::Retrig
                       : k == 3 || k == 5 ? ModField::Rate : k == 6 ? ModField::Depth : ModField::Dest;
            if (shift && k == 4) f = ModField::Retrig;
            else if (shift && k == 5) f = ModField::Free;
            c.tag = slot == 0 ? "MOD 1" : "MOD 2";
            c.held = true;
            switch (f) {
            case ModField::Shape: c = choice("SHAPE", mod_shape_name(m[0]), kModShapes, m[0] < kModShapes ? m[0] : 0, mod_shape_name); break;
            case ModField::Free: c = choice("FREE", off_on(free_r), 2, free_r ? 1 : 0, off_on); break;
            case ModField::Retrig: c = choice("RETRIG", off_on((m[1] & kModRetrig) != 0), 2, (m[1] & kModRetrig) ? 1 : 0, off_on); break;
            case ModField::Rate:
                c.name = "RATE";
                if (free_r) {
                    std::snprintf(val, sizeof val, "%.2f HZ", double(mod_free_hz(m[2])));
                    c.val = float(m[2]) / 127.f;
                } else if (slot == 0) {
                    std::snprintf(val, sizeof val, "FX BANK RATE");
                    c.greyed = true;
                    c.val = 0.f;
                } else {
                    std::snprintf(val, sizeof val, "%g BARS", double(lfo_rate_bars(int(m[2]) * kLfoRates / 128)));
                    c.val = float(m[2]) / 127.f;
                }
                c.value = val;
                break;
            case ModField::Depth: {
                const int d = int(int8_t(m[3]));
                std::snprintf(val, sizeof val, "%+d%%", d * 100 / 64);
                c.name = "DEPTH";
                c.value = val;
                c.bar = OledBar::Bipolar;
                c.val = 0.5f + float(d) / 127.f;
                break;
            }
            case ModField::Dest: {
                const int dest = m[4];
                const MachineId mid = selected_ >= 0 && selected_ < kMaxTracks ? MachineId(v.tracks[selected_].machine) : MachineId::Va;
                std::snprintf(val, sizeof val, "%s", dest > 0 && dest <= kLfoDests - 1 ? param_def(mid, dest - 1).name : "OFF");
                c.name = "DEST";
                c.value = val;
                c.val = float(dest) / 16.f;
                break;
            }
            default: break;
            }
            c.tag = slot == 0 ? "MOD 1" : "MOD 2";
            c.held = true;
            break;
        }
        case KnobPage::Perform: {
            // The PERFORM bank (the STRATA port): MACRO n, its position, how many targets. The
            // macro learning says LEARN and counts its turns.
            std::snprintf(name, sizeof name, "MACRO %d", k + 1);
            c.name = name;
            const int n = v.macro_count[k];
            if (v.macro_learn == k) {
                std::snprintf(val, sizeof val, "LEARN %d/4", int(v.macro_learn_count));
                c.chip = "LEARN";
            } else if (n == 0) {
                std::snprintf(val, sizeof val, "EMPTY");
                c.greyed = true;
            } else {
                std::snprintf(val, sizeof val, "%d%%", int(v.macro_pos[k] * 100.f + 0.5f));
            }
            c.value = val;
            c.val = v.macro_pos[k];
            c.bar = OledBar::Unipolar;
            c.tag = "PERFORM";
            c.held = perform_macro_ == k;
            break;
        }
        case KnobPage::NoteSettings: {
            switch (k) {
            case 0: c = choice("SCALE", kScales[scale_].name, kScaleCount, scale_, scale_name); break;
            case 1: c = choice("ROOT", kNoteNames[root_], 12, root_, root_name); break;
            case 2: c = choice("OCTAVE", octave_name(octave_), 9, octave_, octave_name); break;
            case 3:   // velocity source (step_map.cpp pad_velocity)
                c.name = "VELOCITY";
                if (vel_fixed_) std::snprintf(val, sizeof val, "FIX %d", vel_fixed_);
                else std::snprintf(val, sizeof val, "PAD");
                c.value = val;
                c.val = vel_fixed_ ? float(vel_fixed_) / 127.f : 1.f;
                break;
            case 4: {   // pressure -> CUTOFF amount of the selected track (engine/pressure.hpp)
                if (bars_page_) {   // SHIFT + STEP SEQ (WM14): the selected track's length in bars
                    TrackSlot ts{};
                    ts.length = v.tracks[selected_].length;
                    ts.speed = v.track_speed[selected_];
                    const int t16 = track_time16(ts);
                    const int b16 = view_bar16(v);   // SQ13
                    if (t16 % b16 == 0) std::snprintf(val, sizeof val, "%d", t16 / b16);
                    else std::snprintf(val, sizeof val, "%d/16", t16);
                    c.name = "BARS";
                    c.value = val;
                    c.val = c.base = float(bars_choice(ts, b16)) / float(kBarsChoices - 1);
                    c.tag = "TRACK";
                    break;
                }
                const float a = pressure_amount(selected_);
                std::snprintf(val, sizeof val, "%+d%%", int(a * 100.f + (a < 0.f ? -0.5f : 0.5f)));
                c.name = "PRESSURE";
                c.value = val;
                c.val = 0.5f + 0.5f * a;
                c.bar = OledBar::Bipolar;
                c.tag = "TO CUTOFF";
                break;
            }
            case 5: {   // SQ4: the selected track's speed in this pattern, slow to fast
                const int sp = v.track_speed[selected_] % kSpeeds;
                int i = 0;
                while (i < kSpeeds - 1 && kSpeedOrder[i] != sp) ++i;
                c = choice("SPEED", speed_name(sp), kSpeeds, i, speed_order_name);
                c.tag = "TRACK";
                break;
            }
            case 6: {   // SQ4: its play mode
                const int m = v.track_mode[selected_] % kPlayModes;
                c = choice("PLAY", play_mode_name(m), kPlayModes, m, play_mode_name);
                c.tag = "TRACK";
                break;
            }
            case 7:   // LV31: NOTE's pads, the keys or the drum layout
                c = choice("LAYOUT", layout_name(note_layout_), kLayoutCount, note_layout_, layout_name);   // LV39, LV40
                break;
            default: break;
            }
            if (!c.tag[0]) c.tag = "NOTE";
            c.held = true;
            break;
        }
        case KnobPage::Settings: break;   // drawn above (render_settings_oled)
        case KnobPage::Resample: {
            // SHIFT + MASTER (latched): Q1 SOURCE, Q2 LENGTH, Q3 START (resample.hpp); Q4 the input's
            // level, so a sound is set before it is taken; Q8 the take: ARMED, REC with its bars or
            // seconds, SAVING, else the last file.
            switch (k) {
            case 0: {
                const int n = kResampleTrack0 + (v.track_count ? v.track_count : kBankTracks);
                c.name = "SOURCE";
                c.value = rs_source_name(v.rs_source);
                c.val = c.base = n > 1 ? float(v.rs_source) / float(n - 1) : 0.f;
                break;
            }
            case 1: c = choice("LENGTH", resample_length_name(v.rs_length), kResampleLengths, v.rs_length,
                               resample_length_name); break;
            case 2: c = choice("START", resample_start_name(v.rs_start), kResampleStarts, v.rs_start,
                               resample_start_name); break;
            case 3: {
                c.name = "INPUT";
                if (!v.rs_input) {
                    c.value = "NONE";
                    c.greyed = true;
                } else {
                    // The peak in dBFS; the bar from -60 dB to full scale.
                    const float pk = v.rs_in_peak;
                    const float db = pk > 0.001f ? 20.f * std::log10(pk) : -60.f;
                    if (pk <= 0.001f) std::snprintf(val, sizeof val, "-60dB");
                    else std::snprintf(val, sizeof val, "%.0fdB", double(db));
                    c.value = val;
                    c.val = db <= -60.f ? 0.f : (db >= 0.f ? 1.f : 1.f + db / 60.f);
                    if (pk >= 1.f) c.chip = "CLIP";
                }
                break;
            }
            case 4: c = choice("LOOP LEN", resample_length_name(v.il_length), kResampleLengths, v.il_length,
                               resample_length_name); break;
            case 5:
                c = choice("LOOP MONITOR", inloop_monitor_name(v.il_monitor), kInLoopMonitors, v.il_monitor,
                           inloop_monitor_name);
                if (v.input_monitor_status & kInputMonitorLooperPaused) c.chip = "PAUSED";
                else if (v.input_monitor_status & kInputMonitorLooperLive) c.chip = v.input_monitor_enabled ? "BOTH" : "LIVE";
                break;
            case 6:
                c.name = "LOOP LVL";
                std::snprintf(val, sizeof val, "%d", int(v.il_level));
                c.value = val;
                c.val = c.base = float(v.il_level) / 127.f;
                break;
            case 7: if (v.version >= 47 && v.il_state != 0 && v.rs_state == 0) {   // the input looper's state (SM19)
                c.name = "LOOPER";
                c.bar = OledBar::None;
                if (v.il_state == 1) c.value = "ARMED";
                else if (v.il_state == 2) std::snprintf(val, sizeof val, "%.1fs", double(v.il_seconds));
                else std::snprintf(val, sizeof val, "L%d/%d%s", int(v.il_layers), int(v.il_max_layers),
                                   (v.il_flags & kInLoopFlagMuted) ? " M" : "");
                if (val[0]) c.value = val;
                if (v.il_state == 2) c.chip = "REC";
                else if (v.il_state == 4) c.chip = "DUB";
                else if (v.il_flags & kInLoopFlagWaiting) c.chip = "WAIT";
                tag[0] = 0;
                c.tag = "RESAMPLE";
                c.held = true;
                break;
            } else {
                c.name = "TAKE";
                c.bar = OledBar::None;
                if (v.rs_state == 1) c.value = "ARMED";
                else if (v.rs_state == 3) c.value = "SAVING";
                else if (v.rs_state == 2 && kResampleBars[v.rs_length % kResampleLengths] && v.rs_start == kResampleBar)
                    std::snprintf(val, sizeof val, "BAR %d", int(v.rs_bars_done) + 1);
                else if (v.rs_state == 2)
                    std::snprintf(val, sizeof val, "%u:%02u", unsigned(v.rs_frames / 44100 / 60), unsigned(v.rs_frames / 44100 % 60));
                else if (v.rs_number)
                    std::snprintf(val, sizeof val, "RS-%03u", unsigned(v.rs_number % 1000));
                else
                    c.value = "-";
                if (val[0]) c.value = val;
                if (v.rs_state == 2) c.chip = "REC";
                if (v.rs_dropped && v.rs_state) c.chip = "GAPS";
                std::snprintf(tag, sizeof tag, "T%d", int(v.rs_track) + 1);
                break;
            }
            default: break;
            }
            if (!tag[0]) c.tag = "RESAMPLE";
            else c.tag = tag;
            c.held = true;
            break;
        }
        case KnobPage::SampleEdit: {
            if (rack_track(selected_)) {   // a RACK (55): the pad last struck, Q1 TUNE .. Q8 FINE (see knob_turn)
                static const char* const kNm[8] = {"TUNE", "LEVEL", "PAN", "DECAY", "CHOKE", "PLAY", "START", "FINE"};
                const int pad = rack_pad_ & 15;
                const bool has = (v.rack_have >> pad) & 1u;
                const int8_t tune = int8_t(rack_pad_field(pad, 0)), fine = int8_t(rack_pad_field(pad, 1));
                const int8_t level = int8_t(rack_pad_field(pad, 2)), pan = int8_t(rack_pad_field(pad, 3));
                const int decay = rack_pad_field(pad, 4), flags = rack_pad_field(pad, 5), start = rack_pad_field(pad, 6);
                c.name = kNm[k];
                switch (k) {
                case 0: c.val = float(tune + 24) / 48.f; c.bar = OledBar::Bipolar; std::snprintf(val, sizeof val, "%+d st", tune); break;
                case 1: c.val = float(level + 24) / 36.f; std::snprintf(val, sizeof val, "%+d dB", level); break;
                case 2:
                    c.val = float(pan + 63) / 126.f;
                    c.bar = OledBar::Bipolar;
                    if (pan == 0) std::snprintf(val, sizeof val, "CENTRE");
                    else std::snprintf(val, sizeof val, "%c %d", pan < 0 ? 'L' : 'R', pan < 0 ? -pan : pan);
                    break;
                case 3:
                    c.val = float(decay) / 127.f;
                    if (decay == 0) std::snprintf(val, sizeof val, "FULL");
                    else {
                        const float ms = 10.f * std::exp2(8.f * float(decay) / 127.f);
                        if (ms < 1000.f) std::snprintf(val, sizeof val, "%d ms", int(ms + 0.5f));
                        else std::snprintf(val, sizeof val, "%.1f s", double(ms) * 0.001);
                    }
                    break;
                case 4: c = choice(kNm[k], rack_choke_name(flags & kPadChokeMask), kPadChokeGroups + 1, flags & kPadChokeMask, rack_choke_name); break;
                case 5: {
                    const int pl = (flags & kPadReverse) ? 2 : (flags & kPadGate) ? 1 : 0;
                    c = choice(kNm[k], rack_play_name(pl), 3, pl, rack_play_name);
                    break;
                }
                case 6: c.val = float(start) / 127.f; std::snprintf(val, sizeof val, "%d%%", start * 100 / 127); break;
                default: c.val = float(fine + 50) / 100.f; c.bar = OledBar::Bipolar; std::snprintf(val, sizeof val, "%+d ct", fine); break;
                }
                if (k != 4 && k != 5) c.value = val;
                c.greyed = !has;
                if (!has) c.chip = "NO SAMPLE";
                if (k == 7) std::snprintf(tag, sizeof tag, "PUSH: SPLIT PAD %d", pad + 1);
                else std::snprintf(tag, sizeof tag, "RACK PAD %d", pad + 1);
                c.tag = tag;
                c.held = true;
                break;
            }
            // SHIFT + EDIT (latched; 32 §4): Q1 EDIT, Q2 AMOUNT (named for what it sets), Q3 CHOP BY
            // (only for CHOP), Q4 the last answer, Q8 how it runs. The jog push applies.
            const SampleEditOp op = SampleEditOp(v.ed_op < kSampleEditOps ? v.ed_op : 0);
            const ChopMode chop = ChopMode(v.ed_chop < kChopModes ? v.ed_chop : 0);
            switch (k) {
            case 0: c = choice("EDIT", ed_op_name(v.ed_op), kSampleEditOps, v.ed_op, ed_op_name); break;
            case 1: {
                const int steps = sample_edit_amount_steps(op, chop);
                const char* nm = op == SampleEditOp::Normalise ? "LEVEL"
                               : (op == SampleEditOp::FadeIn || op == SampleEditOp::FadeOut) ? "FADE"
                               : op != SampleEditOp::Chop ? "AMOUNT"
                               : chop == ChopMode::Transient ? "SENSE"
                               : chop == ChopMode::Threshold ? "BELOW PEAK"
                               : chop == ChopMode::Beats ? "NOTE" : "SLICES";
                sample_edit_amount_text(op, chop, v.ed_amount, val, sizeof val);
                c.name = nm;
                c.value = val;
                if (steps == 0) {
                    c.greyed = true;
                } else {
                    c = choice(nm, val, steps, v.ed_amount);
                }
                break;
            }
            case 2:
                c = choice("CHOP BY", ed_chop_name(v.ed_chop), kChopModes, v.ed_chop, ed_chop_name);
                c.greyed = op != SampleEditOp::Chop;
                break;
            case 3:
                c.name = "RESULT";
                c.bar = OledBar::None;
                c.value = v.ed_text[0] ? v.ed_text : "-";
                if (v.sample_busy) c.chip = "WORKING";
                break;
            case 7:
                c.name = "APPLY";
                c.bar = OledBar::None;
                c.value = "PUSH JOG";
                break;
            default: break;
            }
            c.tag = "SAMPLE EDIT";
            c.held = true;
            break;
        }
        case KnobPage::Record: {
            // SHIFT + REC (latched): Q1 quantize, Q2 count-in, Q3 REC replaces or adds, Q4 record to, Q5 length,
            // Q6 motion res (LV34), Q7 swing grid and Q8 the track's swing share (SQ11).
            switch (k) {
            case 0: { const int q = v.rec_quantize > 2 ? 2 : v.rec_quantize;
                      c = choice("QUANTIZE", rec_q_name(q), 3, q, rec_q_name); break; }
            case 1: c = choice("COUNT-IN", count_in_name(count_in_), 3, count_in_, count_in_name); break;
            case 2: c = choice("NEXT REC", rec_mode_name(rec_overdub_), 2, rec_overdub_, rec_mode_name); break;
            case 3: {   // Record To: 0 follows the selected track, else track + 1
                const int n = v.track_count ? v.track_count : kBankTracks;
                if (v.rec_to) std::snprintf(val, sizeof val, "TRACK %d", int(v.rec_to));
                else std::snprintf(val, sizeof val, "FOLLOW");
                c.name = "RECORD TO";
                c.value = val;
                c.val = c.base = v.rec_to ? float(v.rec_to) / float(n) : 0.f;
                break;
            }
            case 4: c = choice("LENGTH", rec_length_name(v.rec_length), kRecLengths, rec_length_index(v.rec_length),
                               rec_len_name); break;
            case 5: {   // LV34: how finely MASTER and macro moves are recorded
                const int r = v.motion_res < kMotionRes ? v.motion_res : 0;
                c = choice("MOTION RES", motion_res_name(r), kMotionRes, r, motion_res_name);
                break;
            }
            case 6: {   // SQ11: the playing pattern's swing grid (SQ11's Q6 is LV34's MOTION RES)
                const int g = v.swing_grid == kSwingGrid8 ? 1 : 0;
                c = choice("SWING GRID", swing_grid_name(g), kSwingGrids, g, swing_grid_name);
                c.tag = "PATTERN";
                break;
            }
            case 7: {   // SQ11: the selected track's share of the playing pattern's swing
                const int a = v.track_swing[selected_] > 100 ? 100 : v.track_swing[selected_];
                std::snprintf(val, sizeof val, "%d%%", a);
                c.name = "SWING";
                c.value = val;
                c.val = float(a) / 100.f;
                c.bar = OledBar::Unipolar;
                break;
            }
            default: break;
            }
            c.tag = "REC";
            c.held = true;
            break;
        }
        case KnobPage::Click: {
            // SHIFT + TAP TEMPO (latched): Q1 level, Q2 sound, Q3 count-in, Q4 click, Q5 tempo,
            // Q6 MIDI clock (the STRATA port, engine/midiclock.cpp), Q7 CLICK OUT (LV26), Q8 TEMPO
            // GLIDE (LV29: a queued project's tempo glides in over its bars; GLIDE while it does).
            switch (k) {
            case 0:
                c.name = "CLICK LEVEL";
                db_text(val, sizeof val, v.click_level);
                c.value = val;
                c.val = v.click_level;
                break;
            case 1: { const int hi = v.click_sound ? 0 : 1;
                      c = choice("SOUND", low_high(hi), 2, hi, low_high); break; }
            case 2: c = choice("COUNT-IN", count_in_name(count_in_), 3, count_in_, count_in_name); break;
            case 3: c = choice("CLICK", off_on(metronome_), 2, metronome_, off_on); break;
            case 4:
                c.name = "TEMPO";
                bpm_text(val, sizeof val, v.bpm);
                c.value = val;
                c.val = (v.bpm - 30.f) / 270.f;
                if (sv_ok) c.saved = bpm01(v.saved_bpm);
                if (rx_live && v.restore_kind == 4) c.chip = "SAVED";
                break;
            case 5: {
                const int m = v.clock_mode < kClockModes ? v.clock_mode : 0;
                c = choice("MIDI CLOCK", clock_mode_name(m), kClockModes, m, clock_mode_name);
                if ((m & kClockFollow) && v.clock_in) c.chip = "IN";
                break;
            }
            case 6: {   // the device without outputs 3/4 (the desktop) plays it as MAIN: says so
                const int m = v.click_out < kClickOuts ? v.click_out : 0;
                c = choice("CLICK OUT", click_out_name(m), kClickOuts, m, click_out_name);
                if (v.click_out_main && m != kClickOutMain) c.chip = "MAIN";
                break;
            }
            case 7: {
                const int m = v.tempo_glide < kTempoGlides ? v.tempo_glide : 0;
                c = choice("TEMPO GLIDE", tempo_glide_name(m), kTempoGlides, m, tempo_glide_name);
                if (v.tempo_gliding) c.chip = "GLIDE";
                break;
            }
            default: break;
            }
            c.tag = "CLICK";
            c.held = true;
            break;
        }
        case KnobPage::Tempo: {
            if (k == 0) {
                c.name = "TEMPO";
                bpm_text(val, sizeof val, v.bpm);
                c.value = val;
                c.val = (v.bpm - 30.f) / 270.f;
                c.tag = "TAP TEMPO";
                c.held = true;
                if (sv_ok) c.saved = bpm01(v.saved_bpm);
                if (rx_live && v.restore_kind == 4) c.chip = "SAVED";
            } else if (k == 1) {   // TEMPO RAMP (LV24, 41 §7): the target, the bars; the jog push starts it
                const float to = ramp_to_ >= 30.f ? ramp_to_ : v.bpm;
                bpm_text(val, sizeof val, to);
                c.name = "RAMP TO";
                c.value = val;
                c.val = (to - 30.f) / 270.f;
                c.tag = "TAP TEMPO";
                c.held = true;
                if (v.tramp_bars_left_x10 > 0) { c.chip = "RUNNING"; }
            } else if (k == 2) {
                std::snprintf(val, sizeof val, "%d BAR%s", ramp_bars_, ramp_bars_ == 1 ? "" : "S");
                c.name = "OVER";
                c.value = val;
                c.val = float(ramp_bars_) / 64.f;
                c.tag = "TAP TEMPO";
                c.held = true;
                c.foot = v.tramp_bars_left_x10 > 0 ? "PUSH: STOP" : "PUSH: START";
            } else if (k == 3) {   // VARISPEED (SQ9): tempo and pitch together, tenths of a semitone
                std::snprintf(val, sizeof val, "%+.1f ST", double(v.vari_tenths) / 10.0);
                c.name = "VARISPEED";
                c.value = val;
                c.bar = OledBar::Bipolar;
                c.val = 0.5f + float(v.vari_tenths) / 240.f;
                c.tag = "TAP TEMPO";
                c.held = true;
                c.foot = "SHIFT + TOUCH: 0";
            } else if (k == 4) {   // METER (SQ13): the beats of a bar, shown as the whole signature
                meter_name(view_meter_num(v), view_meter_den(v), val);
                c.name = "METER";
                c.value = val;
                c.val = float(view_meter_num(v) - 1) / float(kMeterNumMax - 1);
                c.tag = "TAP TEMPO";
                c.held = true;
                c.foot = "SHIFT + TOUCH: 4/4";
            } else if (k == 5) {   // the note that is a beat
                std::snprintf(val, sizeof val, "1/%d", int(kMeterDen[view_meter_den(v)]));
                c.name = "BEAT";
                c.value = val;
                c.val = float(view_meter_den(v)) / float(kMeterDens - 1);
                c.tag = "TAP TEMPO";
                c.held = true;
                c.foot = "SHIFT + TOUCH: 4/4";
            }
            break;
        }
        case KnobPage::Trig: {
            // The held step's own fields (the first held step speaks for all of them). Names and
            // texts: the screen's (ui/app/knobs.hpp step_field).
            const StepField f = kTrigPage[trig_page_ & 1][k];
            if (f == StepField::Count) break;
            int s0 = first_bit(held_steps_);
            const bool sel = held_steps_track_ == selected_ && (v.detail_flags & kDetailTrig);
            auto param_card = [&](const char* name, int id) {   // engine-formatted TRIG bank values
                c.name = name;
                c.value = v.params[id].text;
                c.val = v.params[id].value;
            };
            switch (f) {
            case StepField::Note: param_card("NOTE", 24); break;
            case StepField::Velocity: param_card("VELOCITY", 25); break;
            case StepField::Length: {
                param_card("LENGTH", 26);
                int i = int(c.val * 16.f);
                c.bar = OledBar::Choice; c.choices = 16; c.index = i > 15 ? 15 : i;
                break;
            }
            case StepField::Prob: param_card("PROB", 27); break;
            case StepField::Slide: case StepField::Accent: {
                const int id = f == StepField::Slide ? 28 : 29;
                const int on = v.params[id].value >= 0.5f;
                c = choice(f == StepField::Slide ? "SLIDE" : "ACCENT", off_on(on), 2, on, off_on);
                break;
            }
            case StepField::Micro: {
                const int m = sel ? v.step_micro64[s0] : 0;
                if (m) std::snprintf(val, sizeof val, "%+d/24", m);
                else std::snprintf(val, sizeof val, "0");
                c.name = "MICRO";
                c.value = val;
                c.val = 0.5f + float(m) / 46.f;
                c.bar = OledBar::Bipolar;
                break;
            }
            case StepField::Cond: {
                const int cd = sel ? v.step_cond64[s0] : 0;
                c = choice("COND", cd ? trig_cond_name(cd) : "NONE", kTrigConds, cd);
                break;
            }
            case StepField::RetrigRate: {
                const int r = sel ? v.step_retrig_rate64[s0] : 0;
                c = choice("RTRG RATE", retrig_rate_name(r), kRetrigRates, r, retrig_rate_name);
                break;
            }
            case StepField::RetrigCount: {
                const int r = sel ? v.step_retrig64[s0] : 0;
                if (r < 2) std::snprintf(val, sizeof val, "OFF");
                else std::snprintf(val, sizeof val, "%d", r);
                c.name = "RTRG HITS";
                c.value = val;
                c.val = float(r) / 16.f;
                break;
            }
            case StepField::RetrigRamp: {
                const int r = sel ? v.step_retrig_ramp64[s0] : 0;
                c = choice("RTRG RAMP", retrig_ramp_name(r), 3, r, retrig_ramp_name);
                break;
            }
            case StepField::LockRnd: {   // SQ5: how far each lock of the step is drawn from its value
                const int n = sel ? (v.step_flags64[s0] >> kStepRndShift) : 0;
                if (n) std::snprintf(val, sizeof val, "%d%%", n * 100 / kStepRndMax);
                else std::snprintf(val, sizeof val, "OFF");
                c.name = "LOCK RND";
                c.value = val;
                c.val = float(n) / float(kStepRndMax);
                break;
            }
            case StepField::LockGlide: {   // SQ5: the step's locks glide in across the step
                const int on = sel && (v.step_flags64[s0] & kStepGlideBit) ? 1 : 0;
                c = choice("LOCK GLIDE", off_on(on), 2, on, off_on);
                break;
            }
            default: break;
            }
            std::snprintf(tag, sizeof tag, "STEP %d%s", s0 + 1, (held_steps_ & (held_steps_ - 1)) ? "+" : "");
            c.held = true;
            break;
        }
        case KnobPage::Arp: {
            switch (kArpPage[k]) {
            case ArpField::Mode: c = choice("MODE", arp_mode_name(v.arp_mode), kArpModes, v.arp_mode, arp_mode_name); break;
            case ArpField::Rate: c = choice("RATE", arp_rate_name(v.arp_rate), kArpRates, v.arp_rate, arp_rate_name); break;
            case ArpField::Octaves: {
                const int n = v.arp_octaves < 1 ? 1 : v.arp_octaves > 4 ? 4 : v.arp_octaves;
                c = choice("OCTAVES", octave_name(n), 4, n - 1, octaves_name);
                break;
            }
            case ArpField::Gate:
                c.name = "GATE";
                std::snprintf(val, sizeof val, "%d%%", v.arp_gate);
                c.value = val;
                c.val = float(v.arp_gate) / 100.f;
                break;
            case ArpField::Latch: c = choice("LATCH", off_on(v.arp_latch), 2, v.arp_latch ? 1 : 0, off_on); break;
            default: break;
            }
            c.tag = v.arp_on ? "ARP ON" : "ARP OFF";
            c.held = true;
            break;
        }
        }
        if (tag[0]) c.tag = tag;
        c.touched = touched;
        draw_card(o, c);
    }
}

// MENU, projects page (menu.cpp): the eight list rows around the cursor, one per OLED; the cursor
// row inverted. Pages not in the MVP: their name and why, on Q1 and Q2.
void StepMap::render_menu_oled(int k, SurfaceOut& out, uint64_t now) {
    static constexpr const char* kPageName[4] = {"PROJECT", "", "SETTINGS", "AKAI MPC"};
    const EngineView& v = view_;
    Oled o(out, k);
    OledCard c;
    c.bar = OledBar::None;
    char line[24], tagb[24], foot[24];
    if (stage_history_ && menu_page_ == 0) {
        const auto& list = v.project_stage;
        const int row = earlier_cursor_ / 5 * 5 + k - 1;
        if (k == 0) {
            c.name = "STAGE EDITS";
            std::snprintf(tagb, sizeof tagb, "%u COPIES", unsigned(list.count));
            c.value = tagb;
            c.foot = "JOG TO SELECT";
        } else if (k <= 5 && row < list.count) {
            const auto& item = list.entry[row];
            const time_t stamp = time_t(item.modified);
            tm local{};
            if (!stamp || !localtime_r(&stamp, &local) || !std::strftime(line, sizeof line, "%d %b %H:%M", &local))
                std::snprintf(line, sizeof line, "UNKNOWN DATE");
            c.name = item.name;
            c.value = line;
            c.held = row == earlier_cursor_;
            if (c.held) {
                const bool armed = now - proj_armed_t_ < kArmS && earlier_armed_gen_ == list.generation;
                c.foot = v.proj_queued ? "CANCEL LOAD FIRST" : v.project_busy ? "BUSY" :
                    armed && proj_armed_ == kArmStageDiscard + row ? "DELETE + PUSH AGAIN" :
                    armed && proj_armed_ == kArmStageOpen + row ? "PUSH AGAIN" : "PUSH: RESTORE";
            }
        } else if (k == 6) {
            c.name = "DISCARD";
            c.foot = "DELETE + JOG PUSH";
        } else if (k == 7) {
            c.name = "BACK";
            c.foot = "PAD 1: PROJECTS";
        }
        draw_card(o, c);
        return;
    }
    if (earlier_name_[0] && menu_page_ == 0) {
        const auto& list = v.project_earlier;
        const bool ready = menu_earlier_ready();
        if (k == 0) {
            c.name = "EARLIER SAVES";
            c.value = earlier_name_;
            c.foot = !ready ? "CHECKING SAVES" : list.count ? "JOG TO SELECT" : "NO EARLIER SAVES";
        } else if (ready && k <= list.count && k <= kProjectEarlierMax) {
            const time_t stamp = time_t(list.entry[k - 1].modified);
            tm local{};
            if (!stamp || !localtime_r(&stamp, &local) || !std::strftime(line, sizeof line, "%d %b %H:%M:%S", &local))
                std::snprintf(line, sizeof line, "UNKNOWN DATE");
            std::snprintf(tagb, sizeof tagb, "SAVE %d", k);
            c.name = tagb;
            c.value = line;
            c.held = k - 1 == earlier_cursor_;
            if (c.held) {
                const bool armed = proj_armed_ == kArmEarlier + earlier_cursor_ &&
                                   now - proj_armed_t_ < kArmS && earlier_armed_gen_ == list.generation;
                c.foot = v.proj_queued ? "CANCEL LOAD FIRST" : v.project_busy ? "BUSY" :
                         armed ? "PUSH AGAIN" : "PUSH: OPEN UNSAVED";
            }
        } else if (k == 7) {
            c.name = "BACK";
            c.foot = v.version >= 75 ? "SHIFT + PUSH: STAGE" : "PAD 1: PROJECTS";
        }
        draw_card(o, c);
        return;
    }
    if (new_held_) {   // WM12: NEW held: OLED n names template n (row 2 pad n), the last says what a tap does
        if (k < v.tmpl_count && k < kTemplatesMax) {
            std::snprintf(tagb, sizeof tagb, "PAD %d", 9 + k);
            c.name = "TEMPLATE";
            c.value = v.tmpl_name[k];
            c.tag = tagb;
            c.foot = proj_armed_ == 6 + k && now - proj_armed_t_ < kArmS ? "PRESS AGAIN" : "row 2: new from it";
            draw_card(o, c);
        } else if (k == 7) {
            c.name = "NEW";
            c.value = "EMPTY";
            c.tag = "MENU";
            c.foot = "tap NEW: empty";
            draw_card(o, c);
        } else {
            o.clear();
        }
        return;
    }
    if (menu_page_ == 3 && mpc_ok_) {   // AKAI MPC (menu.cpp menu_mpc): push twice to switch
        const bool armed = proj_armed_ == 4 && now - proj_armed_t_ < kArmS;
        if (k == 0) {
            c.name = kPageName[3];
            c.value = armed ? "PUSH AGAIN" : "SWITCH";
            c.tag = "MENU";
            draw_card(o, c);
        } else {
            o.clear();
            if (k == 1) {
                o.text(fonts::small, oled_layout::kX, 6, "stops KERN, runs MPC");
                o.text(fonts::small, oled_layout::kX, 18, armed ? "push: go now" : "push twice to go");
            } else if (k == 2) {
                o.text(fonts::small, oled_layout::kX, 6, "edits are autosaved");
                o.text(fonts::small, oled_layout::kX, 18, "card back in: KERN");
            }
        }
        return;
    }
    if (menu_page_ == 4) {   // SET LIST (menu.cpp, LV23)
        render_set_oled(k, out, now);
        return;
    }
    if (menu_page_ == mpads::kPageFind) {   // FIND (find.cpp, WM6)
        render_find_oled(k, out, now);
        return;
    }
    if (menu_page_ != 0) {
        static constexpr const char* kNote[4][3] = {
            {"", "", ""},
            {"STEP", "the only one", "in the MVP"},
            {"SETTINGS", "not in the MVP", "boot.cfg on card"},
            {"AKAI MPC", "needs the KERN", "starter: ADR-0007"},
        };
        if (k == 0) {
            c.name = kPageName[menu_page_ & 3];
            c.value = kNote[menu_page_ & 3][0];
            c.tag = "MENU";
            c.foot = "(greyed)";
            draw_card(o, c);
        } else {
            o.clear();
            if (k == 1) {
                o.text(fonts::small, oled_layout::kX, 6, kNote[menu_page_ & 3][1]);
                o.text(fonts::small, oled_layout::kX, 18, kNote[menu_page_ & 3][2]);
            }
        }
        return;
    }
    if (v.proj_count == 0) {
        if (k == 0) {
            c.name = "PROJECTS";
            c.value = "NONE YET";
            c.tag = "MENU";
            c.foot = v.version >= 75 && v.project_stage.count ? "SHIFT + PUSH: STAGE" : "SHIFT+SAVE: save";
            draw_card(o, c);
        } else {
            o.clear();
        }
        return;
    }
    const int first = (proj_cursor_ / 8) * 8;
    const int i = first + k;
    if (i >= v.proj_count) { o.clear(); return; }
    const ProjectEntry& e = v.proj[i];
    const bool cur = i == proj_cursor_;
    std::snprintf(tagb, sizeof tagb, "%d/%d", i + 1, int(v.proj_total));
    c.name = e.name;
    c.tag = tagb;
    if (i == v.proj_current) c.chip = v.project_dirty ? "OPEN*" : "OPEN";
    if (cur && proj_armed_ == 1) {
        c.value = "LOAD?";
        c.foot = "unsaved! push again";
    } else {
        std::snprintf(line, sizeof line, "%.0f BPM", double(e.bpm));
        c.value = line;
        std::snprintf(foot, sizeof foot, "%d TRACKS", int(e.track_count));
        c.foot = (e.flags & kProjBroken) ? "from .bak" : foot;
    }
    c.inverse = cur;
    draw_card(o, c);
}

// MENU's SET LIST page (menu.cpp, LV23): one entry a display, the cursor inverted; NOW / NEXT in the
// chip; the state of the next entry (READY, READING, FAILED), the waiting bar or MISSING as the
// value; the cursor's card says what NEXT opens.
void StepMap::render_set_oled(int k, SurfaceOut& out, uint64_t now) {
    (void)now;
    const EngineView& v = view_;
    Oled o(out, k);
    OledCard c;
    c.bar = OledBar::None;
    if (v.setlist_count == 0) {
        if (k == 0) {
            c.name = "SET LIST";
            c.value = "EMPTY";
            c.tag = "MENU";
            c.foot = "COPY+project: add";
            draw_card(o, c);
        } else {
            o.clear();
            if (k == 1) {
                o.text(fonts::small, oled_layout::kX, 6, "PROJECT page:");
                o.text(fonts::small, oled_layout::kX, 18, "COPY + pad adds it");
            } else if (k == 2) {
                o.text(fonts::small, oled_layout::kX, 6, "or setlist.txt");
                o.text(fonts::small, oled_layout::kX, 18, "in KERN-DATA");
            }
        }
        return;
    }
    if (set_cursor_ >= v.setlist_count) set_cursor_ = v.setlist_count - 1;
    const int first = (set_cursor_ / 8) * 8;
    const int i = first + k;
    if (i >= v.setlist_count || i >= kSetListMax) {
        o.clear();
        return;
    }
    char tagb[32], line[24], foot[40];
    std::snprintf(tagb, sizeof tagb, "#%d/%d", i + 1, int(v.setlist_count));
    c.name = v.setlist_name[i];
    c.tag = tagb;
    if (i == v.setlist_pos) c.chip = "NOW";
    else if (i == v.setlist_next) c.chip = "NEXT";
    const bool missing = (v.setlist_missing >> i) & 1u;
    line[0] = 0;
    if (missing) {
        c.value = "MISSING";
    } else if (v.proj_queued && v.proj_queued_setlist &&
               std::strncmp(v.setlist_name[i], v.proj_queued_name, kProjectNameLen) == 0) {
        if (!launch_feedback(v, line, sizeof line))
            std::snprintf(line, sizeof line, "AT BAR %u", unsigned(v.proj_queued_bar + 1));
        c.value = line;
    } else if (i == v.setlist_next && v.setlist_preload != 0) {
        static constexpr const char* kState[4] = {"", "READING", "READY", "FAILED"};
        c.value = kState[v.setlist_preload & 3];
    } else {
        for (int p = 0; p < v.proj_count && p < kProjectListMax; ++p)
            if (std::strncmp(v.proj[p].name, v.setlist_name[i], kProjectNameLen) == 0)
                std::snprintf(line, sizeof line, "%.0f BPM", double(v.proj[p].bpm));
        c.value = line;
    }
    if (i == set_cursor_) {
        if (v.version >= 74) {
            const int ending = setlist_ending_choice(v.setlist_end[i], v.setlist_end_bars[i]);
            std::snprintf(foot, sizeof foot, "Q1: %s", kSetEndingLabels[ending]);
        } else if (v.setlist_next < v.setlist_count)
            std::snprintf(foot, sizeof foot, "NEXT: %.23s", v.setlist_name[v.setlist_next]);
        else std::snprintf(foot, sizeof foot, "END OF THE SET");
        c.foot = foot;
    } else if (missing) {
        c.foot = "not in Projects";
    }
    c.inverse = i == set_cursor_;
    draw_card(o, c);
}

}  // namespace kern::step
