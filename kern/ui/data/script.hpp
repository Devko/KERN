// KERN UI: scripted input for kern-ui (`--script FILE`): drives a running kern-engine through the
// same rings the screen uses (ControlEvents on ui_controls, Commands on ui_to_engine) and takes
// screenshots at given times. Used to verify the screen against the real engine (DESIGN.md "Tools").
//
// One event per line, `#` starts a comment, times in seconds from start:
//   0.5  tap play               press + release 50 ms later (any control name, below)
//   1.0  press pad3 [VEL]       pad3 = Control::Pad0 + 3; release pad3 later
//   1.2  press screenstep 4     the screen's hold of step 5 (Control::ScreenStep, value = step 0..63);
//                               release screenstep 4
//   2.0  touch q1 / untouch q1 / turn q1 -4
//   3.0  cmd queue a=1          a Command: name (table in script.cpp) or #N, fields track= step=
//                               param= a= b= f=
//   4.0  shot out.png           offscreen runs: render a PNG at this time
// Control names: pad0..pad63, launch1..8, tracksel1..8, assign1..8, q1..q8 and the panel buttons
// in controls.hpp order, lower case (knobs, mixer, stepseq, edit, shift, play, stop, rec, left ...).
#pragma once
#include <cstdint>
#include "ipc/commands.hpp"
#include "ipc/controls.hpp"

namespace kern::ui {

struct ScriptEvent {
    enum Kind : uint8_t { Control, Command, Shot } kind = Control;
    double t = 0;
    ControlEvent ce{};
    kern::Command cmd{};
    char path[200] = {};
};

// Parses one line into up to two events (tap = press + release). Returns the number written,
// 0 for blank / comment lines, -1 on a syntax error.
int parse_script_line(const char* line, ScriptEvent out[2]);
// Control id for a name ("pad12", "q3", "knobs"); false when unknown.
bool control_by_name(const char* name, kern::Control& out);

}  // namespace kern::ui
