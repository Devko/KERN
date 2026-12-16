// Named projects (02 §8): the atomic save leaves the old or the new file after a cut at any step
// (fault injection), names are exFAT-safe, save / save as / duplicate / delete to Trash / stale
// list refusals, autosave rotation over three files, recovery after an unclean end (and none after
// a clean one), and a load that switches at a fade on the audio thread with no allocation there.
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <fcntl.h>
#include <string>
#include <dirent.h>
#include <new>
#include <sys/stat.h>
#include <unistd.h>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif

#include "core/settings.hpp"
#include "engine/storage.hpp"
#include "engine_check.hpp"

namespace {
bool g_forbid = false;
int g_allocs = 0;
}  // namespace

void* operator new(std::size_t n) {
    if (g_forbid) g_allocs++;
    void* p = std::malloc(n ? n : 1);
    if (p == nullptr) std::abort();
    return p;
}
void* operator new[](std::size_t n) { return operator new(n); }
// The nothrow forms too (PerfMix::init uses them): else libstdc++'s allocates and ours frees.
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
    if (g_forbid) g_allocs++;
    return std::malloc(n ? n : 1);
}
void* operator new[](std::size_t n, const std::nothrow_t& t) noexcept { return operator new(n, t); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

using namespace kern;
using namespace kern::test;

namespace {

uint8_t* g_buf = new uint8_t[kProjectFileMax];

void make_dir(char* tmpl) { CHECK(mkdtemp(tmpl) != nullptr); }

bool exists(const char* path) {
    struct stat st;
    return ::stat(path, &st) == 0;
}

int count_entries(const char* dir) {
    int n = 0;
    if (DIR* d = opendir(dir)) {
        while (dirent* de = readdir(d))
            if (de->d_name[0] != '.') n++;
        closedir(d);
    }
    return n;
}

// The engine's side of a storage round trip: the command at block start, the storage thread's
// turn, the answer read at the next block, then enough blocks for a switch fade to finish.
void round_trip(Engine& e, Storage& st, const Command& c, EngineView& v) {
    e.command(c);
    run_blocks(e, 1);
    CHECK(st.poll(e));
    run_blocks(e, 40);   // > 2 x 20 ms
    e.build_view(v);
}

void send_name(Engine& e, const char* name) {
    char buf[kProjectNameLen] = {};
    std::strncpy(buf, name, kProjectNameLen - 1);
    for (int k = 0; k < 3; k++) {
        Command c = cmd(Cmd::ProjectName, 0, 0, 0, k);
        std::memcpy(&c.b, buf + 8 * k, 4);
        std::memcpy(&c.f, buf + 8 * k + 4, 4);
        e.command(c);
    }
}

int find(const EngineView& v, const char* name) {
    for (int i = 0; i < v.proj_count; i++)
        if (std::strcmp(v.proj[i].name, name) == 0) return i;
    return -1;
}

void test_names() {
    for (const char* ok : {"LIVE SET", "a", "Set-2 (final)", "B&B #3 + more!", "x.y", "CONSOLE", "COM0", "LPT10"})
        CHECK(project_name_valid(ok));
    for (const char* bad : {"", " lead", "trail ", ".hidden", "dot.", "a/b", "a\\b", "a:b", "a*b", "a?b", "a\"b",
                            "a<b", "a>b", "a|b", "tab\tx", "\xC3\xA9t\xC3\xA9", "CON", "con", "nul.kern", "COM1",
                            "lpt9", "AUX", "123456789012345678901234"})
        CHECK(!project_name_valid(bad));
    CHECK(project_name_valid("12345678901234567890123"));   // 23 = the limit
}

// A cut before each step of the atomic save: the file that opens is the old or the new one, never
// a mixture; a cut after the first rename leaves only the .bak, which the loader takes.
void test_atomic_save_faults() {
    Project* p = new Project;
    Project* q = new Project;
    for (int step = 1; step <= 6; step++) {
        char dir[] = "/tmp/kern-atomic-XXXXXX";
        make_dir(dir);
        char path[256];
        std::snprintf(path, sizeof path, "%s/project.kern", dir);
        factory_project(*p);
        p->bpm = 120.0f;
        CHECK(project_save_file(*p, path, g_buf, kProjectFileMax));
        p->bpm = 99.0f;
        p->tracks[1].mute = 1;
        file_fault_inject(step);
        CHECK(!project_save_file(*p, path, g_buf, kProjectFileMax) || step == 7);
        bool from_bak = false;
        CHECK(project_load_file(*q, path, g_buf, kProjectFileMax, &from_bak));
        const bool old_file = q->bpm == 120.0f && q->tracks[1].mute == 0;
        const bool new_file = q->bpm == 99.0f && q->tracks[1].mute == 1;
        CHECK(old_file || new_file);
        if (step <= 5) CHECK(old_file);   // the new file never became `path`
        if (step == 6) CHECK(new_file);   // renamed, only the directory fsync was cut
        CHECK(from_bak == (step == 5));
        // The next save after the cut succeeds and opens as the new file.
        CHECK(project_save_file(*p, path, g_buf, kProjectFileMax));
        CHECK(project_load_file(*q, path, g_buf, kProjectFileMax, &from_bak));
        CHECK(q->bpm == 99.0f && !from_bak);
        char bak[300], tmp[300];
        std::snprintf(bak, sizeof bak, "%s.bak", path);
        std::snprintf(tmp, sizeof tmp, "%s.tmp", path);
        CHECK(exists(bak));
        CHECK(!exists(tmp));
        unlink(bak);
        unlink(path);
        rmdir(dir);
    }
    delete p;
    delete q;
}

void test_project_ops() {
    char dir[] = "/tmp/kern-projects-XXXXXX";
    make_dir(dir);
    Engine* e = new Engine;
    e->init(44100.0f);
    Storage* st = new Storage;
    st->init(dir);
    st->startup(*e, false);
    EngineView* v = new EngineView;
    e->build_view(*v);
    CHECK(v->project_name[0] == 0);   // a fresh card: the factory set, untitled
    CHECK(v->proj_count == 0 && v->recovery == 0);
    CHECK(e->project().track_count > 0);

    // Save as with a typed name.
    send_name(*e, "LIVE SET");
    round_trip(*e, *st, cmd(Cmd::ProjectSaveAs, 0, 0, 0, 0), *v);
    CHECK(std::strcmp(v->project_name, "LIVE SET") == 0);
    CHECK(std::strcmp(v->toast, "Saved LIVE SET") == 0);
    CHECK(v->proj_count == 1 && v->proj_current == 0 && v->project_dirty == 0);
    CHECK(v->proj[0].bpm == e->project().bpm && v->proj[0].used_mask != 0);
    CHECK(v->proj[0].colour[0] == e->project().pattern_colour[0]);
    char path[512];
    st->project_path("LIVE SET", path, sizeof path);
    CHECK(exists(path));

    // An edit makes it dirty; SAVE clears that.
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 133.0f));
    run_blocks(*e, 1);
    e->build_view(*v);
    CHECK(v->project_dirty == 1);
    round_trip(*e, *st, cmd(Cmd::ProjectSave), *v);
    CHECK(v->project_dirty == 0);
    CHECK(v->proj[0].bpm == 133.0f);

    // A name not allowed is refused on the audio thread, before the card.
    send_name(*e, "a/b");
    e->command(cmd(Cmd::ProjectSaveAs, 0, 0, 0, 0));
    run_blocks(*e, 1);
    e->build_view(*v);
    CHECK(std::strcmp(v->toast, "Name not allowed") == 0);
    CHECK(!st->poll(*e));

    // Save as onto an existing name (case-insensitive, exFAT) is refused.
    send_name(*e, "OTHER");
    round_trip(*e, *st, cmd(Cmd::ProjectSaveAs, 0, 0, 0, 0), *v);
    send_name(*e, "live set");
    round_trip(*e, *st, cmd(Cmd::ProjectSaveAs, 0, 0, 0, 0), *v);
    CHECK(std::strcmp(v->toast, "live set exists already") == 0);
    CHECK(std::strcmp(v->project_name, "OTHER") == 0);

    // The hardware's save as: the next free default name.
    round_trip(*e, *st, cmd(Cmd::ProjectSaveAs, 0, 0, 0, 1), *v);
    CHECK(std::strcmp(v->project_name, "PROJECT 01") == 0);
    CHECK(v->proj_count == 3 && v->proj_total == 3);

    // Duplicate, then delete the copy: it lands in Trash/, nothing is erased.
    int live = find(*v, "LIVE SET");
    CHECK(live >= 0);
    round_trip(*e, *st, cmd(Cmd::ProjectDuplicate, 0, 0, 0, live, int32_t(v->proj_gen)), *v);
    CHECK(std::strcmp(v->toast, "Duplicated as LIVE SET 2") == 0);
    CHECK(find(*v, "LIVE SET 2") >= 0 && v->proj_count == 4);
    const uint32_t stale = v->proj_gen - 1;
    round_trip(*e, *st, cmd(Cmd::ProjectDelete, 0, 0, 0, find(*v, "LIVE SET 2"), int32_t(stale)), *v);
    CHECK(std::strcmp(v->toast, "List changed, try again") == 0);
    CHECK(v->proj_count == 4);
    round_trip(*e, *st, cmd(Cmd::ProjectDelete, 0, 0, 0, find(*v, "LIVE SET 2"), int32_t(v->proj_gen)), *v);
    CHECK(std::strcmp(v->toast, "LIVE SET 2 moved to Trash") == 0);
    CHECK(find(*v, "LIVE SET 2") < 0 && v->proj_count == 3);
    char trash[512];
    std::snprintf(trash, sizeof trash, "%s/Trash", dir);
    CHECK(count_entries(trash) == 1);
    // The open project is never deleted.
    round_trip(*e, *st, cmd(Cmd::ProjectDelete, 0, 0, 0, v->proj_current, int32_t(v->proj_gen)), *v);
    CHECK(std::strcmp(v->toast, "The open project stays") == 0);
    CHECK(v->proj_count == 3);

    // WG2: rename. A name that exists, an invalid one and a stale list change nothing; a free name moves the
    // folder, the open project (PROJECT 01) keeps being open under it, and a set list entry follows.
    round_trip(*e, *st, cmd(Cmd::SetListAppend, 0, 0, 0, find(*v, "OTHER"), int32_t(v->proj_gen)), *v);
    while (st->poll(*e)) {}   // the set list's read-ahead of the entry
    run_blocks(*e, 40);
    e->build_view(*v);
    const int other = find(*v, "OTHER");
    send_name(*e, "live set");
    round_trip(*e, *st, cmd(Cmd::ProjectRename, 0, 0, 0, other, int32_t(v->proj_gen)), *v);
    CHECK(std::strcmp(v->toast, "live set exists already") == 0 && find(*v, "OTHER") >= 0);
    send_name(*e, "a/b");
    e->command(cmd(Cmd::ProjectRename, 0, 0, 0, other, int32_t(v->proj_gen)));
    run_blocks(*e, 1);
    e->build_view(*v);
    CHECK(std::strcmp(v->toast, "Name not allowed") == 0);
    send_name(*e, "SECOND");
    round_trip(*e, *st, cmd(Cmd::ProjectRename, 0, 0, 0, other, int32_t(stale)), *v);
    CHECK(std::strcmp(v->toast, "List changed, try again") == 0 && find(*v, "OTHER") >= 0);
    round_trip(*e, *st, cmd(Cmd::ProjectRename, 0, 0, 0, other, int32_t(v->proj_gen)), *v);
    CHECK(std::strcmp(v->toast, "Renamed to SECOND") == 0);
    CHECK(find(*v, "OTHER") < 0 && find(*v, "SECOND") >= 0 && v->proj_count == 3);
    CHECK(v->setlist_count == 1 && std::strcmp(v->setlist_name[0], "SECOND") == 0);
    CHECK(std::strcmp(v->project_name, "PROJECT 01") == 0);
    while (st->poll(*e)) {}   // the read-ahead of the renamed set list entry
    run_blocks(*e, 40);
    send_name(*e, "TODAY");
    round_trip(*e, *st, cmd(Cmd::ProjectRename, 0, 0, 0, v->proj_current, int32_t(v->proj_gen)), *v);
    CHECK(std::strcmp(v->project_name, "TODAY") == 0 && v->proj_current >= 0 && std::strcmp(v->proj[v->proj_current].name, "TODAY") == 0);
    CHECK(find(*v, "PROJECT 01") < 0 && v->project_dirty == 0);
    round_trip(*e, *st, cmd(Cmd::ProjectSave), *v);   // saves into the renamed folder, not a new one
    CHECK(v->proj_count == 3 && std::strcmp(v->project_name, "TODAY") == 0);
    round_trip(*e, *st, cmd(Cmd::SetListRemove, 0, 0, 0, 0), *v);   // the set list is not under test below
    while (st->poll(*e)) {}
    run_blocks(*e, 40);
    e->build_view(*v);

    // Load LIVE SET back (133 BPM), then a new empty project, then the demo as a new project.
    live = find(*v, "LIVE SET");
    round_trip(*e, *st, cmd(Cmd::ProjectLoad, 0, 0, 0, live, int32_t(v->proj_gen)), *v);
    CHECK(std::strcmp(v->project_name, "LIVE SET") == 0 && e->project().bpm == 133.0f);
    CHECK(std::strcmp(v->toast, "Loaded LIVE SET") == 0 && v->project_dirty == 0);
    auto trigs = [](const Project& p) {
        int n = 0;
        for (int t = 0; t < kMaxTracks; ++t)
            for (int s = 0; s < kMaxSteps; ++s) n += step_at(p, p.pattern, t, s).trig();
        return n;
    };
    round_trip(*e, *st, cmd(Cmd::ProjectNew), *v);
    CHECK(std::strcmp(v->project_name, "PROJECT 01") == 0);
    CHECK(e->project().bpm != 133.0f && v->proj_count == 4);
    CHECK(trigs(e->project()) == 0);   // NEW is empty
    CHECK(std::strcmp(v->toast, "New empty project PROJECT 01") == 0);
    round_trip(*e, *st, cmd(Cmd::ProjectNew, 0, 0, 0, 1), *v);
    CHECK(std::strcmp(v->project_name, "PROJECT 02") == 0 && v->proj_count == 5);
    CHECK(trigs(e->project()) > 0);    // the demo has its patterns
    CHECK(std::strcmp(v->toast, "Demo opened as PROJECT 02") == 0);

    delete v;
    delete st;
    delete e;
}

