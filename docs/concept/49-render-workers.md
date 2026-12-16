# 48: Render workers

Read after [04 §6](04-performance.md#6-spreading-work-across-four-cores) and
[02 §4](02-architecture.md#4-real-time-plan-without-kernel-changes). On 2026-12-14 the owner asked for render
workers on the spare cores and whether the Force has only two ("one for audio, one for the rest?"), then for a
plan to spread the audio load itself, "the heaviest load". Paths without a folder are relative to `kern/`.
Work items: AU6 (this), AU6b (returns in parallel, open). Assumptions A136, A137.

## 1. How many cores

Four. The RK3288 has four Cortex-A12/A17 cores at 1.8 GHz, all online, with the `performance` governor
[V:S12 "CPU"]. The "2" comes from Akai's kernel command line, `isolcpus=2-3`: a process that is
not pinned may run only on cores 0 and 1, so `nproc` prints 2. A thread pinned with `pthread_setaffinity_np`
may use cores 2 and 3 [V:S12 "Kernel config"]. KERN already pinned its audio thread to core 3 this way; the
render workers take core 2 and core 1.

## 2. Who runs where

| Core | Runs | Priority |
|---|---|---|
| 3 | `kern-audio` (lane 0 of every block); audio DMA IRQs 41 and 42 (AU15) | FIFO 80; IRQs FIFO 85 |
| 2 | render helper 1 (`kern-render1`); EHCI IRQ 55 | FIFO 79; IRQ FIFO 85 |
| 1 | render helper 2 (`kern-render2`), beside the OS and UI threads that are not pinned | FIFO 79 |
| 0 | `kern-surface`, `kern-ui`, control, storage; most of the OS | surface FIFO 70, rest normal |
| 0 to 2 | the export worker (nice 15, never core 3; [35](35-export.md)) | nice |

Helper 2 shares core 1 with whatever the scheduler puts there, so it is the helper that can lose its core for
a moment; the audio thread does not wait for a helper that has not claimed a job (§4), so a late helper costs
nothing. FIFO 79 stays under the interrupt threads (85) and the audio thread (80).

## 3. The split

The cost of a block is the sum of the tracks' machine renders and insert chains (parallel by nature: a track
reads its own voices and writes its own buffers), then the buses (a chain of dependencies), then the master.

**Parallel:** one job per sounding track: the machine's render, the fades, the track's insert chain, into a
private `mach::TrackOut` (`machines/trackout.hpp`: stereo, four send planes, the cue pair, flags). Each of the
two group buses' insert chains is also one job, when two or more groups have a running insert.

**Serial, on the audio thread, in track order:** `Mixer::accumulate_track` sums each `TrackOut` into the
bus planes (group, drum bus, sends, cue, crossfader, stems, project fade), exactly as the single-threaded loop
did. Because every job writes only its own buffer and the sum runs in a fixed order, **the output is
bit-identical whatever the number of helpers or which one took which job**. The serial path is the same code
with one lane, so there is nothing to compare "against" but itself; `tests/test_engine_render_pool.cpp` does
that (§6).

**Also serial, and why:**

- MIDI-machine tracks: they write the single-producer MIDI ring in track order.
- Returns A to D and the stock reverb: A feeds B, C feeds B and D, FEED and "to reverb" couple them, and they
  share the `wet_l_` scratch. Heavy returns (the plates, the long delay) are the remaining serial cost;
  AU6b parallelises the uncoupled ones.
- The master chain, the metering, the output copy.
- Machine give-backs of the Werk pool (`cut_now`): recorded by the job (`kJobCut`) and done after the join,
  so the pool's free list is touched by one thread. The NaN reset name (`voice_reset_`) the same (`kJobBad`).

## 4. The pool

`engine/render_pool.{hpp,cpp}`: up to two pthread helpers (1 MiB stacks). The audio thread publishes a ticket
(generation, job count, next job in one 64-bit atomic), then runs jobs itself as lane 0; helpers claim jobs
by compare-and-swap on the ticket, longest job first (the order is by the previous block's cost, an EWMA).
There is no lock and no allocation. The join is the audio thread seeing every job done.

Waiting follows the measured costs [V:S24]: a futex wake of a sleeping helper costs 8.5 us at the median
and 16.6 us at p99.9, a spin 1.5 us. A helper spins for `KERN_RENDER_SPIN_US` (default 250 us) after its last
job, then sleeps on a futex; `Engine::render` calls `wake()` at the top of every block, before the work that
precedes the jobs (events, scheduling, clock), so a sleeping helper is already running when the first job is
ready. Two joins per block cost 9.9 us at the median and 18.4 us at p99.9 with spinning workers (1.27 % of a
block) [V:S24].

## 5. The setting

AUDIO > RENDER (Q6), [23](23-settings.md), applies at the next start (`session.cfg` `render_cores=`):

| Value | Helpers | |
|---|---|---|
| 1 CORE | 0 | The audio thread alone; the pool is not started. |
| AUTO (default) | 2, on demand | They take part while the tracks' jobs add up (by the EWMA) to more than 20 % of a block with two or more jobs to share, and stop after 512 blocks (0.75 s) below 10 %. A quiet set pays nothing and never wakes a core. |
| 2 CORES | 1, always | |
| 3 CORES | 2, always | |

Environment: `KERN_RENDER_CORES` wins over the setting (0 is 1 CORE, 1 is AUTO, 2 and 3 as above);
`KERN_RENDER_SPIN_US`; `KERN_CPU_LOG=<s>` for the per-core line below. **The default is AUTO** since 2026-12-14: the Force
bench (§7.2) showed the helpers help, and the owner played a heavy project with AUTO on the Force and found no
stutter of screen or pads and no clicks (A136, still open for longer sets).

The per-core readout: with helpers running (or `KERN_CPU_LOG` set) `kern-engine` logs every 10 s one line:
each core's busy percent from `/proc/stat`, the audio callback's share of a core and its worst block, the
blocks rendered, how many were shared and the most jobs one had, the jobs' time per block (mean and max) and
per lane, total time waiting for helpers, and how often a helper slept. The main thread reads the counters
and /proc/stat. With logging enabled, each interval also reports peak command count and peak times for
dispatch, view publication and worker waits. These peaks can occur on different callbacks. The over-budget
count compares callback duration to the supplied frames at the device rate. Check the device xrun
counter separately to confirm underruns.

At callback entry, the engine snapshots the number of pending surface and UI commands before consuming
either queue. It processes those commands in order, surface first, up to 1,024 per queue. Commands arriving
during dispatch wait for the next callback. The callback regression test refills both rings and measures
512 callbacks with 64 mixer commands each.

## 6. Test

`tests/test_engine_render_pool.cpp`:

1. A stress of the pool alone: 0, 1 and 2 helpers, spin 50 us and 20 ms, 3000 runs of 1 to 64 jobs, each job
   runs exactly once, helpers sleep and wake.
2. Engine identity: the FNV hash of every output bit for 1800 blocks is the same for helpers off, 1 helper
   (2 CORES), 2 helpers (3 CORES), AUTO, and 1 CORE with a pool attached, on the factory set, the depth set
   and a rig of 20 tracks (12 machine kinds holding chords, groups with inserts, a track insert, a plate on
   RETURN B, the crossfader, a cue track), with a group change, machine changes, an unassign, a NaN
   injection and a mute scripted in. It also checks that blocks really were shared.

The same test under ThreadSanitizer reported no data race (host build with `-fsanitize=thread`).
Not run here: the Force cross build, `make TARGET=force test` (qemu), the UI tests (need GLES), and the long
click tests. A fused multiply-add on ARM could differ from the host's separate add by one ulp in the moved
sums; the goldens have a tolerance.

## 7. Expected gain, and the bench

There is no measured Force data for a real set with workers (A136); the numbers below are the estimates of
[04 §2](04-performance.md#2-cpu-budget) (A27) for the worst STEP set, in the render time of one 1451 us block:

| | One core | Three cores |
|---|---|---|
| NEON-shaped code | about 610 us (42 %) | about 340 us (23 %) |
| Scalar code | about 1120 us (77 %) | about 550 us (38 %) |

The serial part after the barrier (block overhead, master, reverb, delay, joins, summing) is about 180 us; the
parallel part is about 430 us NEON and 900 us scalar, divided by three, plus the join and the imbalance between lanes. Amdahl's law limits the gain to about
1.8x (NEON) to 2.0x (scalar) with three lanes, and the returns' and master's share is the limit that AU6b
attacks. The point is the worst block, not the average: the audio thread has about 0.8 ms of DSP time per block
at 64 x 2 buffers [A04], and the cost that matters is the p99.9.

`tools/bench-render.sh` (on the Force, no install, writes only to `/tmp`): renders the heavy set offline for
RENDER 0, 2 and 3 at 8, 16, 24 and 32 tracks and prints block-time percentiles, each core's busy percent
and whether the WAV is bit-identical to the single-core one. `kern-engine --headless-render SECONDS out.wav
--heavy` is the set: the factory performance plus `KERN_BENCH_TRACKS` tracks (default 24) of VA POLY, PolyWerk,
SubWerk, FM4, E-PIANO, WAVE POLY, STRINGS, ORGAN, ACID and VA with inserts, groups and a plate. The offline
render has no audio device, no I/O wake-ups and no UI, so it overstates the headroom of a live run slightly.
The render is **paced to the clock** (`KERN_BENCH_REALTIME=1`, which the script sets): one block of real time
per block, so the helpers sleep and wake as they do live and the cores' busy percentages are the live load; a
run takes as long as the audio it renders (30 s by default, 12 runs about 6 minutes). Unpaced, the render
holds core 3 for minutes at FIFO 80 and the kernel's RCU starves (9 "stall on CPU" warnings on 2026-12-14).
Each run also prints a `render:` line: blocks shared, jobs per lane and the audio thread's wait for helpers,
which show that the helpers took part. The live check is the per-core line of §5 with a project of that size,
then an xrun count over a long set.

### 7.1 First Force run, 2026-12-14 (card a5713410): single core only

The run had a harness bug: the bench pinned itself to core 3 at FIFO 80 *before* starting the helpers, which
inherit that core, so they never got a turn to move to cores 2 and 1 and the audio thread took every job
(cores 0-2 at 0-1 % busy; the "SAME" checks prove nothing for that reason). `RenderPool::start` now waits
until each helper has moved, and the bench pins after starting the pool. The single-core rows are valid.
Render time per block as a share of the 1451 us block, factory performance plus N heavy tracks, 120 s each:

| Extra tracks | Mean | p99 | p99.9 | Worst block |
|---|---|---|---|---|
| 8 | 10.0 % | 15.4 % | 16.4 % | 20.8 % |
| 16 | 24.9 % | 31.0 % | 32.2 % | 58.3 % |
| 24 | 36.1 % | 43.5 % | 48.1 % | 90.8 % |
| 32 | 44.6 % | 58.4 % | 67.5 % | **121.9 %** |

One core misses a block at 32 extra tracks (32 extra tracks each holding a three-note chord, with inserts and groups: a heavier set
than any project so far), and has 9 % headroom at 24 in the worst block. That is the case workers are for.

### 7.2 Second Force run, 2026-12-14 (engine from main c5c1526 run from RAM; card a5713410 stayed)

KERN paused with SIGSTOP for 6.5 minutes (never killed, the project stayed in memory), 24 s of audio per run,
paced to real time. The helpers took part (`render:` lines: every block shared at RENDER 2 and 3, helper cores
busy 20 to 40 %, no RCU or throttling messages in `dmesg`), and **every WAV is bit-identical to the 1 CORE one**
on the device. Render time per block as a share of the 1451 us block, "p99.9 / worst block":

| Extra tracks | 1 CORE | 2 CORES | 3 CORES | AUTO |
|---|---|---|---|---|
| 8 | 17 / 20 % | 15 / 20 % | 15 / 23 % | 18 / 22 % |
| 16 | 34 / 59 % | 25 / 45 % | 22 / 40 % | 22 / 59 % |
| 24 | 51 / 90 % | 33 / 65 % | 28 / 56 % | 28 / 91 % |
| 32 | 71 / **121 %** | 42 / 87 % | 34 / 74 % | 33 / **124 %** |

Mean block time at 32 extra tracks: 48.3 % (1 CORE), 30.8 % (2), 24.6 % (3, AUTO), a gain of 1.6x and 2.0x:
the estimate of §7 (1.8 to 2x) holds for three lanes. Per-core busy: 2 CORES puts 40 % on core 2 and 31 % on
the audio core; 3 CORES 35 / 34 / 25 % on cores 1, 2, 3.

- **AUTO** stays off below about 10 jobs (8 extra tracks: no block shared, the same 17 % as 1 CORE) and at 16
  tracks and up behaves as 3 CORES (mean 24.6 % at 32 tracks). Its worst block is the first one of the run: the
  jobs' cost is unknown until a block has run, so the first block is serial (and cold: 1 CORE's worst block is
  the same 121 %). Live, that block comes when a project starts, not mid-play; a set that gets suddenly heavy
  pays one serial block at most (the cost estimate halves each block, so AUTO joins on the second).
- **Latency (A04):** 64 x 2 leaves about 0.8 ms of DSP per block, 55 % of the 1451 us block. Render time alone
  has the worst block at 40 % (16 extra tracks, 3 CORES) and 56 % (24 tracks): 64 x 2 is a candidate for sets of
  up to about 16 extra tracks with workers (with one core 16 tracks peak at 59 %: no); 24 and above stays at
  64 x 3 or 128 x 2. This is the render only, not the I/O and the rest of the block (A137).
- **Core 1** is the open one: the 3 CORES runs ran with the screen frozen, so a stutter of the touch screen or
  surface under 3 CORES (or AUTO engaged) is not measured. 2 CORES leaves core 1 alone.
- **Live check, 2026-12-14:** the owner played a project with RENDER AUTO on the Force and found no stutter
  of screen or pads and no clicks, so **AUTO became the default**. It is one short session: the per-core line
  (`KERN_CPU_LOG`) and the xrun count over a long, heavy set are still to read; 2 CORES is the fallback if the
  screen stutters.

## 8. Risks

- **RT throttling.** Three FIFO threads spinning on three cores use up to 100 % of those cores; the kernel's
  `sched_rt_runtime_us` throttle would cut them. The audio thread alone has run for hours in AU15's tests;
  the helpers spin only for 250 us after their last job. The first long run reads the throttle in the log
  (`dmesg` "sched: RT throttling activated").
- **Core 1 is shared.** Helper 2 can be delayed by an unpinned task; §2.
- **Heat and power.** Three busy cores draw more; AUTO leaves them idle in a light set.
- **EHCI IRQ 55 on core 2** (the surface, card reader and drive bay's controller) shares a core with helper 1.

## 9. Open

AU6b: returns B and D run beside A and C when FEED and "to reverb" do not couple them (a plate on each is the
usual case), and the master's two-pass clip on a second core. A voice-level split of one very heavy track
(VA POLY with 8 voices of chords) is not planned; the bench shows whether one track ever dominates a block.
