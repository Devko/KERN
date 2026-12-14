/* The master bus's per-sample loops (masterloops.h). Built by cl6x when it is installed, else
 * GCC -- build_app.py routes *.ti.c to TI's compiler (docs/archive/BUDGET_MILESTONES.md, M2).
 *
 * The arithmetic is buses.cpp's, unchanged: same expressions, same order, same inline enaga
 * math, so the limiter still cannot be driven past full scale and a quiet master is still
 * bit-exact. */
#include "masterloops.h"

#include <enaga/dsp/math.h>

float kmach_master_peak(const float *restrict left, const float *restrict right, int n) {
    float peak = 0.0f;
    int i;
    for (i = 0; i < n; i++) {
        const float l = left[i] < 0.0f ? -left[i] : left[i];
        const float r = right[i] < 0.0f ? -right[i] : right[i];
        const float m = l > r ? l : r;
        peak = m > peak ? m : peak;
    }
    return peak;
}

void kmach_master_ramp(float *restrict left, float *restrict right, int n, float gain,
                        float step) {
    int i;
    for (i = 0; i < n; i++) {
        gain += step;
        left[i] *= gain;
        right[i] *= gain;
    }
}

void kmach_master_limit(float *restrict left, float *restrict right, int n, float threshold,
                         float headroom, float inv_headroom) {
    int i;
    for (i = 0; i < n; i++) {
        const float l = left[i];
        const float la = l < 0.0f ? -l : l;
        const float lb = la < threshold ? la : threshold;
        const float lm = lb + headroom * enaga_soft_clip((la - lb) * inv_headroom);
        left[i] = l < 0.0f ? -lm : lm;

        const float r = right[i];
        const float ra = r < 0.0f ? -r : r;
        const float rb = ra < threshold ? ra : threshold;
        const float rm = rb + headroom * enaga_soft_clip((ra - rb) * inv_headroom);
        right[i] = r < 0.0f ? -rm : rm;
    }
}

void kmach_interleave(float *restrict out, const float *restrict left,
                       const float *restrict right, int n, int frames) {
    int i;
    for (i = 0; i < n; i++) {
        out[2 * i] = left[i];
        out[2 * i + 1] = right[i];
    }
    for (i = n; i < frames; i++) {   /* only if something ever hands us more than a block */
        out[2 * i] = 0.0f;
        out[2 * i + 1] = 0.0f;
    }
}

/* One trapezoidal SVF step, enaga_svf_step's arithmetic with the state in two locals the
 * compiler can keep in registers. `low` and `band` out; the high-pass is x - k band - low. */
#define KMACH_SVF(x, a1, a2, a3, s1, s2, low, band)          \
    do {                                                       \
        const float v3_ = (x) - (s2);                          \
        const float v1_ = (a1) * (s1) + (a2) * v3_;            \
        const float v2_ = (s2) + (a2) * (s1) + (a3) * v3_;     \
        (s1) = 2.0f * v1_ - (s1);                              \
        (s2) = 2.0f * v2_ - (s2);                              \
        (low) = v2_;                                           \
        (band) = v1_;                                          \
    } while (0)

/* One channel's sample through both crossovers. `s` is its 14 state floats, by name so they
 * live in registers across the loop. */
#define KMACH_KILL_EQ_CHANNEL(x, s, out)                                                      \
    do {                                                                                       \
        float lo_, bd_, low_a_, high_a_, low_, rest_, mid_a_, high_b_, mid_, high_, ap_;       \
        /* the lower crossover: one Butterworth stage, then a second on each side (LR4) */    \
        KMACH_SVF(x, la1, la2, la3, s[0], s[1], lo_, bd_);                                    \
        low_a_ = lo_;                                                                          \
        high_a_ = (x) - lk * bd_ - lo_;                                                        \
        KMACH_SVF(low_a_, la1, la2, la3, s[2], s[3], lo_, bd_);                               \
        low_ = lo_;                                                                            \
        KMACH_SVF(high_a_, la1, la2, la3, s[4], s[5], lo_, bd_);                              \
        rest_ = high_a_ - lk * bd_ - lo_;                                                      \
        /* the upper crossover, on what is above the lower one */                             \
        KMACH_SVF(rest_, ha1, ha2, ha3, s[6], s[7], lo_, bd_);                                \
        mid_a_ = lo_;                                                                          \
        high_b_ = rest_ - hk * bd_ - lo_;                                                      \
        KMACH_SVF(mid_a_, ha1, ha2, ha3, s[8], s[9], lo_, bd_);                               \
        mid_ = lo_;                                                                            \
        KMACH_SVF(high_b_, ha1, ha2, ha3, s[10], s[11], lo_, bd_);                            \
        high_ = high_b_ - hk * bd_ - lo_;                                                      \
        /* LOW through the upper crossover's all-pass, x - 2 k band, to stay in phase */      \
        KMACH_SVF(low_, ha1, ha2, ha3, s[12], s[13], lo_, bd_);                               \
        ap_ = low_ - 2.0f * hk * bd_;                                                          \
        (out) = (x) + wet * (gl * ap_ + gm * mid_ + gh * high_ - (x));                         \
    } while (0)

