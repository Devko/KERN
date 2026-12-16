// The effect slots (docs/concept/25-effects.md, FX1): one registry of effect types, the engines
// that run them, a pool they come from, and FxUnit, the runtime of one slot.
//
// Where slots sit (25 §2):
//   a track's INSERT 1 and INSERT 2   after the strip's drive, filter and lo-fi (InsertChain)
//   RETURN D                          a fourth send, fed by each track's SEND D (Mixer)
//   MASTER FX 1 and 2                 after the kill EQ, before the glue compressor (Mixer::master)
//   RETURN A-C (FX2)                  OFF is STOCK: the mixer's own delay, reverb and chorus as
//                                     before; any other type replaces it (Mixer::set_return)
//
// A slot is data (FxSlot: the type, a bypass, MIX or LEVEL, six parameter bytes) in the project,
// and an FxUnit in the mixer that holds an engine from the pool while the type is not OFF. Every
// parameter is a byte, 0-127, as the sends' are; what a byte means is the SendField it names
// (buses.hpp), so a TIME on an insert reads exactly as the delay send's, or an FxCurve (fx_slot.hpp)
// where no send has that knob.
//
// Real time: the engines take their lines from the heap in FxPool::init (Mixer::init, App::init
// only). Taking one from the pool and giving it back are flag flips; nothing allocates later.
#pragma once

#include <cstddef>
#include <cstdint>

#include "kern_abi.h"
#include <enaga/dsp.hpp>

#include "ambient.hpp"
#include "fx_slot.hpp"
#include "fx_listen.hpp"

namespace kern::mach {

// --- the engines --------------------------------------------------------------------------------

// Pattern time in beats at the start of this block. A queued launch or
// wrap can reset the clock partway through it.
struct FxClock {
    double beat = 0, increment = 0;
    int restart = -1;
};

class FxEngine {
public:
    virtual ~FxEngine() = default;
    // FxPool::init only: the lines, from the heap.
    virtual bool init(float sample_rate) = 0;
    // Control rate: the slot's bytes, the beat in seconds (tempo-synced times), and whether the
    // engine is quiet (a new time may jump rather than glide).
    virtual void set(const uint8_t *bytes, float beat_seconds, bool quiet) = 0;
    // ADDS level x the wet signal into out_l / out_r. in_* and out_* never alias.
    virtual void process(const float *in_l, const float *in_r, float *out_l, float *out_r, int n,
                         float level) = 0;
    // Blocks of kMaxFrames it rings on once unfed, to -60 dB, for the last set().
    virtual int tail_blocks() const = 0;
    // Holding its sound whatever the input (SPACE's FREEZE): the slot keeps it running unfed.
    virtual bool holds() const { return false; }
    // Its lines, for the panic's clear (Mixer::panic_bottom); how many spans were written.
    virtual int rings(RingSpan *out) const = 0;
    // After the lines were zeroed: filters and glides back to rest.
    virtual void reset_state() = 0;
    // No NaN or inf in its lines (AU-1b).
    virtual bool finite() const = 0;
    // Zero everything at once (AU-1b heal; a test). Not for the audio thread's normal path.
    virtual void clear() = 0;

    FxType type = FxType::off;
    // The kit's duck this block (Mixer::begin_block), 0 none .. 1 fully ducked a frame, or nullptr
    // while the duck is idle: COMP's SC. Points at the pool's.
    const float *const *sidechain = nullptr;
    // The project's key {root 0..11, scale index} (WM1), updated once a block by Mixer::set_key:
    // TUNE and HARMONY read it at process time while their KEY is PROJECT. Points at the pool's.
    const uint8_t *key = nullptr;
    const FxClock *clock = nullptr;
    bool taken = false;
    bool dirty = false;   // given back holding sound: cleared by FxPool::clear_step before reuse
};

// The pool every slot takes its engine from (25 §4). FX2's sizes keep the lines at about 27 MiB;
// FX6 sizes them from the Force bench (FX8).
class FxPool {
public:
    static constexpr int kDigital = 8, kLong = 2, kHall = 4, kChorus = 8;
    static constexpr int kTape = 4, kPlate = 4, kSpace = 2, kEnsemble = 8;
    // FX3's processors: small, so many.
    static constexpr int kFlanger = 8, kPhaser = 8, kTremolo = 8, kDrive = 16, kDistort = 8, kCrush = 8,
                         kEq = 24, kAutofilt = 8, kComp = 16;

