// KERN UI: the effect slots on the screen (docs/concept/25-effects.md §6, FX5). What SOUND's insert
// rows, MIXER's returns and the type sheet share: a slot's type and category from the engine's
// catalogue (EngineView v45: fx_type, fx_type_cat, fx_knob), the small picture of an effect, and the
// type sheet itself (fx_view.cpp).
#pragma once
#include "ipc/fx_panel.hpp"
#include "ipc/views.hpp"
#include "ui/app/app.hpp"

namespace kern::ui {

// The engine publishes the slots (EngineView v45).
inline bool fx_view_ok(const EngineView& v) { return v.version >= 45; }

// Panel slot s's category (0 DELAY .. 6 SPECIAL), -1 for OFF. A STOCK return draws its stock
// effect: A the delay, B the reverb, C the chorus.
inline int fx_slot_category(const EngineView& v, int s) {
    if (s < 0 || s >= kFxPanelAll) return -1;
    const int t = fx_type_at(v, s);
    if (t == 0) return fx_panel_has_stock(s) ? (s == kFxPanelReturnA ? 0 : s == kFxPanelReturnA + 1 ? 1 : 2) : -1;
    if (t >= kFxTypesMax || t >= v.fx_types || v.fx_type_cat[t] == kFxNoCategory) return -1;
    return v.fx_type_cat[t];
}
inline bool fx_slot_bypassed(const EngineView& v, int s) { return s >= 0 && s < kFxPanelAll && fx_bypass_at(v, s); }
inline bool fx_slot_refused(const EngineView& v, int s) { return s >= 0 && s < kFxPanelAll && fx_refused_at(v, s); }
// The slot's short name on a row: "A", "B" .., "FX 1"; the inserts "1", "2".
inline const char* fx_slot_letter(int s) {
    static const char* const k[kFxPanelAll] = {"1", "2", "A", "B", "C", "D", "FX 1", "FX 2", "1", "2"};
    return s >= 0 && s < kFxPanelAll ? k[s] : "";
}
// The category's names, as the pads' rows (fx_pick.hpp).
inline const char* fx_category_name(int c) {
    static const char* const k[kFxCategories] = {"DELAY", "REVERB", "MOD", "DRIVE", "FILTER", "DYNAMICS", "SPECIAL"};
    return c >= 0 && c < kFxCategories ? k[c] : "";
}
// The category's hue: the pads' (personalities/step/fx_panel.cpp kCatHue), so a screen row and its
// pad row agree.
inline int fx_category_hue(int c) {
    static const int k[kFxCategories] = {8, 10, 4, 0, 2, 15, 13};
    return c >= 0 && c < kFxCategories ? k[c] : 0;
}

// The small picture of an effect in r, from its category and its knobs' values (EngineView.fx_knob[s],
// Q2-Q7 = k[1..6]): echo taps for a delay (TIME spaces them, FDBK fades them), a decay for a reverb,
// two swept voices for MOD, the transfer curve for DRIVE, a response for FILTER, the gain curve for
// DYNAMICS, a staircase for SPECIAL; OFF a flat rule. Ink lines on the ground, as SOUND's plots.
void draw_fx_picture(Gfx& g, const Rect& r, int category, const ParamView* k, NVGcolor ink, NVGcolor dim);

// The type sheet: the pads' picker on the screen (8 x 8: rows 1-7 the categories, row 8 BYPASS and OFF).
// A tap on a type loads it into slot s (Cmd::FxSet); it opens from a tap on a slot's TYPE and shows
// itself while Q1 is held on a slot bank (SurfaceView.fx_picker), closing when Q1 lifts.
Widget* make_fx_sheet(Widget& parent);
void open_fx_sheet_widget(Widget* sheet, int slot);

}  // namespace kern::ui
