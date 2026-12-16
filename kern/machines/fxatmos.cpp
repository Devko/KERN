// Return effects. The three reverbs share an eight-line feedback delay network.
// All audio storage is part of the pool's incremental clear and panic sweep.
#include <new>
#include "fxdsp.hpp"

#include <algorithm>
#include <cmath>

namespace kern::mach {
namespace {
namespace ed = enaga::dsp;
using namespace fxdsp;

class ReturnFx : public FxEngine {
public:
    int rings(RingSpan *out) const override { return arena_.rings(out); }
    int tail_blocks() const override { return tail_; }
    bool finite() const override { return arena_.finite(); }
    void clear() override {
        arena_.zero();
        reset_state();
    }

protected:
    Arena arena_;
    float rate_ = 44100;
    int tail_ = 1;
    void tail(float seconds) { tail_ = int(seconds * rate_ / KERN_BLOCK_FRAMES) + 1; }
    float param(const uint8_t *b, int i, float beat) const {
        return fx_param_value(fx_desc(type).field[i], b[i], beat);
    }
};

// A moving read head shortens the delay by ratio - 1 samples each frame.
// The second head is half a window away, so a wrap always happens at zero weight.
struct Lift {
    Line line;
    float phase = 0, lp = 0;
    float tick(float x, float step, float window) {
        lp += 0.62f * (x - lp);
        line.push(lp);
        phase += step;
        if (phase >= 1) phase -= 1;
        const float other = phase < 0.5f ? phase + 0.5f : phase - 0.5f;
        const float a = line.linear(2 + window * (1 - phase));
        const float b = line.linear(2 + window * (1 - other));
        const float w = 0.5f - 0.5f * ed::cos_turns(phase);
        return b + w * (a - b);
    }
};

class Network final : public ReturnFx {
    struct Path {
        Line line;
        float base = 0, phase = 0, delay = 0, delta = 0, lp = 0, gain = 0;
    } path_[8];
    PreDelay pre_[2];
    Line diffuser_[2][3];
    int taps_[2][3] = {};
    Lift lift_;
    float window_ = 1, depth_ = 0, width_ = 1, amount_ = 0, dark_ = 0;
    float pole_ = 0, pole_to_ = 0, speed_ = 0, speed_to_ = 0;
    float clock_ = 0, period_ = 1, hold_ = 0;
    bool random_ = false, frozen_ = false;
    unsigned step_ = 0, choice_ = 0;
    ed::Random rng_{0x9e3779b9u};

