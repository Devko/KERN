# 08: Interaction model: using every control the Force has

Read after [02](02-architecture.md) and before [03](03-personalities.md). This document defines how KERN uses
the Force's controls: one control grammar for the whole instrument, what each physical control means, the
feedback each surface gives, and how usability is tested. [03](03-personalities.md) maps STEP's modes
onto this grammar. (KERN has no personalities since 2026-12-14; the word in older text means a mode of the one KERN.) The core rules are proposed in [ADR-0010](adr/0010-control-grammar.md).

## 1. Goals

1. **Hands on hardware first.** Every performance action and every common edit has a hardware path. Playing
   a set never requires the touchscreen.
2. **The screen adds depth, overview and what knobs cannot do**: waveforms, envelopes, curves, piano roll,
   XY fields, naming, browsing. It always shows what the hardware is doing.
3. **One grammar for every mode.** A gesture learnt in STEP means the same in NOTE, CLIP, GEN or MASTER.
   Modes differ in what the pads and Q-Links address, not in how they are used.
4. **Printed labels are honoured.** A button labelled UNDO undoes, PLAY plays, MUTE mutes, and a secondary
   label printed for SHIFT means what it says. The Force's panel is a printed manual, and MPC users' muscle
   memory is an asset. What a printed function does is read in Akai's Force User Guide [V:S14]; KERN
   deviates only with a written reason (ADR-0010 rule 2, strengthened by the owner on 2026-12-12).
5. **Always know where you are.** Every mode is visible on a button LED, on the pads' colours and in the
   screen's header. No hidden state; MENU or MATRIX always leads home.
