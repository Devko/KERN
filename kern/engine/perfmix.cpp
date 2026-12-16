// The performance mixer, kill EQ switches and master looper in the engine (perfmix.hpp).
#include "perfmix.hpp"

#include <new>

namespace kern {
namespace {

constexpr int kSendDelay = 14;    // TrackParams bytes: SNA (machines/chain.hpp)
constexpr int kSendReverb = 15;   // SNB

uint8_t clamp_amount(int v) { return uint8_t(v < 0 ? 0 : (v > int(kPerfAmountMax) ? int(kPerfAmountMax) : v)); }

}  // namespace

PerfMix::~PerfMix() { delete[] loop_buffer_; }

bool PerfMix::init(float sample_rate, bool enable_looper) {
    rate_ = sample_rate > 1.0f ? sample_rate : 44100.0f;
    if (!tape_.init(rate_)) return false;
    fx_dsp_.init(rate_);
    if (!enable_looper) return true;
    loop_capacity_ = uint32_t(kLooperSeconds * rate_);
    // The longest take, and behind it the room for its seam's tail (machines/looper.hpp).
    const uint32_t frames = loop_capacity_ + mach::kLoopSeamFrames;
    loop_buffer_ = new (std::nothrow) int16_t[2u * frames];
    if (loop_buffer_ == nullptr) return false;
    for (uint32_t i = 0; i < 2u * frames; i++) loop_buffer_[i] = 0;   // touched now, not on the audio thread
    looper_.attach(loop_buffer_, frames);
    return true;
}

void PerfMix::set_now(PerfFx fx, uint8_t amount) {
    fx_ = fx;
    amount_ = amount;
}

const char* PerfMix::command(const Command& c, float bpm, float frames_per_bar) {
    switch (c.type) {
        case Cmd::PerfFx: {
            const PerfFx fx = c.a > 0 && c.a < int(PerfFx::count) ? PerfFx(c.a) : PerfFx::none;
            if (perf_fx_is_control(fx)) return nullptr;   // the looper and the morph have their own
            const uint8_t asked = fx == PerfFx::none ? 0 : clamp_amount(c.b);
            const uint8_t amount = perf_depth_amount(asked, depth(int(fx)));
            target_fx_ = fx;
            target_amount_ = amount;
            asked_amount_ = asked;
            const bool glide = c.param != 0;
            const uint32_t ms = !glide ? 0u : perf_ride_ms(fx, time(int(fx)), glide_, bpm, amount == 0, bar_beats_);
            if (ms == 0) {
                riding_ = false;
                set_now(fx, amount);
            } else {
                ride_ = PerfRide{fx_, amount_, fx, amount, ms};
                ride_ms_ = 0.0f;
                riding_ = true;
            }
            return nullptr;
        }
        case Cmd::PerfLooper:
            if (!loop_buffer_) return nullptr;
            if (c.a == 0) {
                looper_mix_ = clamp_amount(c.b);
                loop_leaving_ = false;
            } else if (c.a == 3) {
                looper_mix_ = clamp_amount(int(looper_mix_) + int(c.f * float(kPerfAmountMax) + (c.f < 0 ? -0.5f : 0.5f)));
                loop_leaving_ = false;
            } else if (c.a == 1) {
                // Bars into frames; halved until the take fits (8 bars fit down to 64 BPM).
                uint32_t bars = c.b >= 8 ? 8u : (c.b >= 4 ? 4u : (c.b >= 2 ? 2u : 1u));
                float frames = float(bars) * frames_per_bar;
                while (bars > 1u && frames > float(loop_capacity_)) {
                    bars >>= 1;
                    frames *= 0.5f;
                }
                if (frames < 1.0f || !looper_.arm(uint32_t(frames + 0.5f), bars)) return "Looper: can't record now";
                loop_leaving_ = false;
                if (looper_mix_ == 0) looper_mix_ = kPerfAmountMax;
                return nullptr;
            } else if (c.a == 2) {
                // Anything heard (a loop playing, or still playing under a new take armed: WK-5)
                // fades over a block, then clears; a cut would click.
                if (looper_.mix() > 0.0f) loop_leaving_ = true;
                else looper_.clear();
            }
            return nullptr;
        case Cmd::KillEq: {
            const uint8_t mask = uint8_t(c.a & mach::kKillAll);
            if (c.b == 0) kills_ = uint8_t(kills_ & ~mask);
            else if (c.b == 1) kills_ = uint8_t(kills_ | mask);
            else kills_ = uint8_t(kills_ ^ mask);
            return nullptr;
        }
        case Cmd::PerfGlide:
            if (c.a >= 0 && c.a < int(PerfGlide::count)) glide_ = PerfGlide(c.a);
            return nullptr;
        case Cmd::PerfShape:
            shape(c);
            return nullptr;
        default:
            return nullptr;
    }
}

void PerfMix::shape(const Command& c) {
    if (c.a <= 0 || c.a > kPerfSlots || perf_fx_is_control(PerfFx(c.a))) return;
    const int slot = c.a;
    if (c.param == 1) {   // TIME
        int t = int(time_[slot]);
        if (c.b == 1) t = 0;
        else t += int(c.f + (c.f < 0.0f ? -0.5f : 0.5f));
        t = t < 0 ? 0 : (t >= int(PerfTime::count) ? int(PerfTime::count) - 1 : t);
        time_[slot] = PerfTime(t);
        return;
    }
    if (c.param != 0) return;
    int d = depth_[slot];
    if (c.b == 1) {
        d = kPerfDepthDefault;
    } else {
        int step = int(c.f * float(kPerfAmountMax) + (c.f < 0.0f ? -0.5f : 0.5f));
        if (step == 0 && c.f != 0.0f) step = c.f > 0.0f ? 1 : -1;   // a slow turn still moves it
        d += step;
    }
    depth_[slot] = clamp_amount(d);
    // The effect asked for follows its new DEPTH: at once when it is up (the DSP's ~10 ms smoothing
    // keeps that click-free), or as the new end of the ride bringing it in.
    if (int(target_fx_) != slot || asked_amount_ == 0) return;
    const uint8_t amount = perf_depth_amount(asked_amount_, depth_[slot]);
    target_amount_ = amount;
    if (riding_) ride_.to_amount = amount;
    else set_now(target_fx_, amount);
}

void PerfMix::panic(bool loop_too) {
    tape_.hold(false);
    tape_.cancel_spin();
    throw_on_ = false;   // WM16: the throw lets go at once, its echoes too
    throw_send_ = throw_fb_ = 0.0f;
    throw_track_ = -1;
    if (perf_fx_panic_off(fx_) || perf_fx_panic_off(target_fx_)) {
        riding_ = false;
        set_now(PerfFx::none, 0);
        target_fx_ = PerfFx::none;
        target_amount_ = 0;
        plan_ = perf_plan(fx_, amount_);
    }
    if (!loop_too) return;   // the panic that keeps playing leaves the looper as it is
    looper_.disarm();
    if (!loop_leaving_ && looper_.holding()) looper_mix_ = 0;   // a loop leaving goes on leaving
}

void PerfMix::tick(int frames, float bpm) {
    {   // WM16: the send throw's two rides
        const float ms = float(frames) * 1000.0f / rate_;
        const float beat_ms = 60000.0f / (bpm > 1.0f ? bpm : 120.0f);
        if (throw_on_) {
            throw_send_ += ms / kThrowAttackMs;
            throw_fb_ += ms / (4.0f * beat_ms);
        } else {
            throw_send_ -= ms / kThrowReleaseMs;
            throw_fb_ -= ms / (2.0f * beat_ms);
        }
        throw_send_ = throw_send_ < 0.0f ? 0.0f : (throw_send_ > 1.0f ? 1.0f : throw_send_);
        throw_fb_ = throw_fb_ < 0.0f ? 0.0f : (throw_fb_ > 1.0f ? 1.0f : throw_fb_);
        if (!throw_on_ && throw_send_ == 0.0f && throw_fb_ == 0.0f) throw_track_ = -1;
    }
    // The tape stop's length before apply_master can press it, so a press right after a new TIME
    // (or tempo) stops over that; process_out refines it with the engine's exact beat.
    tape_.set(perf_tape_stop_beats(time_[int(PerfFx::tape_stop)], bar_beats_) * rate_ * 60.0f / (bpm > 1.0f ? bpm : 120.0f));
    if (riding_) {
        ride_ms_ += float(frames) * 1000.0f / rate_;
        PerfFx fx;
        uint8_t amount;
        perf_ride_at(ride_, uint32_t(ride_ms_), fx, amount);
        set_now(fx, amount);
        if (ride_ms_ >= float(ride_.length_ms)) riding_ = false;
    }
    // A recorded effect plays where the hand plays none (LV34): the hand always wins.
    if (fx_ == PerfFx::none && !riding_ && lane_fx_ != PerfFx::none) plan_ = perf_plan(lane_fx_, lane_amount_);
    else plan_ = perf_plan(fx_, amount_);
}

void PerfMix::apply_track(int t, mach::TrackParams& bytes, mach::ChainMix& mix) const {
    if (plan_.tracks < 1.0f) mix.level *= plan_.tracks;
    if (bytes.v[kSendDelay] < plan_.send_delay) bytes.v[kSendDelay] = plan_.send_delay;
    if (bytes.v[kSendReverb] < plan_.send_reverb) bytes.v[kSendReverb] = plan_.send_reverb;
    if (t == throw_track_ && throw_send_ > 0.0f) {   // WM16: the throw, from the send as set to full
        const float v = float(bytes.v[kSendDelay]);
        bytes.v[kSendDelay] = uint8_t(v + (127.0f - v) * throw_send_ + 0.5f);
    }
}

void PerfMix::send_throw(int t, bool on) {
    if (on) {
        if (t != throw_track_) throw_send_ = 0.0f;   // the old track's send lets go at once
        throw_track_ = t;
        throw_on_ = true;
    } else if (t == throw_track_) {
        throw_on_ = false;
    }
}

void PerfMix::apply_master(mach::SendSettings& s, mach::MasterSettings& m, const float eq[3], mach::Mixer& mixer) {
    if (plan_.dj_on) m.dj = plan_.dj;
    if (plan_.delay_feedback > s.delay_feedback) s.delay_feedback = plan_.delay_feedback;
    if (throw_fb_ > 0.0f && s.delay_feedback < kThrowFeedback)   // WM16: the throw's feedback ride
        s.delay_feedback += (kThrowFeedback - s.delay_feedback) * throw_fb_;
    {   // the delay's return rides up with the throw (Roland 2026-12-15: "delay throw a bit louder"): the send is
        // already full, so the echoes gain here. The larger of the two rides, so the boost lingers with the
        // feedback after a release (two beats) and the tail does not drop 4 dB when the pad lifts.
        const float ride = throw_send_ > throw_fb_ ? throw_send_ : throw_fb_;
        s.delay_level *= 1.0f + kThrowReturnBoost * ride;
    }
    if (plan_.reverb_decay_s > s.reverb_decay_s) s.reverb_decay_s = plan_.reverb_decay_s;
    m.eq_low = eq[0] < plan_.eq_low ? eq[0] : plan_.eq_low;   // BASS KILL lowers LOW, never raises it
    m.eq_mid = eq[1];
    m.eq_high = eq[2];
    m.kills = kills_;
    if (plan_.delay_freeze != freeze_applied_) {
        mixer.freeze_delay(plan_.delay_freeze);
        freeze_applied_ = plan_.delay_freeze;
    }
    // Spin up in a quarter of the brake time, capped at 250 ms for a live drop.
    const float spin = tape_.stop_frames() < rate_ ? tape_.stop_frames() : rate_;
    tape_.hold(plan_.tape_stop, 0.25f * spin);
}

void PerfMix::process_mix(float* out, int frames, bool running, int32_t bar, int32_t bar_frame,
                          float beat_phase, float phase_step) {
    if (bar >= 0) looper_.on_bar(uint32_t(bar), bar_frame);
    // A take the transport stops under is thrown away: it would no longer be in time.
    if (!running && looper_.state() == mach::Looper::State::recording) looper_.clear();
    const float mix = loop_leaving_ ? 0.0f : float(looper_mix_) * (1.0f / float(kPerfAmountMax));
    looper_.process(out, frames, mix, running);
    if (loop_leaving_ && looper_.mix() <= 0.0f) {
        looper_.clear();
        loop_leaving_ = false;
        looper_mix_ = kPerfAmountMax;
    }

    mach::MasterFxSettings fx;
    fx.pump = plan_.pump;
    fx.crush = plan_.crush;
    fx.noise = plan_.noise;
    fx.gate = plan_.gate;
    fx_dsp_.set(fx);
    fx_dsp_.process(out, frames, beat_phase, phase_step);
}

void PerfMix::process_out(float* out, int frames, float frames_per_beat) {
    tape_.set(perf_tape_stop_beats(time_[int(PerfFx::tape_stop)], bar_beats_) * frames_per_beat);
    tape_.process(out, frames);
}

float PerfMix::looper_position() const {
    if (looper_.frames() == 0) return 0.0f;
    if (looper_.state() == mach::Looper::State::recording) return float(looper_.recorded()) / float(looper_.frames());
    if (looper_.state() != mach::Looper::State::playing) return 0.0f;
    return float(looper_.position()) / float(looper_.frames());
}

}  // namespace kern
