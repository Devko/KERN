// KERN: song automation on the audio thread (backlog SQ14, docs/concept/27-song-automation.md; the
// model in core/songauto.hpp).
//
// Playing. Each block while the chain plays, every song lane the hand does not hold is heard from
// its first point on: auto_block sets the lane's bit in lanes_on_ and its value in lane_val_, the
// same road the pattern's motion lanes take (capture.cpp), so a macro or a MASTER knob needs no
// second path. The pattern's own motion point plays after it and wins.
//
// The hand. A knob moved while a song lane plays is the hand's (hand_lane): the lane is not heard
// until BACK TO SONG, PLAY from the top or a new project, and the knob starts from the value the
// line had, not from where it was left. A lane nobody plays (the chain off, the transport stopped,
// before its first point) is a plain knob.
//
// Recording (AUTO REC, Cmd::Song kSongAutoRec). Armed, a MASTER knob or macro moved while the chain
// plays is written into its song lane instead of being a hand move: the move starts from the value
// heard, is sampled once a sixteenth, and when the Q-Link is let go (or a quarter second after the
// last move, for a source without touch) it replaces the lane's points over the time it took, the
// samples reduced to the points that keep the line (auto_record). The move is heard while it is
// made. One undo step a move. A pattern pass recording at the same time (REC) is not served: the
// song lane takes the move.
//
// Editing without playing: Cmd::Song kSongAutoPoint / Remove / Clear.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "../core/macros.hpp"
#include "engine.hpp"

