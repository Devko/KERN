// POLYWERK: see polywerk.hpp and docs/concept/12-werk-synths.md.
#include <new>
#include "polywerk.hpp"

#include <cmath>

namespace kern::mach {

namespace {

constexpr float kTwoPi = 6.28318531f;
constexpr float kDcHz = 5.0f;          // the DC blocker's corner (12 §3.9)
constexpr float kDcRest = 1e-5f;       // below this the blocker's tail counts as silence
constexpr float kOneShotMin = 0.010f;  // seconds: the shortest a one-shot note sounds
constexpr double kTicksPerBeat = 96.0;   // core/timing: 96 PPQN
float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

}  // namespace

// --- tables ---------------------------------------------------------------------------------

PolyWerkTables::PolyWerkTables() {
    for (auto &r : ready_) r.store(nullptr, std::memory_order_relaxed);
}

PolyWerkTables::~PolyWerkTables() {
    for (auto *t : owned_) delete t;
}

int PolyWerkTables::build_all(const std::atomic<bool> *stop) {
    const int count = pf::builtinCount() < kCount ? pf::builtinCount() : kCount;
    int built = 0;
    for (int i = 0; i < count; i++) {
        if (stop && stop->load(std::memory_order_relaxed)) break;
        if (ready_[i].load(std::memory_order_acquire)) continue;
        if (i == 0) {
            ready_[0].store(&pf::classicBuiltin(), std::memory_order_release);
        } else {
            if (!owned_[i]) owned_[i] = new (std::nothrow) pf::Wavetable;
            if (!owned_[i]) break;   // keep previously published tables and Classic
            if (!pf::buildBuiltin(i, *owned_[i])) continue;
            ready_[i].store(owned_[i], std::memory_order_release);
        }
        built++;
    }
    return built;
}

// --- pool -----------------------------------------------------------------------------------

PolyWerkPool::~PolyWerkPool() {
    for (auto *s : synth_) delete s;
}

bool PolyWerkPool::init(float sample_rate) {
    for (int i = 0; i < kSize; i++) {
        if (!synth_[i]) synth_[i] = new (std::nothrow) pf::Synth(sample_rate);
        if (!synth_[i]) return false;
        used_[i] = false;
    }
    return true;
}

pf::Synth *PolyWerkPool::acquire() {
    for (int i = 0; i < kSize; i++) {
        if (synth_[i] && !used_[i]) {
            used_[i] = true;
            synth_[i]->reset();
            return synth_[i];
        }
    }
    return nullptr;
}

void PolyWerkPool::give_back(pf::Synth *synth) {
    for (int i = 0; i < kSize; i++) {
        if (synth_[i] == synth) {
            synth->reset();
            used_[i] = false;
        }
    }
}

int PolyWerkPool::free_count() const {
    int n = 0;
    for (int i = 0; i < kSize; i++) n += synth_[i] && !used_[i];
    return n;
}

// --- presets ------------------------------------------------------------------------------

namespace {
#include "polywerk_presets.inc"
}  // namespace

const int PolyWerkPresets::kCount = KERN_POLYWERK_PRESETS;

PolyWerkPresets::PolyWerkPresets() : preset_(new (std::nothrow) PolyWerkPreset[KERN_POLYWERK_PRESETS]) {
    if (!preset_) return;
    for (int i = 0; i < kCount; i++) polywerk_factory_patch(i, preset_[i].patch, preset_[i].table);
}

PolyWerkPresets::~PolyWerkPresets() { delete[] preset_; }

// --- knobs ----------------------------------------------------------------------------------

float PolyWerk::offset(uint8_t b) { return clampf((float(b) - 64.0f) / 63.0f, -1.0f, 1.0f); }

namespace {
// An envelope time moved by a knob's offset, x1/16 .. x16, but not below `lo` unless the preset's
// own time already is.
float knob_time(float t, float o, float lo) { return std::max(t * std::exp2(o * PolyWerk::kTimeOct), std::min(t, lo)); }
}  // namespace

int PolyWerk::apply_knob(pf::Patch &p, int knob, uint8_t b, const PolyWerkTables *tables) {
    const float o = offset(b);
    switch (knob) {
        case kTune:
            for (auto &osc : p.osc) osc.pitch += (float(b) - 64.0f) * (kTuneSemis / 64.0f);
            break;
        case kWave: {
            const int choice = clampi(int(b) * kWaves / 128, 0, kWaves - 1);
            if (choice == 0) break;   // the preset's own
            if (choice <= kClassicWaves) {
                p.osc[0].wave = pf::OW_SINE + (choice - 1);   // sine, triangle, saw, square, pulse, noise
                break;
            }
            const int table = choice - 1 - kClassicWaves;
            p.osc[0].wave = pf::OW_TABLE;
            p.osc[0].table = tables ? tables->get(table) : nullptr;   // null: Classic until built
            return table;
        }
        case kPosition: p.osc[0].pos = clampf(p.osc[0].pos + o, 0.0f, 1.0f); break;
        case kDetune:
            for (auto &osc : p.osc) osc.detune = clampf(osc.detune + o, 0.0f, 1.0f);
            break;
        case kUnison: {
            const int choice = clampi(int(b) * kUnisonChoices / 128, 0, kUnisonChoices - 1);
            if (choice > 0) p.osc[0].unison = choice;
            break;
        }
        case kOsc2: p.osc[1].level = clampf(p.osc[1].level + o, 0.0f, 1.0f); break;
        case kDrive:
            for (auto &f : p.flt) f.drive = clampf(f.drive + o, 0.0f, 1.0f);
            break;
        case kCutoff:
            for (auto &f : p.flt) f.cutoffHz = clampf(f.cutoffHz * std::exp2(o * kCutoffOct), 20.0f, 20000.0f);
            break;
        case kReso: p.flt[0].res = clampf(p.flt[0].res + o, 0.0f, 1.0f); break;
        case kEnvAmt: p.flt[0].env = clampf(p.flt[0].env + o, -1.0f, 1.0f); break;
        case kAttack: p.env[0].a = knob_time(p.env[0].a, o, kMinAttack); break;
        case kDecay: p.env[0].d = knob_time(p.env[0].d, o, kMinDecay); break;
        case kSustain: p.env[0].s = clampf(p.env[0].s + o, 0.0f, 1.0f); break;
        case kRelease: p.env[0].r = knob_time(p.env[0].r, o, kMinRelease); break;
        default: break;
    }
    return -1;
}

uint8_t PolyWerk::wave_byte(int choice) {
    choice = clampi(choice, 0, kWaves - 1);
    return uint8_t((choice * 128 + 64) / kWaves);
}

// --- the machine ----------------------------------------------------------------------------

void PolyWerk::init(float sample_rate) {
    rate_ = sample_rate > 0.0f ? sample_rate : 44100.0f;
    dc_coef_ = 1.0f - kTwoPi * kDcHz / rate_;
}

void PolyWerk::attach(pf::Synth *synth) {
    synth_ = synth;
    n_events_ = n_gates_ = 0;
    dc_x_[0] = dc_x_[1] = dc_y_[0] = dc_y_[1] = 0.0f;
    if (synth_) {
        synth_->reset();
        dirty_ = true;
        send_patch();
        if (tick_frames_ > 0.0f) set_tick_frames(tick_frames_);
    }
}

void PolyWerk::set_tick_frames(float frames) {
    if (frames <= 0.0f) return;
    tick_frames_ = frames;
    if (synth_) synth_->setTransport(60.0 * double(rate_) / (kTicksPerBeat * double(frames)), 0.0, false, false);
}

pf::Synth *PolyWerk::detach() {
    pf::Synth *s = synth_;
    if (s) s->reset();
    synth_ = nullptr;
    n_events_ = n_gates_ = 0;
    return s;
}

void PolyWerk::set_preset(const PolyWerkPreset *preset) {
    if (preset == base_) return;
    base_ = preset;
    send_patch();
}

void PolyWerk::send_patch() {
    patch_ = base_ ? base_->patch : pf::Patch{};
    for (int o = 0; o < 2; o++) {
        wanted_[o] = base_ ? base_->table[o] : 0;
        patch_.osc[o].table = tables_ ? tables_->get(wanted_[o]) : nullptr;   // null: Classic
    }
    if (knobs_valid_) {
        for (int k = 0; k < kKnobs; k++) {
            const int t = apply_knob(patch_, k, knobs_[k], tables_);
            if (t >= 0) wanted_[0] = t;
        }
    }
    for (auto &o : patch_.osc) {
        o.unison = clampi(o.unison, 1, kMaxUnison);
        o.pitch += pitch_mod_;
    }
    for (int o = 0; o < 2; o++)   // nothing to wait for: Classic, or the table is already there
        if (wanted_[o] <= 0 || patch_.osc[o].table != nullptr) wanted_[o] = -1;
    if (synth_) synth_->setPatch(patch_);
    dirty_ = false;
}

void PolyWerk::prepare(const TrackParams &params) {
    for (int k = 0; k < kKnobs; k++) {
        const uint8_t b = params.get(kKnobByte[k]);
        if (!knobs_valid_ || b != knobs_[k]) dirty_ = true;
        knobs_[k] = b;
    }
    knobs_valid_ = true;
    // A table still being built at start-up played as Classic: once it is there, take it.
    for (int o = 0; o < 2; o++)
        if (wanted_[o] > 0 && tables_ && tables_->get(wanted_[o])) dirty_ = true;
    if (dirty_) send_patch();
}

void PolyWerk::set_pitch_mod(float semis) {
    if (semis == pitch_mod_) return;
    pitch_mod_ = semis;
    send_patch();
}

void PolyWerk::push(uint32_t frame, uint8_t note, uint8_t velocity) {
    if (n_events_ >= kMaxEvents) {   // 64 in one block: the rest of a flood is dropped...
        if (velocity != 0 || !synth_) return;
        // ...but never a note-off, which would leave a voice stuck: its note-on still queued is
        // taken back (the note never sounds), else the note lets go now.
        for (int i = n_events_ - 1; i >= 0; i--) {
            if (events_[i].note == note && events_[i].velocity != 0) {
                for (int j = i; j + 1 < n_events_; j++) events_[j] = events_[j + 1];
                n_events_--;
                return;
            }
        }
        synth_->noteOff(note);
        return;
    }
    // Kept in frame order; at the same frame a note-off goes first, so a gate ending where the same
    // note starts again lets go before the new attack.
    int i = n_events_++;
    while (i > 0 && (events_[i - 1].frame > frame || (events_[i - 1].frame == frame && velocity == 0 &&
                                                       events_[i - 1].velocity != 0))) {
        events_[i] = events_[i - 1];
        i--;
    }
    events_[i] = {frame, note, velocity};
}

void PolyWerk::add_gate(uint8_t note, uint32_t frames) {
    for (int i = 0; i < n_gates_; i++) {
        if (gates_[i].note == note) {   // the same note again: its new gate replaces the old
            gates_[i].left = frames;
            return;
        }
    }
    if (n_gates_ < kMaxGates) {
        gates_[n_gates_++] = {note, frames};
        return;
    }
    // Full: the gate ending soonest ends now (a dropped gate would never send its note-off).
    int soonest = 0;
    for (int i = 1; i < n_gates_; i++)
        if (gates_[i].left < gates_[soonest].left) soonest = i;
    push(0, gates_[soonest].note, 0);
    gates_[soonest] = {note, frames};
}

void PolyWerk::trigger(const Trig &trig) {
    if (!synth_) return;
    const uint32_t frame = trig.frame < KERN_BLOCK_FRAMES ? trig.frame : KERN_BLOCK_FRAMES - 1;
    push(frame, trig.note, trig.velocity ? trig.velocity : 1);
    if (trig.gate_frames > 0) {
        add_gate(trig.note, frame + trig.gate_frames);
    } else if (!trig.held) {
        // A one-shot: through the preset's attack and decay, then its release (track.hpp, `held`).
        float s = patch_.env[0].a + patch_.env[0].d;
        s = s < kOneShotMin ? kOneShotMin : s;
        add_gate(trig.note, frame + uint32_t(s * rate_));
    }
}

void PolyWerk::release(uint8_t note) {
    if (!synth_) return;
    for (int i = 0; i < n_gates_;) {
        if (gates_[i].note == note) gates_[i] = gates_[--n_gates_];
        else i++;
    }
    // At the end of the block, after everything else in it: a key pressed and let go within one
    // block still starts, then ends (at most one block, 1.45 ms, late).
    push(kAtEnd, note, 0);
}

void PolyWerk::release_all() {
    n_events_ = n_gates_ = 0;
    if (synth_) synth_->allNotesOff();
}

void PolyWerk::kill_all() {
    n_events_ = n_gates_ = 0;
    if (synth_) synth_->reset();
    dc_x_[0] = dc_x_[1] = dc_y_[0] = dc_y_[1] = 0.0f;
}

void PolyWerk::render_pair(float *left, float *right, int frames) {
    if (!synth_ || frames <= 0) {
        for (int i = 0; i < frames; i++) left[i] = right[i] = 0.0f;
        n_events_ = 0;
        return;
    }
    // A wanted table built since the last prepare (the engine calls prepare only when a byte moves,
    // so a preset waiting for its table would play Classic until a knob turned).
    if (tables_ && ((wanted_[0] > 0 && tables_->get(wanted_[0])) || (wanted_[1] > 0 && tables_->get(wanted_[1]))))
        send_patch();
    // Gates ending inside this block become note-offs on their frame; the rest count down.
    for (int i = 0; i < n_gates_;) {
        if (gates_[i].left < uint32_t(frames)) {
            push(gates_[i].left, gates_[i].note, 0);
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
            synth_->render(left + pos, right + pos, at - pos);
            pos = at;
        }
        if (ev.velocity) synth_->noteOn(ev.note, ev.velocity);
        else synth_->noteOff(ev.note);
    }
    n_events_ = 0;
    if (pos < frames) synth_->render(left + pos, right + pos, frames - pos);

    // The DC blocker: y = x - x[-1] + c y[-1].
    float *ch[2] = {left, right};
    for (int c = 0; c < 2; c++) {
        float x1 = dc_x_[c], y1 = dc_y_[c];
        float *s = ch[c];
        for (int i = 0; i < frames; i++) {
            const float x = s[i];
            y1 = x - x1 + dc_coef_ * y1;
            x1 = x;
            s[i] = y1;
        }
        dc_x_[c] = x1;
        dc_y_[c] = std::fabs(y1) < 1e-20f ? 0.0f : y1;   // no subnormals in the state
    }
}

void PolyWerk::render_add(float *out, int frames) {
    frames = frames < int(KERN_BLOCK_FRAMES) ? frames : int(KERN_BLOCK_FRAMES);
    render_pair(pair_[0], pair_[1], frames);
    for (int i = 0; i < frames; i++) out[i] += 0.5f * (pair_[0][i] + pair_[1][i]);
}

void PolyWerk::render_add_stereo(float *left, float *right, int frames) {
    frames = frames < int(KERN_BLOCK_FRAMES) ? frames : int(KERN_BLOCK_FRAMES);
    render_pair(pair_[0], pair_[1], frames);
    for (int i = 0; i < frames; i++) {
        left[i] += pair_[0][i];
        right[i] += pair_[1][i];
    }
}

bool PolyWerk::active() const {
    if (!synth_) return false;
    return synth_->activeVoices() > 0 || n_events_ > 0 || std::fabs(dc_y_[0]) > kDcRest ||
           std::fabs(dc_y_[1]) > kDcRest || std::fabs(dc_x_[0]) > kDcRest || std::fabs(dc_x_[1]) > kDcRest;
}

bool PolyWerk::would_add_voice(uint8_t note) const {
    if (!synth_) return false;
    for (int i = 0; i < pf::kMaxVoices; i++) {
        const auto v = synth_->voiceInfo(i);
        if (v.active && v.gate && v.note == int(note) && !patch_.sameNoteNew) return false;   // retriggers
    }
    return true;
}

int PolyWerk::quietest_voice(float &level) const {
    int pick = -1;
    if (!synth_) return pick;
    for (int i = 0; i < pf::kMaxVoices; i++) {
        const auto v = synth_->voiceInfo(i);
        if (!v.active) continue;
        if (pick < 0 || v.level < level) {
            pick = i;
            level = v.level;
        }
    }
    return pick;
}

const char *PolyWerk::param_name(int index) const {
    switch (index) {
        case 0: return "TUN";
        case 1: return "WAV";
        case 2: return "POS";
        case 3: return "DET";
        case 8: return "UNI";
        case 9: return "OS2";
        case 11: return "DRV";
        default: return "---";
    }
}

}  // namespace kern::mach
