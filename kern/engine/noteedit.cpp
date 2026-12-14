// KERN: the note grid's edit (docs/concept/29-note-grid.md, SQ15). One command changes one note's
// step, pitch, length or velocity, or adds the note, and is one undo step however many fields it
// touched, so a drag on the screen is one UNDO. Steps are the model (one note a step, 03 §3);
// the grid is a view on them.
#include <cstring>

#include "engine.hpp"

namespace kern {

void Engine::note_edit(const Command& c) {
    Project& p = *live_;
    if (c.track >= p.track_count || c.step >= kTrackSteps) return;
    const int t = c.track, src = c.step, pat = edit_pat(c.track);
    const int dst = c.a < 0 ? src : c.a;
    if (dst >= kTrackSteps || dst >= int(track_slot(p, pat, t).length)) return;   // past the end it would never play

    const Step from = step_get(p, pat, t, src);   // by value: a write below may take or free pages
    Step st = from;
    if (!st.trig()) step_make_trig(p, t, st);
    if (c.param >= 0) step_field_assign(st, StepField::Note, c.param);
    const int len = c.b & 0xFF, vel = (c.b >> 8) & 0x7F;
    if (len != 0xFF) step_field_assign(st, StepField::Length, len);
    if (vel != 0) step_field_assign(st, StepField::Velocity, vel);

    if (dst == src) {
        if (std::memcmp(&from, &st, sizeof st) == 0) return;
        if (!step_write(t, src, st)) return;
        undo_->begin_group(UndoLabel::Step);
        undo_->push_step(pat, t, src, from, st, frame_);
    } else {
        const Step over = step_get(p, pat, t, dst);   // what the note lands on
        if (!step_write(t, dst, st)) return;          // pool full: nothing changed
        const Step none{};
        step_write(t, src, none);                      // empty: frees its page, cannot fail
        undo_->begin_group(UndoLabel::Step);
        undo_->push_step(pat, t, dst, over, st, frame_);
        if (!from.empty()) undo_->push_step(pat, t, src, from, none, frame_);
    }
    used_dirty_ = true;
}

}  // namespace kern
