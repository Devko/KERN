// AUTO MACROS (workflow review WM13, engine/perform_bank.cpp; COPY + KNOBS): the empty PERFORM
// macros get OPEN, SPACE, DRIVE, DARK, BUILD from the tracks' roles; a macro with targets stays.
#include <cstring>

#include "core/macros.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

EngineView* g_view = new EngineView;

bool has_target(const Macro& m, int track, int param) {
    for (const MacroTarget& t : m.targets)
        if (t.on && t.track == track && t.param == param) return true;
    return false;
}

void test_fill() {
    Engine* e = make_engine(true);   // the factory set: kick, snare, hats, perc, bass, lead, chords ...
    const Project& p = e->project();
    for (int m = 0; m < kMacros; m++) CHECK(macro_count(p.macros[m], p.track_count) == 0);
    e->command(cmd(Cmd::MacroAuto));
    run_blocks(*e, 1);
    e->build_view(*g_view);
    std::printf("  %s\n", g_view->toast);
    CHECK(std::strncmp(g_view->toast, "AUTO: 1 OPEN 2 SPACE 3 DRIVE 4 DARK 5 BUILD", 50) == 0);
    for (int m = 0; m < 5; m++) CHECK(macro_count(p.macros[m], p.track_count) > 0);
    CHECK(macro_count(p.macros[5], p.track_count) == 0);
    CHECK(has_target(p.macros[3], kMacroMaster, kMFilter));
    CHECK(p.macros[3].targets[0].high < 0.5f);   // DARK: towards the low-pass
    // Every track target names a parameter of that track's machine.
    for (int m = 0; m < 5; m++)
        for (const MacroTarget& t : p.macros[m].targets)
            if (t.on && t.track < kMacroMaster2) CHECK(param_def(track_machine(p, t.track), t.param).name != nullptr);
    // At 0 a macro changes nothing; turned up, OPEN moves a cutoff.
    const Macro open = p.macros[0];
    e->command(cmd(Cmd::MacroSet, 0, 0, 0, 0, 0, 1.0f));
    run_blocks(*e, 2);
    CHECK(p.macro_pos[0] == 1.0f);
    // Again: the filled ones stay; the three left get OPEN, SPACE, DRIVE.
    e->command(cmd(Cmd::MacroAuto));
    run_blocks(*e, 1);
    CHECK(std::memcmp(&p.macros[0], &open, sizeof open) == 0 && p.macro_pos[0] == 1.0f);
    CHECK(std::memcmp(&p.macros[5], &open, sizeof open) == 0);
    CHECK(macro_count(p.macros[7], p.track_count) > 0);
    e->command(cmd(Cmd::MacroAuto));
    run_blocks(*e, 1);
    e->build_view(*g_view);
    CHECK(std::strcmp(g_view->toast, "AUTO MACROS: no empty macro") == 0);
    delete e;
}

}  // namespace

int main() {
    test_fill();
    return finish("test_engine_automacros");
}
