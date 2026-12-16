// The per-track insert chain. dsp/chain.hpp has the signal order and the parameter map.
//
// --- what is expected to dominate, per stage -------------------------------------------------
//
// Eight of these run every block, so this file is written for cycles first. The figures below
// are what the central measurement (docs/archive/BUDGET_MILESTONES.md, PLAN.md M0.5) should be compared against;
// they are per track, per 64-frame block, counting multiplies and adds in the hot loops only.
//
//   stage    expected to dominate                                flops/sample  neutral cost
//   drive    enaga_soft_clip: a clamp and a cubic. One select      ~7           0 (DRV = 0)
//            picks the positive or negative gain, so there is
//            no branch. The cubic is the whole cost.
//   filter   Svf::process, a cl6x block function: 2 one-pole      ~9 (12 dB)    0 (MOD = OFF)
//            integrators and the mix. THE LARGEST STAGE, and      ~12 (24 dB)
//            the reason 24 dB uses Svf::cascade: two poles for
//            about the price of one, so LP24 is NOT twice LP12.
//   lo-fi    the sample-and-hold select plus a round-trip         ~6           0 (LOF = 0,
//            through floor_int for the bit crush. Off by                       the default)
//            default and skipped outright, not computed and
//            thrown away. Expect this to be the first stage
//            cut if the measured tax is too high.
//   duck     one multiply-add against the mixer's shared duck      2           0 (depth = 0)
//            curve. Nothing per track is rendered: the envelope
//            is the mixer's, once per block for all eight.
//   pan +    enaga_ramp_stereo_add, one cl6x block function:       4           0 (level = 0,
//   level    the ramp, both gains and the add into the bus in                  whole chain
//            one pass. Pan and level are one multiply at                       returns)
//            control rate, not two stages.
//   sends    one enaga_mix each, mono. Stereo sends would cost     2 each      0 (amount = 0)
//            three times the bus traffic of the dry path; the
//            reverb sums to mono internally anyway and the
//            delay's ping-pong makes its own stereo.
//
// So the expectation is: the filter first (half the chain when it is on), drive second, lo-fi
// third, and everything after the filter close to free. A track at its neutral settings (no
// drive, MOD = OFF, no lo-fi, no duck, sends at 0) costs one pass over the block; a muted track
// costs one compare. The buffer and filter work is all in Enaga's C block functions, which cl6x
// compiles and pipelines - CLAUDE.md's *.ti.c rule bit only on the three hand-written loops
// here (drive, lo-fi, duck), and all three now live in dsp/chainloops.ti.c, which build_app.py
// sends to cl6x while this file goes through GCC (docs/archive/BUDGET_MILESTONES.md, M2, has the figures). The
// arithmetic moved unchanged, so a bypassed stage is still bit-identical.
//
// Duck::render below is deliberately NOT in that file: it is a sequential state machine run
// once per block for all eight tracks, not per track, and its per-sample work is one add.
#include <new>
#include "chain.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>

#include "chainloops.h"
#include "kitconst.hpp"
#include "filterloops.h"

