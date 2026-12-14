// Full sequencer queues (review AU-7). With 64 tracks of 16-hit retrigs on every step the trig
// queue and a block's event table overflow: a step's own trig must still get in (a retrig hit
// gives way), hits that find no room are counted, and a full event table plays the rest a block
// later instead of dropping it. The ordinary case counts nothing.
#include <cmath>

#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

void trig(Engine& e, int t, int s) { e.command(cmd(Cmd::SetStep, t, s, 0, 1)); }
void field(Engine& e, int t, int s, StepField f, int v) { e.command(cmd(Cmd::SetStepField, t, s, int(f), v)); }

// Renders `blocks` blocks; false if any sample is NaN / inf. `peak` gets the largest |sample|.
bool render_finite(Engine& e, int blocks, float* peak) {
    static float buf[2 * Engine::kBlock];
    bool ok = true;
    for (int i = 0; i < blocks; i++) {
        e.render(buf, Engine::kBlock);
        for (float x : buf) {
            if (!std::isfinite(x)) ok = false;
            else if (std::fabs(x) > *peak) *peak = std::fabs(x);
        }
    }
    return ok;
}

void test_overflow_keeps_steps() {
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 124.0f));
    while (e->project().track_count + kBankTracks <= kMaxTracks) e->command(cmd(Cmd::AddBank));
    CHECK(e->project().track_count == kMaxTracks);
    for (int t = 0; t < kMaxTracks; t++) {
        for (int s = 0; s < 16; s++) {
            trig(*e, t, s);
            field(*e, t, s, StepField::RetrigCount, 16);
            field(*e, t, s, StepField::RetrigRate, 0);   // one hit a step: 16 steps of hits in flight
        }
    }
    e->command(cmd(Cmd::PlayFromTop));
    float peak = 0.0f;
    // 3 bars at 124 BPM: ~5.8 s.
    CHECK(render_finite(*e, int(3.0 * 16.0 * 24.0 * 44100.0 * 60.0 / (124.0 * 96.0)) / Engine::kBlock, &peak));
    CHECK(peak > 0.0f);
    CHECK(e->steps_dropped() == 0);   // every step's trig got in
    CHECK(e->hits_dropped() > 0);     // the queue was full: hits gave way
    CHECK(e->events_late() > 0);      // and a step line's 1000+ events spilled into the next block
    delete e;
}

void test_ordinary_counts_nothing() {
    Engine* e = make_engine(true);
    e->command(cmd(Cmd::PlayFromTop));
    float peak = 0.0f;
    CHECK(render_finite(*e, 4000, &peak));
    CHECK(peak > 0.0f);
    CHECK(e->steps_dropped() == 0);
    CHECK(e->hits_dropped() == 0);
    CHECK(e->events_late() == 0);
    delete e;
}

}  // namespace

int main() {
    test_overflow_keeps_steps();
    test_ordinary_counts_nothing();
    return finish("test_engine_queues");
}
