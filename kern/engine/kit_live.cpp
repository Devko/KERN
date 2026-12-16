// The audio thread owns kit_transfer until it posts a request, then again after the reply.
#include "engine.hpp"
#include "../core/project_samples.hpp"
#include "machine_bank.hpp"
#include "samples.hpp"
#include <cstring>

namespace kern {
void Engine::xp_kit_command(const Command& c) {
    if (kit_busy_ || sample_busy_ || c.a < 1 || c.a > 32) { toast("Kit busy or invalid slot"); return; }
    const bool save = c.param == kXpSave;
    if (!save && playing_) { toast("Stop to load a saved kit"); return; }
    const int t = c.track;
    auto& p = *live_;
    xp_cancel();
    if (save) {
        const auto* d = xp_sound(t);
        auto& kit = kit_transfer.file;
        kit = {};
        const auto& map = p.tracks[t].smap;
        if (!map.nzones || map.nzones > kSampleZones) { toast("Assign samples first"); return; }
        if (!d || !d->kit) {
            kit.count = map.nzones;
            for (int i=0;i<kit.count;++i) {
                const auto& z = map.zones[i];
                if (z.slot>=kProjectSamples || !p.sample_path[z.slot][0] || xpm_path(p.sample_path[z.slot])) {
                    toast("Missing or invalid sample"); return;
                }
                std::memcpy(kit.zones[i].path,p.sample_path[z.slot],kSamplePathLen);
                kit.zones[i].zone = z;
            }
        } else {
            const int id = map.zones[0].slot;
            std::memcpy(kit.program,p.sample_path[id],sizeof kit.program);
            for (const auto& x : p.xpads) {
                if (!x.active || x.kit != p.kit_live || x.track != t || x.program != id || x.note > 128) continue;
                auto& h = kit.hits[x.note];
                h.active = 1;
                h.pad = x.pad;
                h.shape = x.shape;
                if (x.note == 128) kit.performance = x.performance;
                h.lo = x.lo;
                if (h.lo && x.replacement < kProjectSamples)
                    std::memcpy(h.path,p.sample_path[x.replacement],sizeof h.path);
            }
        }
    }
    StorageRequest r{};
    r.op = save ? StorageOp::KitSave : StorageOp::KitLoad;
    r.index = int16_t(c.a);
    r.slot = uint8_t(t);
    if (!to_samples.push(r)) { toast("Storage busy"); return; }
    kit_target_ = p.kit_live;
    kit_busy_ = true;
    kit_invalid_ = false;
}

void Engine::xp_kit_result(const SampleResult& r) {
    kit_busy_ = false;
    if (r.audition == 7) { toast(r.ok ? "Kit saved" : "Kit save failed"); return; }
    if (!r.ok) { toast(r.err ? "MISSING kit sample" : "Kit unavailable"); return; }
    const int t = r.track;
    auto& p = *live_;
    if (kit_invalid_ || playing_ || t != p.selected || t >= p.track_count || kit_target_ != p.kit_live ||
        MachineId(p.tracks[t].machine) != MachineId::Sampler) { toast("Kit load cancelled"); return; }

    // Check the whole transfer before changing the assignment. Repeated paths share a slot.
    const auto& kit = kit_transfer.file;
    if (kit.count) {
        int need = 0, available = 0;
        for (const auto& path : p.sample_path) if (!path[0]) ++available;
        for (int i=0; i<r.n; ++i) {
            const auto& z = r.z[i];
            const auto* d = bank_->samples().table().get(z.slot);
            if (!d || d->kit || d->serial != z.serial) { toast("Sample unavailable"); return; }
            bool found = false;
            for (const auto& path : p.sample_path) if (!std::strcmp(path,z.path)) { found = true; break; }
            for (int j=0; j<i; ++j) if (!std::strcmp(r.z[j].path,z.path)) found = true;
            if (!found) ++need;
        }
        if (need > available) { toast("No room for multisample"); return; }
        if (sample_place(r) <= 0) return;
        constexpr float multi = 2.5f / 3.f;
        undo_->push_param(t,2,p.tracks[t].params[2],multi,frame_,false);
        p.tracks[t].params[2] = multi;
        pad_cache_[t].kit = -1;
        resolve_dirty();
        toast("Multisample loaded");
        return;
    }
    int edits = 0, free = 0, count = 0;
    const char* names[129]{};
    for (const auto& x : p.xpads) if (!x.active || (x.track == t && x.kit == p.kit_live)) ++free;
    for (int i=128; i>=0; --i) {
        const auto& h = kit.hits[i];
        if (h.active) ++edits;
        if (i != 128 && !(h.active && h.lo)) continue;
        const auto* d = bank_->samples().table().get(kit_transfer.slots[i]);
        if (!d || d->serial != kit_transfer.serials[i] || (i == 128 && !d->kit)) {
            toast("Kit sample unavailable"); return;
        }
        const char* path = i == 128 ? kit.program : h.path;
        bool found = false;
        for (const auto& s : p.sample_path) if (!std::strcmp(s,path)) { found = true; break; }
        for (int j=0; j<count; ++j) if (!std::strcmp(names[j],path)) found = true;
        if (!found) names[count++] = path;
    }
    int space = 0;
    for (const auto& path : p.sample_path) if (!path[0]) ++space;
    if (edits > free || count > space) { toast("No room for kit"); return; }
    if (sample_place(r) <= 0) return;
    undo_->push_kit_pads(p, t, false);
    for (auto& x : p.xpads) if (x.active && x.track == t && x.kit == p.kit_live) x = {};
    for (int i=0; i<=128; ++i) {
        const auto& h = kit.hits[i];
        if (!h.active) continue;
        auto* x = xp_edit(t,i,true);
        if (!x) continue;
        x->pad = h.pad;
        x->shape = h.shape;
        if (i == 128) x->performance = kit.performance;
        if (h.lo) {
            const int id = project_sample_add(p,h.path);
            if (id < 0) continue;
            p.sample_slot[id] = kit_transfer.slots[i];
            p.sample_serial[id] = kit_transfer.serials[i];
            x->replacement = uint8_t(id);
            x->lo = h.lo;
        }
    }
    undo_->push_kit_pads(p, t, true);
    pad_cache_[t].kit = -1;
    resolve_dirty();
    toast("Kit loaded");
}
} // namespace kern
