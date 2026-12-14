/* The insert chain's hand-written per-sample loops (chainloops.h). Built by cl6x when it is
 * installed, else GCC -- build_app.py routes *.ti.c to TI's compiler (docs/archive/BUDGET_MILESTONES.md, M2).
 *
 * The arithmetic is chain.cpp's, unchanged: same expressions, same order, same inline enaga
 * math, so a bypassed stage stays bit-identical and lo-fi quantises to the same levels. */
#include "chainloops.h"

#include <enaga/dsp/math.h>

/* The asymmetric clip, h(x) = soft_clip(g(x) x) with g = positive above 0 and negative below,
 * first-order antiderivative anti-aliased (KERN, 2026-12-12; QUALITY.md "Drive"). With F the
 * soft clip's antiderivative (valoops.ti.c VA_AD_F), h's is H(x) = F(g x) / g, continuous at 0, and
 * the output is (H(x) - H(x')) / (x - x'), the mean of h over the segment from the last input.
 * When both ends sit on the same side and inside the cubic that quotient is a polynomial (no
 * division); a segment too short for the quotient takes h at its middle. */
static inline float chain_drive_f(float u) {
    const float a = u < 0.0f ? -u : u;
    const float u2 = u * u;
    return a < 1.5f ? 0.5f * u2 - 0.037037037f * u2 * u2 : a - 0.5625f;
}

static inline float chain_drive_ad(float x, float xp, float positive, float negative,
                                   float inv_positive, float inv_negative) {
    const float gx = x < 0.0f ? negative : positive, gp = xp < 0.0f ? negative : positive;
    const float u = gx * x, v = gp * xp;
    const float au = u < 0.0f ? -u : u, av = v < 0.0f ? -v : v;
    const float d = x - xp;
    const float ad = d < 0.0f ? -d : d;
    if (gx == gp && au < 1.5f && av < 1.5f) {
        const float s = u + v;
        return 0.5f * s - 0.037037037f * s * (u * u + v * v);
    }
    if (ad < 1.0e-5f) {
        const float m = 0.5f * (x + xp);
        return enaga_soft_clip(m * (m < 0.0f ? negative : positive));
    }
    const float hu = chain_drive_f(u) * (x < 0.0f ? inv_negative : inv_positive);
    const float hv = chain_drive_f(v) * (xp < 0.0f ? inv_negative : inv_positive);
    return (hu - hv) * enaga_reciprocal(d);
}

void kmach_chain_drive(float *restrict mono, int n, float positive, float negative, float pole,
                        float *state, float out_gain, float lp) {
    float x1 = state[0], y1 = state[1], xp = state[2], z = state[3];
    const float inv_positive = enaga_reciprocal(positive), inv_negative = enaga_reciprocal(negative);
    int i;
    for (i = 0; i < n; i++) {
        const float x = mono[i];
        const float c = chain_drive_ad(x, xp, positive, negative, inv_positive, inv_negative);
        xp = x;
        /* The DC blocker: y = c - c' + pole y', a zero at DC and a pole just inside it. Taking
         * the offset out lets a fully clipped wave tilt a little past +-1, so the stage's bound
         * is kept by a clamp on the way out; the state keeps the unclamped value. */
        y1 = c - x1 + pole * y1;
        x1 = c;
        /* Then the level back down and a one-pole low-pass that closes as the drive opens: the
         * clip's top octave, where it turns from warm to fizzy, is rounded off. */
        z += lp * (out_gain * y1 - z);
        mono[i] = enaga_clamp(z, -1.0f, 1.0f);
    }
    state[0] = x1;
    state[1] = y1;
    state[2] = xp;
    state[3] = z;
}

