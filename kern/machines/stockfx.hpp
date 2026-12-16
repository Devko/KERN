// KERN's own send A delay and send C chorus (2026-12-13, the owner's pick "upgrade stock in place").
// They replace enaga's StereoDelay and Chorus, which the DSP review rated the thin spots of the
// library (linear reads, a clean loop, one sine): the mixer's stock send A and C, and the DIGITAL
// and CHORUS slot types, run these. The interface and the state's layout are enaga's (state_ with
// its two lines, damp_l / damp_r, current / target), so the mixer's panic, heal and ring code reads
// them unchanged. KERN's own code on enaga's primitives (MIT, vendored).
//
//   StockDelay   four-point Hermite reads of the gliding time (no dulling or zipper as TIME moves);
//                in the loop, after TONE's low-pass, a 150 Hz low cut, so repeats thin out instead
//                of piling up bass, and a soft clip that leaves quiet repeats alone and rounds a
//                loud loop off (FDBK high and a throw no longer build to a hard edge).
//   StockChorus  two voices a side, swept at RATE and at 0.73 RATE, the sides a quarter and a half
//                turn apart, Hermite reads, at 7 ms and 11 ms: a wider, smoother wash than one tap
//                on one sine, at the same level (each voice at 1 / sqrt 2).
#pragma once

#include <new>
#include <cstdint>
#include <memory>

#include <enaga/dsp.h>

namespace kern::mach {

namespace stock {
// d samples behind write position w (d >= 2: the newer neighbour is written), four-point Hermite.
inline float hermite_tap(const enaga_delay_line &l, uint32_t w, float d) {
    const int whole = int(d);
    const float f = d - float(whole);
    const uint32_t at = w - uint32_t(whole);
    const float xm1 = l.buffer[(at + 1u) & l.mask], x0 = l.buffer[at & l.mask];
    const float x1 = l.buffer[(at - 1u) & l.mask], x2 = l.buffer[(at - 2u) & l.mask];
    const float c1 = 0.5f * (x1 - xm1);
    const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
    const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
    return ((c3 * f + c2) * f + c1) * f + x0;
}
// Linear below 0.5 in effect (x - x^3 / 6.75 bends 0.5 by under 2 %), 1 at 1.5 and beyond.
inline float soft_clip(float x) {
    if (x > 1.5f) return 1.0f;
    if (x < -1.5f) return -1.0f;
    return x - x * x * x * (1.0f / 6.75f);
}
inline void push(enaga_delay_line &l, float x) {
    l.buffer[l.write] = x;
    l.write = (l.write + 1u) & l.mask;
}
}  // namespace stock

class StockDelay {
public:
    struct State {
        enaga_delay_line left{}, right{};
        enaga_one_pole damp_l{}, damp_r{};   // TONE's low-pass in the loop
        float rate = 44100.0f, current = 0.0f, target = 0.0f, feedback = 0.0f, tone = 1.0f;
        int32_t ping_pong = 0;
        float cut = 0.0f;                    // the loop's low cut, a one-pole coefficient
        float cut_l = 0.0f, cut_r = 0.0f;    // its state (the low part taken out)
    };
    static constexpr float kLowCutHz = 150.0f;

    bool init(float max_seconds, float sample_rate) {
        const uint32_t size = enaga_delay_size(uint32_t(max_seconds * sample_rate) + 4);
        memory_.reset(new (std::nothrow) float[2u * size]());
        if (!memory_) return false;
        enaga_delay_init(&state_.left, memory_.get(), size);
        enaga_delay_init(&state_.right, memory_.get() + size, size);
        state_.rate = sample_rate;
        state_.current = state_.target = clampf(0.25f * sample_rate, 18.0f, float(size - 4));
        state_.cut = enaga_one_pole_coefficient(kLowCutHz, sample_rate);
        return true;
    }
    // seconds; feedback 0-0.95; tone 0 (dark) to 1 (bright); ping_pong crosses the feedback.
    void set(float seconds, float feedback, float tone, bool ping_pong) {
        state_.target = clampf(seconds * state_.rate, 18.0f, float(enaga_delay_capacity(&state_.left) - 3));
        state_.feedback = clampf(feedback, 0.0f, 0.95f);
        tone = clampf(tone, 0.0f, 1.0f);
        state_.tone = enaga_one_pole_coefficient(800.0f + 15200.0f * tone * tone, state_.rate);
        state_.ping_pong = ping_pong ? 1 : 0;
    }
    // Adds mix x the wet signal to out_l / out_r; in_* feed it. in and out may not alias.
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n, float mix) {
        State &s = state_;
        float current = s.current, yl = s.damp_l.y, yr = s.damp_r.y, cl = s.cut_l, cr = s.cut_r;
        const float target = s.target, tone = s.tone, fb = s.feedback, cut = s.cut;
        for (int i = 0; i < n; i++) {
            current += 0.0005f * (target - current);
            const float l = stock::hermite_tap(s.left, s.left.write, current);
            const float r = stock::hermite_tap(s.right, s.right.write, current);
            yl += tone * (l - yl);
            yr += tone * (r - yr);
            cl += cut * (yl - cl);
            cr += cut * (yr - cr);
            const float el = stock::soft_clip(fb * (yl - cl)), er = stock::soft_clip(fb * (yr - cr));
            if (s.ping_pong) {
                stock::push(s.left, 0.5f * (in_l[i] + in_r[i]) + er);
                stock::push(s.right, el);
            } else {
                stock::push(s.left, in_l[i] + el);
                stock::push(s.right, in_r[i] + er);
            }
            out_l[i] += mix * l;
            out_r[i] += mix * r;
        }
        s.current = current;
        s.damp_l.y = yl;
        s.damp_r.y = yr;
        s.cut_l = cl;
        s.cut_r = cr;
    }

