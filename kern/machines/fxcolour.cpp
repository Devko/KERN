// FX13's effect types (docs/concept/25-effects.md §3, 34-sounds-effects.md): MULTITAP, AMP, HALF,
// VINYL. KERN's own code on enaga's math and biquads; the Force has AIR Amp Sim, Multitap, Half Speed
// and a vinyl effect [V:S30, S31, S32], KERN builds them from delay lines, saturators and filters,
// with nothing of Akai's.
//
//   MULTITAP  TIME FDBK TONE TAPS PATTERN SPREAD   2 to 8 taps over TIME, the last one fed back
//   AMP       GAIN BASS MID TREB CAB CHAR          two preamp stages and a power stage at twice the rate,
//                                                  a tone stack, a cabinet of biquads (processor)
//   HALF      SPEED SIZE TONE WOW FDBK             the signal replayed at 1/2, 1/4, 1/8 speed (processor)
//   VINYL     DUST POPS HISS WOW RUMBLE AGE        a worn record (processor)
//
// Real time: every engine takes its lines from the heap in init() (FxPool::init); nothing allocates
// later.
#include <new>
#include <cmath>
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
float pole_for(float hz, float rate) { return ed::exp2(-9.0647f * hz / rate); }
bool ok(float x) { return x - x == 0.0f; }
// A cubic limiter, flat past +-3: x (27 + x^2) / (27 + 9 x^2) inside.
float soft(float x) {
    x = clampf(x, -3.0f, 3.0f);
    const float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}
int blocks_for(float seconds, float rate) {
    return int(seconds * rate * (1.0f / float(KERN_BLOCK_FRAMES))) + 1;
}
float tail_seconds(float seconds, float feedback) {
    const float repeats = feedback > 0.001f ? -9.9658f * ed::reciprocal(ed::log2(feedback)) : 0.0f;
    return clampf(seconds * (repeats + 1.0f) + 0.05f, 0.05f, Mixer::kMaxTailSeconds);
}
struct OnePole {
    float pole = 0.0f, z = 0.0f;
    float lp(float x) { return z += (1.0f - pole) * (x - z); }
};