// Three autosaves rotate; the fourth replaces the oldest. Then a cut (no shutdown) with unsaved
// edits: the next start opens the saved file and offers the autosave; ProjectRecover loads it.
void test_autosave_and_recovery() {
    char dir[] = "/tmp/kern-recover-XXXXXX";
    make_dir(dir);
    EngineView* v = new EngineView;
    {
        Engine* e = new Engine;
        e->init(44100.0f);
        Storage* st = new Storage;
        st->init(dir);
        st->startup(*e, false);
        send_name(*e, "GIG");
        round_trip(*e, *st, cmd(Cmd::ProjectSaveAs, 0, 0, 0, 0), *v);
        CHECK(std::strcmp(v->project_name, "GIG") == 0);
        // Four autosaves, each after an edit and the autosave interval.
        for (int k = 0; k < 4; k++) {
            e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 100.0f + float(k)));
            run_blocks(*e, int(Engine::kAutosaveFrames / Engine::kBlock) + 2);
            CHECK(st->poll(*e));
            run_blocks(*e, 1);
        }
        CHECK(st->autosave_count() == 4);
        Project* q = new Project;
        char path[512];
        const float want[3] = {103.0f, 101.0f, 102.0f};   // auto-1 rewritten by the fourth
        for (int k = 0; k < 3; k++) {
            st->autosave_path(k, path, sizeof path);
            CHECK(project_load_file(*q, path, g_buf, kProjectFileMax));
            CHECK(q->bpm == want[k]);
        }
        char autodir[512];
        std::snprintf(autodir, sizeof autodir, "%s/autosave", dir);
        CHECK(count_entries(autodir) == 3);   // no .bak, no .tmp next to the rotation
        delete q;
        e->build_view(*v);
        CHECK(v->project_dirty == 1);
        // Power cut: no shutdown().
        delete st;
        delete e;
    }
    {
        Engine* e = new Engine;
        e->init(44100.0f);
        Storage* st = new Storage;
        st->init(dir);
        st->startup(*e, false);
        CHECK(st->recovery_offered());
        e->build_view(*v);
        CHECK(v->recovery == 1 && v->recovery_time > 0);
        CHECK(std::strcmp(v->project_name, "GIG") == 0);
        CHECK(e->project().bpm != 103.0f);   // the saved file opened
        CHECK(v->project_dirty == 0);
        round_trip(*e, *st, cmd(Cmd::ProjectRecover, 0, 0, 0, 1), *v);
        CHECK(e->project().bpm == 103.0f);
        CHECK(std::strcmp(v->toast, "Recovered GIG") == 0);
        CHECK(v->recovery == 0 && v->project_dirty == 1);
        // A clean exit with those unsaved edits: the next start carries on with them, no offer.
        st->shutdown(*e);
        delete st;
        delete e;
    }
    {
        Engine* e = new Engine;
        e->init(44100.0f);
        Storage* st = new Storage;
        st->init(dir);
        st->startup(*e, false);
        CHECK(!st->recovery_offered());
        e->build_view(*v);
        CHECK(v->recovery == 0 && v->project_dirty == 1 && e->project().bpm == 103.0f);
        CHECK(std::strcmp(v->project_name, "GIG") == 0);
        // Dismissing an offer: a cut, a start with the offer, ProjectRecover a = 0.
        delete st;
        delete e;
    }
    {
        Engine* e = new Engine;
        e->init(44100.0f);
        Storage* st = new Storage;
        st->init(dir);
        st->startup(*e, false);
        CHECK(st->recovery_offered());   // the previous run was cut too
        round_trip(*e, *st, cmd(Cmd::ProjectRecover, 0, 0, 0, 0), *v);
        CHECK(v->recovery == 0);
        delete st;
        delete e;
    }
    delete v;
}

