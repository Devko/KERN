// The SEND THROW (workflow review WM16, engine/perfmix.hpp): while held, the track's send A goes
// to full and the delay feedback rides up; released, the send is back at once and the echoes
// tail out; one track at a time; the panic ends it; through the engine's command path.
#include "engine_check.hpp"
#include "engine/perfmix.hpp"

using namespace kern;
using namespace kern::test;

namespace {

constexpr int kSendDelay = 14;   // TrackParams byte SNA (engine/perfmix.cpp)

// Ticks `ms` of blocks of 64 frames at 44.1 kHz.
void run_ms(PerfMix& p, float ms, float bpm = 120.f) {
    for (float t = 0; t < ms; t += 64.f * 1000.f / 44100.f) p.tick(64, bpm);
}

uint8_t send_of(const PerfMix& p, int t, uint8_t set) {
    mach::TrackParams b{};
    b.v[kSendDelay] = set;
    mach::ChainMix m{};
    p.apply_track(t, b, m);
    return b.v[kSendDelay];
}

float feedback_of(PerfMix& p, float set) {
    mach::SendSettings s{};
    s.delay_feedback = set;
    mach::MasterSettings m{};
    mach::Mixer* mixer = new mach::Mixer;
    mixer->init(44100.f);
    const float eq[3] = {1.f, 1.f, 1.f};
    p.apply_master(s, m, eq, *mixer);
    delete mixer;
    return s.delay_feedback;
}

float return_of(PerfMix& p, float set) {   // the delay return's level as the mixer gets it
    mach::SendSettings s{};
    s.delay_level = set;
    mach::MasterSettings m{};
    mach::Mixer* mixer = new mach::Mixer;
    mixer->init(44100.f);
    const float eq[3] = {1.f, 1.f, 1.f};
    p.apply_master(s, m, eq, *mixer);
    delete mixer;
    return s.delay_level;
}

void test_rides() {
    PerfMix* p = new PerfMix;
    CHECK(p->init(44100.f));
    CHECK(send_of(*p, 3, 20) == 20 && p->throw_track() == -1);
    p->send_throw(3, true);
    run_ms(*p, 10);
    const uint8_t half = send_of(*p, 3, 20);
    CHECK(half > 40 && half < 127);               // on its way, 20 ms to full
    run_ms(*p, 15);
    CHECK(send_of(*p, 3, 20) == 127 && send_of(*p, 2, 20) == 20);   // that track only
    run_ms(*p, 2000);                             // a bar at 120 BPM: the feedback is up
    CHECK(feedback_of(*p, 0.4f) > 0.84f);
    CHECK(return_of(*p, 1.0f) > 1.55f && return_of(*p, 1.0f) <= 1.6f + 1e-4f);   // the echoes ride up about 4 dB
    p->send_throw(3, false);
    run_ms(*p, 70);
    CHECK(return_of(*p, 1.0f) > 1.3f);            // and the boost lingers with the feedback, the tail does not drop
    CHECK(send_of(*p, 3, 20) == 20);              // the send is back
    const float fb = feedback_of(*p, 0.4f);
    CHECK(fb > 0.6f && p->throw_track() == 3);    // the echoes still ride out
    run_ms(*p, 1000);                             // two beats
    CHECK(feedback_of(*p, 0.4f) == 0.4f && p->throw_track() == -1 && return_of(*p, 1.0f) == 1.0f);
    // Another track while held moves the throw; a release of the old one does nothing.
    p->send_throw(1, true);
    run_ms(*p, 30);
    p->send_throw(5, true);
    p->send_throw(1, false);
    CHECK(send_of(*p, 1, 0) == 0 && p->throw_held());
    run_ms(*p, 30);
    CHECK(send_of(*p, 5, 0) == 127);
    // The panic: gone at once.
    p->panic(false);
    CHECK(send_of(*p, 5, 0) == 0 && feedback_of(*p, 0.3f) == 0.3f && p->throw_track() == -1);
    delete p;
}

void test_engine() {
    Engine* e = make_engine(true);
    e->command(cmd(Cmd::Play));
    e->command(cmd(Cmd::SendThrow, 2, 0, 0, 1));
    run_blocks(*e, 200);
    e->command(cmd(Cmd::SendThrow, 2, 0, 0, 0));
    run_blocks(*e, 200);
    e->command(cmd(Cmd::SendThrow, 200, 0, 0, 1));   // no such track: refused
    run_blocks(*e, 10);
    CHECK(true);
    delete e;
}

}  // namespace

int main() {
    test_rides();
    test_engine();
    return finish("test_engine_throw");
}
