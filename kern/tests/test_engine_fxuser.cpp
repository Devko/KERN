// FX7b (docs/concept/40-effects-backlog.md §4; engine/fx_user_store.hpp, engine/fx_user.cpp): the user effect
// presets, .kfx files under Presets/FX/<TYPE>/. The engine saves a slot (Cmd::FxUser), lists them (the
// library copy, EngineView fx_user_n / fx_user_gen), loads one with Cmd::FxPreset (a = the combined list's
// index, factory first), deletes one to Trash, and refuses what the list no longer holds. The card's side
// runs on a temp directory with the storage thread's turn between blocks; the audio thread allocates nothing.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <new>
#include <sys/stat.h>
#include <unistd.h>

#include "core/fx_presets.hpp"
#include "core/presets.hpp"
#include "engine/storage.hpp"
#include "engine_check.hpp"

namespace {
bool g_forbid = false;
int g_allocs = 0;
}  // namespace

#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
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
using mach::FxType;

namespace {

bool exists(const char* path) {
    struct stat st;
    return ::stat(path, &st) == 0;
}

int count_files(const char* dir) {
    int n = 0;
    if (DIR* d = ::opendir(dir)) {
        while (const dirent* e = ::readdir(d))
            if (e->d_name[0] != '.') n++;
        ::closedir(d);
    }
    return n;
}

void settle(Engine& e, Storage& st, EngineView& v) {
    for (int k = 0; k < 4; k++) {
        g_forbid = true;
        run_blocks(e, 1);
        g_forbid = false;
        while (st.preset_poll(e)) {}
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
    std::memcpy(buf, name, std::min<size_t>(std::strlen(name), kPresetNameLen - 1));
    for (int k = 0; k < 3; k++) {
        Command c = cmd(Cmd::PresetName, 0, 0, 0, k);
        std::memcpy(&c.b, buf + 8 * k, 4);
        std::memcpy(&c.f, buf + 8 * k + 4, 4);
        e.command(c);
    }
}

const mach::FxSlot& ins(Engine& e, int k) { return e.project().tracks[0].fx[k]; }

void test_user_presets() {
    char dir[] = "/tmp/kern-fxuser-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Engine* e = make_engine(false);
    Storage* st = new Storage;
    CHECK(st->init(dir));
    EngineView* v = new EngineView;
    settle(*e, *st, *v);   // the first scan: nothing on the card yet
    const int tape = int(FxType::tape);
    const int nf = fx_preset_count(FxType::tape);
    CHECK(v->fx_user_n[tape] == 0 && nf > 0);

    send(*e, *st, *v, cmd(Cmd::FxSet, 0, kFxFieldType, kFxTgtInsert1, tape, 0));
    send(*e, *st, *v, cmd(Cmd::FxSet, 0, kFxFieldP0 + 1, kFxTgtInsert1, 40, 0));   // FDBK an absolute byte
    send(*e, *st, *v, cmd(Cmd::FxSet, 0, kFxFieldMix, kFxTgtInsert1, 90, 0));   // MIX
    const mach::FxSlot mine = ins(*e, 0);
    CHECK(mine.type == tape);

    // SAVE (name by default "<TYPE> n"): the file, the library, the view, the match.
    send(*e, *st, *v, cmd(Cmd::FxUser, 0, kFxUserSave, kFxTgtInsert1, 0, 0));
    char path[400];
    std::snprintf(path, sizeof path, "%s/Presets/FX/%s", dir, mach::fx_desc(tape).key);
    CHECK(count_files(path) == 1);
    CHECK(v->fx_user_n[tape] == 1 && v->fx_user_gen != 0);
    CHECK(std::strncmp(v->toast, "Saved effect preset", 19) == 0);
    send(*e, *st, *v, cmd(Cmd::FxSet, 0, kFxFieldP0 + 1, kFxTgtInsert1, 0, 0));   // modified
    CHECK(ins(*e, 0).p[1] != mine.p[1] && v->fx_preset_cur[0] == -1);

    // Load it: bytes and MIX back, the match reads the combined index (factory presets first).
    const int32_t gen = int32_t(v->fx_user_gen);
    send(*e, *st, *v, cmd(Cmd::FxPreset, 0, 0, kFxTgtInsert1, nf, gen));
    CHECK(ins(*e, 0).type == tape && std::memcmp(ins(*e, 0).p, mine.p, sizeof mine.p) == 0 && ins(*e, 0).mix == mine.mix);
    CHECK(v->fx_preset_cur[0] == nf);
    // A load quoting an older list is refused and changes nothing.
    send(*e, *st, *v, cmd(Cmd::FxSet, 0, kFxFieldP0 + 1, kFxTgtInsert1, 0, 0));
    const mach::FxSlot before = ins(*e, 0);
    send(*e, *st, *v, cmd(Cmd::FxPreset, 0, 0, kFxTgtInsert1, nf, gen + 7));
    CHECK(ins(*e, 0) == before && std::strncmp(v->toast, "List changed", 12) == 0);
    send(*e, *st, *v, cmd(Cmd::FxPreset, 0, 0, kFxTgtInsert1, nf + 5, gen));   // past the list
    CHECK(ins(*e, 0) == before);
    // A factory preset still loads with any b.
    send(*e, *st, *v, cmd(Cmd::FxPreset, 0, 0, kFxTgtInsert1, 0, 0));
    CHECK(v->fx_preset_cur[0] == 0);

    // On a return the user preset leaves LEVEL alone (MIX is an insert's).
    send(*e, *st, *v, cmd(Cmd::FxSet, 0, kFxFieldType, kFxTgtReturnB, tape, 0));
    const uint8_t lvl = e->project().fx_return[1].mix;
    send(*e, *st, *v, cmd(Cmd::FxPreset, 0, 0, kFxTgtReturnB, nf, gen));
    CHECK(e->project().fx_return[1].mix == lvl && e->project().fx_return[1].p[1] == mine.p[1]);

    // Two more: the default names count up; a named one; an existing name needs OVERWRITE.
    send(*e, *st, *v, cmd(Cmd::FxUser, 0, kFxUserSave, kFxTgtInsert1, 0, 0));
    CHECK(v->fx_user_n[tape] == 2);
    send_name(*e, "DARK ECHO");
    send(*e, *st, *v, cmd(Cmd::FxUser, 0, kFxUserSave, kFxTgtInsert1, 1, 0));
    CHECK(v->fx_user_n[tape] == 3);
    send(*e, *st, *v, cmd(Cmd::FxUser, 0, kFxUserSave, kFxTgtInsert1, 1, 0));
    CHECK(v->fx_user_n[tape] == 3 && std::strncmp(v->toast, "An FX preset named", 18) == 0);
    send(*e, *st, *v, cmd(Cmd::FxUser, 0, kFxUserSave, kFxTgtInsert1, 1, 1));
    CHECK(v->fx_user_n[tape] == 3 && std::strncmp(v->toast, "Saved effect preset", 19) == 0);
    send_name(*e, "bad/name");
    send(*e, *st, *v, cmd(Cmd::FxUser, 0, kFxUserSave, kFxTgtInsert1, 1, 0));
    CHECK(v->fx_user_n[tape] == 3 && std::strncmp(v->toast, "Name not allowed", 16) == 0);
    send_name(*e, "A NAME OF MORE THAN SIXTEEN");
    send(*e, *st, *v, cmd(Cmd::FxUser, 0, kFxUserSave, kFxTgtInsert1, 1, 0));
    CHECK(v->fx_user_n[tape] == 3);

    // OFF has nothing to save; another type's folder is separate.
    send(*e, *st, *v, cmd(Cmd::FxUser, 0, kFxUserSave, kFxTgtInsert2, 0, 0));
    CHECK(std::strncmp(v->toast, "No effect to save", 17) == 0);
    send(*e, *st, *v, cmd(Cmd::FxSet, 0, kFxFieldType, kFxTgtInsert2, int(FxType::flanger), 0));
    send(*e, *st, *v, cmd(Cmd::FxUser, 0, kFxUserSave, kFxTgtInsert2, 0, 0));
    CHECK(v->fx_user_n[int(FxType::flanger)] == 1 && v->fx_user_n[tape] == 3);

    // The files are plain text the pure functions read.
    char file[640];
    std::snprintf(file, sizeof file, "%s/DARK ECHO.kfx", path);
    CHECK(exists(file));
    if (FILE* f = std::fopen(file, "rb")) {
        char text[512] = {};
        const size_t n = std::fread(text, 1, sizeof text - 1, f);
        std::fclose(f);
        mach::FxSlot s{};
        char name[kFxPresetNameLen];
        CHECK(fx_preset_parse(text, n, s, name) && s.type == tape && std::strcmp(name, "DARK ECHO") == 0);
    }

    // DELETE: to Trash (the file is moved, not erased), by index and generation; a stale one is refused.
    const uint32_t g2 = v->fx_user_gen;
    send(*e, *st, *v, cmd(Cmd::FxUser, 0, kFxUserDelete, kFxTgtInsert1, 0, int32_t(g2) + 3));
    CHECK(v->fx_user_n[tape] == 3 && std::strncmp(v->toast, "List changed", 12) == 0);
    send(*e, *st, *v, cmd(Cmd::FxUser, 0, kFxUserDelete, kFxTgtInsert1, 9, int32_t(g2)));
    CHECK(v->fx_user_n[tape] == 3);
    send(*e, *st, *v, cmd(Cmd::FxUser, 0, kFxUserDelete, kFxTgtInsert1, 0, int32_t(g2)));
    CHECK(v->fx_user_n[tape] == 2 && v->fx_user_gen != g2);
    CHECK(std::strstr(v->toast, "moved to Trash") != nullptr);
    char trash[400];
    std::snprintf(trash, sizeof trash, "%s/Trash/Presets/FX/%s", dir, mach::fx_desc(tape).key);
    CHECK(count_files(trash) == 1 && count_files(path) == 2);

    // The card is the truth: a file put there by hand appears with a rescan; a broken one does not.
    mach::FxSlot hand{};
    mach::fx_slot_set_type(hand, FxType::tape);
    hand.p[2] = 111;
    char text[512];
    const size_t n = fx_preset_write(hand, "BY HAND", text, sizeof text);
    CHECK(n > 0);
    std::snprintf(file, sizeof file, "%s/BY HAND.kfx", path);
    if (FILE* f = std::fopen(file, "wb")) {
        std::fwrite(text, 1, n, f);
        std::fclose(f);
    }
    std::snprintf(file, sizeof file, "%s/BROKEN.kfx", path);
    if (FILE* f = std::fopen(file, "wb")) {
        std::fputs("this is not a preset\n", f);
        std::fclose(f);
    }
    send(*e, *st, *v, cmd(Cmd::FxUser, 0, kFxUserRescan));
    CHECK(v->fx_user_n[tape] == 3);

    // A full type refuses a 17th; a delete makes room.
    for (int i = 3; i < kFxUserMax; i++) {
        char nm[24];
        std::snprintf(nm, sizeof nm, "FILL %d", i);
        send_name(*e, nm);
        send(*e, *st, *v, cmd(Cmd::FxUser, 0, kFxUserSave, kFxTgtInsert1, 1, 0));
    }
    CHECK(v->fx_user_n[tape] == kFxUserMax);
    send_name(*e, "ONE TOO MANY");
    send(*e, *st, *v, cmd(Cmd::FxUser, 0, kFxUserSave, kFxTgtInsert1, 1, 0));
    CHECK(v->fx_user_n[tape] == kFxUserMax && std::strstr(v->toast, "delete one first") != nullptr);

    CHECK(g_allocs == 0);
    delete v;
    delete st;
    delete e;
}

}  // namespace

int main() {
    test_user_presets();
    return finish("test_engine_fxuser");
}
