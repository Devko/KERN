// ENERGY and TRANSPOSE: STRATA's live moves (STRATA FEATURES.md "ENERGY", "TRANSPOSE") in KERN's
// engine, 2026-12-12. Both are performance state: they never write the pattern, are not saved and
// are not undone, so turning back to 0 is the programmed part to the bit.
//
// ENERGY (core/energy.hpp has the design): down thins every track in tier order, hats first and the
// kick last, by fixed draws per step, so the next click down drops exactly one more set of hits
// and turning back brings each one back where it was; up lifts probabilities and adds quiet ghosts
// on empty steps, each with the note and locks of the plain trig before it. Trigless steps (locks
// only) are never touched. The draws' seed is the pattern's slot: KERN patterns carry no seed.
//
// TRANSPOSE: every melodic track (not KICK, SNARE, HAT, PERC) moves by semitones, -12 .. +12, on
// top of the track's own TRANSPOSE parameter: steps, keys and the arp. The project's key (WM1,
// core/scales.hpp) sets the unit: IN KEY (the default of a new project) moves by the key's degrees,
// so +2 in F minor takes F to Ab and C to Eb and every note stays in the key; SEMI (a project from
// before the key) by semitones, STRATA's SEMI mode. A held key is released at the pitch it started
// at (Engine::key_shift_). A take records the keys as played.
//
// RESET PERFORM (LV30, live review LP10 / LD5; hold DELETE + MASTER): every performance overlay back
// to neutral at the launch line (SHIFT: now), the way back from a breakdown built from several of
// them in one move. Each one leaves through its own existing fade or glide, so the reset is as
// click-free as the moves it undoes: the perf FX rides out over FX GLIDE's release (perfmix.hpp),
// the kill switches go through the kill EQ's gain glide (buses.cpp eq_target_), the looper fades
// its mix out before it clears, the beat repeat crossfades back to the live master (repeat.hpp),
// the XY field's wet glides out (dj_wet_), a macro's targets move as a knob does (the machines'
// parameter glides). ENERGY and TRANSPOSE act on the next notes only. Sounds, patterns, mutes,
// scenes, the crossfader, tempo and the transport are never touched; none of the overlays is
// undoable, so neither is the reset. The macros' positions are saved with the project: moving them
// is an edit for the autosave, not an undo step.
#include <cstdio>

#include "../core/energy.hpp"
#include "../core/macros.hpp"
#include "../core/scales.hpp"
#include "perfmix.hpp"
#include "engine.hpp"
#include "track_rt.hpp"