namespace kern::mach {
namespace ed = enaga::dsp;

namespace {

// Drive: the negative half is driven less than the positive one, which is what makes the clip
// asymmetric and puts even harmonics in. Both halves still go through enaga_soft_clip, so the
// output cannot leave +-1 whatever the input is.
constexpr float kDriveAsymmetry = 0.7f;
constexpr float kDriveOctaves = 4.0f;       // +24 dB at DRV = 127
constexpr float kDriveMakeup = 0.42f;       // KERN: -10 dB back at DRV = 127
constexpr float kDriveLpHz = 16000.0f;      // KERN: the clip's low-pass at DRV = 1; 8 kHz at 127
// The DC blocker after it (chainloops.h): a corner of 8 Hz, 1 - 2 pi 8 / 48,000. Low enough to
// leave a kick's 40-50 Hz alone (-0.1 dB, a few degrees), high enough that a held note's offset
// is gone in a few tens of milliseconds. The rate is the platform's, fixed.
constexpr float kDcPole = 0.998953f;

// Cutoff: 20 Hz to 18 kHz. log2(18000 / 20) = 9.8138.
constexpr float kCutoffLowHz = 20.0f;
constexpr float kCutoffOctaves = 9.8138f;

constexpr float kResonanceMax12 = 0.95f;
constexpr float kResonanceMax24 = 0.85f;    // it compounds through the cascade

// TON's resonance: a touch, no more, for a tone control. Its curves are core/project.hpp's, the
// same constants kit_tone_from_insert inverts.
constexpr float kToneResonance = 0.1f;

// Lo-fi: 2^15 quantisation steps (transparent) down to 2^2 (four), and the sample rate down to
// a thirty-second of itself.
constexpr float kLofiBitsTop = 15.0f;
constexpr float kLofiBitsSpan = 13.0f;
constexpr float kLofiRateOctaves = 5.0f;
// The bit crush rounds through an int, so the sample it holds is bounded first: a machine
// handing over something wild would otherwise make the conversion undefined. Two selects, no
// branch, and only on a stage that is off by default anyway.
constexpr float kLofiCeiling = 8.0f;

// Mapping of the MOD knob onto FilterMode: seven equal zones, OFF first.
FilterMode mode_from(uint8_t value) {
    const int zones = int(FilterMode::count);                 // 7
    int zone = (int(value) * zones) / 128;
    zone = zone < 0 ? 0 : (zone >= zones ? zones - 1 : zone);
    return FilterMode(zone);
}

ed::Svf::Output output_of(FilterMode mode) {
    switch (mode) {
        case FilterMode::bp12:
        case FilterMode::bp24: return ed::Svf::band_pass;
        case FilterMode::hp12:
        case FilterMode::hp24: return ed::Svf::high_pass;
        default: return ed::Svf::low_pass;
    }
}

bool is_24_db(FilterMode mode) {
    return mode == FilterMode::lp24 || mode == FilterMode::bp24 || mode == FilterMode::hp24;
}

// A fade's next block-end weight: `step` further in (or out), within 0..1.
float fade_toward(float wet, bool in, float step) {
    const float w = in ? wet + step : wet - step;
    return w > 1.0f ? 1.0f : (w < 0.0f ? 0.0f : w);
}

}  // namespace

// --- the duck -------------------------------------------------------------------------------

void Duck::init(float sample_rate) {
    rate_ = sample_rate;
    reset();
    set(0.004f, 0.050f, 0.140f);
}

void Duck::set(float attack_s, float hold_s, float release_s) {
    // One reciprocal each, at control rate: the render loop only adds.
    attack_step_ = ed::reciprocal(ed::clamp(attack_s, 0.0005f, 1.0f) * rate_);
    release_step_ = ed::reciprocal(ed::clamp(release_s, 0.0005f, 4.0f) * rate_);
    hold_samples_ = int(ed::clamp(hold_s, 0.0f, 2.0f) * rate_);
}

void Duck::trigger(uint32_t frame) {
    if (frame < pending_) pending_ = frame;
}

void Duck::reset() {
    amount_ = 0.0f;
    held_ = 0;
    stage_ = Stage::idle;
    pending_ = kNoTrigger;
}

bool Duck::render(float *out, int frames) {
    if (stage_ == Stage::idle && pending_ == kNoTrigger) return false;   // idle costs nothing

    // A trigger aimed past the end of this block is CARRIED, not consumed.
    //
    // It used to be cleared unconditionally, and the `i == at` test below then never fired: the
    // trigger was lost for good rather than deferred. Reachable, and measured: the only caller
    // hands this `StepEvent::frame`, and a ratcheted step's later hits sit thousands of frames
    // into the step -- so a kick roll on the duck-source track pumped once and then not at all.
    //
    // app/engine.cpp now defers those events itself, so in this app the frame always lands
    // inside the block. This is the belt as well as the braces: dsp/chain.hpp's contract states
    // no precondition, so the code should not have one, and a silently dropped trigger is the
    // worst way for a caller to find out.
    uint32_t at = kNoTrigger;
    if (pending_ != kNoTrigger) {
        if (pending_ < uint32_t(frames)) {
            at = pending_;
            pending_ = kNoTrigger;
        } else {
            pending_ -= uint32_t(frames);        // next block, at the frame it asked for
        }
    }
    for (int i = 0; i < frames; i++) {
        if (uint32_t(i) == at) {                 // sample-accurate retrigger
            stage_ = Stage::attack;
            held_ = hold_samples_;
        }
        switch (stage_) {
            case Stage::attack:
                amount_ += attack_step_;
                if (amount_ >= 1.0f) {
                    amount_ = 1.0f;
                    stage_ = Stage::hold;
                }
                break;
            case Stage::hold:
                if (--held_ <= 0) stage_ = Stage::release;
                break;
            case Stage::release:
                amount_ -= release_step_;
                if (amount_ <= 0.0f) {
                    amount_ = 0.0f;
                    stage_ = Stage::idle;
                }
                break;
            case Stage::idle:
                break;
        }
        out[i] = amount_;
    }
    return true;
}

// --- the chain ------------------------------------------------------------------------------

void InsertChain::init(float sample_rate) {
    rate_ = sample_rate;
    reset();
}

bool InsertChain::allocate_width() {
    width_delay_ = int(kWidthDelayMs * 0.001f * rate_ + 0.5f);
    // A block of reads ahead of the writes (DelayLine::read) and the delay itself.
    const uint32_t size = enaga_delay_size(uint32_t(width_delay_ + kChainFrames + 1));
    width_buffer_.reset(new (std::nothrow) float[size]());
    if (!width_buffer_) return false;
    enaga_delay_init(&width_line_.state_, width_buffer_.get(), size);
    width_split_ = ed::SvfCoefficients::make(kWidthSplitHz, 0.0f, rate_);
    width_allocated_ = true;
    return true;
}

bool InsertChain::allocate_slap() {
    const uint32_t size = enaga_delay_size(uint32_t(kSlapMaxSeconds * rate_) + uint32_t(kChainFrames) + 2u);
    slap_buffer_.reset(new (std::nothrow) float[size]());
    if (!slap_buffer_) return false;
    enaga_delay_init(&slap_line_.state_, slap_buffer_.get(), size);
    // The longest echo the line can hold with a block of reads ahead of the writes.
    slap_max_frames_ = float(slap_line_.capacity()) - float(kChainFrames) - 2.0f;
    slap_allocated_ = true;
    // The pool's memory is not promised to be zero: cleared now, at init, in one go.
    slap_dirty_ = false;
    slap_clear_ = 0;
    while (slap_clear_ >= 0) clear_slap_step();
    return true;
}

void InsertChain::clear_slap_step() {
    // A tail that is over, or a SLAP turned off: the line is cleared a chunk a block, so the next
    // echo starts from silence and no block pays for the whole line at once.
    if (slap_dirty_ && (!slap_on() || slap_tail_ <= 0) && slap_clear_ < 0) {
        slap_clear_ = 0;
        slap_dirty_ = false;
    }
    if (slap_clear_ < 0 || !slap_allocated_) return;
    const int size = int(slap_line_.capacity());
    float *buffer = slap_line_.state_.buffer;
    const int end = slap_clear_ + kSlapClearChunk < size ? slap_clear_ + kSlapClearChunk : size;
    for (int i = slap_clear_; i < end; i++) buffer[i] = 0.0f;
    slap_clear_ = end >= size ? -1 : end;
    if (slap_clear_ < 0) slap_bp_.reset();
}

void InsertChain::reset() {
    clear_state();
    fresh_ = true;
    width_gain_ = 0.0f;
    gain_l_ = 0.0f;
    gain_r_ = 0.0f;
    send_now_[0] = send_now_[1] = send_now_[2] = send_now_[3] = 0.0f;
}

void InsertChain::clear_all() {
    reset();
    slap_bp_.reset();
    for (int i = 0; i < kChainFrames; i++) slap_taps_[i] = 0.0f;
    if (slap_allocated_ && slap_line_.state_.buffer != nullptr)
        std::memset(slap_line_.state_.buffer, 0, sizeof(float) * (std::size_t(slap_line_.state_.mask) + 1));
    slap_clear_ = -1;
    slap_dirty_ = false;
    if (fx_ != nullptr)
        for (int k = 0; k < kInserts; k++) fx_[k].heal();
    if (!(slap_gain_ == slap_gain_)) slap_gain_ = 0.0f;
    if (!(slap_delay_ == slap_delay_)) slap_delay_ = slap_delay_target_;
}

bool InsertChain::lines_finite() const {
    float s = 0.0f;
    auto scan = [&s](const enaga_delay_line &d) {
        if (d.buffer == nullptr) return;
        for (uint32_t i = 0; i <= d.mask; i++) s += d.buffer[i] - d.buffer[i];
    };
    if (slap_allocated_) scan(slap_line_.state_);
    if (width_allocated_) scan(width_line_.state_);
    if (fx_ != nullptr && !(fx_[0].finite() && fx_[1].finite())) return false;
    return s == 0.0f;
}

void InsertChain::clear_state() {
    svf_a_.reset();
    svf_b_.reset();
    lofi_phase_ = 0xFFFFFFFFu;     // so the first sample of a block is taken, not a stale hold
    lofi_hold_ = 0.0f;
    for (float &d : dc_) d = 0.0f;
    svf_r_a_.reset();
    svf_r_b_.reset();
    lofi_hold_r_ = 0.0f;
    for (float &d : dc_r_) d = 0.0f;
    clear_width();
}

void InsertChain::clear_ring() {
    svf_a_.reset();
    svf_b_.reset();
    svf_r_a_.reset();
    svf_r_b_.reset();
    ghost_a_.reset();
    ghost_b_.reset();
    ghost_r_a_.reset();
    ghost_r_b_.reset();
    lofi_phase_ = 0xFFFFFFFFu;
    lofi_hold_ = 0.0f;
    lofi_hold_r_ = 0.0f;
    for (float &d : dc_) d = 0.0f;
    for (float &d : dc_r_) d = 0.0f;
    width_hp_.reset();
}

void InsertChain::clear_width() {
    width_hp_.reset();
    width_dirty_ = false;
    if (!width_allocated_) return;
    // Silence in the line: a width turned up (or a track that starts again) adds nothing it
    // heard before. Control rate, a few hundred floats.
    for (int i = 0; i <= width_delay_ + kChainFrames; i++) width_line_.write(0.0f);
}

const char *InsertChain::param_name(int index) {
    switch (index) {
        case 4:  return "DRV";
        case 5:  return "CUT";
        case 6:  return "RES";
        case 7:  return "MOD";
        case 12: return "LOF";
        case 13: return "PAN";
        case 14: return "SNA";
        case 15: return "SNB";
        default: return "---";
    }
}

bool InsertChain::ringing() const {
    if (silent()) return false;   // process() would not run it: nothing to ring out
    if (inserts_busy()) return true;   // an insert's tail or a fade still going (25-effects.md)
    const auto big = [](float v) { return v > kRingFloor || v < -kRingFloor; };
    const auto svf = [&](const ed::Svf &f) { return big(f.state_.s1) || big(f.state_.s2); };
    const bool drive = drive_wet_ > 0.0f, filter = filter_wet_ > 0.0f;
    if (drive && (big(dc_[0]) || big(dc_[1]) || big(dc_[3]))) return true;
    if (filter && (svf(svf_a_) || (run_24_ && svf(svf_b_)))) return true;
    if (!pair_) return false;
    if (drive && (big(dc_r_[0]) || big(dc_r_[1]) || big(dc_r_[3]))) return true;
    return filter && (svf(svf_r_a_) || (run_24_ && svf(svf_r_b_)));
}

bool InsertChain::silent() const {
    return target_l_ == 0.0f && target_r_ == 0.0f && gain_l_ == 0.0f && gain_r_ == 0.0f &&
           send_a_gain_ == 0.0f && send_b_gain_ == 0.0f && send_c_gain_ == 0.0f &&
           send_d_gain_ == 0.0f && send_now_[0] == 0.0f && send_now_[1] == 0.0f &&
           send_now_[2] == 0.0f && send_now_[3] == 0.0f;
}

void InsertChain::prepare(const TrackParams &params, const ChainMix &mix, bool tone) {
    const int fltr = page_first(Page::fltr);
    const int fx = page_first(Page::fx);

    // --- drive: 0 is a true bypass, not unity gain through the clip -------------------------
    const uint8_t drive = tone ? uint8_t(0) : params.get(fltr + 0);
    // Back on after a bypass (a DRV lock of 0 on one step and not the next): the DC blocker
    // starts from rest, as a drive from cold does, and fades in (stage()).
    drive_on_ = drive != 0;
    if (drive_on_) {
        const float u = float(drive) * (1.0f / 127.0f);
        drive_pos_ = ed::exp2(u * kDriveOctaves);
        drive_neg_ = drive_pos_ * kDriveAsymmetry;
        // KERN: the level back down by a share of the drive, so DRV is mostly dirt and density
        // rather than a fader (STRATA's ran +7 to +12 dB louder end to end), and the low-pass's
        // corner falls an octave over the knob, 16 kHz to 8 kHz.
        drive_out_ = ed::exp2(-kDriveMakeup * u * kDriveOctaves);
        drive_lp_ = 1.0f - ed::exp(-6.2831853f * kDriveLpHz * ed::exp2(-u) / rate_);
    }

    // --- filter ------------------------------------------------------------------------------
    if (tone) {
        // TON (D8): one knob, flat in the middle, and flat costs nothing.
        const int t = int(params.get(fltr + 1));
        mode_ = t < 64 ? FilterMode::lp12 : (t > 64 ? FilterMode::hp12 : FilterMode::off);
        if (mode_ != FilterMode::off) {
            filter_24_ = false;
            svf_output_ = output_of(mode_);
            cutoff_hz_ = t < 64 ? kToneLpTopHz * ed::exp2(-kToneLpOctaves * float(64 - t) * (1.0f / 64.0f))
                                : kToneHpLowHz * ed::exp2(kToneHpOctaves * float(t - 64) * (1.0f / 63.0f));
            coefficients_ = ed::SvfCoefficients::make(cutoff_hz_, kToneResonance, rate_);
        }
    } else {
        mode_ = mode_from(params.get(fltr + 3));
    }
    if (!tone && mode_ != FilterMode::off) {
        filter_24_ = is_24_db(mode_);
        svf_output_ = output_of(mode_);
        cutoff_hz_ = kCutoffLowHz * ed::exp2(params.unit(fltr + 1) * kCutoffOctaves);
        const float resonance =
            params.unit(fltr + 2) * (filter_24_ ? kResonanceMax24 : kResonanceMax12);
        coefficients_ = ed::SvfCoefficients::make(cutoff_hz_, resonance, rate_);
    }

    // --- lo-fi: off by default, and off means skipped ---------------------------------------
    const uint8_t lofi = params.get(fx + 0);
    lofi_on_ = lofi != 0;
    if (lofi_on_) {
        const float amount = float(lofi) * (1.0f / 127.0f);
        lofi_levels_ = ed::exp2(kLofiBitsTop - kLofiBitsSpan * amount);
        lofi_step_ = ed::reciprocal(lofi_levels_);
        // A 32-bit phase whose wrap says "take a new sample": no division, no compare against a
        // float period, and the ratio can sit anywhere between 1 and 1/32 of the sample rate.
        const float ratio = ed::clamp(ed::exp2(-kLofiRateOctaves * amount), 0.0f, 0.999f);
        lofi_increment_ = uint32_t(ratio * 4294967296.0f);
    }

    // --- duck --------------------------------------------------------------------------------
    duck_depth_ = ed::clamp(mix.duck, 0.0f, 1.0f);

    // --- pan, level and the sends ------------------------------------------------------------
    // PAN is bipolar around 64, so that 64 is exactly centre and 0 and 127 are exactly hard
    // left and hard right; the law is constant power, snapped at the ends so that a hard pan
    // puts a bit-exact signal in one channel and a true zero in the other.
    const int pan_value = int(params.get(fx + 1));
    const float pan = pan_value <= 64 ? float(pan_value - 64) * (1.0f / 64.0f)
                                      : float(pan_value - 64) * (1.0f / 63.0f);
    float pan_l, pan_r;
    if (pan <= -1.0f) {
        pan_l = 1.0f;
        pan_r = 0.0f;
    } else if (pan >= 1.0f) {
        pan_l = 0.0f;
        pan_r = 1.0f;
    } else {
        const float turns = 0.125f * (pan + 1.0f);     // 0 to a quarter turn
        pan_l = ed::cos_turns(turns);
        pan_r = ed::sin_turns(turns);
    }

    const float level = ed::clamp(mix.level, 0.0f, 4.0f);
    target_l_ = pan_l * level;                 // pan and level are one multiply, at control rate
    target_r_ = pan_r * level;
    send_a_gain_ = level * params.unit(fx + 2);   // post-fader: the fader is in the send gain
    send_b_gain_ = level * params.unit(fx + 3);
    send_c_gain_ = level * ed::clamp(mix.chorus, 0.0f, 1.0f);   // a kit setting, not a parameter
    send_d_gain_ = level * ed::clamp(mix.send_d, 0.0f, 1.0f);   // Track::send_d (FX1)

    // --- width: a mono track's highs, spread (process) ---------------------------------------
    const float width = width_allocated_ ? ed::clamp(mix.width, 0.0f, 1.0f) * kWidthSideMax : 0.0f;
    // From off: the line and the split start from silence, not from whenever it last ran.
    if (width > 0.0f && !width_on()) clear_width();
    width_target_ = width;

    // --- SLAP ---------------------------------------------------------------------------------
    const float slap = slap_allocated_ ? ed::clamp(mix.slap, 0.0f, 1.0f) : 0.0f;
    if (slap > 0.0f) {
        // Whole frames: once the glide has arrived, the line is read without interpolating.
        slap_delay_target_ =
            float(ed::floor_int(ed::clamp(mix.slap_frames, float(kChainFrames), slap_max_frames_) + 0.5f));
        slap_feedback_ = ed::clamp(mix.slap_feedback, 0.0f, kSlapFeedbackMax);
        // Q 1: the band's peak is unity, so feedback below 1 always dies away.
        slap_band_ = ed::SvfCoefficients::from_g(
            ed::tan_pi(ed::clamp(mix.slap_tone_hz, 40.0f, 0.45f * rate_) * ed::reciprocal(rate_)),
            1.0f);
        // How long the echoes ring once the track stops: to -60 dB, one pass a delay time.
        const float passes =
            slap_feedback_ < 0.001f
                ? 1.0f
                : ed::clamp(-9.966f * ed::reciprocal(ed::log2(slap_feedback_)), 1.0f, 64.0f);
        slap_tail_frames_ = int((passes + 1.0f) * slap_delay_target_);
        if (!slap_on()) {
            // From off: a line still being cleared is finished now (a rare quick re-toggle), and
            // the time starts where it is set rather than gliding in from the last one.
            if (slap_dirty_) {
                slap_clear_ = 0;
                slap_dirty_ = false;
            }
            while (slap_clear_ >= 0) clear_slap_step();
            slap_delay_ = slap_delay_target_;
            slap_bp_.reset();
        }
    }
    slap_target_ = slap;
}

void InsertChain::snap_stage() {
    fresh_ = false;
    if (drive_on_ && drive_wet_ < 1.0f) {   // from rest, as a drive from cold
        for (float &d : dc_) d = 0.0f;
        for (float &d : dc_r_) d = 0.0f;
    }
    drive_wet_ = drive_on_ ? 1.0f : 0.0f;
    pos_now_ = drive_pos_;
    neg_now_ = drive_neg_;
    out_now_ = drive_out_;
    lp_now_ = drive_lp_;
    if (run_mode_ != mode_) {
        svf_a_.reset();
        svf_b_.reset();
        svf_r_a_.reset();
        svf_r_b_.reset();
    }
    filter_wet_ = mode_ != FilterMode::off ? 1.0f : 0.0f;
    mode_xf_ = 1.0f;
    run_mode_ = mode_;
    run_24_ = filter_24_;
    run_output_ = svf_output_;
    run_coefficients_ = coefficients_;
}

// Drive and filter on one block, the left (or mono) side and, when given, the right.
void InsertChain::stage(float *left, float *right, int frames) {
    if (fresh_) snap_stage();
    if (frames != ramp_frames_) {
        ramp_frames_ = frames;
        inv_frames_ = ed::reciprocal(float(frames));
    }
    const auto fade = [&](float *x, const float *dry, float from, float to) {
        const float step = (to - from) * inv_frames_;
        float w = from;
        for (int i = 0; i < frames; i++) {
            w += step;
            x[i] = dry[i] + w * (x[i] - dry[i]);
        }
    };
    const auto keep_dry = [&](const float *x, float *dry) {
        for (int i = 0; i < frames; i++) dry[i] = x[i];
    };

    // --- drive --------------------------------------------------------------------------------
    {
        const float to = fade_toward(drive_wet_, drive_on_, kStageFadeStep);
        if (drive_wet_ > 0.0f || to > 0.0f) {
            if (drive_wet_ == 0.0f) {   // in from bypass: from rest, at the knob's setting
                for (float &d : dc_) d = 0.0f;
                for (float &d : dc_r_) d = 0.0f;
                pos_now_ = drive_pos_;
                neg_now_ = drive_neg_;
                out_now_ = drive_out_;
                lp_now_ = drive_lp_;
            }
            const bool fading = drive_wet_ != 1.0f || to != 1.0f;
            if (fading) {
                keep_dry(left, dry_);
                if (right) keep_dry(right, dry_r_);
            }
            const float p = glide(pos_now_, drive_pos_), q = glide(neg_now_, drive_neg_);
            const float o = glide(out_now_, drive_out_), l = glide(lp_now_, drive_lp_);
            if (p == pos_now_ && q == neg_now_ && o == out_now_ && l == lp_now_) {
                kmach_chain_drive(left, frames, p, q, kDcPole, dc_, o, l);
                if (right) kmach_chain_drive(right, frames, p, q, kDcPole, dc_r_, o, l);
            } else {
                const float dp = (p - pos_now_) * inv_frames_, dq = (q - neg_now_) * inv_frames_;
                const float d_o = (o - out_now_) * inv_frames_, dl = (l - lp_now_) * inv_frames_;
                kmach_chain_drive_ramp(left, frames, pos_now_, dp, neg_now_, dq, kDcPole, dc_,
                                        out_now_, d_o, lp_now_, dl);
                if (right) {
                    kmach_chain_drive_ramp(right, frames, pos_now_, dp, neg_now_, dq, kDcPole,
                                            dc_r_, out_now_, d_o, lp_now_, dl);
                }
            }
            pos_now_ = p;
            neg_now_ = q;
            out_now_ = o;
            lp_now_ = l;
            if (fading) {
                fade(left, dry_, drive_wet_, to);
                if (right) fade(right, dry_r_, drive_wet_, to);
            }
        }
        drive_wet_ = to;
    }

    // --- filter -------------------------------------------------------------------------------
    {
        const auto run_filter = [&](ed::Svf &a, ed::Svf &b, const ed::SvfCoefficients &c, bool db24,
                                    ed::Svf::Output output, float *x) {
            if (db24) kmach_svf_cascade_inplace(&a.state_, &c, &b.state_, &c, output, x, frames);
            else kmach_svf_inplace(&a.state_, &c, output, x, frames);
        };
        // A mode to another while the filter is heard: the old one fades out on a copy of the
        // state as the new one fades in (chain.hpp, mode_xf_). One crossfade at a time: a mode
        // passed through inside one (a fast turn) is skipped, never cut off part way.
        if (mode_ != FilterMode::off && run_mode_ != mode_ && filter_wet_ > 0.0f && mode_xf_ >= 1.0f) {
            ghost_a_ = svf_a_;
            ghost_b_ = svf_b_;
            ghost_r_a_ = svf_r_a_;
            ghost_r_b_ = svf_r_b_;
            ghost_24_ = run_24_;
            ghost_output_ = run_output_;
            ghost_coefficients_ = run_coefficients_;
            if (filter_24_ && !run_24_) {   // the second stage has not been running: from rest
                svf_b_.reset();
                svf_r_b_.reset();
            }
            run_mode_ = mode_;
            run_24_ = filter_24_;
            run_output_ = svf_output_;
            mode_xf_ = 0.0f;
        }
        const float to = fade_toward(filter_wet_, mode_ != FilterMode::off, kStageFadeStep);
        if (filter_wet_ > 0.0f || to > 0.0f) {
            if (filter_wet_ == 0.0f) {   // in from OFF: the mode from rest
                svf_a_.reset();
                svf_b_.reset();
                svf_r_a_.reset();
                svf_r_b_.reset();
                run_mode_ = mode_;
                run_24_ = filter_24_;
                run_output_ = svf_output_;
                mode_xf_ = 1.0f;
            }
            if (run_mode_ == mode_) run_coefficients_ = coefficients_;
            const bool fading = filter_wet_ != 1.0f || to != 1.0f;
            if (fading) {
                keep_dry(left, dry_);
                if (right) keep_dry(right, dry_r_);
            }
            const bool ghost = mode_xf_ < 1.0f;
            if (ghost) {
                keep_dry(left, ghost_);
                run_filter(ghost_a_, ghost_b_, ghost_coefficients_, ghost_24_, ghost_output_, ghost_);
                if (right) {
                    keep_dry(right, ghost_r_);
                    run_filter(ghost_r_a_, ghost_r_b_, ghost_coefficients_, ghost_24_, ghost_output_,
                               ghost_r_);
                }
            }
            run_filter(svf_a_, svf_b_, run_coefficients_, run_24_, run_output_, left);
            if (right) run_filter(svf_r_a_, svf_r_b_, run_coefficients_, run_24_, run_output_, right);
            if (ghost) {
                const float xf = fade_toward(mode_xf_, true, kStageFadeStep);
                fade(left, ghost_, mode_xf_, xf);
                if (right) fade(right, ghost_r_, mode_xf_, xf);
                mode_xf_ = xf;
            }
            if (fading) {
                fade(left, dry_, filter_wet_, to);
                if (right) fade(right, dry_r_, filter_wet_, to);
            }
        }
        filter_wet_ = to;
    }
}

void InsertChain::process(float *mono, int frames, const ChainOut &out) {
    if (frames <= 0) return;
    pair_ = false;             // the next process_pair starts the right side from this state
    // A muted track costs one compare, not a block; KERN: unless a take records it (RESAMPLE
    // bounces a track before its fader, so a track muted or pulled down is still taken).
    if (silent() && out.tap == nullptr) return;

    // --- drive (an asymmetric soft clip) and the filter (24 dB is a cascade) ------------------
    stage(mono, nullptr, frames);

    // --- lo-fi: sample-and-hold, then the bit crush, in one pass -----------------------------
    if (lofi_on_) {
        // The phase wrap is the sample-and-hold's clock edge; lofi_step_ is 1 / lofi_levels_,
        // taken at control rate so the loop does not divide.
        kmach_chain_lofi(mono, frames, lofi_increment_, lofi_levels_, lofi_step_, kLofiCeiling,
                          &lofi_phase_, &lofi_hold_);
    }

    // --- SLAP: the track's own echo, before the tap, so a bounce keeps it ------------------------
    if (slap_on()) {
        run_slap(mono, frames);
        slap_tail_ = slap_tail_frames_;
    } else {
        clear_slap_step();
    }

    post_mono(mono, frames, out);
}

static void blend_bounce(float* live, const float* cached, int frames, const ChainBounceBlend& blend) {
    const float step = 1.0f / float(blend.length);
    for (int i = 0, end = std::min(frames, blend.start + blend.length); i < end; ++i) {
        const float amount = float(std::max(i - blend.start, 0)) * step;
        live[i] = cached[i] + (live[i] - cached[i]) * amount;
    }
}

void InsertChain::post_mono(float *mono, int frames, const ChainOut &out) {
    if (out.bounce_blend) blend_bounce(mono, out.bounce_blend->left, frames, *out.bounce_blend);
    // --- a bounce's tap: one copy, on one track, only while a take records it ------------------
    if (out.tap != nullptr) {
        for (int i = 0; i < frames; i++) out.tap[i] = mono[i];
        if (out.tap_r != nullptr)
            for (int i = 0; i < frames; i++) out.tap_r[i] = mono[i];
    }

    // --- duck: the mixer's one curve, this track's depth -------------------------------------
    if (duck_depth_ > 0.0f && out.duck != nullptr) {
        kmach_chain_duck(mono, out.duck, frames, duck_depth_);
    }

    // --- pan, level and the add into the bus, in one block function --------------------------
    // The gains ramp across the block so that an edit or a parameter lock never clicks
    // (docs/SPEC.md, "Parameters"). One reciprocal per block, cached: nothing divides here.
    if (frames != ramp_frames_) {
        ramp_frames_ = frames;
        inv_frames_ = ed::reciprocal(float(frames));
    }
    const float next_l = glide(gain_l_, target_l_);
    const float next_r = glide(gain_r_, target_r_);
    const float step_l = (next_l - gain_l_) * inv_frames_;
    const float step_r = (next_r - gain_r_) * inv_frames_;
    if (width_on()) {
        // WIDTH: the highs, delayed, as a side added left and taken right; the side's gain ramps
        // with the pan's, so turning WID never clicks, and back at 0 the stage drops out.
        for (int i = 0; i < frames; i++) width_highs_[i] = mono[i];
        kmach_svf_inplace(&width_hp_.state_, &width_split_, ed::Svf::high_pass, width_highs_, frames);
        width_line_.read(uint32_t(width_delay_), width_side_, frames);
        width_line_.write(width_highs_, frames);
        width_dirty_ = true;
        const float next_w = glide(width_gain_, width_target_);
        const float step_w = (next_w - width_gain_) * inv_frames_;
        kmach_ramp_width_add(mono, width_side_, out.dry_l, out.dry_r, frames, &gain_l_, &gain_r_,
                              &width_gain_, step_l, step_r, step_w);
        width_gain_ = next_w;
    } else {
        enaga_ramp_stereo_add(mono, out.dry_l, out.dry_r, frames, &gain_l_, &gain_r_, step_l, step_r);
    }
    // Exact, not the ramp's accumulated sum: once the glide has snapped, a block with unchanged
    // parameters ramps by exactly nothing.
    gain_l_ = next_l;
    gain_r_ = next_r;

    add_sends(mono, frames, out);
}

// --- sends: mono, post-fader ---------------------------------------------------------------------
// STRATA stepped the send gains once a block ("a step inside a delay or reverb tail is
// inaudible"). It is not when the step is a mute on a sounding chord: the delay repeats the cut
// as a click, once per echo. They glide as the dry gains do, and at rest cost what enaga_mix did.
void InsertChain::add_sends(const float *mono, int frames, const ChainOut &out) {
    float *const dst[4] = {out.send_a, out.send_b, out.send_c, out.send_d};
    const float target[4] = {send_a_gain_, send_b_gain_, send_c_gain_, send_d_gain_};
    for (int k = 0; k < 4; k++) {
        const float now = send_now_[k];
        const float next = glide(now, target[k]);
        send_now_[k] = next;
        if (dst[k] == nullptr || (now == 0.0f && next == 0.0f)) continue;
        if (now == next) {
            enaga_mix(dst[k], mono, frames, next);
        } else {
            float g = now;
            const float step = (next - now) * inv_frames_;
            float *d = dst[k];
            for (int i = 0; i < frames; i++) {
                g += step;
                d[i] += g * mono[i];
            }
        }
    }
}

void InsertChain::run_slap(float *mono, int frames) {
    slap_clear_ = -1;     // a note came back mid-clear: keep what is new
    if (frames != ramp_frames_) {
        ramp_frames_ = frames;
        inv_frames_ = ed::reciprocal(float(frames));
    }
    if (slap_delay_ == slap_delay_target_) {
        // Settled, which is nearly always: a plain block read at the whole delay.
        slap_line_.read(uint32_t(slap_delay_target_), slap_taps_, frames);
    } else {
        kmach_slap_glide(slap_delays_, frames, &slap_delay_, slap_delay_target_, kSlapGlide);
        slap_line_.read_linear(slap_delays_, slap_taps_, frames);
        const float gap = slap_delay_ - slap_delay_target_;
        if (gap < 0.25f && gap > -0.25f) slap_delay_ = slap_delay_target_;   // arrived
    }
    kmach_svf_inplace(&slap_bp_.state_, &slap_band_, ed::Svf::band_pass, slap_taps_, frames);
    const float step = (slap_target_ - slap_gain_) * inv_frames_;
    kmach_slap_mix(mono, slap_taps_, frames, slap_feedback_, &slap_gain_, step);
    slap_gain_ = slap_target_;
    slap_line_.write(slap_taps_, frames);
    slap_dirty_ = true;
}

void InsertChain::process_tail(float *silence, int frames, const ChainOut &out) {
    // The machine is idle: its block is silence, and the echoes run on through the rest of the
    // chain as if it played. Counted down here, started again by process().
    const int tail = slap_tail_ - frames;
    process(silence, frames, out);
    slap_tail_ = tail > 0 ? tail : 0;
}

void InsertChain::process_pair(float *left, float *right, int frames, const ChainOut &out) {
    if (frames <= 0) return;
    if (!pair_) {
        // From mono (or after a stretch of mono): the right side carries on from the left, as a
        // centred voice's two sides are the mono block it was (core/width.hpp), so turning WID
        // up from 0 under a ringing filter does not click.
        for (int i = 0; i < 4; i++) dc_r_[i] = dc_[i];
        svf_r_a_ = svf_a_;
        svf_r_b_ = svf_b_;
        lofi_hold_r_ = lofi_hold_;
        pair_ = true;
    }
    if (silent() && out.tap == nullptr) return;

    stage(left, right, frames);
    if (lofi_on_) {
        // One clock for both sides, so they hold on the same samples: the right runs from where
        // the left started.
        uint32_t phase_r = lofi_phase_;
        kmach_chain_lofi(left, frames, lofi_increment_, lofi_levels_, lofi_step_, kLofiCeiling,
                          &lofi_phase_, &lofi_hold_);
        kmach_chain_lofi(right, frames, lofi_increment_, lofi_levels_, lofi_step_, kLofiCeiling,
                          &phase_r, &lofi_hold_r_);
    }
    // The insert slots (25-effects.md §2): after the strip's drive, filter and lo-fi.
    if (fx_ != nullptr) {
        for (int k = 0; k < kInserts; k++) fx_[k].process_insert(left, right, frames);
    }
    // SLAP on a stereo track: the pair's middle into the one line, its echo onto both sides.
    if (slap_on()) {
        for (int i = 0; i < frames; i++) {
            width_highs_[i] = 0.5f * (left[i] + right[i]);
            width_side_[i] = width_highs_[i];
        }
        run_slap(width_highs_, frames);
        slap_tail_ = slap_tail_frames_;
        for (int i = 0; i < frames; i++) {
            const float echo = width_highs_[i] - width_side_[i];
            left[i] += echo;
            right[i] += echo;
        }
    } else {
        clear_slap_step();
    }
    post_pair(left, right, frames, out);
}

void InsertChain::post_pair(float *left, float *right, int frames, const ChainOut &out) {
    if (out.bounce_blend) {
        const ChainBounceBlend& blend = *out.bounce_blend;
        blend_bounce(left, blend.left, frames, blend);
        blend_bounce(right, blend.right ? blend.right : blend.left, frames, blend);
    }
    // A bounce's tap: the pair's middle before the duck, as process() takes it.
    if (out.tap != nullptr && out.tap_r != nullptr) {   // KERN: the sides as they are
        for (int i = 0; i < frames; i++) {
            out.tap[i] = left[i];
            out.tap_r[i] = right[i];
        }
    } else if (out.tap != nullptr) {
        for (int i = 0; i < frames; i++) out.tap[i] = 0.5f * (left[i] + right[i]);
    }
    if (duck_depth_ > 0.0f && out.duck != nullptr) {
        kmach_chain_duck(left, out.duck, frames, duck_depth_);
        kmach_chain_duck(right, out.duck, frames, duck_depth_);
    }

    // PAN as a balance: the left side at the left gain, the right at the right. In the middle
    // both are 0.707, as a mono track's.
    if (frames != ramp_frames_) {
        ramp_frames_ = frames;
        inv_frames_ = ed::reciprocal(float(frames));
    }
    const float next_l = glide(gain_l_, target_l_);
    const float next_r = glide(gain_r_, target_r_);
    const float step_l = (next_l - gain_l_) * inv_frames_;
    const float step_r = (next_r - gain_r_) * inv_frames_;
    kmach_ramp_pair_add(left, right, out.dry_l, out.dry_r, frames, &gain_l_, &gain_r_, step_l,
                         step_r);
    gain_l_ = next_l;
    gain_r_ = next_r;

    // The middle, for the sends: they are mono, as every track's are.
    kmach_pair_mid(left, right, frames);
    add_sends(left, frames, out);
}

void InsertChain::process_bounce(float *left, float *right, int frames, const ChainOut &out) {
    if (frames <= 0 || (silent() && out.tap == nullptr)) return;
    if (right == nullptr) post_mono(left, frames, out);
    else post_pair(left, right, frames, out);
}

}  // namespace kern::mach
