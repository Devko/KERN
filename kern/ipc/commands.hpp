// KERN: commands into kern-engine's audio thread, which owns the project model and playback in the
// MVP (09 §2). Producers: the surface thread's control map and kern-ui (through shared memory).
// Each producer has its own SPSC ring; the audio thread drains them at block start.
//
// Owner: engine agent. Other agents may APPEND new Cmd values in their own marked block at the end
// and must tell the engine agent; never renumber.
#pragma once
#include <cstdint>

namespace kern {

// Limits the whole MVP is sized for (09 §1). Pools are allocated once for kMaxTracks.
constexpr int kBankTracks = 8;          // tracks per bank: one track-button row
constexpr int kMaxTracks = 64;          // 8 banks
// SQ3 (2026-12-12): a track pattern holds kTrackSteps steps (two STEP SEQ pages of 32) and a project
// kPatternSlots patterns (8 banks of 16, named A1..P8). kMaxSteps and kPatterns are the older
// limits, kept as the window of the EngineView arrays that predate SQ3 (steps 1-32, patterns
// A1-B8; ipc/views.hpp has the full range at its end) and of the screen code written against them.
// New code sizes by kTrackSteps / kPatternSlots.
constexpr int kTrackSteps = 64;
constexpr int kPatternSlots = 128;
constexpr int kMaxSteps = 32;           // the view window (see above), not the model's limit
constexpr int kPatterns = 16;           // the view window: A1..B8 (2 letters x 8)
constexpr int kMaxLocks = 8;            // parameter locks per step
constexpr int kQlinkBanks = 4;
constexpr int kTrackParams = kQlinkBanks * 8;   // param id = bank * 8 + knob
constexpr int kScenes = 2;              // the crossfader's sides, A and B
constexpr int kSceneSlots = 8;          // stored scenes; Project.scene_ab says which sit at A and B
constexpr int kMacros = 8;              // the PERFORM bank's macros (core/macros.hpp)
constexpr int kMacroTargets = 4;        // parameters one macro drives

enum class Cmd : uint16_t {
    Nop = 0,
    // transport
    Play,               // continue
    PlayFromTop,
    Stop,               // a = 1: also all notes off and playhead to top
    SetTempo,           // f = bpm
    NudgeTempo,         // f = delta bpm
    Metronome,          // a = on
    // tracks
    AddBank,            // adds 8 tracks (up to kMaxTracks)
    SelectTrack,        // track
    SetMachine,         // track, a = machine id
    SetMute,            // track, a = on
    SetSolo,            // track, a = on
    SetTrackLength,     // track, a = steps 1..kTrackSteps
    ClearTrack,         // track (current pattern)
    CopyTrack,          // track -> a (dest track), current pattern
    // steps
    ToggleStep,         // track, step
    SetStep,            // track, step, a = on
    ClearStep,          // track, step (trig and locks)
    CopyStep,           // track, step -> a = dest step (same track)
    SetStepNote,        // track, step, a = midi note
    // parameters (id = bank * 8 + knob, value 0..1)
    NudgeParam,         // track, param, f = delta in normalized units (accel already applied)
    SetParam,           // track, param, f = value
    ResetParam,         // track, param: to the machine's default
    NudgeLock,          // track, step, param, f = delta: creates the lock from the track value
    ClearLock,          // track, step, param
    // patterns
    QueuePattern,       // a = pattern, switches at the end of the current pattern (bar)
    SwitchPattern,      // a = pattern, now
    ClearPattern,       // a = pattern
    CopyPattern,        // a = src, b = dst
    // live play
    NoteOn,             // track, a = note, b = velocity
    NoteOff,            // track, a = note
    RecordArm,          // a = on: live record trigs into the current pattern
    // perform
    Fill,               // a = on (momentary)
    BeatRepeat,         // a = 0 off, 8 / 16 / 32
    SceneEditParam,     // a = scene 0/1, track, param, f = delta: hold LAUNCH4/5 + Q-Link
    Crossfader,         // f = 0 (scene A) .. 1 (scene B); scenes morph track params. b = 1: from
                        // the physical fader, which picks up (11 §4 item 3, D3): after a snap it
                        // acts only once it reaches or crosses the morph; b = 0 (screen) sets it
    XyFx,               // a = on, f = x, b = y * 1000 (0..1000)
    MasterNudge,        // param = master param id (0..7), f = delta (b = 1: f is the value, SM20)
    // edit
    Undo,
    Redo,
    Save,               // a = slot 0..7
    Load,               // a = slot 0..7
    // --- appended by other agents below this line, each block marked with its owner ---
    // surface agent (STEP control map), 2026-12-12:
    ClipStop,           // track, a = on: silence the track until the next pattern starts (CLIP STOP row)
    NudgeLevel,         // track, f = delta in fader units 0..1 (MIXER Q-Links)
    SetLevel,           // track, f = fader 0..1 (MIXER pads)
    // workflow agent (live performance), 2026-12-12. Mixing and performance moves are not undoable
    // (like levels and mutes); SceneCapture and SceneClear are edits and are.
    NudgePan,           // track, f = delta; pan 0..1, 0.5 = centre (MIXER Q-Links, page PAN)
    SetPan,             // track, f = pan 0..1
    NudgeSend,          // track, a = send (0 A = delay, 1 B = reverb, 2 C = chorus: v45), f = delta
    SetSend,            // track, a = send, f = 0..1
    QueueMute,          // track, a = on, b = grid (0 now, 1 next beat, 2 next bar). a equal to the
                        // track's current state cancels a pending change. SetMute cancels it too.
    QueueSolo,          // track, a = on, b = grid: as QueueMute
    SetMuteQuantize,    // a = 0 off, 1 beat, 2 bar: the project's grid for assign-row mutes and solos
    Tap,                // tap tempo; the engine times it: mean of the last 4 intervals, reset after 2 s.
                        // a = 1: forget the series (TAP was held for a jog / Q-Link tempo move, so its
                        // press was no tap: the next press must not time against it)
    SetCountIn,         // a = bars (0 off, 1, 2): REC while stopped counts in, then plays and records
    SceneCapture,       // a = scene: store the heard sound of every track (machine and every
                        // sceneable parameter) in the scene; undoable
    SceneClear,         // a = scene: remove everything the scene stores; undoable
    // UI agent (live pass 2), 2026-12-12. Click settings are project settings, not undoable.
    SetClickLevel,      // f = level 0..1 (gain 2 f^2, like a fader: 0.7071 = the click's own level)
    NudgeClickLevel,    // f = delta
    SetClickSound,      // a = 0 high, 1 low
    SetPatternColour,   // a = pattern, b = palette index 0..15 (a pattern's identity on pads and screen)
    SetPatternName,     // a = pattern, b = the first 4 chars, f = the next 4 (bytes, 0-padded); 8 max
    // engine agent (performance depth), 2026-12-12: trig conditions, retrigs, micro-timing, ARP,
    // the chain. Step fields are edits (undoable); ARP and chain playback moves are not, chain
    // building (append / delete / clear) is.
    SetStepField,       // track, step, param = StepField, a = value (StepField ranges below)
    NudgeStepField,     // track, step, param = StepField, a = signed detents (one detent = one value;
                        // velocity, probability and gate move by `a` units)
    ArpToggle,          // track, a = on (0 / 1), a = 2 toggles
    SetArpField,        // track, param = ArpField, a = value
    NudgeArpField,      // track, param = ArpField, a = signed detents
    ChainAppend,        // a = pattern: append a slot (up to kChainLen)
    ChainDelete,        // a = slot: remove it, later slots move up
    ChainClear,         // the whole chain
    ChainSet,           // a = slot, b = pattern: overwrite a slot (a at or past the end: append);
                        // param 1: insert before slot a instead (later slots, their sections and
                        // automation points move up one; a at or past the end: append). One undo step.
    ChainJump,          // a = slot, b = 0 at the end of the current pattern, 1 now
    ChainEnable,        // a = 0 off, 1 on, 2 toggle: at each pattern end, play the next slot.
                        // param 1: the chain's END instead, a = 0 LOOP, 1 LAST, 2 STOP, 3 the next
    // projects agent (wave 4), 2026-12-12: named projects on the data dir (02 §8). The file work
    // runs on the storage thread; a project that loads replaces the live one at a ~20 ms fade.
    // Index arguments address EngineView.proj[] of list generation b (EngineView.proj_gen): a stale
    // generation is refused with a toast, so a list that changed under a finger never loads the
    // wrong project. None of these are undoable.
    ProjectName,        // a = chunk 0..2, b = name bytes 8a..8a+3, f = bytes 8a+4..8a+7 (bit copy,
                        // 0-padded); chunk 0 clears the staged name. ProjectSaveAs takes it.
    ProjectSave,        // save under the current name (untitled: the next free "PROJECT nn")
    ProjectSaveAs,      // a = 0: the staged name; a = 1: the next free "PROJECT nn"
    ProjectLoad,        // a = list index, b = list generation
    ProjectNew,         // a = 0: a new empty project (8 default tracks, no steps); a = 1: the demo
                        // (factory) project; a = 2: template b (EngineView.tmpl_name[b], WM12) with
                        // b's list generation in step; each is saved as the next "PROJECT nn"
    ProjectDuplicate,   // a = list index, b = generation: copied to "<name> 2" (next free number)
    ProjectDelete,      // a = list index, b = generation: the folder moves to Trash/ (never erased)
    ProjectRecover,     // a = 1: load the newest autosave (the recovery notice); a = 0: dismiss
    ProjectRescan,      // read the project list again
    // recording agent (live recording), 2026-12-12. RecordArm gains b: 0 OVERDUB (add; also every
    // older sender), 1 REC (replace: the selected track's steps the playhead passes are cleared for
    // one cycle of that track, then it overdubs). RecordArm a = 1 while recording in the other mode
    // switches mode within the same pass. One pass (arm to disarm or stop) is one undo step.
    SetRecQuantize,     // a = 0 off (micro-timing kept, to the tick), 1 1/16, 2 1/32; project setting
    MotionTouch,        // track, param, a = 0 released, 1 touched, 2 touched to erase (SHIFT + touch).
                        // While recording and playing, Q-Link moves on the selected track become
                        // locks on the steps the playhead passes (NudgeParam / SetParam then move the
                        // recorded value, not the track's); 2 removes that param's locks as it passes
    RecErase,           // track, a = note (-1 any), b = on: DELETE + key held while recording removes
                        // that note's trigs as the playhead passes
    // surface-map (pad pressure, engine/pressure.hpp), 2026-12-12. Live state, never undone or saved.
    PadPressure,        // track, a = route (0 the track's pressure destination, 1 the beat-repeat
                        // level, 2 the destination from a MIDI controller: mod wheel, channel pressure,
                        // kept through key-ups), f = pressure 0..1, b = 1 released (track: back to 0;
                        // repeat: full loop)
    SetPressureAmount,  // track, f = -1..1: how far pressure moves the destination (CUTOFF), in knob range
    // CONTROL-MAP (printed labels, 2026-12-12; 08 §4 "Launch quantization"). One project grid times
    // pattern launches (QueuePattern), STOP ALL and quantized mutes / solos. QueueMute / QueueSolo
    // gain b = -1: "on the project's launch quantization" (0 now, 1 beat, 2 bar keep their meaning).
    // SetMuteQuantize stays for old senders: 0 -> none, 1 -> 1/4, 2 -> 1 bar.
    SetLaunchQuantize,  // a = 0 none, 1 8 bars, 2 4 bars, 3 2 bars, 4 1 bar, 5 1/4, 6 1/8, 7 1/16
                        // (kLaunchQuantizeSteps); project setting, not undoable
    StopAll,            // a = 1: every track stops at the next launch-quantize line and stays silent
                        // until a pattern launches; the transport keeps running. a = 0 cancels a
                        // pending STOP ALL (a second press while it waits, D6); with none
                        // pending it un-stops
    // STEP depth (mvp-step), 2026-12-12: paste a step onto any track of the current pattern (COPY
    // in MATRIX, or COPY + step, select another track, step in STEP SEQ). An edit: undoable, one
    // undo step per destination, like CopyStep.
    CopyStepTo,         // track, step (source) -> a = destination track, b = destination step
    // recording agent (Record To, record length), 2026-12-12. Neither is undoable.
    SetRecordTo,        // a = -1: follow the selected track (default); a = 0..track_count-1: record into
                        // that track whatever is selected (keys, DELETE + key, REC's replace cycle and
                        // motion recording go there). A session setting: not saved, reset on load
    SetRecLength,       // a = bars per recording pass: 0 off (until REC or STOP), 1, 2, 4, 8
                        // (kRecLengthBars; other values snap down). After that many bars the pass
                        // ends (punch-out, one undo step) and the transport keeps playing what was
                        // recorded. Project setting
    // PERF (performance controls, 2026-12-12): scene recall on the launch quantization, the
    // master page's second Q-Link bank (KNOBS on MASTER). Live moves, not undoable.
    SceneRecall,        // a = scene 0 / 1: the crossfader snaps to it; b = -1 at the project's launch
                        // quantization (none, or stopped: at once), 0 now. a = -1 cancels a pending one
    Master2Nudge,       // param = kM2* (core/params.hpp; 0 WARMTH), f = delta
    Master2Set,         // param = kM2*, f = value 0..1
    // MVP thread (11 live set flow, D1-D8 as recommended), 2026-12-12. ProjectLoad gains step = 1:
    // now (SHIFT + push); else, while playing with a launch quantization, the new project is read
    // at once and swaps in at the next launch-quantize line (D1, EngineView.proj_queued). A
    // ProjectLoad of the queued project, or of the open one, while a load waits cancels it.
    // UNDO right after a load (before any undoable edit, save or autosave) swaps the previous
    // project back, unsaved edits included; REDO swaps the loaded one in again.
    ClearMutes,         // a = 0 every mute, 1 every solo: off at the project's launch quantization
                        // (b = -1) or now (b = 0); one toast (11 §4 item 11). Not undoable
    RestoreParam,       // track, param: back to the value saved in the project (D4: SHIFT + touch);
                        // the machine's default when the track's machine is not the one saved.
                        // Undoable like SetParam
    RestoreMaster,      // param = master id, a = 0 EngineView.master, 1 master2: the saved value (D4)
    RestoreTempo,       // the project's saved tempo (D4 / 11 §4 item 7: SHIFT + touch on the tempo
                        // knob); one undo step
    ProjectCancel,      // a load waiting for its line (or being read for one) is dropped
    // --- the STRATA port, 2026-12-12 (engine/perfmix.hpp; STRATA's performance mixer) ---
    PerfFx,             // a = slot (core/perffx.hpp PerfFx: 0 none, 1 LP SWEEP .. 15 BUILD; 13 MORPH
                        // and 16 LOOPER are refused), b = amount 0..127, param = 1: ride there over
                        // FX GLIDE (a pad press or release), 0: at once (a Q-Link, pressure). One
                        // effect at a time; live state, not saved, not undoable
    PerfLooper,         // a = 1: record b bars (1, 2, 4, 8) of the master from the next bar line, then
                        // loop it; a = 2: fade the loop out and throw it away; a = 0: its mix b
                        // (0 live .. 127 only the loop); a = 3: nudge the mix by f (0..1 units)
    KillEq,             // a = bands (1 LOW, 2 MID, 4 HIGH, 7 all), b = 0 off, 1 on, 2 toggle: the
                        // master kill EQ's switches (the knobs are master2 LOW / MID / HIGH)
    PerfGlide,          // a = 0 OFF, 1 1/16, 2 1 BEAT, 3 1 BAR (core/perffx.hpp PerfGlide)
    Energy,             // ENERGY (core/energy.hpp, engine/moves.cpp): a = 0 set b (-64..64), 1 turn by
                        // b clicks (2 counts a click, stops on 0 when it crosses), 2 back to 0. Down
                        // thins the tracks in tier order (hats first, kick last); up adds ghosts and
                        // lifts probabilities. Never writes the pattern; not saved, not undoable
    Transpose,          // TRANSPOSE: a = 0 set b (-12..12 semitones), 1 turn by b, 2 back to 0. Every
                        // melodic (non-drum) track's notes: steps, keys, arp. Not saved, not undoable
    ScenePick,          // a = side (0 A, 1 B), b = stored scene 0..7 (kSceneSlots): which scene sits at
                        // that end of the crossfader. Heard at the launch line when that side is the
                        // one playing (c.param = 1: now); a scene already on the other side swaps.
                        // Saved with the project, not undoable (a performance move, like a mute)
    MacroSet,           // a = macro 0..7, f = position 0..1 (b = 1: f is a delta). The PERFORM bank's
                        // knobs: each target sweeps from its live value to its stored end
    MacroLearn,         // a = 1 start filling macro b: the next parameters turned (track Q-Links,
                        // MASTER banks 1 and 2; up to 4) become its targets, their new values its
                        // ends; a = 0 done: they go back to where they were and the macro keeps the
                        // ends; a = 2 cancel: back, macro unchanged. Saved, not undoable
    MacroClear,         // a = macro: no targets
    NoteRepeat,         // track, a = note, b = velocity; param 1: the pad is pressed (the first hit now,
                        // then on the roll rate's grid, free while stopped), 0: let go, 2: new
                        // velocity (pressure). One roll per track. Played, not recorded, not saved
    RepeatRate,         // the note repeat's rate (machines/repeat.hpp RepeatLength, 1/4 .. 1/16T):
                        // a = the rate, or param 1: a steps faster (+) or slower (-). Not saved
    // --- the preset thread, 2026-12-12 (docs/concept/13-presets.md; engine/storage_presets.cpp).
    // A preset is one machine's SOUND (core/presets.hpp). The list (EngineView.preset*) is the
    // selected track's machine's: factory presets, then the user presets on the card. Index
    // arguments quote the list generation (EngineView.preset_gen) like ProjectLoad: a stale one is
    // refused with a toast. Loads are undoable: one step per load, consecutive loads on the same
    // track within 2 s (or within one browse) are one step. Files are the storage thread's.
    PresetBrowse,       // track, a = 1 open (the sound as it was is kept for CANCEL), 0 keep,
                        // -1 cancel (that sound comes back, the browse leaves no undo step),
                        // 2 load the cursor's preset now (LV27; the cursor on the loaded one: keep)
    PresetLoad,         // track, a = list index, b = list generation
    PresetStep,         // track, a = -1 / +1: the previous / next preset (param = 0) or the first
                        // preset of the previous / next category (param = 1); wraps. step = 1: the
                        // browser's jog (LV27): while the transport runs and the track is audible it
                        // only moves the cursor (EngineView.preset_cursor), else it loads
    PresetName,         // a = chunk 0..2, b and f = name bytes 8a..8a+7 (as ProjectName); chunk 0
                        // clears the staged name. PresetSave a = 0 and PresetRename take it
    PresetSave,         // track: its sound as a user preset. a = 0 the staged name, 1 the next free
                        // name from the track's preset name ("ACID" -> "ACID 2"; none: "USER 1").
                        // b = 1 overwrites a user preset of that name. The track takes the name
    PresetRename,       // a = list index, b = generation: the user preset gets the staged name;
                        // tracks playing it under the old name take the new one
    PresetDelete,       // a = list index, b = generation: the user preset's file moves to
                        // Trash/Presets/<MACHINE>/ (never erased)
    PresetRescan,       // read the selected track's machine's folder again
    JamRec,             // JAM REC (engine/jamrec.hpp): a = 1 start recording the set to <data>/Jams/
                        // jam-NNN.wav (while running: a hint), 0 stop. Not saved, not undoable
    // MIDI clock on the rear MIDI port (the STRATA port, ST7; engine/midiclock.cpp).
    MidiClockMode,      // a = kClockInternal / Send / Follow / FollowSend. Kept in session.cfg (the
                        // rig's setting, not the project's); not undoable
    MidiClockIn,        // from the surface thread: a = the realtime status byte (F8 clock, FA start,
                        // FB continue, FC stop, F2 song position with param = its 14-bit value),
                        // b = when it arrived, in microseconds (wrapping)
    // SQ4 (2026-12-12): the shape of a track in the current pattern, beside its length (STEPS).
    // Edits, undoable like the length (one undo step per knob gesture); saved with the pattern.
    SetTrackSpeed,      // track, a = speed (kSpeed* in views.hpp: 0 1X, 1 2X, 2 1/2X, 3 1/4X);
                        // b = 1: a is a turn, steps along kSpeedOrder (1/4X .. 2X), clamped
    SetPlayMode,        // track, a = play mode (0 FWD, 1 REV, 2 PING, 3 RND); b = 1: a is a turn, clamped
    // Where the click and count-in leave (LV26, live review LP2/LD1; A68).
    ClickOut,           // a = kClickOutMain / kClickOut34 / kClickOutBoth. Kept in session.cfg (the
                        // rig's setting, not the project's); not undoable
    // SAMPLER samples (docs/concept/15-sampler.md SP6; EngineView.sample_*). The list is one folder
    // of KERN-DATA/Samples/; entries are quoted by index and the list's generation (sample_gen).
    SampleBrowse,       // a = 0 read the folder again, 1 open folder entry param (b = generation),
                        // 2 the folder above, 3 the top
    SampleAssign,       // track (a SAMPLER), param = entry index, b = generation; a = -1: the entry
                        // becomes the track's zones (a file: one zone over all keys; a folder: a
                        // zone a file, roots from smpl or the names, 15 §2), a = 0..15: the file
                        // replaces that zone (its keys and velocities kept), or is added. An edit;
                        // one undo step
    SampleClear,        // track: no zones (silent). An edit; one undo step
    // The set list (LV23; core/setlist.hpp), 2026-12-12. Entries address
    // EngineView.setlist_name. A change from the set list is a project change of D1: while playing
    // with a launch quantization it waits for the line (step = 1: now, as SHIFT + push), the
    // waiting change again cancels it, UNDO right after it brings the previous song back. The
    // edits are kept in KERN-DATA/setlist.txt; none of these is undoable or an edit of the project.
    SetListNext,        // the next entry (EngineView.setlist_next); again while a change waits: cancel
    SetListGo,          // a = entry: that entry; again (the same entry) while it waits: cancel
    SetListAppend,      // a = project list index, b = list generation (as ProjectLoad): appended
    SetListRemove,      // a = entry
    SetListMove,        // a = entry, b = its new index
    SetListClear,       // every entry
    // The panic that keeps playing (LV33, SHIFT + STOP ALL; the owner, 2026-12-12): what STOP
    // twice silences (notes, arps, rolls, MIDI out, send tails and the perf FX that feed them),
    // but the transport, the playhead and the looper go on. Not refused while a MIDI clock is
    // followed: it is the panic there.
    Panic,
    // The live performance review's rows (LV28, LV30, LV31; 2026-12-12).
    StartInClip,        // a = 1: KERN opens in CLIP (its live layout), 0: in STEP SEQ (LV28). Kept in
                        // session.cfg start_clip= (the rig's setting); not undoable, not an edit
    PerformReset,       // RESET PERFORM (LV30, hold DELETE + MASTER): a = 1 every performance overlay
                        // back to neutral at the project's launch quantization (param = 1, stopped or
                        // "none": at once); a = 0 cancels a waiting one. Neutral: the perf FX rides
                        // out over FX GLIDE's release, kills off, the looper fades out, ENERGY 0,
                        // TRANSPOSE 0, the 8 macros at 0, beat repeat and every note repeat off, XY
                        // off. Never sounds, patterns, mutes, scenes, tempo or the transport. One
                        // toast; not undoable (none of those states is)
    // A queued project change's tempo (LV29, live review LP7).
    TempoGlide,         // a = kTempoGlideOff / 1 / 2 / 4 bars (index). Kept in session.cfg (the rig's
                        // setting, not the project's); not undoable
    // Swing per pattern (SQ11, live review LP9). The amount is the MASTER SWING knob (MasterNudge
    // kMSwing), which edits the playing pattern's. Project edits, not undoable (as the master knobs).
    SetSwingGrid,       // a = kSwingGrid16 / kSwingGrid8: the playing pattern's swing grid; b = 1: a is
                        // a turn (clamped)
    SetTrackSwing,      // track, a = 0..100 % of the pattern's swing; b = 1: a is a turn in %, clamped
    // --- performance capture (LV34, core/motion.hpp, engine/capture.cpp), 2026-12-12. While a
    // recording pass plays, MASTER knobs (FILTER .. REV TONE, WARMTH .. HIGH), PERFORM macros and
    // the performance effect are written into the pattern's motion lanes; track Q-Links already
    // write locks (MotionTouch). The clears are edits: undoable, one step each.
    ClearLocks,         // track, param (-1: every param): the track's locks in the current pattern go;
                        // a step left with neither trig nor lock is empty again
    ClearMotion,        // a = lane (kLane*, -1 every lane; either PERF FX lane takes both): the
                        // current pattern's recorded macro / MASTER / PERF FX moves go
    SetMotionRes,       // a = 0 1/16, 1 1/32, 2 1/64: how finely lanes are recorded (project setting)
    LaneTouch,          // a = lane, b = 1 touched, 0 let go: a held MASTER or PERFORM Q-Link keeps
                        // recording while it rests (untouched sources stop 0.25 s after the last move)
    // SAMPLER audition (15 SP6), 2026-12-12: hear a file of the sample list before assigning it.
    SampleAudition,     // a = 1: play file entry param (b = sample_gen) once, at its own pitch, at
                        // the knobs' defaults; again or another file: from the start. a = 0: stop
                        // (2 ms fade). Heard where CLICK OUT sends the click (3/4: the cue only).
                        // Not an edit; the file stays loaded only while it plays or is assigned
    // MUTATE and GEN (the STRATA port, part 2, 2026-12-13; core/vary.hpp, engine/vary.cpp,
    // docs/concept/20-mutate-gen.md). A press writes a CANDIDATE into the playing pattern: what is
    // heard at once. The steps as they were are kept until VaryEnd: KEEP makes the candidate one
    // undo step, REVERT puts the steps back (no undo step). UNDO while a candidate plays is REVERT;
    // any other edit of steps, a save, REC or a pattern change keeps it first. Refused while
    // recording.
    Mutate,             // track; a = 1 every audible track (MUTATE ALL); b = the key as Generate's
                        // (NOTES move in it) | the MutateKind << 16 (core/vary.hpp; 0 MIX). MIX: a
                        // variation of the steps the press found (a press again: another draw from
                        // the same steps); the other kinds go on from what plays. At MUTATE AMOUNT
    Generate,           // track; a = 1 every audible track (GEN ALL); b = the key (gen_key_pack:
                        // bits 0-11 the pitch classes, 12-15 the root; the NOTE pads' scale). New
                        // steps from the track's role at the GEN DENSITY (a press again: another)
    VaryEnd,            // a = 1 KEEP, 0 REVERT the candidate
    VarySet,            // param = 0 MUTATE AMOUNT 0..100, 1 EVOLVE (0..kEvolveChoices-1: OFF, ORBIT
                        // 1, 2, 4, 8 bars, DRIFT 1, 2, 4, 8 bars), 2 GEN DENSITY 0..100; a = the value, b = 1: a is a turn
                        // (clamped). Live settings, not saved
    // The machine browser (docs/concept/14-machines.md §7, MR6), 2026-12-13. A machine picked in
    // the browse (PresetBrowse a = 1) is part of it: one undo step with its preset loads, CANCEL
    // brings the machine back too, KEEP keeps it. FAV and RECENT are the card's, not the project's
    // (KERN-DATA/Favourites.txt, core/favourites.hpp): not edits, not undoable.
    BrowseMachine,      // track, a = machine: the browse opens on the track if it is not open there;
                        // the track takes the machine (Engine::cut's fade) with the sound it had when
                        // the browse opened (the machine it opened on), else the sound another track
                        // of the project plays on that machine, else its first factory preset (b >= 1:
                        // factory preset b - 1). Stopped: it plays once at the track's NOTE. The
                        // machine goes to the front of RECENT, as after SetMachine
    FavMachine,         // a = machine: starred (FAV) or not any more
    FavPreset,          // track, a = list index, b = list generation: that preset of the track's
                        // machine starred or not any more (a user preset keeps it through a rename)
    // Kits per pattern bank and song sections (SQ10, SQ7; docs/concept/21-kits-and-sections.md),
    // 2026-12-13. Both are edits of the project: saved, one undo step each (a turn is one step).
    KitSet,             // a = pattern bank 0..15 (A..P), b = kit 0..15; param = 1: b is a turn of the
                        // bank's kit (clamped). A kit no bank plays yet starts as a copy of the kit
                        // the bank played. The playing bank's new kit is heard at once
    SectionSet,         // a = chain slot, param = SectionField, b = value (the field's keep value:
                        // the slot leaves that state as it is); step = 1: b is a turn, and a turn
                        // from keep starts at the live value (tempo, energy ...)
    SectionCapture,     // a = chain slot: every field from the state now (the scenes at A and B,
                        // the crossfader, ENERGY, TRANSPOSE, tempo, the mutes); repeats kept
    SectionClear,       // a = chain slot: every field keep, repeats 1
    // RESAMPLE (BACKLOG SM2, docs/concept/22-resample.md; engine/resample.hpp), 2026-12-13: a take
    // of the master, the line input or one track, saved to KERN-DATA/Samples/Resample/ and put on
    // a SAMPLER or LOOP track. Neither is an edit; the take's assign is one undo step.
    Resample,           // track = where the take goes. a = 1 the RESAMPLE pad: idle: arm a take (it
                        // starts as START says); armed: cancel; recording: stop (a take on the bar
                        // grid stops at the next bar line). a = 0 stop now, a = 2 drop the take
    ResampleSet,        // param = kResampleSource / Length / Start, a = the value; b = 1: a is a
                        // turn, clamped. SOURCE: kResampleMaster, kResampleInput, kResampleTrack0 + t
    // SETTINGS (MENU page 3; docs/concept/23-settings.md, core/settings.hpp), 2026-12-13. The rig's
    // settings that had no command of their own: a = settings::Id (kInput, kBuffer, kBrightness,
    // kTheme), b = the value's index. Kept in session.cfg; not undoable, not an edit. a =
    // settings::kWantReadings: the panel shows SETTINGS, so the storage thread asks connman for the
    // network's name for the next few seconds (b unused).
    Setting,
    // Each performance effect's own DEPTH and TIME (core/perffx.hpp, 2026-12-13): an effect pad
    // held + Q-Link 1 / 2. a = the slot (1..16; the looper and the morph have none), param = 0
    // DEPTH, 1 TIME; b = 0 turn by f (DEPTH: f of the whole range; TIME: f steps, rounded), b = 1
    // back to the default (all of it, AUTO). Live state, not saved, not undoable; the effect
    // playing follows a new DEPTH at once.
    PerfShape,
    // A track's name (docs/concept/24-track-names.md), the rename sheet's DONE: track; the name's
    // 11 bytes packed into param (bytes 0-1), a (2-3), b (4-7) and f (8-11, a bit copy, not a
    // value): views.hpp track_name_command. "" clears the name (the track shows its preset or
    // T<n>). Applies to the live kit's track. Not undoable (identity, not musical content).
    SetTrackName,
    // An effect slot (docs/concept/25-effects.md, FX1; machines/fx_slot.hpp). param = the slot,
    // kFxTgt*: a track's INSERT 1 / 2 (track = the track), RETURN A-D, MASTER FX 1 / 2, or the
    // track's SEND D amount. step = the field (mach::FxField: 0 TYPE, 1 BYPASS, 2 MIX or LEVEL, 3-8
    // the parameters, 9 FEED on RETURN A-C; unused for SEND D). On RETURN A-C, TYPE OFF is STOCK. b = 0: a is the value (TYPE: the type's number, the rest
    // 0..127); b = 1: a is a turn (TYPE steps through the types the slot allows, BYPASS toggles,
    // the parameters step as the sends' do). TYPE sets the type's defaults. An edit, not undoable yet.
    // b = 2 (FX4, a Q-Link): a turn of a detents (its direction), |f| its size in 0..1 of the travel (the knob's
    // acceleration): a knob moves f x 127 counts (at least one), a stepped field (TIME's divisions,
    // a switch, a mode, TYPE) a step a detent. SEND D: f x 127 counts.
    FxSet,
    // Performing a song (workflow review WM3-WM5, 2026-12-13; docs/concept/21-kits-and-sections.md
    // §5). param = kSong*; a = 0 off / cancel, 1 on, 2 toggle; b = 1 now (else at the launch line).
    //   kSongHold   HOLD: the playing chain slot repeats until HOLD again, its REPEAT not counted;
    //               the chain then carries on from there. Only with the chain on.
    //   kSongNext   NEXT: the chain's next slot at the launch line (or the pattern's end, whichever
    //               comes first); b = 1 now. Again while it waits: cancelled. Ends a HOLD.
    //   kSongBack   BACK TO SONG: every field the hand holds (mutes, scenes, MORPH, ENERGY,
    //               TRANSPOSE, tempo) goes back to the song at the launch line: the playing slot's
    //               section applies again; ends a HOLD. Again while it waits: cancelled.
    //   kSongArrRec ARR REC: armed, the next pattern start begins a take: the chain is written by
    //               playing (each launch a slot, its repeats counted, the state at each start its
    //               section). STOP or ARR REC off ends it; one undo step. Not an edit until a take.
    // Song automation (SQ14, docs/concept/27-song-automation.md): knob lines over the chain's slots.
    // The targets are the motion lanes 0..17 (core/motion.hpp: the macros, then the MASTER knobs).
    //   kSongAutoRec     AUTO REC: armed, a MASTER knob or macro moved while the chain plays is
    //                    written into its line (a = 0 off, 1 on, 2 toggle). Not an edit until a move ends.
    //   kSongAutoPoint   a point: a = target, b = slot * 4096 + position in the slot, f = value 0..1
    //   kSongAutoRemove  the point of line a nearest to key b
    //   kSongAutoClear   a = target (-1 every line), b = slot (-1 the whole line, else that slot's points)
    //   kSongAutoMove    the screen's drag of a point, as one step: track = target (0..17), step = the point's slot,
    //                    a = its position, b = the new key (slot * 4096 + position), f = the new value
    // The points are edits (one undo step a command); a recorded move is one step.
    Song,
    // BARS (workflow review WM14, core/bars.hpp), 2026-12-13: the selected track's length in bars
    // on SHIFT + STEP SEQ Q5, setting its steps and speed together. An edit, undoable like the
    // length (one undo step per knob gesture). a = bars 1..16; b = 1: a is a turn through
    // 1, 2, 4, 8, 16 (kBarsList), clamped.
    SetTrackBars,
    // SEND THROW (workflow review WM16, engine/perfmix.hpp), 2026-12-13: track, a = 1 held, 0
    // released. While held the track's send A (the delay) goes to full and the delay feedback rides
    // up; released, the echoes tail out. Live state: not saved, not undoable; the panic ends it.
    SendThrow,
    // AUTO MACROS (workflow review WM13, engine/perform_bank.cpp), 2026-12-13: COPY + KNOBS. The
    // empty PERFORM macros get OPEN, SPACE, DRIVE, DARK, BUILD from the tracks' roles. Not
    // undoable (as MacroLearn).
    MacroAuto,
    // CAPTURE (WM11, docs/concept/08-interaction-model.md, engine/record.cpp): COPY + REC. The notes
    // played on the playing pattern since play, while REC was off (keys, drum pads, ARP, note
    // repeat; the last 8 bars), written into it: from the bar line of the first note, 1, 2, 4 or 8
    // bars, each track lengthened to that if it is shorter (its steps repeat into the new bars),
    // overdubbed, placed by the record quantize. One undo step. No fields.
    CapturePlayed,
    // WM1: the project key (core/scales.hpp). param 0: a = root 0..11, b = scale (kScales index);
    // param 1: the harmony, a = 0 FREE (semitones, fixed shapes), 1 IN KEY (TRANSPOSE by the key's
    // degrees, CHORD shapes from the key), 2 CLOSE (IN KEY, each chord voiced near the one before). Saved with the project. The NOTE pads, GEN and MUTATE
    // follow the key either way.
    KeySet,
    // MIDI in (BACKLOG SM4, SM14, SM22; core/midi_in.hpp, engine/midi_in.cpp): one whole channel message
    // from the rear MIDI In or a USB MIDI device, from the surface thread. a = the status byte
    // (0x80-0xEF), param = data 1, b = data 2 | source << 8 (0 DIN, 1 USB). Played by the rig's MIDI IN
    // mode and copied by MIDI THRU; not an edit by itself, the notes and controllers it plays are.
    MidiIn,
    // GROUP BUSES (docs/concept/25-effects.md §10, FX11): param = kGrp*.
    //   kGrpAssign  track = the track, a = its group: 0 none, 1..kGroups; b = 1: a is a turn (the
    //               direction, clamped, none at the low end). A grouped track's dry sound goes to the
    //               group's bus (and leaves the drum bus); its sends stay its own.
    //   kGrpLevel   track = the group (0..kGroups - 1), the fader. b = 0: a is the byte 0..127 (100 is
    //               0 dB, 127 +6 dB); b = 2 (a Q-Link): a turn of a detents, |f| the knob's share of the travel.
    //   kGrpMute    track = the group; a = 0 off, 1 on, 2 toggle.
    // The group's inserts are FxSet targets kFxTgtGroup1 / 2, of the group the command's track belongs to.
    // Undoable (FX4b): a fader turn merges within a second, a mute or an assignment is a step.
    GroupSet,
    // CLIPS and FOLLOW ACTIONS (docs/concept/30-clip-launch.md; BACKLOG LV37, WM17), 2026-12-14.
    // ClipLaunch: track, a = pattern 0..127, b bit 0 = now (else at the launch line). The track
    // plays that pattern's clip from its first step while the other tracks play on; the pattern's
    // own clip is the one a pattern launch starts, and a later pattern launch (a queue, the chain,
    // SWITCH) brings every track back to its row. a = -1: STOP, the track falls silent at the line
    // until a clip or a pattern launches. The clip it plays or has queued, launched again: queued
    // launch cancelled. Live state: not saved, not an edit, not undone. The pattern's bank must
    // play the live kit (one kit sounds at a time): else a toast.
    ClipLaunch,
    // FollowSet: the clip (track, pattern a)'s follow action. param 0 = ACTION (core/follow.hpp
    // kFollow*), param 1 = BARS (an index into kFollowBars); step = 1: b is a turn (detents, two
    // to a value from the surface), else b is the value. An edit, one undo step per gesture.
    FollowSet,
    // INPUT LOOPER (BACKLOG SM19, docs/concept/31-input-looper.md; engine/input_looper.hpp): the audio
    // input looped, a layer at a time. a = kInLoop* (the pad's action); track = where an export goes.
    InLooper,
    // The looper's settings (the rig's, for the session): param = kInLoopLength / Monitor / Level,
    // a = the value; b = 1: a is a turn, clamped. Its START is RESAMPLE's.
    InLooperSet,
    // NOTE GRID (docs/concept/29-note-grid.md, SQ15), 2026-12-14: one edit of one note, one undo step.
    // track, step = the note's step (a step with no trig gets one from the track's TRIG bank first,
    // so this is also "add a note"). a = the step it goes to (-1: stays; a step at or past the
    // track's length refuses), param = its note 0..127 (-1: stays), b = its length index in bits
    // 0-7 (0xFF: stays) and its velocity 1..127 in bits 8-14 (0: stays): note_edit_b().
    // A note moved onto a step with a trig replaces it; the step it leaves is empty (locks and
    // fields go with the note).
    EditNote,
    // SAMPLE EDIT (BACKLOG SM25, docs/concept/32-sample-edit.md; core/sample_edit.hpp), 2026-12-14.
    // SampleEdit: track, a = zone 0..15 (-1: zone 1) of that track's sample; runs the rig's
    // operation (SampleEditSet) on it. The storage thread writes the result to
    // KERN-DATA/Samples/Edited/ and the zone plays that file: one undo step (UndoLabel::SampleEdit;
    // a TRIM also puts START and LENGTH back). FIND BPM writes nothing. The original is never changed.
    // SampleEditSet: param = kEdOp / kEdAmount / kEdChop, a = the value; b = 1: a is a turn, clamped
    // (kEdAmount: the step for the operation and chop mode now set). The rig's, kept for the session.
    SampleEdit,
    SampleEditSet,
    // MIDI learn (BACKLOG SM20; core/midi_learn.hpp, engine/midi_learn.cpp, docs/concept/36-midi-learn.md).
    // a = kOp*: 0 off, 1 on (SETTINGS' MIDI LEARN; learning waits for a knob), 2 a knob was touched
    // (track, step = id, param = Kind: the target it resolved to; the next control change is bound
    // to it), 3 that knob loses its controller, 4 CLEAR MAP. Not an edit. kOpPick / kOpUnbind are
    // ignored while learn is off.
    MidiLearn,
    // LV38 (docs/concept/37-crossfader-cue.md): the crossfader between tracks. track, a = its side
    // (kXfThru / kXfA / kXfB, core/crossfade.hpp); b = 1: a toggle of side `a` (the track on that
    // side goes to THRU, else to it). With a track on a side the fader (Cmd::Crossfader, a scene
    // snap, a section's MORPH) also crossfades the tracks. An edit, saved (XFAD); not undoable.
    XfSide,
    // AU9, LV22: the cue mix on outputs 3/4 (or 1/2, CUE OUT). track, a = 0 off, 1 on, 2 toggle:
    // the track's sound goes to the cue pair, even when it is muted (what the cue pair carries
    // stands in for the main mix while any track is cued). Live state: not saved, not undoable.
    Cue,
    // SOLO CUE (LV22): a = 0 off, 1 on, 2 toggle: the SOLO button sets a track's cue instead of its
    // solo. Live state, off at start. param = 1: clear every cue.
    SoloCue,
    // SQ16: a chord on a step. track, step, a = MIDI note, b = 0 toggle the note in the step's chord,
    // 1 add it, 2 remove it. Only on a step that has a trig; the lowest note is the step's `note`
    // (core/project.hpp step_chord_edit). Undoable like SetStepNote, which sets one note and drops the chord.
    StepChord,
    // SQ17 (core/quantize.hpp): pull what was recorded towards a grid, and shake it. track (255: every
    // track), step = first step, param = last step + 1 (0: to the track's end). The playing pattern;
    // one undo step for all the tracks it touched, "nothing to change" when it did not move a step.
    //   Quantize: a = grid (kQuantGrids: STEP, 2 STEPS, 4 STEPS), b = strength 0..100 %.
    //   Humanize: a = timing, +- ticks 0..23, b = velocity, +- 0..63.
    Quantize,
    Humanize,
    // SEQUENCER EXTRAS (docs/concept/41-sequencer-extras.md), 2026-12-14. Euclid, CopyRange and ModSet
    // are edits or sound settings (Euclid and CopyRange undo as one step); TempoRamp, VariSpeed and
    // LiveRnd are performance moves, never written to a pattern.
    // EUCLID (SQ5): track; a = hits 0..steps, param = rotation (steps to the right), b = steps (0:
    // the track's length, else 1..track length); step = 0 the trigs are replaced (steps off the
    // rhythm lose their trig, locks stay), 1 the hits are added to the trigs already there. A new
    // trig takes the TRIG bank's note, velocity and length (step_make_trig).
    Euclid,
    // COPY RANGE (SQ8): the steps track, step .. step + a - 1 of the playing pattern go to track
    // param (-1: the same) from step copy_range_b dst, each note moved by the transpose and each
    // step's micro-timing by the nudge, locks and fields with them. One undo step.
    CopyRange,
    // TEMPO RAMP (LV24): the tempo runs to f bpm over a bars of the playing song, from now (a = 0
    // stops where it is). The project's tempo is what it ends as; UNDO is the tempo's.
    TempoRamp,
    // VARISPEED (SQ9): a = 0 set, 1 turn, 2 back to 0; b = tenths of a semitone (-120..120). Tempo
    // and pitch move together as a turntable's: the tempo times 2^(b / 120) and every voice's pitch
    // by b / 10 semitones. A performance overlay (RESET PERFORM clears it), not saved.
    VariSpeed,
    // LIVE RND (SQ9): track (255 every track); a = N 1..16: the track plays the first N of its steps
    // in a random order, drawn afresh each time it is set (never written); 0 puts it back.
    LiveRnd,
    // MUTE STATES (SQ9): a = slot 0..7, b = 0 store the mutes and solos now, 1 recall them at the
    // launch quantize, 2 clear the slot. Saved with the project.
    MuteState,
    // MOD (SQ6): track, param = mod_param(slot, field), a = the value; b = 1: a is a turn. A track
    // setting like the ARP (kit sound, saved, not undone).
    ModSet,
    // LOCK (SQ9a, docs/concept/41 §8): the sound stashed in the spare scene (stored scene 8), and swapped.
    // a = 0 press: scene 8 empty, the sound of every track (machine and knobs, as a scene captures it) goes
    // into it; scene 8 held, the sound now and the stash swap places (a third press swaps back). a = 1:
    // empty scene 8. One undo step (UndoLabel::SceneCapture). Refused while scene 8 sits at A or B.
    Lock,
    // MASTERING and SIDECHAIN (SN10 / SN11, core/mastering.hpp): param = kMgBankMastering / kMgBankSidechain,
    // step = the knob (0..7), a = the value byte (b = 0), or b = 1: a is a click (steps a value, a switch),
    // b = 2: a Q-Link's turn (a = detents, f = the knob's travel). Undone (FX4b).
    MasteringSet,
    // CHOKE GROUP of a track (SN11): track, a = the group 0 none, 1..kChokeGroups; b = 1: a is a turn.
    ChokeSet,
    // An effect slot's PRESET (FX7, core/fx_presets.hpp): param = the slot as FxSet's (kFxTgt*), a = the
    // preset's number in the slot's type (0-based): the type's factory presets first, then (FX7b) the user ones
    // from the card, whose list's generation b must quote (EngineView.fx_user_gen; factory ones ignore b).
    // Sets the parameter bytes and, on an insert, MIX; the type, bypass and FEED stay. Out of range or no
    // type: nothing.
    FxPreset,
    // CLIP COPY / CLIP CLEAR (docs/concept/30-clip-launch.md §5, CL9), 2026-12-14: one track's clip, not the pattern.
    // ClipCopy: track = the source track, a = the source pattern, b = the destination pattern, param = the
    // destination track (-1: the same track). The steps, the track's length, speed and play mode, and the clip's
    // follow action are copied; the pattern's other tracks, its motion lanes and its swing stay. One undo step.
    // ClipClear: track, a = the pattern: that clip is emptied (length 16, 1X FWD, no follow action). One undo step.
    // Either may name the clip a track is playing: it changes under the hand.
    ClipCopy,
    ClipClear,
    // TIME SIGNATURE (SQ13, docs/concept/48-time-signatures.md, core/meter.hpp): a = beats 1..16,
    // b = the beat's note as an index 0..2 (4, 8, 16); param 1: a turns the beats by a (clamped),
    // param 2: b turns the beat's note by b (clamped), else both are values. A project setting, not
    // undoable; a running transport keeps counting sixteenths and the new bars start from play.
    SetMeter,
    // GEN (SPINE, PS3, docs/concept/50-gen-song.md; core/spine.hpp, engine/spine.cpp): a generated song
    // for a block of patterns, one section a pattern, one part a track. param = kSpineOp*; the other
    // fields as each op says. A generation is written as a CANDIDATE (heard at once, the old steps kept);
    // KEEP is VaryEnd a = 1 (jog push) or kSpineOpKeep, REVERT VaryEnd a = 0 or UNDO. Refused while recording.
    Spine,
    // OVERCLEAR (the clip indicator, LV42, docs/concept/51-clip-indicator.md): forget what went over 0 dBFS.
    // param = kOverAll, kOverTrack (track), kOverGroup (a = the group bus 0..3) or kOverMaster. Live state:
    // not an edit, no undo, never saved.
    OverClear,
    // The USER effect presets on the card (FX7b, docs/concept/40-effects-backlog.md §4; engine/fx_user_store.hpp):
    // param = the slot as FxSet's (kFxTgt*), step = kFxUser*. kFxUserSave: the slot's type and bytes as a file
    // Presets/FX/<TYPE>/<name>.kfx; a = 0 the next free name ("TAPE 1"), 1 the staged name (Cmd::PresetName); b = 1
    // replaces a file of that name. kFxUserDelete: a = the preset's index among the type's user presets, b = the
    // library's generation (EngineView.fx_user_gen); the file goes to Trash. kFxUserRescan: reads the card again.
    // Loading one is Cmd::FxPreset with the index counted on past the factory presets. Not project edits.
    FxUser,
    // RACK (the drum rack, docs/concept/55-drum-rack.md): track (a RACK), param = the pad's note (the zone whose
    // root it is; pad n of the pad block is kRackFirstNote + n), step = the field (core/sample_data.hpp PadField:
    // tune, fine, level, pan, decay, choke, play, start), a = 0 set b, 1 turn the field by b (clamped), 2 the
    // pad's fields back to their defaults, 3 the pad's sample off (the zone goes). An edit; edits in a row on one
    // track (a knob turned) are one undo step (UndoLabel::RackPad).
    RackPad,
    // The drum input (55 §6): track, step, param = pad note. Toggles that pad in the step: an empty step gets it as
    // its note, a step with it loses it (the last pad: the trig goes), a step without it takes it as a chord note
    // (a toast when the step holds 5). One undo step like StepChord.
    RackStep,
    // RK6 (55 section 7): a pad of the rack on `track` (param = its note) moves to a track of its own: the
    // pad's zone and its steps in every pattern, the rack's knobs and voice copied (the inserts stay off).
    // a = the destination track, -1: the first track after `track` that has no steps in any pattern. One undo
    // step (UndoLabel::RackSplit). Refused (a toast) when the pad has no sample, no track is free, or the
    // destination is in use.
    RackSplit,
    // WG1 (docs/reviews/2026-12-15-workflow-gaps.md): a sample file of the browsed folder. param = the entry,
    // b = the list's generation (as SampleAssign). SampleDelete: the file moves to Trash/Samples/<folder>/
    // <name> <yyyymmdd-hhmmss>.wav, never erased. SampleRename: the file gets the staged name (PresetName
    // chunks) plus ".wav", in the same folder. Both refuse a folder, a file this project's zones use (CLEAR
    // ZONES first) and a busy storage thread; not project edits, not undoable.
    SampleDelete,
    SampleRename,
    // WG2: the project of list entry a (b = the list's generation) gets the staged name (ProjectName chunks).
    // The folder is renamed in place; the open project keeps being the open one under its new name, and
    // set list entries that named it follow. A name that exists, an invalid name and a project that waits for
    // its launch line are refused with a toast.
    ProjectRename,
    // Temporary mixer reference: a=0 capture, 1 restore track, 2 restore all, 3 clear.
    MixReference,
    PresetPreview,      // a=0, b=1 RAW held / b=0 matched; a=1 keeps measured trim
    TrackFreeze,        // selected track: a=1 capture its current pattern, a=0 return to the instrument
    InputMonitor,       // param selects InputMonitorField, f is the value
    ProjectEarlier,     // a = project list index, b = project list generation
    XyLayout,           // param 0 slot, 1 learn, 2 release, 3 curve, 4 mode, 5 endpoint, 6 remove
    ProjectEarlierOpen, // a = earlier save index, b = earlier save list generation
    SetListEnd,        // a = set entry, b = list generation, param = SetEnd, step = fade bars
    ProjectStageList,
    ProjectStageOpen,    // a = stage row, b = stage list generation
    ProjectStageDiscard,
    Stage,              // StageOp in param, slot in a, track in track, delta or destination in b
    FxListen,           // panel slot in param, a=1 hold for matched dry signal, 0 release
    Expansion, // kXpHear / kXpSwap: entry a, generation b. Pad ops: note a, field step, delta b
    MusicCreate, // param MusicOp. Groove/bass: a source track, step strength. Vary: step level, a/b/f protected steps.
};
enum ExpansionOp { kXpHear, kXpCancel, kXpKeep, kXpPad, kXpReset, kXpSwap, kXpSelect, kXpGroove, kXpShape, kXpSave, kXpLoad, kXpPerformance };
enum MusicOp : int16_t { kMusicGroove, kMusicVary, kMusicBass, kMusicPhrase, kMusicBefore, kMusicAfter, kMusicCopyGroove };
enum StageOp { kStageStore, kStageRecall, kStageLaunch, kStageCancel, kStageLevel, kStageDelay,
               kStageReverb, kStageEnergy, kStageVariation, kStageGestures, kStageTouchFill };
enum InputMonitorField : int16_t {
    kInputMonitorLevel, kInputMonitorPan, kInputMonitorSendA, kInputMonitorSendB,
    kInputMonitorSendC, kInputMonitorSendD, kInputMonitorEnabled
};
constexpr int kOverAll = 0, kOverTrack = 1, kOverGroup = 2, kOverMaster = 3;
// GEN's ops (Cmd::Spine param). kSpineOpDial: step = kSpineDial*, a = the value, b = 1: a is a turn (clamped);
// with a candidate playing the song is drawn again at once from the same seed. kSpineOpGenerate: a new master
// seed (b = the seed, 0 draws one; locked parts stay), a candidate in the block. kSpineOpPrev: the previous
// generation. kSpineOpReroll: step = the part, drawn again alone. kSpineOpLock: step = the part, toggles its lock.
// kSpineOpPresent: step = the part, a = the section, toggles the part there. kSpineOpAssign: step = the part,
// track = the track it plays on (a = 1: back to the automatic choice). kSpineOpKeep / kSpineOpRevert end the
// candidate as VaryEnd does.
constexpr int kSpineOpDial = 0, kSpineOpGenerate = 1, kSpineOpPrev = 2, kSpineOpReroll = 3, kSpineOpLock = 4,
              kSpineOpPresent = 5, kSpineOpAssign = 6, kSpineOpKeep = 7, kSpineOpRevert = 8;
// The dials, in the Q-Links' order: bank 1 SHAPE (0..100), bank 2 HARMONY (the key and scale are the project's,
// SHIFT + NOTE or Cmd::KeySet). kSpineDialTarget: the block's first pattern 0..127, kSpineTargetAuto the first
// free block. kSpineDialTo: 0 STEP (the patterns), 1 CLIP (the patterns and the chain).
enum : int {
    kSpineDialDensity = 0, kSpineDialVariation, kSpineDialBrightness, kSpineDialTension, kSpineDialMutation,
    kSpineDialSwing, kSpineDialHumanize, kSpineDialSpace,
    kSpineDialVibe, kSpineDialProg, kSpineDialBars, kSpineDialSections, kSpineDialTarget, kSpineDialTo,
    kSpineDials
};
constexpr int kSpineTargetAuto = 128;
constexpr int kLockScene = kSceneSlots - 1;   // LOCK's stash
// SEQUENCER EXTRAS: packed arguments and the MOD slots' fields.
constexpr int32_t copy_range_b(int dst_step, int transpose, int nudge) {
    return (dst_step & 0xFF) | (((transpose < -48 ? -48 : transpose > 48 ? 48 : transpose) + 64) << 8) |
           (((nudge < -23 ? -23 : nudge > 23 ? 23 : nudge) + 64) << 16);
}
constexpr int copy_range_dst(int32_t b) { return b & 0xFF; }
constexpr int copy_range_transpose(int32_t b) { return int((b >> 8) & 0xFF) - 64; }
constexpr int copy_range_nudge(int32_t b) { return int((b >> 16) & 0xFF) - 64; }
constexpr int kLiveRndMax = 16, kMuteStates = 8, kVariSpeedMax = 120;   // VariSpeed: tenths of a semitone
// MOD slots (Track::mod, core/mod.hpp): slot 0 is the FX bank's LFO (RATE, DEPTH, DEST stay knobs)
// with the shape, the free rate and the retrig it lacked; slot 1 is a second, complete LFO.
enum class ModField : uint8_t { Shape = 0, Free, Retrig, Rate, Depth, Dest, Count };
constexpr int mod_param(int slot, ModField f) { return (slot & 1) * 8 + int(f); }
constexpr int kModSlots = 2;
constexpr int kGrpAssign = 0, kGrpLevel = 1, kGrpMute = 2;
constexpr int kFxUserSave = 0, kFxUserDelete = 1, kFxUserRescan = 2;   // Cmd::FxUser's step
constexpr int kGroupBuses = 4;   // core/project.hpp kGroups, machines/buses.hpp Mixer::kGroups
// Cmd::EditNote's b.
constexpr int32_t note_edit_b(int length_index, int velocity) {
    return (length_index < 0 ? 0xFF : length_index & 0xFF) | ((velocity < 1 ? 0 : velocity > 127 ? 127 : velocity) << 8);
}
constexpr int kEdOp = 0, kEdAmount = 1, kEdChop = 2;
// SampleEdit param (0 runs the operation). b carries the preview token. f is a position in the waveform.
constexpr int kEdPreview = 1, kEdListen = 2, kEdUseBpm = 3, kEdUseLoop = 4, kEdSliceKit = 5, kEdSliceRemix = 6;
constexpr int kResampleInstrument = 1;
constexpr int kSongHold = 0, kSongNext = 1, kSongBack = 2, kSongArrRec = 3;
constexpr int kSongAutoRec = 4, kSongAutoPoint = 5, kSongAutoRemove = 6, kSongAutoClear = 7;   // SQ14
constexpr int kSongAutoMove = 8;   // SQ14a: a point moved: track = target, step = old slot, a = old position, b = new key, f = value (one undo step)
enum : int16_t {
    kFxTgtInsert1 = 0, kFxTgtInsert2, kFxTgtReturnD, kFxTgtMaster1, kFxTgtMaster2, kFxTgtSendD,
    kFxTgtReturnA, kFxTgtReturnB, kFxTgtReturnC,   // FX2
    kFxTgtGroup1, kFxTgtGroup2,                    // FX11: INSERT 1 / 2 of the command's track's group
};
// RESAMPLE's settings (Cmd::ResampleSet, EngineView.rs_*): the rig's, kept for the session.
constexpr int kResampleSource = 0, kResampleLength = 1, kResampleStart = 2, kResampleDestination = 3;
enum CaptureDestination : uint8_t { kTakeAssign, kTakeFile, kTakeNoSamples, kTakeMulti, kTakeRackFull, kTakeChanged };
constexpr int kResampleMaster = 0, kResampleInput = 1, kResampleTrack0 = 2;
constexpr int kResampleLengths = 6;
constexpr uint8_t kResampleBars[kResampleLengths] = {0, 1, 2, 4, 8, 16};   // 0: FREE
constexpr uint8_t kResampleLengthDefault = 3;                              // 4 bars
inline const char* resample_length_name(int i) {
    static constexpr const char* k[kResampleLengths] = {"FREE", "1 BAR", "2 BARS", "4 BARS", "8 BARS", "16 BARS"};
    return i >= 0 && i < kResampleLengths ? k[i] : "FREE";
}
// START: BAR the next bar line while playing (stopped: PLAY's first), NOW at once, LEVEL when the
// source passes kResampleLevel.
constexpr int kResampleBar = 0, kResampleNow = 1, kResampleLevelStart = 2, kResampleStarts = 3;
inline const char* resample_start_name(int i) {
    static constexpr const char* k[kResampleStarts] = {"BAR", "NOW", "LEVEL"};
    return i >= 0 && i < kResampleStarts ? k[i] : "BAR";
}
constexpr float kResampleLevel = 0.0158f;   // -36 dBFS
// INPUT LOOPER (Cmd::InLooper a, InLooperSet param; EngineView.il_*).
constexpr int kInLoopPress = 1;    // record -> play -> overdub -> play (idle: arm; armed: cancel)
constexpr int kInLoopUndo = 2;     // the last layer off (the one being recorded too)
constexpr int kInLoopRedo = 3;     // the last undone layer back
constexpr int kInLoopClear = 4;    // the loop and its undone layers
constexpr int kInLoopMute = 5;     // the loop silent, running in time; again: heard
constexpr int kInLoopExport = 6;   // one cycle into a sample on `track` (RESAMPLE's writer); again: cancel
constexpr int kInLoopLength = 0, kInLoopMonitor = 1, kInLoopLevel = 2;   // InLooperSet param; LENGTH = index into kResampleBars
constexpr int kInLoopMonitors = 3;                                         // OFF, REC, ALWAYS
inline const char* inloop_monitor_name(int i) {
    static constexpr const char* k[kInLoopMonitors] = {"OFF", "REC", "ALWAYS"};
    return i >= 0 && i < kInLoopMonitors ? k[i] : "OFF";
}
constexpr uint8_t kInLoopLevelDefault = 127;   // the loop's level 0..127, linear
constexpr uint32_t kInLoopPoolFrames = 3u << 20;   // 3.1 M stereo float frames (25 MB): a loop up to 35 s
// MIDI clock modes (Cmd::MidiClockMode, EngineView.clock_mode): bit 0 sends, bit 1 follows.
constexpr int kClockInternal = 0, kClockSend = 1, kClockFollow = 2, kClockFollowSend = 3, kClockModes = 4;
inline const char* clock_mode_name(int m) {
    static constexpr const char* k[kClockModes] = {"INT", "SEND", "FOLLOW", "FOLLOW+SEND"};
    return m >= 0 && m < kClockModes ? k[m] : "INT";
}
// CLICK OUT (Cmd::ClickOut, EngineView.click_out). MAIN: in the main mix, so on outputs 1/2 and on
// 3/4, which carry the main mix. 3/4: on outputs 3/4 only (the cue: the headphones through the
// cue-mix knob, or an in-ear mixer), outputs 1/2 and JAM REC without it. BOTH: on 1/2 and 3/4; the
// same as MAIN while 3/4 copy the main mix, different once 3/4 get a cue mix of their own (AU9).
// A device with fewer than 4 outputs (the desktop) plays the click as MAIN whatever is set.
constexpr int kClickOutMain = 0, kClickOut34 = 1, kClickOutBoth = 2, kClickOuts = 3;
constexpr int kClickOutDefault = kClickOut34;   // a rig with no click_out= in session.cfg (LD1)
inline const char* click_out_name(int m) {
    static constexpr const char* k[kClickOuts] = {"MAIN", "3/4", "BOTH"};
    return m >= 0 && m < kClickOuts ? k[m] : "MAIN";
}
// TEMPO GLIDE (Cmd::TempoGlide, EngineView.tempo_glide): a project change waiting for the launch
// line glides the tempo to the new project's over this many bars before the line, so the line lands
// at the new tempo. OFF: the new tempo replaces the old at the line, as before (D1).
constexpr int kTempoGlideOff = 0, kTempoGlides = 4;
inline int tempo_glide_bars(int m) {
    static constexpr int k[kTempoGlides] = {0, 1, 2, 4};
    return m >= 0 && m < kTempoGlides ? k[m] : 0;
}
inline const char* tempo_glide_name(int m) {
    static constexpr const char* k[kTempoGlides] = {"OFF", "1 BAR", "2 BARS", "4 BARS"};
    return m >= 0 && m < kTempoGlides ? k[m] : "OFF";
}
// SQ11: a pattern's swing grid (Cmd::SetSwingGrid, EngineView.swing_grid): the odd sixteenths or
// the off-beat eighths (core/params.hpp swing_offset).
constexpr uint8_t kSwingGrid16 = 0, kSwingGrid8 = 1;
constexpr int kSwingGrids = 2;
inline const char* swing_grid_name(int g) { return g == kSwingGrid8 ? "1/8" : "1/16"; }
// One MIDI message for the MIDI outputs, from the audio thread to the surface thread: the MIDI
// clock (engine/midiclock.cpp) and the MIDI machine's notes, CCs and program changes
// (machines/midi.hpp). dest says which outputs take it: the rear MIDI Out (the surface MCU's MIDI
// Port, A74), USB MIDI devices on the Force's USB host ports, or both.
constexpr uint8_t kMidiDestDin = 1, kMidiDestUsb = 2, kMidiDestBoth = 3;
struct MidiMsg {
    uint8_t b[3];
    uint8_t n;
    uint8_t dest = kMidiDestDin;
};
// BeatRepeat (above) since the STRATA port: a = the division of a bar, 4 6 8 12 16 24 32 48 (1/4,
// 1/4T, 1/8, 1/8T, 1/16, 1/16T, 1/32, 1/32T), 0 off; b = 1 pitched down an octave.
// Record length values (SetRecLength, EngineView.rec_length), in bars of 16 steps.
constexpr int kRecLengths = 5;
constexpr uint8_t kRecLengthBars[kRecLengths] = {0, 1, 2, 4, 8};
inline int rec_length_index(int bars) {   // the value at or below `bars`
    int i = 0;
    for (int k = 0; k < kRecLengths; k++)
        if (kRecLengthBars[k] <= bars) i = k;
    return i;
}
inline const char* rec_length_name(int bars) {
    static constexpr const char* k[kRecLengths] = {"OFF", "1 BAR", "2 BARS", "4 BARS", "8 BARS"};
    return k[rec_length_index(bars)];
}
// Launch quantization values (SetLaunchQuantize, EngineView.launch_quantize): the grid in steps
// (1/16), counted from where play started. 0 = none (the next step).
constexpr int kLaunchQuantizes = 8;
constexpr uint8_t kLaunchQuantizeSteps[kLaunchQuantizes] = {0, 128, 64, 32, 16, 4, 2, 1};
constexpr uint8_t kLaunchQuantizeDefault = 4;   // 1 bar
// SQ13: the grid in steps with the project's bar (bar16 sixteenths; 16 in 4/4): the four bar lines
// (8, 4, 2, 1 bars) scale with it, 1/4, 1/8 and 1/16 are note values and do not.
inline int launch_quantize_grid(int q, int bar16 = 16) {
    const int i = q >= 0 && q < kLaunchQuantizes ? q : 4;
    return i >= 1 && i <= 4 ? int(kLaunchQuantizeSteps[i]) / 16 * bar16 : int(kLaunchQuantizeSteps[i]);
}
inline const char* launch_quantize_name(int q) {
    static constexpr const char* k[kLaunchQuantizes] = {"NONE", "8 BARS", "4 BARS", "2 BARS", "1 BAR", "1/4", "1/8", "1/16"};
    return q >= 0 && q < kLaunchQuantizes ? k[q] : "1 BAR";
}

// Step fields (SetStepField / NudgeStepField). Values:
//   Note 0..127, Velocity 1..127, Length 0..kLengths-1 (core/params.hpp), Prob 0..100,
//   Micro -23..+23 (ticks of 24 per step, 96 PPQN), Cond 0..kTrigConds-1 (views.hpp),
//   RetrigRate 0..kRetrigRates-1, RetrigCount 0..16 (hits; 0 and 1 = no retrig),
//   RetrigRamp 0 flat, 1 up, 2 down (velocity), Slide 0/1, Accent 0/1.
//   LockRnd 0..15 (SQ5: each lock on the step is drawn at play within +-LockRnd/15 of the knob's
//   range around its value; 0 off), LockGlide 0/1 (SQ5: the step's locks are reached by gliding from
//   the value heard before, across the step).
// Step flag bits above trig (1), slide (2) and accent (4), as EngineView.step_flags64 shows them:
// bit 3 is LOCK GLIDE, bits 4-7 hold LOCK RND.
constexpr uint8_t kStepGlideBit = 1u << 3;
constexpr int kStepRndShift = 4, kStepRndMax = 15;
enum class StepField : uint8_t {
    Note = 0, Velocity, Length, Prob, Micro, Cond, RetrigRate, RetrigCount, RetrigRamp, Slide, Accent,
    LockRnd, LockGlide,
    Count
};
// ARP fields: Mode 0..kArpModes-1, Rate 0..kArpRates-1, Octaves 1..4, Gate 5..100 (% of the rate),
// Latch 0/1 (held keys keep playing after release until the next fresh chord or latch off).
enum class ArpField : uint8_t { Mode = 0, Rate, Octaves, Gate, Latch, Count };
constexpr int kChainLen = 64;           // chain (song) slots

// SQ10 (live review LP8, LD4): a kit per pattern bank. A kit is the sound of every track (machine,
// parameters, preset, ARP, swing share, sample zones, name and colour; not mute or solo). Each of
// the 16 pattern banks (A..P, 8 patterns each) plays one of kKits kits; a new project plays kit 1
// everywhere, as before kits existed.
constexpr int kKits = 16;
constexpr int kPatternsPerBank = 8;
constexpr int kKitBanks = kPatternSlots / kPatternsPerBank;   // 16: A..P
constexpr int pattern_kit_bank(int pattern) { return (pattern / kPatternsPerBank) % kKitBanks; }

// SQ7: a song section. Each chain slot carries one: how many times its pattern plays, and the
// state it sets when the chain starts it. A field whose bit is clear in `set` is kept: the slot
// leaves that state as the performer left it (a slot never set is a plain chain slot, as before).
enum : uint8_t {
    kSecSceneA = 1u << 0, kSecSceneB = 1u << 1, kSecMorph = 1u << 2, kSecEnergy = 1u << 3,
    kSecTempo = 1u << 4, kSecTranspose = 1u << 5, kSecMutes = 1u << 6,
    kSecAll = 0x7F
};
struct Section {
    uint8_t repeats;     // plays of the slot's pattern, 1..kSectionRepeats (0 reads as 1)
    uint8_t set;         // kSec*: the fields the slot sets
    uint8_t scene_a;     // stored scene 0..7 at the crossfader's A end
    uint8_t scene_b;     // and at its B end
    uint8_t morph;       // the crossfader, 0 (A) .. 100 (B) %
    int8_t energy;       // ENERGY -64..64
    int8_t transpose;    // TRANSPOSE -12..12
    uint8_t ramp;        // WM3: 1 = MORPH and ENERGY glide from the state the slot finds to theirs
                         // over the slot's length (its pattern x REPEAT) instead of landing on its
                         // first step; 0 = they land (as before WM3). File: SRMP under version 11
    float bpm;           // 30..300
    uint64_t mutes;      // bit t: track t muted, every other track unmuted
};
static_assert(sizeof(Section) == 24);
constexpr int kSectionRepeats = 16;
// The Q-Links on a held chain slot (NAVIGATE), in this order. Integer values (SectionSet); each
// field but REPEAT has a keep value one below its range.
// RAMP (WM3) is the ninth field, past the eight Q-Links: SHIFT + Q4 / Q5 on a held slot (0 off, 1 on;
// its keep is off).
enum class SectionField : uint8_t { Repeats = 0, SceneA, SceneB, Morph, Energy, Tempo, Transpose, Mutes, Ramp, Count };
constexpr int kSectionFields = int(SectionField::Count);

struct Command {
    Cmd type;
    uint8_t track;
    uint8_t step;
    int16_t param;
    int16_t a;
    int32_t b;
    float f;
};
static_assert(sizeof(Command) == 16);

}  // namespace kern
