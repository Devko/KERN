# 48: Time signatures

Read after [08](08-interaction-model.md) and [44 §4](44-quantize-humanize.md#4-time-signatures-sq13).
BACKLOG SQ13: bars other than 4/4, 3/4, 7/8, 6/8, 5/4 and the rest, set once for the project. Paths without a
folder are relative to `kern/`.

## 1. The model

KERN counts in sixteenths: 24 ticks each, 96 to the quarter, a track's steps and every launch line. That does not
change. A **meter** only says how many sixteenths make a bar and a beat, and every place that used to mean "16 sixteenths"
by "bar" now reads it. The choice made here, between the two the backlog named:

- **A project meter** (chosen): `Project::meter_num` (1..16) and `meter_den` (an index: 4, 8 or 16), saved in the file.
  `bar16 = num x 16 / den` sixteenths (4/4 16, 3/4 12, 7/8 14, 6/8 12, 5/4 20, 7/16 7) and `beat16 = 16 / den`
  (4, 2 or 1). Pure functions in `core/meter.hpp`; the engine reads `Engine::bar16()`, `beat16()`, `bar_ticks()`.
- **Per pattern** (not chosen, SQ13b): the song's counters, the launch lines, the looper's bar lines and EXPORT all count
  from PLAY in one run of sixteenths. A meter per pattern needs a bar map along the chain (where each bar starts) so a
  line of "1 bar" means the bar of the pattern that is playing. That is its own change. Until then a 7/8 part
  inside a 4/4 song is a pattern whose tracks are 14 steps long, as it was before SQ13; the project's meter is what the
  counters and lines follow.

Pattern and track lengths stay in steps (STEPS 1..64, SPEED); the meter does not resize them. **BARS** (WM14) is how a
track is set to whole bars of the meter: 2 bars in 7/8 are 28 steps at 1X; a count that does not land on a step at any
speed, or that does not fit 64 steps at 1/4X (16 bars of 7/4), is refused. A bar of 4/4 and a pattern of 16 steps
agree by habit only; after a meter change press BARS on the tracks that should follow.

The tempo stays quarter notes a minute whatever the denominator: 7/8 at 120 is 120 quarters, 240 eighths, a bar of
7 eighths in 1.75 s. The MIDI clock stays 24 to the quarter, song position stays in sixteenths ([A74]); neither knows the meter.
Both are why a meter change never moves a note.

## 2. What follows the meter

| Where | 4/4 reads | Now reads |
|---|---|---|
| launch quantization 1 / 2 / 4 / 8 BARS (SQ10's grid, STOP ALL, mutes, scenes, project and set-list loads, clips) | 16 / 32 / 64 / 128 steps | n x `bar16`. 1/4, 1/8, 1/16 are note values and do not move (`launch_quantize_grid`) |
| the click | every 4th sixteenth, accent on the bar | every `beat16` of the song's count, accent on the bar line. In 4/4 it keeps counting the cycle's quarters, as before |
| count-in | 4 clicks a bar | `num` clicks a bar, the first accented; the transport starts one bar on |
| bar counter (header BAR / BEAT cells, `EngineView.bar / beat / sixteenth`) | `bar . beat` of 4 | `bar . beat` of `num`; the beat dots show up to 8 (past that a dot is more than a beat) |
| NOW / NEXT countdowns, "AT BAR n", CLIP follow counts | bars of 16 | bars of `bar16` |
| master looper, RESAMPLE's BAR start, input looper, perf FX "1 BAR" / "2 BARS" / "4 BARS" times and glides | 384 ticks, 4 beats | `bar16 x 24` ticks, `bar16 / 4` beats |
| BARS, record length, EVOLVE every n bars, TEMPO RAMP and TEMPO GLIDE over n bars, the limiter's warning time | 16 steps a bar | `bar16` |
| the master LFO of a MOD slot at 1 .. 8 BARS | 384 ticks a bar | `bar16 x 24`. 1/16 .. 1/2 are fractions of a whole note and do not move |
| follow actions (every N bars) | N x 16 steps | N x `bar16` |
| the step screens' beat shading, the note grid's ruler, the pads' beat tint, the beat LED | every 4th step | every `beat16`-th; bars of the ruler every `bar16` |
| MIDI file export | `FF 58 04 4 2 24 8` | `FF 58 04 num log2(den) 6 x beat16 8` |

Song automation lines ([27](27-song-automation.md)) sit at fractions of a slot, QUANTIZE and HUMANIZE ([44](44-quantize-humanize.md))
work on step lines and ticks, the CAPTURE window and SPP count sixteenths: none of them reads a bar, so none of them
moved. The retro-capture windows (CAPTURE) group the played notes in bars of the meter.

## 3. Controls

- Panel: TAP TEMPO held shows the tempo page, Q5 METER (beats a detent pair, 1..16) and Q6 BEAT (the note that is a beat: 1/4,
  1/8, 1/16). The card shows the whole signature ("7/8"). SHIFT + touch on either puts the meter back to 4/4.
- `Cmd::SetMeter` (view 63): `a` beats, `b` the note index, or `param` 1 / 2 to turn the beats / the note by `a` / `b`, clamped. A
  project setting: kept in the file, not undoable, it marks the project edited. A running transport keeps counting
  sixteenths, so the new bars start from PLAY: change the meter stopped, or know that the first bar line after the change is
  where the new count says.
- Screen: no touch control yet; the header shows the meter's counters. SQ13c.

## 4. File and views

Project file v15: chunk `METR` (`u8 num, u8 den index`), written only when the meter is not 4/4; an older reader skips it
and plays 4/4 bars, a 4/4 project writes what v14 wrote. View 63 / layout 67: `EngineView.meter_num / meter_den`
(`view_bar16()` etc. in `ipc/views.hpp` read 0 as 4/4, so a view from a writer before 63 is 4/4).

## 5. Tests

`tests/test_engine_meter.cpp`: five scenes (click, launch and mute lines, master looper, count-in, BARS and tempo ramp) of
the 4/4 engine hash to the values measured before this change, so a 4/4 project plays bit for bit as before; then 3/4,
7/8, 6/8, 5/4, 5/16 for the counter, the click grid and accent, the 2-BARS launch line, count-in, looper length, follow
action timing, BARS, a quantize that does not move, the file round trip and the MIDI file's time signature. UI:
`test_ui_playhead` (the view's position in a meter), `test_surface_oled_pages` / `test_surface_seqextras` (Q5 / Q6).

## 6. Open

| Id | What | Notes |
|---|---|---|
| SQ13b | A meter per pattern, with a bar map along the chain | needs the launch lines and the counters to count from the playing pattern's bars |
| SQ13c | Touch control for the meter (a sheet on the tempo cell) and the step screens' "BAR" rows by `bar16` | the 16-step rows are the pads' pages, not bars |
| SQ13d | Machine LFOs synced in "1B" .. "8B" (`machines/lfo.cpp`) keep four quarters a bar | one table of ticks per machine; the MOD slots follow the meter |
| SQ13e | GEN, MUTATE and EVOLVE's templates build in 16-step bars | an odd meter gets the 4/4 patterns cut to the track's length |
| SQ13f | Click patterns for the compound meters (6/8 with the dotted beat accented) | the click is one note per denominator unit, accent on the bar |

Assumptions: [A133] the owner wants one meter for the project, not one per pattern, for the first release of SQ13;
[A134] one click per denominator note, with the accent on the bar, is the click a player expects in 7/8 and 6/8;
[A135] the Force's own bars are the same as KERN's (STEP counts steps, bars are for lines and counters) so a part
written in 3/4 on the Force's grid maps to 12 steps.
