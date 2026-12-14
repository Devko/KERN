# 00: Current state: what exists, what KERN can harvest

KERN is a new engine (ADR-0001). This document reviews existing code as a parts inventory: what each piece
is, how it is coupled to Enaga and the C674x, and what it costs to bring into KERN.

## 1. Sources reviewed

| Code | Where | Licence | Size |
|---|---|---|---|
| STRATA | S5 (`db936ae`, v0.6.0-199) | MIT [V:S5 LICENSE] | core 22,221 lines, dsp 18,454, app 31,730, tests 88,040, host 916 [V:S5, `wc -l`] |
| Enaga | S6 (v0.4.0, `7487bbf`) | MIT [V:S6 LICENSE] | portable DSP library: 7 C files + headers, 2,148 lines (`runtime/dsp/`, `include/enaga/dsp*`) |
| SPINE | S8 | The owner's code; RackForcePlugin has no LICENSE file [V:S8] | `spine.h` 147 lines, `spine.cpp` 1,862 |
| Werk plugins | S7 (PolyForce, DrumForce, GrooveForce) | The owner's code | NEON vector layer `dsp/simd.h`, filters, on-device bench harness |

STRATA v0.6.0 and later pin Enaga 0.4.0; the loader checks only `ENAGA_ABI_VERSION` (0) [V:S6 abi.h].

## 2. STRATA's architecture

STRATA is C++20 with `-fno-exceptions -fno-rtti -Wall -Wextra -Werror`, stack frames at most 16 KiB
[V:S5 CLAUDE.md:49]. Three layers, with the dependency rule enforced by a check script
(`tools/enaga_check.sh`) [V:S5 docs/HANDOFF.md:30]:

| Layer | Role | Includes Enaga |
|---|---|---|
| `core/` | Sequencer model: pattern, step edit, scheduler, perform, mutate, arp, generate, arrangement record, project and serialization, sample pool and PCM, sounds and factory content | No: "core/ never includes it" [V:S5 core/arp.hpp:2] |
| `dsp/` | Machines (VA, VA POLY, FM, FM POLY, wavetable, sample, grain, plucked, kick, snare, hat, perc, ambient), buses, insert chain, master FX, looper, capture, repeat, tape stop, freeze | Yes: 29 files; mostly `enaga/dsp.hpp` (20) and `enaga/dsp/math.h` (6) [V:S5 grep] |
| `app/` | Engine (the block loop), storage, the SmplTrek UI (128x128 4-bit canvas, 15 pads, keys, encoders) | Yes: the Enaga app and host API throughout |

**Real-time contract.** One engine object owns the live pattern, kit, machine slots, scheduler and mixer;
the main context reaches it only through a lock-free command ring and reads only a published `Status`.
No allocation, files, blocking, drawing or LEDs in the audio path; all storage is taken in `init()`
[V:S5 app/engine.hpp:1-8].

**One block, in order** [V:S5 app/engine.hpp:10-20]:

1. apply at most `kMaxPerBlock` commands;
2. ask Enaga's clock which ticks (96 PPQN) fall in this block, each with its frame;
3. resolve each tick into events and trigger machines on that frame (sample-accurate timing);
4. prepare machines and insert chains at control rate;
5. render each track into the mixer, then buses and master;
6. publish playhead, peak and voice count.