    void targets() {
        // The brighter steps lift further. The two targets slew independently.
        constexpr int sequence[] = {7, 12, 4, 7, 2, 9, 12, 5};
        const int note = sequence[random_ ? choice_ : step_];
        const float semis = type == FxType::night ? float(note) : 0;
        const float shade = std::clamp(dark_ + (type == FxType::night ? (7 - semis) * 0.075f : 0), 0.0f, 1.0f);
        const float hz = 18000 * ed::exp2(-6 * shade);
        pole_to_ = ed::exp2(-9.06472f * hz / rate_);
        if (type == FxType::night) speed_to_ = (ed::exp2(semis / 12) - 1) / window_;
    }

public:
    bool init(float rate) override {
        rate_ = rate;
        window_ = 0.08f * rate;
        const uint32_t longest = uint32_t(0.19f * rate) + 4, early = uint32_t(0.013f * rate) + 4;
        if (!arena_.reserve(8 * Line::floats_for(longest) + 6 * Line::floats_for(early) +
                       (type == FxType::huge ? 2 * PreDelay::floats(rate) : Line::floats_for(uint32_t(window_) + 4)))) return false;
        constexpr float seconds[] = {0.0437f, 0.0593f, 0.0731f, 0.0929f, 0.1117f, 0.1373f, 0.1531f, 0.1811f};
        for (int j = 0; j < 8; ++j) {
            path_[j].line.attach(arena_, longest);
            path_[j].base = std::round(seconds[j] * rate);
        }
        constexpr float early_s[2][3] = {{0.0083f, 0.00371f, 0.00139f}, {0.0127f, 0.00419f, 0.00191f}};
        for (int c = 0; c < 2; ++c) {
            for (int j = 0; j < 3; ++j) {
                diffuser_[c][j].attach(arena_, early);
                taps_[c][j] = int(rate * early_s[c][j]);
            }
        }
        if (type == FxType::huge) {
            for (auto &p : pre_) p.attach(arena_, rate);
        } else lift_.line.attach(arena_, uint32_t(window_) + 4);
        reset_state();
        return true;
    }
    void reset_state() override {
        for (int j = 0; j < 8; ++j) {
            Path &p = path_[j];
            p.lp = 0;
            p.delay = p.base;
            p.phase = float(j) * 0.125f;
        }
        clock_ = 0;
        hold_ = frozen_ ? 1 : 0;
        step_ = choice_ = 0;
        rng_ = ed::Random{0x9e3779b9u};
        lift_.lp = lift_.phase = 0;
        targets();
        pole_ = pole_to_;
        speed_ = speed_to_;
    }
    void set(const uint8_t *b, float beat, bool quiet) override {
        const float decay = param(b, 0, beat);
        const float second = param(b, 1, beat);
        dark_ = param(b, 2, beat);
        const float fourth = param(b, 3, beat);
        frozen_ = param(b, 4, beat) > 0;
        const float last = param(b, 5, beat);
        if (type == FxType::huge) {
            for (auto &p : pre_) p.set(second, rate_);
            width_ = last;
            depth_ = fourth;
        } else if (type == FxType::shimmer) {
            speed_to_ = (ed::exp2(second / 12) - 1) / window_;
            amount_ = fourth;
            depth_ = last;
        } else {
            const float frames = std::max(1.0f, second * rate_);
            clock_ *= frames / period_;
            period_ = frames;
            random_ = fourth > 0;
            amount_ = last;
            depth_ = 0.38f;
        }
        for (auto &p : path_) p.gain = std::exp(-6.9077553f * p.base / (rate_ * decay));
        targets();
        if (quiet) {
            pole_ = pole_to_;
            speed_ = speed_to_;
            hold_ = frozen_ ? 1 : 0;
        }
        tail(1.3f * decay + 0.5f);
    }
    bool holds() const override { return frozen_; }