    // FX12 / FX13's (fxcolour.cpp, fxvocal.cpp): the delays and the vocal pair take lines of tens of
    // thousands of floats, so fewer.
    static constexpr int kMultitap = 4, kAmp = 8, kHalf = 4, kVinyl = 4, kDoubler = 8, kTune = 4, kHarmony = 4;
    // FX9's (fxphase2.cpp): the delays and the grain delay take lines of seconds, so fewer.
    static constexpr int kDub = 4, kReverse = 4, kRoom = 4, kSpring = 4, kGated = 4, kTapeSat = 8, kComb = 8,
                         kGate = 8, kTransient = 8, kRing = 8, kShift = 4, kStutter = 4, kGrain = 4;
    static constexpr int kAtmosPerType = 2;  // two copies of each ambient return
    static constexpr int kStudioPerType = 8, kSpectral = 2, kVocoder = 2;
    static constexpr int kEngines = kDigital + kLong + kHall + kChorus + kTape + kPlate + kSpace + kEnsemble +
                                    kFlanger + kPhaser + kTremolo + kDrive + kDistort + kCrush + kEq +
                                    kAutofilt + kComp + kMultitap + kAmp + kHalf + kVinyl + kDoubler + kTune +
                                    kHarmony + kDub + kReverse + kRoom + kSpring + kGated + kTapeSat + kComb +
                                    kGate + kTransient + kRing + kShift + kStutter + kGrain + 4 * kAtmosPerType +
                                    9 * kStudioPerType + kSpectral + kVocoder;
    FxPool();
    ~FxPool();
    FxPool(const FxPool &) = delete;
    FxPool &operator=(const FxPool &) = delete;
    bool init(float sample_rate);
    // A free engine of `type` whose lines are clear, or nullptr (the pool of that type is spent,
    // still clearing, or OFF).
    FxEngine *take(FxType type);
    // Back to the pool; `dirty`: its lines hold sound, and clear_step zeroes them before any slot
    // takes it again.
    void give(FxEngine *engine, bool dirty);
    // Once a block (Mixer::finish_block): at most `budget` floats of the given-back engines' lines
    // zeroed, as the panic clears the sends' (Mixer::kPanicClearFloats). True while any is left.
    bool clear_step(std::size_t budget);
    int free_of(FxType type) const;   // free and clean
    // Once a block, before any track: the kit's duck curve (nullptr while idle), for COMP's SC.
    void set_sidechain(const float *curve) { sidechain_ = curve; }
    void set_clock(FxClock clock) { clock_ = clock; }
    // Once a block: the project's key, for TUNE and HARMONY (WM1).
    void set_key(uint8_t root, uint8_t scale) {
        key_[0] = root;
        key_[1] = scale;
    }
    // Each engine's lines, for a test of the memory bill.
    std::size_t bytes() const { return bytes_; }

private:
    FxEngine *engines_[kEngines] = {};
    const float *sidechain_ = nullptr;
    uint8_t key_[2] = {0, 0};
    FxClock clock_{};
    std::size_t bytes_ = 0;
    int clearing_ = -1;        // the engine clear_step is on, -1 none
    int span_ = 0;             // its span
    std::size_t off_ = 0;      // floats of that span done
};

// --- one slot at run time -----------------------------------------------------------------------

class FxUnit {
public:
    static constexpr int kMaxFrames = int(KERN_BLOCK_FRAMES);
    // Control rate, once a block: the stored slot, the beat. Takes, keeps or gives back the engine;
    // a type change fades the old wet out (about 20 ms) before the new one is taken.
    // `return_slot`: MIX is a LEVEL (wet only), not an insert's dry / wet.
    void set(const FxSlot &slot, float beat_seconds, FxPool &pool, bool return_slot);
    // An insert, in place on the pair: dry and wet by MIX, both ramped across the block. Feeds the
    // engine silence while bypassed or fading to another type.
    void process_insert(float *left, float *right, int n);
    void listen(FxListen* meter) { listen_ = meter; }
    // A return or master slot: `in_l` / `in_r` in (not changed), level x the wet added into out.
    // True when it rendered: wet_l() / wet_r() then hold this block's wet before LEVEL (FEED's).
    bool process_add(const float *in_l, const float *in_r, float *out_l, float *out_r, int n);
    const float *wet_l() const { return wet_l_; }
    const float *wet_r() const { return wet_r_; }
    // A master slot, in place (MIX as an insert's).
    void process_master(float *left, float *right, int n) { process_insert(left, right, n); }

