// KERN STEP: the control map as data (08 §9). One row per binding: which control (or range), which
// trigger, under which modifier, in which modes, does what. The runtime (step_map.cpp) looks every
// press, turn and touch up here; the same table feeds the coverage check (tests/test_surface_bindings),
// the SHIFT overlay and the control reference.
//
// Owner: surface agent.
#pragma once
#include <cstdint>
#include "../../ipc/controls.hpp"
#include "../../ipc/views.hpp"

namespace kern::step {

enum class Act : uint8_t {
    None,
    // modes (G2, G3) and pages
    ModeStepSeq, ModeMatrix, ModeNote, ModeClip, ModeXyFx, ModeMixer, ModeMaster, ModeMenu,
    AssignButton,      // MUTE / SOLO / REC ARM / CLIP STOP: function of the assign row
    KnobsNext, KnobsPrev,
    Edit,
    // modifiers (held)
    ModShift, ModDelete, ModCopy, ModSelect,
    // transport and tempo
    Play, PlayFromTop, Stop, StopReset, Record, Metronome, Tap, TempoJog, TempoTurn, Panic,
    Undo, Redo,
    // pads
    StepPad, StepClear, StepCopy, StepSelect, SetLength,
    KeyPad, StepNote,
    MatrixPad, MatrixClear,
    PatternQueue, PatternNow, PatternClear, PatternCopy,
    XyPad, LevelPad, MenuPad, ProjectEarlier,
    // track rows
    TrackSelect, TrackClear, TrackCopy, TrackAssign,
    // launch column
    StepPage, Fill, FillLatch, Scene, Repeat,
    // navigation
    Arrow, ArrowJump, JogTurn, JogPush, Crossfade,
    // Q-Links (G1, G9, G10)
    QlinkTurn, QlinkTouch, QlinkReset, LockTurn, TrackTurn, SceneTurn, NoteSetTurn,
    // workflow pass
    MuteQuantize, CountIn, SceneCapture, SceneClear,
    // live pass 2 (UI agent)
    ClickSettings,     // SHIFT + TAP TEMPO: the Q-Links address tempo and click (latched)
    ScreenStep,        // kern-ui's hold of a step no pad shows (Control::ScreenStep)
    // performance depth (engine agent)
    ModeNavigate,      // NAVIGATE: the chain (03 §3)
    ChainToggle,       // NAVIGATE, LAUNCH 1: chain playback on / off (SHIFT + NAVIGATE is XYFX)
    NavPad, NavNow, NavDelete,   // NAVIGATE pads: slots (jump), patterns (queue; NAVIGATE held: append)
    PatternHold,       // SELECT + pattern pad: hold it without queueing (jog = colour)
    PatternColour,     // jog with a pattern pad held: its colour
    MicroJog,          // jog with steps held: micro-timing
    Arp, ArpLatch,     // ARP: tap = on / off, hold = arp page (SHIFT + ARP: ArpSettings). ArpLatch is
                       // unbound: the latch is a setting on the arp page
    ArpTurn,           // Q-Link with ARP held
    // live recording (recording agent)
    Overdub,           // OVERDUB: arm adding; while REC replaces: switch to adding; else punch out
    RecErase,          // DELETE + key while recording: erase that note as the playhead passes
    // projects agent
    ProjectSave,       // SAVE: save the project (untitled: the next "PROJECT nn")
    ProjectSaveAs,     // SHIFT + SAVE: save as the next "PROJECT nn" (the screen names it)
    // printed labels (CONTROL-MAP, 08 §4; open choices in open_map.hpp)
    StopAll,           // STOP ALL: every track stops at the next launch-quantize line, transport runs
    LaunchQuantize,    // SHIFT + track select n: the printed value [A63]
    TrackSettings,     // hold EDIT + track select: that track's settings (SOUND); SHIFT + CLIP: the selected one
    ArpSettings,       // SHIFT + ARP: the arp page latched on the Q-Links
    NoteSettings,      // SHIFT + NOTE: scale, root, octave, velocity, pressure, speed, play, layout latched
    StepSettings,      // SHIFT + STEP SEQ: new-step velocity, the track's SPEED (Q6) and PLAY mode (Q7) latched (SQ4)
    KnobsPick,         // hold KNOBS + touch Q-Link n: bank n (replaces "previous bank")
    // STEP depth (mvp-step)
    MatrixCopy,        // COPY + MATRIX pad: source step, then destinations on any track (G6)
    // live set flow (11 §4)
    ClearMutes,        // DELETE + MUTE / SOLO: unmute / unsolo every track at the launch line (item 11)
    // the STRATA port: MASTER pads (engine/perfmix.hpp). Row 1: kills and loops; rows 2-3: effects
    KillPad,           // MASTER pads 1-3: kill LOW / MID / HIGH while held (a tap on a latched one: off)
    KillLatch,         // SHIFT + kill pad: latch it (again: off)
    LoopPad,           // MASTER pads 5-8: loop 1 / 2 / 4 / 8 bars from the next bar; again: leave
    PerfPad,           // MASTER rows 2-3: a performance effect while held, riding in over FX GLIDE
    PerfLatch,         // SHIFT + effect pad: latch it (again: off)
    // the STRATA port: the PERFORM bank and 8 scenes (engine/perform_bank.cpp)
    MacroLearn,        // SHIFT + KNOBS: the PERFORM macro last touched learns the next knobs turned
                       // (up to 4); SHIFT + KNOBS again: done
    MacroClear,        // DELETE + touch a Q-Link: its recorded moves go (LV34: track page = that
                       // knob's locks on the selected track, MASTER = that knob's lane, PERFORM =
                       // the macro's lane); a PERFORM macro with none recorded has no targets
    ScenePick,         // hold a scene + pads 1-8: that side plays stored scene 1-8 (SHIFT: now)
    // the STRATA port: note repeat and the fuller beat repeat (engine/rolls.cpp)
    NoteRepeat,        // NOTE, LAUNCH 1: held keys roll at the note repeat rate; tap latches, hold = while held
    RollRate,          // NOTE, LAUNCH 2: the note repeat rate one step faster (SHIFT: slower)
    RepeatPitch,       // SHIFT + LAUNCH 6-8: the beat repeat pitched down an octave
    RepeatWalk,        // a beat repeat held + LEFT / RIGHT: its rate slower / faster, triplets between
    // presets (docs/concept/13-presets.md §5)
    PresetStep,        // - / +: the selected track's previous / next preset (SHIFT: category) [A62]
    PresetBrowse,      // SHIFT + LOAD: the browser opens on the selected track (its sound kept for cancel)
    PresetJog,         // browsing: the jog loads the previous / next preset (SHIFT: category); while
                       // the track is heard it only moves the cursor (LV27)
    PresetKeep,        // browsing: jog push loads the cursor's preset (on it already: keeps); LOAD
                       // loads it and keeps
    PresetCancel,      // browsing: a mode button puts the sound back as it was
    PresetSave,        // browsing: SAVE keeps the sound as a user preset ("<name> 2")
    // the STRATA port: JAM REC (engine/jamrec.hpp)
    JamRec,            // MASTER pad 4: record the set to the card (running: a hint how to stop)
    JamStop,           // SHIFT + MASTER pad 4: stop; the file is closed and named in a toast
    // the live performance review (2026-12-12)
    PerformReset,      // hold DELETE + MASTER: RESET PERFORM at the launch line (SHIFT: now; again
                       // while it waits: cancel). LV30
    DrumPad,           // NOTE, drum layout: the column's track at the row's velocity (LV31)
    // performance capture (LV34, engine/capture.cpp)
    ClearMoves,        // DELETE + REC: the recorded moves of the page: the selected track's locks
                       // (track page), or every motion lane of the pattern (MASTER, PERFORM)
    // the set list (LV23, menu.cpp)
    SetListNext,       // SHIFT + MENU: the next song of the set list at the launch line; again: cancel
    SetListAdd,        // MENU, PROJECT page: COPY + a project pad appends it to the set list
    SetListRemove,     // MENU, SET LIST page: DELETE + an entry's pad removes it
    // MUTATE and GEN (docs/concept/20-mutate-gen.md; engine/vary.cpp). MASTER row 3 pads 7 / 8,
    // CLIP row 3 columns 3 / 4. A press plays a candidate (again: another); jog push keeps it,
    // UNDO or DELETE + the pad reverts it; held + Q-Links: its settings
    Mutate,            // a variation of the selected track's steps
    MutateAll,         // SHIFT: of every track heard
    Gen,               // new steps for the selected track from its role, in the NOTE pads' key
    GenAll,            // SHIFT: for every track heard
    VaryRevert,        // DELETE + MUTATE or GEN: the steps as they were
    VaryTurn,          // a MUTATE / GEN pad held + Q-Link 1 AMOUNT / DENSITY, Q-Link 2 EVOLVE, 3 KIND (MUTATE)
    // the sequencer extras (docs/concept/41-sequencer-extras.md §9, SQ5a): CLIP and MASTER row 3
    // columns 5 / 6, row 5 column 3; SHIFT + MIXER; MIXER row 1; the tempo page
    LockPad,           // LOCK: the sound stashed in scene 8; again: swapped (DELETE + the pad: empty)
    LockClear,         // DELETE + LOCK: scene 8 empty
    LiveRndPad,        // LIVE RND: a tap arms the selected track (SHIFT: every track); held + Q1: N
    EuclidPad,         // EUCLID: held + Q1 HITS, Q2 ROTATE, Q3 STEPS; the release writes (SHIFT: adds)
    ModSettings,       // SHIFT + MIXER: the MOD page latched on the Q-Links
    MuteStatePad,      // MIXER row 1: SHIFT + pad recalls mute state 1-8 (at the line), EDIT + pad stores,
                       // DELETE + pad clears
    MuteStateStore,
    MuteStateClear,
    TempoRamp,         // TAP TEMPO held + jog push: the tempo runs to Q2 over Q3 bars (again: stop)
    // the machine browser (14 §7 MR6, browse_pads.hpp)
    BrowsePad,         // browsing: row 1 = FAV, RECENT, the 6 categories; rows 2-8 = that list's
                       // machines (a tap picks one, SHIFT + tap stars it)
    // kits and song sections (SQ10, SQ7; docs/concept/21-kits-and-sections.md)
    KitTurn,           // CLIP / NAVIGATE, a pattern pad held + Q-Link 1: the kit its bank plays
    ClipLaunch,        // CLIP: a track's select button held + a pattern pad: that track plays the pattern's
                       // clip from the next launch line (SHIFT: now); again while it waits: cancelled (LV37)
    FollowTurn,        // CLIP / NAVIGATE, a pattern pad held + Q-Link 2 / 3: the selected track's clip in that
                       // pattern: FOLLOW ACTION, FOLLOW BARS (LV37)
    SectionTurn,       // NAVIGATE, a chain slot held + Q-Link n: its section's field n (REPEAT, SCN A,
                       // SCN B, MORPH, ENERGY, TEMPO, TRANSP, MUTES); fully left: KEEP
    SectionCapture,    // NAVIGATE, EDIT + a chain slot: its section takes the state now
    SlotHold,          // (pad context) a chain slot held: a tap jumps on release, a turn edits
    // RESAMPLE (SM2, engine/resample.hpp)
    Resample,          // its page open, MASTER pad 23: a take of SOURCE into the selected track;
                       // armed: cancel; recording: stop (on the bar grid: at the next bar line;
                       // again: now)
    ResampleDrop,      // its page open, MASTER pad 24: drop the take (armed: cancel)
    ResampleSettings,  // SHIFT + MASTER: RESAMPLE's settings on the Q-Links (latched)
    PerfShapeTurn,     // an effect pad held + Q-Link 1 DEPTH, Q-Link 2 TIME of that effect (2026-12-13)
    // Performing a song from CLIP (workflow review WM3-WM5, 2026-12-13): the launch column's top two
    SongHold,          // LAUNCH 1: HOLD the playing chain slot; again: the song goes on
    SongNext,          // LAUNCH 2: the next slot at the launch line (SHIFT: now; again: cancel)
    SongBack,          // DELETE + LAUNCH 1: BACK TO SONG at the line (the hand's fields back to the song)
    ArrRec,            // SHIFT + LAUNCH 1: ARR REC, the chain written by playing; again (or STOP): done
    AutoRec,           // EDIT + LAUNCH 1: AUTO REC (SQ14), MASTER and macro knob moves written into the song's lines
    AutoClear,         // DELETE + LAUNCH 2: every song automation line cleared (UNDO restores)
    MacroAuto,         // COPY + KNOBS: the empty PERFORM macros from the tracks' roles (WM13)
    // samples from the panel (WM8, SP7; browse_samples.cpp): the browser's SAMPLES level on a track
    // whose machine plays samples (SAMPLER, LOOP, GRAIN); the jog and push are PresetJog / PresetKeep's
    BrowseBack,        // browsing: LEFT = the folder above; at the top: back to the presets
    BrowseIn,          // browsing: RIGHT = from the presets to the samples; on a folder: open it
    Capture,           // COPY + REC (WM11): what was just played, into the pattern (Cmd::CapturePlayed)
    Quantize,          // SELECT + REC (SQ17): the selected track's trigs onto the step lines (Cmd::Quantize)
    Humanize,          // EDIT + REC (SQ17): the selected track's timing and velocity shaken a little (Cmd::Humanize)
    Throw,             // CLIP / MASTER row 1 column 6 (WM16): SEND THROW of the selected track while held
    // effects on the panel (docs/concept/25-effects.md §5, FX4; fx_panel.cpp)
    FxPick,            // Q1 held on a slot bank: rows 1-7 a type of that row's category, row 8 pad 1
                       // BYPASS, pad 8 OFF (STOCK on RETURN A-C)
    FxSave,            // SAVE with Q1 held on an insert / return / master slot: the slot as a user FX preset (FX7b)
    FxStep,            // jog or - / + with Q1 held: the previous / next preset of the type (factory, then user; FX7b)
    ChainEnd,          // NAVIGATE, SHIFT + LAUNCH 1: the chain's END, LOOP -> LAST -> STOP
    // the visualizer (UI24, docs/concept/26-visualizer.md; viz_panel.cpp)
    Viz,               // MASTER pad 57 (row 8, column 1): the master out on the pads, the screen and the eight OLEDs
    VizKind,           // the visualizer up + jog: the next / previous kind (core/viz.hpp)
    VizLeave,          // the visualizer up + any pad: leave it; the press plays nothing
    // the input looper (SM19, engine/input_looper.hpp, docs/concept/31-input-looper.md): MASTER row 4,
    // columns 3-5. SHIFT + RESAMPLE's page Q5-Q7 are its settings
    InLoop,            // MASTER pad 27: record the input, play it, overdub a layer; again: the next step
    InLoopClear,       // DELETE + pad 27: the loop and its undone layers
    InLoopExport,      // SHIFT + pad 27: one cycle into a sample on the selected track (RESAMPLE's writer)
    InLoopUndo,        // MASTER pad 28: the last layer off
    InLoopRedo,        // SHIFT + pad 28: the last undone layer back
    InLoopMute,        // MASTER pad 29: the loop silent, running in time; again: heard
    SampleEditSettings,   // SHIFT + EDIT: SAMPLE EDIT's page on the Q-Links (latched; SM25, doc 32)
    SampleEditApply,      // its page open, jog push: run the operation on the selected track's sample
    // the crossfader between tracks and the cue (docs/concept/37-crossfader-cue.md)
    TrackSide,         // ASSIGN A / B held + a track button: the track on that side (again: THRU) (LV38)
    SoloCueMode,       // SHIFT + SOLO: the SOLO row sets a track's cue, not its solo; again: back (LV22)
    // the GEN SONG panel (BACKLOG PS3, docs/concept/50-gen-song.md; gen_panel.cpp)
    GenPanel,          // MASTER pad 58 (row 8, column 2): the GEN panel on the pads and the Q-Links
    GenPad,            // the panel up + a pad: part in section (rows 1-7), re-roll / lock / assign (row 8), PREVIOUS, GENERATE
    GenLaunch,         // the panel up + LAUNCH 1-7: queue the section; LAUNCH 8: generate (SHIFT: previous)
    GenBank,           // the panel up + KNOBS: the Q-Links' bank, SHAPE or HARMONY
    kCount
};

// What else is held when the event arrives. Lookup tries the active ones in this order, then None.
enum class Mod : uint8_t {
    None, Delete, Copy, Select, HoldLength, HoldScene, HoldTap, HoldNote, HoldStep, HoldTrack, Shift,
    HoldArp, HoldPattern,   // performance depth
    Edit, HoldKnobs,        // printed labels: EDIT held (G8), KNOBS held
    HoldRepeat,             // the STRATA port: a beat repeat button (LAUNCH 6-8) held
    Browse,                 // presets: the browser is open (SHIFT + LOAD); tried before SHIFT
    DrumLayout,             // NOTE's pads are the drum layout (LV31; Q-Link 8 LAYOUT of the note
                            // settings): a state, not a hold, tried after the holds of a pad's
                            // context (DELETE, a scene) and before a held step
    HoldVary,               // a MUTATE or GEN pad held (20): the Q-Links set AMOUNT / DENSITY, EVOLVE, KIND
    HoldSlot,               // SQ7: NAVIGATE, a chain slot pad held
    ResamplePage,           // RESAMPLE's page open (SHIFT + MASTER, 22 §3): a state, tried after the
                            // holds and before SHIFT; MASTER row 3 pads 7 / 8 are RESAMPLE and DROP
    HoldPerf,               // an effect pad held (MASTER rows 2-3, CLIP columns 7-8): Q1 DEPTH, Q2 TIME
    FxPick,                 // FX4: Q1 held on a slot bank (INSERT, RETURN, MASTER FX): the pads pick
                            // its type; tried first, over every other hold
    Viz,                    // UI24: the visualizer is up: the pads only leave it, the jog picks the
                            // kind; tried right after FxPick, over the holds (a pad never plays)
    SampleEditPage,         // SAMPLE EDIT's page open (SHIFT + EDIT, 32 §4): a state tried with
                            // RESAMPLE's, after the holds and before SHIFT; the jog push applies
    Gen,                    // the GEN panel is up (PS3, 50): its pads, LAUNCH column and KNOBS first,
                            // then the holds (SHIFT, SELECT and DELETE are read by its handlers)
    kCount
};

enum class Trig : uint8_t { Press, Turn, Touch, Position };

using ModeMask = uint16_t;
constexpr ModeMask mode_bit(Mode m) { return ModeMask(1u << unsigned(m)); }
constexpr ModeMask kAllModes = 0x1FF;   // every Mode, Navigate (v6) included
constexpr ModeMask kPadModesTrack = mode_bit(Mode::StepSeq) | mode_bit(Mode::Matrix) | mode_bit(Mode::Note) |
                                    mode_bit(Mode::Clip);

struct Binding {
    Control first, last;     // inclusive range
    Trig trig;
    Mod mod;
    ModeMask modes;
    Act act;
    bool global;             // a global assignment of 08 §4: no mode may override it
    const char* label;       // short text for the SHIFT overlay and the reference
    // Pads only: the pad columns (bit n: column n + 1) the binding covers inside [first, last].
    // CLIP's live layout (LV28) splits the matrix by column: columns 1-2 patterns, 3-8 MASTER's
    // performance pads. 0xFF: every column (and every non-pad binding).
    uint8_t cols = 0xFF;
};
// Whether binding b covers control c (its range, and for a pad its column mask).
bool covers(const Binding& b, Control c);

struct ActionInfo {
    Act act;
    const char* name;
    bool perf;               // needed during a set: must have a binding the Force can send
};

const Binding* bindings(int& count);
const ActionInfo& action_info(Act a);

// The binding for an event, trying `mods` (in priority order, ending with None) one after the other.
const Binding* lookup(Control c, Trig t, Mode m, const Mod* mods, int nmods);

// 08 §9 checks. Writes one line per problem into `report` (may be null); returns the problem count.
//  - every perf action has a binding on a control the Force can send (force_reachable),
//  - no two bindings overlap in control, trigger, modifier and mode,
//  - no non-global binding shadows a global one (same control, trigger, modifier, mode).
int check_bindings(char* report, int cap);

}  // namespace kern::step