    void process(const float *il, const float *ir, float *ol, float *orr, int n, float level) override {
        // LFO endpoints once per block. In FREEZE stop at the nearest whole
        // sample so interpolation cannot bleed energy from the loop.
        if (n <= 0) return;
        for (int j = 0; j < 8; ++j) {
            Path &p = path_[j];
            if (frozen_) {
                p.delta = (std::round(p.delay) - p.delay) / n;
            } else {
                p.phase += (0.083f + j * 0.031f) * n / rate_;
                if (p.phase >= 1) p.phase -= 1;
                const float target = p.base + ed::sin_turns(p.phase) * depth_ * rate_ * 0.0014f;
                p.delta = (target - p.delay) / n;
            }
        }
        for (int i = 0; i < n; ++i) {
            if (type == FxType::night && !frozen_) {
                if (clock_ >= period_) {
                    clock_ -= period_;
                    step_ = (step_ + 1) & 7;
                    choice_ = unsigned(rng_.unipolar() * 8);
                    targets();
                }
                clock_ += 1;
            }
            pole_ += 0.0015f * (pole_to_ - pole_);
            speed_ += 0.003f * (speed_to_ - speed_);
            hold_ = std::clamp(hold_ + (frozen_ ? 1 : -1) * (1.0f / 128), 0.0f, 1.0f);
            float x[2] = {frozen_ ? 0.0f : il[i], frozen_ ? 0.0f : ir[i]};
            for (int c = 0; c < 2; ++c) {
                if (type == FxType::huge) x[c] = pre_[c].tick(x[c]);
                for (int j = 0; j < 3; ++j)
                    x[c] = allpass(diffuser_[c][j], taps_[c][j], 0.61f, x[c]);
            }
            float z[8], sum = 0;
            for (int j = 0; j < 8; ++j) {
                Path &p = path_[j];
                p.delay += p.delta;
                if (hold_ == 1) {
                    p.lp = z[j] = p.line.at(int(p.delay + 0.5f));
                } else {
                    const float y = p.line.linear(p.delay);
                    p.lp = y + pole_ * (p.lp - y);
                    z[j] = (1 - hold_) * p.lp * p.gain + hold_ * y;
                }
            }
            const float left = (z[0] - z[2] + z[4] - z[6]) * 0.5f;
            const float right = (z[1] + z[3] - z[5] - z[7]) * 0.5f;
            const float side = (left - right) * 0.5f * width_;
            ol[i] += level * ((left + right) * 0.5f + side);
            orr[i] += level * ((left + right) * 0.5f - side);

            // Replace part of one feedback path with its transposition.
            // A convex mix leaves the other seven long decays intact.
            if (type != FxType::huge && hold_ < 1) {
                const float shifted = lift_.tick(z[0], speed_, window_);
                z[0] += (1 - hold_) * amount_ * (shifted - z[0]);
            }
            // Householder reflection I - 2 vv'/8 (v all ones), then rotate
            // the paths. Both preserve energy, with no gain correction in hold.
            for (float v : z) sum += v;
            for (int j = 0; j < 8; ++j) {
                float v = z[(j + 1) & 7] - 0.25f * sum;
                if (!frozen_) {
                    v += (j & 2 ? -0.21f : 0.21f) * (1 - hold_) * x[j & 1];
                    v = std::clamp(v, -2.0f, 2.0f);
                }
                path_[j].line.push(v);
            }
        }
    }
};

// MOSAIC reads the live stereo ring in delays relative to the write head.
// A grain latches its speed, direction and envelope for its entire life.
class Mosaic final : public ReturnFx {
    enum Mode { loop, glitch, reverse, mosaic, cloud };
    struct Grain {
        float delay = 0, stride = 0, gain_l = 0, gain_r = 0, fade = 0;
        int age = 0, length = 0;
    } grains_[12];
    Line line_[2];
    ed::Random rng_{0x723a9f51u};
    float interval_ = 1, ratio_ = 1, spread_ = 0, fb_ = 0, span_ = 0;
    double until_ = 0;
    Mode mode_ = mosaic;
    int repeat_ = 0, recorded_ = 0, sub_ = 0, divisions_ = 1;
    float anchor_ = 0;

