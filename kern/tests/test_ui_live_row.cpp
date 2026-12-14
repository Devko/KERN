// PERFORM's live-state row (UI12, ui/app/live_row.hpp): which cells are lit and how (rest, info, on,
// pending, rec), their words, the widths across PERFORM, the count away from rest, and the words of
// a waiting STOP ALL in NOW / NEXT (LP19).
#include <cstring>
#include "tests/ui_check.hpp"
#include "ui/app/live_row.hpp"

using namespace kern;
using namespace kern::ui;

static EngineView& view() {
    static EngineView ev;
    std::memset(&ev, 0, sizeof ev);
    ev.version = kViewVersion;
    ev.queued_pattern = 255;
    ev.track_count = 8;
    ev.selected_track = 6;
    std::strcpy(ev.tracks[6].name, "Bass");
    ev.tracks[6].machine = uint8_t(MachineId::Va);
    std::strcpy(ev.params[8].name, "CUTOFF");
    std::strcpy(ev.params[9].name, "RESO");
    ev.macro_learn = -1;
    ev.scene_pick_side = ev.scene_pick_slot = -1;
    for (auto& t : ev.macro_track)
        for (auto& x : t) x = kMacroTrackNone;
    ev.perf_glide_pos = 1.f;
    return ev;
}

static bool lit(LiveTone t) { return t == LiveTone::On || t == LiveTone::Pending || t == LiveTone::Rec; }

