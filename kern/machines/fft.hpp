// In-place radix-2 transform shared by the visualizer and the spectral slot.
// Tables are built at init. The sign of the sine table chooses the direction.
#pragma once
#include <cstdint>

namespace kern::mach {

template<int kN>
inline void fft(float *re_, float *im_, const uint16_t *rev_, const float *cos_, const float *sin_) {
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

}  // namespace kern::mach
