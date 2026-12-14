// KERN STEP: Q-Link acceleration (G10, 08 §5: values never jump; acceleration by turn speed).
//
// Owner: surface agent.
#pragma once
#include <cmath>
#include <cstdint>

namespace kern::step {

// Normalised change for `detents` encoder ticks at a turn speed of `v` detents per second.
//
// Shape (BACKLOG PL23, the owner 2026-12-13: "slow should change slowly, fast bigger steps as
// today"): the Force's Q-Links send 1-3 counts per 10 ms message while turning [V:S18], so an
// ordinary hand turn is tens of counts per second, and the first curve (knee 10/s, 8x at 30/s)
// accelerated nearly every turn. Now a count at rest is 1/256 of the range, rising to 1/128 at
// kKnee; above it the gain grows with the SQUARE of the excess and reaches today's cap of 8x
// (8/128 a count) at kFull, so a quick flick sweeps as far as before. Square rather than linear
// keeps the knee soft. SHIFT divides by 10 (G10).
inline float accel_from_speed(int detents, float v, bool fine) {
    constexpr float kRest = 0.5f, kKnee = 40.f, kFull = 150.f, kMax = 8.f;
    float gain;
    if (v < kKnee) {
        gain = kRest + (1.f - kRest) * (v > 0.f ? v / kKnee : 0.f);
    } else {
        const float x = (v - kKnee) / (kFull - kKnee);
        gain = x >= 1.f ? kMax : 1.f + (kMax - 1.f) * x * x;
    }
    const float d = float(detents) * gain / 128.f;
    return fine ? d * 0.1f : d;
}

// One Q-Link's turn speed, estimated from a decaying count of its recent detents (time constant
// kTauS) instead of the gap to the previous tick. The gap is unreliable: the surface thread stamps
// every message of one USB read with the same time, so two ticks of a slow turn can arrive 0 ms
// apart and two of a fast one 1 ms apart, and a per-gap speed then flips the gain between 1x and
// 8x from tick to tick -- the knob feels rough. The count only rises with detents that really
// arrived, so bunching changes nothing, and the gain follows the hand over a few ticks.
// A turn the other way starts from rest, so a fine correction after a sweep is never accelerated.
struct KnobAccel {
    static constexpr float kTauS = 0.08f;
    float count = 0.f;    // decayed detents, before this tick
    uint64_t t_ns = 0;    // time of the previous tick, 0 before the first
    int dir = 0;

    float delta(int detents, uint64_t now_ns, bool fine) {
        const float dt = t_ns != 0 && now_ns >= t_ns ? float(double(now_ns - t_ns) * 1e-9) : 1.f;
        t_ns = now_ns;
        const int d = detents > 0 ? 1 : detents < 0 ? -1 : 0;
        if (dt >= 1.f || d != dir) count = 0.f;
        else count *= std::exp(-dt / kTauS);
        dir = d;
        const float v = count / kTauS;   // detents per second, about; under the true rate when slow
        count += float(detents < 0 ? -detents : detents);
        return accel_from_speed(detents, v, fine);
    }
};

}  // namespace kern::step
