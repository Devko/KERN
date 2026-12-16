#include <algorithm>
#include <cmath>
#include <vector>

#include "engine/machine_bank.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

// Render less than a full cycle: tests that compare amplitude select the loudest block.
float peak(Engine& e, int blocks) {
    float out[2 * Engine::kBlock];
    float high = 0.0f;
    for (int b = 0; b < blocks; ++b) {
        e.render(out, Engine::kBlock);
        for (float sample : out) high = std::max(high, std::abs(sample));
    }
    return high;
}

void command_freeze(Engine& e, bool on, int track = 0) {
    e.command(cmd(Cmd::TrackFreeze, track, 0, 0, on ? 1 : 0));
}

int state(Engine& e) {
    static EngineView view;
    e.build_view(view);
    return view.freeze_state;
}

std::vector<uint8_t> saved_source(const Engine& e) {
    std::vector<uint8_t> bytes(kProjectFileMax);
    bytes.resize(project_bytes(e.project(), bytes.data()));
    return bytes;
}

void freeze_at_next_cycle(Engine& e) {
    command_freeze(e, true);
    CHECK(state(e) == kFreezeArmed);
    int current = state(e);
    bool captured = false;
    for (int i = 0; i < 180 && current != kFreezePlaying; ++i) {
        run_blocks(e, 16);
        current = state(e);
        captured |= current == kFreezeCapturing;
    }
    CHECK(captured);
    CHECK(current == kFreezePlaying);
}

void capture_preserves_source_and_bypasses_voices() {
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 240.f));
    for (int step = 0; step < 16; step += 4) e->command(cmd(Cmd::SetStep, 0, step, 0, 1));
    const auto source = saved_source(*e);
    CHECK(!source.empty());

    command_freeze(*e, true);
    CHECK(state(*e) == kFreezeIdle);   // never silently starts the transport
    e->command(cmd(Cmd::PlayFromTop));
    CHECK(peak(*e, 10) > .01f);
    freeze_at_next_cycle(*e);
    CHECK(saved_source(*e) == source);
    CHECK(!e->machine_bank().track(0).kick.active());
    CHECK(peak(*e, 700) > .01f);       // one cycle of audible playback with no source voices
    CHECK(!e->machine_bank().track(0).kick.active());

    e->command(cmd(Cmd::SetLevel, 0, 0, 0, 0, 0, 0.f));
    run_blocks(*e, 150);
    CHECK(peak(*e, 700) < .001f);
    CHECK(state(*e) == kFreezePlaying);
    e->command(cmd(Cmd::SetLevel, 0, 0, 0, 0, 0, .75f));
    CHECK(peak(*e, 700) > .01f);
    CHECK(state(*e) == kFreezePlaying);
    e->command(cmd(Cmd::SetMute, 0, 0, 0, 1));
    run_blocks(*e, 150);
    CHECK(peak(*e, 700) < .001f);
    CHECK(state(*e) == kFreezePlaying);
    e->command(cmd(Cmd::SetMute, 0));
    CHECK(peak(*e, 700) > .01f);

    command_freeze(*e, false);
    CHECK(state(*e) == kFreezeIdle);
    bool playing_source = false;
    for (int i = 0; i < 700 && !playing_source; ++i) {
        run_blocks(*e, 1);
        playing_source = e->machine_bank().track(0).kick.active();
    }
    CHECK(playing_source);
    delete e;
}

void scope_and_invalidation() {
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 240.f));
    e->command(cmd(Cmd::SetStep, 0, 0, 0, 1));
    e->command(cmd(Cmd::PlayFromTop));
    freeze_at_next_cycle(*e);
    e->command(cmd(Cmd::SetStep, 1, 0, 0, 1));
    run_blocks(*e, 1);
    CHECK(state(*e) == kFreezePlaying);   // another track can keep being edited
    e->command(cmd(Cmd::ClearStep, 0, 0));
    CHECK(state(*e) == kFreezeIdle);
    CHECK(!step_get(e->project(), 0, 0, 0).trig());

    e->command(cmd(Cmd::SetMute, 0, 0, 0, 1));
    command_freeze(*e, true);
    CHECK(state(*e) == kFreezeIdle);
    e->command(cmd(Cmd::SetMute, 0));
    e->command(cmd(Cmd::SetMachine, 2, 0, 0, int(MachineId::Midi)));
    command_freeze(*e, true, 2);
    CHECK(state(*e) == kFreezeIdle);

    command_freeze(*e, true);
    CHECK(state(*e) == kFreezeArmed);
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, 1));
    run_blocks(*e, 1);
    CHECK(state(*e) == kFreezeIdle);
    delete e;
}
} // namespace

int main() {
    if (shard_take()) capture_preserves_source_and_bypasses_voices();
    if (shard_take()) scope_and_invalidation();
    return finish("test_engine_track_freeze");
}
