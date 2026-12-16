// The per-track insert chain: one machine's MONO block in, a stereo contribution to the mix bus
// and three mono send amounts out (send C, the chorus, since 2026-11-27).
//
// Fixed order (docs/SPEC.md, "Sound architecture"):
//
//     drive -> multimode filter -> lo-fi -> sidechain duck -> pan -> level
//
// SPEC also lists an amplitude envelope between lo-fi and the duck. The machines own their
// amplitude envelopes (dsp/track.hpp: the AMP page is theirs), and an envelope, the duck, pan
// and level are all gains, which commute, so nothing audible moves by leaving it out here.
// There is deliberately no second envelope in this file.
//
// Parameters. dsp/track.hpp is the contract: the chain reads FLTR and FX, the machine reads SRC
// and AMP, and neither needs the other's.
//
//     FLTR  4 DRV  drive       0 bypasses; else +0 to +24 dB into an asymmetric soft clip
//           (on a VA or WAVE track, FLTR is the machine's and this chain reads TON, slot 5, alone:
//           see prepare)
//           5 CUT  cutoff      20 Hz to 18 kHz, exponential
//           6 RES  resonance   0 to 0.95 (0.85 in the 24 dB modes, where it compounds)
//           7 MOD  mode        OFF | LP12 | LP24 | BP12 | BP24 | HP12 | HP24
//     FX   12 LOF  lo-fi       0 is OFF and genuinely skipped; else bits 16->3, rate 1 -> 1/32
//          13 PAN  pan         0 hard left, 64 centre, 127 hard right
//          14 SNA  send A      delay, post-fader
//          15 SNB  send B      reverb, post-fader
//
// Drive sits on the FLTR page rather than the FX page track.hpp's comment suggests, so that the
// four knobs of one page are the whole filter section in signal order (drive, cutoff, resonance,
// mode) and both sends get a lockable parameter of their own. Nothing else reads these slots.
//
// Level and sidechain depth are NOT kit parameters. The machine's AMP page owns its own level
// (track.hpp), and docs/SPEC.md puts the sidechain duck in the mixer, not the track. Both reach
// the chain in ChainMix, which the mixer fills from the performance mixer each block.
#pragma once

#include <memory>
#include <cstdint>

#include "kern_abi.h"
#include <enaga/dsp.hpp>

#include "fx.hpp"
#include "track.hpp"

namespace kern::mach {

// --- the shared sidechain duck -------------------------------------------------------------
//
// Trigger-based, not an envelope follower: an attack / hold / release envelope fired by an
// explicit call, which is both tighter and far cheaper than detecting a kick in the audio.
// There is ONE of these for the whole mixer, rendered once per block, and each chain applies it
// with its own depth; eight tracks therefore cost eight multiply-adds a sample, not eight
// envelopes. Which track fires it is the app's business, not this file's.
class Duck {
public:
    // Control rate. attack/hold/release in seconds; the segments are linear.
    void init(float sample_rate);
    void set(float attack_s, float hold_s, float release_s);

    // Fire the duck, at a frame of the block for sample accuracy. At most one trigger per block
    // is remembered: at 1.33 ms a second one inside the same block is not a musical event.
    void trigger(uint32_t frame = 0);

    // This block's duck amount: 0 open, 1 fully ducked. Returns false and leaves `out` alone
    // when the duck is idle and nothing is pending, so an idle duck costs nothing at all.
    bool render(float *out, int frames);

    bool active() const { return stage_ != Stage::idle || pending_ != kNoTrigger; }
    float amount() const { return amount_; }
    void reset();

private:
    enum class Stage : uint8_t { idle, attack, hold, release };
    static constexpr uint32_t kNoTrigger = 0xFFFFFFFFu;