void kmach_kill_eq(float *restrict left, float *restrict right, int n, float *restrict state_l,
                    float *restrict state_r, const float *restrict low_split,
                    const float *restrict high_split, const float *restrict gains,
                    const float *restrict gain_steps, float wet, float wet_step) {
    const float la1 = low_split[0], la2 = low_split[1], la3 = low_split[2], lk = low_split[3];
    const float ha1 = high_split[0], ha2 = high_split[1], ha3 = high_split[2], hk = high_split[3];
    const float sl = gain_steps[0], sm = gain_steps[1], sh = gain_steps[2];
    float gl = gains[0], gm = gains[1], gh = gains[2];
    float l[KMACH_KILL_EQ_STATES], r[KMACH_KILL_EQ_STATES];
    int i;
    for (i = 0; i < KMACH_KILL_EQ_STATES; i++) {
        l[i] = state_l[i];
        r[i] = state_r[i];
    }
    for (i = 0; i < n; i++) {
        const float xl = left[i];
        const float xr = right[i];
        float yl, yr;
        gl += sl;
        gm += sm;
        gh += sh;
        wet += wet_step;
        KMACH_KILL_EQ_CHANNEL(xl, l, yl);
        KMACH_KILL_EQ_CHANNEL(xr, r, yr);
        left[i] = yl;
        right[i] = yr;
    }
    for (i = 0; i < KMACH_KILL_EQ_STATES; i++) {
        state_l[i] = l[i];
        state_r[i] = r[i];
    }
}

void kmach_duck_mix(float *restrict dst, const float *restrict src, const float *restrict duck,
                     float depth, int n) {
    int i;
    for (i = 0; i < n; i++) dst[i] += src[i] * (1.0f - depth * duck[i]);
}

/* CLP's antiderivative (masterloops.h): the curve is enaga_soft_clip's, f(u) = u - (4/27) u^3 up
 * to |u| = 1.5, where it reaches 1 with zero slope. F(u) = u^2 / 2 - u^4 / 27 there (F(1.5) =
 * 0.9375) and |u| - 0.5625 beyond, so the two join smoothly. `a` is |u|. */
#define KMACH_CLIP_AD(u, a, y)                                    \
    do {                                                           \
        const float u2_ = (u) * (u);                               \
        const float in_ = 0.5f * u2_ - 0.037037037f * u2_ * u2_;   \
        (y) = (a) < 1.5f ? in_ : (a) - 0.5625f;                    \
    } while (0)

void kmach_master_warmth(float *restrict left, float *restrict right, int n, float drive,
                          float bias, float out, float r, float *restrict state) {
    const float f_bias = enaga_soft_clip(bias);
    float il = state[1], ol = state[2];
    float ir = state[4], orr = state[5];
    int i;
    for (i = 0; i < n; i++) {
        const float a = left[i], b = right[i];
        const float vl = out * (enaga_soft_clip(drive * a + bias) - f_bias);
        const float vr = out * (enaga_soft_clip(drive * b + bias) - f_bias);
        ol = vl - il + r * ol;
        orr = vr - ir + r * orr;
        il = vl;
        ir = vr;
        left[i] = ol;
        right[i] = orr;
    }
    state[1] = il; state[2] = ol;
    state[4] = ir; state[5] = orr;
}

void kmach_master_warmth_ramp(float *restrict left, float *restrict right, int n, float drive,
                               float d_drive, float bias, float d_bias, float out, float d_out,
                               float r, float *restrict state) {
    float il = state[1], ol = state[2];
    float ir = state[4], orr = state[5];
    int i;
    for (i = 0; i < n; i++) {
        drive += d_drive;
        bias += d_bias;
        out += d_out;
        const float f_bias = enaga_soft_clip(bias);
        const float a = left[i], b = right[i];
        const float vl = out * (enaga_soft_clip(drive * a + bias) - f_bias);
        const float vr = out * (enaga_soft_clip(drive * b + bias) - f_bias);
        ol = vl - il + r * ol;
        orr = vr - ir + r * orr;
        il = vl;
        ir = vr;
        left[i] = ol;
        right[i] = orr;
    }
    state[1] = il; state[2] = ol;
    state[4] = ir; state[5] = orr;
}

