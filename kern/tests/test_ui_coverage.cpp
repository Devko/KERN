// UI coverage (docs/reviews/2026-12-14-ui-coverage.md): a feature the panel has must be on the screen.
// Two checks that fail when someone adds one without the other:
//
//  1. Pad overlay (ui/app/pad_map.cpp): every pad binding of the control map's table (bindings.cpp,
//     press, any mode, any modifier or hold) shows in the pad map in the state that triggers it: the
//     plain press in the cell, a held layer (SHIFT, DELETE, COPY, SELECT, EDIT) in the cell's fine
//     print, a hold (a track's select button, a scene button, LAUNCH 1 / 2, a step) or a page state
//     (drum layout, RESAMPLE's page) the same way. A new pad binding with a hold the map does not
//     know fails here. The three holds that own the main area while they are up (the effect type
//     picker, the visualizer, the machine browser) are listed with the file that draws them.
//  2. Q-Link pages (ui/app/routing.hpp knob_target): every KnobPage of the control map has a screen
//     target, so the strip names what the eight Q-Links turn instead of falling back to the track's.
#include <cstdio>
#include <cstring>
#include "ipc/controls.hpp"
#include "personalities/step/bindings.hpp"
#include "personalities/step/layouts.hpp"
#include "personalities/step/menu_pads.hpp"
#include "personalities/step/step_map.hpp"
#include "tests/ui_check.hpp"
#include "ui/app/knobs.hpp"
#include "ui/app/pad_map.hpp"
#include "ui/app/routing.hpp"

using namespace kern;
using namespace kern::ui;