    float rate_ = 44100.0f;
    float attack_step_ = 1.0f, release_step_ = 1.0f;
    int hold_samples_ = 0;
    float amount_ = 0.0f;
    int held_ = 0;
    Stage stage_ = Stage::idle;
    uint32_t pending_ = kNoTrigger;
};

// --- what the mixer owns, per track ---------------------------------------------------------

// Gains the mixer sets, not the kit: the track fader and the sidechain depth.
struct ChainMix {
    float level = 1.0f;   // 0 silences the track (and its sends: the sends are post-fader)
    float duck = 0.0f;    // 0 bypasses the duck for this track, 1 ducks it fully
    float chorus = 0.0f;  // send C, the chorus: 0 none, 1 all (KitTrack::chorus), post-fader
    // WID on a MONO track (KitTrack::width, 2026-11-29): 0 off, 1 the widest. Only the highs
    // widen (InsertChain::process), and L + R is the track as it was. A POLY track's WID is its
    // voices' (core/width.hpp), so the engine leaves this 0 there.
    float width = 0.0f;
    // SLAP, the track's own echo (KitTrack::slap*): the level 0 off ... 1, the echo time in
    // frames (the engine turns the division into frames at the tempo), the feedback 0 ... 0.9
    // and the band-pass every echo goes through, in Hz.
    float slap = 0.0f;
    float slap_frames = 0.0f;
    float slap_feedback = 0.0f;
    float slap_tone_hz = 1000.0f;
    // SEND D (25-effects.md, FX1): the fourth send, into RETURN D's slot. 0 none ... 1, post-fader;
    // a track setting (Track::send_d), not a parameter.
    float send_d = 0.0f;
};

// A frozen source returning to its live instrument. The cache joins after both sources' inserts.
struct ChainBounceBlend {
    const float* left;
    const float* right;       // null for a mono cache
    int start;                // frame where the fade begins, negative after the first block
    int length;
};

// Where one chain adds its block. The mixer clears these, hands the same set to all eight
// chains, and processes them afterwards.
struct ChainOut {
    float *dry_l = nullptr;      // the stereo mix bus
    float *dry_r = nullptr;
    float *send_a = nullptr;     // send A, mono (delay)
    float *send_b = nullptr;     // send B, mono (reverb)
    float *send_c = nullptr;     // send C, mono (chorus)
    float *send_d = nullptr;     // send D, mono (RETURN D's slot, 25-effects.md)
    const float *duck = nullptr; // this block's duck amount, or nullptr while the duck is idle
    // A bounce's tap (RESAMPLE from a track): the track after drive, filter and lo-fi, before the
    // duck, the fader, the pan and the sends -- the track's own sound, which a sample of it should
    // be. Not ducked, because the duck's source keeps playing and would duck it a second time.
    // nullptr on every track but the one a take records.
    float *tap = nullptr;
    // KERN (RESAMPLE, SM2): a stereo tap. Set, process() writes its block into both, and
    // process_pair() each side into its own (`tap` the left) instead of the middle.
    float *tap_r = nullptr;
    const ChainBounceBlend* bounce_blend = nullptr;
};

enum class FilterMode : uint8_t { off = 0, lp12, lp24, bp12, bp24, hp12, hp24, count };

class InsertChain {
public:
    // No allocation: init() only latches the sample rate.
    void init(float sample_rate);
    // App::init() ONLY (through Mixer::init): the width's short delay line, from the pool. A
    // chain never given one (the line input's) ignores ChainMix::width.
    bool allocate_width();
    // And SLAP's line (kSlapMaxSeconds), the same way. 128 KiB a track.
    bool allocate_slap();

    // Control rate, once per block, before process(). Every coefficient, gain and reciprocal
    // this chain needs is computed here; the hot loops below only multiply and add.
    //
    // `tone`: the track's machine has a filter of its own (the VAs and the WAVE pair, D8), so
    // the FLTR page is not this chain's. Then drive is off and the filter is TON alone, slot 5:
    // 64 skips it, below 64 a 12 dB low-pass from 18 kHz down to 250 Hz, above it a 12 dB
    // high-pass from 20 Hz up to 1.5 kHz (core/project.hpp has the curves). Slots 4, 6 and 7
    // are not read.
    void prepare(const TrackParams &params, const ChainMix &mix, bool tone = false);

    // Runs the chain over the machine's mono block IN PLACE (the caller's buffer is scratch) and
    // adds the result into `out`. Call prepare() first.
    //
    // WIDTH (ChainMix::width), after the duck: the highs above kWidthSplitHz, delayed by
    // kWidthDelayMs, are a side signal added to the left and taken from the right, so
    //     L = pan_l (x + w s)    R = pan_r (x - w s)
    // which is wide above the split and exactly x in a mono sum (L + R at the middle). The sends
    // and a bounce's tap take x, the track as it was.
    void process(float *mono, int frames, const ChainOut &out);

    // The same over a STEREO track's pair (WID, core/width.hpp; a POLY machine's
    // render_add_stereo): drive, filter and lo-fi on each side with its own state, the duck on
    // both, PAN as a balance at the same constant-power gains, and the sends and a bounce's tap
    // from the pair's middle. Both buffers are consumed. A pair with the same block on both sides
    // gives what process() gives that block, to the rounding of the middle.
    void process_pair(float *left, float *right, int frames, const ChainOut &out);