// The load hands over at the fade's silence, on the audio thread, with nothing allocated there:
// the tracks ramp to zero, the project swaps, and they ramp back (LV29: the tracks, not the output,
// so the sends ring through; test_engine_clicks.cpp measures that).
void test_load_safe_point() {
    char dir[] = "/tmp/kern-switch-XXXXXX";
    make_dir(dir);
    Engine* e = new Engine;
    e->init(44100.0f);
    Storage* st = new Storage;
    st->init(dir);
    st->startup(*e, true);
    EngineView* v = new EngineView;
    send_name(*e, "SLOW");
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 90.0f));
    round_trip(*e, *st, cmd(Cmd::ProjectSaveAs, 0, 0, 0, 0), *v);
    send_name(*e, "FAST");
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 140.0f));
    round_trip(*e, *st, cmd(Cmd::ProjectSaveAs, 0, 0, 0, 0), *v);
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 300);   // sound going

    const int slow = find(*v, "SLOW");
    CHECK(slow >= 0);
    g_forbid = true;
    g_allocs = 0;
    e->command(cmd(Cmd::ProjectLoad, 0, 1, 0, slow, int32_t(v->proj_gen)));   // step 1: now (SHIFT + push)
    float buf[2 * Engine::kBlock];
    e->render(buf, Engine::kBlock);
    g_forbid = false;
    CHECK(st->poll(*e));   // the storage thread may allocate; the audio thread may not
    g_forbid = true;
    float before_swap = 1.0f, prev_last = 0.0f, max_jump = 0.0f;
    bool swapped = false, saw_fade = false;
    for (int b = 0; b < 60; b++) {
        e->render(buf, Engine::kBlock);
        if (e->switching()) saw_fade = true;
        for (int i = 0; i < 2 * Engine::kBlock; i += 2) {
            max_jump = std::max(max_jump, std::fabs(buf[i] - prev_last));
            prev_last = buf[i];
        }
        if (!swapped && e->project().bpm == 90.0f) {
            swapped = true;
            before_swap = e->switch_gain();   // the tracks' gain at the end of the block that swapped
        }
    }
    g_forbid = false;
    CHECK(g_allocs == 0);
    CHECK(saw_fade && swapped && !e->switching());
    CHECK(before_swap < 1e-6f);
    CHECK(e->playing());
    e->build_view(*v);
    CHECK(std::strcmp(v->project_name, "SLOW") == 0);
    std::printf("switch: largest sample step %.3f\n", double(max_jump));
    delete v;
    delete st;
    delete e;
}

