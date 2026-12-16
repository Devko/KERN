// Expansion audition never edits the live map. Only an explicit assign commits it.
#include "engine.hpp"
#include "kit_phrase.hpp"
#include "machine_bank.hpp"
#include "samples.hpp"
#include "../core/project_samples.hpp"
#include "track_rt.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace kern {
const SampleData* Engine::xp_sound(int t, bool preview) const {
    if (t < 0 || t >= live_->track_count || MachineId(live_->tracks[t].machine) != MachineId::Sampler) return nullptr;
    int slot;
    uint32_t serial;
    if (preview && hear_.track == t && hear_.serial) {
        slot = hear_.slot;
        serial = hear_.serial;
    } else {
        const auto& m = live_->tracks[t].smap;
        if (m.nzones != 1 || m.zones[0].slot >= kProjectSamples) return nullptr;
        const auto i = m.zones[0].slot;
        slot = live_->sample_slot[i];
        serial = live_->sample_serial[i];
    }
    const auto* d = bank_->samples().table().get(slot);
    return d && serial && d->serial == serial ? d : nullptr;
}

void Engine::xp_bar(int frames) {
    auto& q = pending_sound_;
    if (!q.ready) return;
    if (q.track != live_->selected || !sample_target_matches(q.target, q.track) ||
        MachineId(live_->tracks[q.track].machine) != MachineId::Sampler) { q.ready = false; return; }
    if (playing_ && song_ticks_ + double(frames)/tick_frames() <= q.due) return;
    q.ready = false;
    const auto& z = q.result.z[0];
    const auto* d = bank_->samples().table().get(z.slot);
    if (!d || d->serial != z.serial) { toast("Queued sample unavailable"); return; }
    sample_result_assign(q.result);
}

void Engine::xp_cancel() {
    if (kit_busy_) kit_invalid_ = true;
    pending_sound_.ready = false;
    pending_sound_.cancelled = true;
    if (hear_.track < 0) return;
    if (hear_.serial) {
        auto& m = bank_->track(hear_.track).sampler;
        for (int i = 0; i < mach::Sampler::kSlots; ++i) m.choke(i);
    }
    hear_ = {};
    ++aud_seq_;
    aud_end_due_ = true;
    resolve_dirty();
}

XpadEdit* Engine::xp_edit(int t, int note, bool create) {
    auto& p = *live_;
    const auto& m = p.tracks[t].smap;
    if (m.nzones != 1 || note < 0 || note > 128) return nullptr;
    const auto id = m.zones[0].slot;
    XpadEdit* spare = nullptr;
    for (auto& x : p.xpads) {
        if (!x.active) { if (!spare) spare = &x; continue; }
        if (x.track == t && x.kit == p.kit_live && x.program == id && x.note == note) return &x;
    }
    if (!create || !spare) return nullptr;
    *spare = {};
    spare->active = 1;
    spare->kit = p.kit_live;
    spare->track = uint8_t(t);
    spare->program = id;
    spare->note = uint8_t(note);
    return spare;
}

