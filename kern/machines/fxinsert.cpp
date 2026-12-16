// FX3's standard inserts (docs/concept/25-effects.md §3): FLANGER, PHASER, TREMOLO, DRIVE, DISTORT,
// CRUSH, EQ, AUTOFILT, COMP. KERN's own code on enaga's math and biquads. All but FLANGER and PHASER
// are processors (FxDesc::processor): their wet is the whole signal changed, and MIX crossfades.
#include <new>
#include <cstring>

#include "buses.hpp"
#include "fxdsp.hpp"

namespace kern::mach {

namespace ed = enaga::dsp;
using namespace fxdsp;

namespace {

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

float param(FxType t, const uint8_t *b, int i, float beat_s) {
    return fx_param_value(fx_desc(t).field[i], b[i], beat_s);
}

float pole_for(float hz, float rate) { return ed::exp2(-9.0647f * hz / rate); }   // e^(-2 pi fc / fs)
// A follower's pole for a time constant in seconds: e^(-1 / (t fs)).
float pole_for_time(float seconds, float rate) { return ed::exp2(-1.4427f / (seconds * rate)); }

float soft(float x) {
    x = clampf(x, -3.0f, 3.0f);
    const float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

// After a shaper: the level back near the input's, never above unity gain, and not below 0.4 (a
// shaper driven hard is bounded near 1, so more cut would leave it quieter than the dry).
float makeup_for(float gain) {
    const float m = 2.0f * ed::exp2(-0.5f * ed::log2(gain));
    return m < 0.4f ? 0.4f : (m < 1.0f ? m : 1.0f);
}

constexpr int kChunk = 16;
constexpr int kMax = FxUnit::kMaxFrames;

struct OnePole {
    float pole = 0.0f, z = 0.0f;
    float lp(float x) { return z += (1.0f - pole) * (x - z); }
};
struct DcBlock {
    float x1 = 0.0f, y1 = 0.0f;
    float tick(float x) {
        y1 = x - x1 + 0.9995f * y1;
        x1 = x;
        return y1;
    }
};

bool ok(float x) { return x - x == 0.0f; }

// --- FLANGER: RATE DEPTH FDBK MANUAL --------------------------------------------------------------
class FlangerFx final : public FxEngine {
public:
    bool init(float rate) override {
        rate_ = rate;
        const uint32_t longest = uint32_t(0.016f * rate) + 4;
        if (!arena_.reserve(2 * Line::floats_for(longest))) return false;
        for (Line &l : line_) l.attach(arena_, longest);
        reset_state();
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::flanger;
        hz_ = clampf(param(t, b, 0, beat_s), 0.05f, 5.0f);
        depth_ = clampf(param(t, b, 1, beat_s), 0.0f, 1.0f) * 0.9f;
        fb_ = clampf(param(t, b, 2, beat_s), -1.0f, 1.0f) * 0.95f;
        base_ = param(t, b, 3, beat_s) * rate_;
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n,
                 float level) override {
        const float *in[2] = {in_l, in_r};
        float *out[2] = {out_l, out_r};
        for (int at = 0; at < n; at += kChunk) {
            const int m = n - at < kChunk ? n - at : kChunk;
            phase_ += hz_ * float(m) / rate_;
            if (phase_ >= 1.0f) phase_ -= 1.0f;
            for (int c = 0; c < 2; c++) {
                const float d = clampf(base_ * (1.0f + depth_ * ed::sin_turns(phase_ + 0.25f * float(c))), 2.0f,
                                       0.0155f * rate_);
                const float step = (d - now_[c]) * (1.0f / float(m));
                for (int i = at; i < at + m; i++) {
                    now_[c] += step;
                    const float y = line_[c].hermite(now_[c]);
                    line_[c].push(in[c][i] + fb_ * soft(y));
                    out[c][i] += level * y;
                }
            }
        }
    }
    int tail_blocks() const override { return 24; }
    int rings(RingSpan *out) const override { return arena_.rings(out); }
    void reset_state() override { now_[0] = now_[1] = base_ > 2.0f ? base_ : 2.0f; }
    bool finite() const override { return arena_.finite(); }
    void clear() override {
        arena_.zero();
        reset_state();
    }

private:
    Arena arena_;
    Line line_[2];
    float rate_ = 44100.0f, hz_ = 0.2f, depth_ = 0.5f, fb_ = 0.5f, base_ = 88.0f, phase_ = 0.0f;
    float now_[2] = {88.0f, 88.0f};
};

// --- PHASER: RATE DEPTH FDBK STAGES: first-order allpasses swept 200 Hz up ---------------------------
class PhaserFx final : public FxEngine {
public:
    bool init(float rate) override { rate_ = rate; return true; }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::phaser;
        hz_ = clampf(param(t, b, 0, beat_s), 0.05f, 5.0f);
        depth_ = clampf(param(t, b, 1, beat_s), 0.0f, 1.0f);
        fb_ = clampf(param(t, b, 2, beat_s), 0.0f, 1.0f) * 0.85f;
        stages_ = int(param(t, b, 3, beat_s));
        stages_ = stages_ < 2 ? 2 : (stages_ > kStages ? kStages : stages_);
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n,
                 float level) override {
        const float *in[2] = {in_l, in_r};
        float *out[2] = {out_l, out_r};
        for (int at = 0; at < n; at += kChunk) {
            const int m = n - at < kChunk ? n - at : kChunk;
            phase_ += hz_ * float(m) / rate_;
            if (phase_ >= 1.0f) phase_ -= 1.0f;
            for (int c = 0; c < 2; c++) {
                const float sweep = 0.5f + 0.5f * ed::sin_turns(phase_ + 0.25f * float(c));
                const float fc = clampf(200.0f * ed::exp2(5.0f * depth_ * sweep), 20.0f, 0.45f * rate_);
                const float tn = ed::tan_pi(fc / rate_);
                const float a = (tn - 1.0f) * ed::reciprocal(tn + 1.0f);
                State &s = st_[c];
                for (int i = at; i < at + m; i++) {
                    float x = in[c][i] + fb_ * s.last;
                    for (int k = 0; k < stages_; k++) {
                        const float y = a * x + s.x1[k] - a * s.y1[k];
                        s.x1[k] = x;
                        s.y1[k] = y;
                        x = y;
                    }
                    s.last = soft(x);
                    out[c][i] += level * x;
                }
            }
        }
    }
    int tail_blocks() const override { return 8; }
    int rings(RingSpan *) const override { return 0; }
    void reset_state() override { st_[0] = st_[1] = State{}; }
    bool finite() const override { return ok(st_[0].last) && ok(st_[1].last); }
    void clear() override { reset_state(); }

private:
    static constexpr int kStages = 12;
    struct State {
        float x1[kStages] = {}, y1[kStages] = {};
        float last = 0.0f;
    };
    State st_[2];
    float rate_ = 44100.0f, hz_ = 0.3f, depth_ = 0.7f, fb_ = 0.4f, phase_ = 0.0f;
    int stages_ = 6;
};

// --- TREMOLO: RATE (tempo divisions) DEPTH SHAPE PAN; PAN up turns it into an auto-pan ------------
class TremoloFx final : public FxEngine {
public:
    bool init(float rate) override { rate_ = rate; return true; }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::tremolo;
        period_ = clampf(param(t, b, 0, beat_s), 0.02f, 16.0f);
        depth_ = clampf(param(t, b, 1, beat_s), 0.0f, 1.0f);
        const float shape = clampf(param(t, b, 2, beat_s), 0.0f, 1.0f);
        sharp_ = 1.0f + 6.0f * shape;
        sharp_norm_ = ed::reciprocal(soft(sharp_));
        pan_ = clampf(param(t, b, 3, beat_s), 0.0f, 1.0f) * 0.5f;
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n,
                 float level) override {
        for (int at = 0; at < n; at += kChunk) {
            const int m = n - at < kChunk ? n - at : kChunk;
            phase_ += float(m) / (period_ * rate_);
            if (phase_ >= 1.0f) phase_ -= 1.0f;
            const float gl = gain(phase_), gr = gain(phase_ + pan_);
            const float sl = (gl - now_l_) * (1.0f / float(m)), sr = (gr - now_r_) * (1.0f / float(m));
            for (int i = at; i < at + m; i++) {
                now_l_ += sl;
                now_r_ += sr;
                out_l[i] += level * now_l_ * in_l[i];
                out_r[i] += level * now_r_ * in_r[i];
            }
        }
    }
    int tail_blocks() const override { return 1; }
    int rings(RingSpan *) const override { return 0; }
    void reset_state() override { now_l_ = now_r_ = 1.0f; }
    bool finite() const override { return ok(now_l_) && ok(now_r_); }
    void clear() override { reset_state(); }

private:
    float gain(float phase) const {
        const float s = soft(sharp_ * ed::sin_turns(phase)) * sharp_norm_;   // a sine, squarer with SHAPE
        return 1.0f - depth_ * (0.5f - 0.5f * s);
    }
    float rate_ = 44100.0f, period_ = 0.25f, depth_ = 0.8f, sharp_ = 1.0f, sharp_norm_ = 1.0f, pan_ = 0.0f;
    float phase_ = 0.0f, now_l_ = 1.0f, now_r_ = 1.0f;
};

// --- DRIVE: DRIVE TONE CHAR BIAS: a warm overdrive, the negative half clipping earlier with CHAR ----
class DriveFx final : public FxEngine {
public:
    bool init(float rate) override { rate_ = rate; return true; }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::drive;
        gain_ = param(t, b, 0, beat_s);
        makeup_ = makeup_for(gain_);
        const float tone = pole_for(clampf(param(t, b, 1, beat_s), 500.0f, 18000.0f), rate_);
        lp_[0].pole = lp_[1].pole = tone;
        asym_ = 1.0f + 2.0f * clampf(param(t, b, 2, beat_s), 0.0f, 1.0f);
        inv_asym_ = ed::reciprocal(asym_);
        bias_ = 0.5f * clampf(param(t, b, 3, beat_s), -1.0f, 1.0f);
        bias_out_ = shape(bias_);
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n,
                 float level) override {
        const float *in[2] = {in_l, in_r};
        float *out[2] = {out_l, out_r};
        const float g = level * makeup_;
        for (int c = 0; c < 2; c++)
            for (int i = 0; i < n; i++)
                out[c][i] += g * lp_[c].lp(dc_[c].tick(shape(gain_ * in[c][i] + bias_) - bias_out_));
    }
    int tail_blocks() const override { return 2; }
    int rings(RingSpan *) const override { return 0; }
    void reset_state() override {
        lp_[0].z = lp_[1].z = 0.0f;
        dc_[0] = dc_[1] = DcBlock{};
    }
    bool finite() const override { return ok(lp_[0].z) && ok(lp_[1].z) && ok(dc_[0].y1) && ok(dc_[1].y1); }
    void clear() override { reset_state(); }

private:
    float shape(float u) const { return u >= 0.0f ? soft(u) : soft(u * asym_) * inv_asym_; }
    float rate_ = 44100.0f, gain_ = 4.0f, makeup_ = 1.0f, asym_ = 1.0f, inv_asym_ = 1.0f, bias_ = 0.0f,
          bias_out_ = 0.0f;
    OnePole lp_[2];
    DcBlock dc_[2];
};

