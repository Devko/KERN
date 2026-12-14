# Live performance review, 2026-12-12

How well KERN STEP carries a live set today: the performer's workflow from power-on to power-off, and the
musical side (groove, timing, transitions, dynamics, sound). Asked by the owner on 2026-12-12 ("perform a full
review of our workflow and the musical aspects to do live performances"). Findings are ranked; each has a
recommendation, an owner thread and a backlog row ([BACKLOG](../BACKLOG.md)). Nothing here changes code.

## 1. Scope, method, conventions

- **State reviewed**: PC `main` at `42b28e8` (code, docs) and the panel-look screens rendered on the host
  (`/mnt/project-files/kern/screens/panel/`, `badges/`; project files, not in the repo). Read: [HANDOVER](../concept/HANDOVER.md),
  [08](../concept/08-interaction-model.md), [10](../concept/10-force-workflow-study.md),
  [11](../concept/11-live-set-flow.md), [09](../concept/09-mvp-plan.md), [13](../concept/13-presets.md), the backlog, and
  the engine, control-map and machine code a performer reaches (`kern/engine/`, `kern/personalities/step/`,
  `kern/machines/`, `kern/core/`).
- **Not observed**: the Force was off. None of the live features added since the third device run has been
  played on it; every "works" below means "the code does it and a host test covers it".
- **Tags** as in the [conventions](../concept/README.md#conventions): device facts `[V:S#]`, assumptions `[A##]`,
  KERN's own code cited by file. Comparisons with Elektron boxes, MPC and the stock Force workflow are the
  reviewer's product knowledge unless tagged `[V:S14]` (the Force guide); they motivate recommendations and
  settle nothing.
- **Doc 11 first.** [11](../concept/11-live-set-flow.md) walked a set moment by moment and its gaps D1-D8 are built.
  This review does not repeat them; it looks at what a set still cannot do, and at the music.
- Findings are `LP1`-`LP20`, decisions for the owner `LD1`-`LD6` (doc 11 holds D1-D8).

## 2. Verdict

The control layer is in good shape for a first set. Launching, queuing and cancelling at the line, mutes at the
line, the D2 delete guard, tempo undo, SHIFT + touch back to the saved sound, the crossfader pickup, the queued
project load, crash recovery and the power hold cover the moments that ruin sets on other boxes. The
performance depth from the STRATA port (kills, 14 perf FX, looper, ENERGY, TRANSPOSE, macros, 8 scenes, note and
beat repeat, JAM REC, MIDI clock) is more than a stock Force offers in one place.

What stands between this and a gig, in order:

1. **It has not been played.** About forty live rows are host-tested only (LP1).
2. **The audience hears things meant for the player**: the click and count-in (LP2) and every preset the
   browser lands on (LP3).
3. **Dynamics and feel**: firm pad hits all arrive at velocity 127 [V:S18] (LP4), and the 9.6 ms round trip of
   128 x 3 [V:S23] is slow for finger drumming (LP5).
4. **The set's shape**: performance moves are spread over two pad modes (LP6), and songs connect either inside
   one project of at most 16 two-bar patterns with one set of sounds (LP8), or across projects with a hard cut
   and a tempo jump (LP7).
5. **Sound**: nobody has listened yet (LP15); there are no samples (LP17).

## 3. Findings

### 3.1 P0: before any gig

**LP1. Nothing of the live layer has run on the Force.** The backlog lists LV6-LV19, ST1-ST7 and RV2-RV6 as
**Done**, host-tested; the device runs predate them ([09 §7](../concept/09-mvp-plan.md#7-status-on-2026-12-12)). Several
of them rest on open device assumptions: the project read time at the line [A69], the engine restart time [A70],
the crossfader catch window [A71], the rear MIDI port [A74], the power key's exit autosave (PL5), MENU > AKAI MPC
(PL6). JAM REC writes to the card while the engine plays and while autosaves write too; card throughput under
both has not been measured [A24].
*Recommendation*: run the rehearsal script in §5 as the MVP's D3 set, with the render-time log on (AU2), and
record the result per line. Treat every **Done** live row as unproven until its line passes.
*Owner*: the owner at the Force; MVP thread builds the card. Row **LV25**.

**LP2. The click and the count-in go to the audience.** The click is added into the main stereo mix
(`engine/engine.cpp` render, "The click adds itself into the interleaved stereo output"), and outputs 3/4
carry the main mix too (`engine/main.cpp:74`, "mix outs = main"). REC from stop clicks its count-in bars into
the PA; a player who wants the click to stay in time with a drummer or a second box has to put it on the main
out. JAM REC records "as heard (the click too)" (BACKLOG ST6).
*Recommendation*: a CLICK OUT setting on the tempo page (SHIFT + TAP TEMPO): MAIN, 3/4, BOTH; default 3/4,
so nothing the player hears alone reaches the PA. Whether the headphones then carry it depends on the
cue-mix knob's routing [A68] and which jack is which (Q11); 3/4 into an in-ear mixer works either way.
JAM REC records the main mix without the click when CLICK OUT is 3/4. This is the first half of AU9 (outputs
3/4) and costs little: the click already renders into its own buffer.
*Owner*: MVP (engine), design (tempo page). Decision **LD1**. Row **LV26**.

**LP3. Preset browsing auditions on the PA.** `-` / `+` load the next preset at once, and the SHIFT + LOAD
browser loads every preset the jog lands on ([13 §5](../concept/13-presets.md#5-controls)). On a playing, audible
track the audience hears each step of the search. The same holds for a machine change on SOUND. On the Force
and on Elektron boxes a player browses sounds while a track is muted or before the set; KERN has no cue to
audition on (LV22, AU9).
*Recommendation*: while the transport runs and the selected track is audible, the browser moves a cursor
without loading (OLED 1 and the sheet show the name), and jog push or LOAD loads at the next launch line with
the usual amber countdown; SHIFT + push loads now. A muted or stopped track, or a stopped transport, keeps
today's audition. `-` / `+` follow the same rule (one press = one queued step, as a pattern queue). When a cue
exists (LV22), audition moves there.
*Owner*: presets thread (engine and surface), design (sheet). Decision **LD2**. Row **LV27**.

**LP4. Pad dynamics are two-level.** Firm pad hits arrive at velocity 127; only glancing touches send less
[V:S18]; the code passes the Note On velocity through and explains why early aftertouch cannot stand in
(`personalities/step/step_map.cpp` "pad dynamics", 72 ms aftertouch onset [V:S18]). Live-played keys,
live-recorded steps and finger-drummed fills are all at full velocity unless a fixed velocity is set. Note
repeat already uses pressure as velocity, which is the right instinct. Whether the MCU's velocity curve is
fixed or set by a host message MPC sends is unknown [A75].
*Recommendation*: first measure: a device run that logs 50 hits from soft to hard on one pad (Note On
velocity and the first pressure value) to see the real distribution. If the values spread usably below 127,
add a curve setting (SHIFT + NOTE settings: SOFT, LINEAR, HARD); if they saturate, make the drum layout of LP14
carry dynamics by position (velocity rows) and keep pressure for expression. No work on how MPC talks to the
MCU beyond reading the pads' own messages.
*Owner*: MVP (surface map), the owner's device run. Row **AU14**.

**LP5. 128 x 3 is slow for playing.** The round trip is 9.64 ms at 128 x 3 and 3.83 ms at 64 x 2 [V:S23];
pad to sound adds the USB poll [A36]. Sequenced material does not care; finger drumming, note repeat played by
pressure and live recording do. AU3 (64 x 3 as default) waits for render times from a real set.
*Recommendation*: decide AU3 from the LP1 rehearsal's render-time log before the first gig, not after M3.
*Owner*: latency thread, the owner. Existing row **AU3** (no new row).

### 3.2 P1: the shape of a set (workflow)

**LP6. One pad mode does not carry a set.** CLIP lights 16 of 64 pads: patterns in columns 1-2, columns 3-8
dark (`step_map.cpp` "col >= kPatterns / 8", `feedback.cpp` Mode::Clip). The kills, loops and 14 perf FX are on
MASTER's rows 1-3 (`bindings.cpp`). Launching the next pattern and throwing an effect therefore means switching
modes or holding MASTER (G3) with one hand while the other plays a pad. The launch column and the assign row
already work in every mode, so the gap is the pads.
*Recommendation*: a live layout in CLIP: columns 1-2 the patterns as today; columns 3-8 the MASTER pads'
performance rows (kills and loops, the 14 effects), same gestures (hold = momentary, SHIFT = latch), same LEDs.
JAM REC stays on MASTER, out of reach of a slip. MASTER keeps its own layout for XY. A session setting "start in
CLIP" lets the set begin there instead of STEP SEQ.
*Owner*: MVP (bindings, step map, feedback), design (hints, overlay). Decision **LD3**. Row **LV28**.

**LP7. Song to song across projects is a hard cut.** A queued project fades the whole output to silence over
20 ms before the line, swaps and fades in (`engine/storage_engine.cpp` switch_fade, `kSwitchFadeS` = 0.020 in
`engine/engine.hpp`); the tracks are cut, the reverb and delay are silent through the fade, and the new tempo
replaces the old at the line ([11 §2.12](../concept/11-live-set-flow.md#212-from-one-song-or-project-to-the-next)). D1
made the moment predictable; it is still audibly a cut, and at different tempos a jump.
*Recommendation*: (a) fade the tracks' inputs to the buses instead of the master output, so reverb and delay
tails ring through the swap (to assess: the buses' state survives `swap_in_storage`, which cuts only the
tracks); (b) a TEMPO GLIDE setting for queued loads (OFF, 1, 2, 4 bars) that ramps to the new project's tempo
before the line, so the line lands at the new tempo without a jump; (c) LV23's set list on top. Until then, a
set that needs flowing transitions lives in one project (LP8).
*Owner*: MVP (engine). Row **LV29**; LV23, LV24 stay.

**LP8. One project holds little of a set.** 16 patterns of at most 32 steps (2 bars at 1/16), one set of
sounds per project (`ipc/commands.hpp` kPatterns, kMaxSteps; `core/project.hpp`: sound per track, steps per
pattern). Longer phrases need the chain; a second song with other sounds needs scenes or another project
(LP7). Per-track speed is missing (SQ4), so a 4-bar bass line cannot be written at half speed either.
Elektron boxes and MPC run longer patterns and keep a kit with each pattern.
*Recommendation*: move SQ3 (64 steps, 128 patterns) and SQ4 (per-track speed, at least x2, x1, x1/2, x1/4)
ahead of SQ5-SQ9, and decide whether a pattern may carry its own kit (SN13): a kit per pattern bank (A, B, ...)
would let one project hold a set of songs with tails across every change. These are file-format and engine
changes; ask before starting.
*Owner*: MVP / STRATA port. Decision **LD4**. Rows SQ3, SQ4, SN13 annotated; new row **SQ10** (kit per
pattern bank).

**LP9. Groove is one global knob.** Swing is a master parameter, 50-75 % on the odd 16ths
(`core/params.cpp` swing_amount, `engine/engine.cpp` sequence), stored once per project and not with the
pattern; a straight break and a swung groove in one project fight over it. No per-track swing, no 8th-note
swing; micro-timing per step exists and is fine-grained (96 PPQN, `core/project.hpp` Step::micro).
*Recommendation*: swing stored per pattern (the master knob edits the playing pattern's value; a pattern
switch brings its swing), a per-track swing amount (0-100 % of the pattern's), and a swing grid of 1/16 or 1/8.
*Owner*: MVP or STRATA port (SQ5 area). Row **SQ11**.

**LP10. Many performance systems, no single view and no way back to neutral.** Crossfader scenes (8 stored),
PERFORM macros (8), XYFX, 14 perf FX, kills, looper, ENERGY, TRANSPOSE, FILL, beat repeat and note repeat
each keep their own state, shown in different places (pads in MASTER, MASTER bank 2, header badges). PERFORM,
the home page, shows scenes, FILL and beat repeat, not the FX, kills, loop, ENERGY or TRANSPOSE (screens
`int-final-01`, `int-final-10`; UI11 is queued for MASTER). After a breakdown built from four of these, the way
back to the drop is four separate undos of performance state.
*Recommendation*: (a) a live-state row on PERFORM (and its OLED card): active FX, kills, loop length, ENERGY,
TRANSPOSE, macro bank touched, clock mode, JAM REC; (b) one gesture, RESET PERFORM, that returns every
performance-only state (FX, kills, loop, ENERGY 0, TRANSPOSE 0, macros 0, beat and note repeat off, XY off) to
neutral at the next launch line, SHIFT = now, with one toast; proposed on SHIFT + STOP ALL, which KERN leaves
unbound today (`bindings.cpp`). If the panel prints a SHIFT function under STOP ALL, that wins (ADR-0010 rule 2)
and the reset needs another place. It changes no sound or pattern, so nothing to undo.
*Owner*: MVP (engine command, binding), design (row, OLED). Decision **LD5**. Rows **LV30** (reset),
**UI12** (live-state row).

**LP11. Playing drums by hand needs a track switch per sound.** NOTE plays the selected track's keys in a
scale (`bindings.cpp` NOTE, KeyPad); there is no layout where each pad plays a different track. A hat fill on
the fly or recording a clap live means selecting the track first, and a finger-drummed groove across kick,
snare and hat is not possible. On the Force and MPC a drum program puts one sound on each pad.
*Recommendation*: a TRACKS layout in NOTE (SHIFT + NOTE settings, or hold NOTE = layout chooser as in
[10 §3](../concept/10-force-workflow-study.md#3-top-10-changes-for-kern) item 9): columns = the bank's 8 tracks, rows = 8
velocity levels (bottom soft, top 127), so it also answers LP4. Note repeat and REC work on it as on keys; the
record target is the pad's track. Velocity rows keep a hit at zero added latency.
*Owner*: MVP (step map, record target). Row **LV31**.

**LP12. MIDI clock out runs early, and SONG POSITION in is ignored.** A sent clock leaves up to a block and a
poll off its place and ahead of KERN's audio by the output buffer (`engine/midiclock.cpp`; [A74]): a slave
drum machine plays about one buffer early against KERN, more at 128 x 3 than at 64 x 3. FOLLOW ignores SONG
POSITION, so a CONTINUE from a DAW that moved resumes where KERN stopped.
*Recommendation*: a CLOCK OFFSET setting (-20 to +20 ms; default the output buffer's length, so the slave
lines up with what the room hears), and SONG POSITION followed on CONTINUE. Both wait on A74's device run.
*Owner*: STRATA port. Row **SM5**.

**LP13. An engine crash is a silence of seconds.** D7 reopens the autosave and keeps tempo, pattern, mutes
and fader, stopped, with PLAY blinking; up to about 3 s until it is ready [A70]. The player has to notice and
press PLAY on the beat.
*Recommendation*: an option RESUME AFTER RESTART (off by default): when the crashed engine was playing, the
restarted one starts at the next bar line of the beat it would have been on, counted from the crash's
song position plus the elapsed time. With MIDI FOLLOW the external clock does this already. Low priority:
a crash should be rare, and LP1 measures how rare.
*Owner*: MVP. Row **LV32**.

### 3.3 P2: sound character

**LP14. Dynamics in the pattern are there; in the hand they are not.** Steps carry velocity, accent and
velocity ramps on retrigs; ENERGY adds ghosts and lifts probability (`core/energy.cpp`); pressure moves CUTOFF
while a key is held. The hand side is LP4 and LP11. No separate row.

**LP15. Nobody has listened.** The quality and character passes are measurements: "Nobody has listened to any
of this ... Roland's ears overrule every number below" (`kern/machines/QUALITY.md`); ENERGY's numbers are
"to be tuned by ear on the unit" (`core/energy.cpp`); the 79 factory presets' kick remap needs the owner's ears
(13, SN14); the perf FX depths and glide times come from STRATA. The renders exist (project files
`kern/audio/`: factory demos, `kern-tour.wav`, the preset tours).
*Recommendation*: a listening pass in two halves: on headphones from the renders (factory kit, preset tours),
and on the Force through a PA or monitors during LP1, with a sheet: kick weight against the bass, hat harshness,
clap level, chord width, master COMP and WARMTH at the defaults, each perf FX at full and its glide, ENERGY
low and high, the limiter on a loud drop. Findings go to the machine and preset threads as rows.
*Owner*: the owner. Row **SN19**.

**LP16. The master is fixed for a DJ-mixer channel.** Limiter ceiling about -1.5 dBFS, mix aimed at about -12
LUFS with about 12 dB crest (QUALITY.md "Master" and "Character"); kill EQ, DJ filter, glue, WARMTH, width.
That suits a club rig. PSH, CLP, MNO, drum bus and OTT stay fixed (SN10). No change proposed before the
listening pass (LP15).

**LP17. No samples.** KERN plays only synthesized voices (SN1-SN6, SN12). A set cannot fire a vocal, a stab, a
riser or a loop, the first thing Force, MPC and Digitakt players reach for; SM1 (WAV load, streaming, browser) is
an Idea behind the whole STRATA list.
*Recommendation*: a small first step ahead of FM4, GRAIN and the rest of SN12: a SAMPLE ONE-SHOT machine whose
WAVs are read into RAM when the project loads (no streaming, so A24 does not gate it; 1.86 GB is free
[V:S13]), with pitch, start, length, gate or one-shot, and a 4-sample kit per track. Decide the order with
the owner.
*Owner*: machines thread. Decision **LD6**. Row **SM6**.

**LP18. No audio input in a set.** A second synth, a DJ deck or a microphone cannot pass through KERN's master
FX (SM3); capture with playback is linked fine [V:S23] [A06]. Keep as Idea, after LP17. Existing row **SM3**.

### 3.4 P3: screens on stage

**LP19. Read the panel at arm's length, in the dark.** The panel look uses small grey secondary text (the strip
prompt "lands at bar 35 · tap it again to cancel", track subtitles, the scene card's "3 PARAMS"; screen
`int-final-01`); 08 asks for touch targets of about 75 px [A45] but sets no minimum text size for stage
distance. *Recommendation*: during LP1, read every page from a standing position about 70 cm away under low
light; anything that carries a live decision (NEXT, the countdown, the strip prompt, a waiting STOP ALL) gets a
minimum size. Part of LV25; findings go to *design*.

**LP20. OLED labels trail a page change by up to a second.** The 8-frames-per-second budget [V:S18] sends the
touched knob first (LV18) but the other seven labels catch up over a second. No new work; LP1 checks whether
it bothers on stage.

## 4. Against other live boxes

| Capability | KERN today | Typical on Force, MPC, Elektron | Row |
|---|---|---|---|
| Launch at a quantized line, cancel, STOP ALL | Yes, with visible cancel | Yes | LV2, LV13, LV14 |
| Mutes at the line, clear all | Yes | Elektron: direct; Force: quantized | LV3 |
| Scenes and morph | 8 stored, crossfader, pickup | Force: crossfader sides; Elektron (Digitone/Syntakt): scenes, perf macros | LV5, LV6, ST4 |
| Perf FX, kills, looper, repeat | Yes, on MASTER pads | Force: XYFX and FX racks; Elektron: perf mode, master FX | ST1-ST5, LV28 |
| Pattern length, count | 32 steps, 16 patterns | 64 to 128 steps, 128 patterns or more | SQ3 |
| Kit with the pattern | No: one set of sounds per project | Elektron: yes | SN13, SQ10 |
| Velocity-sensitive pads | Firm = 127 [V:S18] | Yes, with curves | AU14 |
| Drum pads, one sound per pad | No | Force and MPC: yes | LV31 |
| Click to a separate output | No | Force: solo as cue to the headphones or outputs 3/4 [V:S14 p.32] | LV26 |
| Samples | No | Yes, the core of MPC and Force | SM6, SM1 |
| Audio input through the FX | No | Force: yes | SM3 |
| MIDI clock | In and out, no offset, no SPP in | Yes, with offset on some | ST7, SM5 |
| Song to song | Hard cut at the line | Force: arranger, scene launch; Elektron: pattern + kit change | LV29, LV23 |
| Record the set | JAM REC to WAV | Force and MPC: resample, record arrangement | ST6 |

## 5. Rehearsal script (for LV25, the MVP's D3 set)

A printable version with pass criteria, the SSH commands and the listening sheet: [rehearsal sheet](2026-12-12-rehearsal-sheet.md).

On the Force, from a cold boot with the KERN card, the factory demo project or the owner's own; a PA or
monitors on 1/2, headphones on. Each line passes or fails; a fail becomes a row.

1. Power on: time to the first frame [A66] and to PLAY ready; the start card names the project.
2. PLAY, then STOP, PLAY (continues), SHIFT + PLAY (top); STOP twice: playhead to the top.
3. CLIP: queue a pattern, cancel it, queue another, SHIFT + tap now. Launch quantize through 1/16 to 8 BARS.
4. Mutes and solos at the line, cancel before the line, DELETE + MUTE clears all.
5. Scenes: snap A, B at the line; crossfader picks up after a snap [A71].
6. FILL, beat repeat 1/8 to 1/32 and pitched; note repeat with pressure in NOTE.
7. MASTER: each kill, each loop length, each of the 14 perf FX held and latched; tape stop twice.
8. ENERGY and TRANSPOSE through their range; PERFORM macros learned and played.
9. REC with count-in on a VA track; UNDO the pass. Note the velocity of firm and soft hits (AU14).
10. Preset `-` / `+` and the browser on a playing track: what the room hears (LV27).
11. Tempo: tap, hold + jog, UNDO, SHIFT + touch back to saved.
12. JAM REC for the whole run; play the file back on the PC: gaps, the click in it, level.
13. Project change at the line to a project at another tempo, UNDO back [A69]; listen to the cut (LV29).
14. MIDI clock SEND into a drum machine and FOLLOW from it [A74]; note the offset between the two kicks.
15. Kill kern-ui (SSH, `kill`): back within a second, audio on. Kill kern-engine: time to PLAY ready [A70].
16. Read every page at arm's length (LP19); note OLED lag after a bank change.
17. Render-time log: p99.9 and xruns over the run (AU2), to decide AU3.
18. Hold power 1.5 s: autosave written, card unmounted, Force off (PL5). Next boot offers nothing unsaved.
19. MENU > AKAI MPC once (PL6), then back to KERN by power cycle with the card in.

Lines 15 and 19 stop KERN or start MPC; they are the owner's call on the day, as every device run is.

## 6. Decisions for the owner

| # | Decision | Recommendation | Reversal cost |
|---|---|---|---|
| LD1 | The click and count-in leave on outputs 3/4 by default, with a CLICK OUT setting (MAIN, 3/4, BOTH) | Yes | Low |
| LD2 | While playing, the preset browser and `-` / `+` on an audible track queue the load to the launch line instead of loading at once; muted or stopped tracks audition as today | Yes | Low |
| LD3 | CLIP's dark columns 3-8 carry MASTER's kills, loops and perf FX, so a set runs from one pad mode | Yes | Low: bindings and feedback |
| LD4 | SQ3 (64 steps, 128 patterns) and SQ4 (per-track speed) move ahead of SQ5-SQ9; decide whether a pattern bank may carry its own kit | Yes for SQ3 and SQ4 now; the kit question after the rehearsal | Medium: project file and engine |
| LD5 | RESET PERFORM on SHIFT + STOP ALL: every performance-only state back to neutral at the line | Yes | Low |
| LD6 | A RAM-only SAMPLE ONE-SHOT machine before FM4, GRAIN and the other SN12 machines | Yes | Medium: a new machine and the card's sample folder |

**The owner's answers, 2026-12-12 20:21 CET** (in words, quoted):

| # | Answer | What follows |
|---|---|---|
| LD1 | "configurable" | CLICK OUT on the tempo page: MAIN, 3/4, BOTH. Default 3/4 as recommended unless the owner picks another (LV26) |
| LD2 | "when I click load it should be instant" | Not queued. Jog push, LOAD and `-` / `+` load at once, as today; while playing on an audible track the jog only moves the browser's cursor and the press loads, so scrolling is not heard on the PA (confirmed 20:26 CET, "Yes sounds good") (LV27) |
| LD3 | "not sure what you recommend" | Explained in the thread; then "Yes sounds good" (20:26 CET): CLIP columns 1-2 patterns, columns 3-8 MASTER's kills, loops and perf FX, same gestures; JAM REC and XY stay on MASTER (LV28) |
| LD4 | "ok" | SQ3 and SQ4 move ahead of SQ5-SQ9 (**Next**); the kit per pattern bank waits for the rehearsal (SQ10) |
| LD5 | "so reset is that moving back to initial setting? This might be too dangerous in stop during performance" | Not on SHIFT + STOP ALL. It resets performance overlays only, never sounds, patterns, mutes, tempo or transport. On hold DELETE + MASTER (G5, two hands, away from the transport): "Yes sounds good" (20:26 CET) (LV30) |
| LD6 | "not simple, a proper one with slices and multi sample, also a grain machine and a loop machine" | No one-shot stopgap. A full SAMPLER (slices, multisamples) (SM6), a GRAIN machine (SN12) and a LOOP machine (SM7), with the machines thread |

## 7. Assumptions

New: A75 (the surface's pad velocity curve). Cited as they stand: A06, A24, A36, A45, A66, A68, A69, A70, A71,
A74. None is settled by this review.
