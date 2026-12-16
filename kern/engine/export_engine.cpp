// KERN: EXPORT on the audio thread's side (BACKLOG SM26, docs/concept/35-export.md). Asks the
// storage thread for a render on an engine of its own, shows the worker's state, says when it ends.
// The audio thread never renders for an export: with the transport stopped it only copies the
// project to storage_ (as an autosave does) and reads atomics. No allocation, no files.
#include "../core/settings.hpp"
#include "../machines/buses.hpp"
#include "engine.hpp"
#include "machine_bank.hpp"

namespace kern {

void Engine::set_export_taps(float* stems, float* pre_l, float* pre_r) { mixer_->set_export_taps(stems, pre_l, pre_r); }

void Engine::export_request() {
    if (export_status.state.load(std::memory_order_acquire) == kExRunning) {   // again: cancel
        export_status.cancel.store(1, std::memory_order_relaxed);
        toast("Export: cancelling");
        return;
    }
    if (playing_ || countin_on_) {   // offline, but stopped only: the card and the cores are the live set's
        toast("Export: stop the transport first");
        return;
    }
    if (storage_busy_) {
        toast("Storage busy, try again");
        return;
    }
    if (!storage_free_for(StorageOp::Export)) {
        toast("%s waits for bar %u: cancel it first", pq_name_, unsigned(pq_line_ / uint64_t(bar16()) + 1));
        return;
    }
    StorageRequest r{};
    r.op = StorageOp::Export;
    r.slot = ex_opt_[0];
    r.flag = ex_opt_[1];
    r.dirty = uint8_t((ex_opt_[2] ? 1 : 0) | (ex_opt_[3] ? 2 : 0));
    std::memcpy(r.name, proj_name_, sizeof r.name);
    snapshot_to_storage(r, 0);   // the project as it is now; the request goes when the copy is done
    toast("Export: copying the project");
}

void Engine::export_result(const StorageResult& r) {
    storage_busy_ = false;
    busy_kind_ = 0;
    if (r.ok) {
        char base[48];
        export_folder_name(base, sizeof base, r.name);
        toast("Exporting to Export/%s-%03u", base, unsigned(export_status.seq.load()));
        return;
    }
    static const char* const kWhy[] = {"failed", "no chain: set EXP SOURCE to PATTERN", "cannot make KERN-DATA/Export",
                                       "cannot write the files", "no memory", "already running", "missing or unreadable samples"};
    export_status.err.store(r.slot, std::memory_order_relaxed);
    export_status.state.store(kExFailed, std::memory_order_relaxed);
    toast("Export: %s", kWhy[r.slot < 7 ? r.slot : 0]);
}

void Engine::export_poll() {
    const uint32_t run = export_status.run.load(std::memory_order_acquire);
    if (run == ex_run_seen_) return;
    ex_run_seen_ = run;
    const uint8_t st = export_status.state.load(std::memory_order_relaxed);
    if (st == kExDone) {
        const uint32_t s = export_status.seconds.load(std::memory_order_relaxed);
        char folder[64];
        for (size_t i = 0; i < sizeof folder; i++) folder[i] = export_status.folder[i].load(std::memory_order_relaxed);
        folder[sizeof folder - 1] = 0;
        // 23-character project + suffix, duration and CAP all fit the 48-byte toast.
        toast("Export/%s %u:%02u%s", folder, unsigned(s / 60), unsigned(s % 60),
              export_status.capped.load() ? " CAP" : "");
    } else if (st == kExCancelled) {
        toast("Export cancelled");
    } else if (st == kExFailed) {
        toast("Export failed: %s", export_status.err.load() == kExErrWrite ? "the card is full or gone" : "see the log");
    }
}

void Engine::build_view_export(EngineView& v) {
    v.ex_source = ex_opt_[0];
    v.ex_format = ex_opt_[1];
    v.ex_stems = ex_opt_[2];
    v.ex_midi = ex_opt_[3];
    v.ex_state = export_status.state.load(std::memory_order_relaxed);
    v.ex_percent = export_status.percent.load(std::memory_order_relaxed);
    v.ex_err = export_status.err.load(std::memory_order_relaxed);
    v.ex_capped = export_status.capped.load(std::memory_order_relaxed);
    v.ex_seq = export_status.seq.load(std::memory_order_relaxed);
    v.ex_files = export_status.files.load(std::memory_order_relaxed);
    v.ex_seconds = export_status.seconds.load(std::memory_order_relaxed);
}

}  // namespace kern