// --- DISTORT: DRIVE TONE CHAR GATE, CHAR FUZZ / CLIP / FOLD / RECT, run at twice the rate ------------
class DistortFx final : public FxEngine {
public:
    bool init(float rate) override {
        rate_ = rate;
        // The 2x run's band limit: a 4-pole Butterworth at 0.45 of the base rate, up and down.
        c1_ = ed::BiquadCoefficients::make(ed::BiquadCoefficients::low_pass, 0.45f * rate, 0.5412f, 2.0f * rate);
        c2_ = ed::BiquadCoefficients::make(ed::BiquadCoefficients::low_pass, 0.45f * rate, 1.3066f, 2.0f * rate);
        gate_att_ = 1.0f - pole_for_time(0.001f, rate);
        gate_rel_ = 1.0f - pole_for_time(0.05f, rate);
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::distort;
        gain_ = param(t, b, 0, beat_s);
        makeup_ = makeup_for(gain_);
        const float tone = pole_for(clampf(param(t, b, 1, beat_s), 500.0f, 18000.0f), rate_);
        lp_[0].pole = lp_[1].pole = tone;
        mode_ = int(param(t, b, 2, beat_s));
        gate_ = clampf(param(t, b, 3, beat_s), 0.0f, 1.0f) * 0.03f;   // up to -30 dBFS
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n,
                 float level) override {
        const float *in[2] = {in_l, in_r};
        float *out[2] = {out_l, out_r};
        const float g = level * makeup_;
        for (int c = 0; c < 2; c++) {
            Os &o = os_[c];
            for (int i = 0; i < n; i++) {
                const float x = in[c][i];
                float gate = 1.0f;
                if (gate_ > 0.0f) {
                    const float a = ed::abs(x);
                    env_[c] += (a > env_[c] ? gate_att_ : gate_rel_) * (a - env_[c]);
                    open_[c] += 0.003f * ((env_[c] > gate_ ? 1.0f : 0.0f) - open_[c]);
                    gate = open_[c];
                }
                // Up: the sample and a zero, both band-limited; shaped; band-limited down, one kept.
                const float u0 = o.up2.step(o.up1.step(2.0f * x, c1_), c2_);
                const float u1 = o.up2.step(o.up1.step(0.0f, c1_), c2_);
                const float y0 = o.dn2.step(o.dn1.step(shape(gain_ * u0), c1_), c2_);
                o.dn2.step(o.dn1.step(shape(gain_ * u1), c1_), c2_);
                out[c][i] += g * gate * lp_[c].lp(dc_[c].tick(y0));
            }
        }
    }
    int tail_blocks() const override { return 2; }
    int rings(RingSpan *) const override { return 0; }
    void reset_state() override {
        for (int c = 0; c < 2; c++) {
            os_[c] = Os{};
            lp_[c].z = 0.0f;
            dc_[c] = DcBlock{};
            env_[c] = 0.0f;
            open_[c] = 1.0f;
        }
    }
    bool finite() const override { return ok(lp_[0].z) && ok(lp_[1].z) && ok(dc_[0].y1) && ok(dc_[1].y1); }
    void clear() override { reset_state(); }

private:
    float shape(float u) const {
        switch (mode_) {
            case 0: return soft(u + 0.3f) - 0.2922f;                       // FUZZ: lopsided, soft(0.3) off
            case 1: return clampf(u, -1.0f, 1.0f);                         // CLIP
            case 2: return ed::sin_turns(0.25f * clampf(u, -64.0f, 64.0f));   // FOLD
            default: return soft(ed::abs(u));                              // RECT: the octave up
        }
    }
    struct Os {
        ed::Biquad up1, up2, dn1, dn2;
    };
    float rate_ = 44100.0f, gain_ = 8.0f, makeup_ = 1.0f, gate_ = 0.0f, gate_att_ = 0.0f, gate_rel_ = 0.0f;
    int mode_ = 0;
    ed::BiquadCoefficients c1_{}, c2_{};
    Os os_[2];
    OnePole lp_[2];
    DcBlock dc_[2];
    float env_[2] = {}, open_[2] = {1.0f, 1.0f};
};