// D4: SHIFT + touch returns a parameter to the project as last saved or loaded, not the default.
void test_saved_values() {
    char dir[] = "/tmp/kern-saved-XXXXXX";
    make_dir(dir);
    Engine* e = new Engine;
    e->init(44100.0f);
    Storage* st = new Storage;
    st->init(dir);
    st->startup(*e, true);
    EngineView* v = new EngineView;
    const float start = e->project().tracks[0].params[4];
    e->command(cmd(Cmd::SetParam, 0, 0, 4, 0, 0, 0.9f));
    e->command(cmd(Cmd::RestoreParam, 0, 0, 4));
    CHECK(e->project().tracks[0].params[4] == start);   // as it opened
    e->build_view(*v);
    CHECK(std::strstr(v->toast, " back to ") != nullptr);
    CHECK(v->restore_kind == 1 && v->restore_track == 0 && v->restore_param == 4 && v->restore_seq == 1);
    e->command(cmd(Cmd::Undo));                          // a restore is an edit: undoable
    CHECK(e->project().tracks[0].params[4] == 0.9f);
    // Saved at 0.8: that is where it returns now.
    e->command(cmd(Cmd::SetParam, 0, 0, 4, 0, 0, 0.8f));
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 128.0f));
    e->command(cmd(Cmd::MasterNudge, 0, 0, 2, 0, 0, 0.2f));
    send_name(*e, "SAVED");
    round_trip(*e, *st, cmd(Cmd::ProjectSaveAs, 0, 0, 0, 0), *v);
    const float master2 = e->project().master[2];
    e->command(cmd(Cmd::SetParam, 0, 0, 4, 0, 0, 0.1f));
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 140.0f));
    e->command(cmd(Cmd::MasterNudge, 0, 0, 2, 0, 0, -0.3f));
    e->build_view(*v);
    CHECK(v->saved_value[4] == 0.8f && v->saved_bpm == 128.0f && v->saved_master[2] == master2);
    CHECK((v->saved_default & (1u << 4)) == 0 && (v->saved_default & (1u << kPSteps)) != 0);
    e->command(cmd(Cmd::RestoreParam, 0, 0, 4));
    e->command(cmd(Cmd::RestoreMaster, 0, 0, 2, 0));
    CHECK(e->project().tracks[0].params[4] == 0.8f && e->project().master[2] == master2);
    e->command(cmd(Cmd::RestoreTempo));
    CHECK(e->project().bpm == 128.0f);
    e->build_view(*v);
    CHECK(std::strcmp(v->toast, "Tempo 128.0 (saved)") == 0 && v->restore_kind == 4);
    e->command(cmd(Cmd::Undo));                          // the tempo restore is its own step
    CHECK(e->project().bpm == 140.0f);
    // Another machine on the track: the saved value means nothing there, the default.
    e->command(cmd(Cmd::SetMachine, 1, 0, 0, int(MachineId::Perc)));
    e->command(cmd(Cmd::SetParam, 1, 0, 4, 0, 0, 0.77f));
    e->command(cmd(Cmd::RestoreParam, 1, 0, 4));
    CHECK(e->project().tracks[1].params[4] == param_def(MachineId::Perc, 4).def);
    e->build_view(*v);
    CHECK(std::strstr(v->toast, "(not saved)") != nullptr);
    // STEPS is the pattern's length: nothing to go back to.
    const int len = e->project().patterns[e->project().pattern].tracks[0].length;
    e->command(cmd(Cmd::RestoreParam, 0, 0, kPSteps));
    CHECK(e->project().patterns[e->project().pattern].tracks[0].length == len);
    delete v;
    delete st;
    delete e;
}

// D1: a load while playing is read at once and swaps in on the launch line (1 bar here), at the
// new project's tempo, its first step exactly on the line; the queued project again (or the open
// one) cancels; UNDO right after brings the previous project back with its unsaved edits, at the
// line too, and UNDO again while that waits cancels it. Nothing allocates on the audio thread.
void serve(Engine& e, Storage& st) {   // the storage thread's turn, then the answer read
    g_forbid = false;
    while (st.poll(e)) {}
    g_forbid = true;
    run_blocks(e, 1);
}

