// FX9's phase 2 effect types (docs/concept/25-effects.md §3, 40-effects-backlog.md): DUB, REVERSE, ROOM,
// SPRING, GATED, TAPE SAT, COMB, GATE, TRANSIENT, RING, SHIFT, STUTTER, GRAIN. KERN's own code on
// enaga's math and biquads; the topologies are textbook ones (a Schroeder room, a dispersive spring
// loop, Niemitalo's published Hilbert allpass pair for the shifter, Hann-windowed grains) and nothing
// comes from outside the tree [A91].
//
//   DUB       TIME FDBK TONE DRIVE MOD SPRING   ping-pong echo, band-limited saturating loop that sings
//   REVERSE   TIME FDBK TONE WIDTH              the last TIME played backwards, two crossfaded heads
//   ROOM      DECAY PRE TONE SIZE ER WIDTH      early reflections and six damped combs a side
//   SPRING    DECAY TONE TENSION DRIP WIDTH     a loop through a chain of allpasses: the chirp
//   GATED     HOLD CLOSE THRESH SIZE TONE WIDTH the room's tail held, then cut
//   TAPE SAT  DRIVE TONE BUMP FLUTTER           (processor)
//   COMB      NOTE FDBK TONE SPREAD             a tuned comb (processor)
//   GATE      THRESH RELEASE PAT RATE DEPTH SMOOTH   a gate, or 8 sixteen-step trance patterns (processor)
//   TRANSIENT ATTACK SUSTAIN SPEED GAIN         (processor)
//   RING      FREQ SHAPE TONE DRIFT             (processor)
//   SHIFT     SHIFT FDBK TONE SPREAD            single-sideband frequency shifter (processor)
//   STUTTER   RATE REPEATS GATE DECAY PITCH     a slice caught, then repeated (processor)
//   GRAIN     SIZE DENSITY PITCH SPREAD TIME FDBK   a grain delay and pitch shifter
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

bool gate_step(int pattern, int step) {
    static constexpr const char *patterns[] = {
        "x.x.x.x.x.x.x.x.", "xxx.xxx.xxx.xxx.", "x..x..x..x..x...", "..x...x...x...x.",
        "xx.xx.xx.xx.xx.x", "x.xxx.x.x.xxx.x.", "xxxxxxx.xxxxxxx.", "x...x...x.x.x..x"};
    return patterns[(pattern - 1) & 7][step & 15] == 'x';
}

