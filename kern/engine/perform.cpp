// KERN: performance depth on the audio thread: trig conditions, retrigs and micro-timing (the
// trig scheduler), the ARP, the chain. No allocation: the scheduler's ring is allocated in init().
#include <cmath>
#include <cstring>

#include "../core/machines.hpp"
#include "../core/song.hpp"
#include "engine.hpp"
#include "track_rt.hpp"

namespace kern {

namespace {
constexpr int kStepFields = int(StepField::Count);
constexpr int kArpFields = int(ArpField::Count);

ChainState chain_state(const Project& p) {
    ChainState c;
    chain_state_get(p, c);   // SQ7: with the slots' sections
    return c;
}

bool audible(const Project& p, int t) {
    bool solo = false;
    for (int i = 0; i < p.track_count; i++) solo = solo || p.tracks[i].solo;
    return solo ? p.tracks[t].solo != 0 : !p.tracks[t].mute;
}
}  // namespace

// --- the trig scheduler -------------------------------------------------------------------------

void Engine::clear_pending() {
    npend_ = 0;
    for (int t = 0; t < kMaxTracks; t++) tr_[t].early_pat = -1;
}

void Engine::push_pend(const Pend& e) {
    if (npend_ < kMaxPend) {
        pend_[npend_++] = e;
        return;
    }
    // Full (review AU-7: whole steps were dropped, locks and all): a step's own trig takes the place
    // of the latest retrig, arp or repeat hit; a hit with no room is dropped. Counted either way.
    if (e.kind == 0) {
        int victim = -1;
        for (int i = 0; i < npend_; i++)
            if (pend_[i].kind != 0 && (victim < 0 || pend_[i].at > pend_[victim].at)) victim = i;
        if (victim >= 0) {
            pend_[victim] = e;
            ++hits_dropped_;
        } else {
            ++steps_dropped_;
        }
        return;
    }
    ++hits_dropped_;
}

// Decides whether step `s` of track t plays (mute, clip stop, condition, probability) and
// schedules it at engine frame `at_abs`, with its retrigs.
void Engine::eval_trig(int t, const Step& s, uint32_t loop, double at_abs, int step, int pat) {
    const Project& p = *live_;
    TrackRt& r = tr_[t];
    if (r.clip_stopped || all_stopped_ || (!audible(p, t) && !cued(t))) return;   // a cued track plays on the cue (AU9)
    const Track& tr = p.tracks[t];
    const bool pass = trig_cond_passes(s.cond, loop, fill_ || stage_.touch_fill, r.pre);
    if (trig_cond_sets_pre(s.cond)) r.pre = pass;
    if (!pass) return;
    const uint8_t prob = energy_prob(s.prob);   // ENERGY up lifts it (moves.cpp)
    if (!fill_ && !stage_.touch_fill && prob < 100) {
        const bool roll = int(rand() % 100u) < prob;
        r.pre = roll;
        if (!roll) return;
    }
    if (energy_drops(t, s, step, pat)) return;   // ENERGY down: after the roll, as a failed one
    // Transpose may itself be locked on the step.
    const int tl = s.find_lock(kPTranspose);
    const float tv = tl >= 0 ? lock_value(s.locks[tl]) : scene_morph(p, t, kPTranspose, xfade_);
    const int transpose = param_index(param_def(MachineId(tr.machine), kPTranspose), tv) - 24;
    // SQ16: the step's notes, each with the TRANSPOSE parameter and the live one (moves.cpp). A machine that
    // does not play chords takes the lowest note only.
    int notes[1 + kStepChordMax];
    int nnotes = step_notes(s, notes);
    if (nnotes > 1 && !machine_has(MachineId(tr.machine), kMachPoly)) nnotes = 1;
    for (int i = 0; i < nnotes; i++) notes[i] = moved_note(t, notes[i] + transpose);
    const uint8_t chord_flag = nnotes > 1 ? kEvChord : 0;

    const float len = length_steps(s.length);
    uint32_t gate = len < 0.0f ? 0u : uint32_t(len * step_frames());
    // SQ4: a step's length counts the track's own steps (1/4X: a 1-step note lasts a beat).
    const int sp = track_slot(p, pat >= 0 ? pat : edit_pat(t), t).speed;
    if (sp != kSpeedX1 && sp < kSpeeds && len >= 0.0f)
        gate = uint32_t(len * step_frames() * float(speed_ticks(sp)) / 24.0f);
    const int hits = s.retrig >= 2 ? s.retrig : 1;
    const double spacing = double(kRetrigTicks[step_retrig_rate(s)]) * double(tick_frames());
    if (hits > 1) {
        // Each hit is cut before the next: a retrig is a roll, not a pile of overlapping notes.
        const uint32_t cap = uint32_t(spacing * 0.85);
        if (gate == 0 || gate > cap) gate = cap > 0 ? cap : 1;
    }
    const int ramp = step_retrig_ramp(s);
    const double first = at_abs < double(frame_) ? double(frame_) : at_abs;
    for (int h = 0; h < hits; h++) {
        Pend e{};
        e.at = uint64_t(first + double(h) * spacing);   // truncated, as the grid's frame always was
        e.gate = gate;
        e.track = uint8_t(t);
        e.note = uint8_t(notes[0]);
        int v = s.velocity;
        // The ramp (STRATA RatchetRamp): UP climbs to the step's velocity, DOWN falls from it.
        if (ramp == 1) v = v * (h + 1) / hits;
        else if (ramp == 2) v = v * (hits - h) / hits;
        e.velocity = uint8_t(v < 1 ? 1 : (v > 127 ? 127 : v));
        e.flags = uint8_t(s.flags | chord_flag);
        e.kind = h == 0 ? 0 : 1;
        if (h == 0) {
            e.nlocks = s.nlocks;
            for (int i = 0; i < s.nlocks; i++) e.locks[i] = s.locks[i];
            lock_jitter(e.locks, e.nlocks, s.lock_rnd());   // SQ5: a lock drawn each play
        }
        push_pend(e);
        for (int i = 1; i < nnotes; i++) {   // the rest of the chord, with the same locks (idempotent when drained)
            Pend c = e;
            c.note = uint8_t(notes[i]);
            push_pend(c);
        }
    }
}

// SQ5 LOCK RND: each lock of a step is moved within +-rnd/15 of the knob's range (at 15 the whole
// range, around the lock's value, clamped). Drawn when the step is scheduled, so a retrig's hits
// and the trig share the one draw. rnd 0 draws nothing (the old playback to the bit).
void Engine::lock_jitter(Lock* locks, int n, int rnd) {
    if (rnd <= 0) return;
    const float span = float(rnd) * (127.5f / float(kStepRndMax));
    for (int i = 0; i < n; i++) {
        const float r = float(rand() & 0xFFFF) * (2.0f / 65535.0f) - 1.0f;
        const float v = float(locks[i].value) + r * span;
        locks[i].value = uint8_t(v < 0.0f ? 0.0f : (v > 255.0f ? 255.0f : v + 0.5f));
    }
}

// SQ5 LOCK GLIDE: a glide step's locks start from what the track heard and reach the lock by the
// end of the step (resolve_track moves the values).
void Engine::lock_glide_start(int t, const Pend& e) {
    TrackRt& r = tr_[t];
    const Project& p = *live_;
    const int sp = track_slot(p, edit_pat(t), t).speed;
    const double len = double(step_frames()) * double(speed_ticks(sp < kSpeeds ? sp : kSpeedX1)) / 24.0;
    r.glide_mask = 0;
    r.glide_t0 = frame_;
    r.glide_len = len < 1.0 ? 1.0 : len;
    for (int l = 0; l < e.nlocks; l++) {
        const int i = e.locks[l].param;
        r.glide_from[i] = ((r.lock_mask >> i) & 1u) ? r.lock_val[i] : scene_morph(p, t, i, xfade_);
        r.glide_mask |= 1ull << i;
    }
}

// Moves every scheduled trig that falls in this block to the block's events. A step trig sets the
// track's locks (held until the track's next trig, as before the scheduler).
void Engine::drain_pending(int frames) {
    const uint64_t end = frame_ + uint64_t(frames);
    const Project& p = *live_;
    int k = 0;
    for (int i = 0; i < npend_; i++) {
        const Pend& e = pend_[i];
        if (e.at >= end) {
            pend_[k++] = e;
            continue;
        }
        const int t = e.track;
        if (t >= p.track_count) continue;
        if (e.kind == 4) {   // a lock step (LV34): its locks join the held ones; no note
            TrackRt& lr = tr_[t];
            lr.rc.valid = false;
            if (e.flags & kStepGlide) lock_glide_start(t, e);   // before the locks replace what was heard
            for (int l = 0; l < e.nlocks; l++) {
                lr.lock_mask |= 1ull << e.locks[l].param;
                lr.lock_val[e.locks[l].param] = lock_value(e.locks[l]);
            }
            continue;
        }
        // AU-7: a full table leaves the rest to the next block; the last kMaxTracks rows are kept for
        // step trigs, so a pile of retrig hits cannot push a step (and its locks) late.
        if (nevents_ >= (e.kind == 0 ? kMaxEvents : kMaxEvents - kMaxTracks)) {
            pend_[k++] = e;
            ++events_late_;
            continue;
        }
        TrackRt& r = tr_[t];
        // Retrig hits and arp notes follow a mute made after they were scheduled.
        if (e.kind != 0 && ((!audible(p, t) && !cued(t)) || r.clip_stopped || all_stopped_)) continue;
        if (e.kind == 0) {
            r.mod_trig_frame = e.at;   // SQ6 RETRIG: a MOD slot's cycle starts at the trig
            r.mod_trig_ticks = song_ticks_ + (double(e.at) - double(frame_)) / double(tick_frames());
            r.rc.valid = false;   // new lock values: the track resolves again
            if (e.flags & kStepGlide) lock_glide_start(t, e);
            else r.glide_mask = 0;
            r.lock_mask = 0;
            for (int l = 0; l < e.nlocks; l++) {
                r.lock_mask |= 1ull << e.locks[l].param;
                r.lock_val[e.locks[l].param] = lock_value(e.locks[l]);
            }
        }
        const uint16_t f = uint16_t(e.at > frame_ ? e.at - frame_ : 0);
        events_[nevents_++] = Event{e.track, e.note, e.velocity, uint8_t(e.flags & (kStepTrig | kStepSlide | kStepAccent | kEvChord)), f, 0, 0, e.gate};
    }
    npend_ = k;
}

// --- the chain --------------------------------------------------------------------------------

int Engine::boundary_target(int* slot, int64_t at) const {
    const Project& p = *live_;
    if (queued_ != 255) {
        // A queue waits for its launch-quantize line; until then the pattern loops (the chain too).
        // `at`: the song step that starts the next cycle (-1: from where the cycle is now).
        if (at < 0) at = int64_t(song_step_) + (master_length() > next_step_ ? master_length() - next_step_ : 0);
        if (slot) *slot = chain_jump_;
        // A chain jump (ChainJump) keeps to the pattern's end.
        return chain_jump_ >= 0 || launch_due(uint64_t(at)) ? queued_ : -1;
    }
    if (p.chain_on && p.chain_len > 0) {
        if (song_hold_ && chain_pos_ >= 0 && chain_pos_ < p.chain_len) {   // WM4 HOLD: the slot again
            if (slot) *slot = chain_pos_;
            return p.chain[chain_pos_];
        }
        if (chain_pos_ >= 0 && chain_pos_ < p.chain_len && chain_rep_left_ > 0) {   // SQ7: the slot again
            if (slot) *slot = chain_pos_;
            return p.chain[chain_pos_];
        }
        if (p.chain_end == kChainEndLast && chain_pos_ >= 0 && chain_pos_ + 1 >= p.chain_len) {
            if (slot) *slot = chain_pos_;   // END LAST: the last slot's pattern goes on
            return p.chain[chain_pos_];
        }
        // LOOP, and STOP too: the song wraps to slot 1, which boundary_switch() then stops on.
        const int next = chain_pos_ < 0 ? 0 : (chain_pos_ + 1) % p.chain_len;
        if (slot) *slot = next;
        return p.chain[next];
    }
    if (slot) *slot = -1;
    return -1;
}

void Engine::boundary_switch() {
    int slot = -1;
    const int target = boundary_target(&slot, int64_t(song_step_));
    if (target < 0) return;
    // The early trigs of the new cycle's first step were decided for this target: keep them.
    int ep[kMaxTracks];
    for (int t = 0; t < kMaxTracks; t++) ep[t] = tr_[t].early_pat;
    const bool jump = chain_jump_ >= 0;   // a ChainJump starts its slot afresh, repeats and all
    const Project& p = *live_;
    // END STOP: the song ran past its last slot (not a jump, a repeat or HOLD): it is back on slot 1,
    // and sequence() stops the transport there.
    if (slot == 0 && !jump && !song_hold_ && chain_rep_left_ == 0 && p.chain_end == kChainEndStop &&
        p.chain_on && chain_pos_ == p.chain_len - 1)
        chain_stop_ = true;
    switch_pattern(target);
    for (int t = 0; t < kMaxTracks; t++) tr_[t].early_pat = ep[t];
    cycle_step_ = 0;
    cycle_start_ = 0;
    if (slot < 0) {   // a queued pattern from outside the chain: the slot's repeats are over
        chain_rep_left_ = 0;
        return;
    }
    if (slot == chain_pos_ && song_hold_ && !jump) return;   // WM4 HOLD: not counted, nothing set again
    if (slot == chain_pos_ && !jump && chain_rep_left_ == 0 && p.chain_end == kChainEndLast &&
        slot + 1 >= p.chain_len)
        return;   // END LAST: the last slot stays, its section not set again
    if (slot == chain_pos_ && chain_rep_left_ > 0 && !jump) {   // SQ7: one more play of the slot
        chain_rep_left_--;
        return;
    }
    chain_land(slot);   // SQ7: its repeats and the state it sets
}

void Engine::chain_edit(int op, int a, int b, int param) {
    Project& p = *live_;
    const ChainState before = chain_state(p);
    const SongAuto auto_before = p.song_auto;   // SQ14: the lines follow the slots
    bool changed = false;
    switch (Cmd(op)) {
        case Cmd::ChainAppend:
            changed = chain_append(p, a);
            if (!changed && p.chain_len >= kChainLen) toast("Chain full: %d slots", kChainLen);
            break;
        case Cmd::ChainDelete:
            changed = chain_delete(p, a);
            if (changed) auto_slot_removed(p.song_auto, a);
            if (changed && chain_pos_ > a) chain_pos_--;
            else if (changed && chain_pos_ == a) chain_pos_ = a - 1;   // the next pattern end plays slot a
            break;
        case Cmd::ChainClear:
            changed = p.chain_len > 0;
            p.chain_len = 0;
            std::memset(p.chain, 0, sizeof p.chain);
            chain_sections_clear(p);
            auto_drop_from(p.song_auto, 0);
            chain_pos_ = -1;
            chain_rep_left_ = 0;
            break;
        case Cmd::ChainSet:
            if (param == 1) {   // insert before slot a (at or past the end: append)
                const int at = a < p.chain_len ? a : p.chain_len;
                changed = a >= 0 && chain_insert(p, at, b);
                if (!changed && a >= 0 && p.chain_len >= kChainLen) toast("Chain full: %d slots", kChainLen);
                if (changed && at < p.chain_len - 1) {   // a slot went in before the others: they moved up
                    auto_slot_inserted(p.song_auto, at);
                    if (chain_pos_ >= at) chain_pos_++;
                    if (chain_jump_ >= at) chain_jump_++;
                }
            } else if (a >= 0 && b >= 0 && b < kPatternSlots) {
                if (a >= p.chain_len) {   // the slot after the last (or past it): the chain grows
                    changed = chain_append(p, b);
                    if (!changed) toast("Chain full: %d slots", kChainLen);
                } else if (p.chain[a] != b) {
                    p.chain[a] = uint8_t(b);   // the slot keeps its section
                    changed = true;
                }
            }
            break;
        default: break;
    }
    if (chain_jump_ >= p.chain_len) chain_jump_ = -1;
    if (chain_pos_ >= p.chain_len) chain_pos_ = p.chain_len - 1;
    if (changed) {
        undo_->begin_group(UndoLabel::Chain);
        undo_->push_chain(before, chain_state(p));
        auto_chain_changed(auto_before);
    }
}

// --- step fields ---------------------------------------------------------------------------------

void Engine::step_field(const Command& c) {
    Project& p = *live_;
    if (c.track >= p.track_count || c.step >= kTrackSteps || c.param < 0 || c.param >= kStepFields) return;
    const StepField f = StepField(c.param);
    const Step before = step_get(p, edit_pat(c.track), c.track, c.step);
    const bool lock_field = f == StepField::LockRnd || f == StepField::LockGlide;
    if (!before.trig() && !(lock_field && before.nlocks > 0)) return;   // a lock step takes the lock fields
    Step st = before;
    const int v = c.type == Cmd::SetStepField ? c.a : step_field_value(st, f) + c.a;
    step_field_assign(st, f, v);
    if (std::memcmp(&before, &st, sizeof st) == 0) return;
    step_at(p, edit_pat(c.track), c.track, c.step) = st;   // a trig: its page is there
    // A knob turn is one undo step (merged across the held steps), a set is its own.
    if (c.type == Cmd::SetStepField) {
        undo_->begin_group(UndoLabel::StepField);
        undo_->push_step(edit_pat(c.track), c.track, c.step, before, st, frame_);
    } else {
        undo_->push_step_turn(UndoRing::turn_key(UndoRing::kTurnField, c.track, c.param), edit_pat(c.track), c.track, c.step,
                              before, st, frame_);
    }
    used_dirty_ = true;
}

// --- the ARP -----------------------------------------------------------------------------------

namespace {
void list_add(uint8_t* l, uint8_t& n, uint8_t note) {
    for (int i = 0; i < n; i++)
        if (l[i] == note) return;
    if (n < kArpMaxInput) l[n++] = note;
}
void list_remove(uint8_t* l, uint8_t& n, uint8_t note) {
    for (int i = 0; i < n; i++)
        if (l[i] == note) {
            for (int k = i; k + 1 < n; k++) l[k] = l[k + 1];
            n--;
            return;
        }
}
}  // namespace

// Keys of an arp track build its chord instead of playing. Releases are tracked even with the arp
// off, so turning it on while keys are down picks them up.
void Engine::arp_key(int t, uint8_t note, uint8_t vel, bool on) {
    TrackRt& r = tr_[t];
    const Track& tr = live_->tracks[t];
    if (on) {
        if (!tr.arp_on) {
            list_add(r.down, r.ndown, note);
            r.arp_vel = vel;
            return;
        }
        const bool idle = r.arp_next < 0.0;
        if (tr.arp_latch && r.fresh) r.nlatched = 0;   // a new chord replaces the latched one
        r.fresh = false;
        list_add(r.down, r.ndown, note);
        if (tr.arp_latch) list_add(r.latched, r.nlatched, note);
        r.arp_vel = vel;
        if (idle) {
            r.arp_hit = 0;
            r.arp_next = arp_clock_;   // the first note at once, the rest on the rate's grid
        }
        return;
    }
    list_remove(r.down, r.ndown, note);
    if (r.ndown == 0) r.fresh = true;
    if (tr.arp_on && !tr.arp_latch && r.ndown == 0) arp_stop(t);
}

void Engine::arp_stop(int t) {
    TrackRt& r = tr_[t];
    r.arp_next = -1.0;
    if (r.arp_last != 255) r.m->release(r.arp_last);
    r.arp_last = 255;
    int k = 0;
    for (int i = 0; i < npend_; i++)   // drop its scheduled notes
        if (!(pend_[i].kind == 2 && pend_[i].track == t)) pend_[k++] = pend_[i];
    npend_ = k;
}

void Engine::arp_latch(int t, bool on) {
    TrackRt& r = tr_[t];
    Track& tr = live_->tracks[t];
    if ((tr.arp_latch != 0) == on) return;
    tr.arp_latch = on ? 1 : 0;
    if (on) {   // latch what is held now
        r.nlatched = r.ndown;
        std::memcpy(r.latched, r.down, r.ndown);
        r.fresh = r.ndown == 0;
    } else {
        r.nlatched = 0;
        if (r.ndown == 0) arp_stop(t);
    }
}

void Engine::arp_resync(double clock) {
    arp_clock_ = clock;
    const Project& p = *live_;
    for (int t = 0; t < kMaxTracks; t++) {
        TrackRt& r = tr_[t];
        if (r.arp_next < 0.0) continue;
        const double rate = double(kArpTicks[p.tracks[t].arp_rate < kArpRates ? p.tracks[t].arp_rate : 3]);
        r.arp_next = std::ceil(clock / rate - 1e-9) * rate;
    }
}

void Engine::arp_panic() {
    for (int t = 0; t < kMaxTracks; t++) {
        tr_[t].nlatched = 0;
        if (tr_[t].arp_next >= 0.0) arp_stop(t);
    }
}

// The arp clock runs with the tempo whether or not the transport plays (an arp is an instrument),
// and follows the song's ticks while it plays, so the hits sit on the bar's grid.
void Engine::arp_run(int frames) {
    const Project& p = *live_;
    const double tpf = 1.0 / double(tick_frames());
    const double c0 = arp_clock_, c1 = arp_clock_ + double(frames) * tpf;
    for (int t = 0; t < p.track_count; t++) {
        TrackRt& r = tr_[t];
        const Track& tr = p.tracks[t];
        if (!tr.arp_on || r.arp_next < 0.0) continue;
        const uint8_t* list = tr.arp_latch ? r.latched : r.down;
        const int n = tr.arp_latch ? r.nlatched : r.ndown;
        if (n == 0) {
            r.arp_next = -1.0;
            continue;
        }
        uint8_t cycle[kArpMaxCycle];
        const int len = arp_cycle(list, n, tr.arp_mode, tr.arp_octaves, cycle);
        if (len == 0) continue;
        const double rate = double(kArpTicks[tr.arp_rate < kArpRates ? tr.arp_rate : 3]);
        const uint32_t gate = uint32_t(rate / tpf * double(tr.arp_gate) * 0.01);
        for (int guard = 0; guard < 8 && r.arp_next < c1; guard++) {
            Pend e{};
            const double at = r.arp_next < c0 ? 0.0 : (r.arp_next - c0) / tpf;
            e.at = frame_ + uint64_t(at);
            e.gate = gate > 0 ? gate : 1;
            e.track = uint8_t(t);
            const uint8_t played = tr.arp_mode == 3 ? cycle[rand() % uint32_t(len)] : cycle[r.arp_hit % uint32_t(len)];
            e.note = uint8_t(moved_note(t, played));   // the live TRANSPOSE (moves.cpp); the take keeps the key
            e.velocity = r.arp_vel;
            e.kind = 2;
            push_pend(e);
            // Recording: the arp's notes are written, not the keys (sequence() has run: tick_ is
            // the block's end).
            if (recording_ && playing_) rec_arp_note(t, played, e.velocity, tick_ - (double(frames) - at) * tpf, e.gate);
            else if (playing_)   // CAPTURE (WM11): the arp's notes, as REC would write them
                retro_note(t, played, e.velocity, tick_ - (double(frames) - at) * tpf, double(e.gate) / double(step_frames()), false);
            r.arp_last = played;
            r.arp_hit++;
            if (r.arp_hit == 1) {   // the key's own hit may be off the grid: snap the next onto it
                const double g = std::ceil((r.arp_next + 0.5 * rate) / rate - 1e-9) * rate;
                r.arp_next = g;
            } else {
                r.arp_next += rate;
            }
        }
    }
    arp_clock_ = c1;
}

// --- commands ----------------------------------------------------------------------------------

void Engine::perf_command(const Command& c) {
    Project& p = *live_;
    const int t = c.track < p.track_count ? c.track : -1;
    switch (c.type) {
        case Cmd::SetStepField:
        case Cmd::NudgeStepField: step_field(c); break;
        case Cmd::EditNote: note_edit(c); break;
        case Cmd::CopyStepTo:
            if (t >= 0 && c.step < kTrackSteps && c.a >= 0 && c.a < p.track_count && c.b >= 0 && c.b < kTrackSteps &&
                (c.a != t || c.b != c.step)) {
                const Step before = step_get(p, edit_pat(c.a), c.a, int(c.b));
                const Step src = step_get(p, edit_pat(t), t, c.step);
                if (std::memcmp(&before, &src, sizeof src) == 0) break;
                if (!step_write(c.a, int(c.b), src)) break;
                undo_->begin_group(UndoLabel::CopyStep);
                undo_->push_step(edit_pat(c.a), c.a, int(c.b), before, src, frame_);
                used_dirty_ = true;
            }
            break;
        case Cmd::ArpToggle:
            if (t >= 0) {
                Track& tr = p.tracks[t];
                const bool on = c.a == 2 ? !tr.arp_on : c.a != 0;
                if (on == (tr.arp_on != 0)) break;
                tr.arp_on = on ? 1 : 0;
                TrackRt& r = tr_[t];
                if (!on) {
                    arp_stop(t);
                    r.nlatched = 0;
                    r.m->release_all();
                } else if ((tr.arp_latch ? r.nlatched : r.ndown) > 0) {
                    r.arp_hit = 0;
                    r.arp_next = arp_clock_;
                }
                toast("Arp %s", on ? "on" : "off");
            }
            break;
        case Cmd::SetArpField:
        case Cmd::NudgeArpField:
            if (t >= 0 && c.param >= 0 && c.param < kArpFields) {
                Track& tr = p.tracks[t];
                const ArpField f = ArpField(c.param);
                const int v = c.type == Cmd::SetArpField ? c.a : arp_field_value(tr, f) + c.a;
                if (f == ArpField::Latch) arp_latch(t, v > 0);
                else arp_field_assign(tr, f, v);
            }
            break;
        case Cmd::ChainAppend:
        case Cmd::ChainDelete:
        case Cmd::ChainClear:
        case Cmd::ChainSet: chain_edit(int(c.type), c.a, int(c.b), c.param); break;
        case Cmd::ChainJump:
            if (c.a >= 0 && c.a < p.chain_len) {
                if (!playing_ || c.b == 1) {
                    switch_pattern(p.chain[c.a]);
                    if (!playing_) cycle_step_ = cycle_start_ = 0;
                    chain_land(c.a);   // SQ7
                } else {
                    queued_ = p.chain[c.a];
                    chain_jump_ = c.a;
                    chain_jump_line_ = false;   // NAVIGATE's jump keeps to the pattern's end
                }
            }
            break;
        case Cmd::KitSet: kit_command(c); break;   // SQ10 (song.cpp)
        case Cmd::SectionSet: case Cmd::SectionCapture: case Cmd::SectionClear: section_command(c); break;   // SQ7
        case Cmd::ChainEnable: {
            if (c.param == 1) {   // the chain's END: a = 0 LOOP, 1 LAST, 2 STOP, 3 the next of them
                const int e = c.a == 3 ? (p.chain_end + 1) % kChainEnds : c.a;
                if (e >= 0 && e < kChainEnds) p.chain_end = uint8_t(e);
                static constexpr const char* kEnd[kChainEnds] = {"LOOP", "LAST (the last pattern goes on)",
                                                                 "STOP (after the last slot)"};
                toast("Chain end: %s", kEnd[p.chain_end]);
                break;
            }
            const bool on = c.a == 2 ? !p.chain_on : c.a != 0;
            if (on && arr_state_ == 2) arr_end();   // the chain back on ends an ARR REC take (WM5)
            p.chain_on = on ? 1 : 0;
            chain_rep_left_ = 0;
            song_hold_ = false;
            if (on) {   // carry on from where the song is, if the playing pattern is in it
                chain_pos_ = -1;
                for (int i = 0; i < p.chain_len; i++)
                    if (p.chain[i] == p.pattern) { chain_pos_ = i; break; }
            }
            toast("Chain %s", on ? "on" : "off");
            break;
        }
        default: break;
    }
}

// --- the view ---------------------------------------------------------------------------------

void Engine::build_view_perf(EngineView& v, int sel) {
    const Project& p = *live_;
    v.detail_flags |= kDetailTrig;
    for (int s = 0; s < kTrackSteps; s++) {
        const Step& st = step_get(p, edit_pat(sel), sel, s);
        v.step_cond64[s] = st.cond;
        v.step_micro64[s] = st.micro;
        v.step_retrig64[s] = st.retrig;
        v.step_retrig_rate64[s] = uint8_t(step_retrig_rate(st));
        v.step_retrig_ramp64[s] = uint8_t(step_retrig_ramp(st));
        v.step_length64[s] = st.length;
        v.step_flags64[s] = st.flags;
    }
    std::memcpy(v.step_cond, v.step_cond64, kMaxSteps);   // the window older readers have
    std::memcpy(v.step_micro, v.step_micro64, kMaxSteps);
    std::memcpy(v.step_retrig, v.step_retrig64, kMaxSteps);
    std::memcpy(v.step_retrig_rate, v.step_retrig_rate64, kMaxSteps);
    std::memcpy(v.step_retrig_ramp, v.step_retrig_ramp64, kMaxSteps);
    std::memcpy(v.step_length, v.step_length64, kMaxSteps);
    std::memcpy(v.step_flags, v.step_flags64, kMaxSteps);
    v.arp_mask = 0;
    const uint32_t cs = cycle_step_ > 0 ? cycle_step_ - 1 : 0;   // the step sounding
    for (int t = 0; t < kMaxTracks; t++) {
        const TrackSlot& ts = p.patterns[edit_pat(t)].tracks[t];
        uint64_t cm = 0, rm = 0, mm = 0;
        for (int k = 0; k < kTrackPages; k++) {
            if (ts.page[k] == 0) continue;
            const StepPage& pg = p.pool.page[ts.page[k] - 1];
            for (int i = 0; i < kPageSteps; i++) {
                const Step& st = pg.steps[i];
                if (!st.trig()) continue;
                const uint64_t bit = 1ull << (k * kPageSteps + i);
                if (st.cond) cm |= bit;
                if (st.retrig >= 2) rm |= bit;
                if (st.micro) mm |= bit;
            }
        }
        v.cond_mask64[t] = cm;
        v.retrig_mask64[t] = rm;
        v.micro_mask64[t] = mm;
        v.cond_mask[t] = uint32_t(cm);
        v.retrig_mask[t] = uint32_t(rm);
        v.micro_mask[t] = uint32_t(mm);
        // Passes of the track since its pattern started, counted in its own steps (SQ4).
        const int sp = ts.speed < kSpeeds ? ts.speed : kSpeedX1;
        const int len = ts.length < 1 ? 1 : ts.length;
        const uint32_t loop = cs >= cycle_start_ ? track_play_loop(len, ts.mode, track_g_at(sp, cs), track_g_at(sp, cycle_start_)) : 0;
        v.loop_count[t] = uint16_t(loop > 65535 ? 65535 : loop);
        if (t < p.track_count && p.tracks[t].arp_on) v.arp_mask |= 1ull << t;
    }
    const Track& tr = p.tracks[sel];
    const TrackRt& r = tr_[sel];
    v.arp_on = tr.arp_on;
    v.arp_mode = tr.arp_mode;
    v.arp_rate = tr.arp_rate;
    v.arp_octaves = tr.arp_octaves;
    v.arp_gate = tr.arp_gate;
    v.arp_latch = tr.arp_latch;
    const uint8_t* list = tr.arp_latch ? r.latched : r.down;
    const int n = tr.arp_latch ? r.nlatched : r.ndown;
    v.arp_held_count = uint8_t(n);
    std::memset(v.arp_notes, 0, sizeof v.arp_notes);
    std::memcpy(v.arp_notes, list, size_t(n));
    uint8_t cycle[kArpMaxCycle];
    const int len = tr.arp_on ? arp_cycle(list, n, tr.arp_mode, tr.arp_octaves, cycle) : 0;
    v.arp_index = (len > 0 && r.arp_next >= 0.0 && r.arp_hit > 0) ? uint8_t((r.arp_hit - 1) % uint32_t(len)) : 255;
    v.arp_last_note = r.arp_last;
    v.chain_on = p.chain_on;
    v.chain_end = p.chain_end;
    // SEQUENCER EXTRAS (v50)
    std::memcpy(v.live_rnd, live_rnd_, sizeof v.live_rnd);
    v.vari_tenths = int16_t(vari_);
    v.tramp_bars_left_x10 = tramp_on_ ? uint16_t((tramp_total_ - tramp_done_) * (10.0 / bar_ticks()) + 0.5) : uint16_t(0);
    v.tramp_target = tramp_on_ ? tramp_to_ : 0.0f;
    v.mute_state_set = p.mute_state_set;
    v.lock_on = scene_used(p, kLockScene) ? 1 : 0;
    v.mute_state_now[0] = v.mute_state_now[1] = 0;
    for (int i = 0; i < p.track_count; i++) {
        if (p.tracks[i].mute) v.mute_state_now[0] |= 1ull << i;
        if (p.tracks[i].solo) v.mute_state_now[1] |= 1ull << i;
    }
    for (int k = 0; k < kModViewSlots; k++) {
        const Mod& m = p.tracks[p.selected < kMaxTracks ? p.selected : 0].mod[k];
        v.sel_mod[k][0] = m.shape; v.sel_mod[k][1] = m.mode; v.sel_mod[k][2] = m.rate;
        v.sel_mod[k][3] = uint8_t(m.depth); v.sel_mod[k][4] = m.dest;
    }
    v.chain_len = p.chain_len;
    std::memcpy(v.chain, p.chain, kChainLen);
    v.chain_pos = uint8_t(chain_pos_ >= 0 && chain_pos_ < p.chain_len ? chain_pos_ : 255);
    int slot = -1;
    if (queued_ != 255) slot = chain_jump_;
    else if (p.chain_on && p.chain_len > 0) boundary_target(&slot);
    v.chain_next = uint8_t(slot >= 0 ? slot : 255);
}

}  // namespace kern
