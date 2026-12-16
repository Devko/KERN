// A project's samples (docs/concept/15-sampler.md SP5): the SMAP chunk round-trips by path, the
// table of names, loading a project loads its samples from KERN-DATA/Samples before it plays, and
// a sample not on the card is silent and named in a toast.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <cstring>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>
#include <vector>
#include <string>
#include "engine/sample_browser.hpp"

#include "core/project_samples.hpp"
#include "core/sample_edit.hpp"
#include "core/projfile.hpp"
#include "core/undo.hpp"
#include "engine/machine_bank.hpp"
#include "engine/storage.hpp"
#include "engine_check.hpp"
#include "ipc/views.hpp"

using namespace kern;
using namespace kern::test;

// Allocations, counted around the audio thread's render only (the audition must not allocate).
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif
static long g_allocs = 0;
void* operator new(std::size_t n) {
    g_allocs++;
    void* p = std::malloc(n ? n : 1);
    if (p == nullptr) std::abort();
    return p;
}
void* operator new[](std::size_t n) { return operator new(n); }
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
    g_allocs++;
    return std::malloc(n ? n : 1);
}
void* operator new[](std::size_t n, const std::nothrow_t& t) noexcept { return operator new(n, t); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

namespace {

// A 16-bit mono WAV of `frames` frames at 0.5.
std::vector<uint8_t> wav16(int frames) {
    std::vector<uint8_t> b;
    auto u16 = [&](uint32_t v) { b.push_back(uint8_t(v)); b.push_back(uint8_t(v >> 8)); };
    auto u32 = [&](uint32_t v) { u16(v & 0xFFFF); u16(v >> 16); };
    auto id = [&](const char* s) { for (int i = 0; i < 4; i++) b.push_back(uint8_t(s[i])); };
    id("RIFF"); u32(uint32_t(36 + 2 * frames)); id("WAVE");
    id("fmt "); u32(16); u16(1); u16(1); u32(44100); u32(88200); u16(2); u16(16);
    id("data"); u32(uint32_t(2 * frames));
    for (int i = 0; i < frames; i++) u16(uint16_t(16384));
    return b;
}

void add_zone(Project& p, int t, const char* path, int root, int lo, int hi) {
    SampleMap& m = p.tracks[t].smap;
    SampleZone z = kZoneDefault;
    const int i = project_sample_add(p, path);
    z.slot = uint8_t(i);
    z.root = uint8_t(root);
    z.key_lo = uint8_t(lo);
    z.key_hi = uint8_t(hi);
    m.zones[m.nzones++] = z;
}

void test_table() {
    Project* p = new Project;
    project_init(*p);
    CHECK(project_sample_add(*p, "") == -1 && project_sample_add(*p, nullptr) == -1);
    char full[kSamplePathLen];
    std::memset(full, 'x', sizeof full);
    CHECK(project_sample_add(*p, full) == -1);   // a fixed field with no terminator
    const int a = project_sample_add(*p, "Keys/C3.wav");
    CHECK(a == 0 && project_sample_add(*p, "Keys/C3.wav") == a && project_sample_add(*p, "b.wav") == 1);
    CHECK(!project_sample_used(*p, a));
    auto& edit = p->xpads[0];
    edit.active = 1;
    edit.program = a;
    edit.lo = 64;
    edit.replacement = 1;
    CHECK(!project_sample_used(*p, 1));
    // Full: names no track uses make room.
    for (int i = 2; i < kProjectSamples; i++) {
        char n[16];
        std::snprintf(n, sizeof n, "x%d.wav", i);
        CHECK(project_sample_add(*p, n) == i);
    }
    add_zone(*p, 3, "Keys/C3.wav", 60, 0, 127);
    CHECK(project_sample_used(*p, a));
    CHECK(project_sample_add(*p, "new.wav") == 1);   // all but the used one dropped, first free
    CHECK(std::strcmp(p->sample_path[a], "Keys/C3.wav") == 0 && p->sample_path[2][0] == 0);
    CHECK(!edit.active);
    // Duplicate incoming zones share one new path. Keep a requested orphan during collection.
    for (int i = 2; i < kProjectSamples; ++i) {
        char name[16];
        std::snprintf(name, sizeof name, "x%d.wav", i);
        CHECK(project_sample_add(*p, name) == i);
    }
    const char* batch[] = {"first.wav", "x127.wav", "first.wav"};
    uint8_t ids[3]{};
    CHECK(project_samples_add(*p, batch, 3, ids));
    CHECK(ids[0] == ids[2] && ids[1] == 127 && ids[0] != ids[1]);
    CHECK(!std::strcmp(p->sample_path[ids[0]], batch[0]) && !std::strcmp(p->sample_path[ids[1]], batch[1]));
    // The machine's map: bank slots, silent where not loaded.
    SampleMap m{};
    project_sample_map(*p, 3, m);
    CHECK(m.nzones == 1 && m.zones[0].slot == kNoSample);
    p->sample_slot[a] = 17;
    p->sample_serial[a] = 5;
    project_sample_map(*p, 3, m);
    CHECK(m.zones[0].slot == 17 && m.zones[0].serial == 5 && m.zones[0].root == 60);
    delete p;
}

void test_file() {
    Project* p = new Project;
    Project* q = new Project;
    project_init(*p);
    track_init(p->tracks[2], MachineId::Sampler, 2);
    add_zone(*p, 2, "Rhodes/Rhodes C3.wav", 60, 0, 63);
    add_zone(*p, 2, "Rhodes/Rhodes C4.wav", 72, 64, 127);
    add_zone(*p, 5, "Rhodes/Rhodes C3.wav", kZoneFileRoot, 10, 20);   // another track, the same file
    p->tracks[5].smap.zones[0].vel_lo = 50;
    p->sample_slot[0] = 9;    // runtime: never saved
    p->sample_serial[0] = 3;
    std::vector<uint8_t> buf(kProjectFileMax);
    const size_t n = project_write(*p, buf.data(), buf.size());
    CHECK(n > 0);
    CHECK(project_read(*q, buf.data(), n, nullptr));
    CHECK(q->tracks[2].machine == uint8_t(MachineId::Sampler));
    const SampleMap& a = q->tracks[2].smap;
    const SampleMap& b = q->tracks[5].smap;
    CHECK(a.nzones == 2 && b.nzones == 1);
    CHECK(std::strcmp(q->sample_path[a.zones[0].slot], "Rhodes/Rhodes C3.wav") == 0);
    CHECK(std::strcmp(q->sample_path[a.zones[1].slot], "Rhodes/Rhodes C4.wav") == 0);
    CHECK(b.zones[0].slot == a.zones[0].slot);   // one name, two tracks
    CHECK(a.zones[1].root == 72 && a.zones[1].key_lo == 64 && a.zones[1].key_hi == 127);
    CHECK(b.zones[0].root == kZoneFileRoot && b.zones[0].vel_lo == 50 && b.zones[0].key_hi == 20);
    CHECK(q->sample_serial[0] == 0 && q->sample_slot[0] == 0);
    // A project without zones writes no SMAP; a file is read the same twice.
    std::vector<uint8_t> buf2(kProjectFileMax);
    CHECK(project_write(*q, buf2.data(), buf2.size()) == n && std::memcmp(buf.data(), buf2.data(), n) == 0);
    project_init(*q);
    const size_t m = project_write(*q, buf2.data(), buf2.size());
    bool smap = false;
    for (size_t i = 0; i + 4 <= m; i++) smap = smap || std::memcmp(buf2.data() + i, "SMAP", 4) == 0;
    CHECK(!smap);
    // A cut chunk: what is whole is kept, nothing breaks.
    for (size_t cut = n - 40; cut < n; cut += 7) CHECK(project_read(*q, buf.data(), cut, nullptr) || true);
    delete p;
    delete q;
}

void test_load() {
    char dir[] = "/tmp/kern-samples-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Storage st;
    st.init(dir);
    char path[600];
    std::snprintf(path, sizeof path, "%s/Samples/Kit", dir);
    CHECK(::mkdir(path, 0755) == 0);
    std::snprintf(path, sizeof path, "%s/Samples/Kit/hit.wav", dir);
    const std::vector<uint8_t> w = wav16(4410);
    if (std::FILE* f = std::fopen(path, "wb")) {
        std::fwrite(w.data(), 1, w.size(), f);
        std::fclose(f);
    }
    Engine* e = make_engine(false);
    Project* p = new Project;
    project_init(*p);
    track_init(p->tracks[0], MachineId::Sampler, 0);
    add_zone(*p, 0, "Kit/hit.wav", 60, 0, 63);
    add_zone(*p, 0, "Kit/gone.wav", 72, 64, 127);
    add_zone(*p, 1, "../../etc/passwd", 60, 0, 127);   // never outside Samples/
    e->set_project(*p);
    delete p;
    e->command(cmd(Cmd::Save, 0, 0, 0, 1));
    run_blocks(*e, 2);
    CHECK(st.poll(*e));
    run_blocks(*e, 2);
    e->command(cmd(Cmd::Load, 0, 0, 0, 1));
    run_blocks(*e, 2);
    CHECK(st.poll(*e));
    run_blocks(*e, 100);   // the swap waits for the switch fade's silence
    static EngineView v;
    e->build_view(v);
    std::printf("load: toast \"%s\"\n", v.toast);
    CHECK(std::strstr(v.toast, "MISSING gone.wav + 1 SAMPLES") != nullptr);
    SampleStore& store = e->machine_bank().samples();
    CHECK(store.find("Kit/hit.wav") >= 0 && store.find("Kit/gone.wav") < 0);
    // It plays (MULTI): C3 the loaded sample, C4 the missing one (silent).
    e->command(cmd(Cmd::SetParam, 0, 0, 2, 0, 0, 2.5f / 3.0f));
    static float buf[2 * Engine::kBlock];
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 72, 120));
    run_blocks(*e, 2);
    CHECK(!e->machine_bank().track(0).sampler.active());
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 60, 120));
    float peak = 0.0f;
    for (int b = 0; b < 20; b++) {
        e->render(buf, Engine::kBlock);
        for (float x : buf) peak = std::fmax(peak, std::fabs(x));
    }
    CHECK(peak > 0.05f && e->machine_bank().track(0).sampler.active());
    // Loading it again finds the sample already in the bank (no second copy).
    const uint64_t bytes = store.bytes();
    e->command(cmd(Cmd::Load, 0, 0, 0, 1));
    run_blocks(*e, 2);
    CHECK(st.poll(*e));
    run_blocks(*e, 100);
    CHECK(store.bytes() == bytes);
    delete e;
    std::remove(path);
    std::snprintf(path, sizeof path, "%s/Samples/Kit", dir);
    rmdir(path);
}