namespace {

constexpr float kDelayMax = 2.0f;   // the longest line, seconds
constexpr int kChunk = 16;

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
float param(FxType t, const uint8_t *b, int i, float beat_s) {
    return fx_param_value(fx_desc(t).field[i], b[i], beat_s);
}
float pole_for(float hz, float rate) { return ed::exp2(-9.0647f * clampf(hz, 5.0f, 0.45f * rate) / rate); }
float pole_for_time(float seconds, float rate) { return ed::exp2(-1.4427f / (seconds * rate)); }
bool ok(float x) { return x - x == 0.0f; }
float soft(float x) {
    x = clampf(x, -3.0f, 3.0f);
    const float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}
int blocks_for(float seconds, float rate) {
    return int(seconds * rate * (1.0f / float(KERN_BLOCK_FRAMES))) + 1;
}
float tail_seconds(float seconds, float feedback) {
    const float repeats = feedback > 0.001f ? -9.9658f * ed::reciprocal(ed::log2(feedback < 0.999f ? feedback : 0.999f)) : 0.0f;
    return clampf(seconds * (repeats + 1.0f) + 0.05f, 0.05f, Mixer::kMaxTailSeconds);
}
struct OnePole {
    float pole = 0.0f, z = 0.0f;
    float lp(float x) { return z += (1.0f - pole) * (x - z); }
};
// A first-order allpass: y = -a x + x1 + a y1.
struct Ap1 {
    float x1 = 0.0f, y1 = 0.0f;
    float tick(float x, float a) {
        const float y = -a * x + x1 + a * y1;
        x1 = x;
        y1 = y;
        return y;
    }
};

// Reads of a Line the engines share: the lines are the ones declared in fxdsp.hpp (Line::hermite needs d >= 2).
float safe_d(float d, const Line &l) { return clampf(d, 2.0f, float(l.mask) - 6.0f); }

// --- DUB: TIME FDBK TONE DRIVE MOD SPRING ----------------------------------------------------------
class DubFx final : public FxEngine {
public:
    bool init(float rate) override {
        rate_ = rate;
        const uint32_t longest = uint32_t((kDelayMax + 0.1f) * rate) + 8;
        if (!arena_.reserve(2 * Line::floats_for(longest))) return false;
        for (Line &l : line_) l.attach(arena_, longest);
        reset_state();
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool quiet) override {
        const FxType t = FxType::dub;
        time_ = clampf(param(t, b, 0, beat_s), 0.02f, kDelayMax);
        fb_ = clampf(param(t, b, 1, beat_s), 0.0f, 1.05f);
        const float hz = clampf(param(t, b, 2, beat_s), 400.0f, 9000.0f);
        for (int c = 0; c < 2; c++) lp_[c].pole = pole_for(hz, rate_);
        drive_ = 1.0f + 5.0f * clampf(param(t, b, 3, beat_s), 0.0f, 1.0f);
        mod_ = clampf(param(t, b, 4, beat_s), 0.0f, 1.0f) * 0.004f * rate_;
        spring_ = clampf(param(t, b, 5, beat_s), 0.0f, 1.0f);
        if (quiet) time_now_ = time_;
        tail_ = blocks_for(tail_seconds(time_, fb_ > 1.0f ? 0.97f : fb_), rate_);
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n, float level) override {
        const float hp_k = 1.0f - pole_for(110.0f, rate_);
        for (int i = 0; i < n; i++) {
            time_now_ += 0.0005f * (time_ - time_now_);
            phase_ += 0.55f / rate_;
            if (phase_ >= 1.0f) phase_ -= 1.0f;
            const float wob = mod_ * ed::sin_turns(phase_);
            const float d = safe_d(time_now_ * rate_ + wob, line_[0]);
            const float tap[2] = {line_[0].hermite(d), line_[1].hermite(safe_d(d + 0.37f * mod_, line_[1]))};
            // The loop crosses over (ping-pong): what the left tap carries goes to the right line.
            float back[2];
            for (int c = 0; c < 2; c++) {
                float x = tap[1 - c];
                x -= hp_z_[c] += hp_k * (x - hp_z_[c]);   // the low cut: bass does not pile up
                x = lp_[c].lp(lp_[c].lp(x));
                if (spring_ > 0.0f) {
                    float s = x;
                    for (Ap1 &a : ap_[c]) s = a.tick(s, 0.68f);
                    x += spring_ * (s - x);
                }
                back[c] = soft(drive_ * x) * ed::rsqrt(drive_);
            }
            const float mono = 0.5f * (in_l[i] + in_r[i]);
            line_[0].push(mono + fb_ * back[0]);
            line_[1].push(fb_ * back[1]);
            out_l[i] += level * tap[0];
            out_r[i] += level * tap[1];
        }
    }
    int tail_blocks() const override { return tail_; }
    int rings(RingSpan *out) const override { return arena_.rings(out); }
    void reset_state() override {
        for (int c = 0; c < 2; c++) {
            lp_[c].z = hp_z_[c] = 0.0f;
            for (Ap1 &a : ap_[c]) a = Ap1{};
        }
        time_now_ = time_;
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
    Ap1 ap_[2][4];
    float hp_z_[2] = {0, 0};
    float rate_ = 44100.0f, time_ = 0.3f, time_now_ = 0.3f, fb_ = 0.5f, drive_ = 2.0f, mod_ = 0.0f, spring_ = 0.0f;
    float phase_ = 0.0f;
    int tail_ = 1;
};

// --- REVERSE: TIME FDBK TONE WIDTH -----------------------------------------------------------------
//
// Two read heads a half cycle apart, each going back through the line twice as fast as the write goes
// forward, so the sound is played backwards at its own speed; each fades in and out on a sine squared
// (the two always add to one). The right channel's heads lag by WIDTH x a quarter cycle.
class ReverseFx final : public FxEngine {
public:
    bool init(float rate) override {
        rate_ = rate;
        const uint32_t longest = uint32_t((kDelayMax + 0.1f) * rate) + 8;
        if (!arena_.reserve(2 * Line::floats_for(longest))) return false;
        for (Line &l : line_) l.attach(arena_, longest);
        reset_state();
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::reverse_delay;
        len_ = clampf(param(t, b, 0, beat_s), 0.05f, 0.95f);
        fb_ = clampf(param(t, b, 1, beat_s), 0.0f, 0.9f);
        const float hz = clampf(param(t, b, 2, beat_s), 500.0f, 18000.0f);
        for (int c = 0; c < 2; c++) lp_[c].pole = pole_for(hz, rate_);
        width_ = clampf(param(t, b, 3, beat_s), 0.0f, 1.0f);
        tail_ = blocks_for(tail_seconds(2.0f * len_, fb_), rate_);
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n, float level) override {
        const float *in[2] = {in_l, in_r};
        float *out[2] = {out_l, out_r};
        const float span = len_ * rate_;
        const float step = 1.0f / span;
        for (int i = 0; i < n; i++) {
            phase_ += step;
            if (phase_ >= 1.0f) phase_ -= 1.0f;
            for (int c = 0; c < 2; c++) {
                float y = 0.0f;
                for (int h = 0; h < 2; h++) {
                    float ph = phase_ + 0.5f * float(h) + (c ? 0.25f * width_ : 0.0f);
                    ph -= float(int(ph));
                    const float w = ed::sin_turns(0.5f * ph);
                    y += w * w * line_[c].hermite(safe_d(2.0f * ph * span + 2.0f, line_[c]));
                }
                line_[c].push(in[c][i] + fb_ * soft(lp_[c].lp(y)));
                out[c][i] += level * y;
            }
        }
    }
    int tail_blocks() const override { return tail_; }
    int rings(RingSpan *out) const override { return arena_.rings(out); }
    void reset_state() override {
        lp_[0].z = lp_[1].z = 0.0f;
        phase_ = 0.0f;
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
    float rate_ = 44100.0f, len_ = 0.3f, fb_ = 0.3f, width_ = 1.0f, phase_ = 0.0f;
    int tail_ = 1;
};

// --- the room's core (ROOM and GATED) --------------------------------------------------------------
//
// Mono in (pre-delayed), stereo out: early reflections from a tapped line, and six damped feedback
// combs a side into two series allpasses. The combs' lengths are mutually awkward (a few tens of
// milliseconds) and scale with SIZE; their feedback follows the decay asked for (RT60) and their
// damping low-pass is TONE.
class RoomCore {
public:
    static constexpr int kCombs = 6, kAps = 2, kTaps = 6;
    static std::size_t floats(float rate) {
        std::size_t n = PreDelay::floats(rate);
        for (int c = 0; c < 2; c++) {
            for (int k = 0; k < kCombs; k++) n += Line::floats_for(uint32_t(0.075f * rate));
            for (int k = 0; k < kAps; k++) n += Line::floats_for(uint32_t(0.014f * rate));
            n += Line::floats_for(uint32_t(0.07f * rate));
        }
        return n;
    }
    void attach(Arena &a, float rate) {
        rate_ = rate;
        pre_.attach(a, rate);
        for (int c = 0; c < 2; c++) {
            for (int k = 0; k < kCombs; k++) comb_[c][k].attach(a, uint32_t(0.075f * rate));
            for (int k = 0; k < kAps; k++) ap_[c][k].attach(a, uint32_t(0.014f * rate));
            er_[c].attach(a, uint32_t(0.07f * rate));
        }
        reset();
    }
    // decay: RT60 in seconds; damp_hz the combs' low-pass; size 0..1; er 0..1; width 0..1.
    void set(float decay, float pre_s, float damp_hz, float size, float er, float width) {
        static constexpr float kCombMs[kCombs] = {21.3f, 24.7f, 28.1f, 31.9f, 35.3f, 38.9f};
        static constexpr float kApMs[kAps] = {5.1f, 1.7f};
        const float scale = 0.55f + 0.95f * size;
        pre_.set(pre_s, rate_);
        for (int c = 0; c < 2; c++) {
            for (int k = 0; k < kCombs; k++) {
                const float ms = kCombMs[k] * scale * (c ? 1.037f : 1.0f);
                len_[c][k] = clampf(ms * 0.001f * rate_, 8.0f, float(comb_[c][k].mask) - 4.0f);
                g_[c][k] = ed::exp2(-9.9658f * len_[c][k] / (clampf(decay, 0.1f, 60.0f) * rate_));
                damp_[c][k].pole = pole_for(damp_hz, rate_);
            }
            for (int k = 0; k < kAps; k++) ap_d_[c][k] = int(kApMs[k] * 0.001f * rate_ * (c ? 1.07f : 1.0f));
        }
        er_gain_ = er * 0.7f;
        er_scale_ = 0.6f + 0.8f * size;
        width_ = width;
    }
    // Writes (does not add) the wet into wl / wr.
    void process(const float *in, float *wl, float *wr, int n) {
        static constexpr float kTapL[kTaps] = {5.3f, 10.1f, 16.7f, 22.9f, 30.3f, 37.7f};
        static constexpr float kTapR[kTaps] = {7.1f, 12.9f, 19.3f, 26.7f, 33.1f, 41.9f};
        static constexpr float kTapG[kTaps] = {0.9f, -0.75f, 0.6f, -0.5f, 0.4f, -0.32f};
        for (int i = 0; i < n; i++) {
            const float x = pre_.tick(in[i]);
            float early[2], late[2];
            for (int c = 0; c < 2; c++) {
                early[c] = 0.0f;
                const float *taps = c ? kTapR : kTapL;
                for (int k = 0; k < kTaps; k++) {
                    const int d = int(taps[k] * er_scale_ * 0.001f * rate_);
                    early[c] += kTapG[k] * er_[c].at(d < 2 ? 2 : d);
                }
                er_[c].push(x);
                float s = 0.0f;
                for (int k = 0; k < kCombs; k++) {
                    Line &l = comb_[c][k];
                    const float y = damp_[c][k].lp(l.linear(len_[c][k]));
                    l.push(0.22f * x + g_[c][k] * y);
                    s += y;
                }
                for (int k = 0; k < kAps; k++) s = allpass(ap_[c][k], ap_d_[c][k] < 2 ? 2 : ap_d_[c][k], 0.5f, s);
                late[c] = 0.5f * s;
            }
            const float l = er_gain_ * early[0] + late[0], r = er_gain_ * early[1] + late[1];
            const float m = 0.5f * (l + r), s = 0.5f * (l - r) * width_;
            wl[i] = m + s;
            wr[i] = m - s;
        }
    }
    void reset() {
        for (int c = 0; c < 2; c++)
            for (int k = 0; k < kCombs; k++) damp_[c][k].z = 0.0f;
    }
    bool finite() const {
        for (int c = 0; c < 2; c++)
            for (int k = 0; k < kCombs; k++)
                if (!ok(damp_[c][k].z)) return false;
        return true;
    }

private:
    PreDelay pre_;
    Line comb_[2][kCombs], ap_[2][kAps], er_[2];
    OnePole damp_[2][kCombs];
    float len_[2][kCombs] = {}, g_[2][kCombs] = {};
    int ap_d_[2][kAps] = {};
    float rate_ = 44100.0f, er_gain_ = 0.4f, er_scale_ = 1.0f, width_ = 1.0f;
};

class RoomFx final : public FxEngine {
public:
    bool init(float rate) override {
        rate_ = rate;
        if (!arena_.reserve(RoomCore::floats(rate))) return false;
        core_.attach(arena_, rate);
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::room;
        decay_ = clampf(param(t, b, 0, beat_s), 0.1f, 20.0f);
        core_.set(decay_, param(t, b, 1, beat_s), clampf(param(t, b, 2, beat_s), 500.0f, 18000.0f),
                  clampf(param(t, b, 3, beat_s), 0.0f, 1.0f), clampf(param(t, b, 4, beat_s), 0.0f, 1.0f),
                  clampf(param(t, b, 5, beat_s), 0.0f, 1.0f));
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n, float level) override {
        for (int i = 0; i < n; i++) mono_[i] = 0.5f * (in_l[i] + in_r[i]);
        core_.process(mono_, wl_, wr_, n);
        for (int i = 0; i < n; i++) {
            out_l[i] += level * 1.3f * wl_[i];
            out_r[i] += level * 1.3f * wr_[i];
        }
    }
    int tail_blocks() const override { return blocks_for(decay_ * 1.2f + 0.3f, rate_); }
    int rings(RingSpan *out) const override { return arena_.rings(out); }
    void reset_state() override { core_.reset(); }
    bool finite() const override { return arena_.finite() && core_.finite(); }
    void clear() override {
        arena_.zero();
        core_.reset();
    }

private:
    Arena arena_;
    RoomCore core_;
    float rate_ = 44100.0f, decay_ = 1.0f;
    float mono_[FxUnit::kMaxFrames] = {}, wl_[FxUnit::kMaxFrames] = {}, wr_[FxUnit::kMaxFrames] = {};
};

// --- GATED: HOLD CLOSE THRESH SIZE TONE WIDTH -------------------------------------------------------
class GatedFx final : public FxEngine {
public:
    bool init(float rate) override {
        rate_ = rate;
        if (!arena_.reserve(RoomCore::floats(rate))) return false;
        core_.attach(arena_, rate);
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::gated;
        hold_ = clampf(param(t, b, 0, beat_s), 0.02f, 1.0f);
        close_ = clampf(param(t, b, 1, beat_s), 0.005f, 1.0f);
        thresh_ = ed::db_to_gain(clampf(param(t, b, 2, beat_s), -48.0f, 0.0f));
        // A dense, long tail under the gate: the gate is what shapes it.
        core_.set(2.2f, 0.0f, clampf(param(t, b, 4, beat_s), 500.0f, 18000.0f), clampf(param(t, b, 3, beat_s), 0.0f, 1.0f),
                  0.6f, clampf(param(t, b, 5, beat_s), 0.0f, 1.0f));
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n, float level) override {
        for (int i = 0; i < n; i++) mono_[i] = 0.5f * (in_l[i] + in_r[i]);
        core_.process(mono_, wl_, wr_, n);
        const float att = 0.02f, rel = 1.0f - pole_for_time(0.03f, rate_);
        for (int i = 0; i < n; i++) {
            const float a = ed::abs(in_l[i]) > ed::abs(in_r[i]) ? ed::abs(in_l[i]) : ed::abs(in_r[i]);
            env_ += (a > env_ ? att : rel) * (a - env_);
            if (env_ > thresh_ && env_ > 1.0e-5f) hold_n_ = int(hold_ * rate_);
            if (hold_n_ > 0) {
                hold_n_--;
                gate_ = 1.0f;
            } else {
                gate_ -= 1.0f / (close_ * rate_);
                if (gate_ < 0.0f) gate_ = 0.0f;
            }
            const float g = gate_ * gate_;
            out_l[i] += level * g * wl_[i];
            out_r[i] += level * g * wr_[i];
        }
    }
    int tail_blocks() const override { return blocks_for(hold_ + close_ + 0.1f, rate_); }
    int rings(RingSpan *out) const override { return arena_.rings(out); }
    void reset_state() override {
        core_.reset();
        env_ = gate_ = 0.0f;
        hold_n_ = 0;
    }
    bool finite() const override { return arena_.finite() && core_.finite() && ok(env_); }
    void clear() override {
        arena_.zero();
        reset_state();
    }

private:
    Arena arena_;
    RoomCore core_;
    float rate_ = 44100.0f, hold_ = 0.3f, close_ = 0.04f, thresh_ = 0.03f, env_ = 0.0f, gate_ = 0.0f;
    int hold_n_ = 0;
    float mono_[FxUnit::kMaxFrames] = {}, wl_[FxUnit::kMaxFrames] = {}, wr_[FxUnit::kMaxFrames] = {};
};

// --- SPRING: DECAY TONE TENSION DRIP WIDTH ----------------------------------------------------------
//
// A loop (the spring's length, 22 to 60 ms, TENSION shorter) through a chain of 12 first-order
// allpasses: they delay low frequencies more than high ones, which is the chirp of a struck spring.
// DRIP is how strongly (the allpasses' coefficient). Soft saturation in the loop keeps a hard hit round.
class SpringFx final : public FxEngine {
public:
    static constexpr int kStages = 12;
    bool init(float rate) override {
        rate_ = rate;
        const uint32_t longest = uint32_t(0.08f * rate);
        if (!arena_.reserve(2 * Line::floats_for(longest))) return false;
        for (Line &l : line_) l.attach(arena_, longest);
        reset_state();
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::spring;
        decay_ = clampf(param(t, b, 0, beat_s), 0.2f, 20.0f);
        const float hz = clampf(param(t, b, 1, beat_s), 500.0f, 12000.0f);
        for (int c = 0; c < 2; c++) lp_[c].pole = pole_for(hz, rate_);
        const float tension = clampf(param(t, b, 2, beat_s), 0.0f, 1.0f);
        loop_s_ = 0.060f - 0.038f * tension;
        a_ = 0.45f + 0.47f * clampf(param(t, b, 3, beat_s), 0.0f, 1.0f);
        width_ = clampf(param(t, b, 4, beat_s), 0.0f, 1.0f);
        for (int c = 0; c < 2; c++) {
            const float s = loop_s_ * (c ? 1.13f : 1.0f);
            d_[c] = clampf(s * rate_, 16.0f, float(line_[c].mask) - 4.0f);
            g_[c] = ed::exp2(-9.9658f * s / decay_);
        }
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n, float level) override {
        const float hp_k = 1.0f - pole_for(120.0f, rate_);
        for (int i = 0; i < n; i++) {
            const float mono = 0.25f * (in_l[i] + in_r[i]);
            float y[2];
            for (int c = 0; c < 2; c++) {
                float x = line_[c].linear(d_[c]);
                for (int k = 0; k < kStages; k++) x = ap_[c][k].tick(x, a_);
                x = lp_[c].lp(x);
                x -= hp_z_[c] += hp_k * (x - hp_z_[c]);
                y[c] = x;
                line_[c].push(soft(mono + g_[c] * x));
            }
            const float m = 0.5f * (y[0] + y[1]), s = 0.5f * (y[0] - y[1]) * width_;
            out_l[i] += level * 1.8f * (m + s);
            out_r[i] += level * 1.8f * (m - s);
        }
    }
    int tail_blocks() const override { return blocks_for(decay_ * 1.1f + 0.2f, rate_); }
    int rings(RingSpan *out) const override { return arena_.rings(out); }
    void reset_state() override {
        for (int c = 0; c < 2; c++) {
            lp_[c].z = hp_z_[c] = 0.0f;
            for (Ap1 &a : ap_[c]) a = Ap1{};
        }
    }
    bool finite() const override { return arena_.finite() && ok(lp_[0].z) && ok(lp_[1].z) && ok(ap_[0][0].y1); }
    void clear() override {
        arena_.zero();
        reset_state();
    }

private:
    Arena arena_;
    Line line_[2];
    OnePole lp_[2];
    Ap1 ap_[2][kStages];
    float hp_z_[2] = {0, 0};
    float rate_ = 44100.0f, decay_ = 2.0f, loop_s_ = 0.04f, a_ = 0.7f, width_ = 1.0f;
    float d_[2] = {1500.0f, 1700.0f}, g_[2] = {0.8f, 0.8f};
};

// --- TAPE SAT: DRIVE TONE BUMP FLUTTER ----------------------------------------------------------------
class TapeSatFx final : public FxEngine {
public:
    bool init(float rate) override {
        rate_ = rate;
        if (!arena_.reserve(2 * Line::floats_for(256))) return false;
        for (Line &l : line_) l.attach(arena_, 256);
        reset_state();
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::tape_sat;
        using C = ed::BiquadCoefficients;
        gain_ = 1.0f + 7.0f * clampf(param(t, b, 0, beat_s), 0.0f, 1.0f);
        makeup_ = 1.0f / (0.55f + 0.45f * gain_ * 0.5f);
        makeup_ = makeup_ > 1.0f ? 1.0f : makeup_;
        const float hz = clampf(param(t, b, 1, beat_s), 800.0f, 18000.0f);
        for (int c = 0; c < 2; c++) lp_[c].pole = pole_for(hz, rate_);
        bump_ = C::make(C::low_shelf, 90.0f, 0.8f, rate_, 6.0f * clampf(param(t, b, 2, beat_s), 0.0f, 1.0f));
        flutter_ = 14.0f * clampf(param(t, b, 3, beat_s), 0.0f, 1.0f);
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n, float level) override {
        const float *in[2] = {in_l, in_r};
        float *out[2] = {out_l, out_r};
        for (int i = 0; i < n; i++) {
            p1_ += 0.9f / rate_;
            p2_ += 6.3f / rate_;
            if (p1_ >= 1.0f) p1_ -= 1.0f;
            if (p2_ >= 1.0f) p2_ -= 1.0f;
            const float wobn = 0.5f * (ed::sin_turns(p1_) + 0.35f * ed::sin_turns(p2_));
            for (int c = 0; c < 2; c++) {
                float x = bump_f_[c].step(in[c][i], bump_);
                // An asymmetric curve: a little even harmonic, as a biased head makes.
                float y = soft(gain_ * x + 0.036f * gain_) - soft(0.036f * gain_);
                dc_[c] += 0.0005f * (y - dc_[c]);
                y = (y - dc_[c]) * makeup_;
                y = lp_[c].lp(lp_[c].lp(y));
                // FLUTTER: a short delay wandering a few samples (none at 0: no latency).
                const float o = flutter_ > 0.0f ? line_[c].hermite(2.0f + flutter_ * (1.0f + wobn)) : y;
                line_[c].push(y);
                out[c][i] += level * o;
            }
        }
    }
    int tail_blocks() const override { return 2; }
    int rings(RingSpan *out) const override { return arena_.rings(out); }
    void reset_state() override {
        for (int c = 0; c < 2; c++) {
            lp_[c].z = dc_[c] = 0.0f;
            bump_f_[c].reset();
        }
    }
    bool finite() const override { return arena_.finite() && ok(lp_[0].z) && ok(dc_[0]); }
    void clear() override {
        arena_.zero();
        reset_state();
    }

private:
    Arena arena_;
    Line line_[2];
    OnePole lp_[2];
    ed::Biquad bump_f_[2];
    ed::BiquadCoefficients bump_{};
    float rate_ = 44100.0f, gain_ = 2.0f, makeup_ = 0.6f, flutter_ = 0.0f, p1_ = 0.0f, p2_ = 0.0f;
    float dc_[2] = {0, 0};
};

// --- COMB: NOTE FDBK TONE SPREAD -----------------------------------------------------------------------
class CombFx final : public FxEngine {
public:
    bool init(float rate) override {
        rate_ = rate;
        if (!arena_.reserve(2 * Line::floats_for(uint32_t(rate / 60.0f) + 8))) return false;
        for (Line &l : line_) l.attach(arena_, uint32_t(rate / 60.0f) + 8);
        reset_state();
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::comb;
        const float note = param(t, b, 0, beat_s);   // a MIDI note, C2 to C7
        const float f0 = 440.0f * ed::exp2((note - 69.0f) * (1.0f / 12.0f));
        fb_ = clampf(param(t, b, 1, beat_s), -1.0f, 1.0f) * 0.97f;
        const float hz = clampf(param(t, b, 2, beat_s), 800.0f, 18000.0f);
        const float spread = clampf(param(t, b, 3, beat_s), 0.0f, 1.0f);
        d_[0] = clampf(rate_ / f0, 2.0f, float(line_[0].mask) - 4.0f);
        d_[1] = clampf(rate_ / (f0 * ed::exp2(spread * 50.0f * (1.0f / 1200.0f))), 2.0f, float(line_[1].mask) - 4.0f);
        for (int c = 0; c < 2; c++) lp_[c].pole = pole_for(hz, rate_);
        tail_ = blocks_for(tail_seconds(1.0f / f0, ed::abs(fb_)), rate_);
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n, float level) override {
        const float *in[2] = {in_l, in_r};
        float *out[2] = {out_l, out_r};
        const float norm = 1.0f - 0.6f * ed::abs(fb_);
        for (int c = 0; c < 2; c++)
            for (int i = 0; i < n; i++) {
                const float y = in[c][i] + fb_ * soft(lp_[c].lp(line_[c].hermite(d_[c])));
                line_[c].push(y);
                out[c][i] += level * norm * y;
            }
    }
    int tail_blocks() const override { return tail_; }
    int rings(RingSpan *out) const override { return arena_.rings(out); }
    void reset_state() override { lp_[0].z = lp_[1].z = 0.0f; }
    bool finite() const override { return arena_.finite() && ok(lp_[0].z) && ok(lp_[1].z); }
    void clear() override {
        arena_.zero();
        reset_state();
    }

private:
    Arena arena_;
    Line line_[2];
    OnePole lp_[2];
    float rate_ = 44100.0f, fb_ = 0.6f, d_[2] = {100.0f, 100.0f};
    int tail_ = 1;
};

// --- GATE: THRESH RELEASE PAT RATE DEPTH SMOOTH -----------------------------------------------------------
//
// PAT GATE: a level gate (open above THRESH, held shut below, RELEASE to close). PAT 1-8: a 16-step
// pattern, a step RATE long (a tempo division, free-running like TREMOLO), the off steps lowered by DEPTH
// and the changes eased by SMOOTH: the trance gate.
class GateFx final : public FxEngine {
public:
    bool init(float rate) override { rate_ = rate; return true; }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::gate;
        thresh_ = ed::db_to_gain(param(t, b, 0, beat_s));
        rel_ = 1.0f - pole_for_time(clampf(param(t, b, 1, beat_s), 0.005f, 1.0f), rate_);
        pat_ = int(param(t, b, 2, beat_s));
        step_len_ = clampf(param(t, b, 3, beat_s), 0.01f, 2.0f) * rate_;
        depth_ = clampf(param(t, b, 4, beat_s), 0.0f, 1.0f);
        smooth_ = 1.0f - pole_for_time(0.0005f + 0.02f * clampf(param(t, b, 5, beat_s), 0.0f, 1.0f), rate_);
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n, float level) override {
        for (int i = 0; i < n; i++) {
            float target;
            if (pat_ == 0) {
                const float a = ed::abs(in_l[i]) > ed::abs(in_r[i]) ? ed::abs(in_l[i]) : ed::abs(in_r[i]);
                env_ += (a > env_ ? 0.05f : 0.003f) * (a - env_);
                if (env_ > thresh_) open_ = true;
                else if (env_ < thresh_ * 0.7f) open_ = false;
                target = open_ ? 1.0f : 1.0f - depth_;
                gain_ += (target > gain_ ? 0.02f : rel_) * (target - gain_);
            } else {
                pos_ += 1.0f;
                if (pos_ >= step_len_) {
                    pos_ -= step_len_;
                    step_ = (step_ + 1) & 15;
                }
                const bool on = gate_step(pat_, step_);
                target = on ? 1.0f : 1.0f - depth_;
                gain_ += smooth_ * (target - gain_);
            }
            out_l[i] += level * gain_ * in_l[i];
            out_r[i] += level * gain_ * in_r[i];
        }
    }
    int tail_blocks() const override { return 2; }
    int rings(RingSpan *) const override { return 0; }
    void reset_state() override {
        env_ = 0.0f;
        gain_ = 1.0f;
        open_ = false;
        pos_ = 0.0f;
        step_ = 0;
    }
    bool finite() const override { return ok(env_) && ok(gain_); }
    void clear() override { reset_state(); }

private:
    float rate_ = 44100.0f, thresh_ = 0.03f, rel_ = 0.001f, step_len_ = 5000.0f, depth_ = 1.0f, smooth_ = 0.1f;
    float env_ = 0.0f, gain_ = 1.0f, pos_ = 0.0f;
    int pat_ = 0, step_ = 0;
    bool open_ = false;
};

// --- TRANSIENT: ATTACK SUSTAIN SPEED GAIN ---------------------------------------------------------------
//
// A fast and a slow envelope follower: where the fast one is above the slow (an onset) ATTACK moves the
// gain, where it is below (the decay) SUSTAIN does, each by up to 12 dB.
class TransientFx final : public FxEngine {
public:
    bool init(float rate) override { rate_ = rate; return true; }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::transient;
        attack_ = clampf(param(t, b, 0, beat_s), -1.0f, 1.0f);
        sustain_ = clampf(param(t, b, 1, beat_s), -1.0f, 1.0f);
        slow_rel_ = 1.0f - pole_for_time(clampf(param(t, b, 2, beat_s), 0.02f, 1.0f), rate_);
        makeup_db_ = param(t, b, 3, beat_s);
        fast_att_ = 1.0f - pole_for_time(0.001f, rate_);
        fast_rel_ = 1.0f - pole_for_time(0.012f, rate_);
        slow_att_ = 1.0f - pole_for_time(0.03f, rate_);
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n, float level) override {
        for (int at = 0; at < n; at += kChunk / 2) {
            const int m = n - at < kChunk / 2 ? n - at : kChunk / 2;
            for (int i = at; i < at + m; i++) {
                const float a = ed::abs(in_l[i]) > ed::abs(in_r[i]) ? ed::abs(in_l[i]) : ed::abs(in_r[i]);
                fast_ += (a > fast_ ? fast_att_ : fast_rel_) * (a - fast_);
                slow_ += (a > slow_ ? slow_att_ : slow_rel_) * (a - slow_);
            }
            float db = 0.0f;
            if (slow_ > 1.0e-4f) {
                const float lr = clampf(ed::log2((fast_ + 1.0e-5f) / (slow_ + 1.0e-5f)), -2.0f, 2.0f);
                db = lr > 0.0f ? attack_ * 6.0f * lr : sustain_ * 6.0f * (-lr);
            }
            const float g = ed::db_to_gain(clampf(db + makeup_db_, -24.0f, 15.0f));   // never more than +15 dB in all
            const float step = (g - now_) * (1.0f / float(m));
            for (int i = at; i < at + m; i++) {
                now_ += step;
                out_l[i] += level * now_ * in_l[i];
                out_r[i] += level * now_ * in_r[i];
            }
        }
    }
    int tail_blocks() const override { return 2; }
    int rings(RingSpan *) const override { return 0; }
    void reset_state() override {
        fast_ = slow_ = 0.0f;
        now_ = 1.0f;
    }
    bool finite() const override { return ok(fast_) && ok(slow_) && ok(now_); }
    void clear() override { reset_state(); }

private:
    float rate_ = 44100.0f, attack_ = 0.0f, sustain_ = 0.0f, slow_rel_ = 0.001f, slow_att_ = 0.01f, fast_att_ = 0.5f,
          fast_rel_ = 0.01f, makeup_db_ = 0.0f;
    float fast_ = 0.0f, slow_ = 0.0f, now_ = 1.0f;
};

// --- RING: FREQ SHAPE TONE DRIFT ----------------------------------------------------------------------
class RingFx final : public FxEngine {
public:
    bool init(float rate) override { rate_ = rate; return true; }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::ring;
        hz_ = clampf(param(t, b, 0, beat_s), 20.0f, 5000.0f);
        shape_ = int(param(t, b, 1, beat_s));
        const float tone = clampf(param(t, b, 2, beat_s), 800.0f, 18000.0f);
        for (OnePole &p : lp_) p.pole = pole_for(tone, rate_);
        drift_ = clampf(param(t, b, 3, beat_s), 0.0f, 1.0f) * 0.06f;
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n, float level) override {
        for (int i = 0; i < n; i++) {
            slow_ += 0.37f / rate_;
            if (slow_ >= 1.0f) slow_ -= 1.0f;
            phase_ += hz_ * (1.0f + drift_ * ed::sin_turns(slow_)) / rate_;
            if (phase_ >= 1.0f) phase_ -= 1.0f;
            float car;
            switch (shape_) {
                case 1: car = 4.0f * ed::abs(phase_ - 0.5f) - 1.0f; break;     // TRI
                case 2: car = phase_ < 0.5f ? 1.0f : -1.0f; break;             // SQR
                case 3: car = 2.0f * phase_ - 1.0f; break;                     // SAW
                default: car = ed::sin_turns(phase_); break;                   // SINE
            }
            car = sq_.lp(car);   // the edges rounded a little: fewer aliases from SQR and SAW
            out_l[i] += level * lp_[0].lp(in_l[i] * car);
            out_r[i] += level * lp_[1].lp(in_r[i] * car);
        }
    }
    int tail_blocks() const override { return 2; }
    int rings(RingSpan *) const override { return 0; }
    void reset_state() override { lp_[0].z = lp_[1].z = sq_.z = 0.0f; }
    bool finite() const override { return ok(lp_[0].z) && ok(lp_[1].z) && ok(phase_); }
    void clear() override { reset_state(); }

private:
    OnePole lp_[2];
    OnePole sq_{0.6f, 0.0f};
    float rate_ = 44100.0f, hz_ = 300.0f, drift_ = 0.0f, phase_ = 0.0f, slow_ = 0.0f;
    int shape_ = 0;
};

