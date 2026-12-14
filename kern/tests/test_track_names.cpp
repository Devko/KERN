// Track names (docs/concept/24-track-names.md): an empty project's tracks show T1..T8, an unnamed
// track shows its preset's name, a machine change takes it back to its number, Cmd::SetTrackName
// names and clears, the file keeps the user's name, and a file before version 10 loses the old
// "<machine> <n>" default names.
#include "engine_check.hpp"
#include "core/presets.hpp"

using namespace kern;
using namespace kern::test;

namespace {

EngineView* g_v = new EngineView;

const char* shown(Engine& e, int t) {
    run_blocks(e, 1);
    e.build_view(*g_v);
    return g_v->tracks[t].name;
}

void test_shown_name() {
    Track t;
    track_init(t, MachineId::Kick, 0);
    char n[kNameLen];
    track_shown_name(t, 0, n);
    CHECK(std::strcmp(n, "T1") == 0);
    track_shown_name(t, 63, n);
    CHECK(std::strcmp(n, "T64") == 0);
    std::snprintf(t.preset, sizeof t.preset, "%s", "DEEP SUB BASS 2");   // cut to 11, no trailing space
    track_shown_name(t, 0, n);
    CHECK(std::strcmp(n, "DEEP SUB BA") == 0);
    std::snprintf(t.preset, sizeof t.preset, "%s", "FAT SAW BASS");      // the cut lands after a word
    track_shown_name(t, 0, n);
    CHECK(std::strcmp(n, "FAT SAW BAS") == 0);
    std::snprintf(t.preset, sizeof t.preset, "%s", "DUB CHORD X");
    track_shown_name(t, 0, n);
    CHECK(std::strcmp(n, "DUB CHORD X") == 0);
    track_set_name(t, "  my bass  ");
    CHECK(std::strcmp(t.name, "MY BASS") == 0);
    track_shown_name(t, 0, n);
    CHECK(std::strcmp(n, "MY BASS") == 0);
    track_set_name(t, "twelve chars");   // 11 kept
    CHECK(std::strcmp(t.name, "TWELVE CHAR") == 0);
    track_set_name(t, "   ");
    CHECK(t.name[0] == 0);
    track_set_machine(t, MachineId::Va);   // the preset goes with the machine
    track_shown_name(t, 4, n);
    CHECK(std::strcmp(n, "T5") == 0);

    CHECK(track_name_was_default("KICK 1", 0));
    CHECK(track_name_was_default("VA POLY 6", 5));
    CHECK(track_name_was_default("SNARE 2", 1));
    CHECK(!track_name_was_default("SNARE 2", 2));   // another track's number: the user's
    CHECK(!track_name_was_default("KICK", 0));      // the factory project's names stay
    CHECK(!track_name_was_default("BASS 1", 0));
}

void test_command_encoding() {
    const char* names[] = {"", "A", "BASS", "ACID BASS 1", "12345678901"};
    for (const char* nm : names) {
        const Command c = track_name_command(7, nm);
        CHECK(c.type == Cmd::SetTrackName && c.track == 7);
        char back[kNameLen];
        track_name_of(c, back);
        CHECK(std::strcmp(back, nm) == 0);
    }
}

void test_engine() {
    Engine* e = make_engine(false);   // an empty project
    for (int t = 0; t < kBankTracks; t++) {
        char want[8];
        std::snprintf(want, sizeof want, "T%d", t + 1);
        CHECK(std::strcmp(shown(*e, t), want) == 0);
        CHECK(g_v->tracks[t].named == 0);
    }
    e->command(cmd(Cmd::AddBank));
    CHECK(std::strcmp(shown(*e, 8), "T9") == 0);
    e->command(track_name_command(40, "NOPE"));   // past track_count: ignored
    CHECK(e->project().tracks[40].name[0] == 0);
    delete e;

    // A preset on an unnamed track: its name shows; another machine: the number again.
    Project* p = new Project;
    project_init(*p);
    Preset pr{};
    pr.machine = uint8_t(MachineId::Va);
    std::snprintf(pr.name, sizeof pr.name, "%s", "ACID BASS");
    track_set_machine(p->tracks[0], MachineId::Va);
    CHECK(preset_apply(pr, p->tracks[0]));
    e = new Engine;
    e->init(44100.0f);
    e->set_project(*p);
    CHECK(std::strcmp(shown(*e, 0), "ACID BASS") == 0);
    CHECK(g_v->tracks[0].named == 0);
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Kick)));
    CHECK(std::strcmp(shown(*e, 0), "T1") == 0);

    // Named by command: kept over a machine change; "" clears it.
    e->command(track_name_command(0, "Bass line"));
    CHECK(std::strcmp(shown(*e, 0), "BASS LINE") == 0);
    CHECK(g_v->tracks[0].named == 1);
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Va)));
    CHECK(std::strcmp(shown(*e, 0), "BASS LINE") == 0);
    e->command(track_name_command(0, ""));
    CHECK(std::strcmp(shown(*e, 0), "T1") == 0);
    CHECK(g_v->tracks[0].named == 0);
    delete e;
    delete p;

    // The factory project keeps its names.
    Engine* f = make_engine(true);
    CHECK(std::strcmp(shown(*f, 0), "KICK") == 0);
    CHECK(g_v->tracks[0].named == 1);
    delete f;
}

void test_file() {
    Project* p = new Project;
    project_init(*p);
    track_set_name(p->tracks[2], "SHAKER");
    std::snprintf(p->tracks[3].preset, sizeof p->tracks[3].preset, "%s", "OPEN HAT");
    uint8_t* a = new uint8_t[kProjectFileMax];
    size_t n = project_write(*p, a, kProjectFileMax);
    CHECK(a[8] == kProjectFileVersion && kProjectFileVersion >= 10);
    Project* q = new Project;
    CHECK(project_read(*q, a, n));
    CHECK(std::strcmp(q->tracks[2].name, "SHAKER") == 0);
    CHECK(q->tracks[0].name[0] == 0 && q->tracks[3].name[0] == 0);
    CHECK(std::strcmp(track_shown(*q, 3).s, "OPEN HAT") == 0);

    // Version 9 stored "<machine> <n>" on unnamed tracks: read as "", a real name kept.
    std::snprintf(p->tracks[0].name, kNameLen, "%s", "KICK 1");
    std::snprintf(p->tracks[1].name, kNameLen, "%s", "KICK 2");     // the machine changed since: still a default
    std::snprintf(p->tracks[4].name, kNameLen, "%s", "MY LEAD");
    n = project_write(*p, a, kProjectFileMax);
    CHECK(project_read(*q, a, n));
    CHECK(std::strcmp(q->tracks[0].name, "KICK 1") == 0);   // version 10: whatever the user typed
    a[8] = 9;
    a[9] = 0;
    CHECK(project_read(*q, a, n));
    CHECK(q->tracks[0].name[0] == 0 && q->tracks[1].name[0] == 0);
    CHECK(std::strcmp(q->tracks[2].name, "SHAKER") == 0 && std::strcmp(q->tracks[4].name, "MY LEAD") == 0);
    CHECK(std::strcmp(track_shown(*q, 0).s, "T1") == 0);
    delete q;
    delete p;
    delete[] a;
}

}  // namespace

int main() {
    test_shown_name();
    test_command_encoding();
    test_engine();
    test_file();
    return finish("test_track_names");
}
