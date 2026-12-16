// The machine browser through the engine (docs/concept/14-machines.md §7, MR6): a machine picked
// inside the browse (Cmd::BrowseMachine) is one undo step with the browse's preset loads, CANCEL
// brings the machine back with its sound, the pick takes the sound the project already plays on
// that machine (else its first factory preset, or the factory preset a search result names), plays
// once while stopped, and goes to the front of RECENT; FAV stars for machines and presets; the
// card's Favourites.txt written when they change and read back at start-up, a machine this build
// lacks kept; LOOP (17) picked like any machine; nothing allocates on the audio thread.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <sys/stat.h>
#include <unistd.h>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif

#include "core/favourites.hpp"
#include "core/machines.hpp"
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

int track_of(const Project& p, MachineId m) {
    for (int t = 0; t < p.track_count; t++)
        if (p.tracks[t].machine == uint8_t(m)) return t;
    return -1;
}

bool sounds_as_factory(const Track& tr, MachineId m, int index) {
    Preset p;
    return tr.machine == uint8_t(m) && factory_preset(m, index, p) && preset_matches(p, tr) &&
           std::strcmp(tr.preset, p.name) == 0;
}

float peak(Engine& e, int blocks) {
    static float buf[2 * Engine::kBlock];
    float pk = 0;
    for (int i = 0; i < blocks; i++) {
        e.render(buf, Engine::kBlock);
        for (float x : buf) pk = std::fmax(pk, std::fabs(x));
    }
    return pk;
}

size_t read_file(const char* path, char* out, size_t cap) {
    FILE* f = std::fopen(path, "rb");
    if (!f) return 0;
    const size_t n = std::fread(out, 1, cap - 1, f);
    std::fclose(f);
    out[n] = 0;
    return n;
}

void test_favourites_text() {
    Favourites f;
    favourites_clear(f);
    CHECK(fav_recent_count(f) == 0 && !fav_machine(f, 0));
    CHECK(fav_toggle_machine(f, int(MachineId::Loop)) && fav_machine(f, int(MachineId::Loop)));
    CHECK(fav_toggle_preset(f, int(MachineId::VaPoly), "WARM PAD") == 1);
    CHECK(fav_preset(f, int(MachineId::VaPoly), "warm pad"));   // as the card: case does not count
    CHECK(fav_any_preset(f, int(MachineId::VaPoly)) && !fav_any_preset(f, int(MachineId::Va)));
    CHECK(fav_recent_touch(f, int(MachineId::Kick)) && fav_recent_touch(f, int(MachineId::Loop)));
    CHECK(!fav_recent_touch(f, int(MachineId::Loop)));   // at the front already
    CHECK(fav_recent_touch(f, int(MachineId::Kick)));    // back to the front, not twice
    CHECK(fav_recent_count(f) == 2 && f.recent[0] == uint8_t(MachineId::Kick) && f.recent[1] == uint8_t(MachineId::Loop));
    for (int m = 0; m < kMachineCount; m++) fav_recent_touch(f, m);
    CHECK(fav_recent_count(f) == (kMachineCount < kRecentMax ? kMachineCount : kRecentMax));
    CHECK(f.recent[0] == uint8_t(kMachineCount - 1));

    // The text, by key: a machine this build lacks is kept and written back.
    const char text[] =
        "# a comment\n"
        "MACHINE KICK\r\n"
        "MACHINE VENDOR.FUZZ\n"
        "PRESET VA POLY/WARM PAD\n"
        "PRESET VENDOR.FUZZ/BIG\n"
        "PRESET NOSLASH\n"
        "RECENT LOOP\n"
        "RECENT LOOP\n"
        "RECENT VENDOR.FUZZ\n"
        "RECENT SNARE\n"
        "SOMETHING ELSE\n";
    Favourites g;
    favourites_parse(g, text, sizeof text - 1);
    CHECK(fav_machine(g, int(MachineId::Kick)) && !fav_machine(g, int(MachineId::Snare)));
    CHECK(g.npresets == 1 && fav_preset(g, int(MachineId::VaPoly), "WARM PAD"));
    CHECK(fav_recent_count(g) == 2 && g.recent[0] == uint8_t(MachineId::Loop) && g.recent[1] == uint8_t(MachineId::Snare));
    char out[kFavTextMax];
    const size_t n = favourites_write(g, out, sizeof out);
    CHECK(n > 0);
    CHECK(std::strstr(out, "MACHINE KICK\n") && std::strstr(out, "PRESET VA POLY/WARM PAD\n"));
    CHECK(std::strstr(out, "MACHINE VENDOR.FUZZ\n") && std::strstr(out, "PRESET VENDOR.FUZZ/BIG\n"));
    CHECK(std::strstr(out, "RECENT LOOP\nRECENT SNARE\n") && !std::strstr(out, "SOMETHING"));
    Favourites h;
    favourites_parse(h, out, n);
    char again[kFavTextMax];
    CHECK(favourites_write(h, again, sizeof again) == n && std::strcmp(again, out) == 0);   // stable
    CHECK(favourites_write(h, again, 20) == 0);   // too small: nothing
    // A rename keeps the star, a delete takes it.
    CHECK(fav_rename_preset(h, int(MachineId::VaPoly), "WARM PAD", "WARMER"));
    CHECK(fav_preset(h, int(MachineId::VaPoly), "WARMER") && !fav_preset(h, int(MachineId::VaPoly), "WARM PAD"));
    CHECK(fav_remove_preset(h, int(MachineId::VaPoly), "WARMER") && h.npresets == 0);
    // Full: the 65th star is refused.
    for (int i = 0; i < kFavPresetsMax; i++) {
        char nm[16];
        std::snprintf(nm, sizeof nm, "P%d", i);
        CHECK(fav_toggle_preset(h, int(MachineId::Kick), nm) == 1);
    }
    CHECK(fav_toggle_preset(h, int(MachineId::Kick), "ONE MORE") == -1);
}

