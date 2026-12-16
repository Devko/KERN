// FX2's effect engines (docs/concept/25-effects.md §3): TAPE, PLATE, SPACE, ENSEMBLE, and the small
// pieces they share. KERN's own code on enaga's math; the PLATE and SPACE tank is the topology Jon
// Dattorro published ("Effect Design, Part 1", J. Audio Eng. Soc. 45(9), 1997), written here from
// the paper's figure and tables.
//
// Real time: every engine takes all its lines as one block from the heap in init() (FxPool::init),
// so its ring is one span for the panic's clear and the pool's.
#pragma once

#include <new>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>

#include "fx.hpp"

namespace kern::mach {

FxEngine *make_tape_fx();
FxEngine *make_plate_fx();
FxEngine *make_space_fx();
FxEngine *make_ensemble_fx();
// FX3's processors and short modulation (fxinsert.cpp): FLANGER ... COMP.
FxEngine *make_insert_fx(FxType type);
// FX13's (fxcolour.cpp): MULTITAP, AMP, HALF, VINYL. FX12's (fxvocal.cpp): DOUBLER, TUNE, HARMONY.
FxEngine *make_colour_fx(FxType type);
FxEngine *make_vocal_fx(FxType type);
// FX9's (fxphase2.cpp): DUB ... GRAIN.
FxEngine *make_phase2_fx(FxType type);
FxEngine *make_atmos_fx(FxType type);
FxEngine *make_studio_fx(FxType type);
FxEngine *make_spectral_fx();
bool gate_step(int pattern, int step);
// Where a TUNE or HARMONY engine's pitch analysis falls in its hop, in decimated samples (-1 for another type): a test's.
int vocal_tracker_phase(const FxEngine *e);

namespace fxdsp {

// One heap block an engine carves its lines from.
class Arena {
public:
    bool reserve(std::size_t floats) {
        if (floats != n_) {
            auto *next = new (std::nothrow) float[floats]();
            if (!next) return false;
            data_.reset(next);
            n_ = floats;
        }
        used_ = 0;
        return true;
    }
    float *take(std::size_t floats) {
        float *p = data_.get() + used_;
        used_ += floats;
        return p;
    }
    int rings(RingSpan *out) const {
        if (n_ == 0) return 0;
        *out = {data_.get(), n_};
        return 1;
    }
    void zero() {
        if (n_ > 0) std::memset(data_.get(), 0, sizeof(float) * n_);
    }
    bool finite() const {
        float s = 0.0f;
        for (std::size_t i = 0; i < n_; i++) s += data_[i] - data_[i];
        return s == 0.0f;
    }

private:
    std::unique_ptr<float[]> data_;
    std::size_t n_ = 0, used_ = 0;
};

inline uint32_t pow2_at_least(uint32_t n) {
    uint32_t p = 1;
    while (p < n) p <<= 1;
    return p;
}

// A ring of a power-of-two length. at(d), read before this sample's push, is d samples ago (d >= 1).
struct Line {
    float *buf = nullptr;
    uint32_t mask = 0, w = 0;

    static std::size_t floats_for(uint32_t longest) { return pow2_at_least(longest + 4); }
    void attach(Arena &a, uint32_t longest) {
        const uint32_t size = pow2_at_least(longest + 4);
        buf = a.take(size);
        mask = size - 1;
        w = 0;
    }
    float at(int d) const { return buf[(w - uint32_t(d)) & mask]; }
    void push(float x) {
        buf[w] = x;
        w = (w + 1) & mask;
    }
    // A fractional delay, d >= 2: four-point Hermite.
    float hermite(float d) const {
        const int i = int(d);
        const float f = d - float(i);
        const float xm1 = at(i - 1), x0 = at(i), x1 = at(i + 1), x2 = at(i + 2);
        const float c1 = 0.5f * (x1 - xm1);
        const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
        const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
        return ((c3 * f + c2) * f + c1) * f + x0;
    }
    float linear(float d) const {
        const int i = int(d);
        const float f = d - float(i);
        const float a = at(i);
        return a + f * (at(i + 1) - a);
    }
};

// A Schroeder allpass on a line: lossless, g the coefficient.
inline float allpass(Line &l, int d, float g, float x) {
    const float z = l.at(d);
    const float u = x + g * z;
    l.push(u);
    return z - g * u;
}
inline float allpass_mod(Line &l, float d, float g, float x) {
    const float z = l.hermite(d);
    const float u = x + g * z;
    l.push(u);
    return z - g * u;
}

// A pre-delay, 0 to 250 ms, whole samples.
struct PreDelay {
    Line line;
    int d = 1;
    static constexpr float kMaxSeconds = 0.25f;
    static std::size_t floats(float rate) { return Line::floats_for(uint32_t(kMaxSeconds * rate) + 2); }
    void attach(Arena &a, float rate) { line.attach(a, uint32_t(kMaxSeconds * rate) + 2); }
    void set(float seconds, float rate) {
        const int s = int(seconds * rate);
        d = s < 1 ? 1 : (s > int(kMaxSeconds * rate) ? int(kMaxSeconds * rate) : s);
    }
    float tick(float x) {
        const float y = line.at(d);
        line.push(x);
        return y;
    }
};

}  // namespace fxdsp
}  // namespace kern::mach
