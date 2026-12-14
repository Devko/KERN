// GEN in the engine (docs/concept/50-gen-song.md; the composer is core/spine.hpp).
//
// The panel keeps a DRAFT, a SpineScore. A generation writes it as a CANDIDATE into the block of
// patterns spine_block_ .. + sections - 1 (one section a pattern) on the tracks the parts play on
// (one part a track), so it is heard at once, and keeps the steps as they were (SpineState::orig)
// until it is ended, as MUTATE and GEN do (engine/vary.cpp):
//
//   KEEP     (jog push, VaryEnd a = 1)    one undo step from the old steps to the candidate; on CLIP the
//                                         section patterns are appended to the chain in the same step
//   REVERT   (UNDO, VaryEnd a = 0)        the old steps back, no undo step
//
// "Moving on keeps": an edit of steps, a save and REC keep the candidate first (vary_settles), so the
// undo ring holds the steps in the order they were heard. A project load drops it.
//
// Dials move the draft at once while a candidate plays: the song is drawn again from the same seed
// (deterministic), locked parts staying. A new generation draws a new seed, a part's re-roll its
// own counter, PREVIOUS the one before. The key is the project's (WM1), so the NOTE pads, MUTATE
// and GEN play in what SPINE writes in.
//
// Which track plays a part: the first track of the right role (core/vary.hpp's roles: a kick, a
// bass, hats, chords, a lead; the ARP takes a second lead or the chord track after them), or the
// track the player assigned. A part with no track is not written (the panel shows it dark).
#include <cstring>

#include "../core/energy.hpp"
#include "../core/scales.hpp"
#include "../core/song.hpp"   // chain_state_get
#include "../core/spine.hpp"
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
bool is_drum_part(int part) { return part == int(SpinePart::kick) || part == int(SpinePart::hat); }

}  // namespace

SpineParams Engine::spine_params(uint32_t seed) const {
    SpineParams p;
    p.seed = seed;
    p.root = live_->key_root % 12;
    p.scale = live_->key_scale;
    p.density = spine_dial_[kSpineDialDensity];
    p.variation = spine_dial_[kSpineDialVariation];
    p.brightness = spine_dial_[kSpineDialBrightness];
    p.tension = spine_dial_[kSpineDialTension];
    p.mutation = spine_dial_[kSpineDialMutation];
    p.swing = spine_dial_[kSpineDialSwing];
    p.humanize = spine_dial_[kSpineDialHumanize];
    p.space = spine_dial_[kSpineDialSpace];
    p.vibe = spine_dial_[kSpineDialVibe];
    p.progression = spine_dial_[kSpineDialProg];
    p.section_bars = uint8_t(spine_bars_of(1 << clamp_i(spine_dial_[kSpineDialBars], 0, 2)));
    p.sections = uint8_t(clamp_i(spine_dial_[kSpineDialSections], 1, kSpineSections));
    return p;
}

// The first free track of each part's role, in the order of the parts that matter most.
void Engine::spine_map_tracks() {
    const Project& p = *live_;
    uint64_t used = 0;
    for (int part = 0; part < kSpineParts; part++) {   // assigned tracks are taken first
        const int t = spine_part_track_[part];
        if (((spine_assigned_ >> part) & 1u) && t < p.track_count) used |= 1ull << t;
    }
    constexpr int kOrder[kSpineParts] = {int(SpinePart::kick), int(SpinePart::bass), int(SpinePart::hat),
                                         int(SpinePart::chord), int(SpinePart::lead), int(SpinePart::arp)};
    for (int part : kOrder) {
        if ((spine_assigned_ >> part) & 1u) continue;
        spine_part_track_[part] = 255;
        for (int pass = 0; pass < 2 && spine_part_track_[part] == 255; pass++) {
            for (int t = 0; t < p.track_count; t++) {
                if ((used >> t) & 1u) continue;
                const VaryRole r = track_role(t);
                bool match = false;
                switch (SpinePart(part)) {
                    case SpinePart::kick: match = r == VaryRole::kick; break;
                    case SpinePart::bass: match = r == VaryRole::bass; break;
                    case SpinePart::hat: match = r == VaryRole::hats; break;
                    case SpinePart::chord: match = r == VaryRole::chord; break;
                    case SpinePart::lead: match = r == VaryRole::lead; break;
                    case SpinePart::arp: match = pass == 0 ? r == VaryRole::lead : r == VaryRole::chord; break;
                    default: break;
                }
                if (!match) continue;
                spine_part_track_[part] = uint8_t(t);
                used |= 1ull << t;
                break;
            }
        }
    }
}

