// Each performance effect's DEPTH and TIME (core/perffx.hpp, Cmd::PerfShape; 2026-12-13): an
// effect pad always asks for the whole effect, so how much of it and how long it rides in are
// the effect's own. What each must do:
//   - DEPTH scales what a pad asks for: at 50 % a pad rides to about 64, not 127; it is kept per
//     effect, and a DEPTH turned while the effect plays moves it at once (or the ride's end);
//   - TIME AUTO is FX GLIDE; a TIME of its own rides in over that length (up to 4 bars), and the
//     ride back to rest stays at most a 1/16;
//   - the tape stop's TIME is the stop: a 1 BAR stop is still moving after two beats, and AUTO
//     keeps the two beats it had;
//   - the looper and the morph have neither; a reset (b = 1) puts the defaults back.
#include <cmath>

#include "core/perffx.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

EngineView* g_view = new EngineView;
constexpr int kB = Engine::kBlock;

double beat_blocks(Engine& e) { return 44100.0 * 60.0 / double(e.project().bpm) / kB; }

void test_pure() {
    CHECK(perf_depth_amount(127, 127) == 127);
    CHECK(perf_depth_amount(127, 64) == 64);
    CHECK(perf_depth_amount(127, 0) == 0);
    CHECK(perf_depth_amount(0, 127) == 0);
    CHECK(perf_depth_amount(1, 1) == 1);   // never 0 from something at something
    CHECK(perf_time_beats(PerfTime::automatic) < 0.0f);
    CHECK(perf_time_beats(PerfTime::four_bars) == 16.0f);
    // AUTO is FX GLIDE; its own TIME otherwise; back to rest at most a 1/16.
    CHECK(perf_ride_ms(PerfFx::gate, PerfTime::automatic, PerfGlide::bar, 120.0f, false) == 2000);
    CHECK(perf_ride_ms(PerfFx::gate, PerfTime::two_bars, PerfGlide::beat, 120.0f, false) == 4000);
    CHECK(perf_ride_ms(PerfFx::gate, PerfTime::two_bars, PerfGlide::beat, 120.0f, true) == 125);
    CHECK(perf_ride_ms(PerfFx::gate, PerfTime::off, PerfGlide::bar, 120.0f, false) == 0);
    // The tape stop rides in over FX GLIDE; its TIME is the stop.
    CHECK(perf_ride_ms(PerfFx::tape_stop, PerfTime::four_bars, PerfGlide::beat, 120.0f, false) == 500);
    CHECK(perf_tape_stop_beats(PerfTime::automatic) == 2.0f);
    CHECK(perf_tape_stop_beats(PerfTime::bar) == 4.0f);
    for (int t = 0; t < int(PerfTime::count); t++) CHECK(perf_time_name(PerfTime(t))[0] != '?');
}

void test_depth() {
    Engine* e = make_engine();
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 10);
    e->build_view(*g_view);
    CHECK(g_view->perf_depth[0] == 127 && g_view->perf_time[0] == 0);
    const int slot = int(PerfFx::lp_sweep);
    // Q1 turned down to half (f is the share of the whole range).
    e->command(cmd(Cmd::PerfShape, 0, 0, 0, slot, 0, -0.5f));
    e->build_view(*g_view);
    CHECK(g_view->perf_depth[slot - 1] == 63 || g_view->perf_depth[slot - 1] == 64);
    CHECK(g_view->perf_depth[slot] == 127);   // the next effect keeps its own
    // A pad asks for all of it, OFF glide: it gets its DEPTH.
    e->command(cmd(Cmd::PerfGlide, 0, 0, 0, int(PerfGlide::off)));
    e->command(cmd(Cmd::PerfFx, 0, 0, 1, slot, 127));
    run_blocks(*e, 1);
    e->build_view(*g_view);
    const int half = g_view->perf_amount;
    CHECK(half >= 62 && half <= 65 && g_view->perf_target_amount == half);
    // Turned while it plays: the effect follows at once.
    e->command(cmd(Cmd::PerfShape, 0, 0, 0, slot, 0, 0.25f));
    run_blocks(*e, 1);
    e->build_view(*g_view);
    CHECK(g_view->perf_amount > half + 25 && g_view->perf_amount == g_view->perf_target_amount);
    // A slow turn (less than a step) still moves it by one.
    const int before = g_view->perf_depth[slot - 1];
    e->command(cmd(Cmd::PerfShape, 0, 0, 0, slot, 0, 0.001f));
    e->build_view(*g_view);
    CHECK(g_view->perf_depth[slot - 1] == before + 1);
    // A ride takes a new DEPTH as its end.
    e->command(cmd(Cmd::PerfFx, 0, 0, 1, slot, 0));
    run_blocks(*e, 1);
    e->command(cmd(Cmd::PerfGlide, 0, 0, 0, int(PerfGlide::bar)));
    e->command(cmd(Cmd::PerfFx, 0, 0, 1, slot, 127));
    run_blocks(*e, 4);
    e->command(cmd(Cmd::PerfShape, 0, 0, 0, slot, 1));   // reset: all of it
    e->build_view(*g_view);
    CHECK(g_view->perf_depth[slot - 1] == 127 && g_view->perf_target_amount == 127);
    CHECK(g_view->perf_amount < 127);   // still riding
    // DEPTH 0: the pad plays nothing.
    e->command(cmd(Cmd::PerfShape, 0, 0, 0, slot, 0, -2.0f));
    run_blocks(*e, 1);
    e->build_view(*g_view);
    CHECK(g_view->perf_depth[slot - 1] == 0 && g_view->perf_target_amount == 0);
    // The looper and the morph have no DEPTH.
    e->command(cmd(Cmd::PerfShape, 0, 0, 0, int(PerfFx::looper), 0, -1.0f));
    e->command(cmd(Cmd::PerfShape, 0, 0, 0, int(PerfFx::morph), 0, -1.0f));
    e->build_view(*g_view);
    CHECK(g_view->perf_depth[int(PerfFx::looper) - 1] == 127 && g_view->perf_depth[int(PerfFx::morph) - 1] == 127);
    delete e;
}

