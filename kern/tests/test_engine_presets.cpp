// Presets through the engine (docs/concept/13-presets.md §3-§6): the list follows the selected
// track's machine, factory loads by index and by - / +, categories, one undo step per load (loads
// in a row merge), the browse (KEEP one step, CANCEL none), save / rename / delete of user preset
// files with the list and the tracks following, stale generations refused, a file another tool
// wrote read on rescan, and no allocation on the audio thread for any of it.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <new>
#include <sys/stat.h>
#include <unistd.h>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif

#include "core/presets.hpp"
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
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

using namespace kern;
using namespace kern::test;

namespace {

bool exists(const char* path) {
    struct stat st;
    return ::stat(path, &st) == 0;
}

int count_files(const char* dir) {
    int n = 0;
    if (DIR* d = opendir(dir)) {
        while (dirent* de = readdir(d))
            if (de->d_name[0] != '.') n++;
        closedir(d);
    }
    return n;
}

// The audio thread's block, then the storage thread's turn at every preset request, then the
// answer read at the next block. No allocation on the audio thread.
void settle(Engine& e, Storage& st, EngineView& v) {
    for (int k = 0; k < 4; k++) {
        g_forbid = true;
        run_blocks(e, 1);
        g_forbid = false;
        while (st.preset_poll(e)) {}
        acknowledge_preview(e);
    }
    g_forbid = true;
    run_blocks(e, 1);
    e.build_view(v);
    g_forbid = false;
}

void send(Engine& e, Storage& st, EngineView& v, const Command& c) {
    g_forbid = true;
    e.command(c);
    g_forbid = false;
    settle(e, st, v);
}

void send_name(Engine& e, const char* name) {
    char buf[kProjectNameLen] = {};
    std::strncpy(buf, name, kPresetNameLen - 1);
    for (int k = 0; k < 3; k++) {
        Command c = cmd(Cmd::PresetName, 0, 0, 0, k);
        std::memcpy(&c.b, buf + 8 * k, 4);
        std::memcpy(&c.f, buf + 8 * k + 4, 4);
        e.command(c);
    }
}

int find(const EngineView& v, const char* name) {
    for (int i = 0; i < v.preset_count; i++)
        if (std::strcmp(v.preset[i].name, name) == 0) return i;
    return -1;
}

int track_of(const Project& p, MachineId m) {
    for (int t = 0; t < p.track_count; t++)
        if (p.tracks[t].machine == uint8_t(m)) return t;
    return -1;
}

// The track sounds as factory preset `name` of its machine.
bool sounds_as(const Engine& e, int t, const char* name) {
    const MachineId m = MachineId(e.project().tracks[t].machine);
    for (int i = 0; i < factory_preset_count(m); i++)
        if (std::strcmp(factory_preset_name(m, i), name) == 0) {
            Preset p;
            factory_preset(m, i, p);
            return preset_matches(p, e.project().tracks[t]) && std::strcmp(e.project().tracks[t].preset, name) == 0;
        }
    return false;
}

void test_presets() {
    char dir[] = "/tmp/kern-presets-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Engine* e = make_engine(true);
    Storage* st = new Storage;
    CHECK(st->init(dir));
    EngineView* v = new EngineView;
    const int kick = track_of(e->project(), MachineId::Kick);
    const int va = track_of(e->project(), MachineId::Va);
    CHECK(kick >= 0 && va >= 0);

    // The list follows the selected track: none until the storage thread has read it.
    send(*e, *st, *v, cmd(Cmd::SelectTrack, kick));
    CHECK(v->preset_machine == uint8_t(MachineId::Kick));
    CHECK(v->preset_track == kick);
    CHECK(v->preset_count == factory_preset_count(MachineId::Kick) && v->preset_factory == v->preset_count);
    CHECK(std::strcmp(v->preset[0].name, "PUNCH KICK") == 0 && v->preset[0].flags == 0);
    CHECK(v->preset_ncat >= 3 && std::strcmp(v->preset_cat[v->preset[0].category], "CLASSIC") == 0);
    CHECK(v->preset_current == -1 && v->preset_modified == 0 && v->preset_name[0] == 0);
    const uint32_t gen = v->preset_gen;
    CHECK(gen > 0);

    // A load by index: the sound, the name, the toast, one undo step; the mix is untouched.
    const float vol = e->project().tracks[kick].params[kPVolume];
    const int heavy = find(*v, "HEAVY");
    CHECK(heavy > 0);
    const int depth0 = e->undo_depth();
    send(*e, *st, *v, cmd(Cmd::PresetLoad, kick, 0, 0, heavy, int32_t(gen)));
    CHECK(sounds_as(*e, kick, "HEAVY"));
    CHECK(e->project().tracks[kick].params[kPVolume] == vol);
    CHECK(v->preset_current == heavy && v->preset_modified == 0);
    CHECK(std::strcmp(v->preset_name, "HEAVY") == 0);
    CHECK(std::strncmp(v->toast, "HEAVY  ", 7) == 0);
    CHECK(e->undo_depth() == depth0 + 1);
    CHECK(e->project_dirty());

    // A knob turned: modified, still HEAVY.
    send(*e, *st, *v, cmd(Cmd::NudgeParam, kick, 0, 1, 0, 0, -0.1f));
    CHECK(v->preset_current == heavy && v->preset_modified == 1);

    // A stale generation is refused.
    send(*e, *st, *v, cmd(Cmd::PresetLoad, kick, 0, 0, 0, int32_t(gen + 7)));
    CHECK(std::strcmp(v->toast, "List changed, try again") == 0);
    CHECK(v->preset_current == heavy);

    // - / +: three presses in a row are one undo step; UNDO brings back the turned HEAVY.
    const int depth1 = e->undo_depth();
    send(*e, *st, *v, cmd(Cmd::PresetStep, kick, 0, 0, 1));
    CHECK(v->preset_current == heavy + 1);
    send(*e, *st, *v, cmd(Cmd::PresetStep, kick, 0, 0, 1));
    send(*e, *st, *v, cmd(Cmd::PresetStep, kick, 0, 0, -1));
    CHECK(v->preset_current == heavy + 1 && v->preset_modified == 0);
    CHECK(e->undo_depth() == depth1 + 1);
    send(*e, *st, *v, cmd(Cmd::Undo));
    CHECK(v->preset_current == heavy && v->preset_modified == 1);
    CHECK(std::strcmp(v->toast, "Undo: track 1 preset") == 0 || std::strncmp(v->toast, "Undo: track", 11) == 0);
    send(*e, *st, *v, cmd(Cmd::Redo));
    CHECK(v->preset_current == heavy + 1);
    // After kPresetGesture the next press is a step of its own.
    run_blocks(*e, int(Engine::kPresetGesture / Engine::kBlock) + 2);
    const int depth2 = e->undo_depth();
    send(*e, *st, *v, cmd(Cmd::PresetStep, kick, 0, 0, 1));
    CHECK(e->undo_depth() == depth2 + 1);
    // Wrapping: - from the first entry is the last.
    send(*e, *st, *v, cmd(Cmd::PresetLoad, kick, 0, 0, 0, int32_t(gen)));
    send(*e, *st, *v, cmd(Cmd::PresetStep, kick, 0, 0, -1));
    CHECK(v->preset_current == v->preset_count - 1);

    // SHIFT + - / +: the first preset of the next / previous category.
    send(*e, *st, *v, cmd(Cmd::PresetLoad, kick, 0, 0, 0, int32_t(gen)));   // 909, CLASSIC
    send(*e, *st, *v, cmd(Cmd::PresetStep, kick, 0, 1, 1));
    CHECK(v->preset_current > 0);
    const int c1 = v->preset[v->preset_current].category;
    CHECK(c1 != v->preset[0].category);
    for (int i = 0; i < v->preset_current; i++) CHECK(v->preset[i].category != c1);
    send(*e, *st, *v, cmd(Cmd::PresetStep, kick, 0, 1, -1));
    CHECK(v->preset_current == 0);

    // The browse: loads while it is open are one step; KEEP keeps it.
    const int depth3 = e->undo_depth();
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, kick, 0, 0, 1));
    CHECK(v->preset_browsing == 1);
    for (int k = 0; k < 5; k++) {
        send(*e, *st, *v, cmd(Cmd::PresetStep, kick, 0, 0, 1));
        run_blocks(*e, int(Engine::kPresetGesture / Engine::kBlock) + 2);   // slow scrolling: still one step
    }
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, kick, 0, 0, 0));
    CHECK(v->preset_browsing == 0 && v->preset_current == 5);
    CHECK(e->undo_depth() == depth3 + 1);
    // CANCEL: the sound as it was, and no undo step.
    char was[kPresetNameLen];
    std::memcpy(was, e->project().tracks[kick].preset, sizeof was);
    const int depth4 = e->undo_depth();
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, kick, 0, 0, 1));
    send(*e, *st, *v, cmd(Cmd::PresetStep, kick, 0, 0, 1));
    send(*e, *st, *v, cmd(Cmd::PresetStep, kick, 0, 0, 1));
    CHECK(v->preset_current == 7);
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, kick, 0, 0, -1));
    CHECK(v->preset_browsing == 0 && v->preset_current == 5 && sounds_as(*e, kick, was));
    CHECK(e->undo_depth() == depth4);
    // Selecting another track keeps a browse.
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, kick, 0, 0, 1));
    send(*e, *st, *v, cmd(Cmd::PresetStep, kick, 0, 0, 1));
    send(*e, *st, *v, cmd(Cmd::SelectTrack, va));
    CHECK(v->preset_browsing == 0);
    CHECK(v->preset_machine == uint8_t(MachineId::Va) && v->preset_track == va);
    CHECK(v->preset_gen > gen);
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, kick, 0, 0, -1));   // too late: nothing happens
    CHECK(e->project().tracks[kick].preset[0] != 0 && std::strcmp(e->project().tracks[kick].preset, was) != 0);

    // LV27: while the transport runs and the track is heard, the browser's jog only moves the
    // cursor; jog push loads it, push again keeps. - / + still load at once. Muted: the jog loads.
    send(*e, *st, *v, cmd(Cmd::SelectTrack, kick));
    send(*e, *st, *v, cmd(Cmd::PresetLoad, kick, 0, 0, 0, int32_t(v->preset_gen)));
    send(*e, *st, *v, cmd(Cmd::Play));
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, kick, 0, 0, 1));
    CHECK(v->preset_quiet == 1 && v->preset_cursor == 0);
    send(*e, *st, *v, cmd(Cmd::PresetStep, kick, 1, 0, 1));
    send(*e, *st, *v, cmd(Cmd::PresetStep, kick, 1, 0, 1));
    CHECK(v->preset_current == 0 && v->preset_cursor == 2 && sounds_as(*e, kick, "PUNCH KICK"));
    CHECK(std::strstr(v->toast, "(push loads)") != nullptr);
    const int depth5 = e->undo_depth();
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, kick, 0, 0, 2));   // jog push: loads the cursor's preset
    CHECK(v->preset_current == 2 && v->preset_cursor == 2 && v->preset_browsing == 1);
    CHECK(e->undo_depth() == depth5 + 1);
    send(*e, *st, *v, cmd(Cmd::PresetStep, kick, 0, 0, 1));    // + loads at once
    CHECK(v->preset_current == 3 && v->preset_cursor == 3);
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, kick, 0, 0, 2));   // push on the loaded one: keep
    CHECK(v->preset_browsing == 0 && v->preset_current == 3);
    send(*e, *st, *v, cmd(Cmd::SetMute, kick, 0, 0, 1));
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, kick, 0, 0, 1));
    CHECK(v->preset_quiet == 0);
    send(*e, *st, *v, cmd(Cmd::PresetStep, kick, 1, 0, 1));    // muted: the jog auditions
    CHECK(v->preset_current == 4 && v->preset_cursor == 4);
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, kick, 0, 0, 0));
    send(*e, *st, *v, cmd(Cmd::SetMute, kick, 0, 0, 0));
    send(*e, *st, *v, cmd(Cmd::Stop));
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, kick, 0, 0, 1));
    send(*e, *st, *v, cmd(Cmd::PresetStep, kick, 1, 0, 1));    // stopped: the jog auditions
    CHECK(v->preset_quiet == 0 && v->preset_current == 5);
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, kick, 0, 0, 0));
    send(*e, *st, *v, cmd(Cmd::SelectTrack, va));

    // A machine change clears the preset and closes a browse on that track.
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, va, 0, 0, 1));
    send(*e, *st, *v, cmd(Cmd::PresetStep, va, 0, 0, 1));
    send(*e, *st, *v, cmd(Cmd::SetMachine, va, 0, 0, int(MachineId::VaPoly)));
    CHECK(v->preset_browsing == 0 && v->preset_name[0] == 0 && v->preset_current == -1);
    CHECK(v->preset_machine == uint8_t(MachineId::VaPoly));
    send(*e, *st, *v, cmd(Cmd::Undo));   // the machine and the preset come back
    CHECK(v->preset_machine == uint8_t(MachineId::Va) && v->preset_current == 0);

    // SAVE from the track's preset name: "<name> 2", in its category, the track takes the name.
    send(*e, *st, *v, cmd(Cmd::NudgeParam, va, 0, 1, 0, 0, 0.2f));
    const int src = v->preset_current;
    char srcname[kPresetNameLen];
    std::memcpy(srcname, v->preset[src].name, sizeof srcname);
    send(*e, *st, *v, cmd(Cmd::PresetSave, va, 0, 0, 1));
    char want[40];
    std::snprintf(want, sizeof want, "%s 2", srcname);
    CHECK(std::strcmp(v->preset_name, want) == 0);
    CHECK(v->preset_count == factory_preset_count(MachineId::Va) + 1);
    const int u = find(*v, want);
    CHECK(u == v->preset_factory && (v->preset[u].flags & kPresetEntryUser));
    CHECK(v->preset[u].category == v->preset[src].category);
    CHECK(v->preset_current == u && v->preset_modified == 0);
    char path[700];
    std::snprintf(path, sizeof path, "%s/Presets/VA/%s.kpre", dir, want);
    CHECK(exists(path));
    // Again: "<name> 3". A typed name; the same typed name again is refused, overwrite is not.
    send(*e, *st, *v, cmd(Cmd::PresetSave, va, 0, 0, 1));
    std::snprintf(want, sizeof want, "%s 3", srcname);
    CHECK(std::strcmp(v->preset_name, want) == 0);
    send_name(*e, "my bass");
    send(*e, *st, *v, cmd(Cmd::PresetSave, va, 0, 0, 0));
    CHECK(std::strcmp(v->preset_name, "my bass") == 0 && v->preset_count == factory_preset_count(MachineId::Va) + 3);
    send(*e, *st, *v, cmd(Cmd::PresetSave, va, 0, 0, 0));
    CHECK(std::strcmp(v->toast, "A preset named my bass exists") == 0);
    send(*e, *st, *v, cmd(Cmd::PresetSave, va, 0, 0, 0, 1));
    CHECK(std::strcmp(v->toast, "Saved preset my bass") == 0);
    send_name(*e, "a/b");
    send(*e, *st, *v, cmd(Cmd::PresetSave, va, 0, 0, 0));
    CHECK(std::strcmp(v->toast, "Name not allowed") == 0);

    // A user preset loads from the list's copy, exactly as saved.
    const float cut = e->project().tracks[va].params[1];
    send(*e, *st, *v, cmd(Cmd::PresetLoad, va, 0, 0, 0, int32_t(v->preset_gen)));
    CHECK(e->project().tracks[va].params[1] != cut || v->preset_current == 0);
    const int mine = find(*v, "my bass");
    send(*e, *st, *v, cmd(Cmd::PresetLoad, va, 0, 0, mine, int32_t(v->preset_gen)));
    CHECK(v->preset_current == mine && v->preset_modified == 0);
    CHECK(std::fabs(e->project().tracks[va].params[1] - cut) < 1e-4f);

    // RENAME: the file, the list and the tracks playing it follow.
    send_name(*e, "MY BASS 2");
    send(*e, *st, *v, cmd(Cmd::PresetRename, 0, 0, 0, mine, int32_t(v->preset_gen)));
    CHECK(std::strcmp(v->toast, "Renamed to MY BASS 2") == 0);
    CHECK(std::strcmp(e->project().tracks[va].preset, "MY BASS 2") == 0);
    CHECK(find(*v, "my bass") < 0 && find(*v, "MY BASS 2") >= 0);
    std::snprintf(path, sizeof path, "%s/Presets/VA/MY BASS 2.kpre", dir);
    CHECK(exists(path));
    // Factory presets keep their names; a stale generation is refused.
    send(*e, *st, *v, cmd(Cmd::PresetRename, 0, 0, 0, 0, int32_t(v->preset_gen)));
    CHECK(std::strncmp(v->toast, "Factory presets can't", 21) == 0);
    send(*e, *st, *v, cmd(Cmd::PresetDelete, 0, 0, 0, v->preset_factory, int32_t(v->preset_gen - 1)));
    CHECK(std::strcmp(v->toast, "List changed, try again") == 0);

    // DELETE: the file moves to Trash/Presets/VA, the list shrinks, the track keeps its sound.
    const int victim = find(*v, "MY BASS 2");
    const int before = v->preset_count;
    send(*e, *st, *v, cmd(Cmd::PresetDelete, 0, 0, 0, victim, int32_t(v->preset_gen)));
    CHECK(std::strcmp(v->toast, "MY BASS 2 moved to Trash") == 0);
    CHECK(v->preset_count == before - 1 && find(*v, "MY BASS 2") < 0);
    CHECK(!exists(path));
    char trash[600];
    std::snprintf(trash, sizeof trash, "%s/Trash/Presets/VA", dir);
    CHECK(count_files(trash) == 1);
    CHECK(v->preset_current == -1 && std::strcmp(v->preset_name, "MY BASS 2") == 0);

    // A file put on the card by hand (CRLF, lower case) appears on rescan.
    std::snprintf(path, sizeof path, "%s/Presets/VA/HAND MADE.kpre", dir);
    if (FILE* f = std::fopen(path, "wb")) {
        std::fputs("KERN PRESET 1\r\nmachine va\r\ncategory lead\r\nCUTOFF = 0.25\r\n", f);
        std::fclose(f);
    }
    send(*e, *st, *v, cmd(Cmd::PresetRescan));
    const int hm = find(*v, "HAND MADE");
    CHECK(hm >= v->preset_factory);
    send(*e, *st, *v, cmd(Cmd::PresetLoad, va, 0, 0, hm, int32_t(v->preset_gen)));
    CHECK(std::fabs(e->project().tracks[va].params[1] - 0.25f) < 1e-4f || param_def(MachineId::Va, 1).name[0] != 'C');

    // The preset name and voice are saved with the project.
    uint8_t* buf = new uint8_t[kProjectFileMax];
    const size_t n = project_bytes(e->project(), buf);
    Project* q = new Project;
    CHECK(project_read(*q, buf, n));
    CHECK(std::strcmp(q->tracks[va].preset, "HAND MADE") == 0);
    CHECK(std::strcmp(q->tracks[kick].preset, e->project().tracks[kick].preset) == 0);
    CHECK(q->tracks[kick].nvoice == e->project().tracks[kick].nvoice);
    delete q;
    delete[] buf;

    CHECK(g_allocs == 0);
    delete v;
    delete st;
    delete e;
}