// --- MULTITAP: TIME FDBK TONE TAPS PATTERN SPREAD ---------------------------------------------------
//
// The taps sit at fractions of TIME: EVEN (k+1)/N, RIT the gaps growing, ACCEL the gaps shrinking,
// RANDOM a fixed shuffle (the same every time). Each tap is a little quieter than the last and panned
// out from the centre, alternating sides, by SPREAD. The last tap, at TIME, is what goes back into the
// lines, through TONE's low-pass.
class MultitapFx final : public FxEngine {
public:
    static constexpr int kMaxTaps = 8;
    bool init(float rate) override {
        rate_ = rate;
        const uint32_t longest = uint32_t(Mixer::kMaxDelaySeconds * rate) + 8;
        if (!arena_.reserve(2 * Line::floats_for(longest))) return false;
        for (Line &l : line_) l.attach(arena_, longest);
        reset_state();
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool quiet) override {
        const FxType t = FxType::multitap;
        total_ = clampf(param(t, b, 0, beat_s), 0.01f, Mixer::kMaxDelaySeconds);
        fb_ = clampf(param(t, b, 1, beat_s), 0.0f, 0.95f);
        const float tone = clampf(param(t, b, 2, beat_s), 0.0f, 1.0f);
        fb_lp_[0].pole = fb_lp_[1].pole = pole_for(800.0f * ed::exp2(4.3f * tone), rate_);
        n_ = int(clampf(param(t, b, 3, beat_s), 2.0f, float(kMaxTaps)));
        const int pattern = int(param(t, b, 4, beat_s));
        const float spread = clampf(param(t, b, 5, beat_s), 0.0f, 1.0f);
        layout(pattern, spread);
        if (quiet) total_now_ = total_;
        tail_ = blocks_for(tail_seconds(total_, fb_), rate_);
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n,
                 float level) override {
        const float *in[2] = {in_l, in_r};
        float *out[2] = {out_l, out_r};
        const float last_max = float(line_[0].mask) - 6.0f;
        for (int i = 0; i < n; i++) {
            total_now_ += 0.0005f * (total_ - total_now_);   // a new TIME glides (about 45 ms), as a tape's does
            const float span = total_now_ * rate_;
            float sum[2] = {0.0f, 0.0f}, last[2] = {0.0f, 0.0f};
            for (int c = 0; c < 2; c++) {
                for (int k = 0; k < n_; k++) {
                    const float d = clampf(frac_[k] * span, 2.0f, last_max);
                    const float y = line_[c].hermite(d);
                    sum[c] += y * gain_[c][k];
                    if (k == n_ - 1) last[c] = y;
                }
            }
            for (int c = 0; c < 2; c++) {
                line_[c].push(in[c][i] + fb_ * soft(fb_lp_[c].lp(last[c])));
                out[c][i] += level * sum[c];
            }
        }
    }
    int tail_blocks() const override { return tail_; }
    int rings(RingSpan *out) const override { return arena_.rings(out); }
    void reset_state() override {
        fb_lp_[0].z = fb_lp_[1].z = 0.0f;
        total_now_ = total_;
    }
    bool finite() const override { return arena_.finite() && ok(fb_lp_[0].z) && ok(fb_lp_[1].z); }
    void clear() override {
        arena_.zero();
        reset_state();
    }

private:
    void layout(int pattern, float spread) {
        for (int k = 0; k < n_; k++) {
            const float u = float(k + 1) / float(n_);
            float f = u;
            switch (pattern) {
                case 1: f = ed::pow(u, 1.7f); break;                       // RIT: the taps bunch early
                case 2: f = 1.0f - ed::pow(1.0f - u, 1.7f); break;         // ACCEL: the taps bunch late
                case 3: {                                                  // RANDOM: a fixed shuffle
                    static constexpr float kJit[kMaxTaps] = {0.31f, -0.27f, 0.18f, -0.35f, 0.29f, -0.12f, 0.22f, 0.0f};
                    f = u + kJit[k] * (1.0f / float(n_));
                    break;
                }
                default: break;
            }
            frac_[k] = k == n_ - 1 ? 1.0f : clampf(f, 0.02f, 0.98f);
            // Quieter by 1.2 dB a tap; the sum stays near the unit a tap would have.
            const float g = ed::pow(0.87f, float(k)) * (0.9f / (1.0f + 0.12f * float(n_)));
            const float side = (k & 1) ? 1.0f : -1.0f;
            const float pan = spread * side * (0.4f + 0.6f * float(k) / float(n_ - 1));   // -1 .. 1
            const float a = (pan + 1.0f) * 0.125f;   // turns: 0 .. 0.25
            gain_[0][k] = g * 1.4142f * ed::cos_turns(a);
            gain_[1][k] = g * 1.4142f * ed::sin_turns(a);
        }
    }
    Arena arena_;
    Line line_[2];
    OnePole fb_lp_[2];
    float rate_ = 44100.0f, total_ = 0.375f, total_now_ = 0.375f, fb_ = 0.4f;
    int n_ = 4, tail_ = 2;
    float frac_[kMaxTaps] = {};
    float gain_[2][kMaxTaps] = {};
};

