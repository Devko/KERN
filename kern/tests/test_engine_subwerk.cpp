// SUBWERK through the engine (docs/concept/12 W6): a track that picks the machine takes a synth from
// the pool and sounds, lets go and goes quiet; the ninth track gets none and a toast; a track that
// leaves the machine gives its synth back.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "core/params.hpp"
#include "engine_check.hpp"
#include "ipc/views.hpp"
#include "machines/werk/subwerk.hpp"

using namespace kern;
using namespace kern::test;

namespace {

float peak_of(Engine& e, int blocks) {
    static float buf[2 * Engine::kBlock];
    float peak = 0.0f;
    for (int b = 0; b < blocks; b++) {
        e.render(buf, Engine::kBlock);
        for (float x : buf) peak = std::isfinite(x) ? std::fmax(peak, std::fabs(x)) : 1e9f;
    }
    return peak;
}

void test_plays() {
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::SubWerk)));
    run_blocks(*e, 4);
    CHECK(peak_of(*e, 100) < 1e-6f);            // nothing played yet
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 36, 100));
    const float on = peak_of(*e, 200);          // 0.3 s of INIT BASS
    CHECK(on > 0.01f && on < 2.0f);
    e->command(cmd(Cmd::NoteOff, 0, 0, 0, 36));
    peak_of(*e, 2000);                          // its release, and the sends' tails
    CHECK(peak_of(*e, 100) < 1e-3f);
    std::printf("plays: INIT BASS C1 peak %.3f\n", double(on));
    delete e;
}

void test_pool() {
    // Two banks of tracks (the default is one of 8), so there is a ninth.
    Engine* e = new Engine;
    e->init(44100.0f);
    Project* p = new Project;
    project_init(*p);
    p->track_count = 16;
    e->set_project(*p);
    delete p;
    static EngineView view;
    const int n = mach::SubWerkPool::kSize;
    for (int t = 0; t <= n; t++) e->command(cmd(Cmd::SetMachine, t, 0, 0, int(MachineId::SubWerk)));
    run_blocks(*e, 2);
    e->build_view(view);
    CHECK(std::strstr(view.toast, "SUBWERK") != nullptr);
    e->command(cmd(Cmd::NoteOn, n, 0, 0, 48, 100));   // the ninth track: no synth, silent
    CHECK(peak_of(*e, 50) < 1e-6f);
    // One track leaves the machine; after its fade its synth is free for the ninth to take.
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Va)));
    run_blocks(*e, 8);
    e->command(cmd(Cmd::SetMachine, n, 0, 0, int(MachineId::Kick)));
    run_blocks(*e, 8);
    e->command(cmd(Cmd::SetMachine, n, 0, 0, int(MachineId::SubWerk)));
    run_blocks(*e, 2);
    e->command(cmd(Cmd::NoteOn, n, 0, 0, 48, 100));
    CHECK(peak_of(*e, 100) > 0.01f);
    delete e;
}

}  // namespace

int main() {
    test_plays();
    test_pool();
    return finish("test_engine_subwerk");
}
