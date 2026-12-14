// POLYWERK in the engine, review 2026-12-12 (docs/reviews/2026-12-12-code-review.md):
//   WK-1  a track that found the synth pool full gets a synth once one is free (it stayed silent
//         for good: the pool was asked only when the machine was set);
//   WK-8  LFO DEST on PRESET leaves the preset alone (it swapped the whole patch every block).
#include <cmath>
#include <cstdio>

#include "core/params.hpp"
#include "engine_check.hpp"
#include "machines/werk/polywerk.hpp"

using namespace kern;
using namespace kern::test;

namespace {

constexpr int kBlk = Engine::kBlock;

Command set_param(int t, int param, float v) { return cmd(Cmd::SetParam, t, 0, param, 0, 0, v); }

float peak_of(Engine& e, int blocks) {
    static float buf[2 * kBlk];
    float pk = 0.0f;
    for (int b = 0; b < blocks; b++) {
        e.render(buf, kBlk);
        for (float x : buf) pk = std::fmax(pk, std::fabs(x));
    }
    return pk;
}

void pool_full() {
    Engine* e = make_engine(false);
    const int n = mach::PolyWerkPool::kSize + 1;
    for (int t = 0; t < n; t++) e->command(cmd(Cmd::SetMachine, t, 0, 0, int(MachineId::PolyWerk)));
    run_blocks(*e, 4);
    e->command(cmd(Cmd::NoteOn, n - 1, 0, 0, 48, 100));
    CHECK(peak_of(*e, 40) == 0.0f);   // the fifth: no synth left
    e->command(cmd(Cmd::NoteOff, n - 1, 0, 0, 48));
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Kick)));   // the first gives its back
    run_blocks(*e, 10);
    e->command(cmd(Cmd::NoteOn, n - 1, 0, 0, 48, 100));
    const float pk = peak_of(*e, 40);
    std::printf("  pool full, then freed: the fifth track's peak %.3f\n", pk);
    CHECK(pk > 0.01f);
    delete e;
}

// A held note with LFO DEST on PRESET at full depth sounds as with no LFO.
void lfo_on_preset() {
    static float a[2 * kBlk * 200], b[2 * kBlk * 200];
    for (int pass = 0; pass < 2; pass++) {
        Engine* e = make_engine(false);
        e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::PolyWerk)));
        if (pass == 1) {
            e->command(set_param(0, kPLfoDest, 1.5f / float(kLfoDests)));   // dest 1: param 0, PRESET
            e->command(set_param(0, kPLfoDepth, 1.0f));
        }
        e->command(cmd(Cmd::Play, 0));   // the LFO follows the song position
        run_blocks(*e, 4);
        e->command(cmd(Cmd::NoteOn, 0, 0, 0, 48, 100));
        float* out = pass ? b : a;
        for (int k = 0; k < 200; k++) e->render(out + 2 * kBlk * k, kBlk);
        delete e;
    }
    float diff = 0.0f;
    for (int i = 0; i < 2 * kBlk * 200; i++) diff = std::fmax(diff, std::fabs(a[i] - b[i]));
    std::printf("  LFO on PRESET: largest difference %.6f\n", diff);
    CHECK(diff == 0.0f);
}

}  // namespace

int main() {
    pool_full();
    lfo_on_preset();
    return finish("test_engine_werk");
}
