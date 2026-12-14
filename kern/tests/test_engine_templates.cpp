// Project templates (workflow review WM12): KERN-DATA/Templates/<name>/project.kern listed by name
// in the view, Cmd::ProjectNew a = 2 opens a copy as the next "PROJECT nn"; a stale list is
// refused; the shipped MELODIC template (content/, from tools/showcase/nocturne.cpp) reads as
// NOCTURNE's sounds with no steps.
#include <cstdio>
#include <cstring>
#include <stdlib.h>
#include <string>
#include <sys/stat.h>

#include "core/macros.hpp"
#include "core/projfile.hpp"
#include "core/scales.hpp"
#include "engine/storage.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

uint8_t* g_buf = new uint8_t[kProjectFileMax];

void round_trip(Engine& e, Storage& st, const Command& c, EngineView& v) {
    e.command(c);
    run_blocks(e, 1);
    CHECK(st.poll(e));
    run_blocks(e, 40);
    e.build_view(v);
}

void write_template(const char* dir, const char* name, float bpm) {
    char path[512];
    std::snprintf(path, sizeof path, "%s/Templates", dir);
    ::mkdir(path, 0755);
    std::snprintf(path, sizeof path, "%s/Templates/%s", dir, name);
    ::mkdir(path, 0755);
    std::snprintf(path, sizeof path, "%s/Templates/%s/project.kern", dir, name);
    Project* p = new Project;
    project_init(*p);
    p->bpm = bpm;
    CHECK(project_save_file(*p, path, g_buf, kProjectFileMax));
    delete p;
}

void test_list_and_new() {
    char dir[] = "/tmp/kern-tmpl-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    write_template(dir, "ZED", 99.0f);
    write_template(dir, "MELODIC", 118.0f);
    char empty[512];
    std::snprintf(empty, sizeof empty, "%s/Templates/EMPTY DIR", dir);
    ::mkdir(empty, 0755);   // no project.kern: not listed
    Engine* e = new Engine;
    e->init(44100.0f);
    Storage* st = new Storage;
    CHECK(st->init(dir));
    st->startup(*e, false);
    EngineView* v = new EngineView;
    run_blocks(*e, 1);
    e->build_view(*v);
    CHECK(v->tmpl_count == 2);
    CHECK(std::strcmp(v->tmpl_name[0], "MELODIC") == 0 && std::strcmp(v->tmpl_name[1], "ZED") == 0);

    round_trip(*e, *st, cmd(Cmd::ProjectNew, 0, int(v->proj_gen & 0xFF), 0, 2, 1), *v);
    CHECK(e->project().bpm == 99.0f && std::strcmp(v->project_name, "PROJECT 01") == 0);
    CHECK(std::strcmp(v->toast, "New from ZED: PROJECT 01") == 0);
    // The copy is a project of its own; the template is untouched.
    char path[512];
    std::snprintf(path, sizeof path, "%s/Projects/PROJECT 01/project.kern", dir);
    struct stat sb;
    CHECK(::stat(path, &sb) == 0);
    round_trip(*e, *st, cmd(Cmd::ProjectNew, 0, int(v->proj_gen & 0xFF), 0, 2, 0), *v);
    CHECK(e->project().bpm == 118.0f && std::strcmp(v->project_name, "PROJECT 02") == 0);
    // A stale list or a template that is not there: refused, nothing opens.
    while (st->poll(*e)) {}
    e->command(cmd(Cmd::ProjectNew, 0, int((v->proj_gen + 1) & 0xFF), 0, 2, 0));
    run_blocks(*e, 1);
    CHECK(!st->poll(*e));
    e->build_view(*v);
    CHECK(std::strcmp(v->toast, "Template list changed: try again") == 0);
    e->command(cmd(Cmd::ProjectNew, 0, int(v->proj_gen & 0xFF), 0, 2, 5));
    run_blocks(*e, 1);
    CHECK(!st->poll(*e));
    run_blocks(*e, 40);
    e->build_view(*v);
    CHECK(std::strcmp(v->project_name, "PROJECT 02") == 0);
    delete v;
    delete st;
    delete e;
}

void test_shipped_melodic() {
    std::string src = __FILE__;
    src = src.substr(0, src.rfind('/')) + "/../content/KERN-DATA/Templates/MELODIC/project.kern";
    Project* p = new Project;
    CHECK(project_load_file(*p, src.c_str(), g_buf, kProjectFileMax));
    CHECK(p->bpm == 118.0f && p->track_count == 16);
    int trigs = 0;
    for (int pat = 0; pat < kPatternSlots; pat++) trigs += pattern_used(*p, pat) ? 1 : 0;
    CHECK(trigs == 0);                                        // no steps
    CHECK(track_slot(*p, 0, 9).speed == kSpeedHalf && track_slot(*p, 0, 9).length == 64);   // ARP: 8 bars
    CHECK(track_slot(*p, 0, 0).speed == kSpeedX1 && track_slot(*p, 0, 0).length == 64);     // KICK: 4 bars
    CHECK(macro_count(p->macros[0], p->track_count) > 0);    // ARP OPEN, SPACE, BASS DRIVE, DARK
    CHECK(p->chain_on == 0 && p->chain_len == 0);
    CHECK(std::strcmp(p->pattern_name[0], "A1") == 0);
    CHECK(p->key_root == 5 && p->key_scale == kScaleMinor && p->key_follow == kKeyIn);   // F minor, IN KEY (WM1)
    delete p;
}

}  // namespace

int main() {
    test_list_and_new();
    test_shipped_melodic();
    return finish("test_engine_templates");
}
