# 32: SAMPLE EDIT

Read after [15](15-sampler.md) and [22](22-resample.md). On 2026-12-14 the owner asked for the gaps against the
stock Force to be built, sample editing on the unit among them (BACKLOG SM25, [gap list §6](../reviews/2026-12-14-force-gap-list.md#6-samples-and-export);
round robin and layer crossfade are SM24). SAMPLE EDIT changes the sample on the selected track without a
computer: trim, normalise, reverse, fades, chop into slices, and a tempo guess. Paths without a folder are
relative to `kern/`.

## 1. What an edit is

An edit never changes a file. It reads the track's sample from RAM, renders the result, writes it as a new
32-bit float WAV in `KERN-DATA/Samples/Edited/<name><suffix>.wav` (a taken name gets ` 2` .. ` 99`), loads that file
from memory and replaces zone 1's sample (`sample_place`: the zone keeps its key and velocity range, root,
and the track keeps its knobs). The project names the new file by its path, so it loads next time (15 SP5).
One edit is one undo step (`UndoLabel::SampleEdit`, `UndoKind::Samples`). The original file stays where it is.
The edit reads the sample in place on the storage thread, the thread that alone loads, retires and frees samples (`SampleStore`, 15 SP2), so nothing can evict the slot while it runs; the engine refuses a second sample command meanwhile (`sample_busy_`). The edit's own load happens after the last read of the old sample.
A sample over 120 s is refused (`kEditMaxSeconds`): the edit copies it whole.

| EDIT | AMOUNT (Q2) | Does | Suffix |
|---|---|---|---|
| TRIM | none | Cuts the sample to the track's START and LENGTH knobs, then sets both knobs back (START 0, LENGTH 1) in the same undo step. SAMPLER supports this in ONE or MULTI with a single loaded zone. The screen shows handles and enables APPLY for that setup. | ` trim` |
| NORMALISE | LEVEL: 0, -0.3, -1, -3, -6 dBFS peak (default -0.3) | Gain so the highest sample peak reaches LEVEL; silence stays silence | ` norm` |
| REVERSE | none | Plays the sample backwards; cue markers are mirrored | ` rev` |
| FADE IN / FADE OUT | FADE: 2, 5, 10, 20, 50, 100, 250, 500 ms, 1 s (default 10 ms) | Raised-cosine ramp from the start or into the end | ` fadein` / ` fadeout` |
| CHOP | by CHOP BY, §2 | Writes the slice points as cue markers into the new file; the sample's SLICES knob reads them (15 §2). MODE is not changed | ` chop` |
| FIND BPM | none | Writes nothing; shows the tempo in a toast and in `EngineView.ed_text` (§3) | |

The sample's `smpl` root note and loop points are kept by every edit; TRIM and REVERSE move or mirror cue
markers with the audio, and a marker a trim cuts off is dropped.

## 2. Chop

CHOP BY (Q3) names how the points are found; Q2 is then the one setting of that way. The first 20 ms of a
sample never get a point.

| CHOP BY | Q2 | Points |
|---|---|---|
| TRANSIENT | SENSE LOW .. HIGH (rise of 12, 9, 6, 4.5, 3 dB over the energy before it) | The onsets of 15 §2 with the chosen sensitivity, up to 64 |
| THRESHOLD | BELOW PEAK -6 .. -48 dB in steps of 6 | A point each time the 10 ms RMS climbs from below that level to above it |
| BEATS | NOTE 1 BAR, 1/2, 1/4, 1/8, 1/16, 1/32 of a 4/4 bar | An equal grid on the beat. Its origin is the first onset when that is past 20 ms and less than half a slice in, else sample start |
| EQUAL | SLICES 2, 4, 8, 12, 16, 24, 32, 48, 64 | An equal grid from the start |

A chop that finds no points answers `CHOP: NO SLICE POINTS FOUND` and writes nothing.

## 3. FIND BPM

The detector (`sample_detect_bpm`) takes the energy of 512-frame hops, keeps its positive rises, smooths them
over five hops (1, 2, 3, 2, 1), and compares the curve with itself at every lag from 60 to 200 BPM
(autocorrelation) with a mild prior around 120 BPM. The best lag is refined and, when the length of the sample
is within 1.5% of a whole number of beats at that tempo, snapped to it (a loop of 4 bars reads 124.0, not 123.8).
A result with strength under 0.25 is `NO TEMPO FOUND`: noise scored 0.16 in the tests. The toast reads
`<name>: 124.0 BPM (78% sure)`. It does not change the project tempo or any knob; setting LOOP's BEATS from it is
an open item (ED4). [A100]: the guess is right on drum loops and beat-led material with a steady pulse,
within about 1% on the test loops (synthetic, 90 .. 170 BPM); it will be wrong on pads, rubato and ambient
material, which is why it only shows.

## 4. Controls

