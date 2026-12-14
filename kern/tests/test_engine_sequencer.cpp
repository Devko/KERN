// The sequencer and the commands: the pattern queue switches exactly at the pattern's end, swing
// moves the odd sixteenths, probability and FILL, locks and scenes reach the machine, live
// recording, and every command at least once.
#include <cmath>

#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

EngineView* g_view = new EngineView;

const TrackView& track_view(Engine& e, int t) {
    e.build_view(*g_view);
    return g_view->tracks[t];
}

double step_frames(float bpm) { return 44100.0 * 60.0 / (double(bpm) * 4.0); }

void test_queue_switches_at_the_boundary() {
    Engine* e = make_engine();
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 10);
    e->command(cmd(Cmd::QueuePattern, 0, 0, 0, 3));
    CHECK(e->queued() == 3);
    const double boundary = 16.0 * step_frames(124.0f);   // A1 is one bar
    const int block = int(boundary) / Engine::kBlock;
    run_blocks(*e, block - 10);                            // up to the block holding the boundary
    CHECK(e->pattern() == 0);
    CHECK(e->queued() == 3);
    run_blocks(*e, 1);
    CHECK(e->pattern() == 3);
    CHECK(e->queued() == 255);
    // The new pattern's first kick lands on the boundary's frame.
    const double got = double(track_view(*e, kFKick).last_trig_frame);
    CHECK(std::fabs(got - boundary) <= 1.0);
    std::printf("  queue: boundary %.2f, kick at %.0f\n", boundary, got);

    // A one-bar pattern queued: it starts at the next bar.
    e->command(cmd(Cmd::QueuePattern, 0, 0, 0, 2));       // A3 is two bars
    const double b2 = boundary + 16.0 * step_frames(124.0f);
    while (double(e->frame()) < b2 - 64.0) run_blocks(*e, 1);
    CHECK(e->pattern() == 3);
    run_blocks(*e, 2);
    CHECK(e->pattern() == 2);
    // A two-bar pattern on the default 1-bar launch quantization: queued in its first bar, it
    // switches at the next bar line, mid-pattern (as on the Force), and the new one starts at its top.
    CHECK(e->project().launch_quantize == kLaunchQuantizeDefault);
    e->command(cmd(Cmd::QueuePattern, 0, 0, 0, 0));
    const double b3 = b2 + 16.0 * step_frames(124.0f);
    while (double(e->frame()) < b3 - 64.0) run_blocks(*e, 1);
    CHECK(e->pattern() == 2);
    run_blocks(*e, 2);
    CHECK(e->pattern() == 0);
    CHECK(std::fabs(double(track_view(*e, kFKick).last_trig_frame) - b3) <= 1.0);
    // 8 bars: queued in bar 4 of the take (lines at bars 1, 9, 17 ...), it lands at bar 9.
    e->command(cmd(Cmd::SetLaunchQuantize, 0, 0, 0, 1));
    e->command(cmd(Cmd::QueuePattern, 0, 0, 0, 3));
    const double b5 = b3 + 5.0 * 16.0 * step_frames(124.0f);
    while (double(e->frame()) < b5 - 16.0 * step_frames(124.0f)) run_blocks(*e, 1);
    CHECK(e->pattern() == 0 && e->queued() == 3);   // the 1-bar pattern loops, the queue waits
    while (double(e->frame()) < b5 - 64.0) run_blocks(*e, 1);
    CHECK(e->pattern() == 0);
    run_blocks(*e, 2);
    CHECK(e->pattern() == 3);
    // None: the next step.
    e->command(cmd(Cmd::SetLaunchQuantize, 0, 0, 0, 0));
    e->command(cmd(Cmd::QueuePattern, 0, 0, 0, 0));
    run_blocks(*e, int(step_frames(124.0f) / Engine::kBlock) + 2);
    CHECK(e->pattern() == 0);
    e->command(cmd(Cmd::SetLaunchQuantize, 0, 0, 0, kLaunchQuantizeDefault));
    // Queueing the playing pattern again cancels a queue; SHIFT's switch is immediate.
    e->command(cmd(Cmd::QueuePattern, 0, 0, 0, 3));
    e->command(cmd(Cmd::QueuePattern, 0, 0, 0, 0));
    CHECK(e->queued() == 255);
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, 3));
    CHECK(e->pattern() == 3);
    delete e;
}

