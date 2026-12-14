// KERN: the master out's spectrum (spectrum.hpp; docs/concept/26-visualizer.md).
#include "spectrum.hpp"
#include <cmath>
#include "../core/viz.hpp"

namespace kern {

namespace {
constexpr float kPi = 3.14159265358979f;
}

void Spectrum::init(float rate) {
    if (rate < 1.f) rate = 44100.f;
    for (int i = 0; i < kN; ++i) win_[i] = 0.5f - 0.5f * std::cos(2.f * kPi * float(i) / float(kN));
    for (int i = 0; i < kN / 2; ++i) {
        cos_[i] = std::cos(2.f * kPi * float(i) / float(kN));
        sin_[i] = -std::sin(2.f * kPi * float(i) / float(kN));
    }
    int bits = 0;
    while ((1 << bits) < kN) ++bits;
    for (int i = 0; i < kN; ++i) {
        int r = 0;
        for (int b = 0; b < bits; ++b) r |= ((i >> b) & 1) << (bits - 1 - b);
        rev_[i] = uint16_t(r);
    }
    for (int n = 0; n <= kVizBands; ++n) edge_bin_[n] = viz::band_edge_hz(n) * float(kN) / rate;
    for (auto& d : db_) d.store(kVizFloorDb, std::memory_order_relaxed);
    for (auto& s : ring_) s.store(0.f, std::memory_order_relaxed);
    written_.store(0, std::memory_order_relaxed);
    analysed_at_ = 0;
    seq_.store(0, std::memory_order_relaxed);
}

void Spectrum::push(const float* stereo, int frames) {
    uint32_t w = written_.load(std::memory_order_relaxed);
    for (int i = 0; i < frames; ++i, ++w)
        ring_[w & (kRing - 1)].store(0.5f * (stereo[2 * i] + stereo[2 * i + 1]), std::memory_order_relaxed);
    written_.store(w, std::memory_order_release);
}

void Spectrum::fft() {
    for (int i = 0; i < kN; ++i) {
        const int j = rev_[i];
        if (j > i) {
            float t = re_[i]; re_[i] = re_[j]; re_[j] = t;
            t = im_[i]; im_[i] = im_[j]; im_[j] = t;
        }
    }
    for (int len = 2; len <= kN; len <<= 1) {
        const int half = len >> 1, step = kN / len;
        for (int i = 0; i < kN; i += len) {
            for (int k = 0; k < half; ++k) {
                const float wr = cos_[k * step], wi = sin_[k * step];
                float& ar = re_[i + k]; float& ai = im_[i + k];
                float& br = re_[i + k + half]; float& bi = im_[i + k + half];
                const float tr = br * wr - bi * wi, ti = br * wi + bi * wr;
                br = ar - tr; bi = ai - ti;
                ar += tr; ai += ti;
            }
        }
    }
}

bool Spectrum::analyse() {
    const uint32_t w = written_.load(std::memory_order_acquire);
    if (w == analysed_at_) return false;
    analysed_at_ = w;
    float peak = 0.f;
    for (int i = 0; i < kN; ++i) {
        const float s = ring_[(w - uint32_t(kN) + uint32_t(i)) & (kRing - 1)].load(std::memory_order_relaxed);
        re_[i] = s * win_[i];
        im_[i] = 0.f;
        const float a = s < 0.f ? -s : s;
        peak = a > peak ? a : peak;
    }
    if (peak > 0.f) {
        fft();
        // Power a bin, scaled so a full-scale sine's peak bin reads 1 (Hann: |X| = N / 4).
        const float norm = 16.f / (float(kN) * float(kN));
        for (int k = 0; k < kN / 2; ++k) re_[k] = (re_[k] * re_[k] + im_[k] * im_[k]) * norm;
    }
    for (int n = 0; n < kVizBands; ++n) {
        float p = 0.f;
        if (peak > 0.f) {
            const float a = edge_bin_[n], z = edge_bin_[n + 1];
            const int k0 = int(std::ceil(a)), k1 = int(std::floor(z));
            if (k1 - k0 >= 1) {   // a band at least a bin wide: the bins in it
                for (int k = k0; k <= k1 && k < kN / 2; ++k) p += re_[k];
            } else {               // narrower (the low bands): the power at its centre, between bins
                const float c = 0.5f * (a + z);
                const int k = int(c);
                const float t = c - float(k);
                if (k + 1 < kN / 2) p = re_[k] + (re_[k + 1] - re_[k]) * t;
            }
        }
        const float db = p > 1e-12f ? 10.f * std::log10(p) : kVizFloorDb;
        db_[n].store(db < kVizFloorDb ? kVizFloorDb : db, std::memory_order_relaxed);
    }
    seq_.fetch_add(1, std::memory_order_release);
    return true;
}

void Spectrum::read(float* db, uint32_t* seq) const {
    *seq = seq_.load(std::memory_order_acquire);
    for (int n = 0; n < kVizBands; ++n) db[n] = db_[n].load(std::memory_order_relaxed);
}

}  // namespace kern