    State state_{};

private:
    static float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
    std::unique_ptr<float[]> memory_;
};

class StockChorus {
public:
    struct State {
        enaga_delay_line left{}, right{};
        uint32_t phase_a = 0, phase_b = 0, step_a = 0, step_b = 0;   // the two sweeps, fractions of a turn
        float base_a = 0.0f, base_b = 0.0f, depth_a = 0.0f, depth_b = 0.0f, rate = 44100.0f;   // in samples
    };
    static constexpr float kBaseA = 0.007f, kBaseB = 0.011f, kDepthA = 0.004f, kDepthB = 0.003f;   // seconds
    static constexpr float kVoice = 0.70710678f;
    static constexpr float kRateB = 0.73f;   // voice B's sweep against RATE: the two never line up

    bool init(float sample_rate) {
        const uint32_t size = enaga_delay_size(uint32_t((kBaseB + kDepthB) * sample_rate) + 8);
        memory_.reset(new (std::nothrow) float[2u * size]());
        if (!memory_) return false;
        enaga_delay_init(&state_.left, memory_.get(), size);
        enaga_delay_init(&state_.right, memory_.get() + size, size);
        state_.rate = sample_rate;
        state_.base_a = kBaseA * sample_rate;
        state_.base_b = kBaseB * sample_rate;
        state_.phase_b = 0x40000000u;   // a quarter turn on, so the voices start apart
        return true;
    }
    // sweep_hz: RATE; depth 0-1 (voice A up to +-4 ms, B +-3 ms).
    void set(float sweep_hz, float depth) {
        const float r = sweep_hz < 0.0f ? 0.0f : (sweep_hz > 20.0f ? 20.0f : sweep_hz);
        const float d = depth < 0.0f ? 0.0f : (depth > 1.0f ? 1.0f : depth);
        state_.step_a = uint32_t(r / state_.rate * 4294967296.0f);
        state_.step_b = uint32_t(kRateB * r / state_.rate * 4294967296.0f);
        state_.depth_a = d * kDepthA * state_.rate;
        state_.depth_b = d * kDepthB * state_.rate;
    }
    // Adds mix x the chorused input to out_l / out_r. in and out may not alias.
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n, float mix) {
        State &s = state_;
        uint32_t pa = s.phase_a, pb = s.phase_b;
        const float g = mix * kVoice;
        for (int i = 0; i < n; i++) {
            const float ta = enaga_unipolar(pa), tb = enaga_unipolar(pb);
            const float la = s.base_a + s.depth_a * enaga_sin_turns(ta);
            const float ra = s.base_a + s.depth_a * enaga_sin_turns(ta + 0.25f);
            const float lb = s.base_b + s.depth_b * enaga_sin_turns(tb + 0.5f);
            const float rb = s.base_b + s.depth_b * enaga_sin_turns(tb);
            const float wl = stock::hermite_tap(s.left, s.left.write, la) + stock::hermite_tap(s.left, s.left.write, lb);
            const float wr = stock::hermite_tap(s.right, s.right.write, ra) + stock::hermite_tap(s.right, s.right.write, rb);
            stock::push(s.left, in_l[i]);
            stock::push(s.right, in_r[i]);
            out_l[i] += g * wl;
            out_r[i] += g * wr;
            pa += s.step_a;
            pb += s.step_b;
        }
        s.phase_a = pa;
        s.phase_b = pb;
    }

    State state_{};

private:
    std::unique_ptr<float[]> memory_;
};

}  // namespace kern::mach