6. **Fast.** A pad hit sounds within the audio latency target; every LED, OLED and screen change follows its
   cause within one screen frame ([§8](#8-feedback-and-latency-targets)).

## 2. The control inventory

Controls the Force has, with what is confirmed of their MIDI messages ([01 §5](01-target-platform.md#5-surface-usb-midi)):

| Group | Controls | MIDI known |
|---|---|---|
| Pad matrix | 64 RGB pads, 8 x 8, velocity | Colours, notes, order and pressure [V:S18] |
| Launch column | 8 buttons right of the matrix | [V:S18] |
| Track rows | A row of 8 track buttons below the matrix whose function MUTE, SOLO, REC ARM or CLIP STOP selects, and a row of 8 track select buttons. Printed SHIFT labels: launch quantization values on the track select row, Oct– / Oct+ and default clip length on the assign row [A63]. Both rows light in colour like pads: KERN shows the selected track bright on the select row and muted (orange), soloed (blue) and audible (green) tracks on the assign row (BACKLOG UI14) | [V:S18]: the row directly below the pads sends 0x60-0x67, the next 0x29-0x30; both are RGB and take the pads' colour message as pads 72-79 and 64-71 (check 12); which printed row is which, and their SHIFT labels: photo check [A63] |
| Q-Links | 8 endless, touch-sensitive encoders, each with a 128x32 OLED | Touch and turn (absolute CCs) [V:S18]; OLED bitmaps as a bit stream of page bytes [V:S18] |
| Mode buttons | NAVIGATE, KNOBS, MENU, MATRIX, NOTE, MASTER, CLIP, MIXER, STEP SEQ, ARP; LAUNCH, a pad-mode button separate from MATRIX [A62]. No XYFX button: the owner found none when prompted for it [V:S18]; the Force guide opens XYFX with SHIFT + NAVIGATE [V:S14 p.9], which the panel's print is to confirm [A61] | [V:S18] |
| Edit buttons | UNDO, DELETE, COPY, SELECT, EDIT, SHIFT | [V:S18] |
| Tempo | TAP TEMPO. No METRONOME button: none was found [V:S18], and the guide's panel overview lists none [V:S14 p.9-10] | [V:S18] |
| Transport | PLAY, STOP, REC, STOP ALL. No OVERDUB button: none was found [V:S18], and the guide lists none [V:S14 p.9-10]; the Force sets overdub in the record settings (SHIFT + REC) | [V:S18] |
| Navigation | Jog wheel with push; cursor arrows | [V:S18] |
| Crossfader | One fader | [V:S18] |
| Other buttons | LOAD, SAVE, ASSIGN A, ASSIGN B, – / + [A62]. With LAUNCH these are seven, as many as the further buttons M1 measured | LAUNCH 0x74, LOAD 0x23, SAVE 0x24, ASSIGN A 0x7B, ASSIGN B 0x7C, – 0x37, + 0x36 [V:S18] |
| Touchscreen | 7 inches, 1280x800 landscape (a portrait 800x1280 panel, rotated), multitouch | [V:S12 "DRM and display", "Input"]; ranges 0-2048, 10 slots [V:S19] |
| Analog knobs | Master and headphone volume: analog, not reported over MIDI. A cue-mix knob [A62] | Volume knobs [V:S18]; the cue-mix knob was not tried |

M1 produces the definitive inventory: a mapping session in which every control is pressed, turned and
touched with a dump running, checked against a photo of the owner's panel. The photo also settles the
printed SHIFT labels that §4 relies on (A61-A63).

## 3. The control grammar

Ten rules, the same in every mode.

| # | Gesture | Meaning | Example |
|---|---|---|---|
| G1 | **Hold a target, turn a Q-Link** | Edit that target's parameter. On a step: a parameter lock. On a track, clip, part or voice: its own value. Release returns the Q-Links to the page | Hold step 5, turn FILTER: lock the cutoff on step 5 |
| G2 | **Tap a mode button** | Latch that mode | Tap MIXER: mixer stays |
| G3 | **Hold a mode button** | Peek: the mode is active while held, the previous mode returns on release | Hold MUTE, tap tracks, release: back to the assign row's previous function |
| G4 | **SHIFT + control** | The control's secondary function: the one printed on the panel, else the one the Force guide gives [V:S14 p.9-10], else KERN's. Holding SHIFT shows an overlay on the screen of every secondary function on the current page | SHIFT + UNDO = redo |
| G5 | **Hold DELETE, press a target** | Clear the target; the pad flashes red. Undoable. A target with nothing to clear does nothing, never its plain action (the owner, 2026-12-13; the same for COPY) | DELETE + pattern pad |
| G6 | **Hold COPY, press source, press destinations** | Copy; more destinations while COPY is held | COPY + step 1 + steps 5, 9, 13 |
| G7 | **Hold SELECT, press a target** | Select without sounding or launching; the Q-Links follow the selection | SELECT + pad: choose a voice silently |
| G8 | **EDIT** | Tap: open the selected object's editor on the screen (waveform, envelope, piano roll); EDIT again or any mode button closes it (the owner, 2026-12-13: an editor left open over NAVIGATE, MATRIX and CLIP was not intuitive). Hold EDIT and press a target: that target's editor or settings, as the Force edits a track with EDIT held [V:S14 p.9] | Select a clip, EDIT: piano roll. Hold EDIT, press track select 3: track 3's settings |
| G9 | **Touch a Q-Link** | Show its parameter (OLED highlights, the screen focuses it) without changing it. SHIFT + touch returns it to the value saved in the project, as last saved or loaded (the machine's default when the track's machine changed since the save; [11 §5](11-live-set-flow.md#5-decisions-for-the-owner) D4, decided 2026-12-12); the default itself is on the screen's long press. It acts when the knob is let go without a turn: every turn begins with a touch, and SHIFT + touch + turn is G10's fine turn ([key binding review](../reviews/2026-12-13-key-binding-review.md) B1) | Touch knob 3: the screen scrolls to the filter |
| G10 | **SHIFT + turn** | Fine adjustment (one tenth of the step size). Fast turns accelerate | |

Further rules:

- **Destructive actions** on more than one object (clear a bank, delete a project) need a second press or a
  hold of one second, and are undoable. UNDO history spans every edit, in the engine, up to 256 steps.
- **SHIFT + a mode button opens that mode's settings** (Q-Links first, screen second), as the Force does
  for NOTE, STEP SEQ, ARP and LAUNCH [V:S14 p.9-10]. Holding a mode button stays a peek (G3).
- **No mode is deeper than two steps from MATRIX.** MENU from anywhere opens the menu; MENU again closes it.
- **Gestures that hold a target time out never**: holding is explicit, releasing is explicit.
- **Pads never change meaning while held**: a mode change during a hold applies after release.

## 4. Global assignments

Fixed in every mode, so nothing has to be relearnt.

| Control | Press | With SHIFT | Hold |
|---|---|---|---|
| PLAY | Start or continue | Start from the top | |
| STOP | Stop at once. A second press while stopped is the panic (the Force: STOP twice stops all sound [V:S14 p.9-10]; KERN: [BACKLOG](../BACKLOG.md) LV33, `kern/engine/panic.cpp`): all notes off, arps and note repeats off, playhead to the top, and what rings on stops. The send returns (delay, delay freeze, chorus, reverb) fade out over 5.8 ms and stay muted while their lines are cleared, at most 256 KiB a block; the master dips for 11.6 ms while its filters and the insert chains' are reset; perf FX that feed the sends, add noise or hold the tape stop let go, as do the XY pad and the beat repeat; a looper loop is kept at mix 0; CC 123 and CC 120 go out on all 16 MIDI channels. Toast "PANIC: notes off, tails cleared". Sounds, patterns, mutes, tempo and saved values do not change | The same panic, from playing or stopped | |
| STOP ALL | Stop every track's pattern or clip at the next launch quantization point; the transport keeps running (the Force's "Stop All Clips" [V:S14 p.9, p.14]). A second press while it waits cancels it ([11 §5](11-live-set-flow.md#5-decisions-for-the-owner) D6, as recommended; the guide was not checked for this [A64]) | The panic that keeps playing (LV33, the owner's choice 2026-12-12): STOP twice's panic (notes, arps, MIDI out, send tails and the perf FX that feed them) while the transport, the playhead and the looper go on; it also works while a MIDI clock is followed, where STOP is refused. The guide's SHIFT label for STOP ALL was not checked; a printed function would win (ADR-0010 rule 2) [A64] | |
| REC | Arm live record into the current pattern or clip | Record settings (count-in, quantize, length, overdub or play after recording: the Force's "Record To") [V:S14 p.9-10, p.33-34] | KERN: COPY + REC = CAPTURE, the notes just played with REC off into the pattern ([11 §2.11](11-live-set-flow.md#211-live-recording-and-overdub)); DELETE + REC clears recorded moves |
| TAP TEMPO | Tap | Tempo page on the Q-Links (the Force: tempo window [V:S14 p.9-10]), with the click on or off and its settings; in KERN STEP also MIDI clock, CLICK OUT and TEMPO GLIDE (LV29) | Jog (in KERN STEP also Q-Link 1) changes tempo while held, 1 BPM a detent, SHIFT 0.1; a press used so is no tap, the next press starts a new tap series |
| UNDO | Undo; while a MUTATE or GEN candidate plays, REVERT ([20 §2](20-mutate-gen.md#2-the-candidate-hear-first-then-keep-or-revert)) | Redo | |
| EDIT | Editor of the selected object (G8) | | Held + target: the target's editor or settings (G8); held + track select: track settings on the screen [V:S14 p.9] |
| MENU | Menu: project, settings (pad 3: row 2 the sections, Q-Link n row n, jog and push, [23 §4](23-settings.md#4-controls)), switch to Akai MPC, the set list (pad 5: the entries on the pads; COPY + a project pad on the project page adds it); on the screen the pages are a row of tabs (PROJECTS, SET LIST, SETTINGS, FIND, each with its pad printed on it) that a touch presses as the pad ([UI36](../BACKLOG.md)) | The next song of the set list at the launch line; again while it waits: cancel ([11 §4](11-live-set-flow.md#4-gaps-ranked-by-how-much-they-hurt-in-a-set) item 14) | |
| MASTER | Q-Links address the master: level, master FX, swing, tempo; KNOBS flips to a second bank (in KERN STEP: WARMTH, the master saturation). Hold DELETE + MASTER: RESET PERFORM ([below](#4-global-assignments), LV30). RESAMPLE's page open: pad 23 (row 3, column 7) RESAMPLE, pad 24 drops the take ([22 §3](22-resample.md#3-controls)) | RESAMPLE's page (latched): SOURCE, LENGTH, START, the input's level, the take on the Q-Links; pads 23-24 RESAMPLE and DROP ([22 §3](22-resample.md#3-controls)), unless the panel prints a SHIFT function [A86] | Peek |
| MIXER | Mixer: Q-Links are track levels (KNOBS cycles level, pan, send A, send B) | Per-voice mixer where a track has voices (the Force: per-pad mixer on drum tracks [V:S14 p.9]); KERN STEP has none, so SHIFT + MIXER acts as MIXER | Peek |
| KNOBS | Next Q-Link bank of the current page | Q-Link assignment (the Force: assignment editor [V:S14 p.10]); in KERN the project's PERFORM bank ([10 §2.6](10-force-workflow-study.md#26-q-links)) | Bank overview on the screen; touching Q-Link n picks bank n (this replaces "previous bank") |
| NAVIGATE | Overview: the screen zooms out to the whole project; the pads show it | XYFX: the XY field on the pads and the screen, as the Force guide has it [V:S14 p.9, p.111]; there is no XYFX button [V:S18]; the panel's print [A61] | Peek |
| NOTE, STEP SEQ, LAUNCH [A62] | Latch the mode (G2) | The mode's settings, Q-Links first [V:S14 p.9-10]; NOTE's Q-Link 8 is its pad LAYOUT, KEYS or DRUMS ([§6](#6-pads), LV31). KERN STEP: LAUNCH acts as CLIP and has no settings page of its own, so SHIFT + LAUNCH acts as LAUNCH | Peek (G3) |
| CLIP | Latch the mode (G2) | Settings of the selected track, as hold EDIT + track select (the Force: track edit [V:S14 p.9-10]) | Peek (G3) |
| ARP | Arpeggiator on or off for the selected track | Arpeggiator settings on the Q-Links (latched) [V:S14 p.10, p.72] | Arpeggiator settings while held |
| MUTE, SOLO, REC ARM, CLIP STOP | Function of the track assign row. KERN STEP: hold DELETE + MUTE or SOLO clears every mute or solo at the launch line | MUTE, SOLO: mute and solo settings, among them solo as cue (the Force: mixer configuration [V:S14 p.9, p.32]). Not built in KERN STEP: SHIFT + MUTE / SOLO acts as MUTE / SOLO ([review](../reviews/2026-12-13-control-bindings-review.md) R7) | Peek (G3) |
| Track assign row | The function MUTE, SOLO, REC ARM or CLIP STOP selects | The printed secondary labels: Oct– / Oct+ (octave of the keys) and default clip length, following [A63]; which button carries which value is read from the panel's photo. Until then unbound (`open_map.hpp` kBindOtherRowShift): SHIFT + the row acts as the row | |
| Track select row | Select track; Q-Links follow | Launch quantization: each button sets the value printed under it, none, 8, 4, 2, 1 bars, 1/4, 1/8, 1/16 [V:S14 p.9, p.106], following [A63] | Hold + Q-Link = G1 on the track. With EDIT held: track settings |
| ASSIGN A, ASSIGN B [A62] | The Force: held + track button puts the track on that side of the crossfader [V:S14 p.9, p.16]. KERN STEP: scene A / B, as LAUNCH 4 / 5 (tap = at the launch line; EDIT + = capture, DELETE + = clear) | The Force: clear the side [V:S14 p.9, p.16]. KERN STEP: the scene now, as SHIFT + LAUNCH 4 / 5 (the owner, 2026-12-13: one SHIFT gesture on the same scene buttons, never a wipe) | Held + Q-Link: edit the scene |
| – / + [A62] | The selected track's previous / next preset, loaded at once, one undo step for presses in a row ([13 §5](13-presets.md#5-controls)) | The first preset of the previous / next category | |
| LOAD, SAVE | LOAD: the project list (MENU). SAVE: save the project | SHIFT + LOAD: the preset browser: the jog loads each preset it lands on, jog push or LOAD keeps, a mode button cancels to the sound as it was, SAVE saves the sound as a user preset ([13 §5](13-presets.md#5-controls)); while it is open the pads are the machine browser, row 1 FAV, RECENT and the 6 categories, rows 2-8 the machines (tap takes one, SHIFT + tap stars it), and SHIFT + jog push stars the preset ([14 §7](14-machines.md#7-finding-a-machine-live)). SHIFT + SAVE: save as | |
| Jog | Move the focus or scroll the focused list. KERN STEP: the previous / next track, or after a touch on the screen that value (UI19: the Q-Link it sits on, for 6 s or until the page, track or mode changes); in MENU the project list; in the preset browser the presets (SHIFT: categories); with TAP TEMPO held the tempo, with steps held their micro-timing, with a pattern held (CLIP, NAVIGATE) its colour | Fine (KERN STEP: only for the tempo) | Push = enter or confirm (KERN STEP: in MENU (on SETTINGS: the next value, or arm and confirm an action) and the preset browser; KEEP a MUTATE or GEN candidate ([20](20-mutate-gen.md)); ends the value the jog edits (UI19); elsewhere nothing) |
| Arrows | Move the matrix viewport (bank of 8 tracks or scenes, page of steps). KERN STEP: LEFT / RIGHT the bank of 8 tracks; UP / DOWN the keys' octave where keys are on the pads (STEP SEQ, NOTE's keys layout; nowhere else, so it never moves unseen); MATRIX: LEFT / RIGHT the window of 8 steps, UP / DOWN the track bank; CLIP: UP / DOWN the pattern bank (16 a bank); NAVIGATE: LEFT / RIGHT the same pattern bank, UP / DOWN chain slots 1-32 / 33-64; a beat repeat held: LEFT / RIGHT its rate | Jump to the first or last bank, window or page; past the last track bank: add a bank; keys: the root | |
| Crossfader | Morph A to B; what A and B are (scenes, or tracks put on a side, [37](37-crossfader-cue.md)) is always shown on the screen | | |

**Launch quantization** is a project setting, one of the eight printed values (owner, 2026-12-12; ADR-0010).
It times pattern and clip launches, scene launches (in KERN STEP: a scene tap snaps the crossfader to
scene A or B at the line; SHIFT + tap at once), STOP ALL, and quantized mutes and solos from the assign row
and the screen alike; a clip may override it (clips, [30](30-clip-launch.md)). "None" acts at once. The header shows it
next to the tempo ([§7](#7-the-touchscreen)). It replaces a separate mute quantize setting.

**Steps, patterns, speed (KERN STEP, SQ3 / SQ4).** A track has up to 64 steps and a project 128 patterns
(16 letters A-P of 8). The 32 STEP SEQ pads show one page: LAUNCH 1 = steps 1-32, LAUNCH 2 = 33-64 (the
lit one is the page shown; hold it + a step = the track's length on that page, up to 64). MATRIX's arrows
walk eight windows of 8 steps. The 128 patterns are 8 banks of 16 (A-B, C-D .. O-P). CLIP's columns 1-2
show one bank, a letter a column (see the live layout below); UP / DOWN step through the banks (SHIFT: first
or last), and the arrow lit full points towards the bank of the playing (or queued) pattern. NAVIGATE's
chain pads show the same bank; LEFT / RIGHT step through it there. Each track has a SPEED (1/4X, 1/2X, 1X, 2X) and a PLAY mode
(FWD, REV, PING, RND) per pattern, on the step settings page (SHIFT + STEP SEQ, held NOTE or SHIFT + NOTE):
Q-Link 6 SPEED, Q-Link 7 PLAY, two detents a value, one undo step a turn. No Force label is printed for
either (ADR-0010: printed labels first, then the settings page the mode's SHIFT opens). The speeds keep the
global clock: a track's step is counted from the sixteenths since the pattern started, so MIDI clock, rolls
and launch quantization are unchanged, and a pattern is as long as its longest track in time (16 steps at
1/4X are 4 bars; at most 16 bars). Opened by SHIFT + STEP SEQ, Q-Link 5 is BARS
(WM14, `kern/core/bars.hpp`): 1, 2, 4, 8 or 16 bars, setting the steps and the speed together (the track's
own speed while the bars fit in 64 steps, else the next slower one: 8 bars are 64 steps at 1/2X); longer
copies the cycle into the new bars, a slower grid keeps each trig at its time through MICRO or merges it
(a toast counts them). SHIFT + NOTE keeps PRESSURE there.

**Kits and song sections (SQ10, SQ7; [21](21-kits-and-sections.md), 2026-12-13).** A pattern pad held (CLIP
or NAVIGATE) + Q-Link 1 turns the kit its bank (A-P) plays, two detents a kit; a kit no bank plays yet
starts as a copy. On NAVIGATE a chain slot (rows 1-4) held + the Q-Links edits that slot's section: Q1 REPEAT,
Q2 SCN A, Q3 SCN B, Q4 MORPH, Q5 ENERGY, Q6 TEMPO, Q7 TRANSP, Q8 MUTES (fully left: KEEP); EDIT + slot stores
the state now (G8's EDIT + target = its settings). A pattern pad pressed while a slot is held puts that pattern in the slot (it replaces the slot's pattern and keeps its
section; more taps replace again); with COPY held too it goes in before the slot instead, and the next one before the
same slot; a held empty slot takes the patterns tapped onto the end of the chain, one after the other (SQ18). A slot tap
still jumps at the pattern's end, on release, unless a Q-Link was turned or a pattern was tapped; SHIFT + slot jumps now on the press. These are held-target gestures (G1); no Force
label is printed for them. On NAVIGATE LAUNCH 1 turns the chain on and off; SHIFT + LAUNCH 1 steps its END: LOOP (back to slot 1), LAST (the last slot's pattern goes on) or STOP (the transport stops after the last slot; PLAY plays the song again), [BACKLOG](../BACKLOG.md) SQ12. What is held is on the OLEDs (KS3): a held slot turns all eight into its section's
fields, tag SLOT nn, KEEP for a field the slot leaves alone; a held pattern makes Q1's OLED its bank's KIT.

**Song automation (SQ14; [27](27-song-automation.md), 2026-12-14).** CLIP: EDIT + LAUNCH 1 arms AUTO REC (again: off; the light flashes): a MASTER or macro knob moved while the chain plays is written into its line over the slot, one undo step a move. DELETE + LAUNCH 2 clears every line. A knob moved by hand while a line plays it is the hand's until BACK TO SONG (DELETE + LAUNCH 1). No Force label is printed for these; EDIT = write, as EDIT + slot captures a section.
**Clips and follow actions (LV37, WM17; [30](30-clip-launch.md), 2026-12-14).** In CLIP a track's select button held + a
pattern pad (columns 1-2) launches that pattern's clip on that track alone, at the launch line (SHIFT: now); the pads show
the track's clips while the button is held. A pattern launch brings every track back to its row. A pattern pad held
(SELECT + pad, or a tap held) + Q-Link 2 FOLLOW (OFF, NEXT, PREV, RANDOM, FIRST, STOP) and Q-Link 3 AFTER (1-32 bars) set
what the selected track's clip does by itself. Held-target gestures (G1); no Force label is printed for them.

**CLIP's live layout (LV28, live review LP6 / LD3, decided 2026-12-12).** A set runs from one pad mode:
CLIP keeps the patterns in columns 1-2 and carries MASTER's performance pads in columns 3-8, with MASTER's
gestures and LEDs (hold = momentary, SHIFT + press = latch, a plain tap ends a latch):

| Pads | Row 1 | Row 2 | Rows 3-7 | Row 8 |
|---|---|---|---|---|
| Columns 1-2 | Patterns: the bank of 16, column 1 the first letter (A1-A8), column 2 the second (B1-B8); tap = queue, SHIFT = now, DELETE, COPY, SELECT as before | (same) | (same) | (same) |
| Columns 3-5 | KILL LOW, MID, HIGH | LOOP 1, 2, 4 bars | dark | dark |
| Column 6 | THROW (WM16) | LOOP 8 bars | dark | dark |
| Columns 7-8 | The 14 performance effects in MASTER's order, rows 1-7: column 7 effects 1-7 (MASTER row 2, pads 1-7), column 8 effects 8-14 (MASTER row 2 pad 8, row 3 pads 1-6) | | | dark |

Row 3 columns 3-4 hold MUTATE and GEN, MASTER's row 3 pads 7-8 ([20 §6](20-mutate-gen.md#6-controls)).
Row 1 column 6 is THROW (workflow review WM16): while held, the selected track's send A (the delay) goes to full
and the delay's feedback rides up; let go, the echoes tail out (`engine/perfmix.hpp`). It throws the track
selected when pressed, has no latch, and is lit while held; the panic ends it.

An effect pad held, on CLIP or MASTER, turns Q1 into that effect's DEPTH (how much of it the pad plays, 0-100 %)
and Q2 into its TIME (how long a press rides in: AUTO follows FX GLIDE, up to 4 bars; TAPE STOP: how long it takes
to stop). Each effect keeps its own; SHIFT + touch puts 100 % / AUTO back. A latched effect is held the same way:
a turn keeps it latched, a tap still lets it go (BACKLOG LV35; pad pressure was too uneven to set the depth).
Sixteen patterns rather than 64 on the pads is the price of the six columns; a bank of 16 is NAVIGATE's unit
too, and a set rarely needs more than 16 patterns in reach (UP / DOWN moves the bank in one press). JAM REC
stays on MASTER, out of reach of a slip. Since the workflow review (WM10, the owner's pick 2026-12-13) MASTER
plays the same performance pads in the same places as CLIP's columns 3-8, so a hand trained in one mode plays the
other; MASTER's row 1 column 1 is JAM REC, and the XY field is on XYFX alone. The binding table carries
the split as a pad column mask (`personalities/step/bindings.hpp` Binding::cols). **Start in CLIP** is a
session setting (the rig's, like CLICK OUT: `session.cfg` `start_clip=`, `Cmd::StartInClip`): KERN opens in
CLIP when it is set, unless a mode button is pressed first. It has no panel control: Q-Link 8 of the tempo
page (SHIFT + TAP TEMPO), where LV28 put START (STEP SEQ, CLIP), is TEMPO GLIDE (LV29), and the owner kept it
so (2026-12-12); START is set once per rig in `session.cfg`.

**RESET PERFORM (LV30, live review LP10 / LD5, decided 2026-12-12).** Hold DELETE + MASTER (G5: two hands,
away from the transport) returns every performance overlay to neutral at the next launch line: the
performance effect (riding out over FX GLIDE's release), the kills, the looper (faded out and thrown away),
ENERGY 0, TRANSPOSE 0, the 8 PERFORM macros at 0, the beat repeat and every note repeat off (latched ones
too), XY off. With SHIFT held as well: now. Pressed again while it waits: cancelled (as STOP ALL); MASTER
blinks on the eighths meanwhile. One toast, "Perform reset". It never touches sounds, patterns, mutes or
solos, scenes and the crossfader, tempo or the transport, and is not an undo step (none of the overlays is
undoable). Not on SHIFT + STOP ALL, as the review first proposed: the owner judged a reset next to the
transport too dangerous in a set. Each overlay leaves through its own fade or glide;
`tests/test_engine_clicks.cpp` holds the reset under a held note to the same limit as any knob move.

**What M1 measured, and what is still assumed.** The M1 surface run found every control's message and no
XYFX, METRONOME or OVERDUB button [V:S18]; the v1.0 guide's panel overview lists none of the three either
[V:S14 p.9-10]. So XYFX is on SHIFT + NAVIGATE, the click is in the tempo page (SHIFT + TAP TEMPO), and overdub
is a record setting (SHIFT + REC); earlier drafts of this table bound METRONOME and OVERDUB buttons. The seven further buttons M1
measured are LAUNCH, LOAD, SAVE, ASSIGN A / B and – / +, each named by the owner [V:S18]; the panel's print [A62],
XYFX printed as NAVIGATE's SHIFT label [A61], and the track rows' SHIFT labels and which row is which [A63]
still need the photo of the owner's panel. The bindings above follow the guide; if the photo shows otherwise,
the panel wins and this table changes. All guide-derived functions rest on v1.0 still describing MPC OS
3.10.1 [A64].

**Deviations from the Force guide, with reasons.**

- Arrows: the Force moves the pads' window one row or column per press and eight with SHIFT
  [V:S14 p.9, p.14]. KERN moves a whole bank without SHIFT, so a pad keeps its meaning within a bank
  ([10 §2.3](10-force-workflow-study.md#23-navigate-and-overview)).
- ASSIGN A / B where the crossfader morphs scenes (KERN STEP): a side holds a scene ([03](03-personalities.md)); there they are the scene buttons, and SHIFT recalls the scene at
  once instead of clearing it (the owner, 2026-12-13; clearing is DELETE + ASSIGN).

## 5. Q-Links and OLEDs

The eight Q-Links are the main editing tool, so they get the most care:

- **Pages and banks.** Every mode has a Q-Link page; each page has up to four banks of eight parameters.
  KNOBS cycles banks; the KNOBS LED shows the bank (dim, full, flashing; the MCU does not flash LEDs itself, so KERN blinks them [V:S18]).
- **OLED layout (128x32 each)**: parameter name (up to 10 characters), value with unit, and a bar or ring.
  A small mark shows modulation or a parameter lock on the current step. While a target is held (G1), the
  OLED inverts its header so it is clear the knob edits the held object.
- **Relative and endless**: values never jump. Acceleration by turn speed; SHIFT for fine steps (G10).
- **Touch** (G9) shows without changing; the screen scrolls the parameter into view and highlights it.
- **The screen mirrors the eight Q-Links** as a strip in the same left-to-right order, so screen and
  hardware read as one.

## 6. Pads

- **Colour language, shared by every mode.** Hue identifies (track colour, or one meaning per mode);
  brightness gives state: off = empty, dim = has content, full = playing or selected, slow pulse = queued,
  fast flash = recording or warning. Red is reserved for recording and for DELETE feedback. State never
  depends on hue alone, so the matrix reads for colour-blind players too.
- **Velocity** is used where the pad plays sound; firm hits reach 127, so the velocity curve matters. Pressure
  is reported per pad (polyphonic aftertouch) [V:S18]; it starts about 72 ms after the note and moves in
  steps [V:S18], so a feature that uses it shapes it: a dead zone for a resting finger, smoothing
  without steps, and a glide back to the parameter's own value when the pad is released.
- **Note layouts** (NOTE mode): scale-locked, in-key notes only, rows a fourth apart (the default) or
  chromatic; the root note pads are lit in the track colour. Octave and scale on the Q-Links of that page.
- **Drum layout** (KERN STEP, NOTE mode; LV31, live review LP11 / LP4): Q-Link 8 LAYOUT (KEYS, DRUMS) of the
  note settings, which SHIFT + NOTE latches and holding NOTE shows. Each pad column plays one track of the
  bank (column 1 = the bank's first track; LEFT / RIGHT change the bank), each at the track's own note (the
  NOTE parameter with its TRANSPOSE, what a new trig plays). The rows are velocity, soft at the bottom:
  16, 32, 48, 64, 79, 95, 111, 127, equal steps of about 16 (`ipc/views.hpp` kDrumVelocity). The row is the
  velocity: the strike's own velocity and the fixed VELOCITY setting are not used, because firm hits reach
  127 whatever the finger does [A75]; the position carries the dynamics at zero added latency. Note repeat
  (LAUNCH 1) rolls a held pad at its row's velocity; REC records each hit into the pad's own track, whatever
  Record To names (REC's replace cycle still clears only the Record To track; the other tracks are added to);
  DELETE + pad while recording erases that track's hits as the playhead passes. Pad pressure is left alone
  on drum pads. The layout is the surface's, like scale and octave: not saved. Chosen over a hold NOTE + pad
  chooser ([10 §3](10-force-workflow-study.md#3-top-10-changes-for-kern) item 9) because holding NOTE already
  peeks NOTE with its pads live (G3) and shows the note settings on the Q-Links: a layout on those Q-Links
  is where both SHIFT + NOTE and a held NOTE already lead, and no pad changes meaning while NOTE is held.
- **Held pads** are targets (G1) and selections (G7): every mode defines what a held pad addresses.
- **Full repaint** of the pads uses one multi-entry pad colour message [V:S18]; changes are sent at most once per screen frame.

## 7. The touchscreen

- **Layout (1280x800 landscape)**: a header (project, tempo, launch quantization, transport, CPU
  and xrun indicator, current mode); the main area; the Q-Link strip at the bottom.
- **Touch targets** of at least 9 mm (about 75 pixels at the panel's density [A45]); no hover states; drags
  with momentum; pinch zoom on waveforms and timelines; a long press opens a context menu.
- **Screen follows hardware**: pressing a mode button, turning or touching a Q-Link, selecting a track moves
  the screen to it, with an animated transition (ADR-0004) under 200 ms.
- **The screen is never required for performance.** Things only the screen does: naming, file browsing,
  drawing curves, slice markers, piano roll, XY fields. Each has a hardware fallback where it matters during
  a set (for example slices can be nudged with the jog).

## 8. Feedback and latency targets

| Path | Target |
|---|---|
| Pad hit to sound | Audio round-trip target plus the USB poll: under 6 ms [A36] |
| Button or pad to its LED | Under 20 ms |
| Q-Link turn to OLED value | Under 20 ms; OLED updates coalesced to 60 per second |
| Any change to the screen | Next frame (16.7 ms at 60 Hz) |
| Mode change to full pad repaint | Under 20 ms (one batch message) |

The surface thread owns LEDs and OLEDs in the engine process, so feedback does not wait for the UI process
(ADR-0003).

## 9. Control maps as data

STEP declares its bindings in a table: control, modifier (none, SHIFT, held target), mode, and
the action it triggers. One action registry serves the hardware, the screen and the desktop's virtual surface
([05](05-dev-workflow.md)). The build checks the table:

- every action marked "performance" has a hardware binding;
- no two bindings conflict in one mode;
- the global assignments of §4 are not overridden.

The same tables generate the control reference in the documentation and the SHIFT overlay
on the screen (G4).

## 10. Testing usability

| Test | Pass |
|---|---|
| Coverage | The map check above passes for every mode |
| Task tests (from [03](03-personalities.md)), screen covered with card | A Force user completes the core tasks without the screen. Example for STEP: an 8-step beat on 3 tracks with one parameter lock in under 90 seconds |
| Press counts | The common tasks take no more presses than MPC's equivalent workflow on the Force |
| Orientation | Asked "which mode are you in?" at random moments, the player answers from the LEDs alone |
| Hand-over | A Force user who has not seen KERN finds play, stop, mute and undo within 30 seconds |

Task tests run on the desktop's virtual surface from M3 and on the device at M4. Results go into
[03](03-personalities.md).
