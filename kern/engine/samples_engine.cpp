// KERN: the SAMPLER's samples on the audio thread (docs/concept/15-sampler.md SP6): the folder list
// copied from the storage thread, the commands, the zones an assign loaded put into the project,
// and the view. Nothing allocates or touches a file: the storage thread reads and loads
// (storage_samples.cpp) and hands back bank slots.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "../core/presets.hpp"
#include "../core/project_samples.hpp"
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
}

void Engine::sample_command(const Command& c) {
    Project& p = *live_;
    switch (c.type) {
        case Cmd::SampleBrowse: {
            StorageRequest r{};
            r.op = StorageOp::SampleScan;
            r.flag = uint8_t(c.a >= 0 && c.a <= 3 ? c.a : 0);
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
            if (sample_busy_) {
                toast("Still loading samples");
                return;
            }
            if (uint32_t(c.b) != slist_->gen || c.param < 0 || c.param >= slist_->count) {
                toast("List changed, try again");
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
            sample_busy_ = true;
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
            if (slist_->e[c.param].flags & kSampleEntryDir) return;   // a folder: nothing to hear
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
    if (r.audition == 2) {   // a RESAMPLE take (resample.cpp)
        resample_result(r);
        return;
    }
    if (r.audition == 3) {   // a SAMPLE EDIT's answer (sample_edit.cpp)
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
    sample_result_assign(r);
    preset_samples_send();   // one that waited for this answer
}

bool Engine::preset_samples(int t, const Preset& pr, bool factory) {
    const Project& p = *live_;
    if (!plays_samples(p, t)) return false;
    const char* want = preset_sample_wanted(pr, factory, p.tracks[t].smap.nzones > 0);
    if (!want[0]) return false;
    Preset have;
    preset_capture_samples(p, t, have);
    if (std::strcmp(have.sample, want) == 0) return false;   // the track plays them already
    psample_track_ = int8_t(t);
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
    if (!plays_samples(p, t) || (psample_factory_ && p.tracks[t].smap.nzones > 0)) return;   // filled meanwhile
    StorageRequest r{};
    r.op = StorageOp::SampleAssignPath;
    r.slot = uint8_t(t);
    std::memcpy(r.preset.sample, psample_, sizeof r.preset.sample);
    if (!to_samples.push(r)) {
        toast("Storage busy: the preset's samples did not load");
        return;
    }
    sample_busy_ = true;
}

void Engine::sample_result_assign(const SampleResult& r) {
    Project& p = *live_;
    const bool audition = r.preset && audition_wait_ == int(r.track);   // SN14b: the preset's file is in: play it
    if (audition) audition_wait_ = -1;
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
    SampleMap m = r.zone < 0 ? SampleMap{} : p.tracks[t].smap;
    int placed = 0;
    for (int i = 0; i < r.n && i < kSampleZones; i++) {
        const SampleResultZone& z = r.z[i];
        const int idx = project_sample_add(p, z.path);
        if (idx < 0) {
            toast("%d samples in this project: no room", kProjectSamples);
            break;
        }
        p.sample_slot[idx] = z.slot;
        p.sample_serial[idx] = z.serial;
        SampleZone zone{uint8_t(idx), z.root, z.key_lo, z.key_hi, z.vel_lo, z.vel_hi, 0};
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
    v.sample_gen = L.gen;
    v.sample_count = L.count;
    v.sample_more = L.more;
    v.sample_busy = sample_busy_ ? 1 : 0;
    v.sample_audition = aud_state_;
    v.sample_audition_entry = aud_entry_;
    std::memcpy(v.sample, L.e, sizeof(SampleEntry) * size_t(L.count));
    const int t = p.selected < p.track_count ? p.selected : 0;
    v.sample_track = uint8_t(t);
    v.sample_nzones = 0;
    v.sample_slices = 0;
    v.sample_cues_found = 0;
    v.smp_frames = 0;
    v.smp_done = 0;
    v.smp_ncue = 0;
    if (!plays_samples(p, t)) { wave_slot_ = -1; return; }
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
        if (z == 0 && v.sample_zone_loaded[0]) {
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
}

}  // namespace kern