void test_swing() {
    Engine* e = make_engine();
    e->command(cmd(Cmd::MasterNudge, 0, 0, kMSwing, 0, 0, 1.0f));   // 75%
    e->command(cmd(Cmd::PlayFromTop));
    const double sf = step_frames(124.0f);
    while (double(e->frame()) < 3.75 * sf) run_blocks(*e, 1);
    // The closed hat's step 4 (index 3, odd) is late by a quarter of an eighth at 75%.
    const double want = 3.5 * sf;
    const double got = double(track_view(*e, kFHat).last_trig_frame);
    CHECK(std::fabs(got - want) <= 1.0);
    std::printf("  swing: step 4 at %.0f, want %.1f\n", got, want);
    delete e;
}

void test_probability_and_fill() {
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::SetStep, 0, 2, 0, 1));
    e->command(cmd(Cmd::NudgeLock, 0, 2, kPProb, 0, 0, -2.0f));   // 0%
    CHECK(step_at(e->project(), 0, 0, 2).prob == 0);
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 2 * 85355 / 64);                                // two bars
    CHECK(track_view(*e, 0).last_trig_frame == 0);
    e->command(cmd(Cmd::Fill, 0, 0, 0, 1));
    run_blocks(*e, 85355 / 64 + 2);
    CHECK(track_view(*e, 0).last_trig_frame > 0);
    delete e;
}

void test_locks_and_scenes() {
    Engine* e = make_engine(false);
    const int t = 4;   // VA
    const float base = e->project().tracks[t].params[4];
    e->command(cmd(Cmd::SetStep, t, 0, 0, 1));
    e->command(cmd(Cmd::SetStep, t, 4, 0, 1));
    e->command(cmd(Cmd::NudgeLock, t, 0, 4, 0, 0, 0.3f));
    CHECK(step_at(e->project(), 0, t, 0).nlocks == 1);
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 4);
    CHECK(std::fabs(e->effective(t, 4) - (base + 0.3f)) < 0.005f);
    run_blocks(*e, int(4.5 * step_frames(124.0f)) / 64);
    CHECK(std::fabs(e->effective(t, 4) - base) < 0.005f);   // the next trig has no lock

    // Scene B on track 5 (no trigs), crossfader half way.
    const float b5 = e->project().tracks[5].params[4];
    e->command(cmd(Cmd::SceneEditParam, 5, 0, 4, 1, 0, 0.4f));
    e->command(cmd(Cmd::Crossfader, 0, 0, 0, 0, 0, 0.5f));
    run_blocks(*e, 1);
    CHECK(std::fabs(e->effective(5, 4) - (b5 + 0.2f)) < 0.001f);
    e->command(cmd(Cmd::Crossfader, 0, 0, 0, 0, 0, 1.0f));
    run_blocks(*e, 1);
    CHECK(std::fabs(e->effective(5, 4) - (b5 + 0.4f)) < 0.001f);
    delete e;
}

void test_record() {
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::RecordArm, 0, 0, 0, 1));
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, int(5.1 * step_frames(124.0f)) / 64);   // just after step 6 starts
    e->command(cmd(Cmd::NoteOn, 1, 0, 0, 64, 90));
    e->command(cmd(Cmd::NoteOff, 1, 0, 0, 64));
    const Step& s = step_at(e->project(), 0, 1, 5);
    CHECK(s.trig());
    CHECK(s.note == 64 && s.velocity == 90);
    CHECK(e->undo_depth() == 1);
    delete e;
}