void test_load_at_the_line() {
    char dir[] = "/tmp/kern-line-XXXXXX";
    make_dir(dir);
    Engine* e = new Engine;
    e->init(44100.0f);
    Storage* st = new Storage;
    st->init(dir);
    st->startup(*e, true);
    EngineView* v = new EngineView;
    send_name(*e, "SLOW");
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 90.0f));
    round_trip(*e, *st, cmd(Cmd::ProjectSaveAs, 0, 0, 0, 0), *v);
    send_name(*e, "FAST");
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 140.0f));
    round_trip(*e, *st, cmd(Cmd::ProjectSaveAs, 0, 0, 0, 0), *v);
    CHECK(e->project().launch_quantize == kLaunchQuantizeDefault);   // 1 bar
    const float p2 = e->project().tracks[2].params[4];
    e->command(cmd(Cmd::SetParam, 2, 0, 4, 0, 0, p2 > 0.5f ? 0.1f : 0.9f));   // unsaved in FAST
    const float edited = e->project().tracks[2].params[4];
    run_blocks(*e, 1);
    e->command(cmd(Cmd::Undo));   // the edit is not in the way of the test below: none left to undo
    e->command(cmd(Cmd::Redo));
    CHECK(e->project().tracks[2].params[4] == edited);
    const uint64_t f0 = e->frame();
    e->command(cmd(Cmd::PlayFromTop));
    const double sf140 = 44100.0 * 60.0 / (140.0 * 4.0);
    while (double(e->frame() - f0) < 3.0 * sf140) run_blocks(*e, 1);
    e->build_view(*v);
    const int slow = find(*v, "SLOW");

    g_forbid = true;
    g_allocs = 0;
    e->command(cmd(Cmd::ProjectLoad, 0, 0, 0, slow, int32_t(v->proj_gen)));
    run_blocks(*e, 1);
    e->build_view(*v);
    CHECK(v->proj_queued == 1 && std::strcmp(v->proj_queued_name, "SLOW") == 0 && v->proj_queued_bpm == 90.0f);
    serve(*e, *st);
    e->build_view(*v);
    CHECK(v->proj_queued == 2 && v->proj_queued_bar == 1 && v->proj_queued_steps > 0.0f);
    CHECK(std::strcmp(v->toast, "SLOW at bar 2") == 0);
    CHECK(v->project_busy == 0 && std::strcmp(v->project_name, "FAST") == 0);
    serve(*e, *st); // commit FAST's dirty snapshot while the queued load waits for the line
    // FAST plays on to the line, then SLOW from its top on the line.
    const double line = double(f0) + 16.0 * sf140;
    while (double(e->frame()) + Engine::kBlock < line - 2000.0) run_blocks(*e, 1);
    CHECK(e->project().bpm == 140.0f);
    float buf[2 * Engine::kBlock];
    float quiet = 0.0f;
    while (e->project().bpm != 90.0f && double(e->frame()) < line + 4096.0) {
        e->render(buf, Engine::kBlock);
        // The last 60 frames before the line: the tracks silent (LV29: the sends' tails ring on).
        const double end = double(e->frame());   // the block just rendered: [end - kBlock, end)
        if (end > line - 60.0 && end - Engine::kBlock < line && e->project().bpm == 140.0f)
            quiet = std::max(quiet, e->switch_gain());
    }
    CHECK(e->project().bpm == 90.0f);
    run_blocks(*e, 2);
    e->build_view(*v);
    g_forbid = false;
    CHECK(g_allocs == 0);
    CHECK(quiet < 1e-6f);   // the tracks silent at the swap
    CHECK(std::strcmp(v->project_name, "SLOW") == 0 && v->proj_queued == 0);
    CHECK(e->playing() && e->bar() == 1);
    int fired = -1;   // a track with a trig on step 1 fired on the line, to the sample
    for (int t = 0; t < e->project().track_count && fired < 0; t++)
        if (step_at(e->project(), e->project().pattern, t, 0).trig()) fired = t;
    CHECK(fired >= 0);
    if (fired >= 0) CHECK(std::fabs(double(v->tracks[fired].last_trig_frame) - line) <= 1.0);
    CHECK(v->proj_undo_back == 1 && std::strcmp(v->proj_back_name, "FAST") == 0);

    // UNDO: FAST comes back at the next line; UNDO again while it waits cancels that.
    e->command(cmd(Cmd::Undo));
    e->build_view(*v);
    CHECK(v->proj_queued == 2 && v->proj_queued_back == 1 && std::strcmp(v->proj_queued_name, "FAST") == 0);
    CHECK(std::strcmp(v->toast, "Undo: FAST back at bar 3") == 0);
    e->command(cmd(Cmd::Undo));
    e->build_view(*v);
    CHECK(v->proj_queued == 0 && std::strcmp(v->toast, "Undo cancelled: SLOW stays") == 0 && v->proj_undo_back == 1);
    CHECK(v->project_dirty == 0);   // neither press was an edit of SLOW
    e->command(cmd(Cmd::Undo));
    for (int b = 0; b < 3000 && e->project().bpm != 140.0f; b++) run_blocks(*e, 1);
    run_blocks(*e, 40);
    e->build_view(*v);
    CHECK(std::strcmp(v->project_name, "FAST") == 0 && e->project().bpm == 140.0f);
    CHECK(e->project().tracks[2].params[4] == edited && v->project_dirty == 1);   // its unsaved edit
    CHECK(std::strcmp(v->toast, "Back to FAST") == 0);
    CHECK(v->proj_undo_back == 0);
    e->command(cmd(Cmd::Redo));   // no way forward: MENU loads SLOW again
    CHECK(std::strcmp(v->project_name, "FAST") == 0);
    // The storage thread learns that FAST is open again: an autosave with its edits.
    const uint32_t autos = st->autosave_count();
    serve(*e, *st);
    CHECK(st->autosave_count() == autos + 1);

    // The waiting project again cancels it; the open one plays on past the line.
    e->build_view(*v);
    e->command(cmd(Cmd::ProjectLoad, 0, 0, 0, find(*v, "SLOW"), int32_t(v->proj_gen)));
    run_blocks(*e, 1);
    serve(*e, *st);
    e->build_view(*v);
    CHECK(v->proj_queued == 2);
    e->command(cmd(Cmd::ProjectLoad, 0, 0, 0, find(*v, "SLOW"), int32_t(v->proj_gen)));
    e->build_view(*v);
    CHECK(v->proj_queued == 0 && std::strcmp(v->toast, "SLOW cancelled") == 0);
    run_blocks(*e, 2000);   // past several lines
    CHECK(e->project().bpm == 140.0f);
    serve(*e, *st);         // the storage thread hears that FAST is still the open one
    // Saving while a project waits would write over it: refused, with the way out.
    e->build_view(*v);
    e->command(cmd(Cmd::ProjectLoad, 0, 0, 0, find(*v, "SLOW"), int32_t(v->proj_gen)));
    run_blocks(*e, 1);
    serve(*e, *st);
    e->command(cmd(Cmd::ProjectSave));
    e->build_view(*v);
    CHECK(std::strstr(v->toast, "cancel it first") != nullptr);
    // STOP while it waits: it opens at once.
    e->command(cmd(Cmd::Stop));
    serve(*e, *st);
    run_blocks(*e, 40);
    e->build_view(*v);
    CHECK(std::strcmp(v->project_name, "SLOW") == 0 && v->proj_queued == 0);
    // An edit after the load: UNDO takes the edit back first, then the project.
    e->command(cmd(Cmd::ToggleStep, 0, 5));
    e->command(cmd(Cmd::Undo));
    e->build_view(*v);
    CHECK(std::strcmp(v->toast, "Undo: step 6, track 1") == 0 && v->proj_undo_back == 1);
    e->command(cmd(Cmd::Undo));   // stopped: at once
    run_blocks(*e, 40);
    e->build_view(*v);
    CHECK(std::strcmp(v->project_name, "FAST") == 0);
    g_forbid = false;
    delete v;
    delete st;
    delete e;
}