// --- SHIFT: SHIFT FDBK TONE SPREAD --------------------------------------------------------------------
//
// A single-sideband shifter: the input through Olli Niemitalo's published pair of allpass chains (two
// outputs a quarter turn apart across the audio band, "Hilbert transform by allpass filters"), then
// the pair rotated by an oscillator at the shift. Up shifts add the shift to every partial, down shifts
// subtract it; with feedback the partials keep climbing: the barberpole.
class ShiftFx final : public FxEngine {
public:
    bool init(float rate) override { rate_ = rate; return true; }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::shifter;
        shift_ = clampf(param(t, b, 0, beat_s), -2000.0f, 2000.0f);
        fb_ = clampf(param(t, b, 1, beat_s), 0.0f, 1.0f) * 0.75f;
        const float tone = clampf(param(t, b, 2, beat_s), 800.0f, 18000.0f);
        for (OnePole &p : lp_) p.pole = pole_for(tone, rate_);
        spread_ = clampf(param(t, b, 3, beat_s), 0.0f, 1.0f);
        tail_ = fb_ > 0.01f ? blocks_for(tail_seconds(0.02f, fb_), rate_) : 2;
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n, float level) override {
        const float *in[2] = {in_l, in_r};
        float *out[2] = {out_l, out_r};
        for (int c = 0; c < 2; c++) {
            // Left shifts by SHIFT, right by SHIFT x (1 - 2 SPREAD): SPREAD 1 shifts the sides opposite ways.
            const float hz = shift_ * (c ? 1.0f - 2.0f * spread_ : 1.0f);
            const float inc = hz / rate_;
            for (int i = 0; i < n; i++) {
                const float x = soft(in[c][i] + fb_ * last_[c]);
                float a = x, b = x;
                for (int k = 0; k < 4; k++) {
                    a = st_a_[c][k].tick(a, kCoefA[k]);
                    b = st_b_[c][k].tick(b, kCoefB[k]);
                }
                const float ia = delay_[c];   // path A runs one sample late
                delay_[c] = a;
                phase_[c] += inc;
                phase_[c] -= float(int(phase_[c]));
                if (phase_[c] < 0.0f) phase_[c] += 1.0f;
                const float y = ia * ed::cos_turns(phase_[c]) + b * ed::sin_turns(phase_[c]);
                last_[c] = lp_[c].lp(y);
                out[c][i] += level * last_[c];
            }
        }
    }
    int tail_blocks() const override { return tail_; }
    int rings(RingSpan *) const override { return 0; }
    void reset_state() override {
        for (int c = 0; c < 2; c++) {
            for (int k = 0; k < 4; k++) st_a_[c][k] = st_b_[c][k] = Ap2{};
            lp_[c].z = last_[c] = delay_[c] = 0.0f;
        }
    }
    bool finite() const override { return ok(last_[0]) && ok(last_[1]) && ok(st_a_[0][3].y1); }
    void clear() override { reset_state(); }

