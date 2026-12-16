// The pad map (ui/app/pad_map.hpp, BACKLOG UI22): every pad names what the control map does with a
// press there. Checked: each pad action of the binding table has words (a new pad binding fails
// here until pad_map.cpp names it); MENU's pages, projects, set entries and sections sit where
// menu_pads.hpp puts them; MASTER's and CLIP's pads name the kill, loop, effect (perf_slot_of_pad,
// clip_master_pad) the surface plays; a held layer shows the table's own answer (DELETE + an effect:
// nothing, R3); the blocks cover every pad once; the map comes by itself only where the pads are a menu.
#include <cstdio>
#include <cstring>
#include "core/settings.hpp"
#include "personalities/step/bindings.hpp"
#include "personalities/step/menu_pads.hpp"
#include "personalities/step/step_map.hpp"
#include "tests/ui_check.hpp"
#include "ui/app/pad_map.hpp"
#include "ui/app/perform_bank.hpp"

using namespace kern;
using namespace kern::ui;

namespace {

constexpr Mode kModes[] = {Mode::StepSeq, Mode::Matrix, Mode::Note, Mode::Clip, Mode::XyFx,
                           Mode::Mixer, Mode::Master, Mode::Menu, Mode::Navigate};
constexpr Modifier kLayers[] = {Modifier::None, Modifier::Shift, Modifier::Delete, Modifier::Copy, Modifier::Select, Modifier::Edit};

Model& model() {
    static Model m;
    return m;
}

void reset(Model& m, Mode mode) {
    m = Model{};
    m.engine = true;
    m.ev.version = kViewVersion;
    m.ev.track_count = 8;
    for (int t = 0; t < 8; ++t) std::snprintf(m.ev.tracks[t].name, sizeof m.ev.tracks[t].name, "TRK%d", t + 1);
    m.ev.proj_current = 255;
    m.ev.setlist_pos = m.ev.setlist_next = 255;
    m.sv.mode = m.sv.peek = mode;
}

void name_project(Model& m, int i, const char* name) {
    std::snprintf(m.ev.proj[i].name, sizeof m.ev.proj[i].name, "%s", name);
    m.ev.proj_count = uint8_t(i + 1 > m.ev.proj_count ? i + 1 : m.ev.proj_count);
}

bool is(const PadCell& c, const char* name) { return !std::strcmp(c.name, name); }

// Each pad action the table binds, under a layer the map shows or a page state it reads, has words.
void test_coverage() {
    int n = 0;
    const step::Binding* t = step::bindings(n);
    for (int i = 0; i < n; ++i) {
        const step::Binding& b = t[i];
        if (!is_pad(b.first) || b.trig != step::Trig::Press) continue;
        const step::Mod md = b.mod;
        if (md != step::Mod::None && md != step::Mod::Shift && md != step::Mod::Delete && md != step::Mod::Copy &&
            md != step::Mod::Select && md != step::Mod::Edit && md != step::Mod::DrumLayout && md != step::Mod::ResamplePage)
            continue;   // holds of a pad's context (a scene, a step), the browser: not the map's
        if (!pad_act_word(uint8_t(b.act))[0])
            std::fprintf(stderr, "no pad map word for the pad action of \"%s\" (pad_map.cpp pad_act_word)\n", b.label);
        UCHECK(pad_act_word(uint8_t(b.act))[0] != 0);
    }
}

// Every cell's action is the table's, the blocks partition the 64 pads, in every mode and layer.
void test_every_mode() {
    Model& m = model();
    for (Mode mode : kModes)
        for (Modifier l : kLayers) {
            reset(m, mode);
            static PadMap pm;
            build_pad_map(m, mode, l, pm);
            for (int p = 0; p < 64; ++p) {
                const step::Mod none = step::Mod::None;
                const step::Binding* b = step::lookup(Control(uint16_t(Control::Pad0) + p), step::Trig::Press, mode, &none, 1);
                UCHECK(pm.cell[p].act == (b ? uint8_t(b->act) : 0));
            }
            PadBlock blk[64];
            const int nb = pad_blocks(pm, blk, 64);
            int cover[64] = {};
            for (int i = 0; i < nb; ++i)
                for (int r = 0; r < blk[i].h; ++r)
                    for (int c = 0; c < blk[i].w; ++c) ++cover[(blk[i].row + r) * 8 + blk[i].col + c];
            for (int p = 0; p < 64; ++p) UCHECK(cover[p] == 1);
            UCHECK(pm.title[0] != 0);
            if (mode == Mode::Matrix) UCHECK(std::strstr(pm.title, "MATRIX") && std::strstr(pm.title, "EDIT STEPS"));
            if (mode == Mode::Clip) UCHECK(std::strstr(pm.title, "CLIP") && std::strstr(pm.title, "LAUNCH"));
            if (mode == Mode::Navigate) UCHECK(std::strstr(pm.title, "NAVIGATE") && std::strstr(pm.title, "ARRANGE"));
            if (mode == Mode::XyFx) UCHECK(std::strstr(pm.title, "SHIFT + NAVIGATE") && std::strstr(pm.title, "XY"));
            if (mode == Mode::Matrix) UCHECK(std::strstr(pm.note, "EDIT STEPS") && std::strstr(pm.note, "TRACK ROWS"));
        }
}

void test_menu() {
    namespace mp = step::mpads;
    Model& m = model();
    static PadMap pm;
    reset(m, Mode::Menu);
    name_project(m, 0, "WAREHOUSE 4AM");
    name_project(m, 1, "NIGHT DRIVE");
    name_project(m, 2, "ACID TEST");
    m.ev.proj_current = 1;
    m.sv.menu_page = mp::kPageProject;
    m.sv.proj_cursor = 2;
    build_pad_map(m, Mode::Menu, Modifier::None, pm);
    UCHECK(is(pm.cell[0], "PROJECTS") && pm.cell[0].on && pm.cell[0].tone == PadTone::Page);
    UCHECK(pm.cell[1].name[0] == 0 && pm.cell[1].tone == PadTone::Empty);   // the pad PERSONALITY had: dropped
    UCHECK(is(pm.cell[2], "SETTINGS") && !pm.cell[2].on);
    UCHECK(is(pm.cell[3], "AKAI MPC"));
    UCHECK(is(pm.cell[mp::kPadSetList], "SET LIST"));
    UCHECK(is(pm.cell[mp::kPadDemo], "DEMO"));
    UCHECK(is(pm.cell[mp::kPadRecover], "RECOVER") && pm.cell[mp::kPadRecover].tone == PadTone::Greyed);
    UCHECK(is(pm.cell[mp::kPadNew], "NEW"));
    UCHECK(is(pm.cell[mp::kListPad0], "WAREHOUSE 4AM") && pm.cell[mp::kListPad0].tone == PadTone::Item);
    UCHECK(pm.cell[mp::kListPad0 + 1].on && !pm.cell[mp::kListPad0].on);    // the open project
    UCHECK(pm.cell[mp::kListPad0 + 2].cursor);                               // the jog's
    UCHECK(pm.cell[mp::kListPad0 + 3].tone == PadTone::Empty);
    UCHECK(is(pm.cell[56], "TRACK") && is(pm.cell[63], "PROJECT"));       // row 8: FIND's categories (WM6)
    UCHECK(!std::strcmp(pm.title, "MENU \xC2\xB7 PROJECTS"));
    // The foot: COPY + a project adds it to the set list.
    bool copy = false, del = false;
    for (int i = 0; i < pm.nlayers; ++i) {
        copy |= pm.layers[i].mod == Modifier::Copy && std::strstr(pm.layers[i].what, "ADD TO SET LIST");
        del |= pm.layers[i].mod == Modifier::Delete && std::strstr(pm.layers[i].what, "REMOVE");
    }
    UCHECK(copy && !del);   // DELETE removes set entries: on SET LIST, not here
    // COPY held: a project says what COPY does to it; the page pads do nothing (menu.cpp menu_set_edit).
    build_pad_map(m, Mode::Menu, Modifier::Copy, pm);
    UCHECK(!std::strcmp(pm.cell[mp::kListPad0].sub, "ADD TO SET LIST") && !pm.cell[mp::kListPad0].layer_dim);
    UCHECK(pm.cell[0].layer_dim);

    // RECOVER on offer: an action, queued.
    m.ev.recovery = 1;
    build_pad_map(m, Mode::Menu, Modifier::None, pm);
    UCHECK(pm.cell[mp::kPadRecover].tone == PadTone::Action && pm.cell[mp::kPadRecover].queued);

    // SET LIST: the entries, the open one on, a missing one greyed.
    m.sv.menu_page = mp::kPageSetList;
    m.ev.setlist_count = 3;
    std::snprintf(m.ev.setlist_name[0], kProjectNameLen, "NIGHT DRIVE");
    std::snprintf(m.ev.setlist_name[1], kProjectNameLen, "OLD JAM 2019");
    std::snprintf(m.ev.setlist_name[2], kProjectNameLen, "ACID TEST");
    m.ev.setlist_missing = 1u << 1;
    m.ev.setlist_pos = 0;
    m.ev.setlist_next = 2;
    m.sv.setlist_cursor = 2;
    build_pad_map(m, Mode::Menu, Modifier::None, pm);
    UCHECK(is(pm.cell[mp::kPadSetList], "SET LIST") && pm.cell[mp::kPadSetList].on && !pm.cell[0].on);
    UCHECK(is(pm.cell[mp::kListPad0], "NIGHT DRIVE") && pm.cell[mp::kListPad0].on);
    UCHECK(pm.cell[mp::kListPad0 + 1].tone == PadTone::Greyed && !std::strcmp(pm.cell[mp::kListPad0 + 1].sub, "MISSING"));
    UCHECK(!std::strcmp(pm.cell[mp::kListPad0 + 2].sub, "NEXT") && pm.cell[mp::kListPad0 + 2].cursor);
    UCHECK(pm.cell[mp::kListPad0 + 3].tone == PadTone::Empty);
    UCHECK(!std::strcmp(pm.title, "MENU \xC2\xB7 SET LIST"));
    bool del_here = false;
    for (int i = 0; i < pm.nlayers; ++i)
        del_here |= pm.layers[i].mod == Modifier::Delete && std::strstr(pm.layers[i].what, "REMOVE");
    UCHECK(del_here);

    m.sv.menu_page = mp::kPageFind;
    build_pad_map(m, Mode::Menu, Modifier::None, pm);
    UCHECK(std::strstr(pm.title, "FIND") && std::strstr(pm.note, "ROW 8"));

    // SETTINGS: row 2 the sections, the open one on, rows 3-7 nothing.
    m.sv.menu_page = mp::kPageSettings;
    m.sv.settings_section = 2;
    build_pad_map(m, Mode::Menu, Modifier::None, pm);
    for (int s = 0; s < settings::kSections; ++s) UCHECK(is(pm.cell[mp::kSectionPad0 + s], settings::section_name(s)));
    UCHECK(pm.cell[mp::kSectionPad0 + 2].on && !pm.cell[mp::kSectionPad0].on);
    UCHECK(pm.cell[16].tone == PadTone::Empty);
}

void test_master() {
    Model& m = model();
    static PadMap pm;
    reset(m, Mode::Master);
    m.ev.kills = 0b101;
    m.ev.perf_fx = uint8_t(step::perf_slot_of_pad(11));
    m.ev.perf_target_fx = m.ev.perf_fx;
    m.ev.jam_state = 1;
    build_pad_map(m, Mode::Master, Modifier::None, pm);
    // WM10: CLIP's live shape. Row 1: JAM REC in column 1, kills in columns 3-5; row 2 the loops in
    // columns 3-6; columns 7-8 rows 1-7 the effects; row 3 columns 3-4 MUTATE and GEN; no XY.
    UCHECK(is(pm.cell[0], "JAM REC") && pm.cell[0].tone == PadTone::Record && pm.cell[0].on);
    UCHECK(!std::strcmp(pm.cell[0].sub, "SHIFT: STOP"));
    UCHECK(is(pm.cell[2], "KILL LOW") && pm.cell[2].on && !pm.cell[3].on && pm.cell[4].on);
    UCHECK(!std::strcmp(pm.cell[2].sub, "SHIFT: LATCH"));
    UCHECK(is(pm.cell[10], "LOOP 1 BAR") && is(pm.cell[13], "LOOP 8 BARS"));
    for (int r = 0; r < 7; ++r) {
        UCHECK(is(pm.cell[r * 8 + 6], perf_name(step::perf_slot_of_pad(8 + r))));
        UCHECK(is(pm.cell[r * 8 + 7], perf_name(step::perf_slot_of_pad(15 + r))));
    }
    UCHECK(pm.cell[30].on && !pm.cell[38].on);   // MASTER pad index 11: column 7 row 4
    UCHECK(is(pm.cell[6], "LP SWEEP") && is(pm.cell[55], "BUILD"));   // MORPH (13) is the crossfader
    UCHECK(is(pm.cell[18], "MUTATE") && is(pm.cell[19], "GEN"));
    UCHECK(!std::strcmp(pm.cell[18].sub, "SHIFT: EVERY TRACK"));
    UCHECK(pm.cell[1].tone == PadTone::Empty && pm.cell[24].tone == PadTone::Empty && pm.cell[63].tone == PadTone::Empty);
    for (int p = 0; p < 64; ++p) UCHECK(!is(pm.cell[p], "XY FX"));
    // SHIFT held: the kills and effects latch.
    build_pad_map(m, Mode::Master, Modifier::Shift, pm);
    UCHECK(!std::strcmp(pm.cell[2].sub, "LATCH") && !pm.cell[2].layer_dim);
    UCHECK(!std::strcmp(pm.cell[0].sub, "STOP"));
    // DELETE held: only MUTATE and GEN revert; the effects do nothing (R3).
    build_pad_map(m, Mode::Master, Modifier::Delete, pm);
    UCHECK(!std::strcmp(pm.cell[18].sub, "REVERT") && !std::strcmp(pm.cell[19].sub, "REVERT"));
    UCHECK(pm.cell[6].layer_dim && pm.cell[2].layer_dim);
    // RESAMPLE's page (SHIFT + MASTER, knob page 11): row 3 columns 3-4 take and drop.
    m.sv.knob_page = 11;
    build_pad_map(m, Mode::Master, Modifier::None, pm);
    UCHECK(is(pm.cell[18], "RESAMPLE") && pm.cell[18].tone == PadTone::Record);
    UCHECK(is(pm.cell[19], "DROP TAKE"));
    UCHECK(!std::strcmp(pm.title, "MASTER \xC2\xB7 RESAMPLE"));
}

void test_clip() {
    Model& m = model();
    static PadMap pm;
    reset(m, Mode::Clip);
    m.ev.pattern = 1;
    m.ev.queued_pattern = 8;
    build_pad_map(m, Mode::Clip, Modifier::None, pm);
    if (!clip_live_layout()) return;   // the table gives CLIP's pads to the patterns whole
    UCHECK(pm.cell[0].tone == PadTone::Item && is(pm.cell[0], m.pattern_name(0)));
    UCHECK(pm.cell[8].on && is(pm.cell[8], m.pattern_name(1)));     // column 1 row 2: A2
    UCHECK(pm.cell[1].queued && is(pm.cell[1], m.pattern_name(8)));  // column 2 row 1: B1
    UCHECK(!std::strcmp(pm.cell[0].sub, "SHIFT: NOW"));
    for (int p = 0; p < 64; ++p) {
        const int mp = step::clip_master_pad(p);
        if (mp >= 8 && mp < 22) UCHECK(is(pm.cell[p], perf_name(step::perf_slot_of_pad(mp))));
    }
    UCHECK(is(pm.cell[2], "KILL LOW") && is(pm.cell[10], "LOOP 1 BAR"));
    UCHECK(is(pm.cell[18], "MUTATE") && is(pm.cell[19], "GEN"));
    // DELETE: patterns clear, effects do nothing.
    build_pad_map(m, Mode::Clip, Modifier::Delete, pm);
    UCHECK(!std::strcmp(pm.cell[0].sub, "CLEAR"));
    UCHECK(pm.cell[6].layer_dim);
}

void test_program_map() {
    Model& m = model();
    reset(m, Mode::Note);
    m.sv.held_scene = m.sv.held_track = m.sv.held_slot = 255;
    m.sv.note_layout = 1;
    m.sv.xpm_map = 1;
    m.sv.xpm_upper = 1;
    std::memset(m.ev.xpm_notes, 255, sizeof m.ev.xpm_notes);
    for (int i = 0; i < 8; ++i) m.ev.xpm_notes[16*i] = uint8_t(36+i);
    PadMap pm;
    const auto key = pad_layout_key(m.sv);
    for (int i = 0; i < 8; ++i) {
        m.sv.xpm_page = uint8_t(i / 4);
        const int pad = (i & 2 ? 24 : 56) + (i & 1 ? 4 : 0);
        build_pad_map(m, Mode::Note, Modifier::None, pm);
        char name[] = "A01";
        name[0] += char(i);
        UCHECK(is(pm.cell[pad], name));
        UCHECK(pm.cell[pad].act == uint8_t(step::Act::KeyPad) && pm.cell[pad+1].tone == PadTone::Empty);
        UCHECK(std::strstr(pm.note, i < 4 ? "UP" : "DOWN") && !std::strstr(pm.note, "TRACK"));
        build_pad_map(m, Mode::Note, Modifier::Delete, pm);
        UCHECK(pm.cell[pad].layer_act == uint8_t(step::Act::RecErase));
        UCHECK(!pm.cell[pad+1].layer_act);
    }
    UCHECK(key != pad_layout_key(m.sv));
    m.sv.peek = Mode::StepSeq;
    build_pad_map(m, Mode::StepSeq, Modifier::None, pm);
    UCHECK(pm.cell[24].act == uint8_t(step::Act::StepPad) && is(pm.cell[56], "E01"));
    m.sv.xpm_audition = 1;
    build_pad_map(m, Mode::StepSeq, Modifier::None, pm);
    UCHECK(is(pm.cell[24], "G01") && pm.cell[24].act == uint8_t(step::Act::KeyPad));
    m.sv.xpm_map = 2;
    m.sv.note_octave = 3;
    build_pad_map(m, Mode::StepSeq, Modifier::None, pm);
    UCHECK(std::strstr(pm.title, "CHROMATIC") && !std::strcmp(pm.cell[56].sub, "MIDI 48"));
    UCHECK(!std::strcmp(pm.cell[48].sub, "MIDI 53"));
}

void test_when() {
    SurfaceView sv{};
    sv.mode = sv.peek = Mode::Menu;
    UCHECK(!pads_are_menu(sv));   // MENU's pages are their own pages: the map only on MODE
    const uint32_t k0 = pad_layout_key(sv);
    sv.menu_page = 4;
    UCHECK(pad_layout_key(sv) != k0);   // SET LIST: another layout for a pinned map
    sv.mode = sv.peek = Mode::Master;
    UCHECK(pads_are_menu(sv));
    const uint32_t k1 = pad_layout_key(sv);
    sv.knob_page = 11;
    UCHECK(pad_layout_key(sv) != k1);   // RESAMPLE's page
    for (Mode m : {Mode::StepSeq, Mode::Matrix, Mode::Note, Mode::Clip, Mode::XyFx, Mode::Mixer, Mode::Navigate}) {
        sv.mode = sv.peek = m;
        UCHECK(!pads_are_menu(sv));   // playing pages: only on MODE
    }
}

}  // namespace

int main() {
    test_coverage();
    test_every_mode();
    test_menu();
    test_master();
    test_clip();
    test_program_map();
    test_when();
    return uitest_result("test_ui_pad_map");
}