void Engine::xp_command(const Command& c) {
    const int t = c.track;
    if (c.param == kXpCancel) { xp_cancel(); return; }
    if (c.param == kXpKeep) {
        if (hear_.track == t) hear_.lease = frame_ + uint64_t(rate_ * 2);
        return;
    }
    if (t >= live_->track_count || t != live_->selected || MachineId(live_->tracks[t].machine) != MachineId::Sampler) {
        toast("Choose a SAMPLER track"); return;
    }
    if (c.param == kXpSave || c.param == kXpLoad) { xp_kit_command(c); return; }
    if (kit_busy_) return;
    if (c.param == kXpGroove) {
        hear_.pattern = std::clamp(int(c.step),0,6);
        if (hear_.track == t && hear_.serial) { hear_.next = 0; hear_.hit = frame_; }
        return;
    }
    const SampleData* d = xp_sound(t);
    const auto* drum = d && d->kit && !d->kit->keygroup ? d->kit : nullptr;
    if (c.param == kXpHear || c.param == kXpSwap) {
        if (sample_busy_) { toast("Samples busy"); return; }
        const int i = c.a;
        if (!slist_->filter || uint32_t(c.b) != slist_->gen || i < 0 || i >= slist_->count ||
            (slist_->e[i].flags & kSampleEntryDir)) { toast("Select the sound again"); return; }
        StorageRequest r{};
        r.index = i;
        r.gen = slist_->gen;
        if (c.param == kXpSwap) {
            if (!drum || c.step >= 128 || !drum->notes[c.step].count || (slist_->e[i].flags & kSampleEntryKit) ||
                !(c.f >= 1 && c.f <= 127)) { toast("Choose a drum pad and WAV"); return; }
            r.op = StorageOp::SampleAssign;
            r.flag = 127; // Storage returns zone 126, outside the ordinary zone range.
            r.slot = uint8_t(t);
            if (!to_samples.push(r)) { toast("Storage busy"); return; }
            xp_cancel();
            sample_target_set(t);
            swap_note_ = c.step;
            swap_parent_ = d->serial;
            swap_lo_ = int(c.f);
            sample_busy_ = true;
        } else {
            xp_cancel();
            r.op = StorageOp::SampleAudition;
            r.flag = 2;
            r.slot = ++aud_seq_;
            if (!to_samples.push(r)) { toast("Storage busy"); return; }
            bank_->audition_stop();
            aud_state_ = 0;
            aud_entry_ = -1;
            aud_end_due_ = false;
            hear_.track = t;
            hear_.entry = i;
            hear_.pattern = std::clamp(int(c.step),0,6);
            hear_.gen = r.gen;
            hear_.lease = frame_ + uint64_t(rate_ * 10);
        }
        return;
    }
    const bool keys = d && d->kit && d->kit->keygroup && c.a == 128;
    if (!keys && (!drum || unsigned(c.a) >= 128 || !drum->notes[c.a].count)) return;
    if (!keys) last_pad_[t] = uint8_t(c.a);
    if (c.param == kXpSelect) return;
    const bool shape = c.param == kXpShape && c.step < XpadShape::fields;
    const bool perf = keys && c.param == kXpPerformance && c.step < KeyPerformance::fields;
    if (!perf && !shape && c.param != kXpReset && (keys || c.param != kXpPad || c.step > kPadFChoke)) return;
    auto* x = xp_edit(t, c.a, c.param != kXpReset);
    if (!x) { if (c.param != kXpReset) toast("Pad edit table full"); return; }
    if (c.param == kXpReset) *x = {};
    else if (perf) x->performance.set(c.step,x->performance.get(c.step)+std::clamp(int(c.b),-127,127));
    else if (shape) x->shape.set(c.step, x->shape.get(c.step) + std::clamp(int(c.b),-127,127));
    else {
        SampleZone z{};
        z.pad = x->pad;
        pad_field_set(z, c.step, pad_field_get(z,c.step) + std::clamp(int(c.b), -127, 127));
        x->pad = z.pad;
    }
    SampleZone check{};
    check.pad = x->pad;
    const XpadShape empty{};
    const KeyPerformance normal{};
    if (!std::memcmp(&x->performance,&normal,sizeof normal) && pad_is_default(check) && !x->lo && !std::memcmp(&x->shape,&empty,sizeof empty)) *x = {};
    pad_cache_[t].kit = -1;
    edited_ = true;
    ++edit_seq_;
    resolve_dirty();
}