private:
    // y = a2 (x + y2) - x2, a2 the square of the listed coefficient.
    struct Ap2 {
        float x1 = 0, x2 = 0, y1 = 0, y2 = 0;
        float tick(float x, float a2) {
            const float y = a2 * (x + y2) - x2;
            x2 = x1;
            x1 = x;
            y2 = y1;
            y1 = y;
            return y;
        }
    };
    static constexpr float kCoefA[4] = {0.6923878f * 0.6923878f, 0.9360654323f * 0.9360654323f,
                                        0.9882295227f * 0.9882295227f, 0.9987488453f * 0.9987488453f};
    static constexpr float kCoefB[4] = {0.4021921162f * 0.4021921162f, 0.8561710882f * 0.8561710882f,
                                        0.9722909546f * 0.9722909546f, 0.9952884791f * 0.9952884791f};
    Ap2 st_a_[2][4], st_b_[2][4];
    OnePole lp_[2];
    float rate_ = 44100.0f, shift_ = 0.0f, fb_ = 0.0f, spread_ = 0.0f;
    float phase_[2] = {0, 0}, last_[2] = {0, 0}, delay_[2] = {0, 0};
    int tail_ = 2;
};

// --- STUTTER: RATE REPEATS GATE DECAY PITCH --------------------------------------------------------------
//
// Each cycle is REPEATS slices of RATE: the first passes the input and is caught, the others play the catch
// again, each quieter by DECAY, shortened by GATE, played PITCH semitones up or down (looping inside the
// slice). A new RATE starts at the next cycle.
class StutterFx final : public FxEngine {
public:
    bool init(float rate) override {
        rate_ = rate;
        cap_ = int(1.0f * rate) + 4;
        if (!arena_.reserve(2 * std::size_t(cap_))) return false;
        buf_[0] = arena_.take(std::size_t(cap_));
        buf_[1] = arena_.take(std::size_t(cap_));
        reset_state();
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::stutter;
        want_s_ = int(clampf(param(t, b, 0, beat_s), 0.02f, 1.0f) * rate_);
        reps_ = int(param(t, b, 1, beat_s));
        gate_ = clampf(param(t, b, 2, beat_s), 0.05f, 1.0f);
        decay_ = 1.0f - 0.55f * clampf(param(t, b, 3, beat_s), 0.0f, 1.0f);
        ratio_ = ed::exp2(clampf(param(t, b, 4, beat_s), -24.0f, 24.0f) * (1.0f / 12.0f));
        tail_ = blocks_for(float(want_s_ * reps_) / rate_, rate_);
        if (len_ == 0) len_ = want_s_;
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n, float level) override {
        const float *in[2] = {in_l, in_r};
        float *out[2] = {out_l, out_r};
        for (int i = 0; i < n; i++) {
            if (pos_ == 0) len_ = want_s_ < cap_ ? (want_s_ < 1 ? 1 : want_s_) : cap_ - 1;
            const int slice = pos_ / len_;
            const int idx = pos_ - slice * len_;
            for (int c = 0; c < 2; c++) {
                float y;
                if (slice == 0) {
                    buf_[c][idx] = in[c][i];
                    y = in[c][i];
                } else {
                    float r = float(idx) * ratio_;   // the position, looping inside the slice
                    r -= float(len_) * float(int(r / float(len_)));
                    const int i0 = int(r), i1 = i0 + 1 < len_ ? i0 + 1 : 0;
                    const float f = r - float(i0);
                    y = buf_[c][i0] + f * (buf_[c][i1] - buf_[c][i0]);
                    // The slice's end faded (1 ms), and cut short to GATE of its length.
                    const float open = gate_ * float(len_);
                    const float fade = 0.001f * rate_;
                    float env = 1.0f;
                    if (float(idx) > open - fade) env = (open - float(idx)) / fade;
                    if (float(idx) < fade) env = env < float(idx) / fade ? env : float(idx) / fade;
                    y *= (env < 0.0f ? 0.0f : env) * gain_;
                }
                out[c][i] += level * y;
            }
            if (idx == 0 && slice > 0) gain_ = slice == 1 ? decay_ : gain_ * decay_;
            if (++pos_ >= len_ * reps_) {
                pos_ = 0;
                gain_ = 1.0f;
            }
        }
    }
    int tail_blocks() const override { return tail_; }
    int rings(RingSpan *out) const override { return arena_.rings(out); }
    void reset_state() override {
        pos_ = 0;
        gain_ = 1.0f;
        len_ = 0;
    }
    bool finite() const override { return arena_.finite(); }
    void clear() override {
        arena_.zero();
        reset_state();
    }

private:
    Arena arena_;
    float *buf_[2] = {nullptr, nullptr};
    float rate_ = 44100.0f, gate_ = 1.0f, decay_ = 0.8f, ratio_ = 1.0f, gain_ = 1.0f;
    int cap_ = 44104, want_s_ = 11025, len_ = 0, reps_ = 4, pos_ = 0, tail_ = 1;
};