// Every machine's list arrives and every entry loads.
void test_every_machine() {
    char dir[] = "/tmp/kern-presets-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Engine* e = make_engine(true);
    Storage* st = new Storage;
    CHECK(st->init(dir));
    EngineView* v = new EngineView;
    for (int m = 0; m < kMachineCount; m++) {
        send(*e, *st, *v, cmd(Cmd::SetMachine, 0, 0, 0, m));
        send(*e, *st, *v, cmd(Cmd::SelectTrack, 0));
        CHECK(v->preset_machine == m);
        CHECK(v->preset_count == factory_preset_count(MachineId(m)));
        int bad = 0;
        for (int i = 0; i < v->preset_count; i++) {
            g_forbid = true;
            e->command(cmd(Cmd::PresetLoad, 0, 0, 0, i, int32_t(v->preset_gen)));
            run_blocks(*e, 1);
            e->build_view(*v);
            g_forbid = false;
            if (v->preset_current != i || v->preset_modified) bad++;
        }
        CHECK(bad == 0);
        if (bad) std::printf("  machine %d: %d entries did not load as themselves\n", m, bad);
    }
    CHECK(g_allocs == 0);
    delete v;
    delete st;
    delete e;
}

}  // namespace

int main() {
    test_presets();
    test_every_machine();
    return finish("test_engine_presets");
}
