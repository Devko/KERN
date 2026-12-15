# 04: Performance

CPU budget per voice and effect, how to benchmark, the NEON strategy, and how work is spread over the four
cores. Every cost figure here is an **estimate** until M3 measures it [A27, A39].

## 1. Budget basis

| Quantity | Value |
|---|---|
| Engine block | 64 frames at 44.1 kHz = 1,451 us (ADR-0005; ADA2 runs only at 44.1 kHz [V:S13]) |
| Render cores | 3 (audio thread on core 3, workers on 1 and 2); core 0 keeps the OS, surface, control, storage and UI |
| Usable per core | 70% of the block |
| **Render capacity** | 3 x 1,451 us x 0.7 = **about 3,050 us per block** |
| Planning limit | The worst case of a loaded project at **60% of capacity** at p99 (about 1,830 us); the CPU guard acts at 80% |

## 2. CPU budget

The poly machines' cost per voice, measured in the cloud and scaled to the Force by one ratio, with the Force run's
commands, is [56](56-poly-bench.md) (A151); this section's estimates are older.

**Anchor.** The one measured number on this CPU: PolyWerk's 8 voices (two oscillators, LP24 plus drive into
LP12, envelopes), NEON-shaped 4 voices per vector and profile-guided, cost 4.3% of a 2,902 us block at p99,
pinned to one core with MPC running [V:S7 PolyForce/docs/PERFORMANCE.md:18, 33-42]. That is 125 us per
128 frames for 8 voices, about 0.12 us per voice per frame, or **about 7.8 us per voice per 64-frame block**.
The cost per frame does not depend on the rate; per-block overhead roughly doubles with half-size blocks, so
**about 9 us per VA voice** [A39].

**Per voice or instance, per 64-frame block** (estimates; "scalar" means harvested STRATA code before it is
reshaped for NEON, assumed 2-2.5x the NEON figure [A27]):

| Item | NEON-shaped | Scalar harvest |
|---|---|---|
| VA voice (2 osc, filter, drive, 2 envelopes) | 9 | 20-23 |
| FM 4-operator voice | 12 | 30 |
| Wavetable voice | 10 | 25 |
| Plucked voice | 6 | 12 |
| Drum voice (kick, snare, hat, perc) | 5 | 10 |
| Sample voice, stereo, cubic interpolation | 4 | 6 |
| Grain stream, 8 grains | 20 | 40 |
| Track insert chain (filter + drive) | 5 | 8 |
| Mixer per track (sends, pan, meter) | 1 | 1 |
| Reverb, stereo | 100 | 120 |
| Delay, stereo, filtered feedback | 10 | 12 |
| Master (compressor, limiter) | 15 | 20 |
| Block overhead (commands, clock, scheduler, publish) | 20 | 20 |

**Worst-case scenarios** ([03](03-personalities.md)), written in 2026-12-12 as one per planned personality. The personalities were dropped on 2026-12-14; the rows stay as load scenarios (the CLIP row is a sampler-heavy project, DRUM a drum-heavy one):

| Scenario name | Scenario | NEON-shaped | Scalar harvest |
|---|---|---|---|
| STEP | 8 drum tracks (2 voices each), 4 mono synths (2 voices), 4 poly tracks x 6 VA voices, 16 chains, sends, master | about 610 us (20%) | about 1,120 us (37%) |
| CLIP | 6 drum tracks, 2 mono synths, 4 poly x 6, 4 stereo sample loops (2 voices each), 16 chains, sends, master | about 590 us (19%) | about 1,020 us (33%) |
| GEN | kick, VA bass, hat, VA POLY chord x 8, arp, lead, perc, 2 grain streams, 8 chains, sends, master | about 390 us (13%) | about 650 us (21%) |
| DRUM | 16 voices x 3 overlapping hits, 16 chains, sends, master | about 480 us (16%) | about 720 us (24%) |
| LOOP | 8 loops (2 voices each), 8 granular stretch streams, capture, 8 chains, sends, master | about 430 us (14%) | about 610 us (20%) |
| DRONE | 4 layers x 32 grains, 4 x 4 wavetable voices, freeze, long reverb, master | about 740 us (24%) | about 1,250 us (41%) |

Even the scalar harvest stays under the 60% planning limit. Two consequences: STEP can ship on harvested code
before every machine is reshaped, and voice budgets (the 32-voice poly pool) can grow once M3 has real
numbers. If the estimates are off by 2x, the reshaped code still fits.

**Memory.** The A17's 32 KiB L1D and shared 1 MB L2 (Rockchip's figures; the device does not report cache
sizes [V:S12 "CPU"]) hold voice state and a block of every buffer
easily. What streams through memory: reverb and delay lines (several hundred KiB to a few MiB) and sample
reads, which are random access into large buffers. STRATA measured that grain and sample voices at high
pitch pay most for memory [V:S5 dsp/grain.cpp:16-38; docs/HANDOFF.md §3]; M3 benchmarks them at high pitch
specifically.

## 3. The UI

`kern-ui` draws on the GPU; its CPU work (layout, animation, NanoVG path building, command submission) runs on
core 0 at normal priority and must stay under 30% of that core at 60 fps on the busiest page [A37]. The engine
never waits for it (ADR-0003).

## 4. How to benchmark

**The SmplTrek emulator is not a performance reference for KERN.** It runs C674x code, models no caches or
DDR, and the unit read 1.2-2.4x the emulator [V:S5 docs/HANDOFF.md §3]. It keeps one use: confirming that a
machine harvested from STRATA still sounds the same, by comparing its host golden render with STRATA's
before the code is reshaped.

**The Force is the only performance reference.** `kern-bench`, harvested from the Werk plugins'
`bench-device` [V:S7]:

- runs machines, effects and whole scenarios offline on the device, without audio I/O;
- pins itself to one core with SCHED_FIFO, under the `performance` governor;
- runs at least 10,000 blocks after a warm-up; reports mean, p99 and maximum per block, in us and in % of
  the block;
- logs core frequency and temperature, and refuses a result if the frequency dropped during the run [A20];
- records the build (compiler, flags, PGO profile) with every result.

Before M0b (MPC still running) results are taken pinned beside MPC, as the Werk numbers were; afterwards with
MPC stopped. The two are labelled and never mixed.

| Level | What | Where |
|---|---|---|
| Unit and golden tests | Correctness, sound pinned by golden renders (exact on the host, tolerance on ARM, ADR-0006) | Host, CI |
| Instruction counts | Deterministic counts under `qemu-arm` for each machine; a change over 5% is flagged | CI |
| `kern-bench` machines | Per voice and per effect costs (the table in §2) | Device |
| `kern-bench` scenarios | The worst cases in §2, scripted | Device |
| Soak | 1 hour of a worst-case scenario through real audio I/O; zero xruns, temperature and frequency logged | Device, before each release |

**Release gate**: each scenario's worst case at p99 at most 60% of capacity, maximum at most 85%, and a
1-hour soak without an xrun.

## 5. NEON strategy

ARMv7 NEON: 4 x float32 per register, fused multiply-add with VFPv4, no double-precision vectors, no vector
divide, no gather; flush-to-zero always (not IEEE) [V:S1 CPU flags].

1. **Across voices, not along time.** Recursive DSP (filters, envelopes, one-pole smoothers, oscillator
   phase) has a dependency from one sample to the next, so it cannot vectorize along time. Four voices in
   one vector, structure-of-arrays, can. This is how the Werk filters run [V:S7] and the opposite of STRATA's
   `*.ti.c` loops, which pipeline one voice along time for the C674x's VLIW
   ([00 §4](00-current-state.md#4-portable-code-vs-c674x-specific-code)). STRATA's envelope render alone was
   16% of its DSP time, recurrence-bound [V:S5 docs/BUDGET.md:1365]: it is the first candidate.
2. **Along time for non-recursive work**: mixing, gain ramps, panning, waveshaping, format conversion. The
   compiler vectorizes these when allowed: on ARMv7, GCC and Clang only vectorize float with
   `-funsafe-math-optimizations` (or equivalent), because NEON is not IEEE-exact; the Werk builds use it
   [V:S7 PolyForce/Makefile:44-49]. Vectorization reports (`-fopt-info-vec`, `-Rpass=loop-vectorize`) are
   kept in CI for the hot files.
3. **Portable vector types first, intrinsics only where measured.** GCC/Clang vector extensions (Werk's
   `simd.h`) compile to NEON on the Force and SSE on the desktop, so one source serves both. Intrinsics only
   where the benchmark shows a gain, typically table lookups and interpolation (no gather on NEON).
4. **Packed voice pools**: active voices are kept contiguous, so a group of four is full; a pool's size is a
   multiple of four.
5. **Vector math functions**: inline polynomial versions of `tanh`, `exp2`, `sin` over four lanes, replacing
   Enaga's scalar math where it is hot.
6. **Flush-to-zero** in FPSCR on every real-time thread for scalar VFP code.
7. **A scalar reference** of every machine stays in the tree; the NEON version must match it within the
   golden tolerance.

## 6. Spreading work across four cores

Built as AU6: [49](49-render-workers.md) has the implementation (one job per track and per group bus's insert chain, a
fixed-order sum, AUDIO > RENDER, the bench). The text below is the plan it started from; where they differ, 48 wins
(the returns stay serial for now, AU6b).

```
core 3 (audio, FIFO 80)  | I/O | cmds, clock, scheduler | tracks share 1 | join | master | publish |
core 1 (worker, FIFO 79) |                             | tracks share 2 | join | reverb |
core 2 (worker, FIFO 79) |                             | tracks share 3 | join | delay  |
core 0                   | surface, control, storage, kern-ui, OS
```

- **Two phases per block**: phase 1 renders tracks (units: a track; a poly track with many voices splits into
  groups of four voices); phase 2 renders the send buses in parallel; the audio thread then sums the master,
  applies master FX and writes the output.
- **Balancing**: units are assigned longest-first by their cost in the previous block, with hysteresis so a
  unit stays on its core (cache locality) unless the imbalance exceeds 10%.
- **Determinism**: each unit writes its own buffer; sums run in a fixed order. The output is bit-identical
  whatever the partition, so tests compare parallel against single-threaded rendering.
- **Synchronization**: spin then futex; two joins per block cost 18.4 us at p99.9, 1.27% of the block. The
  first join of a block pays the futex wake-up of sleeping workers (8.5 us median); workers start spinning a
  few microseconds before the block to avoid it [V:S24].
- **Fallback**: if M2 shows that one worker core cannot be kept free of other load (all four cores are online,
  and cores 2 and 3 are isolated by Akai's kernel command line [V:S12 "CPU", "Kernel config"]), one worker;
  capacity drops to about 2,030 us, still above every worst case in §2.

Rejected: pipelining blocks across cores (adds one block of latency); one thread per track (too many wake-ups
per 1.45 ms block).

## 7. Build settings for speed

Per ADR-0006: `-O3 -march=armv7-a -mtune=cortex-a17 -mfpu=neon-vfpv4 -mfloat-abi=hard
-funsafe-math-optimizations -fno-math-errno` (as the Werk builds [V:S7 PolyForce/Makefile:44-49]); Clang
with `--target=armv7a-linux-gnueabihf -mcpu=cortex-a17`. Profile-guided optimization trained on the
`kern-bench` scenarios, plus LTO. Both compilers are benchmarked on every release; the faster ships.