// --- CRUSH: BITS RATE JITTER TONE ----------------------------------------------------------------
class CrushFx final : public FxEngine {
public:
    bool init(float rate) override { rate_ = rate; return true; }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::crush;
        levels_ = ed::exp2(clampf(param(t, b, 0, beat_s), 1.0f, 16.0f) - 1.0f);
        inv_levels_ = ed::reciprocal(levels_);
        step_ = clampf(param(t, b, 1, beat_s), 100.0f, rate_) / rate_;
        jitter_ = clampf(param(t, b, 2, beat_s), 0.0f, 1.0f) * 0.5f;
        const float tone = pole_for(clampf(param(t, b, 3, beat_s), 500.0f, 18000.0f), rate_);
        lp_[0].pole = lp_[1].pole = tone;
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n,
                 float level) override {
        for (int i = 0; i < n; i++) {
            phase_ += step_;
            if (phase_ >= 1.0f) {
                phase_ -= 1.0f;
                if (jitter_ > 0.0f) phase_ += jitter_ * step_ * noise();
                held_[0] = quantise(in_l[i]);
                held_[1] = quantise(in_r[i]);
            }
            out_l[i] += level * lp_[0].lp(held_[0]);
            out_r[i] += level * lp_[1].lp(held_[1]);
        }
    }
    int tail_blocks() const override { return 2; }
    int rings(RingSpan *) const override { return 0; }
    void reset_state() override {
        held_[0] = held_[1] = 0.0f;
        lp_[0].z = lp_[1].z = 0.0f;
        phase_ = 1.0f;
    }
    bool finite() const override { return ok(lp_[0].z) && ok(lp_[1].z); }
    void clear() override { reset_state(); }