// --- AMP: GAIN BASS MID TREB CAB CHAR ---------------------------------------------------------------
//
// A guitar or bass amp as a chain: a high-pass that keeps the low end from flubbing the gain, two
// asymmetric stages with a low-pass between them (CHAR: from one stage to a hard second one), a power
// stage, then a tone stack (a low shelf at 110 Hz, a bell at 650 Hz, a high shelf at 3.2 kHz) and a
// cabinet. The stages run at twice the rate on the band-limited path DISTORT uses.
class AmpFx final : public FxEngine {
public:
    bool init(float rate) override {
        rate_ = rate;
        c1_ = ed::BiquadCoefficients::make(ed::BiquadCoefficients::low_pass, 0.45f * rate, 0.5412f, 2.0f * rate);
        c2_ = ed::BiquadCoefficients::make(ed::BiquadCoefficients::low_pass, 0.45f * rate, 1.3066f, 2.0f * rate);
        inter_pole_ = pole_for(5500.0f, 2.0f * rate);
        pre_hp_ = ed::BiquadCoefficients::make(ed::BiquadCoefficients::high_pass, 70.0f, 0.7071f, rate);
        reset_state();
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::amp;
        using C = ed::BiquadCoefficients;
        gain_ = param(t, b, 0, beat_s);
        const float bass = param(t, b, 1, beat_s), mid = param(t, b, 2, beat_s), treb = param(t, b, 3, beat_s);
        const int cab = int(param(t, b, 4, beat_s));
        const float ch = clampf(param(t, b, 5, beat_s), 0.0f, 1.0f);
        // The second stage adds its gain as the first one drives into it: a low GAIN stays clean at any CHAR.
        stage2_ = 1.0f + 7.0f * ch * clampf((gain_ - 1.0f) * (1.0f / 30.0f), 0.0f, 1.0f);
        bias_ = 0.08f + 0.22f * ch;
        // Saturated, the output stops growing: the makeup falls from unity (clean) to an eighth (driven).
        makeup_ = clampf(ed::reciprocal(1.0f + 0.7f * (gain_ - 1.0f)), 0.12f, 1.0f);
        n_ = 0;
        c_[n_++] = C::make(C::low_shelf, 110.0f, 0.7071f, rate_, bass);
        c_[n_++] = C::make(C::peak, 650.0f, 0.7f, rate_, mid);
        c_[n_++] = C::make(C::high_shelf, 3200.0f, 0.7071f, rate_, treb);
        switch (cab) {
            case 1:   // 1X12: an open-back 12": the 110 Hz body, the 2.5 kHz bite, nothing past 5 kHz
                c_[n_++] = C::make(C::high_pass, 90.0f, 0.8f, rate_);
                c_[n_++] = C::make(C::peak, 110.0f, 1.1f, rate_, 4.0f);
                c_[n_++] = C::make(C::peak, 2500.0f, 1.3f, rate_, 3.0f);
                c_[n_++] = C::make(C::low_pass, 5000.0f, 0.9f, rate_);
                c_[n_++] = C::make(C::low_pass, 5200.0f, 0.7071f, rate_);
                break;
            case 2:   // 4X12: closed, lower, a dip where the speakers beat, a steeper top
                c_[n_++] = C::make(C::high_pass, 75.0f, 0.8f, rate_);
                c_[n_++] = C::make(C::peak, 95.0f, 1.0f, rate_, 4.0f);
                c_[n_++] = C::make(C::peak, 1800.0f, 1.0f, rate_, 2.0f);
                c_[n_++] = C::make(C::peak, 4000.0f, 1.5f, rate_, -3.0f);
                c_[n_++] = C::make(C::low_pass, 4300.0f, 0.9f, rate_);
                c_[n_++] = C::make(C::low_pass, 4400.0f, 0.7071f, rate_);
                break;
            case 3:   // BASS: a 15" and a horn: deep, a scooped middle, a bright top
                c_[n_++] = C::make(C::high_pass, 38.0f, 0.7071f, rate_);
                c_[n_++] = C::make(C::peak, 70.0f, 1.0f, rate_, 2.0f);
                c_[n_++] = C::make(C::peak, 900.0f, 0.8f, rate_, -2.0f);
                c_[n_++] = C::make(C::peak, 2200.0f, 1.2f, rate_, 2.5f);
                c_[n_++] = C::make(C::low_pass, 5800.0f, 0.8f, rate_);
                c_[n_++] = C::make(C::low_pass, 6000.0f, 0.7071f, rate_);
                break;
            default:  // OFF: only the fizz taken off
                c_[n_++] = C::make(C::low_pass, 9000.0f, 0.7071f, rate_);
                break;
        }
        const uint8_t shape = uint8_t(cab);
        if (shape != shape_) reset_state();   // another cabinet: the filters start from rest
        shape_ = shape;
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n,
                 float level) override {
        const float *in[2] = {in_l, in_r};
        float *out[2] = {out_l, out_r};
        const float bias_out = soft(bias_);
        for (int c = 0; c < 2; c++) {
            Os &o = os_[c];
            for (int i = 0; i < n; i++) {
                const float x = pre_[c].step(in[c][i], pre_hp_);
                const float u0 = o.up2.step(o.up1.step(2.0f * x, c1_), c2_);
                const float u1 = o.up2.step(o.up1.step(0.0f, c1_), c2_);
                const float y0 = o.dn2.step(o.dn1.step(stages(o, u0, bias_out), c1_), c2_);
                o.dn2.step(o.dn1.step(stages(o, u1, bias_out), c1_), c2_);
                float y = dc_[c].tick(y0);
                for (int k = 0; k < n_; k++) y = f_[c][k].step(y, c_[k]);
                out[c][i] += level * makeup_ * y;
            }
        }
    }
    int tail_blocks() const override { return 4; }
    int rings(RingSpan *) const override { return 0; }
    void reset_state() override {
        for (int c = 0; c < 2; c++) {
            os_[c] = Os{};
            dc_[c] = Dc{};
            pre_[c].reset();
            for (auto &f : f_[c]) f.reset();
        }
    }
    bool finite() const override { return ok(dc_[0].y1) && ok(dc_[1].y1) && ok(os_[0].lp) && ok(os_[1].lp); }
    void clear() override { reset_state(); }

private:
    struct Os {
        ed::Biquad up1, up2, dn1, dn2;
        float lp = 0.0f;   // the stage 1 / stage 2 low-pass
    };
    struct Dc {
        float x1 = 0.0f, y1 = 0.0f;
        float tick(float x) {
            y1 = x - x1 + 0.9995f * y1;
            x1 = x;
            return y1;
        }
    };
    // Preamp stage 1 (lopsided by BIAS, so even harmonics), the low-pass between, stage 2, the power stage.
    float stages(Os &o, float u, float bias_out) const {
        const float a = soft(gain_ * u + bias_) - bias_out;
        o.lp += (1.0f - inter_pole_) * (a - o.lp);
        const float b = soft(o.lp * stage2_);
        return 0.9f * soft(1.2f * b);
    }
    float rate_ = 44100.0f, gain_ = 8.0f, stage2_ = 2.0f, bias_ = 0.15f, makeup_ = 0.5f, inter_pole_ = 0.5f;
    int n_ = 0;
    uint8_t shape_ = 0xFF;
    ed::BiquadCoefficients c1_{}, c2_{}, pre_hp_{}, c_[9]{};
    Os os_[2];
    Dc dc_[2];
    ed::Biquad pre_[2];
    ed::Biquad f_[2][9];
};

