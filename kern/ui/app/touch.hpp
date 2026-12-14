// KERN UI: touch helpers the pages share (owner feedback 2026-12-12: "I cannot change the
// parameters on the touchscreen, e.g. cutoff"; "the machine chip is very small").
//
// Hit areas. The Force's panel is a 7-inch 16:10 (01-target-platform §6): about 151 x 94 mm for the
// 1280 x 800 logical canvas, 8.5 px per mm. A drawn target smaller than `touch.min` grows invisibly
// to that size around its centre; where grown neighbours overlap, the nearest centre wins.
//
// Drag-to-change. Every value the screen shows can be changed by a vertical drag on it, relative,
// like a knob: up = more. A continuous value moves its full range over `touch.drag.range` px at a
// normal speed and a quarter as far when dragged slowly (fine); a choice moves one value per
// `touch.drag.step` px. A double tap resets the value where the engine has a command for it.
// The commands are the ones a Q-Link turn sends in the same state (personalities/step/step_map.cpp
// qlink_turn): NudgeParam, NudgeLock on the held steps, SceneEditParam on the held scene,
// NudgeLevel / NudgePan / NudgeSend, MasterNudge, Master2Nudge, NudgeClickLevel, NudgeTempo,
// NudgeStepField; values the control map keeps itself (record, click and note settings, ARP, the
// TRIG bank) go through the Q-Link as Turn detents. A value that is on a Q-Link now is Touched
// on that Q-Link for as long as the finger is down (G9): the knob card, the OLED and the strip say
// the same, and motion recording sees the touch.
//
// Pure (no GL, no App): host-tested in tests/test_ui_touch.cpp.
#pragma once
#include <cstdint>
#include "ipc/commands.hpp"
#include "core/params.hpp"
#include "ipc/controls.hpp"
#include "ui/app/routing.hpp"
#include "ui/data/model.hpp"
#include "ui/kit/widget.hpp"

namespace kern::ui {

// ------------------------------------------------------------------------------------ hit areas

// `r` grown around its centre to at least min_w x min_h (never shrunk).
Rect grow_to(const Rect& r, float min_w, float min_h);
// Index of the target under (x, y) among n rects, each grown to min_w x min_h; overlaps go to the
// nearest centre. -1 when none holds the point.
int pick(const Rect* r, int n, float x, float y, float min_w, float min_h);

// ------------------------------------------------------------------------------------ drag feel

// One finger's vertical drag turned into value moves. Relative: what counts is how far the finger
// moved since the last call. Nothing moves until it has gone `slop` px up or down from where it
// touched (a tap stays a tap); then the slop is not counted.
class DragAcc {
public:
    void begin(float y, double t);
    // The finger at y, time t. Continuous: the normalised delta since the last call (+ = up), the
    // speed gain applied. Steps: whole values moved at `px_per_value`, the rest kept.
    float cont(float y, double t);
    int steps(float y, double t, float px_per_value);
    bool active() const { return active_; }
    float travel() const { return travel_; }   // px moved up (+) or down since the slop