private:
    float quantise(float x) const {
        const float q = x * levels_;
        return float(int(q + (q >= 0.0f ? 0.5f : -0.5f))) * inv_levels_;
    }
    float noise() {   // -1 .. 1
        seed_ = seed_ * 1664525u + 1013904223u;
        return float(int32_t(seed_)) * (1.0f / 2147483648.0f);
    }
    float rate_ = 44100.0f, levels_ = 128.0f, inv_levels_ = 1.0f / 128.0f, step_ = 1.0f, jitter_ = 0.0f;
    float phase_ = 1.0f, held_[2] = {};
    uint32_t seed_ = 0x2545F491u;
    OnePole lp_[2];
};

// --- EQ: LOW MID FREQ HIGH LOCUT HICUT: shelves at 120 Hz and 6 kHz, a bell, two cuts -------------
class EqFx final : public FxEngine {
public:
    bool init(float rate) override { rate_ = rate; return true; }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::eq;
        using C = ed::BiquadCoefficients;
        const float low = param(t, b, 0, beat_s), mid = param(t, b, 1, beat_s), high = param(t, b, 3, beat_s);
        const float freq = clampf(param(t, b, 2, beat_s), 20.0f, 0.45f * rate_);
        const float lo_cut = param(t, b, 4, beat_s), hi_cut = param(t, b, 5, beat_s);
        n_ = 0;
        if (lo_cut > 0.0f) c_[n_++] = C::make(C::high_pass, lo_cut, 0.7071f, rate_);
        if (low != 0.0f) c_[n_++] = C::make(C::low_shelf, 120.0f, 0.7071f, rate_, low);
        if (mid != 0.0f) c_[n_++] = C::make(C::peak, freq, 0.9f, rate_, mid);
        if (high != 0.0f) c_[n_++] = C::make(C::high_shelf, 6000.0f, 0.7071f, rate_, high);
        if (hi_cut > 0.0f) c_[n_++] = C::make(C::low_pass, clampf(hi_cut, 20.0f, 0.45f * rate_), 0.7071f, rate_);
        // Which bands are on decides which state each stage keeps: a band switched in or out starts
        // its filters from rest.
        const uint8_t shape = uint8_t((lo_cut > 0.0f) | (low != 0.0f) << 1 | (mid != 0.0f) << 2 |
                                      (high != 0.0f) << 3 | (hi_cut > 0.0f) << 4);
        if (shape != shape_) reset_state();
        shape_ = shape;
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n,
                 float level) override {
        const float *in[2] = {in_l, in_r};
        float *out[2] = {out_l, out_r};
        for (int c = 0; c < 2; c++) {
            std::memcpy(tmp_, in[c], sizeof(float) * std::size_t(n));
            for (int k = 0; k < n_; k++) f_[c][k].process(tmp_, tmp_, n, c_[k]);
            for (int i = 0; i < n; i++) out[c][i] += level * tmp_[i];
        }
    }
    int tail_blocks() const override { return 4; }
    int rings(RingSpan *) const override { return 0; }
    void reset_state() override {
        for (auto &side : f_)
            for (auto &f : side) f.reset();
    }
    bool finite() const override { return true; }   // biquads on a finite input stay finite
    void clear() override { reset_state(); }

