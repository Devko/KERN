// KERN: the engine's side of projects (02 §8). Runs on the audio thread: it validates commands,
// hands snapshots and requests to the storage thread (storage.cpp does every file operation),
// takes the answers, and switches projects at a fade so a load never clicks. Nothing here
// allocates, locks or touches a file.
#include <cstring>
#include <algorithm>

#include "../core/projfile.hpp"
#include "../core/song.hpp"
#include "engine.hpp"
#include "pressure.hpp"
#include "../machines/buses.hpp"
#include "track_rt.hpp"

namespace kern {

void Engine::set_project_name(const char* name, bool dirty) {
    std::memset(proj_name_, 0, sizeof proj_name_);
    for (int i = 0; name != nullptr && i < kProjectNameLen - 1 && name[i]; i++) proj_name_[i] = name[i];
    saved_seq_ = edit_seq_;
    dirty_forced_ = dirty;
}

bool Engine::storage_push(const StorageRequest& r, int busy_kind) {
    if (!to_storage.push(r)) return false;
    storage_busy_ = true;
    busy_kind_ = uint8_t(busy_kind);
    switch (r.op) {   // these fill storage_: the previous project is no longer there for UNDO (D1)
        case StorageOp::Load: case StorageOp::ProjLoad: case StorageOp::ProjNew: case StorageOp::ProjEarlierOpen: case StorageOp::Recover:
        case StorageOp::StageOpen:
            alt_ = false;
            break;
        default: break;   // saves went through snapshot_to_storage, which says so itself
    }
    return true;
}

// While a project waits for its line, storage_ holds it: nothing may write over it.
bool Engine::storage_free_for(StorageOp op) const {
    if (pq_state_ < 2) return true;
    switch (op) {
        case StorageOp::Save: case StorageOp::Load: case StorageOp::Autosave: case StorageOp::ProjSave:
        case StorageOp::ProjLoad: case StorageOp::ProjNew: case StorageOp::Recover: case StorageOp::Export:
        case StorageOp::ProjEarlierOpen:
        case StorageOp::StageOpen:
        case StorageOp::ProjRename: return false;
        default: return true;
    }
}

void Engine::project_command(const Command& c) {
    if (c.type == Cmd::ProjectName) {
        // Chunk a holds name bytes 8a..8a+7: b the first four, f the next four (bit copies).
        if (c.a < 0 || c.a > 2) return;
        if (c.a == 0) std::memset(staged_name_, 0, sizeof staged_name_);
        uint8_t bytes[8];
        std::memcpy(bytes, &c.b, 4);
        std::memcpy(bytes + 4, &c.f, 4);
        for (int i = 0; i < 8; i++) {
            const int at = c.a * 8 + i;
            if (at < kProjectNameLen - 1) staged_name_[at] = char(bytes[i]);
        }
        staged_name_[kProjectNameLen - 1] = 0;
        return;
    }
    if (c.type == Cmd::ProjectCancel) {
        project_cancel(false);
        return;
    }
    if (c.type == Cmd::ProjectStageList) {
        StorageRequest r{};
        r.op = StorageOp::StageList;
        if (!to_storage.push(r)) toast("Storage busy, try again");
        return;
    }
    if (c.type == Cmd::ProjectRescan) {
        // A page opening asks (MENU, the screen's tabs), so a PC copy shows without a restart: no
        // busy flag and no toast, like the set list's reads. The storage thread answers in turn;
        // a full queue or a swap under way means the next opening asks again.
        StorageRequest q{};
        q.op = StorageOp::Rescan;
        if (switch_state_ == 0) (void)to_storage.push(q);
        return;
    }
    // The list entry a load points at (the engine's copy of the list), for the queue's name.
    char target[kProjectNameLen] = {};
    float target_bpm = 0.0f;
    if (c.type == Cmd::ProjectLoad && c.a >= 0 && c.a < list_.count && uint32_t(c.b) == list_.gen) {
        std::memcpy(target, list_.e[c.a].name, sizeof target);
        target[kProjectNameLen - 1] = 0;
        target_bpm = list_.e[c.a].bpm;
    }
    if (c.type == Cmd::ProjectLoad && pq_state_ != 0 && !pq_cancel_) {
        // A change waits (D1): the waiting project again, or the open one, cancels it (the rule of
        // queued patterns); another project takes its place.
        if (!target[0]) {
            toast("List changed, try again");
            return;
        }
        if (std::strncmp(target, pq_name_, kProjectNameLen) == 0 || std::strncmp(target, proj_name_, kProjectNameLen) == 0) {
            project_cancel(false);
            return;
        }
        if (pq_state_ != 2) {
            toast("Storage busy, try again");
            return;
        }
        project_cancel(true);
    }
    if (storage_busy_ || switch_state_ != 0) {
        toast("Storage busy, try again");
        return;
    }
    StorageRequest r{};
    r.index = int16_t(c.a);
    r.gen = uint32_t(c.b);
    int kind = 3;
    switch (c.type) {
    case Cmd::ProjectSave:
    case Cmd::ProjectSaveAs:
        r.op = StorageOp::ProjSave;
        if (c.type == Cmd::ProjectSaveAs) {
            r.flag = 1;
            if (c.a == 0) {
                if (!project_name_valid(staged_name_)) {
                    toast("Name not allowed");
                    return;
                }
                std::memcpy(r.name, staged_name_, sizeof r.name);
            }   // a = 1: "" asks for the next free default name
        } else {
            std::memcpy(r.name, proj_name_, sizeof r.name);   // untitled: "" = a new default name
            r.flag = proj_name_[0] == 0 ? 1 : 0;
        }
        kind = 1;
        break;
    case Cmd::ProjectLoad: r.op = StorageOp::ProjLoad; kind = 2; break;
    case Cmd::ProjectNew:
        r.op = StorageOp::ProjNew;
        r.flag = c.a == 1 ? 1 : 0;
        kind = 2;
        if (c.a == 2) {   // WM12: a template, by its index in the view's list of this generation
            if (c.b < 0 || c.b >= list_.tmpl_count || uint32_t(c.step) != (list_.gen & 0xFF)) {
                toast("Template list changed: try again");
                return;
            }
            r.flag = 2;
            std::memcpy(r.name, list_.tmpl_name[c.b], sizeof r.name);
        }
        break;
    case Cmd::ProjectDuplicate: r.op = StorageOp::ProjDuplicate; break;
    case Cmd::ProjectEarlier: r.op = StorageOp::ProjEarlier; kind = 0; break;
    case Cmd::ProjectEarlierOpen: r.op = StorageOp::ProjEarlierOpen; kind = 2; break;
    case Cmd::ProjectStageOpen: r.op = StorageOp::StageOpen; kind = 2; break;
    case Cmd::ProjectStageDiscard: r.op = StorageOp::StageDiscard; kind = 0; break;
    case Cmd::ProjectDelete: r.op = StorageOp::ProjDelete; std::memcpy(r.name, proj_name_, sizeof r.name); break;
    case Cmd::ProjectRename:
        r.op = StorageOp::ProjRename;
        if (!project_name_valid(staged_name_)) {
            toast("Name not allowed");
            return;
        }
        std::memcpy(r.name, staged_name_, sizeof r.name);
        break;
    case Cmd::ProjectRecover: r.op = c.a == 1 ? StorageOp::Recover : StorageOp::Dismiss; kind = c.a == 1 ? 2 : 3; break;
    case Cmd::ProjectRescan: r.op = StorageOp::Rescan; break;
    default: return;
    }
    if (!storage_free_for(r.op)) {
        toast("%s waits for bar %u: cancel it first", pq_name_, unsigned(pq_line_ / uint64_t(bar16()) + 1));
        return;
    }
    const bool renames_open = r.op == StorageOp::ProjRename && c.a >= 0 && c.a < list_.count &&
        uint32_t(c.b) == list_.gen && std::strcmp(list_.e[c.a].name, proj_name_) == 0;
    if (r.op == StorageOp::ProjSave || renames_open) {
        snapshot_to_storage(r, kind);   // pushes r when the copy is done (AU-5)
        return;
    }
    // D1: playing with a launch quantization, a load (not SHIFT + push: step = 1) is read now and
    // swaps in at the line. NEW, DEMO and recovery open at once, as before.
    const bool quantized = r.op == StorageOp::ProjLoad && c.step != 1 && playing_ && launch_quantize_steps() > 0;
    if (!storage_push(r, kind)) {
        toast("Storage busy, try again");
        return;
    }
    if (quantized) {
        pq_state_ = 1;
        pq_cancel_ = false;
        pq_back_ = false;
        std::memcpy(pq_name_, target, sizeof pq_name_);
        pq_bpm_ = target_bpm;
        pq_line_ = 0;
    }
}

void Engine::project_result(const StorageResult& r) {
    if (r.op == StorageOp::StageWrite) {
        stage_result(r);
        return;
    }
    if (r.op == StorageOp::Preload || r.op == StorageOp::SetListEdit) {   // the set list (LV23): neither
        setlist_result(r);                                              // holds storage_ busy
        return;
    }
    if (r.op == StorageOp::Rescan) return;   // asked without the busy flag: nothing to release
    // A read that may have retired samples to make room (Storage::resolve_samples) may have taken
    // the preloaded song's: read it again (the samples it still has are found, not reloaded).
    if (r.ok && pl_state_ == 2 && (r.op == StorageOp::ProjLoad || r.op == StorageOp::ProjEarlierOpen ||
                                 r.op == StorageOp::StageOpen || r.op == StorageOp::Recover || r.op == StorageOp::Load))
        pl_state_ = 0;
    if (r.op == StorageOp::ProjLoad && pq_state_ == 1) {   // a load for the launch line (D1)
        const bool cancelled = pq_cancel_;
        pq_state_ = 0;
        pq_cancel_ = false;
        if (cancelled || !r.ok) {
            if (cancelled) {   // read for nothing: the storage thread thinks it is open now
                storage_busy_ = false;
                busy_kind_ = 0;
                if (r.ok) sync_owed_ = true;
                return;
            }
        } else if (playing_ && (launch_quantize_steps() > 0 || (sl_wait_ && ending_.mode != kSetEndCut))) {
            storage_busy_ = false;   // storage_ is held, not busy: the list and the card stay usable
            busy_kind_ = 0;
            switch_result_ = r;
            switch_back_ = false;
            project_wait(r.name, storage_->bpm, false);
            if (sl_wait_) toast("NEXT: %s at bar %u", pq_name_, unsigned(pq_line_ / uint64_t(bar16()) + 1));   // LV23
            return;
        }   // stopped while it was read: it opens now
    }
    const bool switches = r.ok && (r.op == StorageOp::ProjLoad || r.op == StorageOp::ProjEarlierOpen ||
        r.op == StorageOp::ProjNew || r.op == StorageOp::Recover || r.op == StorageOp::StageOpen);
    if (switches) {   // the storage project holds the new one: swap at the fade's silence
        switch_result_ = r;
        switch_back_ = false;
        switch_state_ = 1;
        return;
    }
    storage_busy_ = false;
    busy_kind_ = 0;
    char name[kProjectNameLen];
    std::memcpy(name, r.name, sizeof name);
    name[kProjectNameLen - 1] = 0;
    switch (r.op) {
    case StorageOp::ProjEarlier:
        if (r.ok) project_earlier_ = r.earlier;
        else toast("Project list changed: try again");
        break;
    case StorageOp::StageDiscard:
        if (r.ok) toast("%s stage edits in Trash", name);
        else if (r.err == StorageErr::Stale) toast("Stage list changed, try again");
        else toast("Could not discard stage edits");
        break;
    case StorageOp::Autosave:
        if (upd_checkpoint_) {
            const uint8_t req = upd_checkpoint_;
            upd_checkpoint_ = 0;
            if (!r.ok) {
                edited_ = true;
                autosave_at_ = frame_ + kAutosaveFrames;
                toast("SAVE FAILED: UPDATE HELD, CHECK CARD");
            } else if (autosave_seq_ != edit_seq_ || playing_ || recording_ || rs_phase_ || jam_seen_ || pq_state_ || sl_deferred_) {
                toast("SESSION CHANGED: STOP AND RETRY UPDATE");
            } else {
                upd_committing_ = true;
                upd_req_.store(req, std::memory_order_release);
                toast("CHECKPOINT SAVED: RESTARTING KERN");
            }
            break;
        }
        if (r.ok) {
            if (autosave_seq_ == edit_seq_) edited_ = false;
        } else {
            edited_ = true;
            autosave_at_ = frame_ + kAutosaveFrames;   // retry even without another edit, never spin
            toast("Autosave failed: card?");
        }
        break;
    case StorageOp::ProjSave:
        if (r.ok) {
            if (r.earlier.generation != 0) project_earlier_ = r.earlier;
            capture_saved(*storage_, *saved_);   // the snapshot just written, still in storage_
            saved_kit_follow();   // SQ10: a kit switch since the snapshot
            std::memcpy(proj_name_, name, sizeof proj_name_);
            saved_seq_ = save_seq_;
            edited_ = edit_seq_ != save_seq_;
            dirty_forced_ = false;
            saved_time_ = r.time;
            toast("Saved %s", name);
        } else if (r.err == StorageErr::Exists) {
            toast("%s exists already", name);
        } else {
            toast("Save failed: card?");
        }
        break;
    case StorageOp::ProjDuplicate:
        if (r.ok) toast("Duplicated as %s", name);
        else toast(r.err == StorageErr::Stale ? "List changed, try again" : "Duplicate failed");
        break;
    case StorageOp::ProjRename:
        if (r.ok) {
            if (r.slot) {
                std::memcpy(proj_name_, name, sizeof proj_name_);
                if (project_dirty()) {
                    edited_ = true;
                    autosave_at_ = frame_;   // include any edits made while the rename was writing
                }
            }
            toast("Renamed to %s", name);
        } else if (r.err == StorageErr::Exists) {
            toast("%s exists already", name);
        } else if (r.err == StorageErr::Name) {
            toast("Name not allowed");
        } else {
            toast(r.err == StorageErr::Stale ? "List changed, try again" : "Rename failed: card?");
        }
        break;
    case StorageOp::ProjDelete:
        if (r.ok) toast("%s moved to Trash", name);
        else if (r.err == StorageErr::Current) toast("The open project stays");
        else toast(r.err == StorageErr::Stale ? "List changed, try again" : "Delete failed");
        break;
    case StorageOp::ProjLoad:
    case StorageOp::ProjEarlierOpen:
    case StorageOp::StageOpen:
    case StorageOp::ProjNew:
    case StorageOp::Recover:
        if (r.err == StorageErr::Stale && r.op == StorageOp::Recover) toast("Saved project changed: recovery closed");
        else if (r.err == StorageErr::Stale) toast("List changed, try again");
        else if (r.op == StorageOp::ProjEarlierOpen) toast("Could not open earlier save");
        else if (r.op == StorageOp::StageOpen) toast("Could not restore stage edits");
        else toast("Could not open %s", name[0] ? name : "the project");
        break;
    default: break;
    }
}

// The loaded project becomes the live one; the old one goes back to the storage side, where UNDO
// finds it (D1) until something else needs that buffer. Voices of the old project are cut (the
// output is silent here), queued and pending state is dropped.
void Engine::swap_in_storage() {
    ++sample_project_;
    if (rs_phase_) rs_destination_ = kTakeChanged;
    fx_listen_clear();
    xp_cancel();
    swap_note_ = -1;
    kit_invalid_ = true;
    for (auto& pads : pad_cache_) pads.kit = -1;
    stage_clear();
    mix_reference_clear();
    freeze_clear();
    char out_name[kProjectNameLen];
    std::memcpy(out_name, proj_name_, sizeof out_name);
    const bool out_dirty = project_dirty();
    const bool stage_warn = out_dirty && stage_failed_ && stage_saved_revision_ == edit_seq_ && stage_needed();
    const bool stage_kept = out_dirty && stage_saved_ && stage_saved_revision_ == edit_seq_ && stage_needed();
    stage_reset();
    ringing_ = false;
    const uint32_t out_time = saved_time_;
    resolve_dirty();
    Project* old = live_;
    live_ = storage_;
    storage_ = old;
    swing_reset();   // SQ11: the knob takes the new project's playing pattern's swing
    seq_extras_reset();   // the old project's VARISPEED, LIVE RND and tempo ramp do not go on (SQ9, LV24)
    preset_preview_clear();
    ++preset_sample_token_;
    psample_track_ = audition_wait_ = -1;
    preview_gain_ = preview_target_ = 1.f;
    preview_gain_track_ = -1;
    preset_browsing_ = false;   // another project: a preset browse ends where it was (presets)
    preset_last_track_ = -1;
    SavedSound* s = saved_;
    saved_ = alt_saved_;
    alt_saved_ = s;
    for (int t = 0; t < kMaxTracks; t++) {
        cut_now(t);
        tr_[t].m->kill_all();
        tr_[t].lock_mask = 0;
        tr_[t].glide_mask = 0;
        tr_[t].ndown = tr_[t].nlatched = 0;
        tr_[t].arp_next = -1.0;
        tr_[t].early_pat = -1;
        tr_[t].skip_step = -1;
        apply_machine(t);
    }
    undo_->clear();
    vary_mask_ = 0;   // the old project keeps what its candidate played (vary.cpp)
    spine_cand_ = spine_have_ = false;   // likewise GEN's (spine.cpp)
    spine_->orig_valid = 0;
    spine_->nhist = 0;
    vary_kind_ = 0;
    queued_ = 255;
    scene_pending_ = -1;
    pick_side_ = pick_slot_ = -1;   // the PERFORM bank's state belongs to the old project
    learn_reset();
    xy_reset();
    roll_panic();
    pressure_->reset();
    pend_mute_ = pend_solo_ = 0;
    clear_pending();
    chain_pos_ = chain_jump_ = -1;
    chain_rep_left_ = 0;
    chain_jump_line_ = false;
    hand_clear();        // WM3-WM5: the new song holds nothing, takes nothing
    nauto_rec_ = 0;      // SQ14: no move of the old song is still being recorded
    ramp_on_ = 0;
    arr_state_ = 0;
    kit_sync();   // SQ10: the new project's kit (its file's live kit, normally already the one)
    cycle_step_ = uint32_t(next_step_);
    cycle_start_ = cycle_step_;
    clips_clear();   // LV37: the new project's tracks play their rows
    countin_on_ = false;
    rec_reset();     // held erase and the replace pass belong to the outgoing project
    retro_clear();   // CAPTURE: notes played over the old project
    used_dirty_ = true;
    storage_busy_ = false;
    busy_kind_ = 0;
    autosave_at_ = frame_ + kAutosaveFrames;
    if (switch_back_) {   // UNDO's swap back: the previous project as it was, its edits unsaved
        switch_back_ = false;
        std::memcpy(proj_name_, alt_name_, sizeof proj_name_);
        saved_seq_ = edit_seq_;
        dirty_forced_ = alt_dirty_;
        saved_time_ = alt_saved_time_;
        edited_ = dirty_forced_;
        alt_ = false;        // no way forward: MENU opens the other one again from its file
        sync_owed_ = true;   // the storage thread's session names the other one
        toast("Back to %s", proj_name_[0] ? proj_name_ : "the untitled project");
        return;
    }
    alt_ = true;
    std::memcpy(alt_name_, out_name, sizeof alt_name_);
    alt_dirty_ = out_dirty;
    alt_saved_time_ = out_time;
    const StorageResult& r = switch_result_;
    // As saved (D4): what was read. A recovered autosave keeps the saved values of the project's
    // file, which start-up opened before it offered the autosave.
    if (r.op == StorageOp::Recover) std::memcpy(saved_, alt_saved_, sizeof *saved_);
    else if (r.op != StorageOp::ProjEarlierOpen || !r.flag) capture_saved(*live_, *saved_);
    if (r.op == StorageOp::Load) {
        edited_ = true;   // the autosave follows the loaded slot
        toast("Loaded slot %d", r.slot + 1);
        missing_samples_toast(r.missing_samples, r.missing_sample);
        missing_machines_toast(r.missing_tracks, r.missing_key);
        return;
    }
    std::memcpy(proj_name_, r.name, sizeof proj_name_);
    proj_name_[kProjectNameLen - 1] = 0;
    saved_seq_ = edit_seq_;
    saved_time_ = r.time;
    dirty_forced_ = r.op == StorageOp::Recover || r.op == StorageOp::ProjEarlierOpen || r.op == StorageOp::StageOpen;
    edited_ = dirty_forced_;
    opened_owed_ = true;   // only now does session.cfg name it (IO-4)
    push_opened();
    if (r.op == StorageOp::Recover) toast("Recovered %s", proj_name_[0] ? proj_name_ : "the autosave");
    else if (r.op == StorageOp::ProjEarlierOpen) toast("%s: restored, unsaved", proj_name_);
    else if (r.op == StorageOp::StageOpen) toast("Restored stage edits: %s", r.tmpl);
    else if (r.op == StorageOp::ProjNew && r.flag == 2) toast("New from %s: %s", r.tmpl, proj_name_);
    else if (r.op == StorageOp::ProjNew) toast(r.flag == 1 ? "Demo opened as %s" : "New empty project %s", proj_name_);
    else toast("Loaded %s", proj_name_);
    if (stage_warn) toast("Stage edits not kept: %s", out_name[0] ? out_name : "Untitled");
    else if (stage_kept) toast("Kept stage edits: %s", out_name[0] ? out_name : "Untitled");
    if (r.earlier_fallback) earlier_save_warning(r.earlier_fallback);
    missing_samples_toast(r.missing_samples, r.missing_sample);
    missing_machines_toast(r.missing_tracks, r.missing_key);   // says more than "Loaded": it wins
}

// 14 MR2: a track whose machine key this build lacks opened muted as a KICK (core/projfile.cpp).
void Engine::missing_machines_toast(int tracks, const char* key) {
    if (tracks <= 0) return;
    toast("MISSING %.20s: %d track%s muted", key, tracks, tracks == 1 ? "" : "s");
}

void Engine::recovery_warning() {
    toast("Recovery: last edits may be missing");
}

void Engine::earlier_save_warning(int number) {
    toast("%s: opened earlier save %d", proj_name_, number);
}

// 15 SP5: samples a loaded project names that are not on the card (or did not load); their zones
// are silent. A missing machine says more and is toasted after this.
void Engine::missing_samples_toast(int samples, const char* name) {
    if (samples <= 0) return;
    if (samples == 1) toast("MISSING %.23s", name);
    else toast("MISSING %.16s + %d SAMPLES", name, samples - 1);
}

// Review IO-4: session.cfg used to name a loaded project as soon as its file was read, though a
// launch-quantized load plays the old one until the line: a crash in between reopened the new one
// and lost the old one's recovery. The storage thread now names it when the swap is done.
void Engine::push_opened() {
    StorageRequest r{};
    r.op = StorageOp::Opened;
    r.flag = switch_result_.op == StorageOp::Recover ? 1 : 0;
    r.dirty = project_dirty();
    std::memcpy(r.name, proj_name_, sizeof r.name);
    // LV23: the set list's entry when the set list brought it, so the set's position is that entry
    // (a name may stand in the list twice); else the storage thread looks the name up.
    if (sl_wait_ && live_ == sl_wait_proj_) sl_open_entry_ = sl_wait_entry_;
    r.index = sl_open_entry_;
    if (to_storage.push(r)) {   // else the next block tries again
        opened_owed_ = false;
        sl_open_entry_ = -1;
        ++opened_sent_;
    }
}

// LV29: the fade around a swap is on the tracks' way into the buses (Mixer::set_tracks_fade), not
// on the output: the delay, reverb, chorus and hall keep what the old project sent them and ring
// through the swap into the new one, at the new project's settings (the delay's time glides there,
// a ringing hall's size too). Nothing in the swap touches the mixer's buses or the master. Before
// the tracks render: this block's ramp, from where the last block ended.
void Engine::switch_tracks(int frames) {
    float g0 = switch_gain_, g1 = 1.0f;
    const float span = float(frames) / (kSwitchFadeS * rate_);
    switch (switch_state_) {
        case 0:
            if (sl_wait_ && pq_state_ == 2 && ending_.mode == kSetEndFade && playing_ && stage_ready()) {
                const double left = ticks_to_step(pq_line_);
                g1 = float(std::clamp(left / (double(ending_.bars) * bar_ticks()), 0., 1.));
                g1 = std::clamp(g1, std::max(0.f, g0 - span), std::min(1.f, g0 + span));
            } else if (g0 < 1.f) g1 = std::min(1.f, g0 + span);
            break;
        case 1:
            g1 = stage_ready() ? (g0 > span ? g0 - span : 0.0f) : (g0 + span < 1.f ? g0 + span : 1.f);
            break;
        case 4: g0 = g1 = 0.0f; break;   // silent, the line not yet reached (project_queue_tick swaps)
        default: g1 = g0 + span < 1.0f ? g0 + span : 1.0f; break;
    }
    switch_next_ = g1;
    mixer_->set_tracks_fade(g0, g1);
}

// After the block: where the fade got; at silence the next block plays the new project (at the
// line: the tracks wait there, silent, while the sends ring).
void Engine::switch_fade(int frames) {
    (void)frames;
    if (switch_state_ == 0) { switch_gain_ = switch_next_; return; }
    const float g = switch_next_;
    switch_gain_ = g;
    if (switch_state_ == 4) return;
    if (switch_state_ == 1) {
        if (g <= 0.0f && stage_ready()) {
            if (pq_state_ == 3) {
                switch_state_ = 4;
            } else {
                swap_in_storage();
                switch_state_ = 2;
            }
        }
        return;
    }
    if (g >= 1.0f) switch_state_ = 0;
}

// --- D1: a project change at the launch line, and UNDO's way back -----------------------------

// Frames from this block's start to the grid line of `song_step` at the current tempo (swing is
// left out: lines of 1/8 and longer fall on even steps, which it does not move).
double Engine::frames_to_step(uint64_t song_step) const {
    return ticks_to_step(song_step) * double(tick_frames());
}

double Engine::ticks_to_step(uint64_t song_step) const {
    const double steps = double(int64_t(song_step) - int64_t(song_step_)) + double(next_step_);
    return steps * 24.0 - tick_;
}

namespace {
// TEMPO GLIDE glides only toward another tempo, and not while a MIDI clock leads.
bool glide_wanted(int glide, float from, float to, bool following) {
    return tempo_glide_bars(glide) > 0 && to >= 30.0f && to <= 300.0f && to != from && !following;
}
}  // namespace

// The glide's length in ticks, once the line is known: N bars, or what is left before the line
// when that is less (the beat's grace in project_line), so it starts from the open tempo.
void Engine::glide_plan() {
    const double bars = double(tempo_glide_bars(glide_)) * bar_ticks();
    const double left = ticks_to_step(pq_line_);
    glide_span_ = left < bars ? (left > 1.0 ? left : 1.0) : bars;
}

// LV29: TEMPO GLIDE. While a project waits for its line (D1), the tempo moves from the open
// project's to the waiting one's, linearly in song position, over the last N bars before the line;
// at the line the new project plays at its own tempo, which the glide has reached. The open
// project's tempo is not touched (a cancel goes back to it; UNDO's way back finds it as it was):
// the glided tempo is the engine's (tempo()), which the sequencer, the delay's divisions, the
// machines' tick and MIDI clock out (song_ticks_) follow. Each block, before the sequencer.
void Engine::glide_tick() {
    const bool following = (clk_mode_ & kClockFollow) != 0 && clock_arriving();
    if (!playing_ || (pq_state_ != 2 && pq_state_ != 3) || !glide_wanted(glide_, live_->bpm, pq_bpm_, following)) {
        glide_bpm_ = 0.0f;
        return;
    }
    const double span = glide_span_;
    const double left = ticks_to_step(pq_line_);
    const double t = left >= span ? 0.0 : (left <= 0.0 ? 1.0 : 1.0 - left / span);
    if (t <= 0.0) {
        glide_bpm_ = 0.0f;
        return;
    }
    const double from = double(live_->bpm), to = double(pq_bpm_);
    glide_bpm_ = t >= 1.0 ? pq_bpm_ : float(from + (to - from) * t);
}

// The first launch-quantize line far enough ahead for the fade out to end before it.
uint64_t Engine::project_line() const {
    const uint64_t g = uint64_t(launch_quantize_steps() > 1 ? launch_quantize_steps() : 1);
    uint64_t line = next_line_step();
    const double need = double(kSwitchFadeS * rate_) + 3.0 * kBlock;
    // TEMPO GLIDE (LV29): the line far enough ahead for the glide's bars too, less a beat's grace:
    // a load pressed in a bar's first beat lands N bars on, and glides over what is left of them.
    const bool following = (clk_mode_ & kClockFollow) != 0 && clock_arriving();
    const double room = glide_wanted(glide_, live_->bpm, pq_bpm_, following)
                            ? double(tempo_glide_bars(glide_)) * bar_ticks() - 96.0 : 0.0;
    const double fade = sl_wait_ && ending_.mode == kSetEndFade ? double(ending_.bars) * bar_ticks() : 0.;
    while (frames_to_step(line) < need || ticks_to_step(line) < std::max(room, fade)) line += g;
    return line;
}

void Engine::project_wait(const char* name, float bpm, bool back) {
    std::memcpy(pq_name_, name, sizeof pq_name_);
    pq_name_[kProjectNameLen - 1] = 0;
    pq_bpm_ = bpm;
    pq_back_ = back;
    pq_cancel_ = false;
    pq_state_ = 2;
    pq_line_ = project_line();
    glide_plan();
    const char* shown = pq_name_[0] ? pq_name_ : "Untitled";
    if (back) toast("Undo: %s back at bar %u", shown, unsigned(pq_line_ / uint64_t(bar16()) + 1));
    else toast("%s at bar %u", shown, unsigned(pq_line_ / uint64_t(bar16()) + 1));
}

// Each block before the sequencer: a waiting project fades out so that the silence reaches the
// line, and swaps in at the block holding it; the new project starts its pattern (or its chain)
// from the top exactly on the line, at its own tempo.
void Engine::project_queue_tick(int frames) {
    glide_tick();   // this block's tempo first: the line's distance below is at it (LV29)
    if (pq_state_ == 2) {
        if (!playing_) {   // stopped while it waited: now
            if (!stage_ready()) return;
            pq_state_ = 3;
            switch_state_ = 1;
            return;
        }
        const uint64_t g = uint64_t(launch_quantize_steps() > 1 ? launch_quantize_steps() : 1);
        const uint64_t glide = uint64_t(tempo_glide_bars(glide_)) * uint64_t(bar16());   // TEMPO GLIDE's bars (LV29)
        const uint64_t extra = sl_wait_ && ending_.mode == kSetEndFade ? uint64_t(ending_.bars) * bar16() : 0;
        if (sl_wait_ && ending_.mode == kSetEndRing) {
            if (!ringing_) {
                if (frames_to_step(pq_line_) >= frames) return;
                if (!stage_ready()) { pq_line_ += g; return; }
                ringing_ = true;
                ring_start_ = frame_;
                all_notes(false);
                freeze_clear(nullptr);
                toast("RING: releasing tails");
            }
            const auto bar = uint64_t(bar16());
            const bool cap = frame_ - ring_start_ >= uint64_t(4.f * rate_);
            bool active = mixer_->ring_peak() > .001f || frame_ - ring_start_ < uint64_t(.05f * rate_);
            for (int t = 0; !active && t < live_->track_count; ++t) active = tr_[t].m->active();
            if ((active && !cap) || !stage_ready()) return;
            pq_line_ = (song_step_ / bar + 1) * bar;
            while (frames_to_step(pq_line_) < double(kSwitchFadeS * rate_) + 3 * kBlock) pq_line_ += bar;
            pq_state_ = 3;
            switch_state_ = 1;
            return;
        }
        if (pq_line_ < song_step_ || pq_line_ > song_step_ + 2 * g + glide + extra) {   // PLAY from the top
            pq_line_ = project_line();
            glide_plan();
        }
        if (frames_to_step(pq_line_) <= double(kSwitchFadeS * rate_) + 2.0 * kBlock) {
            if (!stage_ready()) {
                pq_line_ += g;
                glide_plan();
                return;
            }
            pq_state_ = 3;
            switch_state_ = 1;
        }
        return;
    }
    if (pq_state_ != 3 || switch_state_ != 4) return;
    const double f = playing_ ? frames_to_step(pq_line_) : 0.0;
    if (f >= double(frames)) return;
    if (!stage_ready()) {
        // An edit landed during the fade. Restore the old track level and wait for its checkpoint.
        if (playing_) {
            switch_state_ = 2;
            pq_state_ = 2;
            pq_line_ = project_line();
            glide_plan();
        }
        return;
    }
    const bool full_entry = sl_wait_ && ending_.mode == kSetEndFade;
    const bool on_line = playing_;
    glide_bpm_ = 0.0f;   // TEMPO GLIDE ends on the line: the new project's own tempo, which it reached
    swap_in_storage();   // its tempo from here
    if (on_line) {
        Project& p = *live_;
        if (p.chain_on && p.chain_len > 0) {
            p.pattern = p.chain[0];
            kit_sync();          // SQ10: slot 1's bank's kit
            chain_land(0);       // SQ7: and its section
        }
        tick_ = -(f > 0.0 ? f : 0.0) / double(tick_frames());   // step 0 fires on the line (sequence())
        next_step_ = 0;
        cycle_step_ = 0;
        cycle_start_ = 0;
        clips_clear();
        song_step_ = pq_line_;
        retro_clear();
        arp_resync(song_ticks_);
    }
    pq_state_ = 0;
    pq_back_ = false;
    ringing_ = false;
    if (full_entry) switch_gain_ = 1.f;
    switch_state_ = full_entry ? 0 : 2;
}

void Engine::project_cancel(bool quiet) {
    if (pq_state_ == 0 || pq_cancel_) return;
    ringing_ = false;
    stage_failed_ = false;
    if (stage_inflight_ && stage_request_activation_ == stage_activation_) stage_ignore_failure_ = true;
    const bool from_set = sl_wait_;   // LV23: the set list's change
    sl_wait_ = false;
    if (pq_state_ == 1) {   // still being read: the answer is dropped when it comes
        pq_cancel_ = true;
        if (!quiet) from_set ? toast("Set list cancelled") : toast("%s cancelled", pq_name_[0] ? pq_name_ : "Load");
        return;
    }
    if (pq_state_ == 3) switch_state_ = 2;   // fading out: back in from where it is
    if (pq_back_) {
        switch_back_ = false;   // the previous project stays in storage_: UNDO can still bring it
        if (!quiet) toast("Undo cancelled: %s stays", proj_name_[0] ? proj_name_ : "this project");
    } else if (sl_swapped_) {
        // LV23: it came from the preload. Swap back: storage_ holds what it held before (the
        // project UNDO brings back), the preload holds the entry again, so NEXT is instant again.
        Project* held = preload_;
        preload_ = storage_;
        storage_ = held;
        sl_swapped_ = false;
        alt_ = sl_alt_;
        pl_state_ = 2;
        if (!quiet) toast("Set list cancelled");
    } else {
        alt_ = false;           // storage_ holds the cancelled project now
        sync_owed_ = true;      // the storage thread already named it the open one
        if (!quiet) from_set ? toast("Set list cancelled") : toast("%s cancelled", pq_name_[0] ? pq_name_ : "Load");
    }
    pq_state_ = 0;
    pq_back_ = false;
}

// UNDO right after a project switch, before any edit UNDO would take back (the ring is empty
// then), a save or an autosave: the previous project comes back as it was, unsaved edits included
// (it is still in storage_). Playing with a launch quantization, at the line like a load.
bool Engine::project_undo_back() {
    // (during the fade in of the switch itself too: the way back turns the fade round)
    if (!alt_ || undo_->depth() != 0 || storage_busy_ || (switch_state_ != 0 && switch_state_ != 2) || pq_state_ != 0)
        return false;
    switch_back_ = true;
    if (playing_ && launch_quantize_steps() > 0) {
        project_wait(alt_name_, storage_->bpm, true);
    } else {
        switch_state_ = 1;
    }
    return true;
}

// --- LV23: the set list ----------------------------------------------------------------------------
//
// The storage thread holds the list (KERN-DATA/setlist.txt) and the set's position, and publishes
// both (Engine::setlist); the engine reads the next entry ahead into preload_, a third Project,
// while the song plays. NEXT then hands it to the change of D1 without a card read:
//
//   ready:    storage_ <-> preload_. storage_ is the coming song, as if just read; preload_ keeps
//             what storage_ held (the project UNDO brings back) until the change lands. Landed:
//             swap_in_storage made the old song storage_ (UNDO brings it back as after any load),
//             preload_ holds nothing anyone needs and reads the next entry. Cancelled:
//             project_cancel swaps the two back, the entry stays ready and alt_ as it was.
//   not ready (reading, failed, another entry): a ProjLoad by name, the path of MENU's load.
//
// A preloaded file that changes on the card afterwards (a PC edit and a Rescan; a save of it is
// impossible while another project is open) is not read again: NEXT plays what was read.

void Engine::setlist_command(const Command& c) {
    if (c.type == Cmd::SetListNext || c.type == Cmd::SetListGo) {
        setlist_go(c);
        return;
    }
    StorageRequest r{};
    r.op = StorageOp::SetListEdit;
    switch (c.type) {
    case Cmd::SetListAppend:
        if (c.a < 0 || c.a >= list_.count || uint32_t(c.b) != list_.gen) {
            toast("List changed, try again");
            return;
        }
        r.flag = kSetAppend;
        std::memcpy(r.name, list_.e[c.a].name, sizeof r.name);
        r.name[kProjectNameLen - 1] = 0;
        break;
    case Cmd::SetListRemove:
    case Cmd::SetListMove:
        if (c.a < 0 || c.a >= sl_.list.count || (c.type == Cmd::SetListMove && (c.b < 0 || c.b >= sl_.list.count))) return;
        r.flag = c.type == Cmd::SetListRemove ? kSetRemove : kSetMove;
        r.index = int16_t(c.a);
        r.gen = uint32_t(c.b);
        std::memcpy(r.name, sl_.list.name[c.a], sizeof r.name);   // checked there: the list may have changed
        break;
    case Cmd::SetListEnd: {
        if (c.a < 0 || c.a >= sl_.list.count || uint32_t(c.b) != sl_.gen) {
            toast("Set list changed, try again");
            return;
        }
        const SetEnding ending = setlist_ending(c.param, c.step);
        if (ending.mode != c.param || ending.bars != c.step) return;
        const SetEnding current = sl_.list.ending[c.a];
        if (ending.mode == current.mode && ending.bars == current.bars) return;
        r.flag = kSetEnding;
        r.index = int16_t(c.a);
        r.gen = uint32_t(c.b);
        r.slot = ending.mode;
        r.dirty = ending.bars;
        std::memcpy(r.name, sl_.list.name[c.a], sizeof r.name);
        break;
    }
    case Cmd::SetListClear: r.flag = kSetClear; break;
    default: return;
    }
    if (!to_storage.push(r)) {
        toast("Storage busy, try again");   // storage_ is not involved
        return;
    }
    // Our copy at once, as the storage thread will have it: a second move or removal before its
    // answer names the right entry (it checks the name).
    int pos = sl_.pos;
    if (c.type == Cmd::SetListRemove) setlist_remove(sl_.list, c.a, &pos, &sl_.missing);
    if (c.type == Cmd::SetListMove) setlist_move(sl_.list, c.a, int(c.b), &pos, &sl_.missing);
    sl_.pos = int16_t(pos);
}

// The entry NEXT goes to: the first one after the set's position that names a project (from the
// top when the set has none yet). *skipped: the first missing entry passed over, -1 none.
int Engine::setlist_next(int* skipped) const {
    if (skipped) *skipped = -1;
    const int at = setlist_at();
    for (int i = at < 0 ? 0 : at + 1; i < sl_.list.count && i < kSetListMax; i++) {
        if (!((sl_.missing >> i) & 1u)) return i;
        if (skipped && *skipped < 0) *skipped = i;
    }
    return -1;
}

void Engine::setlist_go(const Command& c) {
    const bool next = c.type == Cmd::SetListNext;
    if (!next && c.b && uint32_t(c.b) != sl_.gen) {
        toast("Set list changed, try again");
        return;
    }
    if (sl_deferred_) {   // a NEXT waiting for the card: again cancels it
        sl_deferred_ = false;
        toast("Set list cancelled");
        return;
    }
    // A change waits (D1): NEXT again cancels it, as does the waiting entry again; another entry
    // takes its place.
    if (pq_state_ != 0 && !pq_cancel_) {
        if (next || pq_back_ || (sl_wait_ && c.a == sl_wait_entry_)) {
            project_cancel(false);
            return;
        }
        if (pq_state_ != 2) {
            toast("Storage busy, try again");
            return;
        }
        project_cancel(true);
    }
    if (sl_.list.count == 0) {
        toast("Set list: empty");
        return;
    }
    int skipped = -1;
    const int e = next ? setlist_next(&skipped) : c.a;
    if (!next && (e < 0 || e >= sl_.list.count)) return;
    if (!next && ((sl_.missing >> e) & 1u)) {
        toast("%s missing: skipped", sl_.list.name[e]);
        return;
    }
    if (e < 0) {
        if (skipped >= 0) toast("%s missing: skipped", sl_.list.name[skipped]);
        else toast("Set list: end");
        return;
    }
    if (switch_state_ != 0 || (storage_busy_ && busy_kind_ != 2)) {
        // An autosave or a save on the card, or a fade: the change follows as soon as it is done
        // (setlist_tick). A load in flight is refused below, as MENU refuses it.
        sl_defer_ = c;
        sl_defer_.type = Cmd::SetListGo;
        sl_defer_.a = int16_t(e);
        std::memcpy(sl_defer_name_, sl_.list.name[e], sizeof sl_defer_name_);
        sl_defer_ending_ = sl_.list.ending[e];
        sl_deferred_ = true;
        toast("NEXT: %s after the card", sl_.list.name[e]);
        return;
    }
    if (storage_busy_) {
        toast("Storage busy, try again");
        return;
    }
    char name[kProjectNameLen];
    std::memcpy(name, sl_.list.name[e], sizeof name);
    name[kProjectNameLen - 1] = 0;
    const int outgoing = setlist_at();
    ending_ = {};
    if (playing_ && c.step != 1 && outgoing >= 0 && outgoing < sl_.list.count &&
        !std::strncmp(proj_name_, sl_.list.name[outgoing], kProjectNameLen))
        ending_ = sl_.list.ending[outgoing];
    const bool quantized = c.step != 1 && playing_ && (launch_quantize_steps() > 0 || ending_.mode != kSetEndCut);
    if (pl_state_ == 2 && std::strncmp(pl_name_, name, kProjectNameLen) == 0) {
        // Read ahead: no card read. The entry point of the preload, before project_wait.
        Project* held = storage_;
        storage_ = preload_;
        preload_ = held;
        pl_state_ = 4;
        sl_alt_ = alt_;
        alt_ = false;   // storage_ no longer holds that project (preload_ does, until it lands)
        sl_swapped_ = sl_wait_ = true;
        sl_wait_entry_ = int16_t(e);
        sl_wait_proj_ = storage_;
        switch_result_ = pl_result_;
        switch_result_.op = StorageOp::ProjLoad;
        switch_back_ = false;
        if (quantized) {
            project_wait(name, storage_->bpm, false);
            toast("NEXT: %s at bar %u", pq_name_, unsigned(pq_line_ / uint64_t(bar16()) + 1));
        } else {   // stopped, no quantization, or SHIFT: now, at the switch fade
            storage_busy_ = true;   // as a load read for now: until the swap
            busy_kind_ = 2;
            switch_state_ = 1;
        }
        if (skipped >= 0) toast("%s missing: skipped", sl_.list.name[skipped]);
        return;
    }
    // Not read ahead (still reading, failed, the list changed): read it now, as MENU loads.
    StorageRequest r{};
    r.op = StorageOp::ProjLoad;
    r.index = -1;
    std::memcpy(r.name, name, sizeof r.name);
    if (!storage_push(r, 2)) {
        toast("Storage busy, try again");
        return;
    }
    sl_wait_ = true;
    sl_swapped_ = false;
    sl_wait_entry_ = int16_t(e);
    sl_wait_proj_ = storage_;
    if (quantized) {
        pq_state_ = 1;
        pq_cancel_ = false;
        pq_back_ = false;
        std::memcpy(pq_name_, name, sizeof pq_name_);
        pq_bpm_ = 0.0f;
        for (int i = 0; i < list_.count && i < kProjectListMax; i++)
            if (std::strncmp(list_.e[i].name, name, kProjectNameLen) == 0) pq_bpm_ = list_.e[i].bpm;
        pq_line_ = 0;
    }
    if (skipped >= 0) toast("%s missing: skipped", sl_.list.name[skipped]);
}

void Engine::setlist_tick() {
    const uint32_t ver = setlist.version();
    if (ver != sl_seen_ && setlist.read(sl_tmp_, 4)) {
        std::memcpy(&sl_, &sl_tmp_, sizeof sl_);
        sl_seen_ = ver;
    }
    if (sl_wait_) {
        if (live_ == sl_wait_proj_) {   // landed (swap_in_storage; its Opened note names the entry)
            sl_landed_ = sl_wait_entry_;
            sl_wait_ = false;
            if (sl_swapped_) pl_state_ = 0;   // preload_ held what storage_ held before: free now
            sl_swapped_ = false;
        } else if (pq_state_ == 0 && switch_state_ == 0 && !storage_busy_) {
            sl_wait_ = false;   // the read failed (its toast said so)
        }
    }
    // The set's position follows the storage thread once it has every Opened note.
    if (sl_landed_ >= 0 && !opened_owed_ && sl_.opened == opened_sent_) sl_landed_ = -1;
    if (sl_deferred_ && !storage_busy_ && switch_state_ == 0) {
        sl_deferred_ = false;
        const int row = sl_defer_.a;
        if (row >= 0 && row < sl_.list.count && std::strcmp(sl_defer_name_, sl_.list.name[row]) == 0 &&
            sl_defer_ending_.mode == sl_.list.ending[row].mode && sl_defer_ending_.bars == sl_.list.ending[row].bars) {
            sl_defer_.b = int32_t(sl_.gen);
            setlist_go(sl_defer_);
        } else toast("Set list changed, try again");
    }
    // The preload: the next entry, whenever it is not in hand. Not while a change is under way or
    // the position is about to move (an Opened note the storage thread has not served).
    if (pl_state_ == 1 || pl_state_ == 4 || sl_wait_ || sl_deferred_ || pq_state_ != 0 || opened_owed_ ||
        sl_.opened != opened_sent_)
        return;
    const int n = setlist_next(nullptr);
    if (n < 0) return;
    const bool same = std::strncmp(pl_name_, sl_.list.name[n], kProjectNameLen) == 0;
    if (same && (pl_state_ == 2 || (pl_state_ == 3 && pl_gen_ == sl_.gen))) {
        pl_entry_ = int16_t(n);   // in hand (or failed for this list): the entry may have moved
        return;
    }
    StorageRequest r{};
    r.op = StorageOp::Preload;
    r.index = int16_t(n);
    std::memcpy(r.name, sl_.list.name[n], sizeof r.name);
    r.name[kProjectNameLen - 1] = 0;
    if (!to_storage.push(r)) return;   // full: the next block tries again
    pl_state_ = 1;
    pl_entry_ = int16_t(n);
    std::memcpy(pl_name_, r.name, sizeof pl_name_);
    pl_gen_ = sl_.gen;
}

void Engine::setlist_result(const StorageResult& r) {
    char name[kProjectNameLen];
    std::memcpy(name, r.name, sizeof name);
    name[kProjectNameLen - 1] = 0;
    if (r.op == StorageOp::Preload) {
        if (pl_state_ != 1) return;
        pl_state_ = r.ok ? 2 : 3;
        if (r.ok) pl_result_ = r;
        return;
    }
    if (!r.ok) {
        if (r.err == StorageErr::Full) toast("Set list full (%d)", kSetListMax);
        else if (r.err == StorageErr::Name) toast("%s cannot go in the set", name[0] ? name : "That");
        else toast("Set list changed, try again");
        return;
    }
    if (r.err == StorageErr::Io) {   // in effect for this session, not on the card
        toast("Set list not saved: card?");
        return;
    }
    switch (r.flag) {
    case kSetAppend: toast("Added %s to the set, #%d", name, int(r.slot)); break;
    case kSetRemove: toast("%s out of the set", name); break;
    case kSetMove: toast("%s now #%d in the set", name, int(r.slot)); break;
    case kSetEnding: toast("%s ending saved", name); break;
    case kSetClear: toast("Set list cleared"); break;
    default: break;
    }
}

void Engine::build_view_setlist(EngineView& v) {
    v.setlist_count = sl_.list.count;
    for (int i = 0; i < v.setlist_count; ++i) {
        v.setlist_end[i] = sl_.list.ending[i].mode;
        v.setlist_end_bars[i] = sl_.list.ending[i].bars;
    }
    v.setlist_gen = sl_.gen;
    v.setlist_missing = sl_.missing;
    std::memcpy(v.setlist_name, sl_.list.name, sizeof v.setlist_name);
    const int at = setlist_at();
    v.setlist_at = uint8_t(at >= 0 && at < sl_.list.count ? at : 255);
    v.setlist_pos = uint8_t(v.setlist_at != 255 && proj_name_[0] &&
                                    std::strncmp(sl_.list.name[at], proj_name_, kProjectNameLen) == 0 ? at : 255);
    const int n = setlist_next(nullptr);
    v.setlist_next = uint8_t(n >= 0 ? n : 255);
    // The preload as it concerns the next entry (held: the entry waits for its line, read).
    const bool mine = n >= 0 && pl_state_ != 0 && std::strncmp(pl_name_, sl_.list.name[n], kProjectNameLen) == 0;
    v.setlist_preload = uint8_t(mine ? (pl_state_ == 4 ? 2 : pl_state_) : 0);
    v.setlist_preload_entry = uint8_t(mine ? n : 255);
    v.proj_queued_setlist = uint8_t(v.proj_queued && sl_wait_ ? 1 : 0);
    v.pad33_ = 0;
}

// --- D7: the restart after a crash ---------------------------------------------------------------

void Engine::restart_after_crash(const EngineView* prev, bool autosave) {
    resolve_dirty();
    restarted_ = true;
    restart_autosave_ = autosave;
    restart_playing_ = prev != nullptr && prev->playing != 0;
    if (prev == nullptr || std::strncmp(prev->project_name, proj_name_, kProjectNameLen) != 0) {
        toast("Engine restarted: %s", autosave ? "autosave reopened" : "saved project reopened");
        return;
    }
    restart_resume_ = restart_playing_;   // LV32: the set is the one that was playing; render() decides with RESUME
    Project& p = *live_;
    bool changed = false;
    auto take = [&changed](auto& dst, auto v) {
        if (dst != v) changed = true;
        dst = v;
    };
    if (prev->bpm >= 30.0f && prev->bpm <= 300.0f) take(p.bpm, prev->bpm);
    if (prev->pattern < kPatternSlots) take(p.pattern, prev->pattern);
    if (prev->launch_quantize < kLaunchQuantizes) take(p.launch_quantize, prev->launch_quantize);
    const int n = prev->track_count < p.track_count ? prev->track_count : p.track_count;
    for (int t = 0; t < n && t < kMaxTracks; t++) {
        take(p.tracks[t].mute, uint8_t(prev->tracks[t].mute ? 1 : 0));
        take(p.tracks[t].solo, uint8_t(prev->tracks[t].solo ? 1 : 0));
    }
    if (prev->selected_track < p.track_count) p.selected = prev->selected_track;
    if (prev->crossfader >= 0.0f && prev->crossfader <= 1.0f) { xfade_ = prev->crossfader; xside_ = xfade_ >= 0.5f; }
    for (int t = 0; t < kMaxTracks; t++) apply_machine(t);   // a scene's machine at that morph
    used_dirty_ = true;
    if (changed) dirty_forced_ = true;   // the set as it played is not the file
    toast("Engine restarted: PLAY resumes %c%d", "AB"[(p.pattern / 8) & 1], p.pattern % 8 + 1);
}

// --- the project as saved (D4) ------------------------------------------------------------------

void Engine::capture_saved(const Project& p, SavedSound& s) {
    s.track_count = p.track_count;
    for (int t = 0; t < kMaxTracks; t++) {
        s.machine[t] = p.tracks[t].machine;
        std::memcpy(s.params[t], p.tracks[t].params, sizeof s.params[t]);
        for (int sc = 0; sc < kSceneSlots; sc++) {
            s.scene_machine[sc][t] = p.scenes[sc].machine[t];
            s.scene_mask[sc][t] = p.scenes[sc].mask[t];
            std::memcpy(s.scene_value[sc][t], p.scenes[sc].value[t], sizeof s.scene_value[sc][t]);
        }
    }
    std::memcpy(s.master, p.master, sizeof s.master);
    std::memcpy(s.master2, p.master2, sizeof s.master2);
    s.bpm = p.bpm;
    // SQ10: every kit in use, as saved (the live one is p.tracks)
    s.kit = uint8_t(p.kit_live % kKits);
    s.kits = kits_used_mask(p);
    for (int k = 0; k < kKits; k++) {
        if (!((s.kits >> k) & 1u)) continue;
        for (int t = 0; t < p.track_count; t++) {
            const Track& tr = kit_track(p, k, t);
            std::memcpy(s.kit_fx[k][t], tr.fx, sizeof tr.fx);
            s.kit_machine[k][t] = tr.machine;
            std::memcpy(s.kit_params[k][t], tr.params, sizeof s.kit_params[k][t]);
        }
    }
}

// The value SHIFT + touch returns a parameter to: the slot the knob edits now (a scene's, when the
// crossfader is on a scene that stores it, else the track's) as it was saved. When the sound in
// that slot is another machine than the saved one, or the track came after the save, the saved
// value means nothing: the machine's default (G9's old reset), and *is_default says so.
float Engine::saved_param(int t, int param, bool* is_default) const {
    const Project& p = *live_;
    const int sc = edit_scene(p, t, param, xfade_);
    const MachineId m = sc >= 0 ? scene_machine(p, sc, t) : track_machine(p, t);
    const SavedSound& s = *saved_;
    bool def = t >= s.track_count;
    float v = 0.0f;
    if (!def) {
        const MachineId saved_track = MachineId(s.machine[t]);
        if (sc >= 0 && ((s.scene_mask[sc][t] >> param) & 1u)) {
            const uint8_t sm = s.scene_machine[sc][t];
            def = (sm ? MachineId(sm - 1) : saved_track) != m;
            v = s.scene_value[sc][t][param];
        } else {
            def = saved_track != m;
            v = s.params[t][param];
        }
    }
    if (is_default) *is_default = def;
    return def ? param_def(m, param).def : v;
}

// FX4b: an insert parameter as saved (SHIFT + touch on INSERT 1 / 2's knobs), 0..1. A slot that holds another
// type now, or a track made after the save, has no saved value: the type's default (*is_default).
float Engine::saved_fx_value(int t, int addr, bool* is_default) const {
    const Project& p = *live_;
    const int slot = fx_addr_slot(addr), field = fx_addr_field(addr);
    const mach::FxSlot& now = p.tracks[t].fx[slot];
    const SavedSound& s = *saved_;
    const bool same = t < s.track_count && (s.kits & (1u << s.kit)) && s.kit_fx[s.kit][t][slot].type == now.type;
    if (is_default) *is_default = !same;
    if (same) return fx_byte_value(fx_field_byte(s.kit_fx[s.kit][t][slot], field));
    const mach::FxDesc& d = mach::fx_desc(now.type);
    return fx_byte_value(field == kFxMixField ? d.mix_def : d.def[field]);
}

void Engine::restored(uint8_t kind, int track, int param) {
    resolve_dirty();
    restore_kind_ = kind;
    restore_track_ = uint8_t(track);
    restore_param_ = uint8_t(param);
    restore_seq_++;
}

void Engine::restore_command(const Command& c) {
    Project& p = *live_;
    char text[kNameLen];
    switch (c.type) {
        case Cmd::RestoreParam: {
            const int t = c.track;
            if (t < p.track_count && addr_is_fx(c.param)) {   // FX4b: an insert's parameter
                mach::FxSlot& slot = p.tracks[t].fx[fx_addr_slot(c.param)];
                const int field = fx_addr_field(c.param);
                if (!fx_field_live(slot, field)) return;
                bool def = false;
                const float v = saved_fx_value(t, c.param, &def);
                const mach::FxSlot orig = slot;
                fx_field_byte(slot, field) = fx_value_byte(v);
                const int panel = fx_addr_slot(c.param);
                undo_->push_fx(panel, t, 0, reinterpret_cast<const uint8_t*>(&orig), reinterpret_cast<const uint8_t*>(&slot),
                               int(sizeof orig), frame_);
                const mach::FxDesc& d = mach::fx_desc(slot.type);
                char name[12];
                std::snprintf(name, sizeof name, "%s", field == kFxMixField ? "MIX" : d.param[field]);
                if (field != kFxMixField) mach::fx_param_text(d.field[field], slot.p[field], 60.0f / tempo(), text, sizeof text);
                else std::snprintf(text, sizeof text, "%d%%", int(float(slot.mix) * (100.0f / 127.0f) + 0.5f));
                if (def) toast("FX%d %s to default %s (not saved)", panel + 1, name, text);
                else toast("FX%d %s back to %s", panel + 1, name, text);
                restored(1, t, c.param);
                return;
            }
            if (t >= p.track_count || c.param < 0 || c.param >= kTrackParams) return;
            const MachineId m = track_machine(p, t);
            if (c.param == kPSteps) {   // the length is the pattern's, not the sound's: nothing saved
                toast("%s has no saved value", param_def(m, c.param).name);
                return;
            }
            bool def = false;
            const float v = saved_param(t, c.param, &def);
            undo_->begin_group(UndoLabel::Param);
            edit_param(t, c.param, v, true);
            param_text(m, c.param, v, text, sizeof text);
            if (def) toast("%s to default %s (not saved)", param_def(m, c.param).name, text);
            else toast("%s back to %s", param_def(m, c.param).name, text);
            restored(1, t, c.param);
            return;
        }
        case Cmd::RestoreMaster: {
            if (c.a == 0 && c.param >= 0 && c.param < kMasterParams) {
                p.master[c.param] = saved_->master[c.param];
                master_text(c.param, p.master[c.param], text, sizeof text);
                toast("%s back to %s", master_def(c.param).name, text);
                restored(2, 0, c.param);
            } else if (c.a == 1 && c.param >= 0 && c.param < kMaster2Params) {
                p.master2[c.param] = saved_->master2[c.param];
                master2_text(c.param, p.master2[c.param], text, sizeof text);
                toast("%s back to %s", master2_def(c.param).name, text);
                restored(3, 0, c.param);
            }
            return;
        }
        case Cmd::RestoreTempo: {
            const float before = p.bpm;
            p.bpm = saved_->bpm;
            undo_->push_tempo(before, p.bpm, frame_, 0);   // its own undo step
            toast("Tempo %.1f (saved)", double(p.bpm));
            restored(4, 0, 0);
            return;
        }
        default: return;
    }
}

void Engine::build_view_projects(EngineView& v) {
    {   // D4: as saved
        const int sel = live_->selected < live_->track_count ? live_->selected : 0;
        v.saved_default = 0;
        for (int i = 0; i < kTrackParams; i++) {
            bool def = false;
            v.saved_value[i] = saved_param(sel, i, &def);
            if (def || i == kPSteps) v.saved_default |= 1u << i;
        }
        for (int i = 0; i < 8; i++) {
            v.saved_master[i] = i < kMasterParams ? saved_->master[i] : -1.0f;
            v.saved_master2[i] = i < kMaster2Params ? saved_->master2[i] : -1.0f;
        }
        v.saved_bpm = saved_->bpm;
        v.restore_seq = restore_seq_;
        v.restore_kind = restore_kind_;
        v.restore_track = restore_track_;
        v.restore_param = restore_param_;
    }
    {   // D1
        v.proj_queued = uint8_t(pq_cancel_ ? 0 : pq_state_);
        v.proj_queued_back = uint8_t(v.proj_queued && pq_back_ ? 1 : 0);
        v.proj_undo_back = uint8_t(alt_ && undo_->depth() == 0 && pq_state_ == 0 && !storage_busy_ &&
                                           (switch_state_ == 0 || switch_state_ == 2) ? 1 : 0);
        std::memset(v.proj_queued_name, 0, sizeof v.proj_queued_name);
        if (v.proj_queued) std::memcpy(v.proj_queued_name, pq_name_, sizeof v.proj_queued_name);
        v.proj_queued_bpm = v.proj_queued ? pq_bpm_ : 0.0f;
        const uint64_t line = pq_state_ >= 2 ? pq_line_ : (playing_ ? project_line() : song_step_);
        v.proj_queued_bar = v.proj_queued ? uint32_t(line / uint64_t(bar16())) : 0;
        const double ahead = pq_state_ >= 2 && playing_ ? frames_to_step(pq_line_) / double(step_frames()) : 0.0;
        v.proj_queued_steps = float(ahead > 0.0 ? ahead : 0.0);
        v.launch_saving = v.proj_queued >= 2 && !stage_ready();
        v.launch_ringing = v.proj_queued == 2 && ringing_;
        v.launch_release = v.proj_queued == 2 && sl_wait_ && ending_.mode == kSetEndRing && !ringing_;
        v.checkpoint_pending = stage_inflight_ && !stage_ignore_failure_;
        v.checkpoint_failed = frame_ < stage_warning_until_;
        std::memcpy(v.checkpoint_name, stage_warning_name_, sizeof v.checkpoint_name);
        std::memset(v.proj_back_name, 0, sizeof v.proj_back_name);
        if (v.proj_undo_back) std::memcpy(v.proj_back_name, alt_name_, sizeof v.proj_back_name);
    }
    v.engine_restarted = restarted_ ? 1 : 0;   // D7
    v.restart_autosave = restarted_ && restart_autosave_ ? 1 : 0;
    v.restart_was_playing = restarted_ && restart_playing_ ? 1 : 0;
    const uint32_t ver = project_list.version();
    if (ver != list_seen_ && project_list.read(list_tmp_, 4)) {
        std::memcpy(&list_, &list_tmp_, sizeof list_);
        list_seen_ = ver;
    }
    std::memcpy(v.project_name, proj_name_, sizeof v.project_name);
    v.project_dirty = project_dirty();
    v.project_busy = busy_kind_;
    v.recovery = list_.recovery;
    v.proj_count = list_.count;
    v.proj_total = list_.total;
    v.proj_gen = list_.gen;
    v.project_earlier = project_earlier_;
    if (project_stage_list.read(project_stage_tmp_, 2)) project_stage_ = project_stage_tmp_;
    v.project_stage = project_stage_;
    v.recovery_time = list_.recovery_time;
    v.project_saved_time = saved_time_;
    v.tmpl_count = list_.tmpl_count;   // WM12
    std::memcpy(v.tmpl_name, list_.tmpl_name, sizeof v.tmpl_name);
    v.proj_current = 255;
    for (int i = 0; i < list_.count && i < kProjectListMax; i++) {
        v.proj[i] = list_.e[i];
        v.proj[i].flags = uint8_t(v.proj[i].flags & ~kProjCurrent);
        if (proj_name_[0] && std::strncmp(list_.e[i].name, proj_name_, kProjectNameLen) == 0) {
            v.proj_current = uint8_t(i);
            v.proj[i].flags |= kProjCurrent;
        }
    }
    for (int i = list_.count; i < kProjectListMax; i++) std::memset(&v.proj[i], 0, sizeof v.proj[i]);
}

}  // namespace kern
