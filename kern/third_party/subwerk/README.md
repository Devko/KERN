# SubWerk DSP (vendored)

The sound engine of SubWerk, the owner's analog-style monosynth for the Akai Force (MIT, Copyright (c)
2026 Devko; LICENSE), from `<DEV>\SubForce` at 0.0.11, `f51869f` (2026-12-12). The GitHub copy,
`Devko/SubWerk`, is older. Taken: all of `dsp/` (`synth.*`, `env.h`, `fastmath.h`, `halfband.h`,
`ladder.h`, `mod.h`, `osc.h`, `simd.h`, `stages.h`). Not taken: the VST2 plugin, its surface and preset
files (the factory presets reach KERN as code, `tools/subwerk_presets.cpp`).

Local changes, marked `KERN:`. `Patch::tune` (`dsp/synth.h`), added to both oscillators' pitch in
`Synth::control` (`dsp/synth.cpp`): the track's TUNE and its LFO on TUNE, which the plugin has no field
for. At 0 the sound is the plugin's to the bit. And in `Synth::control` the Multidrive and cutoff knobs
glide (~5 ms; `driveKnob_`, `cutKnob_`): they ramped over one 0.18 ms control step (the Multidrive bias not at all), so a
jump of the knob clicked (Multidrive +30 dB, cutoff +10 dB; tests/test_werk_clicks.cpp).
The generic-vector `ext<N>` in `simd.h` uses a direct compiler shuffle (`KERN:` marker) to avoid GCC 14's
maybe-uninitialized diagnostic for the lane-assignment loop; its computed lanes are unchanged.

Include as `"third_party/subwerk/dsp/synth.h"` (namespace `sf`; its macros are `SF_*`, PolyWerk's
`PF_*`). The sources build into the engine library. `sf::Synth` is 1.6 KiB and allocates nothing, not
even in its constructor; `tests/test_machines_subwerk.cpp` checks that nothing allocates after
construction. The KERN machine: `machines/werk/subwerk.*`; the plan: `docs/concept/12-werk-synths.md`.
