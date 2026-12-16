// KERN: the SAMPLER's samples on the audio thread (docs/concept/15-sampler.md SP6): the folder list
// copied from the storage thread, the commands, the zones an assign loaded put into the project,
// and the view. Nothing allocates or touches a file: the storage thread reads and loads
// (storage_samples.cpp) and hands back bank slots.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "../core/presets.hpp"
#include "../core/project_samples.hpp"
#include "../core/sample_edit.hpp"
#include "../core/undo.hpp"
#include "../core/machines.hpp"
#include "../machines/loop.hpp"
#include "../machines/sampler.hpp"
#include "engine.hpp"
#include "machine_bank.hpp"
#include "samples.hpp"
#include "track_rt.hpp"

namespace kern {

namespace {

const char* base_name(const char* path) {
    const char* b = std::strrchr(path, '/');
    return b ? b + 1 : path;
}

// A track whose machine plays its sample map (kMachSampleMap): SAMPLER, LOOP, GRAIN.
bool plays_samples(const Project& p, int t) {
    return t >= 0 && t < p.track_count && machine_has(MachineId(p.tracks[t].machine), kMachSampleMap);
}

}  // namespace

void Engine::sample_poll() {
    if (!sample_scanned_) {   // the top of Samples/, once, so the list is there when it is opened
        StorageRequest r{};
        r.op = StorageOp::SampleScan;
        r.flag = 3;
        sample_scanned_ = to_samples.push(r);
    }
    const uint32_t ver = sample_list.version();
    if (ver != slist_seen_ && sample_list.read(*slist_tmp_, 4)) {
        SampleListData* t = slist_;
        slist_ = slist_tmp_;
        slist_tmp_ = t;
        slist_seen_ = ver;
        if (slist_->filter && !slist_->scanning && (slist_->unsupported || slist_->overlong) &&
            (t->scanning || !t->filter))
            toast("%u NOT SUPPORTED / %u paths too long", unsigned(slist_->unsupported), unsigned(slist_->overlong));
    }
    SampleResult r;
    while (from_samples.pop(r)) sample_result(r);
    // The audition played out: its file is unloaded (unless assigned meanwhile).
    if (aud_state_ == 2 && !bank_->audition_active()) {
        aud_state_ = 0;
        aud_entry_ = -1;
        aud_end_due_ = true;
    }
    if (aud_end_due_) {
        StorageRequest q{};
        q.op = StorageOp::SampleAudition;
        q.flag = 0;
        aud_end_due_ = !to_samples.push(q);   // full: again next block
    }
    // The storage side must never inspect the live project. A snapshot only
    // acknowledges acquisitions after the corresponding replies are consumed.
    // Keep every named slot (including undo candidates), not just sounding zones.
    auto& store = bank_->samples();
    if (store.retention_requested() && !storage_busy_ && !sample_busy_ && !kit_busy_ &&
        pl_state_ != 1 && rs_phase_ != 3 && aud_state_ != 1 && !(hear_.track >= 0 && !hear_.serial)) {
        SampleUse keep{};
        auto include = [&](const Project& p) {
            for (int i = 0; i < kProjectSamples; ++i)
                if (p.sample_serial[i]) keep.set(p.sample_slot[i]);
        };
        include(*live_);
        if (alt_ || pq_state_ >= 2) include(*storage_);
        if (pl_state_ == 2 || (pl_state_ == 4 && sl_alt_)) include(*preload_);
        if (hear_.track >= 0 && hear_.serial) keep.set(hear_.slot);
        if (pending_sound_.ready)
            for (int z = 0; z < pending_sound_.result.n && z < kSampleZones; ++z)
                keep.set(pending_sound_.result.z[z].slot);
        store.publish_retained(keep);
    }
}

void Engine::sample_target_set(int t) {
    const auto& tr = live_->tracks[t];
    sample_target_ = {sample_project_, t, live_->kit_live, int(tr.machine), tr.smap};
}

bool Engine::sample_target_matches(const SampleTarget& target, int t) const {
    if (target.project != sample_project_ || target.kit != live_->kit_live ||
        target.track != t || t < 0 || t >= live_->track_count) return false;
    const auto& tr = live_->tracks[t];
    return target.machine == int(tr.machine) && !std::memcmp(&target.map, &tr.smap, sizeof target.map);
}

void Engine::sample_command(const Command& c) {
    Project& p = *live_;
    switch (c.type) {
        case Cmd::SampleBrowse: {
            StorageRequest r{};
            r.op = StorageOp::SampleScan;
            r.flag = uint8_t(c.a >= 0 && c.a <= 13 ? c.a : 0);
            r.index = c.param;
            r.gen = uint32_t(c.b);
            if (!to_samples.push(r)) toast("Storage busy, try again");
            return;
        }
        case Cmd::SampleAssign: {
            const int t = c.track;
            if (t >= p.track_count) return;
            if (!plays_samples(p, t)) {
                toast("%s takes no samples", track_shown(p, t).s);
                return;
            }
            if (sample_busy_ || kit_busy_) {
                toast("Still loading samples");
                return;
            }
            if (uint32_t(c.b) != slist_->gen || c.param < 0 || c.param >= slist_->count) {
                toast("List changed, try again");
                return;
            }
            if ((slist_->e[c.param].flags & kSampleEntryKit) &&
                (MachineId(p.tracks[t].machine) != MachineId::Sampler || c.a >= 0)) {
                toast("Kit: assign to SAMPLER track");
                return;
            }
            // LOOP plays zone 1 (17, kMachOneSample): a file onto it, not a folder, not a second zone.
            if (machine_has(MachineId(p.tracks[t].machine), kMachOneSample) &&
                ((slist_->e[c.param].flags & kSampleEntryDir) || (c.a > 0 && c.a < kSampleZones))) {
                toast("%s plays one file: pick a file", machine_name(MachineId(p.tracks[t].machine)));
                return;
            }
            StorageRequest r{};
            r.op = StorageOp::SampleAssign;
            r.slot = uint8_t(t);
            r.index = c.param;
            r.gen = uint32_t(c.b);
            r.flag = uint8_t(c.a < 0 || c.a >= kSampleZones ? 0 : c.a + 1);
            if (!to_samples.push(r)) {
                toast("Storage busy, try again");
                return;
            }
            sample_target_set(t);
            if (slist_->filter && playing_ && c.step == 1 && c.a < 0) {
                pending_sound_.waiting = true;
                pending_sound_.cancelled = false;
                pending_sound_.track = t;
                pending_sound_.kit = p.kit_live;
            }
            sample_busy_ = true;
            return;
        }
        case Cmd::SampleDelete:
        case Cmd::SampleRename: {   // WG1: a file of the browsed folder to Trash, or under a new name
            const bool ren = c.type == Cmd::SampleRename;
            if (sample_busy_ || sample_file_busy_) { toast("Storage busy, try again"); return; }
            if (uint32_t(c.b) != slist_->gen || c.param < 0 || c.param >= slist_->count) { toast("List changed, try again"); return; }
            const SampleEntry& en = slist_->e[c.param];
            if (en.flags & kSampleEntryDir) { toast("Folders stay: only files %s", ren ? "are renamed" : "are deleted"); return; }
            if (en.flags & kSampleEntryReadOnly) { toast("Expansion is read-only"); return; }
            char full[kSampleDirLen + kSampleEntryLen + 2];
            std::snprintf(full, sizeof full, "%s%s%s", slist_->dir, slist_->dir[0] ? "/" : "", en.name);
            for (int i = 0; i < kProjectSamples; i++)
                if (p.sample_path[i][0] && project_sample_used(p, i) && std::strcmp(p.sample_path[i], full) == 0) {
                    toast("%.24s is in use: CLEAR ZONES first", en.name);
                    return;
                }
            StorageRequest r{};
            r.op = ren ? StorageOp::SampleRename : StorageOp::SampleDelete;
            r.index = c.param;
            r.gen = uint32_t(c.b);
            if (ren) {
                if (!preset_name_valid(preset_staged_)) { toast("Name not allowed"); return; }
                std::memcpy(r.name, preset_staged_, sizeof preset_staged_);
            }
            if (!to_samples.push(r)) { toast("Storage busy, try again"); return; }
            sample_file_busy_ = true;
            return;
        }
        case Cmd::SampleClear: {
            const int t = c.track;
            if (t >= p.track_count || p.tracks[t].smap.nzones == 0) return;
            const SampleMap before = p.tracks[t].smap;
            p.tracks[t].smap = SampleMap{};
            undo_->begin_group(UndoLabel::SampleClear);
            undo_->push_samples(p, t, before, p.tracks[t].smap);
            edited_ = true;
            ++edit_seq_;
            toast("%s: no samples", track_shown(p, t).s);
            return;
        }
        case Cmd::RackPad: {
            const int t = c.track;
            if (t >= p.track_count || MachineId(p.tracks[t].machine) != MachineId::Rack) return;
            const SampleMap before = p.tracks[t].smap;
            SampleMap m = before;
            const int zi = sample_zone_pad(m, c.param);
            if (zi < 0) return;   // no sample on that pad
            SampleZone& z = m.zones[zi];
            if (c.a == 0 || c.a == 1) {
                const int cur = pad_field_get(z, c.step);
                if (!pad_field_set(z, c.step, c.a == 1 ? cur + int(c.b) : int(c.b))) return;
            } else if (c.a == 2) {
                z.pad = PadVoice{};
            } else if (c.a == 3) {
                for (int k = zi; k + 1 < m.nzones; k++) m.zones[k] = m.zones[k + 1];
                m.zones[--m.nzones] = kZoneDefault;
            } else {
                return;
            }
            if (std::memcmp(&m, &before, sizeof m) == 0) return;   // nothing moved (a field at its end)
            p.tracks[t].smap = m;
            // The same field of the same pad turned again within kRackGesture is the same undo step.
            const bool again = c.a < 2 && t == rack_last_track_ && c.param == rack_last_note_ && c.step == rack_last_field_;
            if (!(again && undo_->merge_samples(p, t, m, frame_, kRackGesture))) {
                undo_->begin_group(UndoLabel::RackPad);
                undo_->push_samples(p, t, before, m);
                undo_->mark_samples(frame_);
            }
            rack_last_track_ = c.a < 2 ? t : -1;
            rack_last_note_ = c.param;
            rack_last_field_ = c.step;
            edited_ = true;
            ++edit_seq_;
            resolve_dirty();
            return;
        }
        case Cmd::RackSplit: rack_split(c); return;
        case Cmd::SampleAudition: {
            if (c.a == 0) {
                if (aud_state_ == 0) return;
                aud_seq_++;   // a load still out is stale now
                bank_->audition_stop();
                aud_state_ = 0;
                aud_entry_ = -1;
                aud_end_due_ = true;
                return;
            }
            if (uint32_t(c.b) != slist_->gen || c.param < 0 || c.param >= slist_->count) {
                toast("List changed, try again");
                return;
            }
            if (slist_->e[c.param].flags & (kSampleEntryDir | kSampleEntryKit)) return;
            StorageRequest r{};
            r.op = StorageOp::SampleAudition;
            r.flag = 1;
            r.slot = uint8_t(aud_seq_ + 1);
            r.index = c.param;
            r.gen = uint32_t(c.b);
            if (!to_samples.push(r)) {
                toast("Storage busy, try again");
                return;
            }
            aud_seq_++;
            aud_state_ = 1;
            aud_entry_ = int16_t(c.param);
            aud_end_due_ = false;   // this request ends the last audition itself
            return;
        }
        default: return;
    }
}

void Engine::sample_result(const SampleResult& r) {
    if (r.audition == 7 || r.audition == 8) { xp_kit_result(r); return; }
    if (r.audition == 6) { xp_result(r); return; }
    if (r.audition == 0 && r.zone == 126) {
        xp_result(r);
        bank_->samples().preview_release_deferred();
        preset_samples_send();
        return;
    }
    if (r.audition == 4 || r.audition == 5) {   // WG1: a file deleted (4) or renamed (5)
        sample_file_busy_ = false;
        if (r.ok) toast(r.audition == 4 ? "%.24s moved to Trash" : "Renamed to %.24s", r.what);
        else if (r.err == 255) toast("List changed, try again");
        else if (r.err == 2) toast("A file named %.24s exists", r.what);
        else toast("Card error: %.24s not %s", r.what, r.audition == 4 ? "deleted" : "renamed");
        return;
    }
    if (r.audition == 2) {   // a RESAMPLE take (resample.cpp)
        resample_result(r);
        return;
    }
    if (r.audition == 3) {   // a SAMPLE EDIT's answer (sample_edit.cpp)
        bank_->samples().preview_release_deferred();
        sample_edit_result(r);
        return;
    }
    if (r.audition) {
        if (r.track != aud_seq_ || aud_state_ != 1) return;   // stopped or replaced meanwhile
        if (!r.ok) {
            aud_state_ = 0;
            aud_entry_ = -1;
            if (r.err == 255) toast("List changed, try again");
            else toast("%.24s: %s", r.what, sample_load_text(SampleLoad(r.err)));
            return;
        }
        bank_->audition_play(r.z[0].slot, r.z[0].serial);
        aud_state_ = 2;
        return;
    }
    sample_busy_ = false;
    bank_->samples().preview_release_deferred(); // the storage job finished before publishing this answer
    auto& q = pending_sound_;
    if (!r.preset && !sample_target_matches(sample_target_, r.track)) {
        q.waiting = false;
        toast("Sample target changed");
    } else if (q.waiting && !r.preset) {
        q.waiting = false;
        if (!q.cancelled && q.track == live_->selected && q.kit == live_->kit_live) {
            if (playing_ && r.ok) {
                q.target = sample_target_;
                q.result = r;
                q.due = (std::floor(song_ticks_ / bar_ticks()) + 1.) * bar_ticks();
                q.ready = true;
                toast("Sound queued for next bar");
            } else sample_result_assign(r);
        }
    } else sample_result_assign(r);
    preset_samples_send();   // one that waited for this answer
}

// RK6: a pad and its steps to a track of its own (55 section 7). The new track is a RACK holding that one pad, with the
// rack's knobs, voice and name copied (not its inserts: they cost, and a copy would double them); the pad's note stays
// the same, so the moved steps play it as they did. One undo step.
void Engine::rack_split(const Command& c) {
    Project& p = *live_;
    const int t = c.track, note = c.param;
    if (t >= p.track_count || MachineId(p.tracks[t].machine) != MachineId::Rack) return;
    const int zi = sample_zone_pad(p.tracks[t].smap, note);
    if (zi < 0) {
        toast("No sample on that pad");
        return;
    }
    auto free_track = [&](int d) {
        if (d == t || d < 0 || d >= p.track_count || p.tracks[d].smap.nzones > 0) return false;
        for (int pat = 0; pat < kPatternSlots; pat++)
            if (!track_empty(p, pat, d)) return false;
        return true;
    };
    int dst = c.a;
    if (dst < 0) {
        for (int k = 1; k < p.track_count && dst < 0; k++)
            if (free_track((t + k) % p.track_count)) dst = (t + k) % p.track_count;
        if (dst < 0) {
            toast("No free track to split to");
            return;
        }
    } else if (!free_track(dst)) {
        toast("Track %d is in use", dst + 1);
        return;
    }
    // The steps first: how many patterns hold the pad (the undo ring holds 256 records, two a pattern).
    int hit[kPatternSlots], nhit = 0;
    for (int pat = 0; pat < kPatternSlots; pat++) {
        TrackPattern* tp = &tp_scratch_;
        track_get(p, pat, t, *tp);
        for (const Step& s : tp->steps)
            if (s.trig() && step_has_note(s, note)) { hit[nhit++] = pat; break; }
    }
    if (nhit > 60) {
        toast("The pad is in %d patterns: too many for one undo", nhit);
        return;
    }
    undo_->begin_group(UndoLabel::RackSplit);
    // The new track's sound: a rack like this one, the same knobs and voice.
    Track& d = p.tracks[dst];
    SoundState sb, sa;
    sound_capture(d, sb);
    SoundState src;
    sound_capture(p.tracks[t], src);
    sa = src;
    for (mach::FxSlot& f : sa.fx) f = mach::FxSlot{};
    sound_restore(d, sa);
    undo_->push_sound(dst, sb, sa);
    // The pad's zone: out of the rack, alone on the new track.
    const SampleMap sbefore = p.tracks[t].smap, dbefore = d.smap;
    SampleMap sm = sbefore, dm{};
    dm.zones[0] = sm.zones[zi];
    dm.nzones = 1;
    for (int k = zi; k + 1 < sm.nzones; k++) sm.zones[k] = sm.zones[k + 1];
    sm.zones[--sm.nzones] = kZoneDefault;
    p.tracks[t].smap = sm;
    d.smap = dm;
    undo_->push_samples(p, t, sbefore, sm);
    undo_->push_samples(p, dst, dbefore, dm);
    // The steps, pattern by pattern.
    TrackPattern from, to, from_before, to_before;
    for (int h = 0; h < nhit; h++) {
        const int pat = hit[h];
        track_get(p, pat, t, from);
        track_get(p, pat, dst, to);
        from_before = from;
        to_before = to;
        to.length = from.length;
        to.speed = from.speed;
        to.mode = from.mode;
        for (int s = 0; s < kTrackSteps; s++) {
            Step& f = from.steps[s];
            if (!f.trig() || !step_has_note(f, note)) continue;
            Step n = f;
            step_set_notes(n, &note, 1);   // a chord of pads: this one's note only
            to.steps[s] = n;
            if (step_chord_size(f) == 0) f = Step{};   // the last pad: the trig goes with its locks
            else step_chord_edit(f, note, 2);
        }
        if (!track_put(p, pat, dst, to) || !track_put(p, pat, t, from)) pool_full_toast();
        track_get(p, pat, t, from);
        track_get(p, pat, dst, to);
        undo_->push_track_pattern(pat, t, from_before, from);
        undo_->push_track_pattern(pat, dst, to_before, to);
    }
    apply_machine(dst);
    used_dirty_ = true;
    edited_ = true;
    ++edit_seq_;
    resolve_dirty();
    toast("Pad split to track %d: UNDO restores", dst + 1);
}

// A RACK preset's pad values (PAD lines): into the pads the track has now, as part of the preset's undo step; the
// ones whose sample comes in later are applied by sample_place.
void Engine::preset_pads_now(int t) {
    Project& p = *live_;
    if (!ppad_has_ || t >= p.track_count || MachineId(p.tracks[t].machine) != MachineId::Rack) return;
    const SampleMap before = p.tracks[t].smap;
    SampleMap m = before;
    for (int n = 0; n < kRackPads; n++) {
        if (!((ppad_has_ >> n) & 1u)) continue;
        const int zi = sample_zone_pad(m, kRackFirstNote + n);
        if (zi >= 0) m.zones[zi].pad = ppad_[n];
    }
    if (std::memcmp(&m, &before, sizeof m) == 0) return;
    p.tracks[t].smap = m;
    if (!undo_->push_samples_under_sound(p, t, before, m)) {
        undo_->begin_group(UndoLabel::RackPad);
        undo_->push_samples(p, t, before, m);
    }
    edited_ = true;
    ++edit_seq_;
    resolve_dirty();
}

bool Engine::preset_samples(int t, const Preset& pr, bool factory) {
    const Project& p = *live_;
    ppad_has_ = 0;
    if (t < p.track_count && MachineId(p.tracks[t].machine) == MachineId::Rack && pr.machine == uint8_t(MachineId::Rack)) {
        ppad_has_ = pr.pad_has;
        std::memcpy(ppad_, pr.pad, sizeof ppad_);
        preset_pads_now(t);
    }
    if (!plays_samples(p, t)) return false;
    const char* want = preset_sample_wanted(pr, factory, p.tracks[t].smap.nzones > 0);
    if (!want[0]) return false;
    Preset have;
    preset_capture_samples(p, t, have);
    if (std::strcmp(have.sample, want) == 0) return false;   // the track plays them already
    psample_track_ = int8_t(t);
    psample_kit_ = p.kit_live;
    psample_factory_ = factory;
    std::snprintf(psample_, sizeof psample_, "%s", want);
    preset_samples_send();
    return true;
}

void Engine::preset_samples_send() {
    if (psample_track_ < 0 || sample_busy_) return;
    const int t = psample_track_;
    psample_track_ = -1;
    const Project& p = *live_;
    if (p.kit_live != psample_kit_ || !plays_samples(p, t) || (psample_factory_ && p.tracks[t].smap.nzones > 0))
        return;   // changed kit, machine or filled meanwhile
    StorageRequest r{};
    r.op = StorageOp::SampleAssignPath;
    r.gen = preset_sample_token_;
    r.slot = uint8_t(t);
    std::memcpy(r.preset.sample, psample_, sizeof r.preset.sample);
    if (!to_samples.push(r)) {
        toast("Storage busy: the preset's samples did not load");
        return;
    }
    sample_target_set(t);
    sample_busy_ = true;
}

void Engine::sample_result_assign(const SampleResult& r) {
    if (r.preset && r.preset_generation != preset_sample_token_) return;
    Project& p = *live_;
    const bool audition = r.preset && audition_wait_ == int(r.track);   // SN14b: the preset's file is in: play it
    if (audition) audition_wait_ = -1;
    if (r.preset && !sample_target_matches(sample_target_, r.track)) {
        toast("Sample target changed");
        return;
    }
    if (!r.ok) {
        if (r.err == 255) toast("List changed, try again");
        else toast("%.24s: %s", r.what, sample_load_text(SampleLoad(r.err)));
        return;
    }
    const int placed = sample_place(r);
    if (placed <= 0) return;
    const int t = r.track;
    if (r.preset) toast("%s: %.24s", p.tracks[t].preset[0] ? p.tracks[t].preset : track_shown(p, t).s, r.what);
    else if (r.n == 1) toast("%s: %.24s", track_shown(p, t).s, r.what);
    else if (r.left) toast("%.20s: %d zones, %d files left out", r.what, placed, int(r.left));
    else toast("%.24s: %d zones", r.what, placed);
    if (audition) preset_audition(t);
}

int Engine::sample_place(const SampleResult& r) {
    Project& p = *live_;
    const int t = r.track;
    if (!plays_samples(p, t)) return -1;   // the track changed machine meanwhile
    const auto& current = p.tracks[t].smap;
    if (r.zone >= 0 && current.nzones == 1 && current.zones[0].slot < kProjectSamples &&
        xpm_path(p.sample_path[current.zones[0].slot])) {
        toast("Kit: replace whole track or clear first");
        return -1;
    }
    if (r.n == 1 && xpm_path(r.z[0].path) && (MachineId(p.tracks[t].machine) != MachineId::Sampler || r.zone >= 0)) {
        toast("Kit: assign to SAMPLER track");
        return -1;
    }
    const bool rack = MachineId(p.tracks[t].machine) == MachineId::Rack;
    // A rack keeps its other pads when one file comes in (the first free pad); a folder is a whole kit.
    SampleMap m = (r.zone < 0 && !(rack && r.n == 1)) ? SampleMap{} : p.tracks[t].smap;
    if (!r.n || r.n > kSampleZones) return 0;
    const char* paths[kSampleZones];
    uint8_t indices[kSampleZones];
    for (int i = 0; i < r.n; ++i) paths[i] = r.z[i].path;
    if (!project_samples_add(p, paths, r.n, indices)) {
        toast("%d samples in this project: no room", kProjectSamples);
        return 0;
    }
    int placed = 0;
    for (int i = 0; i < r.n; i++) {
        const SampleResultZone& z = r.z[i];
        const int idx = indices[i];
        p.sample_slot[idx] = z.slot;
        p.sample_serial[idx] = z.serial;
        SampleZone zone{uint8_t(idx), z.root, z.key_lo, z.key_hi, z.vel_lo, z.vel_hi, 0, {}};
        zone.pad.flags = z.pad_flags;
        if (rack) {   // a pad is a zone whose root is its note (55 §2): one key, every velocity
            int note = z.root;
            if (r.zone >= 0) note = kRackFirstNote + (r.zone < kRackPads ? r.zone : kRackPads - 1);
            else if (r.n == 1) {
                note = -1;
                for (int k = 0; k < kRackPads && note < 0; k++)
                    if (sample_zone_pad(m, kRackFirstNote + k) < 0) note = kRackFirstNote + k;
                if (note < 0) {
                    toast("RACK is full: pick a pad to replace");
                    break;
                }
            }
            zone.root = uint8_t(note);
            zone.key_lo = zone.key_hi = zone.root;
            zone.vel_lo = 1;
            zone.vel_hi = 127;
            const int pn = note - kRackFirstNote;
            if (r.preset && pn >= 0 && pn < kRackPads && ((ppad_has_ >> pn) & 1u)) zone.pad = ppad_[pn];   // the preset's pad
            const int k = r.zone >= 0 ? sample_zone_pad(m, note) : -1;
            if (k >= 0) {
                zone.pad = m.zones[k].pad;   // the pad keeps its tune, level, pan ..., takes the file
                m.zones[k] = zone;
            } else if (m.nzones < kSampleZones) {
                m.zones[m.nzones++] = zone;
            }
            placed++;
            continue;
        }
        if (r.zone < 0) {
            m.zones[m.nzones++] = zone;
        } else if (r.zone < m.nzones) {   // the file in that zone: its keys and velocities kept
            const SampleZone& old = m.zones[r.zone];
            zone.key_lo = old.key_lo;
            zone.key_hi = old.key_hi;
            zone.vel_lo = old.vel_lo;
            zone.vel_hi = old.vel_hi;
            m.zones[r.zone] = zone;
        } else if (m.nzones < kSampleZones) {
            m.zones[m.nzones++] = zone;
        }
        placed++;
    }
    if (placed == 0) return 0;
    const SampleMap before = p.tracks[t].smap;
    p.tracks[t].smap = m;
    if (!(r.preset && undo_->push_samples_under_sound(p, t, before, m))) {
        undo_->begin_group(r.audition == 3 ? UndoLabel::SampleEdit : UndoLabel::SampleAssign);
        undo_->push_samples(p, t, before, m);
    }
    edited_ = true;
    ++edit_seq_;
    resolve_dirty();
    return placed;
}

// ED3: the zone 1 sample's waveform, a slice of it a call (kWaveFramesPerView frames, no division per frame):
// the lowest and highest of the channels' mean in each of kSmpWaveCols equal columns. Restarts when the slot,
// its serial or its length changes. Reads the sample through the table's pointer for this call only (a
// retired sample is freed two blocks after, 15 SP2), so the data cannot go while it is read. This runs in the
// audio callback (build_view), hence the small slice: a long sample draws itself in over a few seconds.
namespace {
constexpr uint32_t kWaveFramesPerView = 4096;
}
void Engine::build_view_wave(EngineView& v, const SampleData& d, int slot) {
    if (d.frames == 0 || d.data == nullptr) { wave_slot_ = -1; return; }
    if (wave_slot_ != slot || wave_serial_ != d.serial || wave_frames_ != d.frames) {
        wave_slot_ = slot; wave_serial_ = d.serial; wave_frames_ = d.frames; wave_pos_ = 0;
        wave_col_ = 0;
        wave_next_ = uint32_t(uint64_t(d.frames) / kSmpWaveCols);   // the first frame of column 1
        for (int c = 0; c < kSmpWaveCols; c++) { wave_min_[c] = 1.f; wave_max_[c] = -1.f; }
    }
    const uint32_t end = d.frames - wave_pos_ > kWaveFramesPerView ? wave_pos_ + kWaveFramesPerView : d.frames;
    const int ch = d.channels == 2 ? 2 : 1;
    const uint64_t cols = kSmpWaveCols, frames = d.frames;
    int col = wave_col_;
    float lo = wave_min_[col], hi = wave_max_[col];
    for (uint32_t i = wave_pos_; i < end; i++) {
        while (i >= wave_next_ && col < kSmpWaveCols - 1) {   // the next column: one division a column, not a frame
            wave_min_[col] = lo; wave_max_[col] = hi;
            col++;
            lo = wave_min_[col]; hi = wave_max_[col];
            wave_next_ = uint32_t(uint64_t(col + 1) * frames / cols);
        }
        const float x = ch == 2 ? 0.5f * (d.data[2 * size_t(i)] + d.data[2 * size_t(i) + 1]) : d.data[i];
        lo = x < lo ? x : lo;
        hi = x > hi ? x : hi;
    }
    wave_min_[col] = lo; wave_max_[col] = hi;
    wave_col_ = col;
    wave_pos_ = end;
    // Columns before the one under the scan are final.
    const int done = end >= d.frames ? kSmpWaveCols : col;
    v.smp_frames = d.frames;
    v.smp_rate = uint32_t(d.rate);
    v.smp_channels = uint8_t(ch);
    v.smp_done = uint16_t(done);
    for (int c = 0; c < kSmpWaveCols; c++) {
        const bool seen = wave_min_[c] <= wave_max_[c];
        const float l = seen ? wave_min_[c] : 0.f, h = seen ? wave_max_[c] : 0.f;
        v.smp_wave[c][0] = int8_t(std::lround(std::fmax(-1.f, std::fmin(1.f, l)) * 127.f));
        v.smp_wave[c][1] = int8_t(std::lround(std::fmax(-1.f, std::fmin(1.f, h)) * 127.f));
    }
    static_assert(kSmpViewCues == kSampleMaxCues);
    const int nc = d.ncues < kSmpViewCues ? d.ncues : kSmpViewCues;
    v.smp_ncue = uint8_t(nc);
    for (int k = 0; k < nc; k++) v.smp_cue[k] = uint16_t(uint64_t(d.cues[k]) * 65535ull / frames);
}

void Engine::build_view_samples(EngineView& v) {
    const Project& p = *live_;
    const SampleListData& L = *slist_;
    std::memcpy(v.sample_dir, L.dir, sizeof v.sample_dir);
    v.xp_filter = L.filter;
    v.xp_scanning = L.scanning;
    v.xp_page = L.page;
    v.xp_total = L.total;
    v.xp_progress = L.load_percent;
    v.xp_cached = L.cached;
    v.xp_estimate_entry = L.estimate_entry;
    v.xp_estimate_bytes = L.estimate_bytes;
    v.xp_free_bytes = L.free_bytes;
    std::memcpy(v.sample_query, L.query, sizeof v.sample_query);
    std::memcpy(v.sample_pack, L.pack, sizeof v.sample_pack);
    v.sample_pack_index = L.pack_index;
    v.sample_pack_count = L.pack_count;
    v.xp_slots = 0;
    std::memcpy(v.xp_slot_names,L.slot_names,sizeof v.xp_slot_names);
    for (int i=0;i<32;++i) if (L.slot_names[i][0]) v.xp_slots |= 1u << i;
    v.xp_pending = pending_sound_.ready || (pending_sound_.waiting && !pending_sound_.cancelled);
    xp_view(v);
    v.sample_gen = L.gen;
    v.sample_count = L.count;
    v.sample_more = L.more;
    v.sample_busy = (sample_busy_ || kit_busy_) ? 1 : 0;
    v.sample_audition = aud_state_;
    v.sample_audition_entry = aud_entry_;
    std::memcpy(v.sample, L.e, sizeof(SampleEntry) * size_t(L.count));
    const int t = p.selected < p.track_count ? p.selected : 0;
    const MachineId machine = MachineId(p.tracks[t].machine);
    v.sample_track = uint8_t(t);
    v.sample_nzones = 0;
    v.sample_slices = 0;
    v.sample_cues_found = 0;
    v.smp_frames = 0;
    v.smp_done = 0;
    v.smp_ncue = 0;
    v.sample_trim_status = sample_trim_status(machine, 0, 0.0f, false);
    std::memset(v.rack_pad, 0, sizeof v.rack_pad);
    v.rack_have = 0;
    std::memset(v.rack_name, 0, sizeof v.rack_name);
    if (!plays_samples(p, t)) { wave_slot_ = -1; return; }
    if (MachineId(p.tracks[t].machine) == MachineId::Rack) {   // the pads, by note (55 §2)
        const SampleMap& rm = p.tracks[t].smap;
        for (int z = 0; z < rm.nzones && z < kSampleZones; z++) {
            const int pad = int(rm.zones[z].root) - kRackFirstNote;
            if (pad < 0 || pad >= kRackPads) continue;
            const PadVoice& pv = rm.zones[z].pad;
            uint8_t* o = v.rack_pad[pad];
            o[0] = uint8_t(pv.tune); o[1] = uint8_t(pv.fine); o[2] = uint8_t(pv.level); o[3] = uint8_t(pv.pan);
            o[4] = pv.decay; o[5] = pv.flags; o[6] = pv.start; o[7] = 1;
            v.rack_have = uint16_t(v.rack_have | (1u << pad));
            if (rm.zones[z].slot < kProjectSamples) rack_pad_label(p.sample_path[rm.zones[z].slot], v.rack_name[pad]);
        }
    }
    SampleMap m{};
    project_sample_map(p, t, m);
    const SampleMap& own = p.tracks[t].smap;
    const SampleTable& table = bank_->samples().table();
    v.sample_nzones = m.nzones;
    for (int z = 0; z < m.nzones; z++) {
        const SampleZone& a = own.zones[z];
        const char* path = a.slot < kProjectSamples ? p.sample_path[a.slot] : "";
        std::snprintf(v.sample_zone_name[z], kSampleEntryLen, "%s", base_name(path));
        v.sample_zone_root[z] = a.root;
        v.sample_zone_key_lo[z] = a.key_lo;
        v.sample_zone_key_hi[z] = a.key_hi;
        v.sample_zone_vel_lo[z] = a.vel_lo;
        v.sample_zone_vel_hi[z] = a.vel_hi;
        const SampleData* d = table.get(m.zones[z].slot);
        v.sample_zone_loaded[z] = d != nullptr && d->serial == m.zones[z].serial ? 1 : 0;
        if (z == 0 && v.sample_zone_loaded[0] && !d->kit) {
            const MachineId mt = MachineId(p.tracks[t].machine);
            if (mt == MachineId::Loop) {   // SLICES, equal slices of the loop's region (17)
                v.sample_slices = uint16_t(mach::kLoopSlices[param_index(param_def(mt, 6), p.tracks[t].params[6])]);
            } else if (mt == MachineId::Grain) {   // no slices: grains read from anywhere (18)
                v.sample_slices = 0;
            } else {
                const int grid = mach::kSamplerGrid[param_index(param_def(mt, 3), p.tracks[t].params[3])];
                v.sample_slices = uint16_t(sample_slice_count(*d, grid));
            }
            v.sample_cues_found = d->cues_found ? 1 : 0;
            build_view_wave(v, *d, m.zones[0].slot);
        }
    }
    v.sample_trim_status = sample_trim_status(machine, m.nzones, p.tracks[t].params[kSampleTrimModeParam], v.smp_frames > 0);
}

}  // namespace kern
