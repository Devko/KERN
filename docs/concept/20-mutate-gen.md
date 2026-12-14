# 20: MUTATE and GEN in KERN STEP

The second part of the STRATA port. The owner approved the first seven STRATA live features in order on
2026-12-12 (BACKLOG §2.4, ST1-ST7) and on 2026-12-13 asked for "all the other features"; this document
covers two of them: MUTATE (a variation of a pattern, kept or thrown away) and GEN (new steps for a track,
with EVOLVE and GEN ALL). Paths without a folder are relative to `kern/`.

It was first built while STRATA's own `core/mutate` and `core/generate` were out of reach (the owner's PC
was off), from STRATA's feature list ("MUTATE (OK keeps, CLR reverts)", "GEN, EVOLVE, GEN ALL"), the ENERGY
port, which carries GEN's metric weights (`core/energy.hpp`), and KERN's step model. The same day it was
compared with STRATA's source [V:S5] and given what STRATA did better (§9, MG4). Whether the owner's habits
carry over is still an assumption [A83].

## 1. What it is, and what it is not

- **MUTATE**: a variation of the selected track's steps in the playing pattern, at an AMOUNT. The groove
  stays; its details move (§3).
- **GEN**: new steps for the selected track from what the track plays (kick, snare, hats, perc, bass, lead,
  chords), at a DENSITY, in the key the NOTE pads play (§4).
- **ALL**: either one on every track heard (not muted, not left out by a solo, not stopped).
- **EVOLVE**: while a candidate plays, a further light MUTATE every 1, 2, 4 or 8 bars, around the press's
  candidate (ORBIT) or adding up (DRIFT) (§5).

Both are tools inside KERN STEP, per track. A whole song (six parts over up to seven sections) is
GEN SONG, [50](50-gen-song.md): the same candidate, KEEP and REVERT, on its own MASTER panel (BACKLOG PS3). The
owner dropped the personalities as modes on 2026-12-14 and kept the song generator as a STEP feature, which
settles the order question Q7 as asked in (A84, withdrawn). `core/vary` and `core/spine` are separate composers; GEN SONG
does not call `core/vary`.

## 2. The candidate: hear first, then keep or revert

A press writes a candidate into the playing pattern, so it is heard from the next step, and keeps the steps
as they were. The candidate plays until it is ended:

| Ends it | How | What happens |
|---|---|---|
| KEEP | Jog push (the grammar's confirm, [08 §4](08-interaction-model.md#4-global-assignments)) | One undo step from the old steps to the candidate ("Undo: MUTATE A1") |
| REVERT | UNDO, or DELETE + the MUTATE or GEN pad | The old steps back; no undo step |
| Moving on keeps | An edit of steps (a step, a lock, a field, a clear, a copy, the length, speed or play mode), REC, a save, a pattern change | The candidate is kept first, then the edit runs, so the undo ring holds the steps in the order they were heard and a save never stores what UNDO cannot take back |
| A project load | | The old project keeps what it played; the undo ring is cleared by the load anyway |

A press again while a candidate plays draws again from the same steps: MUTATE MIX gives another variation
of the part as the first press found it, GEN another part. A player rolls until it fits, and nothing drifts
away from the original by pressing. MUTATE's other kinds (§3.1) go on from what plays, as STRATA's did:
ROTATE pressed twice is two steps, DENSER twice denser still; KEEP and REVERT still take or drop the lot. A
press of another kind (GEN after MUTATE, MIX after ROTATE) works on the candidate: generate a part, then
vary it. A press on other tracks keeps the playing candidate first. A MUTATE that changes nothing (an empty
track, only conditioned steps) says "MUTATE T3: nothing to change" and starts no candidate. MUTATE and GEN
are refused while recording, so a take never lands in a candidate.

## 3. MUTATE

Per plain trig (a trig with no condition), each with its own chance, scaled by AMOUNT (0-100 %, default 30):

- a **drop**, weak positions first (a 16th far more often than an 8th; never an anchor);
- a **move** to a free neighbouring step, one step on drums, up to two on melodic tracks; its locks travel
  with it;
- a **velocity** nudge, up to +-30 at 100 %;
- a **note** from the track's own notes, or an octave (bass: up; lead and chords: towards the middle of the
  line), on melodic tracks only, so a line stays in its key;
