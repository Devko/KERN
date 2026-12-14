# PolyWerk DSP (vendored)

The sound engine of PolyWerk, the owner's wavetable synth for the Akai Force (MIT, Copyright (c) 2026
Devko; LICENSE), from `<DEV>\PolyForce` at 0.0.7, `17acd01` (2026-12-12). The GitHub copy,
`Devko/PolyWerk`, is older. Taken: `dsp/synth.*`, `dsp/wavetable.*`, `dsp/mod.h`, `dsp/simd.h`,
`dsp/stages.h`. Not taken: `dsp/notegen.*` (arpeggiator and sequencers: KERN has its own),
`dsp/tuning.*` (`.tun` / `.scl` files; `Patch::tuning` stays null, 12-TET), and the VST2 plugin.

Six changes, each marked `KERN:`. At the top of `dsp/synth.cpp`, a GCC pragma silences a false
`-Wmaybe-uninitialized`, which KERN's `-Werror` would stop on. In `dsp/wavetable.cpp`, `loadWavetable`
reads with stdio instead of `std::ifstream`: the Force build's static libstdc++ file streams need
`__fstat64_time64`, which the glibc 2.31 sysroot lacks. For clang: `transpose4` in `dsp/simd.h` uses
`__builtin_shufflevector` there (GCC keeps `__builtin_shuffle`), and `makeChip` in `dsp/wavetable.cpp`
makes its `kWave` table `static` so its lambda needs no capture (`-Wunused-lambda-capture`). Against clicks
(tests/test_werk_clicks.cpp): in `dsp/synth.cpp` the filter env amount glides (~6 ms) like the
cutoff instead of stepping, and `setPatch` puts the smoothers on target while no voice sounds, since
KERN's engine does not call `render` for a silent machine and the next note would glide from stale
values. Nothing else differs from the source.

Include as `"third_party/polywerk/dsp/synth.h"` (namespace `pf`). The sources build into the engine
library. `pf::Synth`'s constructor allocates (its comb lines, 512 KiB, and the shared Classic tables
on first use): construct at start-up, never on the audio thread. After that nothing allocates,
`tests/test_machines_polywerk.cpp` checks it. `buildBuiltin` and `loadWavetable` allocate and are
for a non-real-time thread. The plan for the KERN machine: `docs/concept/12-werk-synths.md`.
