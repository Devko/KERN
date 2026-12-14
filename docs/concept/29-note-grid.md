# 29: The note grid (piano roll)

Read after [03 §3](03-personalities.md#3-kern-step) (the step data) and [08](08-interaction-model.md). On
2026-12-14 the owner asked for a piano roll on the touchscreen ("clip launching with follow actions, input
looper, missing sounds, sample editing, piano roll, song-level automation"); the Force gap list has the row:
the stock Force edits notes in a grid and a list [V:S29], KERN edited them on pads and Q-Links only
([force gap list §7](../reviews/2026-12-14-force-gap-list.md#7-editing-on-the-screen)). Paths without a folder
are relative to `kern/`. Work item: SQ15 (BACKLOG §2.6).

## 1. What it is

A view on the steps, not a second sequencer. KERN's step holds one note (a pitch, a velocity, a length, a
micro-timing offset, and the rest of the performance depth, 03 §3), so the grid draws the selected track's
trigs as notes: **time along the steps, pitch up the semitones**, each note as long as its LENGTH and off the
line by its MICRO. Nothing is stored twice; a pad edit, a Q-Link, MUTATE or GEN changes the grid at once, and a
grid edit changes the step.

It lives on the STEP page. The **ROLL** key, where the page strip's "BARS" legend used to stand, opens it over
the grid and the lock lanes; its **STEP** key closes it. On the panel, **STEP SEQ pressed again while STEP SEQ is the mode** opens it on the STEP page, and once more closes it and the screen goes back to what the pads do (NG1, the owner 2026-12-14: the Force's press-again habit); any other page button puts it away. It shows on the STEP page only and is back with it (a page change leaves it alone). The header and the
Q-Link strip stay: the knobs keep working under it. It follows the selected track and the pattern on screen,
so a track select on the panel changes the grid.

```
 07 BASS   NOTE GRID | NOTES 12  G1 - G2 | ZOOM 16 STEPS [-][+] | [FOLLOW] | [STEP]
 STEP |1       5        9        13       <- ruler: steps, bars bold
 keys | . . . . ████ . . . . . . . . . .   <- 12 semitone rows, 28 px, black keys darker
      |                                         notes: ID colour, name inside; the hand's crop marks
 VEL. |  |   |   |   |                    <- one bar a note, drag to set the velocity
 SELECTED NOTE | PITCH | STEP | LENGTH | VELOCITY | MICRO |          |  | DELETE
```

## 2. Touch

| Finger | What it does |
|---|---|
| Tap an empty cell | A new note there: the pitch of the row, the track's TRIG bank for its length and velocity (as a pad press does). It is selected |
| Tap a note | Selects it (crop marks, its fields in the band) and sounds its pitch |
| Drag a note's body | Moves it: whole steps along, whole semitones up and down, previewed as the note will be; sounds each pitch it passes |
| Drag a note's right end (28 px) | Its length: the nearest length of the table ([03 §3](03-personalities.md#3-kern-step), 1/8 to 32 steps) to the length it would have |
| Drag in the velocity lane | The bar nearest the finger follows it: the lane's top is 127, its foot 1 |
| Drag the empty grid, or the ruler | Scrolls the grid (time and pitch; the ruler time only) and stops FOLLOW |
| Touch a key in the left gutter | Sounds that note; dragged, it scrolls the pitch |
| A field in the band, dragged up or down | PITCH (14 px a semitone), STEP (36 px a step), LENGTH, VELOCITY (2.5 px a value), MICRO (7 px a tick) of the selected note |
| DELETE (band, right) | Clears the selected note (the step: its locks and fields go with it) |
| ZOOM - / + | 8, 16, 32 or 64 steps across (150 to 19 px a step); the step in the middle stays there |
| FOLLOW | While the transport runs, the grid shows the window of steps the playhead is in, page by page, as the STEP page does. A scroll by hand turns it off |

**One gesture is one UNDO.** The screen previews a drag and sends a single `Cmd::EditNote` when the finger
lifts, with only the fields that changed; the engine writes the note and pushes its undo records as one group.
MICRO is the exception, a `NudgeStepField` that the engine already merges into one undo step per turn.

A note moved onto a step that already has a note **replaces** it (one note a step); UNDO brings both back.
The grid never moves a note past the track's length or outside 0..127, and the first step past the end refuses
a new note.

## 3. Reading the grid

- Rows are painted as a printed keyboard: black-key rows darker, a rule above every C, the C rows and the
  project key's root named in the gutter. With a key set (WM1) the in-key rows carry a mark in the gutter and the
  out-of-key rows are veiled a little; a chromatic key marks nothing.
- Every other beat is lifted lightly; the bar line is a rule. Past the track's length the columns are veiled
  and a heavy rule marks the end.
- A note in the track's ID colour is a trig; **hatched**, its probability is under 100 %; **hollow**, the track
  is muted; **ink**, it plays now. The selected note carries the hand's crop marks and a handle bar at its right end
  (only where the note is wide enough to keep a body of its own: under 42 px a drag is always a move, and the
  band's LENGTH field takes over).
- A note's length draws to the end of the track for the table's last entry ("to the end").
- The pitch window opens around the track's notes (their range centred, 12 rows; middle C when empty) and moves
  just far enough to show a note placed or dragged near its edge.

## 4. Engine

One command, `Cmd::EditNote` (`ipc/commands.hpp`, handled in `engine/noteedit.cpp`): track, step (where the note
is), `a` the step it goes to (-1 stays), `param` its note (-1 stays), `b` its length index (low byte, 0xFF stays)
and velocity (bits 8-14, 0 stays), built with `note_edit_b()`. A step without a trig gets one from the track's
TRIG bank first, so the same command adds a note. The note moves with everything it carries (locks, condition,
retrig, micro); the step it leaves is empty. One undo group (label STEP). It ends a MUTATE or GEN candidate as
every step edit does (`vary_settles`). No view field is new: the grid reads `trig_mask64`, `step_note64`,
`step_length64`, `step_micro64`, `step_prob64`, `step_flags64` and `velocity64` of the selected track
(EngineView v6 detail), and `key_root` / `key_scale`.

## 5. Tests

`test_engine_noteedit` (add, each field alone, the move as one undo step with its locks and micro, replace,
the length limit, track and step out of range, a 40-step track) and `test_ui_roll` (geometry, the pitch window,
hit tests, each drag's arithmetic, the commands, the key). The screen was also driven end to end on a desktop
engine with the factory project: a tap added a note, a body drag moved it two steps and two semitones, the
handle lengthened it, the lane set its velocity, a band drag changed its pitch and one UNDO took that last
change back. Screens: `/mnt/project-files/kern/screens/note-grid/`.

## 6. Not built, and open

| Id | Item |
|---|---|
| NG1 | **Hardware way in**: **done** for opening (STEP SEQ twice, `RollOpenKey` in `ui/app/routing.hpp`, `test_ui_roll`). Open: the jog or a Q-Link for zoom and follow, which needs the owner's pick of a control; the STEP SEQ page already uses most |
| NG2 | **Chords**: one note a step is the data model (SQ16); two notes at one pitch time cannot be drawn until it changes. Stacked notes would be rows of the same column |
| NG3 | **Pinch zoom** and two-finger scroll: the ZOOM keys and one-finger scroll stand in (the router's pointers are per finger, a gesture across two is not built) |
| NG4 | **Event list** (the Force's List Edit [V:S29]): the same notes as a table of step, note, length, velocity |
| NG5 | **Select and edit many**: a lasso or a bar range to move, copy, transpose, nudge or delete together (SQ8 is the copy range row) |
| NG6 | **Other fields in the lane**: probability, micro, a lock's value as the lane's choice, not only velocity |
| NG7 | **Quantize** the selected notes or the track (SQ17) from the grid's key row |
| NG8 | **Draw length by dragging out of an empty cell**, and a double tap to delete: both are common, both collide with scrolling and with a stray tap |

Assumption [A95] is the one thing only the Force can say: whether a 28 px row (3.3 mm on the 7-inch panel,
[01 §6](01-target-platform.md#6-display-drmkms-and-gpu)) is enough for a finger, with the 6 px the hit test adds above and below a note.