int main() {
    SurfaceView sv{};
    // Eleven modules across PERFORM's 880 px (layout.perform.panel.col_x / layout.grid.module).
    {
        int m = 0;
        for (int i = 0; i < kLiveCells; ++i) m += live_cell_modules(LiveId(i));
        UCHECK(m == 11);
    }
    // At rest: every cell quiet, nothing counted, the words of rest.
    {
        EngineView& ev = view();
        for (int i = 0; i < kLiveCells; ++i) UCHECK(live_cell(ev, sv, LiveId(i)).tone == LiveTone::Rest);
        UCHECK(live_count(ev, sv) == 0);
        UCHECK(!std::strcmp(live_cell(ev, sv, LiveId::Fx).value, "DRY"));
        UCHECK(!std::strcmp(live_cell(ev, sv, LiveId::Loop).value, "OFF"));
        UCHECK(!std::strcmp(live_cell(ev, sv, LiveId::Energy).value, "0"));
        UCHECK(!std::strcmp(live_cell(ev, sv, LiveId::Transpose).value, "0"));
        UCHECK(!std::strcmp(live_cell(ev, sv, LiveId::Clock).value, "INT"));
        UCHECK(!std::strcmp(live_cell(ev, sv, LiveId::Jam).value, "OFF"));
        UCHECK(!std::strcmp(live_cell(ev, sv, LiveId::Macro).value, "EMPTY"));
        UCHECK(!std::strcmp(live_cell(ev, sv, LiveId::Macro).legend, "MACRO 1"));
        UCHECK(live_cell(ev, sv, LiveId::Kill).kills == 0);
        UCHECK(live_cell(ev, sv, LiveId::Energy).run < 0.f);
        // An engine before the performance mixer (v14): rest whatever the bytes say.
        ev.version = 13;
        ev.perf_fx = 4; ev.perf_amount = 100; ev.perf_target_fx = 4; ev.perf_target_amount = 100;
        ev.kills = 7; ev.energy = 30;
        UCHECK(live_count(ev, sv) == 0);
    }
    // PERF FX: heard (reversed, its amount), riding to a target (amber, the target), riding out.
    {
        EngineView& ev = view();
        ev.perf_fx = 4; ev.perf_amount = 127; ev.perf_target_fx = 4; ev.perf_target_amount = 127;
        LiveCell c = live_cell(ev, sv, LiveId::Fx);
        UCHECK(c.tone == LiveTone::On && !std::strcmp(c.value, "ECHO RISER") && !std::strcmp(c.num, "100%"));
        UCHECK(c.run == 1.f && c.tap_master && !c.aside[0]);
        ev.perf_amount = 64; ev.perf_target_fx = 14; ev.perf_target_amount = 127;
        c = live_cell(ev, sv, LiveId::Fx);
        UCHECK(c.tone == LiveTone::Pending && !std::strcmp(c.num, "50%"));
        UCHECK(!std::strcmp(c.aside, "\xE2\x86\x92 GATE 100%"));
        ev.perf_target_fx = 0; ev.perf_target_amount = 0;
        c = live_cell(ev, sv, LiveId::Fx);
        UCHECK(c.tone == LiveTone::Pending && !std::strcmp(c.aside, "\xE2\x86\x92 DRY"));
        ev.perf_fx = 0; ev.perf_amount = 0; ev.tape_stopping = 1;
        c = live_cell(ev, sv, LiveId::Fx);
        UCHECK(c.tone == LiveTone::On && !std::strcmp(c.value, "TAPE STOP"));
    }
    // KILL: the bands killed, named in order.
    {
        EngineView& ev = view();
        ev.kills = 5;
        const LiveCell c = live_cell(ev, sv, LiveId::Kill);
        UCHECK(c.tone == LiveTone::On && c.kills == 5 && !std::strcmp(c.value, "LOW HIGH") && c.tap_master);
    }
    // LOOPER: armed (amber, hollow lamp), recording (red lamp, its bar), playing (ink, position).
    {
        EngineView& ev = view();
        ev.looper_state = 1; ev.looper_bars = 1;
        LiveCell c = live_cell(ev, sv, LiveId::Loop);
        UCHECK(c.tone == LiveTone::Pending && c.lamp == LiveLamp::Armed && !std::strcmp(c.value, "1 BAR"));
        ev.looper_state = 2; ev.looper_bars = 4; ev.looper_pos = 0.6f;
        c = live_cell(ev, sv, LiveId::Loop);
        UCHECK(c.tone == LiveTone::Rec && c.lamp == LiveLamp::Recording && !std::strcmp(c.value, "4 BARS"));
        UCHECK(!std::strcmp(c.aside, "RECORDING \xC2\xB7 BAR 3/4"));
        ev.looper_state = 3; ev.looper_pos = 0.1f;
        c = live_cell(ev, sv, LiveId::Loop);
        UCHECK(c.tone == LiveTone::On && c.lamp == LiveLamp::Playing && !std::strcmp(c.aside, "PLAYING \xC2\xB7 BAR 1/4"));
        UNEAR(c.run, 0.1f, 1e-6);
    }
    // ENERGY and TRANSPOSE: signed, from the centre.
    {
        EngineView& ev = view();
        ev.energy = 24; ev.transpose = -2;
        LiveCell e = live_cell(ev, sv, LiveId::Energy), t = live_cell(ev, sv, LiveId::Transpose);
        UCHECK(e.tone == LiveTone::On && !std::strcmp(e.value, "+24") && e.bipolar && e.run > 0.5f);
        UCHECK(t.tone == LiveTone::On && !std::strcmp(t.value, "-2 ST") && t.bipolar && t.run < 0.5f);
        UCHECK(live_count(ev, sv) == 2);
    }
    // MACRO: the one last touched; lit off rest; others up counted; learning wins.
    {
        EngineView& ev = view();
        ev.macro_count[3] = 2;
        ev.macro_track[3][0] = 6; ev.macro_param[3][0] = 8;
        ev.macro_track[3][1] = 6; ev.macro_param[3][1] = 9;
        sv.perform_macro = 3;
        LiveCell c = live_cell(ev, sv, LiveId::Macro);
        UCHECK(c.tone == LiveTone::Rest && !std::strcmp(c.legend, "MACRO 4") && !std::strcmp(c.value, "0%"));
        UCHECK(!std::strcmp(c.aside, "BASS CUTOFF +1"));
        ev.macro_pos[3] = 0.32f;
        c = live_cell(ev, sv, LiveId::Macro);
        UCHECK(c.tone == LiveTone::On && !std::strcmp(c.value, "32%"));
        UNEAR(c.run, 0.32f, 1e-6);
        ev.macro_pos[3] = 0.f;
        ev.macro_count[0] = 1; ev.macro_track[0][0] = 6; ev.macro_param[0][0] = 8; ev.macro_pos[0] = 0.5f;
        c = live_cell(ev, sv, LiveId::Macro);
        UCHECK(c.tone == LiveTone::Info && !std::strcmp(c.aside, "+1 MORE UP"));
        ev.macro_learn = 5; ev.macro_learn_count = 2;
        c = live_cell(ev, sv, LiveId::Macro);
        UCHECK(c.tone == LiveTone::On && !std::strcmp(c.legend, "MACRO 6") && !std::strcmp(c.value, "LEARN 2/4"));
        UCHECK(!c.tap_master);
        sv.perform_macro = 0;
    }
    // CLOCK: following a clock that arrives is engaged; without one, or sending, a fact.
    {
        EngineView& ev = view();
        ev.clock_mode = uint8_t(kClockFollow); ev.clock_in = 1;
        LiveCell c = live_cell(ev, sv, LiveId::Clock);
        UCHECK(c.tone == LiveTone::On && !std::strcmp(c.value, "MIDI IN") && !c.tap_master);
        ev.clock_in = 0;
        c = live_cell(ev, sv, LiveId::Clock);
        UCHECK(c.tone == LiveTone::Info && !std::strcmp(c.value, "NO CLOCK"));
        ev.clock_mode = uint8_t(kClockSend);
        c = live_cell(ev, sv, LiveId::Clock);
        UCHECK(c.tone == LiveTone::Info && !std::strcmp(c.value, "OUT"));
        UCHECK(live_count(ev, sv) == 0);
        ev.clock_mode = uint8_t(kClockFollowSend); ev.clock_in = 1;
        c = live_cell(ev, sv, LiveId::Clock);
        UCHECK(c.tone == LiveTone::On && !std::strcmp(c.aside, "+ OUT"));
    }
    // JAM REC: recording (red lamp, its length and number), lost frames (red GAPS), saving.
    {
        EngineView& ev = view();
        ev.jam_state = 1; ev.jam_number = 7; ev.jam_seconds = 754;
        LiveCell c = live_cell(ev, sv, LiveId::Jam);
        UCHECK(c.tone == LiveTone::Rec && c.lamp == LiveLamp::Recording && !std::strcmp(c.value, "12:34"));
        UCHECK(!std::strcmp(c.aside, "007") && !c.alert);
        ev.jam_dropped = 4410;
        c = live_cell(ev, sv, LiveId::Jam);
        UCHECK(c.alert && !std::strcmp(c.aside, "GAPS"));
        ev.jam_state = 2;
        c = live_cell(ev, sv, LiveId::Jam);
        UCHECK(c.tone == LiveTone::Info && !std::strcmp(c.value, "SAVING"));
        ev.jam_state = 1; ev.jam_dropped = 0; ev.jam_seconds = 3723;
        UCHECK(!std::strcmp(live_cell(ev, sv, LiveId::Jam).value, "1:02:03"));
    }
    // Everything at once: all eight lit but the clock off.
    {
        EngineView& ev = view();
        ev.perf_fx = 14; ev.perf_amount = 90; ev.perf_target_fx = 14; ev.perf_target_amount = 90;
        ev.kills = 1; ev.looper_state = 3; ev.looper_bars = 2; ev.energy = -10; ev.transpose = 3;
        ev.macro_count[0] = 1; ev.macro_track[0][0] = 6; ev.macro_param[0][0] = 8; ev.macro_pos[0] = 0.4f;
        ev.jam_state = 1;
        UCHECK(live_count(ev, sv) == 7);
        for (int i = 0; i < kLiveCells; ++i) UCHECK(lit(live_cell(ev, sv, LiveId(i)).tone) == (LiveId(i) != LiveId::Clock));
    }
    // STOP ALL waiting (v9): only while playing; the line's place in NEXT's words.
    {
        EngineView& ev = view();
        ev.stop_all_pending = 1;
        UCHECK(!stop_all_waiting(ev));
        ev.playing = 1;
        UCHECK(stop_all_waiting(ev));
        ev.version = 8;
        UCHECK(!stop_all_waiting(ev));
        char at[32];
        line_at_text(16.0 * 71 + 10.0, 6.0, at, sizeof at);   // bar 72, 10 steps in; the line in 6
        UCHECK(!std::strcmp(at, "AT BAR 73"));
        line_at_text(16.0 * 71 + 2.0, 2.0, at, sizeof at);    // a beat line: bar 72, beat 2
        UCHECK(!std::strcmp(at, "AT 72.2"));
        line_at_text(0.0, 0.0, at, sizeof at);
        UCHECK(!std::strcmp(at, "AT BAR 1"));
    }
    return uitest_result("test_ui_live_row");
}
