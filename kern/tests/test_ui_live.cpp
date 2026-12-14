// Live-performance helpers: the countdown to a queued pattern switch (cycle position from the
// published phase and the UI clock, beats and bars left), and the --script parser that drives the
// real engine for screenshots.
#include <cstring>
#include "tests/ui_check.hpp"
#include "ui/data/model.hpp"
#include "ui/data/script.hpp"

using namespace kern;
using namespace kern::ui;

int main() {
    // Cycle position: the published phase gives the step, the clock fraction the part of it.
    UNEAR(cycle_position(0.f, 16, 0.0), 0.0, 1e-9);
    UNEAR(cycle_position(5.f / 16.f, 16, 0.5), 5.5, 1e-6);
    UNEAR(cycle_position(5.4f / 16.f, 16, 0.5), 5.5, 1e-6);       // engine phase mid-step: floor
    UCHECK(cycle_position(1.f, 16, 0.9) < 16.0);                  // never past the end
    UCHECK(cycle_position(15.f / 16.f, 16, 1.5) < 16.0);
    // Beats left, rounded up: 16 sixteenths = 4 beats; 0.1 = the last beat; 4.0 = exactly one.
    UCHECK(beats_left(16.0) == 4);
    UCHECK(beats_left(12.5) == 4);
    UCHECK(beats_left(12.0) == 3);
    UCHECK(beats_left(4.0) == 1);
    UCHECK(beats_left(0.1) == 1);
    UCHECK(bars_left(32.0) == 2);
    UCHECK(bars_left(17.0) == 2);
    UCHECK(bars_left(16.0) == 1);

    // Model: the cycle is the longest track (core pattern_master_length), at most 32.
    static Model m;
    m.ev.track_count = 3;
    m.ev.tracks[0].length = 16;
    m.ev.tracks[1].length = 12;
    m.ev.tracks[2].length = 32;
    m.ev.tracks[5].length = 32;   // beyond track_count: not counted
    UCHECK(m.cycle_len() == 32);
    m.ev.tracks[2].length = 8;
    UCHECK(m.cycle_len() == 16);
    m.ev.bar_phase = 0.75f;
    m.ev.playing = 0;
    UNEAR(m.to_switch16(), 4.0, 1e-6);
    // v5: the engine publishes the cycle and the steps to the switch; names and colours.
    UCHECK(std::strcmp(m.pattern_name(9), "B2") == 0 && !m.pattern_named(9));   // nothing published
    // A writer before v23 fills the old fields; the link widens them (view_widen) for the model.
    m.ev.version = 5;
    m.ev.cycle_len = 24;
    m.ev.switch_steps = 10.f;
    std::snprintf(m.ev.pattern_name[1], kPatternNameLen, "BREAK");
    m.ev.pattern_colour[1] = 10;
    view_widen(m.ev);
    UCHECK(m.cycle_len() == 24);
    UNEAR(m.to_switch16(), 10.0, 1e-6);
    UCHECK(std::strcmp(m.pattern_name(1), "BREAK") == 0 && m.pattern_named(1));
    UCHECK(m.pattern_colour(1) == 10);
    // v23 (SQ3 / SQ4): the cycle in sixteenths goes past 255 (64 steps at 1/4X), names reach P8.
    m.ev.version = kViewVersion;
    m.ev.cycle_steps = 256;
    m.ev.switch_steps = 200.f;
    UCHECK(m.cycle_len() == 256);
    UNEAR(m.to_switch16(), 200.0, 1e-6);
    m.ev.cycle_steps = 999;
    UCHECK(m.cycle_len() == kMaxCycle);
    UCHECK(std::strcmp(m.pattern_name(127), "P8") == 0 && !m.pattern_named(127));
    std::snprintf(m.ev.pattern_names[100], kPatternNameLen, "VERSE 2");
    m.ev.pattern_used[1] = 1ull << (100 - 64);
    UCHECK(std::strcmp(m.pattern_name(100), "VERSE 2") == 0 && m.pattern_used(100) && !m.pattern_used(36));
    UCHECK(std::strcmp(m.pattern_name(128 + 100), "VERSE 2") == 0);   // a slot index wraps
    UCHECK(pattern_bank_of(100) == 6 && pattern_letter(100) == 12 && pattern_bank_of(-1) == 7);
    m.ev.cycle_steps = 0;

    // Script lines.
    ScriptEvent ev[2];
    UCHECK(parse_script_line("5 press screenstep 7", ev) == 1);
    UCHECK(ev[0].ce.control == Control::ScreenStep && ev[0].ce.value == 7);
    UCHECK(parse_script_line("5 release screenstep 7", ev) == 1 && ev[0].ce.value == 7);
    UCHECK(parse_script_line("# comment", ev) == 0);
    UCHECK(parse_script_line("   ", ev) == 0);
    UCHECK(parse_script_line("1.5 tap play", ev) == 2);
    UCHECK(ev[0].ce.control == Control::Play && ev[0].ce.kind == EventKind::Press);
    UCHECK(ev[1].ce.kind == EventKind::Release);
    UNEAR(ev[1].t, 1.55, 1e-9);
    UCHECK(parse_script_line("2 press pad12 90", ev) == 1);
    UCHECK(ev[0].ce.control == Control(uint16_t(Control::Pad0) + 12) && ev[0].ce.value == 90);
    UCHECK(parse_script_line("2 turn q3 -4", ev) == 1);
    UCHECK(ev[0].ce.control == qlink(2) && ev[0].ce.kind == EventKind::Turn && ev[0].ce.value == -4);
    UCHECK(parse_script_line("2 touch q8", ev) == 1 && ev[0].ce.control == qlink(7));
    UCHECK(parse_script_line("3 tap tracksel2", ev) == 2 && ev[0].ce.control == track_sel(1));
    UCHECK(parse_script_line("3 tap knobs", ev) == 2 && ev[0].ce.control == Control::Knobs);
    UCHECK(parse_script_line("3 tap save", ev) == 2 && ev[0].ce.control == Control::Save);
    UCHECK(parse_script_line("4 cmd queue a=1", ev) == 1);
    UCHECK(ev[0].kind == ScriptEvent::Command && ev[0].cmd.type == Cmd::QueuePattern && ev[0].cmd.a == 1);
    UCHECK(parse_script_line("4 cmd tempo f=128.5 # comment", ev) == 1);
    UNEAR(ev[0].cmd.f, 128.5, 1e-6);
    UCHECK(parse_script_line("4 cmd #47 track=3 f=0.25", ev) == 1);
    UCHECK(uint16_t(ev[0].cmd.type) == 47 && ev[0].cmd.track == 3);
    UCHECK(parse_script_line("5 shot /tmp/a.png", ev) == 1);
    UCHECK(ev[0].kind == ScriptEvent::Shot && !std::strcmp(ev[0].path, "/tmp/a.png"));
    UCHECK(parse_script_line("5 tap nothing", ev) == -1);
    UCHECK(parse_script_line("x tap play", ev) == -1);
    UCHECK(parse_script_line("5 cmd queue q=1", ev) == -1);
    UCHECK(parse_script_line("5 turn q1", ev) == -1);
    return uitest_result("test_ui_live");
}
