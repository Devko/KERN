// The effect slots in the engine (docs/concept/25-effects.md, FX1): Cmd::FxSet edits a track's
// INSERT 1 / 2, RETURN D, the master's two slots and a track's SEND D; the mixer runs what the
// project holds; the file keeps it (v11: FXTR, FXKT, FXPR), a project without slots writes none of
// them, a type this build lacks loads OFF and is counted; a kit change swaps the inserts with the
// rest of the sound.
#include <cmath>
#include <cstring>

#include "core/song.hpp"
#include "machines/buses.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

uint8_t* g_buf = new uint8_t[kProjectFileMax];
uint8_t* g_buf2 = new uint8_t[kProjectFileMax];

bool has_chunk(const uint8_t* b, size_t n, const char* tag) {
    for (size_t i = 12; i + 8 <= n;) {
        if (std::memcmp(b + i, tag, 4) == 0) return true;
        const uint32_t len = uint32_t(b[i + 4]) | uint32_t(b[i + 5]) << 8 | uint32_t(b[i + 6]) << 16 | uint32_t(b[i + 7]) << 24;
        i += 8 + len;
    }
    return false;
}

Command fx(int track, int target, int field, int a, int b = 0) {
    return cmd(Cmd::FxSet, track, field, target, a, b);
}

void test_commands() {
    Engine* e = make_engine(true);
    // TYPE by a turn: OFF -> DIGITAL, with its defaults.
    e->command(fx(0, kFxTgtInsert1, int(mach::FxField::type), 1, 1));
    const mach::FxSlot& s = e->project().tracks[0].fx[0];
    CHECK(s.type == uint8_t(mach::FxType::digital));
    CHECK(s.mix == mach::fx_desc(mach::FxType::digital).mix_def);
    // A parameter set, a turn, BYPASS toggled.
    e->command(fx(0, kFxTgtInsert1, int(mach::FxField::p0) + 1, 20));
    CHECK(s.p[1] == 20);
    e->command(fx(0, kFxTgtInsert1, int(mach::FxField::p0) + 1, 3, 1));
    CHECK(s.p[1] == 23);
    e->command(fx(0, kFxTgtInsert1, int(mach::FxField::bypass), 1, 1));
    CHECK(s.bypass == 1);
    // INSERT 2, RETURN D, the master's, SEND D.
    e->command(fx(1, kFxTgtInsert2, int(mach::FxField::type), int(mach::FxType::chorus)));
    CHECK(e->project().tracks[1].fx[1].type == uint8_t(mach::FxType::chorus));
    e->command(fx(0, kFxTgtReturnD, int(mach::FxField::type), int(mach::FxType::hall)));
    CHECK(e->project().fx_return[3].type == uint8_t(mach::FxType::hall));
    e->command(fx(0, kFxTgtMaster2, int(mach::FxField::type), int(mach::FxType::long_delay)));
    CHECK(e->project().fx_master[1].type == 0);   // LONG is not a master type
    e->command(fx(0, kFxTgtMaster2, int(mach::FxField::type), int(mach::FxType::chorus)));
    CHECK(e->project().fx_master[1].type == uint8_t(mach::FxType::chorus));
    // RETURN A-C (FX2): OFF is STOCK; a type replaces it; FEED and a stock bypass are kept.
    e->command(fx(0, kFxTgtReturnB, int(mach::FxField::type), int(mach::FxType::plate)));
    CHECK(e->project().fx_return[1].type == uint8_t(mach::FxType::plate));
    e->command(fx(0, kFxTgtReturnA, int(mach::FxField::feed), 50));
    CHECK(e->project().fx_return[0].feed == 50 && e->project().fx_return[0].type == 0);
    e->command(fx(0, kFxTgtReturnC, int(mach::FxField::bypass), 1, 1));
    CHECK(e->project().fx_return[2].bypass == 1);
    e->command(fx(0, kFxTgtReturnC, int(mach::FxField::bypass), 0));
    e->command(fx(2, kFxTgtSendD, 0, 90));
    CHECK(e->project().tracks[2].send_d == 90);
    e->command(fx(2, kFxTgtSendD, 0, 100, 1));
    CHECK(e->project().tracks[2].send_d == 127);
    // A track past the project's count is not edited.
    e->command(fx(60, kFxTgtInsert1, int(mach::FxField::type), 1, 1));
    CHECK(e->project().tracks[60].fx[0].type == 0);

    // The mixer runs what the project holds, from the next block.
    run_blocks(*e, 2);
    CHECK(!e->mixer().insert(0, 0).on());   // bypassed
    CHECK(e->mixer().insert(1, 1).on());
    CHECK(e->mixer().return_d().on());
    CHECK(e->mixer().return_slot(1).on());    // PLATE on B
    CHECK(!e->mixer().return_slot(0).on());   // A STOCK: no slot engine
    CHECK(e->mixer().master_fx(1).on());
    e->command(fx(0, kFxTgtInsert1, int(mach::FxField::bypass), 0));
    run_blocks(*e, 1);
    CHECK(e->mixer().insert(0, 0).on());
    delete e;
}