    // A cached bounce has already passed through the machine and inserts. Apply this
    // track's live duck, width, fader, pan and sends without processing the inserts twice.
    void process_bounce(float *left, float *right, int frames, const ChainOut &out);

    // Filter state, lo-fi hold and gain ramps back to zero. init()-time and kit changes.
    void reset();
    // reset() and SLAP's line and filter too, all at once: a NaN somewhere in the chain (review
    // AU-1b). Audio thread, no allocation; up to 128 KiB cleared, so only when it is broken.
    void clear_all();
    // No NaN or inf in SLAP's or the width's line: an echo still to come (AU-1b). A pass over up to
    // 128 KiB; only while the mixer diagnoses a NaN.
    bool lines_finite() const;
    // Filter state and lo-fi hold only, leaving the gain ramps where they are: for a track whose
    // voices were just killed, so the next note neither inherits stored energy nor fades in.
    void clear_state();
    // The panic (Mixer::panic), with the master silent: the drive, filter, lo-fi and width split's
    // state back to zero, so nothing rings on (ringing() is false after it). The width's line and
    // the gains are left: idle() clears the line once the track is idle.
    void clear_ring();
    // The width stage's split and delay line back to silence (clear_state does this too).
    void clear_width();
    // A block in which the engine does not run this chain (the machine is idle or muted): what
    // the width's line still holds would otherwise sound under the next note's first 12 ms.
    // Clears it once, then costs a compare.
    // Nothing flows while idle, so the gains go straight to where they are heading: a track
    // unmuted between notes starts its next hit at full level, transient intact (KERN).
    void idle() {
        if (width_dirty_) clear_width();
        snap_stage();
        clear_slap_step();
        gain_l_ = target_l_;
        gain_r_ = target_r_;
        width_gain_ = width_target_;
        send_now_[0] = send_a_gain_;
        send_now_[1] = send_b_gain_;
        send_now_[2] = send_c_gain_;
        send_now_[3] = send_d_gain_;
        if (fx_ != nullptr)
            for (int k = 0; k < kInserts; k++) fx_[k].idle();
    }

    // KERN (QUALITY.md, "Zipper" and "Mutes"): the dry gains, the width and the sends glide to
    // their targets by kGainGlide of the gap a block (a one-pole at block rate, ramped linearly
    // inside each block), snapping once within kGainSnap. tau = 1.7 blocks: -20 dB of a mute in
    // 4 ms, -40 dB in 8 ms. A one-block linear ramp (STRATA's) put a kink at each end that a
    // held bass let through as a click; the sends stepped outright, into the delay's echoes.
    static constexpr float kGainGlide = 0.45f;
    static constexpr float kGainSnap = 1.0e-4f;
    static float glide(float now, float target) {
        const float moved = now + kGainGlide * (target - now);
        const float gap = moved - target;
        return gap < kGainSnap && gap > -kGainSnap ? target : moved;
    }

    // SLAP's echoes outlive the notes that made them. While tail() is true the engine keeps the
    // chain running on silence through process_tail(), which counts the tail down; process()
    // starts it again on every block the machine plays.
    bool tail() const { return slap_tail_ > 0 && slap_on(); }
    // KERN: the drive's DC blocker and the filter still hold energy (a resonant filter rings on
    // after the machine has stopped). The engine keeps the chain running on silence until they
    // fall under kRingFloor (-100 dB); skipped at once, the ring was cut mid-swing: a step in the
    // output the size of the ring (tests/test_engine_clicks.cpp). `paired`: the last block was a
    // stereo pair (process_pair), so the silence goes through both sides.
    static constexpr float kRingFloor = 1.0e-5f;
    bool ringing() const;
    bool paired() const { return pair_; }
    void process_tail(float *silence, int frames, const ChainOut &out);

    // The width stage's constants (process): where the highs start, the side's delay, and the
    // side's gain at full width (below 1, so neither channel can cancel to silence).
    static constexpr float kWidthSplitHz = 150.0f;
    static constexpr float kWidthDelayMs = 12.0f;
    static constexpr float kWidthSideMax = 0.8f;
    bool width_on() const { return width_target_ > 0.0f || width_gain_ > 0.0f; }

