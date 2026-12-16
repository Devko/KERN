#include "ui/app/hints.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include "personalities/step/bindings.hpp"
#include "personalities/step/layouts.hpp"
#include "personalities/step/song_view.hpp"
#include "ui/app/routing.hpp"
#include "ui/app/setlist_logic.hpp"
#include "ui/app/shift_map.hpp"
#include "ui/app/vary_logic.hpp"

namespace kern::ui {

namespace {

using step::Act;
using step::Mod;
using step::Trig;
using C = Control;

// What is held or armed, in the order the prompt picks it (the first one that applies wins).
enum class Held : uint8_t {
    RecPage, Erasing, DeleteRec, DelPattern, DelTrack, DelChain, Delete, CopyFrom, Copy, Select, Edit, Knobs, Chain, Arp, Tap, Note, Scene,
    VaryMutate, VaryGen,
    StepTrig, StepDrums, Step, Track, SlotEmpty, Slot, PatternKit, Pattern, Fill, Repeat, Armed, Peek, LatchedClick, LatchedArp, LatchedNote, Shift,
    // States with a next action while nothing is held (11-live-set-flow §4 items 6 and 10).
    WaitSet, WaitPattern, WaitMute, WaitMutes, WaitReset, VaryPlays, UndoCancel, UndoBack, StoppedTop, Stopped,
};

constexpr uint16_t M(Mode m) { return step::mode_bit(m); }
constexpr uint16_t kAll = step::kAllModes, kStep = M(Mode::StepSeq), kMatrix = M(Mode::Matrix), kNote = M(Mode::Note),
                   kClip = M(Mode::Clip), kNav = M(Mode::Navigate), kMenu = M(Mode::Menu),
                   kMaster = M(Mode::Master);
constexpr Control kQ1 = qlink(0), kT1 = track_sel(0), kA1 = track_assign(0), kKey = Control(uint16_t(Control::Pad0) + 32);

// One row: in these modes, while `held`, the pill says `control` and the prompt `text`. The next
// press runs the binding (check, trig, mod) -> act; the row shows only where the control map has it.
// Placeholders: @ the held thing (step, pattern, track, scene letter), # a second detail (the bar a
// waiting thing lands on), % the binding's own label, & the checked control as printed, < the
// latched mode, > the held mode button. A row whose text promises two presses checks both bindings
// (check2 .. act2).
struct Row {
    Held held;
    uint16_t modes;
    const char* control;
    const char* text;
    HintTone tone;
    Control check;
    Trig trig;
    Mod mod;
    Act act;   // Act::None: no binding to check (a state, not a press)
    Control check2 = Control::Pad0;
    Trig trig2 = Trig::Press;
    Mod mod2 = Mod::None;
    Act act2 = Act::None;
};

#define DOT " \xC2\xB7 "
// clang-format off
constexpr Row kRows[] = {
    {Held::RecPage, kAll, "RECORD", "turn Q1-Q8" DOT "SHIFT + & closes", HintTone::Record, C::Rec, Trig::Press, Mod::Shift, Act::CountIn},
    {Held::Erasing, kStep | kNote, "DELETE", "erasing the shown target as the playhead passes", HintTone::Delete, kKey, Trig::Press, Mod::Delete, Act::RecErase},
    {Held::DeleteRec, kStep | kNote, "DELETE", "hold a key to erase that note as it passes", HintTone::Delete, kKey, Trig::Press, Mod::Delete, Act::RecErase},
    // DELETE armed (11 §4 item 2, D2): the target waits for its second press (MVP thread hook)
    {Held::DelPattern, kClip, "DELETE @", "press it again to clear", HintTone::Delete, C::Pad0, Trig::Press, Mod::Delete, Act::PatternClear},
    {Held::DelTrack, kAll, "DELETE @", "press & again to clear the track", HintTone::Delete, kT1, Trig::Press, Mod::Delete, Act::TrackClear},
    {Held::DelChain, kNav, "DELETE SONG", "press the chain pad again to clear the song", HintTone::Delete, Control(uint16_t(C::Pad0) + 56), Trig::Press, Mod::Delete, Act::NavDelete},
    {Held::Delete, kStep, "DELETE", "press a step, or TRACK SELECT twice, to clear", HintTone::Delete, C::Pad0, Trig::Press, Mod::Delete, Act::StepClear},
    {Held::Delete, kMatrix, "DELETE", "press a step, or TRACK SELECT twice, to clear", HintTone::Delete, C::Pad0, Trig::Press, Mod::Delete, Act::MatrixClear},
    {Held::Delete, kClip, "DELETE", "press a pattern or TRACK SELECT twice to clear", HintTone::Delete, C::Pad0, Trig::Press, Mod::Delete, Act::PatternClear},
    {Held::Delete, kNav, "DELETE", "press a song slot to remove it", HintTone::Delete, C::Pad0, Trig::Press, Mod::Delete, Act::NavDelete},
    {Held::Delete, kAll, "DELETE", "press & twice to clear a track", HintTone::Delete, kT1, Trig::Press, Mod::Delete, Act::TrackClear},
    {Held::CopyFrom, kStep, "COPY @", "press steps to paste", HintTone::Hand, C::Pad0, Trig::Press, Mod::Copy, Act::StepCopy},
    {Held::CopyFrom, kClip, "COPY @", "press patterns to paste", HintTone::Hand, C::Pad0, Trig::Press, Mod::Copy, Act::PatternCopy},
    {Held::CopyFrom, kAll, "COPY @", "press & to paste", HintTone::Hand, kT1, Trig::Press, Mod::Copy, Act::TrackCopy},
    {Held::Copy, kStep, "COPY", "pick a step or TRACK SELECT to copy", HintTone::Hand, C::Pad0, Trig::Press, Mod::Copy, Act::StepCopy},
    {Held::Copy, kClip, "COPY", "pick a pattern to copy", HintTone::Hand, C::Pad0, Trig::Press, Mod::Copy, Act::PatternCopy},
    {Held::Copy, kNav, "COPY", "press patterns to append to the chain", HintTone::Hand, kKey, Trig::Press, Mod::Copy, Act::NavPad},
    {Held::Copy, kAll, "COPY", "pick a track with & to copy", HintTone::Hand, kT1, Trig::Press, Mod::Copy, Act::TrackCopy},
    {Held::Select, kStep, "SELECT", "press a step to hold it without a trig", HintTone::Hand, C::Pad0, Trig::Press, Mod::Select, Act::StepSelect},
    {Held::Select, kClip, "SELECT", "press a pattern to hold it" DOT "jog = colour", HintTone::Hand, C::Pad0, Trig::Press, Mod::Select, Act::PatternHold},
    {Held::Select, kAll, "SELECT", "press & to select a track silently", HintTone::Hand, kT1, Trig::Press, Mod::Select, Act::TrackSelect},
    {Held::Edit, kAll, "EDIT", "press & for %", HintTone::Hand, kT1, Trig::Press, Mod::Edit, Act::TrackSettings},
    {Held::Knobs, kAll, "KNOBS", "touch Q1-Q4 to pick a bank", HintTone::Hand, kQ1, Trig::Touch, Mod::HoldKnobs, Act::KnobsPick},
    {Held::Chain, kNav, "NAVIGATE", "press patterns to append to the chain", HintTone::Hand, kKey, Trig::Press, Mod::None, Act::NavPad},
    {Held::Arp, kAll, "ARP", "turn Q1-Q5: %", HintTone::Hand, kQ1, Trig::Turn, Mod::HoldArp, Act::ArpTurn},
    {Held::Tap, kAll, "TAP TEMPO", "turn Q1 or the jog to set the tempo", HintTone::Hand, kQ1, Trig::Turn, Mod::HoldTap, Act::TempoTurn},
    {Held::Note, kAll, "NOTE", "turn Q1-Q8: %", HintTone::Hand, kQ1, Trig::Turn, Mod::HoldNote, Act::NoteSetTurn},
    {Held::Scene, kAll, "SCENE @", "turn a Q-Link to %" DOT "DELETE clears it", HintTone::SceneA, kQ1, Trig::Turn, Mod::HoldScene, Act::SceneTurn},
    // MUTATE / GEN pad held (20, SurfaceView v32 vary_held): its settings on the Q-Links; the press
    // has already drawn, so the setting counts from the next press.
    {Held::VaryMutate, kMaster | kClip, "MUTATE", "turn Q1: amount" DOT "Q2: evolve" DOT "Q3: kind" DOT "the next press draws with them", HintTone::Hand, kQ1, Trig::Turn, Mod::HoldVary, Act::VaryTurn},
    {Held::VaryGen, kMaster | kClip, "GEN", "turn Q1: density" DOT "the next press writes a # part", HintTone::Hand, kQ1, Trig::Turn, Mod::HoldVary, Act::VaryTurn},
    {Held::StepTrig, kAll, "@", "turn Q1-Q8 to set the trig" DOT "KNOBS flips the page", HintTone::Hand, kQ1, Trig::Turn, Mod::HoldStep, Act::LockTurn},
    // NOTE's drum layout (LV31): the pads play their tracks even with a step held (Mod::DrumLayout
    // comes before HoldStep in the control map's order).
    {Held::StepDrums, kNote, "@", "turn a Q-Link to lock" DOT "a pad plays its track", HintTone::Hand, C::Pad0, Trig::Press, Mod::DrumLayout, Act::DrumPad},
    {Held::Step, kStep, "@", "turn a Q-Link to lock" DOT "a key sets the note", HintTone::Hand, kKey, Trig::Press, Mod::HoldStep, Act::StepNote},
    {Held::Step, kNote, "@", "turn a Q-Link to lock" DOT "a key sets the note", HintTone::Hand, C::Pad0, Trig::Press, Mod::HoldStep, Act::StepNote},
    {Held::Step, kAll, "@", "turn a Q-Link to lock", HintTone::Hand, kQ1, Trig::Turn, Mod::HoldStep, Act::LockTurn},
    {Held::Track, kAll, "@", "turn a Q-Link to edit this track", HintTone::Hand, kQ1, Trig::Turn, Mod::HoldTrack, Act::TrackTurn},
    // KS3 (SQ7): NAVIGATE, a chain slot held: the Q-Links set its section; let go without a turn: the
    // jump at the pattern's end (step_map.cpp SlotHold).
    // The song chain edited on the pads: a slot held, a pattern pad puts that pattern in it (EMPTY:
    // at the chain's end, one after the other), COPY + pattern inserts before the slot.
    {Held::SlotEmpty, kNav, "SLOT @", "empty" DOT "tap patterns to add them to the chain" DOT "let go: done", HintTone::Hand, kKey, Trig::Press, Mod::HoldSlot, Act::NavPad},
    {Held::Slot, kNav, "SLOT @", "tap a pattern to replace it" DOT "COPY + pattern: insert before" DOT "Q1-Q8: section", HintTone::Hand, kKey, Trig::Press, Mod::HoldSlot, Act::NavPad,
     kQ1, Trig::Turn, Mod::HoldSlot, Act::SectionTurn},
    // KS3 (SQ10): a pattern held, Q1 turns its bank's kit; the jog its colour.
    {Held::PatternKit, kClip | kNav, "@", "turn Q1: kit of its bank" DOT "the jog: colour", HintTone::Hand, kQ1, Trig::Turn, Mod::HoldPattern, Act::KitTurn,
     C::Jog, Trig::Turn, Mod::HoldPattern, Act::PatternColour},
    {Held::Pattern, kClip | kNav, "@", "turn the jog: %", HintTone::Hand, C::Jog, Trig::Turn, Mod::HoldPattern, Act::PatternColour},
    {Held::Fill, kAll, "FILL", "fills while held" DOT "SHIFT + & latches", HintTone::Hand, launch(2), Trig::Press, Mod::Shift, Act::FillLatch},
    {Held::Repeat, kAll, "REPEAT @", "repeats while held", HintTone::Hand, launch(5), Trig::Press, Mod::None, Act::Repeat},
    {Held::Armed, kMenu, "@", "press it again to confirm", HintTone::Hand, C::Pad0, Trig::Press, Mod::None, Act::MenuPad},
    {Held::Peek, kAll, ">", "held" DOT "release returns to <", HintTone::Hand, C::Pad0, Trig::Press, Mod::None, Act::None},
    {Held::LatchedClick, kAll, "CLICK", "turn a Q-Link" DOT "SHIFT + & closes", HintTone::Hand, C::TapTempo, Trig::Press, Mod::Shift, Act::ClickSettings},
    {Held::LatchedArp, kAll, "ARP", "turn Q1-Q5" DOT "SHIFT + & closes", HintTone::Hand, C::Arp, Trig::Press, Mod::Shift, Act::ArpSettings},
    {Held::LatchedNote, kAll, "NOTE", "turn Q1-Q8" DOT "SHIFT + & closes", HintTone::Hand, C::Note, Trig::Press, Mod::Shift, Act::NoteSettings},
    {Held::Shift, kAll, "SHIFT", "press a button for its second function", HintTone::Hand, C::Shift, Trig::Press, Mod::None, Act::ModShift},
    // Nothing held. Waiting for the line, where one press cancels it (the engine's rule: the same
    // press again before the line); the pill is amber, the state is not the hand's.
    // LV23: the set list's change waits for the line (NEXT or a set entry); NEXT again cancels it.
    {Held::WaitSet, kAll, "@", "next song at bar #" DOT "SHIFT + & again cancels", HintTone::Queue, C::Menu, Trig::Press, Mod::Shift, Act::SetListNext},
    {Held::WaitPattern, kClip, "@", "lands at bar #" DOT "tap it again to cancel", HintTone::Queue, C::Pad0, Trig::Press, Mod::None, Act::PatternQueue},
    {Held::WaitMute, kAll, "@", "at bar #" DOT "press it again on the & to cancel", HintTone::Queue, kA1, Trig::Press, Mod::None, Act::TrackAssign},
    {Held::WaitMutes, kAll, "@", "at bar #" DOT "press one again on the & to cancel it", HintTone::Queue, kA1, Trig::Press, Mod::None, Act::TrackAssign},
    // LV30: RESET PERFORM (hold DELETE + MASTER) waits for the line (EngineView v27
    // perf_reset_pending); the same press again cancels it, as everything that waits.
    {Held::WaitReset, kAll, "RESET PERFORM", "at bar #" DOT "DELETE + & again cancels", HintTone::Queue, C::Master, Trig::Press, Mod::Delete, Act::PerformReset},
    // 20 (EngineView v32): a MUTATE / GEN candidate plays until it is kept or reverted; nothing is
    // decided yet, so the pill is amber. Before UNDO's way back: while a candidate plays, UNDO reverts
    // it (engine/vary.cpp). Not in MENU, where the jog push is the menu's.
    {Held::VaryPlays, kAll & ~kMenu, "@", "& keeps" DOT "UNDO reverts#", HintTone::Queue, C::JogPush, Trig::Press, Mod::None, Act::JogPush,
     C::Undo, Trig::Press, Mod::None, Act::Undo},
    // D1 (v13): UNDO right after a project switch swaps the previous project back (at the line while
    // playing); while that swap waits, UNDO again cancels it.
    {Held::UndoCancel, kAll, "@", "back at bar #" DOT "& again cancels", HintTone::Queue, C::Undo, Trig::Press, Mod::None, Act::Undo},
    {Held::UndoBack, kAll, "&", "\xE2\x86\x92 back to @", HintTone::Hand, C::Undo, Trig::Press, Mod::None, Act::Undo},
    // Stopped: what PLAY starts and where; mid-pattern, the way back to the top.
    {Held::StoppedTop, kAll, "PLAY", "starts @", HintTone::Hand, C::Play, Trig::Press, Mod::None, Act::Play},
    {Held::Stopped, kAll, "PLAY", "continues @" DOT "SHIFT + & from the top", HintTone::Hand, C::Play, Trig::Press, Mod::Shift, Act::PlayFromTop,
     C::Play, Trig::Press, Mod::None, Act::Play},
};
// clang-format on
#undef DOT
constexpr int kRowCount = int(sizeof kRows / sizeof kRows[0]);

// What the pads do in each mode: the action of a plain pad press there (checked against the table).
struct PadsRow { Mode mode; const char* pads; Act act; };
constexpr PadsRow kPads[] = {
    {Mode::StepSeq, "STEPS + KEYS", Act::StepPad},
    {Mode::Matrix, "EDIT STEPS / TRACK ROWS", Act::MatrixPad},
    {Mode::Note, "KEYS", Act::KeyPad},
    {Mode::Clip, "PATTERNS", Act::PatternQueue},
    {Mode::XyFx, "XY FX", Act::XyPad},
    {Mode::Mixer, "@", Act::LevelPad},   // the MIXER page the pads and Q-Links address
    {Mode::Master, "KILLS + LOOP + FX + JAM REC", Act::JamRec},   // WM10: CLIP's live shape, JAM REC row 1 column 1
    {Mode::Menu, "PROJECTS", Act::MenuPad},
    {Mode::Navigate, "SONG + PATTERNS", Act::NavPad},
};
constexpr bool pads_fit() {
    for (const PadsRow& r : kPads) {
        std::size_t n = 0;
        while (r.pads[n]) ++n;
        if (n >= sizeof(ModeLine{}.pads)) return false;
    }
    return true;
}
static_assert(pads_fit(), "a kPads text is cut by ModeLine::pads");

// The binding a row's next press runs in mode m, or null when the control map has none there.
const step::Binding* find(Control c, Trig t, Mod mod, Act act, Mode m) {
    const Mod mods[2] = {mod, Mod::None};
    const step::Binding* b = step::lookup(c, t, m, mods, mod == Mod::None ? 1 : 2);
    return b && b->act == act ? b : nullptr;
}
const step::Binding* row_binding(const Row& r, Mode m) {
    if (!(r.modes & M(m))) return nullptr;
    const step::Binding* b = find(r.check, r.trig, r.mod, r.act, m);
    if (b && r.act2 != Act::None && !find(r.check2, r.trig2, r.mod2, r.act2, m)) return nullptr;
    return b;
}

// Pending flips the track row cancels now: the assign row is on that function (MUTE or SOLO) and
// the track is in the bank the row addresses.
uint64_t row_pending(const SurfaceView& sv, const EngineView& ev) {
    const uint64_t pend = sv.assign == Assign::Mute ? ev.pending_mute : sv.assign == Assign::Solo ? ev.pending_solo : 0;
    const int b0 = int(sv.track_bank) * 8;
    return b0 < 64 ? pend & (uint64_t(0xFF) << b0) : 0;
}
// LV30 (EngineView v27): RESET PERFORM waits for the launch line.
bool reset_waits(const EngineView& ev) { return ev.version >= 27 && ev.perf_reset_pending; }

// The bar (1-based) of the next launch-quantize line, where pending flips land; a queued pattern
// lands at the end of the cycle (switch_steps). Integer step + the steps left, rounded up: the step
// counters hold the step that is playing, the steps left count from the clock between them.
int line_bar(const EngineView& ev, float steps) {
    const double pos = double(ev.bar) * view_bar16(ev) + double(ev.beat) * view_beat16(ev) + double(ev.sixteenth);
    return int(std::ceil(pos + double(steps) - 1e-3) / double(view_bar16(ev))) + 1;
}

const char* name_or_default(const EngineView& ev, int p, char* buf) {
    if (p < 0 || p >= kPatternSlots) return "";
    if (ev.version >= 5 && ev.pattern_names[p][0]) {
        std::snprintf(buf, kPatternNameLen, "%.*s", kPatternNameLen - 1, ev.pattern_names[p]);
        return buf;
    }
    default_pattern_name(p, buf);
    return buf;
}

struct Ctx {
    const SurfaceView& sv;
    const EngineView& ev;
    int held_step, held_steps, held_track;
};

bool active(Held h, const Ctx& c) {
    const SurfaceView& sv = c.sv;
    const bool latched = sv.settings_latched != 0;
    switch (h) {
    case Held::RecPage: return sv.rec_page || sv.knob_page == 8;
    case Held::Erasing: return (sv.modifier & 1) && sv.rec_erase_held;
    case Held::DeleteRec: return (sv.modifier & 1) && (c.ev.recording || c.ev.rec_mode);
    case Held::DelPattern: return (sv.modifier & 1) && sv.del_armed == 1;
    case Held::DelTrack: return (sv.modifier & 1) && sv.del_armed == 2;
    case Held::DelChain: return (sv.modifier & 1) && sv.del_armed == 3;
    case Held::Delete: return sv.modifier & 1;
    case Held::CopyFrom: return (sv.modifier & 2) && sv.copy_source != 255;
    case Held::Copy: return sv.modifier & 2;
    case Held::Select: return sv.modifier & 4;
    case Held::Edit: return sv.edit_held;
    case Held::Knobs: return sv.knobs_held;
    case Held::Chain: return sv.chain_edit;
    case Held::Arp: return sv.arp_held;
    case Held::Tap: return sv.knob_page == 4;
    case Held::Note: return sv.knob_page == 3 && !latched;
    case Held::Scene: return sv.held_scene == 0 || sv.held_scene == 1;
    case Held::StepTrig: return c.held_step >= 0 && sv.knob_page == 6;
    case Held::StepDrums: return c.held_step >= 0 && !sv.xpm_map && sv.note_layout == 1;
    case Held::Step: return c.held_step >= 0;
    case Held::Track: return sv.held_track != 255;
    case Held::SlotEmpty: return c.ev.version >= 34 && c.ev.chain_len <= sv.held_slot && sv.held_slot < kChainLen;   // 255: none
    case Held::Slot: return song_view::held_slot(c.ev, sv) >= 0;
    case Held::PatternKit: return c.ev.version >= 34 && sv.held_pattern != 255;
    case Held::Pattern: return sv.held_pattern != 255;
    case Held::Fill: return sv.held_launch & (1u << 2);
    case Held::Repeat: return sv.held_launch & (7u << 5);
    case Held::Armed: return sv.peek == Mode::Menu && (sv.proj_armed || sv.menu_armed != 255);
    case Held::Peek: return sv.peek != sv.mode;
    case Held::LatchedClick: return sv.knob_page == 5;
    case Held::LatchedArp: return sv.knob_page == 7 && !sv.arp_held;
    case Held::LatchedNote: return sv.knob_page == 3 && latched;
    case Held::Shift: return sv.shift;
    case Held::VaryMutate: return c.ev.version >= 32 && sv.vary_held == 1;
    case Held::VaryGen: return c.ev.version >= 32 && sv.vary_held == 2;
    // Not while the preset browser has the jog (its push loads), nor while recording (refused).
    case Held::VaryPlays: return vary_plays(c.ev) && !c.ev.preset_browsing && !c.ev.recording;
    case Held::WaitSet: return set_change_waits(c.ev) && c.ev.proj_queued != 3;
    case Held::WaitPattern: return c.ev.playing && c.ev.queued_pattern < kPatternSlots;
    case Held::WaitMute: return c.ev.playing && __builtin_popcountll(row_pending(sv, c.ev)) == 1;
    case Held::WaitMutes: return c.ev.playing && __builtin_popcountll(row_pending(sv, c.ev)) > 1;
    case Held::WaitReset: return c.ev.playing && reset_waits(c.ev);
    case Held::UndoCancel: return c.ev.version >= 13 && c.ev.proj_queued && c.ev.proj_queued_back;
    case Held::UndoBack: return c.ev.version >= 13 && c.ev.proj_undo_back && !c.ev.proj_queued;
    case Held::StoppedTop:
    case Held::Stopped: {
        if (c.ev.playing || c.ev.rec_mode || c.ev.recording || c.ev.count_in_left) return false;
        const bool top = c.ev.bar == 0 && c.ev.beat == 0 && c.ev.sixteenth == 0;
        return (h == Held::StoppedTop) == top;
    }
    }
    return false;
}

// "A1 INTRO" (the slot and the pattern's own name), "A3" when it has none.
void pattern_words(const EngineView& ev, int p, char* out, int cap) {
    p %= kPatternSlots;
    char d[kPatternNameLen] = {};
    default_pattern_name(p, d);
    const bool named = ev.version >= 5 && ev.pattern_names[p][0] && std::strcmp(ev.pattern_names[p], d);
    if (named) std::snprintf(out, size_t(cap), "%c%d %.*s", 'A' + p / 8, p % 8 + 1, kPatternNameLen, ev.pattern_names[p]);
    else std::snprintf(out, size_t(cap), "%c%d", 'A' + p / 8, p % 8 + 1);
}

// The held thing (@), the second detail (#) and the context after the prompt.
void describe(Held h, const Ctx& c, char* arg, int acap, char* arg2, int a2cap, char* ctx, int ccap) {
    const SurfaceView& sv = c.sv;
    const EngineView& ev = c.ev;
    const auto track = [&](int t) { return t >= 0 && t < kMaxTracks ? ev.tracks[t].name : ""; };
    char pn[kPatternNameLen];
    arg[0] = arg2[0] = ctx[0] = 0;
    switch (h) {
    case Held::WaitPattern:
        pattern_words(ev, ev.queued_pattern, arg, acap);
        std::snprintf(arg2, size_t(a2cap), "%d", line_bar(ev, ev.switch_steps));
        break;
    case Held::WaitMute:
    case Held::WaitMutes: {
        const uint64_t pend = row_pending(sv, ev);
        const bool solo = sv.assign == Assign::Solo;
        const int t = __builtin_ctzll(pend), n = __builtin_popcountll(pend);
        const bool on = !(solo ? ev.tracks[t].solo : ev.tracks[t].mute);   // what it becomes
        if (n == 1) std::snprintf(arg, size_t(acap), "%s %s", track(t), solo ? (on ? "SOLO" : "SOLO OFF") : (on ? "MUTE" : "UNMUTE"));
        else std::snprintf(arg, size_t(acap), "%d %s", n, solo ? "SOLOS" : "MUTES");
        std::snprintf(arg2, size_t(a2cap), "%d", line_bar(ev, ev.launch_steps));
        break;
    }
    case Held::WaitReset: std::snprintf(arg2, size_t(a2cap), "%d", line_bar(ev, ev.launch_steps)); break;
    case Held::VaryMutate:
    case Held::VaryGen:
        std::snprintf(arg, size_t(acap), "%d %%", vary_amount(ev, h == Held::VaryGen ? 2 : 1));
        if (h == Held::VaryGen) std::snprintf(arg2, size_t(a2cap), "%s", vary_role_word(ev.vary_role));
        else std::snprintf(arg2, size_t(a2cap), "%s", vary_evolve_word(ev.evolve));
        std::snprintf(ctx, size_t(ccap), "%s", track(ev.selected_track));
        break;
    case Held::VaryPlays: {
        vary_title(ev, arg, size_t(acap));
        // EVOLVE's next draw waits for its bar line: said after the two ends.
        if (const int b = vary_evolve_bar(ev)) std::snprintf(arg2, size_t(a2cap), " \xC2\xB7 evolves at bar %d", b);
        break;
    }
    case Held::WaitSet:
    case Held::UndoCancel:
        std::snprintf(arg, size_t(acap), "%.*s", kProjectNameLen, ev.proj_queued_name[0] ? ev.proj_queued_name : "UNTITLED");
        std::snprintf(arg2, size_t(a2cap), "%u", unsigned(ev.proj_queued_bar + 1));
        break;
    case Held::UndoBack:
        std::snprintf(arg, size_t(acap), "%.*s", kProjectNameLen, ev.proj_back_name[0] ? ev.proj_back_name : "UNTITLED");
        break;
    case Held::StoppedTop:
    case Held::Stopped: {
        char pw[24];
        pattern_words(ev, ev.pattern % kPatternSlots, pw, sizeof pw);
        std::snprintf(arg, size_t(acap), "%s at %u.%u", pw, unsigned(ev.bar + 1), unsigned(ev.beat + 1));
        if (!ev.recording && !ev.count_in_left && ev.rec_track < ev.track_count && ev.rec_track < kMaxTracks &&
            (ev.trig_mask64[ev.rec_track] || (ev.version >= 85 && (sv.peek == Mode::Note || sv.peek == Mode::StepSeq))))
            std::snprintf(ctx, size_t(ccap), "REC %s %02d %.12s", sv.rec_overdub ? "OVERDUB" : "REPLACE",
                          ev.rec_track + 1, track(ev.rec_track));
        break;
    }
    case Held::CopyFrom:
        if (sv.peek == Mode::Clip) std::snprintf(arg, size_t(acap), "%s", name_or_default(ev, sv.copy_source, pn));
        else if (sv.peek == Mode::StepSeq) std::snprintf(arg, size_t(acap), "STEP %02d", sv.copy_source + 1);
        else std::snprintf(arg, size_t(acap), "%s", track(sv.copy_source));
        break;
    case Held::StepTrig:
    case Held::StepDrums:
    case Held::Step:
        if (c.held_steps > 1) std::snprintf(arg, size_t(acap), "%d STEPS", c.held_steps);
        else std::snprintf(arg, size_t(acap), "STEP %02d", c.held_step + 1);
        if (h == Held::StepTrig) std::snprintf(ctx, size_t(ccap), "%s  PAGE %d/2", track(c.held_track), sv.trig_page + 1);
        else std::snprintf(ctx, size_t(ccap), "%s", track(c.held_track));
        break;
    case Held::Scene:
        std::snprintf(arg, size_t(acap), "%c", sv.held_scene == 0 ? 'A' : 'B');
        std::snprintf(ctx, size_t(ccap), "%s", track(ev.selected_track));
        break;
    case Held::Track: std::snprintf(arg, size_t(acap), "%s", track(sv.held_track)); break;
    case Held::DelPattern:
        std::snprintf(arg, size_t(acap), "%s", name_or_default(ev, sv.del_armed_index, pn));
        if (sv.del_armed_playing) std::snprintf(ctx, size_t(ccap), "IT IS PLAYING");
        break;
    case Held::DelTrack: std::snprintf(arg, size_t(acap), "%s", track(sv.del_armed_index)); break;
    case Held::Pattern: std::snprintf(arg, size_t(acap), "%s", name_or_default(ev, sv.held_pattern, pn)); break;
    case Held::PatternKit: {
        std::snprintf(arg, size_t(acap), "%s", name_or_default(ev, sv.held_pattern, pn));
        const int bank = pattern_kit_bank(sv.held_pattern % kPatternSlots);
        std::snprintf(ctx, size_t(ccap), "BANK %c \xC2\xB7 KIT %d", char('A' + bank), song_view::bank_kit(ev, bank) + 1);
        break;
    }
    case Held::SlotEmpty:
    case Held::Slot: {
        std::snprintf(arg, size_t(acap), "%02d", (sv.held_slot & 63) + 1);
        if (sv.held_slot < ev.chain_len) pattern_words(ev, ev.chain[sv.held_slot], ctx, ccap);
        break;
    }
    case Held::Repeat: {
        static const char* r[3] = {"1/8", "1/16", "1/32"};
        for (int i = 0; i < 3; ++i)
            if (sv.held_launch & (1u << (5 + i))) {   // pitched down an octave (SHIFT + LAUNCH): a quiet arrow
                std::snprintf(arg, size_t(acap), "%s%s", r[i], ev.repeat && ev.repeat_pitch ? " \xE2\x86\x93" : "");
                break;
            }
        break;
    }
    case Held::Armed: {
        static const char* a[4] = {"", "LOAD", "NEW PROJECT", "RECOVER"};
        if (sv.project_stage_discard_armed) std::snprintf(arg, size_t(acap), "DISCARD STAGE");
        else if (sv.project_earlier_confirm) std::snprintf(arg, size_t(acap), "%s", sv.project_stage_active ? "RESTORE STAGE" : "RESTORE SAVE");
        else if (sv.proj_armed) std::snprintf(arg, size_t(acap), "%s", a[std::min<int>(sv.proj_armed, 3)]);
        else std::snprintf(arg, size_t(acap), "%s SLOT %d", sv.menu_armed < 8 ? "SAVE" : "LOAD", sv.menu_armed % 8 + 1);
        break;
    }
    case Held::Erasing:
    case Held::DeleteRec: std::snprintf(ctx, size_t(ccap), "%s", track(ev.rec_track)); break;
    default: break;
    }
}

// Copies `tmpl` into out with the placeholders filled in.
void expand(const char* tmpl, const char* arg, const char* arg2, const step::Binding* b, const SurfaceView& sv, char* out,
            int cap) {
    int n = 0;
    const auto put = [&](const char* s) {
        while (*s && n + 1 < cap) out[n++] = *s++;
    };
    char ctl[24] = "";
    for (const char* p = tmpl; *p && n + 1 < cap; ++p) {
        switch (*p) {
        case '@': put(arg); break;
        case '#': put(arg2); break;
        case '%': put(b ? b->label : ""); break;
        case '&':
            if (b) control_label(uint16_t(b->first), uint16_t(b->last), uint8_t(b->trig), ctl, sizeof ctl);
            put(ctl);
            break;
        case '<': put(mode_name(sv.mode)); break;
        case '>': put(mode_name(sv.peek)); break;
        default: out[n++] = *p; break;
        }
    }
    out[n] = 0;
}

}  // namespace

ModeLine mode_line(const SurfaceView& sv) {
    ModeLine l{};
    l.name = mode_name(sv.peek);
    l.peek = sv.peek != sv.mode;
    l.back = mode_name(sv.mode);
    for (const PadsRow& r : kPads)
        if (r.mode == sv.peek) {
            if (r.pads[0] == '@') std::snprintf(l.pads, sizeof l.pads, "%s", mixer_page_name(sv.mixer_page));
            else std::snprintf(l.pads, sizeof l.pads, "%s", r.pads);
        }
    // LV28: CLIP's columns 3-8 play MASTER's kills, loops and effects (the table's pad columns,
    // Binding::cols); the pill names them as MASTER's does.
    if (sv.peek == Mode::Clip && clip_live_layout()) std::snprintf(l.pads, sizeof l.pads, "%s", "COL 1-2 PATTERNS / 3-8 FX");
    // LV23: MENU's SET LIST page (SurfaceView v26 menu_page 4): the pads are the set's entries.
    if (sv.peek == Mode::Menu && sv.menu_page == 4) std::snprintf(l.pads, sizeof l.pads, "%s", "SET LIST");
    // MENU's SETTINGS page (SurfaceView v36 menu_page 2): row 2 holds the sections (23 §4).
    if (sv.peek == Mode::Menu && sv.menu_page == 2) std::snprintf(l.pads, sizeof l.pads, "%s", "SETTINGS");
    if (sv.peek == Mode::Menu && sv.menu_page == 5) std::snprintf(l.pads, sizeof l.pads, "%s", "FIND");   // WM6
    if (sv.xpm_map) {
        const bool steps = sv.peek == Mode::StepSeq && !sv.xpm_audition;
        const char* pads = sv.xpm_map == 1 ? (steps ? (sv.xpm_page ? "KIT E-F" : "KIT A-B")
                                                  : (sv.xpm_page ? "KIT E-H" : "KIT A-D"))
                                           : "CHROMATIC KEYS";
        std::snprintf(l.pads, sizeof l.pads, "%s%s", steps ? "STEPS + " : "", pads);
        return l;
    }
    // LV31: NOTE's drum layout (SurfaceView v27 note_layout 1): a column per track of the bank, rows
    // = velocity.
    if (sv.peek == Mode::Note && sv.note_layout == 1) std::snprintf(l.pads, sizeof l.pads, "%s", "TRACKS \xC3\x97 VELOCITY");
    // WM2: the CHORDS layout: a row an octave of the key's degrees, the track's CHORD on each.
    if (sv.peek == Mode::Note && sv.note_layout == 2) std::snprintf(l.pads, sizeof l.pads, "%s", "CHORDS IN KEY");
    // LV39 / LV40: 16 LEVELS (a 4 x 4 block, repeated), PROGRESSION (a row a progression), TONNETZ.
    if (sv.peek == Mode::Note && sv.note_layout >= step::kLayVelocity && sv.note_layout <= step::kLayDecay)
        std::snprintf(l.pads, sizeof l.pads, "%s", sv.note_layout == step::kLayVelocity ? "16 VELOCITIES" : sv.note_layout == step::kLayTune ? "16 PITCHES"
                                                 : sv.note_layout == step::kLayFilter ? "16 CUTOFFS" : "16 DECAYS");
    if (sv.peek == Mode::Note && sv.note_layout == step::kLayProgression) std::snprintf(l.pads, sizeof l.pads, "%s", "PROGRESSIONS");
    if (sv.peek == Mode::Note && sv.note_layout == step::kLayTonnetz) std::snprintf(l.pads, sizeof l.pads, "%s", "TONNETZ");
    return l;
}

bool next_action(const SurfaceView& sv, const EngineView& ev, int held_step, int held_steps, int held_track,
                 Hint& out) {
    out = Hint{};
    const bool recent_input = (sv.peek == Mode::StepSeq || sv.peek == Mode::Note) &&
                              !ev.recording && !ev.count_in_left && ev.capture_notes && ev.capture_tracks;
    const Ctx c{sv, ev, held_step, held_steps, held_track};
    for (int i = 0; i < kRowCount; ++i) {
        const Row& r = kRows[i];
        if (!(r.modes & M(sv.peek)) || !active(r.held, c)) continue;
        if (recent_input && (r.held == Held::Stopped || r.held == Held::StoppedTop)) continue;
        const step::Binding* b = nullptr;
        if (r.act != Act::None) {
            b = row_binding(r, sv.peek);
            if (!b) continue;   // the control map does not do this here: say nothing rather than wrong
        }
        char arg[40], arg2[32];
        describe(r.held, c, arg, sizeof arg, arg2, sizeof arg2, out.context, sizeof out.context);
        out.row = uint8_t(i + 1);
        out.tone = r.held == Held::Scene && sv.held_scene == 1 ? HintTone::SceneB : r.tone;
        expand(r.control, arg, arg2, b, sv, out.control, sizeof out.control);
        expand(r.text, arg, arg2, b, sv, out.text, sizeof out.text);
        if (r.held == Held::WaitSet && ev.version >= 85) {
            // The hint band crossfades. Keep it static so it never trails the countdown.
            if (ev.launch_ringing || ev.launch_release || ev.launch_saving || ev.proj_queued == 1)
                std::snprintf(out.text, sizeof out.text, "SHIFT + MENU AGAIN CANCELS");
        }
        return true;
    }
    if (recent_input) {
        std::snprintf(out.control, sizeof out.control, "COPY + REC");
        char bars[24];
        if (!ev.capture_min_bars) std::snprintf(bars, sizeof bars, "64 STEP LIMIT");
        else if (ev.capture_min_bars != ev.capture_bars) std::snprintf(bars, sizeof bars, "%d-%d BARS", ev.capture_min_bars, ev.capture_bars);
        else std::snprintf(bars, sizeof bars, "%d BAR%s", ev.capture_bars, ev.capture_bars == 1 ? "" : "S");
        std::snprintf(out.text, sizeof out.text, "RECENT INPUT / %s / %d NOTES", bars, ev.capture_notes);
        int at = 0, shown = 0;
        for (int t = 0; t < std::min(int(ev.track_count), kMaxTracks) && at < int(sizeof out.context) - 8; ++t) {
            if (!(ev.capture_tracks >> t & 1u)) continue;
            at += std::snprintf(out.context + at, sizeof out.context - size_t(at), "%s%02d", at ? "," : "TO ", t + 1);
            ++shown;
        }
        const int remaining = __builtin_popcountll(ev.capture_tracks) - shown;
        if (remaining > 0) std::snprintf(out.context + at, sizeof out.context - size_t(at), " +%d", remaining);
        out.tone = HintTone::Record;
        return true;
    }
    if ((sv.peek == Mode::StepSeq || sv.peek == Mode::Note) && ev.playing && !ev.recording && !ev.count_in_left &&
        ev.rec_track < ev.track_count && ev.rec_track < kMaxTracks &&
        (ev.trig_mask64[ev.rec_track] || (ev.version >= 85 && ev.tracks[ev.rec_track].length))) {
        std::snprintf(out.control, sizeof out.control, "NEXT REC %s", sv.rec_overdub ? "OVERDUB" : "REPLACE");
        std::snprintf(out.text, sizeof out.text, "%02d %.12s / %d STEPS / SHIFT + REC SETTINGS", ev.rec_track + 1,
                      ev.tracks[ev.rec_track].name, ev.tracks[ev.rec_track].length);
        if (ev.rec_length)
            std::snprintf(out.context, sizeof out.context, "PUNCH OUT / %d BAR%s", int(ev.rec_length), ev.rec_length == 1 ? "" : "S");
        out.tone = sv.rec_overdub ? HintTone::Hand : HintTone::Queue;
        return true;
    }
    return false;
}

int launch_pending(const EngineView& ev) {
    int n = __builtin_popcountll(ev.pending_mute) + __builtin_popcountll(ev.pending_solo);
    if (ev.playing && reset_waits(ev)) ++n;   // LV30: RESET PERFORM waits for the line
    if (ev.queued_pattern != 255) ++n;
    if (ev.version >= 9 && ev.stop_all_pending) ++n;
    if (ev.version >= 13 && ev.proj_queued) ++n;   // D1: a project load (or UNDO's swap back) waits
    return n;
}

float launch_progress(const EngineView& ev) {
    if (ev.version < 9 || !ev.playing) return -1.f;
    const int q = ev.launch_quantize;
    if (q <= 0 || q >= kLaunchQuantizes) return -1.f;
    const float steps = float(launch_quantize_grid(q, view_bar16(ev)));
    return std::clamp(1.f - ev.launch_steps / steps, 0.f, 1.f);
}

void clock_text(uint32_t unix_s, long now_unix, char* out, int cap, bool day) {
    const time_t t = time_t(unix_s), n = time_t(now_unix);
    tm a{}, b{};
    localtime_r(&t, &a);
    localtime_r(&n, &b);
    static const char* mon[12] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
    if (day && (a.tm_year != b.tm_year || a.tm_yday != b.tm_yday))
        std::snprintf(out, size_t(cap), "%d %s %02d:%02d", a.tm_mday, mon[a.tm_mon % 12], a.tm_hour, a.tm_min);
    else std::snprintf(out, size_t(cap), "%s%02d:%02d", day ? "today " : "", a.tm_hour, a.tm_min);
}

bool start_card(const SurfaceView& sv, const EngineView& ev, long now_unix, StartCard& out) {
    out = StartCard{};
    if (ev.playing) return false;   // the UI came back to a set in progress: nothing to start
    const Mode m = sv.peek;
    std::snprintf(out.project, sizeof out.project, "%.*s", kProjectNameLen, ev.project_name[0] ? ev.project_name : "UNTITLED");
    for (char* p = out.project; *p; ++p) *p = char(*p >= 'a' && *p <= 'z' ? *p - 32 : *p);
    out.unsaved = ev.project_dirty != 0;
    out.recovery = ev.recovery != 0;
    char clk[24];
    if (ev.project_saved_time) {
        clock_text(ev.project_saved_time, now_unix, clk, sizeof clk, true);
        std::snprintf(out.saved, sizeof out.saved, "saved %s", clk);
    } else {
        std::snprintf(out.saved, sizeof out.saved, "never saved");
    }
    int n = std::snprintf(out.facts, sizeof out.facts, "%.1f BPM \xC2\xB7 %d TRACKS", double(ev.bpm), int(ev.track_count));
    if (n > 0 && ev.version >= 6 && ev.chain_len)
        std::snprintf(out.facts + n, sizeof out.facts - size_t(n), " \xC2\xB7 SONG %d SLOT%s%s", int(ev.chain_len),
                      ev.chain_len == 1 ? "" : "S", ev.chain_on ? "" : " (OFF)");
    // What PLAY starts: the pattern that is current (a queue switches at once while stopped), at
    // the playhead (STOP once keeps it where it stopped).
    out.pattern = uint8_t(ev.pattern % kPatternSlots);
    std::snprintf(out.slot, sizeof out.slot, "%c%d", 'A' + out.pattern / 8, out.pattern % 8 + 1);
    char d[kPatternNameLen] = {};
    default_pattern_name(out.pattern, d);
    if (ev.version >= 5 && ev.pattern_names[out.pattern][0] && std::strcmp(ev.pattern_names[out.pattern], d))
        std::snprintf(out.name, sizeof out.name, "%.*s", kPatternNameLen - 1, ev.pattern_names[out.pattern]);
    const bool top = ev.bar == 0 && ev.beat == 0 && ev.sixteenth == 0;
    std::snprintf(out.verb, sizeof out.verb, "%s", top ? "starts" : "continues");
    std::snprintf(out.at, sizeof out.at, "%u.%u", unsigned(ev.bar + 1), unsigned(ev.beat + 1));
    // The other ways, each only when the control map has its bindings in this mode.
    int k = 0;
    if (!top && find(C::Play, Trig::Press, Mod::Shift, Act::PlayFromTop, m))
        std::snprintf(out.how[k++], sizeof out.how[0], "SHIFT + PLAY from the top");
    if (find(C::Clip, Trig::Press, Mod::None, Act::ModeClip, m) && find(C::Pad0, Trig::Press, Mod::None, Act::PatternQueue, Mode::Clip))
        std::snprintf(out.how[k++], sizeof out.how[0], "CLIP + a pattern pad picks another first pattern");
    if (find(C::Menu, Trig::Press, Mod::None, Act::ModeMenu, m))
        std::snprintf(out.how[k++], sizeof out.how[0], "MENU another project");
    // D7: after a crash the engine reopened the newest autosave (or the project as saved) and waits
    // for PLAY, which resumes what played.
    if (ev.version >= 13 && ev.engine_restarted) {
        out.restarted = true;
        out.restart_autosave = ev.restart_autosave != 0;
        if (ev.restart_was_playing) std::snprintf(out.verb, sizeof out.verb, "resumes");
        std::snprintf(out.restart_line, sizeof out.restart_line, "ENGINE RESTARTED%s%s",
                      out.restart_autosave ? " \xC2\xB7 AUTOSAVE REOPENED" : " \xC2\xB7 THE SAVED PROJECT REOPENED",
                      ev.restart_was_playing ? " \xC2\xB7 PLAY RESUMES" : "");
        if (out.restart_autosave && find(C::Save, Trig::Press, Mod::None, Act::ProjectSave, m))
            std::snprintf(out.how[k++], sizeof out.how[0], "SAVE keeps the recovered edits");
    }
    if (out.recovery) {
        char at[24] = "";
        if (ev.recovery_time) clock_text(ev.recovery_time, now_unix, at, sizeof at, true);
        const char* when = std::strncmp(at, "today ", 6) ? at : at + 6;   // a caps line: the time alone today
        if (find(C::Menu, Trig::Press, Mod::None, Act::ModeMenu, m))
            std::snprintf(out.recovery_line, sizeof out.recovery_line, "LAST SESSION ENDED UNSAVED \xC2\xB7 AUTOSAVE %s \xC2\xB7 MENU, THEN RECOVER", when);
        else
            std::snprintf(out.recovery_line, sizeof out.recovery_line, "LAST SESSION ENDED UNSAVED \xC2\xB7 AUTOSAVE %s", when);
    }
    return true;
}

int hint_row_count() { return kRowCount; }

bool hint_row_valid(int row, Mode m) {
    if (row < 1 || row > kRowCount) return false;
    const Row& r = kRows[row - 1];
    if (!(r.modes & M(m))) return false;
    return r.act == Act::None || row_binding(r, m) != nullptr;
}

uint16_t hint_row_modes(int row) { return row >= 1 && row <= kRowCount ? kRows[row - 1].modes : 0; }

bool mode_pads_valid(Mode m) {
    for (const PadsRow& r : kPads) {
        if (r.mode != m) continue;
        const Mod none = Mod::None;
        const step::Binding* b = step::lookup(Control::Pad0, Trig::Press, m, &none, 1);
        return b && b->act == r.act;
    }
    return false;
}

}  // namespace kern::ui
