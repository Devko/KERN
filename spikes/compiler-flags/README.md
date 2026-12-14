# Spike: compiler and flags for the Force build

**Question.** Does another compiler (GCC 13/14, Clang 18/20) or other flags (-O3, NEON-enabling
float flags, -ffast-math, LTO, PGO, -fno-plt, -ffp-contract) make KERN's DSP cheaper on the Force
(RK3288, Cortex-A17, NEON), without changing the sound and while staying glibc 2.31 compatible?

**Answer (2026-12-12, qemu instruction counts; Force timing pending).** Yes. Stay on GCC 13 and
change the engine's flags. Today's `-O2` without `-funsafe-math-optimizations` keeps GCC from using
NEON for any float vector code on ARMv7. That includes PolyWerk's hand-vectorised `simd.h` types, which
fall back to scalar VFP: PolyWerk costs about 1.8x what it costs as an MPC plugin, which is built with
`-O3 -funsafe-math-optimizations`. The sub-flags that change results can be switched back off:

    -O3 -funsafe-math-optimizations -fno-associative-math -fno-reciprocal-math -fsigned-zeros
    -fno-trapping-math -fno-math-errno         ("neon-nt")

That set lets GCC use NEON and keeps evaluation order, divisions, signed zeros, and NaN/inf
handling (no `-ffinite-math-only`, so `std::isfinite` stays honest). `-fno-trapping-math` only
drops the assumption that FP exceptions trap (KERN never enables them); it lets GCC if-convert the
select-heavy STRATA loops (131 loops vectorise in `machines/*.ti.c` and enaga-dsp instead of 25).
Its renders are bit-identical to the same set with `-ftrapping-math` ("neon-ne" below) and it
costs the same today, but it is what lets rewritten loops vectorise (master clip, below). Denormals do not change: the
audio thread already sets FPSCR.FZ (`sys::set_flush_denormals`, `Engine::render`), so VFP flushes
like NEON does. On top of that set, LTO and PGO give more.

## Results

Issue-cost proxy per 64-frame block (qemu plugin `qemu/cost.c`: instructions, NEON q-register ops
x2, VFP divide/sqrt x14), from a long run minus a short one, as change against today's build
(gcc13 `-O2 -g`). Workloads: `engine` = factory project, demo set; `depth` = the performance-depth
set; `polywerk` = 8-note chord, both oscillators x4 unison; `subwerk` = heavy Duo patch, a note every
50 ms. Built by `bench.mk` with the engine's own flags (`ENGINE_CXX`).

| build | engine | depth | polywerk | subwerk |
|---|---|---|---|---|
| gcc13 -O2 (today; 227k / 225k / 215k / 131k) | 0 | 0 | 0 | 0 |
| gcc13 -O2 -fno-math-errno | 0.0% | 0.0% | 0.0% | 0.0% |
| gcc13 -O2 -ffp-contract=fast | -0.4% | -0.4% | 0.0% | 0.0% |
| gcc13 -O2 -flto | -3.3% | -3.3% | -0.3% | -1.3% |
| gcc13 -O3 | -2.2% | -2.2% | -7.7% | -8.2% |
| gcc13 -O2 neon-ne | -0.2% | -0.2% | -40.0% | -8.5% |
| gcc13 -O3 neon-ne | -8.8% | -8.8% | -45.3% | -16.5% |
| gcc13 -O3 neon-ne -flto | -13.0% | -12.9% | -45.1% | -19.9% |
| gcc13 -O3 neon-nt | -8.4% | -8.4% | -45.2% | -15.7% |
| gcc13 -O3 neon-nt -flto | -12.8% | -12.8% | -44.9% | -18.8% |
| gcc13 -O3 neon-ne -flto -fno-plt | -13.0% | -12.9% | -45.1% | -19.9% |
| gcc13 -O3 neon-ne -flto + PGO | -20.2% | -20.2% | -43.0% | -20.2% |
| gcc13 -O3 -funsafe-math -fno-math-errno | -13.1% | -13.1% | -45.5% | -15.8% |
| gcc13 same + -flto | -17.3% | -17.3% | -45.2% | -18.5% |
| gcc13 same + -flto + PGO | -25.5% | -25.6% | -43.1% | -19.2% |
| gcc13 -O3 -ffast-math | -16.2% | -16.2% | -45.5% | -17.8% |
| gcc14 -O2 | +0.8% | +0.8% | -1.1% | -0.9% |
| gcc14 -O3 neon-ne -flto | -13.4% | -13.3% | -45.1% | -21.8% |
| clang20 -O2 | +2.3% | +2.1% | -38.9% | -13.2% |
| clang20 -O3 | +1.8% | +1.6% | -38.9% | -15.7% |
| clang20 -O3 -ffast-math | -16.5% | -16.8% | -38.9% | -17.5% |

