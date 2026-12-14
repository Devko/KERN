# 31: INPUT LOOPER

Read after [22](22-resample.md) (the input reaches the engine, the export reuses its writer) and [25](25-effects.md)
(where the loop is heard). On 2026-12-14 the owner asked for an input looper with overdub layers, like the Force's
(BACKLOG SM19; the [gap list](../reviews/2026-12-14-force-gap-list.md#2-performance-controls): the Force's Looper
records the inputs, overdubs a layer each cycle, starts on a threshold and exports to an audio track
[V:S14 p.199] [V:S29]). KERN's master looper (ST2) repeats the output; nothing recorded the inputs in a loop.
This does: inputs 1/2 into a loop, a layer at a time, undone one layer at a time, and one cycle of it exported
into a sample on a SAMPLER or LOOP track. Paths without a folder are relative to `kern/`.

## 1. What it does

| Step | What happens |
|---|---|
| Pass | The first pass records inputs 1/2 from START (a bar line, at once, or when the input passes -36 dBFS) until it ends: after LENGTH bars, or at the press that ends it (on the grid: at the next bar line, a second press: now). It becomes the loop and plays from its first frame at once |
| Layer | A press while the loop plays punches a new layer in: the input is added over the loop, in time, for as many cycles as the press lasts; the next press punches it out. Every layer is a buffer of its own |
| UNDO / REDO | UNDO takes the last layer off, REDO puts it back. UNDO with the base layer alone empties the loop (REDO brings it back). A new first pass forgets the undone layers |
| MUTE | The loop falls silent and runs on in time; again: heard. The LEVEL knob scales it (0 is silent too) |
| CLEAR | The loop and its undone layers, faded out |
| EXPORT | One cycle of the loop, all layers heard, written to `KERN-DATA/Samples/Resample/rs-NNN[-<bpm>bpm].wav` and put on the selected track as one zone, one undo step: RESAMPLE's writer and assign ([22 §4](22-resample.md#4-how-it-works)); it starts at the loop's first frame and is exactly its length |

The loop is mixed after the tracks and before the master's own processing, so MASTER's effects, the kill EQ, the
master looper, JAM REC and RESAMPLE's MASTER take all hear it. It has no fader, pan or send of its own yet (IL4).

## 2. On the grid or free

| Recorded from | The loop |
|---|---|
| A bar line (START BAR; while stopped: PLAY's first bar) | On the grid, whole bars. It follows the transport: silent while stopped, and when PLAY comes it starts again at the bar line that is its own start (a loop of 4 bars that began on bar 8 starts again on bar 0, 4, 8 ..). On the loop's own bar line the read is put back at its first frame (a crossfade of 128 frames, nothing at a steady tempo but a frame of rounding), and on the bars between it is moved only when it is more than 480 frames (10 ms) off, so a tempo change or a relocate does not leave it out of time and a clock's jitter does not move it. A layer ends where the transport stops. A press that ends the pass off a bar line (STOP in the first pass, a second press) leaves a free loop |
| NOW or LEVEL | Free: the length it was recorded at, runs with the transport stopped, ignores the tempo |

START is RESAMPLE's setting (SHIFT + MASTER, Q3): one rig-wide "when does a take begin". LENGTH (FREE, 1, 2, 4, 8, 16
bars) is the looper's own, Q5 on the same page: FREE means the second press ends the pass.

## 3. Memory and layers

One pool of 3,145,728 stereo frames of 32-bit float (25 MB), allocated and touched at start (`kInLoopPoolFrames`;
the Force has 1.9 GB available with MPC not running [V:S13]). A loop may be half of it, 1,572,864 frames (35.6 s: 16 bars down to 108 BPM). The
layers are carved out of the pool when the first pass ends: a layer is as long as the loop, so a short loop holds 8
layers (`InputLooper::kMaxLayers`) and a 35 s one 2. A press that would go past the limit is refused with a toast
("LOOPER: layers full: UNDO or CLEAR").

A layer is never zeroed (a pass over 35 s of floats would not fit a block). It records the arc of the loop from where
it was punched in, for as many frames as it was written, and reads silence outside it: a layer punched in over bar 2
of a 4 bar loop adds only there, from the second cycle. Past one full cycle it adds onto what it holds.

## 4. How it sounds

- **Punch in and out** ramp the input over 96 frames (2.2 ms); UNDO, REDO and CLEAR ramp the layer's weight over
  the same, so no gesture steps the output.
- **The loop's seam.** The pass records `kSeam` (256) frames past its end during the loop's first cycle; the first
  256 frames of every cycle crossfade from that tail into the head, so the wrap of a sound that was not periodic
  does not click.
- **The loop's first frame** is at full level: the level smoother (128 frames) does not fade a downbeat in. A change of
  LEVEL, MUTE and the transport stopping on a grid loop do ride that smoother (2.9 ms).
- **Monitor.** OFF (default: a synth is usually heard on its own output), REC (the input is heard while a pass is
  armed or recording and while a layer records) or ALWAYS (the line input, until the mixer channel of SM3 exists).
- **Latency.** The input reaches the engine after the converters and one period; what the player hears comes back
  after the output side. At 64 x 3 the analog round trip is 5.3 ms [V:S23], so a layer played along with the loop
  lands about that late [A97]. Nothing is compensated yet (IL5).

## 5. Controls

MASTER row 4, columns 3-5 (pads 27-29). KERN-only places, nothing printed there ([A86] likewise).

| Control | What |
|---|---|
| Pad 27 | LOOP IN: idle arms a pass (START); armed cancels; recording ends it; playing punches a layer in; overdubbing punches it out. Light: dim green idle, amber on the beat armed, red recording, red on the beat overdubbing, green on the beat playing (amber: a grid loop waiting for its bar line) |
| DELETE + pad 27 | CLEAR |
| SHIFT + pad 27 | EXPORT one cycle into the selected track; again while it waits for the loop's start: cancel |
| Pad 28 | UNDO the last layer (lit while there is one); SHIFT + pad 28: REDO |
| Pad 29 | MUTE (lit while muted) |
| SHIFT + MASTER, Q5-Q7 | The RESAMPLE page's other settings: Q5 LOOP LEN, Q6 MONITOR (OFF, REC, ALWAYS), Q7 LOOP LVL (0-127); Q8 shows the looper while it has a state and RESAMPLE has none (ARMED, REC with the seconds, L2/8 layers heard of the room for) |
| STOP twice | The pass armed or recording is dropped, a layer ends, the loop is muted (it runs on in time; pad 29 or Q7 brings it back). SHIFT + STOP ALL leaves it playing |

PERFORM's LIVE card's foot line shows LP ARM, LP REC, LP DUB, or LP and the layers. Commands: `Cmd::InLooper`
(`a` = `kInLoopPress`, `Undo`, `Redo`, `Clear`, `Mute`, `Export`; `track` = where the export goes),
`Cmd::InLooperSet` (`kInLoopLength`, `kInLoopMonitor`, `kInLoopLevel`); `EngineView` v47 `il_*` (`ipc/commands.hpp`,
`ipc/views.hpp`).

## 6. How it works

- `engine/input_looper.{hpp,cpp}`: the DSP, with no engine, file or allocation after `init()`. `process()` is given the
  input block, the transport (playing, a bar line's frame and number, a bar's frames, the tempo) and fills `raw` (the
  layers at unity, for the export) and `heard` (the loop at its level plus the monitor). An idle looper writes
  nothing into the mix, so the golden renders stay bit-exact.
- `engine/input_looper_engine.cpp`: commands, the clock handed to `process()`, the loop added to the master mix right
  after `Mixer::finish_block`, the view. The pool is allocated in `Engine::init`; if that fails the looper is
  unavailable (a toast), the engine runs.
- The export is a RESAMPLE take whose source is the loop's block (`kTakeLooper`) and whose start is the loop's first
  frame (`kStartLoop`, `InputLooper::wrap_frame()`): the same ring, the same storage thread, the same assign; no
  second writer.

## 7. Not in this step

- **A mixer channel for the loop** (fader, pan, sends, insert effects) and **the line input as a channel** (SM3); the
  loop would be the first user of a track-less audio source in the mixer.
- **Latency compensation** (IL5, [A97]) and **merging layers** when they run out (IL6: folding the two oldest in
  small steps over blocks).
- **Sync to the clock the loop was not recorded on**: a grid loop is put back at bar lines; it is not stretched.
- **A screen** (IL3, *design*): the layers as stripes, the position, the pass's length.
- **Several loops** (one for each of two inputs, or loops on tracks like the Force's audio tracks).

## 8. Work

| # | What | Owner | State |
|---|---|---|---|
| IL1 | The DSP and the engine: pass, layers, UNDO / REDO, grid and free, monitor, level, export, panic; tests | *looper* | Done 2026-12-14 (`tests/test_input_looper.cpp`, `tests/test_engine_inlooper.cpp`: 0 allocations, goldens unchanged) |
| IL2 | Panel: MASTER pads 27-29, Q5-Q7 and Q8 on RESAMPLE's page, pad lights, LIVE foot line, FIND, the on-screen pad map, the cheat sheet | *looper* | Done 2026-12-14 |
| IL3 | Screen: the loop's layers, position and state on MASTER | *screens* | Done 2026-12-14 on stills ([45 §5](45-touch-screens.md#5-capture-resample-and-the-input-looper-rs3-il3)): the CAPTURE page; layer arcs and waveforms open (the view has the count only) |
| IL4 | The loop as a mixer channel with sends and inserts | Owner | Idea |
| IL5 | Latency compensation for layers (and a grid pass) | — | Idea [A97] |
| IL6 | Layers beyond the room: fold the oldest two | — | Idea |
| IL7 | On the Force: capture with the looper, a layer played along, listened for the round-trip offset and for clicks [A85, A97] | Owner | With the next card |
