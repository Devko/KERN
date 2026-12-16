// Momentary level comparison at one point in the live insert or return chain.
// Preserve the wet path (including delay tails), measuring the same input frames
// on each side. The trim belongs only to the held dry comparison.
#pragma once
#include "kern_abi.h"
#include <algorithm>
#include <cmath>

namespace kern::mach {
class FxListen {
public:
    void start(float rate) {
        frames_ = 0;
        window_ = std::max(1, int(rate * .25f));
        step_ = 1.f / std::max(1.f, rate * .02f);
        dry_ = heard_ = 0;
        gain_ = 1.f;
        blend_ = 0;
        held_ = true;
        ready_ = false;
    }
    void release() { held_ = false; }
    bool active() const { return held_ || blend_ > 0.f; }
    bool ready() const { return ready_; }
    float db() const { return 20.f * std::log10(gain_); }

    void before(const float* l, const float* r, int n) {
        std::copy_n(l, n, left_);
        std::copy_n(r, n, right_);
    }
    void after(float* l, float* r, int n) {
        if (!active()) return;
        if (!ready_) {
            for (int i = 0; i < n; ++i) {
                dry_ += left_[i] * left_[i] + right_[i] * right_[i];
                heard_ += l[i] * l[i] + r[i] * r[i];
            }
            frames_ += n;
            if (frames_ < window_) return;
            // Silence on either side cannot provide a reliable loudness reference.
            if (dry_ > frames_ * 2.e-8 && heard_ > frames_ * 2.e-8 &&
                std::isfinite(dry_) && std::isfinite(heard_)) {
                gain_ = std::clamp(float(std::sqrt(heard_ / dry_)), .25118864f, 1.9952623f);
                ready_ = true;
            }
            frames_ = 0;
            dry_ = heard_ = 0;
            if (!ready_) return;
        }
        for (int i = 0; i < n; ++i) {
            blend_ = std::clamp(blend_ + (held_ ? step_ : -step_), 0.f, 1.f);
            if (!held_ && blend_ == 0.f) break;
            // Zero slope at the wet and dry endpoints, including lost-touch release.
            const float mix = blend_ * blend_ * (3.f - 2.f * blend_);
            l[i] += (left_[i] * gain_ - l[i]) * mix;
            r[i] += (right_[i] * gain_ - r[i]) * mix;
        }
    }

private:
    float left_[KERN_BLOCK_FRAMES]{}, right_[KERN_BLOCK_FRAMES]{};
    double dry_ = 0, heard_ = 0;
    float gain_ = 1.f, step_ = 0.f, blend_ = 0.f;
    int window_ = 0, frames_ = 0;
    bool held_ = false, ready_ = false;
};
}  // namespace kern::mach