// --- HALF: SPEED SIZE TONE WOW FDBK -----------------------------------------------------------------
//
// The input goes into a ring and is read back by two heads that fall behind it at (1 - speed) a sample
// and a window apart, crossfaded by sin^2, so at 1/2 speed the sound is an octave lower and twice as
// slow in short windows of SIZE (a division of the beat). WOW wobbles the heads; FDBK feeds the output
// back into the ring (the slow copies of slow copies: a smear); TONE is the low-pass a tape would have.
class HalfFx final : public FxEngine {
public:
    bool init(float rate) override {
        rate_ = rate;
        const uint32_t longest = uint32_t(Mixer::kMaxDelaySeconds * rate) + 16;
        if (!arena_.reserve(2 * Line::floats_for(longest))) return false;
        for (Line &l : line_) l.attach(arena_, longest);
        reset_state();
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool quiet) override {
        const FxType t = FxType::half;
        static constexpr float kSpeed[3] = {0.5f, 0.25f, 0.125f};
        const int s = int(param(t, b, 0, beat_s));
        ratio_ = kSpeed[s < 0 ? 0 : (s > 2 ? 2 : s)];
        win_ = clampf(param(t, b, 1, beat_s), 0.04f, 1.9f);
        const float hz = clampf(param(t, b, 2, beat_s), 500.0f, 0.45f * rate_);
        lp_[0].pole = lp_[1].pole = pole_for(hz, rate_);
        wow_ = clampf(param(t, b, 3, beat_s), 0.0f, 1.0f);
        fb_ = clampf(param(t, b, 4, beat_s), 0.0f, 1.0f) * 0.8f;
        if (quiet) win_now_ = win_;
        tail_ = blocks_for(tail_seconds(win_ * (1.0f + 1.0f / (1.0f - ratio_)), fb_), rate_);
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n,
                 float level) override {
        const float *in[2] = {in_l, in_r};
        float *out[2] = {out_l, out_r};
        for (int i = 0; i < n; i++) {
            win_now_ += 0.0008f * (win_ - win_now_);
            const float w = win_now_ * rate_;
            phase_ += (1.0f - ratio_) / w;
            if (phase_ >= 1.0f) phase_ -= 1.0f;
            if (phase_ < 0.0f) phase_ += 1.0f;
            float p2 = phase_ + 0.5f;
            if (p2 >= 1.0f) p2 -= 1.0f;
            wow_phase_ += 0.7f / rate_;
            if (wow_phase_ >= 1.0f) wow_phase_ -= 1.0f;
            const float wob = wow_ * 0.0012f * rate_ * ed::sin_turns(wow_phase_);   // up to 1.2 ms
            const float w1 = 0.5f - 0.5f * ed::cos_turns(phase_), w2 = 0.5f - 0.5f * ed::cos_turns(p2);
            const float top = float(line_[0].mask) - 6.0f;
            const float d1 = clampf(2.0f + phase_ * w + wob, 2.0f, top);
            const float d2 = clampf(2.0f + p2 * w + wob, 2.0f, top);
            for (int c = 0; c < 2; c++) {
                const float y = lp_[c].lp(w1 * line_[c].hermite(d1) + w2 * line_[c].hermite(d2));
                line_[c].push(in[c][i] + fb_ * soft(y));
                out[c][i] += level * y;
            }
        }
    }
    int tail_blocks() const override { return tail_; }
    int rings(RingSpan *out) const override { return arena_.rings(out); }
    void reset_state() override {
        lp_[0].z = lp_[1].z = 0.0f;
        phase_ = 0.0f;
        win_now_ = win_;
    }
    bool finite() const override { return arena_.finite() && ok(lp_[0].z) && ok(lp_[1].z); }
    void clear() override {
        arena_.zero();
        reset_state();
    }

private:
    Arena arena_;
    Line line_[2];
    OnePole lp_[2];
    float rate_ = 44100.0f, ratio_ = 0.5f, win_ = 0.3f, win_now_ = 0.3f, wow_ = 0.0f, fb_ = 0.0f;
    float phase_ = 0.0f, wow_phase_ = 0.0f;
    int tail_ = 8;
};

