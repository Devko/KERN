# kern/machines: DSP harvested from STRATA

Copied from STRATA's `dsp/` (MIT, Copyright (c) 2026 Devko; LICENSE.strata) with these changes only:

- namespace `strata` -> `kern::mach`; C symbols `strata_*` -> `kmach_*`, macros `STRATA_*` -> `KMACH_*`.
- `<enaga/abi.h>` -> `kern_abi.h` (block 64 frames, 96 PPQN). The sample rate is a parameter of
  every `init()`; the fallback for a rate of 0 is 44100 (was 48000).
- `core/project.hpp` -> `kitconst.hpp`, the dozen constants the DSP reads.
- `Mixer::kTracks` = 64 (kMaxTracks), the drum-bus mask is 64 bits, no SLAP lines are allocated,
  and `Mixer::set_throw` (the XY pad's mix-into-delay throw) is new.
- `PolyMachine::kVoices` = 8 (was 6); `width.hpp`'s fan has 8 slots.

`*.ti.c` files are plain C (C11) hot loops, kept as they were. Comments still cite STRATA's docs;
they are the design record of the code, not of KERN.

Golden renders: `kern/tests/engine_golden.cpp` checks the machines at 48 kHz against STRATA's own
stored summaries (the port is faithful) and pins KERN's 44.1 kHz renders.

KERN's own changes since the harvest (2026-12-12, measured in QUALITY.md):

- VA: DRV's input clip is ADAA-anti-aliased (`valoops.ti.c`, `va_drive_ad`; `VaVoice::drive_prev_`).
- Chain: dry, width and send gains glide over ~4 ms instead of a one-block ramp (sends stepped);
  `idle()` snaps them (`chain.hpp`, `glide`).
- Master: WRM saturation (`MasterSettings::warmth`, `MasterField::warmth`, `kMasterFields` 15) and
  an 18 Hz subsonic high-pass before the detector.
- `tools/quality.py` and `tests/test_machines_quality.cpp` measure all of it.
- Character pass (2026-12-12, QUALITY.md first section): KICK's DRT is a drive on the body, TON's
  range moved, CLK sets the tick, KNK squared (KERN's SOUND page: PUNCH); the insert chain's and
  the drum bus's clip are anti-aliased, the chain's with make-down and a closing low-pass; VA DRV's
  trim 0.45 -> 0.1 and the base cutoff glides (`CutoffGlide`); the master glue compressor moves
  threshold, ratio and make-up together from a 90 Hz high-passed detector.

Performance mixer, harvested 2026-12-12 (STRATA FEATURES.md "Performance mixer on VALUE", "Master
looper"), with the same mechanical changes as above: `tapestop.*`, `masterfx.*` and
`masterfxloops.*` (pump, crush, noise, gate), `looper.*`, `looperloops.*`, `loopsync.hpp`; the pure
half, `core/perffx.*` (namespace `kern`). The looper has its own buffer in KERN (STRATA lent it
RESAMPLE's). Tests: `tests/test_machines_perffx.cpp`, `tests/test_machines_tapestop.cpp`, through
`tests/strata_check.hpp` (STRATA's TEST/CHECK macros). Changed: the delay freeze test's windows are
32 loops at 44.1 kHz, the first whole number of blocks.