// D7: kern-launch restarts a crashed engine with --restarted: the newest autosave opens without
// the offer, and the crashed engine's last view brings back its tempo, pattern, launch
// quantization and mutes; stopped, with EngineView.engine_restarted until PLAY. A new boot after
// the same cut still asks.
void test_restart_after_crash() {
    char dir[] = "/tmp/kern-restart-XXXXXX";
    make_dir(dir);
    EngineView* last = new EngineView;
    EngineView* v = new EngineView;
    {
        Engine* e = new Engine;
        e->init(44100.0f);
        Storage* st = new Storage;
        st->init(dir);
        st->startup(*e, false);
        send_name(*e, "GIG");
        round_trip(*e, *st, cmd(Cmd::ProjectSaveAs, 0, 0, 0, 0), *v);
        e->command(cmd(Cmd::SetParam, 0, 0, 4, 0, 0, 0.123f));   // an unsaved edit, autosaved
        run_blocks(*e, int(Engine::kAutosaveFrames / Engine::kBlock) + 2);
        CHECK(st->poll(*e));
        run_blocks(*e, 1);
        // After the autosave: the set moves on, then the engine dies.
        e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 104.0f));
        e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, 3));
        e->command(cmd(Cmd::SetLaunchQuantize, 0, 0, 0, 2));
        e->command(cmd(Cmd::SetMute, 1, 0, 0, 1));
        e->command(cmd(Cmd::PlayFromTop));
        run_blocks(*e, 10);
        e->build_view(*last);
        delete st;   // no shutdown(): a crash
        delete e;
    }
    {
        Engine* e = new Engine;
        e->init(44100.0f);
        Storage* st = new Storage;
        st->init(dir);
        st->startup(*e, false, true);
        CHECK(st->restart_autosave() && !st->recovery_offered());
        CHECK(e->project().tracks[0].params[4] == 0.123f);   // the autosave, not the file
        e->restart_after_crash(last, st->restart_autosave());
        e->build_view(*v);
        CHECK(e->project().bpm == 104.0f && e->project().pattern == 3 && e->project().launch_quantize == 2);
        CHECK(e->project().tracks[1].mute == 1);
        CHECK(!e->playing() && v->engine_restarted == 1 && v->restart_autosave == 1 && v->restart_was_playing == 1);
        CHECK(std::strcmp(v->toast, "Engine restarted: PLAY resumes A4") == 0);
        CHECK(std::strcmp(v->project_name, "GIG") == 0 && v->project_dirty == 1 && v->recovery == 0);
        e->command(cmd(Cmd::Play));
        run_blocks(*e, 1);
        e->build_view(*v);
        CHECK(e->playing() && v->engine_restarted == 0);
        delete st;   // crashed again
        delete e;
    }
    {   // a new boot (no --restarted) after a cut: the offer, as before
        Engine* e = new Engine;
        e->init(44100.0f);
        Storage* st = new Storage;
        st->init(dir);
        st->startup(*e, false);
        CHECK(st->recovery_offered() && !st->restart_autosave());
        e->build_view(*v);
        CHECK(v->engine_restarted == 0 && e->project().tracks[0].params[4] != 0.123f);
        delete st;
        delete e;
    }
    {   // LV32: RESUME NEXT BAR plays again at the first block; OFF waits for PLAY (above); a followed
        // clock and another project's last view do not start by themselves
        for (int variant = 0; variant < 3; ++variant) {
            Engine* e = new Engine;
            e->init(44100.0f);
            Storage* st = new Storage;
            st->init(dir);
            st->startup(*e, false, true);
            e->restart_after_crash(last, st->restart_autosave());
            if (variant != 0) e->command(settings::command(settings::kResume, 1));
            if (variant == 2) e->command(cmd(Cmd::MidiClockMode, 0, 0, 0, kClockFollow));
            e->build_view(*v);
            CHECK(v->set_resume == (variant == 0 ? 0 : 1));
            run_blocks(*e, 2);
            e->build_view(*v);
            if (variant == 1) {
                CHECK(e->playing() && v->engine_restarted == 0);
                CHECK(std::strcmp(v->toast, "Engine restarted: playing from the bar") == 0);
                CHECK(e->project().pattern == 3);
            } else {
                CHECK(!e->playing() && v->engine_restarted == 1);
            }
            delete st;
            delete e;
        }
        {   // the engine had not been playing: RESUME has nothing to resume
            EngineView* idle = new EngineView(*last);
            idle->playing = 0;
            Engine* e = new Engine;
            e->init(44100.0f);
            Storage* st = new Storage;
            st->init(dir);
            st->startup(*e, false, true);
            e->restart_after_crash(idle, st->restart_autosave());
            e->command(settings::command(settings::kResume, 1));
            run_blocks(*e, 2);
            CHECK(!e->playing());
            delete st;
            delete e;
            delete idle;
        }
    }
    {   // A last view from another project must not overlay this project's matching autosave.
        // The snapshot remains recoverable even after a boot that only opened the saved file.
        Engine* e = new Engine;
        e->init(44100.0f);
        Storage* st = new Storage;
        st->init(dir);
        st->startup(*e, false, true);
        std::snprintf(last->project_name, kProjectNameLen, "OTHER");
        e->restart_after_crash(last, st->restart_autosave());
        CHECK(e->project().bpm != 104.0f || e->project().pattern != 3);
        e->build_view(*v);
        CHECK(v->engine_restarted == 1 && v->restart_autosave == 1);
        CHECK(std::strcmp(v->toast, "Engine restarted: autosave reopened") == 0);
        delete st;
        delete e;
    }
    delete last;
    delete v;
}

// Review A1/A2: real storage requests and disposable files, not a mock recovery selector.
struct RecoveryRig {
    char dir[64] = "/tmp/kern-recovery-regression-XXXXXX";
    Engine* e = nullptr;
    Storage* st = nullptr;
    EngineView* v = new EngineView;
    RecoveryRig() { make_dir(dir); boot(); }
    ~RecoveryRig() { delete st; delete e; delete v; }
    void boot(bool restarted = false) {
        delete st;
        delete e;
        e = new Engine;
        e->init(44100.0f);
        st = new Storage;
        CHECK(st->init(dir));
        st->startup(*e, false, restarted);
        e->build_view(*v);
    }
    void tempo(float bpm) { e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, bpm)); }
    void save(const char* name, float bpm) {
        tempo(bpm);
        send_name(*e, name);
        round_trip(*e, *st, cmd(Cmd::ProjectSaveAs), *v);
        CHECK(std::strcmp(e->project_name(), name) == 0);
    }
    void open(const char* name) {
        e->build_view(*v);
        round_trip(*e, *st, cmd(Cmd::ProjectLoad, 0, 1, 0, find(*v, name), int32_t(v->proj_gen)), *v);
        // A dirty switch may need its outgoing snapshot committed before starting the fade.
        while (st->poll(*e)) {}
        run_blocks(*e, 40);
        while (st->poll(*e)) {}
        run_blocks(*e, 2);
        e->build_view(*v);
        CHECK(std::strcmp(v->project_name, name) == 0);
    }
    void interval() { run_blocks(*e, int(Engine::kAutosaveFrames / Engine::kBlock) + 32); }
    void autosave(float bpm) {
        tempo(bpm);
        interval();
        CHECK(st->poll(*e));
        run_blocks(*e, 2);
    }
    std::string session() {
        char path[128];
        std::snprintf(path, sizeof path, "%s/session.cfg", dir);
        const size_t n = file_read(path, g_buf, kProjectFileMax);
        CHECK(n > 0);
        return std::string(reinterpret_cast<char*>(g_buf), n);
    }
    void session(const std::string& text) {
        char path[128];
        std::snprintf(path, sizeof path, "%s/session.cfg", dir);
        CHECK(file_write_atomic(path, reinterpret_cast<const uint8_t*>(text.data()), text.size(), false));
    }
    void tie_times() {
        const timespec ts[2] = {{1700000000, 0}, {1700000000, 0}};
        for (int k = 0; k < Storage::kAutosaves; ++k) {
            char path[512];
            st->autosave_path(k, path, sizeof path);
            if (exists(path)) CHECK(utimensat(AT_FDCWD, path, ts, 0) == 0);
        }
    }
};

void test_update_checkpoint() {
    for (int action : {int(settings::kUpdInstall), int(settings::kUpdPrev)}) {
        RecoveryRig r;
        r.save("SET", 105);
        r.tempo(121);
        auto begin = [&] {
            SysInfo s{};
            s.seq = 1;
            s.upd_state = kUpdStaged;
            s.upd_prev = 1;
            r.e->publish_sysinfo(s);
            r.e->build_view(*r.v);
            r.e->command(cmd(Cmd::Setting, 0, 0, 0, action));
            CHECK(!r.e->take_update_request());   // updater cannot write a boot request yet
            run_blocks(*r.e, 5);
        };
        auto finish_write = [&] {
            CHECK(r.st->poll(*r.e));
            run_blocks(*r.e, 3);
            r.e->build_view(*r.v);
            CHECK(!r.e->update_restart_requested());
        };
        begin();
        file_fault_inject(1);
        finish_write();
        CHECK(!r.e->take_update_request() && std::strstr(r.v->toast, "SAVE FAILED"));
        const std::string tmp = std::string(r.dir) + "/session.cfg.tmp";
        CHECK(::mkdir(tmp.c_str(), 0700) == 0);
        begin();
        finish_write();   // the project was written but its session was not
        CHECK(!r.e->take_update_request() && std::strstr(r.v->toast, "SAVE FAILED"));
        CHECK(::rmdir(tmp.c_str()) == 0);
        begin();
        r.tempo(123);   // a late edit must veto the old snapshot
        finish_write();
        CHECK(!r.e->take_update_request());
        begin();
        finish_write();
        CHECK(r.e->take_update_request() == (action == settings::kUpdInstall ? settings::kUpdReqApply : settings::kUpdReqRollback));
        r.tempo(133);
        CHECK(r.e->project().bpm == 123);
        r.boot(true);   // checkpoint already durable, without shutdown
        CHECK(r.e->project().bpm == 123 && r.e->project_dirty());
    }
}

