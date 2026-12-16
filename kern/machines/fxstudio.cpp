// Performance, tone and mix processors. All variable-length audio memory
// comes from the slot pool at startup. The track/return is the modulator
// for VOCODER, so the input monitor can use the normal return sends.
#include <new>
#include "fxdsp.hpp"
#include "../core/scales.hpp"

#include <algorithm>
#include <cmath>

namespace kern::mach {
namespace {
namespace ed = enaga::dsp;
using namespace fxdsp;

constexpr float pi = 3.14159265359f;
float wrap(float p) { return p >= 1 ? p - 1 : p < 0 ? p + 1 : p; }
float alpha(float hz, float rate) { return 1 - ed::exp2(-9.06472f * hz / rate); }
float smooth(float &state, float x, float a) { return state += a * (x - state); }
float hz_of(float note) { return 440 * ed::exp2((note - 69) / 12); }

class Studio : public FxEngine {
protected:
    float rate = 44100, p[kFxParams] = {};
    Arena arena;
    int tail = 4;
    void ring_for(float seconds) { tail = 1 + int(seconds * rate / KERN_BLOCK_FRAMES); }
    virtual void prepare(float, bool) {}

public:
    bool init(float sr) override {
        rate = sr;
        reset_state();
        return true;
    }
    void set(const uint8_t *b, float beat, bool quiet) override {
        const auto &d = fx_desc(type);
        for (int i = 0; i < d.nparams; ++i) p[i] = fx_param_value(d.field[i], b[i], beat);
        prepare(beat, quiet);
    }
    int tail_blocks() const override { return tail; }
    int rings(RingSpan *out) const override { return arena.rings(out); }
    void clear() override {
        arena.zero();
        reset_state();
    }
};

// Three complementary bands. A linked detector per band lifts quiet
// detail and reduces peaks. At zero the difference terms vanish exactly.
class Squash final : public Studio {
    float low[2]{}, high[2]{}, env[3]{}, gain[3]{}, target_gain[3]{};
    float a = 0, b = 0, attack = 0, release = 0;
    void prepare(float, bool) override {
        a = alpha(160, rate);
        b = alpha(2800, rate);
        attack = alpha(95, rate);
        release = alpha(1.7f, rate);
        ring_for(0.08f);
    }
public:
    void reset_state() override {
        for (int c = 0; c < 2; ++c) low[c] = high[c] = 0;
        for (int k = 0; k < 3; ++k) { env[k] = 0; gain[k] = target_gain[k] = 1; }
    }
    bool finite() const override { return std::isfinite(env[0] + env[1] + env[2]); }
    void process(const float *l, const float *r, float *ol, float *orr, int n, float level) override {
        for (int i = 0; i < n; ++i) {
            float y[2] = {l[i], r[i]}, band[3][2];
            for (int c = 0; c < 2; ++c) {
                band[0][c] = smooth(low[c], y[c], a);
                band[1][c] = smooth(high[c], y[c], b) - low[c];
                band[2][c] = y[c] - high[c];
            }
            constexpr float target[] = {0.19f, 0.145f, 0.12f};
            for (int k = 0; k < 3; ++k) {
                const float peak = std::max(std::abs(band[k][0]), std::abs(band[k][1]));
                smooth(env[k], peak, peak > env[k] ? attack : release);
                if ((i & 7) == 0) {
                    const float ratio = target[k] / (env[k] + 0.001f);
                    target_gain[k] = std::clamp(ed::exp2(0.75f * ed::log2(ratio)), 0.12f, 6.0f);
                }
                smooth(gain[k], target_gain[k], target_gain[k] < gain[k] ? 0.047f : 0.0045f);
                const float change = p[0] * (gain[k] - 1);
                for (int c = 0; c < 2; ++c) y[c] += band[k][c] * change;
            }
            ol[i] += level * y[0];
            orr[i] += level * y[1];
        }
    }
};

class Trance final : public Studio {
    double phase = 0, steps_per_beat = 4, increment = 0;
    float open = 1, ease = 1, lp[2]{};
    void prepare(float beat, bool) override {
        steps_per_beat = beat / std::max(0.001f, p[1]);
        increment = 1 / (rate * std::max(0.001f, p[1]));
        ease = 1 - std::exp(-1 / (rate * (0.0005f + 0.02f * p[4])));
        ring_for(0.05f);
    }
public:
    void reset_state() override { open = 1; phase = lp[0] = lp[1] = 0; }
    bool finite() const override { return std::isfinite(lp[0] + lp[1] + open); }
    void process(const float *l, const float *r, float *ol, float *orr, int n, float level) override {
        const bool sync = clock && clock->increment > 0;
        if (sync) phase = std::max(0.0, clock->beat) * steps_per_beat;
        const double advance = sync ? clock->increment * steps_per_beat : increment;
        for (int i = 0; i < n; ++i) {
            if (sync && clock->restart == i) phase = 0;
            const bool on = gate_step(int(p[0]), int(phase + 1e-7));
            phase += advance;
            if (phase >= 16) phase -= 16;
            smooth(open, on ? 1 : 0, ease);
            const float close = 1 - open;
            const float vol = level * (1 - close * p[2]);
            const float a = ed::exp2(-6.8f * close * p[3]);
            ol[i] += vol * smooth(lp[0], l[i], a);
            orr[i] += vol * smooth(lp[1], r[i], a);
        }
    }
};

// Remove a continuously variable share of the low side signal. The mid
// channel (and hence the mono sum) is independent of the width setting.
class MidSide final : public Studio {
    float side_lp = 0, a = 0, mid = 1, side = 1;
    void prepare(float, bool) override {
        a = alpha(p[1], rate);
        mid = ed::db_to_gain(p[3]);
        side = ed::db_to_gain(p[4]) * p[0];
        ring_for(0.08f);
    }
public:
    void reset_state() override { side_lp = 0; }
    bool finite() const override { return std::isfinite(side_lp); }
    void process(const float *l, const float *r, float *ol, float *orr, int n, float level) override {
        for (int i = 0; i < n; ++i) {
            const float m = (l[i] + r[i]) * (0.5f * mid);
            float s = (l[i] - r[i]) * 0.5f;
            if (a > 0) s -= p[2] * smooth(side_lp, s, a);
            ol[i] += level * (m + side * s);
            orr[i] += level * (m - side * s);
        }
    }
};

// Reflect at each odd multiple of full scale. Four substeps followed by
// a pair of low passes limit aliasing. The DC blocker removes bias.
class Folder final : public Studio {
    float last[2]{}, lp[2]{}, lp2[2]{}, dc[2]{}, a = 0, hp = 0;
    void prepare(float, bool) override {
        a = alpha(p[2], rate * 4);
        hp = alpha(25, rate);
        ring_for(0.07f);
    }
public:
    void reset_state() override {
        for (int c = 0; c < 2; ++c) last[c] = lp[c] = lp2[c] = dc[c] = 0;
    }
    bool finite() const override { return std::isfinite(dc[0] + dc[1]); }
    void process(const float *l, const float *r, float *ol, float *orr, int n, float level) override {
        for (int c = 0; c < 2; ++c) {
            const float *in = c ? r : l;
            float *out = c ? orr : ol;
            for (int i = 0; i < n; ++i) {
                const float dx = (in[i] - last[c]) * 0.25f;
                for (int j = 1; j <= 4; ++j) {
                    const float x = last[c] + j * dx;
                    float v = (x + p[3] * std::abs(x)) * p[0] + p[1];
                    v -= 4 * std::floor((v + 1) * 0.25f);
                    // Subtract the folded idle value before filtering so a
                    // biased preset cannot produce a pulse on silent input.
                    const float folded = std::abs(p[1] - 1) - std::abs(v - 1);
                    smooth(lp2[c], smooth(lp[c], folded, a), a);
                }
                last[c] = in[i];
                out[i] += 0.62f * level * (lp2[c] - smooth(dc[c], lp2[c], hp));
            }
        }
    }
};

// Parallel staggered 6-stage allpass sweeps. A bank fades out as its
// notches reach the edge of the band, then restarts at the opposite end.
class Barber final : public Studio {
    struct Branch { float z[6]{}, last = 0; } branch[2][3];
    float phase = 0;
public:
    void reset_state() override {
        for (auto &side : branch) for (auto &b : side) b = {};
        phase = 0;
        ring_for(0.18f);
    }
    bool finite() const override {
        for (auto &side : branch) for (auto &b : side) if (!std::isfinite(b.last)) return false;
        return true;
    }
    void process(const float *l, const float *r, float *ol, float *orr, int n, float level) override {
        for (int start = 0; start < n; start += 16) {
            const int end = std::min(n, start + 16);
            for (int c = 0; c < 2; ++c) {
                const float *in = c ? r : l;
                float *out = c ? orr : ol;
                for (int k = 0; k < 3; ++k) {
                    auto &b = branch[c][k];
                    const float t = wrap(phase + k / 3.0f + c * 0.17f * p[3]);
                    const float hz = 70 * ed::exp2(t * 7.3f);
                    const float g = pi * hz / rate, a = (g - 1) / (g + 1);
                    const float w = (1 - ed::cos_turns(t)) / 3;
                    for (int i = start; i < end; ++i) {
                        float x = in[i] + p[2] * 0.66f * b.last;
                        for (float &z : b.z) {
                            const float y = a * x + z;
                            z = x - a * y;
                            x = y;
                        }
                        b.last = x;
                        out[i] += level * w * (in[i] + 0.5f * p[1] * (x - in[i]));
                    }
                }
            }
            phase = wrap(phase + (end - start) * p[0] * 0.45f / rate);
        }
    }
};

// Decaying complex sinusoids driven by the drum waveform. Coefficients
// are recalculated on a key change, even if the slot bytes stay put.
class Resonator final : public Studio {
    struct Mode {
        float re = 0, im = 0, a = 0, b = 0;
        float tick(float x) {
            const float next = a * re - b * im + x;
            im = b * re + a * im;
            re = next;
            return im;
        }
    } modes[5];
    int tuned = -1;
    float lp = 0, a = 1, gain = 0;
    void prepare(float, bool) override {
        tuned = -1;
        for (int j = int(p[1]); j < 5; ++j) modes[j].re = modes[j].im = 0;
        a = alpha(p[3], rate);
        gain = 0.9f / std::sqrt(p[2] * rate * p[1]);
        ring_for(7 * p[2]);
    }
    void tune() {
        const int root = key ? key[0] % 12 : 0;
        const int scale = key ? harmony_scale(key[1]) : 0;
        if (tuned == 12 * scale + root) return;
        tuned = 12 * scale + root;
        const float radius = std::exp(-1 / (p[2] * rate));
        for (int j = 0; j < 5; ++j) {
            const int note = key_move(root, scale, 48 + root, int(p[0]) + 2 * j);
            const float angle = 2 * pi * hz_of(float(note)) / rate;
            modes[j].a = radius * std::cos(angle);
            modes[j].b = radius * std::sin(angle);
        }
    }
public:
    void reset_state() override {
        lp = 0;
        for (auto &m : modes) m.re = m.im = 0;
    }
    bool finite() const override {
        for (auto &m : modes) if (!std::isfinite(m.re + m.im)) return false;
        return std::isfinite(lp);
    }
    void process(const float *l, const float *r, float *ol, float *orr, int n, float level) override {
        tune();
        constexpr float pan[] = {0, -0.5f, 0.5f, -0.3f, 0.3f};
        for (int i = 0; i < n; ++i) {
            const float x = smooth(lp, 0.5f * (l[i] + r[i]), a);
            float mid = 0, side = 0;
            for (int j = 0; j < int(p[1]); ++j) {
                const float y = modes[j].tick(x) * gain;
                mid += y;
                side += pan[j] * y;
            }
            ol[i] += level * ed::tanh(mid + p[4] * side);
            orr[i] += level * ed::tanh(mid - p[4] * side);
        }
    }
};

// Constant peak gain band-pass biquad. Analysis and synthesis use the
// same bandwidth but the carrier bands can move independently.
struct Band {
    float a = 0, b = 0, g = 0, z1 = 0, z2 = 0;
    void tune(float hz, float q, float rate) {
        const float f = std::min(hz / rate, 0.45f);
        const float d = ed::sin_turns(f) / (2 * q);
        const float norm = 1 / (1 + d);
        a = 2 * ed::cos_turns(f) * norm;
        b = (d - 1) * norm;
        g = d * norm;
    }
    float tick(float x) {
        const float y = g * x + z1;
        z1 = a * y + z2;
        z2 = b * y - g * x;
        return y;
    }
    bool finite() const { return std::isfinite(z1 + z2); }
    void reset() { z1 = z2 = 0; }
};

class Vocoder final : public Studio {
    struct Channel { Band analysis, synth; float env = 0, weight = 1; } band[12];
    float phase = 0, step = 0, attack = 0, release = 0;
    ed::Random rng{3157};
    void prepare(float, bool) override {
        step = hz_of(p[0]) / rate;
        attack = 1 - std::exp(-1 / (rate * 0.003f));
        release = 1 - std::exp(-1 / (rate * p[1]));
        ring_for(7 * p[1] + 0.05f);
        for (int k = 0; k < 12; ++k) {
            const float f = 110 * ed::exp2(k * 0.56f);
            band[k].analysis.tune(f, 2.8f, rate);
            band[k].synth.tune(f * ed::exp2(p[2]), 2.8f, rate);
            band[k].weight = (0.75f + p[4] * k * 0.25f) * 4.0f;
        }
    }
public:
    void reset_state() override {
        for (auto &b : band) { b.analysis.reset(); b.synth.reset(); b.env = 0; }
        phase = 0;
        rng = ed::Random{3157};
    }
    bool finite() const override {
        for (auto &b : band)
            if (!b.analysis.finite() || !b.synth.finite() || !std::isfinite(b.env)) return false;
        return true;
    }
    void process(const float *l, const float *r, float *ol, float *orr, int n, float level) override {
        for (int i = 0; i < n; ++i) {
            const float mod = 0.5f * (l[i] + r[i]);
            phase = wrap(phase + step);
            // Band-limit the saw's discontinuity with a two-sample polyBLEP.
            float saw = 2 * phase - 1;
            if (phase < step) {
                const float x = phase / step - 1;
                saw += x * x;
            } else if (phase > 1 - step) {
                const float x = (phase - 1) / step + 1;
                saw -= x * x;
            }
            const float carrier = saw + p[3] * (rng.bipolar() - saw);
            float y = 0;
            for (auto &b : band) {
                const float x = std::abs(b.analysis.tick(mod));
                smooth(b.env, x, x > b.env ? attack : release);
                y += b.weight * b.env * b.synth.tick(carrier);
            }
            y = level * ed::tanh(y);
            ol[i] += y;
            orr[i] += y;
        }
    }
};

class Vowel final : public Studio {
    Band band[2][3];
    float phase = 0, step = 0;
    void prepare(float, bool) override {
        step = 1 / (rate * std::max(p[2], 0.01f));
        ring_for(0.25f);
    }
public:
    void reset_state() override {
        for (auto &side : band) for (auto &b : side) b.reset();
        phase = 0;
    }
    bool finite() const override {
        for (auto &side : band) for (auto &b : side) if (!b.finite()) return false;
        return true;
    }
    void process(const float *l, const float *r, float *ol, float *orr, int n, float level) override {
        constexpr float formant[5][3] = {{800, 1150, 2900}, {490, 1800, 2500}, {285, 2260, 3050},
                                         {490, 815, 2450}, {330, 700, 2240}};
        for (int at = 0; at < n; at += 16) {
            const int end = std::min(at + 16, n);
            // Reflect at the ends, so even A and U can be swept in full.
            const float pos = std::abs(p[0] + 4 * p[3] * ed::sin_turns(phase));
            const float v = std::clamp(std::min(pos, 8 - pos), 0.0f, 4.0f);
            const int index = std::clamp(int(v), 0, 3);
            for (int k = 0; k < 3; ++k) {
                const float f = formant[index][k];
                const float hz = f + (v - index) * (formant[index + 1][k] - f);
                for (auto &side : band) side[k].tune(hz, 2 + 14 * p[1], rate);
            }
            for (int c = 0; c < 2; ++c) {
                for (int i = at; i < end; ++i) {
                    const float x = c ? r[i] : l[i];
                    const float y = band[c][0].tick(x) + 0.72f * band[c][1].tick(x) + 0.4f * band[c][2].tick(x);
                    (c ? orr : ol)[i] += level * 1.65f * y;
                }
            }
            phase = wrap(phase + (end - at) * step);
        }
    }
};

// Drum and horn have their own inertia. Opposite microphones hear
// complementary distance (Doppler) and amplitude modulation.
class Rotary final : public Studio {
    Line line[2][2];
    float lp[2]{}, speed[2]{}, phase[2]{}, target[2]{}, accel[2]{}, crossover = 0;
    void prepare(float, bool quiet) override {
        target[0] = p[0] == 0 ? 0 : p[0] == 1 ? 0.65f : 5.2f;
        target[1] = p[0] == 0 ? 0 : p[0] == 1 ? 0.84f : 6.7f;
        if (quiet) for (int j = 0; j < 2; ++j) speed[j] = target[j];
    }
public:
    bool init(float sr) override {
        if (!Studio::init(sr)) return false;
        const uint32_t length = uint32_t(0.005f * rate) + 8;
        if (!arena.reserve(4 * Line::floats_for(length))) return false;
        for (auto &side : line) for (auto &b : side) b.attach(arena, length);
        crossover = alpha(800, rate);
        accel[0] = 1.0f / (rate * 0.9f);
        accel[1] = 1.0f / (rate * 0.31f);
        ring_for(0.04f);
        return true;
    }
    void reset_state() override {
        for (int j = 0; j < 2; ++j) { lp[j] = 0; phase[j] = j * 0.27f; speed[j] = target[j]; }
    }
    bool finite() const override { return std::isfinite(lp[0] + lp[1] + phase[0] + phase[1]) && arena.finite(); }
    void process(const float *l, const float *r, float *ol, float *orr, int n, float level) override {
        for (int i = 0; i < n; ++i) {
            for (int j = 0; j < 2; ++j) {
                smooth(speed[j], target[j], accel[j]);
                phase[j] = wrap(phase[j] + speed[j] / rate);
            }
            for (int c = 0; c < 2; ++c) {
                const float x = ed::tanh((c ? r[i] : l[i]) * (1 + 4 * p[4])) / (1 + 2 * p[4]);
                smooth(lp[c], x, crossover);
                float y = 0;
                for (int j = 0; j < 2; ++j) {
                    const float t = phase[j] + (c ? -1 : 1) * 0.15f * p[3];
                    const float position = p[1] * ed::sin_turns(t);
                    const float distance = rate * (0.0022f + position * (j ? 0.0011f : 0.0017f));
                    line[c][j].push(j ? x - lp[c] : lp[c]);
                    y += line[c][j].hermite(distance) * (1 - 0.48f * position) * (j ? 2 * p[2] : 2 - 2 * p[2]);
                }
                (c ? orr : ol)[i] += level * y;
            }
        }
    }
};

class Cassette final : public Studio {
    Line line[2];
    float wow = 0, flutter = 0, lp[2]{}, cut = 0, dip = 1, activity = 0;
    float chance = 0, hiss = 0, drive = 1, norm = 1;
    int remaining = 0;
    ed::Random rng{7211};
    void prepare(float, bool) override {
        cut = alpha(17000 * ed::exp2(-3.2f * p[4]), rate);
        chance = 4 * p[2] * p[2] / rate;
        hiss = p[3] * p[3] * 0.025f;
        drive = 1 + 6 * p[5];
        norm = 1 / std::sqrt(drive);
    }
public:
    bool init(float sr) override {
        if (!Studio::init(sr)) return false;
        const uint32_t length = uint32_t(0.007f * rate) + 8;
        if (!arena.reserve(2 * Line::floats_for(length))) return false;
        for (auto &l : line) l.attach(arena, length);
        ring_for(0.12f);
        return true;
    }
    void reset_state() override {
        lp[0] = lp[1] = wow = flutter = activity = 0;
        remaining = 0;
        dip = 1;
        rng = ed::Random{7211};
    }
    bool finite() const override { return std::isfinite(lp[0] + lp[1] + activity) && arena.finite(); }
    void process(const float *l, const float *r, float *ol, float *orr, int n, float level) override {
        for (int i = 0; i < n; ++i) {
            wow = wrap(wow + 0.67f / rate);
            flutter = wrap(flutter + (8 + 1.8f * ed::sin_turns(wow)) / rate);
            const float delay = rate * (0.0032f + 0.0026f * p[0] * ed::sin_turns(wow) +
                                        0.00028f * p[1] * ed::sin_turns(flutter));
            if (remaining == 0 && rng.unipolar() < chance)
                remaining = int(rate * (0.012f + rng.unipolar() * 0.08f));
            smooth(dip, remaining ? 1 - 0.98f * p[2] : 1, remaining ? 0.013f : 0.004f);
            if (remaining > 0) --remaining;
            // Keep hiss out of digital silence and fade it with the tail.
            activity = std::max(activity * 0.998f, std::min(1.0f, 50 * (std::abs(l[i]) + std::abs(r[i]))));
            for (int c = 0; c < 2; ++c) {
                line[c].push(c ? r[i] : l[i]);
                const float x = ed::tanh(drive * line[c].hermite(delay)) * norm;
                const float y = smooth(lp[c], x, cut * (0.25f + 0.75f * dip));
                (c ? orr : ol)[i] += level * (dip * y + hiss * activity * rng.bipolar());
            }
        }
    }
};

}  // namespace

FxEngine *make_studio_fx(FxType type) {
    switch (type) {
        case FxType::rotary: return new (std::nothrow) Rotary;
        case FxType::folder: return new (std::nothrow) Folder;
        case FxType::cassette: return new (std::nothrow) Cassette;
        case FxType::resonator: return new (std::nothrow) Resonator;
        case FxType::vocoder: return new (std::nothrow) Vocoder;
        case FxType::vowel: return new (std::nothrow) Vowel;
        case FxType::barber: return new (std::nothrow) Barber;
        case FxType::spectral: return make_spectral_fx();
        case FxType::squash: return new (std::nothrow) Squash;
        case FxType::trance: return new (std::nothrow) Trance;
        case FxType::midside: return new (std::nothrow) MidSide;
        default: return nullptr;
    }
}

}  // namespace kern::mach
