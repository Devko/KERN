#include "undo.hpp"
#include "song.hpp"

#include <cstring>

namespace kern {

UndoRec& UndoRing::push(UndoKind kind) {
    // Never leave half a kit recall behind when its map ages out.
    if (depth_ == kSize && recs_[head_].kind == UndoKind::Samples) {
        --depth_;
        while (depth_ && recs_[(head_ + kSize - depth_) % kSize].kind == UndoKind::KitPads) --depth_;
    }
    UndoRec& r = recs_[head_];
    r.kind = kind;
    r.group = group_;
    r.label = label_;
    r.kit = kit_;
    r.pattern = r.track = r.stp = r.param = r.scene = 0;
    r.frame = 0;
    head_ = (head_ + 1) % kSize;
    if (depth_ < kSize) depth_++;
    redo_ = 0;
    return r;
}

void UndoRing::push_step(int pattern, int track, int step, const Step& before, const Step& after, uint64_t frame) {
    UndoRec& r = push(UndoKind::Step);
    r.pattern = uint8_t(pattern);
    r.track = uint8_t(track);
    r.stp = uint8_t(step);
    r.frame = frame;
    r.step = UndoStep{before, after};
}

void UndoRing::push_param(int track, int param, float before, float after, uint64_t frame, bool merge) {
    if (merge && depth_ > 0 && redo_ == 0) {
        UndoRec& top = recs_[(head_ + kSize - 1) % kSize];
        if (top.kind == UndoKind::Param && top.track == track && top.param == param && top.kit == kit_ &&
            frame - top.frame < kMergeFrames) {
            top.val.after = after;
            top.frame = frame;
            return;
        }
    }
    UndoRec& r = push(UndoKind::Param);
    r.track = uint8_t(track);
    r.param = uint8_t(param);
    r.frame = frame;
    r.val = UndoVal{before, after, 1, 1};
}

void UndoRing::push_scene(int scene, int track, int param, bool had_before, float before, bool has_after,
                          float after, uint64_t frame) {
    if (depth_ > 0 && redo_ == 0) {
        UndoRec& top = recs_[(head_ + kSize - 1) % kSize];
        if (top.kind == UndoKind::Scene && top.scene == scene && top.track == track && top.param == param &&
            frame - top.frame < kMergeFrames) {
            top.val.after = after;
            top.val.has_after = has_after;
            top.frame = frame;
            return;
        }
    }
    UndoRec& r = push(UndoKind::Scene);
    r.scene = uint8_t(scene);
    r.track = uint8_t(track);
    r.param = uint8_t(param);
    r.frame = frame;
    r.val = UndoVal{before, after, uint8_t(had_before), uint8_t(has_after)};
}

void UndoRing::push_track_pattern(int pattern, int track, const TrackPattern& before, const TrackPattern& after) {
    UndoRec& r = push(UndoKind::TrackPat);
    r.pattern = uint8_t(pattern);
    r.track = uint8_t(track);
    r.tp.before = before;
    r.tp.after = after;
}

namespace {

uint32_t path_hash(const char* s) {   // FNV-1a; never 0, so 0 means "no file"
    uint32_t h = 2166136261u;
    for (int i = 0; i < kSamplePathLen && s[i] != 0; i++) h = (h ^ uint8_t(s[i])) * 16777619u;
    return h != 0 ? h : 1u;
}

void samples_capture(const Project& p, const SampleMap& m, SampleMap& out) {
    out = m;
    if (out.nzones > kSampleZones) out.nzones = kSampleZones;
    for (int z = 0; z < out.nzones; z++) {
        const int i = out.zones[z].slot;
        out.zones[z].serial = i < kProjectSamples && p.sample_path[i][0] != 0 ? path_hash(p.sample_path[i]) : 0;
    }
}

void samples_restore(Project& p, Track& tr, const SampleMap& m) {
    SampleMap out{};
    for (int z = 0; z < m.nzones && z < kSampleZones; z++) {
        SampleZone zone = m.zones[z];
        const uint32_t h = zone.serial;
        zone.serial = 0;
        int i = zone.slot;
        if (h != 0 && !(i < kProjectSamples && p.sample_path[i][0] != 0 && path_hash(p.sample_path[i]) == h)) {
            for (i = 0; i < kProjectSamples; i++)
                if (p.sample_path[i][0] != 0 && path_hash(p.sample_path[i]) == h) break;
            if (i == kProjectSamples) continue;   // the file left the project: its zone goes too
            zone.slot = uint8_t(i);
        }
        out.zones[out.nzones++] = zone;
    }
    tr.smap = out;
}

}  // namespace

void UndoRing::push_samples(const Project& p, int track, const SampleMap& before, const SampleMap& after) {
    UndoRec& r = push(UndoKind::Samples);
    r.track = uint8_t(track);
    samples_capture(p, before, r.smp.before);
    samples_capture(p, after, r.smp.after);
}

void UndoRing::push_kit_pads(const Project& p, int track, bool after) {
    auto chunk = [&]() {
        auto& r = push(UndoKind::KitPads);
        r.track = uint8_t(track);
        r.pads.after = after;
        r.pads.count = 0;
        return &r.pads;
    };
    auto* out = chunk();
    auto hash = [&](int i) {
        return i < kProjectSamples && p.sample_path[i][0] ? path_hash(p.sample_path[i]) : 0u;
    };
    for (const auto& x : p.xpads) {
        if (!x.active || x.kit != kit_ || x.track != track) continue;
        if (out->count == kUndoPads) out = chunk();
        out->pads[out->count++] = {x, hash(x.program), x.lo ? hash(x.replacement) : 0u};
    }
}

// Verify both the map and every referenced path before replacing anything.
// If a path was collected, a later re-add may have put it in a different slot.
bool UndoRing::restore_kit_pads(Project& p, int first, int n, bool after) const {
    const auto& map = recs_[first];
    if (map.kind != UndoKind::Samples) return false;
    uint32_t hashes[kProjectSamples]{};
    for (int i = 0; i < kProjectSamples; ++i)
        if (p.sample_path[i][0]) hashes[i] = path_hash(p.sample_path[i]);
    auto find = [&](uint32_t h) {
        if (h) for (int i = 0; i < kProjectSamples; ++i) if (hashes[i] == h) return i;
        return -1;
    };
    const auto& m = after ? map.smp.after : map.smp.before;
    for (int i = 0; i < m.nzones; ++i) if (find(m.zones[i].serial) < 0) return false;
    auto target = [&](const XpadEdit& x) { return x.kit == map.kit && x.track == map.track; };
    int space = 0;
    for (const auto& x : p.xpads) if (!x.active || target(x)) ++space;
    for (int k = 1; k < n; ++k) {
        const auto& r = recs_[(first + k) % kSize];
        if (r.kind != UndoKind::KitPads) return false;
        if (r.pads.after != after) continue;
        if ((space -= r.pads.count) < 0) return false;
        for (int i = 0; i < r.pads.count; ++i) {
            const auto& z = r.pads.pads[i];
            if (find(z.program) < 0 || (z.edit.lo && find(z.replacement) < 0)) return false;
        }
    }
    for (auto& x : p.xpads) if (x.active && target(x)) x = {};
    int next = 0;
    for (int k = 1; k < n; ++k) {
        const auto& c = recs_[(first + k) % kSize].pads;
        if (c.after != after) continue;
        for (int i = 0; i < c.count; ++i) {
            const auto& z = c.pads[i];
            while (p.xpads[next].active) ++next;
            auto& x = p.xpads[next++];
            x = z.edit;
            x.program = uint8_t(find(z.program));
            if (x.lo) x.replacement = uint8_t(find(z.replacement));
        }
    }
    return true;
}

bool UndoRing::merge_samples(const Project& p, int track, const SampleMap& after, uint64_t frame, uint64_t window) {
    if (depth_ == 0 || redo_ != 0) return false;
    UndoRec& top = recs_[(head_ + kSize - 1) % kSize];
    if (top.kind != UndoKind::Samples || top.label != UndoLabel::RackPad || top.track != track || top.kit != kit_ ||
        frame - top.frame >= window)
        return false;
    samples_capture(p, after, top.smp.after);
    top.frame = frame;
    return true;
}

void UndoRing::mark_samples(uint64_t frame) {
    if (depth_ == 0) return;
    UndoRec& top = recs_[(head_ + kSize - 1) % kSize];
    if (top.kind == UndoKind::Samples) top.frame = frame;
}

bool UndoRing::push_samples_under_sound(const Project& p, int track, const SampleMap& before,
                                        const SampleMap& after) {
    if (depth_ == 0 || redo_ != 0) return false;
    const int top = (head_ + kSize - 1) % kSize;
    if (recs_[top].kind != UndoKind::Sound || recs_[top].label != UndoLabel::Preset || recs_[top].track != track)
        return false;
    const UndoRec sound = recs_[top];
    const uint16_t g = group_;
    const UndoLabel l = label_;
    group_ = sound.group;   // the Samples record takes the Sound record's group and label
    label_ = sound.label;
    push_samples(p, track, before, after);
    group_ = g;
    label_ = l;
    const int now = (head_ + kSize - 1) % kSize;   // the Samples record: swap it under the Sound one
    recs_[top] = recs_[now];
    recs_[now] = sound;
    return true;
}

void UndoRing::push_motion(int pattern, int lane, const MotionLaneData& before, const MotionLaneData& after) {
    UndoRec& r = push(UndoKind::Motion);
    r.pattern = uint8_t(pattern);
    r.param = uint8_t(lane);
    r.mot.before = before;
    r.mot.after = after;
}

void UndoRing::push_auto(int target, const AutoLane& before, const AutoLane& after) {
    UndoRec& r = push(UndoKind::Auto);
    r.param = uint8_t(target);
    r.aut.before = before;
    r.aut.after = after;
}

void sound_capture(const Track& t, SoundState& out) {
    std::memset(&out, 0, sizeof out);
    out.machine = t.machine;
    out.nvoice = t.nvoice;
    std::memcpy(out.voice, t.voice, sizeof out.voice);
    std::memcpy(out.preset, t.preset, sizeof out.preset);
    std::memcpy(out.params, t.params, sizeof out.params);
    std::memcpy(out.fx, t.fx, sizeof out.fx);
}

void sound_restore(Track& t, const SoundState& s) {
    t.machine = s.machine;
    t.nvoice = s.nvoice;
    std::memcpy(t.voice, s.voice, sizeof t.voice);
    std::memcpy(t.preset, s.preset, sizeof t.preset);
    std::memcpy(t.params, s.params, sizeof t.params);
    std::memcpy(t.fx, s.fx, sizeof t.fx);
}

void UndoRing::push_sound(int track, const SoundState& before, const SoundState& after) {
    UndoRec& r = push(UndoKind::Sound);
    r.track = uint8_t(track);
    r.snd.before = before;
    r.snd.after = after;
}

bool UndoRing::merge_sound(int track, const SoundState& after, uint64_t frame, uint64_t window) {
    if (depth_ == 0 || redo_ != 0) return false;
    UndoRec& top = recs_[(head_ + kSize - 1) % kSize];
    if (top.kind != UndoKind::Sound || top.label != UndoLabel::Preset || top.track != track || top.kit != kit_ ||
        frame - top.frame >= window)
        return false;
    top.snd.after = after;
    top.frame = frame;
    return true;
}

void UndoRing::mark_sound(uint64_t frame) {
    if (depth_ == 0) return;
    UndoRec& top = recs_[(head_ + kSize - 1) % kSize];
    if (top.kind == UndoKind::Sound) top.frame = frame;
}

bool UndoRing::drop_sound(int track, SoundState* before) {
    if (depth_ == 0 || redo_ != 0) return false;
    const int i = (head_ + kSize - 1) % kSize;
    const UndoRec& top = recs_[i];
    if (top.kind != UndoKind::Sound || top.label != UndoLabel::Preset || top.track != track || top.kit != kit_)
        return false;
    // A group of one record (a load is): dropping it leaves the group below whole.
    if (depth_ > 1 && recs_[(head_ + kSize - 2) % kSize].group == top.group) return false;
    if (before) *before = top.snd.before;
    head_ = i;
    depth_--;
    return true;
}

void scene_track_read(const Scene& s, int t, SceneTrack& out) {
    std::memset(&out, 0, sizeof out);
    out.mask = s.mask[t];
    out.machine = s.machine[t];
    for (int i = 0; i < kTrackParams; i++) out.value[i] = s.value[t][i];
    out.fx_mask = s.fx_mask[t];
    std::memcpy(out.fx_type, s.fx_type[t], sizeof out.fx_type);
    std::memcpy(out.fx_val, s.fx_val[t], sizeof out.fx_val);
}

void scene_track_write(Scene& s, int t, const SceneTrack& in) {
    s.mask[t] = in.mask;
    s.machine[t] = in.machine;
    for (int i = 0; i < kTrackParams; i++) s.value[t][i] = in.value[i];
    s.fx_mask[t] = in.fx_mask;
    std::memcpy(s.fx_type[t], in.fx_type, sizeof in.fx_type);
    std::memcpy(s.fx_val[t], in.fx_val, sizeof in.fx_val);
}

void UndoRing::push_scene_track(int scene, int track, const SceneTrack& before, const SceneTrack& after) {
    UndoRec& r = push(UndoKind::SceneTrack);
    r.scene = uint8_t(scene);
    r.track = uint8_t(track);
    r.sct = UndoSceneTrack{before, after};
}

void UndoRing::push_chain(const ChainState& before, const ChainState& after) {
    UndoRec& r = push(UndoKind::Chain);
    r.track = 255;
    r.chn = UndoChain{before, after};
}

bool UndoRing::merge_chain(const ChainState& after, uint64_t frame, uint64_t window) {
    if (depth_ == 0 || redo_ != 0) return false;
    UndoRec& top = recs_[(head_ + kSize - 1) % kSize];
    if (top.kind != UndoKind::Chain || top.label != UndoLabel::Section || top.group != group_ ||
        frame - top.frame >= window)
        return false;
    top.chn.after = after;
    top.frame = frame;
    return true;
}

void UndoRing::mark_chain(uint64_t frame) {
    if (depth_ == 0) return;
    UndoRec& top = recs_[(head_ + kSize - 1) % kSize];
    if (top.kind == UndoKind::Chain) top.frame = frame;
}

void UndoRing::push_kit(int bank, const uint8_t* before, const uint8_t* after, uint64_t frame) {
    if (depth_ > 0 && redo_ == 0) {
        UndoRec& top = recs_[(head_ + kSize - 1) % kSize];
        if (top.kind == UndoKind::Kit && top.pattern == bank * kPatternsPerBank && frame - top.frame < kMergeFrames) {
            std::memcpy(top.kits.after, after, kKitBanks);
            top.frame = frame;
            return;
        }
    }
    begin_group(UndoLabel::Kit);
    UndoRec& r = push(UndoKind::Kit);
    r.track = 255;
    r.pattern = uint8_t(bank * kPatternsPerBank);
    r.frame = frame;
    std::memcpy(r.kits.before, before, kKitBanks);
    std::memcpy(r.kits.after, after, kKitBanks);
}

void UndoRing::push_follow(int pattern, int track, uint8_t before, uint8_t after, uint64_t frame, bool in_group) {
    if (!in_group && depth_ > 0 && redo_ == 0) {
        UndoRec& top = recs_[(head_ + kSize - 1) % kSize];
        if (top.kind == UndoKind::Follow && top.pattern == pattern && top.track == track &&
            frame - top.frame < kMergeFrames) {
            top.fol.after = after;
            top.frame = frame;
            return;
        }
    }
    if (!in_group) begin_group(UndoLabel::Follow);
    UndoRec& r = push(UndoKind::Follow);
    r.pattern = uint8_t(pattern);
    r.track = uint8_t(track);
    r.frame = frame;
    r.fol.before = before;
    r.fol.after = after;
}

void UndoRing::push_fx(int what, int track, int group, const uint8_t* before, const uint8_t* after, int n,
                       uint64_t frame) {
    if (n <= 0 || n > 16 || std::memcmp(before, after, size_t(n)) == 0) return;
    if (depth_ > 0 && redo_ == 0) {
        UndoRec& top = recs_[(head_ + kSize - 1) % kSize];
        if (top.kind == UndoKind::Fx && top.param == what && top.track == track && top.scene == group &&
            frame - top.frame < kMergeFrames) {
            std::memcpy(top.fx.after, after, size_t(n));
            top.frame = frame;
            return;
        }
    }
    begin_group(what == kUndoFxMastering ? UndoLabel::Mastering : UndoLabel::Fx);
    UndoRec& r = push(UndoKind::Fx);
    r.param = uint8_t(what);
    r.track = uint8_t(track);
    r.scene = uint8_t(group);
    r.frame = frame;
    r.fx.n = uint8_t(n);
    std::memcpy(r.fx.before, before, size_t(n));
    std::memcpy(r.fx.after, after, size_t(n));
}

void UndoRing::push_tempo(float before, float after, uint64_t frame, uint64_t window) {
    if (depth_ > 0 && redo_ == 0) {
        UndoRec& top = recs_[(head_ + kSize - 1) % kSize];
        if (top.kind == UndoKind::Tempo && frame - top.frame < window) {
            top.val.after = after;
            top.frame = frame;
            return;
        }
    }
    if (after == before) return;
    begin_group(UndoLabel::Tempo);
    UndoRec& r = push(UndoKind::Tempo);
    r.track = 255;
    r.frame = frame;
    r.val = UndoVal{before, after, 1, 1};
}

bool UndoRing::merge_step(int pattern, int track, int step, const Step& after, uint64_t frame) {
    if (depth_ == 0 || redo_ != 0) return false;
    UndoRec& top = recs_[(head_ + kSize - 1) % kSize];
    if (top.kind != UndoKind::Step || top.pattern != pattern || top.track != track || top.stp != step ||
        frame - top.frame >= kMergeFrames)
        return false;
    top.step.after = after;
    top.frame = frame;
    return true;
}

void UndoRing::push_step_turn(uint32_t key, int pattern, int track, int step, const Step& before,
                              const Step& after, uint64_t frame) {
    const bool open = depth_ > 0 && redo_ == 0 && key == turn_key_ && top_group() == turn_group_ &&
                      frame - turn_frame_ < kMergeFrames;
    if (open) {
        for (int k = 0; k < depth_; k++) {
            UndoRec& r = recs_[(head_ + kSize - 1 - k) % kSize];
            if (r.group != turn_group_) break;
            if (r.kind == UndoKind::Step && r.pattern == pattern && r.track == track && r.stp == step) {
                r.step.after = after;
                r.frame = frame;
                turn_frame_ = frame;
                return;
            }
        }
    } else {
        begin_group((key >> 16) == uint32_t(kTurnLock) ? UndoLabel::Lock : UndoLabel::StepField);
        turn_key_ = key;
        turn_group_ = group_;
    }
    push_step(pattern, track, step, before, after, frame);
    recs_[(head_ + kSize - 1) % kSize].group = turn_group_;   // joins the gesture's group
    turn_frame_ = frame;
}

bool UndoRing::merge_length(int pattern, int track, const TrackPattern& after, uint64_t frame) {
    if (depth_ == 0 || redo_ != 0) return false;
    UndoRec& top = recs_[(head_ + kSize - 1) % kSize];
    if (top.kind != UndoKind::TrackPat || top.param != kLengthMark || top.pattern != pattern ||
        top.track != track || frame - top.frame >= kMergeFrames)
        return false;
    top.tp.after = after;
    top.frame = frame;
    return true;
}

void UndoRing::mark_length(uint64_t frame) {
    if (depth_ == 0) return;
    UndoRec& top = recs_[(head_ + kSize - 1) % kSize];
    if (top.kind != UndoKind::TrackPat) return;
    top.param = kLengthMark;
    top.frame = frame;
}

void UndoRing::apply(Project& p, const UndoRec& r, bool fwd) {
    switch (r.kind) {
        case UndoKind::Step: {
            const Step& v = fwd ? r.step.after : r.step.before;
            // An empty step on a page never taken stays without one.
            if (!v.empty() || !step_get(p, r.pattern, r.track, r.stp).empty()) step_at(p, r.pattern, r.track, r.stp) = v;
            break;
        }
        case UndoKind::Param:
            kit_track(p, r.kit, r.track).params[r.param] = fwd ? r.val.after : r.val.before;
            break;
        case UndoKind::Scene: {
            const bool has = fwd ? r.val.has_after : r.val.had_before;
            Scene& sc = p.scenes[r.scene];
            if (addr_is_fx(r.param)) {   // FX4b: an insert's parameter, a byte, for the type the slot holds now
                const int bit = r.param - kFxAddrBase;
                if (has) {
                    sc.fx_mask[r.track] = uint16_t(sc.fx_mask[r.track] | (1u << bit));
                    sc.fx_val[r.track][bit] = fx_value_byte(fwd ? r.val.after : r.val.before);
                    sc.fx_type[r.track][fx_addr_slot(r.param)] = kit_track(p, r.kit, r.track).fx[fx_addr_slot(r.param)].type;
                } else {
                    sc.fx_mask[r.track] = uint16_t(sc.fx_mask[r.track] & ~(1u << bit));
                }
            } else if (has) {
                sc.mask[r.track] |= 1u << r.param;
                sc.value[r.track][r.param] = fwd ? r.val.after : r.val.before;
            } else {
                sc.mask[r.track] &= ~(1u << r.param);
            }
            break;
        }
        case UndoKind::TrackPat:
            track_put(p, r.pattern, r.track, fwd ? r.tp.after : r.tp.before);
            break;
        case UndoKind::Sound: {
            sound_restore(kit_track(p, r.kit, r.track), fwd ? r.snd.after : r.snd.before);
            break;
        }
        case UndoKind::SceneTrack: {
            const SceneTrack& st = fwd ? r.sct.after : r.sct.before;
            scene_track_write(p.scenes[r.scene], r.track, st);
            break;
        }
        case UndoKind::Chain: {
            const ChainState& c = fwd ? r.chn.after : r.chn.before;
            p.chain_len = c.len;
            for (int i = 0; i < kChainLen; i++) p.chain[i] = c.slots[i];
            for (int i = 0; i < kChainLen; i++) p.section[i] = c.sections[i];
            break;
        }
        case UndoKind::Tempo:
            p.bpm = fwd ? r.val.after : r.val.before;
            break;
        case UndoKind::Motion:
            motion_lane_put(p, r.pattern, r.param, fwd ? r.mot.after : r.mot.before);
            break;
        case UndoKind::KitPads: break;   // applied together before moving the ring
        case UndoKind::Samples:
            samples_restore(p, kit_track(p, r.kit, r.track), fwd ? r.smp.after : r.smp.before);
            break;
        case UndoKind::Kit:
            std::memcpy(p.bank_kit, fwd ? r.kits.after : r.kits.before, kKitBanks);
            break;
        case UndoKind::Auto:
            auto_lane_put(p.song_auto, r.param, fwd ? r.aut.after : r.aut.before);
            break;
        case UndoKind::Follow:
            p.patterns[r.pattern].tracks[r.track].follow = fwd ? r.fol.after : r.fol.before;
            break;
        case UndoKind::Fx: {   // FX4b
            const uint8_t* v = fwd ? r.fx.after : r.fx.before;
            if (r.param == kUndoFxMastering) {
                std::memcpy(p.mastering, v, 8);
                std::memcpy(p.sidechain, v + 8, 8);
            } else if (r.param == kUndoFxChoke) {
                if (r.track < kMaxTracks) p.choke_group[r.track] = v[0];
            } else if (r.param == kUndoFxGroup) {
                if (r.scene >= 1 && r.scene <= kGroups) {
                    p.group[r.scene - 1].level = v[0];
                    p.group[r.scene - 1].mute = v[1];
                }
            } else if (r.param == kUndoFxGroupOf) {
                if (r.track < kMaxTracks) p.track_group[r.track] = v[0] <= kGroups ? v[0] : 0;
            } else {
                mach::FxSlot* s = nullptr;
                if (r.param < 2) s = &kit_track(p, r.kit, r.track).fx[r.param];
                else if (r.param < 6) s = &p.fx_return[r.param - 2];
                else if (r.param < 8) s = &p.fx_master[r.param - 6];
                else if (r.param < 10 && r.scene >= 1 && r.scene <= kGroups) s = &p.group[r.scene - 1].fx[r.param - 8];
                if (s != nullptr && r.fx.n == sizeof(mach::FxSlot)) std::memcpy(s, v, sizeof(mach::FxSlot));
            }
            break;
        }
        case UndoKind::None: break;
    }
}

namespace {
void fill_info(UndoInfo* info, const UndoRec& r, bool fwd, int records) {
    if (info == nullptr) return;
    info->label = r.label;
    info->kind = r.kind;
    info->pattern = r.pattern;
    info->track = r.track;
    info->stp = r.stp;
    info->param = r.param;
    info->scene = r.scene;
    info->records = records;
    info->value = (r.kind == UndoKind::Param || r.kind == UndoKind::Scene || r.kind == UndoKind::Tempo)
                      ? (fwd ? r.val.after : r.val.before) : 0.0f;
}
}  // namespace

uint16_t UndoRing::top_group() const {
    return depth_ > 0 ? recs_[(head_ + kSize - 1) % kSize].group : uint16_t(0);
}

UndoRec* UndoRing::group_track_pattern(uint16_t group, int pattern, int track) {
    for (int k = 0; k < depth_; k++) {
        UndoRec& r = recs_[(head_ + kSize - 1 - k) % kSize];
        if (r.group != group) break;
        if (r.kind == UndoKind::TrackPat && r.pattern == pattern && r.track == track) return &r;
    }
    return nullptr;
}

UndoRec* UndoRing::group_auto(uint16_t group, int target) {
    for (int k = 0; k < depth_; k++) {
        UndoRec& r = recs_[(head_ + kSize - 1 - k) % kSize];
        if (r.group != group) break;
        if (r.kind == UndoKind::Auto && r.param == target) return &r;
    }
    return nullptr;
}

UndoRec* UndoRing::group_motion(uint16_t group, int pattern, int lane) {
    for (int k = 0; k < depth_; k++) {
        UndoRec& r = recs_[(head_ + kSize - 1 - k) % kSize];
        if (r.group != group) break;
        if (r.kind == UndoKind::Motion && r.pattern == pattern && r.param == lane) return &r;
    }
    return nullptr;
}

int UndoRing::depth() const {
    int n = 0;
    for (int k = 0, prev = -1; k < depth_; k++) {
        const int g = recs_[(head_ + kSize - 1 - k) % kSize].group;
        if (g != prev) n++;
        prev = g;
    }
    return n;
}

int UndoRing::redo_depth() const {
    int n = 0;
    for (int k = 0, prev = -1; k < redo_; k++) {
        const int g = recs_[(head_ + k) % kSize].group;
        if (g != prev) n++;
        prev = g;
    }
    return n;
}

bool UndoRing::undo(Project& p, int& touched_track, UndoInfo* info) {
    if (depth_ == 0) return false;
    const uint16_t g = recs_[(head_ + kSize - 1) % kSize].group;
    const UndoRec& newest = recs_[(head_ + kSize - 1) % kSize];
    int n = 0;
    for (int k = 0; k < depth_ && recs_[(head_ + kSize - 1 - k) % kSize].group == g; k++) n++;
    fill_info(info, newest, false, n);
    if (newest.kind == UndoKind::KitPads && !restore_kit_pads(p, (head_ + kSize - n) % kSize, n, false)) return false;
    while (depth_ > 0) {
        const int i = (head_ + kSize - 1) % kSize;
        if (recs_[i].group != g) break;
        apply(p, recs_[i], false);
        touched_track = recs_[i].track;
        head_ = i;
        depth_--;
        redo_++;
    }
    return true;
}

bool UndoRing::redo(Project& p, int& touched_track, UndoInfo* info) {
    if (redo_ == 0) return false;
    const uint16_t g = recs_[head_].group;
    int n = 0;
    for (int k = 0; k < redo_ && recs_[(head_ + k) % kSize].group == g; k++) n++;
    fill_info(info, recs_[(head_ + n - 1) % kSize], true, n);   // the group's newest record
    if (recs_[(head_ + n - 1) % kSize].kind == UndoKind::KitPads && !restore_kit_pads(p, head_, n, true)) return false;
    while (redo_ > 0 && recs_[head_].group == g) {
        apply(p, recs_[head_], true);
        touched_track = recs_[head_].track;
        head_ = (head_ + 1) % kSize;
        depth_++;
        redo_--;
    }
    return true;
}

}  // namespace kern
