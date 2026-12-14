// KERN UI: the pad map, the screen's 8 x 8 picture of what each pad does now (BACKLOG UI22). On
// pages where the pads are a menu (MENU and its pages, MASTER, RESAMPLE's page) the player no longer
// has to guess which pad is SET LIST or JAM REC.
//
// Built from the control map's own sources, so it cannot drift from what a press does: which action
// a pad runs comes from the binding table (personalities/step/bindings.cpp, through step::lookup
// with the state the SurfaceView publishes: NOTE's drum layout, RESAMPLE's page, the held
// modifier), and where MENU's pages and projects sit from personalities/step/menu_pads.hpp, the
// header menu.cpp reads. The words for each action are this file's; tests/test_ui_pad_map.cpp
// fails when the table gains a pad action this file has no word for. No GL: host-tested.
#pragma once
#include <cstdint>
#include "ui/app/shift_map.hpp"
#include "ui/data/model.hpp"

namespace kern::ui {

// How a cell reads.
enum class PadTone : uint8_t {
    Empty,     // the pad does nothing here (an empty project slot, NAVIGATE's row 7)
    Item,      // a thing with an identity colour: project, pattern, set entry, chain slot
    Page,      // MENU: a page of the menu
    Action,    // a function: kill, loop, effect, MUTATE, NEW
    Record,    // JAM REC, RESAMPLE: record red
    Field,     // the whole binding plays one surface (keys, XY, levels): one block
    Greyed,    // there, but not available (RECOVER with nothing to recover)
};

struct PadCell {
    char name[32] = {};   // what the pad is: "SET LIST", "KILL LOW", "ECHO RISER", a project's name
    char sub[40] = {};    // fine print: what the held layer does ("CLEAR"), else the SHIFT layer
                          // ("SHIFT: LATCH"), else a detail ("SLOT 3", "VEL 127")
    PadTone tone = PadTone::Empty;
    uint8_t act = 0;      // step::Act of the plain press (0 none)
    uint8_t layer_act = 0;   // step::Act under the held layer (0: none, or no layer held)
    int8_t colour = -1;   // palette index of an Item, -1 none
    bool on = false;      // engaged: the open page or project, the pattern playing, a latched kill
    bool queued = false;  // waits for the launch line
    bool cursor = false;  // the jog points at it
    bool layer_dim = false;   // a layer is held and does nothing on this pad (DELETE / COPY, R3)
};

struct PadMap {
    Mode mode = Mode::StepSeq;
    Modifier layer = Modifier::None;
    char title[32] = {};   // "MENU · SET LIST", "MASTER", "MASTER · RESAMPLE"
    char note[128] = {};   // how the page works, one line
    PadCell cell[64];      // row 0 at the top, as the pads
    // The other layers that act on this mode's pads, for the foot line: the layer and its words on
    // the pads, each once ("DELETE" + "CLEAR, REMOVE").
    struct Layer { Modifier mod; char what[96]; };
    Layer layers[6];
    int nlayers = 0;
    // The holds that give these pads another meaning (a track's select button, a scene button, LAUNCH
    // 1 / 2, a step), listed in the foot after the layers: the key is what is held ("TRACK") and what
    // the pads then do ("LAUNCH ITS CLIP"). `active` marks the one held now.
    struct Hold { char key[24]; char what[64]; bool active; };
    Hold holds[4];
    int nholds = 0;
};

// The pads in mode `m` with `layer` held, as the SurfaceView says they are now.
void build_pad_map(const Model& md, Mode m, Modifier layer, PadMap& out);

// The pads are a menu whose page does not show them: MASTER (and RESAMPLE's page on it). The map comes
// up by itself when the pads turn into one. Not MENU: its pages lay the pads out themselves.
bool pads_are_menu(const SurfaceView& sv);
// A button is held that changes what the pads do and has no overlay of its own: a track select (clip
// launch), LAUNCH 1 / 2 (length, STEP / MATRIX), LAUNCH 4 / 5 (scene side). The map comes up after a
// short hold. Not a held step (the page under the map is the step's own), KNOBS, or a modifier.
bool pad_hold_active(const SurfaceView& sv);
// Changes whenever the pads change meaning (mode, MENU's page, RESAMPLE's page, NOTE's layout).
uint32_t pad_layout_key(const SurfaceView& sv);

// Cells that read the same (a Field over many pads: keys, XY) merge into one block, so the map
// shows one "XY FX" over rows 4-8 and not forty. Blocks are rectangles in reading order; every
// pad is in exactly one.
struct PadBlock { uint8_t col, row, w, h; };
int pad_blocks(const PadMap& m, PadBlock* out, int cap);

// The short caps word for a pad action (step::Act), "" when this file has none (the coverage test).
const char* pad_act_word(uint8_t act);

}  // namespace kern::ui