// --- GRAIN: SIZE DENSITY PITCH SPREAD TIME FDBK ----------------------------------------------------------
//
// Up to 12 Hann-windowed grains read from a two-second line, each starting TIME back (SPREAD scatters
// it, and its place in the stereo field) at PITCH semitones, a new one every SIZE / overlap.
class GrainFx final : public FxEngine {
public:
    static constexpr int kGrains = 12;
    bool init(float rate) override {
        rate_ = rate;
        const uint32_t longest = uint32_t((kDelayMax + 0.1f) * rate) + 8;
        if (!arena_.reserve(2 * Line::floats_for(longest))) return false;
        for (Line &l : line_) l.attach(arena_, longest);
        reset_state();
        return true;
    }
    void set(const uint8_t *b, float beat_s, bool) override {
        const FxType t = FxType::grain;
        size_ = clampf(param(t, b, 0, beat_s), 0.015f, 0.4f) * rate_;
        overlap_ = 1.0f + 5.0f * clampf(param(t, b, 1, beat_s), 0.0f, 1.0f);
        ratio_ = ed::exp2(clampf(param(t, b, 2, beat_s), -24.0f, 24.0f) * (1.0f / 12.0f));
        spread_ = clampf(param(t, b, 3, beat_s), 0.0f, 1.0f);
        back_ = clampf(param(t, b, 4, beat_s), 0.01f, 1.0f) * rate_;
        fb_ = clampf(param(t, b, 5, beat_s), 0.0f, 1.0f) * 0.8f;
        norm_ = ed::rsqrt(0.5f * overlap_ + 0.25f);
        tail_ = blocks_for(tail_seconds(back_ / rate_ + size_ / rate_, fb_), rate_);
    }
    void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n, float level) override {
        const float *in[2] = {in_l, in_r};
        float *out[2] = {out_l, out_r};
        const float maxd = float(line_[0].mask) - 8.0f;
        for (int i = 0; i < n; i++) {
            timer_ -= 1.0f;
            if (timer_ <= 0.0f) {
                timer_ += size_ / overlap_ * (1.0f + spread_ * 0.5f * rng_.bipolar());
                spawn(maxd);
            }
            float acc[2] = {0.0f, 0.0f};
            for (Grain &g : grain_) {
                if (!g.on) continue;
                const float u = g.age / g.len;
                const float w = ed::sin_turns(0.5f * u);
                const float d = clampf(g.d0 + (1.0f - ratio_) * g.age, 2.0f, maxd);
                const float win = w * w * norm_;
                acc[0] += win * g.gl * line_[0].linear(d);
                acc[1] += win * g.gr * line_[1].linear(d);
                if (++g.age >= g.len) g.on = false;
            }
            for (int c = 0; c < 2; c++) {
                const float y = acc[c];
                line_[c].push(in[c][i] + fb_ * soft(y));
                out[c][i] += level * y;
            }
        }
    }
    int tail_blocks() const override { return tail_; }
    int rings(RingSpan *out) const override { return arena_.rings(out); }
    void reset_state() override {
        for (Grain &g : grain_) g.on = false;
        timer_ = 0.0f;
    }
    bool finite() const override { return arena_.finite(); }
    void clear() override {
        arena_.zero();
        reset_state();
    }

