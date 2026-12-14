# 39: Chords on a step

Read after [03 §3](03-personalities.md#3-kern-step) and [10 §2.8](10-force-workflow-study.md#28-step-sequencer).
BACKLOG SQ16: a step held more than one note, which needed a change of the step model. Paths without a
folder are relative to `kern/`.

## 1. The model

`Step` ([core/project.hpp](../../kern/core/project.hpp)) keeps `note` as the step's **lowest** note and gains
`int8_t chord[4]`: the other notes as semitones above it, ascending, 0 = none. A step holds up to five
notes (the same count as the poly machines' CHORD, MIN9 included) and every note shares its velocity,
length, probability, condition, micro-timing, retrigs and locks. The step grows from 26 to 30 bytes; the
pool is 1.97 MB where it was 1.70 MB. Because the offsets are relative, the note knob, TRANSPOSE (both the
parameter and the live one) and in-key transposition move the whole chord. Helpers: `step_notes`,
`step_chord_edit`, `step_set_notes`.

Cmd::StepChord (track, step, a = note, b = 0 toggle, 1 add, 2 remove) edits the chord of a step that has a
trig; Cmd::SetStepNote sets one note and drops the chord.

## 2. Playing

A chord step schedules one machine trig per note at the same frame, with the same locks and retrigs (each
retrig hit repeats the whole chord). A machine that plays chords (`kMachPoly`: VA POLY, FM4, WAVE POLY, the
Werk synths, SAMPLER, GRAIN, MIDI) gets all of them; the others play the lowest note. The machine's own
CHORD parameter does not add to a step's chord: the event carries `kEvChord` and the engine skips CHORD for it.
`EngineView.step_chord64` (v52) carries the selected track's chords; the screen shows "C3+2" for a step
of three notes.

## 3. Writing

- **Held step + keys.** The first key pressed while a step is held sets its note (a chord on it goes);
  a key pressed while another key of that hold is still down joins the chord, or leaves it when it is
  in it. A PROG pad ([42](42-pad-play-modes.md)) sets a whole chord. The keys of the chord light on the pads
  while the step is held.
- **Recording.** Notes struck on the same step within 50 ms of the last one (`Engine::kChordMs`) record as one
  chord; a later note on the step replaces it, as a note always replaced the note. CAPTURE uses the same
  rule on what was played. DELETE + key while recording takes that note out of a chord and leaves the
  rest; on a single note it erases the step as before.
- **File.** Version 14, chunk STPC: after PATT / PATX and STPX, `u8 pattern, track, count`, then
  `u8 step, u8 n, n x u8 offset`. Older readers skip it and play each step's lowest note.

## 4. Open

SQ16b: a chord display on the OLED's NOTE card; MUTATE / GEN write single notes only (the chord a step
has survives a note change, since offsets are relative); the note grid (doc 29, PR 51, not merged when this was
written) shows one note a step. [A125] [A126]
