// MUTATE and GEN in the engine (docs/concept/20-mutate-gen.md; the algorithms are core/vary.hpp).
//
// A press writes a CANDIDATE into the playing pattern, so it is heard from the next step, and
// keeps the steps as they were (VaryStash::orig). The candidate plays until it is ended:
//
//   KEEP     (jog push; the screen)          one undo step from the old steps to the candidate
//   REVERT   (UNDO; DELETE + the pad)        the old steps back, no undo step
//
// A press again while a candidate plays draws again from the same steps (MUTATE MIX: another
// variation of the part as the first press found it; GEN: another part), so a player can roll until
// it fits and nothing drifts. MUTATE's other kinds (hold MUTATE + Q-Link 3: ROTATE, DENSER,
// VELOCITY ...) go on from what plays, so ROTATE twice is two steps; STRATA's mutations work so.
// A press of another kind (GEN after MUTATE, MIX after ROTATE) works on the candidate: generate,
// then vary what came out. A press on other tracks keeps the candidate first. A MUTATE that
// changes nothing (an empty track, only conditioned steps) says so and starts no candidate.
//
// "Moving on keeps": any edit of steps (a step, a lock, a clear, a copy, the length or shape), REC,
// a save and a pattern change keep the candidate first, so the undo ring always holds the steps in
// the order they were heard and a save never stores something UNDO cannot take back. A project
// load drops the stash (the old project keeps what it played; the ring is cleared anyway). MUTATE
// and GEN are refused while recording, so a take never lands in a candidate.
//
// EVOLVE (OFF, ORBIT or DRIFT every 1, 2, 4, 8 bars): while a candidate plays, a further light
// MUTATE (half the amount, the last MUTATE press's kind) on every n-th bar line. ORBIT draws from
// the candidate as the last press wrote it, so the part moves around it; DRIFT from what plays, so
// it wanders on until KEEP or REVERT (STRATA's two modes). REVERT still goes back to the steps
// before the first press. All the candidate's tracks turn on the bar line itself: 64 tracks of
// 64-step MUTATE take about 90 us on the host (test_vary prints it), a few times that on the
// Force; STRATA spreads its turns over the ticks before the line, which KERN does only if the
// Force's DSP-time log shows the turn (doc 20 MG5).
//
// Seeds: a counter of draws mixed with the engine frame and the track, so two presses never give
// the same draw and the first draw after a start is not always the same part.
#include <cstring>

#include "../core/energy.hpp"
#include "../core/vary.hpp"
#include "engine.hpp"
#include "track_rt.hpp"

