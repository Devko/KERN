// KERN: presets on the engine's two threads (docs/concept/13-presets.md §3-§6).
//
// Audio thread (Engine::preset_*): commands, loads into the track with their undo step, the
// browse (as-was kept for CANCEL), the copy of the list and the view. Nothing allocates or
// touches a file: a factory preset is built from its compiled table, a user preset is copied out
// of the list the storage thread published (PresetListData carries the user presets' contents).
//
// Storage thread (Storage::preset_op): the machine's folder, read on PresetScan and after every
// save, rename and delete (engine/preset_store.cpp), and the list published to Engine::preset_list.
//
// The list follows the selected track's machine: when that changes, one scan is asked for and
// the view shows no list (preset_machine 255) until it is there, a few ms later.
#include <cstdio>
#include <cstring>
#include <ctime>

#include "engine.hpp"
#include "storage.hpp"
#include "../core/fx_budget.hpp"
#include "../core/project_samples.hpp"
#include "track_rt.hpp"

namespace kern {

namespace {

void copy_preset_name(char* dst, const char* src) {   // bounded to kPresetNameLen, terminated
    int k = 0;
    for (; k < kPresetNameLen - 1 && src[k]; k++) dst[k] = src[k];
    for (; k < kPresetNameLen; k++) dst[k] = 0;
}

StorageErr storage_err(PresetErr e) {
    switch (e) {
        case PresetErr::None: return StorageErr::None;
        case PresetErr::Io: return StorageErr::Io;
        case PresetErr::Exists: return StorageErr::Exists;
        case PresetErr::Stale: return StorageErr::Stale;
        case PresetErr::Name: return StorageErr::Name;
        case PresetErr::Factory: return StorageErr::Factory;
        case PresetErr::Full: return StorageErr::Full;
    }
    return StorageErr::Io;
}

}  // namespace

// ---------------------------------------------------------------- storage thread

// FX7b: the user effect presets (engine/fx_user_store.hpp). The library is published whole after each.
bool Storage::fx_user_op(Engine& e, const StorageRequest& req, uint8_t& err, char* name) {
    FxUserStore& S = *fxu_store_;
    FxUserErr fe = FxUserErr::None;
    name[0] = 0;
    switch (req.op) {
        case StorageOp::FxUserScan: S.scan(); break;
        case StorageOp::FxUserSave: {
            mach::FxSlot slot{};
            slot.type = req.fx.type;
            slot.mix = req.fx.mix;
            std::memcpy(slot.p, req.fx.p, sizeof slot.p);
            char nm[kFxPresetNameLen];
            if (req.index == 1) S.next_free_name(req.fx.type, nm);   // the next free "<TYPE> n"
            else std::snprintf(nm, sizeof nm, "%.16s", req.name);
            fe = S.save(slot, nm, req.flag != 0);
            std::snprintf(name, kProjectNameLen, "%s", nm);
            break;
        }
        case StorageOp::FxUserDelete: {
            const FxUserLibrary& L = S.lib();
            if (req.slot < kFxTypesMax && req.index >= 0 && req.index < L.n[req.slot])
                std::snprintf(name, kProjectNameLen, "%s", L.e[req.slot][req.index].name);
            fe = S.remove(req.slot, req.index, req.gen);
            break;
        }
        default: fe = FxUserErr::Stale; break;
    }
    e.fx_user_lib.write(S.lib());
    switch (fe) {
        case FxUserErr::None: err = uint8_t(StorageErr::None); break;
        case FxUserErr::Io: err = uint8_t(StorageErr::Io); break;
        case FxUserErr::Exists: err = uint8_t(StorageErr::Exists); break;
        case FxUserErr::Stale: err = uint8_t(StorageErr::Stale); break;
        case FxUserErr::Name: err = uint8_t(StorageErr::Name); break;
        case FxUserErr::Full: err = uint8_t(StorageErr::Full); break;
    }
    return fe == FxUserErr::None;
}

bool Storage::preset_op(Engine& e, const StorageRequest& req, uint8_t& err, char* name) {
    if (req.op == StorageOp::FxUserScan || req.op == StorageOp::FxUserSave || req.op == StorageOp::FxUserDelete)
        return fx_user_op(e, req, err, name);
    PresetStore& S = *presets_;
    PresetErr pe = PresetErr::None;
    name[0] = 0;
    switch (req.op) {
        case StorageOp::PresetScan:
            if (req.preset.machine < kMachineCount) S.scan(MachineId(req.preset.machine));
            else pe = PresetErr::Stale;
            break;
        case StorageOp::PresetSave: {
            const MachineId m = MachineId(req.preset.machine);
            if (req.preset.machine >= kMachineCount) { pe = PresetErr::Stale; break; }
            if (S.list().machine != req.preset.machine) S.scan(m);
            Preset p = req.preset;
            if (req.index == 1) {   // the next free name from the track's preset name
                char base[kPresetNameLen];
                copy_preset_name(base, p.name);
                S.next_free_name(base, p.name);
            }
            pe = S.save(p, req.flag != 0, nullptr);
            copy_preset_name(name, p.name);
            break;
        }
        case StorageOp::PresetRename: {
            char to[kPresetNameLen];
            copy_preset_name(to, req.name);
            pe = S.rename(req.index, req.gen, to);
            copy_preset_name(name, to);
            break;
        }
        case StorageOp::PresetDelete: {
            const PresetListData& L = S.list();
            if (req.index >= 0 && req.index < L.count) copy_preset_name(name, L.e[req.index].name);
            pe = S.remove(req.index, req.gen);
            break;
        }
        default: pe = PresetErr::Stale; break;
    }
    if (S.list().machine < kMachineCount) e.preset_list.write(S.list());
    err = uint8_t(storage_err(pe));
    return pe == PresetErr::None;
}

bool Storage::preset_poll(Engine& e) {
    StorageRequest req;
    if (!e.to_presets.pop(req)) return false;
    StorageResult res{};
    res.op = req.op;
    res.slot = req.slot;
    res.flag = req.flag;
    uint8_t err = 0;
    char name[kProjectNameLen] = {};
    res.ok = uint8_t(preset_op(e, req, err, name));
    res.err = StorageErr(err);
    std::memcpy(res.name, name, sizeof res.name);
    while (!e.from_presets.push(res)) {
        const timespec ts{0, 1000000};
        nanosleep(&ts, nullptr);
    }
    return true;
}

// ---------------------------------------------------------------- audio thread

bool Engine::preset_list_ok(int t) {
    const uint8_t m = live_->tracks[t].machine;
    if (plist_->machine == m) return true;
    if (preset_scan_ == 255) {
        StorageRequest r{};
        r.op = StorageOp::PresetScan;
        r.preset.machine = m;
        if (to_presets.push(r)) preset_scan_ = m;
    }
    return false;
}

// Every block (poll_storage): the list's new copy, the browse's end when its track is gone or
// plays another machine, a scan when the selected track's machine is not the list's.
void Engine::preset_poll() {
    const uint32_t ver = preset_list.version();
    if (ver != plist_seen_ && preset_list.read(*plist_tmp_, 4)) {
        PresetListData* t = plist_;   // the read's copy becomes the list: no second copy
        plist_ = plist_tmp_;
        plist_tmp_ = t;
        plist_seen_ = ver;
        pv_index_ = -2;
        browse_cursor_ = -1;   // the entries may have moved
    }
    fx_user_poll();   // FX7b
    const Project& p = *live_;
    if (preset_browsing_) {
        const int b = browse_track_;
        if (b < 0 || b >= p.track_count || p.tracks[b].machine != browse_machine_ || b != p.selected)
            preset_browse_end(true);
    }
    if (p.selected < p.track_count) preset_list_ok(p.selected);
    preset_preview_poll();
}

// - / + from entry `from` (-1: none): the next entry, or the first entry of the next category in
// preset_cat order; wraps. -1 for an empty list.
int Engine::preset_next(int from, int dir, bool category) const {
    const PresetListData& L = *plist_;
    const int n = L.count;
    if (n == 0) return -1;
    if (!category) return from < 0 ? (dir > 0 ? 0 : n - 1) : (from + dir + n) % n;
    const int cc = from >= 0 ? L.e[from].category : (dir > 0 ? -1 : L.ncat);
    for (int k = 1; k <= L.ncat + 1; k++) {
        const int cat = ((cc + dir * k) % (L.ncat + 1) + (L.ncat + 1)) % (L.ncat + 1);
        if (cat >= L.ncat) continue;
        for (int i = 0; i < n; i++)
            if (L.e[i].category == cat) return i;
    }
    return -1;
}

// LV27: the transport runs and the track is heard (not muted, soloed out or stopped): scrolling
// the browser there would be heard on the PA, so the jog only moves the cursor.
bool Engine::preset_quiet(int t) const {
    if (!playing_ || all_stopped_) return false;
    const Track& tr = live_->tracks[t];
    const bool audible = any_solo_ ? tr.solo != 0 : tr.mute == 0;
    return audible && !tr_[t].clip_stopped;
}

// SN14b: one note at the track's NOTE (a drum's hit, a melodic machine's held note of 0.6 s) so a
// preset is heard with the transport stopped. Not while the track plays its pattern (preset_quiet:
// the pattern is the audition), not on a MIDI track (a note out to the gear) and not with AUDITION off.
void Engine::preset_audition(int t) {
    if (rig_[kRigAudition] == 0 || t < 0 || t >= live_->track_count || nevents_ >= kMaxEvents) return;
    const Track& tr = live_->tracks[t];
    const MachineId m = MachineId(tr.machine);
    if (m == MachineId::Midi || preset_quiet(t)) return;
    const uint8_t note = uint8_t(param_index(param_def(m, kPNote), tr.params[kPNote]));
    const uint32_t gate = uint32_t(rate_ * (machine_is_drum(m) ? 0.3f : 0.6f));
    tr_[t].lock_mask = 0;   // the track's sound, not a step's p-locks
    events_[nevents_++] = Event{uint8_t(t), note, 100, 0, 0, 0, 0, gate};
}

int Engine::preset_index_of(int t) const {
    const Track& tr = live_->tracks[t];
    if (plist_->machine != tr.machine || tr.preset[0] == 0) return -1;
    return preset_list_find(*plist_, tr.preset);
}

// A preset's inserts were written into track `t` (preset_apply); `orig` are the ones it had. Held to the
// FX budget like a slot edit (25 §4, fx_slot_command): where the load would take the project past 20 % of
// the block or past the pool of heavy inserts, the insert that adds the most cost keeps what it was, and
// the next too if that is not enough. Returns a bit for each insert kept (bit k = INSERT k+1); never
// refuses the sound itself, so a load is instant and always happens.
uint8_t Engine::preset_fx_fit(int t, const mach::FxSlot (&orig)[kTrackInserts]) {
    Project& p = *live_;
    Track& tr = p.tracks[t];
    const mach::FxSlot want[kTrackInserts] = {tr.fx[0], tr.fx[1]};
    if (want[0] == orig[0] && want[1] == orig[1]) return 0;
    for (int k = 0; k < kTrackInserts; k++) tr.fx[k] = orig[k];
    const FxLoad before = fx_load(p);
    for (int k = 0; k < kTrackInserts; k++) tr.fx[k] = want[k];
    if (fx_over_budget(before, fx_load(p), cpu_peak_) == nullptr) return 0;
    // The costlier addition goes back first.
    int first = 0;
    {
        FxLoad l0, l1;
        tr.fx[0] = orig[0];
        tr.fx[1] = want[1];
        l0 = fx_load(p);   // insert 1 kept
        tr.fx[0] = want[0];
        tr.fx[1] = orig[1];
        l1 = fx_load(p);   // insert 2 kept
        first = l0.bp <= l1.bp ? 0 : 1;
    }
    uint8_t kept = 0;
    tr.fx[0] = want[0];
    tr.fx[1] = want[1];
    for (int n = 0; n < kTrackInserts; n++) {
        const int k = n == 0 ? first : 1 - first;
        if (fx_over_budget(before, fx_load(p), cpu_peak_) == nullptr) break;
        tr.fx[k] = orig[k];
        kept = uint8_t(kept | (1u << k));
    }
    return kept;
}

void Engine::preset_load(int t, const Preset& pr, int index) {
    if (preset_browsing_ && browse_track_ == t && !preview_loading_) {
        Track original = live_->tracks[t];
        Track candidate = original;
        const bool keep = rig_[kRigKeepIns] != 0;
        if (!preset_apply(pr, candidate, !keep)) return;
        live_->tracks[t] = candidate;
        const uint8_t retained = keep ? 0 : preset_fx_fit(t, original.fx);
        if (retained && pr.fx_trim) { Preset plain = pr; plain.fx_trim = 0; preset_apply(plain, live_->tracks[t], false); }
        candidate = live_->tracks[t];
        live_->tracks[t] = original;
        if (preset_preview_request(t, candidate, pr, index)) return;
    }
    ++preset_sample_token_;
    resolve_dirty();
    Track& tr = live_->tracks[t];
    SoundState before, after;
    sound_capture(tr, before);
    const bool keep_ins = rig_[kRigKeepIns] != 0;   // KEEP INSERTS: the preset brings its sound only
    if (!preset_apply(pr, tr, !keep_ins)) return;
    const uint8_t fx_kept = keep_ins ? 0 : preset_fx_fit(t, before.fx);
    if (fx_kept && pr.fx_trim != 0) {   // the inserts did not all load: the level trim was for them
        Preset plain = pr;
        plain.fx_trim = 0;
        preset_apply(plain, tr, false);
    }
    sound_capture(tr, after);
    // One undo step per load; loads in a row on one track (- / + pressed again within
    // kPresetGesture, or anywhere inside one browse) take the newest step's AFTER instead.
    const bool browse = preset_browsing_ && browse_track_ == t;
    const bool merge = preset_last_track_ == t && (browse || frame_ - preset_last_load_ < kPresetGesture);
    if (!(merge && undo_->merge_sound(t, after, frame_, ~0ull))) {
        undo_->begin_group(UndoLabel::Preset);
        undo_->push_sound(t, before, after);
        undo_->mark_sound(frame_);
    }
    preset_last_track_ = t;
    preset_last_load_ = frame_;
    edited_ = true;
    ++edit_seq_;
    ++preset_seq_;
    audition_wait_ = -1;
    if (preset_samples(t, pr, index >= 0 && index < int(plist_->factory))) audition_wait_ = int8_t(t);   // sounds when its file is in
    else preset_audition(t);
    const int cat = index >= 0 && index < plist_->count ? plist_->e[index].category : -1;
    toast("%s  %d/%d  %s%s", pr.name, index + 1, int(plist_->count),
          cat >= 0 && cat < plist_->ncat ? plist_->cat[cat] : "", fx_kept ? "  FX FULL" : "");
}

// KEEP: the sound stays, the browse's loads are one undo step. CANCEL: the preset's part of the
// sound (masked params, voice, name) comes back as it was; when the browse's step is still the
// newest, it is dropped, so the browse leaves nothing to undo.
void Engine::preset_browse_end(bool keep) {
    resolve_dirty();
    if (!preset_browsing_) return;
    preset_browsing_ = false;
    const int t = browse_track_;
    browse_track_ = -1;
    browse_cursor_ = -1;
    const bool loaded = preset_last_track_ == t;
    preset_last_track_ = -1;
    browse_machine_ = 255;
    if (keep || t < 0 || t >= live_->track_count) { preset_preview_clear(); return; }
    ++preset_sample_token_;
    psample_track_ = audition_wait_ = -1;
    Track& tr = live_->tracks[t];
    SoundState before, after;
    sound_capture(tr, before);
    // A machine picked in the browse (BrowseMachine, 14 MR6): the machine comes back with its sound
    // (SOUND and FILTER, VOLUME); FX and TRIG were never the browse's.
    const bool machine_back = tr.machine != browse_before_.machine;
    if (machine_back) {
        track_set_machine(tr, MachineId(browse_before_.machine));
        for (int i = 0; i < kTrackParams; i++)
            if (i < kBankFx * 8 || i == kPVolume) tr.params[i] = browse_before_.params[i];
    } else {
        const uint32_t mask = preset_mask(MachineId(tr.machine));
        for (int i = 0; i < kPresetParams; i++)
            if (mask & (1u << i)) tr.params[i] = browse_before_.params[i];
    }
    tr.params[kPVolume] = browse_before_.params[kPVolume];
    tr.nvoice = browse_before_.nvoice;
    std::memcpy(tr.voice, browse_before_.voice, sizeof tr.voice);
    std::memcpy(tr.preset, browse_before_.preset, sizeof tr.preset);
    if (rig_[kRigKeepIns] == 0) std::memcpy(tr.fx, browse_before_.fx, sizeof tr.fx);   // 13 §8: the inserts are part of the sound
    // The original files remained pinned during browsing, even under sample memory pressure.
    const SampleMap restored = preview_reference_.track.smap;
    tr.smap = SampleMap{};
    for (int z = 0; z < restored.nzones && z < kSampleZones; z++) {
        const int index = project_sample_add(*live_, preview_reference_.sample_path[z]);
        tr.smap.zones[z] = restored.zones[z];
        if (index >= 0) {
            tr.smap.zones[z].slot = uint8_t(index);
            live_->sample_slot[index] = preview_sample_slot_[z];
            live_->sample_serial[index] = preview_sample_serial_[z];
        } else tr.smap.zones[z].slot = kNoSample;
        tr.smap.nzones = uint8_t(z + 1);
    }
    preset_preview_clear();
    sound_capture(tr, after);
    if (machine_back) apply_machine(t);
    if (std::memcmp(&before, &after, sizeof before) == 0) return;
    ++edit_seq_;
    edited_ = true;
    if (!(loaded && undo_->drop_sound(t, nullptr))) {
        undo_->begin_group(UndoLabel::Preset);
        undo_->push_sound(t, before, after);
    }
    if (machine_back) toast("Back to %s: %s", machine_name(MachineId(tr.machine)), tr.preset[0] ? tr.preset : "as it was");
    else toast("Preset: back to %s", tr.preset[0] ? tr.preset : "as it was");
}

// ---------------------------------------------------------------- the machine browser (14 MR6)

// Cmd::BrowseMachine. A pick is part of the browse: its undo step is the browse's (merged with the
// loads before and after it), CANCEL takes the machine back too.
void Engine::browse_machine(int t, int machine, int factory) {
    Project& p = *live_;
    if (t < 0 || t >= p.track_count || machine < 0 || machine >= kMachineCount) return;
    resolve_dirty();
    if (!(preset_browsing_ && browse_track_ == t)) {   // as PresetBrowse a = 1
        preset_browse_end(true);
        preset_browsing_ = true;
        browse_track_ = t;
        browse_cursor_ = -1;
        preset_last_track_ = -1;
        sound_capture(p.tracks[t], browse_before_);
        preset_preview_begin(t);
        browse_machine_ = p.tracks[t].machine;
    }
    Track& tr = p.tracks[t];
    const Track original_track = tr;
    const MachineId m = MachineId(machine);
    const bool change = machine != tr.machine;
    SoundState before, after;
    sound_capture(tr, before);
    Preset* pr = pv_preset_;   // scratch (heap): the view rebuilds it from the list (pv_index_ = -2)
    pv_index_ = -2;
    if (change) track_set_machine(tr, m);
    preset_capture(tr, *pr);
    const mach::FxSlot fx_orig[kTrackInserts] = {tr.fx[0], tr.fx[1]};
    const bool keep_ins = rig_[kRigKeepIns] != 0;   // KEEP INSERTS
    bool from_factory = false;   // a factory preset applied: its sample comes too (13 P9)
    if (factory > 0) {   // a search result: that factory preset
        if (factory_preset(m, factory - 1, *pr)) {
            preset_apply(*pr, tr, !keep_ins);
            from_factory = true;
        }
    } else if (change && machine == browse_before_.machine) {
        // The machine the browse opened on: its sound as it was.
        for (int i = 0; i < kTrackParams; i++)
            if (i < kBankFx * 8 || i == kPVolume) tr.params[i] = browse_before_.params[i];
        tr.nvoice = browse_before_.nvoice;
        std::memcpy(tr.voice, browse_before_.voice, sizeof tr.voice);
        std::memcpy(tr.preset, browse_before_.preset, sizeof tr.preset);
        if (!keep_ins) std::memcpy(tr.fx, browse_before_.fx, sizeof tr.fx);
    } else if (change) {
        // The sound this project already plays on the machine (its first such track), else its
        // first factory preset, else its defaults.
        int other = -1;
        for (int o = 0; o < p.track_count && other < 0; o++)
            if (o != t && p.tracks[o].machine == machine) other = o;
        if (other >= 0) {
            preset_capture(p.tracks[other], *pr);
            copy_preset_name(pr->name, p.tracks[other].preset);
            preset_apply(*pr, tr, !keep_ins);
        } else if (factory_preset(m, 0, *pr)) {
            preset_apply(*pr, tr, !keep_ins);
            from_factory = true;
        }
    }
    if (!keep_ins) preset_fx_fit(t, fx_orig);
    if (!preview_loading_ && (change || factory > 0) && preset_preview_request(t, tr, *pr, -1, machine, factory)) {
        tr = original_track;
        return;
    }
    if (change || factory > 0) ++preset_sample_token_;
    sound_capture(tr, after);
    if (change) {
        browse_machine_ = tr.machine;
        browse_cursor_ = -1;
        apply_machine(t);
        if (fav_recent_touch(fav_, machine)) fav_publish();
    }
    if (std::memcmp(&before, &after, sizeof before) != 0) {
        if (!(preset_last_track_ == t && undo_->merge_sound(t, after, frame_, ~0ull))) {
            undo_->begin_group(UndoLabel::Preset);
            undo_->push_sound(t, before, after);
            undo_->mark_sound(frame_);
        }
        preset_last_track_ = t;
        preset_last_load_ = frame_;
        edited_ = true;
        ++edit_seq_;
        ++preset_seq_;
    }
    preset_list_ok(t);   // the new machine's list
    // LOOP, GRAIN, SAMPLER: a factory preset's file onto a track without one, so the pick sounds.
    audition_wait_ = -1;
    if (from_factory && preset_samples(t, *pr, true)) audition_wait_ = int8_t(t);
    else preset_audition(t);   // not playing its pattern: the pick plays once at the track's NOTE (14 §7)
    if (change || factory > 0) toast("%s: %s", machine_name(m), tr.preset[0] ? tr.preset : "INIT");
}

void Engine::set_favourites(const Favourites& f) {
    fav_ = f;
    favourites.write(fav_);
}

void Engine::fav_publish() { favourites.write(fav_); }

void Engine::fav_command(const Command& c) {
    Project& p = *live_;
    switch (c.type) {
        case Cmd::FavMachine: {
            if (c.a < 0 || c.a >= kMachineCount) return;
            const bool on = fav_toggle_machine(fav_, c.a);
            toast("%s %s", machine_name(MachineId(c.a)), on ? "starred: FAV" : "unstarred");
            fav_publish();
            return;
        }
        case Cmd::FavPreset: {
            const int t = c.track < p.track_count ? c.track : -1;
            if (t < 0) return;
            if (!preset_list_ok(t)) { toast("Presets are loading, try again"); return; }
            const PresetListData& L = *plist_;
            if (uint32_t(c.b) != L.gen || c.a < 0 || c.a >= L.count) { toast("List changed, try again"); return; }
            char name[kPresetNameLen];
            copy_preset_name(name, L.e[c.a].name);
            const int r = fav_toggle_preset(fav_, L.machine, name);
            if (r < 0) { toast("%d starred presets: unstar one first", kFavPresetsMax); return; }
            toast("%s %s", name, r ? "starred: FAV" : "unstarred");
            fav_publish();
            return;
        }
        default: return;
    }
}

void Engine::preset_command(const Command& c) {
    Project& p = *live_;
    const int t = c.track < p.track_count ? c.track : -1;
    switch (c.type) {
        case Cmd::PresetName: {   // as ProjectName: chunk a holds bytes 8a..8a+7
            if (c.a < 0 || c.a > 2) return;
            if (c.a == 0) std::memset(preset_staged_, 0, sizeof preset_staged_);
            uint8_t bytes[8];
            std::memcpy(bytes, &c.b, 4);
            std::memcpy(bytes + 4, &c.f, 4);
            for (int i = 0; i < 8; i++) {
                const int at = c.a * 8 + i;
                if (at < kPresetNameLen - 1) preset_staged_[at] = char(bytes[i]);
            }
            preset_staged_[kPresetNameLen - 1] = 0;
            return;
        }
        case Cmd::PresetRescan:
            if (preset_scan_ == 255 && p.selected < p.track_count) {
                StorageRequest r{};
                r.op = StorageOp::PresetScan;
                r.preset.machine = p.tracks[p.selected].machine;
                if (to_presets.push(r)) preset_scan_ = r.preset.machine;
            }
            return;
        case Cmd::PresetBrowse:
            if (t < 0) return;
            if (c.a == 1) {
                if (preset_browsing_ && browse_track_ == t) return;
                preset_browse_end(true);
                preset_browsing_ = true;
                browse_track_ = t;
                browse_cursor_ = -1;
                preset_last_track_ = -1;   // the browse's first load is a new undo step
                sound_capture(p.tracks[t], browse_before_);
                preset_preview_begin(t);
                browse_machine_ = p.tracks[t].machine;
                preset_list_ok(t);
            } else if (c.a == 2) {
                // LV27: jog push or LOAD: the cursor's preset now; on the loaded one already: keep.
                if (!preset_browsing_ || browse_track_ != t) return;
                const int cur = browse_cursor_;
                browse_cursor_ = -1;
                Preset pr;
                if (cur >= 0 && cur != preset_index_of(t) && preset_list_ok(t) && preset_list_get(*plist_, cur, pr))
                    preset_load(t, pr, cur);
                else
                    preset_browse_end(true);
            } else if (preset_browsing_ && browse_track_ == t) {
                preset_browse_end(c.a == 0);
            }
            return;
        case Cmd::PresetLoad: {
            if (t < 0) return;
            if (!preset_list_ok(t)) { toast("Presets are loading, try again"); return; }
            if (uint32_t(c.b) != plist_->gen) { toast("List changed, try again"); return; }
            Preset pr;
            if (!preset_list_get(*plist_, c.a, pr)) return;
            preset_load(t, pr, c.a);
            return;
        }
        case Cmd::PresetStep: {
            if (t < 0) return;
            if (!preset_list_ok(t)) { toast("Presets are loading, try again"); return; }
            const PresetListData& L = *plist_;
            if (L.count == 0) return;
            const bool browse = preset_browsing_ && browse_track_ == t;
            // From the cursor while one is out, else from the track's preset.
            const int from = browse && browse_cursor_ >= 0 ? browse_cursor_ : preset_index_of(t);
            const int next = preset_next(from, c.a < 0 ? -1 : 1, c.param == 1);
            if (next < 0) return;
            if (c.step == 1 && browse && preset_quiet(t)) {
                // LV27: the jog while the track is heard: the cursor moves, nothing loads.
                browse_cursor_ = next;
                const int cat = L.e[next].category;
                toast("%s  %d/%d  %s  (push loads)", L.e[next].name, next + 1, int(L.count),
                      cat < L.ncat ? L.cat[cat] : "");
                return;
            }
            browse_cursor_ = -1;
            Preset pr;
            if (!preset_list_get(L, next, pr)) return;
            preset_load(t, pr, next);
            return;
        }
        case Cmd::PresetSave: {
            if (t < 0) return;
            if (preset_busy_) { toast("Storage busy, try again"); return; }
            const Track& tr = p.tracks[t];
            StorageRequest r{};
            r.op = StorageOp::PresetSave;
            r.slot = uint8_t(t);
            r.flag = c.b == 1 ? 1 : 0;
            preset_capture(tr, r.preset);
            preset_capture_samples(p, t, r.preset);   // SAMPLER, LOOP: the file or folder it plays
            if (c.a == 0) {
                if (!preset_name_valid(preset_staged_)) { toast("Name not allowed"); return; }
                copy_preset_name(r.preset.name, preset_staged_);
            } else {
                copy_preset_name(r.preset.name, tr.preset);
                r.index = 1;
            }
            // The category of the preset it came from, else USER.
            const int cur = preset_index_of(t);
            const char* cat = cur >= 0 && plist_->e[cur].category < plist_->ncat ? plist_->cat[plist_->e[cur].category] : "USER";
            std::snprintf(r.preset.category, sizeof r.preset.category, "%s", cat);
            if (!to_presets.push(r)) { toast("Storage busy, try again"); return; }
            preset_busy_ = true;
            return;
        }
        case Cmd::PresetRename:
        case Cmd::PresetDelete: {
            if (preset_busy_) { toast("Storage busy, try again"); return; }
            const PresetListData& L = *plist_;
            if (uint32_t(c.b) != L.gen || c.a < 0 || c.a >= L.count) { toast("List changed, try again"); return; }
            if (c.a < L.factory) {
                toast("Factory presets can't be %s", c.type == Cmd::PresetRename ? "renamed" : "deleted");
                return;
            }
            StorageRequest r{};
            r.op = c.type == Cmd::PresetRename ? StorageOp::PresetRename : StorageOp::PresetDelete;
            r.index = int16_t(c.a);
            r.gen = uint32_t(c.b);
            r.preset.machine = L.machine;
            if (c.type == Cmd::PresetRename) {
                if (!preset_name_valid(preset_staged_)) { toast("Name not allowed"); return; }
                std::memcpy(r.name, preset_staged_, sizeof preset_staged_);
            }
            copy_preset_name(preset_old_, L.e[c.a].name);
            if (!to_presets.push(r)) { toast("Storage busy, try again"); return; }
            preset_busy_ = true;
            return;
        }
        default: return;
    }
}

void Engine::preset_result(const StorageResult& r) {
    if (r.op >= StorageOp::FxUserScan) {   // FX7b: the user effect presets (fx_user.cpp)
        fx_user_result(r);
        return;
    }
    preset_poll();   // the list the storage thread published before answering
    char name[kPresetNameLen];
    copy_preset_name(name, r.name);
    Project& p = *live_;
    if (r.op == StorageOp::PresetScan) {
        preset_scan_ = 255;
        if (p.selected < p.track_count) preset_list_ok(p.selected);   // the selection moved meanwhile
        return;
    }
    preset_busy_ = false;
    if (!r.ok) {
        switch (r.err) {
            case StorageErr::Exists: toast("A preset named %s exists", name); break;
            case StorageErr::Name: toast("Name not allowed"); break;
            case StorageErr::Stale: toast("List changed, try again"); break;
            case StorageErr::Factory: toast("Factory presets keep their names"); break;
            case StorageErr::Full: toast("%d user presets: delete one first", kPresetUserMax); break;
            default: toast("Card error: preset not %s", r.op == StorageOp::PresetSave ? "saved" : "changed"); break;
        }
        return;
    }
    switch (r.op) {
        case StorageOp::PresetSave:
            if (r.slot < p.track_count && p.tracks[r.slot].machine == plist_->machine) {
                copy_preset_name(p.tracks[r.slot].preset, name);
                edited_ = true;
                ++edit_seq_;
            }
            pv_index_ = -2;
            toast("Saved preset %s", name);
            break;
        case StorageOp::PresetRename: {
            bool any = false;
            for (int t = 0; t < p.track_count; t++) {
                Track& tr = p.tracks[t];
                if (tr.machine == plist_->machine && std::strncmp(tr.preset, preset_old_, kPresetNameLen) == 0) {
                    copy_preset_name(tr.preset, name);
                    any = true;
                }
            }
            if (any) { edited_ = true; ++edit_seq_; }
            if (fav_rename_preset(fav_, plist_->machine, preset_old_, name)) fav_publish();   // the star stays
            toast("Renamed to %s", name);
            break;
        }
        case StorageOp::PresetDelete:
            if (fav_remove_preset(fav_, plist_->machine, preset_old_)) fav_publish();
            toast("%s moved to Trash", preset_old_);
            break;
        default: break;
    }
}

void Engine::build_view_presets(EngineView& v) {
    v.preset_match_pending = preview_pending_;
    v.preset_match_available = preset_browsing_ && preview_available_;
    v.preset_match_raw = preset_browsing_ && preview_raw_;
    v.preset_match_unmeasured = preset_browsing_ && preview_failed_;
    v.preset_match_db = preset_browsing_ ? preview_db_ : 0.f;
    std::snprintf(v.preset_candidate, sizeof v.preset_candidate, "%s", preview_pending_ ? preview_preset_.name : "");
    const Project& p = *live_;
    const int sel = p.selected < p.track_count ? p.selected : 0;
    const Track& tr = p.tracks[sel];
    const PresetListData& L = *plist_;
    const bool ok = L.machine == tr.machine;
    v.preset_machine = ok ? L.machine : 255;
    v.preset_track = uint8_t(sel);
    v.preset_browsing = preset_browsing_ && browse_track_ == sel ? 1 : 0;
    v.preset_quiet = v.preset_browsing && preset_quiet(sel) ? 1 : 0;
    v.preset_busy = preset_busy_ ? 1 : 0;
    v.preset_seq = preset_seq_;
    copy_preset_name(v.preset_name, tr.preset);
    v.preset_gen = L.gen;
    const int n = ok ? L.count : 0;
    v.preset_count = uint16_t(n);
    v.preset_factory = uint16_t(ok ? L.factory : 0);
    v.preset_ncat = uint8_t(ok ? L.ncat : 0);
    std::memcpy(v.preset_cat, L.cat, sizeof v.preset_cat);
    if (n > 0) std::memcpy(v.preset, L.e, sizeof(PresetEntry) * size_t(n));
    if (n < kPresetListMax) std::memset(&v.preset[n], 0, sizeof(PresetEntry) * size_t(kPresetListMax - n));
    // v33: FAV and RECENT; the list's starred entries (a few stars of this machine, each found once).
    std::memcpy(v.machine_recent, fav_.recent, sizeof v.machine_recent);
    v.machine_fav = fav_.machines;
    v.machine_fav_presets = 0;
    for (int i = 0; i < fav_.npresets; i++) {
        const FavPreset& fp = fav_.presets[i];
        if (fp.machine < 64) v.machine_fav_presets |= 1ull << fp.machine;
        if (n > 0 && fp.machine == L.machine) {
            const int at = preset_list_find(L, fp.name);
            if (at >= 0 && at < n) v.preset[at].flags = uint8_t(v.preset[at].flags | kPresetEntryFav);
        }
    }
    const int cur = ok ? preset_index_of(sel) : -1;
    v.preset_current = int16_t(cur);
    v.preset_cursor = int16_t(v.preset_browsing && browse_cursor_ >= 0 && browse_cursor_ < n ? browse_cursor_ : cur);
    v.preset_modified = 0;
    if (cur >= 0) {
        if (cur != pv_index_ || L.gen != pv_gen_) {
            if (!preset_list_get(L, cur, *pv_preset_)) return;
            pv_index_ = cur;
            pv_gen_ = L.gen;
        }
        v.preset_modified = preset_matches(*pv_preset_, tr, rig_[kRigKeepIns] == 0) ? 0 : 1;
    }
}

}  // namespace kern
