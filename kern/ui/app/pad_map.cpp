// KERN UI: the pad map's content (pad_map.hpp). Which action each pad runs comes from the binding
// table through step::lookup; this file only finds words for it, and names the things the pads
// point at (projects, patterns, effects) from the views.
#include "ui/app/pad_map.hpp"
#include "core/spine.hpp"
#include "personalities/step/layouts.hpp"
#include <cstdio>
#include <cstring>
#include "core/settings.hpp"
#include "ipc/controls.hpp"
#include "personalities/step/bindings.hpp"
#include "personalities/step/find.hpp"
#include "personalities/step/menu_pads.hpp"
#include "personalities/step/step_map.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/perform_bank.hpp"
#include "ui/app/routing.hpp"

namespace kern::ui {
namespace {

using step::Act;
using step::Mod;

constexpr Control P(int n) { return Control(uint16_t(Control::Pad0) + n); }

// Copies, cut to fit (names from the views fit; a long label from the table is cut, the cell fits it).
template <std::size_t N>
void put(char (&out)[N], const char* s) {
    std::size_t i = 0;
    for (; s && s[i] && i + 1 < N; ++i) out[i] = s[i];
    out[i] = 0;
}

// Caps copy (the panel prints caps; names from the views are already caps, labels from the table
// are not).
template <std::size_t N>
void put_caps(char (&out)[N], const char* s) {
    std::size_t i = 0;
    for (; s && s[i] && i + 1 < N; ++i) out[i] = (s[i] >= 'a' && s[i] <= 'z') ? char(s[i] - 32) : s[i];
    out[i] = 0;
}

Mod layer_mod(Modifier l) {
    switch (l) {
    case Modifier::Shift: return Mod::Shift;
    case Modifier::Delete: return Mod::Delete;
    case Modifier::Copy: return Mod::Copy;
    case Modifier::Select: return Mod::Select;
    case Modifier::Edit: return Mod::Edit;
    case Modifier::Knobs: return Mod::HoldKnobs;
    default: return Mod::None;
    }
}

bool resample_page(const SurfaceView& sv, Mode m) { return m == Mode::Master && sv.knob_page == 11; }
bool drum_layout(const SurfaceView& sv, Mode m) { return m == Mode::Note && !sv.xpm_map && sv.note_layout == 1; }

// The holds and states, apart from the layers, that give pads another meaning (step_map.cpp
// collect_mods): LAUNCH 1 / 2 held (the length of a step page), a scene button held (pads 1-8 are the
// stored scenes), steps held (the keys set their note), a track's select button held (CLIP's pattern
// pads launch that track's clip). The effect type picker, the visualizer and the machine browser own
// the screen's main area while they are up (fx_view.cpp, viz_view.cpp, preset_sheet.cpp): the map
// has no word for them.
bool length_held(const SurfaceView& sv, Mode m) { return (sv.held_launch & 3u) && (m == Mode::StepSeq || m == Mode::Matrix); }
bool scene_held(const SurfaceView& sv) { return sv.held_scene != 255; }
bool steps_held(const SurfaceView& sv) { return sv.held_steps != 0 || sv.held_steps64 != 0; }
bool track_held(const SurfaceView& sv) { return sv.held_track != 255; }
bool slot_held(const SurfaceView& sv) { return sv.held_slot < kChainLen; }   // NAVIGATE's chain slot, empty or not (SQ18)

// The modifiers the control map tries for a pad press in mode m with `layer` held, in its order
// (step_map.cpp collect_mods): the held layer, the holds, the page states, SHIFT, then the plain press.
int pad_mods(const SurfaceView& sv, Mode m, Modifier layer, Mod* out, bool with_none = true) {
    int n = 0;
    if (sv.gen) out[n++] = Mod::Gen;   // PS3 (50): the GEN panel owns the pads, before any held layer
    const Mod lm = layer_mod(layer);
    if (lm != Mod::None && lm != Mod::Shift) out[n++] = lm;
    if (length_held(sv, m)) out[n++] = Mod::HoldLength;
    if (scene_held(sv)) out[n++] = Mod::HoldScene;
    if (drum_layout(sv, m)) out[n++] = Mod::DrumLayout;
    if (steps_held(sv)) out[n++] = Mod::HoldStep;
    if (track_held(sv)) out[n++] = Mod::HoldTrack;
    if (slot_held(sv)) out[n++] = Mod::HoldSlot;
    if (sv.xpm_audition) out[n++] = Mod::Browse;
    if (resample_page(sv, m)) out[n++] = Mod::ResamplePage;
    if (lm == Mod::Shift) out[n++] = Mod::Shift;
    if (with_none) out[n++] = Mod::None;
    return n;
}

const step::Binding* pad_binding(const SurfaceView& sv, Mode m, Modifier layer, int pad) {
    Mod mods[int(Mod::kCount)];
    const int n = pad_mods(sv, m, layer, mods);
    const auto* b = step::lookup(P(pad), step::Trig::Press, m, mods, n);
    // Browser auditions temporarily take over plain pads even in STEP SEQ.
    if (sv.xpm_audition && b && (b->act == Act::BrowsePad || b->mod == Mod::None)) {
        const Mod none = Mod::None;
        return step::lookup(P(pad), step::Trig::Press, Mode::Note, &none, 1);
    }
    return b;
}

// A project's colour on the pads (menu.cpp project_hue): its first pattern with content.
int project_colour(const ProjectEntry& e) {
    int p = 0;
    while (p < kPatterns && !(e.used_mask & (1u << p))) ++p;
    return e.colour[p < kPatterns ? p : 0] % 16;
}

bool same_name(const char* a, const char* b) { return std::strncmp(a, b, kProjectNameLen) == 0; }

// ---------------------------------------------------------------- MENU

void menu_cell(const Model& md, int pad, PadCell& c) {
    namespace mp = step::mpads;
    const EngineView& ev = md.ev;
    const SurfaceView& sv = md.sv;
    const int page = sv.menu_page;
    if (pad < mp::kListPad0) {   // row 1: the pages and the project actions
        static const char* const kPage[mp::kPages] = {"PROJECTS", "", "SETTINGS", "AKAI MPC", "SET LIST"};
        const int pg = mp::page_of_pad(pad);
        if (pg >= 0) {
            put(c.name, kPage[pg]);
            c.tone = PadTone::Page;
            c.on = pg == page;
            if (pg == mp::kPageMpc) put(c.sub, page == mp::kPageMpc ? "AGAIN: SWITCH TO MPC" : "PRESS TWICE");
        } else if (pad == mp::kPadDemo) {
            put(c.name, "DEMO");
            put(c.sub, "NEW FROM THE DEMO");
            c.tone = PadTone::Action;
            c.cursor = sv.proj_armed == 5;
        } else if (pad == mp::kPadRecover) {
            put(c.name, "RECOVER");
            put(c.sub, ev.recovery ? "THE LAST AUTOSAVE" : "NOTHING TO RECOVER");
            c.tone = ev.recovery ? PadTone::Action : PadTone::Greyed;
            c.queued = ev.recovery;   // waits to be taken
            c.cursor = sv.proj_armed == 3;
        } else if (pad == mp::kPadNew) {
            put(c.name, "NEW");
            put(c.sub, "EMPTY PROJECT");
            c.tone = PadTone::Action;
            c.cursor = sv.proj_armed == 2;
        }
        return;
    }
    if (page == mp::kPageSettings && sv.settings_section == settings::kPads && pad >= mp::kTestPad0) {   // PAD TEST
        put(c.name, "TEST");
        put(c.sub, "HIT");
        c.tone = PadTone::Item;
        return;
    }
    const int i = pad - mp::kListPad0;
    if (pad >= mp::kFindCatPad0 && page != mp::kPageSettings) {   // row 8: FIND's categories (WM6)
        const int k = pad - mp::kFindCatPad0;
        if (k >= step::find::kCats) return;
        put(c.name, step::find::kCatName[k]);
        put(c.sub, "FIND");
        c.tone = PadTone::Page;
        c.on = page == mp::kPageFind && k == sv.find_cat;
        return;
    }
    if (page == mp::kPageFind) {   // FIND: the category's functions, again = go there
        step::find::Item it;
        if (!step::find::find_item(ev, sv.find_cat, pad - mp::kFindItemPad0, it)) return;
        put(c.name, it.name);
        put(c.sub, it.path);
        c.tone = it.go != step::find::kNoGo ? PadTone::Action : PadTone::Item;
        c.cursor = pad - mp::kFindItemPad0 == sv.find_cursor;
        return;
    }
    if (i >= mp::kListPads) return;
    if (page == mp::kPageSettings) {
        const int s = pad - mp::kSectionPad0;
        if (s < 0 || s >= settings::kSections) return;
        put(c.name, settings::section_name(s));
        c.tone = PadTone::Page;
        c.on = s == sv.settings_section;
        return;
    }
    if (page == mp::kPageSetList) {
        if (i >= ev.setlist_count || i >= kSetListMax) return;
        put(c.name, ev.setlist_name[i]);
        c.tone = PadTone::Item;
        for (int k = 0; k < ev.proj_count && k < kProjectListMax; ++k)
            if (same_name(ev.proj[k].name, ev.setlist_name[i])) c.colour = int8_t(project_colour(ev.proj[k]));
        c.on = i == ev.setlist_pos;
        c.cursor = i == sv.setlist_cursor;
        c.queued = ev.proj_queued && ev.proj_queued_setlist && same_name(ev.setlist_name[i], ev.proj_queued_name);
        if ((ev.setlist_missing >> i) & 1u) { put(c.sub, "MISSING"); c.tone = PadTone::Greyed; }
        else if (i == ev.setlist_next && i != ev.setlist_pos) put(c.sub, "NEXT");
        else std::snprintf(c.sub, sizeof c.sub, "%d", i + 1);
        return;
    }
    // PROJECT, AKAI MPC (menu.cpp: a project pad there points at the project, as on PROJECT)
    if (i >= ev.proj_count || i >= kProjectListMax) return;
    put(c.name, ev.proj[i].name);
    c.tone = PadTone::Item;
    c.colour = int8_t(project_colour(ev.proj[i]));
    c.on = i == ev.proj_current;
    c.cursor = page == mp::kPageProject && i == sv.proj_cursor;
    c.queued = ev.proj_queued && same_name(ev.proj[i].name, ev.proj_queued_name);
    if (c.on) put(c.sub, ev.project_dirty ? "OPEN, NOT SAVED" : "OPEN");
}

// ---------------------------------------------------------------- MASTER, CLIP's columns 3-8

// MASTER pad index mp (0-24; step_map.hpp clip_master_pad / master_live_pad place them on the pads).
void master_cell(const Model& md, Act a, int mp, PadCell& c) {
    const EngineView& ev = md.ev;
    switch (a) {
    case Act::KillPad: {
        static const char* const kBand[3] = {"KILL LOW", "KILL MID", "KILL HIGH"};
        if (mp < 0 || mp > 2) return;
        put(c.name, kBand[mp]);
        c.tone = PadTone::Action;
        c.on = (ev.kills >> mp) & 1u;
        break;
    }
    case Act::LoopPad: {
        static const char* const kLoop[4] = {"LOOP 1 BAR", "LOOP 2 BARS", "LOOP 4 BARS", "LOOP 8 BARS"};
        const int k = mp - 4;
        if (k < 0 || k > 3) return;
        put(c.name, kLoop[k]);
        c.tone = PadTone::Action;
        c.on = ev.looper_state >= 2 && ev.looper_bars == (1 << k);
        c.queued = ev.looper_state == 1 && ev.looper_bars == (1 << k);
        put(c.sub, "AGAIN: LEAVE");
        break;
    }
    case Act::PerfPad: {
        const int slot = step::perf_slot_of_pad(mp);
        put(c.name, perf_name(slot));
        c.tone = PadTone::Action;
        c.on = ev.perf_fx == slot;
        c.queued = ev.perf_target_fx == slot && ev.perf_fx != slot;   // gliding in
        break;
    }
    case Act::JamRec:
        put(c.name, "JAM REC");
        c.tone = PadTone::Record;
        c.on = ev.jam_state == 1;
        break;
    case Act::Mutate: case Act::Gen:
        put(c.name, a == Act::Mutate ? "MUTATE" : "GEN");
        c.tone = PadTone::Action;
        c.on = ev.version >= 32 && ev.vary_kind == (a == Act::Mutate ? 1 : 2);
        if (c.on) put(c.sub, "PUSH: KEEP");
        break;
    case Act::LockPad:   // SQ9a: the sound kept in scene 8
        put(c.name, "LOCK");
        c.tone = PadTone::Action;
        c.on = ev.version >= 58 && ev.lock_on;
        put(c.sub, c.on ? "AGAIN: SWAP" : "KEEP THE SOUND");
        break;
    case Act::LiveRndPad: {
        put(c.name, "LIVE RND");
        c.tone = PadTone::Action;
        const int t = ev.version >= 53 && ev.selected_track < kMaxTracks ? int(ev.selected_track) : 0;
        c.on = ev.version >= 53 && ev.live_rnd[t] != 0;
        put(c.sub, "SHIFT: ALL");
        break;
    }
    case Act::EuclidPad:
        put(c.name, "EUCLID");
        c.tone = PadTone::Action;
        put(c.sub, "HOLD + Q1-Q3");
        break;
    case Act::Resample:
        put(c.name, "RESAMPLE");
        c.tone = PadTone::Record;
        c.on = ev.rs_state >= 2;
        c.queued = ev.rs_state == 1;
        break;
    case Act::ResampleDrop:
        put(c.name, "DROP TAKE");
        c.tone = PadTone::Action;
        break;
    case Act::InLoop: {   // the input looper (SM19): record, play, overdub
        put(c.name, "INPUT LOOP");
        c.tone = PadTone::Record;
        c.on = ev.version >= 47 && ev.il_state >= 2;
        c.queued = ev.version >= 47 && ev.il_state == 1;
        static const char* const kSub[5] = {"AGAIN: ARM", "AGAIN: CANCEL", "AGAIN: PLAY", "AGAIN: OVERDUB", "AGAIN: PLAY"};
        if (ev.version >= 47) put(c.sub, kSub[ev.il_state < 5 ? ev.il_state : 0]);
        break;
    }
    case Act::InLoopUndo:
        put(c.name, "LOOP UNDO");
        c.tone = PadTone::Action;
        put(c.sub, "SHIFT: REDO");
        break;
    case Act::InLoopMute:
        put(c.name, "LOOP MUTE");
        c.tone = PadTone::Action;
        c.on = ev.version >= 47 && (ev.il_flags & kInLoopFlagMuted);
        break;
    case Act::Throw:   // WM16: the selected track's delay send while held
        put(c.name, "THROW");
        c.tone = PadTone::Action;
        put(c.sub, "HOLD: INTO THE DELAY");
        break;
    default: break;
    }
}

// ---------------------------------------------------------------- the rest

void pattern_cell(const Model& md, int pat, PadCell& c) {
    put(c.name, md.pattern_name(pat));
    c.tone = PadTone::Item;
    c.colour = int8_t(md.pattern_colour(pat) % 16);
    c.on = pat == md.ev.pattern;
    c.queued = pat == md.ev.queued_pattern;
    if (md.pattern_named(pat)) pattern_label(c.sub, sizeof c.sub, pat);
}

void nav_cell(const Model& md, int pad, PadCell& c) {
    const SurfaceView& sv = md.sv;
    const EngineView& ev = md.ev;
    const int row = pad / 8, col = pad % 8;
    if (row < 4) {   // the chain's slots
        const int slot = sv.chain_scroll + pad;
        if (slot >= ev.chain_len || slot >= kChainLen) return;
        pattern_cell(md, ev.chain[slot], c);
        c.on = ev.chain_on && slot == ev.chain_pos;
        c.queued = false;
        std::snprintf(c.sub, sizeof c.sub, "SLOT %d", slot + 1);
        return;
    }
    if (row < 6) {   // the bank of 16 LEFT / RIGHT picks
        pattern_cell(md, sv.pattern_bank * 16 + (row - 4) * 8 + col, c);
        return;
    }
    if (row == 7 && col == 0) {
        put(c.name, "CHAIN ON / OFF");
        c.tone = PadTone::Action;
        c.on = ev.chain_on;
    }
}

const char* mixer_page_name(int p) {
    static const char* const n[8] = {"LEVEL", "PAN", "SEND A", "SEND B", "SEND C", "SEND D", "GROUP", "CHOKE"};
    return n[p >= 0 && p < 8 ? p : 0];
}

// NOTE's other layouts (LV39, LV40): what each pad plays, from the same tables the control map uses
// (layouts.hpp). Rows count from the bottom, as the layouts do. Returns false for KEYS (a Field).
bool layout_cell(const SurfaceView& sv, int pad, PadCell& c) {
    const int l = sv.note_layout, rfb = 7 - pad / 8, col = pad % 8;
    if (l < step::kLayChords) return false;
    c.tone = PadTone::Item;
    if (l == step::kLayChords) return false;   // keys, each one the root of the track's CHORD: one field
    if (step::layout_levels(l)) {
        const int i = step::level_index(rfb, col);
        if (l == step::kLayVelocity) std::snprintf(c.name, sizeof c.name, "VEL %d", step::level_velocity(i));
        else if (l == step::kLayTune) std::snprintf(c.name, sizeof c.name, "%+d ST", step::level_semitones(i));
        else std::snprintf(c.name, sizeof c.name, "%s %d%%", l == step::kLayFilter ? "CUT" : "DECAY", int(step::level_value(i) * 100.f + .5f));
        std::snprintf(c.sub, sizeof c.sub, "LEVEL %d", i + 1);
        return true;
    }
    if (l == step::kLayProgression) {
        // The progression's numeral for the column (its name, split at the spaces), a 7 on the right half.
        const char* nm = step::kProgressions[rfb & 7].name;
        int k = col & 3;
        const char* a = nm;
        while (k > 0 && *a) { while (*a && *a != ' ') ++a; if (*a) ++a; --k; }
        char tok[12] = {};
        for (int i = 0; i < 10 && a[i] && a[i] != ' '; ++i) tok[i] = a[i];
        std::snprintf(c.name, sizeof c.name, "%s%s", tok, col >= 4 ? "7" : "");
        std::snprintf(c.sub, sizeof c.sub, "%s", nm);
        return true;
    }
    if (l == step::kLayTonnetz) {
        char n[8];
        note_name(n, sizeof n, step::tonnetz_note(sv.root, sv.note_octave, rfb, col));
        std::snprintf(c.name, sizeof c.name, "%s", n);
        std::snprintf(c.sub, sizeof c.sub, "TONNETZ");
        return true;
    }
    return false;
}

// The GEN panel's pads (50 §2, gen_panel.cpp gen_pad): the parts across, the sections down; the
// last row re-rolls a part, columns 7 and 8 queue or switch to a section's pattern.
void gen_cell(const Model& md, int pad, PadCell& c) {
    const EngineView& ev = md.ev;
    const int row = pad / 8, col = pad % 8;
    const int sections = ev.gen_have ? ev.gen_sections : ev.gen_dial[kSpineDialSections];
    c.tone = PadTone::Item;
    if (row < 7) {
        if (row >= sections) { c.tone = PadTone::Empty; return; }
        const char* sec = spine_section_name(ev.gen_have ? ev.gen_kind[row] : row);
        if (col < kSpineParts) {
            put(c.name, spine_part_name(col));
            put(c.sub, sec);
        } else {
            put(c.name, col == 6 ? "QUEUE" : "NOW");
            put(c.sub, sec);
        }
        return;
    }
    if (col < kSpineParts) {
        put(c.name, spine_part_name(col));
        put(c.sub, (ev.gen_locked >> col) & 1 ? "LOCKED" : "RE-ROLL");
    } else {
        put(c.name, col == 6 ? "PREVIOUS" : "GENERATE");
        put(c.sub, col == 6 ? "GENERATION" : "NEW SEED");
    }
}

// What the pad is, from its plain binding (layer None).
void plain_cell(const Model& md, Mode m, int pad, const step::Binding& b, PadCell& c) {
    const SurfaceView& sv = md.sv;
    const EngineView& ev = md.ev;
    const Act a = b.act;
    c.act = uint8_t(a);
    // A Field: one surface over the binding's pads, one word and the table's label under it.
    const auto field = [&](const char* name) {
        put(c.name, name);
        put_caps(c.sub, b.label);
        c.tone = PadTone::Field;
    };
    if (sv.xpm_map && (a == Act::KeyPad || a == Act::StepNote)) {
        const int row = 7 - pad / 8, col = pad % 8;
        if (sv.xpm_map == 1) {
            const int slot = step::program_slot(sv.xpm_page, row, col);
            const int note = ev.xpm_notes[slot];
            if (note >= 128) { c.act = 0; return; }
            std::snprintf(c.name, sizeof c.name, "%c%02d", 'A' + slot / 16, slot % 16 + 1);
            std::snprintf(c.sub, sizeof c.sub, "MIDI %d", note);
            c.colour = int8_t(1 + 3 * ((slot / 16) % 4)); // same hue as the physical pad
        } else {
            const int note = 12 * (sv.note_octave + 1) + sv.root + row * 5 + col;
            if (note >= 128) { c.act = 0; return; }
            note_name(c.name, sizeof c.name, note);
            std::snprintf(c.sub, sizeof c.sub, "MIDI %d", note);
        }
        c.tone = PadTone::Item;
        return;
    }
    switch (a) {
    case Act::GenPad: gen_cell(md, pad, c); break;
    case Act::MenuPad: menu_cell(md, pad, c); break;
    case Act::StepPad: field(sv.step_page ? "STEPS 33-64" : "STEPS 1-32"); break;
    case Act::KeyPad:
        if (m == Mode::Note && layout_cell(sv, pad, c)) break;
        field(m == Mode::Note && sv.note_layout == step::kLayChords ? "CHORDS" : "KEYS");
        break;
    case Act::MatrixPad: field("STEPS: A ROW A TRACK"); break;
    case Act::XyPad: field("XY FX"); break;
    case Act::LevelPad: field(mixer_page_name(sv.mixer_page)); put(c.sub, "A COLUMN A TRACK, LOW ROWS QUIETER"); break;
    case Act::DrumPad: {
        const int t = sv.track_bank * 8 + pad % 8;
        if (t >= ev.track_count || t >= kMaxTracks) return;
        put(c.name, ev.tracks[t].name);
        c.tone = PadTone::Item;
        c.colour = int8_t(ev.tracks[t].colour % 16);
        std::snprintf(c.sub, sizeof c.sub, "VEL %d", int(kDrumVelocity[7 - pad / 8]));
        break;
    }
    case Act::PatternQueue: {   // CLIP columns 1-2 (LV28): the bank of 16, a column a letter
        const int col = pad % 8, row = pad / 8;
        if (col > 1) return;
        pattern_cell(md, sv.pattern_bank * 16 + col * 8 + row, c);
        break;
    }
    case Act::KillPad: case Act::LoopPad: case Act::PerfPad: case Act::JamRec: case Act::Mutate: case Act::Gen:
    case Act::Resample: case Act::ResampleDrop: case Act::Throw:
        master_cell(md, a, m == Mode::Clip ? step::clip_master_pad(pad) : step::master_live_pad(pad), c);
        break;
    case Act::NavPad: nav_cell(md, pad, c); break;
    case Act::ClipLaunch: {   // LV37: a track's select button held, CLIP's pattern pads launch its clip
        const int col = pad % 8, row = pad / 8;
        if (col > 1) return;
        pattern_cell(md, sv.pattern_bank * 16 + col * 8 + row, c);
        const int t = sv.held_track < kMaxTracks ? int(sv.held_track) : 0;
        std::snprintf(c.sub, sizeof c.sub, "CLIP ON %s", ev.tracks[t].name);
        c.queued = false;
        break;
    }
    case Act::ScenePick: {   // a scene button held, pads 1-8: the held side plays stored scene 1-8
        if (pad > 7) return;
        std::snprintf(c.name, sizeof c.name, "SCENE %d", pad + 1);
        std::snprintf(c.sub, sizeof c.sub, "SIDE %c \xC2\xB7 SHIFT: NOW", sv.held_scene == 1 ? 'B' : 'A');
        c.tone = PadTone::Action;
        c.queued = ev.scene_pick_side == int8_t(sv.held_scene) && ev.scene_pick_slot == int8_t(pad);
        break;
    }
    case Act::SetLength: {   // LAUNCH 1 / 2 held, STEP SEQ: a step pad sets the track's length
        std::snprintf(c.name, sizeof c.name, "LENGTH %d", pad + 1 + 32 * (sv.step_page ? 1 : 0));
        std::snprintf(c.sub, sizeof c.sub, "STEPS");
        c.tone = PadTone::Item;
        break;
    }
    case Act::StepNote: field("KEYS"); break;   // the table's label: the note of the held steps
    default:   // a pad action with no words here yet: the table's label (the test asks for words)
        put_caps(c.name, pad_act_word(uint8_t(a))[0] ? pad_act_word(uint8_t(a)) : b.label);
        c.tone = PadTone::Action;
        break;
    }
}

// The SHIFT layer's word for a pad (nothing when SHIFT does what the plain press does).
void shift_hint(const SurfaceView& sv, Mode m, int pad, PadCell& c) {
    if (c.tone == PadTone::Empty || c.tone == PadTone::Field) return;
    Mod mods[int(Mod::kCount)];
    const int n = pad_mods(sv, m, Modifier::Shift, mods, false);
    const step::Binding* b = step::lookup(P(pad), step::Trig::Press, m, mods, n);
    if (!b || b->mod != Mod::Shift || uint8_t(b->act) == c.act) return;
    const char* w = pad_act_word(uint8_t(b->act));
    if (w[0]) std::snprintf(c.sub, sizeof c.sub, "SHIFT: %s", w);
}

// The words a held layer puts on a pad, where the pad's own name is not enough ("CLEAR CHAIN").
const char* layer_word(Act a, Mode m, int pad) {
    if (a == Act::NavDelete && m == Mode::Navigate && pad == 56) return "CLEAR THE CHAIN";
    return pad_act_word(uint8_t(a));
}

// Whether a layer's action does anything on this pad (the control map's own checks, menu.cpp
// menu_set_edit: COPY adds only a project on PROJECT, DELETE removes only a set entry on SET LIST).
bool layer_applies(Act a, const SurfaceView& sv, int pad) {
    namespace mp = step::mpads;
    if (a == Act::SetListAdd) return sv.menu_page == mp::kPageProject && pad >= mp::kListPad0;
    if (a == Act::SetListRemove) return sv.menu_page == mp::kPageSetList && pad >= mp::kListPad0;
    if (a == Act::ProjectEarlier) return sv.menu_page == 0 && pad >= mp::kListPad0 && pad < mp::kFindCatPad0;
    return true;
}

}  // namespace

const char* pad_act_word(uint8_t act) {
    switch (Act(act)) {
    case Act::StepPad: return "STEP";
    case Act::StepClear: return "CLEAR";
    case Act::StepCopy: return "COPY";
    case Act::StepSelect: return "HOLD, NO TOGGLE";
    case Act::SetLength: return "LENGTH";
    case Act::ClipLaunch: return "LAUNCH ITS CLIP";
    case Act::ScenePick: return "PLAY SCENE 1-8";
    case Act::KeyPad: return "KEY";
    case Act::StepNote: return "NOTE OF HELD STEPS";
    case Act::RecErase: return "ERASE WHILE REC";
    case Act::MatrixPad: return "STEP";
    case Act::MatrixClear: return "CLEAR";
    case Act::MatrixCopy: return "COPY";
    case Act::DrumPad: return "DRUM";
    case Act::PatternQueue: return "QUEUE";
    case Act::PatternNow: return "NOW";
    case Act::PatternClear: return "CLEAR";
    case Act::PatternCopy: return "COPY";
    case Act::PatternHold: return "HOLD (JOG: COLOUR)";
    case Act::KillPad: return "KILL";
    case Act::KillLatch: return "LATCH";
    case Act::LoopPad: return "LOOP";
    case Act::PerfPad: return "EFFECT";
    case Act::Throw: return "THROW";
    case Act::Viz: return "VISUALIZER";
    case Act::VizLeave: return "LEAVE VISUALIZER";
    case Act::GenPanel: return "GEN SONG";
    case Act::GenPad: return "GEN PART";
    case Act::GenLaunch: return "GEN SECTION";
    case Act::GenBank: return "GEN BANK";
    case Act::PerfLatch: return "LATCH";
    case Act::JamRec: return "JAM REC";
    case Act::JamStop: return "STOP";
    case Act::Mutate: return "MUTATE";
    case Act::MutateAll: return "EVERY TRACK";
    case Act::Gen: return "GEN";
    case Act::GenAll: return "EVERY TRACK";
    case Act::VaryRevert: return "REVERT";
    case Act::LockPad: return "LOCK";
    case Act::LockClear: return "EMPTY LOCK";
    case Act::LiveRndPad: return "LIVE RND";
    case Act::EuclidPad: return "EUCLID";
    case Act::MuteStatePad: return "RECALL MUTES";
    case Act::MuteStateStore: return "STORE MUTES";
    case Act::MuteStateClear: return "CLEAR MUTES";
    case Act::NavPad: return "QUEUE / APPEND";
    case Act::NavNow: return "NOW";
    case Act::NavDelete: return "REMOVE";
    case Act::SectionCapture: return "SECTION: STATE NOW";
    case Act::XyPad: return "XY";
    case Act::LevelPad: return "LEVEL";
    case Act::MenuPad: return "OPEN";
    case Act::ProjectEarlier: return "EARLIER SAVES";
    case Act::SetListAdd: return "ADD TO SET LIST";
    case Act::SetListRemove: return "REMOVE";
    case Act::Resample: return "RESAMPLE";
    case Act::ResampleDrop: return "DROP";
    case Act::InLoop: return "LOOP IN";
    case Act::InLoopUndo: return "UNDO LAYER";
    case Act::InLoopMute: return "MUTE LOOP";
    case Act::InLoopClear: return "CLEAR LOOP";
    case Act::InLoopExport: return "EXPORT A CYCLE";
    case Act::InLoopRedo: return "REDO";
    default: return "";
    }
}

// Where the map comes by itself: MASTER (and RESAMPLE's page on it), whose page does not show what the pads do.
// Not MENU: each of its pages (PROJECTS, SET LIST, SETTINGS, FIND) is its own page and already lays out what its
// pads are (a project a pad, a section a pad). The map over it was a second page for the same menu (the owner,
// 2026-12-14: "two pages for many menus"). MODE still pins it on MENU for the row of page pads.
bool pads_are_menu(const SurfaceView& sv) { return sv.peek == Mode::Master; }

bool pad_hold_active(const SurfaceView& sv) { return track_held(sv) || scene_held(sv) || length_held(sv, sv.peek); }

uint32_t pad_layout_key(const SurfaceView& sv) {
    const Mode m = sv.peek;
    uint32_t k = uint32_t(m) + 1;
    if (m == Mode::Menu) k |= uint32_t(sv.menu_page + 1) << 8;
    if (resample_page(sv, m)) k |= 1u << 16;
    if (sv.xpm_map) return k | (uint32_t(sv.xpm_map) << 22) | (uint32_t(sv.xpm_page) << 24) |
                           (uint32_t(sv.xpm_audition) << 25);
    if (drum_layout(sv, m)) k |= 1u << 17;
    if (m == Mode::Note && sv.note_layout > 1) k |= uint32_t(sv.note_layout) << 18;   // LV39, LV40: the layout the keys have
    return k;
}

void build_pad_map(const Model& md, Mode m, Modifier layer, PadMap& out) {
    const SurfaceView& sv = md.sv;
    out = PadMap{};
    out.mode = m;
    out.layer = layer;
    // Title and the page's one line.
    namespace mp = step::mpads;
    if (sv.xpm_map) {
        const bool split = m == Mode::StepSeq && !sv.xpm_audition;
        const char* lead = split ? "STEPS + " : sv.xpm_audition ? "PREVIEW " : "NOTE ";
        if (sv.xpm_map == 1) {
            const char* banks = split ? (sv.xpm_page ? "E-F" : "A-B") : (sv.xpm_page ? "E-H" : "A-D");
            std::snprintf(out.title, sizeof out.title, "%sKIT %s", lead, banks);
            put(out.note, sv.xpm_page ? "DOWN FOR LOWER BANKS" : sv.xpm_upper ? "UP FOR UPPER BANKS"
                                                                           : "DARK PADS ARE UNASSIGNED");
        } else {
            std::snprintf(out.title, sizeof out.title, "%sCHROMATIC KEYS", lead);
            put(out.note, "ROWS IN FOURTHS. UP AND DOWN CHANGE OCTAVE");
        }
    } else if (m == Mode::Menu) {
        static const char* const kTitle[mp::kPages] = {"MENU \xC2\xB7 PROJECTS", "MENU", "MENU \xC2\xB7 SETTINGS",
                                                       "MENU \xC2\xB7 AKAI MPC", "MENU \xC2\xB7 SET LIST",
                                                       "MENU \xC2\xB7 FIND"};
        static const char* const kNote[mp::kPages] = {
            "A PROJECT: POINT AT IT, AGAIN: LOAD (PLAYING: AT THE LINE, SHIFT: NOW). JOG + PUSH DO THE SAME",
            "",
            "ROW 2: THE SECTIONS. JOG: THE ROW, PUSH: CHANGE IT; THE Q-LINKS SET THE ROWS",
            "PAD 4 AGAIN, OR PUSH: SAVE, STOP KERN, START MPC",
            "AN ENTRY: POINT AT IT, AGAIN: GO TO IT AT THE LINE (SHIFT: NOW). SHIFT + MENU ANYWHERE: NEXT",
            "ROW 8 PICKS A CATEGORY. ROWS 2-4 SHOW FUNCTIONS. TAP AGAIN TO OPEN WHEN AVAILABLE"};
        const int pg = sv.menu_page < mp::kPages ? sv.menu_page : 0;
        put(out.title, kTitle[pg]);
        put(out.note, kNote[pg]);
    } else if (resample_page(sv, m)) {
        put(out.title, "MASTER \xC2\xB7 RESAMPLE");
        put(out.note, "ROW 3 COLUMNS 3-4: TAKE AND DROP. Q1-Q3: SOURCE, LENGTH, START; Q5-Q7: INPUT LOOPER LENGTH, MONITOR, LEVEL; SHIFT + MASTER CLOSES");
    } else {
        const char* heading = mode_name(m);
        switch (m) {
        case Mode::Matrix:   heading = "MATRIX \xC2\xB7 EDIT STEPS"; break;
        case Mode::Clip:     heading = "CLIP \xC2\xB7 LAUNCH PATTERNS"; break;
        case Mode::Navigate: heading = "NAVIGATE \xC2\xB7 ARRANGE"; break;
        case Mode::XyFx:     heading = "SHIFT + NAVIGATE \xC2\xB7 XY FX"; break;
        case Mode::StepSeq:  heading = "STEP SEQ \xC2\xB7 STEPS + KEYS"; break;
        case Mode::Note:     heading = drum_layout(sv, m) ? "NOTE \xC2\xB7 DRUMS" : "NOTE \xC2\xB7 PLAY"; break;
        case Mode::Mixer:    heading = "MIXER \xC2\xB7 MIX TRACKS"; break;
        case Mode::Master:   heading = "MASTER \xC2\xB7 LIVE FX"; break;
        default: break;
        }
        put(out.title, heading);
        if (m == Mode::Master) put(out.note, "KILLS AND EFFECTS PLAY WHILE HELD (SHIFT: LATCH); HOLD AN EFFECT + Q1 / Q2: DEPTH, TIME");
        else if (m == Mode::Matrix) put(out.note, "EDIT STEPS: TRACK ROWS, TIME COLUMNS. A TAP CHANGES NOTES; ARROWS MOVE THE STEP RANGE AND TRACK BANK");
        else if (m == Mode::Clip) put(out.note, "COLUMNS 1-2: PATTERNS (UP / DOWN: BANK); 3-8: MASTER'S KILLS, LOOPS, EFFECTS");
        else if (m == Mode::Navigate) put(out.note, "ROWS 1-4 SLOTS, 5-6 PATTERNS. LEFT / RIGHT BANK. HOLD NAVIGATE + PATTERN TO APPEND");
        else if (drum_layout(sv, m)) put(out.note, "A COLUMN A TRACK OF THE BANK, LOW ROWS SOFTER");
        else if (m == Mode::Note && sv.note_layout >= step::kLayVelocity && sv.note_layout <= step::kLayDecay)   // LV39
            put(out.note, "16 LEVELS: THE BLOCK OF 4 X 4 AT THE BOTTOM LEFT, REPEATED; LOW TO HIGH FROM THE BOTTOM LEFT");
        else if (m == Mode::Note && sv.note_layout == step::kLayChords)
            put(out.note, "A KEY IS A CHORD'S ROOT: THE TRACK'S CHORD PARAMETER BUILDS THE REST");
        else if (m == Mode::Note && sv.note_layout == step::kLayProgression)   // LV40
            put(out.note, "A ROW A PROGRESSION: COLUMNS 1-4 ITS CHORDS, 5-8 THE SAME AS SEVENTHS (IN THE KEY)");
        else if (m == Mode::Note && sv.note_layout == step::kLayTonnetz)
            put(out.note, "RIGHT: A FIFTH UP; UP: A MAJOR THIRD. A TRIANGLE OF THREE PADS IS A TRIAD");
    }

    for (int pad = 0; pad < 64; ++pad) {
        PadCell& c = out.cell[pad];
        const step::Binding* plain = pad_binding(sv, m, Modifier::None, pad);
        if (plain) plain_cell(md, m, pad, *plain, c);
        if (sv.xpm_map && !c.act && c.tone == PadTone::Empty) continue;
        if (layer == Modifier::None) {
            shift_hint(sv, m, pad, c);
            continue;
        }
        // A layer held: what it does here, from the same lookup the control map makes.
        const step::Binding* b = pad_binding(sv, m, layer, pad);
        if (!b) { c.layer_dim = true; continue; }   // DELETE / COPY + a pad with no such binding: nothing (R3)
        c.layer_act = uint8_t(b->act);
        if (plain && b->act == plain->act) {   // the layer does not change this pad
            if (b->mod == Mod::None) c.layer_dim = layer != Modifier::Shift;
            continue;
        }
        if (c.tone == PadTone::Empty || !layer_applies(b->act, sv, pad)) { c.layer_dim = true; c.layer_act = 0; continue; }
        if (c.tone != PadTone::Field) put(c.sub, layer_word(b->act, m, pad));
        else put_caps(c.sub, b->label);
    }

    // The foot: each other layer that acts on this mode's pads, with its words, each once.
    const Modifier kOther[] = {Modifier::Shift, Modifier::Delete, Modifier::Copy, Modifier::Select, Modifier::Edit};
    for (Modifier l : kOther) {
        if (l == layer || out.nlayers >= int(sizeof out.layers / sizeof out.layers[0])) continue;
        PadMap::Layer& L = out.layers[out.nlayers];
        L = PadMap::Layer{l, {}};
        std::size_t used = 0;
        for (int pad = 0; pad < 64; ++pad) {
            Mod mods[int(Mod::kCount)];
            const int n = pad_mods(sv, m, l, mods, false);
            const step::Binding* b = step::lookup(P(pad), step::Trig::Press, m, mods, n);
            if (!b || b->mod != layer_mod(l) || !layer_applies(b->act, sv, pad)) continue;
            const Mod none = Mod::None;
            const step::Binding* base = step::lookup(P(pad), step::Trig::Press, m, &none, 1);
            char own[64];
            const char* w = layer_word(b->act, m, pad);
            if (base && base->act == b->act && std::strlen(b->label) <= 32) {   // the layer keeps the pad's action (MATRIX + SELECT): the table's label
                put_caps(own, b->label);
                w = own;
            }
            if (!w[0] || std::strstr(L.what, w)) continue;
            const int k = std::snprintf(L.what + used, sizeof L.what - used, "%s%s", used ? ", " : "", w);
            if (k < 0 || used + std::size_t(k) >= sizeof L.what) break;
            used += std::size_t(k);
        }
        if (used) ++out.nlayers;
    }

    // The holds (not layers) that change what the pads do in this mode, each once, from the table.
    struct HoldInfo { Mod mod; const char* key; bool held; };
    const HoldInfo kHolds[] = {
        {Mod::HoldTrack, "TRACK", track_held(sv)},
        {Mod::HoldScene, "SCENE A / B", scene_held(sv)},
        {Mod::HoldLength, "LAUNCH 1 / 2", length_held(sv, m)},
        {Mod::HoldStep, "A STEP", steps_held(sv)},
        {Mod::HoldSlot, "A SLOT", slot_held(sv)},
    };
    int tn = 0;
    const step::Binding* t = step::bindings(tn);
    for (const HoldInfo& h : kHolds) {
        if (out.nholds >= int(sizeof out.holds / sizeof out.holds[0])) break;
        for (int i = 0; i < tn; ++i) {
            const step::Binding& b = t[i];
            if (b.mod != h.mod || b.trig != step::Trig::Press || !is_pad(b.first) || !(b.modes & step::mode_bit(m))) continue;
            // The words the pads then have; when the hold keeps the pad's own action (MATRIX), the table's label.
            const Mod none = Mod::None;
            const step::Binding* base = step::lookup(b.first, step::Trig::Press, m, &none, 1);
            const char* w = pad_act_word(uint8_t(b.act));
            PadMap::Hold& H = out.holds[out.nholds++];
            H = PadMap::Hold{};
            put(H.key, h.key);
            if (w[0] && !(base && base->act == b.act)) put(H.what, w);
            else put_caps(H.what, b.label);
            H.active = h.held;
            break;
        }
    }
}

int pad_blocks(const PadMap& m, PadBlock* out, int cap) {
    bool used[64] = {};
    int n = 0;
    const auto same = [&](int a, int b) {
        const PadCell &x = m.cell[a], &y = m.cell[b];
        return x.tone == PadTone::Field && y.tone == PadTone::Field && x.act == y.act &&
               !std::strcmp(x.name, y.name) && !std::strcmp(x.sub, y.sub) && x.layer_dim == y.layer_dim;
    };
    for (int i = 0; i < 64 && n < cap; ++i) {
        if (used[i]) continue;
        const int r0 = i / 8, c0 = i % 8;
        int w = 1, h = 1;
        while (c0 + w < 8 && !used[i + w] && same(i, i + w)) ++w;
        for (bool grow = true; grow && r0 + h < 8;) {
            for (int k = 0; k < w; ++k)
                if (used[(r0 + h) * 8 + c0 + k] || !same(i, (r0 + h) * 8 + c0 + k)) { grow = false; break; }
            if (grow) ++h;
        }
        for (int r = 0; r < h; ++r)
            for (int k = 0; k < w; ++k) used[(r0 + r) * 8 + c0 + k] = true;
        out[n++] = PadBlock{uint8_t(c0), uint8_t(r0), uint8_t(w), uint8_t(h)};
    }
    return n;
}

}  // namespace kern::ui
