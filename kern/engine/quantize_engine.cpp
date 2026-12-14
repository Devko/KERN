// KERN engine: QUANTIZE and HUMANIZE of a recorded track (SQ17, core/quantize.hpp). An edit of the
// playing pattern's steps, one undo step however many tracks it touched.
#include "../core/quantize.hpp"
#include "engine.hpp"

namespace kern {

void Engine::quantize_command(const Command& c) {
    Project& p = *live_;
    const bool all = c.track == 255;
    if (!all && c.track >= p.track_count) return;
    const bool quant = c.type == Cmd::Quantize;
    // Humanize draws from the clock, so each press gives another take; a test passes none.
    const uint32_t seed = uint32_t(frame_) * 2654435761u + uint32_t(edit_seq_);
    int moved = 0, tracks = 0;
    bool grouped = false;
    for (int t = all ? 0 : c.track; t < (all ? p.track_count : c.track + 1); ++t) {
        TrackPattern& tp = tp_scratch_;
        track_get(p, edit_pat(t), t, tp);
        const TrackPattern before = tp;
        const int n = quant ? quantize_pattern(tp, c.a, c.b, c.step, c.param)
                            : humanize_pattern(tp, c.a, c.b, seed + uint32_t(t) * 40503u, c.step, c.param);
        if (n == 0) continue;
        if (!track_put(p, edit_pat(t), t, tp)) {
            pool_full_toast();
            continue;
        }
        track_get(p, edit_pat(t), t, tp);   // what the pool held
        if (!grouped) undo_->begin_group(UndoLabel::Quantize);
        grouped = true;
        undo_->push_track_pattern(edit_pat(t), t, before, tp);
        moved += n;
        ++tracks;
    }
    if (!grouped) {
        toast("%s: nothing to change", quant ? "QUANTIZE" : "HUMANIZE");
        return;
    }
    used_dirty_ = true;
    toast("%s: %d notes, %d track%s: UNDO restores", quant ? "QUANTIZE" : "HUMANIZE", moved, tracks, tracks == 1 ? "" : "s");
}

}  // namespace kern
