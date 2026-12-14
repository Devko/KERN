// The USER effect presets on the engine's side (FX7b, docs/concept/40-effects-backlog.md §4;
// engine/fx_user_store.hpp has the card's side): the library's copy, saving a slot as a preset, deleting
// one, and the answers' toasts. Loading one is Cmd::FxPreset (fx_engine.cpp), from the copy.
#include <cstdio>
#include <cstring>

#include "../core/presets.hpp"
#include "engine.hpp"
#include "track_rt.hpp"

namespace kern {

namespace {

// The slot Cmd::FxUser names (FxSet's kFxTgt*) as the command's track sees it; null where there is none.
const mach::FxSlot* slot_of(const Project& p, int tgt, int t) {
    const bool track_ok = t >= 0 && t < p.track_count;
    if ((tgt == kFxTgtInsert1 || tgt == kFxTgtInsert2) && track_ok) return &p.tracks[t].fx[tgt - kFxTgtInsert1];
    if ((tgt == kFxTgtGroup1 || tgt == kFxTgtGroup2) && track_ok && p.track_group[t] != 0)
        return &p.group[p.track_group[t] - 1].fx[tgt - kFxTgtGroup1];
    if (tgt == kFxTgtReturnD) return &p.fx_return[3];
    if (tgt >= kFxTgtReturnA && tgt <= kFxTgtReturnC) return &p.fx_return[tgt - kFxTgtReturnA];
    if (tgt == kFxTgtMaster1 || tgt == kFxTgtMaster2) return &p.fx_master[tgt - kFxTgtMaster1];
    return nullptr;
}

}  // namespace

// Every block: the library's new copy; the first scan of the card.
void Engine::fx_user_poll() {
    const uint32_t ver = fx_user_lib.version();
    if (ver != fxu_seen_ && fx_user_lib.read(*fxu_tmp_, 4)) {
        FxUserLibrary* t = fxu_;
        fxu_ = fxu_tmp_;
        fxu_tmp_ = t;
        fxu_seen_ = ver;
    }
    if (!fxu_scan_sent_) {
        StorageRequest r{};
        r.op = StorageOp::FxUserScan;
        if (to_presets.push(r)) fxu_scan_sent_ = true;
    }
}

void Engine::fx_user_command(const Command& c) {
    const Project& p = *live_;
    const int t = c.track < p.track_count ? c.track : -1;
    if (c.step == kFxUserRescan) {
        StorageRequest r{};
        r.op = StorageOp::FxUserScan;
        if (!to_presets.push(r)) toast("Storage busy, try again");
        return;
    }
    const mach::FxSlot* slot = slot_of(p, c.param, t);
    if (slot == nullptr || slot->type == 0 || slot->type >= mach::kFxTypes) {
        toast("No effect to save");
        return;
    }
    if (preset_busy_) {
        toast("Storage busy, try again");
        return;
    }
    StorageRequest r{};
    if (c.step == kFxUserSave) {
        r.op = StorageOp::FxUserSave;
        r.flag = c.b == 1 ? 1 : 0;
        r.fx.type = slot->type;
        r.fx.mix = slot->mix;
        std::memcpy(r.fx.p, slot->p, sizeof r.fx.p);
        if (c.a == 1) {   // the staged name (Cmd::PresetName)
            if (!preset_name_valid(preset_staged_) || std::strlen(preset_staged_) >= size_t(kFxPresetNameLen)) {
                toast("Name not allowed");
                return;
            }
            std::snprintf(r.name, sizeof r.name, "%s", preset_staged_);
        } else {
            r.index = 1;   // the next free "<TYPE> n"
        }
    } else if (c.step == kFxUserDelete) {
        const uint8_t type = slot->type;
        if (uint32_t(c.b) != fxu_->gen || c.a < 0 || c.a >= fxu_->n[type]) {
            toast("List changed, try again");
            return;
        }
        r.op = StorageOp::FxUserDelete;
        r.slot = type;
        r.index = int16_t(c.a);
        r.gen = uint32_t(c.b);
    } else {
        return;
    }
    if (!to_presets.push(r)) {
        toast("Storage busy, try again");
        return;
    }
    preset_busy_ = true;
}

void Engine::fx_user_result(const StorageResult& r) {
    fx_user_poll();   // the library the storage thread published before answering
    if (r.op == StorageOp::FxUserScan) return;
    preset_busy_ = false;
    char name[kFxPresetNameLen];
    std::snprintf(name, sizeof name, "%.16s", r.name);
    if (!r.ok) {
        switch (r.err) {
            case StorageErr::Exists: toast("An FX preset named %s exists", name); break;
            case StorageErr::Name: toast("Name not allowed"); break;
            case StorageErr::Stale: toast("List changed, try again"); break;
            case StorageErr::Full: toast("%d user presets of a type: delete one first", kFxUserMax); break;
            default: toast("Card error: effect preset not %s", r.op == StorageOp::FxUserSave ? "saved" : "deleted"); break;
        }
        return;
    }
    if (r.op == StorageOp::FxUserSave) toast("Saved effect preset %s", name);
    else toast("%s moved to Trash", name);
}

}  // namespace kern
