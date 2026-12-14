// Group buses (docs/concept/25-effects.md §10, FX11): Cmd::GroupSet assigns tracks to a bus and sets
// its fader and mute; FxSet kFxTgtGroup1 / 2 edit the inserts of the selected track's group; the
// mixer sums a group's tracks, runs the inserts on the sum, applies the fader and adds to the mix;
// a project without groups renders as before; the file keeps them (v13, GRPS) only when used.
#include <cmath>
#include <cstring>

#include "ipc/fx_panel.hpp"
#include "machines/buses.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

uint8_t* g_buf = new uint8_t[kProjectFileMax];
uint8_t* g_buf2 = new uint8_t[kProjectFileMax];
EngineView* g_view = new EngineView;

bool has_chunk(const uint8_t* b, size_t n, const char* tag) {
    for (size_t i = 12; i + 8 <= n;) {
        if (std::memcmp(b + i, tag, 4) == 0) return true;
        const uint32_t len = uint32_t(b[i + 4]) | uint32_t(b[i + 5]) << 8 | uint32_t(b[i + 6]) << 16 | uint32_t(b[i + 7]) << 24;
        i += 8 + len;
    }
    return false;
}

Command assign(int track, int group, int turn = 0) { return cmd(Cmd::GroupSet, track, 0, kGrpAssign, group, turn); }
Command level(int group, int a, int b = 0, float f = 0.f) { return cmd(Cmd::GroupSet, group, 0, kGrpLevel, a, b, f); }
Command mute(int group, int a) { return cmd(Cmd::GroupSet, group, 0, kGrpMute, a); }

void test_commands() {
    Engine* e = make_engine(true);
    const Project& p = e->project();
    CHECK(p.group[0].level == kGroupUnity && p.track_group[4] == 0);
    e->command(assign(4, 2));
    CHECK(p.track_group[4] == 2);
    e->command(assign(4, 1, 1));      // a turn up from G2: G3
    CHECK(p.track_group[4] == 3);
    e->command(assign(4, -1, 1));
    e->command(assign(4, -1, 1));
    e->command(assign(4, -1, 1));
    e->command(assign(4, -1, 1));
    CHECK(p.track_group[4] == 0);     // clamped at none
    e->command(assign(4, 9));
    CHECK(p.track_group[4] == kGroups);
    e->command(assign(60, 1));        // past the track count: nothing
    CHECK(p.track_group[60] == 0);
    // Fader: a byte, a turn.
    e->command(level(1, 64));
    CHECK(p.group[1].level == 64);
    e->command(level(1, 1, 2, 0.1f));
    CHECK(p.group[1].level == 64 + 13);
    e->command(level(1, -1, 2, 0.f));
    CHECK(p.group[1].level == 64 + 12);
    e->command(level(1, 500));
    CHECK(p.group[1].level == 127);
    e->command(mute(2, 2));
    CHECK(p.group[2].mute == 1);
    e->command(mute(2, 2));
    CHECK(p.group[2].mute == 0);
    e->command(mute(7, 1));           // no such group
    // The fader's law: unity at 100, +6 dB at 127, a square under unity.
    CHECK(std::fabs(group_gain(kGroupUnity) - 1.0f) < 1e-6f && std::fabs(group_gain(127) - 2.0f) < 1e-6f);
    CHECK(group_gain(0) == 0.0f && std::fabs(group_gain(50) - 0.25f) < 1e-6f);

    // Inserts: the selected track's group; none when the track has no group.
    e->command(cmd(Cmd::SelectTrack, 5));
    e->command(cmd(Cmd::FxSet, 5, int(mach::FxField::type), kFxTgtGroup1, int(mach::FxType::digital), 0));
    CHECK(p.group[0].fx[0].type == 0 && p.group[1].fx[0].type == 0);   // track 5 has no group
    e->command(assign(5, 2));
    e->command(cmd(Cmd::FxSet, 5, int(mach::FxField::type), kFxTgtGroup1, int(mach::FxType::digital), 0));
    e->command(cmd(Cmd::FxSet, 5, int(mach::FxField::type), kFxTgtGroup2, int(mach::FxType::drive), 0));
    CHECK(p.group[1].fx[0].type == uint8_t(mach::FxType::digital));
    CHECK(p.group[1].fx[1].type == uint8_t(mach::FxType::drive));
    CHECK(p.group[0].fx[0].type == 0);
    // The view: the group of the selected track, its inserts as panel slots 8 and 9.
    e->build_view(*g_view);
    const EngineView& v = *g_view;
    CHECK(v.group_of[5] == 2 && v.group_edit == 2 && v.group_level[1] == 127);
    CHECK(v.group_fx_type[0] == uint8_t(mach::FxType::digital));
    CHECK(fx_type_at(v, kFxPanelGroup1 + 1) == int(mach::FxType::drive));
    // Every group's inserts reach the screen (the GROUPS page shows all four): G2's types, G1's none.
    CHECK(v.group_ins_type[1][0] == uint8_t(mach::FxType::digital) && v.group_ins_type[1][1] == uint8_t(mach::FxType::drive));
    CHECK(v.group_ins_type[0][0] == 0 && v.group_ins_type[0][1] == 0);
    CHECK(std::strcmp(fx_knob_at(v, kFxPanelGroup1, 0).name, "TYPE") == 0);
    CHECK(std::strcmp(fx_knob_at(v, kFxPanelGroup1, 7).name, "MIX") == 0);
    CHECK(std::strcmp(v.group_level_text[1], "+6.0dB") == 0 && std::strcmp(v.group_level_text[0], "+0.0dB") == 0);
    e->command(cmd(Cmd::SelectTrack, 6));   // ungrouped: the slots answer NO GROUP
    e->build_view(*g_view);
    CHECK(v.group_edit == 0 && std::strcmp(fx_knob_at(v, kFxPanelGroup1, 0).text, "NO GROUP") == 0);
    delete e;
}

