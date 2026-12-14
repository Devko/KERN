/* The drum machines' per-sample loops (drumloops.h). Built by cl6x when it is installed, else
 * GCC -- build_app.py routes *.ti.c to TI's compiler, whose software pipelining is what makes
 * these loops worth moving out of C++ at all (docs/archive/BUDGET_MILESTONES.md, M2).
 *
 * Every loop here is a loop that used to sit in kick.cpp, snare.cpp or hat.cpp, moved with its
 * arithmetic untouched: the same expressions in the same order, through the same inline enaga
 * math, so the sound is bit-identical from either compiler. This is a compilation-unit change,
 * not a rewrite -- if a shaper is ever made cheaper (the polynomial fit for 1/(1+|t|) that
 * kick.cpp and snare.cpp both suggest, say), that is a separate change with its own listening
 * test.
 *
 * Nothing branches (`?:` throughout, as cl6x will not software-pipeline a loop that does),
 * nothing divides (enaga_reciprocal is 1/x without a division), nothing allocates and the state
 * each loop carries between blocks arrives by pointer. */
#include "drumloops.h"

#include <enaga/dsp/math.h>

/* ---- KICK ---- */

/* Plaits' distorted sine: lerp(clean sine, rational soft sine, dirtiness). The fold is the
 * expensive half -- a reciprocal per sample -- and the clean sine is a second polynomial, which
 * is why kick.cpp calls the shaper its largest stage. The 0.75 turn puts the clean sine in phase
 * with the fold. kick.cpp documents the model. */
static inline float distorted_sine(float phase, float dirtiness) {
    const float triangle = (phase < 0.5f ? phase : 1.0f - phase) * 4.0f - 1.0f;
    const float magnitude = triangle < 0.0f ? -triangle : triangle;
    const float fold = 2.0f * triangle * enaga_reciprocal(1.0f + magnitude);
    const float clean = enaga_sin_turns(phase + 0.75f);
    return clean + (fold - clean) * dirtiness;
}

void kmach_kick_body(float *restrict out, int hold, int n, float f0_norm, float fm_amount,
                      float fm_decay, float dirtiness, float *phase, float *fm_env) {
    float p = *phase;
    float e = *fm_env;
    int i;
    /* While the phase is pinned the shaper reads 0, so those samples are silence the caller has
     * already cleared -- but the FM envelope still runs through them. */
    for (i = 0; i < hold; i++) e *= fm_decay;
    for (i = hold; i < n; i++) {
        float dp = f0_norm * (1.0f + 3.5f * fm_amount * e);
        dp = dp > 0.5f ? 0.5f : dp;
        p += dp;
        p -= p >= 1.0f ? 1.0f : 0.0f;
        out[i] = distorted_sine(p, dirtiness);
        e *= fm_decay;
    }
    *phase = p;
    *fm_env = e;
}

void kmach_kick_body_knock(float *restrict out, int hold, int n, float f0_norm, float fm_amount,
                            float fm_decay, float knock_amount, float knock_decay,
                            float dirtiness, float *phase, float *fm_env, float *knock_env) {
    float p = *phase;
    float e = *fm_env;
    float k = *knock_env;
    int i;
    for (i = 0; i < hold; i++) {
        e *= fm_decay;
        k *= knock_decay;
    }
    for (i = hold; i < n; i++) {
        float dp = f0_norm * (1.0f + 3.5f * fm_amount * e + knock_amount * k);
        dp = dp > 0.5f ? 0.5f : dp;
        p += dp;
        p -= p >= 1.0f ? 1.0f : 0.0f;
        out[i] = distorted_sine(p, dirtiness);
        e *= fm_decay;
        k *= knock_decay;
    }
    *phase = p;
    *fm_env = e;
    *knock_env = k;
}

/* DRT (KERN, 2026-12-12): the body through enaga_soft_clip at `drive`, scaled back by `norm` so a
 * full-scale sine peaks where it did. Before the VCA, so the dirt stays as the hit decays. */