    // SLAP (process, after the lo-fi): each echo read off the line through a band-pass at the
    // tone, added to the block at the level, and fed back into the line with the block. The
    // time glides (kSlapGlide a frame) so a tempo or division change bends like tape instead of
    // clicking. The line holds kSlapMaxSeconds; a longer division at a slow tempo is clamped.
    static constexpr float kSlapMaxSeconds = 0.66f;
    static constexpr float kSlapGlide = 0.0005f;
    static constexpr float kSlapFeedbackMax = 0.9f;
    static constexpr int kSlapClearChunk = 4096;   // floats cleared a block once a tail is over
    bool slap_on() const { return slap_target_ > 0.0f || slap_gain_ > 0.0f; }
    // What the two lines took from the pool, for tests/test_memory.cpp.
    uint32_t line_bytes() const {
        return uint32_t(sizeof(float)) * ((width_allocated_ ? width_line_.capacity() : 0u) +
                                          (slap_allocated_ ? slap_line_.capacity() : 0u));
    }
    float slap_delay() const { return slap_delay_; }

    // The three-letter encoder label for one of the 16 slots; "---" for the ones a machine owns.
    static const char *param_name(int index);

    // Introspection for the mixer, the UI and the tests.
    FilterMode mode() const { return mode_; }
    float cutoff_hz() const { return cutoff_hz_; }
    bool lofi_on() const { return lofi_on_; }
    float send_a_gain() const { return send_a_gain_; }
    float send_b_gain() const { return send_b_gain_; }
    float send_c_gain() const { return send_c_gain_; }
    float send_d_gain() const { return send_d_gain_; }
    // AU6: send k (0-3, A-D) adds into its bus this block: its gain is not at rest on zero.
    bool send_live(int k) const {
        const float target[4] = {send_a_gain_, send_b_gain_, send_c_gain_, send_d_gain_};
        return send_now_[k] != 0.0f || target[k] != 0.0f;
    }

    // The track's two insert slots (25-effects.md §2, FX1): after the lo-fi, before SLAP, the tap,
    // the duck and the pan. The mixer owns them and hands each chain its pair at init; a chain
    // without (the line input's) has none. An insert is stereo: while one runs the mixer gives a
    // mono track's block to process_pair (WID on a mono track is then not heard: the pair has none).
    static constexpr int kInserts = 2;
    void set_inserts(FxUnit *slots) { fx_ = slots; }
    bool inserts_running() const {
        return fx_ != nullptr && (fx_[0].running() || fx_[1].running());
    }
    bool inserts_busy() const { return fx_ != nullptr && (fx_[0].busy() || fx_[1].busy()); }
    // True when the chain would add nothing anywhere, so process() returns immediately.
    bool silent() const;

private:
    float rate_ = 44100.0f;