// RMS and the largest difference over `blocks` blocks of two engines.
struct Cmp { float rms_a = 0, rms_b = 0, diff = 0; };
Cmp compare(Engine& a, Engine& b, int blocks) {
    static float oa[2 * Engine::kBlock], ob[2 * Engine::kBlock];
    Cmp c;
    double sa = 0, sb = 0;
    long n = 0;
    for (int i = 0; i < blocks; i++) {
        a.render(oa, Engine::kBlock);
        b.render(ob, Engine::kBlock);
        for (int k = 0; k < 2 * Engine::kBlock; k++) {
            sa += double(oa[k]) * oa[k];
            sb += double(ob[k]) * ob[k];
            c.diff = std::fmax(c.diff, std::fabs(oa[k] - ob[k]));
            n++;
        }
    }
    c.rms_a = float(std::sqrt(sa / double(n)));
    c.rms_b = float(std::sqrt(sb / double(n)));
    return c;
}

Engine* playing() {
    Engine* e = make_engine(true);
    e->command(cmd(Cmd::PlayFromTop));
    return e;
}

// Tracks 4-6 (the factory set's melodic ones) in a group at unity with no insert sound as they did
// in the mix; the fader and the mute scale what they add; an insert changes it.
void test_render() {
    Engine* a = playing();
    Engine* b = playing();
    for (int t = 4; t < 7; t++) b->command(assign(t, 1));
    run_blocks(*a, 1500);   // past the first bars, in step
    run_blocks(*b, 1500);
    Cmp c = compare(*a, *b, 400);
    std::printf("  group at unity against the mix: max diff %.2e, rms %.4f / %.4f\n", double(c.diff), double(c.rms_a), double(c.rms_b));
    CHECK(c.diff < 1e-3f && c.rms_a > 0.01f);
    // The mute: the group's dry sound is gone (their sends are not), so the mix is quieter.
    b->command(mute(0, 1));
    run_blocks(*a, 20);
    run_blocks(*b, 20);
    c = compare(*a, *b, 400);
    std::printf("  group muted: rms %.4f against %.4f\n", double(c.rms_b), double(c.rms_a));
    CHECK(c.rms_b < c.rms_a * 0.9f);
    b->command(mute(0, 0));
    run_blocks(*a, 20);
    run_blocks(*b, 20);
    run_blocks(*a, 800);   // the master's glue and limiter settle
    run_blocks(*b, 800);
    c = compare(*a, *b, 200);
    std::printf("  unmuted again: max diff %.2e\n", double(c.diff));
    CHECK(c.diff < 1e-3f);   // unmuted: back
    // An insert on the group: DRIVE changes the sum, the mixer runs it.
    b->command(cmd(Cmd::SelectTrack, 4));
    b->command(cmd(Cmd::FxSet, 4, int(mach::FxField::type), kFxTgtGroup1, int(mach::FxType::drive), 0));
    run_blocks(*a, 4);
    run_blocks(*b, 4);
    CHECK(b->mixer().group_fx(0, 0).on());
    c = compare(*a, *b, 400);
    std::printf("  group insert DRIVE: max diff %.3f\n", double(c.diff));
    CHECK(c.diff > 0.01f);
    // Ungrouped again: back to the mix, the insert unused.
    for (int t = 4; t < 7; t++) b->command(assign(t, 0));
    b->command(cmd(Cmd::FxSet, 4, int(mach::FxField::type), kFxTgtGroup1, 0, 0));   // none now: refused
    run_blocks(*a, 800);
    run_blocks(*b, 800);
    c = compare(*a, *b, 200);
    std::printf("  ungrouped again: max diff %.2e\n", double(c.diff));
    CHECK(c.diff < 1e-3f);
    delete a;
    delete b;
}

