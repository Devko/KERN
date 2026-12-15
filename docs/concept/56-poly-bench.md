# 56: Poly bench

How many polyphonic synth tracks and voices KERN can run at once before a block is late. Asked by the owner on
2026-12-15 ("how many polysynths can we run in parallel?"), backlog row AU16. Code paths are relative to `kern/`.
The cloud numbers in §3 and the Force numbers in §4.1 are measured; §4's table is the estimate made before the run,
kept for the comparison [A151]. The second half of the owner's question (a whole drum kit in one sampler, a drum rack) is not here.

## 1. What limits it today

Three limits, only one of them the CPU:

| Limit | Value | Where |
|---|---|---|
| Voices a track holds | 8 (`PolyMachine::kVoices`) | `machines/polypool.hpp` |
| Voices across all tracks, VA POLY, WAVE POLY, FM4, E-PIANO, ORGAN, STRINGS, PLUCK, SUPERSAW | a **weighted budget** (`Engine::kPolyCost`, §8; flat 16 voices until 2026-12-15, then 32 for a few hours): 64 VA POLY, 37 FM4 or 128 PLUCK voices, at most 128; the next note steals the quietest voice of any track | `engine/engine.cpp` `poly_make_room` |
| POLYWERK instances | **4** (`PolyWerkPool::kSize`, 512 KiB each, 8 voices x up to 4 unison) | `machines/werk/polywerk.hpp` |
| SUBWERK instances | **8** (`SubWerkPool::kSize`, mono) | `machines/werk/subwerk.hpp` |
| Tracks | 64 (`kMaxTracks`) | `ipc/commands.hpp` |

KERN runs eight full 8-note tracks of VA POLY, WAVE POLY or a keys machine (two before 2026-12-15), four of FM4, plus up to four POLYWERK and eight SUBWERK tracks
beside them. The budget was 16 (set while the machines were estimates [A27]): chosen for CPU, not for the sound a
player wants, and four 8-note pads is a normal ask. The bench answered whether it can grow (§4.1) and the owner
made it a weighted budget (§8, built); the pools are unchanged.

## 2. The bench

`kern-engine --headless-render SECONDS out.wav --poly-bench` (`engine/headless.cpp`, `kDemoPoly`), an empty
project and then:

- N tracks of one machine (`KERN_BENCH_MACHINE`, `KERN_BENCH_TRACKS` 0 to 64), each holding V notes
  (`KERN_BENCH_VOICES`, 1 to 8) spread over about two octaves.
- Every bar all notes go on, over the first blocks (8 a block), and off at seven eighths of the bar: the gate is
  long, and the next bar starts while the last one's release still rings. Every SUSTAIN knob is at full
  (`KERN_BENCH_SUSTAIN`, default on) so a VA POLY or WAVE POLY voice does not decay away while held: the measured
  load is a pad, the worst case for a voice machine.
- The engine's 16-voice budget is lifted for the bench (`Engine::set_poly_budget`); the output line reports
  the sounding voices (`min / mean / max`, from `Engine::poly_voices`), so a run whose notes were stolen or
  never sounded shows.
- `KERN_BENCH_PRESET` (POLYWERK, SUBWERK: a factory preset index, -1 a different one per track),
  `KERN_BENCH_INSERTS` (0 to 2 inserts per track, chorus then drive), `KERN_BENCH_WARMUP` (seconds before
  the statistics, default 1). WAVE tables and POLYWERK's 30 wavetables are built before the run, so a table
  is not Classic and its cost is in the numbers.
- The result line is the one of the heavy bench: mean, p50, p99, p99.9 and worst block as a percent of the
  1451 us block, plus the `render:` line. `KERN_RENDER_CORES` 0 to 3 sets the render workers (AU6) as there.

`tools/bench-poly.sh` runs it on the Force for every machine at 1, 2, 4, 8, 16 and 32 tracks, paced to real time like
`bench-render.sh`, stops a machine's ladder at p99.9 of 100 % (`LIMIT`) or at the end of a pool, and prints one row per
run. `tests/test_engine_polybench.cpp` checks the machine lookup, that 12 tracks of 8 voices all sound (past the
budget and past one bank) and that the output is finite.

The pools are compile time. The shipped values stay; a bench build raises them with
`BENCH_DEFS='-DKERN_POLYWERK_POOL=16 -DKERN_SUBWERK_POOL=32'` (Makefile, into a `BUILD` of its own).