namespace kern {

namespace {
constexpr double kAutoHoldS = 0.25;   // as capture.cpp's kLaneHoldS
constexpr int kAutoTol = 3;           // 0..255 units a recorded line may stray from its samples
float clamp01(float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }

float* knob_of(Project& p, int lane) {
    if (lane_is_macro(lane)) return &p.macro_pos[lane - kLaneMacro0];
    if (lane < kLaneMaster2) return &p.master[kLaneFirstMaster + lane - kLaneMaster0];
    return &p.master2[lane - kLaneMaster2];
}
}  // namespace

// Where the playhead is on the chain: slot and position in kAutoPos of the slot's whole play. False
// when no slot plays (chain off, stopped, ARR REC taking).
bool Engine::auto_where(uint32_t* key) const {
    const Project& p = *live_;
    if (!song_live() || chain_pos_ < 0 || chain_pos_ >= p.chain_len || slot_steps_ == 0) return false;
    double x = (retro_now16() - double(slot_start_)) / double(slot_steps_);
    x = x < 0.0 ? 0.0 : (x > 1.0 ? 1.0 : x);
    int pos = int(x * double(kAutoPos));
    if (pos > kAutoPos - 1) pos = kAutoPos - 1;
    *key = auto_key(chain_pos_, pos);
    return true;
}

// The lines heard now: each block, before the pattern's lanes.
void Engine::auto_block() {
    auto_on_ = 0;
    uint32_t key;
    if (!auto_where(&key)) return;
    const SongAuto& a = live_->song_auto;
    for (const AutoLane& l : a.lane) {
        if (!l.used() || l.n == 0) continue;
        const int lane = l.target1 - 1;
        if ((hand_lanes_ >> lane) & 1u) continue;
        float v;
        if (!auto_value(l, key, &v)) continue;
        auto_on_ |= 1u << lane;
        auto_val_[lane] = v;
        lanes_on_ |= 1u << lane;
        lane_val_[lane] = v;
    }
}

// A move being recorded is heard over everything (after the pattern's lanes).
void Engine::auto_block_rec() {
    for (int k = 0; k < nauto_rec_; k++) {
        lanes_on_ |= 1u << auto_rec_[k].target;
        lane_val_[auto_rec_[k].target] = auto_rec_[k].value;
    }
}

// A knob moved: the hand's, when a song lane plays it.
void Engine::hand_lane(int lane) {
    if (lane < 0 || lane >= kAutoTargets || ((hand_lanes_ >> lane) & 1u) || !((auto_on_ >> lane) & 1u)) return;
    hand_lanes_ |= 1u << lane;
    *knob_of(*live_, lane) = clamp01(auto_val_[lane]);   // the knob starts from the line
    char name[16];
    toast("%s: the hand holds it, BACK TO SONG gives it back", lane_name(lane, name, sizeof name));
}

// AUTO REC: a knob move becomes the lane's. False: not recording, a plain move.
bool Engine::auto_turn(int lane, float v, bool absolute) {
    uint32_t key;
    if (stage_.gestures && arr_state_ == 2 && live_->chain_len && lane >= 0 && lane < kAutoTargets) {
        // Keep playing through the normal live path. Retain at most one position
        // per sixteenth, anchoring each new move so gaps play at the held value.
        auto& take = stage_.take;
        if (auto_find(live_->song_auto, lane)) {
            toast("ARR REC: existing automation protected");
            return false;
        }
        if (!auto_find(take, lane) && __builtin_popcount(auto_targets(take) | auto_targets(live_->song_auto)) >= kAutoLanes) {
            toast("ARR REC: automation lanes full");
            return false;
        }
        if (auto* l = auto_take(take, lane)) {
            const int len = std::max(1, master_length());
            const int step = std::clamp(int(retro_now16() - double(stage_.start)), 0, len - 1);
            const uint32_t at = auto_key(live_->chain_len - 1, step * kAutoPos / len);
            const float was = *knob_of(*live_, lane);
            const auto value = lock_byte(clamp01(absolute ? v : was + v));
            if (!l->n) auto_put(*l, 0, lock_byte(was));
            const uint32_t prev = auto_key(l->pt[l->n - 1]);
            if (at > prev + unsigned(kAutoPos / len) && l->n + 1 < kAutoPoints)
                auto_put(*l, at - 1, lock_byte(was));
            if (!auto_put(*l, at, value)) toast("ARR REC: automation points full");
        }
        return false;
    }
    if (!auto_armed_ || lane < 0 || lane >= kAutoTargets || !auto_where(&key)) return false;
    int i = -1;
    for (int k = 0; k < nauto_rec_; k++)
        if (auto_rec_[k].target == lane) i = k;
    if (i < 0) {
        if (nauto_rec_ >= kAutoRecs) return false;
        const float knob = *knob_of(*live_, lane);
        i = nauto_rec_++;
        AutoRec& r = auto_rec_[i];
        r = AutoRec{};
        r.target = int8_t(lane);
        r.touched = uint8_t((lane_touch_ >> lane) & 1u);
        r.value = lane_heard(lane, knob);
        r.last = frame_;
        r.s[0] = AutoPoint{uint8_t(key / kAutoPos), lock_byte(r.value), uint16_t(key % kAutoPos)};   // from where it was heard
        r.n = 1;
    }
    AutoRec& r = auto_rec_[i];
    r.value = clamp01(absolute ? v : r.value + v);
    r.last = frame_;
    return true;
}

void Engine::auto_touch(int lane, bool down) {
    for (int k = 0; k < nauto_rec_; k++)
        if (auto_rec_[k].target == lane) {
            auto_rec_[k].touched = uint8_t(down);
            if (!down) auto_rec_[k].last = 0;   // let go: the move ends at once (auto_tick)
        }
}

// Per block: samples the moves being recorded, ends the ones whose knob rests.
void Engine::auto_tick() {
    if (nauto_rec_ == 0) return;
    uint32_t key = 0;
    const bool where = auto_where(&key);
    const uint64_t hold = uint64_t(kAutoHoldS * double(rate_));
    // A sixteenth of the slot, in positions: a move is sampled once a sixteenth.
    const uint32_t every = slot_steps_ > 0 && uint32_t(kAutoPos) > slot_steps_ ? uint32_t(kAutoPos) / slot_steps_ : 1u;
    int keep = 0;
    for (int k = 0; k < nauto_rec_; k++) {
        AutoRec& r = auto_rec_[k];
        const bool resting = !r.touched && frame_ - r.last >= hold;
        if (where && !resting) {
            const uint32_t lk = auto_key(r.s[r.n - 1]);
            if (key > lk && key - lk >= every && r.n < kAutoSamples)
                r.s[r.n++] = AutoPoint{uint8_t(key / kAutoPos), lock_byte(r.value), uint16_t(key % kAutoPos)};
            auto_rec_[keep++] = r;
            continue;
        }
        auto_commit(r, where ? key : auto_key(r.s[r.n - 1]));   // rests, the transport stopped, the chain went
    }
    nauto_rec_ = keep;
}

// A move ends: its samples (and its last value, at `key`) replace the lane's points over the time it took.
void Engine::auto_commit(AutoRec& r, uint32_t key) {
    Project& p = *live_;
    const uint32_t lk = auto_key(r.s[r.n - 1]);
    if (key > lk && r.n < kAutoSamples) r.s[r.n++] = AutoPoint{uint8_t(key / kAutoPos), lock_byte(r.value), uint16_t(key % kAutoPos)};
    if (r.n < 2) return;   // it never moved in time: nothing to write
    AutoLane* l = auto_take(p.song_auto, r.target);
    if (l == nullptr) {
        toast("Song automation: %d lanes, clear one first", kAutoLanes);
        return;
    }
    const AutoLane before = *l;
    if (!auto_record(*l, r.s, r.n, kAutoTol)) {
        toast("Song automation: the lane is full (%d points)", kAutoPoints);
        auto_trim(p.song_auto);
        return;
    }
    auto_pushed(r.target, before, true);
    char name[16];
    toast("%s: line recorded, UNDO takes it back", lane_name(r.target, name, sizeof name));
}

// The undo record and the dirty flags of an edit of one lane; `before` was the lane (empty when new).
void Engine::auto_pushed(int target, const AutoLane& before, bool group) {
    Project& p = *live_;
    AutoLane after{};
    if (const AutoLane* l = auto_find(p.song_auto, target)) after = *l;
    auto_trim(p.song_auto);
    if (std::memcmp(&before, &after, sizeof before) == 0) return;
    if (group) undo_->begin_group(UndoLabel::Auto);
    undo_->push_auto(target, before, after);
    used_dirty_ = true;
    edited_ = true;
    ++edit_seq_;
}

void Engine::auto_stop_recs() {
    uint32_t key = 0;
    const bool where = auto_where(&key);
    for (int k = 0; k < nauto_rec_; k++) auto_commit(auto_rec_[k], where ? key : auto_key(auto_rec_[k].s[auto_rec_[k].n - 1]));
    nauto_rec_ = 0;
}

void Engine::auto_command(const Command& c) {
    Project& p = *live_;
    SongAuto& a = p.song_auto;
    switch (c.param) {
        case kSongAutoRec: {
            const bool on = c.a == 2 ? !auto_armed_ : c.a != 0;
            if (on == auto_armed_) break;
            if (!on) auto_stop_recs();
            auto_armed_ = on;
            toast(on ? (song_live() ? "AUTO REC: knob moves go into the song" : "AUTO REC: armed, knob moves go into the song while the chain plays")
                     : "AUTO REC off");
            break;
        }
        case kSongAutoPoint: {   // a = target, b = slot * kAutoPos + pos, f = value 0..1
            const int slot = int(c.b / kAutoPos);
            if (c.a < 0 || c.a >= kAutoTargets || c.b < 0 || slot >= kChainLen) break;
            AutoLane* l = auto_take(a, c.a);
            if (l == nullptr) {
                toast("Song automation: %d lanes, clear one first", kAutoLanes);
                break;
            }
            const AutoLane before = *l;
            if (!auto_put(*l, uint32_t(c.b), lock_byte(c.f))) toast("Song automation: the lane is full (%d points)", kAutoPoints);
            auto_pushed(c.a, before, true);
            break;
        }
        case kSongAutoMove: {   // track = target, step / a = the point's slot / position, b = the new key, f = value
            const int target = c.track;
            if (target >= kAutoTargets || c.a < 0 || c.a >= kAutoPos || c.b < 0 || int(c.b / kAutoPos) >= kChainLen) break;
            AutoLane* l = auto_find(a, target);
            if (l == nullptr) break;
            const AutoLane before = *l;
            auto_remove(*l, auto_key(c.step, c.a));
            if (!auto_put(*l, uint32_t(c.b), lock_byte(c.f))) toast("Song automation: the lane is full (%d points)", kAutoPoints);
            auto_pushed(target, before, true);
            break;
        }
        case kSongAutoRemove: {   // a = target, b = key: the point nearest to it
            AutoLane* l = auto_find(a, c.a);
            if (l == nullptr || l->n == 0) break;
            int best = 0;
            uint32_t bd = ~0u;
            for (int i = 0; i < l->n; i++) {
                const uint32_t k = auto_key(l->pt[i]);
                const uint32_t d = k > uint32_t(c.b) ? k - uint32_t(c.b) : uint32_t(c.b) - k;
                if (d < bd) {
                    bd = d;
                    best = i;
                }
            }
            const AutoLane before = *l;
            auto_remove(*l, auto_key(l->pt[best]));
            auto_pushed(c.a, before, true);
            break;
        }
        case kSongAutoClear: {   // a = target (-1 every lane), b = slot (-1 the whole line)
            const uint32_t have = auto_targets(a);
            if (have == 0) {
                toast("No song automation to clear");
                break;
            }
            bool group = true;
            int n = 0;
            for (int t = 0; t < kAutoTargets; t++) {
                if (!((have >> t) & 1u) || (c.a >= 0 && c.a != t)) continue;
                AutoLane* l = auto_find(a, t);
                const AutoLane before = *l;
                if (c.b < 0) l->n = 0;
                else auto_erase(*l, auto_key(int(c.b), 0), auto_key(int(c.b), kAutoPos - 1));
                if (l->n == 0) *l = AutoLane{};
                auto_pushed(t, before, group);
                group = false;
                n++;
            }
            toast("%d automation line%s cleared: UNDO restores", n, n == 1 ? "" : "s");
            break;
        }
        default: break;
    }
}

// The chain lost a slot or was cleared: the lines' points follow (the caller records undo for the
// lanes that changed, in the chain edit's group).
void Engine::auto_chain_changed(const SongAuto& before) {
    Project& p = *live_;
    for (int t = 0; t < kAutoTargets; t++) {
        AutoLane b{}, a{};
        if (const AutoLane* l = auto_find(before, t)) b = *l;
        if (const AutoLane* l = auto_find(p.song_auto, t)) a = *l;
        if (std::memcmp(&a, &b, sizeof a) != 0) undo_->push_auto(t, b, a);
    }
}

void Engine::build_view_auto(EngineView& v) {
    const uint32_t m = auto_targets(live_->song_auto);
    v.auto_mask[0] = uint8_t(m);
    v.auto_mask[1] = uint8_t(m >> 8);
    v.auto_mask[2] = uint8_t(m >> 16);
    // SQ14a: the lines' points for the screen (v50).
    static_assert(kAutoViewLines == kAutoLanes && kAutoViewPoints == kAutoPoints);
    for (int k = 0; k < kAutoLanes; k++) {
        const AutoLane& l = live_->song_auto.lane[k];
        v.auto_target[k] = l.used() ? l.target1 : 0;
        v.auto_n[k] = l.used() ? l.n : 0;
        for (int i = 0; i < kAutoPoints; i++) {
            const bool in = l.used() && i < l.n;
            v.auto_pt[k][i] = in ? AutoPointView{l.pt[i].slot, l.pt[i].v, l.pt[i].pos} : AutoPointView{};
        }
    }
    v.auto_held = hand_lanes_;
    if (auto_armed_) v.song_flags |= kSongFlagAutoArmed;
    if (nauto_rec_ > 0) v.song_flags |= kSongFlagAutoRec;
}

}  // namespace kern
