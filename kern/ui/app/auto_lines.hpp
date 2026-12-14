// KERN UI: the song automation lines on CHAIN (SQ14a, docs/concept/27-song-automation.md, auto_lines.cpp).
#pragma once
#include "ui/app/app.hpp"

namespace kern::ui {

// The lines: a lane of the song's knobs under the chain's blocks, on the same columns (a slot's line is
// as wide as its block), over the project's table. `scroll_x` is the chain row's scroll in blocks.
// While off only the head row's tab (AUTOMATION) takes touch; PATTERNS in the same place goes back.
Widget* make_auto_lines(Widget& parent, const float* scroll_x);
// The row the lanes share with the chain's blocks: x of slot 0 is row_x - scroll * pitch.
void auto_lines_place(Widget* w, float row_x, float pitch);
bool auto_lines_on(Widget* w);

}  // namespace kern::ui