void kmach_chain_drive_ramp(float *restrict mono, int n, float positive, float d_positive,
                             float negative, float d_negative, float pole, float *state,
                             float out_gain, float d_out_gain, float lp, float d_lp) {
    float x1 = state[0], y1 = state[1], xp = state[2], z = state[3];
    int i;
    for (i = 0; i < n; i++) {
        positive += d_positive;
        negative += d_negative;
        out_gain += d_out_gain;
        lp += d_lp;
        const float x = mono[i];
        const float c = chain_drive_ad(x, xp, positive, negative, enaga_reciprocal(positive),
                                       enaga_reciprocal(negative));
        xp = x;
        y1 = c - x1 + pole * y1;
        x1 = c;
        z += lp * (out_gain * y1 - z);
        mono[i] = enaga_clamp(z, -1.0f, 1.0f);
    }
    state[0] = x1;
    state[1] = y1;
    state[2] = xp;
    state[3] = z;
}

void kmach_chain_lofi(float *restrict mono, int n, uint32_t increment, float levels, float step,
                       float ceiling, uint32_t *phase, float *hold) {
    uint32_t p = *phase;
    float held = *hold;
    int i;
    for (i = 0; i < n; i++) {
        const uint32_t previous = p;
        p += increment;
        /* The wrap is the clock edge: that is the whole sample-and-hold. The held sample is
         * bounded first, because the bit crush rounds through an int. */
        held = (p < previous) ? enaga_clamp(mono[i], -ceiling, ceiling) : held;
        mono[i] = (float)enaga_floor_int(held * levels + 0.5f) * step;
    }
    *phase = p;
    *hold = held;
}

void kmach_chain_duck(float *restrict mono, const float *restrict duck, int n, float depth) {
    int i;
    for (i = 0; i < n; i++) mono[i] *= 1.0f - depth * duck[i];
}

float kmach_choke_fade(float *restrict mono, int n, float gain, float step) {
    int i;
    for (i = 0; i < n; i++) {
        gain = gain - step;
        gain = gain > 0.0f ? gain : 0.0f;
        mono[i] *= gain;
    }
    return gain;
}

void kmach_ramp_pair_add(const float *restrict left, const float *restrict right,
                          float *restrict out_l, float *restrict out_r, int n, float *gain_l,
                          float *gain_r, float step_l, float step_r) {
    float l = *gain_l, r = *gain_r;
    int i;
    for (i = 0; i < n; i++) {
        l += step_l;
        r += step_r;
        out_l[i] += left[i] * l;
        out_r[i] += right[i] * r;
    }
    *gain_l = l;
    *gain_r = r;
}

void kmach_pair_mid(float *restrict left, const float *restrict right, int n) {
    int i;
    for (i = 0; i < n; i++) left[i] = 0.5f * (left[i] + right[i]);
}

void kmach_ramp_width_add(const float *restrict mono, const float *restrict side,
                           float *restrict out_l, float *restrict out_r, int n, float *gain_l,
                           float *gain_r, float *width, float step_l, float step_r, float step_w) {
    float l = *gain_l, r = *gain_r, w = *width;
    int i;
    for (i = 0; i < n; i++) {
        l += step_l;
        r += step_r;
        w += step_w;
        const float x = mono[i];
        const float s = w * side[i];
        out_l[i] += (x + s) * l;
        out_r[i] += (x - s) * r;
    }
    *gain_l = l;
    *gain_r = r;
    *width = w;
}

void kmach_slap_glide(float *restrict delay, int n, float *current, float target, float rate) {
    float d = *current;
    int i;
    for (i = 0; i < n; i++) {
        d += (target - d) * rate;
        delay[i] = d;
    }
    *current = d;
}

void kmach_slap_mix(float *restrict mono, float *restrict taps, int n, float feedback,
                     float *gain, float step) {
    float g = *gain;
    int i;
    for (i = 0; i < n; i++) {
        g += step;
        const float x = mono[i];
        const float echo = taps[i];
        mono[i] = x + g * echo;
        taps[i] = x + feedback * echo;
    }
    *gain = g;
}
