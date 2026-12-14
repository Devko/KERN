// KERN UI kit: animation primitives. Springs and tweens are advanced once per frame by the owner,
// are interruptible and retargetable mid-flight (a new target keeps position and velocity, so a
// reversed gesture never jumps). Header-only so host tests need no GL.
#pragma once
#include <algorithm>
#include <cmath>

namespace kern::ui {

// Easing curves, t in 0..1.
namespace ease {
inline float linear(float t) { return t; }
inline float out_cubic(float t) { const float u = 1.f - t; return 1.f - u * u * u; }
inline float in_out_cubic(float t) {
    return t < .5f ? 4.f * t * t * t : 1.f - std::pow(-2.f * t + 2.f, 3.f) * .5f;
}
inline float out_expo(float t) { return t >= 1.f ? 1.f : 1.f - std::exp2(-10.f * t); }
inline float out_back(float t) {   // small overshoot, for things that "land"
    const float c1 = 1.70158f, c3 = c1 + 1.f, u = t - 1.f;
    return 1.f + c3 * u * u * u + c1 * u * u;
}
}  // namespace ease

// A spring's character (the theme's motion.spring.* tokens).
struct SpringSpec {
    float omega = 36.f, zeta = 1.f;
};

// Damped harmonic oscillator towards `target`. `omega` is the natural angular frequency (rad/s):
// a critically damped spring (zeta = 1) is within 1% of a step after about 6.6 / omega seconds.
// zeta < 1 overshoots a little, for things that land.
struct Spring {
    float x = 0, v = 0, target = 0;
    float omega = 36.f;   // ~180 ms to settle
    float zeta = 1.f;

    Spring() = default;
    explicit Spring(float value, float omega_ = 36.f, float zeta_ = 1.f)
        : x(value), target(value), omega(omega_), zeta(zeta_) {}
    Spring(float value, SpringSpec s) : Spring(value, s.omega, s.zeta) {}

    void set(float t) { target = t; }
    void snap(float t) { x = target = t; v = 0; }
    void kick(float dv) { v += dv; }
    float value() const { return x; }
    operator float() const { return x; }

    bool settled() const {
        const float span = std::max(1e-3f, std::fabs(target) * 1e-3f);
        return std::fabs(x - target) < span && std::fabs(v) < span * omega;
    }

    // Returns true while moving. Semi-implicit Euler in sub-steps of at most 2 ms: stable for the
    // stiffest springs used here, and frame-rate independent.
    bool step(float dt) {
        if (settled()) { x = target; v = 0; return false; }
        dt = std::clamp(dt, 0.f, 0.1f);   // a stalled frame (or time going back) must not explode it
        // Sub-steps short enough for this omega too (h * omega <= 0.5): a stiff theme spring
        // (omega 600+) went to NaN with fixed 2 ms steps and hid its page for good.
        const float hmax = std::min(0.002f, omega > 0.f ? 0.5f / omega : 0.002f);
        const int n = std::clamp(int(std::ceil(dt / hmax)), 1, 4096);
        const float h = dt / float(n);
        const float k = omega * omega, c = 2.f * zeta * omega;
        for (int i = 0; i < n; ++i) {
            v += (-k * (x - target) - c * v) * h;
            x += v * h;
        }
        if (!std::isfinite(x) || !std::isfinite(v)) { x = target; v = 0; return false; }
        return true;
    }
};

// Time-based tween from the current value to a target. Retargeting starts a new segment from
// wherever the value is now.
struct Tween {
    float from = 0, to = 0, t0 = 0, dur = 0.18f;
    float (*curve)(float) = ease::out_cubic;

    void snap(float v) { from = to = v; dur = 0; }
    void retarget(float v, float now, float duration) {
        if (v == to) return;
        from = value(now); to = v; t0 = now; dur = duration;
    }
    float progress(float now) const { return dur <= 0 ? 1.f : std::clamp((now - t0) / dur, 0.f, 1.f); }
    float value(float now) const { return from + (to - from) * curve(progress(now)); }
    bool active(float now) const { return progress(now) < 1.f; }
};

// Peak meter ballistics: instant attack, exponential release; plus a peak-hold mark.
struct Meter {
    float level = 0, hold = 0, hold_age = 0;
    float release = 4.f;   // 1/s of exponential release (about -35 dB/s)
    bool step(float in, float dt) {
        level = std::max(in, level * std::exp(-release * dt));
        hold_age += dt;
        if (level >= hold) { hold = level; hold_age = 0; }
        else if (hold_age > 0.8f) hold = std::max(level, hold - dt * 0.6f);
        if (level < 1e-4f) level = 0;
        return level > 0 || hold > 1e-4f;
    }
};

// One-shot decay for flashes: 1 at the event, e^-age/tau afterwards.
inline float decay(float age_s, float tau) {
    return age_s < 0 ? 0.f : std::exp(-age_s / tau);
}

inline float lerp(float a, float b, float t) { return a + (b - a) * t; }
inline float clamp01(float v) { return std::clamp(v, 0.f, 1.f); }
inline float smoothstep(float a, float b, float v) {
    const float t = clamp01((v - a) / (b - a));
    return t * t * (3.f - 2.f * t);
}

}  // namespace kern::ui
