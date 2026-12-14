// KERN platform: float <-> S32 at the ALSA edge (02 §5). Header-only so host tests cover it.
#pragma once
#include <cstdint>

namespace kern::plat {

// -1..1 float to S32_LE with clipping. 2^31 - 128 is the largest float below 2^31, so the cast
// cannot overflow; NaN becomes silence rather than full scale. Plain loop: GCC and Clang vectorize
// it for NEON (no -ffast-math needed for min/max on ordered compares).
inline void float_to_s32(const float* in, int32_t* out, int n) {
    constexpr float kScale = 2147483648.0f;
    constexpr float kMax = 2147483520.0f;
    constexpr float kMin = -2147483648.0f;
    for (int i = 0; i < n; ++i) {
        float x = in[i] * kScale;
        x = (x == x) ? x : 0.0f;
        x = x > kMax ? kMax : x;
        x = x < kMin ? kMin : x;
        out[i] = static_cast<int32_t>(x);
    }
}

inline void s32_to_float(const int32_t* in, float* out, int n) {
    constexpr float kInv = 1.0f / 2147483648.0f;
    for (int i = 0; i < n; ++i) out[i] = static_cast<float>(in[i]) * kInv;
}

// The other two formats a USB interface may offer instead of S32_LE (docs/concept/38 §3), same clipping
// and NaN rules, rounded to nearest. S24_3LE is 3 bytes a sample, little endian, packed.
inline void float_to_s24_3le(const float* in, uint8_t* out, int n) {
    for (int i = 0; i < n; ++i) {
        float x = in[i] * 8388608.0f;
        x = (x == x) ? x : 0.0f;
        x = x > 8388607.0f ? 8388607.0f : x;
        x = x < -8388608.0f ? -8388608.0f : x;
        const int32_t v = static_cast<int32_t>(x < 0 ? x - 0.5f : x + 0.5f);
        out[3 * i] = static_cast<uint8_t>(v & 0xff);
        out[3 * i + 1] = static_cast<uint8_t>((v >> 8) & 0xff);
        out[3 * i + 2] = static_cast<uint8_t>((v >> 16) & 0xff);
    }
}

inline void float_to_s16(const float* in, int16_t* out, int n) {
    for (int i = 0; i < n; ++i) {
        float x = in[i] * 32768.0f;
        x = (x == x) ? x : 0.0f;
        x = x > 32767.0f ? 32767.0f : x;
        x = x < -32768.0f ? -32768.0f : x;
        out[i] = static_cast<int16_t>(x < 0 ? x - 0.5f : x + 0.5f);
    }
}

}  // namespace kern::plat
