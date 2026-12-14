# Enaga DSP (vendored)

The DSP part of Enaga (MIT, see LICENSE), as pinned by STRATA (release v0.4.0, 7487bbf):
`include/enaga/dsp.hpp`, `include/enaga/dsp.h`, `include/enaga/dsp/*` and `runtime/dsp/*.c`.
Unmodified. Compile the `.c` files as C11 (they use `restrict`). Include path:
`-Ikern/third_party/enaga-dsp/include`.

The effects scale their line lengths by `rate / 48000` (Enaga's native rate), so they run at
KERN's 44.1 kHz with the same character. `Memory::allocate` uses `new[]`: call every `init` from
the engine's start-up, never from the audio thread.
