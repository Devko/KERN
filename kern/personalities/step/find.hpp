// KERN STEP: FIND (WM6, docs/reviews/2026-12-13-workflow-music-review.md): "where is X?" on the
// device. MENU's row 8 = eight categories; a category's functions fill rows 2-3, each with its path as
// printed on the panel; a pad (again) or the jog's push goes there (the mode, and the MASTER knob
// bank where the function is a MASTER knob).
//
// The paths cannot drift from the controls: the MASTER knobs' entries are generated from
// core/params.hpp kMasterKnobs (name from the view, "MASTER, Q3" / "MASTER, KNOBS, Q2"), and every
// other entry names the Act its path leads to; tests/test_find.cpp fails when that Act has no
// binding in the modes the entry names. A new function worth finding: add a row here.
#pragma once
#include <cstdint>
#include <cstdio>
#include "../../core/params.hpp"
#include "../../ipc/views.hpp"
#include "bindings.hpp"

namespace kern::step::find {

constexpr int kCats = 8;
inline constexpr const char* kCatName[kCats] = {"TRACK", "SOUND", "SAMPLES", "SONG", "MASTER", "PERFORM", "RECORD", "PROJECT"};
constexpr int kMaxItems = 16;     // rows 2-3
constexpr uint8_t kNoGo = 255;    // the entry names a place, the pads stay where they are

constexpr ModeMask M(Mode m) { return mode_bit(m); }

struct Entry {
    uint8_t cat;
    const char* name;      // nullptr: a MASTER knob (mk, id), named by the view
    const char* path;      // as printed on the panel; nullptr for a MASTER knob (generated)
    Act act;               // what the path leads to (Act::None: a screen gesture)
    ModeMask where;        // the modes its binding must cover (tests/test_find.cpp)
    uint8_t go;            // Mode to switch to, kNoGo to stay
    MasterKnob mk = MasterKnob::None;
    uint8_t id = 0;
};

constexpr uint8_t G(Mode m) { return uint8_t(m); }

inline constexpr Entry kEntries[] = {
    // TRACK
    {0, "SELECT", "TRACK 1-8 (row under the pads)", Act::TrackSelect, kAllModes, kNoGo},
    {0, "TRACK BANK", "UP / DOWN; SHIFT + DOWN: add", Act::Arrow, kAllModes, kNoGo},
    {0, "MUTE / SOLO", "MUTE, SOLO + ASSIGN ROW", Act::TrackAssign, kAllModes, kNoGo},
    {0, "SETTINGS", "EDIT + TRACK n", Act::TrackSettings, kAllModes, kNoGo},
    {0, "LENGTH", "STEP SEQ: hold LAUNCH 1 + step", Act::SetLength, M(Mode::StepSeq), G(Mode::StepSeq)},
    {0, "SPEED / PLAY", "SHIFT + STEP SEQ, Q6 / Q7", Act::StepSettings, kAllModes, G(Mode::StepSeq)},
    {0, "CLEAR", "DELETE + TRACK n", Act::TrackClear, kAllModes, kNoGo},
    {0, "COPY", "COPY + TRACK n, then TRACK m", Act::TrackCopy, kAllModes, kNoGo},
    {0, "NAME", "screen: touch the track's name", Act::None, 0, kNoGo},
    // SOUND
    {1, "PARAMETERS", "Q1-Q8; KNOBS: next bank", Act::QlinkTurn, kAllModes, G(Mode::StepSeq)},
    {1, "EDITOR", "EDIT (tap)", Act::Edit, kAllModes, kNoGo},
    {1, "PRESETS", "- / +; SHIFT: category", Act::PresetStep, kAllModes, kNoGo},
    {1, "BROWSER", "SHIFT + LOAD (jog, push)", Act::PresetBrowse, kAllModes, kNoGo},
    {1, "MACHINE", "SHIFT + LOAD, the pads", Act::BrowsePad, kAllModes, kNoGo},
    {1, "SAVE PRESET", "SHIFT + LOAD, then SAVE", Act::PresetSave, kAllModes, kNoGo},
    {1, "SCENES A / B", "LAUNCH 4 / 5; EDIT +: capture", Act::Scene, kAllModes, kNoGo},
    {1, "KIT", "CLIP: hold pattern + Q1", Act::KitTurn, M(Mode::Clip), G(Mode::Clip)},
    {1, "ARP", "ARP; SHIFT + ARP: settings", Act::Arp, kAllModes, kNoGo},
    {1, "CHORD", "Q4 on VA POLY, WAVE POLY, FM4", Act::QlinkTurn, kAllModes, G(Mode::StepSeq)},
    // SAMPLES
    {2, "LOAD SAMPLE", "screen: SOUND, touch SAMPLE", Act::None, 0, kNoGo},
    {2, "RESAMPLE", "SHIFT + MASTER, pad 19", Act::Resample, M(Mode::Master), G(Mode::Master)},
    {2, "DROP TAKE", "SHIFT + MASTER, pad 20", Act::ResampleDrop, M(Mode::Master), G(Mode::Master)},
    {2, "RESAMPLE SET", "SHIFT + MASTER, Q1-Q3", Act::ResampleSettings, kAllModes, kNoGo},
    {2, "LOOP EXPORT", "MASTER: SHIFT + pad 27", Act::InLoopExport, M(Mode::Master), G(Mode::Master)},
    {2, "JAM REC", "MASTER, pad 1", Act::JamRec, M(Mode::Master), G(Mode::Master)},
    {2, "SAMPLE EDIT", "SHIFT + EDIT, jog push", Act::SampleEditSettings, kAllModes, kNoGo},
    // SONG
    {3, "PATTERNS", "CLIP, columns 1-2", Act::PatternQueue, M(Mode::Clip), G(Mode::Clip)},
    {3, "CHAIN", "NAVIGATE; LAUNCH 1: on / off", Act::ChainToggle, M(Mode::Navigate), G(Mode::Navigate)},
    {3, "SECTIONS", "NAVIGATE: hold slot + Q1-Q8", Act::SectionTurn, M(Mode::Navigate), G(Mode::Navigate)},
    {3, "SECTION NOW", "NAVIGATE: EDIT + slot", Act::SectionCapture, M(Mode::Navigate), G(Mode::Navigate)},
    {3, "KEY", "hold NOTE: Q1 SCALE, Q2 ROOT", Act::NoteSetTurn, kAllModes, G(Mode::Note)},
    {3, "CHORD PADS", "hold NOTE: Q8 LAYOUT CHORDS", Act::NoteSetTurn, kAllModes, G(Mode::Note)},
    {3, "TEMPO", "hold TAP + jog", Act::TempoJog, kAllModes, kNoGo},
    {3, nullptr, nullptr, Act::None, 0, kNoGo, MasterKnob::Master, kMSwing},
    {3, "SWING GRID", "SHIFT + REC: Q7 GRID, Q8 TRACK", Act::QlinkTurn, kAllModes, kNoGo},
    // MASTER: generated from kMasterKnobs (find_count / find_item)
    // PERFORM
    {5, nullptr, nullptr, Act::None, 0, kNoGo, MasterKnob::Energy, 0},
    {5, nullptr, nullptr, Act::None, 0, kNoGo, MasterKnob::Transpose, 0},
    {5, "KILLS", "CLIP / MASTER, pads 3-5", Act::KillPad, M(Mode::Clip) | M(Mode::Master), G(Mode::Master)},
    {5, "LOOPER", "CLIP / MASTER, pads 11-14", Act::LoopPad, M(Mode::Clip) | M(Mode::Master), G(Mode::Master)},
    {5, "EFFECTS", "CLIP / MASTER, columns 7-8", Act::PerfPad, M(Mode::Clip) | M(Mode::Master), G(Mode::Master)},
    {5, "INPUT LOOPER", "MASTER, pads 27-29", Act::InLoop, M(Mode::Master), G(Mode::Master)},
    {5, "THROW", "CLIP / MASTER, pad 6", Act::Throw, M(Mode::Clip) | M(Mode::Master), G(Mode::Master)},
    {5, "MUTATE / GEN", "CLIP / MASTER, pads 19 / 20", Act::Mutate, M(Mode::Clip) | M(Mode::Master), G(Mode::Master)},
    {5, "FILL", "LAUNCH 3", Act::Fill, kAllModes, kNoGo},
    {5, "BEAT REPEAT", "LAUNCH 6-8", Act::Repeat, kAllModes, kNoGo},
    {5, "NOTE REPEAT", "NOTE: LAUNCH 1", Act::NoteRepeat, M(Mode::Note), G(Mode::Note)},
    {5, "MACROS", "hold KNOBS + touch Q8", Act::KnobsPick, kAllModes, kNoGo},
    {5, "XY", "SHIFT + NAVIGATE", Act::ModeXyFx, kAllModes, kNoGo},
    {5, "CROSSFADER", "the fader: scene A <-> B", Act::Crossfade, kAllModes, kNoGo},
    {5, "RESET PERFORM", "DELETE + MASTER", Act::PerformReset, kAllModes, kNoGo},
    {5, "HARMONY", "MASTER: SHIFT + turn Q4 (CLOSE)", Act::QlinkTurn, kAllModes, G(Mode::Master)},
    // RECORD
    {6, "RECORD", "REC (again: out)", Act::Record, kAllModes, kNoGo},
    {6, "OVERDUB", "SHIFT + REC, Q3 REC MODE", Act::CountIn, kAllModes, kNoGo},
    {6, "REC SETTINGS", "SHIFT + REC", Act::CountIn, kAllModes, kNoGo},
    {6, "CLEAR MOVES", "DELETE + REC", Act::ClearMoves, kAllModes, kNoGo},
    {6, "METRONOME", "SHIFT + TAP TEMPO, Q4 CLICK", Act::ClickSettings, kAllModes, kNoGo},
    {6, "COUNT-IN", "SHIFT + TAP TEMPO, Q3", Act::ClickSettings, kAllModes, kNoGo},
    {6, "UNDO", "UNDO; SHIFT + UNDO: redo", Act::Undo, kAllModes, kNoGo},
    {6, "LOCKS", "hold step + turn a Q-Link", Act::LockTurn, kAllModes, kNoGo},
    // PROJECT
    {7, "SAVE", "SAVE; SHIFT + SAVE: save as", Act::ProjectSave, kAllModes, kNoGo},
    {7, "OPEN", "MENU, pad 1: rows 2-7", Act::MenuPad, M(Mode::Menu), G(Mode::Menu)},
    {7, "NEW / DEMO", "MENU, pad 8 / pad 6", Act::MenuPad, M(Mode::Menu), G(Mode::Menu)},
    {7, "SET LIST", "MENU, pad 5; SHIFT + MENU: next", Act::SetListNext, kAllModes, G(Mode::Menu)},
    {7, "SETTINGS", "MENU, pad 3", Act::MenuPad, M(Mode::Menu), G(Mode::Menu)},
    {7, "PANIC", "STOP twice; SHIFT + STOP ALL", Act::Panic, kAllModes, kNoGo},
    {7, "AKAI MPC", "MENU, pad 4 twice", Act::MenuPad, M(Mode::Menu), G(Mode::Menu)},
};
constexpr int kEntryCount = int(sizeof kEntries / sizeof kEntries[0]);
constexpr int kMasterCat = 4;

// What a FIND pad shows and where it goes.
struct Item {
    char name[16];
    char path[40];
    uint8_t go;        // Mode, or kNoGo
    int8_t bank;       // MASTER's knob bank to show, -1 none
};

// A MASTER knob's name, from the view (EngineView master / master2), else the slot's own.
inline const char* knob_name(const EngineView& v, MasterKnob k, int id) {
    switch (k) {
    case MasterKnob::Master: return v.master[id & 7].name[0] ? v.master[id & 7].name : "MASTER";
    case MasterKnob::Master2: return v.master2[id & 7].name[0] ? v.master2[id & 7].name : "MASTER 2";
    case MasterKnob::LoopMix: return "LOOP MIX";
    case MasterKnob::Glide: return "FX GLIDE";
    case MasterKnob::Energy: return "ENERGY";
    case MasterKnob::Transpose: return "TRANSPOSE";
    case MasterKnob::None: break;
    }
    return "";
}

inline void knob_item(const EngineView& v, MasterKnob k, int id, Item& out) {
    out = Item{};
    for (int b = 0; b < kMasterKnobBanks; ++b) {
        const int q = master_knob_of(b, k, id);
        if (q < 0) continue;
        std::snprintf(out.name, sizeof out.name, "%s", knob_name(v, k, id));
        std::snprintf(out.path, sizeof out.path, b == 0 ? "MASTER, Q%d" : "MASTER, KNOBS, Q%d", q + 1);
        out.go = uint8_t(Mode::Master);
        out.bank = int8_t(b);
        return;
    }
}

inline int find_count(int cat) {
    if (cat == kMasterCat) return kMasterKnobBanks * 8;
    int n = 0;
    for (const Entry& e : kEntries) n += e.cat == cat;
    return n > kMaxItems ? kMaxItems : n;
}

inline bool find_item(const EngineView& v, int cat, int i, Item& out) {
    out = Item{};
    if (i < 0 || i >= find_count(cat)) return false;
    if (cat == kMasterCat) {
        const MasterSlot s = master_knob(i / 8, i % 8);
        knob_item(v, s.kind, s.id, out);
        return true;
    }
    for (const Entry& e : kEntries) {
        if (e.cat != cat || i-- > 0) continue;
        if (!e.name) {
            knob_item(v, e.mk, e.id, out);
            return true;
        }
        std::snprintf(out.name, sizeof out.name, "%s", e.name);
        std::snprintf(out.path, sizeof out.path, "%s", e.path);
        out.go = e.go;
        out.bank = -1;
        return true;
    }
    return false;
}

}  // namespace kern::step::find