// The first block of `sections` patterns where every placed part's track is empty; -1 none.
int Engine::spine_find_block(int sections) const {
    const Project& p = *live_;
    for (int start = 0; start + sections <= kPatternSlots; start++) {
        bool free = true;
        for (int s = 0; s < sections && free; s++)
            for (int part = 0; part < kSpineParts && free; part++) {
                const int t = spine_part_track_[part];
                if (t < p.track_count && !track_empty(p, start + s, t)) free = false;
            }
        if (free) return start;
    }
    return -1;
}

void Engine::spine_write_slot(int sec, int part) {
    Project& p = *live_;
    const int t = spine_part_track_[part];
    const int pat = spine_block_ + sec;
    if (t >= p.track_count || pat >= kPatternSlots || sec >= spine_->score.sections) return;
    const int i = sec * kSpineParts + part;
    if (!((spine_->orig_valid >> i) & 1u)) {
        track_get(p, pat, t, spine_->orig[i]);
        spine_->orig_valid |= 1ull << i;
    }
    const SpineLane& lane = spine_->score.lane[sec][part];
    Step tmpl{};
    step_make_trig(p, t, tmpl);
    TrackPattern tp{};
    if ((spine_->score.present[sec] >> part) & 1u) {
        spine_lane_to_track(lane, tmpl, is_drum_part(part), tp);
    } else {
        tp.length = lane.length;
        tp.speed = kSpeedX1;
        tp.mode = kPlayFwd;
    }
    if (!track_put(p, pat, t, tp)) {
        pool_full_toast();
        track_put(p, pat, t, spine_->orig[i]);
    }
}

void Engine::spine_restore_all() {
    Project& p = *live_;
    for (int i = 0; i < kSpineSections * kSpineParts; i++) {
        if (!((spine_->orig_valid >> i) & 1u)) continue;
        const int sec = i / kSpineParts, part = i % kSpineParts;
        const int t = spine_part_track_[part];
        const int pat = spine_block_ + sec;
        if (t < p.track_count && pat < kPatternSlots) track_put(p, pat, t, spine_->orig[i]);
    }
}

void Engine::spine_write_all() {
    spine_restore_all();   // a draft with fewer sections or another block leaves nothing of the last one
    for (int sec = 0; sec < spine_->score.sections; sec++)
        for (int part = 0; part < kSpineParts; part++) spine_write_slot(sec, part);
    used_dirty_ = true;
    edited_ = true;
    ++edit_seq_;
    ++spine_seq_;
}

void Engine::spine_audition() {
    const int first = spine_block_;
    if (!playing_) switch_pattern(first);
    else if (live_->pattern != first) queued_ = uint8_t(first);
}

void Engine::spine_end(bool keep) {
    if (!spine_cand_) return;
    Project& p = *live_;
    if (keep) {
        const ChainState before = [&] { ChainState c; chain_state_get(p, c); return c; }();
        const SongAuto auto_before = p.song_auto;
        bool grouped = false;
        int slots = 0;
        for (int i = 0; i < kSpineSections * kSpineParts; i++) {
            if (!((spine_->orig_valid >> i) & 1u)) continue;
            const int sec = i / kSpineParts, part = i % kSpineParts;
            const int t = spine_part_track_[part];
            const int pat = spine_block_ + sec;
            if (t >= p.track_count || pat >= kPatternSlots) continue;
            track_get(p, pat, t, tp_scratch_);
            if (std::memcmp(&tp_scratch_, &spine_->orig[i], sizeof tp_scratch_) == 0) continue;
            if (!grouped) undo_->begin_group(UndoLabel::Generate);
            grouped = true;
            undo_->push_track_pattern(pat, t, spine_->orig[i], tp_scratch_);
        }
        if (spine_dial_[kSpineDialTo] == 1) {   // CLIP: the sections on the chain
            for (int s = 0; s < spine_->score.sections; s++)
                if (chain_append(p, spine_block_ + s)) slots++;
            if (slots > 0) {
                if (!grouped) undo_->begin_group(UndoLabel::Generate);
                grouped = true;
                ChainState after;
                chain_state_get(p, after);
                undo_->push_chain(before, after);
                auto_chain_changed(auto_before);
            }
        }
        if (slots > 0) toast("GEN kept: patterns %d-%d on the chain. UNDO takes it back", spine_block_ + 1, spine_block_ + spine_->score.sections);
        else toast("GEN kept: patterns %d-%d. UNDO takes it back", spine_block_ + 1, spine_block_ + spine_->score.sections);
    } else {
        spine_restore_all();
        toast("GEN reverted");
    }
    spine_->orig_valid = 0;
    spine_cand_ = false;
    used_dirty_ = true;
    edited_ = true;
    ++edit_seq_;
}