void Engine::xp_result(const SampleResult& r) {
    if (r.audition == 6) {
        if (hear_.track < 0 || r.track != aud_seq_) return;
        const int t = hear_.track;
        const auto* d = bank_->samples().table().get(r.z[0].slot);
        if (!r.ok || !d || d->serial != r.z[0].serial || t != live_->selected) {
            xp_cancel();
            toast("%s", r.err && r.err != 255 ? sample_load_text(SampleLoad(r.err)) : "Select again");
            return;
        }
        hear_.slot = r.z[0].slot;
        hear_.serial = d->serial;
        auto* current = xp_sound(t);
        const float ref = current && current->rms > .0001f ? current->rms : .125f;
        hear_.gain = d->rms > .0001f ? std::clamp(ref / d->rms, .25118864f, 1.9952623f) : 1.f;
        hear_.next = playing_ ? -1 : 0;
        hear_.hit = frame_;
        resolve_dirty();
        return;
    }
    sample_busy_ = false;
    const int note = swap_note_;
    swap_note_ = -1;
    const int t = r.track;
    const auto* d = xp_sound(t);
    if (!sample_target_matches(sample_target_, t) || !r.ok || !r.n || !d || !d->kit ||
        d->serial != swap_parent_ || note < 0 || xpm_path(r.z[0].path)) {
        toast("Pad unchanged"); return;
    }
    const int id = project_sample_add(*live_, r.z[0].path);
    auto* x = id < 0 ? nullptr : xp_edit(t, note, true);
    if (!x) { toast("No room for replacement"); return; }
    live_->sample_slot[id] = r.z[0].slot;
    live_->sample_serial[id] = r.z[0].serial;
    x->lo = uint8_t(swap_lo_);
    x->replacement = uint8_t(id);
    pad_cache_[t].kit = -1;
    edited_ = true;
    ++edit_seq_;
    resolve_dirty();
    toast("Note %d: WAV from velocity %d", note, swap_lo_);
}

void Engine::xp_map(int t, SampleMap& map) {
    auto& sampler = bank_->track(t).sampler;
    sampler.key_performance(nullptr);
    sampler.kit_shapes(nullptr);
    sampler.kit_pads(nullptr);
    sampler.kit_swaps(nullptr);
    sampler.kit_trim(1.f);
    if (hear_.track == t && hear_.serial && xp_sound(t, true)) {
        map = {};
        map.nzones = 1;
        map.zones[0] = kZoneDefault;
        map.zones[0].slot = hear_.slot;
        map.zones[0].serial = hear_.serial;
        sampler.kit_trim(hear_.gain);
        return;
    }
    const auto* d = xp_sound(t);
    if (!d || !d->kit) return;
    auto& cache = pad_cache_[t];
    if (cache.serial != d->serial || cache.kit != live_->kit_live) {
        cache = {};
        cache.kit = live_->kit_live;
        cache.serial = d->serial;
        for (auto& x : live_->xpads) {
            if (!x.active || x.kit != cache.kit || x.track != t || x.note > 128 ||
                x.program != live_->tracks[t].smap.zones[0].slot) continue;
            cache.shapes[x.note] = x.shape;
            if (x.note == 128) { cache.performance = x.performance; continue; }
            cache.mix[x.note] = x.pad;
            if (x.lo && x.replacement < kProjectSamples)
                cache.swaps[x.note] = {live_->sample_slot[x.replacement], x.lo, 127, live_->sample_serial[x.replacement]};
        }
    }
    if (d->kit->keygroup) sampler.key_performance(&cache.performance);
    sampler.kit_shapes(cache.shapes);
    sampler.kit_pads(cache.mix);
    sampler.kit_swaps(cache.swaps);
}

