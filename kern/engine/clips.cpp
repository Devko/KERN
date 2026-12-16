// KERN: clip launch and follow actions (docs/concept/30-clip-launch.md; BACKLOG LV37, WM17).
//
// A clip is one track's slot in one pattern. The playing pattern is the row every track plays by
// default; ClipLaunch moves one track onto another row's clip, from its first step, at the launch
// line (or now). A clip's follow action (core/follow.hpp) moves it again after N bars: the clip's
// own bar count, from the step it began, whatever the pattern around it does.
//
// State (all runtime, not saved): clip_ref_[t] 0 the playing pattern's own clip, 1..128 the
// pattern whose clip the track plays (+ 1), kClipRefStopped silent; clip_qref_[t] the clip queued
// for the launch line (same coding, 0 none); clip_t0_[t] the cycle step where the clip began, from
// which its steps are counted. A pattern switch (a queue, the chain, SWITCH, a new project, PLAY
// FROM TOP) puts every track back on its row. Nothing here allocates.
#include <cstdio>
#include <cstring>
#include "engine.hpp"
#include "track_rt.hpp"
#include "../core/copy_capacity.hpp"
#include "../core/follow.hpp"
#include "../core/song.hpp"

namespace kern {

namespace {
char pattern_letter(int pat) { return char('A' + (pat / 8) % 16); }   // A..P, as engine.cpp
}  // namespace

void Engine::clips_clear() {
    std::memset(clip_ref_, 0, sizeof clip_ref_);
    std::memset(clip_qref_, 0, sizeof clip_qref_);
    std::memset(clip_prev_, 0, sizeof clip_prev_);
}

// Every track back on the playing pattern's row; what is queued for the first line stays.
void Engine::clips_home() {
    for (int t = 0; t < kMaxTracks; t++) {
        if (clip_ref_[t] == kClipRefStopped) tr_[t].clip_stopped = false;
        clip_ref_[t] = 0;
    }
}

// The track's clip starts now (a launch, a follow action, `ref` as clip_ref_) at cycle step cycle_step_.
void Engine::clip_land(int t, uint8_t ref) {
    TrackRt& r = tr_[t];
    clip_qref_[t] = 0;
    if (ref == kClipRefHome) ref = 0;
    clip_prev_[t] = clip_ref_[t];
    r.early_pat = -1;
    if (ref == kClipRefStopped) {
        clip_ref_[t] = kClipRefStopped;
        r.clip_stopped = true;
        r.m->release_all();   // the tail rings out, nothing new starts
        return;
    }
    clip_ref_[t] = ref;
    clip_t0_[t] = cycle_step_;
    r.clip_stopped = false;
    r.skip_step = -1;
}

// This step's line, before the tracks play: queued launches that are due land, then follow actions
// whose bars are up fire. A track that changes clip plays the new clip's first step on this line.
void Engine::clips_step() {
    Project& p = *live_;
    const bool due = launch_due(song_step_);
    for (int t = 0; t < p.track_count; t++) {
        uint8_t& ref = clip_ref_[t];
        if (ref != 0 && ref != kClipRefStopped && cycle_step_ < clip_t0_[t]) ref = 0;   // the cycle restarted under it
        if (clip_qref_[t] != 0 && due) {
            clip_land(t, clip_qref_[t]);
            continue;
        }
        if (ref == kClipRefStopped || clip_follow_held(t)) continue;   // CL11: not while its take is recording
        const int pat = ref ? ref - 1 : p.pattern;
        const uint8_t f = p.patterns[pat].tracks[t].follow;
        const int act = follow_action(f);
        if (act == kFollowOff) continue;
        const uint32_t t0 = ref ? clip_t0_[t] : cycle_start_;
        if (cycle_step_ < t0 || cycle_step_ - t0 < uint32_t(follow_bars(f)) * uint32_t(bar16())) continue;
        const int target = follow_pick(p, t, pat, act, rand());
        clip_land(t, target < 0 ? kClipRefStopped : uint8_t(target + 1));
    }
}

// The clip of track t changes at the next step's line: its trig there is not pulled early.
bool Engine::clip_change_next(int t) const {
    if (clip_qref_[t] != 0 && launch_due(song_step_ + 1)) return true;
    const uint8_t ref = clip_ref_[t];
    if (ref == kClipRefStopped || clip_follow_held(t)) return false;
    const Project& p = *live_;
    const int pat = ref ? ref - 1 : p.pattern;
    const uint8_t f = p.patterns[pat].tracks[t].follow;
    if (follow_action(f) == kFollowOff) return false;
    const uint32_t t0 = ref ? clip_t0_[t] : cycle_start_;
    return cycle_step_ + 1 >= t0 && cycle_step_ + 1 - t0 >= uint32_t(follow_bars(f)) * uint32_t(bar16());
}

// Cmd::ClipLaunch: track, a = pattern (-1 stop), b bit 0 = now.
void Engine::clip_command(const Command& c) {
    Project& p = *live_;
    const int t = c.track;
    if (t >= p.track_count) return;
    const ShownName n = track_shown(p, t);
    uint8_t want;
    char what[16];
    if (c.a == -3) {   // a gate's release: back to the clip before the launch (a launch still waiting is dropped)
        if (clip_qref_[t] != 0) {
            clip_qref_[t] = 0;
            toast("%s: launch cancelled", n.s);
            return;
        }
        const uint8_t prev = clip_prev_[t];
        want = prev == 0 ? kClipRefHome : prev;
        std::snprintf(what, sizeof what, "back");
    } else if (c.a < 0) {
        want = kClipRefStopped;
        std::snprintf(what, sizeof what, "stop");
    } else {
        const int pat = c.a % kPatternSlots;
        if (pattern_kit(p, pat) != p.kit_live % kKits) {
            toast("%s: %c%d plays another kit", n.s, pattern_letter(pat), pat % 8 + 1);
            return;
        }
        want = uint8_t(pat + 1);
        std::snprintf(what, sizeof what, "%c%d", pattern_letter(pat), pat % 8 + 1);
    }
    const bool now = (c.b & 1) != 0 && playing_;   // stopped, a launch waits for the first line of play
    if (!now && clip_qref_[t] == want) {   // again while it waits: cancelled
        clip_qref_[t] = 0;
        toast("%s: launch cancelled", n.s);
        return;
    }
    if (now) {
        clip_land(t, want);
        toast("%s: clip %s", n.s, what);
    } else {
        clip_qref_[t] = want;
        toast("%s: clip %s next", n.s, what);
    }
}

// Cmd::FollowSet: track, a = pattern, param 0 ACTION / 1 BARS, step 1 = b is a turn.
void Engine::follow_command(const Command& c) {
    Project& p = *live_;
    const int t = c.track, pat = c.a;
    if (t >= p.track_count || pat < 0 || pat >= kPatternSlots || c.param < 0 || c.param > 1) return;
    TrackSlot& ts = p.patterns[pat].tracks[t];
    const uint8_t before = ts.follow;
    int act = follow_action(before), bi = follow_bars_index(before);
    if (c.param == 0) {
        act = c.step == 1 ? act + int(c.b) : int(c.b);
        act = act < 0 ? 0 : (act >= kFollowActions ? kFollowActions - 1 : act);
        if (act != kFollowOff && follow_action(before) == kFollowOff) bi = kFollowBarsDefault;   // a clip's first action: 4 bars
    } else {
        if (act == kFollowOff) return;   // BARS means nothing until there is an action
        bi = c.step == 1 ? bi + int(c.b) : int(c.b);
        bi = bi < 0 ? 0 : (bi >= kFollowBarsN ? kFollowBarsN - 1 : bi);
    }
    const uint8_t after = follow_make(act, bi);
    if (after == before) return;
    ts.follow = after;
    undo_->push_follow(pat, t, before, after, frame_);
    edited_ = true;
    ++edit_seq_;
    const ShownName n = track_shown(p, t);
    if (act == kFollowOff)
        toast("%s %c%d: no follow action", n.s, pattern_letter(pat), pat % 8 + 1);
    else
        toast("%s %c%d: %s after %d bar%s", n.s, pattern_letter(pat), pat % 8 + 1, follow_name(act),
              kFollowBars[bi], kFollowBars[bi] == 1 ? "" : "s");
}

// Cmd::ClipCopy: track = source, a = source pattern, b = destination pattern, param = destination track
// (-1 the same). Cmd::ClipClear: track, a = pattern. One undo step.
void Engine::clip_edit_command(const Command& c) {
    Project& p = *live_;
    const bool clear = c.type == Cmd::ClipClear;
    const int st = c.track, sp = c.a;
    const int dt = clear || c.param < 0 ? st : int(c.param);
    const int dp = clear ? sp : int(c.b);
    if (st >= p.track_count || dt >= p.track_count || sp < 0 || sp >= kPatternSlots || dp < 0 || dp >= kPatternSlots) return;
    if (!clear && st == dt && sp == dp) return;
    if (!clear && !CopyCapacity{}.fits(p, sp, st, dp, dt)) {
        pool_full_toast();
        return;
    }
    edited_ = true;
    ++edit_seq_;
    TrackPattern& tp = tp_scratch_;
    track_get(p, dp, dt, tp);
    const TrackPattern before = tp;
    if (clear) track_pattern_clear(tp);
    else track_get(p, sp, st, tp);
    const uint8_t f = clear ? uint8_t(0) : p.patterns[sp].tracks[st].follow;
    undo_->begin_group(UndoLabel::Clip);
    if (std::memcmp(&before, &tp, sizeof tp) != 0) {
        track_put(p, dp, dt, tp);   // capacity checked before beginning the group
        undo_->push_track_pattern(dp, dt, before, tp);
    }
    TrackSlot& d = p.patterns[dp].tracks[dt];
    if (d.follow != f) {
        undo_->push_follow(dp, dt, d.follow, f, frame_, true);
        d.follow = f;
    }
    used_dirty_ = true;
    const ShownName n = track_shown(p, dt);
    if (clear) toast("%s: clip %c%d cleared, UNDO restores", n.s, pattern_letter(dp), dp % 8 + 1);
    else if (st == dt)
        toast("%s: clip %c%d copied to %c%d", n.s, pattern_letter(sp), sp % 8 + 1, pattern_letter(dp), dp % 8 + 1);
    else
        toast("%s: clip %c%d copied to %s %c%d", track_shown(p, st).s, pattern_letter(sp), sp % 8 + 1, n.s,
              pattern_letter(dp), dp % 8 + 1);
}

void Engine::build_view_clips(EngineView& v, int sel) {
    const Project& p = *live_;
    std::memset(v.clip_pat, kClipOwn, sizeof v.clip_pat);
    std::memset(v.clip_queued, kClipOwn, sizeof v.clip_queued);
    std::memset(v.clip_bars_left, 0, sizeof v.clip_bars_left);
    for (int t = 0; t < p.track_count && t < kMaxTracks; t++) {
        const uint8_t ref = clip_ref_[t], q = clip_qref_[t];
        v.clip_pat[t] = ref == 0 ? kClipOwn : (ref == kClipRefStopped ? kClipStopped : uint8_t(ref - 1));
        v.clip_queued[t] = q == 0 || q == kClipRefHome ? kClipOwn : (q == kClipRefStopped ? kClipStopped : uint8_t(q - 1));
        if (ref == kClipRefStopped || clip_follow_held(t)) continue;
        const int pat = ref ? ref - 1 : p.pattern;
        const uint8_t f = p.patterns[pat].tracks[t].follow;
        if (follow_action(f) == kFollowOff || !playing_) continue;
        const uint32_t t0 = ref ? clip_t0_[t] : cycle_start_;
        const uint32_t total = uint32_t(follow_bars(f)) * uint32_t(bar16());
        const uint32_t done = cycle_step_ > t0 ? cycle_step_ - t0 : 0u;
        const uint32_t left = done >= total ? 0u : total - done;
        v.clip_bars_left[t] = uint8_t(left == 0 ? 1 : (left + uint32_t(bar16()) - 1) / uint32_t(bar16()) > 255 ? 255 : (left + uint32_t(bar16()) - 1) / uint32_t(bar16()));
    }
    // CL3: every track's clips for the matrix (v50).
    {
        const bool whole = clip_all_seq_ != edit_seq_ || clip_all_tracks_ != p.track_count;
        const int first = whole ? 0 : int(clip_all_slice_) * 8, last = whole ? kPatternSlots : first + 8;
        if (whole) {
            std::memset(clip_all_used_, 0, sizeof clip_all_used_);
            std::memset(clip_all_follow_, 0, sizeof clip_all_follow_);
        }
        for (int t = 0; t < p.track_count && t < kMaxTracks; t++)
            for (int pat = first; pat < last; pat++) {
                clip_all_follow_[t][pat] = p.patterns[pat].tracks[t].follow;
                const uint64_t bit = 1ull << (pat & 63);
                if (!track_empty(p, pat, t)) clip_all_used_[t][pat >> 6] |= bit;
                else clip_all_used_[t][pat >> 6] &= ~bit;
            }
        clip_all_seq_ = edit_seq_;
        clip_all_tracks_ = p.track_count;
        clip_all_slice_ = uint8_t((clip_all_slice_ + 1) % (kPatternSlots / 8));
        std::memcpy(v.clip_used_all, clip_all_used_, sizeof v.clip_used_all);
        std::memcpy(v.clip_follow_all, clip_all_follow_, sizeof v.clip_follow_all);
    }
    std::memset(v.clip_follow, 0, sizeof v.clip_follow);
    v.clip_used[0] = v.clip_used[1] = 0;
    if (sel >= 0 && sel < p.track_count)
        for (int pat = 0; pat < kPatternSlots; pat++) {
            v.clip_follow[pat] = p.patterns[pat].tracks[sel].follow;
            if (!track_empty(p, pat, sel)) v.clip_used[pat >> 6] |= 1ull << (pat & 63);
        }
}

}  // namespace kern