void test_browse_machine() {
    char dir[] = "/tmp/kern-browser-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Engine* e = make_engine(true);
    Storage* st = new Storage;
    CHECK(st->init(dir));
    EngineView* v = new EngineView;
    const int va = track_of(e->project(), MachineId::Va);
    const int poly = track_of(e->project(), MachineId::VaPoly);
    CHECK(va >= 0 && poly >= 0 && va != poly);
    send(*e, *st, *v, cmd(Cmd::SelectTrack, va));
    CHECK(v->version == kViewVersion && v->machine_recent[0] == kRecentNone && v->machine_fav == 0);

    // The VA track's sound as it is, tweaked so it is no preset.
    send(*e, *st, *v, cmd(Cmd::NudgeParam, va, 0, 2, 0, 0, 0.13f));
    send(*e, *st, *v, cmd(Cmd::NudgeParam, poly, 0, 3, 0, 0, 0.21f));   // the poly track's own sound
    const Track was = e->project().tracks[va];
    const int depth0 = e->undo_depth();

    // A pick opens the browse on the track, takes the machine and its first factory preset (no
    // other track plays LOOP), plays once (stopped) and is one undo step.
    send(*e, *st, *v, cmd(Cmd::BrowseMachine, va, 0, 0, int(MachineId::Loop)));
    CHECK(v->preset_browsing == 1 && v->preset_track == va);
    CHECK(sounds_as_factory(e->project().tracks[va], MachineId::Loop, 0));
    CHECK(e->project().tracks[va].params[kPVolume] == param_def(MachineId::Loop, kPVolume).def);
    CHECK(e->undo_depth() == depth0 + 1);
    CHECK(v->machine_recent[0] == uint8_t(MachineId::Loop));
    CHECK(std::strncmp(v->toast, "LOOP: ", 6) == 0);
    CHECK(v->preset_machine == uint8_t(MachineId::Loop));   // the list follows
    CHECK(v->sample_busy == 1);   // its factory loop asked of storage: the pick sounds (13 P9)

    // Another machine in the same browse: the VA POLY the project already plays (the poly track's
    // sound, tweaks and name), still one undo step.
    const int depth1 = e->undo_depth();
    send(*e, *st, *v, cmd(Cmd::BrowseMachine, va, 0, 0, int(MachineId::VaPoly)));
    {
        const Track& a = e->project().tracks[va];
        const Track& b = e->project().tracks[poly];
        CHECK(a.machine == uint8_t(MachineId::VaPoly));
        Preset pb;
        preset_capture(b, pb);
        CHECK(preset_matches(pb, a) && std::strcmp(a.preset, b.preset) == 0);   // within half a step, as the browser's mark
    }
    CHECK(e->undo_depth() == depth1);   // merged into the browse's step
    // A preset load in the same browse: still that step.
    send(*e, *st, *v, cmd(Cmd::PresetStep, va, 0, 0, 1));
    CHECK(e->undo_depth() == depth1);
    CHECK(v->preset_browsing == 1);   // the machine change kept the browse open

    // CANCEL: VA comes back with its tweaked sound; the browse leaves nothing to undo.
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, va, 0, 0, -1));
    {
        const Track& a = e->project().tracks[va];
        CHECK(a.machine == uint8_t(MachineId::Va) && v->preset_browsing == 0);
        bool same = std::strcmp(a.preset, was.preset) == 0 && a.nvoice == was.nvoice &&
                    std::memcmp(a.voice, was.voice, sizeof a.voice) == 0;
        for (int i = 0; i < kTrackParams; i++) same = same && a.params[i] == was.params[i];
        CHECK(same);
    }
    CHECK(e->undo_depth() == depth0);
    CHECK(std::strncmp(v->toast, "Back to VA MONO", 15) == 0);
    CHECK(v->machine_recent[0] == uint8_t(MachineId::VaPoly) && v->machine_recent[1] == uint8_t(MachineId::Loop));

    // Back to the machine it opened on, inside the browse: the sound as it was.
    send(*e, *st, *v, cmd(Cmd::BrowseMachine, va, 0, 0, int(MachineId::Kick)));
    send(*e, *st, *v, cmd(Cmd::BrowseMachine, va, 0, 0, int(MachineId::Va)));
    CHECK(e->project().tracks[va].params[2] == was.params[2] && std::strcmp(e->project().tracks[va].preset, was.preset) == 0);
    // A search result: factory preset b - 1 of the machine.
    send(*e, *st, *v, cmd(Cmd::BrowseMachine, va, 0, 0, int(MachineId::Snare), 3));
    CHECK(sounds_as_factory(e->project().tracks[va], MachineId::Snare, 2));
    // KEEP: the machine stays; one undo step takes the whole browse back.
    const int depth2 = e->undo_depth();
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, va, 0, 0, 0));
    CHECK(v->preset_browsing == 0 && e->project().tracks[va].machine == uint8_t(MachineId::Snare));
    CHECK(e->undo_depth() == depth2);
    send(*e, *st, *v, cmd(Cmd::Undo));
    CHECK(e->project().tracks[va].machine == uint8_t(MachineId::Va));
    CHECK(e->project().tracks[va].params[2] == was.params[2]);
    send(*e, *st, *v, cmd(Cmd::Redo));
    CHECK(e->project().tracks[va].machine == uint8_t(MachineId::Snare));

    // Stopped, a pick is heard once: the snare at the track's NOTE.
    for (int t = 0; t < e->project().track_count; t++)
        if (t != va) send(*e, *st, *v, cmd(Cmd::SetMute, t, 0, 0, 1));
    peak(*e, 200);   // tails gone
    CHECK(peak(*e, 20) < 1e-4f);
    send(*e, *st, *v, cmd(Cmd::BrowseMachine, va, 0, 0, int(MachineId::Kick)));
    CHECK(peak(*e, 40) > 0.01f);
    // Playing: no extra note (the pattern is the audition).
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, va, 0, 0, 0));

    // The browse ends when the track plays another machine than the browse's (SetMachine).
    send(*e, *st, *v, cmd(Cmd::BrowseMachine, va, 0, 0, int(MachineId::Hat)));
    CHECK(v->preset_browsing == 1);
    send(*e, *st, *v, cmd(Cmd::SetMachine, va, 0, 0, int(MachineId::Perc)));
    CHECK(v->preset_browsing == 0 && v->machine_recent[0] == uint8_t(MachineId::Perc));

    // Out of range: nothing.
    const int depth3 = e->undo_depth();
    send(*e, *st, *v, cmd(Cmd::BrowseMachine, va, 0, 0, kMachineCount));
    send(*e, *st, *v, cmd(Cmd::BrowseMachine, 63, 0, 0, 0));
    CHECK(e->undo_depth() == depth3 && e->project().tracks[va].machine == uint8_t(MachineId::Perc));

    // FAV: a machine, a preset of the selected track's list; the view marks them.
    send(*e, *st, *v, cmd(Cmd::FavMachine, 0, 0, 0, int(MachineId::Loop)));
    CHECK(v->machine_fav == 1ull << int(MachineId::Loop));
    CHECK(std::strcmp(v->toast, "LOOP starred: FAV") == 0);
    CHECK(v->preset_machine == uint8_t(MachineId::Perc) && v->preset_count > 2);
    send(*e, *st, *v, cmd(Cmd::FavPreset, va, 0, 0, 2, int32_t(v->preset_gen)));
    CHECK((v->preset[2].flags & kPresetEntryFav) != 0 && (v->preset[1].flags & kPresetEntryFav) == 0);
    CHECK(v->machine_fav_presets == 1ull << int(MachineId::Perc));
    send(*e, *st, *v, cmd(Cmd::FavPreset, va, 0, 0, 1, int32_t(v->preset_gen + 9)));   // stale
    CHECK(std::strcmp(v->toast, "List changed, try again") == 0);
    CHECK(v->machine_fav == 1ull << int(MachineId::Loop));
    char star_name[kPresetNameLen + 1] = {};
    std::memcpy(star_name, v->preset[2].name, kPresetNameLen);

    // The card: written by the storage thread, read back by the next start.
    st->poll(*e);
    char path[512], text[kFavTextMax];
    std::snprintf(path, sizeof path, "%s/Favourites.txt", dir);
    CHECK(read_file(path, text, sizeof text) > 0);
    CHECK(std::strstr(text, "MACHINE LOOP\n") != nullptr);
    char line[64];
    std::snprintf(line, sizeof line, "PRESET PERC/%s\n", star_name);
    CHECK(std::strstr(text, line) != nullptr);
    CHECK(std::strstr(text, "RECENT PERC\nRECENT HAT\nRECENT KICK\n") != nullptr);
    // Unstar: the file follows.
    send(*e, *st, *v, cmd(Cmd::FavMachine, 0, 0, 0, int(MachineId::Loop)));
    CHECK(v->machine_fav == 0);
    st->poll(*e);
    read_file(path, text, sizeof text);
    CHECK(std::strstr(text, "MACHINE LOOP") == nullptr);
    // A line a newer build wrote survives a start and a write.
    {
        FILE* f = std::fopen(path, "ab");
        std::fputs("MACHINE VENDOR.FUZZ\n", f);
        std::fclose(f);
    }
    Engine* e2 = make_engine(true);
    Storage* st2 = new Storage;
    CHECK(st2->init(dir));
    st2->startup(*e2, false, false);
    CHECK(fav_preset(e2->favourites_now(), int(MachineId::Perc), star_name));
    CHECK(e2->favourites_now().recent[0] == uint8_t(MachineId::Perc));
    e2->command(cmd(Cmd::FavMachine, 0, 0, 0, int(MachineId::Hat)));
    run_blocks(*e2, 2);
    st2->poll(*e2);
    read_file(path, text, sizeof text);
    CHECK(std::strstr(text, "MACHINE HAT\n") && std::strstr(text, "MACHINE VENDOR.FUZZ\n"));

    CHECK(g_allocs == 0);
    delete st2;
    delete e2;
    delete v;
    delete st;
    delete e;
    char rm[600];
    std::snprintf(rm, sizeof rm, "rm -rf %s", dir);
    CHECK(std::system(rm) == 0);
}

}  // namespace