    // drive
    bool drive_on_ = false;
    float drive_pos_ = 1.0f, drive_neg_ = 1.0f;
    // The clip's state (chainloops.h): the DC blocker's last input and output, the clip's last
    // input (its anti-aliasing), the low-pass after it. And the right side's, for process_pair.
    float dc_[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float dc_r_[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float drive_out_ = 1.0f, drive_lp_ = 1.0f;   // the level back down, the low-pass coefficient

    // KERN: drive and filter as they run (stage()). DRV glides to its settings above by
    // kGainGlide of the gap a block, ramped inside the block; DRV on or off, and the filter in
    // or out (F.MODE OFF), fade the stage over kStageFadeStep a block (4 blocks, 5.8 ms) against
    // the dry signal; one mode to another crossfades over the same time (mode_xf_ below). Switched
    // straight, each put a step under a sounding note (+32 to +41 dB of splatter on a long kick,
    // tests/test_engine_clicks.cpp). A chain not yet run, or idle, takes its settings at once.
    static constexpr float kStageFadeStep = 0.25f;
    void stage(float *left, float *right, int frames);
    void snap_stage();
    bool fresh_ = true;
    float drive_wet_ = 0.0f;
    float pos_now_ = 1.0f, neg_now_ = 1.0f, out_now_ = 1.0f, lp_now_ = 1.0f;
    float filter_wet_ = 0.0f;
    FilterMode run_mode_ = FilterMode::off;
    bool run_24_ = false;
    enaga::dsp::Svf::Output run_output_ = enaga::dsp::Svf::low_pass;
    enaga::dsp::SvfCoefficients run_coefficients_{};
    float dry_[int(KERN_BLOCK_FRAMES)] = {};
    float dry_r_[int(KERN_BLOCK_FRAMES)] = {};
    // KERN: F.MODE from one mode to another while the filter runs. Through the dry signal, out
    // and in again, the switch was a burst of the unfiltered drum between two filtered sounds
    // (+20 to +34 dB of splatter on a hat or snare turned from HP24 through BP: the Q-Link scan
    // in tests/test_engine_clicks.cpp). Now the old mode runs on a copy of the state (ghost_*)
    // and the output crossfades from it to the new one over the same 4 blocks; the new mode goes
    // on from the running state (a 24 dB mode from a 12 dB one starts its second stage from
    // rest). A mode reached inside a crossfade waits for it to end, so a fast turn skips modes
    // rather than cutting a fade short. mode_xf_ is the new mode's weight at the last block's end,
    // 1 when none is fading.
    float mode_xf_ = 1.0f;
    bool ghost_24_ = false;
    enaga::dsp::Svf::Output ghost_output_ = enaga::dsp::Svf::low_pass;
    enaga::dsp::SvfCoefficients ghost_coefficients_{};
    enaga::dsp::Svf ghost_a_{}, ghost_b_{}, ghost_r_a_{}, ghost_r_b_{};
    float ghost_[int(KERN_BLOCK_FRAMES)] = {};
    float ghost_r_[int(KERN_BLOCK_FRAMES)] = {};

    // filter
    FilterMode mode_ = FilterMode::off;
    bool filter_24_ = false;
    float cutoff_hz_ = 18000.0f;
    enaga::dsp::Svf::Output svf_output_ = enaga::dsp::Svf::low_pass;
    enaga::dsp::SvfCoefficients coefficients_{};
    enaga::dsp::Svf svf_a_{}, svf_b_{};
    enaga::dsp::Svf svf_r_a_{}, svf_r_b_{};   // the right side's, for process_pair

    // lo-fi
    bool lofi_on_ = false;
    float lofi_step_ = 1.0f, lofi_levels_ = 1.0f;
    uint32_t lofi_increment_ = 0xFFFFFFFFu, lofi_phase_ = 0xFFFFFFFFu;
    float lofi_hold_ = 0.0f;
    float lofi_hold_r_ = 0.0f;    // the right side's held sample; the clock is shared
    // Whether the last block went through process_pair. A track goes stereo when WID leaves 0,
    // often with a note sounding: the right side then takes over the left's state, which is what
    // the mono chain was holding, instead of starting cold or from the last time it was wide.
    bool pair_ = false;

    // duck
    float duck_depth_ = 0.0f;

    // pan, level and the sends
    float target_l_ = 0.0f, target_r_ = 0.0f;   // pan x level, this block's destination
    float gain_l_ = 0.0f, gain_r_ = 0.0f;       // where the ramp is now
    float send_a_gain_ = 0.0f, send_b_gain_ = 0.0f, send_c_gain_ = 0.0f;   // targets
    float send_d_gain_ = 0.0f;
    float send_now_[4] = {};                    // where the sends' gains are (glide)
    FxUnit *fx_ = nullptr;                      // the two insert slots (Mixer's), or none
    void add_sends(const float *mono, int frames, const ChainOut &out);
    void post_mono(float *mono, int frames, const ChainOut &out);
    void post_pair(float *left, float *right, int frames, const ChainOut &out);

    // 1 / frames, cached: a block's gain ramp needs it and nothing may divide in a loop.
    int ramp_frames_ = 0;
    float inv_frames_ = 1.0f;

    // width (mono tracks): the split's high-pass, the side's delay line, the side gain's ramp
    std::unique_ptr<float[]> width_buffer_;
    enaga::dsp::DelayLine width_line_{};
    bool width_allocated_ = false;
    bool width_dirty_ = false;                  // the line holds sound (idle)
    int width_delay_ = 0;                       // kWidthDelayMs in frames
    enaga::dsp::SvfCoefficients width_split_{};
    enaga::dsp::Svf width_hp_{};
    float width_target_ = 0.0f, width_gain_ = 0.0f;
    static constexpr int kChainFrames = int(KERN_BLOCK_FRAMES);
    float width_highs_[kChainFrames] = {};
    float width_side_[kChainFrames] = {};

    // slap
    void run_slap(float *mono, int frames);
    void clear_slap_step();
    std::unique_ptr<float[]> slap_buffer_;
    enaga::dsp::DelayLine slap_line_{};
    bool slap_allocated_ = false;
    bool slap_dirty_ = false;                   // the line holds sound
    int slap_clear_ = -1;                       // the next float to clear, -1 none pending
    float slap_max_frames_ = 0.0f;
    float slap_target_ = 0.0f, slap_gain_ = 0.0f;
    float slap_delay_target_ = 0.0f, slap_delay_ = 0.0f;
    float slap_feedback_ = 0.0f;
    int slap_tail_frames_ = 0, slap_tail_ = 0;
    enaga::dsp::SvfCoefficients slap_band_{};
    enaga::dsp::Svf slap_bp_{};
    float slap_taps_[kChainFrames] = {};
    float slap_delays_[kChainFrames] = {};
};

}  // namespace kern::mach