// Every command once, in an order that makes each do something, on a running engine.
void test_every_command() {
    Engine* e = make_engine();
    const Cmd all[] = {
        Cmd::Nop, Cmd::Play, Cmd::PlayFromTop, Cmd::SetTempo, Cmd::NudgeTempo, Cmd::Metronome, Cmd::AddBank,
        Cmd::SelectTrack, Cmd::SetMachine, Cmd::SetMute, Cmd::SetSolo, Cmd::SetTrackLength, Cmd::ClearTrack,
        Cmd::CopyTrack, Cmd::ToggleStep, Cmd::SetStep, Cmd::ClearStep, Cmd::CopyStep, Cmd::SetStepNote,
        Cmd::NudgeParam, Cmd::SetParam, Cmd::ResetParam, Cmd::NudgeLock, Cmd::ClearLock, Cmd::QueuePattern,
        Cmd::SwitchPattern, Cmd::ClearPattern, Cmd::CopyPattern, Cmd::NoteOn, Cmd::NoteOff, Cmd::RecordArm,
        Cmd::Fill, Cmd::BeatRepeat, Cmd::SceneEditParam, Cmd::Crossfader, Cmd::XyFx, Cmd::MasterNudge, Cmd::Undo,
        Cmd::Redo, Cmd::ClipStop, Cmd::NudgeLevel, Cmd::SetLevel, Cmd::CopyStepTo, Cmd::Stop,
    };
    e->command(cmd(Cmd::PlayFromTop));
    for (Cmd c : all) {
        Command k = cmd(c, 9, 3, 4, 1, 500, 0.25f);
        if (c == Cmd::SetTempo) k.f = 128.0f;
        if (c == Cmd::SetMachine) k.a = int16_t(MachineId::VaPoly);
        if (c == Cmd::SetTrackLength) k.a = 12;
        if (c == Cmd::CopyTrack) k.a = 10;
        if (c == Cmd::SetStepNote || c == Cmd::NoteOn || c == Cmd::NoteOff) k.a = 60;
        if (c == Cmd::QueuePattern || c == Cmd::SwitchPattern) k.a = 5;
        if (c == Cmd::ClearPattern) k.a = 7;
        if (c == Cmd::CopyPattern) { k.a = 0; k.b = 6; }
        if (c == Cmd::BeatRepeat) k.a = 16;
        if (c == Cmd::CopyStepTo) { k.a = 11; k.b = 7; }
        if (c == Cmd::MasterNudge) k.param = kMFilter;
        if (c == Cmd::Stop) k.a = 1;
        e->command(k);
        run_blocks(*e, 3);
    }
    const Project& p = e->project();
    CHECK(p.track_count == 16);
    CHECK(p.bpm > 128.0f);
    CHECK(p.tracks[9].machine == uint8_t(MachineId::VaPoly));
    CHECK(p.patterns[0].tracks[9].length == 12);
    CHECK(p.selected == 9);
    CHECK(!e->playing());
    e->build_view(*g_view);
    CHECK(g_view->track_count == 16);
    CHECK(g_view->metronome == 1);
    CHECK(g_view->tracks[9].mute == 1);
    CHECK(std::strlen(g_view->params[4].name) > 0);
    CHECK(std::strlen(g_view->params[4].text) > 0);
    CHECK(std::strcmp(g_view->master[kMSwing].name, "SWING") == 0);
    delete e;
}