- an **accent** flipped; a short **roll** (2-3 hits at 1/32) on hats.

Per empty step: a **new hit**, a copy of the plain trig before it (its note, length and locks), most often on
the off-beat 8ths, then the 16ths. Drums get a ghost (55-80 % of the source's velocity), melodic tracks a
note from the line. How readily a track takes new hits follows its role: hats most, then perc, bass, lead,
snare, kick; chords never (a chord made up from nothing is not a variation).

**Never touched**: steps with a condition (FILL, 1:4 ... are structure), steps with locks and no trig (a
programmed sweep), the track's length, speed and play mode, and the **anchors**: the one of every bar on
every track, the four beats of a kick, the backbeat (steps 5 and 13 of each bar) of a snare. At AMOUNT 0 the
steps come out unchanged to the bit; a track with trigs never comes out silent.

### 3.1 Kinds

The above is **MIX**, the default. Held MUTATE + Q-Link 3 picks the kind the next press makes, STRATA's
mutations one at a time [V:S5]:

| Kind | What a press does | At AMOUNT 100 |
|---|---|---|
| MIX | The variation above | |
| ROTATE <, ROTATE > | The whole part one step earlier or later, wrapping at the track's length (conditions and locks move with it) | Any AMOUNT: one step |
| DENSER | New hits on the strongest free positions (off-beat 8ths first), copies of the trig before; ghosts on drums | 1 + AMOUNT x bars x 3 / 100 hits (one bar: 4) |
| SPARSER | The weakest plain hits go; anchors stay; one hit always stays | as DENSER |
| VELOCITY | Every plain trig's velocity moved | +-48 |
| MICRO | Every plain trig's timing moved | +-23 ticks (96 PPQN) |
| CHANCE | Every plain trig's probability moved (1-100 %); anchors keep theirs | +-40 points |
| NOTES | Every plain trig's note moved along the NOTE pads' scale | +-3 degrees |

Steps with a condition are never touched, except by ROTATE. STRATA's DENSITY redistributes the hits as a
Euclidean rhythm; KERN's DENSER and SPARSER keep the groove's positions instead, so a programmed kick keeps
its feel.

The role is the track's machine's ENERGY tier ([14](14-machines.md) descriptor): KICK, SNARE (also SAMPLER
and LOOP), HATS, PERC, CHORDS (VA POLY, POLYWERK, GRAIN), and a line split by the track's NOTE: below E3
(52) a BASS, else a LEAD; the MIDI machine plays a LEAD. One bar is written from the role's recipe, then
every further bar of a longer track is a light MUTATE of the first (12 %), the last bar of two or more a
stronger one (35 %, the turnaround). DENSITY is 0-100 % (default 50):

| Role | DENSITY low | DENSITY high |
|---|---|---|
| KICK | One and three (below 20 %) | Four on the floor, up to three 16th pickups |
| SNARE | Half time: the backbeat on 13 only (below 15 %) | Backbeat 5 and 13, ghosts on the 16ths, a flam into the bar; on a track of two bars or more, from 40 % a fill (steps 14-16 rising) in the last bar, more often the higher DENSITY |
| HATS | The off-beat 8ths (below 34 %) | Every 16th, accented off-beats, short rolls |
| PERC | Euclid 3 of 16, rotated | Euclid 9 of 16, some hits a fifth or an octave away |
| BASS | Either the rolling off-beat line or a spread (Euclid) line that leaves the one to the kick; notes mostly the root, the root on the one 60 % of the time, then octave, fifth, third, seventh; some slides; accents on 35 % of the off-beat 8ths and 15 % of the 16ths | More notes |
| LEAD | A walk on the scale from the root, third or fifth, reflected at its range's edges, the root on the one 60 % of the time, 1- and 2-step notes, some slides, accents as BASS | More notes |
| CHORDS | One long chord a bar, its root following a short progression (i; i VI iv v; i iv v i; i VI i v; i VI i iv; i III VI v) | Stabs on the bar's off-beats |

New trigs start from the track's new-step defaults (`step_make_trig`: NOTE, VELOCITY, LENGTH, PROB, SLIDE,
ACCENT), so a GEN on a tuned kick plays that kick. Melodic roles take their notes from the NOTE pads' scale
and root (the press carries them; `GenKey`), around the track's NOTE. Since WM1 the NOTE pads play the
project's key (saved with the project, `core/scales.hpp`), so GEN writes in it. Drums play the track's NOTE.

