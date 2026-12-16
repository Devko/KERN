// SUBWERK: see subwerk.hpp and docs/concept/12-werk-synths.md.
#include <new>
#include "subwerk.hpp"

#include <algorithm>
#include <cmath>

namespace kern::mach {

namespace {

constexpr float kOneShotMin = 0.010f;  // seconds: the shortest a one-shot note sounds
constexpr float kCutLo = 20.0f, kCutHi = 20000.0f;
constexpr float kTimeLo = 0.0005f, kTimeHi = 20.0f;   // seconds: SubWerk's envelope times stay inside
constexpr double kTicksPerBeat = 96.0;                // core/timing: 96 PPQN

float offset(uint8_t b) {   // -1 .. +1, 0 at kCentre
    const float d = (float(b) - float(SubWerk::kCentre)) * (1.0f / 63.0f);
    return d < -1.0f ? -1.0f : d;
}
float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
float unit_plus(float base, uint8_t b) { return clampf(base + offset(b), 0.0f, 1.0f); }
float octaves(float base, uint8_t b, float oct, float lo, float hi) {
    return clampf(base * std::exp2(offset(b) * oct), lo, hi);
}
// The amp envelope's times: the knob shortens them no further than VA's shortest (machines/va.cpp)
// unless the preset's own is shorter. 1/16 of a 60 ms release was +21 dB at the note-off.
float amp_time(float base, uint8_t b, float oct, float lo) {
    return std::max(octaves(base, b, oct, kTimeLo, kTimeHi), std::min(base, lo));
}
constexpr float kMinAttack = 0.0025f, kMinDecay = 0.015f, kMinRelease = 0.060f;

}  // namespace

// --- pool -----------------------------------------------------------------------------------

SubWerkPool::~SubWerkPool() {
    for (auto *s : synth_) delete s;
}

bool SubWerkPool::init(float sample_rate) {
    for (int i = 0; i < kSize; i++) {
        if (!synth_[i]) synth_[i] = new (std::nothrow) sf::Synth(sample_rate);
        if (!synth_[i]) return false;
        used_[i] = false;
    }
    return true;
}

sf::Synth *SubWerkPool::acquire() {
    for (int i = 0; i < kSize; i++) {
        if (synth_[i] && !used_[i]) {
            used_[i] = true;
            synth_[i]->reset();
            return synth_[i];
        }
    }
    return nullptr;
}

void SubWerkPool::give_back(sf::Synth *synth) {
    for (int i = 0; i < kSize; i++) {
        if (synth_[i] == synth) {
            synth->reset();
            used_[i] = false;
        }
    }
}

int SubWerkPool::free_count() const {
    int n = 0;
    for (int i = 0; i < kSize; i++) n += synth_[i] && !used_[i];
    return n;
}

// --- presets ------------------------------------------------------------------------------

namespace {
#include "subwerk_presets.inc"
}  // namespace

const int SubWerkPresets::kCount = KERN_SUBWERK_PRESETS;

SubWerkPresets::SubWerkPresets() : patch_(new (std::nothrow) sf::Patch[KERN_SUBWERK_PRESETS]) {
    if (!patch_) return;
    for (int i = 0; i < kCount; i++) subwerk_factory_patch(i, patch_[i]);
}

SubWerkPresets::~SubWerkPresets() { delete[] patch_; }

// --- knobs ----------------------------------------------------------------------------------

void SubWerk::apply_knob(sf::Patch &p, int knob, uint8_t b) {
    if (b == kCentre) return;   // the preset's own value, exactly
    switch (knob) {
        case kTune: p.tune += (float(b) - float(kCentre)) * (kTuneSemis / 64.0f); break;
        case kWave1: p.osc[0].wave = unit_plus(p.osc[0].wave, b); break;
        case kWave2: p.osc[1].wave = unit_plus(p.osc[1].wave, b); break;
        case kOsc2: p.mixOsc2 = unit_plus(p.mixOsc2, b); break;
        case kSub: p.mixSub = unit_plus(p.mixSub, b); break;
        case kNoise: p.mixNoise = unit_plus(p.mixNoise, b); break;
        case kFeedback: p.mixFeedback = unit_plus(p.mixFeedback, b); break;
        case kCutoff: p.cutoffHz = octaves(p.cutoffHz, b, kCutOct, kCutLo, kCutHi); break;
        case kReso: p.res = unit_plus(p.res, b); break;
        case kEnvAmt: p.envAmount = clampf(p.envAmount + offset(b), -1.0f, 1.0f); break;
        case kDrive: p.drive = unit_plus(p.drive, b); break;
        // Both envelopes by the same factor: the preset's filter-to-amp shape stays.
        case kAttack:
            p.fenv.attack = octaves(p.fenv.attack, b, kTimeOct, kTimeLo, kTimeHi);
            p.aenv.attack = amp_time(p.aenv.attack, b, kTimeOct, kMinAttack);
            break;
        case kDecay:
            p.fenv.decay = octaves(p.fenv.decay, b, kTimeOct, kTimeLo, kTimeHi);
            p.aenv.decay = amp_time(p.aenv.decay, b, kTimeOct, kMinDecay);
            break;
        case kRelease:
            p.fenv.release = octaves(p.fenv.release, b, kTimeOct, kTimeLo, kTimeHi);
            p.aenv.release = amp_time(p.aenv.release, b, kTimeOct, kMinRelease);
            break;
        default: break;
    }
}

// --- the machine ----------------------------------------------------------------------------

void SubWerk::init(float sample_rate) {
    rate_ = sample_rate > 0.0f ? sample_rate : 44100.0f;
}

void SubWerk::set_unit(uint32_t unit) {
    unit_ = unit ? unit : 1;
    if (synth_) synth_->seed(unit_);
    dirty_ = true;
}

void SubWerk::attach(sf::Synth *synth) {
    synth_ = synth;
    n_events_ = n_gates_ = 0;
    if (synth_) {
        synth_->reset();
        synth_->seed(unit_);
        dirty_ = true;
        send_patch();
    }
}

sf::Synth *SubWerk::detach() {
    sf::Synth *s = synth_;
    if (s) s->reset();
    synth_ = nullptr;
    n_events_ = n_gates_ = 0;
    return s;
}

void SubWerk::set_preset(const sf::Patch *preset) {
    if (preset == base_) return;
    base_ = preset;
    send_patch();
}

void SubWerk::send_patch() {
    patch_ = base_ ? *base_ : sf::Patch{};
    if (knobs_valid_)
        for (int k = 0; k < kKnobs; k++) apply_knob(patch_, k, knobs_[k]);
    patch_.tune += pitch_mod_;
    patch_.unit = unit_;
    slide_patch_ = patch_;
    slide_patch_.glideMode = sf::GL_ALWAYS;
    slide_patch_.trigger = sf::TR_SINGLE;
    slide_patch_.glideGated = false;
    if (slide_patch_.glideType == sf::GT_RATE || slide_patch_.glideTime < kSlideFloor) {
        slide_patch_.glideType = sf::GT_TIME;
        slide_patch_.glideTime = slide_patch_.glideTime > kSlideFloor ? slide_patch_.glideTime : kSlideFloor;
    }
    if (synth_) synth_->setPatch(patch_);
    dirty_ = false;
}

void SubWerk::prepare(const TrackParams &params) {
    for (int k = 0; k < kKnobs; k++) {
        const uint8_t b = params.get(kKnobByte[k]);
        if (!knobs_valid_ || b != knobs_[k]) dirty_ = true;
        knobs_[k] = b;
    }
    knobs_valid_ = true;
    if (dirty_) send_patch();
}

void SubWerk::set_pitch_mod(float semis) {
    if (semis == pitch_mod_) return;
    pitch_mod_ = semis;
    send_patch();
}

void SubWerk::set_tick_frames(float frames) {
    // The tempo, for SubWerk's synced LFOs and envelope sync (free running: KERN sends no position).
    if (!synth_ || frames <= 0.0f) return;
    synth_->setTransport(60.0 * double(rate_) / (kTicksPerBeat * double(frames)), 0.0, false, false);
}

void SubWerk::push(const Event &ev) {
    if (n_events_ >= kMaxEvents) return;   // 64 in one block: the rest of a flood is dropped
    int i = n_events_++;
    while (i > 0 && (events_[i - 1].frame > ev.frame ||
                     (events_[i - 1].frame == ev.frame && events_[i - 1].order > ev.order))) {
        events_[i] = events_[i - 1];
        i--;
    }
    events_[i] = ev;
}

void SubWerk::add_gate(uint8_t note, uint32_t frames) {
    for (int i = 0; i < n_gates_; i++) {
        if (gates_[i].note == note) {   // the same note again: its new gate replaces the old
            gates_[i].left = frames;
            return;
        }
    }
    if (n_gates_ < kMaxGates) gates_[n_gates_++] = {note, frames};
}

void SubWerk::trigger(const Trig &trig) {
    if (!synth_) return;
    const uint32_t frame = trig.frame < KERN_BLOCK_FRAMES ? trig.frame : KERN_BLOCK_FRAMES - 1;
    // Mono: the step's note replaces the one sounding from an earlier step. A slid step lets the
    // earlier one go only after it has started, so SubWerk sees a legato key change.
    for (int i = 0; i < n_gates_;) {
        if (gates_[i].note != trig.note) {
            push({frame, gates_[i].note, 0, uint8_t(trig.slide ? 2 : 0), false});
            gates_[i] = gates_[--n_gates_];
        } else {
            i++;
        }
    }
    const uint8_t vel = trig.accent ? 127 : (trig.velocity ? trig.velocity : 1);
    push({frame, trig.note, vel, 1, trig.slide});
    if (trig.gate_frames > 0) {
        add_gate(trig.note, frame + trig.gate_frames);
    } else if (!trig.held) {
        // A one-shot: through the preset's delay, attack, hold and decay, then its release.
        const sf::EnvPatch &a = patch_.aenv;
        float s = a.delay + a.attack + a.hold + a.decay;
        s = s < kOneShotMin ? kOneShotMin : (s > 30.0f ? 30.0f : s);
        add_gate(trig.note, frame + uint32_t(s * rate_));
    }
}

void SubWerk::release(uint8_t note) {
    if (!synth_) return;
    for (int i = 0; i < n_gates_;) {
        if (gates_[i].note == note) gates_[i] = gates_[--n_gates_];
        else i++;
    }
    // At the end of the block, after everything else in it (polywerk.cpp, release).
    push({kAtEnd, note, 0, 2, false});
}

void SubWerk::release_all() {
    n_events_ = n_gates_ = 0;
    if (synth_) synth_->allNotesOff();
}

void SubWerk::kill_all() {
    n_events_ = n_gates_ = 0;
    if (synth_) synth_->reset();
}

void SubWerk::render_add(float *out, int frames) {
    frames = frames < int(KERN_BLOCK_FRAMES) ? frames : int(KERN_BLOCK_FRAMES);
    if (!synth_ || frames <= 0) {
        n_events_ = 0;
        return;
    }
    float *l = mono_[0], *r = mono_[1];
    // Gates ending inside this block become note-offs on their frame; the rest count down.
    for (int i = 0; i < n_gates_;) {
        if (gates_[i].left < uint32_t(frames)) {
            push({gates_[i].left, gates_[i].note, 0, 0, false});
            gates_[i] = gates_[--n_gates_];
        } else {
            gates_[i++].left -= uint32_t(frames);
        }
    }
    int pos = 0;
    for (int e = 0; e < n_events_; e++) {
        const Event &ev = events_[e];
        const int at = ev.frame < uint32_t(frames) ? int(ev.frame) : frames - 1;
        if (at > pos) {
            synth_->render(l + pos, r + pos, at - pos);
            pos = at;
        }
        if (ev.velocity == 0) {
            synth_->noteOff(ev.note);
        } else if (ev.slide) {
            synth_->setPatch(slide_patch_);
            synth_->noteOn(ev.note, ev.velocity);
            synth_->setPatch(patch_);
        } else {
            synth_->noteOn(ev.note, ev.velocity);
        }
    }
    n_events_ = 0;
    if (pos < frames) synth_->render(l + pos, r + pos, frames - pos);
    for (int i = 0; i < frames; i++) out[i] += l[i];
}

bool SubWerk::active() const {
    if (!synth_) return false;
    return n_events_ > 0 || !synth_->info().silent;
}

const char *SubWerk::param_name(int index) const {
    switch (index) {
        case 0: return "TUN";
        case 1: return "WV1";
        case 2: return "WV2";
        case 3: return "OS2";
        case 8: return "SUB";
        case 9: return "NOI";
        case 11: return "FBK";
        default: return "---";
    }
}

}  // namespace kern::mach