namespace kern {
namespace {

constexpr int kTransposeRange = 12;

uint32_t energy_seed(int pat) { return 0x4B45524Eu ^ (uint32_t(pat) * 0x9E3779B9u); }   // "KERN"

int clamp_i(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

}  // namespace

void Engine::moves_command(const Command& c) {
    if (c.type == Cmd::Energy) {
        hand_take(kSecEnergy);   // WM3: the hand's until BACK TO SONG (song.cpp)
        const int8_t was = energy_;
        if (c.a == 0) energy_ = int8_t(clamp_i(c.b, -kEnergyRange, kEnergyRange));
        else if (c.a == 1) energy_ = energy_turn(energy_, c.b);
        else energy_ = 0;
        if (energy_ != was) {
            if (energy_ == 0) toast("Energy: rest");
            else toast("Energy %+d", int(energy_));
        }
        return;
    }
    if (c.type == Cmd::Transpose) {
        hand_take(kSecTranspose);   // WM3
        const int8_t was = transpose_;
        if (c.a == 0) transpose_ = int8_t(clamp_i(c.b, -kTransposeRange, kTransposeRange));
        else if (c.a == 1) transpose_ = int8_t(clamp_i(int(transpose_) + c.b, -kTransposeRange, kTransposeRange));
        else transpose_ = 0;
        if (transpose_ != was) {
            if (transpose_ == 0) toast("Transpose: 0");
            else toast(key_in(live_->key_follow) ? "Transpose %+d in key" : "Transpose %+d", int(transpose_));
        }
    }
}

int Engine::moved_note(int t, int note) const {
    if (transpose_ != 0 && !machine_is_drum(tr_[t].machine)) {
        const Project& p = *live_;
        if (key_in(p.key_follow) && p.key_scale != kScaleChromatic) note = key_move(p.key_root, p.key_scale, note, transpose_);
        else note += transpose_;
    }
    return note < 0 ? 0 : (note > 127 ? 127 : note);
}

uint8_t Engine::energy_prob(uint8_t prob) const { return energy_ > 0 ? energy_probability(prob, energy_) : prob; }

bool Engine::energy_drops(int t, const Step& s, int step, int pat) const {
    if (energy_ >= 0 || step < 0) return false;
    return !energy_keeps(energy_, energy_tier(tr_[t].machine), energy_seed(pat), t, step,
                         (s.flags & kStepAccent) != 0);
}

void Engine::energy_fill(int t, int len, int step, int pat, uint32_t loop, double at_abs) {
    uint8_t velocity = 0;
    if (!energy_ghost(stage_fill() ? kEnergyRange : energy_, energy_tier(tr_[t].machine), energy_seed(pat), t, step, velocity)) return;
    const int src = energy_source_step(*live_, pat, t, len, step);
    if (src < 0) return;   // a track that plays nothing every pass gets no ghost
    Step g = step_get(*live_, pat, t, src);
    g.velocity = velocity;
    g.cond = 0;
    g.micro = 0;
    g.retrig = 0;
    g.retrig_mode = 0;
    g.prob = 100;
    g.flags = uint8_t(g.flags & ~kStepAccent);
    eval_trig(t, g, loop, at_abs);   // no step: a ghost is never thinned
}

void Engine::perform_reset_command(const Command& c) {
    if (c.a == 0) {   // a waiting reset is cancelled
        if (perf_reset_pending_) {
            perf_reset_pending_ = false;
            toast("Perform reset cancelled");
        }
        return;
    }
    if (c.param == 1 || !playing_ || launch_quantize_steps() <= 1) perform_reset_now();
    else perf_reset_pending_ = true;
}

void Engine::perform_reset_now() {
    perf_reset_pending_ = false;
    Project& p = *live_;
    seq_extras_reset();   // VARISPEED and LIVE RND are performance overlays too (SQ9)
    const float bar = float(bar_ticks()) * tick_frames();
    Command c{};
    if (perf_->amount() > 0 || perf_->target_amount() > 0) {   // out over FX GLIDE's release
        c.type = Cmd::PerfFx;
        c.param = 1;
        c.a = int16_t(perf_->amount() > 0 ? perf_->fx() : perf_->target_fx());
        c.b = 0;
        perf_->command(c, p.bpm, bar);
    }
    if (perf_->kills()) {
        c = Command{};
        c.type = Cmd::KillEq;
        c.a = mach::kKillAll;
        c.b = 0;
        perf_->command(c, p.bpm, bar);
    }
    if (perf_->looper_state() != 0) {   // armed, recording or playing: faded out, then cleared
        c = Command{};
        c.type = Cmd::PerfLooper;
        c.a = 2;
        perf_->command(c, p.bpm, bar);
    }
    energy_ = 0;
    transpose_ = 0;
    hand_set_ = uint8_t(hand_set_ & ~(kSecEnergy | kSecTranspose));   // WM3: given back to the song
    ramp_on_ = uint8_t(ramp_on_ & ~kSecEnergy);
    bool macros = false;
    for (int m = 0; m < kMacros; m++)
        if (p.macro_pos[m] != 0.0f) {
            p.macro_pos[m] = 0.0f;
            macros = true;
        }
    if (macros) {   // saved with the project: worth an autosave (not an undo step)
        edited_ = true;
        ++edit_seq_;
    }
    if (repeat_div_ != 0 || repeat_pending_ != 0) {
        repeat_->hold(false);
        repeat_div_ = 0;
        repeat_pending_ = 0;
        repeat_pitch_ = false;
    }
    for (int t = 0; t < kMaxTracks; t++) roll_[t].on = false;   // the last hits keep their gates
    xy_reset();
    resolve_dirty();   // the macros are resolve inputs; off the command path at the launch line
    ++perf_reset_seq_;
    toast("Perform reset");
}

}  // namespace kern
