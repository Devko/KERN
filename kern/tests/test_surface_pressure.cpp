// Pad pressure in the engine (engine/pressure.hpp): the track route moves CUTOFF smoothly by the
// track's amount and back, is not an edit (no undo, project unchanged); the repeat route crossfades
// the loop against the live master with a per-sample ramp and leaves the loop untouched at rest.
#include <cmath>
#include "engine/pressure.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

static void test_track_route() {
    Engine* e = make_engine();
    const MachineId m = MachineId(e->project().tracks[0].machine);
    const int k = e->pressure().cutoff_param(m);
    CHECK(k >= 0);
    if (k < 0) { delete e; return; }
    e->command(cmd(Cmd::SetParam, 0, 0, k, 0, 0, 0.4f));   // room both ways (drums default to open)
    run_blocks(*e, 4);
    const float base = e->effective(0, k);
    const float before = e->project().tracks[0].params[k];
    const int undo = e->undo_depth();
    CHECK(std::fabs(e->pressure().amount(0) - PadPressure::kAmountDefault) < 1e-6f);
    e->command(cmd(Cmd::SetPressureAmount, 0, 0, 0, 0, 0, 0.3f));
    e->command(cmd(Cmd::PadPressure, 0, 0, 0, 0, 0, 1.0f));   // a full squeeze arrives in one step
    const float want = base + 0.3f > 1.f ? 1.f : base + 0.3f;
    float prev = base, max_step = 0.f;
    bool monotonic = true;
    for (int i = 0; i < 80; ++i) {   // ~116 ms
        run_blocks(*e, 1);
        const float v = e->effective(0, k);
        monotonic = monotonic && v >= prev - 1e-6f;
        max_step = std::fmax(max_step, v - prev);
        prev = v;
    }
    CHECK(monotonic);
    CHECK(max_step < 0.04f);                       // smoothed: no 0.3 jump in one block (zipper)
    CHECK(std::fabs(prev - want) < 2e-3f);         // arrives within ~10 time constants
    // Released: back to the knob's own value, gliding down.
    e->command(cmd(Cmd::PadPressure, 0, 0, 0, 0, 1, 0.f));
    run_blocks(*e, 1);
    CHECK(e->effective(0, k) > base + 0.2f);       // not at once
    run_blocks(*e, 300);
    CHECK(std::fabs(e->effective(0, k) - base) < 2e-3f);
    // Live state, not an edit.
    CHECK(e->undo_depth() == undo);
    CHECK(e->project().tracks[0].params[k] == before);
    // A negative amount closes the filter instead.
    e->command(cmd(Cmd::SetPressureAmount, 0, 0, 0, 0, 0, -0.5f));
    e->command(cmd(Cmd::PadPressure, 0, 0, 0, 0, 0, 1.0f));
    run_blocks(*e, 120);
    CHECK(e->effective(0, k) < base - 0.2f || e->effective(0, k) <= 1e-3f);
    delete e;
}

static void test_repeat_route() {
    PadPressure p;
    p.init(44100.f, 64);
    constexpr int n = 64;
    float out[2 * n];
    auto block = [&](bool active) {   // dry = 0.25, the loop = 1.0
        for (float& x : out) x = 0.25f;
        p.repeat_pre(out, n, active);
        if (active) for (float& x : out) x = 1.0f;
        p.repeat_post(out, n);
    };
    block(true);   // no pressure: the full loop, untouched
    bool full = true;
    for (float x : out) full = full && x == 1.0f;
    CHECK(full);
    // A light squeeze: the loop fades towards the live master, ramped inside the block.
    p.command(cmd(Cmd::PadPressure, 0, 0, 0, 1, 0, 0.f));
    block(true);
    CHECK(out[0] < 1.0f && out[2 * n - 2] < out[0]);
    float prev = out[2 * n - 2];
    bool smooth = true;
    for (int b = 0; b < 200; ++b) {
        block(true);
        for (int i = 0; i < n; ++i) {
            smooth = smooth && out[2 * i] <= prev + 1e-6f && prev - out[2 * i] < 0.01f;
            prev = out[2 * i];
        }
    }
    CHECK(smooth);
    CHECK(std::fabs(prev - 0.25f) < 2e-3f);       // all dry
    CHECK(p.repeat_level() < 1e-3f);
    // Released: back to the full loop.
    p.command(cmd(Cmd::PadPressure, 0, 0, 0, 1, 1, 0.f));
    for (int b = 0; b < 400; ++b) block(true);
    CHECK(std::fabs(out[0] - 1.0f) < 2e-3f);
    // Repeat not active: the master passes unchanged whatever the level.
    p.command(cmd(Cmd::PadPressure, 0, 0, 0, 1, 0, 0.5f));
    block(false);
    CHECK(out[0] == 0.25f && out[2 * n - 1] == 0.25f);
}

