// The delay freeze: while FUNC + MUTATE is held, whatever is echoing in the delay loops forever,
// and nothing new goes in.
//
// Enaga's StereoDelay caps its feedback at 0.95 and darkens every pass through its tone filter,
// so a freeze cannot be "feedback to 1". Instead, on the press the delay's feed is cut and the
// next echo period of its WET output is recorded (one delay time, two with ping-pong, which is
// when the pattern of echoes repeats); from then on that recording loops in place of the delay's
// output. Recording forward rather than keeping a history means an idle freeze costs nothing.
// The delay itself keeps running underneath, unfed, so on release it crossfades (5 ms) back to
// the delay's own tail, which has decayed naturally while the loop played.
//
// The seam (review WK-7, 2026-12-12): the recording goes on kFreezeSeamFrames past the period,
// (at most half the period) behind it in the ring, and the first of them after every wrap fade from that tail
// (what followed the period's last frame) into the head, so the loop has no tick. On the first
// pass the tail is recorded as it is played.
//
// Hot loops in stoploops.ti.c.
#pragma once

#include <cstdint>

namespace kern::mach {

constexpr int kFreezeFadeFrames = 256;
constexpr int kFreezeSeamFrames = 256;

class DelayFreeze {
public:
    // Engine-owned: freed with the engine (a test makes hundreds).
    ~DelayFreeze() { delete[] ring_; }
    DelayFreeze() = default;
    DelayFreeze(const DelayFreeze &) = delete;
    DelayFreeze &operator=(const DelayFreeze &) = delete;

    // App::init only: a ring of `max_seconds` of stereo. False when it cannot.
    bool init(float sample_rate, float max_seconds);

    // Held, with the loop's length in frames for a press (clamped to the ring); a release of a
    // loop fades back, a release while still recording simply stops (the output was live).
    void hold(bool held, int loop_frames);

    // The delay's wet output for this block, as two planes: recorded, replaced or crossfaded.
    void process(float *wet_left, float *wet_right, int n);

    bool held() const { return held_; }
    // The ring back to silence (a NaN in it, review AU-1b): a loop held plays silence until let go.
    // Audio thread; no allocation.
    void clear_ring() {
        if (ring_) for (int i = 0; i < 2 * (ring_frames_ + kFreezeSeamFrames); i++) ring_[i] = 0.0f;
        fade_ = fade_ == fade_ ? fade_ : 0.0f;
    }
    // The panic (Mixer::panic): idle and let go, at once. The ring needs no clear: a press
    // records the loop forward before it plays a frame of it. Audio thread.
    void reset() {
        state_ = State::idle;
        held_ = false;
        fade_ = 0.0f;
    }
    bool ring_finite() const {
        float s = 0.0f;
        if (ring_) for (int i = 0; i < 2 * (ring_frames_ + kFreezeSeamFrames); i++) s += ring_[i] - ring_[i];
        return s == 0.0f;
    }
    // Anything to do this block: the mixer then routes the delay through the wet planes.
    bool active() const { return state_ != State::idle; }
    bool looping() const { return state_ == State::looping; }
    int loop_frames() const { return length_; }

private:
    enum class State : uint8_t { idle, recording, looping, releasing };

    float *ring_ = nullptr;
    int ring_frames_ = 0;
    State state_ = State::idle;
    bool held_ = false;
    int length_ = 0;
    int recorded_ = 0;
    int read_ = 0;
    float fade_ = 0.0f;
    int seam_ = 0;    // the tail's room behind the period
    int tail_ = 0;    // how much of it is recorded
    // The loop into the wet planes: each frame moves toward the loop by g (g += g_step first).
    void play(float *left, float *right, int n, float g, float g_step);
};

}  // namespace kern::mach