void test_param_text() {
    char t[16];
    param_text(MachineId::Va, 4, 1.0f, t, sizeof t);
    CHECK(std::strcmp(t, "12.0kHz") == 0);    // va.cpp: 35 Hz x 2^8.42
    param_text(MachineId::Kick, kPNote, param_value_of_index(param_def(MachineId::Kick, kPNote), 61), t, sizeof t);
    CHECK(std::strcmp(t, "C#3") == 0);
    param_text(MachineId::Kick, kPVolume, std::sqrt(0.5f), t, sizeof t);
    CHECK(std::strcmp(t, "0.0dB") == 0);
    param_text(MachineId::Kick, kPPan, 0.5f, t, sizeof t);
    CHECK(std::strcmp(t, "C") == 0);
    for (int m = 0; m < kMachineCount; m++)
        for (int i = 0; i < kTrackParams; i++) {
            const ParamDef& d = param_def(MachineId(m), i);
            CHECK(std::strlen(d.name) <= 10);
            CHECK(d.def >= 0.0f && d.def <= 1.0f);
            param_text(MachineId(m), i, 0.37f, t, sizeof t);
            CHECK(std::strlen(t) <= 10);
        }
}

}  // namespace

// STOP ALL: every track stops at the next launch-quantize line and stays silent, the transport
// keeps running; a pattern launch starts it again at its line.
void test_stop_all() {
    Engine* e = make_engine();
    e->command(cmd(Cmd::PlayFromTop));
    const double bar = 16.0 * step_frames(124.0f);
    while (double(e->frame()) < 0.5 * bar) run_blocks(*e, 1);
    e->command(cmd(Cmd::StopAll, 0, 0, 0, 1));
    e->build_view(*g_view);
    CHECK(g_view->stop_all_pending && !g_view->all_stopped);
    CHECK(g_view->launch_steps > 7.f && g_view->launch_steps <= 8.f);
    while (double(e->frame()) < bar + 64.0) run_blocks(*e, 1);
    e->build_view(*g_view);
    CHECK(!g_view->stop_all_pending && g_view->all_stopped && g_view->playing);
    const uint32_t last = track_view(*e, kFKick).last_trig_frame;
    while (double(e->frame()) < 2.5 * bar) run_blocks(*e, 1);
    CHECK(track_view(*e, kFKick).last_trig_frame == last);   // silent for a whole bar
    e->command(cmd(Cmd::QueuePattern, 0, 0, 0, 0));          // the playing pattern: starts at bar 3
    while (double(e->frame()) < 3.0 * bar + 64.0) run_blocks(*e, 1);
    e->build_view(*g_view);
    CHECK(!g_view->all_stopped);
    CHECK(std::fabs(double(track_view(*e, kFKick).last_trig_frame) - 3.0 * bar) <= 1.0);
    // A second STOP ALL while it waits cancels it (D6): the tracks play on past the line.
    e->command(cmd(Cmd::StopAll, 0, 0, 0, 1));
    e->command(cmd(Cmd::StopAll, 0, 0, 0, 0));
    e->build_view(*g_view);
    CHECK(!g_view->stop_all_pending && !g_view->all_stopped);
    while (double(e->frame()) < 4.0 * bar + 64.0) run_blocks(*e, 1);
    e->build_view(*g_view);
    CHECK(!g_view->all_stopped);
    CHECK(std::fabs(double(track_view(*e, kFKick).last_trig_frame) - 4.0 * bar) <= 1.0);
    // Legacy senders: SetMuteQuantize 2 = 1 bar, 1 = 1/4, and the view's mute_quantize follows.
    e->command(cmd(Cmd::SetMuteQuantize, 0, 0, 0, 1));
    e->build_view(*g_view);
    CHECK(g_view->launch_quantize == 5 && g_view->mute_quantize == 1);
    e->command(cmd(Cmd::SetLaunchQuantize, 0, 0, 0, 2));
    e->build_view(*g_view);
    CHECK(g_view->launch_quantize == 2 && g_view->mute_quantize == 2);
    delete e;
}

int main() {
    test_queue_switches_at_the_boundary();
    test_swing();
    test_probability_and_fill();
    test_locks_and_scenes();
    test_record();
    test_every_command();
    test_param_text();
    test_stop_all();
    return finish("test_engine_sequencer");
}
