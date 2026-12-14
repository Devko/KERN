// KERN UI: what the hardware is in and what the next press does, in the panel's printed words
// (ADR-0010 rule 2, 08 §4). Three answers, all from the views:
//  - mode_line: the mode the pads are in (the peeked one while a mode button is held, G3) and what
//    the pads do there; the header's mode pill.
//  - next_action: while something is held or armed, the one thing the next press does ("COPY A2 ·
//    press patterns to paste"); the Q-Link strip's band.
//  - launch_pending: how many things wait for the launch-quantize line (patterns, mutes, solos, STOP
//    ALL, a project load); the header's quantize chip.
// With nothing held, two states still have a next action (11-live-set-flow §4 items 6 and 10): the
// transport stopped (what PLAY starts, and where), and something waiting for the line that one press
// cancels (a queued pattern in CLIP, a pending mute or solo on the track row).
//  - start_card: the card after power-on, from the same views and the same binding check.
// The prompts come from one table (hints.cpp). Each row names the binding its next press runs; a row
// shows only when the STEP control map (personalities/step/bindings.cpp, compiled into kern-ui by
// bindings_link.cpp) has that binding in the current mode, and test_ui_hints checks every row against
// the table, so a prompt cannot promise what the panel no longer does. No GL: host-tested.
#pragma once
#include <cstdint>
#include "ipc/views.hpp"

namespace kern::ui {

// How the held control's pill is lit: white = the hand; red = DELETE and record; the scene colours.
// Queue: amber, something waits for the line (a state, not the hand).
enum class HintTone : uint8_t { Hand, Delete, Record, SceneA, SceneB, Queue };

struct Hint {
    uint8_t row = 0;       // 1-based index into the table (0: nothing held)
    HintTone tone = HintTone::Hand;
    char control[24] = {};  // the pill: what is held or armed, "COPY A2", "STEP 09", "SCENE B"
    char text[80] = {};     // what the next press does: "press patterns to paste"
    char context[32] = {};  // dim, after the text: the track it applies to, the TRIG page
};

// The mode pill: the printed mode name, and what the pads do in it.
struct ModeLine {
    const char* name;      // "STEP SEQ" (the peeked mode while a mode button is held)
    char pads[32];         // "STEPS + KEYS"; the MODE cell's legend line holds about 30 characters
    bool peek;             // a mode button is held: release returns to `back`
    const char* back;      // the latched mode
};
// CLIP's live layout (LV28) when the table has it, NOTE's drum layout (LV31, SurfaceView v27
// note_layout) while the surface says so.
ModeLine mode_line(const SurfaceView& sv);

// The next action while something is held or armed; false (and `out.row = 0`) when nothing is.
// held_step / held_steps / held_track: the App's effective hold (a step held on the screen counts,
// App::held_step, held_mask, held_track).
// A RESET PERFORM waiting for the line (LV30, EngineView v27 perf_reset_pending) is a waiting thing too.
bool next_action(const SurfaceView& sv, const EngineView& ev, int held_step, int held_steps, int held_track,
                 Hint& out);

// Things waiting for the launch-quantize line: a queued pattern, pending mutes and solos, STOP ALL.
// RESET PERFORM (LV30) waiting counts as one.
int launch_pending(const EngineView& ev);
// 0..1: how far the play position is from the last launch-quantize line to the next (where pending
// things land); -1 when not playing or with no grid (launch quantize NONE, or a pre-v9 publisher).
float launch_progress(const EngineView& ev);

// The start card (11 §4 item 10): the open project, ready, and what PLAY will do. `now_unix` decides
// "today" for the saved time (local time). Each "how" line names bindings the control map has in
// `sv.peek` (checked like the prompt rows); a line whose binding is missing is left empty.
struct StartCard {
    char project[kProjectNameLen + 4] = {};   // "UNTITLED" for a project without a name
    char saved[32] = {};                      // "saved today 21:40", "saved 12 DEC 21:40", "never saved"
    char facts[64] = {};                      // "124.0 BPM · 8 TRACKS · SONG 8 SLOTS" (the quantize is drawn apart)
    bool unsaved = false;                     // edits since the last save
    bool recovery = false;                    // the last session ended without a clean exit
    char recovery_line[80] = {};              // "LAST SESSION NOT SAVED · AUTOSAVE 21:52 · MENU, then RECOVER (pad 7)"
    uint8_t pattern = 0;                      // what PLAY starts
    char slot[4] = {};                        // "A1"
    char name[kPatternNameLen] = {};          // "INTRO"; "" when the pattern has no name of its own
    char verb[12] = {};                       // "starts" at 1.1, else "continues"
    char at[12] = {};                         // "1.1"
    char how[4][72] = {};                     // "SHIFT + PLAY from the top", "CLIP + a pattern pad: another first pattern", ...
    // D7 (EngineView v13): the engine restarted after a crash; the card stays until PLAY or a press.
    bool restarted = false;
    bool restart_autosave = false;            // it reopened the newest autosave
    char restart_line[80] = {};               // "ENGINE RESTARTED · AUTOSAVE REOPENED · PLAY RESUMES"
};
bool start_card(const SurfaceView& sv, const EngineView& ev, long now_unix, StartCard& out);
// "21:40" from unix seconds, local time; with `day` the date when it is not the day of `now_unix`.
void clock_text(uint32_t unix_s, long now_unix, char* out, int cap, bool day);

// For the test: the table and the check of one row in one mode (the row's binding exists there and
// runs the row's action).
int hint_row_count();
bool hint_row_valid(int row, Mode m);      // row: 1-based
uint16_t hint_row_modes(int row);          // the modes the row is written for (step::mode_bit)
bool mode_pads_valid(Mode m);              // the pads text names the action the pads run in m

}  // namespace kern::ui