// A new generation: a new master seed, locked parts kept, the previous draft into the history.
void Engine::spine_generate_new(uint32_t seed) {
    Project& p = *live_;
    if (recording_) {
        toast("GEN: not while recording");
        return;
    }
    if (vary_mask_ != 0) vary_end(true);   // a MUTATE or GEN candidate in a track is kept first
    if (spine_cand_) spine_restore_all();  // a draw on a draw: the steps as they were again
    else spine_->orig_valid = 0;
    if (!spine_cand_) {
        spine_map_tracks();
        int placed = 0;
        for (int part = 0; part < kSpineParts; part++) placed += spine_part_track_[part] < p.track_count ? 1 : 0;
        if (placed == 0) {
            toast("GEN: no track to play a part (a KICK, BASS, HAT, chords or a lead)");
            return;
        }
        const int sections = clamp_i(spine_dial_[kSpineDialSections], 1, kSpineSections);
        if (spine_dial_[kSpineDialTarget] != kSpineTargetAuto) {
            spine_block_ = uint8_t(clamp_i(spine_dial_[kSpineDialTarget], 0, kPatternSlots - sections));
        } else {
            const int b = spine_find_block(sections);
            if (b >= 0) {
                spine_block_ = uint8_t(b);
            } else {
                spine_block_ = uint8_t(clamp_i(p.pattern, 0, kPatternSlots - sections));
                toast("GEN: no free block, writing over patterns %d-%d (UNDO takes it back)", spine_block_ + 1, spine_block_ + sections);
            }
        }
    }
    if (seed == 0) seed = mix32(++spine_seq_ * 0x9E3779B9u ^ uint32_t(frame_)) | 1u;
    if (spine_have_) {   // the draft before this one goes into the history
        std::memmove(&spine_->hist[1], &spine_->hist[0], sizeof(SpineScore) * size_t(kSpineHistory - 1));
        spine_->hist[0] = spine_->score;
        if (spine_->nhist < kSpineHistory) spine_->nhist++;
    }
    SpineParams sp = spine_params(seed);
    spine_generate(sp, spine_have_ ? &spine_->score : nullptr, spine_locked_, spine_->score);
    spine_have_ = true;
    spine_cand_ = true;
    spine_write_all();
    spine_audition();
    toast("GEN %u: patterns %d-%d. Push keeps, UNDO reverts", unsigned(seed % 10000u), spine_block_ + 1, spine_block_ + spine_->score.sections);
}

// The dials moved while a candidate plays: the same song drawn again.
void Engine::spine_redraw() {
    if (!spine_have_) return;
    SpineParams sp = spine_params(spine_->score.params.seed);
    std::memcpy(sp.reroll, spine_->score.params.reroll, sizeof sp.reroll);
    spine_generate(sp, &spine_->score, spine_locked_, spine_->score);
    if (spine_cand_) spine_write_all();
}

