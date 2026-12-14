# Workflow and music review, 2026-12-13

How well KERN STEP lets a player make a track and then perform that track live, read from the code a day after
the live performance review. Asked by the owner on 2026-12-13: "After we build now more and more perform another
workflow and musical approach review", and "Not just making, also performing it afterwards live". Findings are
ranked; each has a fix and a backlog row ([BACKLOG §2.8c](../BACKLOG.md#28c-workflow-and-music-review-2026-12-13)).
Nothing here changes code.

## 1. Scope, method, conventions

- **State reviewed**: GitHub `main` at `10cbdd7` (after PR 28-30: LOOP grid, track names, pad map), the binding
  table ([bindings.md](../cheatsheet/bindings.md), 158 bindings), the engine and control-map code a player reaches,
  the screen design brief (`kern/ui/DESIGN.md`) and the showcase song's generator (`kern/tools/showcase/`).
  The effects design (doc 25, PR 32) was open and is read as a plan, not as code.
- **Owner reports of 2026-12-13** that this review starts from: the workflow is "not always clear"; a latched
  EDIT hijacked the mode buttons (fixed, UI21); ENERGY, master volume, sample loading and sample editing could not
  be found; no track renaming (built since, UI23) and no effect depth or length (built since, PR 24); the pads'
  sensitivity is unreliable; the effects feel thin. Musical direction: melodic techno, minor keys, pads, a strong
  melody, not happy trance ([NOCTURNE](../../kern/tools/showcase/README.md)).
- **Method**: six real tasks walked end to end against the binding table and the code (§3), counting panel actions
  (a press, a hold + press, or a knob turn each count as one), dead ends, and controls that live in different places
  for no reason. Nothing ran on the Force for this review.
- **Earlier reviews**: the [live performance review](2026-12-12-live-performance-review.md) (LP1-LP20, LD1-LD6,
  all decided and built) and the two binding reviews ([control bindings](2026-12-13-control-bindings-review.md),
  [key bindings](2026-12-13-key-binding-review.md)) are not repeated. This review looks at what they did not:
  the path from an empty project to a finished track, and from a finished track to a set.
- **Tags** as in the [conventions](../concept/README.md#conventions). Comparisons with Elektron boxes, MPC, the
  stock Force (beyond the v1.0 guide [V:S14]), OP-Z and Ableton are **the reviewer's product knowledge**, not
  checked sources; they motivate fixes and settle nothing.
- Findings and their backlog rows share ids `WM1`-`WM17`; the owner's decision is `WD1`.

## 2. Verdict

KERN can now hold a whole track: 128 patterns of up to 64 steps with per-track speed, kits per bank, a chain with
song sections, 14 machines, presets, MUTATE and GEN, samples, resampling. Performing is strong where the live review
pushed: launching and cancelling at the line, mutes at the line, perf FX with depth and time, kills, loops, scenes and
the crossfader, RESET PERFORM, the set list with tails and tempo glide.

What is weak is the join between the two halves, and the musical frame around them:

1. **KERN does not know the key of a song.** The NOTE pads start in C major after every boot, nothing is saved with
   the project, and chords are parallel shapes. NOCTURNE, the owner's reference, could not be entered on the device
   in reasonable time (WM1, WM2).
2. **The song you made fights the hand that performs it.** A song section overwrites the player's mutes and snaps
   the crossfader; holding a breakdown or skipping ahead needs a trip to NAVIGATE (WM3, WM4). There is no way to
   write the song by playing it (WM5).
3. **Things exist but cannot be found.** Every complaint about a missing control today was about a control that
   exists one or two layers down (WM6, WM7, WM8).
4. **The hands cannot trust the pads**: sensitivity unmeasured, and the same performance pads sit in two different
   shapes in CLIP and MASTER (WM9, WM10).

## 3. Six tasks, end to end

Counts are panel actions with the screen as a reader only, except where a step needs a touch.

### 3.1 W1: from an empty project to an 8-bar loop in F minor

Target: kick, hats, an off-beat bass, pad chords Fm7 - Dbmaj7 - Bbm7 - Cm7 two bars each, a lead; 118 BPM.

| Step | Actions | Notes |
|---|---|---|
| New project | 3 | MENU, row 1 pad 8 twice. 8 tracks KICK, SNARE, HAT, HAT, VA, VA POLY, VA, PERC at machine defaults, 124 BPM (`core/project.cpp project_init`) |
| Tempo 118 | 1 | Hold TAP + jog |
| Key F minor | 4 | SHIFT + NOTE, Q1 SCALE, Q2 ROOT, close. **Lost at the next start**: the key is the surface's state (`step_map.hpp` `scale_ = 0, root_ = 0`), not the project's (WM1) |
| Kick and its sound | 5 + 5 | STEP SEQ, four pads; SHIFT + LOAD, category pad, jog, push, push |
| Hats by GEN | 4 | TRACK 3, CLIP, GEN pad, jog push to keep |
| Make the melodic tracks 8 bars | 4 a track | SHIFT + STEP SEQ, Q6 SPEED 1/2X, hold LAUNCH 1 + pad for the length, close; 64 steps at half speed is 8 bars. Not discoverable: the length is in steps on one control and the speed on another (WM14) |
| Bass, 16 off-beat notes | 32 + 5 | Hold a step + a key pad, per note; then a preset |
| Pad chords | 4 x 3 + 5 | Per chord: hold the step, the root's key pad, turn CHORD on the right knob bank to MIN7 or MAJ7. The player has to know that the VI chord is major (WM2) |
| Lead by REC | 3 + playing | SHIFT + REC for the count-in once, REC, play, REC |

About 100 actions before the loop plays, about a third of them spent on the key and on harmony that KERN could
supply. Two dead ends: the key is gone after a restart, and parallel chords sound out of key unless locked per chord.

### 3.2 W2: from the loop to a 4-minute track

At 118 BPM four minutes are about 118 bars: in NOCTURNE's shape, 11 chain slots.

| Step | Actions | Notes |
|---|---|---|
| Variations of the loop | 3 each + edits | CLIP: hold COPY, source pattern, destination pattern; then select the copy and edit it |
| Remove the kick for a break | 2 | DELETE + TRACK 1 on the copy, or leave it to the section's MUTES |
| The chain | 1 + 11 | NAVIGATE, hold NAVIGATE + a pattern per slot |
| Sections | 2-4 a slot | Hold the slot + Q-Links (REPEAT, MUTES, ENERGY, MORPH), or set the state live and EDIT + slot |

About 60-80 actions, all on the panel and readable on CHAIN's blocks. It works; it is slow because the song is
written cell by cell although the player could play it once (WM5).

### 3.3 W3: performing the track from W2 live

The chain plays the song. The moves a melodic techno set makes, and what they cost now:

| Move | Actions | What goes wrong |
|---|---|---|
| Throw a delay, kill the low end, loop a bar | 1 each | CLIP's live layout; fine |
| Mute the bass for the last 4 bars of a section | 2 | **The next section's MUTES undo it**, and drop a mute still waiting for the line (`engine/song.cpp section_enter`) (WM3) |
| Hold the breakdown longer than written | 4 | NAVIGATE, LAUNCH 1 (chain off), later LAUNCH 1 again, back to CLIP; the perf pads are gone while in NAVIGATE (WM4) |
| Skip to the drop | 2 | NAVIGATE, the slot's pad (jump at the end) (WM4) |
| Ride ENERGY into the drop | 3 | MASTER, KNOBS to MASTER 2, Q7: MASTER's pads replace CLIP's, in another shape (WM7, WM10). A section that sets ENERGY snaps it back at its first step |
| Ride the crossfader | 1 | **A section with MORPH snaps the morph** (`snap_xfade`) while the fader is under the hand; the fader then has to be picked up [A71] (WM3) |
| Filter the master | 2 | MASTER, Q3 (or a PERFORM macro, if learned: an empty project has none, WM13) |

Three pad layouts (CLIP, NAVIGATE, MASTER) in one song, and two places where the song overrules the player.

### 3.4 W4: catching an idea

REC replaces a cycle, then adds; UNDO takes a pass back; JAM REC records the audio of the set. What is missing is
the most common case: the idea played on the keys before REC was pressed is gone. Doc 10 proposed capture
([10 §2.14](../concept/10-force-workflow-study.md#214-recording-overdub-capture)); it has no row and no control (WM11).

### 3.5 W5: a sample onto a track

| Step | Actions | Notes |
|---|---|---|
| Pick the track | 1 | TRACK n |
| Make it a SAMPLER | 3 | SHIFT + LOAD, the SAMPLER pad, push to keep |
| Reach the files | 2 | EDIT, then **touch** SAMPLES on SOUND's zone map: no panel path (15 SP7, panel part not built) |
| Find and hear the file | 2-4 touches | Folder rows, a file (audition on the cue) |
| Assign | 1 touch | ASSIGN TO TRACK |
| Slice | 2 | Q-Links MODE SLICE, SLICES AUTO on bank 1 |

About 10 actions across panel and screen; the owner did not find the path. Resampling is short (SHIFT + MASTER,
pad 23) and good (WM8).

### 3.6 W6: a set of several songs

The set list, SHIFT + MENU for the next song at the line, send tails through the swap and TEMPO GLIDE make this
the best-covered task. Within each song the W3 issues apply.

## 4. Findings, ranked

### 4.1 P0: the musical frame and the join between making and performing

**WM1. A project has no key.** KERN's code says so: "KERN projects have no key, so it is STRATA's SEMI mode;
STRATA's in-key mode waits for a project key" (`engine/moves.cpp`). The NOTE pads' scale and root are the surface's
state, C major after every start (`personalities/step/step_map.hpp`), not stored: the factory demo is in G minor
(`core/factory.hpp`) and NOCTURNE in F minor, and both open with the pads in C major. GEN and MUTATE take the
pads' key from the command (`core/vary.hpp` GenKey), so a GEN after a restart writes a C major line into an F minor
song. TRANSPOSE moves by semitones, so +2 leaves the key.
*Fix*: KEY (root and scale) stored in the project; SHIFT + NOTE's Q1 / Q2 edit it; the header shows it ("F MIN");
NOTE pads, GEN, MUTATE, the arp's range and the drum layout's melodic tracks follow it; TRANSPOSE gets an IN KEY
mode (degrees, not semitones). A new empty project takes the key of the last one opened. Then WM2.
*Cost*: low to medium: a project chunk, a view field, the surface reading it. Row **WM1**.

**WM2. Chords are parallel shapes.** VA POLY, WAVE POLY and FM4 stack a fixed shape on each note (CHORD: OFF, MIN,
MAJ, MIN7, MAJ7, SUS2, SUS4, MIN9, 5TH, OCT; `core/params.hpp` kChords). GEN's chord recipe writes the roots of
i - VI - iv - v (`core/vary.cpp` kProgressions); with CHORD at MIN the VI and III come out minor, outside the key.
NOCTURNE got its Fm9 - Dbmaj7 - Bbm7 - Cm7 only with a CHORD lock on every bar (`nocturne.cpp`).
*Fix*: CHORD choices IN KEY 3, IN KEY 7, IN KEY 9: stacked thirds of the project key (WM1) on the step's note. In F
minor the four roots F, Db, Bb, C then give Fm7, Dbmaj7, Bbm7, Cm7, NOCTURNE's progression, from four plain notes.
Next to it a VOICING choice (CLOSE keeps each chord's notes nearest the last chord's, so a pad moves smoothly) and a
CHORDS layout in NOTE: a row of the key's seven chords per octave, one pad one chord ([10 §3](../concept/10-force-workflow-study.md#3-top-10-changes-for-kern)
item 9, UI9). The Force has chord and progression pad modes and OP-Z gives chords their own track (reviewer
knowledge).
*Cost*: medium: the poly machines' note allocation and a NOTE layout. Row **WM2**.

**WM3. The song overrules the performer.** At each chain slot `Engine::section_enter` sets what the section names:
mutes (and it clears a mute waiting for the line), scenes, MORPH (snapping the crossfader), ENERGY, TRANSPOSE, tempo.
A mute played live lasts until the next slot; a crossfader ride jumps when a slot with MORPH starts.
*Fix*: **the hand wins**. A field the player changed since the slot started (a mute, the morph, ENERGY, TRANSPOSE)
is the player's until the player gives it back; later sections leave it alone. BACK TO SONG gives every field back
at the next line (proposed: SHIFT + LAUNCH 2 in CLIP, next to WM4's buttons; RESET PERFORM also gives back ENERGY and
TRANSPOSE). The CHAIN page marks a field the hand holds. Sections also get a RAMP choice for MORPH and ENERGY
(OFF, the slot's length): a build rises over the section instead of jumping at its first step. Ableton handles the
same conflict with "back to arrangement" (reviewer knowledge).
*Cost*: medium: engine state per field, the view, one binding. Row **WM3**.

**WM4. Song control is in another mode.** Holding a section or jumping needs NAVIGATE: LAUNCH 1 turns the chain off
and on, a slot pad jumps (bindings.md "NAVIGATE"). While there, CLIP's kills, loops and effects are off the pads.
LAUNCH 1 and 2 do nothing in CLIP (binding review R9).
*Fix*: in CLIP, with the chain on: LAUNCH 1 = HOLD (the playing slot repeats until LAUNCH 1 again; the chain stays
on and carries on from there), LAUNCH 2 = NEXT SECTION at the launch line (SHIFT: now; again: cancel). NOW / NEXT
reads "HOLD" and the next slot's name. With the chain off they keep doing nothing.
*Cost*: low: two bindings onto commands that exist (ChainEnable, ChainJump). Row **WM4**.

**WM5. A song is written cell by cell, never by playing it.** ARR REC is **Planned** (SQ7). Making W2's song costs
60-80 actions; performing it is what the player does anyway.
*Fix*: ARR REC in STEP: while armed (proposed: SHIFT + LAUNCH 1 in CLIP, or a row on SHIFT + REC's page), every
pattern launch becomes a chain slot with its repeats, and the mutes, scene picks, morph and ENERGY at each launch
become that slot's section. Stopping ends the take; UNDO takes it back whole. With WM3 the result is a song that
plays back and can still be bent by hand: rehearsing it is writing it.
*Cost*: medium: on top of the chain, sections and capture (LV34) that exist. Row **WM5**.

### 4.2 P1: clarity of the workflow

**WM6. "Where is X?" has no answer on the device.** The screen answers what the next press does (`hints.cpp`), the
pad map what each pad does (UI22), the cheat sheet everything on paper. Nothing answers "where is ENERGY": 158
bindings, ten pad layouts, seventeen hold layers. Each missing control the owner reported was there: ENERGY is
MASTER, KNOBS, Q7; master VOLUME is MASTER, Q1, on a page titled MIXER; samples are behind a touch on SOUND.
*Fix*: a FIND page on MENU's empty row 8: eight categories (TRACK, SOUND, SAMPLES, SONG, MASTER, PERFORM, RECORD,
PROJECT); a pad lists the category's functions, each with its path as printed on the panel ("ENERGY: MASTER, KNOBS,
Q7"); jog + push goes there (opens the page, sets the knob bank). Generated from [bindings.txt](../cheatsheet/bindings.txt)
and the parameter tables with the same sync check as the cheat sheet, so it cannot drift.
*Cost*: low to medium: a menu page and a generator. Row **WM6**.

**WM7. One home per thing, the played things first.** The places are mostly right (a track's sound: EDIT; the song:
NAVIGATE; the project: MENU); the exceptions are what the owner could not find. MASTER opens the MIXER page; its
first knob bank is set-up values (DLY TIME, DLY FDBK, REV SIZE, REV TONE) and the values played live are on the
second bank behind LOOP MIX and FX GLIDE (`oled_pages.cpp` Master).
*Fix*: MASTER bank 1 = what is played: VOLUME, FILTER, ENERGY, TRANSPOSE, SWING, LOW, MID, HIGH; bank 2 = set-up:
COMP, WARMTH, DLY TIME, DLY FDBK, REV SIZE, REV TONE, LOOP MIX, FX GLIDE. MASTER shows the master column large
with its live state, not the track mixer. The analog master knob stays the PA's level (it sends nothing [V:S18]);
the screen's VOLUME says "KERN LEVEL, before the analog knob".
*Cost*: low: tables, one page; a knob-layout change, so the owner decides. Row **WM7**.

**WM8. Samples need the screen and ten actions.** (W5.) The panel part of SP7 is **Next** and not built.
*Fix*: on a track whose machine takes samples (SAMPLER, LOOP, GRAIN), LOAD opens the browser at the SAMPLES level:
jog through folders and files with audition on the cue (CLICK OUT's path, as on screen), push assigns, SHIFT + push
assigns a folder as zones. In SHIFT + LOAD's machine browser a SAMPLES pad on row 1 does the same on any track and
turns it into a SAMPLER (a file named `-<bpm>bpm` into a LOOP). Three to four presses. On SOUND, the zone map opens
the browser by itself when the track has no samples.
*Cost*: low to medium: the engine commands exist (`Cmd::SampleBrowse`, `SampleAssign`, `SampleAudition`). Row
**WM8** (with SM6 SP7).

**WM9. Pad sensitivity is unmeasured and the owner finds it unreliable.** AU14 waits for a device run with SSH
logging [A75]; SE8 waits for AU14.
*Fix*: SETTINGS > AUDIO > PAD TEST: hit a pad, the screen lists the last 16 hits' velocity and first pressure, and
the spread from soft to hard. Two minutes of the owner's hits settle AU14 without SSH. The curve (SOFT, LINEAR, HARD,
FIXED) and a threshold follow in the same section (SE8). STEP's new steps take the strike's velocity (UI9 item 4)
only once the curve is trusted.
*Cost*: low. Row **WM9**.

**WM10. The same performance pads sit in two shapes.** CLIP's live layout and MASTER hold the same kills, loops, 14
effects and MUTATE / GEN at different places (`step_map.hpp clip_master_pad`): kill LOW is pad 3 in CLIP and pad 1
in MASTER, loop 1 bar pad 11 and pad 5, the effects two columns in CLIP and two rows in MASTER, MUTATE pad 19 and
pad 23. A hand trained in one mode misses in the other, and W3 uses both.
*Fix*: MASTER's columns 3-8 take CLIP's shape exactly; MASTER's columns 1-2 carry what CLIP has not (JAM REC and
its stop, RESAMPLE, the scene pads). XY stays on SHIFT + NAVIGATE (XYFX) and leaves MASTER's rows 4-8. Cheap now:
nothing of it has been played live yet (LV25); after the rehearsal it costs relearning.
*Cost*: low: bindings, feedback, the pad map, the cheat sheet (its sync check catches every row). Row **WM10**.

**WM11. An idea played before REC is lost.** (W4.)
*Fix*: CAPTURE: KERN keeps the last 8 bars of notes played on the keys, the drum layout and note repeat, per
track; COPY + REC writes them into the pattern, at the length played (1, 2, 4 or 8 bars, from the first note on a
bar line), quantized by the record setting; one undo step. COPY + REC is unbound, and R3's rule needs a row for each
COPY use, which this is. MPC and later Force firmware have retrospective recording (reviewer knowledge; the v1.0
guide has none [V:S14]).
*Cost*: low to medium: a ring of note events on the engine side. Row **WM11**.

### 4.3 P1: making music fast

**WM12. A new project starts nowhere.** NEW gives eight machines at their defaults in C major at 124 BPM; DEMO
gives the G minor factory set. The owner's taste is in NOCTURNE, which only exists as a finished song.
*Fix*: NEW FROM TEMPLATE: any project marked TEMPLATE on PROJECTS is offered by NEW (row 1 pad 8 held). Ship one:
MELODIC, from NOCTURNE: its 16 sounds, kits, sends, macros, key F minor, 118 BPM, empty patterns at half speed
for the melodic tracks. Its sounds also become factory presets (a NOCTURNE set in each machine's list).
*Cost*: low. Row **WM12**.

**WM13. An empty project has no PERFORM macros.** Learning one is SHIFT + KNOBS and four knob turns. NOCTURNE's
four (ARP OPEN, SPACE, BASS DRIVE, DARK) are what made it playable.
*Fix*: templates carry their macros (WM12); for other projects an AUTO MACROS action on the PERFORM bank fills empty
macros from the tracks' roles (the role GEN already reads): OPEN (cutoff of the leads and chords), SPACE (reverb and
delay sends of the melodic tracks), DRIVE (bass), DARK (master filter down), BUILD (ENERGY up and hats' decay).
*Cost*: low. Row **WM13**.

**WM14. Long phrases are a two-knob trick.** Melodic techno moves a chord every two bars and phrases in eight
(NOCTURNE). A track is 16 steps at 1X by default; eight bars need SPEED 1/2X on one knob and 64 steps on another
gesture (hold LAUNCH 1 + pad).
*Fix*: a BARS knob on SHIFT + STEP SEQ (1, 2, 4, 8, 16 bars) that sets steps and speed together (the finest speed
that fits); lengthening copies what is there to fill the new bars (several grooveboxes do this; reviewer knowledge), so a
one-bar idea becomes an eight-bar part to vary.
*Cost*: low. Row **WM14**.

**WM15. Headroom is the limiter's job and nobody sees it.** The newer factory presets are levelled to about -19 LUFS each
(BACKLOG SN23); "headroom with realistic 16-24 different tracks is the limiter's job" (`kern/machines/QUALITY.md`
"Master"); no page shows gain reduction. A dense melodic techno mix of pads, reese and arp then reaches the PA as
a squashed kick.
*Fix*: a gain reduction readout on MASTER's VOLUME OLED and on the master column; a warning chip when it holds above
6 dB for 8 bars; templates (WM12) staged so a full section limits by at most 3 dB.
*Cost*: low. Row **WM15**.

**WM16. Effects for the genre.** The owner finds them thin; doc 25 (PR 32) designs inserts, four returns and master
slots. For melodic techno the first build should be the parts the genre lives on: a long plate or hall (4-8 s, a
synced pre-delay), a tape or ping-pong delay at 1/8D and 3/16 with filters in the feedback, the kick ducking pads and
bass with a release in note values, an ensemble on pads. Missing in doc 25 as read: a **send throw**: while a pad is
held the selected track's delay send goes to full and its feedback rides up, released it tails out, the most used
live delay move.
*Fix*: order FX2 and FX3 by the list above; add the throw as a perf pad in CLIP's live layout. A WAV A / B of
NOCTURNE before and after, for the owner's ears.
*Cost*: in the effects thread's work. Row **WM16**.

### 4.4 P2: noted

**WM17. Parts are not launched alone.** In STEP a pattern holds every track; keeping the drums while swapping the bass
line needs a pattern per combination. Mutes, kits per bank, sections and WM5 cover a set; track launch belongs to SQ7
and the CLIP personality (PS2). No change now. Row **WM17**.

What works and should stay: launch, queue and cancel at the line with the amber countdown; hints that name only
bindings that exist; MUTATE and GEN as candidates kept or reverted; the set list with tails and glide; the perf FX's
depth and time on a held pad; RESET PERFORM.

## 5. Against other instruments (reviewer knowledge)

| Capability | KERN today | Elektron | MPC / Force | OP-Z | Row |
|---|---|---|---|---|---|
| Project key that pads and generators follow | No (surface state, C major) | Keyboard scale on some models | Global key and scale in later firmware | Not known | WM1 |
| In-key chords | Parallel shapes | Not known | Chord and progression pad modes | A chord track | WM2 |
| Song plays, hand overrides | Song overwrites the hand | Song mode on newer models; mutes stay the player's | Arranger; Force launches scenes | Pattern chains | WM3, WM4 |
| Write the song by playing it | No | Not known | Arrangement record | Not known | WM5 |
| Retrospective capture | No | Not known | Yes | Not known | WM11 |
| Templates | No | Kit and pattern copy | Project templates | Not known | WM12 |
| Pattern length in bars | Steps and speed apart | Length and speed per track | Clip length in bars | Step count and speed per track | WM14 |
| Sample in a few presses | About 10, screen needed | Sample pool on a knob (Digitakt) | Browser, load to track | Not known | WM8 |

"Not known" means the reviewer does not know it well enough to say.

## 6. Decision for the owner

**WD1. What to build first.** The findings group into four packages; the threads can run them in parallel, but the
order matters for what the owner can play next.

| Package | Rows | Recommendation |
|---|---|---|
| Quick wins for clarity and key: the project key and in-key chords, FIND, the master's banks, one shape for the perf pads | WM1, WM2, WM6, WM7, WM10 | **First**: small, fixes most of today's complaints, and the pad shape is free only before the rehearsal |
| Perform the song you made: the hand wins, HOLD and NEXT in CLIP, ramps, ARR REC | WM3, WM4, WM5 | Second |
| Pads and samples: PAD TEST and the curve, samples from the panel, capture | WM8, WM9, WM11 | Third (PAD TEST may go with the first if the owner wants AU14 now) |
| Make music fast: templates, auto macros, bars, headroom, genre effects | WM12-WM16 | With the effects thread |

**The owner's answer** (2026-12-13 12:58Z): package 1 on the card, then "Let's try to fix all". Package 1 is built
in this thread; packages 2-4 run in parallel threads. Status per row: [BACKLOG §2.8c](../BACKLOG.md#28c-workflow-and-music-review-2026-12-13).

## 7. Assumptions

None new. Cited as they stand: A71 (crossfader catch window), A75 (pad velocity curve).
