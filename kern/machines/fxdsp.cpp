// FX2's engines: TAPE, PLATE, SPACE, ENSEMBLE (fxdsp.hpp; docs/concept/25-effects.md §3).
#include <new>
#include "fxdsp.hpp"

#include "buses.hpp"
#include "filterloops.h"

namespace kern::mach {

namespace ed = enaga::dsp;
using namespace fxdsp;

namespace {

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

int blocks_for(float seconds, float rate) {
    return int(seconds * rate * (1.0f / float(KERN_BLOCK_FRAMES))) + 1;
}

float param(FxType t, const uint8_t *b, int i, float beat_s) {
    return fx_param_value(fx_desc(t).field[i], b[i], beat_s);
}

// e^(-2 pi fc / fs): a one-pole low-pass's pole for a corner.
float pole_for(float hz, float rate) { return ed::exp2(-9.0647f * hz / rate); }   // 2 pi log2(e)

// Odd soft clip, unity at 0, bounded by 1 (a rational tanh, |x| <= 3).
float soft(float x) {
    x = clampf(x, -3.0f, 3.0f);
    const float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

// Above 1 the loop's level bends towards 2 and stays under it (C1 at 1): no effect on a signal
// below full scale, a guard for FREEZE and shimmer.
float guard(float x) {
    if (x > 1.0f) return 2.0f - ed::reciprocal(x);
    if (x < -1.0f) return -2.0f - ed::reciprocal(x);
    return x;
}

constexpr int kChunk = 16;   // LFOs at control rate: a value every 16 frames, lines between

// --- TAPE: one tape loop, two heads, wow and flutter, the loop darkened and saturated --------------
// Q2-Q7: TIME FDBK TONE WOW SAT AGE. Past FDBK 1 the saturation holds the loop: it self-oscillates
// into a steady roar rather than a blow-up. A new TIME glides (the tape speeds up or slows), as a
// tape echo's does; quiet, it jumps.
class TapeFx final : public FxEngine {
public:
    bool init(float rate) override {
        rate_ = rate;
        longest_ = uint32_t((Mixer::kMaxDelaySeconds + 0.03f) * rate);
        if (!arena_.reserve(Line::floats_for(longest_))) return false;
        line_.attach(arena_, longest_);
        reset_state();
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool quiet) override {
        const FxType t = FxType::tape;
        const float seconds = clampf(param(t, b, 0, beat_s), 0.005f, Mixer::kMaxDelaySeconds);
        fb_ = clampf(param(t, b, 1, beat_s), 0.0f, 1.05f);
        const float age = clampf(param(t, b, 5, beat_s), 0.0f, 1.0f);
        const float tone_hz = param(t, b, 2, beat_s) * (1.0f - 0.55f * age);
        lp_ = pole_for(clampf(tone_hz, 300.0f, 16000.0f), rate_);
        hp_ = pole_for(30.0f + 270.0f * age * age, rate_);
        const float wow = clampf(param(t, b, 3, beat_s), 0.0f, 1.0f);
        wow_samples_ = (0.0025f * wow + 0.0008f * age) * rate_;
        flutter_samples_ = (0.00012f * wow + 0.00015f * age) * rate_;
        drive_ = 1.0f + 5.0f * clampf(param(t, b, 4, beat_s), 0.0f, 1.0f);
        inv_drive_ = ed::reciprocal(drive_);
        target_ = seconds * rate_;
        if (quiet) now_ = target_;
        const float fb = fb_ < 0.95f ? fb_ : 0.95f;
        tail_ = fb_ >= 0.98f ? blocks_for(Mixer::kMaxTailSeconds, rate_)
                             : blocks_for(clampf(seconds * (9.9658f / -ed::log2(fb > 0.01f ? fb : 0.01f) + 1.0f) +
                                                     0.1f,
                                                 0.1f, Mixer::kMaxTailSeconds),
                                          rate_);
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n,
                 float level) override {
        const float glide = 1.0f - pole_for(4.0f, rate_);   // about 40 ms to settle a TIME
        const float max_d = float(longest_) - 4.0f;
        for (int at = 0; at < n; at += kChunk) {
            const int m = n - at < kChunk ? n - at : kChunk;
            // The transport's speed: slow wow (two rates) and a fast flutter, one for both heads.
            wow_phase_ += 0.55f * float(m) / rate_;
            wow2_phase_ += 0.23f * float(m) / rate_;
            flutter_phase_ += 6.7f * float(m) / rate_;
            if (wow_phase_ >= 1.0f) wow_phase_ -= 1.0f;
            if (wow2_phase_ >= 1.0f) wow2_phase_ -= 1.0f;
            if (flutter_phase_ >= 1.0f) flutter_phase_ -= 1.0f;
            const float mod = wow_samples_ * (0.5f + 0.3f * ed::sin_turns(wow_phase_) +
                                              0.2f * ed::sin_turns(wow2_phase_)) +
                              flutter_samples_ * ed::sin_turns(flutter_phase_);
            const float mod_step = (mod - mod_now_) * (1.0f / float(m));
            for (int i = at; i < at + m; i++) {
                now_ += glide * (target_ - now_);
                mod_now_ += mod_step;
                const float d = clampf(now_ + mod_now_, 2.0f, max_d);
                const float d_r = clampf(d * 1.006f + spread_, 2.0f, max_d);
                const float y = line_.hermite(d);
                const float y_r = line_.hermite(d_r);
                // The loop: low cut, darkened, saturated (unity below the knee: SAT moves the knee).
                hp_state_ += (1.0f - hp_) * (y - hp_state_);
                float x = y - hp_state_;
                lp_state_ += (1.0f - lp_) * (x - lp_state_);
                x = soft(drive_ * lp_state_) * inv_drive_;
                const float in = 0.5f * (in_l[i] + in_r[i]);
                line_.push(in + fb_ * x);
                out_lp_l_ += (1.0f - lp_) * (y - out_lp_l_);
                out_lp_r_ += (1.0f - lp_) * (y_r - out_lp_r_);
                out_l[i] += level * out_lp_l_;
                out_r[i] += level * out_lp_r_;
            }
        }
    }
    int tail_blocks() const override { return tail_; }
    int rings(RingSpan *out) const override { return arena_.rings(out); }
    void reset_state() override {
        hp_state_ = lp_state_ = out_lp_l_ = out_lp_r_ = 0.0f;
        mod_now_ = 0.0f;
        now_ = target_;
    }
    bool finite() const override { return arena_.finite(); }
    void clear() override {
        arena_.zero();
        reset_state();
    }

private:
    Arena arena_;
    Line line_;
    uint32_t longest_ = 0;
    float rate_ = 44100.0f;
    float target_ = 16000.0f, now_ = 16000.0f;
    float fb_ = 0.5f, lp_ = 0.5f, hp_ = 0.99f, drive_ = 1.0f, inv_drive_ = 1.0f;
    float wow_samples_ = 0.0f, flutter_samples_ = 0.0f, mod_now_ = 0.0f;
    float spread_ = 18.0f;   // the right head, a little later: width without a ping-pong
    float wow_phase_ = 0.0f, wow2_phase_ = 0.37f, flutter_phase_ = 0.0f;
    float hp_state_ = 0.0f, lp_state_ = 0.0f, out_lp_l_ = 0.0f, out_lp_r_ = 0.0f;
    int tail_ = 1;
};

// --- the plate tank (Dattorro 1997, figure 1 and table 2) --------------------------------------
// Lengths in samples at the paper's 29761 Hz, scaled to the rate and by `scale` (SPACE's larger
// room). Mono in, two outputs from seven taps each.
class Tank {
public:
    static constexpr float kPaperRate = 29761.0f;

    std::size_t floats(float rate, float scale, float max_exc) const {
        const float k = rate / kPaperRate * scale;
        std::size_t s = 0;
        for (int i = 0; i < 4; i++) s += Line::floats_for(uint32_t(kIn[i] * k) + 2);
        for (int side = 0; side < 2; side++) {
            s += Line::floats_for(uint32_t(kAp1[side] * k + max_exc) + 4);
            s += Line::floats_for(uint32_t(kD1[side] * k) + 2);
            s += Line::floats_for(uint32_t(kAp2[side] * k) + 2);
            s += Line::floats_for(uint32_t(kD2[side] * k) + 2);
        }
        return s;
    }
    void attach(Arena &a, float rate, float scale, float max_exc) {
        const float k = rate / kPaperRate * scale;
        for (int i = 0; i < 4; i++) {
            in_len_[i] = int(kIn[i] * k);
            in_[i].attach(a, uint32_t(in_len_[i]) + 2);
        }
        for (int s = 0; s < 2; s++) {
            Side &d = side_[s];
            d.ap1_len = kAp1[s] * k;
            d.ap1.attach(a, uint32_t(d.ap1_len + max_exc) + 4);
            d.d1_len = int(kD1[s] * k);
            d.d1.attach(a, uint32_t(d.d1_len) + 2);
            d.ap2_len = int(kAp2[s] * k);
            d.ap2.attach(a, uint32_t(d.ap2_len) + 2);
            d.d2_len = int(kD2[s] * k);
            d.d2.attach(a, uint32_t(d.d2_len) + 2);
        }
        for (int i = 0; i < 7; i++) {
            tap_l_[i] = int(kTapL[i] * k) > 1 ? int(kTapL[i] * k) : 1;
            tap_r_[i] = int(kTapR[i] * k) > 1 ? int(kTapR[i] * k) : 1;
        }
        max_exc_ = max_exc;
        half_loop_ = (kAp1[0] + kD1[0] + kAp2[0] + kD2[0]) * k;
        reset();
    }
    // The tank's gain for a decay time (RT60, seconds): two gains a half loop.
    float gain_for(float rt60, float rate) const {
        return clampf(ed::exp2(-4.9829f * half_loop_ / (rt60 * rate)), 0.0f, 0.9995f);
    }
    void reset() {
        lp_[0] = lp_[1] = 0.0f;
        fb_[0] = fb_[1] = 0.0f;
    }
    // in: one sample, after the pre-delay. exc_l / exc_r: the modulated allpasses' offsets.
    void tick(float x, float exc_l, float exc_r, float &out_l, float &out_r) {
        x = allpass(in_[0], in_len_[0], diff_in1, x);
        x = allpass(in_[1], in_len_[1], diff_in1, x);
        x = allpass(in_[2], in_len_[2], diff_in2, x);
        x = allpass(in_[3], in_len_[3], diff_in2, x);
        const float into[2] = {x + fb_[1], x + fb_[0]};
        const float exc[2] = {exc_l, exc_r};
        float next[2];
        for (int s = 0; s < 2; s++) {
            Side &d = side_[s];
            // Decay diffusion 1 enters the tank with its sign turned (the paper's -0.70).
            const float a = allpass_mod(d.ap1, d.ap1_len + exc[s], -diff_tank1, into[s]);
            const float b = d.d1.at(d.d1_len);
            d.d1.push(a);
            lp_[s] = b + damp * (lp_[s] - b);
            const float c = allpass(d.ap2, d.ap2_len, diff_tank2, lp_[s] * decay);
            next[s] = guard(d.d2.at(d.d2_len) * decay);
            d.d2.push(c);
        }
        fb_[0] = next[0];
        fb_[1] = next[1];
        const Side &L = side_[0], &R = side_[1];
        out_l = 0.6f * (R.d1.at(tap_l_[0]) + R.d1.at(tap_l_[1]) - R.ap2.at(tap_l_[2]) + R.d2.at(tap_l_[3]) -
                        L.d1.at(tap_l_[4]) - L.ap2.at(tap_l_[5]) - L.d2.at(tap_l_[6]));
        out_r = 0.6f * (L.d1.at(tap_r_[0]) + L.d1.at(tap_r_[1]) - L.ap2.at(tap_r_[2]) + L.d2.at(tap_r_[3]) -
                        R.d1.at(tap_r_[4]) - R.ap2.at(tap_r_[5]) - R.d2.at(tap_r_[6]));
    }

    float decay = 0.5f;          // a gain, twice a half loop
    float damp = 0.0005f;        // the tank's one-pole: 0 open, towards 1 dark
    float diff_in1 = 0.75f, diff_in2 = 0.625f, diff_tank1 = 0.70f, diff_tank2 = 0.50f;

private:
    struct Side {
        Line ap1, d1, ap2, d2;
        float ap1_len = 0.0f;
        int d1_len = 0, ap2_len = 0, d2_len = 0;
    };
    static constexpr float kIn[4] = {142.0f, 107.0f, 379.0f, 277.0f};
    static constexpr float kAp1[2] = {672.0f, 908.0f};
    static constexpr float kD1[2] = {4453.0f, 4217.0f};
    static constexpr float kAp2[2] = {1800.0f, 2656.0f};
    static constexpr float kD2[2] = {3720.0f, 3163.0f};
    // Output taps (table 2): left from the right side's lines first, right from the left's.
    static constexpr float kTapL[7] = {266.0f, 2974.0f, 1913.0f, 1996.0f, 1990.0f, 187.0f, 1066.0f};
    static constexpr float kTapR[7] = {353.0f, 3627.0f, 1228.0f, 2673.0f, 2111.0f, 335.0f, 121.0f};

    Line in_[4];
    int in_len_[4] = {};
    Side side_[2];
    int tap_l_[7] = {}, tap_r_[7] = {};
    float max_exc_ = 0.0f, half_loop_ = 1.0f;
    float lp_[2] = {}, fb_[2] = {};
};

// The tank's LFOs: two sines a quarter turn apart, at control rate.
struct TankLfo {
    float phase = 0.0f, now_l = 0.0f, now_r = 0.0f;
    void chunk(float hz, float depth, int m, float rate, float &step_l, float &step_r) {
        phase += hz * float(m) / rate;
        if (phase >= 1.0f) phase -= 1.0f;
        const float l = depth * (1.0f + ed::sin_turns(phase));
        const float r = depth * (1.0f + ed::sin_turns(phase + 0.25f));
        step_l = (l - now_l) * (1.0f / float(m));
        step_r = (r - now_r) * (1.0f / float(m));
    }
};

// A one-pole high-pass on the reverbs' input: the low end stays out of a long tail (send B's 180 Hz).
struct InputCut {
    float pole = 0.97f, state = 0.0f;
    void set(float hz, float rate) { pole = pole_for(hz, rate); }
    float tick(float x) {
        state += (1.0f - pole) * (x - state);
        return x - state;
    }
};

// Mid and side: WIDTH 0 mono, 1 as the tank gives it, 1.5 wider.
void widen(float &l, float &r, float width) {
    const float m = 0.5f * (l + r), s = 0.5f * (l - r) * width;
    l = m + s;
    r = m - s;
}

// --- PLATE: dense and bright, Q2-Q7 DECAY PRE TONE MOD DIFF WIDTH --------------------------------
class PlateFx final : public FxEngine {
public:
    bool init(float rate) override {
        rate_ = rate;
        const float max_exc = kMaxExc * rate / Tank::kPaperRate;
        if (!arena_.reserve(tank_.floats(rate, 1.0f, max_exc) + PreDelay::floats(rate))) return false;
        tank_.attach(arena_, rate, 1.0f, max_exc);
        pre_.attach(arena_, rate);
        cut_.set(160.0f, rate);
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::plate;
        const float decay_s = clampf(param(t, b, 0, beat_s), 0.2f, 30.0f);
        tank_.decay = tank_.gain_for(decay_s, rate_);
        pre_.set(param(t, b, 1, beat_s), rate_);
        tank_.damp = pole_for(clampf(param(t, b, 2, beat_s), 500.0f, 18000.0f), rate_);
        depth_ = clampf(param(t, b, 3, beat_s), 0.0f, 1.0f) * kMaxExc * 0.5f * rate_ / Tank::kPaperRate;
        const float diff = clampf(param(t, b, 4, beat_s), 0.0f, 1.0f);
        tank_.diff_in1 = 0.75f * diff;
        tank_.diff_in2 = 0.625f * diff;
        width_ = clampf(param(t, b, 5, beat_s), 0.0f, 1.5f);
        tail_ = blocks_for(clampf(decay_s * 1.2f + 0.3f, 0.3f, Mixer::kMaxTailSeconds), rate_);
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n,
                 float level) override {
        for (int at = 0; at < n; at += kChunk) {
            const int m = n - at < kChunk ? n - at : kChunk;
            float sl, sr;
            lfo_.chunk(1.0f, depth_, m, rate_, sl, sr);
            for (int i = at; i < at + m; i++) {
                lfo_.now_l += sl;
                lfo_.now_r += sr;
                const float x = pre_.tick(cut_.tick(0.5f * (in_l[i] + in_r[i])));
                float l, r;
                tank_.tick(x, lfo_.now_l, lfo_.now_r, l, r);
                widen(l, r, width_);
                out_l[i] += level * l;
                out_r[i] += level * r;
            }
        }
    }
    int tail_blocks() const override { return tail_; }
    int rings(RingSpan *out) const override { return arena_.rings(out); }
    void reset_state() override {
        tank_.reset();
        cut_.state = 0.0f;
    }
    bool finite() const override { return arena_.finite(); }
    void clear() override {
        arena_.zero();
        reset_state();
    }

private:
    static constexpr float kMaxExc = 32.0f;   // the paper's 16, doubled at MOD full
    Arena arena_;
    Tank tank_;
    PreDelay pre_;
    InputCut cut_;
    TankLfo lfo_;
    float rate_ = 44100.0f, depth_ = 8.0f, width_ = 1.0f;
    int tail_ = 1;
};

// --- SPACE: the big one, Q2-Q7 DECAY PRE TONE MOD SHIMMER FREEZE ---------------------------------
// The plate's tank at 2.2 times its size, 2-60 s, slow deep modulation; shimmer is the tail an octave
// up fed back in; FREEZE stops the input and holds the tank (decay at its top, no damping).
class SpaceFx final : public FxEngine {
public:
    bool init(float rate) override {
        rate_ = rate;
        const float max_exc = kMaxExc * rate / Tank::kPaperRate;
        if (!arena_.reserve(tank_.floats(rate, kScale, max_exc) + PreDelay::floats(rate) +
                       Line::floats_for(kShiftWindow + 4))) return false;
        tank_.attach(arena_, rate, kScale, max_exc);
        pre_.attach(arena_, rate);
        shift_.attach(arena_, kShiftWindow + 4);
        cut_.set(120.0f, rate);
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::space;
        const float decay_s = clampf(param(t, b, 0, beat_s), 2.0f, 60.0f);
        freeze_ = param(t, b, 5, beat_s) > 0.5f;
        tank_.decay = freeze_ ? 0.9995f : tank_.gain_for(decay_s, rate_);
        pre_.set(param(t, b, 1, beat_s), rate_);
        tank_.damp = freeze_ ? 0.0f : pole_for(clampf(param(t, b, 2, beat_s), 500.0f, 18000.0f), rate_);
        depth_ = clampf(param(t, b, 3, beat_s), 0.0f, 1.0f) * kMaxExc * 0.5f * rate_ / Tank::kPaperRate;
        shimmer_ = freeze_ ? 0.0f : 0.45f * clampf(param(t, b, 4, beat_s), 0.0f, 1.0f);
        tail_ = blocks_for(freeze_ ? Mixer::kMaxTailSeconds
                                   : clampf(decay_s * (1.2f + shimmer_) + 0.5f, 0.5f, Mixer::kMaxTailSeconds),
                           rate_);
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n,
                 float level) override {
        const float in_to = freeze_ ? 0.0f : 1.0f;
        const float inv_w = 1.0f / float(kShiftWindow);
        for (int at = 0; at < n; at += kChunk) {
            const int m = n - at < kChunk ? n - at : kChunk;
            float sl, sr;
            lfo_.chunk(0.35f, depth_, m, rate_, sl, sr);
            for (int i = at; i < at + m; i++) {
                lfo_.now_l += sl;
                lfo_.now_r += sr;
                in_gain_ += 0.002f * (in_to - in_gain_);   // FREEZE closes the door in about 10 ms
                float x = pre_.tick(cut_.tick(0.5f * (in_l[i] + in_r[i]))) * in_gain_;
                if (shimmer_ > 0.0f) x += shimmer_ * soft(shim_lp_);
                float l, r;
                tank_.tick(x, lfo_.now_l, lfo_.now_r, l, r);
                if (shimmer_ > 0.0f) {
                    // An octave up: two heads sweeping a 93 ms window at twice speed, crossfaded.
                    shift_.push(0.5f * (l + r));
                    phase_ += inv_w;
                    if (phase_ >= 1.0f) phase_ -= 1.0f;
                    float p2 = phase_ + 0.5f;
                    if (p2 >= 1.0f) p2 -= 1.0f;
                    const float g1 = 1.0f - ed::abs(2.0f * phase_ - 1.0f);
                    const float y = g1 * shift_.linear(2.0f + float(kShiftWindow) * (1.0f - phase_)) +
                                    (1.0f - g1) * shift_.linear(2.0f + float(kShiftWindow) * (1.0f - p2));
                    shim_lp_ += 0.45f * (y - shim_lp_);   // about 4 kHz: the octave's fizz off
                }
                out_l[i] += level * l;
                out_r[i] += level * r;
            }
        }
    }
    int tail_blocks() const override { return tail_; }
    bool holds() const override { return freeze_; }
    int rings(RingSpan *out) const override { return arena_.rings(out); }
    void reset_state() override {
        tank_.reset();
        cut_.state = 0.0f;
        shim_lp_ = 0.0f;
        in_gain_ = freeze_ ? 0.0f : 1.0f;
    }
    bool finite() const override { return arena_.finite(); }
    void clear() override {
        arena_.zero();
        reset_state();
    }

private:
    static constexpr float kScale = 2.2f;
    static constexpr float kMaxExc = 64.0f;
    static constexpr uint32_t kShiftWindow = 4096;
    Arena arena_;
    Tank tank_;
    PreDelay pre_;
    InputCut cut_;
    TankLfo lfo_;
    Line shift_;
    float rate_ = 44100.0f, depth_ = 16.0f, shimmer_ = 0.0f, phase_ = 0.0f, shim_lp_ = 0.0f;
    float in_gain_ = 1.0f;
    bool freeze_ = false;
    int tail_ = 1;
};

// --- ENSEMBLE: three voices a side, Q2-Q5 RATE DEPTH VOICES TONE --------------------------------
// The string-machine ensemble: each voice a delay swept by a slow sine a third of a turn from the
// next, plus a faster vibrato; the right side's voices half a step on from the left's.
class EnsembleFx final : public FxEngine {
public:
    bool init(float rate) override {
        rate_ = rate;
        longest_ = uint32_t(0.025f * rate);
        if (!arena_.reserve(Line::floats_for(longest_))) return false;
        line_.attach(arena_, longest_);
        reset_state();
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::ensemble;
        hz_ = clampf(param(t, b, 0, beat_s), 0.05f, 5.0f);
        depth_ = clampf(param(t, b, 1, beat_s), 0.0f, 1.0f) * 0.004f * rate_;
        voices_ = int(param(t, b, 2, beat_s));
        voices_ = voices_ < 1 ? 1 : (voices_ > 3 ? 3 : voices_);
        lp_ = pole_for(clampf(param(t, b, 3, beat_s), 500.0f, 18000.0f), rate_);
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n,
                 float level) override {
        static constexpr float kGain[4] = {0.0f, 1.0f, 0.7071f, 0.5774f};
        const float g = level * kGain[voices_];
        const float base = 0.007f * rate_;
        const float inv_v = 1.0f / float(voices_);
        for (int at = 0; at < n; at += kChunk) {
            const int m = n - at < kChunk ? n - at : kChunk;
            phase_ += hz_ * float(m) / rate_;
            vib_ += 6.3f * float(m) / rate_;
            if (phase_ >= 1.0f) phase_ -= 1.0f;
            if (vib_ >= 1.0f) vib_ -= 1.0f;
            float step[6];
            for (int v = 0; v < voices_; v++) {
                for (int s = 0; s < 2; s++) {
                    const float off = float(v) * inv_v + float(s) * 0.5f * inv_v;
                    const float d = base + depth_ * (1.0f + ed::sin_turns(phase_ + off)) +
                                    0.12f * depth_ * ed::sin_turns(vib_ + off);
                    step[v * 2 + s] = (d - now_[v * 2 + s]) * (1.0f / float(m));
                }
            }
            for (int i = at; i < at + m; i++) {
                line_.push(0.5f * (in_l[i] + in_r[i]));
                float l = 0.0f, r = 0.0f;
                for (int v = 0; v < voices_; v++) {
                    now_[v * 2] += step[v * 2];
                    now_[v * 2 + 1] += step[v * 2 + 1];
                    l += line_.hermite(now_[v * 2]);
                    r += line_.hermite(now_[v * 2 + 1]);
                }
                lp_l_ += (1.0f - lp_) * (l - lp_l_);
                lp_r_ += (1.0f - lp_) * (r - lp_r_);
                out_l[i] += g * lp_l_;
                out_r[i] += g * lp_r_;
            }
        }
    }
    int tail_blocks() const override { return 16; }   // 25 ms of line
    int rings(RingSpan *out) const override { return arena_.rings(out); }
    void reset_state() override {
        lp_l_ = lp_r_ = 0.0f;
        for (float &d : now_) d = 0.007f * rate_;
    }
    bool finite() const override { return arena_.finite(); }
    void clear() override {
        arena_.zero();
        reset_state();
    }

private:
    Arena arena_;
    Line line_;
    uint32_t longest_ = 0;
    float rate_ = 44100.0f, hz_ = 0.5f, depth_ = 80.0f, lp_ = 0.3f;
    int voices_ = 3;
    float phase_ = 0.0f, vib_ = 0.0f, lp_l_ = 0.0f, lp_r_ = 0.0f;
    float now_[6] = {309.0f, 309.0f, 309.0f, 309.0f, 309.0f, 309.0f};
};

}  // namespace

FxEngine *make_tape_fx() { return new (std::nothrow) TapeFx; }
FxEngine *make_plate_fx() { return new (std::nothrow) PlateFx; }
FxEngine *make_space_fx() { return new (std::nothrow) SpaceFx; }
FxEngine *make_ensemble_fx() { return new (std::nothrow) EnsembleFx; }

}  // namespace kern::mach