void test_time() {
    Engine* e = make_engine();
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 10);
    const double beat = beat_blocks(*e);
    const int slot = int(PerfFx::gate);
    e->command(cmd(Cmd::PerfGlide, 0, 0, 0, int(PerfGlide::sixteenth)));
    // TIME up four values: AUTO -> OFF -> 1/16 -> 1/8 -> 1 BEAT; then up two more: 1 BAR.
    e->command(cmd(Cmd::PerfShape, 0, 0, 1, slot, 0, 4.0f));
    e->build_view(*g_view);
    CHECK(g_view->perf_time[slot - 1] == uint8_t(PerfTime::beat));
    e->command(cmd(Cmd::PerfShape, 0, 0, 1, slot, 0, 2.0f));
    e->build_view(*g_view);
    CHECK(g_view->perf_time[slot - 1] == uint8_t(PerfTime::bar));
    // A press rides in over the bar, not FX GLIDE's 1/16.
    e->command(cmd(Cmd::PerfFx, 0, 0, 1, slot, 127));
    run_blocks(*e, int(beat * 2.0));
    e->build_view(*g_view);
    CHECK(g_view->perf_amount > 40 && g_view->perf_amount < 90);   // half way
    run_blocks(*e, int(beat * 2.2));
    e->build_view(*g_view);
    CHECK(g_view->perf_amount == 127);
    // Let go: at rest within a 1/16.
    e->command(cmd(Cmd::PerfFx, 0, 0, 1, slot, 0));
    run_blocks(*e, int(beat * 0.25) + 2);
    e->build_view(*g_view);
    CHECK(g_view->perf_amount == 0);
    // Clamped at both ends; reset is AUTO.
    e->command(cmd(Cmd::PerfShape, 0, 0, 1, slot, 0, 20.0f));
    e->build_view(*g_view);
    CHECK(g_view->perf_time[slot - 1] == uint8_t(PerfTime::four_bars));
    e->command(cmd(Cmd::PerfShape, 0, 0, 1, slot, 1));
    e->build_view(*g_view);
    CHECK(g_view->perf_time[slot - 1] == 0);
    e->command(cmd(Cmd::PerfShape, 0, 0, 1, slot, 0, -3.0f));
    e->build_view(*g_view);
    CHECK(g_view->perf_time[slot - 1] == 0);
    delete e;
}

// Blocks until the tape stop's output is silent, or `limit`.
int blocks_to_silence(Engine& e, int limit) {
    static float buf[2 * kB];
    for (int b = 0; b < limit; b++) {
        e.render(buf, kB);
        double s = 0.0;
        for (int i = 0; i < 2 * kB; i++) s += double(buf[i]) * double(buf[i]);
        if (std::sqrt(s / (2 * kB)) < 1e-4) return b;
    }
    return limit;
}

void test_tape_stop_length() {
    const int slot = int(PerfFx::tape_stop);
    int auto_blocks = 0, bar_blocks = 0;
    double beat = 0.0;
    for (int pass = 0; pass < 2; pass++) {
        Engine* e = make_engine();
        e->command(cmd(Cmd::PlayFromTop));
        run_blocks(*e, 700);
        beat = beat_blocks(*e);
        if (pass == 1) e->command(cmd(Cmd::PerfShape, 0, 0, 1, slot, 0, 6.0f));   // 1 BAR
        e->command(cmd(Cmd::PerfFx, 0, 0, 0, slot, 127));   // at once: the stop starts now
        (pass == 0 ? auto_blocks : bar_blocks) = blocks_to_silence(*e, int(beat * 8));
        e->build_view(*g_view);
        CHECK(g_view->tape_stopping == 1);
        delete e;
    }
    // AUTO: two beats, as before. 1 BAR: twice that, and it ends.
    CHECK(auto_blocks > int(beat * 1.5) && auto_blocks < int(beat * 2.3));
    CHECK(bar_blocks > int(beat * 3.5) && bar_blocks < int(beat * 4.3));
}

}  // namespace

int main() {
    test_pure();
    test_depth();
    test_time();
    test_tape_stop_length();
    return finish("test_engine_perfshape");
}
