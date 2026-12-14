# Code review, round 2, 2026-12-12

What landed after the [first review](2026-12-12-code-review.md), read at `3c5ae21` and re-checked on
GitHub `main` at `91717f0`: the MIDI machine (`9b1c760`, doc 16), SAMPLER (`7fa19f2`..`018ed63`, the
audition `91717f0`), panic and set list (`8382c79`, `1dc1e0e`, `591d2d8`, `9d9e111`, `e3557f1`),
performance capture (`676d603`), the live-review batch (`7a67b86` CLIP layout, `3f4f1a5` RESET
PERFORM, `89d0f08` NOTE drum layout, `047f47d` project change and TEMPO GLIDE, `ee767dc` swing per
pattern, `0688a37` 64 steps and 128 patterns) and the machine registry. About 17,800 changed lines.
The focus was the audio thread (allocation, locks, NaN, unbounded work), clicks, timing, project-file
compatibility and crash recovery. The screen side (`ui/`, the OLED pages) was not reviewed.

IDs continue the first review's scheme. Status: **Fixed** (commit, with a test that fails before),
**Handed** (sent to the owner thread named), **Note** (no change asked).

## How it was checked

- The 63 non-UI test binaries, built in the cloud (desktop, GCC 13, `-O2`): all pass at `3c5ae21`,
  and on `main` with the fix below.
- A command fuzzer under ASan and UBSan (`-O1`): every `Cmd` up to `LaneTouch` with edge values in
  every field, 1-3 blocks rendered between, 31 seeds x 30,000 rounds on the factory project. No
  sanitizer report, no non-finite sample, no sample above 16.
- A stuck-note fuzzer for the MIDI machine: four MIDI tracks, random notes, machine changes (to and
  from MIDI), mutes, solos, the crossfader, scene picks, PANIC, RESET PERFORM, note repeat, undo,
  pattern queues, every 200 rounds a STOP. Counting Note On against Note Off per port, channel and
  note, and ignoring CC 123 / 120 (some synths ignore All Notes Off): after every STOP no note was
  left on (6 seeds, ~600 STOPs, 2,373 Note Ons in one seed alone).
- The largest project the pools hold (64 tracks, 128 patterns, all 4,096 step pages with 8 locks and
  the depth fields on every step, all 512 motion pages, all scene masks): 2.14 MB written, of the
  4 MiB file buffer.
- Throwaway programs for the timing of SAMPLER's loop (below).

## Fixed

| ID | Sev | Finding | Commit |
|---|---|---|---|
| AU-9 | high | SAMPLER LOOP wrapped its read position one loop length per turn of a `while` loop. With START at 100 % the loop is one frame long, and a high note on a 96 kHz file steps ~13,000 frames a sample: 13,000 turns a sample. 8 such voices took 3.1 ms of a 1.45 ms block on a desktop x86 (confirmed); on the Force the whole engine's audio would drop out. Reachable with knobs at their ends: LOOP, START full right, a note 5+ octaves over the zone's root | `4dfadb5`: one subtraction, then `fmod` when the step is still past the loop's end; the usual case is bit-identical. `test_machines_sampler` `test_loop_cost`: 1,066 ms vs 2.9 ms for 0.5 s of audio before, 4.5 vs 2.7 ms after |

## Handed to the owner threads

*SAMPLER* (`machines/sampler.cpp`):

| ID | Sev | Finding | Status |
|---|---|---|---|
| AU-10 | med | LOOP jumps from the region's end to its start with no crossfade. A loop not cut at matching points (most user samples, every START / LENGTH setting) clicks once a cycle. The STRATA looper had the same seam and got a crossfade (WK-4). By reading, not measured | **Fixed** `881ec03` (*SAMPLER*): a 10 ms seam crossfade (at most half the loop), the loop's timing unchanged; `test_loop_seams` (worst frame step 0.031-0.034 against 0.31-0.45 hard). Default (crossfade, a knob, or hard loops) is the owner's call |
| AU-11 | low | With all 10 voice slots busy (three or more steals inside the 2 ms cut: a chord under note repeat), `pick_slot` takes the fading voice with the lowest gain and cuts the rest of its fade in one sample | **Fixed** `881ec03` (*SAMPLER*): `kSlots` = `kVoices` + 4; when all are busy the quietest fading voice now is cut |

