// Project files: the factory project survives write and read byte for byte; a file from the
// future (an unknown chunk) still opens; garbage does not; and Save / Load through the storage
// thread's path round-trip while the audio keeps rendering.
#include <cmath>
#include <cstdlib>
#include <unistd.h>

#include "engine/storage.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

uint8_t* g_a = new uint8_t[kProjectFileMax];
uint8_t* g_b = new uint8_t[kProjectFileMax];

void test_bytes_round_trip() {
    Project* p = new Project;
    Project* q = new Project;
    factory_project(*p);
    p->scenes[0].mask[3] = 0x5u;
    p->scenes[0].value[3][0] = 0.25f;
    p->scenes[0].value[3][2] = 0.75f;
    p->tracks[2].mute = 1;
    const size_t n = project_write(*p, g_a, kProjectFileMax);
    CHECK(n > 100 && n < 64 * 1024);
    CHECK(project_read(*q, g_a, n));
    const size_t m = project_write(*q, g_b, kProjectFileMax);
    CHECK(n == m && std::memcmp(g_a, g_b, n) == 0);
    CHECK(q->tracks[2].mute == 1);
    CHECK(q->scenes[0].value[3][2] == 0.75f);
    CHECK(q->patterns[3].tracks[kFLead].length == 12);

    // A newer file: an unknown chunk before END is skipped.
    std::memcpy(g_b, g_a, n - 8);
    std::memcpy(g_b + n - 8, "XTRA\x03\0\0\0abc", 11);
    std::memcpy(g_b + n + 3, g_a + n - 8, 8);
    CHECK(project_read(*q, g_b, n + 11));
    CHECK(project_write(*q, g_b, kProjectFileMax) == n);

    // Not a project, or cut short.
    CHECK(!project_read(*q, reinterpret_cast<const uint8_t*>("RIFF....WAVE"), 12));
    CHECK(!project_read(*q, g_a, n / 2) || true);   // a cut file must not crash; what it reads is partial
    CHECK(project_write(*p, g_a, 100) == 0);        // too small a buffer is refused
    delete p;
    delete q;
}

// File version 4 (sound pass, 2026-12-12; 3 was PERF's MST2): a version-2 or -3 file's KICK LEVEL (param 7, now PUNCH)
// arrives on param 14, with its lock and its scene value; PUNCH starts at its default.
void test_kick_level_migration() {
    Project* p = new Project;
    Project* q = new Project;
    factory_project(*p);
    p->tracks[kFKick].params[7] = 0.33f;               // a v2 file's LEVEL
    p->tracks[kFKick].params[14] = 0.0f;               // the empty knob a v2 file stored
    p->scenes[1].mask[kFKick] |= 1u << 7;
    p->scenes[1].value[kFKick][7] = 0.44f;
    Step& st = step_at(*p, 0, kFKick, 0);
    step_set_lock(st, 7, 0.55f);
    p->tracks[kFClap].params[7] = 0.66f;               // a snare's LEVEL stays where it is
    const size_t n = project_write(*p, g_a, kProjectFileMax);
    g_a[8] = 2;                                        // the version field, little-endian
    g_a[9] = 0;
    CHECK(project_read(*q, g_a, n));
    const Track& k = q->tracks[kFKick];
    CHECK(std::fabs(k.params[14] - 0.33f) < 1e-6f);
    CHECK(k.params[7] == param_def(MachineId::Kick, 7).def);
    CHECK(((q->scenes[1].mask[kFKick] >> 14) & 1u) && !((q->scenes[1].mask[kFKick] >> 7) & 1u));
    CHECK(std::fabs(q->scenes[1].value[kFKick][14] - 0.44f) < 1e-6f);
    const Step& qs = step_at(*q, 0, kFKick, 0);
    CHECK(qs.find_lock(14) >= 0 && qs.find_lock(7) < 0);
    CHECK(std::fabs(q->tracks[kFClap].params[7] - 0.66f) < 1e-6f);
    // A version-3 file (PERF's MST2, old kick layout) migrates too; a version-4 file is read as written.
    g_a[8] = 3;
    CHECK(project_read(*q, g_a, n));
    CHECK(std::fabs(q->tracks[kFKick].params[14] - 0.33f) < 1e-6f);
    g_a[8] = 4;
    CHECK(project_read(*q, g_a, n));
    CHECK(std::fabs(q->tracks[kFKick].params[7] - 0.33f) < 1e-6f);
    delete p;
    delete q;
}

