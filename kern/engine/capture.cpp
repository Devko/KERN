// KERN: performance capture (backlog LV34, 2026-12-12) on the audio thread.
//
// Knob moves on a track are recorded as step locks (engine/record.cpp, motion recording; since
// LV34 on every step the playhead passes, trig or not: a step with locks and no trig applies them
// to the sound that rings, as on an Elektron sequencer). This file records what has no step: the
// PERFORM bank's macros, the MASTER page's knobs and the performance effect, into the pattern's
// motion lanes (core/motion.hpp), and plays them back.
//
// Recording, as for track motion: while a pass records and the transport runs, a MASTER knob or a
// macro moved is heard at once and written into its lane at every slot the playhead passes
// (MotionStore::res: a sixteenth, a 1/32 or a 1/64); the knob's own value stays where it was. The
// move ends when the Q-Link is let go (LaneTouch), or a quarter second after its last move for a
// source without touch. The performance effect is written while one plays (slot and amount).
//
// Playback: a point holds until the next point, at most a sixteenth (motion_value_at), so a run of
// points is one move and the knob has the parameter back after it. A lane wins over its knob, as
// a lock wins over a track's knob; a performance effect played by hand wins over a recorded one.
//
// Undo: a pass's lane writes join the pass's undo group (one Motion record a lane, its BEFORE
// taken at the first write); ClearLocks and ClearMotion are one undo step each.
#include <cstdio>
#include <cstring>

#include "../core/macros.hpp"
#include "engine.hpp"
#include "perfmix.hpp"
#include "track_rt.hpp"