void kmach_kick_drive(float *restrict body, int n, float drive, float norm) {
    int i;
    for (i = 0; i < n; i++) body[i] = norm * enaga_soft_clip(drive * body[i]);
}

void kmach_kick_tick(float *restrict out, const float *restrict src, int n, float gain,
                      float decay, float *env) {
    float e = *env;
    int i;
    for (i = 0; i < n; i++) {
        out[i] += src[i] * gain * e;
        e *= decay;
    }
    *env = e;
}

void kmach_kick_rumble(float *restrict out, const float *restrict noise, int n, float lp_coef,
                        float *lp1, float *lp2, float *slow, float *fast, float slow_decay,
                        float fast_decay, float *phase, float inc, float gain) {
    float a = *lp1, b = *lp2, s = *slow, f = *fast, p = *phase;
    int i;
    for (i = 0; i < n; i++) {
        a += lp_coef * (noise[i] - a);
        b += lp_coef * (a - b);
        out[i] += (s - f) * (3.0f * b + 0.5f * enaga_sin_turns(p)) * gain;
        p += inc;
        p -= p >= 1.0f ? 1.0f : 0.0f;
        s *= slow_decay;
        f *= fast_decay;
    }
    *lp1 = a;
    *lp2 = b;
    *slow = s;
    *fast = f;
    *phase = p;
}

void kmach_kick_hold_env(float *restrict out, int n, float *level, int *hold, float decay) {
    float l = *level;
    int h = *hold;
    int i;
    for (i = 0; i < n; i++) {
        out[i] = l;
        l *= h > 0 ? 1.0f : decay;
        h -= h > 0 ? 1 : 0;
    }
    *level = l;
    *hold = h;
}

void kmach_kick_click(float *restrict out, int n, int gate, float *slew, float *high_pass) {
    float s = *slew;
    float hp = *high_pass;
    int i;
    for (i = 0; i < n; i++) {
        const float level = i < gate ? 1.0f : 0.0f;    /* the 1 ms gate */
        s += (level > s ? 0.5f : 0.1f) * (level - s);  /* slewed 0.5 rising, 0.1 falling */
        hp += 0.04f * (s - hp);
        out[i] = s - hp;                               /* the gate less its one-pole low-pass */
    }
    *slew = s;
    *high_pass = hp;
}

/* ---- SNARE ---- */

/* The rational soft sine both of the snare's oscillators run through: a triangle folded by
 * 2x/(1+|x|). One reciprocal per oscillator per sample, and there are two oscillators, which is
 * what snare.cpp's cost comment calls its largest stage. */
static inline float soft_sine(float phase) {
    const float triangle = (phase < 0.5f ? phase : 1.0f - phase) * 4.0f - 1.0f;
    const float magnitude = triangle < 0.0f ? -triangle : triangle;
    return 2.0f * triangle * enaga_reciprocal(1.0f + magnitude);
}

void kmach_snare_pair(float *restrict out, int n, float dp_a, float dp_b, float *phase_a,
                       float *phase_b) {
    float pa = *phase_a;
    float pb = *phase_b;
    int i;
    for (i = 0; i < n; i++) {
        pa += dp_a;
        pa -= pa >= 1.0f ? 1.0f : 0.0f;
        pb += dp_b;
        pb -= pb >= 1.0f ? 1.0f : 0.0f;
        /* the reference's -0.1 offset and its 0.60 / 0.25 weights */
        out[i] = -0.1f + 0.60f * soft_sine(pa) + 0.25f * soft_sine(pb);
    }
    *phase_a = pa;
    *phase_b = pb;
}

/* ---- HAT ---- */

/* enaga_xorshift's step without its store, so the next value can be computed every sample and
 * committed only on a sample-and-hold clock edge. That is what keeps the noise stream identical
 * to hat.cpp's `if (wrapped) hold = rng_.bipolar();` while the loop stays branch-free. */
static inline uint32_t xorshift_step(uint32_t x) {
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return x;
}

