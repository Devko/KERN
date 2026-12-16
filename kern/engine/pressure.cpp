// KERN: pad pressure (see pressure.hpp).
#include "pressure.hpp"
#include <cmath>
#include <cstring>

namespace kern {

namespace {
inline float clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
}  // namespace

void PadPressure::init(float rate, int block) {
    const float r = rate > 1.0f ? rate : 44100.0f;
    const float b = float(block > 0 ? block : kMaxBlock);
    rise_ = 1.0f - std::exp(-b / (kRiseMs * 0.001f * r));
    fall_ = 1.0f - std::exp(-b / (kFallMs * 0.001f * r));
    round_ = 1.0f - std::exp(-b / (kRoundMs * 0.001f * r));
    for (int m = 0; m < kMachineCount; ++m) {
        cutoff_[m] = -1;
        for (int i = 0; i < kTrackParams; ++i)
            if (std::strcmp(param_def(MachineId(m), i).name, "CUTOFF") == 0) { cutoff_[m] = int8_t(i); break; }
    }
    for (int t = 0; t < kMaxTracks; ++t) { amount_[t] = kAmountDefault; target_[t] = ext_[t] = stage_[t] = value_[t] = 0.0f; }
    clear_ext();
    rep_target_ = rep_value_ = rep_from_ = 1.0f;
}

float PadPressure::shape(float pressure) {
    const float p = clamp(pressure, 0.0f, 1.0f);
    return p <= kDeadZone ? 0.0f : (p - kDeadZone) / (1.0f - kDeadZone);
}

float PadPressure::step(float& v, float target) const {
    v += (target - v) * (target > v ? rise_ : fall_);
    if (std::fabs(target - v) < 1e-4f) v = target;
    return v;
}

bool PadPressure::command(const Command& c) {
    if (c.type == Cmd::PadPressure) {
        const float f = shape(c.f);
        if (c.a == 1) rep_target_ = c.b ? 1.0f : f;            // repeat route: released = full loop
        else if (c.a == 2) {
            if (c.track < kMaxTracks) {
                ext_[c.track] = c.b ? 0.f : f;
                (c.step == 1 ? wheel_ : after_)[c.track] = ext_[c.track];
            }
        }
        else if (c.track < kMaxTracks) target_[c.track] = c.b ? 0.0f : f;
        return true;
    }
    if (c.type == Cmd::SetPressureAmount) {
        if (c.track < kMaxTracks) amount_[c.track] = clamp(c.f, -1.0f, 1.0f);
        return true;
    }
    return false;
}

void PadPressure::apply(int t, MachineId m, float* v, bool route_pressure, bool route_wheel) {
    if (t < 0 || t >= kMaxTracks) return;
    // Both poles run on the modulation (amount x pressure), so a squeeze, a release and an amount
    // turned while squeezing all glide. Rise and fall are by size: a negative amount closes the
    // filter with the same feel.
    // Preserve last-controller-wins on tracks without independent keygroup routes.
    const float at = after_[t] > target_[t] ? after_[t] : target_[t];
    step(key_after_[t], at);
    step(key_wheel_[t], wheel_[t]);
    float control = ext_[t] > target_[t] ? ext_[t] : target_[t];
    if (route_pressure) control = route_wheel ? 0.f : wheel_[t];
    else if (route_wheel) control = at;
    const float goal = amount_[t] * control;
    float& s1 = stage_[t];
    s1 += (goal - s1) * (std::fabs(goal) > std::fabs(s1) ? rise_ : fall_);
    if (std::fabs(goal - s1) < 1e-5f) s1 = goal;
    float& s2 = value_[t];
    s2 += (s1 - s2) * round_;
    if (std::fabs(s1 - s2) < 1e-5f) s2 = s1;
    const int k = cutoff_param(m);
    if (s2 == 0.0f || k < 0) return;
    v[k] = clamp(v[k] + s2, 0.0f, 1.0f);
}

void PadPressure::repeat_pre(const float* out, int frames, bool repeat_active) {
    rep_from_ = rep_value_;
    step(rep_value_, rep_target_);
    dry_valid_ = repeat_active && frames <= kMaxBlock && (rep_from_ < 1.0f || rep_value_ < 1.0f);
    if (dry_valid_) std::memcpy(dry_, out, sizeof(float) * size_t(2 * frames));
}

void PadPressure::repeat_post(float* out, int frames) {
    if (!dry_valid_) return;
    // Linear ramp from last block's level to this one's: no step at the block edge.
    const float d = (rep_value_ - rep_from_) / float(frames);
    float g = rep_from_;
    for (int i = 0; i < frames; ++i) {
        g += d;
        out[2 * i] = dry_[2 * i] + g * (out[2 * i] - dry_[2 * i]);
        out[2 * i + 1] = dry_[2 * i + 1] + g * (out[2 * i + 1] - dry_[2 * i + 1]);
    }
    dry_valid_ = false;
}

void PadPressure::reset() {
    for (int t = 0; t < kMaxTracks; ++t) target_[t] = 0.0f;
    rep_target_ = 1.0f;
}

void PadPressure::release(int t) {
    if (t >= 0 && t < kMaxTracks) target_[t] = 0.0f;
}

}  // namespace kern
