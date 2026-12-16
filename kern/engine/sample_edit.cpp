// KERN: SAMPLE EDIT on the audio thread (docs/concept/32-sample-edit.md, BACKLOG SM25). The rig's
// page state (operation, chop mode, AMOUNT), the request to the storage thread (which reads the
// sample from the bank, edits it and writes a new file: storage_sample_edit.cpp) and its answer,
// put on the track as one undo step. Nothing here allocates or touches a file.
#include <algorithm>
#include <cmath>
#include "../machines/loop.hpp"
#include <cstdio>
#include <cstring>

#include "../core/params.hpp"
#include "../core/project_samples.hpp"
#include "../core/sample_edit.hpp"
#include "../core/undo.hpp"
#include "../core/machines.hpp"
#include "engine.hpp"
#include "machine_bank.hpp"
#include "samples.hpp"
#include "track_rt.hpp"

namespace kern {

namespace {

bool plays_samples(const Project& p, int t) {
    return t >= 0 && t < p.track_count && machine_has(MachineId(p.tracks[t].machine), kMachSampleMap) &&
           MachineId(p.tracks[t].machine) != MachineId::Rack;   // a rack edits its pads (RackPad), not zone 1
}

int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// SAMPLER's START and LENGTH knobs (core/params.cpp kSampler: table entries 4 and 5, bytes 8 and 9).
constexpr int kSamplerStart = 4, kSamplerLength = 5;

}  // namespace

// A silent but programmed lane is still somebody's instrument. Only use an
// untouched sound, with no scene overrides, clip settings or events in any bank.
int Engine::sample_free_track(int source) const {
    const auto& p = *live_;
    for (int n = 1; n < p.track_count; ++n) {
        const int t = (source + n) % p.track_count;
        const auto& tr = p.tracks[t];
        Track init{};
        track_init(init, MachineId(tr.machine), t);
        if (std::memcmp(&tr, &init, sizeof tr)) continue;
        bool free = true;
        for (const auto& scene : p.scenes)
            if (scene.mask[t] || scene.fx_mask[t] || scene.machine[t]) { free = false; break; }
        if (!free) continue;
        for (int pat = 0; pat < kPatternSlots; ++pat) {
            const auto& clip = p.patterns[pat].tracks[t];
            if (clip.length != 16 || clip.mode || clip.speed || clip.follow || !track_empty(p, pat, t)) {
                free = false;
                break;
            }
        }
        if (free) return t;
    }
    return -1;
}

bool Engine::sample_instrument(const SampleResult& r, int dst, bool sliced, bool remix) {
    auto& p = *live_;
    if (dst < 0 || dst >= p.track_count || r.n != 1 || (sliced && !r.ncues)) return false;
    const auto& z = r.z[0];
    const auto* audio = bank_->samples().table().get(z.slot);
    if (!audio || audio->serial != z.serial || expansion_path(z.path)) return false;
    const int pat = p.pattern;
    TrackPattern before{}, after{};
    if (remix) {
        // One 16-step page. Anchor beat one, displace the middle hits and
        // repeat the final pickup. All notes address the actual cue count.
        if (p.pool.used >= kStepPages && !p.patterns[pat].tracks[dst].page[0]) return false;
        track_get(p, pat, dst, before);
        after = before;
        const int slices = std::min(64, sample_slice_count(*audio, 0));
        constexpr int rhythms[][11] = {
            {0, 2, 3, 4, 6, 8, 10, 11, 12, 14, 15},
            {0, 1, 3, 4, 7, 8,  9, 10, 12, 13, 15},
            {0, 2, 4, 5, 6, 8,  9, 11, 12, 13, 14},
        };
        constexpr int orders[][11] = {
            {0, 2, 1, 3, 1, 4, 6, 5, 7, 2, 2},
            {0, 1, 1, 4, 3, 0, 7, 6, 4, 2, 3},
            {0, 6, 2, 3, 2, 4, 5, 1, 6, 7, 7},
        };
        const int variant = (pat + dst) % 3;
        const auto& rhythm = rhythms[variant];
        const auto& order = orders[variant];
        for (int i = 0; i < 11; ++i) {
            Step& s = after.steps[rhythm[i]];
            s.flags = kStepTrig;
            s.note = uint8_t(60 + (order[i] * std::max(1, slices / 8)) % slices);
            s.velocity = uint8_t(rhythm[i] % 4 == 0 ? 116 : rhythm[i] % 2 ? 76 : 96);
            s.length = 1;
            s.prob = 100;
        }
    }
    const int index = project_sample_add(p, z.path);
    if (index < 0) return false;
    p.sample_slot[index] = z.slot;
    p.sample_serial[index] = z.serial;
    auto& tr = p.tracks[dst];
    SoundState old_sound, new_sound;
    sound_capture(tr, old_sound);
    const SampleMap old_map = tr.smap;
    track_init(tr, MachineId::Sampler, dst);
    if (sliced) tr.params[2] = .5f;   // SLICE with AUTO, reading the file's cue marks
    tr.smap.nzones = 1;
    tr.smap.zones[0] = SampleZone{uint8_t(index), 60, 0, 127, 1, 127, 0, {}};
    sound_capture(tr, new_sound);
    undo_->begin_group(sliced ? UndoLabel::SampleEdit : UndoLabel::SampleAssign);
    undo_->push_sound(dst, old_sound, new_sound);
    undo_->push_samples(p, dst, old_map, tr.smap);
    if (remix) {
        track_put(p, pat, dst, after);   // only the preflighted page above
        undo_->push_track_pattern(pat, dst, before, after);
        used_dirty_ = true;
    }
    p.selected = uint8_t(dst);
    apply_machine(dst);
    edited_ = true;
    ++edit_seq_;
    resolve_dirty();
    toast("T%d: %s", dst + 1, remix ? "SLICE REMIX" : sliced ? "SLICE KIT" : "NEW INSTRUMENT");
    return true;
}

int Engine::ed_amount_now() const {
    const SampleEditOp op = SampleEditOp(ed_op_);
    const ChopMode chop = ChopMode(ed_chop_);
    const int steps = sample_edit_amount_steps(op, chop);
    if (steps == 0) return 0;
    const int stored = ed_amt_[ed_op_ < 8 ? ed_op_ : 0][op == SampleEditOp::Chop ? ed_chop_ & 3 : 0];
    return stored == 0 ? sample_edit_amount_default(op, chop) : clampi(stored - 1, 0, steps - 1);
}

void Engine::sample_edit_command(const Command& c) {
    Project& p = *live_;
    if (c.type == Cmd::SampleEditSet) {
        if (ed_preview_.token) {
            ed_text_[0] = 0;
            if (aud_state_ == 2 && aud_entry_ == -1) bank_->audition_stop();
        }
        ed_preview_ = {};
        const bool turn = c.b == 1;
        switch (c.param) {
            case kEdOp: ed_op_ = uint8_t(clampi((turn ? int(ed_op_) + c.a : c.a), 0, kSampleEditOps - 1)); break;
            case kEdChop: ed_chop_ = uint8_t(clampi((turn ? int(ed_chop_) + c.a : c.a), 0, kChopModes - 1)); break;
            case kEdAmount: {
                const SampleEditOp op = SampleEditOp(ed_op_);
                const int steps = sample_edit_amount_steps(op, ChopMode(ed_chop_));
                if (steps == 0) break;
                const int v = clampi(turn ? ed_amount_now() + c.a : c.a, 0, steps - 1);
                ed_amt_[ed_op_][op == SampleEditOp::Chop ? ed_chop_ & 3 : 0] = int8_t(v + 1);
                break;
            }
            default: break;
        }
        return;
    }
    // SampleEdit
    const int t = c.track;
    if (t >= p.track_count) return;
    if (!plays_samples(p, t)) {
        toast("%s takes no samples", track_shown(p, t).s);
        return;
    }
    if (sample_busy_ || kit_busy_) {
        toast("Still working on samples");
        return;
    }
    const int z = c.a < 0 ? 0 : c.a;
    SampleMap m{};
    project_sample_map(p, t, m);
    if (z >= m.nzones) {
        toast("%s: no sample to edit", track_shown(p, t).s);
        return;
    }
    const auto index = p.tracks[t].smap.zones[z].slot;
    if (index < kProjectSamples && expansion_path(p.sample_path[index])) {
        toast("Expansion is read-only");
        return;
    }
    const SampleData* d = bank_->samples().table().get(m.zones[z].slot);
    if (d == nullptr || (m.zones[z].serial != 0 && d->serial != m.zones[z].serial)) {
        toast("%s: sample not loaded", track_shown(p, t).s);
        return;
    }
    const SampleEditOp op = SampleEditOp(ed_op_);
    auto& q = ed_preview_;
    const bool valid = q.token && q.token == c.b && q.track == t && p.selected == t &&
                       q.slot == m.zones[z].slot && q.serial == d->serial && z == 0;
    const bool slice = c.param == kEdSliceKit || c.param == kEdSliceRemix;
    if (slice) {
        if (op != SampleEditOp::Chop || z || p.selected != t || (c.b && !valid)) {
            toast("Select CHOP on the source track");
            return;
        }
        if (sample_free_track(t) < 0) { toast("No empty track for slices"); return; }
    } else if (c.param == kEdListen || c.param == kEdUseBpm || c.param == kEdUseLoop) {
        if (!valid) { toast("Preview changed, try again"); return; }
        if (c.param == kEdListen) {
            uint32_t first = q.start, end = q.end;
            if (q.points && std::isfinite(c.f) && c.f >= 0 && c.f <= 1) {
                const uint32_t frame = uint32_t(c.f * float(d->frames));
                int i = 0;
                while (i < q.points && frame >= q.marks[i]) ++i;
                first = i ? q.marks[i - 1] : 0;
                end = i < q.points ? q.marks[i] : d->frames;
                toast("SLICE %d / %d", i + 1, q.points + 1);
            }
            if (end > first && end <= d->frames) {
                ++aud_seq_;
                bank_->audition_stop();
                bank_->audition_play(q.slot, q.serial, first, end);
                aud_state_ = 2;
                aud_entry_ = -1;
            }
            return;
        }
        if (c.param == kEdUseBpm) {
            if (op != SampleEditOp::Bpm || MachineId(p.tracks[t].machine) != MachineId::Loop || !q.beat_index) return;
            if (edit_slot(t, 3) != &p.tracks[t].params[3]) {
                toast("Scene controls BEATS");
                return;
            }
            undo_->begin_group(UndoLabel::Param);
            edit_param(t, 3, (float(q.beat_index) + .5f) / mach::kLoopBeatChoices, true);
            edited_ = true;
            ++edit_seq_;
            resolve_dirty();
            toast("LOOP: %d BEATS", int(mach::kLoopBeats[q.beat_index]));
            return;
        }
        if (op != SampleEditOp::Trim || q.start >= q.end || q.end > d->frames) return;
    } else if (c.param == kEdPreview) {
        if ((op != SampleEditOp::Trim && op != SampleEditOp::Chop) || z != 0) return;
    } else if (c.param != 0) return;
    StorageRequest r{};
    r.op = StorageOp::SampleEdit;
    r.slot = uint8_t(t);
    r.flag = uint8_t(z);
    r.edit.preview = c.param == kEdPreview;
    r.edit.op = ed_op_;
    r.edit.chop = ed_chop_;
    r.edit.amount = uint8_t(ed_amount_now());
    r.edit.root = p.tracks[t].smap.zones[z].root;
    r.edit.bank_slot = m.zones[z].slot;
    r.edit.serial = d->serial;
    r.edit.bpm = op == SampleEditOp::Chop && q.points && q.slot == r.edit.bank_slot &&
                 q.track == t && q.serial == d->serial && q.chop_bpm > 0 && !r.edit.preview ? q.chop_bpm : tempo();
    if (op == SampleEditOp::Trim) {
        // What the SAMPLER plays in ONE and MULTI (machines/sampler.cpp setup): START into the file,
        // then LENGTH of the rest. One zone only: START and LENGTH are the track's, not a zone's.
        const Track& tr = p.tracks[t];
        const MachineId mt = MachineId(tr.machine);
        switch (sample_trim_status(mt, m.nzones, tr.params[kSampleTrimModeParam], d->frames > 0)) {
            case kSampleTrimMachine: toast("TRIM: SAMPLER tracks only"); return;
            case kSampleTrimZones: toast("TRIM: one zone only"); return;
            case kSampleTrimSlice: toast("TRIM: choose ONE or MULTI instead of SLICE"); return;
            case kSampleTrimNoSample: toast("TRIM: no sample to edit"); return;
            case kSampleTrimReady: break;
        }
        const int sb = param_byte(param_def(mt, kSamplerStart), tr.params[kSamplerStart]);
        const int lb = param_byte(param_def(mt, kSamplerLength), tr.params[kSamplerLength]);
        const float start = float(sb) * (1.0f / 127.0f), length = lb == 0 ? 1.0f / 127.0f : float(lb) * (1.0f / 127.0f);
        uint32_t st = uint32_t(start * float(d->frames));
        if (st >= d->frames) st = d->frames - 1;
        uint32_t en = st + uint32_t(length * float(d->frames - st) + 0.5f);
        if (en <= st) en = st + 1;
        if (en > d->frames) en = d->frames;
        if (r.edit.preview) r.edit.amount = uint8_t(bar16());
        if (c.param == kEdUseLoop) { st = q.start; en = q.end; }
        if (!r.edit.preview && st == 0 && en == d->frames) {
            toast(c.param == kEdUseLoop ? "Loop already fills the file" : "TRIM: set START or LENGTH first");
            return;
        }
        r.edit.start = st;
        r.edit.end = en;
    }
    if (!to_samples.push(r)) {
        toast("Storage busy, try again");
        return;
    }
    q = {};
    ed_slice_kit_ = slice;
    ed_slice_remix_ = c.param == kEdSliceRemix;
    ed_slice_edit_ = edit_seq_;
    sample_target_set(t);
    ed_analysis_ = r.edit.preview || op == SampleEditOp::Bpm;
    if (ed_analysis_ || slice) {
        q.slot = r.edit.bank_slot;
        q.serial = d->serial;
        q.track = uint8_t(t);
    }
    sample_busy_ = true;
    ed_trim_ = op == SampleEditOp::Trim;
    std::snprintf(ed_text_, sizeof ed_text_, "WORKING");
}

void Engine::sample_edit_result(const SampleResult& r) {
    Project& p = *live_;
    sample_busy_ = false;
    const bool slice = ed_slice_kit_;
    ed_slice_kit_ = false;
    const bool trim = ed_trim_;
    ed_trim_ = false;
    const bool analysis = ed_analysis_;
    ed_analysis_ = false;
    auto& q = ed_preview_;
    if (!sample_target_matches(sample_target_, r.track)) {
        q = {};
        ed_text_[0] = 0;
        toast("Sample target changed");
        preset_samples_send();
        return;
    }
    if (analysis && q.serial == 0) {
        ed_text_[0] = 0;
        preset_samples_send();
        return;
    }
    if (!r.ok) {
        const char* why = "";
        switch (r.err) {
            case 255: why = "Sample changed, try again"; break;
            case kEditErrNoPulse: why = "NO TEMPO FOUND"; break;
            case kEditErrNoPoints: why = "NO SLICE POINTS FOUND"; break;
            case kEditErrWrite: why = "CANNOT WRITE Samples/Edited"; break;
            case kEditErrTooLong: why = "SAMPLE LONGER THAN 2 MIN"; break;
            default: why = sample_load_text(SampleLoad(r.err)); break;
        }
        std::snprintf(ed_text_, sizeof ed_text_, "FAILED");
        toast("%s: %.24s", sample_edit_op_name(SampleEditOp(r.op)), why);
        preset_samples_send();
        return;
    }
    if (slice) {
        SampleMap current{};
        if (r.track < p.track_count) project_sample_map(p, r.track, current);
        const bool same = ed_slice_edit_ == edit_seq_ && r.track == p.selected && current.nzones &&
                          q.serial && current.zones[0].serial == q.serial && current.zones[0].slot == q.slot;
        const bool made = same && sample_instrument(r, sample_free_track(r.track), true, ed_slice_remix_);
        if (!made) toast("Saved to Edited only: check track and space");
        std::snprintf(ed_text_, sizeof ed_text_, "%s", made ? "DONE" : "FILE ONLY");
        q = {};
        preset_samples_send();
        return;
    }
    if (analysis) {
        const auto* src = bank_->samples().table().get(q.slot);
        if (!src || src->serial != q.serial) {
            ed_text_[0] = 0;
            preset_samples_send();
            return;
        }
        ed_generation_ = ed_generation_ >= INT32_MAX ? 1 : ed_generation_ + 1;
        q.token = ed_generation_;
        if (r.op == uint8_t(SampleEditOp::Chop)) {
            q.chop_bpm = r.bpm;
            q.points = r.ncues;
            std::memcpy(q.marks, r.marks, sizeof q.marks);
            std::snprintf(ed_text_, sizeof ed_text_, "%d SLICES", int(q.points) + 1);
            toast("Tap waveform to audition");
        } else if (r.op == uint8_t(SampleEditOp::Trim)) {
            q.start = r.start;
            q.end = r.end;
            std::snprintf(ed_text_, sizeof ed_text_, "%.2f S", double(q.end - q.start) / src->rate);
            toast("Tap waveform to hear loop");
        } else {
            // LOOP stores a beat count, never an arbitrary BPM. Decline an
            // ambiguous fit instead of silently shifting project tempo.
            const double beats = double(src->frames) * r.bpm / (60.0 * src->rate);
            for (int i = 1; i < mach::kLoopBeatChoices; ++i)
                if (std::fabs(beats - mach::kLoopBeats[i]) <= mach::kLoopBeats[i] * .03) q.beat_index = uint8_t(i);
        }
        if (r.op != uint8_t(SampleEditOp::Bpm)) {
            preset_samples_send();
            return;
        }
        std::snprintf(ed_text_, sizeof ed_text_, "%.1f BPM", double(r.bpm));
        toast("%.24s: %.1f BPM (%d%% sure)", r.what, double(r.bpm), int(r.conf * 100.0f + 0.5f));
        preset_samples_send();
        return;
    }
    const int placed = sample_place(r);   // the zone plays the new file; one undo step (SampleEdit)
    if (placed > 0) {
        const int t = r.track;
        if (trim) {   // the file is the region now: START and LENGTH back to the whole of it
            edit_param(t, kSamplerStart, 0.0f, true);
            edit_param(t, kSamplerLength, 1.0f, true);
        }
        switch (SampleEditOp(r.op)) {
            case SampleEditOp::Chop: std::snprintf(ed_text_, sizeof ed_text_, "%d SLICES", int(r.ncues) + 1); break;
            case SampleEditOp::Normalise: std::snprintf(ed_text_, sizeof ed_text_, "WAS %.1fdB", double(r.peak_db)); break;
            default: std::snprintf(ed_text_, sizeof ed_text_, "DONE"); break;
        }
        if (SampleEditOp(r.op) == SampleEditOp::Chop)
            toast("%s: %d slices%s -> %.24s", track_shown(p, t).s, int(r.ncues) + 1,
                  r.bpm > 0.0f ? " at the sample's tempo" : "", r.what);
        else
            toast("%s: %s -> %.24s", track_shown(p, t).s, sample_edit_op_name(SampleEditOp(r.op)), r.what);
        // The list of the folder shown may be Edited/ itself: read it again.
        StorageRequest q{};
        q.op = StorageOp::SampleScan;
        q.flag = 0;
        to_samples.push(q);
    } else {
        std::snprintf(ed_text_, sizeof ed_text_, "FAILED");
    }
    preset_samples_send();
}

void Engine::build_view_edit(EngineView& v) const {
    const auto& q = ed_preview_;
    const bool visible = q.token && q.track == v.sample_track && wave_slot_ == q.slot &&
                         wave_serial_ == q.serial && v.smp_frames;
    v.ed_token = visible ? q.token : 0;
    v.ed_points = visible ? q.points : 0;
    v.ed_beats = visible ? uint8_t(mach::kLoopBeats[q.beat_index]) : 0;
    v.ed_loop_start = visible ? q.start : 0;
    v.ed_loop_end = visible ? q.end : 0;
    if (v.ed_points) std::memcpy(v.ed_marks, q.marks, sizeof q.marks);
    v.ed_op = ed_op_;
    v.ed_chop = ed_chop_;
    v.ed_amount = uint8_t(ed_amount_now());
    std::memcpy(v.ed_text, ed_text_, sizeof v.ed_text);
    if (q.token && !visible) v.ed_text[0] = 0;
}

}  // namespace kern