// A project that uses no group renders byte for byte as one in which the buses are never touched.
void test_unused_is_exact() {
    Engine* a = playing();
    Engine* b = playing();
    b->command(level(2, 40));   // a fader moved on a bus nothing feeds: nothing heard
    b->command(mute(3, 1));
    const Cmp c = compare(*a, *b, 600);
    CHECK(c.diff == 0.0f && c.rms_a > 0.0f);
    delete a;
    delete b;
}

void test_file() {
    Project* a = new Project;
    Project* b = new Project;
    factory_project(*a);
    size_t n = project_write(*a, g_buf, kProjectFileMax);
    CHECK(n > 0 && !has_chunk(g_buf, n, "GRPS"));   // unused: a file as before
    CHECK(g_buf[8] == kProjectFileVersion && kProjectFileVersion >= 13);
    a->track_group[3] = 2;
    a->track_group[5] = 4;
    a->group[1].level = 60;
    a->group[1].mute = 1;
    mach::fx_slot_set_type(a->group[3].fx[1], mach::FxType::chorus);
    n = project_write(*a, g_buf, kProjectFileMax);
    CHECK(n > 0 && has_chunk(g_buf, n, "GRPS"));
    ProjectReadNotes notes{};
    CHECK(project_read(*b, g_buf, n, &notes));
    CHECK(b->track_group[3] == 2 && b->track_group[5] == 4 && b->track_group[4] == 0);
    CHECK(b->group[1].level == 60 && b->group[1].mute == 1 && b->group[0].level == kGroupUnity);
    CHECK(b->group[3].fx[1] == a->group[3].fx[1] && b->group[3].fx[0].type == 0);
    const size_t n2 = project_write(*b, g_buf2, kProjectFileMax);
    CHECK(n2 == n && std::memcmp(g_buf, g_buf2, n) == 0);
    // A group's level alone (no track in it) is kept too.
    factory_project(*a);
    a->group[2].level = 30;
    n = project_write(*a, g_buf, kProjectFileMax);
    CHECK(has_chunk(g_buf, n, "GRPS") && project_read(*b, g_buf, n) && b->group[2].level == 30);
    // A file without GRPS (an older KERN) reads at unity, nothing grouped.
    factory_project(*a);
    n = project_write(*a, g_buf, kProjectFileMax);
    b->group[0].level = 3;
    b->track_group[0] = 1;
    CHECK(project_read(*b, g_buf, n) && b->group[0].level == kGroupUnity && b->track_group[0] == 0);
    delete a;
    delete b;
}

}  // namespace

int main() {
    test_commands();
    test_render();
    test_unused_is_exact();
    test_file();
    return finish("test_engine_groups");
}
