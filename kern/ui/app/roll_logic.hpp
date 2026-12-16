// KERN UI: the note grid's logic (BACKLOG SQ15, docs/concept/29-note-grid.md): where a note sits on
// the screen, what a finger on it means, and the command a finished gesture sends. Pure (no GL, no
// App): host-tested in tests/test_ui_roll.cpp. roll_view.cpp draws it and wires the pointer.
//
// The grid is a view on the steps (one note a step, 03 §3): time runs along the steps, pitch up the
// rows; a note is a step with a trig, as long as its LENGTH, off the line by its MICRO. Every
// gesture is previewed on the screen (an Edit, the note as it will be) and sent once, as one
// Cmd::EditNote, when the finger lifts, so a drag is one UNDO.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include "core/params.hpp"
#include "core/scales.hpp"
#include "ipc/commands.hpp"
#include "ui/app/routing.hpp"
#include "ui/data/model.hpp"
#include "ui/kit/widget.hpp"

namespace kern::ui::roll {

// Steps across the grid, narrow to wide: 150, 75, 37.5 and 18.75 px a step on the 1200 px grid.
constexpr int kZooms = 4;
constexpr int kZoomSteps[kZooms] = {8, 16, 32, 64};
constexpr int kZoomDefault = 1;
constexpr int kNoteMax = 127;
constexpr int kMicroMax = 23;   // ticks of 24 to a step either way (StepField::Micro)
// The longest length a drag reaches: the table's last but one (32 steps); the last is "to the end".
constexpr int kLengthMax = kLengths - 2;

// One note as the view carries it (the selected track, the pattern on screen).
struct NoteData {
    bool on = false;
    int note = 60, vel = 100, len = 4, micro = 0, prob = 100;
    bool slide = false, accent = false, locked = false;
};

inline NoteData read_note(const Model& m, int t, int s) {
    NoteData n;
    if (t < 0 || t >= kMaxTracks || s < 0 || s >= kTrackSteps || !(m.trigs(t) >> s & 1u)) return n;
    n.on = true;
    n.locked = (m.locks(t) >> s & 1u) != 0;
    n.vel = std::clamp(m.velocity(t, s), 1, 127);
    if (m.ev.detail_flags & kDetailSteps) {
        n.note = std::clamp(int(m.ev.step_note64[s]), 0, kNoteMax);
        n.prob = m.ev.step_prob64[s];
    }
    if (m.trig_detail()) {
        n.len = std::clamp(int(m.ev.step_length64[s]), 0, kLengths - 1);
        n.micro = std::clamp(int(m.ev.step_micro64[s]), -kMicroMax, kMicroMax);
        n.slide = m.ev.step_flags64[s] & 2u;     // views.hpp step_flags: bit 1 slide
        n.accent = m.ev.step_flags64[s] & 4u;   // bit 2 accent
    }
    return n;
}

// A note as it will be after the gesture in hand: what the screen draws and the command sends.
struct Edit {
    int step = 0, note = 60, len = 4, vel = 100;
    bool operator==(const Edit& o) const { return step == o.step && note == o.note && len == o.len && vel == o.vel; }
    bool operator!=(const Edit& o) const { return !(*this == o); }
};
inline Edit edit_of(const NoteData& n, int step) { return {step, n.note, n.len, n.vel}; }

// A note's length in steps; the table's "to the end" is to the track's end.
inline float length_in_steps(int len_index, int step, int track_len) {
    const float s = length_steps(len_index);
    return s < 0 ? float(std::max(1, track_len - step)) : s;
}

// The nearest length of the table (the finite ones) to `steps`.
inline int length_index_for(float steps) {
    int best = 0;
    float bd = 1e9f;
    for (int i = 0; i <= kLengthMax; ++i) {
        const float d = std::fabs(length_steps(i) - steps);
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

// ------------------------------------------------------------------------------------ geometry

// The grid on the screen: the columns are steps from x0 (fractional while panning), the rows are
// notes from `top` down; the velocity lane sits under the grid on the same columns.
struct Geo {
    float gx = 0, gy = 0, gw = 1200, row_h = 28;
    int rows = 12;
    float ly = 0, lh = 96;       // the velocity lane
    int vis = 16;                // steps across
    float x0 = 0;                // the step at the grid's left edge
    int top = 72;                // the highest note shown

    float colw() const { return gw / float(vis); }
    float gh() const { return float(rows) * row_h; }
    float step_x(float step) const { return gx + (step - x0) * colw(); }
    float note_y(int note) const { return gy + float(top - note) * row_h; }
    int step_at(float x) const { return int(std::floor(x0 + (x - gx) / colw())); }
    int note_at(float y) const { return top - int(std::floor((y - gy) / row_h)); }
    bool in_grid(float x, float y) const { return x >= gx && x < gx + gw && y >= gy && y < gy + gh(); }
    bool in_lane(float x, float y) const { return x >= gx && x < gx + gw && y >= ly && y < ly + lh; }
    bool note_shown(int note) const { return note <= top && note > top - rows; }
};

// The last first step the grid can scroll to: a track at most `vis` long never scrolls.
inline float max_x0(int track_len, int vis) { return float(std::max(0, track_len - vis)); }
inline float clamp_x0(float x0, int track_len, int vis) { return std::clamp(x0, 0.f, max_x0(track_len, vis)); }
// `top` so that the rows stay inside 0..127.
inline int clamp_top(int top, int rows) { return std::clamp(top, rows - 1, kNoteMax); }

// The pitch window that holds the track's notes: centred on their range. Empty: around middle C.
inline int fit_top(const Model& m, int t, int track_len, int rows) {
    int lo = 128, hi = -1;
    for (int s = 0; s < std::min(track_len, kTrackSteps); ++s) {
        const NoteData n = read_note(m, t, s);
        if (!n.on) continue;
        lo = std::min(lo, n.note);
        hi = std::max(hi, n.note);
    }
    const int centre = hi < 0 ? 60 : (lo + hi) / 2;
    return clamp_top(centre + rows / 2, rows);
}
// `top` moved just far enough to show `note` (with a row to spare at the edge when there is room).
inline int top_to_show(int top, int rows, int note) {
    if (note > top - 1) top = note + 1;
    if (note < top - rows + 2) top = note + rows - 2;
    return clamp_top(top, rows);
}
// The first step that shows `step` in a window of `vis` steps; a playhead leaving the window brings
// the next window (a page of `vis` steps), as STEP's pages do.
inline float x0_for_page(int step, int track_len, int vis) {
    return clamp_x0(float((step / vis) * vis), track_len, vis);
}

// A note's rectangle on the screen: from its start (and micro) as long as its length, at least
// `min_w` wide, one row tall.
inline Rect note_rect(const Geo& g, int step, int micro, int note, int len_index, int track_len, float min_w) {
    const float w = std::max(min_w, length_in_steps(len_index, step, track_len) * g.colw());
    return {g.step_x(float(step) + float(micro) / 24.f), g.note_y(note), w, g.row_h};
}

// ------------------------------------------------------------------------------------ hit testing

enum class Zone : uint8_t { None, Body, Handle };
struct Hit {
    Zone zone = Zone::None;
    int step = -1;
};

// The note under (x, y): its right `handle_w` is the length handle when the note is wide enough to
// keep a body of its own. A note's rectangle is grown `slack` px up and down for the finger; a
// later step is drawn over an earlier one, so it wins where two overlap.
inline Hit hit_note(const Model& m, const Geo& g, int t, int track_len, float x, float y, float handle_w, float min_w,
                    float slack) {
    Hit best;
    float best_d = 1e9f;
    for (int s = std::min(track_len, kTrackSteps) - 1; s >= 0; --s) {
        const NoteData n = read_note(m, t, s);
        if (!n.on || !g.note_shown(n.note)) continue;
        const Rect r = note_rect(g, s, n.micro, n.note, n.len, track_len, min_w);
        if (x < r.x || x >= r.r() || y < r.y - slack || y >= r.b() + slack) continue;
        const float d = y >= r.y && y < r.b() ? 0.f : std::min(std::fabs(y - r.y), std::fabs(y - r.b()));
        if (d >= best_d) continue;   // an exact hit on a later step already won
        best_d = d;
        best.step = s;
        best.zone = r.w >= 1.5f * handle_w && x >= r.r() - handle_w ? Zone::Handle : Zone::Body;
        if (d == 0.f) break;
    }
    return best;
}

// The note whose column is nearest x in the velocity lane, within `reach` px of its start column's
// centre; -1 none.
inline int lane_note(const Model& m, const Geo& g, int t, int track_len, float x, float reach) {
    int best = -1;
    float bd = reach;
    for (int s = 0; s < std::min(track_len, kTrackSteps); ++s) {
        if (!(m.trigs(t) >> s & 1u)) continue;
        const float cx = g.step_x(float(s) + 0.5f);
        const float d = std::fabs(x - cx);
        if (d <= bd) { bd = d; best = s; }
    }
    return best;
}

// ------------------------------------------------------------------------------------ gestures

// A note dragged by its body: `dx`, `dy` px from where the finger went down. Whole steps and whole
// notes; the step stays inside the track, the note inside 0..127.
inline Edit move_edit(const Edit& start, float dx, float dy, const Geo& g, int track_len) {
    Edit e = start;
    e.step = std::clamp(start.step + int(std::lround(dx / g.colw())), 0, std::max(0, track_len - 1));
    e.note = std::clamp(start.note - int(std::lround(dy / g.row_h)), 0, kNoteMax);
    return e;
}
// A note's right edge dragged `dx` px: the length of the table nearest to the length it would have.
inline Edit length_edit(const Edit& start, float dx, const Geo& g, int track_len) {
    Edit e = start;
    const float want = length_in_steps(start.len, start.step, track_len) + dx / g.colw();
    e.len = length_index_for(std::max(0.f, want));
    return e;
}
// The velocity a finger at y in the lane means: the lane's top is 127, its foot 1.
inline int velocity_at(const Geo& g, float y) {
    const float k = 1.f - (y - g.ly) / g.lh;
    return std::clamp(1 + int(std::lround(k * 126.f)), 1, 127);
}

// The band's fields, left to right over the Q-Links: what a vertical drag on each moves.
enum class Field : uint8_t { Pitch, Step, Length, Velocity, Micro, Count };
constexpr int kFields = int(Field::Count);
// px of drag a field moves one value by: a semitone, a step, a length, a velocity, a tick.
constexpr float kFieldPx[kFields] = {14.f, 36.f, 26.f, 2.5f, 7.f};

// `n` values (+ = up, a finger moving up) added to a note's field; the step and the note stay
// inside their ranges, the length inside the table's finite part.
inline Edit field_edit(const Edit& start, Field f, int n, int track_len) {
    Edit e = start;
    switch (f) {
        case Field::Pitch: e.note = std::clamp(start.note + n, 0, kNoteMax); break;
        case Field::Step: e.step = std::clamp(start.step + n, 0, std::max(0, track_len - 1)); break;
        case Field::Length: e.len = std::clamp(start.len + n, 0, kLengthMax); break;
        case Field::Velocity: e.vel = std::clamp(start.vel + n, 1, 127); break;
        default: break;
    }
    return e;
}

// ------------------------------------------------------------------------------------ commands

// A new note at (step, note): the track's TRIG bank gives its length and velocity.
inline Command add_cmd(int track, int step, int note) {
    Command c{};
    c.type = Cmd::EditNote;
    c.track = uint8_t(track);
    c.step = uint8_t(step);
    c.a = -1;
    c.param = int16_t(note);
    c.b = note_edit_b(-1, 0);
    return c;
}
// The finished gesture on a note that was `was` (at step `from`): only what changed is sent.
inline Command edit_cmd(int track, int from, const NoteData& was, const Edit& e) {
    Command c{};
    c.type = Cmd::EditNote;
    c.track = uint8_t(track);
    c.step = uint8_t(from);
    c.a = int16_t(e.step == from ? -1 : e.step);
    c.param = int16_t(e.note == was.note ? -1 : e.note);
    c.b = note_edit_b(e.len == was.len ? -1 : e.len, e.vel == was.vel ? 0 : e.vel);
    return c;
}
inline bool is_change(int from, const NoteData& was, const Edit& e) {
    return e.step != from || e.note != was.note || e.len != was.len || e.vel != was.vel;
}

// The in-key rows (the project's key, EngineView.key_root / key_scale; core/scales.hpp): a mask over
// the twelve pitch classes, bit 0 = C. A chromatic key marks every row.
inline uint16_t key_rows(const Model& m) { return key_mask(m.ev.key_root % 12, m.ev.key_scale); }
inline bool black_key(int note) {
    const int pc = ((note % 12) + 12) % 12;
    return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
}

}  // namespace kern::ui::roll