Clang vectorises PolyWerk's GCC vector types without extra flags but is slower than GCC on KERN's
own machines. GCC 14 is GCC 13 within 1-2%. PGO was trained under qemu on shorter runs of the same
four workloads, so its gain here is optimistic.

**Sound.** `compare.py` against today's build, 30 s renders (engine RMS -13 dBFS):

- Bit-identical: `-fno-math-errno`; `-O3` on the engine (not on PolyWerk/SubWerk: more inlining lets
  GCC fold libm calls at compile time, about -146 dB).
- neon-ne, with or without LTO/PGO, GCC 13 or 14: engine null -89 dB (absolute about -102 dBFS,
  under the 16-bit dither), level and every 1/3-octave band 40 Hz-16 kHz within 0.00 dB, no NaN,
  inf or denormal. PolyWerk -124 dB, SubWerk -114 dB.
- `-funsafe-math-optimizations` without the exactness sub-flags: engine -81 dB, SubWerk -68 dB
  (SubWerk ships with that set, so its own reference sound is that build).
- `-ffast-math`: GCC -81 dB, Clang -53 dB (max sample difference 0.079). Also turns `isfinite`
  into `true`. Rejected.
- Clang without fast-math: -89 dB (it contracts a*b+c into FMA by default; `-ffp-contract=off` is
  no closer).

**Tests.** `tests/test_engine_*`, `test_machines_*`, `test_platform` under qemu-arm against the
2.31 sysroot: today's flags 17/17, `-O3` neon-ne 17/17, `-O3 -funsafe-math -flto` 17/17. All bench
builds need at most GLIBC_2.29 and only the allowed NEEDED libraries.

**Where the engine's time goes** (`qemu/prof.c` + `flat.py`, today's build, demo set): VA voice back
half 11%, reverb 9%, chain drive 4%, SVF 4%, master clip 4%, envelopes 3%, libm 3%. About 15% is
per-block control code, not DSP: `Engine::resolve_track`, `scene_morph`, `param_quantize`,
`param_def`, `param_byte`, `Engine::render`. Flags do not help much there; caching resolved
parameters while nothing changes would.

## Where NEON pays (2026-12-12, same proxy)

The Cortex-A17's NEON datapath is 64 bits wide: a 4-lane q op issues every 2 cycles (measured by
SubWerk, its docs/PERFORMANCE.md), so 4 lanes buy 2x at most, and less once a loop needs selects
for every branch. KERN's STRATA machines are mostly per-sample recursions (filters, envelopes,
one-poles) inside one voice or track; those do not vectorise along time. Ranked by what they
save on the engine workload, against gcc13 -O3 neon-nt:

