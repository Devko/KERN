# 17: The LOOP machine

Read after [15](15-sampler.md). On 2026-12-12 the owner set the order of the sample machines: SAMPLER, then
LOOP, then GRAIN, all on one sample layer with samples whole in RAM (BACKLOG SM6, SM7, SN12; live review
LD6). LOOP is the second: a track that plays a loop from `KERN-DATA/Samples/` in time with KERN's tempo,
jumped around by its steps. It is a machine, not the LOOP personality of [03 §6](03-personalities.md#6-sketches)
(live capture and overdub, BACKLOG PS4). Paths without a folder are relative to `kern/`.

## 1. What it is

LOOP (key `LOOP`, `MachineId::Loop` = 10, category SAMPLE, flags STEREO and SAMPLEMAP) plays zone 1 of the
track's sample map, the same `Track::smap` a SAMPLER track has: the SAMPLES list, assign, clear, undo,
the `SMAP` chunk, loading with the project and the `MISSING` toast work on it unchanged
([15 §1](15-sampler.md#1-samples-in-ram)). One loop a track, stereo: a stereo file keeps its image, a mono
one sits in the middle for PAN. The whole file is in RAM, so a jump anywhere never waits for the card [A24].
Added through the registry ([14](14-machines.md) MR7): `machines/loop.{hpp,cpp}`, its descriptor and
param table, a bank entry, and the registry flag `kMachSampleMap` that replaced the engine's three
"is it a SAMPLER" tests.

## 2. Following the tempo

The loop runs on a timeline counted in the file's own frames. It moves at (file frames a beat) / (engine
frames a beat) a frame, recomputed every block, so a loop of 4 beats lasts 4 beats at any tempo, through
TEMPO GLIDE, a MIDI clock or a tap. The file's length in beats is BEATS: AUTO takes the power of two that
puts the file between 88 and 176 BPM [A78], or the performer sets 1-64. What is heard follows the timeline
in one of three ways, SYNC:

| SYNC | How | Pitch | Sounds like | For |
|---|---|---|---|---|
| REPITCH | One read head at the timeline's speed | Moves with the tempo, as a turntable | The file, faster or slower, no artefacts | Breaks near their own tempo, a deliberate pitch shift |
| BEATS | A grain at every GRAIN division (1/32-1/4, default 1/16), read at the file's pitch from where its division starts, faded out where it ends | Kept (+ TUNE) | Every hit where it belongs; below the file's tempo a short gap after each division, above it each division cut short | Drum loops, anything with transients |
| SMOOTH | Hann grains two at a time, one every half grain, each placed within +-5 ms where it continues the last in phase (WSOLA) | Kept (+ TUNE) | No gaps, softer attacks, the level steady within 0.1 dB on a held tone | Pads, vocals, melodic loops, textures |

TUNE and FINE move the pitch of BEATS and SMOOTH only; in REPITCH the pitch is the speed. VariSpeed
(core/varispeed) moves BEATS and SMOOTH like TUNE and leaves REPITCH alone, since a REPITCH loop it sped up
would leave the beat.

## 3. Knobs

| Bank | Knob | Range | What |
|---|---|---|---|
| SOUND | TUNE, FINE | +-24 st, +-50 cents | BEATS and SMOOTH |
| | SYNC | REPITCH, BEATS, SMOOTH | §2; default BEATS |
| | BEATS | AUTO, 1, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64 | the whole file's length in beats |
| | START | 1.1-32.4 | where the loop starts, in sixteenths of the file's beat (beat.sixteenth) |
| | LENGTH | ALL, 1/4-64 beats | how much from START loops; ALL to the file's end |
| | SLICES | 2, 4, 8, 16, 32, 64 | equal slices of the loop for the notes (§4); default 16 |
| | PLAY | LOOP, LOOP REV, GATE, GATE REV | LOOP runs until STOP or the next trig; GATE ends with the note's length (or the key) and RELEASE |
| FILTER | GRAIN | 1/32, 1/16, 1/8, 1/4 | BEATS' division, SMOOTH's grain length |
| | ATTACK, RELEASE | 0 / 1 ms-2 s, 5 ms-5 s | the loop's fade in at a start and out at STOP or a gate's end |
| | VEL>LEVEL | | how much a trig's velocity sets the level (2 ms glide between trigs) |
| | CUTOFF, RESO, F.MODE, VOLUME | | the insert chain, as on the SAMPLER |

10 factory presets (BEATS, REPITCH, SMOOTH; a gated chop, a stutter, one bar, an octave down, a stretched
pad). Each names a factory loop (15 SP8: Beat, Break, Chords or Vox, two bars at 120 BPM), loaded only onto
a track with no loop, so a fresh LOOP track plays at once and a loop the player chose stays (13 §2).

## 4. Playing it: steps and slices

- **A trig jumps the loop to a slice.** Note 60 (C3) is slice 1, the loop's start, as on the SAMPLER's SLICE
  mode and the pads of NOTE; C#3 slice 2, and so on along the play direction, wrapping round past SLICES (B2
  is the last slice). A pattern of C3 on step 1 plays the loop straight; other notes on other steps
  re-sequence it; a ratchet stutters a slice.
- **A trig where the loop already is changes nothing.** Within 10 ms of where the timeline is, the loop is
  left alone: a C3 on the first step of every bar keeps a playing loop seamless instead of crossfading it
  into itself every bar.
- **The loop keeps its phase from its last trig.** It is locked to the step that started it, not to the
  bar line; after STOP and PLAY, step 1's trig starts it again. With PLAY on LOOP a pattern needs only
  that one trig.
- **GATE** turns the steps into a chopper: each slice sounds for its step's LENGTH, then RELEASE.
- **REV** plays the loop backwards, slices counted from its end, a tempo change still followed.
- **Live pads stay on the grid** (the owner's go, 2026-12-13, LO6). While the transport runs, a pad, key
  or MIDI IN note up to 20 ms after a sixteenth line plays at once, from where its slice would be had it come
  on the line; a later one lets the loop play on and jumps on the next line. Either way the loop keeps the
  beat, which matters because it keeps the phase of its last trig. A key let go before its line in GATE
  still sounds one sixteenth. Stopped, a pad jumps at once. The engine tells the machine where a live
  note falls (`Trig::since_line`, `to_line`); the sequencer's own trigs are on the grid already.

## 5. No clicks, no allocation

- A head that stops fades out over 2 ms; one that starts fades in over 1 ms. Where a start is known ahead
  (the next BEATS division, the loop coming round), its head starts 1 ms early so the division's transient
  is heard whole (a click on every sixteenth comes out at 0.98 of its level, `test_machines_loop`). The
  file's own first frame (its last, reversed) starts at full level, so a loop's downbeat keeps its attack
  every time round.
- Turning round, changing SYNC, START or LENGTH while it plays moves the loop with the same fades.
- `test_machines_loop` plays a tone that does not loop seamlessly with random jumps, tempo changes, a turn
  round and a SYNC change in every mode: the largest step between two output frames stays at 0.068, the
  tone alone moving up to 0.047.
- The audio thread never allocates or touches a file: the sample comes from the bank's published table, a
  head that fades out keeps the sample it started on, and the bank frees a retired sample only once no
  LOOP or SAMPLER head reports it (`MachineBank::publish_sample_use`). 0 allocations over 600 blocks of
  jumps, mode, tempo and machine changes and a sample retired under the playing loop.
- Cost: at most 8 heads, normally one (REPITCH), one or two (BEATS) or two (SMOOTH), each a 4-point Hermite
  read; SMOOTH adds a 14 k-multiply search per grain. Unmeasured on the Force [A79].

## 6. Not yet

| # | What | Owner | State |
|---|---|---|---|
| LO1 | Machine: REPITCH, BEATS, SMOOTH, START / LENGTH in beats, slices, reverse, gate, fades | *LOOP machine* | Done 2026-12-12 (`machines/loop.*`, `tests/test_machines_loop.cpp`) |
| LO2 | Registry entry, params (`Fmt::Beat16` for START), 10 factory presets, `kMachSampleMap` for SAMPLER and LOOP, engine stereo path, view slice count | *LOOP machine* | Done 2026-12-12 |
| LO3 | Screen: the loop's waveform, region, slices and play head on the SAMPLES sheet | *design* | Next; needs a view field for the timeline (`Loop::timeline`) |
| LO4 | Panel: LOOP in SOUND's picker (14 MR6's browser), the SAMPLES level of the browser on a LOOP track | *MVP*, *design* | Done 2026-12-13 with MR6: LOOP on the browser's pads and sheet (SAMPLE), its first factory preset brings its loop onto an empty track; the SAMPLES level takes one file (`kMachOneSample`: ASSIGN TO TRACK a file, no TO ZONE, a folder refused with a toast) |
| LO5 | BEATS from the file: an ACID chunk's beats, or a tempo in the file name (`_95bpm`; RESAMPLE's takes on the bar grid are named `rs-012-124bpm.wav`, [22 §1](22-resample.md#1-what-a-take-is)), before AUTO's guess | *machines* (core/wav) | Idea |
| LO6 | Live pad jumps on the sixteenth grid: up to 20 ms late at once and phase-corrected, later on the next line | *LOOP machine* | Done 2026-12-13 (the owner: "do what you recommend"); always on, no setting |
| LO7 | Force bench: a LOOP track in each SYNC, p99 of a block [A79]; listen to BEATS and SMOOTH on the owner's loops | owner run | Needs the Force |
