// KERN UI: PERFORM's words and clocks for the live set flow (docs/concept/11-live-set-flow.md §4):
// the next project waiting for the launch line and UNDO's way back (D1), DELETE armed on a pattern
// or a track (D2), the crossfader waiting to pick up after a snap (D3). Pure: host-tested in
// test_ui_perform; perform.cpp draws them.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include "ipc/views.hpp"
#include "ui/app/setlist_logic.hpp"

namespace kern::ui {

inline bool editing_bank_text(const EngineView& ev, const SurfaceView& sv, char* out, size_t cap) {
    if (ev.selected_track >= ev.track_count || ev.selected_track / 8 == sv.track_bank) return false;
    std::snprintf(out, cap, "EDITING %02d %.12s / BANK %d / TAP TO REVEAL", ev.selected_track + 1,
                  ev.tracks[ev.selected_track].name, ev.selected_track / 8 + 1);
    return true;
}

// ---------------------------------------------------------------- D1: the next project

// A project load waits for the launch line (EngineView.proj_queued 1..3).
inline bool proj_waiting(const EngineView& ev) { return ev.version >= 13 && ev.proj_queued != 0; }
// UNDO now swaps the previous project back (nothing waits).
inline bool proj_undo_offered(const EngineView& ev) {
    return ev.version >= 13 && ev.proj_undo_back && !ev.proj_queued && ev.proj_back_name[0];
}

// A project's name as the panel prints it: caps; "UNTITLED" for none.
inline void proj_caps(const char* in, char* out, std::size_t n) {
    if (!n) return;
    if (!in || !in[0]) in = "untitled";
    std::size_t i = 0;
    for (; in[i] && i + 1 < n; ++i) out[i] = (in[i] >= 'a' && in[i] <= 'z') ? char(in[i] - 'a' + 'A') : in[i];
    out[i] = 0;
}

// Sixteenths until the project lands: the engine's own count once the file is read (states 2, 3),
// else from the bar it lands on and the playhead (pos16: sixteenths since the top, like
// EngineView.bar * 16). Never negative.
inline double proj_steps_left(const EngineView& ev, double pos16) {
    if (ev.proj_queued >= 2 && ev.proj_queued_steps > 0.f) return double(ev.proj_queued_steps);
    return std::max(0.0, double(ev.proj_queued_bar) * double(view_bar16(ev)) - pos16);
}

// NOW / NEXT's lines for a waiting project: the legend ("NEXT PROJECT · AT BAR 33", "BACK TO ·
// AT BAR 33" for UNDO's swap back, "· READING" while the card is read, "· NOW" while it fades in;
// "NEXT SONG 4/12 · AT BAR 33 · READY" when the set list queued it, LV23),
// the name in caps, and the data line under it (the tempo it brings; how to cancel the way back).
struct ProjNext {
    char legend[64] = {}, name[32] = {}, sub[48] = {};
};
inline bool proj_next_text(const EngineView& ev, ProjNext& out) {
    if (!proj_waiting(ev)) return false;
    const unsigned bar = unsigned(ev.proj_queued_bar) + 1;   // the screen counts bars from 1
    const char* what = ev.proj_queued_back ? "BACK TO" : "NEXT PROJECT";
    if (ev.proj_queued == 3) std::snprintf(out.legend, sizeof out.legend, "%s \xC2\xB7 NOW", what);
    else if (ev.proj_queued == 1)
        std::snprintf(out.legend, sizeof out.legend, "%s \xC2\xB7 AT BAR %u \xC2\xB7 READING", what, bar);
    else std::snprintf(out.legend, sizeof out.legend, "%s \xC2\xB7 AT BAR %u", what, bar);
    // LV23: a change the set list queued names the song's place in the set and the read-ahead
    // ("NEXT SONG 4/12 · AT BAR 44 · READY").
    set_next_legend(ev, out.legend, sizeof out.legend);
    char nm[kProjectNameLen + 1] = {};
    std::snprintf(nm, sizeof nm, "%.*s", int(kProjectNameLen), ev.proj_queued_name);
    proj_caps(nm, out.name, sizeof out.name);
    if (ev.proj_queued_back) std::snprintf(out.sub, sizeof out.sub, "UNDO AGAIN CANCELS");
    else if (ev.proj_queued_bpm > 0.f) std::snprintf(out.sub, sizeof out.sub, "%.1f BPM", double(ev.proj_queued_bpm));
    else out.sub[0] = 0;
    return true;
}

// After a load: "UNDO → BACK TO LIVE SET 12-12" while UNDO would bring the previous project back.
inline bool proj_undo_text(const EngineView& ev, char* out, std::size_t n) {
    if (!proj_undo_offered(ev)) return false;
    char nm[kProjectNameLen + 1] = {}, caps[32] = {};
    std::snprintf(nm, sizeof nm, "%.*s", int(kProjectNameLen), ev.proj_back_name);
    proj_caps(nm, caps, sizeof caps);
    std::snprintf(out, n, "UNDO \xE2\x86\x92 BACK TO %s", caps);
    return true;
}

// ---------------------------------------------------------------- D2: DELETE armed

// The control map keeps an arm for 3 s (personalities/step/step_map.hpp kArmS) or until DELETE is
// let go; the screen counts the same 3 s from the frame it first saw the arm (or a new target).
inline constexpr double kDelArmS = 3.0;

struct DelArmClock {
    uint8_t kind = 0, index = 255;   // SurfaceView.del_armed / del_armed_index as last seen
    double t0 = -100;
    // Call once per frame with the surface view.
    void observe(const SurfaceView& sv, double now) {
        const uint8_t k = sv.del_armed, i = k ? sv.del_armed_index : uint8_t(255);
        if (k != kind || i != index) t0 = now;
        kind = k;
        index = i;
    }
    bool pattern(int p) const { return kind == 1 && index == p; }
    bool track(int t) const { return kind == 2 && index == t; }
    // Fraction of the arm's time still left, 1 at the press, 0 when it runs out.
    float left(double now) const { return kind ? float(std::clamp(1.0 - (now - t0) / kDelArmS, 0.0, 1.0)) : 0.f; }
};

// The legend over the pattern table while DELETE is armed on pattern `slot` ("A1"): what the
// second press does, and on the playing pattern that it plays.
inline void del_pattern_text(const char* slot, const char* name, bool playing, char* l1, std::size_t n1, char* l2,
                             std::size_t n2) {
    std::snprintf(l1, n1, "PRESS %s AGAIN TO CLEAR", slot);
    if (playing) std::snprintf(l2, n2, "%s %s IS PLAYING", slot, name);
    else std::snprintf(l2, n2, "LET GO OF DELETE TO KEEP IT");
}

// ---------------------------------------------------------------- D3: crossfader pickup

// After a scene snap the physical fader (EngineView.fader_pos) does nothing until it reaches or
// crosses the morph (crossfader). The screen shows where the fader is, where it must go and the way.
struct Pickup {
    bool active = false;
    float fader = -1;   // the physical fader 0..1, < 0 not moved yet
    float morph = 0;    // the value it must reach
    int pct = 0;        // the morph in % (what the player reads)
    int dir = 0;        // +1 move right (towards B), -1 left, 0 unknown
    char text[48] = {};
};
inline Pickup fader_pickup(const EngineView& ev) {
    Pickup p;
    if (ev.version < 12 || !ev.fader_held_off) return p;
    p.active = true;
    p.morph = std::clamp(ev.crossfader, 0.f, 1.f);
    p.fader = ev.fader_pos < 0.f ? -1.f : std::clamp(ev.fader_pos, 0.f, 1.f);
    p.pct = int(std::lround(p.morph * 100.f));
    p.dir = p.fader < 0.f ? 0 : p.fader < p.morph ? 1 : p.fader > p.morph ? -1 : 0;
    std::snprintf(p.text, sizeof p.text, "MOVE FADER TO %d %% TO TAKE OVER", p.pct);
    return p;
}

}  // namespace kern::ui
