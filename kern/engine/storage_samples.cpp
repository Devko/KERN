// KERN: the storage thread's side of the SAMPLER's samples (docs/concept/15-sampler.md SP5, SP6): a
// project's samples are loaded into the bank before the project plays; the folder list of
// KERN-DATA/Samples/ and the files an assign loads (Engine::to_samples / from_samples).
#include <cstdio>
#include <strings.h>
#include <cstring>

#include <ctime>
#include <sys/stat.h>

#include "../core/project_samples.hpp"
#include "../core/sample_zones.hpp"
#include "engine.hpp"
#include "factory_samples.hpp"
#include "machine_bank.hpp"
#include "storage.hpp"
#include "expansion_index.hpp"
#include "expansion.hpp"

namespace kern {

void Storage::resolve_samples(Engine& e, Project& p, bool may_evict) {
    SampleStore& st = e.machine_bank().samples();
    char dir[512];
    std::snprintf(dir, sizeof dir, "%s/Samples", dir_);
    missing_samples_ = 0;
    lacked_room_ = false;
    missing_sample_[0] = 0;
    for (int i = 0; i < kProjectSamples; i++) {
        p.sample_slot[i] = 0;
        p.sample_serial[i] = 0;
    }
    for (int i = 0; i < kProjectSamples; i++) {
        const char* path = p.sample_path[i];
        if (path[0] == 0 || !project_sample_used(p, i)) continue;
        SampleLoad why = SampleLoad::Ok;
        int s = st.acquire(dir, path, why, may_evict);
        char moved[kSamplePathLen];
        if (s < 0 && why == SampleLoad::NoFile && expansion_relink(dir, path, moved)) {
            path = moved;
            s = st.acquire(dir, path, why, may_evict);
        }
        const bool room = why == SampleLoad::OverBudget || why == SampleLoad::NoSlot;
        if (s < 0 && (room || why == SampleLoad::NoMemory) && !may_evict) lacked_room_ = true;
        if (s >= 0) {
            if (path == moved) std::strcpy(p.sample_path[i], moved);
            p.sample_slot[i] = uint8_t(s);
            p.sample_serial[i] = st.serial(s);
            continue;
        }
        if (missing_samples_++ == 0) {
            const char* base = std::strrchr(path, '/');
            std::snprintf(missing_sample_, sizeof missing_sample_, "%.*s", int(sizeof missing_sample_ - 1), base ? base + 1 : path);
        }
        std::fprintf(stderr, "kern-engine: sample %s: %s\n", path, sample_load_text(why));
    }
}

namespace {

// dir/name into kSamplePathLen bytes, cut to fit (the list leaves out names that would not fit).
void join(char* out, const char* dir, const char* name) {
    size_t k = 0;
    for (const char* s = dir; *s && k + 1 < size_t(kSamplePathLen); s++) out[k++] = *s;
    if (dir[0] && k + 1 < size_t(kSamplePathLen)) out[k++] = '/';
    for (const char* s = name; *s && k + 1 < size_t(kSamplePathLen); s++) out[k++] = *s;
    out[k] = 0;
}

void push_result(Engine& e, const SampleResult& r) {
    while (!e.from_samples.push(r)) {
        const timespec ts{0, 1000000};
        nanosleep(&ts, nullptr);
    }
}

}  // namespace

struct ExpansionWork {
    std::shared_ptr<ExpansionJob> job;
    SampleResult result{};
    uint8_t flags;
    bool preview;
};

bool Storage::sample_poll(Engine& e) {
    StorageRequest req;
    SampleListData& L = *slist_;
    auto& catalog = *expansion_index_;
    const auto publish = [&] {
        L.estimate_entry = -1;
        if (!++L.gen) L.gen = 1;
        e.sample_list.write(L);
    };
    auto& store = e.machine_bank().samples();
    auto& work = expansion_work_;
    // Finish assignments in order. Auditions can be superseded before publication.
    if ((work && !work->preview) || !e.to_samples.pop(req)) {
        if (work) {
            SampleLoad why = SampleLoad::Ok;
            const int s = store.advance(*work->job, work->preview, L.load_percent, why);
            if (s != -2) {
                auto& result = work->result;
                if (s >= 0) {
                    auto& z = result.z[0];
                    z.slot = uint8_t(s);
                    z.serial = store.serial(s);
                    z.root = kZoneFileRoot;
                    z.vel_lo = 1;
                    z.vel_hi = z.key_hi = 127;
                    result.n = result.ok = 1;
                    if (!work->preview) catalog.remember(z.path, work->flags);
                }
                result.err = uint8_t(why);
                push_result(e, result);
                work.reset();
                L.load_percent = 0;
            }
            e.sample_list.write(L);
            return true;
        }
        if (!catalog.scanning()) return false;
        catalog.step();
        if (!catalog.scanning() && L.filter) {
            catalog.show(L,L.filter,L.page);
            publish();
        }
        return true;
    }
    char root[512];
    std::snprintf(root, sizeof root, "%s/Samples", dir_);
    if (factory_samples_) {   // the first request (the engine's first scan): KERN Factory/ before the list
        factory_samples_ = false;
        const int n = factory_samples_install(root);
        if (n > 0) std::fprintf(stderr, "kern-engine: wrote %d factory samples to %s/%s\n", n, root, kFactorySampleDir);
        if (n < 0) std::fprintf(stderr, "kern-engine: factory samples: could not write %s/%s\n", root, kFactorySampleDir);
    }
    const bool audition = req.op == StorageOp::SampleAudition;
    const bool assign = req.op == StorageOp::SampleAssign;
    if (work && (audition || assign || req.op == StorageOp::KitLoad)) {
        work.reset();
        L.load_percent = 0;
        e.sample_list.write(L);
    }
    const bool estimate = req.op == StorageOp::SampleScan && req.flag == 13;
    if (estimate || (audition && req.flag == 2) || assign) {
        if (req.gen == L.gen && req.index >= 0 && req.index < L.count) {
            const auto& en = L.e[req.index];
            char path[kSamplePathLen];
            join(path, L.dir, en.name);
            if (estimate) {
                L.estimate_entry = int16_t(req.index);
                L.free_bytes = SampleStore::kBudgetBytes - store.bytes();
                L.estimate_bytes = store.find(path) < 0 ? expansion_estimate(root, path) : UINT64_MAX;
                e.sample_list.write(L);
            } else if ((en.flags & kSampleEntryKit) && store.find(path) < 0) {
                if (audition) store.audition_end();
                store.collect();
                work = std::make_shared<ExpansionWork>();
                work->preview = audition;
                work->flags = en.flags;
                auto& r = work->result;
                r.track = req.slot;
                r.zone = audition ? -1 : int8_t(int(req.flag) - 1);
                r.audition = audition ? 6 : 0;
                std::strcpy(r.z[0].path, path);
                std::snprintf(r.what, sizeof r.what, "%.*s", int(sizeof r.what - 1), en.name);
                SampleLoad why = SampleLoad::Ok;
                L.estimate_entry = int16_t(req.index);
                L.free_bytes = SampleStore::kBudgetBytes - store.bytes();
                work->job = store.prepare(root, path, why, L.estimate_bytes);
                if (!work->job) {
                    r.err = uint8_t(why);
                    push_result(e, r);
                    work.reset();
                } else L.load_percent = 1;
                e.sample_list.write(L);
                return true;
            }
        }
        if (estimate) return true;
    }
    if (req.op == StorageOp::KitSave || req.op == StorageOp::KitLoad) {
        auto& transfer = e.kit_transfer;
        const bool save = req.op == StorageOp::KitSave;
        SampleResult result{};
        result.audition = save ? 7 : 8;
        result.track = req.slot;
        result.zone = -1;
        result.ok = save ? kit_save(dir_, req.index, transfer.file) : kit_load(dir_, req.index, transfer.file);
        if (save && result.ok) {
            kit_names(dir_, L.slot_names);
            publish();
        } else if (result.ok) {
            auto& store = e.machine_bank().samples();
            SampleUse acquired{};
            auto rollback = [&] {
                for (int s = 0; s < kSampleSlots; ++s)
                    if (acquired.has(s)) store.retire(s);
                result.n = 0;
            };
            auto fetch = [&](const char* path, int i) {
                SampleLoad why = SampleLoad::Ok;
                bool fresh = store.find(path) < 0;
                const int slot = store.acquire(root,path,why);
                if (slot < 0) { result.err = uint8_t(why); return false; }
                if (fresh) acquired.set(slot);
                transfer.slots[i] = uint8_t(slot);
                transfer.serials[i] = store.serial(slot);
                return true;
            };
            if (transfer.file.count) {
                result.n = transfer.file.count;
                for (int i=0; result.ok && i<result.n; ++i) {
                    const auto& src = transfer.file.zones[i];
                    if (!sample_name_ok(src.path) || !fetch(src.path,i)) { result.ok=0; break; }
                    auto& z = result.z[i];
                    std::memcpy(z.path,src.path,sizeof z.path);
                    z.slot=transfer.slots[i];
                    z.serial=transfer.serials[i];
                    z.root=src.zone.root;
                    z.key_lo=src.zone.key_lo;
                    z.key_hi=src.zone.key_hi;
                    z.vel_lo=src.zone.vel_lo;
                    z.vel_hi=src.zone.vel_hi;
                }
                if (!result.ok) rollback();
                push_result(e,result);
                return true;
            }
            result.ok = fetch(transfer.file.program,128);
            for (int i=0; result.ok && i<128; ++i) {
                const auto& h = transfer.file.hits[i];
                if (h.active && h.lo) result.ok = fetch(h.path,i);
            }
            if (result.ok) {
                result.n = 1;
                auto& z = result.z[0];
                std::memcpy(z.path,transfer.file.program,sizeof z.path);
                z.slot = transfer.slots[128];
                z.serial = transfer.serials[128];
                z.root = 60;
                z.vel_lo = 1;
                z.vel_hi = z.key_hi = 127;
            } else rollback();
        }
        push_result(e,result);
        return true;
    }
    if (req.op == StorageOp::SampleScan) {
        if ((req.flag >= 4 && req.flag <= 12) || (!req.flag && L.filter)) {
            int filter = L.filter ? L.filter : 4;
            int page = L.page;
            if (req.flag >= 4 && req.flag <= 8) { filter = req.flag; page = req.index; }
            if (req.flag == 9) {
                if (!L.filter || req.gen != L.gen || req.index < 0 || req.index >= L.count) return true;
                if (!catalog.toggle(L.e[req.index].name))
                    std::fprintf(stderr, "kern-engine: expansion favorites full or write failed\n");
            }
            if (req.flag == 11) { catalog.edit(req.index); page = 0; }
            if (req.flag == 12) { catalog.choose(req.index); page = 0; }
            if (req.flag == 10 || !catalog.started()) {
                if (!catalog.started()) catalog.load_favorites(dir_);
                kit_names(dir_, L.slot_names);
                catalog.begin(root, req.flag == 10);
                page = 0;
            }
            catalog.show(L, filter, page);
            publish();
            return true;
        }
        L.cached = L.scanning = L.filter = 0;
        L.page = L.total = L.unsupported = L.overlong = 0;
        L.query[0] = L.pack[0] = 0;
        L.pack_index = L.pack_count = 0;
        char rel[kSamplePathLen];
        std::snprintf(rel, sizeof rel, "%s", L.dir);
        if (req.flag == 1 && req.gen == L.gen && req.index >= 0 && req.index < L.count &&
            (L.e[req.index].flags & kSampleEntryDir)) {
            join(rel, L.dir, L.e[req.index].name);
        } else if (req.flag == 2) {
            char* slash = std::strrchr(rel, '/');
            if (slash) *slash = 0;
            else rel[0] = 0;
        } else if (req.flag == 3) {
            rel[0] = 0;
        }
        if (!sample_list_read(root, rel, L) && !sample_list_read(root, "", L)) {   // gone: the top
            L.count = 0;
            L.dir[0] = 0;
        }
        publish();
        return true;
    }
    if (req.op == StorageOp::SampleAudition) {
        SampleStore& st = e.machine_bank().samples();
        if (req.flag == 0) {   // the audition ended: its own file goes
            st.audition_end();
            return true;
        }
        SampleResult* res = new SampleResult();
        const bool preview = req.flag == 2;
        res->audition = preview ? 6 : 1;
        res->track = req.slot;
        SampleLoad why = SampleLoad::Ok;
        if (req.gen != L.gen || req.index < 0 || req.index >= L.count || (L.e[req.index].flags & (kSampleEntryDir | (preview ? 0 : kSampleEntryKit)))) {
            res->err = 255;
        } else {
            const SampleEntry& en = L.e[req.index];
            std::snprintf(res->what, sizeof res->what, "%s", en.name);
            char path[kSamplePathLen];
            join(path, L.dir, en.name);
            const int s = st.audition(root, path, why);
            if (s >= 0) {
                if (preview) std::snprintf(res->z[0].path, sizeof res->z[0].path, "%s", path);
                res->z[0].slot = uint8_t(s);
                res->z[0].serial = st.serial(s);
                res->n = 1;
                res->ok = 1;
            }
            res->err = uint8_t(why);
        }
        push_result(e, *res);
        delete res;
        return true;
    }
    if (req.op == StorageOp::SampleDelete || req.op == StorageOp::SampleRename) {   // WG1
        sample_file(e, root, req);
        return true;
    }
    if (req.op == StorageOp::SampleEdit) {   // SAMPLE EDIT (storage_sample_edit.cpp)
        sample_edit(e, root, req);
        return true;
    }
    if (req.op == StorageOp::SampleAssignPath) {
        // A preset's samples (13 §3): a factory file the card lacks is written again first.
        char path[kSamplePathLen];
        std::snprintf(path, sizeof path, "%s", req.preset.sample);
        SampleResult* res = new SampleResult();
        res->track = req.slot;
        res->zone = -1;
        res->preset = 1;
        res->preset_generation = req.gen;
        const char* base = std::strrchr(path, '/');
        std::snprintf(res->what, sizeof res->what, "%.*s", int(sizeof res->what - 1), base ? base + 1 : path);
        char full[800];
        std::snprintf(full, sizeof full, "%s/%s", root, path);
        struct stat stt;
        bool exists = ::stat(full, &stt) == 0;
        if (!exists) {
            for (int i = 0; i < factory_sample_count(); i++) {   // a factory folder: its files
                const char* f = factory_sample_path(i);
                const size_t n = std::strlen(path);
                if (std::strcmp(f, path) == 0 || (std::strncmp(f, path, n) == 0 && f[n] == '/'))
                    factory_sample_write(root, i);
            }
            exists = ::stat(full, &stt) == 0;
        }
        SampleLoad why = SampleLoad::Ok;
        if (!exists || !sample_name_ok(path)) why = SampleLoad::NoFile;
        else assign_into(e, root, path, S_ISDIR(stt.st_mode), *res, why);
        res->ok = res->n > 0 ? 1 : 0;
        res->err = uint8_t(why);
        push_result(e, *res);
        delete res;
        return true;
    }
    if (req.op != StorageOp::SampleAssign) return true;

    SampleResult* res = new SampleResult();
    res->track = req.slot;
    res->zone = int8_t(int(req.flag) - 1);
    if (req.gen != L.gen || req.index < 0 || req.index >= L.count) {
        res->err = 255;
        push_result(e, *res);
        delete res;
        return true;
    }
    const SampleEntry& en = L.e[req.index];
    std::snprintf(res->what, sizeof res->what, "%s", en.name);
    char path[kSamplePathLen];
    join(path, L.dir, en.name);
    SampleLoad why = SampleLoad::Ok;
    const bool dir = (en.flags & kSampleEntryDir) != 0;
    if (dir) res->zone = -1;
    assign_into(e, root, path, dir, *res, why);
    if (!dir && res->n) catalog.remember(path,en.flags);
    res->ok = res->n > 0 ? 1 : 0;
    res->err = uint8_t(why);
    push_result(e, *res);
    delete res;
    return true;
}

// WG1: a file of the browsed folder moves to Trash/Samples/<folder>/<name> <stamp>.<ext> (never erased), or
// is renamed in place. The folder list is read again and published either way; the answer is a SampleResult
// (audition 4 delete, 5 rename). The engine already refused folders and files the project plays.
void Storage::sample_file(Engine& e, const char* root, const StorageRequest& req) {
    SampleListData& L = *slist_;
    const bool ren = req.op == StorageOp::SampleRename;
    SampleResult* res = new SampleResult();
    res->audition = ren ? 5 : 4;
    res->zone = -1;
    if (req.gen != L.gen || req.index < 0 || req.index >= L.count || (L.e[req.index].flags & (kSampleEntryDir | kSampleEntryReadOnly))) {
        res->err = 255;
        push_result(e, *res);
        delete res;
        return;
    }
    const SampleEntry en = L.e[req.index];
    std::snprintf(res->what, sizeof res->what, "%s", en.name);
    char rel[kSamplePathLen], from[800], to[1200];
    join(rel, L.dir, en.name);
    std::snprintf(from, sizeof from, "%s/%s", root, rel);
    const char* dot = std::strrchr(en.name, '.');
    const char* ext = dot ? dot : ".wav";
    const size_t stem = dot ? size_t(dot - en.name) : std::strlen(en.name);
    bool ok = false;
    struct stat st;
    if (ren) {
        char nn[kProjectNameLen + 8];
        std::snprintf(nn, sizeof nn, "%.*s%s", kProjectNameLen - 1, req.name, ext);
        std::snprintf(res->what, sizeof res->what, "%s", nn);
        char nrel[kSamplePathLen];
        join(nrel, L.dir, nn);
        std::snprintf(to, sizeof to, "%s/%s", root, nrel);
        if (::stat(to, &st) == 0 && strcasecmp(nn, en.name) != 0) res->err = 2;   // exists
        else ok = ::rename(from, to) == 0;
    } else {
        auto mk = [&](const char* path) { ::mkdir(path, 0777); };
        char d[900];
        std::snprintf(d, sizeof d, "%s/Trash", dir_);
        mk(d);
        std::snprintf(d, sizeof d, "%s/Trash/Samples", dir_);
        mk(d);
        for (const char* s = L.dir; *s;) {   // one level at a time: Trash/Samples/DRUMS, .../808 KIT
            const char* slash = std::strchr(s, '/');
            const size_t n = slash ? size_t(slash - s) : std::strlen(s);
            std::snprintf(d + std::strlen(d), sizeof d - std::strlen(d), "/%.*s", int(n), s);
            mk(d);
            s += n + (slash ? 1 : 0);
        }
        char stamp[32];
        const time_t now = std::time(nullptr);
        struct tm tmv;
        localtime_r(&now, &tmv);
        std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tmv);
        for (int k = 1; k < 100; k++) {
            if (k == 1) std::snprintf(to, sizeof to, "%s/%.*s %s%s", d, int(stem), en.name, stamp, ext);
            else std::snprintf(to, sizeof to, "%s/%.*s %s %d%s", d, int(stem), en.name, stamp, k, ext);
            if (::stat(to, &st) != 0) break;
        }
        ok = ::rename(from, to) == 0;
    }
    res->ok = ok ? 1 : 0;
    if (!ok && res->err == 0) res->err = 1;
    if (ok) {   // the folder as it is now
        char dir[kSamplePathLen];
        std::snprintf(dir, sizeof dir, "%s", L.dir);
        sample_list_read(root, dir, L);
        L.gen++;
        if (L.gen == 0) L.gen = 1;
        e.sample_list.write(L);
    }
    push_result(e, *res);
    delete res;
}

