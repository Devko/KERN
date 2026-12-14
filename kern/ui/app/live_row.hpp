// KERN UI: the live-state row on PERFORM (UI12, live review LP10) and the words for a waiting STOP
// ALL in NOW / NEXT (LP19). Pure: host-tested in test_ui_live_row; live_row.cpp draws the row,
// perform.cpp places it between the lanes and the bottom row.
//
// One row of eight ruled cells says, at a glance, every performance-only state that changes the
// sound without being in the pattern: the perf FX heard (and where a glide goes), the kill EQ, the
// master looper, ENERGY, TRANSPOSE, the macro last touched, the clock and JAM REC. A cell at rest
// is quiet (faint legend, faint value); an engaged one is reversed (ink block); a glide or an armed
// loop waits, so it is amber (a frame and amber type, never a fill); a recording loop or jam carries
// the red lamp. Names and words are those of MASTER's view (perform_bank.hpp), so the row reads like
// the page a tap on it opens.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "ipc/commands.hpp"
#include "ipc/views.hpp"
#include "ui/app/perform_bank.hpp"
#include "ui/kit/gfx.hpp"

namespace kern::ui {

class Widget;
// The row (live_row.cpp): a child of PERFORM.
Widget* make_live_row(Widget& parent);

// The words of a live decision (LP19, live_row.cpp), set by their cap top at `size`; a text wider than
// `w` shrinks, but never below `min_cap` px of cap height (type.live_min, type.live_min_text): past
// that it is condensed sideways (the cap height is what reads at 70 cm) down to type.live_squeeze,
// then cut at `w`. halign: NVG_ALIGN_LEFT or NVG_ALIGN_RIGHT (x is then the right edge). Returns the
// width drawn.
float live_text(Gfx& g, float x, float y, float w, Font f, float size, float min_cap, int halign, NVGcolor c, const char* s);
// The size live_text sets `s` at in `w` (before any sideways squeeze).
float live_size(Gfx& g, float w, Font f, float size, float min_cap, const char* s);

enum class LiveId : uint8_t { Fx, Kill, Loop, Energy, Transpose, Macro, Clock, Jam, Count };
inline constexpr int kLiveCells = int(LiveId::Count);

// How a cell is lit. Rest: quiet. Info: a fact in ink, not engaged (CLOCK OUT, SAVING). On:
// engaged, reversed. Pending: waits (a glide under way, a loop armed), amber. Rec: recording (the
// looper's take, JAM REC), the red lamp.
enum class LiveTone : uint8_t { Rest, Info, On, Pending, Rec };

// The looper's lamp in the cell (MASTER's grammar): none, amber hollow (armed), red (recording),
// ink square (playing).
enum class LiveLamp : uint8_t { None, Armed, Recording, Playing };

struct LiveCell {
    LiveTone tone = LiveTone::Rest;
    LiveLamp lamp = LiveLamp::None;
    char legend[16] = {};   // "PERF FX", "MACRO 4"
    char aside[40] = {};    // right of the legend: "→ GATE 100%", "PLAYING · BAR 2/4", "BASS CUTOFF +1"
    char value[24] = {};    // the reading, large: "ECHO RISER", "+24", "4 BARS"
    char num[12] = {};      // after the value, smaller: the FX amount "63%"
    uint8_t kills = 0;      // KILL: bit 0 LOW, 1 MID, 2 HIGH (drawn as three switches)
    bool alert = false;     // JAM REC lost frames: the aside in red
    float run = -1.f;       // 0..1 a run along the cell's foot (amount, position); < 0 none
    bool bipolar = false;   // the run from the centre (ENERGY, TRANSPOSE)
    bool tap_master = false;   // a tap opens MASTER (the pads and the knobs that change it)
};

// The cells' widths in grid modules (layout.grid.module): eleven across PERFORM's 880 px.
inline int live_cell_modules(LiveId id) {
    switch (id) {
    case LiveId::Fx: case LiveId::Loop: case LiveId::Macro: return 2;
    default: return 1;
    }
}

// The macro last touched (SurfaceView.perform_macro), clamped.
inline int live_macro(const SurfaceView& sv) { return std::clamp<int>(sv.perform_macro, 0, kMacros - 1); }
// A macro off its rest (0 %) with something to drive.
inline bool macro_up(const EngineView& ev, int k) { return macro_targets(ev, k) > 0 && macro_pos01(ev, k) > 0.005f; }

inline LiveCell live_cell(const EngineView& ev, const SurfaceView& sv, LiveId id) {
    LiveCell c;
    switch (id) {
    case LiveId::Fx: {
        std::snprintf(c.legend, sizeof c.legend, "PERF FX");
        c.tap_master = true;
        const PerfNow p = perf_now(ev);
        const bool tape = perf_mixer_view(ev) && ev.tape_stopping;
        if (p.on) {
            std::snprintf(c.value, sizeof c.value, "%s", perf_name(p.fx));
            std::snprintf(c.num, sizeof c.num, "%d%%", (p.amount * 100 + kPerfAmountMax / 2) / kPerfAmountMax);
            c.run = float(p.amount) / float(kPerfAmountMax);
            c.tone = LiveTone::On;
        } else if (tape) {
            std::snprintf(c.value, sizeof c.value, "TAPE STOP");
            c.tone = LiveTone::On;
        } else {
            std::snprintf(c.value, sizeof c.value, "DRY");
        }
        if (p.gliding) {   // a ride under way: amber, the target in the aside
            c.tone = LiveTone::Pending;
            if (p.target_fx && p.target_amount > 0)
                std::snprintf(c.aside, sizeof c.aside, "\xE2\x86\x92 %s %d%%", perf_short(p.target_fx),
                              (p.target_amount * 100 + kPerfAmountMax / 2) / kPerfAmountMax);
            else std::snprintf(c.aside, sizeof c.aside, "\xE2\x86\x92 DRY");
        }
        break;
    }
    case LiveId::Kill: {
        std::snprintf(c.legend, sizeof c.legend, "KILL");
        c.tap_master = true;
        for (int b = 0; b < 3; ++b)
            if (killed(ev, b)) c.kills = uint8_t(c.kills | 1u << b);
        if (c.kills) {
            c.tone = LiveTone::On;
            int n = 0;
            for (int b = 0; b < 3; ++b)
                if (c.kills >> b & 1u) {
                    const std::size_t len = std::strlen(c.value);
                    std::snprintf(c.value + len, sizeof c.value - len, "%s%s", n++ ? " " : "", kill_band_name(b));
                }
        } else {
            std::snprintf(c.value, sizeof c.value, "\xE2\x80\x94");
        }
        break;
    }
    case LiveId::Loop: {
        std::snprintf(c.legend, sizeof c.legend, "LOOPER");
        c.tap_master = true;
        const int bars = perf_mixer_view(ev) ? int(ev.looper_bars) : 0;
        if (bars) std::snprintf(c.value, sizeof c.value, "%d BAR%s", bars, bars == 1 ? "" : "S");
        const float pos = std::clamp(ev.looper_pos, 0.f, 0.9999f);
        const int at = bars ? std::min(bars, int(pos * float(bars)) + 1) : 0;
        switch (loop_lamp(ev)) {
        case LoopLamp::Idle: std::snprintf(c.value, sizeof c.value, "OFF"); break;
        case LoopLamp::Armed:
            c.tone = LiveTone::Pending;
            c.lamp = LiveLamp::Armed;
            std::snprintf(c.aside, sizeof c.aside, "ARMED \xC2\xB7 AT THE BAR");
            break;
        case LoopLamp::Recording:
            c.tone = LiveTone::Rec;
            c.lamp = LiveLamp::Recording;
            if (bars && ev.version >= 21) {
                std::snprintf(c.aside, sizeof c.aside, "RECORDING \xC2\xB7 BAR %d/%d", at, bars);
                c.run = pos;
            } else {
                std::snprintf(c.aside, sizeof c.aside, "RECORDING");
            }
            break;
        case LoopLamp::Playing:
            c.tone = LiveTone::On;
            c.lamp = LiveLamp::Playing;
            if (bars) {
                std::snprintf(c.aside, sizeof c.aside, "PLAYING \xC2\xB7 BAR %d/%d", at, bars);
                c.run = pos;
            } else {
                std::snprintf(c.aside, sizeof c.aside, "PLAYING");
            }
            break;
        }
        if (!c.value[0]) std::snprintf(c.value, sizeof c.value, "LOOP");
        break;
    }
    case LiveId::Energy: {
        std::snprintf(c.legend, sizeof c.legend, "ENERGY");
        c.tap_master = true;
        const int e = energy_of(ev);
        signed_text(c.value, sizeof c.value, e);
        c.tone = e ? LiveTone::On : LiveTone::Rest;
        c.run = e ? energy01(e) : -1.f;
        c.bipolar = true;
        break;
    }
    case LiveId::Transpose: {
        std::snprintf(c.legend, sizeof c.legend, "TRANSPOSE");
        c.tap_master = true;
        const int s = transpose_of(ev);
        if (s) std::snprintf(c.value, sizeof c.value, "%+d ST", s);
        else std::snprintf(c.value, sizeof c.value, "0");
        c.tone = s ? LiveTone::On : LiveTone::Rest;
        c.run = s ? transpose01(s) : -1.f;
        c.bipolar = true;
        break;
    }
    case LiveId::Macro: {
        if (!perform_bank_view(ev)) {
            std::snprintf(c.legend, sizeof c.legend, "MACRO");
            std::snprintf(c.value, sizeof c.value, "\xE2\x80\x94");
            break;
        }
        const int k = ev.macro_learn >= 0 && ev.macro_learn < kMacros ? int(ev.macro_learn) : live_macro(sv);
        std::snprintf(c.legend, sizeof c.legend, "MACRO %d", k + 1);
        macro_value_text(ev, k, c.value, sizeof c.value);
        int others = 0;
        for (int i = 0; i < kMacros; ++i)
            if (i != k && macro_up(ev, i)) ++others;
        const int n = macro_targets(ev, k);
        if (macro_state(ev, k) == MacroState::Learning) {
            c.tone = LiveTone::On;
        } else if (n == 0) {
            std::snprintf(c.value, sizeof c.value, "EMPTY");
        } else {
            c.run = macro_pos01(ev, k);
            c.tone = macro_up(ev, k) ? LiveTone::On : LiveTone::Rest;
        }
        // The aside: how many other macros are up, else the first target (+N).
        char first[64] = {};
        for (int i = 0; i < kMacroTargets && !first[0]; ++i) macro_target_text(ev, k, i, first, sizeof first);
        if (others) std::snprintf(c.aside, sizeof c.aside, "+%d MORE UP", others);
        else if (first[0] && n > 1) std::snprintf(c.aside, sizeof c.aside, "%.24s +%d", first, n - 1);
        else if (first[0]) std::snprintf(c.aside, sizeof c.aside, "%.30s", first);
        if (others && c.tone == LiveTone::Rest) c.tone = LiveTone::Info;   // this one rests, others do not
        break;
    }
    case LiveId::Clock: {
        std::snprintf(c.legend, sizeof c.legend, "CLOCK");
        const int m = ev.version >= 20 && ev.clock_mode < kClockModes ? int(ev.clock_mode) : kClockInternal;
        const bool follow = (m & kClockFollow) != 0, send = (m & kClockSend) != 0;
        if (follow && ev.clock_in) {   // tempo and transport come from outside
            std::snprintf(c.value, sizeof c.value, "MIDI IN");
            c.tone = LiveTone::On;
        } else if (follow) {
            std::snprintf(c.value, sizeof c.value, "NO CLOCK");
            std::snprintf(c.aside, sizeof c.aside, "FOLLOW");
            c.tone = LiveTone::Info;
        } else if (send) {
            std::snprintf(c.value, sizeof c.value, "OUT");
            c.tone = LiveTone::Info;
        } else {
            std::snprintf(c.value, sizeof c.value, "INT");
        }
        if (follow && send) std::snprintf(c.aside, sizeof c.aside, "+ OUT");
        break;
    }
    case LiveId::Jam: {
        std::snprintf(c.legend, sizeof c.legend, "JAM REC");
        c.tap_master = true;
        if (ev.version < 19 || ev.jam_state == 0) {
            std::snprintf(c.value, sizeof c.value, "OFF");
            break;
        }
        const unsigned s = ev.jam_seconds;
        if (ev.jam_state == 1) {
            c.tone = LiveTone::Rec;
            c.lamp = LiveLamp::Recording;
            if (s >= 3600) std::snprintf(c.value, sizeof c.value, "%u:%02u:%02u", (s / 3600) % 100, s / 60 % 60, s % 60);
            else std::snprintf(c.value, sizeof c.value, "%u:%02u", s / 60, s % 60);
        } else {
            c.tone = LiveTone::Info;
            std::snprintf(c.value, sizeof c.value, "SAVING");
        }
        if (ev.jam_dropped) {
            std::snprintf(c.aside, sizeof c.aside, "GAPS");
            c.alert = true;
        } else {
            std::snprintf(c.aside, sizeof c.aside, "%03u", unsigned(ev.jam_number) % 1000);
        }
        break;
    }
    case LiveId::Count: break;
    }
    return c;
}

// Cells away from rest (lit: On, Pending or Rec): what RESET PERFORM (LV30) would bring back.
inline int live_count(const EngineView& ev, const SurfaceView& sv) {
    int n = 0;
    for (int i = 0; i < kLiveCells; ++i) {
        const LiveTone t = live_cell(ev, sv, LiveId(i)).tone;
        n += t == LiveTone::On || t == LiveTone::Pending || t == LiveTone::Rec;
    }
    return n;
}

// ---------------------------------------------------------------- live decisions in NOW / NEXT

// STOP ALL waits for the launch-quantize line (EngineView v9). NOW / NEXT says so in NEXT's place,
// with the countdown to the line (launch_steps), so it reads at stage distance like a queued pattern.
inline bool stop_all_waiting(const EngineView& ev) { return ev.version >= 9 && ev.stop_all_pending && ev.playing; }

// Where the line falls, as NEXT's legend says it: "AT BAR 73" on a bar line, else "AT 72.3".
// pos16: the playhead (sixteenths since the top); rem16: sixteenths to the line.
inline void line_at_text(double pos16, double rem16, char* out, std::size_t n, int bar16 = 16, int beat16 = 4) {
    if (!n) return;
    const double at = std::max(0.0, pos16 + std::max(0.0, rem16)) + 1e-6;
    const int bar = int(at / double(bar16)) + 1, beat = int(std::fmod(at, double(bar16)) / double(beat16)) + 1;
    if (beat == 1) std::snprintf(out, n, "AT BAR %d", bar);
    else std::snprintf(out, n, "AT %d.%d", bar, beat);
}

}  // namespace kern::ui