private:
    float rate_ = 44100.0f;
    int n_ = 0;
    uint8_t shape_ = 0xFF;
    ed::BiquadCoefficients c_[5]{};
    ed::Biquad f_[2][5];
    float tmp_[kMax] = {};
};

// --- AUTOFILT: CUT RES MODE RATE ENV DEPTH: a 24 dB state-variable pair, a synced LFO, a follower ---
class AutofiltFx final : public FxEngine {
public:
    bool init(float rate) override {
        rate_ = rate;
        att_ = 1.0f - pole_for_time(0.003f, rate);
        rel_ = 1.0f - pole_for_time(0.15f, rate);
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::autofilt;
        cut_ = clampf(param(t, b, 0, beat_s), 20.0f, 0.45f * rate_);
        k2_ = 2.0f - 1.9f * clampf(param(t, b, 1, beat_s), 0.0f, 1.0f);
        mode_ = int(param(t, b, 2, beat_s));
        period_ = clampf(param(t, b, 3, beat_s), 0.02f, 16.0f);
        env_amt_ = clampf(param(t, b, 4, beat_s), -1.0f, 1.0f) * 5.0f;   // octaves at a full follower
        depth_ = clampf(param(t, b, 5, beat_s), 0.0f, 1.0f) * 4.0f;     // octaves either way
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n,
                 float level) override {
        const float *in[2] = {in_l, in_r};
        float *out[2] = {out_l, out_r};
        for (int at = 0; at < n; at += kChunk) {
            const int m = n - at < kChunk ? n - at : kChunk;
            for (int i = at; i < at + m; i++) {
                const float a = 0.5f * (ed::abs(in_l[i]) + ed::abs(in_r[i]));
                env_ += (a > env_ ? att_ : rel_) * (a - env_);
            }
            phase_ += float(m) / (period_ * rate_);
            if (phase_ >= 1.0f) phase_ -= 1.0f;
            const float oct = depth_ * ed::sin_turns(phase_) + env_amt_ * clampf(env_ * 2.0f, 0.0f, 1.0f);
            const float g = ed::tan_pi(clampf(cut_ * ed::exp2(oct), 20.0f, 0.45f * rate_) / rate_);
            const Coef c1 = coef(g, 1.4142f), c2 = coef(g, k2_);
            for (int c = 0; c < 2; c++)
                for (int i = at; i < at + m; i++) {
                    const float y = tick(s_[c][1], c2, tick(s_[c][0], c1, in[c][i]));
                    out[c][i] += level * y;
                }
        }
    }
    int tail_blocks() const override { return 8; }
    int rings(RingSpan *) const override { return 0; }
    void reset_state() override {
        for (auto &side : s_)
            for (auto &s : side) s = Svf{};
        env_ = 0.0f;
    }
    bool finite() const override { return ok(s_[0][1].ic1) && ok(s_[1][1].ic1) && ok(s_[0][1].ic2) && ok(s_[1][1].ic2); }
    void clear() override { reset_state(); }

private:
    struct Coef {
        float a1, a2, a3, k;
    };
    struct Svf {
        float ic1 = 0.0f, ic2 = 0.0f;
    };
    static Coef coef(float g, float k) {
        const float a1 = ed::reciprocal(1.0f + g * (g + k));
        return {a1, g * a1, g * g * a1, k};
    }
    // The TPT state-variable filter (Zavalishin): one sample, the mode's output.
    float tick(Svf &s, const Coef &c, float x) const {
        const float v3 = x - s.ic2;
        const float v1 = c.a1 * s.ic1 + c.a2 * v3;
        const float v2 = s.ic2 + c.a2 * s.ic1 + c.a3 * v3;
        s.ic1 = 2.0f * v1 - s.ic1;
        s.ic2 = 2.0f * v2 - s.ic2;
        if (mode_ == 0) return v2;
        if (mode_ == 1) return v1;
        return x - c.k * v1 - v2;
    }
    float rate_ = 44100.0f, cut_ = 1000.0f, k2_ = 1.4f, period_ = 2.0f, env_amt_ = 0.0f, depth_ = 0.0f;
    float att_ = 0.0f, rel_ = 0.0f, env_ = 0.0f, phase_ = 0.0f;
    int mode_ = 0;
    Svf s_[2][2];
};