void test_recovery_project_identity() {
    for (int fault = 1; fault <= 6; ++fault) {
        RecoveryRig r;
        r.save("BALLAD", 90.0f);
        r.save("RAVE", 120.0f);
        r.tempo(166.0f);
        r.st->shutdown(*r.e);
        r.boot();
        CHECK(r.e->project().bpm == 166.0f);   // legitimate same-project clean resume
        r.open("BALLAD");
        CHECK(r.e->project().bpm == 90.0f);
        r.tempo(91.0f);
        file_fault_inject(fault);
        r.st->shutdown(*r.e);                 // snapshot may fail; session write succeeds
        r.boot();
        CHECK(std::strcmp(r.e->project_name(), "BALLAD") == 0);
        CHECK(r.e->project().bpm == 90.0f || r.e->project().bpm == 91.0f);
        if (fault < 6) CHECK(std::strstr(r.v->toast, "Recovery") != nullptr);
        Project* saved = new Project;
        char path[512];
        r.st->project_path("BALLAD", path, sizeof path);
        CHECK(project_load_file(*saved, path, g_buf, kProjectFileMax));
        CHECK(saved->bpm == 90.0f);           // never overwrite the real project
        delete saved;
    }
}

void test_recovery_durable_generation() {
    for (int variant = 0; variant < 6; ++variant) {
        RecoveryRig r;
        r.save("GIG", 90.0f);
        std::string old = r.session();
        r.autosave(101.0f);
        if (variant != 0) {
            old = r.session();
            r.autosave(111.0f);
        }
        if (variant >= 2) {
            r.autosave(121.0f);
            r.autosave(131.0f);               // rotation wraps past the metadata's slot
        }
        if (variant >= 3) r.tie_times();     // generation must win over timestamp ordering
        if (variant == 4) {
            char latest[512];
            r.st->autosave_path(0, latest, sizeof latest);
            // A structurally valid but damaged payload: checksum must reject it.
            size_t n = file_read(latest, g_buf, kProjectFileMax);
            CHECK(n > 32);
            g_buf[24] ^= 1;
            CHECK(file_write_atomic(latest, g_buf, n, false));
        }
        r.session(old);                     // interruption before publishing session metadata
        r.boot(variant == 5);               // supervised restart uses exactly the same selector
        const float want = variant == 0 ? 101.0f : variant == 1 ? 111.0f : variant == 4 ? 121.0f : 131.0f;
        if (variant == 5) {
            CHECK(r.st->restart_autosave());
            CHECK(r.e->project().bpm == want);
        } else {
            CHECK(r.st->recovery_offered());
            round_trip(*r.e, *r.st, cmd(Cmd::ProjectRecover, 0, 0, 0, 1), *r.v);
            CHECK(r.e->project().bpm == want);
        }
    }
}

// Review follow-up: identical explicit saves are different revisions even when payload CRCs match.
void test_recovery_saved_revision_publication() {
    RecoveryRig r;
    r.save("GIG", 90.0f);
    r.autosave(101.0f);
    const auto old = r.session();
    r.tempo(90.0f);
    round_trip(*r.e, *r.st, cmd(Cmd::ProjectSave), *r.v);
    r.session(old);   // saved project committed; session.cfg publication was interrupted
    r.boot(true);
    CHECK(r.e->project().bpm == 90.0f);
    CHECK(!r.st->restart_autosave());
}

void test_recovery_missing_saved_file() {
    RecoveryRig r;
    r.save("GIG", 90.0f);
    r.autosave(101.0f);
    char path[512], bak[520];
    r.st->project_path("GIG", path, sizeof path);
    std::snprintf(bak, sizeof bak, "%s.bak", path);
    CHECK(::unlink(path) == 0);
    ::unlink(bak);
    r.boot();
    CHECK(r.st->recovery_offered());   // the intact, identified snapshot is independently useful
    round_trip(*r.e, *r.st, cmd(Cmd::ProjectRecover, 0, 0, 0, 1), *r.v);
    CHECK(r.e->project().bpm == 101.0f);
}

void test_recovery_untitled_and_rotation_backup() {
    {
        RecoveryRig r;
        r.autosave(101.0f);
        r.boot(true);
        CHECK(r.e->project_name()[0] == 0 && r.e->project().bpm == 101.0f);
        r.st->shutdown(*r.e);
        r.boot();
        CHECK(r.e->project_name()[0] == 0 && r.e->project().bpm == 101.0f);
    }
    {
        RecoveryRig r;
        r.save("GIG", 90.0f);
        r.autosave(101.0f);
        r.autosave(111.0f);
        r.autosave(121.0f);
        file_fault_inject(5);   // oldest snapshot renamed to .bak, replacement not published
        r.autosave(131.0f);
        for (int k = 1; k < Storage::kAutosaves; ++k) {
            char path[512];
            r.st->autosave_path(k, path, sizeof path);
            CHECK(file_write_atomic(path, reinterpret_cast<const uint8_t*>("bad"), 3, false));
        }
        r.boot(true);
        CHECK(r.st->restart_autosave() && r.e->project().bpm == 101.0f);
    }
}

void test_autosave_retry_and_acknowledgment() {
    {
        RecoveryRig r;
        r.save("GIG", 90.0f);
        const std::string tmp = std::string(r.dir) + "/session.cfg.tmp";
        CHECK(::mkdir(tmp.c_str(), 0700) == 0);
        r.save("ENCORE", 95.0f);  // the new recovery identity cannot reach session.cfg
        r.autosave(101.0f);      // snapshot on disk, session still points to GIG
        r.e->build_view(*r.v);
        CHECK(std::strstr(r.v->toast, "Autosave failed"));
        CHECK(::rmdir(tmp.c_str()) == 0);
        r.interval();         // no further edits
        CHECK(r.st->poll(*r.e));
        run_blocks(*r.e, 2);
        r.boot(true);
        CHECK(r.st->restart_autosave() && r.e->project().bpm == 101.0f);
        CHECK(std::strcmp(r.e->project_name(), "ENCORE") == 0);
    }
    {
        RecoveryRig r;
        r.save("GIG", 90.0f);
        file_fault_inject(1);
        r.autosave(101.0f);
        CHECK(r.st->autosave_count() == 0);
        for (int k = 0; k < 10; ++k) { run_blocks(*r.e, 1); r.st->poll(*r.e); }
        CHECK(r.st->autosave_count() == 0);   // bounded: no tight retry loop
        r.interval();                       // no further edits
        CHECK(r.st->poll(*r.e));
        run_blocks(*r.e, 2);
        CHECK(r.st->autosave_count() == 1);
        r.tempo(111.0f);
        r.interval();                       // queue older snapshot
        r.tempo(121.0f);                     // edit before its success acknowledgment
        CHECK(r.st->poll(*r.e));
        run_blocks(*r.e, 2);
        r.interval();
        CHECK(r.st->poll(*r.e));
        run_blocks(*r.e, 2);
        CHECK(r.st->autosave_count() == 3);   // old success must preserve newer edit
        r.boot(true);
        CHECK(r.e->project().bpm == 121.0f);
    }
    {
        RecoveryRig r;
        r.save("OTHER", 80.0f);
        r.save("GIG", 90.0f);
        file_fault_inject(1);
        r.autosave(101.0f);
        r.open("OTHER");                    // retry belongs only to the project that failed
        r.interval();
        r.st->poll(*r.e);
        CHECK(r.st->autosave_count() == 0);
        CHECK(r.e->project().bpm == 80.0f);
    }
}