/* One channel of the clip, in two passes so both vectorise (NEON): the antiderivative at every
 * input (u[0] is the previous block's last), then each output from its two ends. The loop-carried
 * values of the one-pass form (pl, fpl) were functions of the previous input only, so the
 * arithmetic, its order and its results are the same. */
static void master_clip_channel(float *restrict x, int n, float drive, float inv_drive,
                                float *restrict prev) {
    float u[65], f[65];
    int i;
    u[0] = drive * *prev;
    for (i = 0; i < n; i++) u[i + 1] = drive * x[i];
    for (i = 0; i <= n; i++) {
        const float a = u[i] < 0.0f ? -u[i] : u[i];
        KMACH_CLIP_AD(u[i], a, f[i]);
    }
    *prev = x[n - 1];
    for (i = 0; i < n; i++) {
        const float u1 = u[i + 1], u0 = u[i];
        const float d = u1 - u0;
        const float ad = d < 0.0f ? -d : d;
        const int big = ad > 1.0e-4f;
        const float sd = big ? d : 1.0f;
        float h = 0.5f * (u1 + u0);
        h = h < -1.5f ? -1.5f : h;
        h = h > 1.5f ? 1.5f : h;
        const float m = h - h * h * h * (4.0f / 27.0f);
        const uint32_t bits = 0x7EF311C3u - enaga_float_bits(sd);
        float r = enaga_bits_float(bits);
        r = r * (2.0f - sd * r);
        r = r * (2.0f - sd * r);
        r = r * (2.0f - sd * r);
        x[i] = inv_drive * (big ? (f[i + 1] - f[i]) * r : m);
    }
}

void kmach_master_clip(float *restrict left, float *restrict right, int n, float drive,
                        float inv_drive, float *restrict prev) {
    while (n > 0) {
        const int m = n < 64 ? n : 64;
        master_clip_channel(left, m, drive, inv_drive, &prev[0]);
        master_clip_channel(right, m, drive, inv_drive, &prev[1]);
        left += m;
        right += m;
        n -= m;
    }
}

void kmach_master_mono_low(float *restrict left, float *restrict right, int n,
                            const float *restrict c, float *restrict state) {
    const float a1 = c[0], a2 = c[1], a3 = c[2], k = c[3];
    float s1 = state[0], s2 = state[1], s3 = state[2], s4 = state[3];
    int i;
    for (i = 0; i < n; i++) {
        const float mid = 0.5f * (left[i] + right[i]);
        const float side = 0.5f * (left[i] - right[i]);
        float lo, bd, hp1, hp2;
        KMACH_SVF(side, a1, a2, a3, s1, s2, lo, bd);
        hp1 = side - k * bd - lo;
        KMACH_SVF(hp1, a1, a2, a3, s3, s4, lo, bd);
        hp2 = hp1 - k * bd - lo;
        left[i] = mid + hp2;
        right[i] = mid - hp2;
    }
    state[0] = s1;
    state[1] = s2;
    state[2] = s3;
    state[3] = s4;
}

void kmach_return_drive(const float *restrict left, const float *restrict right,
                         float *restrict mono, int n, float drive, float makeup) {
    const float g = 0.5f * drive;
    int i;
    for (i = 0; i < n; i++) mono[i] = makeup * enaga_soft_clip(g * (left[i] + right[i]));
}

float kmach_low_band(const float *restrict left, const float *restrict right, float *restrict low,
                      int n, const float *restrict c, float *restrict state) {
    const float a1 = c[0], a2 = c[1], a3 = c[2];
    float s1 = state[0], s2 = state[1];
    float energy = 0.0f;
    int i;
    for (i = 0; i < n; i++) {
        const float mid = 0.5f * (left[i] + right[i]);
        float lo, bd;
        KMACH_SVF(mid, a1, a2, a3, s1, s2, lo, bd);
        (void)bd;
        low[i] = lo;
        energy += lo * lo;
    }
    state[0] = s1;
    state[1] = s2;
    return energy;
}

void kmach_low_lift(float *restrict left, float *restrict right, const float *restrict low, int n,
                     float gain, float step) {
    int i;
    for (i = 0; i < n; i++) {
        gain += step;
        left[i] += (gain - 1.0f) * low[i];
        right[i] += (gain - 1.0f) * low[i];
    }
}
