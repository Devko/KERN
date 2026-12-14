# 18: The GRAIN machine

Read after [15](15-sampler.md) and [17](17-loop.md). On 2026-12-12 the owner set the order of the sample
machines: SAMPLER, then LOOP, then GRAIN, all on one sample layer with samples whole in RAM (BACKLOG SM6, SM7,
SM13, SN12; live review LD6). GRAIN is the third: a track that turns its sample into grains, short windowed
pieces read from anywhere in the file, many at once. A sample becomes a cloud, a moment held still, a slow
stretch with its pitch kept, or a pitched buzz. Paths without a folder are relative to `kern/`.

## 1. What it is

GRAIN (key `GRAIN`, `MachineId::Grain` = 11, category SAMPLE, flags POLY, STEREO and SAMPLEMAP) plays zone 1
of the track's sample map, the same `Track::smap` SAMPLER and LOOP tracks have: the SAMPLES list, assign,
clear, undo, the `SMAP` chunk, loading with the project and the `MISSING` toast work on it unchanged
([15 §1](15-sampler.md#1-samples-in-ram)). The category is SAMPLE rather than TEXTURE because the browser gives
SAMPLE machines their SAMPLES level (`ui/app/browser.hpp` `takes_samples`). ENERGY treats it as a pad
(`core/energy.hpp` named GRAIN in the pad tier before it existed). Added through the registry
([14](14-machines.md) MR7) like LOOP: `machines/grain.{hpp,cpp}`, its descriptor and param table, a bank
entry, `wide_of` for the stereo path, 10 factory presets. No engine code tests for GRAIN by name outside
`MachineBank` and the view's slice count.

## 2. How it plays

A **note starts a stream**. The stream launches grains DENSITY times a second. Each grain:

- starts at POSITION in the file plus the stream's SCAN offset, moved at random by up to SPRAY;
- reads SIZE of the file at the note's pitch: C3 (or the zone's root) is the file's own pitch, + TUNE,
  + a random PITCH RND, + VariSpeed;
- is shaped by WINDOW and panned at random by up to SPREAD;
- reads backwards when PLAY is a REV mode.

SCAN moves the stream's place through the file: at 0 the sound holds still (a freeze), at +25 % it is
stretched four times, at +100 % it keeps the file's own time with every grain at the note's pitch;
negative values run back. A note starts its stream at POSITION, and its first grain at the trig's frame.

Four streams play at once, so a chord is four clouds; 32 grains in all are shared by the streams. A grain
that finds no free place is skipped: in a cloud that dense it is one of many, and a skip makes no click
(`test_machines_grain`: SIZE 1 s at 128 a second fills the pool and skips the rest).

**The level stays even** across SIZE, DENSITY and WINDOW: each grain is scaled by 1 / sqrt(overlap), the
grains sounding at once on average (SIZE x DENSITY) weighted by the window's power. On white noise with
grains from anywhere, six settings from 30 ms at 40 a second to 200 ms at 60 a second, in all three windows,
stay within 0.4 dB of each other, about 5 dB under the file (the window's own loss); a sparse cloud (under
one grain at a time) plays each grain at the file's level.

## 3. Knobs

| Bank | Knob | Range | What |
|---|---|---|---|
| SOUND | TUNE | +-24 st | every grain's pitch |
| | POSITION | 0-100 % | where in the file grains start (100 % the last frame; a grain is moved inwards to fit) |
| | SPRAY | 0-100 % | a grain's place moved at random by up to +-u^2 x half the file; also loosens the timing (0: even) |
| | SIZE | 5 ms-1 s | a grain's length |
| | DENSITY | 1-128 a second | grains a stream launches |
| | SCAN | -100 % .. +100 % | how fast the stream's place moves, in the file's own speed; 0 still |
| | PITCH RND | 0-100 % | a grain's pitch moved at random by up to +-12 u^2 semitones |
| | SPREAD | 0-100 % | a grain's pan moved at random by up to +-u |
| FILTER | ATTACK, RELEASE | 0 / 1 ms-2 s, 5 ms-5 s | the stream's level at its start and its end |
| | PLAY | GATE, HOLD, GATE REV, HOLD REV | §4; REV reads every grain backwards |
| | WINDOW | SMOOTH, PERC, FLAT | Hann; a 1/16 rise then (1 - t)^2, struck; Tukey with 1/8 edges, full |
| | CUTOFF, RESO, F.MODE, VOLUME | | the insert chain, as on the SAMPLER |

The discrete knobs (PLAY, WINDOW) send their index as the byte, as LOOP's do. Bytes: 0-3 and 8-11 the
grains, 24-27 the stream (machines/grain.hpp).

**Factory presets** (10; each names a factory sample, the pad, the vowel loop, the chords or a beat, loaded
only onto a track with no sample, 13 §2): INIT (a cloud
from the file's start), FREEZE, STRETCH, SHIMMER (an octave up, detuned), CHORUS PAD, LOW CLOUD, SCATTER,
DUST, BUZZ (short even grains at 110 a second: the rate is heard as a pitch), REVERSE BED.

## 4. Steps and keys

- **GATE**: a stream lasts the note, its step's LENGTH or a held key, then RELEASE. A trig with neither
  (no length, no release coming) plays its ATTACK, then its RELEASE. The same note again plays from
  POSITION with the new length, its level not dropping first.
- **HOLD**: a stream runs until STOP, or until a fifth note takes its place; a key let go does not end it.
  The same note again changes nothing, so a C3 on the first step of every bar keeps one cloud going, as
  LOOP keeps its loop.
- **Stealing**: a fifth note takes the stream in its release that is quietest, else the oldest; the stolen
  one fades out over 2 ms.
- STOP releases every stream; STOP twice cuts them.

## 5. No clicks, no allocation

- Every grain is windowed. A grain never reads past the file's ends: it is moved inwards to fit, and
  shortened when the file is shorter than it (`read_outside` stays false in every test, a file that is loud
  at both ends included).
- A session of 3,000 blocks with random knob turns, notes, steals and STOPs on a 220 Hz sine: the largest
  step between two output frames is 0.081 (the sine alone moves up to 0.016 a frame, and a cloud stacks
  grains).
- The audio thread never allocates or touches a file: streams and grains are fixed arrays, a grain keeps the
  sample it started on, and the bank frees a retired sample only once no GRAIN stream or grain reports it
  (`MachineBank::publish_sample_use`). 0 allocations over 600 blocks of notes, PLAY, WINDOW, SIZE and
  DENSITY changes, a machine switch and a sample retired under playing grains.
- Each track's machine has its own random stream (`MachineBank` seeds it by track), so two GRAIN tracks on
  the same settings do not double each other.
- Cost: at most 32 grains a track, each a 4-point Hermite read (two for a stereo file) and a window lookup a
  frame; a typical cloud (100 ms at 20 a second) keeps 2-3 grains on. 04's estimate for an 8-grain stream
  is 20-40 us a block; unmeasured on the Force [A80].

## 6. Not yet

| # | What | Owner | State |
|---|---|---|---|
| GR1 | Machine: streams, grains, POSITION / SCAN / SPRAY / SIZE / DENSITY, pitch, PITCH RND, SPREAD, three windows, GATE / HOLD and reverse, even level, the pool | *GRAIN machine* | Done 2026-12-13 (`machines/grain.*`, `tests/test_machines_grain.cpp`) |
| GR2 | Registry entry (id 11), params, 10 factory presets, bank entry with a seed a track, stereo path, view slice count 0 | *GRAIN machine* | Done 2026-12-13 |
| GR3 | Screen: the file's waveform with POSITION, the SPRAY range, each stream's place and the grains as dots on the SAMPLES sheet | *design* | SOUND's GRAIN column **Done** 2026-12-13 (desktop demo; `kern/ui/DESIGN.md` "GRAIN, FM4 and WAVE columns"): zone 1's file and the SAMPLES key, POSITION, SPRAY's range with the wrap and SCAN on the file's 0-100 %, one stream's grains in their WINDOW's shape with SPRAY's loose timing, CLOUD (SPREAD, PITCH RND) and STREAM (ATTACK, RELEASE, PLAY), from the published parameters (`ui/app/machine_views.hpp`, `test_ui_machine_views`). The waveform, the stream places and the live grains wait on view fields (a peaks overview of zone 1, its length, `Grain::place` / `grain_stream_pos`, the grains) |
| GR4 | Panel: GRAIN in SOUND's picker (14 MR6's browser), the SAMPLES level of the browser on a GRAIN track | *MVP*, *design* | Done 2026-12-13 with MR6: as LOOP (17 LO4), one file (`kMachOneSample`) |
| GR5 | DENSITY synced to the tempo (1/4-1/64 and triplets) as a second mode, for rhythmic grains | *machines* | Idea |
| GR6 | POSITION from the pads: the note picks the place (16 places across the file) instead of the pitch, for a granular slicer | *machines* | Idea; asks the owner |
| GR7 | Factory presets naming factory samples (a pad, the vowel loop) once the presets thread's factory sample set is on `main` | *GRAIN machine*, *presets* | Done 2026-12-13 (*presets*) |
| GR8 | Force bench: one GRAIN track with 32 grains on, a stereo file, p99 of a block [A80]; listen on the owner's samples | owner run | Needs the Force |