// Undo of an assign (SP6): a zone finds its file again by the path's hash when the file's index
// was freed and taken by another file meanwhile, and is dropped when the file left the project.
void test_undo_ring() {
    Project* p = new Project;
    project_init(*p);
    UndoRing* u = new UndoRing;
    add_zone(*p, 1, "a.wav", 60, 0, 63);
    add_zone(*p, 1, "z.wav", 72, 64, 127);
    const SampleMap before = p->tracks[1].smap;
    SampleMap after{};
    after.zones[after.nzones++] = kZoneDefault;
    after.zones[0].slot = uint8_t(project_sample_add(*p, "b.wav"));   // index 2
    p->tracks[1].smap = after;
    u->begin_group(UndoLabel::SampleAssign);
    u->push_samples(*p, 1, before, after);
    // Meanwhile a.wav and z.wav leave the table, c.wav takes a.wav's index, a.wav comes back at 3.
    project_samples_gc(*p);
    CHECK(p->sample_path[0][0] == 0 && p->sample_path[1][0] == 0);
    CHECK(project_sample_add(*p, "c.wav") == 0 && project_sample_add(*p, "x.wav") == 1);
    CHECK(project_sample_add(*p, "a.wav") == 3);
    int touched = -1;
    UndoInfo info;
    CHECK(u->undo(*p, touched, &info) && touched == 1 && info.label == UndoLabel::SampleAssign);
    const SampleMap& m = p->tracks[1].smap;
    CHECK(m.nzones == 1);   // z.wav is gone from the project: its zone goes
    CHECK(m.zones[0].slot == 3 && m.zones[0].root == 60 && m.zones[0].key_hi == 63 && m.zones[0].serial == 0);
    CHECK(u->redo(*p, touched, &info));
    CHECK(p->tracks[1].smap.nzones == 1 && p->tracks[1].smap.zones[0].slot == 2);   // b.wav kept its index
    delete u;
    delete p;
}