// A file as one zone (all keys, all velocities, its own root), or a folder's files as zones (15 §2,
// at most 32 files read) into `res`.
void Storage::assign_into(Engine& e, const char* root, const char* path, bool dir, SampleResult& res,
                          SampleLoad& why) {
    SampleStore& st = e.machine_bank().samples();
    if (!dir) {
        const int s = st.acquire(root, path, why);
        if (s >= 0) {
            SampleResultZone& z = res.z[0];
            std::snprintf(z.path, sizeof z.path, "%s", path);
            z.slot = uint8_t(s);
            z.root = kZoneFileRoot;
            z.key_lo = 0;
            z.key_hi = 127;
            z.vel_lo = 1;
            z.vel_hi = 127;
            z.serial = st.serial(s);
            res.n = 1;
        }
        return;
    }
    constexpr int kMax = 2 * kSampleZones;
    char (*names)[kSamplePathLen] = new char[kMax][kSamplePathLen];
    char (*full)[kSamplePathLen] = new char[kMax][kSamplePathLen];
    ZoneFile files[kMax];
    bool fresh[kMax] = {};
    const int k = sample_folder_wavs(root, path, names, kMax);
    int m = 0;
    for (int i = 0; i < k; i++) {
        join(full[m], path, names[i]);
        const bool had = st.find(full[m]) >= 0;
        SampleLoad w = SampleLoad::Ok;
        const int s = st.acquire(root, full[m], w);
        if (s < 0) {
            why = w;
            continue;
        }
        const SampleData* d = st.table().get(s);
        files[m] = ZoneFile{uint8_t(s), d ? d->root : -1, names[i]};
        fresh[m] = !had;
        m++;
    }
    SampleMap map{};
    res.left = uint8_t(sample_zones_from_files(files, m, map));
    bool used[kMax] = {};
    for (int z = 0; z < map.nzones; z++) {
        const SampleZone& zone = map.zones[z];
        int f = 0;
        while (f < m && files[f].slot != zone.slot) f++;
        if (f == m) continue;
        used[f] = true;
        SampleResultZone& out = res.z[res.n++];
        std::snprintf(out.path, sizeof out.path, "%s", full[f]);
        out.slot = zone.slot;
        out.root = zone.root;
        out.key_lo = zone.key_lo;
        out.key_hi = zone.key_hi;
        out.vel_lo = zone.vel_lo;
        out.vel_hi = zone.vel_hi;
        out.pad_flags = zone.pad.flags;
        out.serial = st.serial(zone.slot);
    }
    for (int f = 0; f < m; f++)
        if (fresh[f] && !used[f]) st.retire(files[f].slot);   // read for its root, not a zone
    if (res.n == 0 && why == SampleLoad::Ok) why = SampleLoad::NoFile;
    delete[] names;
    delete[] full;
}

}  // namespace kern