    // Anything to run this block: a type on, a fade still going, or a tail ringing.
    bool running() const { return engine_ != nullptr && (on_ || wet_now_ > 0.0f || tail_ > 0); }
    // A type that is heard (not off, not bypassed, its engine taken).
    bool on() const { return engine_ != nullptr && on_; }
    bool ringing() const { return engine_ != nullptr && tail_ > 0; }
    // Something still to hear with the track idle: a tail, or a MIX or type fade not finished.
    bool busy() const {
        return engine_ != nullptr && (tail_ > 0 || wet_now_ != wet_to_ || dry_now_ != dry_to_);
    }
    // The type asked for found its pool spent (25 §4): the slot stays silent until one is free.
    bool refused() const { return refused_; }
    FxType type() const { return engine_ != nullptr ? engine_->type : FxType::off; }
    const FxEngine *engine() const { return engine_; }

    // Not run this block (its track idle or silent): nothing is heard, so the fades and the tail
    // end where they are going and a type change can give the engine back.
    void idle() {
        dry_now_ = dry_to_;
        wet_now_ = wet_to_;
        tail_ = 0;
    }
    // The panic: the engine's lines into `out` (and the unit marked to reset when they are clear).
    int rings(RingSpan *out);
    void after_clear();
    // The panic's clear (Mixer::panic_bottom ... panic_clear_step): held, the slot is a wire and
    // its engine is not run while its lines are zeroed.
    void hold(bool held) { held_ = held; }
    // AU-1b.
    bool finite() const { return engine_ == nullptr || engine_->finite(); }
    void heal();
    // Back to the pool at once (a project load; a test).
    void release(FxPool &pool);

private:
    FxListen* listen_ = nullptr;
    void ramp_gains(int n, float &dry_from, float &dry_step, float &wet_from, float &wet_step);
    // What the engine hears: the input, faded in as a new engine starts and out as it is let go (the
    // glide of ramp_gains), into in_a_ / in_b_ while the fade runs; else the input itself.
    void engine_input(const float *&in_l, const float *&in_r, bool feeding, int n);

    FxEngine *engine_ = nullptr;
    FxSlot want_{};          // the slot as last set
    uint8_t heard_p_[kFxParams] = {};   // the parameter bytes the engine was last given 
    bool heard_ = false;                // heard_p_ is the engine's (an engine is held and was set)
    bool dip_ = false;                  // a big change of parameters is waiting for the wet to be out
    bool on_ = false;        // the running type is the one wanted, and not bypassed
    bool refused_ = false;
    bool dirty_ = false;     // fed since the last clear (the panic clears only these)
    bool held_ = false;
    float beat_s_ = 0.5f;
    float dry_to_ = 1.0f, wet_to_ = 0.0f;   // targets
    float dry_now_ = 1.0f, wet_now_ = 0.0f;
    int tail_ = 0;
    int ramp_n_ = 0;
    float inv_n_ = 1.0f;
    float wet_l_[kMaxFrames] = {};
    float wet_r_[kMaxFrames] = {};
    float in_r_[kMaxFrames] = {};
    float in_now_ = 1.0f;    // the input's gain into the engine (0 on a new engine: it fades in)
    float in_a_[kMaxFrames] = {};
    float in_b_[kMaxFrames] = {};
};

}  // namespace kern::mach