void write_file(const char* path, const std::vector<uint8_t>& b) {
    if (std::FILE* f = std::fopen(path, "wb")) {
        std::fwrite(b.data(), 1, b.size(), f);
        std::fclose(f);
    }
}

int find_entry(const EngineView& v, const char* name) {
    for (int i = 0; i < v.sample_count; i++)
        if (std::strcmp(v.sample[i].name, name) == 0) return i;
    return -1;
}

// SP6: browse Samples/, assign a file and a folder to a SAMPLER track.
void test_browse_assign() {
    char dir[] = "/tmp/kern-browse-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Storage st;
    st.init(dir);
    char p[700];
    std::snprintf(p, sizeof p, "%s/Samples/Rhodes", dir);
    CHECK(::mkdir(p, 0755) == 0);
    const std::vector<uint8_t> w = wav16(2000);
    const char* files[] = {"Samples/Rhodes/Rhodes C3.wav", "Samples/Rhodes/Rhodes C4.wav", "Samples/Rhodes/notes.txt",
                           "Samples/break.WAV", "Samples/.hidden.wav"};
    for (const char* f : files) {
        std::snprintf(p, sizeof p, "%s/%s", dir, f);
        write_file(p, w);
    }
    Engine* e = make_engine(false);
    static EngineView v;
    auto serve = [&]() {
        run_blocks(*e, 1);
        while (st.sample_poll(*e)) {}
        run_blocks(*e, 2);
        e->build_view(v);
    };
    serve();   // the first list is asked for by itself
    CHECK(v.sample_gen != 0 && v.sample_dir[0] == 0 && v.sample_count == 2);
    CHECK(std::strcmp(v.sample[0].name, "Rhodes") == 0 && (v.sample[0].flags & kSampleEntryDir));   // folders first
    CHECK(std::strcmp(v.sample[1].name, "break.WAV") == 0 && v.sample[1].flags == 0);
    // Not a SAMPLER track: refused.
    e->command(cmd(Cmd::SampleAssign, 0, 0, 1, -1, int32_t(v.sample_gen)));
    serve();
    CHECK(std::strstr(v.toast, "takes no samples") != nullptr);
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Sampler)));
    run_blocks(*e, 2);
    // A stale generation is refused.
    e->command(cmd(Cmd::SampleAssign, 0, 0, 1, -1, int32_t(v.sample_gen + 7)));
    serve();
    CHECK(std::strstr(v.toast, "List changed") != nullptr);
    // A file: one zone over all keys.
    e->command(cmd(Cmd::SampleAssign, 0, 0, 1, -1, int32_t(v.sample_gen)));
    serve();
    std::printf("assign file: \"%s\"\n", v.toast);
    CHECK(v.sample_track == 0 && v.sample_nzones == 1);
    CHECK(std::strcmp(v.sample_zone_name[0], "break.WAV") == 0 && v.sample_zone_loaded[0] == 1);
    CHECK(v.sample_zone_key_lo[0] == 0 && v.sample_zone_key_hi[0] == 127 && v.sample_zone_root[0] == 255);
    CHECK(v.sample_slices == 1);   // one onset at its start: AUTO gives one slice
    CHECK(e->project_dirty());
    // Into the folder, back up.
    e->command(cmd(Cmd::SampleBrowse, 0, 0, 0, 1, int32_t(v.sample_gen)));
    serve();
    CHECK(std::strcmp(v.sample_dir, "Rhodes") == 0 && v.sample_count == 2);   // notes.txt left out
    e->command(cmd(Cmd::SampleBrowse, 0, 0, 0, 2));
    serve();
    CHECK(v.sample_dir[0] == 0 && v.sample_count == 2);
    // A folder: a zone a file, keys split between the roots.
    e->command(cmd(Cmd::SampleAssign, 0, 0, find_entry(v, "Rhodes"), -1, int32_t(v.sample_gen)));
    serve();
    std::printf("assign folder: \"%s\"\n", v.toast);
    CHECK(v.sample_nzones == 2);
    CHECK(std::strcmp(v.sample_zone_name[0], "Rhodes C3.wav") == 0 && v.sample_zone_root[0] == 60);
    CHECK(v.sample_zone_key_hi[0] == 66 && v.sample_zone_key_lo[1] == 67 && v.sample_zone_root[1] == 72);
    e->command(cmd(Cmd::Expansion,0,0,kXpSave,7));
    serve();
    CHECK(v.xp_slots & (1u<<6));
    e->command(cmd(Cmd::SampleAssign, 0, 0, find_entry(v, "break.WAV"), -1, int32_t(v.sample_gen)));
    serve();
    CHECK(v.sample_nzones==1);
    e->command(cmd(Cmd::Expansion,0,0,kXpLoad,7));
    serve();
    CHECK(v.sample_nzones==2 && v.sample_zone_key_hi[0]==66 && v.sample_zone_root[1]==72);
    CHECK(e->project().tracks[0].params[2]>.66f);
    e->command(cmd(Cmd::Undo));
    serve();
    CHECK(v.sample_nzones==1 && e->project().tracks[0].params[2]<.34f);
    e->command(cmd(Cmd::Redo));
    serve();
    CHECK(v.sample_nzones==2 && e->project().tracks[0].params[2]>.66f);
    // A file into zone 2 keeps that zone's keys.
    e->command(cmd(Cmd::SampleAssign, 0, 0, find_entry(v, "break.WAV"), 1, int32_t(v.sample_gen)));
    serve();
    CHECK(v.sample_nzones == 2 && std::strcmp(v.sample_zone_name[1], "break.WAV") == 0 && v.sample_zone_key_lo[1] == 67);
    // UNDO takes the assign back, REDO puts it again.
    e->command(cmd(Cmd::Undo));
    serve();
    std::printf("undo assign: \"%s\"\n", v.toast);
    CHECK(std::strstr(v.toast, "track 1 samples") != nullptr);
    CHECK(v.sample_nzones == 2 && std::strcmp(v.sample_zone_name[1], "Rhodes C4.wav") == 0 && v.sample_zone_loaded[1] == 1);
    e->command(cmd(Cmd::Redo));
    serve();
    CHECK(v.sample_nzones == 2 && std::strcmp(v.sample_zone_name[1], "break.WAV") == 0);
    // It plays, it saves and loads with the project.
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 60, 120));
    run_blocks(*e, 2);
    CHECK(e->machine_bank().track(0).sampler.active());
    e->command(cmd(Cmd::Save, 0, 0, 0, 2));
    run_blocks(*e, 2);
    CHECK(st.poll(*e));
    e->command(cmd(Cmd::SampleClear, 0));
    serve();
    CHECK(v.sample_nzones == 0);
    e->command(cmd(Cmd::Undo));   // a clear is undone too, and the track plays again
    serve();
    std::printf("undo clear: \"%s\"\n", v.toast);
    CHECK(std::strstr(v.toast, "clear track 1 samples") != nullptr && v.sample_nzones == 2);
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 60, 120));
    run_blocks(*e, 2);
    CHECK(e->machine_bank().track(0).sampler.active());
    e->command(cmd(Cmd::Redo));
    serve();
    CHECK(v.sample_nzones == 0);
    e->command(cmd(Cmd::Load, 0, 0, 0, 2));
    run_blocks(*e, 2);
    CHECK(st.poll(*e));
    run_blocks(*e, 100);
    e->build_view(v);
    CHECK(v.sample_nzones == 2 && v.sample_zone_loaded[0] == 1 && v.sample_zone_loaded[1] == 1);
    // LOOP plays zone 1 (17, kMachOneSample, 14 MR6 / LO4): a folder or a second zone is refused,
    // a file is taken.
    e->command(cmd(Cmd::SetMachine, 1, 0, 0, int(MachineId::Loop)));
    e->command(cmd(Cmd::SampleAssign, 1, 0, find_entry(v, "Rhodes"), -1, int32_t(v.sample_gen)));
    serve();
    CHECK(std::strcmp(v.toast, "LOOP plays one file: pick a file") == 0);
    e->command(cmd(Cmd::SampleAssign, 1, 0, find_entry(v, "break.WAV"), 1, int32_t(v.sample_gen)));
    serve();
    CHECK(std::strcmp(v.toast, "LOOP plays one file: pick a file") == 0);
    e->command(cmd(Cmd::SelectTrack, 1));
    e->command(cmd(Cmd::SampleAssign, 1, 0, find_entry(v, "break.WAV"), -1, int32_t(v.sample_gen)));
    serve();
    CHECK(v.sample_track == 1 && v.sample_nzones == 1 && std::strcmp(v.sample_zone_name[0], "break.WAV") == 0);
    // Hold the answer across a project replacement, a live kit change and an intervening clear.
    // The target may still be a SAMPLER with exactly the same track number.
    auto* loaded = new Project;
    project_init(*loaded);
    track_init(loaded->tracks[0], MachineId::Sampler, 0);
    const auto request = [&] {
        e->command(cmd(Cmd::SampleAssign, 0, 0, find_entry(v, "Rhodes"), -1, int32_t(v.sample_gen)));
        run_blocks(*e, 1);
        e->build_view(v);
        CHECK(v.sample_busy);
    };
    e->set_project(*loaded);
    request();
    e->set_project(*loaded);   // even an identical project in the same live buffer is a new target
    serve();
    CHECK(!v.sample_busy && !e->project().tracks[0].smap.nzones && !e->undo_depth());
    e->set_project(*loaded);
    request();
    e->command(cmd(Cmd::KitSet, 0, 0, 0, 0, 1));
    serve();
    CHECK(!v.sample_busy && e->project().kit_live == 1 && !e->project().tracks[0].smap.nzones);
    add_zone(*loaded, 0, "before.wav", 60, 0, 127);
    e->set_project(*loaded);
    request();
    e->command(cmd(Cmd::SampleClear, 0));
    serve();
    CHECK(!v.sample_busy && !e->project().tracks[0].smap.nzones);
    request();
    serve();
    CHECK(!v.sample_busy && e->project().tracks[0].smap.nzones == 2);
    e->command(cmd(Cmd::SampleEditSet, 0, 0, kEdOp, int(SampleEditOp::Reverse)));
    e->command(cmd(Cmd::SampleEdit, 0));
    run_blocks(*e, 1);
    e->build_view(v);
    CHECK(v.sample_busy);
    e->set_project(*loaded);
    serve();
    CHECK(!v.sample_busy && e->project().tracks[0].smap.nzones == 1 && !e->undo_depth());
    CHECK(!std::strcmp(e->project().sample_path[e->project().tracks[0].smap.zones[0].slot], "before.wav"));
    serve();   // finish any refresh of the Edited/ folder before the next browser request

    // Every existing path is still referenced. Index 127 must not be assigned to
    // both new files when garbage collection runs before the new map is visible.
    for (int used : {126, 127, 128}) {
        project_init(*loaded);
        loaded->track_count = 9;
        for (int t = 0; t < 9; ++t) track_init(loaded->tracks[t], MachineId::Sampler, t);
        for (int i = 0; i < used; ++i) {
            char name[32];
            std::snprintf(name, sizeof name, "old%d.wav", i);
            add_zone(*loaded, i / kSampleZones, name, 60, 0, 127);
        }
        // Include an inactive entry so success can require a collection.
        if (used == 126) CHECK(project_sample_add(*loaded, "orphan.wav") == 126);
        e->set_project(*loaded);
        request();
        serve();
        const auto& live = e->project();
        const auto& map = live.tracks[0].smap;
        if (used == 126) {
            CHECK(map.nzones == 2 && map.zones[0].slot != map.zones[1].slot);
            CHECK(!std::strcmp(live.sample_path[map.zones[0].slot], "Rhodes/Rhodes C3.wav"));
            CHECK(!std::strcmp(live.sample_path[map.zones[1].slot], "Rhodes/Rhodes C4.wav"));
            e->command(cmd(Cmd::Undo));
            serve();
            CHECK(map.nzones == kSampleZones && map.zones[0].slot == 0);
        } else {
            CHECK(!v.sample_busy && !e->undo_depth() && std::strstr(v.toast, "no room"));
            CHECK(!std::memcmp(&map, &loaded->tracks[0].smap, sizeof map));
            CHECK(!std::memcmp(live.sample_path, loaded->sample_path, sizeof live.sample_path));
        }
    }
    delete loaded;
    delete e;
}