void Engine::spine_dial(int dial, int a, bool turn) {
    if (dial < 0 || dial >= kSpineDials) return;
    static constexpr uint8_t kHi[kSpineDials] = {100, 100, 100, 100, 100, 100, 100, 100, kSpineVibes - 1, kSpineProgs - 1, 2,
                                                 kSpineSections, kSpineTargetAuto, 1};
    static constexpr uint8_t kLo[kSpineDials] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0};
    const int cur = spine_dial_[dial];
    int v = turn ? cur + a : a;
    v = clamp_i(v, kLo[dial], kHi[dial]);
    if (v == cur) return;
    spine_dial_[dial] = uint8_t(v);
    if (spine_cand_ && (dial == kSpineDialTarget || dial == kSpineDialSections)) {
        // another block or length: what the candidate wrote goes back, the block is found again
        spine_restore_all();
        spine_->orig_valid = 0;
        const int sections = clamp_i(spine_dial_[kSpineDialSections], 1, kSpineSections);
        if (spine_dial_[kSpineDialTarget] != kSpineTargetAuto) spine_block_ = uint8_t(clamp_i(spine_dial_[kSpineDialTarget], 0, kPatternSlots - sections));
        else if (const int b = spine_find_block(sections); b >= 0) spine_block_ = uint8_t(b);
        else spine_block_ = uint8_t(clamp_i(spine_block_, 0, kPatternSlots - sections));
    }
    if (dial == kSpineDialTo) return;
    spine_redraw();
}

void Engine::spine_command(const Command& c) {
    Project& p = *live_;
    switch (c.param) {
        case kSpineOpDial:
            spine_dial(c.step, c.a, c.b == 1);
            return;
        case kSpineOpGenerate:
            spine_generate_new(uint32_t(c.b));
            return;
        case kSpineOpKeep: spine_end(true); return;
        case kSpineOpRevert: spine_end(false); return;
        case kSpineOpPrev:
            if (!spine_cand_ || spine_->nhist == 0) {
                toast("GEN: no previous generation");
                return;
            }
            spine_->score = spine_->hist[0];
            std::memmove(&spine_->hist[0], &spine_->hist[1], sizeof(SpineScore) * size_t(kSpineHistory - 1));
            spine_->nhist--;
            {   // the knobs show what it was made with
                const SpineParams& q = spine_->score.params;
                const uint8_t d[8] = {q.density, q.variation, q.brightness, q.tension, q.mutation, q.swing, q.humanize, q.space};
                std::memcpy(spine_dial_, d, 8);
                spine_dial_[kSpineDialVibe] = q.vibe;
                spine_dial_[kSpineDialProg] = q.progression;
                spine_dial_[kSpineDialBars] = uint8_t(q.section_bars == 1 ? 0 : q.section_bars == 2 ? 1 : 2);
                spine_dial_[kSpineDialSections] = q.sections;
            }
            spine_write_all();
            toast("GEN: the previous generation");
            return;
        case kSpineOpReroll:
            if (!spine_cand_) {
                toast("GEN: generate first");
                return;
            }
            if (c.step < kSpineParts) {
                if (spine_part_track_[c.step] >= p.track_count) {
                    toast("GEN: no track plays %s", spine_part_name(c.step));
                    return;
                }
                spine_reroll_part(spine_->score, c.step);
                for (int s = 0; s < spine_->score.sections; s++) spine_write_slot(s, c.step);
                used_dirty_ = true;
                edited_ = true;
                ++edit_seq_;
                ++spine_seq_;
                toast("GEN: %s again", spine_part_name(c.step));
            }
            return;
        case kSpineOpLock:
            if (c.step < kSpineParts) {
                spine_locked_ ^= uint8_t(1u << c.step);
                toast("GEN: %s %s", spine_part_name(c.step), (spine_locked_ >> c.step) & 1u ? "locked" : "free");
                ++spine_seq_;
            }
            return;
        case kSpineOpPresent:
            if (c.step < kSpineParts && c.a >= 0 && c.a < spine_->score.sections && spine_cand_) {
                spine_->score.present[c.a] ^= uint8_t(1u << c.step);
                spine_write_slot(c.a, c.step);
                used_dirty_ = true;
                edited_ = true;
                ++edit_seq_;
                ++spine_seq_;
            }
            return;
        case kSpineOpAssign:
            if (c.step >= kSpineParts) return;
            if (spine_cand_) spine_end(true);   // a candidate belongs to the tracks it was written on
            if (c.a == 1) {
                spine_assigned_ &= uint8_t(~(1u << c.step));
                toast("GEN: %s on the automatic track", spine_part_name(c.step));
            } else if (c.track < p.track_count) {
                spine_assigned_ |= uint8_t(1u << c.step);
                spine_part_track_[c.step] = c.track;
                toast("GEN: %s plays on T%d", spine_part_name(c.step), c.track + 1);
            }
            ++spine_seq_;
            return;
        default: return;
    }
}

}  // namespace kern