// --- VINYL: DUST POPS HISS WOW RUMBLE AGE -----------------------------------------------------------
//
// The record turns at 33 1/3 rpm (0.556 Hz). WOW moves the pitch with the turn (a slightly off-centre
// hole: the fundamental and its second harmonic). DUST is the ticks of a few hundred scratches a second
// at the top, most small and a few loud; POPS are the big ones, with one scratch that returns every turn.
// HISS is a pink-ish noise, RUMBLE the motor under 40 Hz. AGE takes the record's band off: the top, the
// low end of the sides (a groove carries its bass in the middle), and a little saturation.
class VinylFx final : public FxEngine {
public:
    bool init(float rate) override {
        rate_ = rate;
        if (!arena_.reserve(2 * Line::floats_for(256))) return false;
        for (Line &l : line_) l.attach(arena_, 256);
        reset_state();
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::vinyl;
        using C = ed::BiquadCoefficients;
        dust_ = clampf(param(t, b, 0, beat_s), 0.0f, 1.0f);
        pops_ = clampf(param(t, b, 1, beat_s), 0.0f, 1.0f);
        hiss_ = clampf(param(t, b, 2, beat_s), 0.0f, 1.0f);
        wow_ = clampf(param(t, b, 3, beat_s), 0.0f, 1.0f);
        rumble_ = clampf(param(t, b, 4, beat_s), 0.0f, 1.0f);
        age_ = clampf(param(t, b, 5, beat_s), 0.0f, 1.0f);
        top_ = C::make(C::low_pass, clampf(16000.0f * ed::exp2(-2.2f * age_), 1000.0f, 0.45f * rate_), 0.7071f, rate_);
        side_ = C::make(C::high_pass, 20.0f + 150.0f * age_, 0.7071f, rate_);
        hiss_lp_.pole = pole_for(2500.0f + 3000.0f * age_, rate_);
        rumble_lp_.pole = pole_for(38.0f, rate_);
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n,
                 float level) override {
        const float *in[2] = {in_l, in_r};
        float *out[2] = {out_l, out_r};
        const float a_wow = wow_ * 0.0011f * rate_;   // up to 1.1 ms: +-0.4 % of pitch at the turn's rate
        const float tick_p = dust_ * dust_ * 300.0f / rate_;
        const float pop_p = pops_ * 1.5f / rate_;
        for (int i = 0; i < n; i++) {
            turn_ += 0.5556f / rate_;
            const bool wrapped = turn_ >= 1.0f;
            if (wrapped) {
                turn_ -= 1.0f;
                // The scratch comes back at the same place each turn, and moves to a new one every sixteenth.
                if ((++turns_ & 15u) == 0) {
                    scratch_at_ = 0.05f + 0.9f * rng_.unipolar();
                    scratch_sign_ = rng_.next() & 1u ? 1.0f : -1.0f;
                }
            }
            if (pops_ > 0.0f && turn_ >= scratch_at_ && !scratch_done_) {
                scratch_done_ = true;
                pop_ += scratch_sign_ * pops_ * 0.35f;
                cs_ += scratch_sign_ * pops_ * 0.12f;
            }
            if (wrapped) scratch_done_ = false;
            const float wob = a_wow * (ed::sin_turns(turn_) + 0.4f * ed::sin_turns(2.0f * turn_ + 0.3f));
            const float d = 24.0f + wob;
            float s[2];
            for (int c = 0; c < 2; c++) {
                const float y = line_[c].hermite(d);
                line_[c].push(in[c][i]);
                s[c] = y;
            }
            // The groove's band: the sides lose their low end, the whole loses its top, a little saturation.
            const float m = 0.5f * (s[0] + s[1]);
            const float sd = side_f_.step(0.5f * (s[0] - s[1]), side_);
            const float sat = 1.0f + 0.8f * age_;
            float l = top_f_[0].step(soft(sat * (m + sd)) * (1.0f / sat), top_);
            float r = top_f_[1].step(soft(sat * (m - sd)) * (1.0f / sat), top_);
            // The ticks: an impulse through a short decay, differentiated: a few samples of high frequency.
            float tick = 0.0f;
            if (tick_p > 0.0f && rng_.unipolar() < tick_p) {
                const float big = -ed::log2(1.0f - 0.999f * rng_.unipolar()) * 0.693f;   // exponential, mean 1
                cs_ += (rng_.next() & 1u ? 1.0f : -1.0f) * 0.01f * (0.3f + big * big);
            }
            if (pop_p > 0.0f && rng_.unipolar() < pop_p) {
                pop_ += (rng_.next() & 1u ? 1.0f : -1.0f) * (0.05f + 0.25f * rng_.unipolar());
                cs_ += (rng_.next() & 1u ? 1.0f : -1.0f) * 0.04f;
            }
            tick = cs_ - cs_prev_;
            cs_prev_ = cs_;
            cs_ *= 0.62f;
            const float thump = pop_ * 0.7f;
            pop_ *= 0.9965f;
            const float w = rng_.bipolar();
            const float hiss = hiss_ * 0.03f * hiss_lp_.lp(w) * 2.2f;
            const float rum = rumble_ * 0.5f * rumble_lp_.lp(rng_.bipolar());
            const float shared = tick + thump + hiss * 0.6f + rum;
            l += shared + hiss * 0.4f * rng_.bipolar();
            r += shared + hiss * 0.4f * rng_.bipolar();
            out[0][i] += level * l;
            out[1][i] += level * r;
        }
    }
    int tail_blocks() const override { return 4; }
    int rings(RingSpan *out) const override { return arena_.rings(out); }
    void reset_state() override {
        turn_ = 0.0f;
        scratch_at_ = 0.37f;
        scratch_done_ = false;
        cs_ = cs_prev_ = pop_ = 0.0f;
        hiss_lp_.z = rumble_lp_.z = 0.0f;
        for (auto &f : top_f_) f.reset();
        side_f_.reset();
    }
    bool finite() const override { return arena_.finite() && ok(hiss_lp_.z) && ok(rumble_lp_.z) && ok(pop_); }
    void clear() override {
        arena_.zero();
        reset_state();
    }

private:
    Arena arena_;
    Line line_[2];
    ed::Random rng_{0x9E3779B9u};
    ed::BiquadCoefficients top_{}, side_{};
    ed::Biquad top_f_[2], side_f_;
    OnePole hiss_lp_, rumble_lp_;
    float rate_ = 44100.0f, dust_ = 0.5f, pops_ = 0.3f, hiss_ = 0.3f, wow_ = 0.3f, rumble_ = 0.3f, age_ = 0.5f;
    float turn_ = 0.0f, scratch_at_ = 0.37f, scratch_sign_ = 1.0f;
    bool scratch_done_ = false;
    uint32_t turns_ = 0;
    float cs_ = 0.0f, cs_prev_ = 0.0f, pop_ = 0.0f;
};

}  // namespace

FxEngine *make_colour_fx(FxType type) {
    switch (type) {
        case FxType::multitap: return new (std::nothrow) MultitapFx;
        case FxType::amp:      return new (std::nothrow) AmpFx;
        case FxType::half:     return new (std::nothrow) HalfFx;
        case FxType::vinyl:    return new (std::nothrow) VinylFx;
        default:               return new (std::nothrow) AmpFx;   // not reached: FxPool asks for these only
    }
}

}  // namespace kern::mach