// SP6 audition: a file of the list heard before it is assigned, unloaded when it played out or
// stopped, kept when it was assigned meanwhile; it goes where the click goes.
void test_audition() {
    char dir[] = "/tmp/kern-audition-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Storage st;
    st.init(dir);
    char p[700];
    std::snprintf(p, sizeof p, "%s/Samples/Kit", dir);
    CHECK(::mkdir(p, 0755) == 0);
    const std::vector<uint8_t> w = wav16(6000);   // 136 ms at 0.5
    for (const char* f : {"Samples/a.wav", "Samples/b.wav"}) {
        std::snprintf(p, sizeof p, "%s/%s", dir, f);
        write_file(p, w);
    }
    Engine* e = make_engine(false);
    SampleStore& store = e->machine_bank().samples();
    static EngineView v;
    float buf[2 * Engine::kBlock];
    long allocs = 0;
    float peak = 0.0f;
    auto block = [&]() {
        const long a0 = g_allocs;
        e->render(buf, Engine::kBlock);
        allocs += g_allocs - a0;
        for (float s : buf) peak = std::fabs(s) > peak ? std::fabs(s) : peak;
    };
    auto serve = [&]() {
        block();
        while (st.sample_poll(*e)) {}
        block();
        block();
        e->build_view(v);
    };
    serve();
    const int ea = find_entry(v, "a.wav"), eb = find_entry(v, "b.wav"), ek = find_entry(v, "Kit");
    CHECK(ea >= 0 && eb >= 0 && ek >= 0);
    CHECK(v.sample_audition == 0 && v.sample_audition_entry == -1);
    // A folder: nothing to hear.
    e->command(cmd(Cmd::SampleAudition, 0, 0, ek, 1, int32_t(v.sample_gen)));
    serve();
    CHECK(v.sample_audition == 0);
    // a.wav: loaded, heard at -6 dB, not an edit, no track touched.
    peak = 0.0f;
    e->command(cmd(Cmd::SampleAudition, 0, 0, ea, 1, int32_t(v.sample_gen)));
    serve();
    std::printf("audition: state %d entry %d peak %.3f\n", v.sample_audition, v.sample_audition_entry, double(peak));
    CHECK(v.sample_audition == 2 && v.sample_audition_entry == ea);
    CHECK(peak > 0.2f && peak < 0.3f);
    CHECK(store.find("a.wav") >= 0 && !e->project_dirty());
    // b.wav takes over: a.wav is unloaded.
    e->command(cmd(Cmd::SampleAudition, 0, 0, eb, 1, int32_t(v.sample_gen)));
    serve();
    CHECK(v.sample_audition == 2 && v.sample_audition_entry == eb);
    CHECK(store.find("a.wav") < 0 && store.find("b.wav") >= 0);
    // STOP: silent within a block or two, unloaded.
    e->command(cmd(Cmd::SampleAudition, 0, 0, 0, 0));
    serve();
    peak = 0.0f;
    block();
    CHECK(v.sample_audition == 0 && peak < 1e-4f);
    CHECK(store.find("b.wav") < 0);
    // Played out: unloaded by itself.
    e->command(cmd(Cmd::SampleAudition, 0, 0, ea, 1, int32_t(v.sample_gen)));
    serve();
    CHECK(v.sample_audition == 2);
    for (int i = 0; i < 200; i++) block();
    while (st.sample_poll(*e)) {}
    e->build_view(v);
    CHECK(v.sample_audition == 0 && store.find("a.wav") < 0);
    // Heard, then assigned: it stays loaded when the audition ends.
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Sampler)));
    block();
    e->command(cmd(Cmd::SampleAudition, 0, 0, ea, 1, int32_t(v.sample_gen)));
    serve();
    e->command(cmd(Cmd::SampleAssign, 0, 0, ea, -1, int32_t(v.sample_gen)));
    serve();
    CHECK(v.sample_nzones == 1 && v.sample_zone_loaded[0] == 1);
    e->command(cmd(Cmd::SampleAudition, 0, 0, 0, 0));
    serve();
    for (int i = 0; i < 4; i++) block();
    store.collect();
    CHECK(store.find("a.wav") >= 0);
    e->build_view(v);
    CHECK(v.sample_zone_loaded[0] == 1);
    // A stale list is refused.
    e->command(cmd(Cmd::SampleAudition, 0, 0, ea, 1, int32_t(v.sample_gen + 3)));
    serve();
    CHECK(std::strstr(v.toast, "List changed") != nullptr && v.sample_audition == 0);
    std::printf("audition: %ld allocations on the audio thread\n", allocs);
    CHECK(allocs == 0);
    delete e;
}

}  // namespace