namespace {

constexpr Control P(int n) { return Control(uint16_t(Control::Pad0) + n); }

// A model with something on every list a pad can point at, so no cell is empty for want of content.
void seed(Model& m, Mode mode) {
    m = Model{};
    m.engine = true;
    m.ev.version = kViewVersion;
    m.ev.track_count = 8;
    for (int t = 0; t < 8; ++t) std::snprintf(m.ev.tracks[t].name, sizeof m.ev.tracks[t].name, "TRK%d", t + 1);
    m.ev.proj_current = 255;
    m.ev.setlist_pos = m.ev.setlist_next = 255;
    for (int i = 0; i < 4; ++i) std::snprintf(m.ev.proj[i].name, sizeof m.ev.proj[i].name, "PROJECT %d", i + 1);
    m.ev.proj_count = 4;
    m.ev.setlist_count = 4;
    for (int i = 0; i < 4; ++i) std::snprintf(m.ev.setlist_name[i], kProjectNameLen, "PROJECT %d", i + 1);
    m.ev.chain_len = 16;
    for (int i = 0; i < 16; ++i) m.ev.chain[i] = uint8_t(i);
    m.sv.mode = m.sv.peek = mode;
}

// The held layer a table modifier stands for; None for holds and states.
Modifier layer_of(step::Mod md) {
    switch (md) {
    case step::Mod::Shift: return Modifier::Shift;
    case step::Mod::Delete: return Modifier::Delete;
    case step::Mod::Copy: return Modifier::Copy;
    case step::Mod::Select: return Modifier::Select;
    case step::Mod::Edit: return Modifier::Edit;
    default: return Modifier::None;
    }
}

// Puts the model in the state a table modifier needs; false when it is not a state the map draws.
bool put_state(Model& m, step::Mod md) {
    switch (md) {
    case step::Mod::None: case step::Mod::Shift: case step::Mod::Delete: case step::Mod::Copy: case step::Mod::Select:
    case step::Mod::Edit: return true;
    case step::Mod::DrumLayout: m.sv.note_layout = 1; return true;
    case step::Mod::ResamplePage: m.sv.knob_page = 11; return true;
    case step::Mod::Gen: m.sv.gen = 1; m.ev.gen_dial[kSpineDialSections] = 5; return true;   // pad_map.cpp gen_cell
    case step::Mod::HoldLength: m.sv.held_launch = 1; return true;
    case step::Mod::HoldScene: m.sv.held_scene = 0; return true;
    case step::Mod::HoldStep: m.sv.held_steps = 1; return true;
    case step::Mod::HoldTrack: m.sv.held_track = 0; return true;
    case step::Mod::HoldSlot: m.sv.held_slot = 0; return true;
    default: return false;
    }
}

// The holds that own the screen's main area while they are up: the pad map does not draw them, their
// own sheet does (and says so on its first line). Name the file when adding one.
bool own_screen(step::Mod md) {
    return md == step::Mod::FxPick      // ui/app/fx_view.cpp: the type grid in the pads' places
        || md == step::Mod::Viz         // ui/app/viz_view.cpp: the visualizer itself
        || md == step::Mod::Browse;     // ui/app/preset_sheet.cpp: the browser's categories and machines
}

const char* modname(step::Mod md) {
    static const char* const n[] = {"None", "Delete", "Copy", "Select", "HoldLength", "HoldScene", "HoldTap", "HoldNote",
                                    "HoldStep", "HoldTrack", "Shift", "HoldArp", "HoldPattern", "Edit", "HoldKnobs",
                                    "HoldRepeat", "Browse", "DrumLayout", "HoldVary", "HoldSlot", "ResamplePage",
                                    "HoldPerf", "FxPick", "Viz", "SampleEditPage", "Gen"};
    return unsigned(md) < sizeof n / sizeof n[0] ? n[unsigned(md)] : "?";
}

// Every pad binding shows in the map.
void test_pad_bindings() {
    static Model m;
    static PadMap pm;
    int n = 0;
    const step::Binding* t = step::bindings(n);
    int checked = 0;
    for (int i = 0; i < n; ++i) {
        const step::Binding& b = t[i];
        if (!is_pad(b.first) || b.trig != step::Trig::Press) continue;
        if (own_screen(b.mod)) continue;
        for (int mi = 0; mi < 9; ++mi) {
            const Mode mode = Mode(mi);
            if (!(b.modes & step::mode_bit(mode))) continue;
            seed(m, mode);
            if (!put_state(m, b.mod)) {
                std::fprintf(stderr, "no pad map state for the hold \"%s\" (pad_map.cpp pad_mods): %s\n", modname(b.mod), b.label);
                UCHECK(false);
                continue;
            }
            // MENU's set list pages show their entries only on their page.
            if (b.act == step::Act::SetListRemove) m.sv.menu_page = step::mpads::kPageSetList;
            build_pad_map(m, mode, layer_of(b.mod), pm);
            bool shown = false;
            for (int p = int(b.first) - int(Control::Pad0); p <= int(b.last) - int(Control::Pad0) && !shown; ++p) {
                if (!((b.cols >> (p % 8)) & 1u)) continue;
                const PadCell& c = pm.cell[p];
                if (layer_of(b.mod) == Modifier::None) shown = c.act == uint8_t(b.act) && (c.name[0] || c.tone == PadTone::Field);
                else shown = c.layer_act == uint8_t(b.act);
            }
            if (!shown)
                std::fprintf(stderr, "pad binding not in the pad map: mode %d, %s, act %d, \"%s\"\n", mi, modname(b.mod), int(b.act), b.label);
            UCHECK(shown);
            if (!pad_act_word(uint8_t(b.act))[0]) std::fprintf(stderr, "no pad map word for \"%s\" (pad_map.cpp pad_act_word)\n", b.label);
            UCHECK(pad_act_word(uint8_t(b.act))[0] != 0);
            ++checked;
        }
    }
    UCHECK(checked > 80);
}

// Holds list in the foot of the modes they work in; the one held is marked active.
void test_holds() {
    static Model m;
    static PadMap pm;
    seed(m, Mode::Clip);
    build_pad_map(m, Mode::Clip, Modifier::None, pm);
    bool track = false;
    for (int i = 0; i < pm.nholds; ++i) track |= !std::strcmp(pm.holds[i].key, "TRACK") && !pm.holds[i].active;
    UCHECK(track);
    m.sv.held_track = 2;
    build_pad_map(m, Mode::Clip, Modifier::None, pm);
    track = false;
    for (int i = 0; i < pm.nholds; ++i) track |= !std::strcmp(pm.holds[i].key, "TRACK") && pm.holds[i].active;
    UCHECK(track);
    UCHECK(std::strstr(pm.cell[0].sub, "TRK3") != nullptr);   // column 1, the held track's clip
    seed(m, Mode::Mixer);
    build_pad_map(m, Mode::Mixer, Modifier::None, pm);
    bool scene = false;
    for (int i = 0; i < pm.nholds; ++i) scene |= !std::strcmp(pm.holds[i].key, "SCENE A / B");
    UCHECK(scene);
    m.sv.held_scene = 1;
    build_pad_map(m, Mode::Mixer, Modifier::None, pm);
    UCHECK(!std::strcmp(pm.cell[0].name, "SCENE 1") && !std::strcmp(pm.cell[7].name, "SCENE 8") && std::strstr(pm.cell[0].sub, "SIDE B"));
}

// NOTE's layouts say what each pad plays (LV39, LV40).
void test_layouts() {
    static Model m;
    static PadMap pm;
    for (int l = 0; l < step::kLayoutCount; ++l) {
        seed(m, Mode::Note);
        m.sv.note_layout = uint8_t(l);
        build_pad_map(m, Mode::Note, Modifier::None, pm);
        UCHECK(pm.cell[0].name[0] != 0);
        if (l >= step::kLayChords) UCHECK(pm.note[0] != 0);
    }
    seed(m, Mode::Note);
    m.sv.note_layout = step::kLayVelocity;
    build_pad_map(m, Mode::Note, Modifier::None, pm);
    UCHECK(!std::strcmp(pm.cell[56].name, "VEL 8") && !std::strcmp(pm.cell[39].name, "VEL 127"));   // bottom left: level 1; top of a block
    m.sv.note_layout = step::kLayProgression;
    build_pad_map(m, Mode::Note, Modifier::None, pm);
    UCHECK(!std::strcmp(pm.cell[56].name, "I") && !std::strcmp(pm.cell[60].name, "I7") && !std::strcmp(pm.cell[57].name, "V"));
}

// Every Q-Link page of the control map has a screen target and names its first knob.
void test_knob_pages() {
    static Model m;
    for (int page = 0; page < step::kKnobPages; ++page) {
        seed(m, Mode::StepSeq);
        m.sv.knob_page = uint8_t(page);
        m.sv.fx_bank = 0;
        m.sv.perf_held = 1;
        const KnobTarget t = knob_target(m.sv);
        const bool own = page == 0;   // the track's own bank is the default
        if (!own && t == KnobTarget::TrackParams)
            std::fprintf(stderr, "knob page %d has no screen target (ui/app/routing.hpp knob_target, knobs.hpp knob_info)\n", page);
        UCHECK(own || t != KnobTarget::TrackParams);
        bool named = false;
        for (int k = 0; k < 8; ++k) named |= knob_info(m, k, -1).name[0] != 0;
        if (!named && page != 0 && page != 6 && page != 14) std::fprintf(stderr, "knob page %d names no knob\n", page);
        UCHECK(named || page == 0 || page == 6 || page == 14);   // those three need a track, a held step, a slot in the view
    }
}

}  // namespace

int main() {
    test_pad_bindings();
    test_holds();
    test_layouts();
    test_knob_pages();
    return uitest_result("test_ui_coverage");
}
