// Beat repeat. dsp/repeat.hpp has the design; the per-sample work is in repeatloops.ti.c.
#include "repeat.hpp"

#include "repeatloops.h"

#include "kern_abi.h"

#include <cstddef>
#include <new>

namespace kern::mach {
namespace {

// The tick figures in repeat_length_ticks are note values at 96 PPQN, so they are only note
// values if that is what the clock runs at.
static_assert(KERN_CLOCK_PPQN == 96,
              "repeat_length_ticks spells its note values in 96ths of a quarter note");

int clamp_int(int value, int low, int high) {
    return value < low ? low : (value > high ? high : value);
}

}  // namespace

const char *repeat_length_name(RepeatLength length) {
    switch (length) {
        case RepeatLength::quarter:           return "1/4";
        case RepeatLength::eighth:            return "1/8";
        case RepeatLength::sixteenth:         return "1/16";
        case RepeatLength::thirty_second:     return "1/32";
        case RepeatLength::quarter_triplet:   return "1/4T";
        case RepeatLength::eighth_triplet:    return "1/8T";
        case RepeatLength::sixteenth_triplet: return "1/16T";
        default:                              return "?";
    }
}

RepeatLength repeat_length_step(RepeatLength length, int direction) {
    static const RepeatLength kByTicks[] = {
        RepeatLength::quarter,         RepeatLength::quarter_triplet, RepeatLength::eighth,
        RepeatLength::eighth_triplet,  RepeatLength::sixteenth,       RepeatLength::sixteenth_triplet,
        RepeatLength::thirty_second,
    };
    constexpr int kCount = int(sizeof kByTicks / sizeof kByTicks[0]);
    static_assert(kCount == int(RepeatLength::count), "every length has a place in the walk");
    int at = 0;
    for (int i = 0; i < kCount; i++) at = kByTicks[i] == length ? i : at;
    const int next = at + (direction > 0 ? 1 : (direction < 0 ? -1 : 0));
    return kByTicks[next < 0 ? 0 : (next >= kCount ? kCount - 1 : next)];
}

bool BeatRepeat::init(float sample_rate) {
    const float rate = sample_rate > 1.0f ? sample_rate : 44100.0f;
    ring_frames_ = int(rate * kRepeatSeconds);
    if (ring_frames_ < 2) ring_frames_ = 2;

    // Interleaved stereo, so two floats a frame. 2.93 MiB at 48 kHz.
    ring_ = new (std::nothrow) float[2 * std::size_t(ring_frames_)];
    if (ring_ == nullptr) return false;
    for (int i = 0; i < 2 * ring_frames_; i++) ring_[i] = 0.0f;

    captured_ = 0;
    write_ = 0;
    held_ = false;
    pitch_down_ = false;
    start_ = 0;
    length_ = 0;
    offset_ = 0;
    frac_ = 0;
    wanted_ = 0;
    seam_ = 0;
    inv_seam_ = 0.0f;
    press_left_ = 0;
    release_left_ = 0;
    return true;
}

void BeatRepeat::set(uint32_t loop_frames, bool pitch_down) {
    // Clamped to the ring. Clamping to what has been CAPTURED happens on the press instead,
    // because the ring fills as the transport runs and the answer changes between now and then.
    wanted_ = clamp_int(int(loop_frames), 1, ring_frames_);
    pitch_down_ = pitch_down;
}

void BeatRepeat::hold(bool held) {
    if (held == held_) return;
    held_ = held;
    if (!held_) {
        // Back to the live master over kFadeFrames; the loop plays on under the fade.
        release_left_ = length_ > 0 ? kFadeFrames : 0;
        press_left_ = 0;
        return;
    }
    // A press during a release's fade starts a new loop, faded in from what is heard now (the
    // live master, near enough: the old loop is at most kFadeFrames from gone).
    release_left_ = 0;

    // The press. The loop is the last `wanted_` frames of what has been captured, which is where
    // the write cursor is now.
    const int available = captured_ < ring_frames_ ? captured_ : ring_frames_;
    length_ = clamp_int(wanted_, 0, available);
    if (length_ <= 0) {
        // Nothing has been captured yet -- the transport has only just started. Holding loops
        // nothing rather than a ring of silence, and `active()` says so, so the caller leaves
        // the live master alone.
        return;
    }
    start_ = write_ - length_;
    start_ = start_ < 0 ? start_ + ring_frames_ : start_;
    offset_ = 0;
    frac_ = 0;
    // The seam reads up to kFadeFrames before the start: only what was captured.
    int seam = kFadeFrames;
    seam = seam < length_ / 4 ? seam : length_ / 4;
    seam = seam < available - length_ ? seam : available - length_;
    seam_ = seam > 0 ? seam : 0;
    inv_seam_ = seam_ > 0 ? 1.0f / float(seam_) : 0.0f;
    press_left_ = kFadeFrames;
}

void BeatRepeat::process(float *interleaved, int frames) {
    if (ring_ == nullptr || frames <= 0) return;

    if (!active()) {
        // Idle: the ring follows the master, and the output is untouched.
        capture(interleaved, frames);
        return;
    }

    // Held: the output IS the loop, and nothing is captured -- see dsp/repeat.hpp on why the
    // repeat must not record itself. Releasing: the live master is captured again while the loop
    // fades out over it.
    //
    // Half rate is an exact (0, 2^31) step, so an octave down is not an approximation.
    const int step_int = pitch_down_ ? 0 : 1;
    const uint32_t step_frac = pitch_down_ ? 0x80000000u : 0u;
    constexpr float kStep = 1.0f / float(kFadeFrames);
    for (int done = 0; done < frames;) {
        const int n = frames - done < kChunk ? frames - done : kChunk;
        float *io = interleaved + 2 * done;
        kmach_repeat_play_seam(ring_, ring_frames_, start_, length_, seam_, inv_seam_, &offset_,
                                &frac_, step_int, step_frac, loop_, n);
        if (release_left_ > 0) {
            capture(io, n);
            for (int i = 0; i < n; i++) {
                const float w = release_left_ > 0 ? float(release_left_) * kStep : 0.0f;   // loop's share
                io[2 * i] += w * (loop_[2 * i] - io[2 * i]);
                io[2 * i + 1] += w * (loop_[2 * i + 1] - io[2 * i + 1]);
                release_left_ -= release_left_ > 0 ? 1 : 0;
            }
            if (release_left_ == 0) length_ = 0;
        } else {
            for (int i = 0; i < n; i++) {
                const float w = 1.0f - float(press_left_) * kStep;   // the loop's share
                io[2 * i] += w * (loop_[2 * i] - io[2 * i]);
                io[2 * i + 1] += w * (loop_[2 * i + 1] - io[2 * i + 1]);
                press_left_ -= press_left_ > 0 ? 1 : 0;
            }
        }
        done += n;
    }
}

void BeatRepeat::capture(const float *interleaved, int frames) {
    write_ = kmach_repeat_capture(ring_, ring_frames_, write_, interleaved, frames);
    captured_ += frames;
    if (captured_ > ring_frames_) captured_ = ring_frames_;
}

}  // namespace kern::mach