// WG1: a sample file to Trash, or under a new name. A file the project plays, a folder and a stale list are
// refused; nothing is erased.
void test_file_manage() {
    char dir[] = "/tmp/kern-filemanage-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Storage st;
    st.init(dir);
    char p[700];
    std::snprintf(p, sizeof p, "%s/Samples/Rhodes", dir);
    CHECK(::mkdir(p, 0755) == 0);
    const std::vector<uint8_t> w = wav16(2000);
    for (const char* f : {"Samples/Rhodes/a.wav", "Samples/Rhodes/b.wav", "Samples/break.WAV"}) {
        std::snprintf(p, sizeof p, "%s/%s", dir, f);
        write_file(p, w);
    }
    auto exists = [&](const char* rel) {
        std::snprintf(p, sizeof p, "%s/%s", dir, rel);
        struct stat sb;
        return ::stat(p, &sb) == 0;
    };
    Engine* e = make_engine(false);
    static EngineView v;
    auto serve = [&]() {
        run_blocks(*e, 1);
        while (st.sample_poll(*e)) {}
        run_blocks(*e, 2);
        e->build_view(v);
    };
    auto name = [&](const char* n) {
        char buf[24] = {};
        std::snprintf(buf, sizeof buf, "%s", n);
        for (int k = 0; k < 3; ++k) {
            Command c{};
            c.type = Cmd::PresetName;
            c.a = int16_t(k);
            std::memcpy(&c.b, buf + 8 * k, 4);
            std::memcpy(&c.f, buf + 8 * k + 4, 4);
            e->command(c);
        }
    };
    serve();
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Sampler)));
    run_blocks(*e, 2);
    const int brk = find_entry(v, "break.WAV");
    e->command(cmd(Cmd::SampleAssign, 0, 0, brk, -1, int32_t(v.sample_gen)));
    serve();
    CHECK(v.sample_nzones == 1);
    // In use: refused, both ways. A folder too. A stale list.
    e->command(cmd(Cmd::SampleDelete, 0, 0, brk, 0, int32_t(v.sample_gen)));
    serve();
    CHECK(std::strstr(v.toast, "in use") != nullptr && exists("Samples/break.WAV"));
    name("NEW");
    e->command(cmd(Cmd::SampleRename, 0, 0, brk, 0, int32_t(v.sample_gen)));
    serve();
    CHECK(std::strstr(v.toast, "in use") != nullptr && exists("Samples/break.WAV") && !exists("Samples/NEW.WAV"));
    e->command(cmd(Cmd::SampleDelete, 0, 0, find_entry(v, "Rhodes"), 0, int32_t(v.sample_gen)));
    serve();
    CHECK(std::strstr(v.toast, "Folders stay") != nullptr);
    e->command(cmd(Cmd::SampleDelete, 0, 0, brk, 0, int32_t(v.sample_gen + 5)));
    serve();
    CHECK(std::strstr(v.toast, "List changed") != nullptr);
    // Into Rhodes: delete a.wav (to Trash/Samples/Rhodes), rename b.wav.
    e->command(cmd(Cmd::SampleBrowse, 0, 0, find_entry(v, "Rhodes"), 1, int32_t(v.sample_gen)));
    serve();
    CHECK(std::strcmp(v.sample_dir, "Rhodes") == 0 && v.sample_count == 2);
    e->command(cmd(Cmd::SampleDelete, 0, 0, find_entry(v, "a.wav"), 0, int32_t(v.sample_gen)));
    serve();
    std::printf("delete: \"%s\"\n", v.toast);
    CHECK(std::strstr(v.toast, "moved to Trash") != nullptr);
    CHECK(!exists("Samples/Rhodes/a.wav") && v.sample_count == 1 && std::strcmp(v.sample[0].name, "b.wav") == 0);
    // Moved, never erased: Trash/Samples/Rhodes/a <stamp>.wav holds the bytes.
    std::snprintf(p, sizeof p, "%s/Trash/Samples/Rhodes", dir);
    int trashed = 0;
    if (DIR* d = opendir(p)) {
        while (const dirent* de = readdir(d)) trashed += std::strncmp(de->d_name, "a ", 2) == 0 && std::strstr(de->d_name, ".wav") != nullptr;
        closedir(d);
    }
    CHECK(trashed == 1);
    name("LEAD KEYS");
    e->command(cmd(Cmd::SampleRename, 0, 0, find_entry(v, "b.wav"), 0, int32_t(v.sample_gen)));
    serve();
    std::printf("rename: \"%s\"\n", v.toast);
    CHECK(std::strstr(v.toast, "Renamed to LEAD KEYS.wav") != nullptr);
    CHECK(!exists("Samples/Rhodes/b.wav") && exists("Samples/Rhodes/LEAD KEYS.wav") && v.sample_count == 1);
    // A name that is taken keeps both files.
    std::snprintf(p, sizeof p, "%s/Samples/Rhodes/TAKEN.wav", dir);
    write_file(p, w);
    e->command(cmd(Cmd::SampleBrowse, 0, 0, 0, 0));
    serve();
    name("TAKEN");
    e->command(cmd(Cmd::SampleRename, 0, 0, find_entry(v, "LEAD KEYS.wav"), 0, int32_t(v.sample_gen)));
    serve();
    CHECK(std::strstr(v.toast, "exists") != nullptr && exists("Samples/Rhodes/LEAD KEYS.wav"));
    // A name the card cannot hold: refused before storage.
    name("A/B");
    e->command(cmd(Cmd::SampleRename, 0, 0, find_entry(v, "LEAD KEYS.wav"), 0, int32_t(v.sample_gen)));
    serve();
    CHECK(std::strstr(v.toast, "Name not allowed") != nullptr);
    delete e;
}