namespace kern {

namespace {

inline uint32_t mix32(uint32_t h) {
    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    h ^= h >> 16;
    return h;
}

int clamp_i(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

const char* kind_name(int kind) { return kind == 2 ? "GEN" : "MUTATE"; }

}  // namespace

uint32_t Engine::vary_seed(int t) {
    return mix32(vary_seq_ * 0x9E3779B9u ^ uint32_t(frame_) ^ (uint32_t(t) * 0x85EBCA77u + 0x165667B1u));
}

VaryRole Engine::track_role(int t) const {
    const Project& p = *live_;
    Step tmpl{};
    step_make_trig(p, t, tmpl);
    return vary_role(energy_tier(MachineId(p.tracks[t].machine)), tmpl.note);
}

bool Engine::vary_settles(Cmd type) {
    switch (type) {
        case Cmd::SetTrackLength: case Cmd::ClearTrack: case Cmd::CopyTrack: case Cmd::ToggleStep:
        case Cmd::SetStep: case Cmd::ClearStep: case Cmd::CopyStep: case Cmd::SetStepNote: case Cmd::StepChord: case Cmd::RackStep: case Cmd::Quantize: case Cmd::Humanize:
        case Cmd::NudgeLock: case Cmd::ClearLock: case Cmd::ClearPattern: case Cmd::CopyPattern: case Cmd::ClipCopy: case Cmd::ClipClear:
        case Cmd::RecordArm: case Cmd::SetStepField: case Cmd::NudgeStepField: case Cmd::CopyStepTo: case Cmd::EditNote:
        case Cmd::MotionTouch: case Cmd::RecErase: case Cmd::ClearLocks: case Cmd::SetTrackSpeed:
        case Cmd::SetPlayMode: case Cmd::Euclid: case Cmd::CopyRange: case Cmd::Redo: case Cmd::Save: case Cmd::ProjectSave:
        case Cmd::ProjectSaveAs: case Cmd::ProjectDuplicate:
            return true;
        default:
            return false;
    }
}

void Engine::vary_end(bool keep) {
    if (vary_mask_ == 0) return;
    Project& p = *live_;
    const int kind = vary_kind_;
    if (keep) {
        bool grouped = false;
        for (int t = 0; t < kMaxTracks; t++) {
            if (!((vary_mask_ >> t) & 1u) || t >= p.track_count) continue;
            track_get(p, vary_pat_, t, tp_scratch_);
            if (std::memcmp(&tp_scratch_, &vary_->orig[t], sizeof tp_scratch_) == 0) continue;
            if (!grouped) undo_->begin_group(kind == 2 ? UndoLabel::Generate : UndoLabel::Mutate);
            grouped = true;
            undo_->push_track_pattern(vary_pat_, t, vary_->orig[t], tp_scratch_);
        }
        toast("%s kept: UNDO takes it back", kind_name(kind));
    } else {
        for (int t = 0; t < kMaxTracks; t++) {
            if (!((vary_mask_ >> t) & 1u) || t >= p.track_count) continue;
            if (!track_put(p, vary_pat_, t, vary_->orig[t])) pool_full_toast();
        }
        toast("%s reverted", kind_name(kind));
    }
    vary_mask_ = 0;
    vary_kind_ = 0;
    used_dirty_ = true;
}

void Engine::vary_command(const Command& c) {
    Project& p = *live_;
    if (c.type == Cmd::VarySet) {
        const int which = c.param;
        uint8_t* v = which == 0 ? &mutate_amount_ : which == 1 ? &evolve_ : which == 2 ? &gen_density_ : nullptr;
        if (!v) return;
        const int hi = which == 1 ? kEvolveChoices - 1 : 100;
        *v = uint8_t(clamp_i(c.b == 1 ? int(*v) + c.a : int(c.a), 0, hi));
        if (which == 0) toast("Mutate amount %d%%", int(mutate_amount_));
        else if (which == 1) toast("Evolve: %s", evolve_name(evolve_));
        else toast("Gen density %d%%", int(gen_density_));
        return;
    }
    if (c.type == Cmd::VaryEnd) {
        if (vary_mask_ == 0) return;
        vary_end(c.a != 0);
        edited_ = true;
        ++edit_seq_;
        return;
    }
    // Mutate, Generate
    const int kind = c.type == Cmd::Generate ? 2 : 1;
    if (recording_) {
        toast("%s: not while recording", kind_name(kind));
        return;
    }
    uint64_t mask = 0;
    if (c.a == 1) {   // ALL: every track heard now
        bool solo = false;
        for (int t = 0; t < p.track_count; t++) solo = solo || p.tracks[t].solo;
        for (int t = 0; t < p.track_count; t++) {
            const Track& tr = p.tracks[t];
            if (tr.mute || (solo && !tr.solo) || tr_[t].clip_stopped || all_stopped_) continue;
            if (clip_ref_[t] != 0) continue;   // CL2: a candidate lives on the playing pattern's row
            mask |= 1ull << t;
        }
    } else if (c.track < p.track_count) {
        if (clip_ref_[c.track] != 0) {   // CL2: MUTATE and GEN work on the playing pattern's row only (CL8)
            toast("%s T%d: plays another clip, launch the pattern first", kind_name(kind), c.track + 1);
            return;
        }
        mask = 1ull << c.track;
    }
    if (mask == 0) {
        toast("%s ALL: no track is playing", kind_name(kind));
        return;
    }
    // Another candidate (other tracks, another pattern) is kept before this one starts.
    if (vary_mask_ != 0 && (vary_mask_ != mask || vary_pat_ != p.pattern)) vary_end(true);
    const bool fresh = vary_mask_ == 0;
    const GenKey key = gen_key_unpack(c.b);
    const int mk = kind == 1 ? (c.b >> 16) & 15 : 0;
    const MutateKind mkind = mk < kMutateKinds ? MutateKind(mk) : MutateKind::mix;
    // Draw from `base` (MIX, GEN: a press again draws again) or from what plays (the other kinds).
    const bool other = !fresh && (kind != vary_kind_ || (kind == 1 && mk != vary_mkind_));
    const bool from_base = kind == 2 || mkind == MutateKind::mix;
    int n = 0, changed = 0, role_one = -1;
    for (int t = 0; t < p.track_count; t++) {
        if (!((mask >> t) & 1u)) continue;
        TrackPattern& in = vary_->home[t];   // what this press works on (home is written below)
        track_get(p, p.pattern, t, in);
        if (fresh) {
            vary_->orig[t] = in;
            vary_->base[t] = in;
        } else if (other) {
            vary_->base[t] = in;   // vary what the other kind made
        }
        if (from_base) in = vary_->base[t];
        Step tmpl{};
        step_make_trig(p, t, tmpl);
        const VaryRole role = vary_role(energy_tier(MachineId(p.tracks[t].machine)), tmpl.note);
        role_one = int(role);
        if (kind == 1) mutate_kind(in, tp_scratch_, role, mkind, key, vary_seed(t), mutate_amount_);
        else generate_track(in, tmpl, role, key, vary_seed(t), gen_density_, tp_scratch_);
        changed += std::memcmp(&tp_scratch_, &in, sizeof in) != 0 ? 1 : 0;
        if (!track_put(p, p.pattern, t, tp_scratch_)) {
            pool_full_toast();
            track_put(p, p.pattern, t, in);
            tp_scratch_ = in;
        }
        vary_->home[t] = tp_scratch_;
        n++;
    }
    if (fresh && changed == 0) {   // nothing to vary: no candidate (STRATA: "NOTHING TO MUTATE")
        if (n > 1) toast("%s ALL: nothing to change", kind_name(kind));
        else toast("%s T%d: nothing to change", kind_name(kind), c.track + 1);
        return;
    }
    vary_mask_ = mask;
    vary_kind_ = uint8_t(kind);
    vary_mkind_ = uint8_t(mkind);   // GEN: MIX (EVOLVE on a GEN candidate mixes)
    vary_key_ = key;
    vary_pat_ = p.pattern;
    vary_seq_++;
    evolve_at_ = song_step_ + 1;   // EVOLVE's first draw: the next bar line it counts
    used_dirty_ = true;
    edited_ = true;
    ++edit_seq_;
    if (n > 1) toast("%s ALL: %d tracks. Push keeps, UNDO reverts", kind_name(kind), n);
    else if (kind == 1 && (mkind == MutateKind::rotate_l || mkind == MutateKind::rotate_r))
        toast("MUTATE T%d %s: push keeps, UNDO reverts", c.track + 1, mutate_kind_name(mk));
    else if (kind == 1)
        toast("MUTATE T%d %s %d%%: push keeps, UNDO reverts", c.track + 1, mutate_kind_name(mk), int(mutate_amount_));
    else toast("GEN T%d %s: push keeps, UNDO reverts", c.track + 1, vary_role_name(VaryRole(role_one)));
}

// EVOLVE: on every n-th bar line (counted from the start of play, like the launch lines) while a
// candidate plays in the playing pattern, the candidate takes a further light MUTATE: from the
// press's candidate (ORBIT) or from what plays (DRIFT).
void Engine::vary_evolve() {
    if (vary_mask_ == 0 || evolve_ == 0 || song_step_ < evolve_at_) return;
    const uint64_t every = uint64_t(bar16()) * kEvolveBars[evolve_];   // SQ13: bars of the meter
    if (song_step_ % every != 0) return;
    Project& p = *live_;
    if (p.pattern != vary_pat_) return;
    const int amount = mutate_amount_ / 2 > 5 ? mutate_amount_ / 2 : 5;
    const bool drift = evolve_drift(evolve_);
    TrackPattern cur;
    for (int t = 0; t < p.track_count; t++) {
        if (!((vary_mask_ >> t) & 1u)) continue;
        track_get(p, p.pattern, t, cur);
        const TrackPattern& in = drift ? cur : vary_->home[t];
        mutate_kind(in, tp_scratch_, track_role(t), MutateKind(vary_mkind_), vary_key_, vary_seed(t), amount);
        if (!track_put(p, p.pattern, t, tp_scratch_)) {
            pool_full_toast();
            track_put(p, p.pattern, t, cur);
        }
    }
    vary_seq_++;
    used_dirty_ = true;
    edited_ = true;
    ++edit_seq_;
}

}  // namespace kern
