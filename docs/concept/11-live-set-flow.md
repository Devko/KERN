# 11: Live set flow: a set from power-on to power-off

Read after [08](08-interaction-model.md) and [03 §3](03-personalities.md#3-kern-step). This document follows a
player through one live set with KERN STEP, moment by moment, and records for each moment what the hands do
(in the names printed on the panel, [ADR-0010](adr/0010-control-grammar.md) rule 2), what the screen, the pads
and LEDs and the Q-Link OLEDs show, and how much of it the code has. Then the mistakes a player makes on stage
and how each is undone, the gaps ranked by how much they hurt in a set, and the decisions that need the
owner. A storyboard of seven moments is in [spikes/ui-look](../../spikes/ui-look/README.md#storyboard-the-live-set-flow).

## 1. Scope and conventions

- **What exists.** One instrument (STEP's data; the other personalities were dropped on 2026-12-14); pad modes STEP SEQ (home), NOTE, CLIP (patterns on the pads),
  MATRIX, MIXER, NAVIGATE (the chain), XYFX (SHIFT + NAVIGATE [A61]), MASTER, MENU (projects). A project holds
  16 patterns (A1-A8, B1-B8), up to 64 tracks in banks of 8, scenes A and B and one chain of up to 64 slots
  (`kern/ipc/commands.hpp`). The state described is the repository at `b033ffc` (2026-12-12).
- **Status words.** *Exists*: the code does it and a host test covers it. *Partial*: some of it, said which.
  *Missing*: no code. Paths are relative to `kern/`. What KERN's own code does is cited by file, not tagged:
  the repository is the source. Device facts carry `[V:S#]` or `[A##]` as everywhere ([README](README.md#conventions)).
- **Who changes what.** Two agent threads work on the MVP. The *design thread* owns the screen's frame and
  feedback (`ui/app/header.cpp`, `strip.cpp`, `hints.cpp`, `overlays.cpp`, `shift_map.cpp`, the toasts,
  `feedback_fx.cpp`) and the OLED pages (`personalities/step/oled_pages.cpp`). The *MVP thread* owns the
  control map and the engine (`personalities/step/bindings.cpp`, `step_map.cpp`, `menu.cpp`, `feedback.cpp`,
  `engine/`, `launch/`). The pages (`ui/app/perform.cpp`, `projects.cpp`, `chain.cpp`) are named per item.
- **Device status.** KERN has run on the owner's Force three times from `/tmp` with MPC stopped
  ([09 §7](09-mvp-plan.md#7-status-on-2026-12-12)); the starter is installed, the boot with a KERN card has not
  run [V:S20]. Every boot moment below is therefore design, not observation.

## 2. The set, moment by moment

### 2.1 Power-on to the first frame

- **Hands.** The KERN card in the SD slot; the power button.
- **What happens.** Akai's bootloader and kernel show what they show (out of scope). The kernel lists the
  card's partition at 3.05 s and mounts `/data` at 4.57 s; Akai's `acvs` started at 7.0 s on the probed boot
  [V:S12 "Starter hook points", "Services"]. The starter runs before `acvs`, finds the card, mounts it `exec`
  and starts `kern-launch` instead of MPC ([ADR-0007](adr/0007-boot-integration.md)); on the first boot from
  the owner's card `kern-launch` ran from the card at 6 s of uptime, the engine opened the audio device and the
  owner heard the pads [V:S21]. KERN's first frame is assumed within about 10 s of power-on [A66]. On two boots from
  power off the owner heard KERN as well [V:S22].
- **Screen.** The wordmark within the first frame, the screen fades in by 1 s; "WAITING FOR ENGINE" until
  the engine's shared memory answers (`ui/app/app.cpp draw_splash`). Then PERFORM on the project that was open
  last, stopped.
- **Pads, LEDs.** The surface clears output sent in its first seconds once [V:S18], so the pads and LEDs may
  light, go dark and light again: KERN re-sends its whole panel 3 s and 6 s after start
  (`surface/runtime.cpp kResendNs`). Mode STEP SEQ. MENU blinks when an autosave is on offer (`feedback.cpp`).
- **OLEDs.** The selected track's SOUND bank.
- **Status.** Partial. The starter's boot path is written (`spikes/starter`) and untested. The pad boot
  chooser of ADR-0007 §5 is missing: `kern-boot.sh` starts `kern-launch force` directly. Nothing on the
  screen says *ready*: which project is open, whether it is saved, what PLAY will start.

### 2.2 The project for the set

- **Hands.** MENU or LOAD: the pads become the project list (rows 2-7, newest first, each pad in its project's
  colour), row 1 the menu pages, pad 7 RECOVER (amber, when offered), pad 8 NEW. Jog = cursor, jog push =
  load; or press a project's pad to point at it and again to load. MENU again returns to the previous mode.
  SAVE saves; SHIFT + SAVE saves as the next "PROJECT nn" (`personalities/step/menu.cpp`).
- **Protection.** With unsaved edits, a load or NEW is armed by the first press (the pad flashes fast) and
  runs on a second press within 3 s (`menu.cpp menu_confirm`). SAVE's LED is lit while there are unsaved
  edits (`feedback.cpp`). The engine autosaves 120 s after an edit (`engine/engine.hpp kAutosaveFrames`) into
  a ring of three files (`engine/storage.cpp`).
- **Screen.** PROJECTS: the list, the selected project large (tempo, tracks, its 16 patterns), LOAD, SAVE,
  SAVE AS, NEW, DUPLICATE, DELETE (hold), "UNSAVED EDITS" in amber, the recovery banner (`ui/app/projects.cpp`).
- **OLEDs.** The eight list rows around the cursor, the cursor inverted (`oled_pages.cpp render_menu_oled`).
- **Status.** Exists. Missing: once a load over unsaved edits is confirmed, those edits are gone from the
  player's reach (the autosave file stays on the card, but the offer lapses: `storage.cpp` ProjLoad), and the
  load cannot be undone (the undo history is cleared, `storage_engine.cpp swap_in_storage`). The header of the
  playing pages does not name the open project or its saved state.

### 2.3 Sound check and cueing

- **Hands.** PLAY, then the assign row on SOLO (SOLO, then track buttons), MIXER for levels (pads = faders,
  Q-Links = levels, KNOBS cycles level / pan / send A / send B), MASTER for the master bus.
- **What is missing.** A cue path. The Force guide puts solo-as-cue on SHIFT + MUTE / SOLO with a cue-mix
  knob [V:S14 p.9, p.32] ([08 §4](08-interaction-model.md#4-global-assignments)); KERN writes the main mix to
  all four outputs (`engine/main.cpp`: "mix outs = main") and has no SHIFT + MUTE / SOLO binding. Whether the
  headphones can carry a separate cue mix depends on the hardware's cue routing [A68].
- **Status.** Solo, mixer and master exist; cueing is missing.

### 2.4 Start

- **Hands.** Choose the first pattern while stopped: CLIP, tap a pattern pad (stopped, a queue switches at
  once: `engine/engine.cpp` QueuePattern). PLAY starts at the playhead; SHIFT + PLAY from the top (and from
  chain slot 1 when the chain is on). STOP pressed twice returns the playhead to the top (the Force's STOP
  twice [V:S14 p.9-10]).
- **Count-in.** Only for recording: REC from stop clicks the count-in bars, then starts from the top
  (`engine/record.cpp`); PLAY has none.
- **Screen.** NOW names the pattern; the header shows BAR, the beat dots, the tempo, the launch-quantize chip.
- **Pads, LEDs.** PLAY lit, STOP dim; in CLIP the playing pattern's pad bright.
- **Status.** Exists. Gap: after a single STOP the playhead stays where it stopped, and nothing says whether
  PLAY will continue at bar 8.3 or start at 1.1.

### 2.5 Launching and queuing patterns

- **Hands.** CLIP (or hold CLIP to peek, G3; LAUNCH latches CLIP too [A62]): tap a pattern pad = queued to the
  launch quantization; SHIFT + tap = now. Launch quantization: SHIFT + track select, per the printed values
  [A63]. **Cancel**: tap the queued pad again, or the playing pattern's pad (`engine.cpp` QueuePattern).
- **Screen.** NEXT under NOW in the pattern's colour with an amber countdown ring (beats left, bars when more
  than one); the amber count on the quantize chip; the pattern lands with a spring at the cycle end
  (`ui/app/perform.cpp`, [DESIGN.md](../../kern/ui/DESIGN.md) "Motion").
- **Pads.** The queued pad pulses on the beat, the playing one is bright (`feedback.cpp`).
- **OLEDs.** Unchanged (the selected track's bank).
- **Status.** Exists. Gap: the cancel is invisible: no prompt, OLED or toast says that a second tap cancels,
  and a cancel has no receipt (NEXT just disappears).

### 2.6 The song chain

- **Hands.** NAVIGATE: rows 1-4 = chain slots, tap = jump at the end of the pattern (since SQ7 on release),
  SHIFT + tap = now, DELETE + slot = remove; hold NAVIGATE + pattern pad = append; the chain toggle on a launch
  button (`open_map.hpp kChainToggleLaunch`). Since 2026-12-13 each slot is a song section: hold it + Q-Links
  = REPEAT, scenes, morph, ENERGY, tempo, TRANSPOSE, mutes; EDIT + slot = the state now
  ([21 §2](21-kits-and-sections.md#2-song-sections)).
- **Screen.** CHAIN: the song as blocks, NOW lit, NEXT outlined, a jump pulsing amber; on PERFORM, NEXT reads
  "SONG 04/06".
- **Status.** Exists (host tests; not yet played on the device).

### 2.7 Scenes and the crossfader

- **Hands.** LAUNCH 4 / 5 or ASSIGN A / B [A62]: tap = the crossfader snaps to scene A or B at the launch
  line, SHIFT + tap now; hold + Q-Link = edit the scene (G1); EDIT + = capture the sound; DELETE + = clear.
  The crossfader morphs A to B.
- **Screen.** Scene tiles, morph %, A / B marks and ghost ticks on the rings.
- **Status.** Exists. Since branch `mvp-backlog` the physical crossfader picks up (§4 item 3, D3 as
  recommended): after a snap that leaves it more than 2 % from the morph, a fader move does nothing until
  the fader comes within 2 % of the morph or crosses it; the first ignored move toasts "Crossfader: move to
  100% to take over", and a pending snap stays pending (`engine.cpp` Cmd::Crossfader b = 1, `snap_xfade`).
  The screen's fader and a scene recall are snaps. The view carries `fader_pos` and `fader_held_off` for
  the scene card's ghost cap, which is not drawn yet.

### 2.8 Mutes and solos

- **Hands.** The assign row with MUTE (default) or SOLO selected: press = flip at the launch line; press again
  before the line = cancel (`step_map.cpp assign_flip`, `engine.cpp queue_flip`). Hold MUTE / SOLO = peek.
- **Screen.** Amber M / S with the count on the chip; at the line a ring and a line flash on the lane, a toast
  when the lane is not on screen ("HAT CL MUTED AT BAR 16").
- **LEDs.** A pending flip alternates between now and the target on the eighths, so the row says "changes at
  the line" without the screen (`feedback.cpp`).
- **Status.** Exists. Hold DELETE + MUTE unmutes every track at the launch line, DELETE + SOLO clears every
  solo (`step_map.cpp` Act::ClearMutes, since branch `mvp-backlog`); the assign row keeps its function.

### 2.9 Fills and beat repeat

- **Hands.** LAUNCH 3 = FILL while held, SHIFT + LAUNCH 3 latches; LAUNCH 6-8 = beat repeat 1/8, 1/16, 1/32
  while held, pad pressure sets its level.
- **Status.** Exists.

### 2.10 Tempo moves

- **Hands.** TAP TEMPO: the second tap within 2 s already sets the tempo (`engine.cpp tap`); hold TAP TEMPO +
  jog (SHIFT = 0.1 BPM) or + Q1; SHIFT + TAP TEMPO = the tempo page with the click.
- **Screen.** The BPM pops and turns amber; the change since the gesture began shows for 1.5 s.
- **Status.** Exists. Gaps: a tempo change is not undoable and there is no way back to the project's saved
  tempo; two stray taps change the tempo; no tempo ramp over bars.

### 2.11 Live recording and overdub

- **Hands.** REC starts in OVERDUB by default. It keeps untouched steps. Playing into an occupied step can
  replace its notes, and notes struck together can form a chord. Choose REPLACE from Record settings to clear
  the target clip as the playhead passes for one cycle. The pass then switches to OVERDUB. A track or clip
  change during that cycle switches to OVERDUB immediately. REC again, STOP or a project change ends the pass.
  SHIFT + REC = the record page (Q1 QUANTIZE, Q2 COUNT-IN, Q3 REC MODE, Q4 RECORD TO, Q5 LENGTH, Q6 MOTION
  RES; Q7 SWING GRID and Q8 the track's SWING share, SQ11). DELETE + a held key erases that note as it passes.
  In the drum-column layout, each held column erases the steps of its own track until the pad is released.
- **Performance capture** (LV34, the owner's steer of 2026-12-12: knob moves belong to the step sequencer).
  While a pass records and plays, a turned Q-Link on the track page writes a lock on every step the playhead
  passes, trig or not; a step with locks and no trig moves the sound that rings at its line, until the next
  trig (the trigless lock of Elektron's sequencers, reviewer knowledge, not a source). The PERFORM macros, the
  MASTER knobs (FILTER, COMP, DELAY TIME and FB, REVERB SIZE and TONE, WARMTH, LOW, MID, HIGH; not VOLUME or
  SWING) and the performance effect have no step, so they go into the pattern's motion lanes, a point every
  1/16, 1/32 or 1/64 (Q6 MOTION RES). Held, a Q-Link records until let go; a source without touch until it
  rests a quarter second. The knob's own value stays where it was; the recorded move plays over it and the
  knob has the parameter back after it. A performance effect played by hand wins over a recorded one.
- **Clearing.** DELETE + touch a Q-Link: that knob's recorded moves in this pattern (track page: its locks
  on the selected track; MASTER: its lane; PERFORM: the macro's lane, and with none recorded the macro's
  targets, as before). DELETE + REC: every recorded move of the page (track page: all the selected track's
  locks; MASTER or PERFORM: every lane). SHIFT + touch while recording still erases one knob's locks as the
  playhead passes. Each clear is one undo step; pattern clear and copy take the lanes along.
- **CAPTURE of what was played** (LV36, review WM11; `engine/record.cpp`, `test_engine_played`). While the
  transport plays and REC is off, KERN keeps the notes played on the keys, the drum pads, the ARP (its notes,
  not the keys) and note repeat. COPY + REC writes those of the playing pattern into it: from the bar line
  before the first note, 1, 2, 4 or 8 bars (the last 8 at most), placed as REC places them (the record
  quantize, the track's swing and speed), with the held lengths, added to what is there. A track shorter than
  the take is lengthened to it, its steps repeating into the new bars, so it plays on as before; a track holds
  64 steps, so a 2X track takes the last 2 bars and a 1X track the last 4. One undo step; a second COPY + REC
  adds nothing. Stopped, CAPTURE still has what was played before STOP; PLAY from the top, STOP twice and a
  project load start over; with REC on it does nothing (the notes go in as played). MPC and later Force
  firmware have retrospective recording (reviewer knowledge; the v1.0 guide has none [V:S14]).
- **Screen.** Red badge in place of the mode pill (REPLACE n / OVERDUB / COUNT-IN n / ERASE), red line along the top,
  and the destination track. ERASE names the tracks it is editing even when RECORD TO points elsewhere.
  written steps marked; Q-Link moves recorded as locks get a red REC tag. EngineView v30 carries the lanes
  (`motion_lanes`, `rec_lanes`, `lanes_heard`, `lane_value`); a MASTER knob playing a recorded move has
  `locked_here` set. Drawing them is the design thread's.
- **Status.** Exists; a pass is one undo step (`engine/record.cpp`, `engine/capture.cpp`, `core/motion.hpp`,
  tests `test_engine_record`, `test_engine_capture`). UNDO restores the recording pass in one press. Physical
  Force verification is pending. Open: knob moves captured
  without arming REC (CAPTURE keeps notes only).

### 2.12 From one song or project to the next

- **Within a project**: patterns and the chain carry several songs; 16 patterns per project limit it to a
  few short songs, and the tracks' sounds are per project, not per pattern. Since 2026-12-13 a project has
  128 patterns (SQ3) and a kit per pattern bank (SQ10, [21](21-kits-and-sections.md)): each song's banks play
  its own sounds, swapped at the pattern's line with the send tails ringing on.
- **Hands, to another project**: MENU, jog, push (or the pad twice); with unsaved edits once more.
- **What happens.** The storage thread reads the file while the old project keeps playing; when it is read,
  the engine fades out over 20 ms, swaps, and fades in (`storage_engine.cpp switch_fade`, `kSwitchFadeS`). The
  transport keeps running; the new project starts its current pattern at that moment, not at a line; its
  tempo replaces the old at once; queued patterns, pending mutes, the chain position and the undo history are
  dropped; reverb and delay tails are cut by the fade. The moment depends on the card read [A69]. The pads go
  back to the previous mode.
- **Status.** Partial. The audio does not stop, which is the hard part, and the double buffer it uses
  (`live_` / `storage_` in `engine/engine.hpp`) is what a quantized switch needs. Missing: a switch at the
  launch line, a NEXT that names the coming project, and a way back from a wrong load.

### 2.13 Ending

- **Hands.** STOP ALL: every track stops at the launch line, the transport runs on (the Force's "Stop All
  Clips" [V:S14 p.9, p.14]); a pattern tap restarts at the line. STOP stops at once; STOP again = all notes
  off, arps off, playhead to the top. SAVE.
- **LEDs.** STOP ALL blinks on the eighths while it waits, steady when everything is stopped.
- **Screen.** The quantize chip pulses harder while STOP ALL waits; "Saved NAME" toast.
- **Status.** Exists. STOP ALL pressed again while it waits cancels it, with the toast "Stop all
  cancelled" (`step_map.cpp` Act::StopAll sends `a = 0`; D6 as recommended, since branch `mvp-backlog`).
  Gap: the strip prompt does not name the cancel yet (§4 item 6).

### 2.14 Power-off

- **Hands.** Hold the power button for 1.5 s (RV6, decided 2026-12-12; a shorter press is ignored, so a bump
  mid-set does nothing).
- **What happens.** Since bfdde9a, kern-engine watches every input device that reports KEY_POWER
  (`platform/force/power_key.cpp`): held 1.5 s, it stops the audio, writes an exit autosave and exits with
  status 10, and `kern-launch` syncs, unmounts the card and powers off (`launch/kern-launch.sh`). This path
  has not run on the device yet. Akai's own service handles only the emergency long press, which is assumed to
  cut power without a signal to KERN [A67]: the next start opens the last saved project, and if there were
  unsaved edits it offers the newest autosave (MENU blinks, PROJECTS shows the banner). At most 120 s of edits
  are lost then. Saves are atomic through a temporary file and a `.bak` [A33].
- **Status.** Partial: power-off and recovery exist in code; nothing on screen confirms "saved, switching
  off".

## 3. Mistakes and recovery

| Mistake | Recovery today | Proposed |
|---|---|---|
| Wrong pattern queued | Tap the queued pad again, or the playing one (cancels); SHIFT + tap the right one now | Same gesture, made visible: the strip prompt while a pattern waits ("tap A2 again to cancel"), a cancel receipt on NEXT and a toast (§4 item 6) |
| Wrong chain jump | Tap the right slot; DELETE + slot | As today; CHAIN already pulses the jump |
| Accidental mute or solo | Press the track again before the line (cancels), or after it (flips back at the next line); DELETE + MUTE / SOLO clears every mute / solo at the line | As today |
| DELETE + pattern or track, by mistake | The first press only arms; the second within 3 s clears ("Pattern A4 cleared: UNDO restores"); UNDO (one step), whose toast names what came back ("Undo: clear pattern A4", since `mvp-backlog2`) | As today |
| Wrong knob turn on a live sound | UNDO, one step per turn (`core/undo.cpp`); a scene recall if a scene holds the parameter; SHIFT + touch = back to the value as last saved or loaded (D4, since `mvp-backlog2`; G9 changed) | As today |
| Crossfader bumped after a scene snap | Nothing happens: the fader picks up (§4 item 3) | As today |
| Stuck notes, latched arp, runaway feedback | STOP, STOP (or SHIFT + STOP): the panic (LV33, `kern/engine/panic.cpp`). All notes off, CC 123 and CC 120 on all 16 MIDI channels, arps and note repeats off, the delay and reverb tails faded out in 5.8 ms and their lines cleared, perf FX that feed them let go, to the top. Stops the music | As today; it is the Force's gesture [V:S14 p.9-10]. Mid-song, SHIFT + STOP ALL is the same panic with the music playing on: the next trigs play, the looper stays, a gap of about 12 ms in the master (the owner's choice, 2026-12-12; also the panic while a MIDI clock is followed, where STOP is refused) |
| Tempo bumped | UNDO, one step per tempo gesture; SHIFT + touch the tempo knob = the saved tempo (D5, D4, since `mvp-backlog2`); or hold TAP TEMPO + jog back, by ear | As today |
| Launch quantize changed by SHIFT + track select | SHIFT + the right track select; the chip and a toast show it | As today |
| REC by mistake | REC again (out), UNDO (the whole pass) | As today |
| kern-ui crashes | `kern-launch` restarts it within about 0.2 s; audio continues (`launch/kern-launch.sh`) | As today |
| kern-engine crashes | `kern-launch` restarts it within about 1 s with `--restarted`: the newest autosave reopens by itself, as [02 §11](02-architecture.md#11-failure-handling) says, tempo, pattern, launch quantization, mutes and solos carry over, stopped; PLAY blinks and resumes (D7, since `mvp-backlog2`; how long it takes on the device [A70]). With MENU > SETTINGS > SYSTEM > RESUME on NEXT BAR (off by default; LV32), an engine that was playing starts again by itself from its first bar line as soon as its audio runs, on the pattern it was playing; not with MIDI clock FOLLOW on, where the other device starts it. The phase against the room is not kept: the crashed engine's position carries no wall clock, so the beat returns on the one, not where it would have been (LV32b) If it crashes again within 120 s it starts once more without `--restarted`: the project's saved file opens and the autosave is only offered, since the autosave may be what crashes it (review IO-5). A third crash within 120 s of the last ends KERN, and the starter's `ExecStopPost` starts MPC (`spikes/starter/data-kern/kern-boot.sh`, untested) | As today |
| Power lost | Next boot: saved project, autosave offered | As today, plus the start card (§4 item 10) |
| Wrong project loaded | UNDO right after the load swaps the previous project back, unsaved edits included; playing, at the launch line, and UNDO again while it waits cancels (D1, since `mvp-backlog2`). After an edit UNDO takes back, a save or an autosave: MENU, load the previous one, its saved state only | As today |
| Card pulled | Playback continues, saving waits [A34]; untested | As designed in [02 §8](02-architecture.md#8-storage-and-projects) |

## 4. Gaps, ranked by how much they hurt in a set

Ranked by what the audience hears first, then by how often it happens. "Now" = changes to STEP in the MVP;
"later" = belongs to a later milestone.

1. **Project change mid-set is a cut at an unpredictable moment.** The new project starts when the card
   read ends, mid-bar, tempo jumping, tails cut; a wrong load cannot be taken back.
   *Gesture*: as today (MENU, jog, push or pad twice), but a load while playing is *queued*: the engine reads
   the project into its second buffer and swaps at the next launch line (1 bar by default), with the new
   project's tempo. MENU then returns to the previous mode, so the hands are back on the pads while it waits.
   Pressing the queued project again, or the open one, cancels (the same rule as patterns). SHIFT + push = now
   (today's behaviour). UNDO before the first edit swaps back to the previous project as it was, unsaved edits
   included (the old project is still in `storage_` after the swap).
   *Feedback*: NOW / NEXT reads "NEXT PROJECT · BROKEN BEAT · 128 BPM · AT BAR 33" with the countdown ring;
   the header's project name turns amber; the MENU LED pulses on the beat; on the pads the project's pad
   pulses (MENU) and, back in the previous mode, the quantize chip counts it. The OLEDs keep the track page.
   *Where*: now. MVP thread: `engine/storage_engine.cpp` (hold the swap until the line, cancel, swap back),
   `engine/storage.cpp` (keep the previous project's unsaved edits reachable), `menu.cpp`, `step_map.cpp`
   (UNDO after a load). Design thread: `header.cpp` (project name), `hints.cpp`; `perform.cpp` for NEXT.
   Needs an EngineView field for the queued project. **Owner: D1.**
   *Done on branch `mvp-backlog2`* (D1 as decided; engine and control map, §2.12): the load at the line,
   its cancel, SHIFT + push = now, UNDO's swap back (at the line while playing; UNDO again cancels it), the
   MENU LED and the project's pad pulsing; the fields `proj_queued*`, `proj_undo_back`, `proj_back_name`.
   Open: NOW / NEXT, the header's amber name and the prompt (design thread).
2. **DELETE + pattern or track clears at once, the playing pattern too.** One slip silences the set.
   08 §3 asks for a second press or a hold for destructive actions on more than one object
   ([08 §3](08-interaction-model.md#3-the-control-grammar)); the code clears at once.
   *Gesture*: hold DELETE, press the pattern pad (CLIP) or track select: armed; press it again within 3 s:
   cleared. Steps stay one press.
   *Feedback*: the armed pad flashes red fast (as MENU's armed load does); the strip prompt "DELETE A1 INTRO
   · press A1 again to clear · it is playing"; after the clear, the receipt and a toast; UNDO's toast names
   what came back ("UNDO · CLEAR PATTERN A1").
   *Where*: now. MVP thread: `step_map.cpp` (PatternClear, TrackClear, NavDelete when the chain pad clears the
   chain), `feedback.cpp`, the undo toast in `engine/engine.cpp`. Design thread: `hints.cpp` (an armed row),
   `feedback_fx.cpp`. **Owner: D2.**
   *Done on branch `mvp-backlog`* as recommended: pattern pad (CLIP), track select and the chain pad
   (NAVIGATE row 8 pad 1) arm on the first press and clear on the second within 3 s with DELETE held;
   another target re-arms, releasing DELETE drops the arm; the armed pad flashes red fast, a track's
   select LED blinks; the strip prompt reads "DELETE GROOVE · press it again to clear · IT IS PLAYING"
   (`SurfaceView.del_armed`, a hook in `hints.cpp`); the engine toasts "Pattern A4 cleared: UNDO
   restores". *Since `mvp-backlog2`* every undo group carries a label (`core/undo.hpp UndoLabel`) and
   UNDO's toast names what came back: "Undo: clear pattern A4", "Undo: T5 CUTOFF 420Hz", "Redo: copy to
   track 3". Open: the receipt in `feedback_fx.cpp`.
3. **The crossfader jumps after a scene snap.** *Gesture*: none new; the fader picks up: after a snap (or a
   project load) a fader move has no effect until it crosses the current morph value. *Feedback*: the
   screen's crossfader shows the physical position as a hollow ghost cap with a line to the morph value
   until it picks up; the scene tile reads "MOVE FADER TO 100 % TO TAKE OVER". *Where*: now. MVP thread:
   `step_map.cpp` (Act::Crossfade) or `engine.cpp` (Cmd::Crossfader), plus the fader position in a view
   field; design thread: `perform.cpp` scene card. **Owner: D3.** *Engine part done on branch
   `mvp-backlog`* as recommended (§2.7), with a 2 % catch window [A71]; the ghost cap and the scene tile's
   text are open (design thread, from `EngineView.fader_pos`, `fader_held_off`).
4. **The OLEDs trail the hands by up to 1 s.** The code caps OLED traffic at 8 frames per second for all
   eight displays since bfdde9a (`surface/force_map.hpp kOledFramesPerSec`; it was 4), so a bank or mode
   change takes 1 s to reach the last knob; for that time a knob's label is wrong. The `budget` run found 8
   and 16 frames per second harmless to pad input [V:S18]. *Fix*: the OLED of a touched or turned Q-Link
   first. *Where*: now. MVP thread: `surface/runtime.cpp` (order). No owner decision: it applies a measured
   result. *Done on branch `mvp-backlog`*: the OLEDs of Q-Links touched or turned in the last second go
   ahead of the rotation (`ForceOutputEncoder::prefer_oleds`), never twice in a row while another display
   is owed, so a knob that keeps changing takes about half of the budget. Not yet seen on the device.
5. **The playing pages do not say which project is open or whether it is saved.** *Fix*: the header carries
   the project name, with an amber dot while there are unsaved edits (amber: something will be lost or
   will happen, as PROJECTS uses it); a tap opens PROJECTS. SAVE's LED already says it on the panel.
   *Where*: now. Design thread: `header.cpp` (needs room: the mode pill and tabs are tight at 1280 px; the
   name can share the wordmark's place).
6. **Cancels are invisible, and STOP ALL has none.** *Gesture*: tap the queued pattern again (exists);
   STOP ALL again while it waits = cancel (new, by the same rule). *Feedback*: while anything waits for the
   line and nothing is held, the strip prompt names it and its cancel ("A2 GROOVE AT BAR 9 · tap A2 again
   to cancel", "STOP ALL AT BAR 65 · STOP ALL again to cancel"); a cancel gets a receipt (NEXT's name strikes
   through and drops, the chip's count falls) and a toast ("A2 CANCELLED · A1 PLAYS ON").
   *Where*: now. Design thread: `hints.cpp` (a "waiting" row, a state, not a press), `feedback_fx.cpp`
   (cancel = queued cleared without a landing), toasts. MVP thread: `step_map.cpp` (StopAll sends `a = 0`
   when pending). **Owner: D6** (a printed button's second press). *The cancel gesture is done on branch
   `mvp-backlog`* as recommended (§2.13); the waiting row in `hints.cpp` and the cancel receipt are open
   (design thread).
7. **Tempo has no way back.** *Gesture*: UNDO after a tempo gesture restores the tempo (one undo step per
   gesture: taps within 2 s, one hold of TAP TEMPO); on the tempo page (SHIFT + TAP TEMPO), SHIFT + touch Q1
   = the project's saved tempo. *Feedback*: the BPM pops back, toast "TEMPO 124.0 (SAVED)". *Where*: now.
   MVP thread: `engine.cpp` (tempo into `core/undo.cpp`). **Owner: D5.**
   *Done on branch `mvp-backlog2`* (§2.10): changes less than 2 s apart are one undo step, so "one hold
   of TAP TEMPO" holds only while its turns are less than 2 s apart; SHIFT + touch the tempo knob (Q1 with
   TAP TEMPO held, Q5 on the tempo page) = the saved tempo (`Cmd::RestoreTempo`). EngineView: `saved_bpm`.
8. **No reset to the sound as saved.** G9's SHIFT + touch resets a parameter to its default, which in a set
   is rarely what is wanted. *Gesture*: SHIFT + touch a Q-Link = the value saved in the project (with a step
   held: clear the lock, as today). The default stays on the screen (long press on a Q-Link cell, "reset").
   *Feedback*: the ring springs to the saved mark, the OLED shows "SAVED" as its chip for 1 s, toast "CUTOFF
   BACK TO 420 Hz". *Where*: now. MVP thread: the engine keeps a copy of the project as saved
   (`engine/storage_engine.cpp`), `step_map.cpp` (QlinkReset); design thread: `strip.cpp`, `oled_pages.cpp`.
   **Owner: D4** (changes G9).
   *Done on branch `mvp-backlog2`* (D4 as decided; G9 in [08 §3](08-interaction-model.md#3-the-control-grammar)
   updated): the engine keeps the sound as last saved or loaded (`SavedSound`: track parameters and machines,
   scenes, master, tempo; a recovered autosave keeps the file's), and SHIFT + touch sends
   `Cmd::RestoreParam` on the track bank and MIXER, `RestoreMaster` on MASTER (both banks), `RestoreTempo`
   on the tempo knob: one undo step, toast "CUTOFF back to 420Hz". A track whose machine changed since the
   save gets the machine's default ("(not saved)"); STEPS, the pattern's length, stays. `Cmd::ResetParam`
   (the default) stays for the screen's long press. EngineView: `saved_value`, `saved_default`,
   `saved_master`, `saved_master2`, `restore_seq`, `restore_kind`, `restore_track`, `restore_param`. Open:
   the ring's saved mark and the OLED's SAVED chip (design thread).
9. **After an engine crash the set restarts from the saved file, stopped.** *Fix*: within a session,
   `kern-launch` restarts the engine with a flag that reopens the newest autosave without asking and keeps
   tempo, pattern and launch quantization; the UI shows "ENGINE RESTARTED · PLAY TO RESUME" and PLAY blinks.
   It cannot keep the music running, so it is about the seconds after [A70]. *Where*: now. MVP thread:
   `launch/kern-launch.sh`, `engine/main.cpp`, `engine/storage.cpp`. **Owner: D7.**
   *Done on branch `mvp-backlog2`* (D7 as decided): `kern-launch` restarts the engine with `--restarted`;
   start-up opens the newest autosave without the offer (a new boot after a cut still asks), and the engine
   reads the crashed engine's last view from the shared-memory segment it left (`shm_read_previous`): when
   it shows the same project, tempo, pattern, launch quantization, mutes, solos and crossfader carry over.
   Stopped; PLAY blinks; toast "Engine restarted: PLAY resumes A4". What changed after the last autosave
   (at most 120 s of edits) is lost; what the view carries is not. EngineView: `engine_restarted` (until
   the transport runs), `restart_autosave`, `restart_was_playing`. Open: the screen's card (design thread);
   the restart time on the device [A70].
10. **The start says nothing.** *Fix*: a start card over PERFORM until the first press or 4 s: project name,
    saved time, tempo, launch quantization, "PLAY starts A1 INTRO"; after an unclean end it says so and
    names the autosave's time, with MENU and pad 7 the way to it (MENU blinks today). The same card answers
    §2.4's "continue or from the top" when stopped mid-pattern ("PLAY continues at 8.3 · SHIFT + PLAY from
    the top"), in the strip prompt. *Where*: now. Design thread: `overlays.cpp`, `hints.cpp`; it reads
    existing fields (`project_name`, `project_dirty`, `project_saved_time`, `recovery`, `recovery_time`).
11. **No "clear all mutes / solos".** *Gesture*: hold DELETE + MUTE = unmute every track at the line; DELETE
    + SOLO = clear every solo (G5: DELETE + target = clear). *Feedback*: the M / S badges go amber together,
    one toast. *Where*: now. MVP thread: `bindings.cpp`, `step_map.cpp`; design thread: `hints.cpp`.
    *Done on branch `mvp-backlog`* (§2.8); the SHIFT / DELETE overlay lists it from the binding table.
    *Since `mvp-backlog2`* it is one command (`Cmd::ClearMutes`) with one toast: "3 mutes clear at bar 17",
    "1 solo cleared", "No mutes to clear".
12. **No cue.** Solo-as-cue (SHIFT + MUTE / SOLO settings) needs a separate mix on outputs 3/4 and the
    headphone routing [A68]. *Where*: later: the engine's output routing first, then CLIP and LOOP, where
    pre-listening a clip or loop matters most ([30](30-clip-launch.md)).
13. **No pad boot chooser.** ADR-0007 §5-§6 describe it; with one KERN the chooser only delays the
    start by its 2 s timeout. MENU > AKAI MPC exists in code since bfdde9a (`posix/switch_mpc.cpp`, menu.cpp:
    it saves and stops the kern unit, and the starter starts MPC); it has not run on the device yet.
    *Where*: no chooser: the personalities that would have needed one were dropped on 2026-12-14.
    **Owner: D8.** *Decided as recommended*: no chooser; nothing to build.
14. **No set list across projects, no tempo ramp.** *Where*: later. A set list (an ordered list of projects
    that NAVIGATE walks, each queued at the line by item 1) is the natural next step after item 1; tempo
    ramps belong to GEN and CLIP's arrangement.
    *Set list built (LV23; engine, surface and OLEDs; host-tested, not played on the device)*:
    - *File*: `KERN-DATA/setlist.txt`, UTF-8, one project name per line in playing order, so it can be
      written on a PC. Blank lines and lines whose first non-blank character is `#` are ignored; CRLF, a
      BOM and surrounding blanks are tolerated; at most 64 names. An edit on the device rewrites it
      atomically (temporary file and rename, as a project save) with a two-line header; comments written
      on the PC do not survive that. The storage thread reads it at start-up and on Rescan
      (`core/setlist.hpp`, `engine/storage.cpp`).
    - *Position*: the entry that last opened, kept in `session.cfg` (`setpos=`), so a restart comes back
      at the same song. A change from the set list names its entry; a project opened from MENU moves the
      position to its first entry after the current one; a project outside the set leaves the position
      where it was. NEXT opens the first entry after the position whose folder is in `Projects/`; entries
      without one are shown as missing and skipped ("GONE missing: skipped"); past the last entry NEXT
      says "Set list: end".
    - *Preload*: a third `Project` buffer in the engine (about 1.8 MiB, allocated at start). While a
      song plays the storage thread reads the next entry into it (`StorageOp::Preload`), after every
      open and every change of the list; one file read, queued with the saves in the same order. NEXT
      with the entry read: no card read, the buffer swaps with `storage_` and the change waits for the
      launch line through item 1's path ("NEXT: BRAVO at bar 9"). Not read yet or failed: it is read
      first, as MENU's load. Stopped, or with SHIFT, it opens at once with the switch fade. A NEXT while
      an autosave or save is on the card follows it ("NEXT: BRAVO after the card").
    - *Cancel and UNDO*: NEXT again while it waits cancels it ("Set list cancelled") and swaps the
      buffers back, so the entry stays read (the next NEXT is again instant) and UNDO's way back stays.
      UNDO right after the change brings the previous song back at the line, as after a MENU load.
    - *Hands*: SHIFT + MENU in any mode = NEXT. MENU pad 5 = the SET LIST page: rows 2-7 the entries
      (the open one white-blended, the next one steady once read and slowly blinking while read,
      pulsing on the beat while it waits, missing ones dim red); press = point, press again = go at the
      line (SHIFT: now); the jog points, SHIFT + jog moves the pointed entry, push = go; hold DELETE + an
      entry = remove. On the PROJECT page, hold COPY + a project pad = append ("Added BRAVO to the set,
      #5"). The OLEDs list the entries around the cursor: NOW, NEXT, READY / READING / FAILED, MISSING,
      the waiting bar, and on the cursor's card what NEXT opens.
    - *Screen*: `EngineView` v25 `setlist_*` and `proj_queued_setlist`, `SurfaceView.setlist_cursor`;
      the touchscreen page is the design thread's.
    - *Not handled*: a preloaded file changed on the card afterwards (a PC edit, then Rescan) plays as it
      was read.

## 5. Decisions for the owner

| # | Decision | Recommendation | Reversal cost |
|---|---|---|---|
| D1 | A project load while playing waits for the launch line (SHIFT + push = now), takes the new tempo, and UNDO right after it swaps back | Yes. It turns the one unpredictable moment of a set into a launch like any other | Medium: engine and menu code; the gesture stays |
| D2 | DELETE + pattern pad or track select arms; a second press within 3 s clears | Yes, the second press (not a 1 s hold): it matches MENU's armed load and keeps DELETE + step one press | Low |
| D3 | The crossfader picks up after a snap instead of jumping | Yes | Low |
| D4 | SHIFT + touch a Q-Link resets to the value saved in the project, not to the default (G9 in [08 §3](08-interaction-model.md#3-the-control-grammar) changes for every personality) | Yes for track and master parameters; the default moves to the screen's long-press menu | Low in code; it is a grammar rule, so ADR-0010's rule 1 applies |
| D5 | Tempo changes are undoable, one step per gesture | Yes | Low |
| D6 | A second press of STOP ALL while it waits cancels it | Yes: the same "press again before the line" rule as patterns and mutes; the guide was not checked for this [A64] | Low |
| D7 | After an engine crash KERN reopens the autosave without asking | Yes, only within a session (a crash, not a new boot) | Low |
| D8 | No pad boot chooser; the way back to MPC is MENU > AKAI MPC (in code since bfdde9a) | Yes | Low: ADR-0007 §5's chooser is not built, since the personalities were dropped (2026-12-14) |

**Decided 2026-12-12: the owner took D1-D8 as recommended.** Built: D2, D3 and D6 on branch `mvp-backlog`
(§4 items 2, 3, 6); D1, D4, D5 and D7 on branch `mvp-backlog2` (§4 items 1, 7, 8, 9), with UNDO's toast
naming what came back and the single toast of item 11. D8 needs no code. All of it is host-tested only; none
of it has been played on the device. Each reverses at the cost in the table.

## 6. Storyboard

Seven moments, mocked in HTML on the Graphite & Light look, each with the screen and, below it, the panel:
the pads, the launch column, the LEDs that matter and the eight OLEDs. Files: `spikes/ui-look/flow/`,
rendered with `spikes/ui-look/shot.js` ([README](../../spikes/ui-look/README.md#storyboard-the-live-set-flow)).

| Frame | Moment | Gap |
|---|---|---|
| `flow-1-start` | After power-on: the start card, the project ready, what PLAY will do | 10, 5 |
| `flow-2-cancel` | A queued pattern cancelled by a second tap: the receipt and the toast | 6 |
| `flow-3-delete` | DELETE + the playing pattern, armed, waiting for the second press | 2 |
| `flow-4-saved` | A live sound pulled back: SHIFT + touch Q1 = the saved cutoff | 8 |
| `flow-5-next-project` | The next project queued at the line, mid-set | 1 |
| `flow-6-end` | STOP ALL waiting for bar 65, with its cancel; the set unsaved | 6, 5 |
| `flow-7-restart` | The engine restarted after a crash: autosave reopened, PLAY to resume | 9 |

## 7. Assumptions

New: A66 (time to the first frame), A67 (the emergency long press gives no signal), A68 (headphone cue routing), A69
(project read time), A70 (time back after an engine crash), A71 (the crossfader pickup's catch window, added with
the pickup on branch `mvp-backlog`). None is settled by this document. A01, A33, A34,
A61-A64 are cited as they stand; A53 was settled by the first boot from the card [V:S21] while this note was written.