Velocities are drawn from STRATA's ranges per role and position: kick beats 112-127, pickups 80-100; snare
backbeat 105-125, ghosts 35-60; hats off-beat 8ths 95-115, beats 70-90, 16ths 45-75; perc 90-115, 60-80,
55-85; chords 90-118; lines 75-118 by position.

What was programmed stays, as in STRATA: a step with a condition is kept as it was; locks stay on their step,
on the new hit or as a lock-only step when no hit lands there, so a programmed sweep goes on; a new hit where
a plain trig was keeps that trig's micro and probability.

## 5. EVOLVE

Hold MUTATE + Q-Link 2: OFF (default), ORBIT 1, 2, 4, 8 bars, DRIFT 1, 2, 4, 8 bars (STRATA's two modes
[V:S5]). While a candidate plays in the playing pattern, on every n-th bar line (counted from the start of
play, like the launch lines) the candidate takes a further MUTATE of the last MUTATE press's kind (MIX after
a GEN) at half the AMOUNT (at least 5 %):

- **ORBIT** draws from the candidate as the last press wrote it, so the part moves around it and never
  wanders off;
- **DRIFT** draws from what plays, so the changes add up.

KEEP stops it and keeps where it got to; REVERT goes back to the steps before the first press. Every track of
the candidate turns on the bar line itself: 64 tracks of 64-step MIX take about 90 us on the host
(`test_vary` prints it). STRATA spreads its turns over the eight ticks before the line, one track a tick; KERN
does that only if the Force's DSP-time log shows the turn (MG5).

## 6. Controls

(Since WM10, 2026-12-13, MASTER uses CLIP's live shape: MUTATE and GEN are row 3 columns 3 and 4 in both
modes, and MASTER has no XY field.) The MASTER page held the performance pads (rows 1-3) above the XY field (rows 4-8); row 3 pads 7 and 8 were
free. CLIP's live layout ([08 §4](08-interaction-model.md#4-global-assignments), LV28) mirrors MASTER's pads
in columns 3-8; its row 3 columns 3-6 were dark. ADR-0010 puts printed labels first; the Force prints no
MUTATE or GENERATE, so these are pads of the page that already carries the performance moves.

| Where | Press | SHIFT + press | DELETE + press | Held + Q-Link |
|---|---|---|---|---|
| CLIP and MASTER row 3 column 3: MUTATE (yellow) | The selected track; again: another (MIX) or further (the other kinds) | MUTATE ALL | REVERT | Q1 AMOUNT, Q2 EVOLVE, Q3 KIND (of the next press), Q4 shows the track's role |
| CLIP and MASTER row 3 column 4: GEN (violet) | The selected track; again: another | GEN ALL | REVERT | Q1 DENSITY, Q4 shows the track's role |
| Jog push (any mode but MENU and the preset browser) | KEEP while a candidate plays | | | |
| UNDO | REVERT while a candidate plays | | | |

The pads are dim at rest; the kind whose candidate plays breathes on the beat, and flashes on each new draw
(a press, an EVOLVE step). With DELETE held both glow in the delete colour while a candidate plays. Held, the
OLEDs show AMOUNT or DENSITY, EVOLVE, KIND ("NEXT PRESS"), the track's role, and on Q8 "PUSH: KEEP" while a
candidate plays. A press is sent on the press, not the release, so a held pad turned for its settings has
already rolled; the setting counts from the next press. The surface keeps the KIND (it is not in the view)
and sends it with each press. The toast names what to do: "MUTATE T3 MIX 30%: push keeps, UNDO reverts".