*MIDI machine* (`machines/midi.cpp`; the MIDI machine's thread is done, so the MVP thread owns it):

| ID | Sev | Finding | Proposed |
|---|---|---|---|
| SF-7 | low | `MidiOut::release(note)` ends every held note of that number, sequencer gates and ties too: a key let go on a MIDI track cuts the sequencer's note of the same pitch before its length | Match `Hold::key` entries only, then fall back to the old match when none is held |

## Notes

| ID | Sev | Finding |
|---|---|---|
| MS-9 | hygiene | `capture.cpp`, `record.cpp`, `perform_bank.cpp` and `core/macros.cpp` each define a local `clamp01` that passes NaN through (`v < 0 ? 0 : v > 1 ? 1 : v`). Not reachable today: `Engine::command` drops every command with a non-finite `f` (round 1), and `macro_apply_*` skip a position that is not `> 0`. Using `core/params` `clamp01` (NaN comes out 0) would keep it so when a caller is added that does not come through `command` |
| IO-10 | note | A project saved by this build and then saved by a build from before `0688a37` (64 steps, 128 patterns), `676d603` (motion lanes) or `ee767dc` (swing per pattern) loses patterns 17-128, steps 33-64, the motion lanes and the swing. The older reader bounds every index (HEAD's pattern is taken `% 16`), so nothing crashes. Only matters if a card goes back to an older KERN build (IO-8's class) |

## Checked and sound

- **No allocation, lock or file I/O reachable from `render`** in the new code: the MIDI machine (bytes
  into an SPSC ring), SAMPLER (voices read published `SampleData`), the audition voice, motion lanes
  (fixed pools, undo records by value), the panic's line clear (spans listed at the bottom of the
  fade, 22 of the 24 entries used, at most 256 KiB zeroed a block), the set list's preload (pointer
  swaps only). The tests' allocation counters agree (`test_engine_noalloc`, the capture, sampler
  and panic tests).
- **Sample lifetime**: a retired sample is freed only two published blocks after its slot was cleared
  and while no voice's use bit holds it; the audition voice publishes its slot like a track's. The
  audition's own file is unloaded by serial, so a slot reused meanwhile is left alone.
- **The MIDI machine ends what it starts**: every way a track leaves the machine (a pick, a scene's
  machine at the crossfader's middle, a project swap, `cut`, `cut_now`) calls `kill_all`; a channel or
  port change ends the held notes where they were played and recentres a bend first; mute and solo end
  held notes. The fuzzer above found no stuck note. The timing (block start plus the surface's 1 ms
  poll, ahead of the audio by the output buffer) is A77 and SM12's, not a new finding.
- **Project files**: SWNG, MOTN, SMAP, PATX and RECS bound every index and sanitize every float; motion
  points load through `motion_set`, so a bad page number in a file cannot reach the pool. Old files
  open (the round-1 cut-file and legacy tests still pass). Worst case fits the buffer (above).
- **Set list preload**: the storage thread writes `preload_` only while the engine is in state 1 and the
  engine hands it over only in state 2; a cancel swaps the two back. `session.cfg`'s 416-byte buffer
  holds the longest line set (~170 bytes).
- **Swing per pattern**: `track_swing_depth` reads the playing pattern's swing directly, so a pattern
  switched inside a block swings its first steps with its own value, not the knob's.
- **Project change (LV29) and TEMPO GLIDE**: the fade starts 20 ms plus two blocks before the line, the
  line search is bounded (at most 4 bars of glide), a glide target outside 30-300 BPM is ignored.
- **NaN**: every new command path is behind `Engine::command`'s finite check (MS-9 above).

## Not covered

The screen and the OLED pages, the step map's new gestures (CLIP live layout, NOTE drum layout, SET
LIST page) apart from what their engine commands do, and anything on the Force itself: these
results are desktop x86. The AU-9 cost on the Force is an estimate (A17 several times slower than
the desktop core), not a measurement.
