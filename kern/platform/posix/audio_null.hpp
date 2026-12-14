// KERN platform: an AudioDevice without hardware. A thread calls the engine once per block at the
// real-time pace (absolute CLOCK_MONOTONIC deadlines, so it does not drift) and discards the output.
// Used when the real device cannot open (02 §11: the engine keeps its clock, the UI keeps moving),
// and on request with KERN_AUDIO=null (headless tests, containers without a sound server).
#pragma once
#include "platform/platform.hpp"

namespace kern::plat {

AudioDevice* make_null_audio_device();

// Wraps `primary` (may be null): open() tries it first and falls back to the null device; the
// wrapper's name() says which one runs. KERN_AUDIO=null skips the primary.
AudioDevice* with_null_fallback(AudioDevice* primary);

}  // namespace kern::plat
