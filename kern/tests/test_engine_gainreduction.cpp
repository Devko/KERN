// The limiter's gain reduction (workflow review WM15): EngineView.master_gr, the meter of what CLP
// and the soft limiter take off the master's peaks, and master_gr_warn, raised once it stays above
// 6 dB through 8 bars of play and cleared after two bars under 3 dB.
#include "engine_check.hpp"
#include "engine/gr_meter.hpp"

using namespace kern;
using namespace kern::test;

namespace {

EngineView* g_view = new EngineView;

// Runs `bars` bars at the engine's tempo and returns the highest master_gr seen; `warn` gets the
// last master_gr_warn.
float run_bars(Engine& e, double bars, int& warn) {
    const double frames = bars * 4.0 * 60.0 / double(e.project().bpm) * double(e.rate());
    const int blocks = int(frames / 64.0) + 1;
    float most = 0.f;
    for (int b = 0; b < blocks; b += 64) {
        run_blocks(e, 64);
        e.build_view(*g_view);
        most = g_view->master_gr > most ? g_view->master_gr : most;
        warn = g_view->master_gr_warn;
    }
    return most;
}

void test_quiet_and_loud() {
    Engine* e = make_engine(true);   // the factory set
    int warn = 0;
    e->command(cmd(Cmd::Play));
    const float normal = run_bars(*e, 2, warn);
    std::printf("  factory set: highest GR %.2f dB, warn %d\n", double(normal), warn);
    CHECK(warn == 0);
    // Every fader up and the master up: the set into the limiter.
    for (int t = 0; t < e->project().track_count; t++) e->command(cmd(Cmd::SetLevel, t, 0, 0, 0, 0, 1.0f));
    e->command(cmd(Cmd::MasterNudge, 0, 0, kMVolume, 0, 0, 1.0f));
    const float loud = run_bars(*e, 2, warn);
    std::printf("  faders up: highest GR %.2f dB, warn %d\n", double(loud), warn);
    CHECK(loud > normal && loud > 1.0f);
    delete e;
}

// The meter and the warning on their own (engine/gr_meter.hpp): a bar is 88200 frames at 120 BPM.
void test_warning() {
    GrMeter g;
    const float rate = 44100.f;
    const double bar = 88200.0;
    auto run = [&](float gr, double bars, bool playing) {
        for (double f = 0; f < bars * bar; f += 64) g.update(gr, 64, rate, bar, playing);
    };
    run(8.f, 1, true);
    CHECK(g.meter == 8.f && g.take_view() == 8.f && !g.warn);
    run(8.f, 6.9, true);
    CHECK(!g.warn);           // 7.9 bars
    run(8.f, 0.2, true);
    CHECK(g.warn);            // 8 bars above 6 dB
    // Falling: 12 dB a second; under 3 dB for two bars clears it.
    run(0.f, 0.05, true);    // 0.1 s: 1.2 dB down
    CHECK(g.meter > 6.f && g.meter < 8.f && g.warn && g.take_view() == 8.f);
    run(0.f, 1, true);
    CHECK(g.meter == 0.f && g.warn);
    run(0.f, 1.5, true);
    CHECK(!g.warn);
    // A bar under the line starts the count again; stopped, nothing counts.
    run(8.f, 5, true);
    run(2.f, 1.5, true);
    run(8.f, 5, true);
    CHECK(!g.warn);
    run(8.f, 20, false);
    CHECK(!g.warn);
}

}  // namespace

int main() {
    test_quiet_and_loud();
    test_warning();
    return finish("test_engine_gainreduction");
}