// PERF: musical pressure. A dead zone (a resting finger moves nothing, full pressure still reaches
// the whole amount), no edge when a squeeze starts or the amount moves under the finger, and no
// modulation left behind: a lost release is caught by the track's last NoteOff, a pattern change
// with no key down and STOP clear it, a key held through a pattern change keeps it.
static void test_musical() {
    CHECK(PadPressure::shape(0.0f) == 0.0f && PadPressure::shape(PadPressure::kDeadZone) == 0.0f);
    CHECK(PadPressure::shape(1.0f) == 1.0f && PadPressure::shape(2.0f) == 1.0f);
    CHECK(PadPressure::shape(0.5f) > 0.4f && PadPressure::shape(0.5f) < 0.5f);
    Engine* e = make_engine();
    const MachineId m = MachineId(e->project().tracks[0].machine);
    const int k = e->pressure().cutoff_param(m);
    if (k < 0) { CHECK(false); delete e; return; }
    e->command(cmd(Cmd::SetParam, 0, 0, k, 0, 0, 0.3f));
    run_blocks(*e, 4);
    const float base = e->effective(0, k);
    // Dead zone: 8/127 (a finger resting) does nothing.
    e->command(cmd(Cmd::PadPressure, 0, 0, 0, 0, 0, 8.0f / 127.0f));
    run_blocks(*e, 40);
    CHECK(e->effective(0, k) == base && e->pressure().value(0) == 0.0f);
    // A full squeeze at amount 0.6: the first block barely moves (the second pole rounds the
    // corner), no block jumps, and the steps grow then shrink (no edge at the start).
    e->command(cmd(Cmd::SetPressureAmount, 0, 0, 0, 0, 0, 0.6f));
    e->command(cmd(Cmd::PadPressure, 0, 0, 0, 0, 0, 1.0f));
    float prev = base, first = -1.f, max_step = 0.f;
    for (int i = 0; i < 60; ++i) {
        run_blocks(*e, 1);
        const float v = e->effective(0, k);
        if (first < 0.f) first = v - prev;
        max_step = std::fmax(max_step, v - prev);
        prev = v;
    }
    std::printf("  squeeze: first block %.4f, largest %.4f\n", double(first), double(max_step));
    CHECK(first >= 0.f && first < 0.6f * max_step);
    CHECK(max_step < 0.05f);
    CHECK(std::fabs(prev - (base + 0.6f)) < 0.01f);
    // The amount turned under the finger: a glide, not a jump.
    e->command(cmd(Cmd::SetPressureAmount, 0, 0, 0, 0, 0, -0.3f));
    float worst = 0.f;
    for (int i = 0; i < 200; ++i) {
        run_blocks(*e, 1);
        const float v = e->effective(0, k);
        worst = std::fmax(worst, std::fabs(v - prev));
        prev = v;
    }
    CHECK(worst < 0.05f);
    CHECK(std::fabs(prev - (base - 0.3f)) < 2e-3f);
    // A lost release: the track's last key going up brings it back.
    e->command(cmd(Cmd::SetPressureAmount, 0, 0, 0, 0, 0, 0.5f));
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 60, 100));
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 62, 100));
    e->command(cmd(Cmd::PadPressure, 0, 0, 0, 0, 0, 1.0f));
    run_blocks(*e, 100);
    e->command(cmd(Cmd::NoteOff, 0, 0, 0, 60));
    CHECK(e->pressure().target(0) == 1.0f);           // one key still down
    e->command(cmd(Cmd::NoteOff, 0, 0, 0, 62));
    CHECK(e->pressure().target(0) == 0.0f);
    run_blocks(*e, 400);
    CHECK(std::fabs(e->effective(0, k) - base) < 2e-3f);
    // A pattern change: under a held key the pressure stays, with no key down it goes.
    e->command(cmd(Cmd::PlayFromTop));
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 60, 100));
    e->command(cmd(Cmd::PadPressure, 0, 0, 0, 0, 0, 1.0f));
    e->command(cmd(Cmd::PadPressure, 1, 0, 0, 0, 0, 1.0f));   // track 1: no key (a lost release)
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, 1));
    CHECK(e->pressure().target(0) == 1.0f && e->pressure().target(1) == 0.0f);
    // STOP: everything back to rest.
    e->command(cmd(Cmd::Stop));
    CHECK(e->pressure().target(0) == 0.0f);
    run_blocks(*e, 400);
    CHECK(e->pressure().value(0) == 0.0f && e->pressure().value(1) == 0.0f);
    CHECK(std::fabs(e->effective(0, k) - base) < 2e-3f);
    e->command(cmd(Cmd::NoteOff, 0, 0, 0, 60));
    delete e;
}

int main() {
    test_track_route();
    test_repeat_route();
    test_musical();
    return finish("surface pressure");
}
