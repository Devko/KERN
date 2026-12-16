// The note grid's logic (app/roll_logic.hpp, SQ15): the geometry (steps along, notes up), the
// pitch window that holds a track's notes, what a finger on a note means (body, length handle, the
// empty cell, the lane's bars), the arithmetic of each drag and the command a finished gesture sends.
#include <cmath>
#include "tests/ui_check.hpp"
#include "ui/app/roll_logic.hpp"

using namespace kern;
using namespace kern::ui;
using namespace kern::ui::roll;

namespace {

constexpr int kT = 3;

// A track with notes: step, MIDI note, length index, velocity, micro.
struct N { int step, note, len, vel, micro; };

Model with_notes(const N* n, int count, int length = 16) {
    Model m{};
    m.engine = true;
    m.ev.version = kViewVersion;
    m.ev.track_count = 8;
    m.ev.selected_track = kT;
    m.ev.detail_flags = kDetailSteps | kDetailTrig;
    m.ev.tracks[kT].length = uint8_t(length);
    for (int i = 0; i < count; ++i) {
        m.ev.trig_mask64[kT] |= 1ull << n[i].step;
        m.ev.step_note64[n[i].step] = uint8_t(n[i].note);
        m.ev.step_length64[n[i].step] = uint8_t(n[i].len);
        m.ev.velocity64[kT][n[i].step] = uint8_t(n[i].vel);
        m.ev.step_micro64[n[i].step] = int8_t(n[i].micro);
        m.ev.step_prob64[n[i].step] = 100;
    }
    return m;
}

Geo grid() {
    Geo g;
    g.gx = 80;
    g.gw = 1200;
    g.gy = 152;
    g.row_h = 28;
    g.rows = 12;
    g.ly = g.gy + g.gh();
    g.lh = 100;
    g.vis = 16;
    g.x0 = 0;
    g.top = 72;
    return g;
}

}  // namespace

