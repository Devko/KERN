// KERN: the Force's physical controls as one id space, and the events they produce.
//
// Shared contract (ADR-0010, 08 §2). Every backend (rawmidi on the Force, the virtual surface on the
// desktop, a replay file) turns its input into ControlEvent; the STEP personality's control map
// consumes nothing else. Which MIDI message each control sends is the surface backend's business
// (S4/S10 until spikes/surface confirms it, A07-A13, A44).
//
// Owner: thread session. Append-only: add new ids before kControlCount, never renumber.
#pragma once
#include <cstdint>

namespace kern {

enum class Control : uint16_t {
    // 64 pads, row-major, row 0 is the TOP row, column 0 the left. Pad n = row * 8 + col.
    Pad0 = 0,
    PadLast = 63,
    Launch1 = 64,                 // launch column, top to bottom: Launch1..Launch8
    TrackSel1 = 72,               // track select row, left to right
    TrackAssign1 = 80,            // track assign row (MUTE / SOLO / REC ARM / CLIP STOP function)
    Qlink1 = 88,                  // Q-Link 1..8: Turn and Touch events carry this id
    // mode buttons
    Navigate = 96, Knobs, Menu, Matrix, Note, Master, Clip, Mixer, StepSeq, Arp, XyFx,
    // edit buttons
    Undo, Delete, Copy, Select, Edit, Shift,
    // tempo and transport
    TapTempo, Metronome, Play, Stop, Rec, Overdub, StopAll,
    // track assign row function buttons
    Mute, Solo, RecArm, ClipStop,
    // navigation
    Jog, JogPush, Up, Down, Left, Right,
    Crossfader,
    // further labelled buttons the panel may have [A44]
    Load, Save,
    // --- appended by the UI agent (live pass 2): not on the panel. kern-ui sends it for a step the
    // screen holds where no pad shows that step (NOTE mode): Press / Release, value = step 0..31 of
    // the selected track. The control map treats it as that step's pad (tap toggles, hold = G1).
    ScreenStep,
    // --- appended by CONTROL-MAP (printed labels, 2026-12-12): buttons the M1 run measured beyond the
    // named ones [V:S18]; their labels are [A62], which is which [A11] (S10 names 0x74 LAUNCH, 0x7B /
    // 0x7C ASSIGN A / B; 0x37 / 0x36 presumably - / +). LaunchMode is the pad-mode button printed
    // LAUNCH, not the launch column (Launch1..8).
    LaunchMode, AssignA, AssignB, Minus, Plus,
    // --- appended by the idle saver (UI35): not on the panel. kern-ui sends Press at every touch of the
    // screen and Release at its lift, whatever it hits, so the control map counts a screen touch as
    // input (it wakes the saver, restarts the idle time) and never acts on it.
    ScreenTouch,
    ScreenHistory,   // Position: a project/archive action, tagged with the displayed generation
    kControlCount   // also, on ui_controls: kern-ui (re)attached; what the screen held is released
};

constexpr Control pad(int row, int col) { return Control(uint16_t(Control::Pad0) + row * 8 + col); }
constexpr Control launch(int i) { return Control(uint16_t(Control::Launch1) + i); }
constexpr Control track_sel(int i) { return Control(uint16_t(Control::TrackSel1) + i); }
constexpr Control track_assign(int i) { return Control(uint16_t(Control::TrackAssign1) + i); }
constexpr Control qlink(int i) { return Control(uint16_t(Control::Qlink1) + i); }
constexpr bool is_pad(Control c) { return uint16_t(c) <= uint16_t(Control::PadLast); }
constexpr int index_in_group(Control c, Control first) { return int(uint16_t(c) - uint16_t(first)); }

enum class EventKind : uint8_t {
    Press,      // value = velocity 1..127 for pads, 127 for buttons
    Release,
    Pressure,   // pads, value 0..127 [A09]
    Turn,       // Q-Links and jog: delta in detents (signed), accel applied later by the control map
    Touch,      // Q-Link touched (G9)
    Untouch,
    Position,   // crossfader, value 0..127
};

struct ControlEvent {
    Control control;
    EventKind kind;
    uint8_t pad_;
    int16_t value;
    uint16_t pad2_;
    uint64_t time_ns;   // CLOCK_MONOTONIC when the backend read it
};
inline ControlEvent history_event(uint8_t row, uint32_t generation) {
    return {Control::ScreenHistory, EventKind::Position, row, int16_t(generation), uint16_t(generation >> 16), 0};
}
constexpr uint8_t kHistoryStageTab = 64, kHistoryEarlierTab = 65;
constexpr uint8_t kHistoryEarlierOpen = 128, kHistoryStageOpen = 160, kHistoryStageDiscard = 192;
static_assert(sizeof(ControlEvent) == 16);

}  // namespace kern