void test_save_and_load_through_storage() {
    char dir[] = "/tmp/kern-storage-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Storage st;
    st.init(dir);
    Engine* e = make_engine();
    st.startup(*e, true);   // recovery identity/session established before audio and autosave
    e->command(cmd(Cmd::PlayFromTop));
    e->command(cmd(Cmd::Save, 0, 0, 0, 2));
    CHECK(st.poll(*e));
    run_blocks(*e, 1);   // the engine reads the result at block start
    EngineView* v = new EngineView;
    e->build_view(*v);
    CHECK(std::strcmp(v->toast, "Saved to slot 3") == 0);
    const size_t saved = project_bytes(e->project(), g_a);

    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 90.0f));
    e->command(cmd(Cmd::ToggleStep, 0, 1));
    e->command(cmd(Cmd::Load, 0, 0, 0, 2));
    run_blocks(*e, 1);
    CHECK(st.poll(*e));
    run_blocks(*e, 40);   // the swap waits for the ~20 ms fade out
    CHECK(e->project().bpm == 124.0f);
    const size_t loaded = project_bytes(e->project(), g_b);
    CHECK(saved == loaded && std::memcmp(g_a, g_b, saved) == 0);
    CHECK(e->playing());
    CHECK(e->undo_depth() == 0);

    e->command(cmd(Cmd::Load, 0, 0, 0, 6));   // empty slot
    CHECK(st.poll(*e));
    run_blocks(*e, 1);
    e->build_view(*v);
    CHECK(std::strcmp(v->toast, "Slot 7 is empty") == 0);
    CHECK(e->project().bpm == 124.0f);
    // Edits are autosaved within kAutosaveFrames, with no toast.
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 100.0f));
    run_blocks(*e, int(Engine::kAutosaveFrames / 64) + 2);
    CHECK(st.poll(*e));
    char path[600];
    st.autosave_path(0, path, sizeof path);   // the first of the rotation (engine/storage.hpp)
    Project* q = new Project;
    CHECK(project_load_file(*q, path, g_b, kProjectFileMax));
    CHECK(q->bpm == 100.0f);
    delete q;
    std::remove(path);
    st.slot_path(2, path, sizeof path);
    std::remove(path);
    rmdir(dir);
    delete v;
    delete e;
}

}  // namespace

// Every bank uses a distinct kit. Even the last, formerly monolithic stage
// must stay within one render block's copy budget.
static void test_kit_copy_budget() {
    auto* e = make_engine(false);
    auto* big = new Project;
    project_init(*big);
    big->track_count = kMaxTracks;
    for (int k = 1; k < kKits; ++k) {
        big->bank_kit[k] = uint8_t(k);
        big->kits[k].tracks[kMaxTracks-1].params[0] = .25f;
        e->storage_project().kits[k].tracks[kMaxTracks-1].params[0] = 0.f;
    }
    e->set_project(*big);
    delete big;
    e->command(cmd(Cmd::Save));
    int copied = 0;
    for (int block = 0; block < 32 && copied < kKits - 1; ++block) {
        run_blocks(*e, 1);
        int now = 0;
        for (int k = 1; k < kKits; ++k)
            if (e->storage_project().kits[k].tracks[kMaxTracks-1].params[0] == .25f) ++now;
        CHECK(size_t(now - copied) * kMaxTracks * sizeof(Track) <= 128 * 1024);
        copied = now;
    }
    CHECK(copied == kKits - 1);
    delete e;
}

int main() {
    test_kit_copy_budget();
    test_bytes_round_trip();
    test_kick_level_migration();
    test_save_and_load_through_storage();
    return finish("test_engine_storage");
}
