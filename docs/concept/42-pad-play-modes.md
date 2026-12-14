# 38: Pad play modes: 16 LEVELS, PROGRESSION, TONNETZ

Read after [08 §6](08-interaction-model.md#6-pads) and [10 §2.9](10-force-workflow-study.md#29-note-keyboard-and-chord-modes).
On 2026-12-14 the Force gap list ([reviews](../reviews/2026-12-14-force-gap-list.md)) named two things the
Force's NOTE pads do that KERN's do not: 16 LEVELS (one sound across 16 pads by velocity, tune, filter or
decay) and the PROGRESSIONS and TONNETZ layouts [V:S14 p.44-47] [V:S34]. Work items: LV39, LV40 (BACKLOG
§2.4). Paths without a folder are relative to `kern/`. Pure code: `personalities/step/layouts.hpp`.

## 1. The layouts

NOTE's Q-Link 8 LAYOUT (SHIFT + NOTE, or NOTE held) now has nine values, one per two detents:
KEYS, DRUMS, CHORDS (the first three as before), then 16 VEL, 16 TUNE, 16 CUT, 16 DECAY, PROG, TONNETZ.
The pads keep their meaning while any pad or step is held. STEP SEQ's key pads are always KEYS.

| Layout | A pad plays |
|---|---|
| 16 VEL | The track's own note ([`EngineView.pad_note`](../../kern/ipc/views.hpp), as DRUMS) at one of 16 velocities, 8 to 127 in even steps, level 0 at the bottom left of a block, level 15 at its top right |
| 16 TUNE | That note, 8 semitones down to 7 up; level 8 (the third row, first column of a block) is the note itself, lit white |
| 16 CUT, 16 DECAY | The note after setting the track's first CUTOFF (or DECAY) parameter to level / 15 (0.05 to 1). The parameter stays where the last pad left it. A machine without one (MIDI) plays the level's velocity instead |
| PROG | A row is a progression ([`kProgressions`](../../kern/personalities/step/layouts.hpp): I V vi IV, vi IV I V, I vi IV V, ii V I vi, I IV V IV, I iii IV V, i VII VI V, IV V iii vi; row 1 at the bottom), columns 1-4 its four chords as triads, 5-8 the same four as sevenths. Chords stack thirds of the project key (a seven-note scale; pentatonic and chromatic keys borrow MAJOR or MINOR on the same root), dropped an octave when the top note would pass the tonic by more than 19 semitones. A machine that plays chords (`kMachPoly`) gets the notes; the others get the chord's root |
| TONNETZ | A note: a fifth (7 semitones) above its left neighbour and a major third (4) above the pad below, mod 24. Any three pads that touch as a triangle are a triad: (c, r), (c + 1, r), (c, r + 1) major, (c + 1, r), (c, r + 1), (c + 1, r + 1) minor. Root pads bright, notes of the key mid, the rest dim |

16 LEVELS use a 4 x 4 block, repeated over the 8 x 8 grid so that any pad plays and both hands have a block.
Brightness rises with the level. The strike's velocity is used by every 16 layout except 16 VEL, whose
pad is the velocity. Octave (UP / DOWN) and root move PROG and TONNETZ; PROG, TONNETZ and the levels
play, record, roll under NOTE REPEAT (each note of a chord rolls) and erase (DELETE + pad while
recording, every note of the chord) as keys do. With a step held (SQ16, [43](43-chords-on-steps.md)) a
PROG pad sets the step's whole chord.

## 2. Owner questions

1. 16 CUT and 16 DECAY leave the knob where the last pad put it. The alternative is to record each pad as
   a p-lock on the note it plays (a lock per recorded note) and restore the knob on release: better
   for recording, more work. Recommended next step once the owner has played it. [A124]
2. PROG's eight progressions are a first set; Roland may want his own, or the rows editable.

## 3. Not done

Row offset variants and the Force's "Harmonize", guitar, bass and piano layouts. A named-chord label on a
PROG pad (the pad overlay says what the page does, not the chord). Not run on the Force.