int main() {
    // ---------------------------------------------------------------- geometry
    {
        const Geo g = grid();
        UNEAR(g.colw(), 75, 1e-4);
        UNEAR(g.step_x(0), 80, 1e-4);
        UNEAR(g.step_x(4), 380, 1e-4);
        UCHECK(g.step_at(80) == 0 && g.step_at(154) == 0 && g.step_at(155) == 1 && g.step_at(1279) == 15);
        UNEAR(g.note_y(72), 152, 1e-4);
        UNEAR(g.note_y(71), 180, 1e-4);
        UCHECK(g.note_at(152) == 72 && g.note_at(179) == 72 && g.note_at(180) == 71);
        UCHECK(g.note_shown(72) && g.note_shown(61) && !g.note_shown(60) && !g.note_shown(73));
        UCHECK(g.in_grid(100, 200) && !g.in_grid(79, 200) && !g.in_grid(100, g.ly) && g.in_lane(100, g.ly));
        // Scrolled by half a step: the lines move with it.
        Geo s = g;
        s.x0 = 2.5f;
        UNEAR(s.step_x(2.5f), 80, 1e-4);
        UCHECK(s.step_at(80) == 2 && s.step_at(80 + 74) == 3);   // 2.5 .. 3.49: step 2 until 3.0 = +37.5
    }

    // ---------------------------------------------------------------- scrolling limits
    {
        UNEAR(max_x0(16, 16), 0, 1e-6);   // a track as long as the window never scrolls
        UNEAR(max_x0(64, 16), 48, 1e-6);
        UNEAR(clamp_x0(-3, 64, 16), 0, 1e-6);
        UNEAR(clamp_x0(99, 64, 16), 48, 1e-6);
        UNEAR(clamp_x0(5, 8, 16), 0, 1e-6);
        UCHECK(clamp_top(200, 12) == 127 && clamp_top(3, 12) == 11 && clamp_top(60, 12) == 60);
        // The playhead leaves the window: the next window of `vis` steps, clamped.
        UNEAR(x0_for_page(5, 64, 16), 0, 1e-6);
        UNEAR(x0_for_page(16, 64, 16), 16, 1e-6);
        UNEAR(x0_for_page(63, 64, 16), 48, 1e-6);
        UNEAR(x0_for_page(40, 40, 16), 24, 1e-6);   // the last window is the track's end
    }

    // ---------------------------------------------------------------- the pitch window
    {
        const N a[] = {{0, 36, 4, 100, 0}, {4, 48, 4, 100, 0}};
        const Model m = with_notes(a, 2);
        // Centred on the range 36..48 (42): 12 rows from 48 down to 37 would lose the 36; the window
        // is centred, not forced to hold everything.
        UCHECK(fit_top(m, kT, 16, 12) == 42 + 6);
        const Model e = with_notes(nullptr, 0);
        UCHECK(fit_top(e, kT, 16, 12) == 66);   // empty: around middle C
        const N lo[] = {{0, 2, 4, 100, 0}};
        UCHECK(fit_top(with_notes(lo, 1), kT, 16, 12) == 11);   // never below 0
        // Showing a note: just far enough, a row to spare.
        UCHECK(top_to_show(72, 12, 66) == 72);
        UCHECK(top_to_show(72, 12, 75) == 76);
        UCHECK(top_to_show(72, 12, 50) == 60);   // 49..60: the note a row above the bottom
        UCHECK(top_to_show(72, 12, 127) == 127);
    }

    // ---------------------------------------------------------------- reading a note
    {
        const N a[] = {{2, 60, 6, 80, -5}};
        const Model m = with_notes(a, 1);
        const NoteData n = read_note(m, kT, 2);
        UCHECK(n.on && n.note == 60 && n.len == 6 && n.vel == 80 && n.micro == -5);
        Model locked = m;
        locked.ev.lock_mask64[kT] = 1ull << 2;
        UCHECK(read_note(locked, kT, 2).locked);
        UCHECK(!read_note(m, kT, 2).locked);
        UCHECK(!read_note(m, kT, 3).on && !read_note(m, kT, 200).on);
        // Without the step detail the note is a trig at the track's middle (the view carries no pitch).
        Model old = m;
        old.ev.detail_flags = 0;
        const NoteData o = read_note(old, kT, 2);
        UCHECK(o.on && o.vel == 80 && o.len == 4);
        UNEAR(length_in_steps(4, 0, 16), 1, 1e-6);
        UNEAR(length_in_steps(kLengths - 1, 6, 16), 10, 1e-6);   // to the end: 16 - 6
    }

    // ---------------------------------------------------------------- lengths
    {
        UCHECK(length_index_for(1.0f) == 4);       // 1 step
        UCHECK(length_index_for(0.0f) == 0);       // 1/8
        UCHECK(length_index_for(0.6f) == 2);       // 1/2 (0.5) is nearer than 3/4
        UCHECK(length_index_for(2.4f) == 6);       // 2 steps rather than 3
        UCHECK(length_index_for(2.6f) == 7);
        UCHECK(length_index_for(500.f) == kLengthMax);   // never the infinite one
        for (int i = 0; i <= kLengthMax; ++i) UCHECK(length_index_for(length_steps(i)) == i);
    }

    // ---------------------------------------------------------------- hit testing
    {
        const N a[] = {{0, 70, 6, 100, 0}, {4, 70, 4, 100, 0}, {8, 65, 2, 100, 12}, {9, 66, 4, 100, 0}};
        const Model m = with_notes(a, 4);
        const Geo g = grid();
        const float hw = 28, mw = 8, sl = 6;
        // Step 0, note 70: x 80..230 (2 steps), y 208..236 (note 70 is two rows under 72).
        const float y70 = g.note_y(70) + 14;
        Hit h = hit_note(m, g, kT, 16, 100, y70, hw, mw, sl);
        UCHECK(h.zone == Zone::Body && h.step == 0);
        h = hit_note(m, g, kT, 16, 215, y70, hw, mw, sl);
        UCHECK(h.zone == Zone::Handle && h.step == 0);   // the right 28 px
        UCHECK(hit_note(m, g, kT, 16, 235, y70, hw, mw, sl).zone == Zone::None);
        // A finger a few px above or below the row still finds it; further it does not.
        UCHECK(hit_note(m, g, kT, 16, 100, g.note_y(70) - 4, hw, mw, sl).step == 0);
        UCHECK(hit_note(m, g, kT, 16, 100, g.note_y(70) - 10, hw, mw, sl).zone == Zone::None);
        // A note one step long at 75 px is wide enough for a handle (>= 42 px); at the widest zoom out
        // (18.75 px a step) it is body only.
        Geo wide = g;
        wide.vis = 64;
        const Rect r = note_rect(wide, 4, 0, 70, 4, 16, mw);
        UNEAR(r.w, 18.75, 1e-3);
        UCHECK(hit_note(m, wide, kT, 16, r.r() - 2, wide.note_y(70) + 10, hw, mw, sl).zone == Zone::Body);
        // Micro-timing moves the note: step 8 at +12 ticks is half a step to the right.
        const Rect r8 = note_rect(g, 8, 12, 65, 2, 16, mw);
        UNEAR(r8.x, g.step_x(8.5f), 1e-3);
        // A later step wins where two notes of one row overlap (step 0 is 4 steps long, step 2 starts in it).
        const N ov[] = {{0, 70, 8, 100, 0}, {2, 70, 4, 100, 0}};
        const Model mo = with_notes(ov, 2);
        UCHECK(hit_note(mo, g, kT, 16, g.step_x(1.5f), y70, hw, mw, sl).step == 0);
        UCHECK(hit_note(mo, g, kT, 16, g.step_x(2.5f), y70, hw, mw, sl).step == 2);
        // Between two rows the nearer note is taken: step 9's note is one row over step 8's.
        UCHECK(hit_note(m, g, kT, 16, g.step_x(9.2f), g.note_y(66) + 14, hw, mw, sl).step == 9);
        UCHECK(hit_note(m, g, kT, 16, g.step_x(8.6f), g.note_y(65) + 14, hw, mw, sl).step == 8);
        // A note outside the window's rows is not there.
        Geo hi = g;
        hi.top = 90;
        UCHECK(hit_note(m, hi, kT, 16, 100, hi.note_y(70) + 14, hw, mw, sl).zone == Zone::None);
        // Past the track's length nothing is hit.
        UCHECK(hit_note(m, g, kT, 4, g.step_x(8.2f), g.note_y(65) + 14, hw, mw, sl).zone == Zone::None);
    }

    // ---------------------------------------------------------------- the lane
    {
        const N a[] = {{0, 60, 4, 100, 0}, {1, 62, 4, 60, 0}, {8, 64, 4, 30, 0}};
        const Model m = with_notes(a, 3);
        const Geo g = grid();
        UCHECK(lane_note(m, g, kT, 16, g.step_x(0.5f) + 5, 40) == 0);
        UCHECK(lane_note(m, g, kT, 16, g.step_x(1.5f) - 5, 40) == 1);
        UCHECK(lane_note(m, g, kT, 16, g.step_x(4.5f), 40) == -1);   // nothing within reach
        UCHECK(lane_note(m, g, kT, 16, g.step_x(8.5f) + 39, 40) == 8);
        UCHECK(velocity_at(g, g.ly) == 127);
        UCHECK(velocity_at(g, g.ly + g.lh) == 1);
        UCHECK(velocity_at(g, g.ly - 50) == 127 && velocity_at(g, g.ly + g.lh + 50) == 1);
        UCHECK(std::abs(velocity_at(g, g.ly + g.lh / 2) - 64) <= 1);
    }

    // ---------------------------------------------------------------- the drags
    {
        const Geo g = grid();
        const Edit s{4, 60, 4, 100};
        // A body drag: whole steps and notes, rounded to the nearest.
        Edit e = move_edit(s, 0, 0, g, 16);
        UCHECK(e == s);
        e = move_edit(s, 74, -28, g, 16);   // right a step, up a row
        UCHECK(e.step == 5 && e.note == 61 && e.len == 4 && e.vel == 100);
        e = move_edit(s, -40, 40, g, 16);   // left half a step (rounds to one), down 1.4 rows
        UCHECK(e.step == 3 && e.note == 59);
        e = move_edit(s, -9999, 9999, g, 16);   // inside the track and 0..127
        UCHECK(e.step == 0 && e.note == 0);
        e = move_edit(s, 9999, -9999, g, 16);
        UCHECK(e.step == 15 && e.note == 127);
        // The length: the table's nearest to the length it would have; the handle dragged left
        // past the note's start gives the shortest.
        const Edit l{2, 60, 6, 100};   // 2 steps
        UCHECK(length_edit(l, 0, g, 16).len == 6);
        UCHECK(length_edit(l, 75, g, 16).len == 7);        // 3 steps
        UCHECK(length_edit(l, 150, g, 16).len == 8);       // 4
        UCHECK(length_edit(l, -75, g, 16).len == 4);       // 1
        UCHECK(length_edit(l, -9999, g, 16).len == 0);     // 1/8
        UCHECK(length_edit(l, 9999, g, 16).len == kLengthMax);
        // An "infinite" note dragged: from its length to the end.
        const Edit inf{4, 60, kLengths - 1, 100};
        UCHECK(length_edit(inf, 0, g, 16).len == length_index_for(12));   // 16 - 4 steps
        // The band's fields.
        UCHECK(field_edit(s, Field::Pitch, 3, 16).note == 63 && field_edit(s, Field::Pitch, 99, 16).note == 127);
        UCHECK(field_edit(s, Field::Step, -9, 16).step == 0 && field_edit(s, Field::Step, 99, 16).step == 15);
        UCHECK(field_edit(s, Field::Length, 99, 16).len == kLengthMax && field_edit(s, Field::Length, -99, 16).len == 0);
        UCHECK(field_edit(s, Field::Velocity, 99, 16).vel == 127 && field_edit(s, Field::Velocity, -999, 16).vel == 1);
        UCHECK(field_edit(s, Field::Micro, 5, 16) == s);   // MICRO is a nudge of its own, not an Edit
    }

    // ---------------------------------------------------------------- the commands
    {
        // A new note: just its place; the track's TRIG bank gives the rest.
        const Command a = add_cmd(kT, 5, 64);
        UCHECK(a.type == Cmd::EditNote && a.track == kT && a.step == 5 && a.param == 64 && a.a == -1);
        UCHECK((a.b & 0xFF) == 0xFF && ((a.b >> 8) & 0x7F) == 0);
        // A finished gesture sends what changed and nothing else.
        const NoteData was = [] { NoteData n; n.on = true; n.note = 60; n.len = 4; n.vel = 100; return n; }();
        Command c = edit_cmd(kT, 4, was, Edit{4, 60, 4, 100});
        UCHECK(c.a == -1 && c.param == -1 && (c.b & 0xFF) == 0xFF && ((c.b >> 8) & 0x7F) == 0);
        UCHECK(!is_change(4, was, Edit{4, 60, 4, 100}));
        c = edit_cmd(kT, 4, was, Edit{7, 62, 6, 90});
        UCHECK(c.step == 4 && c.a == 7 && c.param == 62 && (c.b & 0xFF) == 6 && ((c.b >> 8) & 0x7F) == 90);
        UCHECK(is_change(4, was, Edit{7, 60, 4, 100}) && is_change(4, was, Edit{4, 61, 4, 100}) &&
               is_change(4, was, Edit{4, 60, 5, 100}) && is_change(4, was, Edit{4, 60, 4, 99}));
        UCHECK(note_edit_b(-1, 0) == 0xFF && note_edit_b(3, 127) == (3 | 127 << 8) && note_edit_b(3, 999) == (3 | 127 << 8));
    }

    // ---------------------------------------------------------------- the key
    {
        Model m{};
        m.ev.key_root = 9;     // A
        m.ev.key_scale = 1;    // MINOR
        const uint16_t k = key_rows(m);
        UCHECK(k >> 9 & 1u && k >> 11 & 1u && k >> 0 & 1u && !(k >> 1 & 1u) && !(k >> 8 & 1u));   // A B C in, A# G# out
        m.ev.key_scale = 8;    // CHROMATIC
        UCHECK(key_rows(m) == 0xFFF);
        UCHECK(black_key(1) && black_key(61) && !black_key(60) && !black_key(64) && black_key(70));
    }

    // ---------------------------------------------------------------- STEP SEQ twice (NG1)
    {
        RollOpenKey k;
        SurfaceView sv{};
        sv.mode = Mode::StepSeq;
        sv.last_control = uint16_t(Control::kControlCount);
        UCHECK(k.update(sv) == RollOpenKey::None);                 // the first view only records
        auto press = [&](Control c) { sv.last_control = uint16_t(c); ++sv.press_seq; return k.update(sv); };
        UCHECK(press(Control::StepSeq) == RollOpenKey::Toggle);    // already STEP SEQ: the second press
        UCHECK(k.update(sv) == RollOpenKey::None);                 // the same press is not seen twice
        UCHECK(press(Control::StepSeq) == RollOpenKey::Toggle);    // and again closes
        UCHECK(press(Control::Pad0) == RollOpenKey::None);         // a pad is not a page button
        sv.shift = 1;
        UCHECK(press(Control::StepSeq) == RollOpenKey::Leave);     // SHIFT + STEP SEQ: the settings page
        sv.shift = 0;
        sv.knob_page = 3;
        k.update(sv);
        UCHECK(press(Control::StepSeq) == RollOpenKey::Leave);     // a latched settings page: the press closes it
        sv.knob_page = 0;
        sv.edit = 1;
        k.update(sv);
        sv.edit = 0;
        UCHECK(press(Control::StepSeq) == RollOpenKey::Leave);     // the sound editor: the press leaves it
        sv.mode = Mode::Clip;
        UCHECK(press(Control::Clip) == RollOpenKey::Leave);        // another mode closes the grid
        sv.mode = Mode::StepSeq;
        UCHECK(press(Control::StepSeq) == RollOpenKey::Leave);     // from CLIP: the first press only changes mode
        UCHECK(press(Control::StepSeq) == RollOpenKey::Toggle);    // the second opens
    }

    return uitest_result("test_ui_roll");
}