SHIFT + EDIT opens the latched page KnobPage::SampleEdit (15). It stays until a mode button (as RESAMPLE's
page does, 22 §3). While it is open:

| Control | Does |
|---|---|
| Q1 EDIT | TRIM, NORMALISE, REVERSE, FADE IN, FADE OUT, CHOP, FIND BPM |
| Q2 | The AMOUNT of the edit (names in §1 and §2); greyed on edits without one |
| Q3 CHOP BY | TRANSIENT, THRESHOLD, BEATS, EQUAL; greyed unless EDIT is CHOP |
| Q4 | RESULT: what the last edit made, or WORKING while the storage thread writes |
| Q8 | APPLY: PUSH JOG |
| Jog push | Run the edit on the selected track (`Cmd::SampleEdit`) |

Each value moves a step per two detents of its knob, as in the other pages with named values. Q2 keeps one value
per EDIT and CHOP BY (`ed_amt_`), so going from FADE OUT to NORMALISE and back finds the fade where it was. The
choices are rig state like RESAMPLE's: `Cmd::SampleEditSet`, in `EngineView.ed_op`, `ed_chop`, `ed_amount`, not in the project.

Refusals are toasts, none changes anything: a machine without samples (`T3 takes no samples`), a track with
no sample, the storage thread still busy, TRIM's three cases (SAMPLER only, one zone in ONE or MULTI, nothing to
trim while START and LENGTH are at their ends).

The cheat sheet and FIND carry the page (`docs/cheatsheet/`, `personalities/step/find.hpp`).

## 5. Round robin and layer crossfade

Both are in the SAMPLER's MULTI mode and described in [15 §2a](15-sampler.md). They need no edit: they come from
the file names of an assigned folder.

## 6. Code

| File | What |
|---|---|
| `core/sample_edit.{hpp,cpp}` | Edits, chop, BPM detector, the float WAV with cue markers, the amount tables; no allocation outside the render buffers, all off the audio thread |
| `engine/sample_edit.cpp`, `storage_sample_edit.cpp` | `Cmd::SampleEdit`, `SampleEditSet`; the request on the storage thread; the answer (`SampleResult` audition 3) and the toasts |
| `personalities/step/` (`bindings`, `step_map`, `oled_pages`, `find`) | The binding, the page, the OLED |
| `tests/test_sample_edit.cpp`, `test_engine_sample_edit.cpp` | The edits and detector on synthetic loops; the whole path through the real storage thread (new name, undo and redo, refusals, original untouched) |

## 7. Work

| # | What | State |
|---|---|---|
| ED1 | The edits and chop, one file each, one undo step | Done 2026-12-14 (engine and panel; not tried on the Force) |
| ED2 | FIND BPM | Done 2026-12-14; accuracy on real material open [A100] |
| ED3 | Screen sheet: waveform with draggable START / END and chop markers, EDIT and CHOP BY pickers, APPLY | Done 2026-12-14 on stills ([45 §6](45-touch-screens.md#6-sample-edit-ed3)); the engine publishes the waveform (`smp_*`, view 52); CHOP preview and waveform audition added in the host build |
| ED4 | Apply FIND BPM to the selected LOOP track's BEATS | Host tested. Project tempo stays unchanged. |
| ED5 | Edit a zone other than zone 1, and TRIM in SLICE mode on a slice | Open |
| ED6 | A crossfade width knob, a second round-robin mode (random) | Open; the SAMPLER's 32 parameter slots are full (15 §2a) |
| ED7 | Run on the Force: write time of an edit on the card, an undo of a long sample (one blocked storage thread) | Open, needs the next card |

## Previewing an edit

Use SHIFT + EDIT on the panel theme. Analysis runs on the storage thread and requires a loaded source.

- Select CHOP, choose a mode and amount, then tap PREVIEW. Amber marks show the proposed slices.
  Tap inside any slice to play it once through the audition path. Tap STOP PREVIEW to stop early.
  Changing the settings clears the proposal. APPLY writes a new file.
- On a single-zone SAMPLER in ONE or MULTI, choose TRIM and tap FIND LOOP. An embedded loop takes
  priority. Otherwise KERN looks for an attack, uses the detected pulse or session tempo, and
  chooses a power-of-two number of bars, falling back to beats for short material. It searches
  within three milliseconds of the end for a quiet splice. Tap the waveform to hear the region
  once. TRIM TO LOOP writes that exact region as an undoable edit. Ordinary APPLY still cuts at
  the handles. Tap TRIM again to clear the preview.
- On a LOOP track, run FIND BPM with APPLY. USE BPM sets the displayed BEATS value on this track in
  one undo step. The nearest supported beat count must fit the file duration and detected pulse
  within three percent. For an incompatible length, trim the sample first or set BEATS manually.
  The project clock stays unchanged.

Rehearse with a drum break, a sustained stereo recording, close transients, and a file with a
leading pickup. Check the audition route, splice quality and tap accuracy on the Force.
