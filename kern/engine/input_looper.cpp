// The INPUT LOOPER's DSP (input_looper.hpp, docs/concept/31-input-looper.md).
#include "input_looper.hpp"

#include <cmath>
#include <cstring>
#include <new>

namespace kern {

namespace {
constexpr float kSmooth = 1.0f / 128.0f;   // the loop's level, per frame (2.9 ms)
constexpr float kRampStep = 1.0f / float(InputLooper::kRamp);
}  // namespace

InputLooper::~InputLooper() { delete[] pool_; }

bool InputLooper::init(uint32_t pool_frames, uint32_t rate) {
    if (pool_ != nullptr || pool_frames < 4u * kMinFrames) return false;
    pool_ = new (std::nothrow) float[size_t(pool_frames) * 2u];
    if (pool_ == nullptr) return false;
    for (size_t i = 0; i < size_t(pool_frames) * 2u; i++) pool_[i] = 0.0f;   // touched here, not on the audio thread
    pool_frames_ = pool_frames;
    cap_ = pool_frames / 2u;
    rate_ = rate ? rate : 44100u;
    return true;
}

// --- gestures ---------------------------------------------------------------------------------------

bool InputLooper::press(const char** why) {
    static const char* none = "";
    if (why) *why = none;
    switch (state_) {
        case State::Idle:
            if (pool_ == nullptr) {
                if (why) *why = "no memory for a loop";
                return false;
            }
            state_ = State::Armed;
            end_pending_ = finish_now_ = false;
            return true;
        case State::Armed:
            state_ = State::Idle;
            return true;
        case State::Recording:
            if (grid_rec_ && !end_pending_) end_pending_ = true;
            else finish_now_ = true;
            return true;
        case State::Playing:
            if (top_ >= max_layers_) {
                if (why) *why = "layers full: UNDO or CLEAR";
                return false;
            }
            if (waiting()) {
                if (why) *why = "waits for its bar line";
                return false;
            }
            punch_in();
            return true;
        case State::Overdub:
            state_ = State::Playing;   // the layer's ramp out runs in process()
            return true;
    }
    return false;
}

void InputLooper::punch_in() {
    const int k = top_;
    layer_[k] = Layer{pos_, 0, 0};
    w_[k] = 1.0f;
    cur_ = k;
    top_++;
    n_layers_ = top_;
    trim_ = false;
    state_ = State::Overdub;
}

bool InputLooper::undo() {
    if (state_ == State::Overdub) {   // the layer being recorded: gone for good
        top_--;
        trim_ = true;
        state_ = top_ > 0 ? State::Playing : State::Idle;
        return true;
    }
    if (state_ == State::Playing && top_ > 0) {
        top_--;
        if (top_ == 0) state_ = State::Idle;   // empty; REDO brings it back
        return true;
    }
    if (state_ == State::Idle && top_ > 0) {   // fading out after a first undo: nothing more
        return false;
    }
    return false;
}

bool InputLooper::redo() {
    if ((state_ != State::Playing && state_ != State::Idle) || top_ >= n_layers_ || trim_ || len_ == 0) return false;
    if (top_ == 0) {
        state_ = State::Playing;
        pos_ = 0;
        need_sync_ = grid_;
        first_cycle_ = false;
        jump_left_ = 0;
        gain_ = 0.0f;
    }
    top_++;
    return true;
}

void InputLooper::clear() {
    switch (state_) {
        case State::Armed: case State::Recording:
            state_ = State::Idle;
            rec_frames_ = 0;
            return;
        default: break;
    }
    if (n_layers_ == 0) return;
    top_ = 0;
    trim_ = true;   // the layers fade out, then are gone (redo too)
    state_ = State::Idle;
}

void InputLooper::panic() {
    if (state_ == State::Armed || state_ == State::Recording) {
        state_ = State::Idle;
        rec_frames_ = 0;
    } else if (state_ == State::Overdub) {
        state_ = State::Playing;
    }
    muted_ = true;
    pause_monitor();
}

// --- helpers ----------------------------------------------------------------------------------------

bool InputLooper::monitoring() const {
    if (monitor_paused_) return false;
    if (monitor_ == Monitor::Always) return true;
    if (monitor_ == Monitor::Off) return false;
    return state_ == State::Armed || state_ == State::Recording || state_ == State::Overdub || rec_gain_ > 0.0f;
}

uint32_t InputLooper::want_pos(int32_t bar) const {
    const int32_t b = bars_ > 0 ? bars_ : 1;
    int32_t into = (bar - origin_) % b;
    if (into < 0) into += b;
    return uint32_t((uint64_t(uint32_t(into)) * len_) / uint32_t(b));
}

void InputLooper::read(uint32_t p, float& l, float& r) const {
    l = r = 0.0f;
    for (int k = 0; k < n_layers_; k++) {
        const float w = w_[k];
        if (w <= 0.0f) continue;
        const float* d = data(k) + 2u * p;
        if (k == 0) {
            if (p < kSeam) {   // the join with the tail recorded past the first pass's end
                const float a = float(p + 1u) / float(kSeam + 1u);
                l += w * (d[0] * a + tail_[2u * p] * (1.0f - a));
                r += w * (d[1] * a + tail_[2u * p + 1u] * (1.0f - a));
            } else {
                l += w * d[0];
                r += w * d[1];
            }
            continue;
        }
        const Layer& y = layer_[k];
        uint32_t off = p >= y.start ? p - y.start : p + len_ - y.start;
        if (off >= y.covered) continue;
        l += w * d[0];
        r += w * d[1];
    }
}

void InputLooper::begin_record(const Ctx& c, int32_t bar) {
    n_layers_ = top_ = 0;
    trim_ = false;
    for (int k = 0; k < kMaxLayers; k++) w_[k] = 0.0f;
    len_ = 0;
    rec_frames_ = 0;
    grid_rec_ = start_ == Start::Bar;
    origin_ = bar;
    bars_seen_ = 0;
    target_bars_ = grid_rec_ ? want_bars_ : 0;
    target_frames_ = (!grid_rec_ && want_bars_ > 0) ? uint32_t(double(want_bars_) * double(c.bar_frames) + 0.5) : 0u;
    rec_bpm_ = c.bpm;
    state_ = State::Recording;
}

void InputLooper::finish_first(bool grid_ok) {
    end_pending_ = finish_now_ = false;
    if (rec_frames_ < kMinFrames) {   // a press by mistake
        state_ = State::Idle;
        rec_frames_ = 0;
        dropped_short_ = true;
        return;
    }
    len_ = rec_frames_;
    grid_ = grid_ok && bars_seen_ > 0;
    bars_ = grid_ ? bars_seen_ : 0;
    max_layers_ = int(pool_frames_ / len_);
    if (max_layers_ > kMaxLayers) max_layers_ = kMaxLayers;
    n_layers_ = top_ = 1;
    layer_[0] = Layer{0, len_, len_};
    w_[0] = 1.0f;
    for (int k = 1; k < kMaxLayers; k++) w_[k] = 0.0f;
    state_ = State::Playing;
    pos_ = 0;
    need_sync_ = false;
    first_cycle_ = true;
    jump_left_ = 0;
    rec_gain_ = 0.0f;
    gain_ = muted_ ? 0.0f : level_;   // the loop's first frame at full level: a downbeat keeps its attack
}

// --- the block --------------------------------------------------------------------------------------

void InputLooper::process(const float* in, int frames, const Ctx& c, float* raw, float* heard) {
    std::memset(raw, 0, sizeof(float) * size_t(2 * frames));
    std::memset(heard, 0, sizeof(float) * size_t(2 * frames));
    wrap_frame_ = -1;
    dropped_short_ = false;
    const bool edge_stop = was_playing_ && !c.playing;
    was_playing_ = c.playing;

    if (state_ == State::Idle && n_layers_ == 0) {   // nothing: the cheap path
        if (monitor_ == Monitor::Always && monitoring() && in != nullptr)
            std::memcpy(heard, in, sizeof(float) * size_t(2 * frames));
        return;
    }

    if (edge_stop) {   // the transport stopped
        if (state_ == State::Recording && grid_rec_) finish_now_ = true;   // ends where it stopped: a free loop
        if (state_ == State::Overdub) state_ = State::Playing;
        if (grid_ && has_loop()) need_sync_ = true;
    }

    for (int i = 0; i < frames; i++) {
        const float il = in ? in[2 * i] : 0.0f;
        const float ir = in ? in[2 * i + 1] : 0.0f;

        if (c.bar_frame == i) {   // a bar line falls on this frame
            const int32_t b = c.bar;
            if (state_ == State::Armed && start_ == Start::Bar) {
                begin_record(c, b);
            } else if (state_ == State::Recording && grid_rec_) {
                bars_seen_++;
                if (end_pending_ || (target_bars_ > 0 && bars_seen_ >= target_bars_)) finish_first(true);
            } else if (grid_ && n_layers_ > 0) {
                const uint32_t want = want_pos(b);
                if (need_sync_) {
                    if (want == 0) {   // the loop's own bar line: it starts here
                        need_sync_ = false;
                        pos_ = 0;
                        jump_left_ = 0;
                    }
                } else {
                    const uint32_t d = pos_ >= want ? pos_ - want : want - pos_;
                    const uint32_t apart = d < len_ - d ? d : len_ - d;
                    if ((want == 0 && apart > 0u) || apart > kLost) {
                        jump_from_ = pos_;
                        jump_left_ = kJump;
                        pos_ = want;
                    }
                }
            }
        }
        if (state_ == State::Armed && start_ == Start::Now) begin_record(c, 0);
        if (state_ == State::Armed && start_ == Start::Level &&
            (std::fabs(il) > kStartLevel || std::fabs(ir) > kStartLevel)) begin_record(c, 0);
        if (state_ == State::Recording && finish_now_) finish_first(false);

        if (state_ == State::Recording) {
            float* d = pool_ + 2u * size_t(rec_frames_);
            d[0] = il;
            d[1] = ir;
            rec_frames_++;
            if (target_frames_ > 0 && rec_frames_ >= target_frames_) finish_first(false);
            else if (rec_frames_ >= cap_) finish_first(false);
        } else if (n_layers_ > 0) {   // a loop (or its layers fading out)
            // the layer weights: undo and redo fade
            bool all_off = true;
            for (int k = 0; k < n_layers_; k++) {
                const float t = k < top_ ? 1.0f : 0.0f;
                if (w_[k] < t) w_[k] = w_[k] + kRampStep > t ? t : w_[k] + kRampStep;
                else if (w_[k] > t) w_[k] = w_[k] - kRampStep < t ? t : w_[k] - kRampStep;
                if (k >= top_ && w_[k] > 0.0f) all_off = false;
            }
            if (all_off && trim_) {
                n_layers_ = top_;
                trim_ = false;
                if (n_layers_ == 0) state_ = State::Idle;
            }
            if (n_layers_ == 0) continue;

            if (first_cycle_ && pos_ < kSeam) {   // the tail: what follows the first pass's end
                tail_[2 * pos_] = il;
                tail_[2 * pos_ + 1] = ir;
                if (pos_ == kSeam - 1) first_cycle_ = false;
            }
            if (pos_ == 0 && !need_sync_ && wrap_frame_ < 0 && top_ > 0) wrap_frame_ = i;

            float l, r;
            read(pos_, l, r);
            if (jump_left_ > 0) {
                float ol, orr;
                read(jump_from_, ol, orr);
                const float f = float(jump_left_) / float(kJump);
                l = l * (1.0f - f) + ol * f;
                r = r * (1.0f - f) + orr * f;
                jump_left_--;
                jump_from_ = jump_from_ + 1 >= len_ ? 0 : jump_from_ + 1;
            }
            raw[2 * i] = l;
            raw[2 * i + 1] = r;

            // overdub: the input into the layer, after it was read
            const float rt = state_ == State::Overdub ? 1.0f : 0.0f;
            if (rec_gain_ < rt) rec_gain_ = rec_gain_ + kRampStep > rt ? rt : rec_gain_ + kRampStep;
            else if (rec_gain_ > rt) rec_gain_ = rec_gain_ - kRampStep < rt ? rt : rec_gain_ - kRampStep;
            if (rec_gain_ > 0.0f && cur_ >= 0 && cur_ < n_layers_) {
                Layer& y = layer_[cur_];
                float* d = data(cur_) + 2u * pos_;
                if (y.written < len_) {
                    d[0] = il * rec_gain_;
                    d[1] = ir * rec_gain_;
                } else {
                    d[0] += il * rec_gain_;
                    d[1] += ir * rec_gain_;
                }
                y.written++;
                if (y.covered < len_) y.covered++;
            }

            const float gt = (muted_ || (grid_ && need_sync_)) ? 0.0f : level_;
            gain_ += (gt - gain_) * kSmooth;
            heard[2 * i] = l * gain_;
            heard[2 * i + 1] = r * gain_;

            if (++pos_ >= len_) pos_ = 0;
        }

        if (monitoring()) {
            heard[2 * i] += il;
            heard[2 * i + 1] += ir;
        }
    }
}

}  // namespace kern