## 3. Cloud reference (x86, measured 2026-12-15)

One cloud core, GCC 13, `-O2 -g` desktop build, 8 voices a track held as in §2, 20 s runs, **mean** block time as a
share of the 1451 us block (the cloud host's p99.9 is dominated by its neighbours and is not quoted). An empty
project costs 0.5 %. "Per track" is (mean - 0.5) / tracks.

| Machine | 8 tracks (64 voices) | Per 8-voice track | With two inserts, 8 tracks |
|---|---|---|---|
| FM4 | 9.2 % | 1.09 % | 11.6 % |
| E-PIANO | 8.1 % | 0.95 % | 10.9 % |
| WAVE POLY | 6.3 % | 0.73 % | 6.9 % |
| VA POLY | 5.6 % | 0.64 % | 7.9 % |
| SUPERSAW | 4.8 % | 0.54 % | 6.3 % |
| STRINGS | 4.0 % | 0.44 % | 5.3 % |
| ORGAN | 3.9 % | 0.43 % | 5.6 % |
| PLUCK | 2.5 % | 0.25 % | 3.8 % |
| POLYWERK, INIT preset (16 tracks) | 7.3 % (128 voices) | 0.43 % | 5.1 % (8 tracks) |
| SUBWERK, one voice a track (32 tracks) | 17.1 % | 0.52 % | n/a |

The cost is linear in the voices: POLYWERK 8 to 16 tracks, SUBWERK 1 to 32, VA POLY 1 to 8 all within a few percent
of a straight line. POLYWERK depends on the preset more than anything else: of its 205 factory presets, four
tracks of the median one take 5.1 % (p50), INIT is about half of that, and the heaviest, 65 FORMANT PAD, takes 8.3 %,
1.6 times the median. Two inserts per track add 0.1 to 0.35 % a track.

## 4. Estimate for the Force [A151]

The cloud core runs the engine about 5.8 times faster than the Force: the AU6 heavy set (40 tracks) takes 48.3 % of
a block on the Force at RENDER 1 CORE ([49 §7.2](49-render-workers.md)) and 8.3 % in the cloud, run the same day.
Two checks agree: SUBWERK costs 0.52 % x 5.8 = 3.0 % a track, and the Werk measurement is about 3 % [V:S7];
POLYWERK's median preset 1.15 % x 5.8 = 6.7 % against 6.4 % for "8 voices x 4 unison" [V:S7]. The ratio is
not the same for every code path (NEON-shaped code gains less from the cloud's SSE, scalar code more), so
the table is a ranking and an order of magnitude, not a promise.

Tracks of 8 voices at which the mean reaches half a block on one core, the point where the AU6 table has the p99.9
near 70 %. It counts nothing else in the set (the AU6 heavy set with only 8 extra tracks is already at 10 %), so subtract what the rest of the set costs:

| Machine | Force, per 8-voice track | Tracks at 50 % | Voices |
|---|---|---|---|
| FM4 | 6.3 % | 7 | 56 |
| E-PIANO | 5.5 % | 9 | 72 |
| WAVE POLY | 4.2 % | 11 | 88 |
| VA POLY | 3.7 % | 13 | 104 |
| SUPERSAW | 3.1 % | 16 | 128 |
| STRINGS, ORGAN | 2.6 % | 19 | 152 |
| PLUCK | 1.5 % | 34 | 272 |
| POLYWERK, median preset (INIT 2.5 %, FORMANT PAD 11 %) | 6.7 % | 7 (INIT 20, FORMANT PAD 4) | 56 |
| SUBWERK, mono | 3.0 % | 16 | 16 |

Three render cores (AU6, the default AUTO from 16 tracks up) take about 1.9 times off the mean, so about twice the
tracks. Read against §1: the budget of 16 voices is 3 to 13 % of a block (PLUCK to FM4), about a seventh of what one
core would carry, and four POLYWERK tracks are 27 % at the median preset. **Estimate: 64 voices (eight tracks of one
machine) cost 12 % (PLUCK) to 50 % (FM4) of a block on one core, 30 to 35 % for VA POLY and WAVE POLY, and about
half of that on three cores.** That is a number for the owner to pick once the Force confirms it; the engine keeps 16.

### 4.1 Measured on the Force, 2026-12-15

First run, `bench-poly.sh` as in §5, 8 s per run (the first second not counted), KERN paused, the engine built from
this branch with the larger pools, render thread on core 3 (RENDER 0), no RCU, throttling or xrun line in `dmesg`.
The run took 8 min 28 s. Percent of a 1451 us block, 8 held voices a track, **mean / p99.9**; "net" is the slope
between 8 and 16 tracks (an empty project with one track is about 4 % of the block):

| Machine | 1 track | 8 tracks (64 voices) | 16 tracks (128) | 32 tracks (256) | Net per track (estimate) |
|---|---|---|---|---|---|
| FM4 | 12 / 14 | 67 / 71 | 131 / 138 | | 8.0 % (6.3) |
| VA POLY | 8 / 11 | 40 / 47 | 77 / 88 | 152 / 172 | 4.6 % (3.7) |
| WAVE POLY | 8 / 10 | 34 / 37 | 64 / 68 | 124 / 132 | 3.8 % (4.2) |
| ORGAN | 8 / 10 | 33 / 39 | 63 / 74 | 122 / 143 | 3.7 % (2.5) |
| SUBWERK (mono) | 7 / 10 | 31 / 36 | 60 / 65 | 116 / 126 | 3.5 % (3.0) |
| E-PIANO | 7 / 10 | 30 / 36 | 58 / 68 | 112 / 128 | 3.4 % (5.5) |
| SUPERSAW | 7 / 10 | 29 / 35 | 54 / 66 | 105 / 129 | 3.3 % (3.1) |
| STRINGS | 7 / 9 | 27 / 32 | 51 / 60 | 98 / 117 | 3.0 % (2.6) |
| POLYWERK, INIT (pool 16) | 7 / 10 | 25 / 31 | 46 / 59 | pool ends | 2.7 % (2.5) |
| PLUCK | 6 / 9 | 19 / 24 | 35 / 44 | 68 / 82 | 2.0 % (1.5) |

- **The estimate held, a little low**: the Force's net cost per track against the cloud's is 6.7 times at the median
  (range 3.6 for E-PIANO to 8.6 for ORGAN; VA POLY 7.2, FM4 7.3, WAVE POLY 5.2, SUPERSAW 6.1, POLYWERK INIT 6.3, SUBWERK
  6.7, STRINGS 6.8, PLUCK 8.0), against the 5.8 assumed. Every machine is within +48 % / -38 % of the estimate. The
  table of §4 is a ranking to trust, not a number.
- **Linear**: doubling the tracks doubles the net cost, and p99.9 stays within 4 to 16 points of the mean up to 16
  tracks (VA POLY 77 / 88 at 128 voices). The first block and retriggers are not what limits it.
- **Only PLUCK carries 256 voices** on one core (82 % p99.9). **Under 80 % p99.9 on one core, with nothing else in the
  set:** FM4 9 tracks (72 voices), VA POLY about 14 (112), ORGAN, E-PIANO, WAVE POLY and SUPERSAW 17 to 19
  (136 to 152), STRINGS 21, PLUCK 31, SUBWERK 20 mono, POLYWERK INIT all 16 of the pool.
- **The budget of 16 voices** costs 8 to 20 % of a block with the project's own 4 %: VA POLY 13 %, FM4 20 %,
  PLUCK 8 %. **64 voices** cost 19 % (PLUCK) to 67 % (FM4) mean and 24 to 71 % p99.9; VA POLY 40 / 47 %.
- The second pass (§4.2) ran the three-core mode, POLYWERK's heaviest preset and two inserts a track.

### 4.2 Second pass, 2026-12-15 (tree with the weighted budget and the drum rack)

Same flow, one pause of 216 s, no `dmesg` line from the run. Mean / p99.9, 8 held voices a track. RND 3 is RENDER 3
CORES (the audio thread and two helpers, [49](49-render-workers.md)):

| Machine | Tracks (voices) | 1 core, RND 0 | 3 cores, RND 3 |
|---|---|---|---|
| VA POLY | 8 (64) | 40 / 47 % | 18 / 22 % |
| VA POLY | 16 (128) | 77 / 90 % | 33 / 38 % |
| FM4 | 8 (64) | 67 / 71 % | 28 / 31 % |
| FM4 | 16 (128) | 132 / 138 % | 53 / 58 % |
| WAVE POLY | 8 (64) | 34 / 38 % | 16 / 19 % |
| WAVE POLY | 16 (128) | 64 / 68 % | 28 / 31 % |

- **Three cores take 2.3 to 2.5 times off the mean** (the AU6 heavy set: 1.9), because poly tracks are all jobs of the
  same size. FM4 at 128 voices, over the block on one core, is at 58 % p99.9 on three. Workers only join from about
  ten jobs (AUTO, [49 §7.2](49-render-workers.md)): a set of a few poly tracks runs on one core.
- **POLYWERK on its heaviest preset, 65 FORMANT PAD**: 6.1 % a track net (the median preset 3 to 4, INIT 2.7). 4 tracks
  (the shipped pool) are 28 / 33 %, 8 tracks 53 / 60 %, 16 tracks 102 / 115 % on one core.
- **Two inserts on every track** (chorus, drive) add 1.2 % a track to VA POLY and FM4 (8 tracks: 50 / 57 % and 76 / 80 %
  against 40 / 47 % and 67 / 71 %). A set that uses inserts everywhere has about a fifth less room than §4.1's table.
- **No regression** from the weighted budget or the drum rack: the one-core rows match the first run within 2 points.
- The 8 FM4 tracks with inserts are at 80 % p99.9, the number to remember when moving the budget: the weighted budget
  holds FM4 to 37 voices (about 36 %), but its 370 per-mille counts no inserts.

## 5. Running it on the Force (owner's go needed)

Nothing here touches the eMMC, the card or MPC. The run **pauses KERN** (its audio goes silent, the project stays
in memory, unsaved edits are not lost but not saved either) for the length of the bench, about 5 to 8 minutes, and
resumes it by itself. That is the one step to say yes to.

**1. On the PC (WSL), read-only for the Force: build the bench engine** from this branch, next to the card build
(the sysroot of `make TARGET=force` must exist):

```sh
cd KERN-dev/kern
make TARGET=force BUILD=$PWD/build/force-bench BENCH_DEFS='-DKERN_POLYWERK_POOL=16 -DKERN_SUBWERK_POOL=32' \
     $PWD/build/force-bench/kern-engine
```

**2. Copy to the Force's RAM** (`/tmp`), same `SSH` as [the update guide](../guides/UPDATE.md)
(`ssh -i ~/.ssh/kern_force_ed25519 -p 2222 ... root@<force-ip>`). Writes only to `/tmp`:

```sh
tar -cf - -C build/force-bench kern-engine -C ../../tools bench-poly.sh | $SSH \
  'rm -rf /tmp/kbench && mkdir -p /tmp/kbench/bin && cd /tmp/kbench && tar -xf - \
   && mv kern-engine bin/ && ln -s /run/kern/card/KERN/lib lib && ls -l bin lib'
```

**3. Run it, with KERN paused for the duration.** The `trap` resumes KERN when the script ends, when you press
Ctrl-C and when the SSH link drops; if all of that fails, `kill -CONT $(pidof kern-engine kern-ui)` does it:

```sh
$SSH 'P=$(pidof kern-engine kern-ui); kill -STOP $P; trap "kill -CONT $P" EXIT INT TERM HUP; \
      BENCH_FORCE=1 sh /tmp/kbench/bench-poly.sh /tmp/kbench 8' | tee poly-bench-force.txt
```

`BENCH_FORCE=1` only silences the "kern-engine is running" check: the paused processes use no CPU. Variations,
each a rerun of step 3 with the variables put before `sh`: `LIMIT=80` stops ladders earlier, `MODES="0 3"` adds the
three-core run, `INSERTS=2` puts two inserts on every track, `PRESET=65` runs POLYWERK and SUBWERK on their
heaviest preset, `MACHINES="VA POLY|FM4"` runs two machines. Paste `poly-bench-force.txt` into the thread.

**Remove afterwards**: `$SSH 'rm -rf /tmp/kbench'` (RAM; a power cycle does it too).

## 6. What the result decides

| Result | Action |
|---|---|
| **Measured**: 64 voices stay under 72 % p99.9 on one core for every budgeted machine, 32 under 40 % | **Built (owner, 2026-12-15): the weighted budget of §8**, after a first raise from 16 to 32 flat voices. 64 units are about 37 % mean and 45 % p99.9 of a block, so FM4 (the dearest) is held at 37 voices, 71 % p99.9 only at 64. The three-core numbers of §4.2 (2.4 times off the mean, but only from about ten jobs) could double the unit budget for sets that engage the workers; the budget does not know that yet; the CPU guard ([09 §1](09-mvp-plan.md)) that refuses a new bank near 70 % stays. `test_engine_polybench` checks the caps |
| FM4 or E-PIANO tracks stop far below the others | Give them a lower weight in the budget (a voice costs 1 each today) or a per-machine cap, as the machines' `cost` field was meant for ([14 MR4](14-machines.md)): the bench numbers fill it |
| POLYWERK median preset stops at 4 tracks | Leave its pool at 4; the pool is memory (512 KiB each) as well as CPU, so a larger pool is a separate decision |
| Mean fine, p99.9 or worst block high | The first block and retriggers: look at `MODES="0 3"`, then at the render pool's cost estimate |
| Ratio to the cloud differs a lot from 5.8 | Did not: it held within 40 % (§4.1) |

## 7. Not measured, open items

- **PB1** The Force run: **Done** 2026-12-15 (§4.1). A151 holds.
- **PB6** The second pass: **Done** 2026-12-15 (§4.2). Left: SUBWERK on its heaviest preset, and a live check of the weighted budget on a heavy set.
- **PB2** Not in the bench: the sends and returns, the master chain, MIDI, the screen and the audio I/O wake-ups. The bench
  is the machines and their insert chains plus the mixer; 64 x 2 buffers leave 0.8 ms of DSP per block
  ([49 §7.2](49-render-workers.md)).
- **PB3** A mixed set (a bass, two pads, a lead, drums beside them) rather than one machine at a time: the heavy
  bench of AU6 is that for machines, not for a poly-heavy set.
- **PB4** Cost per voice with chords through CHORD and the arp (more note-ons per bar than the bench's one).
- **PB5** The registry's `cost` field (MR4) from §4.1's net numbers, and the budget decision of §6.

## 8. The weighted budget (built 2026-12-15)

The owner asked whether the limit should be dynamic and picked this ("ok do it"). A voice counts by what it costs, not
as 1.

**The rule.** Each budgeted machine has a weight, its registry `cost` ([14 MR4](14-machines.md)): one track holding 8
voices, the mean per-mille of a 1451 us block above the empty project, from §4.1: **FM4 80, VA POLY 46, WAVE POLY 38,
ORGAN 37, E-PIANO 34, SUPERSAW 33, STRINGS 30, PLUCK 20** (the cost of one voice is `cost` / 8, a per-mille). The sum of
sounding voices x cost may not reach `Engine::kPolyCost` = 8 x 370 (370 per-mille: 37 % mean, 45 % p99.9 on the Force
for VA POLY), and the voices may not pass `kPolyMaxVoices` = 128. A note that finds either limit reached steals the
quietest voice of any track (`poly_make_room`, the rule it always had), so the sum passes the limit by at most one voice,
under 1 % of a block. In voices: 64 VA POLY, 77 WAVE POLY, 98 STRINGS, 37 FM4, and 128 PLUCK (the cost would allow 148; the ceiling of 128 voices stops it). The same project steals the same note on the same input.

**The safety net.** The audio thread's recent peak (`cpu_peak_`, the value the new-bank guard reads) over `kPolyShed`
= 85 % of the block, with at least `kPolyShedFloor` = 16 voices sounding: a new voice steals one instead of adding,
and a toast says "CPU at N %: voices stolen" (once a second). A light set is never touched; a heavy one stops growing
and degrades instead of clicking. It only exchanges voices on a new note: it kills nothing that sounds while the
player is quiet. Rejected as the main rule: a limit that depends on load alone would drop a different note depending on
what the Force did a second ago.

**Where.** `core/machines.cpp` (the costs), `Engine::poly_make_room` (`engine/engine.cpp`), the constants in `engine/engine.hpp`;
the bench lifts both with `Engine::lift_poly_budget`. `test_engine_polybench`: PLUCK and VA POLY keep all 64 voices of
8 tracks, 8 FM4 tracks sound 37, the shed at 95 % load with 32 voices, and nothing below 16 voices.
Not tuned on a heavy set: the 370 and the floor are the numbers to move after PB6 (three cores) and a live check.
