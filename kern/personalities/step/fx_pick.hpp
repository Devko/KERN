// KERN STEP: the effect type picker on the pads (docs/concept/25-effects.md §5, FX4). While Q1 is
// held on a slot bank (INSERT 1 / 2 on SOUND, RETURN A-D and MASTER FX 1 / 2 on MASTER):
//
//   rows 1-7   a row a category (DELAY REVERB MOD DRIVE FILTER DYNAMICS SPECIAL), its types left
//              to right in the registry's order; a type the slot cannot hold stays dark
//   row 8      pad 1 BYPASS (the slot on or off, its settings kept), pad 8 OFF (STOCK on RETURN A-C)
//
// A tap loads the type (Cmd::FxSet, its defaults), lifting Q1 closes. The places come from the
// engine's catalogue (EngineView.fx_type_*), so a type added to the registry gets a pad with no
// edit here. Pure: host-tested in tests/test_surface_fx.cpp; fx_panel.cpp lights the pads.
#pragma once
#include <cstdint>

#include "../../ipc/fx_panel.hpp"
#include "../../ipc/views.hpp"

namespace kern::step::fxpick {

// The type on pad `pad`, -1 for none (row 8, a pad past a category's types).
inline int type_of_pad(const EngineView& v, int pad) {
    if (v.version < 45 || pad < 0 || pad >= 56) return -1;
    const int row = pad / 8, col = pad % 8;
    int n = 0;
    for (int t = 1; t < v.fx_types && t < kFxTypesMax; ++t) {
        if (v.fx_type_cat[t] != row) continue;
        if (n++ == col) return t;
    }
    return -1;
}

// The pad of type `type`, -1 for none (OFF, a ninth type of a category).
inline int pad_of_type(const EngineView& v, int type) {
    for (int pad = 0; pad < 56; ++pad)
        if (type_of_pad(v, pad) == type) return pad;
    return -1;
}

// Where a panel slot may hold a type: insert, return or master (fx_slot.hpp kFxInsert ...).
inline uint8_t where_of_slot(int s) { return fx_panel_is_insert(s) ? 1 : fx_panel_is_return(s) ? 2 : 4; }
inline bool allowed(const EngineView& v, int s, int type) {
    return type > 0 && type < v.fx_types && type < kFxTypesMax && (v.fx_type_where[type] & where_of_slot(s)) != 0;
}

}  // namespace kern::step::fxpick