The screen (MG3, from `EngineView` v32 `vary_kind`, `vary_pattern`, `vary_tracks`, `vary_seq`,
`mutate_amount`, `gen_density`, `evolve`, the selected track's `vary_role`, and `SurfaceView.vary_held` /
`knob_page` 10; `kern/ui/DESIGN.md` "MUTATE and GEN"): a candidate is undecided, so it is amber
(pending), never the hand or a record / delete. Held, the Q-Link strip shows the OLEDs' cells (AMOUNT or
DENSITY, EVOLVE, the track and its role, PUSH: KEEP in amber) and the band says what Q1 / Q2 set. While a
candidate plays, on every page but MENU, the band's amber pill names it ("MUTATE BASS", "GEN ALL · 8")
with "JOG PUSH keeps · UNDO reverts · evolves at bar 85"; STEP frames the track's grid amber and its plate
carries the candidate, AMOUNT or DENSITY, EVOLVE's next bar line and KEEP / REVERT keys (the screen's own
way to end it); PERFORM frames the candidate's rows amber with MUTATE / GEN · DRAW n; MIXER's MASTER view
has MUTATE and GEN cells in pad order after the effects (a tap is the pad). Each draw lands on the steps
it changed as receipts; KEEP rings the rows; the engine's toasts say the rest ("MUTATE kept: UNDO takes it
back").

## 7. Engine

- `core/vary.{hpp,cpp}`: `mutate_track` (MIX), `mutate_kind` (§3.1) and `generate_track`, pure functions of a `TrackPattern`, a role, a
  seed and one amount; integer only, no allocation, about 1.7 KiB of stack for a 64-step bar copy. Each draw
  is a hash of (seed, step, what); the engine's seed mixes a draw counter, the frame and the track, so two
  presses never give the same draw.
