// The poly bench (kDemoPoly, tools/bench-poly.sh, docs/concept/56-poly-bench.md): the machine is found by name,
// the voice budget is lifted for the bench only, every track's notes sound, and the output is finite.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "core/machines.hpp"
#include "engine/headless.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

// The most voices `tracks` tracks of `m` sound, each holding 8 notes, under the engine's own budget.
int held_voices(MachineId m, int tracks, float load = 0.0f) {
    Engine* e = new Engine;
    e->init(44100.0f);
    Project* p = new Project;
    project_init(*p);
    e->set_project(*p);
    delete p;
    float buf[2 * Engine::kBlock];
    int most = 0;
    for (int t = 0; t < tracks; t++) {
        e->command(cmd(Cmd::SetMachine, t, 0, 0, int(m)));
        for (int i = 0; i < kTrackParams; i++) {
            const ParamDef& d = param_def(m, i);
            if (d.target < kTgtByte && std::strcmp(d.name, "SUSTAIN") == 0) e->command(cmd(Cmd::SetParam, t, 0, i, 0, 0, 1.0f));
        }
    }
    for (int k = 0; k < 8; k++)
        for (int t = 0; t < tracks; t++) {
            e->command(cmd(Cmd::NoteOn, t, 0, 0, 40 + 3 * k + t, 100));
            for (int b = 0; b < 4; b++) {
                e->set_cpu_load(load);
                e->render(buf, Engine::kBlock);
            }
            const int n = e->poly_voices();
            most = n > most ? n : most;
        }
    static EngineView view;
    e->build_view(view);
    CHECK(view.poly_voices == e->poly_voices());
    CHECK(view.cpu_hot == (load > Engine::kPolyShed));
    CHECK(view.poly_load == std::min(100, std::max(int(view.poly_voices) * 100 / Engine::kPolyMaxVoices,
                      int(view.poly_voices) * machine_desc(m).cost * 100 / Engine::kPolyCost)));
    if (load > Engine::kPolyShed && tracks >= 4) CHECK(view.poly_limited);
    delete e;
    return most;
}

RenderStats run(const char* machine, int tracks, int voices, double seconds) {
    setenv("KERN_BENCH_MACHINE", machine, 1);
    char n[8];
    std::snprintf(n, sizeof n, "%d", tracks);
    setenv("KERN_BENCH_TRACKS", n, 1);
    std::snprintf(n, sizeof n, "%d", voices);
    setenv("KERN_BENCH_VOICES", n, 1);
    Engine* e = new Engine;
    e->init(44100.0f);
    Project* p = new Project;
    project_init(*p);
    e->set_project(*p);
    delete p;
    const RenderStats st = render_offline(*e, seconds, kDemoPoly, nullptr, nullptr);
    delete e;
    return st;
}

}  // namespace

int main() {
    std::fprintf(stderr, "poly bench\n");
    setenv("KERN_BENCH_MACHINE", "va-poly", 1);
    CHECK(bench_machine_from_env() == int(MachineId::VaPoly));   // case, space and dash do not matter
    setenv("KERN_BENCH_MACHINE", "WAVE POLY", 1);
    CHECK(bench_machine_from_env() == int(MachineId::WavePoly));
    setenv("KERN_BENCH_MACHINE", "nonsense", 1);
    CHECK(bench_machine_from_env() < 0);

    // 20 tracks x 8 held voices: past the engine's 128-voice ceiling and past two banks (AddBank).
    RenderStats st = run("WAVE POLY", 20, 8, 3.0);
    CHECK(st.finite);
    CHECK(st.voices_max == 20u * 8u);
    CHECK(st.voices_max > uint32_t(Engine::kPolyMaxVoices));
    CHECK(st.cpu_mean > 0.0);

    // The shorter chord and the other machines still sound, and nothing is NaN.
    st = run("FM4", 3, 4, 3.0);
    CHECK(st.finite && st.voices_max == 12u);
    st = run("POLYWERK", 2, 8, 3.0);
    CHECK(st.finite && st.voices_max > 0u);
    st = run("VA POLY", 0, 8, 2.0);   // no track: an empty project renders silence
    CHECK(st.finite && st.voices_max == 0u);
    // The engine's own budget (not the bench's): voices x cost may not pass kPolyCost, so eight tracks of 8 held notes
    // keep all 64 voices of cheap machines (PLUCK 20, VA POLY 46 each of 8) and about 37 of FM4's (80).
    CHECK(held_voices(MachineId::Pluck, 8) == 64);
    CHECK(held_voices(MachineId::VaPoly, 8) == 64);
    const int fm = held_voices(MachineId::Fm4, 8);
    std::printf("engine: eight FM4 tracks of 8 notes sound %d voices (budget %d / %d)\n", fm, Engine::kPolyCost / 8, int(machine_desc(MachineId::Fm4).cost));
    CHECK(fm >= 35 && fm <= 38);
    // Past kPolyShed of the block, with 16 voices sounding, a new voice steals instead of adding; below 16 nothing is touched.
    CHECK(held_voices(MachineId::VaPoly, 4, 0.95f) <= Engine::kPolyShedFloor + 1);
    CHECK(held_voices(MachineId::VaPoly, 4, 0.5f) == 32);
    CHECK(held_voices(MachineId::VaPoly, 1, 0.95f) == 8);
    std::fprintf(stderr, "test_engine_polybench: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail != 0;
}
