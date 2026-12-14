// KERN UI: the content of the held-modifier overlays (G4 SHIFT, G5 DELETE, G6 COPY, G7 SELECT,
// G8 EDIT, KNOBS), derived from the STEP control map's binding table (personalities/step/
// bindings.cpp, 08 §9), so an overlay cannot drift from what the panel does. The table is compiled
// into kern-ui itself (ui/app/bindings_link.cpp includes it), so a new or changed binding shows on
// the screen at the next build without a second list to edit. No GL: host-tested in test_ui_shift.
#pragma once
#include <cstdint>
#include "ipc/views.hpp"

namespace kern::ui {

// A held button that changes what other controls do. Each is one step::Mod of the table.
enum class Modifier : uint8_t { None, Shift, Delete, Copy, Select, Edit, Knobs, kCount };

// Where a control sits, as 08 §2 groups the panel (the inventory's order). Positions inside a
// group are not claimed: the overlay lists each group as one tray.
enum class Area : uint8_t {
    Pads, Launch, TrackRows, Qlinks, Modes, EditButtons, Tempo, Transport, Navigation, Crossfader, Other, kCount
};

struct ShiftLine {
    char control[24];     // as printed: "UNDO", "TRACK SELECT", "LAUNCH 4-5"
    char function[64];    // the binding's label, first letter capitalised
    uint8_t group;        // tier: 0 only in some modes (this one), 1 the STEP personality, 2 global (08 §4)
    bool fine;            // from a "<LAYER> = ..." note in a plain binding's label ("SHIFT = fine", G10)
    Area area;            // panel group of `first`
    uint8_t trig;         // step::Trig
    uint16_t first, last; // the Control range of the binding
    int16_t binding;      // index into step::bindings(): the row this line was made from
    uint64_t pads;        // the pads it covers when they are not the range first..last (bit n: pad n,
                          // row 0 at the top), 0 otherwise: from the row's pad columns (Binding::cols;
                          // CLIP's live layout, LV28, splits the matrix by column, not by run)
};

// The layer of `l` in mode `m`: every binding with that modifier whose modes include `m`, plus the
// "<NAME> = ..." notes of plain bindings (SHIFT: "page parameter; SHIFT = fine"). Grouped by tier
// (this mode only, the personality, global), each tier in table order. Returns the number written
// (at most `cap`).
int layer_lines(Modifier l, Mode m, ShiftLine* out, int cap);
inline int shift_lines(Mode m, ShiftLine* out, int cap) { return layer_lines(Modifier::Shift, m, out, cap); }

// What a plain press of pad n runs in mode m (a step::Act, as uint8_t; 0 none): the table's binding.
uint8_t pad_act(Mode m, int pad);
// The pads a binding over first..last with pad columns `cols` covers (bit n: pad n), 0 when it
// covers the whole range (cols 0xFF, or not pads).
uint64_t binding_pads(uint16_t first, uint16_t last, uint8_t cols);
// CLIP's live layout (LV28) is in the table: its pattern pads are some columns, the rest MASTER's
// kills, loops and effects. Nothing when the table gives CLIP's pads to the patterns whole.
bool clip_live_layout();

// The layer the control map reads first for what is held now (step_map.cpp: DELETE, COPY, SELECT,
// EDIT, KNOBS before SHIFT). Modifier::None when none of them is held.
Modifier held_layer(const SurfaceView& sv);

const char* layer_name(Modifier l);      // the printed button: "SHIFT", "DELETE", ...
// What the modifier button itself does, from its own plain binding ("Hold + target: clear");
// empty for SHIFT, whose own label only names it.
void layer_note(Modifier l, char* out, int cap);

Area area_of(uint16_t control);
const char* area_name(Area a);        // 08 §2's group name, caps: "LAUNCH COLUMN"

// The hand is on the line's control, as far as SurfaceView tells: a touched or turning Q-Link, a
// held track select, launch button, step or pattern pad, ARP, a peeked mode button, a held
// modifier. Buttons without a held state in the view (PLAY, UNDO, arrows ...) never are.
bool line_in_hand(const ShiftLine& l, const SurfaceView& sv);

// A control (or a range of them) and its trigger as printed on the panel. Pads limited to some
// columns (Binding::cols) read "COLUMNS 1-2" when they are whole columns, "COL 7-8 ROW 1-7" when not.
void control_label(uint16_t first, uint16_t last, uint8_t trig, char* out, int cap, uint8_t cols = 0xFF);

}  // namespace kern::ui