void test_untitled_recovery_and_dismiss() {
    RecoveryRig r;
    CHECK(r.e->project_name()[0] == 0);
    r.autosave(103.0f);
    r.st->shutdown(*r.e);
    r.boot();
    CHECK(r.e->project_name()[0] == 0 && r.e->project().bpm == 103.0f && r.e->project_dirty());
    r.boot();
    CHECK(r.st->recovery_offered());
    round_trip(*r.e, *r.st, cmd(Cmd::ProjectRecover, 0, 0, 0, 0), *r.v);
    r.boot();
    CHECK(!r.st->recovery_offered());
    r.save("NEW NAME", 110.0f);
    r.autosave(111.0f);
    r.st->shutdown(*r.e);
    r.boot();
    CHECK(std::strcmp(r.e->project_name(), "NEW NAME") == 0 && r.e->project().bpm == 111.0f);
}

void test_recovery_does_not_apply_unaccepted_offer() {
    RecoveryRig r;
    r.save("GIG", 90.0f);
    r.autosave(101.0f);
    r.boot();
    CHECK(r.st->recovery_offered() && r.e->project().bpm == 90.0f);
    r.st->shutdown(*r.e);   // user chose neither RECOVER nor DISMISS and exited without edits
    r.boot();
    CHECK(r.e->project().bpm == 90.0f && !r.e->project_dirty());
    CHECK(r.st->recovery_offered());   // preserve the question, never silently accept it
}

void test_newest_clean_snapshot_supersedes_dirty_snapshot() {
    RecoveryRig r;
    r.save("GIG", 90.0f);
    r.autosave(101.0f);
    // The storage contract permits a clean snapshot (a synchronization request after cancel/UNDO).
    r.e->storage_project() = r.e->project();
    r.e->storage_project().bpm = 90.0f;
    StorageRequest req{};
    req.op = StorageOp::Autosave;
    std::snprintf(req.name, sizeof req.name, "GIG");
    CHECK(r.e->to_storage.push(req));
    CHECK(r.st->poll(*r.e));
    r.boot(true);
    CHECK(!r.st->restart_autosave() && r.e->project().bpm == 90.0f);
}

void test_dismiss_keeps_newer_autosave() {
    RecoveryRig r;
    r.save("GIG", 90.0f);
    r.autosave(101.0f);
    r.boot();
    CHECK(r.st->recovery_offered());
    r.autosave(111.0f);   // new work after the old snapshot was offered
    round_trip(*r.e, *r.st, cmd(Cmd::ProjectRecover, 0, 0, 0, 0), *r.v);
    r.boot(true);
    CHECK(r.st->restart_autosave() && r.e->project().bpm == 111.0f);
}

void test_dismiss_floor_after_rotation_loss() {
    RecoveryRig r;
    r.save("GIG", 90.0f);
    r.autosave(101.0f);
    r.boot();
    round_trip(*r.e, *r.st, cmd(Cmd::ProjectRecover, 0, 0, 0, 0), *r.v);
    for (int k = 0; k < Storage::kAutosaves; ++k) {
        char path[512], bak[520];
        r.st->autosave_path(k, path, sizeof path);
        std::snprintf(bak, sizeof bak, "%s.bak", path);
        ::unlink(path);
        ::unlink(bak);
    }
    char offered[512];
    std::snprintf(offered, sizeof offered, "%s/autosave/recover.kern", r.dir);
    ::unlink(offered);
    r.boot();
    r.autosave(111.0f);   // new generation must exceed the persisted rejection floor
    r.boot(true);
    CHECK(r.st->restart_autosave() && r.e->project().bpm == 111.0f);
}

void test_recovered_offer_starts_new_lineage() {
    for (bool serve_opened : {false, true}) {
        RecoveryRig r;
        r.save("GIG", 90.0f);
        r.autosave(101.0f);
        r.boot();
        r.autosave(111.0f);   // newer current work must not supersede an explicit older RECOVER
        round_trip(*r.e, *r.st, cmd(Cmd::ProjectRecover, 0, 0, 0, 1), *r.v);
        CHECK(r.e->project().bpm == 101.0f);
        if (serve_opened) while (r.st->poll(*r.e)) {}
        file_fault_inject(1);
        r.st->shutdown(*r.e);
        r.boot();
        CHECK(r.e->project().bpm == 101.0f);
    }
}

void test_project_swap_ends_recording() {
    RecoveryRig r;
    r.save("NEXT", 110.0f);
    r.save("GIG", 90.0f);
    r.e->command(cmd(Cmd::SetRecordTo, 0, 0, 0, 2));
    r.e->command(cmd(Cmd::SetCountIn, 0, 0, 0, 1));
    r.e->command(cmd(Cmd::RecordArm, 0, 0, 0, 1, 1));
    r.e->command(cmd(Cmd::RecErase, 2, 0, 0, -1, 1));
    r.e->build_view(*r.v);
    CHECK(r.v->rec_mode == 1 && r.v->rec_to == 3 && r.v->count_in_left > 0);
    CHECK(r.v->rec_erase_tracks == (uint64_t(1) << 2));
    r.open("NEXT");
    CHECK(!r.v->recording && r.v->rec_mode == 0 && r.v->rec_to == 0);
    CHECK(!r.v->count_in_left && !r.v->rec_erase_count && !r.v->rec_erase_tracks);
}

}  // namespace

int main() {
    test_update_checkpoint();
    test_recovery_saved_revision_publication();
    test_recovery_missing_saved_file();
    test_recovery_untitled_and_rotation_backup();
    test_recovery_project_identity();
    test_recovery_durable_generation();
    test_autosave_retry_and_acknowledgment();
    test_untitled_recovery_and_dismiss();
    test_recovery_does_not_apply_unaccepted_offer();
    test_newest_clean_snapshot_supersedes_dirty_snapshot();
    test_dismiss_keeps_newer_autosave();
    test_dismiss_floor_after_rotation_loss();
    test_recovered_offer_starts_new_lineage();
    test_project_swap_ends_recording();
    test_restart_after_crash();
    test_load_at_the_line();
    test_saved_values();
    test_names();
    test_atomic_save_faults();
    test_project_ops();
    test_autosave_and_recovery();
    test_load_safe_point();
    return finish("test_engine_projects");
}
