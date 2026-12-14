// KERN UI: names as values. POLYWERK's PRESET knob picks one of its factory presets; the engine's
// ParamView.text holds 11 characters (kNameLen 12) and the names run longer ("STACCATO STRINGS"),
// so the screen reads the whole name from core/polywerk_presets.inc by the knob's index (the pages
// call nothing in core/params.cpp; kern-ui links it only for the demo's machine catalogue). draw_value_name sets such a name where a number would stand,
// inside its cell: one line, or two, shrunk to fit, an ellipsis as the last resort.
#pragma once
#include "ui/data/model.hpp"
#include "ui/kit/gfx.hpp"

namespace kern::ui {

// The whole preset name when track `track`'s parameter `param` is POLYWERK's PRESET (and the
// engine's text agrees with it), else nullptr: the value is a number or a short word.
const char* value_name(const Model& m, int track, int param, float value, const char* text);

// `s` in kSansBold within max_w: one line at `size` when it fits; else, with size2 > 0, two lines
// at size2 (split at the space nearest the middle); a line still too wide shrinks (down to
// type.fit_squeeze) and then ends in an ellipsis. `baseline` is the last line's.
void draw_value_name(Gfx& g, float x, float baseline, float max_w, float size, float size2, NVGcolor c, const char* s);

}  // namespace kern::ui