| # | Where | Share of engine | What | Saving (engine) | State |
|---|---|---|---|---|---|
| 1 | PolyWerk, SubWerk | their own blocks | NEON-enabling flags: their `simd.h` vector types are NEON again | -45% / -16% of their cost | flags |
| 2 | all machines | | -O3 + neon-nt + LTO | -13% | flags |
| 3 | per-block control: `resolve_track`, `scene_morph`, `param_quantize`, `param_def`, `param_byte`, `Engine::render` | ~17% | not NEON: resolve a track's parameters only when an input changed | up to ~12% (estimate) | proposed |
| 4 | master clip (`kmach_master_clip`) | 4.2% | two passes (antiderivative at every input, then the quotients), both vectorise | -2.0%, bit-identical (scalar and NEON builds) | prototype: `master-clip-neon.diff` |
| 5 | VA POLY voices (`kmach_va_back`, `VaVoice::run`) | 14.6%, ~70% of it VA POLY | voices in NEON lanes (SoA, PolyWerk's pattern) | ~0 on the demo set (2.1 poly voices on average); up to ~2x on a VA POLY track playing 8-voice chords, the worst case the block budget is about | large rewrite; decide on measured worst cases |
| 6 | reverb damping (8 one-poles side by side in `reverb_chunk`) | 7.9% | transpose to lines-in-lanes for the one-poles | ~-1% (estimate) | not tried |
| — | chain drive (`kmach_chain_drive`) | 6.6% | ADAA pass with selects, then the DC blocker scalar | 0.0% (the three branches all computed cost what the lanes save), and not bit-identical | dropped |

Average voice counts come from counting `VaVoice::run` frames over the 30 s demo set: VA POLY
2.07 voices, mono VA 0.90.

## Findings for the build (owner: the MVP build thread)

1. Engine flags: `OPT ?= -O3 -g` plus the neon-nt set for `ENGINE_CXX` and the engine's C files
   (`*.ti.c`). UI is GPU-bound: leave it alone.
2. LTO (`-flto=auto`, `AR := $(CROSS)gcc-ar`) adds about 4% on the engine. LTO objects in
   `libkern-engine.a` need `gcc-ar`, and the link must see `-flto` too.
3. PGO adds about 7% more, but needs a training run under qemu in the card build, and Ubuntu's
   cross `libgcov.a` needs `__fcntl_time64` (shim in `pgo_compat.c`; training binary only). Later.
4. Clang build: `simd.h`'s `__builtin_shuffle` is fixed on main since this ran; three warnings that `-Werror` turns into
   errors (`wavetable.cpp:633` unused lambda capture, `sim_engine.hpp:42` unused field,
   `headless.cpp:210` infinity under fast-math).
5. PolyWerk's inline asm `gatherF` (synth.cpp:460) does not compile at `-O0` ("impossible
   constraints"); a debug build of the engine fails.
6. SubWerk is vendored now (`third_party/subwerk`): it was tuned with `-O3 -funsafe-math-optimizations`
   and PGO, and under today's engine flags it loses its NEON too.

## Running it

Cloud or WSL, from `kern/` (needs `tools/make-sysroot.sh`, `qemu-user`, the cross GCCs, clang;
SubWerk's `dsp/` copied to `spikes/compiler-flags/subwerk/`, or `SUBWERK=0`):

    KERN=$PWD SYSROOT=build/force/sysroot OUT=/tmp/flags sh ../spikes/compiler-flags/matrix.sh ../spikes/compiler-flags/configs.txt
    M=/tmp/flags OUTD=/tmp/flags-out sh ../spikes/compiler-flags/hashes.sh gcc13-O2      # per config
    python3 ../spikes/compiler-flags/compare.py /tmp/flags-out gcc13-O2 <configs...>
    # instruction counts: qemu 9.2 built with --enable-plugins --enable-capstone, then
    gcc -shared -fPIC $(pkg-config --cflags glib-2.0) -I<qemu>/include/qemu qemu/cost.c -o cost.so
    QEMU=<qemu>/build/qemu-arm PLUGIN=cost.so M=/tmp/flags sh ../spikes/compiler-flags/count.sh gcc13-O2

On the Force (read-only for the device: /tmp only, MPC keeps running): copy the stripped
`kern-bench` builds to `/tmp/kern-flagbench/bin/<config>` with `force-run.sh` as `run.sh`, then
`sh run.sh > result.txt`, and `python3 summarise.py result.txt`.