// --- COMP: THRESH RATIO ATTACK RELEASE GAIN SC: feed-forward, stereo-linked, a 6 dB soft knee; SC
// ducks it with the kit's duck (the kick), as a sidechained compressor pumps ---------------------
class CompFx final : public FxEngine {
public:
    bool init(float rate) override { rate_ = rate; return true; }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::comp;
        thresh_ = param(t, b, 0, beat_s);
        slope_ = 1.0f - ed::reciprocal(clampf(param(t, b, 1, beat_s), 1.0f, 20.0f));
        att_ = 1.0f - pole_for_time(clampf(param(t, b, 2, beat_s), 0.0001f, 0.1f), rate_);
        rel_ = 1.0f - pole_for_time(clampf(param(t, b, 3, beat_s), 0.02f, 1.0f), rate_);
        makeup_db_ = param(t, b, 4, beat_s);
        sc_ = clampf(param(t, b, 5, beat_s), 0.0f, 1.0f);
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n,
                 float level) override {
        const float *duck = sidechain != nullptr ? *sidechain : nullptr;
        for (int at = 0; at < n; at += kChunk / 2) {
            const int m = n - at < kChunk / 2 ? n - at : kChunk / 2;
            for (int i = at; i < at + m; i++) {
                const float a = ed::abs(in_l[i]) > ed::abs(in_r[i]) ? ed::abs(in_l[i]) : ed::abs(in_r[i]);
                env_ += (a > env_ ? att_ : rel_) * (a - env_);
            }
            const float over = 6.0206f * ed::log2(env_ + 1.0e-9f) - thresh_;
            float gr = 0.0f;
            if (over >= 3.0f) gr = slope_ * over;
            else if (over > -3.0f) gr = slope_ * (over + 3.0f) * (over + 3.0f) * (1.0f / 12.0f);
            reduction_db_ = gr;
            const float g = ed::exp2((makeup_db_ - gr) * (1.0f / 6.0206f));
            const float step = (g - now_) * (1.0f / float(m));
            for (int i = at; i < at + m; i++) {
                now_ += step;
                const float k = duck != nullptr && sc_ > 0.0f ? now_ * (1.0f - sc_ * duck[i]) : now_;
                out_l[i] += level * k * in_l[i];
                out_r[i] += level * k * in_r[i];
            }
        }
    }
    int tail_blocks() const override { return 2; }
    int rings(RingSpan *) const override { return 0; }
    void reset_state() override {
        env_ = 0.0f;
        now_ = ed::exp2(makeup_db_ * (1.0f / 6.0206f));
    }
    bool finite() const override { return ok(env_) && ok(now_); }
    void clear() override { reset_state(); }
    float reduction_db() const { return reduction_db_; }

private:
    float rate_ = 44100.0f, thresh_ = -18.0f, slope_ = 0.75f, att_ = 0.01f, rel_ = 0.001f, makeup_db_ = 0.0f;
    float sc_ = 0.0f, env_ = 0.0f, now_ = 1.0f, reduction_db_ = 0.0f;
};

}  // namespace

FxEngine *make_insert_fx(FxType type) {
    switch (type) {
        case FxType::flanger:  return new (std::nothrow) FlangerFx;
        case FxType::phaser:   return new (std::nothrow) PhaserFx;
        case FxType::tremolo:  return new (std::nothrow) TremoloFx;
        case FxType::drive:    return new (std::nothrow) DriveFx;
        case FxType::distort:  return new (std::nothrow) DistortFx;
        case FxType::crush:    return new (std::nothrow) CrushFx;
        case FxType::eq:       return new (std::nothrow) EqFx;
        case FxType::autofilt: return new (std::nothrow) AutofiltFx;
        case FxType::comp:     return new (std::nothrow) CompFx;
        default:               return new (std::nothrow) DriveFx;   // not reached: FxPool asks for these only
    }
}

}  // namespace kern::mach