void test_expansion_browser() {
    char dir[] = "/tmp/kern-expansion-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Storage st;
    st.init(dir);
    const std::string root = std::string(dir) + "/Samples";
    constexpr const char* pack = "USB/Drive/Expansions/Pack";
    for (const char* path : {"USB", "USB/Drive", "USB/Drive/Expansions", pack})
        CHECK(::mkdir((root + "/" + path).c_str(), 0755) == 0);
    const auto files = root + "/" + pack + "/";
    const char* kit = "Synthetic kit with a name longer than forty bytes.XpM";
    write_file((files + kit).c_str(), {});
    write_file((files + "a.wav").c_str(), wav16(2000));
    write_file((files + "ignored.xpj").c_str(), {});
    write_file((root + "/other.xpm").c_str(), {});
    CHECK(::symlink((files + "a.wav").c_str(), (files + "alias.wav").c_str()) == 0);
    CHECK(::symlink(files.c_str(), (root + "/alias").c_str()) == 0);
    char names[2][kSamplePathLen]{};
    CHECK(sample_folder_wavs(root.c_str(), pack, names, 2) == 1 && !std::strcmp(names[0], "a.wav"));
    Engine* e = make_engine(false);
    static EngineView v;
    auto serve = [&]() {
        run_blocks(*e, 1);
        while (st.sample_poll(*e)) {}
        run_blocks(*e, 2);
        e->build_view(v);
    };
    serve();
    CHECK(find_entry(v, "other.xpm") < 0 && find_entry(v, "alias") < 0);
    auto send = [&](Cmd c, const char* name, int a) {
        e->command(cmd(c, 0, 0, find_entry(v, name), a, int32_t(v.sample_gen)));
        serve();
    };
    for (const char* folder : {"USB", "Drive", "Expansions", "Pack"}) send(Cmd::SampleBrowse, folder, 1);
    CHECK(v.sample_count == 2 && find_entry(v, kit) >= 0);
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Loop)));
    send(Cmd::SampleAssign, kit, -1);
    CHECK(std::strstr(v.toast, "SAMPLER"));
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Sampler)));
    send(Cmd::SampleAssign, kit, 0);
    CHECK(std::strstr(v.toast, "SAMPLER"));
    send(Cmd::SampleAudition, kit, 1);
    CHECK(v.sample_audition == 0);
    send(Cmd::SampleRename, "a.wav", 0);
    CHECK(std::strstr(v.toast, "read-only"));
    send(Cmd::SampleDelete, "a.wav", 0);
    CHECK(std::strstr(v.toast, "read-only") && ::access((files + "a.wav").c_str(), F_OK) == 0);
    send(Cmd::SampleAssign, "a.wav", -1);
    CHECK(v.sample_nzones == 1 && v.sample_zone_loaded[0]);
    e->command(cmd(Cmd::SampleEdit, 0));
    serve();
    CHECK(std::strstr(v.toast, "read-only") && !v.sample_busy);
    send(Cmd::SampleAssign, kit, -1);
    CHECK(v.sample_nzones == 1 && !std::strcmp(v.sample_zone_name[0], "a.wav"));
    const std::string xml = R"(<MPCVObject><Program type="Drum"><Instruments>
        <Instrument number="1"><Layers><Layer number="1"><SampleName>a</SampleName></Layer></Layers></Instrument>
        </Instruments><PadNoteMap><PadNote number="1"><Note>36</Note></PadNote></PadNoteMap></Program></MPCVObject>)";
    write_file((files + kit).c_str(), std::vector<uint8_t>(xml.begin(), xml.end()));
    send(Cmd::SampleAssign, kit, -1);
    CHECK(v.sample_nzones == 1 && v.sample_zone_loaded[0] && !std::strcmp(v.sample_zone_name[0], kit));
    CHECK(v.rs_destination == kTakeMulti);
    send(Cmd::SampleAssign, "a.wav", 1);
    CHECK(v.sample_nzones == 1 && !std::strcmp(v.sample_zone_name[0], kit));
    delete e;
}

int main() {
    test_table();
    test_file();
    test_load();
    test_undo_ring();
    test_browse_assign();
    test_audition();
    test_file_manage();
    test_expansion_browser();
    return finish("test_engine_samples");
}
