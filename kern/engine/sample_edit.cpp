// KERN: SAMPLE EDIT on the audio thread (docs/concept/32-sample-edit.md, BACKLOG SM25). The rig's
// page state (operation, chop mode, AMOUNT), the request to the storage thread (which reads the
// sample from the bank, edits it and writes a new file: storage_sample_edit.cpp) and its answer,
// put on the track as one undo step. Nothing here allocates or touches a file.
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
    if (sample_busy_) {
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
    const SampleData* d = bank_->samples().table().get(m.zones[z].slot);
    if (d == nullptr || (m.zones[z].serial != 0 && d->serial != m.zones[z].serial)) {
        toast("%s: sample not loaded", track_shown(p, t).s);
        return;
    }
    const SampleEditOp op = SampleEditOp(ed_op_);
    StorageRequest r{};
    r.op = StorageOp::SampleEdit;
    r.slot = uint8_t(t);
    r.flag = uint8_t(z);
    r.edit.op = ed_op_;
    r.edit.chop = ed_chop_;
    r.edit.amount = uint8_t(ed_amount_now());
    r.edit.root = p.tracks[t].smap.zones[z].root;
    r.edit.bank_slot = m.zones[z].slot;
    r.edit.serial = d->serial;
    r.edit.bpm = tempo();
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
        if (st == 0 && en == d->frames) {
            toast("TRIM: set START or LENGTH first");
            return;
        }
        r.edit.start = st;
        r.edit.end = en;
    }
    if (!to_samples.push(r)) {
        toast("Storage busy, try again");
        return;
    }
    sample_busy_ = true;
    ed_trim_ = op == SampleEditOp::Trim;
    std::snprintf(ed_text_, sizeof ed_text_, "WORKING");
}

void Engine::sample_edit_result(const SampleResult& r) {
    Project& p = *live_;
    sample_busy_ = false;
    const bool trim = ed_trim_;
    ed_trim_ = false;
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
    if (r.n == 0) {   // FIND BPM: nothing written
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
    v.ed_op = ed_op_;
    v.ed_chop = ed_chop_;
    v.ed_amount = uint8_t(ed_amount_now());
    std::memcpy(v.ed_text, ed_text_, sizeof v.ed_text);
}

}  // namespace kern
