#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <vector>

#include "engine/machine_bank.hpp"
#include "engine_check.hpp"
#include "machines/buses.hpp"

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
        e.command(cmd(Cmd::MidiClockIn, 0, 0, 0, 0xf8, i * 23000));
        run_blocks(e, 16);
        current = state(e);
        captured |= current == kFreezeCapturing;
    }
    CHECK(captured);
    CHECK(current == kFreezePlaying);
    e.command(cmd(Cmd::MidiClockIn, 0, 0, 0, 0xf8, 5000000));
    CHECK(state(e) == kFreezePlaying);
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
    run_blocks(*e, 3);  // the short transition completes before the cache can be used again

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

Engine* repeat_kick() {
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 240.f));
    for (int step = 0; step < 16; step += 4) e->command(cmd(Cmd::SetStep, 0, step, 0, 1));
    e->command(cmd(Cmd::PlayFromTop));
    return e;
}

int duck_blocks(Engine& e, int count) {
    int active = 0;
    for (int i = 0; i < count; ++i) {
        run_blocks(e, 1);
        active += e.mixer().duck().active();
    }
    return active;
}

void sidechain_stays_in_time() {
    Engine* e = repeat_kick();
    const int live = duck_blocks(*e, 700);
    CHECK(live > 450);
    freeze_at_next_cycle(*e);
    run_blocks(*e, 180);
    CHECK(std::abs(duck_blocks(*e, 700) - live) <= 16);
    CHECK(!e->machine_bank().track(0).kick.active());

    e->command(cmd(Cmd::SetMute, 0, 0, 0, 1));
    run_blocks(*e, 180);
    CHECK(duck_blocks(*e, 700) == 0);
    CHECK(state(*e) == kFreezePlaying);
    e->command(cmd(Cmd::SetMute, 0));
    run_blocks(*e, 180);
    CHECK(std::abs(duck_blocks(*e, 700) - live) <= 16);
    delete e;
}

void mixer_actions_and_queue_keep_freeze() {
    Engine* e = repeat_kick();
    e->command(cmd(Cmd::MixReference));
    freeze_at_next_cycle(*e);
    e->command(cmd(Cmd::SetLevel, 0, 0, 0, 0, 0, .4f));
    e->command(cmd(Cmd::MixReference, 0, 0, 0, 1));
    run_blocks(*e, 64);
    CHECK(state(*e) == kFreezePlaying);
    e->command(cmd(Cmd::FxSet, 0, 0, kFxTgtSendD, 80));
    run_blocks(*e, 1);
    CHECK(e->project().tracks[0].send_d == 80);
    CHECK(state(*e) == kFreezePlaying);

    e->command(cmd(Cmd::QueuePattern, 0, 0, 0, 1));
    run_blocks(*e, 1);
    CHECK(e->project().pattern == 0 && state(*e) == kFreezePlaying);
    e->command(cmd(Cmd::QueuePattern, 0, 0, 0, 1));   // cancel
    run_blocks(*e, 700);
    CHECK(e->project().pattern == 0 && state(*e) == kFreezePlaying);
    e->command(cmd(Cmd::QueuePattern, 0, 0, 0, 1));
    run_blocks(*e, 700);
    CHECK(e->project().pattern == 1 && state(*e) == kFreezeIdle);
    delete e;
}

void coupled_choke_declines_capture() {
    Engine* e = make_engine(false);
    Project* p = new Project(e->project());
    p->choke_group[0] = p->choke_group[1] = 1;
    e->set_project(*p);
    delete p;
    e->command(cmd(Cmd::PlayFromTop));
    command_freeze(*e, true);
    CHECK(state(*e) == kFreezeIdle);
    static EngineView view;
    e->build_view(view);
    CHECK(std::strstr(view.toast, "choke") != nullptr);
    command_freeze(*e, true, 2);   // The empty project has two hat tracks with group controls.
    CHECK(state(*e) == kFreezeIdle);
    e->build_view(view);
    CHECK(std::strstr(view.toast, "choke") != nullptr);
    delete e;
}

// Optional host benchmark. Report CPU time separately from the musical assertions.
void measure_freeze() {
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 240.f));
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Super)));
    e->command(cmd(Cmd::FxSet, 0, kFxFieldType, kFxTgtInsert1, int(mach::FxType::chorus)));
    for (int step = 0; step < 16; ++step) e->command(cmd(Cmd::SetStep, 0, step, 0, 1));
    e->command(cmd(Cmd::PlayFromTop));
    const auto source = saved_source(*e);
    auto measure = [&] {
        run_blocks(*e, 1400);
        const auto start = std::clock();
        const int blocks = 14000;
        const float high = peak(*e, blocks);
        const auto elapsed = std::clock() - start;
        CHECK(high > .001f);
        return 1.e6 * double(elapsed) / CLOCKS_PER_SEC / blocks;
    };
    const double live = measure();
    freeze_at_next_cycle(*e);
    const double frozen = measure();
    CHECK(state(*e) == kFreezePlaying);
    command_freeze(*e, false);
    const double thawed = measure();
    CHECK(state(*e) == kFreezeIdle && saved_source(*e) == source);
    std::printf("SUPERSAW + chorus, process CPU us per block: live %.2f, frozen %.2f, thawed %.2f\n",
                live, frozen, thawed);
    delete e;
}

void thaw_smooths_the_audible_cut() {
    Engine* e = repeat_kick();
    freeze_at_next_cycle(*e);
    float out[2 * Engine::kBlock];
    bool checked = false;
    for (int i = 0; i < 700; ++i) {
        e->render(out, Engine::kBlock);
        float prior = out[2 * Engine::kBlock - 2];
        if (std::abs(prior) < .2f) continue;
        float before = 0.0f;
        for (int s = 2; s < 2 * Engine::kBlock; s += 2)
            before = std::max(before, std::abs(out[s] - out[s - 2]));
        if (before > .012f) continue;
        command_freeze(*e, false);
        float after = 0.0f;
        for (int b = 0; b < 8; ++b) {
            e->render(out, Engine::kBlock);
            for (int s = 0; s < 2 * Engine::kBlock; s += 2) {
                after = std::max(after, std::abs(out[s] - prior));
                prior = out[s];
            }
        }
        CHECK(after < before + .012f);
        checked = true;
        break;
    }
    CHECK(checked);
    delete e;
}
} // namespace

int main() {
    if (std::getenv("KERN_BENCH_FREEZE")) measure_freeze();
    if (shard_take()) capture_preserves_source_and_bypasses_voices();
    if (shard_take()) scope_and_invalidation();
    if (shard_take()) sidechain_stays_in_time();
    if (shard_take()) mixer_actions_and_queue_keep_freeze();
    if (shard_take()) coupled_choke_declines_capture();
    if (shard_take()) thaw_smooths_the_audible_cut();
    return finish("test_engine_track_freeze");
}
