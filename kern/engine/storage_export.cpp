// KERN: the storage thread's side of EXPORT (BACKLOG SM26, docs/concept/35-export.md). It takes the
// project the audio thread copied to storage_, builds an engine of its own from it, resolves its
// samples into that engine's bank, and starts a worker thread that renders and writes the files
// (export_run, engine/export.cpp). The worker lives past the request; poll() reaps it.
#include <atomic>
#include <cstdio>
#include <cstring>
#include <new>
#include <thread>
#include <unistd.h>

#include "../platform/platform.hpp"
#include "engine.hpp"
#include "export.hpp"
#include "machine_bank.hpp"
#include "storage.hpp"

namespace kern {

struct Storage::ExportJob {
    std::thread th;
    Engine* eng = nullptr;   // the worker's own; the worker frees it
    ExportStatus* st = nullptr;
    ExportOptions opt;
    char folder[512] = {};
    char name[kProjectNameLen] = {};
    uint32_t rate = 44100;
    std::atomic<bool> finished{false};
};

namespace {

void worker(Storage::ExportJob* j);

}  // namespace

bool Storage::export_start(Engine& e, const StorageRequest& req, uint8_t& err) {
    export_reap(false);
    if (export_ != nullptr) {
        err = kExErrBusy;
        return false;
    }
    ExportOptions opt;
    opt.source = req.slot < kExportSources ? req.slot : uint8_t(kExportSong);
    opt.format = req.flag < kExportFormats ? req.flag : uint8_t(kExportPcm24);
    opt.stems = req.dirty & 1u ? 1 : 0;
    opt.midi = req.dirty & 2u ? 1 : 0;
    uint64_t sample_limit;
    if (!reserve_export(sample_limit)) {
        err = kExErrMemory;
        return false;
    }
    Project* p = new (std::nothrow) Project;
    if (p == nullptr) {
        err = kExErrMemory;
        return false;
    }
    *p = e.storage_project();   // the audio thread's copy, complete (Engine::snapshot_step)
    if (!export_prepare_project(*p, opt)) {
        delete p;
        err = kExErrEmpty;
        return false;
    }
    ExportJob* j = new (std::nothrow) ExportJob;
    char folder[512];
    int seq = 0;
    if (j == nullptr || !export_make_folder(dir_, req.name[0] ? req.name : "KERN", opt.stems != 0, folder, sizeof folder, &seq)) {
        delete p;
        delete j;
        err = j == nullptr ? kExErrMemory : kExErrFolder;
        return false;
    }
    j->eng = new (std::nothrow) Engine;
    if (j->eng == nullptr || !j->eng->init(e.rate(), Engine::Role::Offline)) {
        delete p;
        delete j->eng;
        delete j;
        char stems[520];
        std::snprintf(stems, sizeof stems, "%s/stems", folder);
        ::rmdir(stems);
        ::rmdir(folder);
        err = kExErrMemory;
        return false;
    }
    j->eng->set_werk_tables(e.werk_tables());
    j->eng->machine_bank().samples().set_decode_limit(sample_limit);
    uint8_t sample_error = kExErrNone;
    {   // the project's samples, loaded again for this engine's bank: what the live load noted stays
        const int missing = missing_samples_;
        const bool lacked = lacked_room_;
        char first[sizeof missing_sample_];
        std::memcpy(first, missing_sample_, sizeof first);
        resolve_samples(*j->eng, *p, false);
        if (missing_samples_ > 0) sample_error = lacked_room_ ? kExErrMemory : kExErrSamples;
        missing_samples_ = missing;
        lacked_room_ = lacked;
        std::memcpy(missing_sample_, first, sizeof first);
    }
    if (sample_error != kExErrNone) {
        delete p;
        delete j->eng;
        delete j;
        char stems[520];
        std::snprintf(stems, sizeof stems, "%s/stems", folder);
        ::rmdir(stems);
        ::rmdir(folder);
        err = sample_error;
        return false;
    }
    j->eng->set_project(*p);
    delete p;
    j->st = &e.export_status;
    j->opt = opt;
    j->rate = uint32_t(e.rate() + 0.5f);
    std::snprintf(j->folder, sizeof j->folder, "%s", folder);
    std::snprintf(j->name, sizeof j->name, "%s", req.name[0] ? req.name : "KERN");
    e.export_status.percent.store(0);
    e.export_status.err.store(kExErrNone);
    e.export_status.cancel.store(0);
    e.export_status.seq.store(uint16_t(seq));
    e.export_status.capped.store(0);
    const char* base = std::strrchr(folder, '/');
    base = base ? base + 1 : folder;
    for (size_t i = 0; i < 64; i++)
        e.export_status.folder[i].store(i < std::strlen(base) ? base[i] : 0, std::memory_order_relaxed);
    e.export_status.state.store(kExRunning, std::memory_order_release);
    export_ = j;
    j->th = std::thread(worker, j);
    return true;
}

namespace {

void worker(Storage::ExportJob* j) {
    sys::set_thread_background("kern-export");
    ExportResult res;
    export_run(*j->eng, j->folder, j->name, j->opt, *j->st, &res);
    delete j->eng;   // its pools and its samples
    j->eng = nullptr;
    ExportStatus& st = *j->st;
    st.err.store(res.err);
    st.files.store(uint16_t(res.cancelled ? 0 : 1 + res.stems + (res.midi ? 1 : 0) + (res.capped ? 1 : 0)));
    st.seconds.store(uint32_t(res.frames / j->rate));
    st.capped.store(res.capped ? 1 : 0);
    st.percent.store(res.ok ? 100 : st.percent.load());
    std::fprintf(stderr, "kern-engine: export %s: %s, %.1f s of music at %.1fx real time, %d stems, %d notes\n", j->folder,
                 res.ok ? "done" : res.cancelled ? "cancelled" : "FAILED", double(res.frames) / double(j->rate),
                 res.cpu_x, res.stems, res.notes);
    st.state.store(res.ok ? kExDone : res.cancelled ? kExCancelled : kExFailed, std::memory_order_release);
    st.run.fetch_add(1, std::memory_order_release);
    j->finished.store(true, std::memory_order_release);
}

}  // namespace

// Joins a worker that has ended (wait: or the one running, after asking it to stop).
void Storage::export_reap(bool wait) {
    if (export_ == nullptr) return;
    if (wait && !export_->finished.load(std::memory_order_acquire)) export_->st->cancel.store(1);
    if (!wait && !export_->finished.load(std::memory_order_acquire)) return;
    if (export_->th.joinable()) export_->th.join();
    delete export_;
    export_ = nullptr;
}

}  // namespace kern