// The search's index: every factory preset of every machine, in machine then factory order.
void test_preset_index() {
    PresetIndex* x = new PresetIndex;
    CHECK(preset_index_build(*x));
    int total = 0;
    for (int m = 0; m < kMachineCount; m++) total += factory_preset_count(MachineId(m));
    CHECK(x->generation == 1 && x->count == total && total <= kPresetIndexMax);
    int loops = 0, last_m = 0;
    for (int i = 0; i < x->count; i++) {
        const PresetIndexEntry& e = x->e[i];
        CHECK(e.machine >= last_m);
        last_m = e.machine;
        CHECK(std::strcmp(e.name, factory_preset_name(MachineId(e.machine), e.index)) == 0);
        loops += e.machine == uint8_t(MachineId::Loop);
    }
    CHECK(loops == factory_preset_count(MachineId::Loop) && loops > 0);
    MachineCatalog* c = new MachineCatalog;
    machine_catalog(*c);
    machine_catalog_presets(*c);
    CHECK(c->entries[int(MachineId::PolyWerk)].presets == factory_preset_count(MachineId::PolyWerk));
    CHECK(c->entries[int(MachineId::Loop)].presets == 10);
    CHECK((c->entries[int(MachineId::Loop)].flags & kMachOneSample) && !(c->entries[int(MachineId::Sampler)].flags & kMachOneSample));
    delete c;
    delete x;
}

int main() {
    test_preset_index();
    test_favourites_text();
    test_browse_machine();
    return finish("test_engine_browser");
}