// The factory set with every slot OFF renders as before; with a delay on track 1's insert and
// RETURN D fed, the output differs.
void test_render() {
    Engine* a = make_engine(true);
    Engine* b = make_engine(true);
    a->command(cmd(Cmd::PlayFromTop));
    b->command(cmd(Cmd::PlayFromTop));
    static float oa[2 * Engine::kBlock], ob[2 * Engine::kBlock];
    bool same = true;
    for (int i = 0; i < 300; i++) {
        a->render(oa, Engine::kBlock);
        b->render(ob, Engine::kBlock);
        same = same && std::memcmp(oa, ob, sizeof oa) == 0;
    }
    CHECK(same);
    b->command(fx(0, kFxTgtInsert1, int(mach::FxField::type), int(mach::FxType::digital)));
    b->command(fx(0, kFxTgtReturnD, int(mach::FxField::type), int(mach::FxType::hall)));
    b->command(fx(1, kFxTgtSendD, 0, 127));
    float diff = 0.0f;
    for (int i = 0; i < 600; i++) {
        a->render(oa, Engine::kBlock);
        b->render(ob, Engine::kBlock);
        for (int k = 0; k < 2 * Engine::kBlock; k++) diff = std::fmax(diff, std::fabs(oa[k] - ob[k]));
    }
    std::printf("  insert + RETURN D against none: max diff %.3f\n", double(diff));
    CHECK(diff > 0.01f);
    delete a;
    delete b;
}

void test_file() {
    Project* a = new Project;
    Project* b = new Project;
    factory_project(*a);
    // No slot anywhere: no FX chunk.
    size_t n = project_write(*a, g_buf, kProjectFileMax);
    CHECK(n > 0 && !has_chunk(g_buf, n, "FXTR") && !has_chunk(g_buf, n, "FXPR") && !has_chunk(g_buf, n, "FXKT"));
    CHECK(g_buf[8] == kProjectFileVersion && kProjectFileVersion >= 11);

    mach::fx_slot_set_type(a->tracks[0].fx[0], mach::FxType::digital);
    a->tracks[0].fx[0].p[0] = 33;
    a->tracks[0].fx[0].bypass = 1;
    mach::fx_slot_set_type(a->tracks[3].fx[1], mach::FxType::long_delay);
    a->tracks[5].send_d = 77;
    mach::fx_slot_set_type(a->fx_return[3], mach::FxType::hall);
    a->fx_return[3].mix = 99;
    mach::fx_slot_set_type(a->fx_return[1], mach::FxType::space);
    a->fx_return[1].feed = 40;
    a->fx_return[0].feed = 20;     // STOCK A feeding B
    a->fx_return[2].bypass = 1;    // STOCK C switched off
    mach::fx_slot_set_type(a->fx_master[0], mach::FxType::chorus);
    n = project_write(*a, g_buf, kProjectFileMax);
    CHECK(n > 0 && has_chunk(g_buf, n, "FXTR") && has_chunk(g_buf, n, "FXPR"));
    ProjectReadNotes notes{};
    CHECK(project_read(*b, g_buf, n, &notes));
    CHECK(notes.fx_missing == 0);
    for (int t = 0; t < kMaxTracks; t++) {
        CHECK(b->tracks[t].send_d == a->tracks[t].send_d);
        for (int k = 0; k < kTrackInserts; k++) CHECK(b->tracks[t].fx[k] == a->tracks[t].fx[k]);
    }
    for (int k = 0; k < Project::kFxReturns; k++) CHECK(b->fx_return[k] == a->fx_return[k]);
    CHECK(b->fx_master[0] == a->fx_master[0] && b->fx_master[1] == a->fx_master[1]);
    const size_t n2 = project_write(*b, g_buf2, kProjectFileMax);
    CHECK(n2 == n && std::memcmp(g_buf, g_buf2, n) == 0);   // round trip, byte for byte

    // A type this build does not know (a later KERN's): OFF, counted. "digital" -> "digitam".
    for (size_t i = 12; i + 7 < n; i++)
        if (std::memcmp(g_buf + i, "digital", 7) == 0) g_buf[i + 6] = 'm';
    CHECK(project_read(*b, g_buf, n, &notes));
    CHECK(notes.fx_missing == 1);
    CHECK(b->tracks[0].fx[0].type == 0);
    CHECK(b->tracks[3].fx[1].type == uint8_t(mach::FxType::long_delay));
    delete a;
    delete b;
}

// A kit holds its tracks' inserts: a second kit with another insert on track 1 swaps it in at the
// kit change, and the file keeps both (FXKT for the kit not live).
void test_kits() {
    Project* a = new Project;
    Project* b = new Project;
    factory_project(*a);
    mach::fx_slot_set_type(a->tracks[0].fx[0], mach::FxType::digital);
    kit_assign(*a, 1, 1);   // bank B plays kit 2, a copy of kit 1's sound
    CHECK(kit_track(*a, 1, 0).fx[0].type == uint8_t(mach::FxType::digital));
    mach::fx_slot_set_type(kit_track(*a, 1, 0).fx[0], mach::FxType::chorus);
    mach::fx_slot_set_type(kit_track(*a, 1, 2).fx[1], mach::FxType::hall);
    const size_t n = project_write(*a, g_buf, kProjectFileMax);
    CHECK(n > 0 && has_chunk(g_buf, n, "FXKT"));
    CHECK(project_read(*b, g_buf, n));
    CHECK(b->tracks[0].fx[0].type == uint8_t(mach::FxType::digital));
    CHECK(kit_track(*b, 1, 0).fx[0].type == uint8_t(mach::FxType::chorus));
    CHECK(kit_track(*b, 1, 2).fx[1].type == uint8_t(mach::FxType::hall));
    CHECK(kit_track(*b, 1, 2).fx[0].type == 0);   // not the live track's
    kit_switch(*b, 1, b->track_count);
    CHECK(b->tracks[0].fx[0].type == uint8_t(mach::FxType::chorus));
    CHECK(b->tracks[2].fx[1].type == uint8_t(mach::FxType::hall));
    delete a;
    delete b;
}

}  // namespace

int main() {
    test_commands();
    test_render();
    test_file();
    test_kits();
    return finish("test_engine_fx");
}