- `engine/vary.cpp`: the candidate. Commands `Cmd::Mutate` (b = the key | the kind << 16), `Generate` (b =
  the key, `gen_key_pack`),
  `VaryEnd` (KEEP / REVERT), `VarySet` (AMOUNT, EVOLVE, DENSITY; live settings, not saved). The steps as
  they were live in a stash made at `init` (3 x 64 `TrackPattern`s: the steps before, what MIX and GEN draw
from, ORBIT's centre; 332 KiB). Undo labels `Mutate`,
  `Generate`; one group for every track of an ALL.
- Real time: a press runs on the audio thread like every edit; a 64-step track is a few thousand integer
  operations, a GEN ALL of 16 tracks well under a block on the host; the device bench (BACKLOG AU2) measures
  it with everything else.
- Tests: `tests/test_vary.cpp` (anchors, conditions and lock-only steps untouched, amount 0 to the bit,
  never silent, melodic notes from the line, more amount more change; GEN's recipes, key, every bar, the
  shape kept), `tests/test_engine_vary.cpp` (candidate, KEEP, REVERT, UNDO, REDO, moving on keeps, ALL
  leaves muted tracks, refused while recording, a pattern change keeps, EVOLVE drifts and REVERT goes all
  the way back), `tests/test_surface_vary.cpp` (pads in MASTER and CLIP, SHIFT, DELETE, jog push, hold +
  Q-Links, the key GEN sends, the lights). MG4 added: each kind's rules and spans, GEN keeping conditions,
  locks, micro and probability, STRATA's velocity ranges, the snare fill; ROTATE pressed twice, ORBIT and
  DRIFT (pinned with ROTATE, which is exact), nothing to change; the KIND knob and what a press sends.

## 8. Work

| # | Work | State |
|---|---|---|
| MG1 | `core/vary`, the engine's candidate, EVOLVE, undo, view | **Done** 2026-12-13, host-tested |
| MG2 | The panel: MASTER and CLIP pads, SHIFT, DELETE, jog push, hold + Q-Links, OLED page, LEDs | **Done** 2026-12-13, host-tested |
| MG3 | The screen: the candidate's tracks marked on STEP and PERFORM, KEEP and REVERT buttons, the settings on the strip | **Done** 2026-12-13 (*design*), demo-tested (`test_ui_vary`; screens `kern/screens/mutate/`): the strip, the band's prompts, STEP's plate with KEEP / REVERT, PERFORM's rows, MASTER's cells, the receipts. Engine needs (`kern/ui/DESIGN.md` "Open"): KEEP and REVERT told apart, EVOLVE's next bar, the steps changed since the first press, every track's role. Not yet run against kern-engine |
| MG4 | Compare with STRATA's `core/mutate` and `core/generate`; carry over what STRATA did better [A83] | **Done** 2026-12-13 (§9): kinds on Q3 (the owner picked "kinds on a knob, keep audition"), ORBIT and DRIFT, GEN's ranges, fill, root on the one, progressions, programmed steps kept |
| MG5 | Play it on the Force: tune the chances and recipes by ear, the AMOUNT and DENSITY defaults | **Owner**, with the rehearsal (LV25) |
| MG6 | A project key (scale and root saved with the project) for GEN, TRANSPOSE in key and the NOTE pads | **Done** (WM1, 2026-12-13) |
| MG7 | LIVE RND and LOCK (STRATA's other moves of this family) | **Idea**, BACKLOG SQ9 |
| MG8 | STRATA's other GEN settings: RANGE (1-3 octaves), LEAP (jump size on lines, fill chance on drums), WHAT (BOTH, RHYTHM only, NOTES only: new notes on a kept rhythm) | **Idea**: each one more Q-Link on the held GEN page |

## 9. Compared with STRATA (MG4)

Read 2026-12-13 from STRATA's source at `db936ae` [V:S5], read-only. What KERN took, and what it keeps
differently on purpose:

| STRATA | KERN |
|---|---|
| One mutation kind a press (UP / DOWN picks it), each press its own undo step, accumulating | Taken as the kinds on Q3 (§3.1), with the owner's choice of keeping the audition: a press is a candidate, KEEP is one undo step for all presses, REVERT goes back to before the first. MIX (KERN's mixed variation, redrawn from the same steps) stays the default |
| "T3 NOTHING TO MUTATE" | Taken: "nothing to change", no candidate |
| DENSITY: hits redistributed as a Euclidean rhythm | DENSER / SPARSER keep the groove's positions and the anchors |
| MUTATE acts on every on step and has no anchors | Plain trigs only; anchors kept (the one, a kick's beats, a snare's backbeat) |
| GEN: per-role velocity ranges, snare fill in the last bar, hats ratchets, root on the one (60 %), a walk reflected at the range, accents 35 % / 15 %, five progressions | Taken (§4); ratchets were there already; the fill's chance follows DENSITY, as KERN has no LEAP (MG8) |
| GEN leaves locks, conditions, micro and probability alone | Taken (§4) |
| GEN settings DENSITY, RANGE, LEAP, WHAT; TYPE per track, saved | DENSITY only; the role comes from the machine (14); RANGE, LEAP, WHAT are MG8 |
| Key from the pattern's saved root and scale | The NOTE pads' key, sent with the press; a project key is MG6 |
| EVOLVE per track, ORBIT or DRIFT, edits merged into HOME, no undo spent | ORBIT and DRIFT taken (§5), on the candidate: KEEP or REVERT ends it as any candidate |
| EVOLVE turns spread over the ticks before the bar line | Not taken until measured on the Force (§5) |
| Seeds from a saved per-pattern seed, so a reload draws the same | Not taken: KERN draws from a counter and the frame; a kept candidate is saved, a rolled one is gone, which the audition makes fine |
| LIVE RND (play order RND 1-16 on armed tracks, never written) | KERN's play mode RND (SQ4) is written to the pattern; a live, unwritten one is MG7 |