    void spawn() {
        // Keep the subdivision clock fractional, including triplets. GLITCH
        // changes its ratchet count and gate only at a new slice boundary.
        if (sub_ == 0) {
            divisions_ = mode_ == cloud ? 4 : 1;
            if (mode_ == glitch) {
                anchor_ = 0;
                divisions_ = 1 << (1 + int(rng_.unipolar() * (1.0f + 2.0f * span_)));
            }
        }
        const float hop = interval_ / divisions_;
        until_ += hop;
        if (mode_ == loop && repeat_ == 0) {
            anchor_ = 0;
            repeat_ = 2 + int(6 * span_);
        }
        float back = mode_ == loop || mode_ == glitch ? anchor_ : 0;
        bool backwards = mode_ == reverse;
        float length = hop;
        float gain = 1;
        if (mode_ == glitch) {
            length *= 0.35f + 0.63f * rng_.unipolar();
            backwards = rng_.unipolar() < 0.25f;
        } else if (mode_ == mosaic || mode_ == cloud) {
            const float history = std::min(float(recorded_), 2.0f * rate_ * span_);
            back = rng_.unipolar() * history;
            if (mode_ == mosaic) back = std::floor(back / hop) * hop;
            else {
                length = 2 * interval_;
                gain = 0.36f;
            }
            backwards = rng_.unipolar() < (mode_ == cloud ? 0.5f : 0.33f);
        } else if (mode_ == reverse) {
            length *= 0.5f + 0.5f * span_;
        }
        if (mode_ == loop) --repeat_;
        if (++sub_ == divisions_) sub_ = 0;

        // At the last sample even a backwards head must still be inside
        // recorded ring capacity. Shorten extreme slow-tempo, high-pitch
        // grains first, then limit how far back we can scatter this one.
        const float limit = float(line_[0].mask) - 8;
        const int frames = std::max(2, int(std::min(length, limit / (1 + ratio_)) + 0.5f));
        const float travel = (frames - 1) * ratio_;
        const float d0 = backwards ? 2 : 2 + travel;
        const float stride = backwards ? 1 + ratio_ : 1 - ratio_;
        const float far = d0 + std::max(0.0f, stride * (frames - 1));
        back = std::clamp(back, 0.0f, limit + 4 - far);
        const float pan = spread_ * rng_.bipolar();
        const float edge = mode_ == cloud ? 0.5f * frames : std::min(0.25f * frames, 0.003f * rate_);
        for (auto &g : grains_) {
            if (g.age < g.length) continue;
            g = {back + d0, stride, gain * std::sqrt(1 - pan), gain * std::sqrt(1 + pan),
                 1.0f / edge, 0, frames};
            break;
        }
    }

public:
    bool init(float rate) override {
        rate_ = rate;
        const uint32_t longest = uint32_t(4 * rate) + 8;
        if (!arena_.reserve(2 * Line::floats_for(longest))) return false;
        for (auto &line : line_) line.attach(arena_, longest);
        reset_state();
        return true;
    }
    void reset_state() override {
        for (auto &g : grains_) g = {};
        rng_ = ed::Random{0x723a9f51u};
        recorded_ = repeat_ = sub_ = 0;
        anchor_ = 0;
        until_ = interval_;
    }
    void set(const uint8_t *b, float beat, bool) override {
        const float frames = std::max(32.0f, param(b, 0, beat) * rate_);
        const Mode mode = Mode(int(param(b, 1, beat)));
        if (mode != mode_ || interval_ != frames) {
            until_ *= frames / interval_;
            sub_ = repeat_ = 0;
            anchor_ = 0;
        }
        if (recorded_ == 0) until_ = frames;
        mode_ = mode;
        interval_ = frames;
        span_ = param(b, 2, beat);
        ratio_ = ed::exp2(param(b, 3, beat) / 12);
        spread_ = param(b, 4, beat);
        fb_ = 0.5f * param(b, 5, beat);
        tail(float(line_[0].mask + 1) / rate_ * (fb_ > 0 ? 14 : 1));
    }
    void process(const float *il, const float *ir, float *ol, float *orr, int n, float level) override {
        for (int i = 0; i < n; ++i) {
            if (until_ <= 0) spawn();
            until_ -= 1;
            if (mode_ == loop || mode_ == glitch) anchor_ += 1;
            float l = 0, r = 0;
            for (auto &g : grains_) {
                if (g.age >= g.length) continue;
                const float edge = std::min(g.age, g.length - 1 - g.age) * g.fade;
                const float w = edge >= 1 ? 1 : edge * edge * (3 - 2 * edge);
                const float delay = g.delay + g.stride * g.age;
                l += w * g.gain_l * line_[0].linear(delay);
                r += w * g.gain_r * line_[1].linear(delay);
                ++g.age;
            }
            line_[0].push(il[i] + fb_ * l / (1 + std::abs(l)));
            line_[1].push(ir[i] + fb_ * r / (1 + std::abs(r)));
            if (recorded_ < int(line_[0].mask)) ++recorded_;
            ol[i] += level * l;
            orr[i] += level * r;
        }
    }
};

}  // namespace

FxEngine *make_atmos_fx(FxType type) {
    if (type == FxType::mosaic) return new (std::nothrow) Mosaic;
    return new (std::nothrow) Network;
}

}  // namespace kern::mach
