// KERN: the MOD slots' shapes and settings (core/mod.hpp).
#include "mod.hpp"

#include <cmath>

namespace kern {

namespace {
uint32_t hash32(uint32_t x) {   // a small integer hash (lowbias32)
    x ^= x >> 16; x *= 0x7feb352dU;
    x ^= x >> 15; x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}
}  // namespace

float mod_free_hz(uint8_t rate) {
    const float r = float(rate > 127 ? 127 : rate) * (1.0f / 127.0f);
    return 0.05f * std::exp2(r * 8.6439f);   // log2(400): 0.05 .. 20 Hz
}

float mod_wave(int shape, double phase, uint32_t cycle, uint32_t seed) {
    phase -= std::floor(phase);
    const float u = float(phase);
    switch (shape) {
        case kModSine: return std::cos(6.2831853f * u);
        case kModRampUp: return 2.0f * u - 1.0f;
        case kModRampDown: return 1.0f - 2.0f * u;
        case kModSquare: return u < 0.5f ? 1.0f : -1.0f;
        case kModSampleHold: return float(hash32(cycle * 0x9E3779B1U + seed) >> 8) * (2.0f / 16777215.0f) - 1.0f;
        default: return 4.0f * std::fabs(u - 0.5f) - 1.0f;   // the triangle: +1 at the start, -1 half way
    }
}

bool mod_field_exists(int slot, ModField f) {
    if (f >= ModField::Count) return false;
    return slot != 0 || (f != ModField::Depth && f != ModField::Dest);
}
int mod_field_min(int, ModField f) { return f == ModField::Depth ? -64 : 0; }
int mod_field_max(int, ModField f) {
    switch (f) {
        case ModField::Shape: return kModShapes - 1;
        case ModField::Free: case ModField::Retrig: return 1;
        case ModField::Rate: return 127;
        case ModField::Depth: return 63;
        case ModField::Dest: return 16;   // kLfoDests - 1
        default: return 0;
    }
}
int mod_field_value(const Mod& m, ModField f) {
    switch (f) {
        case ModField::Shape: return m.shape;
        case ModField::Free: return (m.mode & kModFree) ? 1 : 0;
        case ModField::Retrig: return (m.mode & kModRetrig) ? 1 : 0;
        case ModField::Rate: return m.rate;
        case ModField::Depth: return m.depth;
        case ModField::Dest: return m.dest;
        default: return 0;
    }
}
void mod_field_assign(Mod& m, ModField f, int v) {
    const int lo = mod_field_min(0, f), hi = mod_field_max(0, f);
    v = v < lo ? lo : (v > hi ? hi : v);
    switch (f) {
        case ModField::Shape: m.shape = uint8_t(v); break;
        case ModField::Free: m.mode = uint8_t(v ? (m.mode | kModFree) : (m.mode & ~kModFree)); break;
        case ModField::Retrig: m.mode = uint8_t(v ? (m.mode | kModRetrig) : (m.mode & ~kModRetrig)); break;
        case ModField::Rate: m.rate = uint8_t(v); break;
        case ModField::Depth: m.depth = int8_t(v); break;
        case ModField::Dest: m.dest = uint8_t(v); break;
        default: break;
    }
}
const char* mod_shape_name(int shape) {
    static constexpr const char* k[kModShapes] = {"TRI", "SINE", "RAMP+", "RAMP-", "SQR", "S+H"};
    return shape >= 0 && shape < kModShapes ? k[shape] : "TRI";
}
const char* mod_field_name(ModField f) {
    static constexpr const char* k[int(ModField::Count)] = {"SHAPE", "FREE", "RETRIG", "RATE", "DEPTH", "DEST"};
    return int(f) < int(ModField::Count) ? k[int(f)] : "";
}

}  // namespace kern