KERN keeps this order and contract; it changes where the ticks come from (KERN's own clock), how wide the
render step is (parallel, [02 §4](02-architecture.md#4-real-time-plan-without-kernel-changes)), and what is
published (a larger snapshot for a 7-inch screen).

**Limits that came from the SmplTrek**: `kTracks = 8` [V:S5 core/pattern.hpp:38]; a 12-voice POLY budget
across the project [V:S5 app/engine.hpp:129]; a 120 MiB heap with at least 8 MiB kept free at init
[V:S5 CLAUDE.md:48]; a CPU guard that sheds POLY voices and grains near the block budget
[V:S5 app/engine.hpp:28].

## 3. Coupling to the Enaga ABI

The ABI is two C structs: `enaga_host_t`, a function table the firmware gives the app (log, time, fatal,
rate and block size, text, audio load, LEDs, files, streams, menus, MIDI send and channel, clock control
and ticks, battery, speaker and headphones), and `enaga_app_t`, the callbacks the app gives back (`init`,
`update`, `draw`, `stop`, `event`, `audio`, `midi_sysex`) [V:S6 include/enaga/abi.h]. The runtime brings
its own heap and math with no libc; `operator new` is fatal on out-of-memory [V:S6 runtime/runtime.cpp].
Files may be opened only from the main context, at most 8 files and 8 streams [V:S6 abi.h].

What each STRATA layer takes from it:

| Layer | Uses | KERN replacement |
|---|---|---|
| `core/` | Nothing | None needed |
| `dsp/` | Enaga's DSP library (oscillators, filters, envelopes, buffers, dynamics, effects, sample readers), its math functions in place of libm, and the constants `ENAGA_SAMPLE_RATE`/`ENAGA_BLOCK_FRAMES` (34 files reference a rate or block constant [V:S5 grep]) | Vendor Enaga's DSP library as a third-party library (portable C). The rate becomes a parameter set at init |
| `app/engine` | Clock ticks, block callback, MIDI send, audio load, LEDs, the main/audio context split | KERN engine: own clock, ALSA I/O thread, render workers, surface thread |
| `app/storage` | Enaga files and streams, main context only | POSIX files on the card, a storage thread, atomic saves |
| `app/ui_*` | 128x128 4-bit canvas, 5x7 font, keys and 15 pads, menus | Replaced by `kern-ui` (ADR-0004) |

`tests/fakehost.cpp` implements the host table on a PC, which is what makes `app/` testable on the host
[V:S5 docs/HANDOFF.md §4]. KERN needs no equivalent: its platform layer has a desktop backend
([05](05-dev-workflow.md)).

## 4. Portable code vs C674x-specific code

| Concern | Finding |
|---|---|
| Intrinsics | One: `_dotp2`, behind `STRATA_TI_PACKED`, which is off. `MUST_ITERATE` pragmas behind `STRATA_TI_HINTS`, also off [V:S5 dsp/tihints.h]. Nothing to remove; nothing to port |
| Loop shape | 17 `*.ti.c` files, 2,246 lines: plain C99 loops with `restrict` pointers, written so TI's `cl6x` can software-pipeline them [V:S5 dsp/*.ti.c]. They compile anywhere. They are shaped for one VLIW core (long single-voice inner loops over a 16-frame slice); NEON wants several voices per vector instead ([04 §5](04-performance.md#5-neon-strategy)) |
| Fixed point | The DSP is float. Integers appear where they belong: int16 sample storage and uint32 phase accumulators in sample and grain readers [V:S5 dsp/*.ti.c]. Nothing to convert |
| Memory layout | Cost comments assume a small L1D and slow DDR (for example the grain reader's "memory tax" per DDR read [V:S5 dsp/grain.cpp:16-38]). They remain a useful model for the A17's 32 KiB L1D, with different numbers |
| DMA | None in STRATA: audio buffers arrive through the Enaga callback |
| Heap | One 120 MiB heap, everything allocated in `init()`. Matches KERN's model: allocate at start, lock, no allocation on the audio path |
| Performance numbers | Measured on the emulator and on the unit. VA POLY costs 2.16 budget points per voice with `cl6x` and 3.82 with GCC alone [V:S5 CLAUDE.md:106]; reverb and delay together 16% [V:S5 docs/BUDGET.md:49]. These are C674x numbers; [04](04-performance.md) re-derives budgets for the A17 |

Conclusion: STRATA's code has almost nothing C674x-specific. The work is reshaping the hot loops for NEON
and lifting the SmplTrek's limits (8 tracks, 12 POLY voices, one core), not removing TI code.

## 5. Harvest plan and effort per module

Effort is engineer-days for one developer familiar with the code: **estimates**, not measurements.

| Module | Contents | Goes into | Work | Estimate |
|---|---|---|---|---|
| `core/` sequencing: `pattern`, `stepedit`, `editops`, `scheduler`, `queue`, `perform`, `mutate`, `arp`, `generate`, `arrrec`, `zones`, `modslot` | Pattern model, parameter locks, scheduling, perform macros, generation | `kern-core` library | Lift into its own build with its tests; make the track count a template or init parameter (KERN STEP wants 8-16); keep 96 PPQN | 6-10 |
| `core/` project: `project`, `serialize`, `factory`, `sounds`, `usersounds` | Project and sound formats | `kern-core` | Reuse the serialization primitives; new KERN project format with personality sections (ADR-0008) | 5-8 |
| `core/` samples: `pcm`, `samplepool`, `prep` | WAV decode, pool, preparation passes | `kern-core` | Rate becomes a parameter (`prep.hpp:54`, `samplepool.hpp:71` hardcode 48000); pool sized from config | 2-4 |
| `core/help`, `browse` | SmplTrek help text, file browser model | Drop help; reuse browse model | Minor | 1 |
| `dsp/` drums: `kick`, `snare`, `hat`, `perc`, `click` | Synth drum voices | DRUM, STEP | Compile with the vendored Enaga DSP; rate parameter; re-check golden renders | 3-5 |
| `dsp/` synths: `va`, `vapoly`, `fm`, `fmpoly`, `wavetable`, `plucked` | Mono and poly synth voices | STEP, CLIP, GEN | As above, then restructure POLY machines to 4 voices per NEON vector | 3-5, then 10-15 |
| `dsp/` sampling: `sample`, `grain`, `looper`, `capture`, `repeat`, `tapestop`, `freeze`, `frozen`, `ambient` | Sample and texture voices, live capture | LOOP, DRONE, all | Rate parameter; streaming from card instead of whole-sample RAM for long loops | 5-8 |
| `dsp/` mix and FX: `buses`, `chain`, `masterfx`, `lfo`, `audition` | Mixer, sends, insert chain, master FX, modulation | Core mixer | Parallel render needs per-track buffers merged after the fork-join | 4-6 |
| `app/engine` | The block loop and glue | Pattern only | Rewrite as `kern-engine` around the same block order | (part of M3) |
| `app/storage` | Saves, loads, streams | Pattern only | Rewrite on POSIX: storage thread, atomic save | (part of M3) |
| `app/ui_*`, `app.hpp` | SmplTrek screens and gestures | Reference only | Replaced by `kern-ui` | 0 |
| `tests/` | 4,876,600 host checks, golden renders that pin every machine's sound [V:S5 docs/HANDOFF.md:29, 171] | With each harvested module | Port the harness; ARM golden renders compare with a tolerance (ADR-0006) | 3-5 |
| Enaga `runtime/dsp`, `include/enaga/dsp*` | DSP primitives the machines call | `third_party/enaga-dsp` | Vendor as is; envelope render is recurrence-bound (16% of STRATA's DSP time [V:S5 docs/BUDGET.md:1365]), a NEON candidate | 1-2 |

**SPINE** (GEN's composer, [03 §5](03-personalities.md#5-kern-gen)). A pure, deterministic
`generate(SpineParams) -> Score`: same parameters, deep-equal result [V:S8 spine.h:123-125]. A `Score` holds
parts (kick, bass, hat, chord, arp, lead), a key, a scale, a progression and a section timeline
[V:S8 spine.h:75-86]; parameters include seed, key, scale, density, variation, brightness, tension, vibe,
mutation, swing, humanize, space, arrangement length, CC automation, and per-part re-roll seeds
[V:S8 spine.h:88-121]. Timing is 24 PPQN, a 16th is 6 ticks [V:S8 spine.cpp:37, 48]; KERN's 96 PPQN is an
exact factor 4. It allocates (`std::vector`, `std::string`, `std::map`) and so runs on a control thread,
never the audio thread. Only `buildSpineRack` depends on the ModularRack types. Work: lift `spine.h/.cpp`,
its RNG and presets into `kern-spine`, drop the rack adapter, add a `Score -> KERN pattern` converter:
**3-5 days**.

**Werk plugins.** The GCC vector-extension layer (`dsp/simd.h`, 4 floats per vector, SSE on x86), state
variable filters that run 4 voices per vector, the `bench-device` harness and the profile-guided build
[V:S7 PolyForce/docs/PERFORMANCE.md, Makefile:44-48]. Measured on the Force inside MPC: 8 voices x 4 unison
at 6.4% of one core's 2902 us block, p99, pinned to core 1 [V:S7 PolyForce/docs/PERFORMANCE.md:42].
Work: lift `simd.h`, the filters and the bench harness: **3-4 days**.

## 6. What KERN does not inherit

- The SmplTrek UI and its single-context model (`update`/`draw` on the main context).
- Enaga's runtime (heap, math, file and stream limits, LED and menu calls).
- The 8-track and 12-voice limits as compile-time constants.
- The emulator as a performance reference: it models no caches or DDR and the unit read 1.2-1.8x the emulator on
  a default beat and 2.0-2.4x on dense parts [V:S5 docs/HANDOFF.md §3]; it measures C674x code anyway. The Force is the only performance reference for
  KERN ([04 §4](04-performance.md#4-how-to-benchmark)).
