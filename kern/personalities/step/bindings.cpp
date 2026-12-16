// KERN STEP: the binding table (03 §3, 08 §3-§4, MVP subset of 09 §1) and its checks (08 §9).
#include "bindings.hpp"
#include <cstdio>
#include "../../surface/force_protocol.hpp"
#include "open_map.hpp"

namespace kern::step {

namespace {

constexpr ModeMask M(Mode m) { return mode_bit(m); }
constexpr ModeMask kStep = M(Mode::StepSeq), kMatrix = M(Mode::Matrix), kNote = M(Mode::Note), kClip = M(Mode::Clip),
                   kXy = M(Mode::XyFx), kMaster = M(Mode::Master), kMixer = M(Mode::Mixer), kMenu = M(Mode::Menu),
                   kNav = M(Mode::Navigate);
// WM10: CLIP's live columns and MASTER share one pad shape.
constexpr ModeMask kLive = kClip | kMaster;
constexpr Control P(int n) { return Control(uint16_t(Control::Pad0) + n); }
constexpr Control kQ1 = qlink(0), kQ2 = qlink(1), kQ3 = qlink(2), kQ8 = qlink(7);
constexpr Control kT1 = track_sel(0), kT8 = track_sel(7), kA1 = track_assign(0), kA8 = track_assign(7);
// [A63] the row whose SHIFT layer is launch quantize, and the other one (open_map.hpp)
constexpr Control kLq1 = open::kLaunchQuantizeOnSelectRow ? kT1 : kA1, kLq8 = open::kLaunchQuantizeOnSelectRow ? kT8 : kA8;
// Bindings that rest on an open assumption carry these masks: 0 = the switch in open_map.hpp is off,
// the row never matches (and the 08 §9 checks ignore it).
constexpr ModeMask kIfLaunchIsClip = open::kLaunchIsClip ? kAllModes : 0;     // [A62]
constexpr ModeMask kIfAssignScenes = open::kAssignAreScenes ? kAllModes : 0;  // [A62]
constexpr ModeMask kIfMinusPlus = open::kBindMinusPlus ? kAllModes : 0;      // [A62]
using C = Control;
using T = Trig;
using D = Mod;

// clang-format off
constexpr Binding kTable[] = {
    // ---- global assignments (08 §4) ----
    {C::Play, C::Play, T::Press, D::None, kAllModes, Act::Play, true, "play / continue"},
    {C::Play, C::Play, T::Press, D::Shift, kAllModes, Act::PlayFromTop, true, "play from top"},
    {C::Stop, C::Stop, T::Press, D::None, kAllModes, Act::Stop, true, "stop; again while stopped: panic"},
    {C::Stop, C::Stop, T::Press, D::Shift, kAllModes, Act::StopReset, true, "stop, notes off, to top"},
    {C::Rec, C::Rec, T::Press, D::None, kAllModes, Act::Record, true, "REC: overdub by default; press again to stop"},
    {C::Rec, C::Rec, T::Press, D::Shift, kAllModes, Act::CountIn, true, "record settings: quantize, count-in, overdub, record to, length"},
    {C::Rec, C::Rec, T::Press, D::Delete, kAllModes, Act::ClearMoves, true, "clear recorded moves: track locks, or MASTER / PERFORM lanes"},
    {C::Rec, C::Rec, T::Press, D::Copy, kAllModes, Act::Capture, true, "CAPTURE: the notes just played (REC off) into the pattern"},
    {C::Rec, C::Rec, T::Press, D::Select, kAllModes, Act::Quantize, true, "QUANTIZE the selected track onto the step lines (UNDO restores)"},
    {C::Rec, C::Rec, T::Press, D::Edit, kAllModes, Act::Humanize, true, "HUMANIZE the selected track: timing and velocity a little loose"},
    {C::TapTempo, C::TapTempo, T::Press, D::None, kAllModes, Act::Tap, true, "tap; hold + jog/Q-Link 1 = tempo"},
    {C::TapTempo, C::TapTempo, T::Press, D::Shift, kAllModes, Act::ClickSettings, true, "tempo page: click, level, sound, count-in, tempo"},
    {C::ScreenStep, C::ScreenStep, T::Press, D::None, kAllModes, Act::ScreenStep, true, "screen step: tap = trig, hold = target"},
    {C::Undo, C::Undo, T::Press, D::None, kAllModes, Act::Undo, true, "undo"},
    {C::Undo, C::Undo, T::Press, D::Shift, kAllModes, Act::Redo, true, "redo"},
    {C::StopAll, C::StopAll, T::Press, D::None, kAllModes, Act::StopAll, true, "stop every track at the launch line"},
    {C::StopAll, C::StopAll, T::Press, D::Shift, kAllModes, Act::Panic, true, "panic, playing on: notes off, tails cleared"},
    {C::Shift, C::Shift, T::Press, D::None, kAllModes, Act::ModShift, true, "shift"},
    {C::Delete, C::Delete, T::Press, D::None, kAllModes, Act::ModDelete, true, "hold + target: clear"},
    {C::Copy, C::Copy, T::Press, D::None, kAllModes, Act::ModCopy, true, "hold + source + dests: copy"},
    {C::Select, C::Select, T::Press, D::None, kAllModes, Act::ModSelect, true, "hold + target: select silently"},
    {C::Edit, C::Edit, T::Press, D::None, kAllModes, Act::Edit, true, "tap: editor on screen; hold + target: its settings"},
    {C::Knobs, C::Knobs, T::Press, D::None, kAllModes, Act::KnobsNext, true, "next Q-Link bank (PERFORM: back); hold + touch n: bank n, 8: PERFORM"},
    {C::Knobs, C::Knobs, T::Press, D::Shift, kAllModes, Act::MacroLearn, true, "custom XY: learn X, Y, done; otherwise macro learn (4 knobs)"},
    {C::Knobs, C::Knobs, T::Press, D::Copy, kAllModes, Act::MacroAuto, true,
     "AUTO MACROS: fill empty macros from the tracks' roles"},
    {C::Menu, C::Menu, T::Press, D::None, kAllModes, Act::ModeMenu, true, "menu: projects (jog, push = load)"},
    {C::Menu, C::Menu, T::Press, D::Shift, kAllModes, Act::SetListNext, true, "next song in the set list at the line; again: cancel"},
    {C::Load, C::Load, T::Press, D::None, kAllModes, Act::ModeMenu, true, "project list"},
    {C::Save, C::Save, T::Press, D::None, kAllModes, Act::ProjectSave, true, "save project"},
    {C::Save, C::Save, T::Press, D::Shift, kAllModes, Act::ProjectSaveAs, true, "save as PROJECT nn"},
    {C::Master, C::Master, T::Press, D::None, kAllModes, Act::ModeMaster, true, "master page; tap again: the returns and effect banks, again: back"},
    {C::Master, C::Master, T::Press, D::Shift, kAllModes, Act::ResampleSettings, true,
     "resample settings: source, length, start"},
    // RESET PERFORM (LV30, live review LP10 / LD5): two hands, away from the transport (G5: DELETE +
    // target = clear). The overlays only: FX, kills, loop, ENERGY, TRANSPOSE, macros, repeats, XY.
    {C::Master, C::Master, T::Press, D::Delete, kAllModes, Act::PerformReset, true,
     "reset perform at the launch line (SHIFT: now; again: cancel)"},
    {C::Mixer, C::Mixer, T::Press, D::None, kAllModes, Act::ModeMixer, true, "mixer; tap again: back to the track levels"},
    {C::Mixer, C::Mixer, T::Press, D::Shift, kAllModes, Act::ModSettings, false, "MOD page: two LFOs on the Q-Links (latched)"},
    {C::Mute, C::ClipStop, T::Press, D::None, kAllModes, Act::AssignButton, true, "assign row function"},
    {C::Mute, C::Solo, T::Press, D::Delete, kAllModes, Act::ClearMutes, true, "clear every mute / solo at the line"},
    {C::Solo, C::Solo, T::Press, D::Shift, kAllModes, Act::SoloCueMode, true, "SOLO sets the cue (outputs 3/4), not the solo; again: back"},
    {kT1, kT8, T::Press, D::None, kAllModes, Act::TrackSelect, true, "select track; hold + Q-Link"},
    {kLq1, kLq8, T::Press, D::Shift, kAllModes, Act::LaunchQuantize, true, "launch quantize: none 8 4 2 1 bars 1/4 1/8 1/16"},
    {kT1, kT8, T::Press, D::HoldScene, kAllModes, Act::TrackSide, false, "hold ASSIGN A / B: the track on that crossfader side (again: off)"},
    {kT1, kT8, T::Press, D::Edit, kAllModes, Act::TrackSettings, true, "that track's settings"},
    {kT1, kT8, T::Press, D::Select, kAllModes, Act::TrackSelect, true, "select track"},
    {kT1, kT8, T::Press, D::Delete, kAllModes, Act::TrackClear, true, "clear track"},
    {kT1, kT8, T::Press, D::Copy, kAllModes, Act::TrackCopy, true, "copy track"},
    {kA1, kA8, T::Press, D::None, kAllModes, Act::TrackAssign, true, "mute / solo / arm / clip stop"},
    {C::Up, C::Right, T::Press, D::None, kAllModes, Act::Arrow, true, "track bank, step window; keys: octave; CLIP: pattern bank; NAVIGATE: chain page, pattern bank; XYFX: layout"},
    {C::Up, C::Right, T::Press, D::Shift, kAllModes, Act::ArrowJump, true, "first / last bank, window or page; add bank; keys: root"},
    {C::Jog, C::Jog, T::Turn, D::None, kAllModes, Act::JogTurn, true, "select track; after a touch on the screen: that value"},
    {C::Jog, C::Jog, T::Turn, D::HoldTap, kAllModes, Act::TempoJog, true, "tempo"},
    {C::Jog, C::Jog, T::Turn, D::HoldStep, kAllModes, Act::MicroJog, true, "micro-timing of the held steps"},
    {C::Jog, C::Jog, T::Turn, D::HoldPattern, kClip | kNav, Act::PatternColour, false, "colour of the held pattern"},
    // SQ10: a kit per pattern bank. Hold a pattern pad + Q-Link 1: the kit its bank (A..P) plays;
    // past the last kit in use a fresh one, a copy of the bank's.
    {kQ1, kQ1, T::Turn, D::HoldPattern, kClip | kNav, Act::KitTurn, false, "kit of the held pattern's bank"},
    // LV37: follow actions. Hold a pattern pad + Q-Link 2 / 3: what the selected track's clip in that
    // pattern does after N bars (OFF, NEXT, PREV, RANDOM, FIRST, STOP) and after how many (1-32).
    {kQ2, kQ3, T::Turn, D::HoldPattern, kClip | kNav, Act::FollowTurn, false, "follow action / bars of the held pattern's clip on the selected track"},
    // SQ7: song sections. Hold a chain slot (NAVIGATE rows 1-4) + Q-Links: REPEAT, SCN A, SCN B,
    // MORPH, ENERGY, TEMPO, TRANSP, MUTES (fully left: KEEP); EDIT + a slot: the state now.
    {kQ1, kQ8, T::Turn, D::HoldSlot, kNav, Act::SectionTurn, false, "section of the held chain slot"},
    {C::Arp, C::Arp, T::Press, D::None, kAllModes, Act::Arp, true, "arp on/off; hold = arp page"},
    {C::Arp, C::Arp, T::Press, D::Shift, kAllModes, Act::ArpSettings, true, "arp settings (latched)"},
    {C::JogPush, C::JogPush, T::Press, D::HoldTap, kAllModes, Act::TempoRamp, false, "tempo ramp: run to the target over the bars (again: stop)"},
    {C::JogPush, C::JogPush, T::Press, D::None, kAllModes, Act::JogPush, true, "confirm; ends the value the jog edits"},
    // SAMPLE EDIT (SM25, 32 §4): SHIFT + EDIT opens its page on the Q-Links (Q1 EDIT, Q2 AMOUNT, Q3
    // CHOP BY); with it open the jog push runs the operation on the selected track's sample.
    {C::Edit, C::Edit, T::Press, D::Shift, kAllModes, Act::SampleEditSettings, false,
     "sample edit page: trim, normalise, reverse, fades, chop, BPM"},
    {C::JogPush, C::JogPush, T::Press, D::SampleEditPage, kAllModes, Act::SampleEditApply, false,
     "sample edit: apply to the selected track's sample (UNDO takes it back)"},
    {C::Crossfader, C::Crossfader, T::Position, D::None, kAllModes, Act::Crossfade, true, "scene A <-> B"},
    // presets (13 §5): - / + step through the selected track's presets in every mode; SHIFT + LOAD
    // opens the browser, where the jog auditions, push or LOAD keeps and a mode button cancels.
    {C::Minus, C::Plus, T::Press, D::None, kIfMinusPlus, Act::PresetStep, true, "previous / next preset [A62]"},
    {C::Minus, C::Plus, T::Press, D::Shift, kIfMinusPlus, Act::PresetStep, true, "previous / next preset category [A62]"},
    {C::Load, C::Load, T::Press, D::Shift, kAllModes, Act::PresetBrowse, true, "preset browser: jog plays, push keeps"},
    {C::Jog, C::Jog, T::Turn, D::Browse, kAllModes, Act::PresetJog, true, "browse presets (SHIFT: categories); playing: cursor only; SAMPLES: files, the file heard"},
    {C::JogPush, C::JogPush, T::Press, D::Browse, kAllModes, Act::PresetKeep, true, "load the cursor's preset; again: keep; SAMPLES: open the folder, assign the file (SHIFT: a folder as zones)"},
    {C::Left, C::Left, T::Press, D::Browse, kAllModes, Act::BrowseBack, true, "sample machine: the folder above; at the top: the presets"},
    {C::Right, C::Right, T::Press, D::Browse, kAllModes, Act::BrowseIn, true, "sample machine: the samples; on a folder: open it"},
    {C::Load, C::Load, T::Press, D::Browse, kAllModes, Act::PresetKeep, true, "load the cursor's preset and keep"},
    {C::Save, C::Save, T::Press, D::Browse, kAllModes, Act::PresetSave, true, "save the sound as a user preset"},
    {C::Navigate, C::Navigate, T::Press, D::Browse, kAllModes, Act::PresetCancel, true, "cancel: the sound as it was"},
    {C::Menu, C::StepSeq, T::Press, D::Browse, kAllModes, Act::PresetCancel, true, "cancel: the sound as it was"},
    // The machine browser (14 §7 MR6): the pads are its category and machine levels while it is open.
    {P(0), P(63), T::Press, D::Browse, kAllModes, Act::BrowsePad, false,
     "row 1: FAV, RECENT, categories; rows 2-8: machines (tap picks, SHIFT + tap stars)"},
    {C::LaunchMode, C::LaunchMode, T::Press, D::Browse, kIfLaunchIsClip, Act::PresetCancel, true, "cancel: the sound as it was"},

    // ---- mode buttons (G2 tap = latch, G3 hold = peek) ----
    {C::StepSeq, C::StepSeq, T::Press, D::None, kAllModes, Act::ModeStepSeq, false, "step sequencer (home)"},
    {C::Matrix, C::Matrix, T::Press, D::None, kAllModes, Act::ModeMatrix, false, "8 tracks x 8 steps"},
    {C::Note, C::Note, T::Press, D::None, kAllModes, Act::ModeNote, false, "keys or drums; hold: note settings on the Q-Links"},
    {C::Clip, C::Clip, T::Press, D::None, kAllModes, Act::ModeClip, false, "patterns"},
    {C::LaunchMode, C::LaunchMode, T::Press, D::None, kIfLaunchIsClip, Act::ModeClip, false, "LAUNCH: patterns (as CLIP) [A62]"},
    {C::Navigate, C::Navigate, T::Press, D::None, kAllModes, Act::ModeNavigate, false, "chain; hold + pattern = append"},
    {C::Navigate, C::Navigate, T::Press, D::Shift, kAllModes, Act::ModeXyFx, false, "XYFX: hold = momentary, tap = latch [A61]"},
    // SHIFT + a mode button: that mode's settings (08 §4)
    {C::StepSeq, C::StepSeq, T::Press, D::Shift, kAllModes, Act::StepSettings, false, "step settings: velocity, track BARS, SPEED, PLAY mode"},
    {C::Note, C::Note, T::Press, D::Shift, kAllModes, Act::NoteSettings, false, "note settings (latched)"},
    {C::Clip, C::Clip, T::Press, D::Shift, kAllModes, Act::TrackSettings, false, "selected track's settings"},

    // ---- launch column (03 §3) ----
    {launch(0), launch(1), T::Press, D::None, kStep | kMatrix, Act::StepPage, false, "step page 1-32 / 33-64; hold + step = length"},
    {launch(2), launch(2), T::Press, D::None, kAllModes, Act::Fill, false, "fill (momentary)"},
    {launch(2), launch(2), T::Press, D::Shift, kAllModes, Act::FillLatch, false, "fill (latch)"},
    {launch(3), launch(4), T::Press, D::None, kAllModes, Act::Scene, false, "scene A / B at the launch line (SHIFT: now); hold + Q-Link"},
    {launch(3), launch(4), T::Press, D::Edit, kAllModes, Act::SceneCapture, false, "capture the sound into A / B"},
    {launch(3), launch(4), T::Press, D::Delete, kAllModes, Act::SceneClear, false, "clear scene A / B"},
    {C::Delete, C::Delete, T::Press, D::HoldScene, kAllModes, Act::SceneClear, false, "clear the held scene"},
    {P(0), P(7), T::Press, D::HoldScene, kAllModes, Act::ScenePick, false, "the held side plays stored scene 1-8 (SHIFT: now)"},
    {launch(5), launch(7), T::Press, D::None, kAllModes, Act::Repeat, false, "beat repeat 1/8 1/16 1/32; hold + LEFT / RIGHT: rate"},
    {launch(5), launch(7), T::Press, D::Shift, kAllModes, Act::RepeatPitch, false, "beat repeat, pitched down an octave"},
    {C::Left, C::Right, T::Press, D::HoldRepeat, kAllModes, Act::RepeatWalk, false, "the held repeat: slower / faster (1/4 .. 1/32T)"},
    {launch(0), launch(0), T::Press, D::None, kNote, Act::NoteRepeat, false, "note repeat: tap latches, hold = while held"},
    {launch(1), launch(1), T::Press, D::None, kNote, Act::RollRate, false, "note repeat rate faster"},
    {launch(1), launch(1), T::Press, D::Shift, kNote, Act::RollRate, false, "note repeat rate slower"},
    {launch(open::kChainToggleLaunch), launch(open::kChainToggleLaunch), T::Press, D::None, kNav, Act::ChainToggle, false,
     "chain playback on/off"},
    {launch(open::kChainToggleLaunch), launch(open::kChainToggleLaunch), T::Press, D::Shift, kNav, Act::ChainEnd, false,
     "chain end: LOOP / LAST (the last pattern goes on) / STOP"},
    // CLIP steers the song (workflow review WM3-WM5): with the chain on, LAUNCH 1 holds the playing
    // section, LAUNCH 2 moves to the next at the launch line; DELETE + LAUNCH 1 gives the song back
    // what the hand holds (G5: DELETE + target = clear); SHIFT + LAUNCH 1 records the chain by playing.
    {launch(0), launch(0), T::Press, D::None, kClip, Act::SongHold, false, "HOLD the section playing; again: the song goes on"},
    {launch(0), launch(0), T::Press, D::Shift, kClip, Act::ArrRec, false, "ARR REC: the chain written by playing; again or STOP: done"},
    {launch(0), launch(0), T::Press, D::Delete, kClip, Act::SongBack, false, "BACK TO SONG at the line: mutes, scenes, morph, energy back"},
    // Song automation (SQ14, docs/concept/27-song-automation.md): EDIT = write, as EDIT + slot captures a section.
    {launch(0), launch(0), T::Press, D::Edit, kClip, Act::AutoRec, false, "AUTO REC: MASTER / macro moves go into the song; again: off"},
    {launch(1), launch(1), T::Press, D::Delete, kClip, Act::AutoClear, false, "clear every song automation line (UNDO restores)"},
    {launch(1), launch(1), T::Press, D::None, kClip, Act::SongNext, false, "NEXT section at the line (SHIFT: now; again: cancel)"},
    // ASSIGN A / B as the scene buttons [A62] (open_map.hpp kAssignAreScenes)
    {C::AssignA, C::AssignB, T::Press, D::None, kIfAssignScenes, Act::Scene, false, "scene A / B at the launch line (SHIFT: now); hold + Q-Link [A62]"},
    {C::AssignA, C::AssignB, T::Press, D::Edit, kIfAssignScenes, Act::SceneCapture, false, "capture the sound into A / B"},
    {C::AssignA, C::AssignB, T::Press, D::Delete, kIfAssignScenes, Act::SceneClear, false, "clear scene A / B"},
    // The Force: SHIFT + ASSIGN clears that crossfader side [V:S14 p.9, p.16]. KERN: SHIFT + ASSIGN
    // recalls the scene at once, as SHIFT + LAUNCH 4 / 5 (the owner, 2026-12-13): one SHIFT gesture on
    // the same two scene buttons, never a wipe. Clearing stays DELETE + ASSIGN.

    // ---- STEP SEQ pads ----
    {P(0), P(31), T::Press, D::None, kStep, Act::StepPad, false, "trig on/off; hold = target"},
    {P(0), P(31), T::Press, D::Delete, kStep, Act::StepClear, false, "clear step"},
    {P(0), P(31), T::Press, D::Copy, kStep, Act::StepCopy, false, "copy step"},
    {P(0), P(31), T::Press, D::Select, kStep, Act::StepSelect, false, "hold step without toggling"},
    {P(0), P(31), T::Press, D::HoldLength, kStep, Act::SetLength, false, "track length"},
    {P(32), P(63), T::Press, D::None, kStep, Act::KeyPad, false, "keys (scale)"},
    {P(32), P(63), T::Press, D::HoldStep, kStep, Act::StepNote, false, "note of the held steps"},
    {P(32), P(63), T::Press, D::Delete, kStep, Act::RecErase, false, "recording: erase this note as it passes"},
    // ---- MATRIX ----
    {P(0), P(63), T::Press, D::None, kMatrix, Act::MatrixPad, false, "trig on/off; hold = target"},
    {P(0), P(63), T::Press, D::Delete, kMatrix, Act::MatrixClear, false, "clear step"},
    {P(0), P(63), T::Press, D::Copy, kMatrix, Act::MatrixCopy, false, "copy step (any track)"},
    {P(0), P(63), T::Press, D::Select, kMatrix, Act::MatrixPad, false, "hold step without toggling"},
    {P(0), P(63), T::Press, D::HoldLength, kMatrix, Act::MatrixPad, false, "that track's length"},
    // ---- NOTE ----
    {P(0), P(63), T::Press, D::None, kNote, Act::KeyPad, false, "keys (scale, fourths)"},
    {P(0), P(63), T::Press, D::HoldStep, kNote, Act::StepNote, false, "note of the steps held on screen"},
    {P(0), P(63), T::Press, D::Delete, kNote, Act::RecErase, false, "recording: erase this note as it passes"},
    // NOTE's drum layout (LV31): Q-Link 8 LAYOUT of the note settings (SHIFT + NOTE, or NOTE held)
    // switches KEYS / DRUMS. A column a track of the bank, rows = velocity (views.hpp kDrumVelocity).
    {P(0), P(63), T::Press, D::DrumLayout, kNote, Act::DrumPad, false, "drums: a column a track, rows = velocity 16 .. 127"},
    // ---- CLIP: the live layout (LV28, live review LP6 / LD3) ----
    // Columns 1-2: 16 patterns, a letter a column (UP / DOWN: the bank of 16, A-B .. O-P, the same
    // bank as NAVIGATE's). Columns 3-8: MASTER's performance pads with MASTER's gestures: row 1
    // columns 3-5 kill LOW / MID / HIGH, row 1 column 6 THROW (WM16), row 2 columns 3-6 loop 1 / 2 / 4 / 8 bars, columns 7-8
    // rows 1-7 the 14 effects in MASTER's order (column 7 the first seven); row 3 columns 3-4 MUTATE
    // and GEN. MASTER plays the same pads in the same places (kLive, WM10). JAM REC stays on MASTER.
    // step_map.hpp clip_master_pad() is the map.
    {P(0), P(63), T::Press, D::None, kClip, Act::PatternQueue, false, "queue pattern at the bar (16 a bank: UP / DOWN)", 0x03},
    // LV37: a track's select button held + a pattern pad: that track alone plays the pattern's clip (its
    // steps from the first), the other tracks play on; SHIFT: now. An empty clip is silence. A pattern
    // launch brings every track back to its row.
    {P(0), P(63), T::Press, D::HoldTrack, kClip, Act::ClipLaunch, false, "launch the pattern's clip on the held track at the bar (SHIFT: now)", 0x03},
    {P(0), P(63), T::Press, D::Shift, kClip, Act::PatternNow, false, "switch pattern now", 0x03},
    {P(0), P(63), T::Press, D::Delete, kClip, Act::PatternClear, false, "clear pattern (a track's select held: that track's clip)", 0x03},
    {P(0), P(63), T::Press, D::Copy, kClip, Act::PatternCopy, false, "copy pattern (a track's select held: that track's clip)", 0x03},
    {P(0), P(63), T::Press, D::Select, kClip, Act::PatternHold, false, "hold pattern (jog = colour)", 0x03},
    {P(2), P(4), T::Press, D::None, kLive, Act::KillPad, false, "kill LOW / MID / HIGH while held"},
    {P(2), P(4), T::Press, D::Shift, kLive, Act::KillLatch, false, "latch the kill (again: off)"},
    {P(10), P(13), T::Press, D::None, kLive, Act::LoopPad, false, "loop 1/2/4/8 bars from the bar; again: leave"},
    {P(5), P(5), T::Press, D::None, kLive, Act::Throw, false, "THROW: the selected track into the delay while held"},
    {P(18), P(18), T::Press, D::None, kLive, Act::Mutate, false, "MUTATE the selected track: again = another; push keeps, UNDO reverts"},
    {P(18), P(18), T::Press, D::Shift, kLive, Act::MutateAll, false, "MUTATE every track heard"},
    {P(18), P(19), T::Press, D::Delete, kLive, Act::VaryRevert, false, "revert MUTATE / GEN"},
    {P(19), P(19), T::Press, D::None, kLive, Act::Gen, false, "GEN the selected track in the NOTE key: again = another; push keeps"},
    {P(19), P(19), T::Press, D::Shift, kLive, Act::GenAll, false, "GEN every track heard"},
    // The sequencer extras (41 §9): row 3 columns 5 / 6 and row 5 column 3 of CLIP and MASTER
    {P(20), P(20), T::Press, D::None, kLive, Act::LockPad, false, "LOCK: stash the sound in scene 8; again: swap it back"},
    {P(20), P(20), T::Press, D::Delete, kLive, Act::LockClear, false, "empty LOCK's stash"},
    {P(21), P(21), T::Press, D::None, kLive, Act::LiveRndPad, false, "LIVE RND the selected track (held + Q1: N steps)"},
    {P(21), P(21), T::Press, D::Shift, kLive, Act::LiveRndPad, false, "LIVE RND every track"},
    {P(34), P(34), T::Press, D::None, kLive, Act::EuclidPad, false, "EUCLID on the selected track; held + Q1-Q3: hits, rotate, steps"},
    {P(34), P(34), T::Press, D::Shift, kLive, Act::EuclidPad, false, "EUCLID: add the hits to the trigs there"},
    {P(6), P(55), T::Press, D::None, kLive, Act::PerfPad, false, "effect while held (glides in)", 0xC0},
    {P(6), P(55), T::Press, D::Shift, kLive, Act::PerfLatch, false, "latch the effect (again: off)", 0xC0},
    // ---- NAVIGATE (chain) ----
    {P(0), P(63), T::Press, D::None, kNav, Act::NavPad, false, "slot: jump at the end (hold: put patterns there); pattern: queue / append"},
    {P(0), P(63), T::Press, D::Shift, kNav, Act::NavNow, false, "jump to the slot now"},
    {P(0), P(63), T::Press, D::Delete, kNav, Act::NavDelete, false, "remove the slot; chain pad: clear"},
    {P(32), P(47), T::Press, D::Copy, kNav, Act::NavPad, false, "pattern: append to the chain; a slot held: insert before it"},
    // The chain edited on the pads: hold a slot (empty or filled), tap a pattern. Filled: the slot
    // plays that pattern now (its section stays); empty: the pattern goes onto the chain's end, and
    // the next tap after it. COPY (above) with a filled slot held: insert before it.
    {P(32), P(47), T::Press, D::HoldSlot, kNav, Act::NavPad, false, "pattern: into the slot (COPY: before it)"},
    {P(0), P(31), T::Press, D::Edit, kNav, Act::SectionCapture, false, "slot's section: the state now"},
    // ---- XYFX, MASTER ----
    {P(0), P(63), T::Press, D::None, kXy, Act::XyPad, false, "XY: hold = momentary, tap = latch"},
    // MASTER (WM10, the workflow review 2026-12-13): the same live shape as CLIP's columns 3-8 (the
    // kLive rows above, step_map.hpp clip_master_pad), so a hand trained in one mode plays the other;
    // row 1 column 1 JAM REC. XY is on XYFX (SHIFT + NAVIGATE) only.
    {P(0), P(0), T::Press, D::None, kMaster, Act::JamRec, false, "JAM REC: record the set to the card"},
    {P(0), P(0), T::Press, D::Shift, kMaster, Act::JamStop, false, "stop JAM REC"},
    // RESAMPLE (22 §3): its page (SHIFT + MASTER) open, MUTATE's and GEN's pads arm and drop the take
    {P(18), P(18), T::Press, D::ResamplePage, kMaster, Act::Resample, false, "RESAMPLE into the selected track; again: stop"},
    {P(19), P(19), T::Press, D::ResamplePage, kMaster, Act::ResampleDrop, false, "drop the take"},
    // The visualizer (UI24, docs/concept/26): row 8 column 1. While it is up every pad only leaves it
    // and the jog steps through the kinds; a mode button leaves it too (StepMap::mode_press).
    {P(56), P(56), T::Press, D::None, kMaster, Act::Viz, false, "VISUALIZER: the master out on the pads, the screen and the eight OLEDs"},
    // The input looper (SM19, docs/concept/31-input-looper.md): row 4, columns 3-5
    {P(26), P(26), T::Press, D::None, kMaster, Act::InLoop, false, "INPUT LOOPER: record, play, overdub a layer; again: next step"},
    {P(26), P(26), T::Press, D::Delete, kMaster, Act::InLoopClear, false, "INPUT LOOPER: clear the loop"},
    {P(26), P(26), T::Press, D::Shift, kMaster, Act::InLoopExport, false, "INPUT LOOPER: one cycle into a sample on the selected track"},
    {P(27), P(27), T::Press, D::None, kMaster, Act::InLoopUndo, false, "INPUT LOOPER: undo the last layer"},
    {P(27), P(27), T::Press, D::Shift, kMaster, Act::InLoopRedo, false, "INPUT LOOPER: redo the layer"},
    {P(28), P(28), T::Press, D::None, kMaster, Act::InLoopMute, false, "INPUT LOOPER: mute the loop (it runs on in time); again: heard"},
    {P(0), P(63), T::Press, D::Viz, kAllModes, Act::VizLeave, false, "leave the visualizer (the press plays nothing)"},
    // GEN SONG (PS3, docs/concept/50-gen-song.md): row 8 column 2 of MASTER opens the panel, a mode
    // button leaves it. Its handlers read SHIFT, SELECT and DELETE themselves.
    {P(57), P(57), T::Press, D::None, kMaster, Act::GenPanel, false, "GEN: a generated song on the pads and the Q-Links"},
    {P(0), P(63), T::Press, D::Gen, kAllModes, Act::GenPad, false, "GEN: part in section; row 8: tap again, SHIFT lock, SELECT track"},
    {launch(0), launch(7), T::Press, D::Gen, kAllModes, Act::GenLaunch, false, "GEN: LAUNCH 1-7 queue the section, 8 generate"},
    {C::Knobs, C::Knobs, T::Press, D::Gen, kAllModes, Act::GenBank, false, "GEN: Q-Links SHAPE or HARMONY"},
    {C::Jog, C::Jog, T::Turn, D::Viz, kAllModes, Act::VizKind, false, "visualizer: the next kind"},
    // ---- MIXER ----
    {P(0), P(63), T::Press, D::None, kMixer, Act::LevelPad, false, "track level"},
    // MUTE STATES (SQ9, 41 §6): row 1 pads 1-8 are the eight stored mute / solo sets
    {P(0), P(7), T::Press, D::Shift, kMixer, Act::MuteStatePad, false, "recall mute state 1-8 at the launch line"},
    {P(0), P(7), T::Press, D::Edit, kMixer, Act::MuteStateStore, false, "store the mutes and solos in state 1-8"},
    {P(0), P(7), T::Press, D::Delete, kMixer, Act::MuteStateClear, false, "clear mute state 1-8"},
    // ---- MENU ----
    {P(0), P(63), T::Press, D::None, kMenu, Act::MenuPad, false, "row 1 pages (3 SETTINGS, 5 SET LIST), 6 demo, 7 recover, 8 new (held: templates on row 2); rows 2-7 projects or set entries (twice = load / go); SETTINGS: row 2 sections, PADS: rows 3-8 test pads; row 8 FIND (twice = go)"},
    {P(8), P(55), T::Press, D::Edit, kMenu, Act::ProjectEarlier, false, "PROJECTS: earlier saves; jog selects, push opens unsaved"},
    {P(0), P(63), T::Press, D::Copy, kMenu, Act::SetListAdd, false, "PROJECT page: add the project to the set list"},
    {P(0), P(63), T::Press, D::Delete, kMenu, Act::SetListRemove, false, "SET LIST page: remove the entry"},

    // ---- Q-Links (G1, G9, G10) ----
    {kQ1, kQ8, T::Turn, D::None, kAllModes, Act::QlinkTurn, false, "page parameter; SHIFT = fine"},
    {kQ1, kQ8, T::Turn, D::HoldStep, kAllModes, Act::LockTurn, false, "parameter lock on held steps"},
    {kQ1, kQ8, T::Turn, D::HoldTrack, kAllModes, Act::TrackTurn, false, "held track's parameter"},
    {kQ1, kQ8, T::Turn, D::HoldScene, kAllModes, Act::SceneTurn, false, "edit the held scene"},
    {kQ1, kQ8, T::Turn, D::HoldNote, kAllModes, Act::NoteSetTurn, false, "scale, root, octave, velocity, pressure, speed, play, layout"},
    {kQ1, kQ8, T::Turn, D::HoldTap, kAllModes, Act::TempoTurn, false, "tempo"},
    {kQ1, kQ8, T::Turn, D::HoldArp, kAllModes, Act::ArpTurn, false, "arp mode, rate, octaves, gate, latch"},
    {kQ1, kQ8, T::Turn, D::HoldVary, kMaster | kClip, Act::VaryTurn, false, "MUTATE AMOUNT, EVOLVE, KIND / GEN DENSITY"},
    {kQ1, kQ2, T::Turn, D::HoldPerf, kMaster | kClip, Act::PerfShapeTurn, false, "DEPTH, TIME of the held effect"},
    {kQ1, kQ8, T::Touch, D::None, kAllModes, Act::QlinkTouch, false, "show parameter"},
    {kQ1, kQ8, T::Touch, D::Shift, kAllModes, Act::QlinkReset, false, "reset to the saved value on release, unturned (step: lock)"},
    {kQ1, kQ8, T::Touch, D::HoldKnobs, kAllModes, Act::KnobsPick, false, "Q-Link bank n"},
    {kQ1, kQ8, T::Touch, D::Delete, kAllModes, Act::MacroClear, false, "clear this knob's recorded moves (PERFORM: then macro n)"},
    // ---- effect slots (25 §5, FX4): Q1 held on INSERT 1 / 2 (SOUND) or RETURN A-D, MASTER FX (MASTER) ----
    {P(0), P(63), T::Press, D::FxPick, kAllModes, Act::FxPick, false, "Q1 held on an FX bank: pick the type; row 8: 1 BYPASS, 2-7 PRESETS (white: yours; DELETE + pad: to Trash), 8 OFF"},
    {C::Save, C::Save, T::Press, D::FxPick, kAllModes, Act::FxSave, false, "Q1 held on an FX bank: save the effect as a user preset (\"<TYPE> n\")"},
    {C::Jog, C::Jog, T::Turn, D::FxPick, kAllModes, Act::FxStep, false, "Q1 held on an FX bank: step the type's presets"},
    {C::Minus, C::Plus, T::Press, D::FxPick, kIfMinusPlus, Act::FxStep, false, "Q1 held on an FX bank: previous / next preset of the type"},
};
// clang-format on

constexpr ActionInfo kActions[] = {
    {Act::None, "none", false},
    {Act::ModeStepSeq, "mode STEP SEQ", true}, {Act::ModeMatrix, "mode MATRIX", true},
    {Act::ModeNote, "mode NOTE", true}, {Act::ModeClip, "mode CLIP", true}, {Act::ModeXyFx, "mode XYFX", true},
    {Act::ModeMixer, "mode MIXER", true}, {Act::ModeMaster, "mode MASTER", true}, {Act::ModeMenu, "mode MENU", false},
    {Act::AssignButton, "assign function", true}, {Act::KnobsNext, "Q-Link bank next", true},
    {Act::KnobsPrev, "Q-Link bank previous", false}, {Act::Edit, "editor", false},
    {Act::ModShift, "SHIFT", true}, {Act::ModDelete, "DELETE", true}, {Act::ModCopy, "COPY", true},
    {Act::ModSelect, "SELECT", false},
    {Act::Play, "play", true}, {Act::PlayFromTop, "play from top", true}, {Act::Stop, "stop", true},
    {Act::StopReset, "stop and reset", true}, {Act::Record, "record", true}, {Act::Metronome, "metronome", false},
    {Act::Tap, "tap tempo", true}, {Act::TempoJog, "tempo (jog)", true}, {Act::TempoTurn, "tempo (Q-Link)", false},
    {Act::Panic, "panic, playing on", true}, {Act::Undo, "undo", true}, {Act::Redo, "redo", true},
    {Act::StepPad, "step", true}, {Act::StepClear, "clear step", true}, {Act::StepCopy, "copy step", false},
    {Act::StepSelect, "hold step silently", false}, {Act::SetLength, "track length", true},
    {Act::KeyPad, "key", true}, {Act::StepNote, "step note", false},
    {Act::MatrixPad, "matrix step", true}, {Act::MatrixClear, "matrix clear step", false},
    {Act::PatternQueue, "queue pattern", true}, {Act::PatternNow, "switch pattern now", true},
    {Act::PatternClear, "clear pattern", true}, {Act::PatternCopy, "copy pattern", false},
    {Act::ClipLaunch, "launch a clip on one track", true}, {Act::FollowTurn, "follow action of a clip", false},
    {Act::XyPad, "XY", true}, {Act::LevelPad, "level", true}, {Act::MenuPad, "save/load slot", false},
    {Act::ProjectEarlier, "Earlier saves", false},
    {Act::TrackSelect, "select track", true}, {Act::TrackClear, "clear track", true},
    {Act::TrackCopy, "copy track", false}, {Act::TrackAssign, "mute/solo/arm/stop track", true},
    {Act::StepPage, "step page", false}, {Act::Fill, "fill", true}, {Act::FillLatch, "fill latch", false},
    {Act::Scene, "scene", true}, {Act::Repeat, "beat repeat", true},
    {Act::Arrow, "arrows", true}, {Act::ArrowJump, "jump / add bank", true}, {Act::JogTurn, "jog", false},
    {Act::JogPush, "jog push", false}, {Act::Crossfade, "crossfader", true},
    {Act::QlinkTurn, "Q-Link", true}, {Act::QlinkTouch, "Q-Link touch", false},
    {Act::QlinkReset, "Q-Link reset to saved", false}, {Act::LockTurn, "parameter lock", true},
    {Act::TrackTurn, "track parameter", false}, {Act::SceneTurn, "scene edit", true},
    {Act::NoteSetTurn, "note settings", false},
    {Act::MuteQuantize, "mute quantize", false}, {Act::CountIn, "record settings", false},
    {Act::SceneCapture, "scene capture", true}, {Act::SceneClear, "scene clear", true},
    {Act::ClickSettings, "tempo and click settings", true}, {Act::ScreenStep, "screen step", false},
    {Act::ModeNavigate, "mode NAVIGATE (chain)", true}, {Act::ChainToggle, "chain on/off", true},
    {Act::NavPad, "chain slot / pattern", true}, {Act::NavNow, "chain jump now", true},
    {Act::NavDelete, "chain remove slot", true}, {Act::PatternHold, "hold pattern", false},
    {Act::PatternColour, "pattern colour", false}, {Act::MicroJog, "micro-timing (jog)", true},
    {Act::Arp, "arp", true}, {Act::ArpLatch, "arp latch", false}, {Act::ArpTurn, "arp settings", true},
    {Act::Overdub, "overdub", false}, {Act::RecErase, "erase note while recording", true},
    {Act::ProjectSave, "save project", true}, {Act::ProjectSaveAs, "save project as", true},
    {Act::StopAll, "stop all tracks", true}, {Act::LaunchQuantize, "launch quantize", true},
    {Act::TrackSettings, "track settings", true}, {Act::ArpSettings, "arp settings (latched)", true},
    {Act::NoteSettings, "note settings", false}, {Act::StepSettings, "step settings", false},
    {Act::KnobsPick, "Q-Link bank pick", false},
    {Act::MatrixCopy, "matrix copy step", false},
    {Act::ClearMutes, "clear all mutes / solos", true},
    {Act::KillPad, "kill EQ band", true}, {Act::KillLatch, "kill EQ latch", true},
    {Act::LoopPad, "master looper", true}, {Act::PerfPad, "performance effect", true},
    {Act::PerfLatch, "performance effect latch", true},
    {Act::MacroLearn, "macro learn", true}, {Act::MacroClear, "macro clear", true},
    {Act::MacroAuto, "auto macros", true},
    {Act::ScenePick, "scene pick", true},
    {Act::NoteRepeat, "note repeat", true}, {Act::RollRate, "note repeat rate", true},
    {Act::RepeatPitch, "beat repeat pitched down", true}, {Act::RepeatWalk, "beat repeat rate", true},
    {Act::PresetStep, "preset - / +", true}, {Act::PresetBrowse, "preset browser", true},
    {Act::PresetJog, "preset browse (jog)", true}, {Act::PresetKeep, "preset keep", true},
    {Act::BrowsePad, "machine browser pads", true},
    {Act::PresetCancel, "preset cancel", false}, {Act::PresetSave, "preset save", false},
    {Act::JamRec, "jam recording", true}, {Act::JamStop, "jam recording stop", true},
    {Act::PerformReset, "reset perform", true},
    {Act::DrumPad, "drum pad", true},
    {Act::ClearMoves, "clear recorded moves", true},
    {Act::SetListNext, "next song in the set list", true}, {Act::SetListAdd, "add to the set list", false},
    {Act::SetListRemove, "remove from the set list", false},
    {Act::Mutate, "MUTATE", true}, {Act::MutateAll, "MUTATE ALL", true}, {Act::Gen, "GEN", true},
    {Act::GenAll, "GEN ALL", true}, {Act::VaryRevert, "revert MUTATE / GEN", true},
    {Act::VaryTurn, "MUTATE / GEN settings", true},
    {Act::KitTurn, "kit of the held pattern's bank", true}, {Act::SectionTurn, "song section field", true},
    {Act::SectionCapture, "song section capture", true}, {Act::SlotHold, "chain slot held", false},
    {Act::Resample, "resample", true}, {Act::ResampleDrop, "resample drop", true},
    {Act::ResampleSettings, "resample settings", true},
    {Act::PerfShapeTurn, "performance effect depth / time", true},
    {Act::SongHold, "song HOLD", true}, {Act::SongNext, "song NEXT", true},
    {Act::SongBack, "BACK TO SONG", true}, {Act::ArrRec, "ARR REC", true},
    {Act::AutoRec, "AUTO REC", true}, {Act::AutoClear, "clear song automation", true},
    {Act::BrowseBack, "browser: back (folder up, presets)", true}, {Act::BrowseIn, "browser: in (samples, folder)", true},
    {Act::Capture, "capture what was played", true},
    {Act::Quantize, "quantize the track", true}, {Act::Humanize, "humanize the track", true},
    {Act::Throw, "send throw", true},
    {Act::FxPick, "effect type picker", true}, {Act::FxSave, "save the effect as a user preset", false},
    {Act::FxStep, "step the effect's presets", false},
    {Act::ChainEnd, "chain end", true},
    {Act::Viz, "visualizer", true}, {Act::VizKind, "visualizer kind", false},
    {Act::VizLeave, "leave the visualizer", false},
    {Act::InLoop, "input looper", true}, {Act::InLoopClear, "input looper clear", true},
    {Act::InLoopExport, "input looper export", true}, {Act::InLoopUndo, "input looper undo", true},
    {Act::InLoopRedo, "input looper redo", true}, {Act::InLoopMute, "input looper mute", true},
    {Act::LockPad, "LOCK", false}, {Act::LockClear, "empty LOCK", false}, {Act::LiveRndPad, "LIVE RND", false},
    {Act::EuclidPad, "EUCLID", false}, {Act::ModSettings, "MOD page", false}, {Act::MuteStatePad, "mute state recall", false},
    {Act::MuteStateStore, "mute state store", false}, {Act::MuteStateClear, "mute state clear", false},
    {Act::TempoRamp, "tempo ramp", false},
    {Act::SampleEditSettings, "sample edit page", false}, {Act::SampleEditApply, "sample edit apply", false},
    {Act::TrackSide, "track on crossfader side", true}, {Act::SoloCueMode, "solo sets the cue", true},
    {Act::GenPanel, "GEN panel", true}, {Act::GenPad, "GEN pad", false}, {Act::GenLaunch, "GEN launch", false},
    {Act::GenBank, "GEN Q-Link bank", false},
};
static_assert(sizeof kActions / sizeof kActions[0] == size_t(Act::kCount), "one ActionInfo per Act");

bool overlap(const Binding& a, const Binding& b) {
    if (!(a.trig == b.trig && a.mod == b.mod && (a.modes & b.modes) && uint16_t(a.first) <= uint16_t(b.last) &&
          uint16_t(b.first) <= uint16_t(a.last)))
        return false;
    const uint16_t lo = uint16_t(a.first) > uint16_t(b.first) ? uint16_t(a.first) : uint16_t(b.first);
    const uint16_t hi = uint16_t(a.last) < uint16_t(b.last) ? uint16_t(a.last) : uint16_t(b.last);
    for (uint16_t c = lo; c <= hi; ++c)   // column masks (pads): disjoint columns do not conflict
        if (covers(a, Control(c)) && covers(b, Control(c))) return true;
    return false;
}

}  // namespace

bool covers(const Binding& b, Control c) {
    const uint16_t ci = uint16_t(c);
    if (ci < uint16_t(b.first) || ci > uint16_t(b.last)) return false;
    if (b.cols == 0xFF || !is_pad(c)) return true;
    return (b.cols >> (index_in_group(c, Control::Pad0) % 8)) & 1u;
}

const Binding* bindings(int& count) {
    count = int(sizeof kTable / sizeof kTable[0]);
    return kTable;
}

const ActionInfo& action_info(Act a) {
    for (const auto& i : kActions)
        if (i.act == a) return i;
    return kActions[0];
}

namespace {
// A target DELETE or COPY can act on: pads, the launch column, both track rows, the assign
// functions, ASSIGN A / B, - / +. Mode buttons, transport, arrows, jog and Q-Links are not.
bool is_target(Control c) {
    const uint16_t ci = uint16_t(c);
    auto in = [ci](Control a, Control b) { return ci >= uint16_t(a) && ci <= uint16_t(b); };
    return is_pad(c) || in(launch(0), launch(7)) || in(track_sel(0), track_sel(7)) ||
           in(track_assign(0), track_assign(7)) || in(Control::Mute, Control::ClipStop) ||
           c == Control::AssignA || c == Control::AssignB || c == Control::Minus || c == Control::Plus;
}
}  // namespace

const Binding* lookup(Control c, Trig t, Mode m, const Mod* mods, int nmods) {
    const uint16_t ci = uint16_t(c);
    bool del_or_copy = false;
    for (int k = 0; k < nmods; ++k) {
        for (const auto& b : kTable)
            if (b.trig == t && b.mod == mods[k] && (b.modes & mode_bit(m)) && ci >= uint16_t(b.first) &&
                ci <= uint16_t(b.last) && covers(b, c))
                return &b;
        // DELETE or COPY held + a target with no DELETE / COPY binding: nothing (the owner,
        // 2026-12-13, review R3). It never falls through to the plain action: DELETE + an assign
        // row button no longer flips the mute, DELETE + an effect pad no longer fires it.
        if (mods[k] == Mod::Delete || mods[k] == Mod::Copy) del_or_copy = true;
        if (del_or_copy && t == Trig::Press && is_target(c)) return nullptr;
    }
    return nullptr;
}

int check_bindings(char* report, int cap) {
    int problems = 0, used = 0;
    auto say = [&](const char* fmt, auto... args) {
        ++problems;
        if (report && used < cap) {
            const int w = std::snprintf(report + used, size_t(cap - used), fmt, args...);
            if (w > 0) used += w;
        }
    };
    if (report && cap) report[0] = 0;
    const int n = int(sizeof kTable / sizeof kTable[0]);
    // Performance actions reachable from the Force.
    for (const auto& ai : kActions) {
        if (!ai.perf) continue;
        bool any = false, reachable = false;
        for (const auto& b : kTable) {
            if (b.act != ai.act) continue;
            any = true;
            for (uint16_t c = uint16_t(b.first); c <= uint16_t(b.last); ++c)
                if (covers(b, Control(c)) && force_reachable(Control(c))) reachable = true;
        }
        if (!any) say("perf action '%s' has no binding\n", ai.name);
        else if (!reachable) say("perf action '%s' has no binding the Force can send\n", ai.name);
    }
    // Conflicts, and globals shadowed.
    for (int i = 0; i < n; ++i)
        for (int j = i + 1; j < n; ++j) {
            const Binding &a = kTable[i], &b = kTable[j];
            if (!overlap(a, b)) continue;
            if (a.global || b.global)
                say("binding '%s' overrides global '%s'\n", (a.global ? b : a).label, (a.global ? a : b).label);
            else
                say("bindings '%s' and '%s' conflict\n", a.label, b.label);
        }
    return problems;
}

}  // namespace kern::step