    // The speed factor of a continuous drag: touch.drag.fine at or below touch.drag.slow px/s, 1
    // from touch.drag.fast px/s, smooth between.
    static float gain(float px_per_s);

private:
    float advance(float y, double t);   // px moved past the slop since the last call (+ = up)
    float y_ = 0, start_ = 0, travel_ = 0, acc_ = 0, speed_ = 0;
    double t_ = 0;
    bool active_ = false;
};

// Two taps close in time and place on the same target: a double tap.
class DoubleTap {
public:
    // A tap (no drag) at x, y, time t on target `key`. True when it completes a double tap (the
    // memory is cleared then, so a third tap starts over).
    bool tap(int key, float x, float y, double t);
    void clear() { key_ = -1; }

private:
    int key_ = -1;
    float x_ = 0, y_ = 0;
    double t_ = -100;
};

// ------------------------------------------------------------------------------------ targets

enum class DragKind : uint8_t {
    None,
    Param,        // index = track param id (bank * 8 + knob) of the selected track
    Level,        // track: fader
    Pan,          // track
    Send,         // track, index = send 0 (A) / 1 (B)
    Master,       // index = master param 0..7 (MASTER bank 1)
    Master2,      // index = kM2* (MASTER bank 2: WARMTH)
    ClickLevel,
    Tempo,
    Turn,         // through Q-Link `qlink` as Turn detents (values the control map keeps)
    Field,        // index = StepField of the held steps (NudgeStepField)
    // The STRATA port (perform_bank.hpp): what the control map sends for these knobs.
    Macro,        // index = PERFORM macro 0..7 (MacroSet, a delta; reset: back to rest)
    LoopMix,      // the looper's mix (PerfLooper a = 3; reset: the loop alone)
    Glide,        // FX GLIDE, one value per px (PerfGlide; reset: 1 BEAT)
    Energy,       // ENERGY in clicks, one per px (Energy a = 1; reset: rest)
    Transpose,    // TRANSPOSE in semitones, one per px (Transpose a = 1; reset: 0)
};

struct DragTarget {
    DragKind kind = DragKind::None;
    int track = 0, index = 0;
    int qlink = -1;            // the Q-Link that addresses this value now: Touch / Untouch (G9)
    float px = 0;              // Turn / Field: px per value (0: continuous)
    int detents = 1;           // Turn: detents per value (the control map's accumulators)
    // The same value (whether it is on a Q-Link right now does not count: a first tap on a SOUND
    // cell brings its bank to the knobs, the second still resets it).
    bool operator==(const DragTarget& o) const { return kind == o.kind && track == o.track && index == o.index; }
    int key() const { return (int(kind) << 16) | (track << 8) | index; }
};

// Q-Link n (a strip cell, a TRIG tile over its Q-Link) as the knobs address it now
// (routing.hpp knob_target, knobs.hpp knob_info).
DragTarget knob_drag(const Model& m, int knob);
// A parameter of the selected track shown on SOUND; on a Q-Link when its bank is on the knobs.
DragTarget param_drag(const Model& m, int param);
// MIXER: track t's fader (what 0), pan (1), send A (2), send B (3); on Q-Link n when the MIXER
// knobs address that row and that track.
DragTarget mixer_drag(const Model& m, int track, int what);
// MIXER, the master column: master param k (bank 1); on Q-Link k in MASTER.
DragTarget master_drag(const Model& m, int k);
// A field of the held step(s), not on a Q-Link (the STEP card off the TRIG bank).
DragTarget field_drag(StepField f);
// The performance mixer's values on MIXER's MASTER view (LoopMix, Glide, Energy, Transpose); on
// their MASTER 2 Q-Link (Q5-Q8) while that bank is on the knobs.
DragTarget perf_drag(const Model& m, DragKind kind);

// A tap on a strip cell that holds a switch with a command of its own: the next value, wrapping
// (CLICK OUT on the tempo page's Q7: Cmd::ClickOut, LV26; SPEED and PLAY on the note settings'
// Q6 / Q7: Cmd::SetTrackSpeed / SetPlayMode, SQ4). False when the cell is no such switch.
bool switch_tap(const Model& m, int knob, Command& out);
// The value after `cur` in a switch's order, wrapping: SPEED along kSpeedOrder (1/4X .. 2X), the
// rest in their own order.
int next_speed(int cur);

// What is held, as far as a drag needs it: steps (G1) of one track, and whether the surface
// thread knows them (a pad or ScreenStep; else the screen's own fallback hold), a scene.
struct Held {
    uint64_t steps = 0;        // steps 1-64 (SQ3)
    int track = -1;
    bool surface = false;
    int scene = -1;            // LAUNCH 4 / 5 held with the knobs on the scene (SceneEdit)
};
Held held_of(const Model& m, uint64_t mask, int track);

// The messages one drag move sends: a continuous delta `d` and / or `n` values / detents.
struct DragMsg {
    bool control = false;      // a ControlEvent (c, k, v), else the Command
    Command cmd{};
    Control c{};
    EventKind k{};
    int16_t v = 0;
};
// Returns how many were written (at most `max`). `first` = the first move of this drag: a step or
// scene held on the surface sees it through its Q-Link (one detent, so the control map counts the
// held pad as used, a hold and not a tap), the rest as commands.
int drag_msgs(const Model& m, const Held& h, const DragTarget& t, float d, int n, bool first, DragMsg* out, int max);
// The reset of a double tap; 0 when the engine has no command for it.
int reset_msgs(const Model& m, const Held& h, const DragTarget& t, DragMsg* out, int max);

// ------------------------------------------------------------------------------------ in a widget

// A widget's value drags, one per finger (by Pointer::id): press on a value, drag it, lift; a
// double tap resets it. Sends through Frame::act (touch.cpp).
class ValueDrags {
public:
    // A finger down on a value: Touch its Q-Link (G9) when it has one.
    void press(Frame& f, const Pointer& p, const DragTarget& t);
    // The finger moved: the value changes once it has passed the slop. True while it drags a value.
    bool drag(Frame& f, const Pointer& p);
    enum class End : uint8_t { None, Tap, Drag, Reset };
    // Lift: Untouch. Tap (no drag; a second one on the same value soon after resets it: Reset).
    End release(Frame& f, const Pointer& p);
    // The finger's value, while down (nullptr: none).
    const DragTarget* target(int id) const;
    bool dragging(int id) const;   // past the slop
    // Some finger is on this value (the hand: pages ring it white).
    bool holds(const DragTarget& t) const;
    bool any() const;

private:
    struct Slot {
        DragTarget t;
        DragAcc acc;
        bool on = false, first = true;
    };
    PerPointer<Slot> s_;
    DoubleTap taps_;
};

}  // namespace kern::ui
