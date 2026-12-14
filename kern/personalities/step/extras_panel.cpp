// KERN STEP: the panel's controls for the sequencer extras (docs/concept/41-sequencer-extras.md §9,
// BACKLOG SQ5a): the MOD page, EUCLID and LIVE RND held on a pad, COPY RANGE's transpose and nudge,
// LOCK and the mute states on pads, the tempo page's ramp and VARISPEED. The engine does the work
// (engine/seqextras.cpp); this only turns knobs and presses into its commands.
#include <algorithm>

#include "../../core/mod.hpp"
#include "step_map.hpp"

namespace kern::step {

namespace {
struct ModKnob { int slot; ModField field; };
// Q1-Q4 MOD 1 (the FX bank's LFO: shape, free rate, retrig, the free rate in Hz), Q5-Q8 MOD 2
constexpr ModKnob kModKnobs[8] = {{0, ModField::Shape}, {0, ModField::Free}, {0, ModField::Retrig}, {0, ModField::Rate},
                                  {1, ModField::Shape}, {1, ModField::Rate}, {1, ModField::Depth}, {1, ModField::Dest}};
}  // namespace

bool StepMap::ext_held() const {
    for (const auto& p : pads_)
        if (p.active && (p.act == Act::EuclidPad || p.act == Act::LiveRndPad)) return true;
    return false;
}

// The MOD page (SHIFT + MIXER): Q1 SHAPE, Q2 FREE, Q3 RETRIG, Q4 RATE (MOD 1); Q5 SHAPE, Q6 RATE,
// Q7 DEPTH, Q8 DEST (MOD 2). SHIFT + Q5 is MOD 2's RETRIG, SHIFT + Q6 its FREE: they have no knob.
void StepMap::mod_turn(int k, int detents) {
    if (k < 0 || k > 7 || selected_ < 0) return;
    ModKnob mk = kModKnobs[k];
    if (shift_ && k == 4) mk.field = ModField::Retrig;
    else if (shift_ && k == 5) mk.field = ModField::Free;
    const bool free_rate = mk.field == ModField::Rate && (view_.sel_mod[mk.slot][1] & kModFree);
    if (mk.field == ModField::Rate && !free_rate && mk.slot == 0) return;   // MOD 1 on the bars: the FX bank's RATE knob sets it
    const bool wide = mk.field == ModField::Rate && free_rate;   // 0..127 Hz: two a detent; a bar rate or a switch: one a two detents
    const bool fine = mk.field == ModField::Depth;
    mod_acc_[k] += float(detents) * (wide ? 2.0f : fine ? 1.0f : 0.5f);
    int steps = int(mod_acc_[k]);
    if (!steps) return;
    mod_acc_[k] -= float(steps);
    if (mk.field == ModField::Rate && !free_rate) steps *= 16;   // MOD 2 on the bars: eight rates across the byte (engine.cpp mod_value)
    send(Cmd::ModSet, selected_, 0, mod_param(mk.slot, mk.field), steps, 1);
}

// EUCLID held: Q1 HITS, Q2 ROTATE, Q3 STEPS (0: the track's length). LIVE RND held: Q1 N (0 off).
// A COPY RANGE made (COPY held, a range chosen): Q1 TRANSPOSE, Q2 NUDGE for the next destination.
void StepMap::seq_turn(int k, int detents) {
    if (held_ext_ == 1) {
        if (k > 2) return;
        int* v = k == 0 ? &eu_hits_ : k == 1 ? &eu_rot_ : &eu_steps_;
        const int hi = k == 0 ? 64 : 63;
        *v = std::clamp(*v + detents, 0, hi);
        for (auto& p : pads_)
            if (p.active && p.act == Act::EuclidPad) p.used = true;
        return;
    }
    if (held_ext_ == 2) {
        if (k != 0 || selected_ < 0 || selected_ >= kMaxTracks) return;
        ext_acc_[0] += float(detents) * 0.5f;
        const int steps = int(ext_acc_[0]);
        if (!steps) return;
        ext_acc_[0] -= float(steps);
        const int n = std::clamp(int(view_.live_rnd[selected_]) + steps, 0, kLiveRndMax);
        send(Cmd::LiveRnd, selected_, 0, 0, n);
        view_.live_rnd[selected_] = uint8_t(n);
        return;
    }
    if (k == 0) {
        ext_acc_[0] += float(detents) * 0.5f;
        const int steps = int(ext_acc_[0]);
        if (!steps) return;
        ext_acc_[0] -= float(steps);
        copy_tr_ = std::clamp(copy_tr_ + steps, -24, 24);
    } else if (k == 1) {
        copy_nudge_ = std::clamp(copy_nudge_ + detents, -23, 23);
    }
}

// The tempo page (TAP TEMPO held): Q1 the tempo (step_map.cpp), Q2 RAMP TO, Q3 BARS, Q4 VARISPEED,
// Q5 METER (the beats of a bar, SQ13), Q6 the note that is a beat (4, 8, 16: 3/4, 7/8, 5/16).
// The jog push starts the ramp; SHIFT + touch Q4 puts VARISPEED back to 0, SHIFT + touch Q5 / Q6 METER to 4/4.
void StepMap::tempo_turn(int k, int detents, float d) {
    if (k == 1) {
        if (ramp_to_ < 30.f) ramp_to_ = view_.bpm;
        ramp_to_ = std::clamp(ramp_to_ + d * 128.f, 30.f, 300.f);
    } else if (k == 2) {
        tempo_acc_[2] += float(detents) * 0.5f;
        const int steps = int(tempo_acc_[2]);
        if (!steps) return;
        tempo_acc_[2] -= float(steps);
        ramp_bars_ = std::clamp(ramp_bars_ + steps, 1, 64);
    } else if (k == 3) {
        send(Cmd::VariSpeed, 0, 0, 0, 1, detents * (shift_ ? 1 : 5));   // 0.5 of a semitone a detent, 0.1 fine
    } else if (k == 4 || k == 5) {   // METER: a beat a detent pair, the note a detent pair (SQ13)
        tempo_acc_[k] += float(detents) * 0.5f;
        const int steps = int(tempo_acc_[k]);
        if (!steps) return;
        tempo_acc_[k] -= float(steps);
        send(Cmd::SetMeter, 0, 0, k == 4 ? 1 : 2, k == 4 ? steps : 0, k == 4 ? 0 : steps);
    }
}

void StepMap::ext_pad_press(const Binding& b, int n, PadCtx& p, uint64_t now) {
    switch (b.act) {
    case Act::LockPad: send(Cmd::Lock); flash(n, 2, now); break;
    case Act::LockClear: send(Cmd::Lock, 0, 0, 0, 1); flash(n, 1, now); break;
    case Act::LiveRndPad: {
        held_ext_ = 2;
        ++ext_pads_;
        ext_acc_[0] = 0.f;
        if (shift_) {   // every track: any armed -> all off, else all at 16
            bool any = false;
            for (int t = 0; t < kMaxTracks; ++t) any = any || view_.live_rnd[t];
            send(Cmd::LiveRnd, 255, 0, 0, any ? 0 : kLiveRndMax);
            for (int t = 0; t < kMaxTracks; ++t) view_.live_rnd[t] = uint8_t(any ? 0 : kLiveRndMax);
        } else if (selected_ >= 0 && selected_ < kMaxTracks) {
            const int to = view_.live_rnd[selected_] ? 0 : kLiveRndMax;
            send(Cmd::LiveRnd, selected_, 0, 0, to);
            view_.live_rnd[selected_] = uint8_t(to);
        }
        break;
    }
    case Act::EuclidPad:
        held_ext_ = 1;
        ++ext_pads_;
        p.note = shift_ ? 1 : 0;   // SHIFT at the press: the hits are added to the trigs there
        break;
    case Act::MuteStatePad: send(Cmd::MuteState, 0, 0, 0, n, 1); flash(n, 2, now); break;
    case Act::MuteStateStore: send(Cmd::MuteState, 0, 0, 0, n, 0); flash(n, 2, now); break;
    case Act::MuteStateClear: send(Cmd::MuteState, 0, 0, 0, n, 2); flash(n, 1, now); break;
    default: break;
    }
}

void StepMap::ext_pad_release(PadCtx& p, uint64_t) {
    if (p.act == Act::EuclidPad) {   // the release writes: one undo step, whatever was turned
        send(Cmd::Euclid, selected_, p.note ? 1 : 0, eu_rot_, eu_hits_, eu_steps_);
    }
    if (--ext_pads_ <= 0) ext_pads_ = 0;
    held_ext_ = 0;
    ext_acc_[0] = 0.f;
    for (const auto& o : pads_)
        if (o.active && &o != &p && (o.act == Act::EuclidPad || o.act == Act::LiveRndPad)) held_ext_ = o.act == Act::EuclidPad ? 1 : 2;
}

}  // namespace kern::step
