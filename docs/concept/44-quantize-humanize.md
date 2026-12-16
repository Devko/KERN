# 40: Quantize and humanize

Read after [03 §3](03-personalities.md#3-kern-step). BACKLOG SQ17: tidy or loosen what was recorded,
after the fact. Recording already has a quantize at the moment of playing (LV19, SHIFT + REC Q1). Paths
without a folder are relative to `kern/`.

## 1. What it does

`core/quantize.hpp`: a step's place is its step line plus its micro-timing in 96 PPQN ticks.

- **QUANTIZE** pulls each trig of a track towards the nearest line of a grid (1, 2 or 4 steps; at 1X on a
  16-step bar that is 1/16, 1/8, 1/4) by a strength of 0 to 100 %. The result is the nearest step line
  and the micro-timing that is left (23 ticks at most, 11 at 2X). A trig can move to another step; it
  takes its locks and chord with it. Where the step it wants is taken it stays, as near as its
  micro-timing reaches. The destination wraps at the track's end. A range of steps may be given.
- **HUMANIZE** moves each trig by up to +-N ticks and +-V velocity, seeded: the same seed gives the same
  result, and the engine seeds from its clock so each press is another take.

Cmd::Quantize and Cmd::Humanize take one track or every track (255), apply to the playing pattern and
are one UNDO step however many tracks changed. A toast says how many notes moved, or that nothing did.

## 2. Controls

SELECT + REC quantizes the selected track to the step lines at 100 %. EDIT + REC humanizes it by +-6 ticks and
+-10 velocity. Both are fixed values ([A127]): there is nothing on the panel yet for the grid, the strength,
the amounts, the range or every-track (the commands have them).

The screen has them in part: the QUANT key on the STEP page (under ROLL) opens a sheet with the grid (STEP,
2 STEPS, 4 STEPS), the strength (0-100 %, steps of 5), the humanize timing (0-23 ticks) and velocity (0-63)
and a QUANTIZE and a HUMANIZE cell; each runs on the whole selected track, one UNDO step, with the values
shown (they start at the panel's fixed ones and are kept until the UI restarts). `ui/app/quant_sheet.cpp`.
Not there: the range and every-track.

## 3. Open

SQ17b: the screen has the sheet (section 2); the panel has no control for grid, strength and amounts (the
Q-Links of the record page are all taken); quantize notes by a note range and every track; swing-aware
lines (a quantize onto swung lines).

## 4. Time signatures (SQ13)

Looked at here and not built as a rider; built as its own work item: [48](48-time-signatures.md). QUANTIZE and
HUMANIZE work on step lines and ticks and do not read the meter.

## 5. Creating from a take

On the panel theme, choose STEP on screen, then QUANT under ROLL and CREATE in the title.
The track at the top is the destination. Existing panel shortcuts still work. Finish recording
and any generator or preset preview before editing.

- **Groove.** Choose another track with SOURCE − / +, tap GROOVE to set 25, 50, 75 or 100%,
  then APPLY GROOVE. Only coincident hits move toward the source timing and velocity. Timing
  stays inside a step. Different forward speeds use their actual step lengths. For a reusable
  source tap COPY GROOVE on the played track, move to another track or pattern and apply from
  CLIPBOARD. The clipboard lasts until another copy or an engine restart.
- **Variation.** VARY SUBTLE shifts velocity and timing. MEDIUM and DRAMATIC can add rolls
  on unconditional hits. The first step of each bar and held steps on that track are protected.
  To hold step pads, use STEP SEQ with STEP pinned on screen. Use forward playback.
- **Bass.** Choose a pitched destination and select the harmony track as SOURCE. WRITE BASS
  replaces pitches and chords with a single bass note per hit. Existing rhythm and locks stay.
  An empty destination takes its rhythm and speed from the source. Triad roots are preferred,
  including inversions. Other chords use an in-key tone. The clipboard is for groove only.
- **Phrase.** Start with a one-, two- or four-bar loop and tap + 16 BARS. Four new sections at
  the end of the chain share this pattern. ENERGY thins the opening, restores the beat, pulls
  back and ramps toward fills. The sound depends on the tracks and the space between notes.
  Use NAVIGATE to edit or play these sections. Playback mode stays as it was.
- **Compare.** After a recording pass or CAPTURE, tap A BEFORE to undo that take while playing.
  B WITH TAKE restores it. Each choice changes the current project. Return to B before further
  edits to keep the take, since a new edit clears redo. A second press of A cannot undo an older
  take. Other edits use normal UNDO.

Desktop checks in `test_engine_create` cover note protection, inversion-independent pitch selection,
timing, clipboard reuse, recording and section playback through all sixteen bars and the loop.
`test_ui_create` checks the touch commands and a destination change during a press. Rehearse pad
holds, timing feel and fills on the Force.