namespace kern {

namespace {
constexpr double kLaneHoldS = 0.25;   // as record.cpp's kMotionHoldS
float clamp01(float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }   // NaN comes out 0 (as core/params)
}  // namespace

int Engine::capture_slot() const {
    const int L = master_length();
    int s = int(tick_ / double(24 / kMotionSub));
    const int last = L * kMotionSub - 1;
    s = s < 0 ? 0 : (s > last ? last : s);
    return s >= kMotionSlots ? kMotionSlots - 1 : s;
}

void Engine::capture_end_pass() {
    nlane_rec_ = 0;
    lane_touch_ = 0;
}

void Engine::rec_group_open() {
    if (rec_group_ == 0 || undo_->top_group() != rec_group_) {
        undo_->begin_group(UndoLabel::Record);
        if (undo_->group() == 0) undo_->begin_group(UndoLabel::Record);   // 0 means "none" here
        rec_group_ = undo_->group();
    }
}

// A MASTER knob or a macro moved while a pass records: the lane takes the move.
bool Engine::lane_turn(int lane, float v, bool absolute) {
    if (!recording_ || !playing_ || lane < 0 || lane >= kLanePerfFx) return false;
    int i = -1;
    for (int k = 0; k < nlane_rec_; k++)
        if (lane_rec_[k].lane == lane) i = k;
    if (i < 0) {
        if (nlane_rec_ >= kLaneRecs) return false;   // eight moves at once: a plain edit
        const Project& p = *live_;
        float knob;
        if (lane_is_macro(lane)) knob = p.macro_pos[lane - kLaneMacro0];
        else if (lane < kLaneMaster2) knob = p.master[kLaneFirstMaster + lane - kLaneMaster0];
        else knob = p.master2[lane - kLaneMaster2];
        i = nlane_rec_++;
        lane_rec_[i] = LaneRec{int8_t(lane), uint8_t((lane_touch_ >> lane) & 1u), lane_heard(lane, knob), frame_, -1, -1};
    }
    LaneRec& r = lane_rec_[i];
    r.value = clamp01(absolute ? v : r.value + v);
    r.last = frame_;
    return true;
}

// The performance effect changed while a pass records: its lanes record while one plays.
void Engine::lane_perf_moved() {
    if (!recording_ || !playing_) return;
    for (int k = 0; k < nlane_rec_; k++)
        if (lane_rec_[k].lane == kLanePerfFx) {
            lane_rec_[k].last = frame_;
            return;
        }
    if (nlane_rec_ >= kLaneRecs) return;
    lane_rec_[nlane_rec_++] = LaneRec{int8_t(kLanePerfFx), 0, 0.0f, frame_, -1, -1};
}

void Engine::capture_tick() {
    auto_tick();   // SQ14
    if (nlane_rec_ == 0) return;
    if (!recording_ || !playing_) {
        nlane_rec_ = 0;
        return;
    }
    const uint64_t hold = uint64_t(kLaneHoldS * double(rate_));
    int i = 0;
    for (int k = 0; k < nlane_rec_; k++) {
        const LaneRec& m = lane_rec_[k];
        bool keep = m.touched || frame_ - m.last < hold;
        if (m.lane == kLanePerfFx) keep = perf_->fx() != PerfFx::none || frame_ - m.last < hold;
        if (keep) lane_rec_[i++] = m;
    }
    nlane_rec_ = i;
}

void Engine::capture_block() {
    Project& p = *live_;
    const uint32_t was_on = lanes_on_;
    float was_macro[kMacros];
    std::memcpy(was_macro, macro_heard_, sizeof was_macro);
    lanes_on_ = 0;
    auto_on_ = 0;   // SQ14: no line plays unless auto_block says so (stopped: the knob is a knob)
    if (playing_) {
        const int slot = capture_slot();
        // Recording: each lane being moved writes at every slot of the resolution it passes.
        if (recording_ && nlane_rec_ > 0) {
            const int step = motion_res_slots(p.motion.res);
            const int at = slot - slot % step;
            for (int k = 0; k < nlane_rec_; k++) {
                LaneRec& m = lane_rec_[k];
                if (m.slot == at && m.pattern == p.pattern) continue;
                const bool perf = m.lane == kLanePerfFx;
                if (perf && perf_->fx() == PerfFx::none) continue;   // nothing playing: nothing to hold
                m.slot = int16_t(at);
                m.pattern = int16_t(p.pattern);
                const int lanes[2] = {m.lane, kLanePerfAmount};
                for (int j = 0; j < (perf ? 2 : 1); j++) {
                    const int lane = lanes[j];
                    rec_group_open();
                    UndoRec* u = undo_->group_motion(rec_group_, p.pattern, lane);
                    if (u == nullptr) {
                        motion_lane_get(p, p.pattern, lane, lane_scratch_);
                        undo_->push_motion(p.pattern, lane, lane_scratch_, lane_scratch_);
                        u = undo_->group_motion(rec_group_, p.pattern, lane);
                    }
                    uint8_t byte;
                    if (!perf) byte = lock_byte(m.value);
                    else byte = j == 0 ? uint8_t(perf_->fx()) : perf_->amount();
                    if (!motion_set(p, p.pattern, lane, at, byte)) {
                        toast("Motion: %d lanes a pattern, or the lane pool is full", kPatternLanes);
                        continue;
                    }
                    if (u) motion_lane_get(p, p.pattern, lane, u->mot.after);
                }
                used_dirty_ = true;
                edited_ = true;
                ++edit_seq_;
            }
        }
        auto_block();   // SQ14: the song's lines first; a pattern point below wins over them
        // Playback: every lane of the pattern with a point holding here.
        const uint32_t lanes = motion_lanes(p, p.pattern);
        for (int lane = 0; lane < kMotionLanes && lanes; lane++) {
            if (!((lanes >> lane) & 1u)) continue;
            uint8_t b;
            if (!motion_value_at(p, p.pattern, lane, slot, &b)) continue;
            lanes_on_ |= 1u << lane;
            lane_val_[lane] = lane == kLanePerfFx || lane == kLanePerfAmount ? float(b) : lock_value(Lock{0, b});
        }
    }
    // A lane being recorded is heard over its own recorded points and the knob.
    for (int k = 0; k < nlane_rec_; k++) {
        const LaneRec& m = lane_rec_[k];
        if (m.lane >= kLanePerfFx) continue;
        lanes_on_ |= 1u << m.lane;
        lane_val_[m.lane] = m.value;
    }
    auto_block_rec();   // SQ14: AUTO REC's move in the making
    // The recorded effect plays where no effect is played by hand (perfmix.hpp set_lane).
    const bool perf_on = (lanes_on_ >> kLanePerfFx) & 1u;
    const int fx = perf_on ? int(lane_val_[kLanePerfFx]) : 0;
    const int amount = perf_on && ((lanes_on_ >> kLanePerfAmount) & 1u) ? int(lane_val_[kLanePerfAmount]) : 0;
    perf_->set_lane(fx > 0 && fx < int(PerfFx::count) && !perf_fx_is_control(PerfFx(fx)) ? PerfFx(fx) : PerfFx::none,
                    uint8_t(amount < 0 ? 0 : (amount > kPerfAmountMax ? kPerfAmountMax : amount)));
    for (int i = 0; i < kMacros; i++) macro_heard_[i] = lane_heard(kLaneMacro0 + i, p.macro_pos[i]);
    // A macro heard elsewhere: every track resolves again (the cache key holds no macro position).
    if ((was_on | lanes_on_) & 0xFFu)
        if (std::memcmp(was_macro, macro_heard_, sizeof was_macro) != 0) resolve_dirty();
}

void Engine::capture_command(const Command& c) {
    Project& p = *live_;
    switch (c.type) {
        case Cmd::SetMotionRes:
            p.motion.res = uint8_t(c.a >= 0 && c.a < kMotionRes ? c.a : 0);
            toast("Motion resolution: %s", motion_res_name(p.motion.res));
            break;
        case Cmd::LaneTouch: {
            if (c.a < 0 || c.a >= kLanePerfFx) break;
            const uint32_t bit = 1u << c.a;
            if (c.b) lane_touch_ |= bit;
            else lane_touch_ &= ~bit;
            auto_touch(c.a, c.b != 0);   // SQ14
            for (int k = 0; k < nlane_rec_; k++)
                if (lane_rec_[k].lane == c.a) lane_rec_[k].touched = uint8_t(c.b != 0);
            if (!c.b) {   // let go: that knob's motion ends at once
                int i = 0;
                for (int k = 0; k < nlane_rec_; k++)
                    if (lane_rec_[k].lane != c.a) lane_rec_[i++] = lane_rec_[k];
                nlane_rec_ = i;
            }
            break;
        }
        case Cmd::ClearLocks: {
            const int t = c.track;
            if (t >= p.track_count) break;
            const int param = c.param;
            if (param >= kAddrs) break;
            TrackPattern& tp = tp_scratch_;
            track_get(p, edit_pat(t), t, tp);
            const TrackPattern before = tp;
            int n = 0;
            for (Step& st : tp.steps) {
                const int had = st.nlocks;
                if (param < 0) st.nlocks = 0;
                else step_clear_lock(st, param);
                n += had - st.nlocks;
                for (int i = st.nlocks; i < kMaxLocks; i++) st.locks[i] = Lock{};
                if (!st.trig() && st.nlocks == 0) st = Step{};   // a lock step with nothing left
            }
            char name[24];
            if (param < 0) std::snprintf(name, sizeof name, "every");
            else if (addr_is_fx(param)) {
                const int f = fx_addr_field(param);
                if (f == kFxMixField) std::snprintf(name, sizeof name, "FX%d MIX", fx_addr_slot(param) + 1);
                else std::snprintf(name, sizeof name, "FX%d P%d", fx_addr_slot(param) + 1, f + 1);
            } else std::snprintf(name, sizeof name, "%s", param_def(track_machine(p, t), param).name);
            if (n == 0) {
                toast("Track %d: no %s locks here", t + 1, name);
                break;
            }
            track_put(p, edit_pat(t), t, tp);   // fewer locks: never more pages
            undo_->begin_group(UndoLabel::ClearLocks);
            undo_->push_track_pattern(edit_pat(t), t, before, tp);
            used_dirty_ = true;
            toast("Track %d: %d %s lock%s cleared", t + 1, n, name, n == 1 ? "" : "s");
            break;
        }
        case Cmd::ClearMotion: {
            const uint32_t have = motion_lanes(p, p.pattern);
            uint32_t mask;
            if (c.a < 0) mask = have;
            else if (c.a >= kMotionLanes) break;
            else if (c.a == kLanePerfFx || c.a == kLanePerfAmount) mask = (1u << kLanePerfFx) | (1u << kLanePerfAmount);
            else mask = 1u << c.a;
            mask &= have;
            if (mask == 0) {
                toast("No recorded moves to clear");
                break;
            }
            undo_->begin_group(UndoLabel::ClearMotion);
            static const MotionLaneData kEmpty{};
            int n = 0;
            for (int lane = 0; lane < kMotionLanes; lane++) {
                if (!((mask >> lane) & 1u)) continue;
                motion_lane_get(p, p.pattern, lane, lane_scratch_);
                motion_lane_clear(p, p.pattern, lane);
                undo_->push_motion(p.pattern, lane, lane_scratch_, kEmpty);
                n += lane != kLanePerfAmount;
            }
            used_dirty_ = true;
            char name[16];
            if (c.a >= 0) toast("%s moves cleared: UNDO restores", lane_name(c.a, name, sizeof name));
            else toast("%d recorded move lane%s cleared: UNDO restores", n, n == 1 ? "" : "s");
            break;
        }
        default: break;
    }
}

void Engine::build_view_capture(EngineView& v) {
    const Project& p = *live_;
    v.motion_lanes = motion_lanes(p, p.pattern);
    v.rec_lanes = 0;
    for (int k = 0; k < nlane_rec_; k++) {
        v.rec_lanes |= 1u << lane_rec_[k].lane;
        if (lane_rec_[k].lane == kLanePerfFx) v.rec_lanes |= 1u << kLanePerfAmount;
    }
    v.lanes_heard = lanes_on_;
    v.motion_res = p.motion.res;
    for (int i = 0; i < kMotionLanes && i < 20; i++) {
        const bool raw = i == kLanePerfFx || i == kLanePerfAmount;
        v.lane_value[i] = ((lanes_on_ >> i) & 1u) ? (raw ? lane_val_[i] / (i == kLanePerfFx ? 16.0f : 127.0f) : lane_val_[i]) : 0.0f;
    }
}

}  // namespace kern
