// The delay freeze. dsp/freeze.hpp has the design.
#include <new>
#include "freeze.hpp"

#include "stoploops.h"

#include <cstddef>

namespace kern::mach {

bool DelayFreeze::init(float sample_rate, float max_seconds) {
    const float rate = sample_rate > 1.0f ? sample_rate : 44100.0f;
    ring_frames_ = int(rate * max_seconds);
    if (ring_frames_ < 2) ring_frames_ = 2;
    // The longest period, and behind it the room for the seam's tail.
    const int frames = ring_frames_ + kFreezeSeamFrames;
    ring_ = new (std::nothrow) float[2 * std::size_t(frames)];
    if (ring_ == nullptr) return false;
    for (int i = 0; i < 2 * frames; i++) ring_[i] = 0.0f;
    state_ = State::idle;
    held_ = false;
    return true;
}

void DelayFreeze::hold(bool held, int loop_frames) {
    if (held == held_) return;
    held_ = held;
    if (held) {
        if (ring_ == nullptr) return;
        length_ = loop_frames < 2 ? 2 : (loop_frames > ring_frames_ ? ring_frames_ : loop_frames);
        recorded_ = 0;
        read_ = 0;
        seam_ = length_ / 2 < kFreezeSeamFrames ? length_ / 2 : kFreezeSeamFrames;   // a short period: half
        tail_ = 0;
        state_ = State::recording;
        return;
    }
    if (state_ == State::looping) {
        state_ = State::releasing;
        fade_ = 1.0f;
    } else {
        state_ = State::idle;
    }
}

void DelayFreeze::process(float *wet_left, float *wet_right, int n) {
    if (n <= 0) return;
    int done = 0;
    if (state_ == State::recording) {
        const int room = length_ - recorded_;
        const int m = n < room ? n : room;
        kmach_freeze_capture(ring_, recorded_, wet_left, wet_right, m);
        recorded_ += m;
        done = m;
        if (recorded_ < length_) return;
        state_ = State::looping;
        read_ = 0;
    }
    if (state_ == State::looping) {
        if (tail_ < seam_) {   // the first pass: what the delay plays now is the tail
            if (read_ == tail_) {
                const int room = seam_ - tail_;
                const int m = n - done < room ? n - done : room;
                kmach_freeze_capture(ring_, length_ + tail_, wet_left + done, wet_right + done, m);
                tail_ += m;
            } else {
                seam_ = tail_;
            }
        }
        play(wet_left + done, wet_right + done, n - done, 1.0f, 0.0f);
        return;
    }
    if (state_ == State::releasing) {
        const float step = -1.0f / float(kFreezeFadeFrames);
        play(wet_left, wet_right, n, fade_, step);
        fade_ += step * float(n);
        if (fade_ <= 0.0f) state_ = State::idle;
    }
}

void DelayFreeze::play(float *left, float *right, int n, float g, float g_step) {
    if (tail_ == 0) {   // no tail yet: the plain loop
        kmach_freeze_play(ring_, length_, &read_, left, right, n, g, g_step);
        return;
    }
    const float *tail = ring_ + 2 * length_;
    const float inv = 1.0f / float(seam_);
    int r = read_;
    for (int i = 0; i < n; i++) {
        g += g_step;
        g = g < 0.0f ? 0.0f : (g > 1.0f ? 1.0f : g);
        float l = ring_[2 * r], rr = ring_[2 * r + 1];
        if (r < tail_) {
            const float t = (float(r) + 0.5f) * inv;
            l = tail[2 * r] + (l - tail[2 * r]) * t;
            rr = tail[2 * r + 1] + (rr - tail[2 * r + 1]) * t;
        }
        left[i] += (l - left[i]) * g;
        right[i] += (rr - right[i]) * g;
        r = r + 1 >= length_ ? 0 : r + 1;
    }
    read_ = r;
}

}  // namespace kern::mach