void Engine::xp_tick() {
    int t = hear_.track;
    if (t < 0) return;
    if (t != live_->selected || frame_ >= hear_.lease || tr_[t].machine != MachineId::Sampler) { xp_cancel(); return; }
    if (playing_) hear_.next = -1;
    if (!hear_.serial || hear_.next < 0 || frame_ < hear_.hit) return;
    const auto* d = xp_sound(t,true);
    if (!d) { xp_cancel(); return; }
    mach::Trig hit{};
    auto& sampler = bank_->track(t).sampler;
    if (!d->kit) {
        hit.note = 60;
        hit.velocity = 100;
        hit.gate_frames = uint32_t(tick_frames()*36);
        sampler.trigger(hit);
        hear_.next = -1;
        return;
    }
    const auto& kit = *d->kit;
    const auto step = kit_phrase(hear_.pattern,hear_.next,kit.keygroup,live_->key_root,live_->key_scale);
    hit.gate_frames = uint32_t(tick_frames()*step.gate);
    auto play = [&](int note) {
        const auto& mapped = kit.notes[note];
        int delta = 128;
        for (int l=0;l<mapped.count;++l) {
            const auto& layer = mapped.layers[l];
            const int v = std::clamp(step.velocity,layer.lo,layer.hi);
            if (std::abs(v-step.velocity)<delta) { hit.velocity = uint8_t(v); delta = std::abs(v-step.velocity); }
        }
        hit.note = uint8_t(note);
        sampler.trigger(hit);
    };
    if (!kit.keygroup && step.mask) {
        int pad[4]{}, n = 0;
        for (int i=0;i<128 && n<4;++i) if (kit.notes[i].count) pad[n++]=i;
        int played = 0;
        for (int i=0;n && i<4;++i) if ((step.mask & (1<<i)) && !(played & (1<<(i%n)))) {
            play(pad[i%n]);
            played |= 1<<(i%n);
        }
    }
    bool used[128]{};
    for (int i=0;i<step.n;++i) {
        int best = 1000, picked = -1;
        for (int k=0;k<128;++k) if (kit.notes[k].count && !used[k]) {
            int score = std::abs(k-step.notes[i]);
            if (score%12) score += 128;
            if (score<best) { best=score; picked=k; }
        }
        if (picked>=0 && (!i || best<128)) { used[picked]=true; play(picked); }
    }
    if (++hear_.next >= step.length) hear_.next = -1;
    hear_.hit += uint64_t(tick_frames()*step.ticks);
}

void Engine::xp_view(EngineView& v) {
    const int t = live_->selected;
    const auto* current = xp_sound(t);
    const auto* d = xp_sound(t,true);
    v.xpm_drum = current && current->kit && !current->kit->keygroup;
    v.xpm_kind = d && d->kit ? (d->kit->keygroup ? 2 : 1) : 0;
    v.xpm_preview = hear_.track == t && hear_.serial;
    v.xpm_loading = hear_.track == t && !hear_.serial;
    v.xp_preview_row = hear_.track == t && hear_.gen == slist_->gen ? uint16_t(hear_.entry + 1) : 0;
    v.xpm_trim = v.xpm_preview ? 20.f*std::log10(hear_.gain) : 0.f;
    std::memset(v.xpm_notes,255,sizeof v.xpm_notes);
    if (v.xpm_kind == 1) for (int i=0; i<128; ++i) {
        auto& note = d->kit->notes[i];
        if (note.count && unsigned(note.pad)<128) v.xpm_notes[note.pad] = uint8_t(i);
    }
    v.xpm_note = 255;
    v.xpm_swap = 0;
    std::memset(v.xpm_mix,0,sizeof v.xpm_mix);
    std::memset(v.xpm_shape,0,sizeof v.xpm_shape);
    std::memset(v.xp_perf,0,sizeof v.xp_perf);
    if (!v.xpm_drum) {
        if (current && current->kit && current->kit->keygroup)
            if (auto* x = xp_edit(t,128,false)) {
                std::memcpy(v.xpm_shape,&x->shape,sizeof x->shape);
                std::memcpy(v.xp_perf,&x->performance,sizeof x->performance);
            }
        return;
    }
    int note = last_pad_[t];
    if (!current->kit->notes[note].count) {
        note = 0;
        while (note<128 && !current->kit->notes[note].count) ++note;
        if (note == 128) return;
    }
    v.xpm_note = uint8_t(note);
    if (auto* x = xp_edit(t,note,false)) {
        SampleZone z{};
        z.pad = x->pad;
        for (int i=0;i<=kPadFChoke;++i) v.xpm_mix[i] = int8_t(pad_field_get(z,i));
        v.xpm_swap = x->lo;
        std::memcpy(v.xpm_shape,&x->shape,sizeof x->shape);
    }
}
} // namespace kern
