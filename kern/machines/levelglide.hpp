// KERN: the drum machines' LVL, glided. out_gain_ used to step at the block edge when LVL moved
// under a sounding voice: a held kick tail stepped by the level ratio in one sample, a +38 dB
// splatter on a 5 kHz high-pass (tests/test_engine_clicks.cpp). Each render chunk now takes the
// gain from where the last one ended, 0.45 of the gap closer to LVL, and ramps across the chunk:
// about 3 ms to settle at 64 frames. Steady state is the old single-gain mix. A trigger snaps
// (LevelGlide::snap): a hit, and a p-lock on LVL with it, starts at LVL as before; the voice it
// steals jumps with it, under the new hit's own attack, as it always did.
#pragma once

#include <cmath>

#include <enaga/dsp.hpp>

#include "drumloops.h"

namespace kern::mach {

struct LevelGlide {
    static constexpr float kGlide = 0.45f;
    static constexpr float kSnap = 1e-4f;

    float now = -1.0f;   // < 0: snap to the target on the next chunk
    float from = 0.0f;
    float to = 0.0f;

    // Once per render chunk, before the voices mix.
    void step(float target) {
        from = now < 0.0f ? target : now;
        if (now < 0.0f || std::fabs(target - now) < kSnap) now = target;
        else now += kGlide * (target - now);
        to = now;
    }
    void snap() { now = -1.0f; }

    // out += gain * in at the chunk's gain.
    void mix(float *out, const float *in, int n) const {
        if (from == to) enaga_mix(out, in, n, to);
        else kmach_mix_ramp(out, in, n, from, (to - from) / float(n));
    }
    // The steal fade: the voice's own gain walks down by fade_step a sample on top.
    void mix_fade(float *out, const float *in, int n, float gain, float fade_step) const {
        const float start = from * gain;
        const float end = to * (gain - fade_step * float(n));
        kmach_mix_ramp(out, in, n, start, (end - start) / float(n));
    }
};

}  // namespace kern::mach