private:
    struct Grain {
        bool on = false;
        float d0 = 0, age = 0, len = 1, gl = 1, gr = 1;
    };
    void spawn(float maxd) {
        Grain *slot = nullptr;
        for (Grain &g : grain_)
            if (!g.on) {
                slot = &g;
                break;
            }
        if (slot == nullptr) return;
        const float len = size_ < 64.0f ? 64.0f : size_;
        float d0 = back_ + spread_ * rng_.unipolar() * 0.5f * rate_ * 0.1f;
        const float dmin = (ratio_ > 1.0f ? (ratio_ - 1.0f) * len : 0.0f) + 4.0f;
        if (d0 < dmin) d0 = dmin;
        const float dmax = maxd - (ratio_ < 1.0f ? (1.0f - ratio_) * len : 0.0f);
        if (d0 > dmax) d0 = dmax;
        const float pan = spread_ * rng_.bipolar();   // -1 .. 1
        const float a = (pan + 1.0f) * 0.125f;
        slot->on = true;
        slot->d0 = d0;
        slot->age = 0.0f;
        slot->len = len;
        slot->gl = 1.4142f * ed::cos_turns(a);
        slot->gr = 1.4142f * ed::sin_turns(a);
    }
    Arena arena_;
    Line line_[2];
    Grain grain_[kGrains];
    ed::Random rng_{0x7F4A7C15u};
    float rate_ = 44100.0f, size_ = 4000.0f, overlap_ = 3.0f, ratio_ = 1.0f, spread_ = 0.0f, back_ = 4410.0f, fb_ = 0.0f;
    float norm_ = 1.0f, timer_ = 0.0f;
    int tail_ = 1;
};

}  // namespace

FxEngine *make_phase2_fx(FxType type) {
    switch (type) {
        case FxType::dub:           return new (std::nothrow) DubFx;
        case FxType::reverse_delay: return new (std::nothrow) ReverseFx;
        case FxType::room:          return new (std::nothrow) RoomFx;
        case FxType::spring:        return new (std::nothrow) SpringFx;
        case FxType::gated:         return new (std::nothrow) GatedFx;
        case FxType::tape_sat:      return new (std::nothrow) TapeSatFx;
        case FxType::comb:          return new (std::nothrow) CombFx;
        case FxType::gate:          return new (std::nothrow) GateFx;
        case FxType::transient:     return new (std::nothrow) TransientFx;
        case FxType::ring:          return new (std::nothrow) RingFx;
        case FxType::shifter:       return new (std::nothrow) ShiftFx;
        case FxType::stutter:       return new (std::nothrow) StutterFx;
        case FxType::grain:         return new (std::nothrow) GrainFx;
        default:                    return new (std::nothrow) RingFx;   // not reached: FxPool asks for these only
    }
}

}  // namespace kern::mach