void kmach_hat_squares(float *restrict out, int n, uint32_t *restrict phase,
                        const uint32_t *restrict step, uint32_t sample_hold_step,
                        uint32_t *hold_phase, float *hold, uint32_t *rng, float noisiness) {
    /* The six accumulators and their increments in locals: the whole oscillator bank is then
     * registers and integer adds, with no load in the loop at all. */
    uint32_t p0 = phase[0], p1 = phase[1], p2 = phase[2];
    uint32_t p3 = phase[3], p4 = phase[4], p5 = phase[5];
    const uint32_t s0 = step[0], s1 = step[1], s2 = step[2];
    const uint32_t s3 = step[3], s4 = step[4], s5 = step[5];
    uint32_t clock = *hold_phase;
    uint32_t state = *rng;
    float held = *hold;
    int i;
    for (i = 0; i < n; i++) {
        p0 += s0;
        p1 += s1;
        p2 += s2;
        p3 += s3;
        p4 += s4;
        p5 += s5;
        const uint32_t high = (p0 >> 31) + (p1 >> 31) + (p2 >> 31) + (p3 >> 31) + (p4 >> 31) +
                              (p5 >> 31);
        const float squares = 0.33f * (float)high - 1.0f;   /* 0.33, not 1/3: see hat.hpp */
        const uint32_t before = clock;
        clock += sample_hold_step;
        const uint32_t next = xorshift_step(state);
        const int edge = clock < before;                    /* the wrap is the noise clock */
        state = edge ? next : state;
        held = edge ? enaga_bipolar(next) : held;
        out[i] = squares + (held - squares) * noisiness;
    }
    phase[0] = p0;
    phase[1] = p1;
    phase[2] = p2;
    phase[3] = p3;
    phase[4] = p4;
    phase[5] = p5;
    *hold_phase = clock;
    *hold = held;
    *rng = state;
}

void kmach_hat_vca(float *restrict buf, const float *restrict env, int n, float trigger_level) {
    int i;
    for (i = 0; i < n; i++) {
        const float x = buf[i] * env[i] * trigger_level;
        buf[i] = enaga_soft_clip(x > 0.0f ? 4.0f * x : 0.1f * x);
    }
}

void kmach_hat_back(float *restrict buf, const float *restrict env, int n, enaga_svf *band,
                     const enaga_svf_coefficients *band_c, enaga_svf *high,
                     const enaga_svf_coefficients *high_c, float trigger_level) {
    const enaga_svf_coefficients kb = *band_c, kh = *high_c;
    enaga_svf tb = *band, th = *high;
    float low, mid, top;
    int i;
    for (i = 0; i < n; i++) {
        enaga_svf_step(&tb, &kb, buf[i], &low, &mid, &top);
        const float x = mid * env[i] * trigger_level;
        enaga_svf_step(&th, &kh, enaga_soft_clip(x > 0.0f ? 4.0f * x : 0.1f * x), &low, &mid, &top);
        buf[i] = top;
    }
    *band = tb;
    *high = th;
}

/* ---- shared ---- */

void kmach_rng_skip(uint32_t *state, int n) {
    uint32_t x = *state;
    int i;
    for (i = 0; i < n; i++) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
    }
    *state = x;
}


void kmach_mix_ramp(float *restrict out, const float *restrict in, int n, float gain,
                     float step) {
    int i;
    for (i = 0; i < n; i++) {
        out[i] += gain * in[i];
        gain += step;
    }
}

void kmach_kick_taps(float *restrict out, int n, float *phase, float inc, float *env, float decay,
                      float *level, float feedback, int *count, int period, float gain) {
    float p = *phase, e = *env, l = *level;
    int c = *count;
    int i;
    for (i = 0; i < n; i++) {
        const int fire = c <= 0;
        e = fire ? l : e;
        l = fire ? l * feedback : l;
        c = fire ? period : c;
        out[i] += e * enaga_sin_turns(p) * gain;
        p += inc;
        p -= p >= 1.0f ? 1.0f : 0.0f;
        e *= decay;
        c -= 1;
    }
    *phase = p;
    *env = e;
    *level = l;
    *count = c;
}
