// KERN UI: the clip matrix over PERFORM's lanes while CLIP is the mode (CL3, clip_matrix.cpp).
#pragma once
#include "ui/app/app.hpp"

namespace kern::ui {

// The matrix: eight patterns x the eight tracks of the bank, a cell launches its clip, a long press opens
// its follow sheet. PERFORM gives it the lanes' rect and shows it while CLIP is the mode (unless the
// LANES tab asked for the lanes: clip_matrix_wants_lanes, cleared when CLIP is left).
Widget* make_clip_matrix(Widget& parent);
bool clip_matrix_wants_lanes(Widget* matrix);
void clip_matrix_clear_lanes(Widget* matrix);
// The CLIPS tab at the lanes' head row's right end while CLIP is not the mode: presses CLIP.
Widget* make_clips_tab(Widget& parent);

}  // namespace kern::ui
