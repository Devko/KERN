# 36: Sequencer extras

Read after [03 §3](03-personalities.md#3-kern-step) (the step data), [11](11-live-set-flow.md) and
[20](20-mutate-gen.md) (MUTATE and GEN, whose family LIVE RND belongs to). On 2026-12-14 the owner asked for
the sequencer rows of the backlog: random lock ranges, parameter slide, Euclidean fill (SQ5), LFO shapes, free
rate, retrig and two MOD slots (SQ6), copy range with transpose and nudge (SQ8), LIVE RND, LOCK, VariSpeed and
stored mute states (SQ9), tempo ramps over bars (LV24), live performance first. Paths without a folder are
relative to `kern/`. STRATA's names for LIVE RND, LOCK and VariSpeed come from the owner's feature list
(the [backlog](../BACKLOG.md), SQ9); STRATA's source was not read for this work, so what the three do here is KERN's reading of their names [A121].

Chords on a step, quantize and time signatures (SQ13, SQ16, SQ17) are another thread's ([48](48-time-signatures.md) for SQ13).

## 1. What is built

Engine, commands, file and view are built and host-tested (`test_engine_seqextras`), and so are the panel's
controls (§9, `test_surface_seqextras`): pads, the MOD page, the tempo page. The touchscreen has **no control
for them yet** (the design thread's). Untried on the Force.

| Row | What | Where |
|---|---|---|
| SQ5 | LOCK RND and LOCK GLIDE on a step | §2, `Cmd::SetStepField` fields 11 and 12, held step's TRIG page 2 |
| SQ5 | EUCLID | §3, `Cmd::Euclid` |
| SQ8 | COPY RANGE with transpose and nudge | §4, `Cmd::CopyRange` |
| SQ6 | MOD: LFO shape, FREE rate, RETRIG, a second LFO | §5, `Cmd::ModSet` |
| SQ9 | LIVE RND, VARISPEED, MUTE STATES | §6, `Cmd::LiveRnd`, `VariSpeed`, `MuteState` |
| LV24 | TEMPO RAMP | §7, `Cmd::TempoRamp` |
| SQ9a | LOCK: stash the sound in a spare scene, swap | §8, `Cmd::Lock`, CLIP / MASTER row 3 column 5 |

## 2. Lock random range and glide (SQ5)

Two settings on a step that has locks (a trig, or a lock step of LV34), in the step's flags byte: bit 3 is
**GLIDE**, bits 4-7 are **RND** 0-15. No new bytes, no file change: the flags are saved as they were, and an
older build reads the extra bits as nothing.

- **RND n**: each lock of the step is drawn when the step is scheduled, within +-n/15 of half the knob's range
  around its value (15: the whole range), clamped. One draw per play, shared by the trig's retrig hits. RND 0
  draws nothing, so a render without it is unchanged to the bit. It uses `rand()` as probability does.
- **GLIDE**: the step's locks do not jump at the trig: they start from the value heard before (the earlier
  lock still held, else the scene's) and reach the lock by the end of the step, straight, over the step's
  own length at the track's speed (`TrackRt::glide_*`, applied in `resolve_track` after the cached
  resolution, so the cache is untouched). The lock then stays, as every lock does until the next trig. The
  value moves at block rate, 64 frames [A122].

Elektron's parameter slide reaches the *next* step's lock at the end of a step; KERN's reaches *this* step's:
set GLIDE on the step you want to arrive at. The same row from the other side, with no lookahead into the
next step, which may be on another pattern.

Panel: with a step held on the TRIG bank, **KNOBS** opens page 2 (SLIDE, ACCENT, RAMP): Q4 is **LOCK RND**
(OFF, then 6 %, 13 % ... 100 %), Q5 **LOCK GLIDE** (OFF, ON). SHIFT + touch puts a field back to OFF. The
OLED shows both; the screen's step strip names them (`ui/app/knobs.hpp`). MUTATE and GEN rewrite a step's
flags and drop both settings on the steps they write.

## 3. EUCLID (SQ5)

`Cmd::Euclid`: track; a = hits, param = rotation (steps to the right), b = steps (0: the track's length), step
0 replaces, 1 adds. Hit `i` of `n` steps is `(k * hits) mod n < hits` with `k = (i - rotation) mod n`: 3 of 8 is
`x..x..x.`, 5 of 8 `x.x.xx.x`, every count of hits gets exactly that many. **Replace** turns the trigs
off the rhythm off (a lock step's locks stay; the rest of the step goes) and gives a new trig the TRIG bank's
note, velocity and length; trigs already on a hit keep everything. **Add** leaves the trigs and adds the hits,
to layer a second rhythm. Steps past `n` are not touched. One undo step (`push_track_pattern`, label
COPY TRACK); a rhythm that changes nothing says so and writes none. It settles a MUTATE candidate first, as any
step edit does (`vary_settles`). MUTATE's DENSER and SPARSER stay what they were ([20 §9](20-mutate-gen.md)).

## 4. COPY RANGE (SQ8)

`Cmd::CopyRange`: track and first step, a = count (1-64), param = destination track (-1 the same), b =
`copy_range_b(destination step, transpose, nudge)`. The steps of the playing pattern are read first (a copy
onto the same track may overlap), then written: a note moves by the **transpose** in semitones (clamped to
0-127) and its micro-timing by the **nudge** in ticks of 24 to a step (clamped to +-23); locks and fields go
with the step; **an empty source step empties its destination**, so the copy is the range as it was, silence
included. The copy stops at either track's length. One undo step. The nudge is the micro offset, so it plays at
any speed as MICRO does ([03 §3](03-personalities.md#3-kern-step)).

## 5. MOD slots (SQ6)

The track's LFO was one triangle on the bar with its three knobs in the FX bank (RATE, DEPTH, DEST). Now:

- **MOD 1** is that LFO. The knobs stay (they morph with scenes, lock on steps and learn into macros); three
  settings it lacked are track settings: **SHAPE** (TRI, SINE, RAMP+, RAMP-, SQR, S+H), **FREE** (the rate is Hz,
  0.05-20, on `mod.rate` instead of the knob's bars, to 20 Hz) and **RETRIG** (every trig of the track restarts
  the cycle; S+H draws once a cycle).
- **MOD 2** is a second, complete LFO: the same three, plus its own RATE (bars, or Hz when FREE), DEPTH
  (-64..63, the sign inverts, 0 is off) and DEST (a parameter 0-15, as the knob's).

`Mod` (`core/mod.hpp`) is 8 bytes a slot on the `Track`, so a kit holds them (`kit_copy_sound`). Zeroed memory
is "MOD 1 as before, MOD 2 off": the triangle is `4 |u - 0.5| - 1`, the code it replaces, and a project from
before plays to the bit. File: chunks `MODT` (a track) and `MODK` (a stored kit's track), written only for
non-default slots, older readers skip them. `Cmd::ModSet`: track, param = `mod_param(slot, field)`, a = value,
b = 1 a turn. Both slots add to the destination as the old LFO did (`+0.5 * depth * wave`, clamped), after the
locks and scene and before pad pressure. The phase comes from the song's ticks (synced) or the engine's frames
(FREE); RETRIG counts from the last trig (`TrackRt::mod_trig_*`). Moves at block rate like the old LFO [A122].
A Werk machine's PRESET is not a destination. The shape and destination are checked on `EngineView.sel_mod`.

## 6. Performing (SQ9)

**LIVE RND** (`Cmd::LiveRnd`: track or 255 for all, a = N 1-16, 0 off). The track plays the first N of its
steps in a random order, never written: the pattern is untouched and a press of 0 puts the order back. The
draw is `track_play_step_rnd(len, g, t, seed)`, so the look-ahead of the next step and the step itself agree;
a new press draws a new order (a new seed). The track's own play mode still sets the loop count for
conditions. REC while it plays writes at the step the plain order would be on (`record.cpp` is not told).

**MUTE STATES** (`Cmd::MuteState`: a = slot 0-7, b = 0 store, 1 recall, 2 clear). A slot keeps the mutes and
solos as they are (a flip waiting for its line is not counted). Recall queues a flip for each track that
differs, at the project's launch quantize (at once when stopped), through the same queue as a pad mute, so a
mute state is **one tap and lands on the bar**. A track whose flip is changed is the hand's (WM3), the others
stay the song's. Saved (`MUTS`), kept with the project. Section MUTES (SQ7) are the same data in another place:
capturing a section from a state is the cheap way to fill one.

**VARISPEED** (`Cmd::VariSpeed`: a = 0 set, 1 turn, 2 back; b = tenths of a semitone, +-12 semitones). Tempo
and pitch move together as on a turntable: `tempo()` is the tempo times `2^(b / 120)` and every voice's pitch
by `b / 10` semitones (`Machine::set_pitch_mod`, the harvested hook, set per track when it changes or the
machine does). The ratio is exactly 1 at rest. It is a performance overlay: not saved, cleared by RESET
PERFORM and by a project change [A123]. The project's tempo (the knob, the saved value) is not moved, so
back to 0 is exactly the tempo you left; MIDI clock out and the click follow the heard tempo.

## 7. Tempo ramp (LV24)

`Cmd::TempoRamp`: f = target bpm (30-300), a = bars (1-64; 0 stops where it is). The tempo runs from now to the
target in a straight line over `a * 384` ticks of the playing song: it waits while stopped and counts again on
PLAY. It writes the project's tempo block by block, so the tempo knob, the display and the saved tempo are
what you hear; **a hand on the tempo (the knob, a tap, UNDO) ends the ramp** (the tempo is not what the ramp
last wrote), as does following an external clock. One undo step takes the tempo back to where it started (and
so stops the ramp). A ramp counts as the hand's tempo for sections (WM3). TEMPO GLIDE (LV29) is the other
way, into a waiting project, and the two do not mix: a glide while a ramp runs is the glide's tempo until it ends.

## 8. LOCK

The owner's feature table describes STRATA's LOCK as "stash the sound, jump, swap back" [A121]. The owner picked
the recommended way (2026-12-14): **the sound is stashed in a spare scene**, stored scene 8 (`kLockScene`).

`Cmd::Lock`, one pad (CLIP and MASTER, row 3 column 5; DELETE + the pad empties the stash):

- scene 8 empty: the sound of every track (the machine and every parameter a scene can hold, as a scene captures
  them: not VOLUME and PAN) goes into scene 8. One undo step.
- scene 8 holds a sound: the sound now and the stash **trade places** (each track's machine, through the same
  path as a machine change, then its parameters), so a third press swaps back. One undo step; the machines'
  voices restart on the swapped machine, a parameter only moves.
- scene 8 sitting at A or B (the crossfader plays it): refused with a toast, nothing is touched.

What does not come back: a track's preset voice bytes and name when the machine stays, its effect inserts, its
sends, its pattern. The sound it swaps is the track's own; a parameter a crossfader scene A / B overrides keeps
the scene's say. The pad glows when scene 8 holds a sound (`EngineView.lock_on`); the player has seven scenes
left to use, scene 8 is LOCK's.

## 9. Controls

The owner approved the proposals of this section (2026-12-14); with three changes where the control map had
moved on or had no room. Built in `personalities/step/extras_panel.cpp`, `test_surface_seqextras`.

| Feature | Control |
|---|---|
| EUCLID | CLIP and MASTER row 5 column 3 (the pad EUC), held: Q1 HITS, Q2 ROTATE, Q3 STEPS (0: the track's length). The release writes, so a tap writes with what was set last and a turn is one undo step, not one a detent. SHIFT at the press adds the hits to the trigs there. *Change:* a pad of its own, not the GEN pad held (a press on GEN is GEN) |
| COPY RANGE | COPY held, a step pad held, a second step pad: the range; release both, then the destination (a further press copies again). While the range is made Q1 TRANSPOSE (a semitone per two detents) and Q2 NUDGE (a tick a detent) show on the Q-Links and the OLEDs. One step stays the old COPY |
| MOD | SHIFT + MIXER latches the MOD page (again, or a mode button, closes): Q1 MOD 1 SHAPE, Q2 FREE, Q3 RETRIG, Q4 RATE (Hz when FREE; on bars it is the FX bank's RATE knob); Q5 MOD 2 SHAPE, Q6 RATE, Q7 DEPTH, Q8 DEST; SHIFT + turn Q5 is MOD 2 RETRIG, SHIFT + Q6 its FREE. *Change:* a latched page on SHIFT + MIXER, not ARP's held button (ARP has its own) |
| LIVE RND | CLIP and MASTER row 3 column 6: a tap arms 16 on the selected track (again: off), SHIFT: every track; held, Q1 sets N 1-16. *Change:* a pad of CLIP and MASTER, not "a track pad with the select held" (that is CLIP's clip launch now) |
| MUTE STATES | MIXER row 1 pads 1-8: SHIFT + pad recalls at the launch line, EDIT + pad stores, DELETE + pad clears (as the panel stores and clears elsewhere; no long press) |
| VARISPEED | The tempo page (TAP TEMPO held) Q4, half a semitone a detent, SHIFT + turn a tenth; SHIFT + touch and let go: 0. *Change:* both MASTER banks hold eight knobs, so none is free |
| TEMPO RAMP | The tempo page (TAP TEMPO held): Q2 RAMP TO (a BPM a detent; SHIFT + touch: the tempo now), Q3 OVER (bars 1-64), the jog push starts it, and stops one that runs |
| LOCK | One pad, §8 |

The touchscreen's equivalents wait for the design thread.

## 10. Files and tests

`core/mod.{hpp,cpp}`, `core/euclid.hpp`, `engine/seqextras.cpp`, `core/project.hpp` (`Track::mod`,
`Project::mute_state`, the step flags), `core/perform.cpp` (the step fields), `engine/perform.cpp` (RND, GLIDE
start), `engine/engine.cpp` (`mod_value`, the glide and MOD in `resolve_track`, LIVE RND's step), `core/projfile.cpp`
(`MODT`, `MODK`, `MUTS`), `ipc/commands.hpp` (`Cmd::Euclid` .. `ModSet`, `StepField::LockRnd`, `LockGlide`),
`ipc/views.hpp` (EngineView v53: `live_rnd`, `vari_tenths`, `tramp_*`, `mute_state_*`, `lock_on`, `sel_mod`),
`personalities/step/extras_panel.cpp` (the panel: pads, MOD page, ramp), `oled_pages.cpp` (the cards).
`tests/test_engine_seqextras.cpp` (RND spread and bounds, glide against the clock, Euclid and its undo, COPY RANGE
overlap, empty source and clamps, MOD waves and slots, the zeroed MOD against the old triangle, the file round
trip, mute states while stopped and playing, VariSpeed's exact rest, LIVE RND's steps, the ramp, LOCK's stash, swap,
undo and refusal). `tests/test_surface_seqextras.cpp` (every control above: the commands it sends, the pages it opens,
the pad it lights).

## 11. Open items

| # | Work | State |
|---|---|---|
| SX1 | The controls of §9 | **Done** on the panel (untried on the Force); the touchscreen's equivalents **Next** (design thread) |
| SX2 | LOCK (§8) | **Done**: option 1, a spare scene (untried on the Force); inserts and voice bytes do not come back (a second option, a runtime kit copy, stays open if they must) |
| SX3 | MOD destinations beyond the 16 sound parameters (FX parameters, the sends), a MOD 3 | **Idea** |
| SX4 | A glide that reaches the lock at the step's start or over several steps, a curve | **Idea** |
| SX5 | Try it on the Force: RND on a cutoff, GLIDE across a bar, VariSpeed on loops and the sampler, the ramp against a set | **Owner**, with the rehearsal (LV25) |
| SX6 | LIVE RND for the recording's position (`record.cpp`), and a RND range other than 1-N | **Idea** |
