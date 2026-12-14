// BARS (workflow review WM14, core/bars.hpp): a track's length in bars sets its steps and speed
// together; longer copies the cycle into the new bars, a slower grid keeps trigs by time (MICRO),
// hidden steps come back, one undo step per gesture.
#include "engine_check.hpp"
#include "core/bars.hpp"

using namespace kern;
using namespace kern::test;

namespace {

TrackPattern* g_in = new TrackPattern;
TrackPattern* g_out = new TrackPattern;

void reset(TrackPattern& tp, int len, int speed) {
    track_pattern_clear(tp);
    tp.length = uint8_t(len);
    tp.speed = uint8_t(speed);
}

void trig(TrackPattern& tp, int s, uint8_t note = 60, int micro = 0) {
    tp.steps[s] = Step{};
    tp.steps[s].flags = kStepTrig;
    tp.steps[s].note = note;
    tp.steps[s].velocity = 100;
    tp.steps[s].prob = 100;
    tp.steps[s].micro = int8_t(micro);
}

void test_speed_choice() {
    CHECK(bars_speed(1, kSpeedX1) == kSpeedX1);
    CHECK(bars_speed(4, kSpeedX1) == kSpeedX1);
    CHECK(bars_speed(8, kSpeedX1) == kSpeedHalf);
    CHECK(bars_speed(16, kSpeedX1) == kSpeedQuarter);
    CHECK(bars_speed(2, kSpeedX2) == kSpeedX2);    // 2X stays while it fits
    CHECK(bars_speed(4, kSpeedX2) == kSpeedX1);
    CHECK(bars_speed(1, kSpeedHalf) == kSpeedX1);  // a slowed track speeds up again
    CHECK(bars_speed(17, kSpeedX1) == -1);
    CHECK(bars_speed(0, kSpeedX1) == -1);
    TrackSlot ts{};
    ts.length = 64;
    ts.speed = kSpeedHalf;
    CHECK(track_bars(ts) == 8 && kBarsList[bars_choice(ts)] == 8);
    ts.length = 12;
    ts.speed = kSpeedX1;
    CHECK(track_bars(ts) == 0 && bars_choice(ts) == 0);
}

void test_copy_same_speed() {
    reset(*g_in, 16, kSpeedX1);
    trig(*g_in, 0, 60);
    trig(*g_in, 6, 63);
    const BarsResult r = track_set_bars(*g_in, 4, *g_out);
    CHECK(r.changed && r.copied == 3 && r.merged == 0);
    CHECK(g_out->length == 64 && g_out->speed == kSpeedX1);
    for (int k = 0; k < 4; k++) {
        CHECK(g_out->steps[16 * k].trig() && g_out->steps[16 * k].note == 60);
        CHECK(g_out->steps[16 * k + 6].trig() && g_out->steps[16 * k + 6].note == 63);
        CHECK(!g_out->steps[16 * k + 1].trig());
    }
    // Shorter at the same speed: only the length, the steps stay hidden; back up: they come back.
    TrackPattern* shorter = new TrackPattern;
    CHECK(track_set_bars(*g_out, 1, *shorter).changed);
    CHECK(shorter->length == 16 && shorter->steps[38].trig());
    shorter->steps[54] = Step{};   // a hidden bar edited away stays as it is
    TrackPattern* back = new TrackPattern;
    const BarsResult r2 = track_set_bars(*shorter, 4, *back);
    CHECK(r2.changed && r2.copied == 0 && back->steps[38].trig() && !back->steps[54].trig());
    // Same bars: nothing.
    CHECK(!track_set_bars(*back, 4, *shorter).changed);
    delete shorter;
    delete back;
}

void test_slower_grid() {
    // One bar of sixteenths at 1X -> 8 bars at 1/2X: the even ones land exactly, the odd ones on
    // the next eighth, a tick late at most, where an even one already is: merged.
    reset(*g_in, 16, kSpeedX1);
    for (int s = 0; s < 16; s++) trig(*g_in, s, uint8_t(48 + s));
    const BarsResult r = track_set_bars(*g_in, 8, *g_out);
    CHECK(r.changed && g_out->speed == kSpeedHalf && g_out->length == 64);
    CHECK(r.merged == 8);   // every odd one meets an even one (15 stays in the bar: on step 7)
    CHECK(g_out->steps[0].note == 48 && g_out->steps[0].micro == 0);
    CHECK(g_out->steps[3].note == 54);
    CHECK(g_out->steps[7].note == 62 && g_out->steps[7].micro == 0);
    // Copied every bar (8 steps at 1/2X): bar 5 starts at step 32.
    CHECK(g_out->steps[32].note == 48 && g_out->steps[35].note == 54);

    // An off-beat hit alone keeps its time in MICRO (half an eighth: a tick short of the next step).
    reset(*g_in, 16, kSpeedX1);
    trig(*g_in, 3, 60);
    track_set_bars(*g_in, 8, *g_out);
    CHECK(!g_out->steps[1].trig() && g_out->steps[2].trig() && g_out->steps[2].micro == -23);

    // 8 bars at 1/2X back to 1 bar: 1X, the first bar's eighths on the even sixteenths, the rest
    // kept hidden up to 64 steps (4 bars), so 4 bars brings them back.
    reset(*g_in, 64, kSpeedHalf);
    trig(*g_in, 0, 60);
    trig(*g_in, 9, 62);    // bar 3's second eighth
    TrackPattern* one = new TrackPattern;
    CHECK(track_set_bars(*g_in, 1, *one).changed);
    CHECK(one->speed == kSpeedX1 && one->length == 16 && one->steps[0].note == 60 && one->steps[18].note == 62);
    TrackPattern* four = new TrackPattern;
    const BarsResult r4 = track_set_bars(*one, 4, *four);
    CHECK(r4.changed && r4.copied == 0 && four->steps[18].note == 62);
    delete one;
    delete four;
}

void test_engine() {
    Engine* e = make_engine(false);
    const Project& p = e->project();
    e->command(cmd(Cmd::SetStep, 2, 0, 0, 1));
    e->command(cmd(Cmd::SetStep, 2, 4, 0, 1));
    // Turns: 1 -> 2 -> 4 -> 8 in one gesture, then one undo takes it all back.
    for (int i = 0; i < 3; i++) e->command(cmd(Cmd::SetTrackBars, 2, 0, 0, 1, 1));
    const TrackSlot& ts = track_slot(p, p.pattern, 2);
    CHECK(ts.length == 64 && ts.speed == kSpeedHalf);
    CHECK(step_get(p, p.pattern, 2, 16).trig() && step_get(p, p.pattern, 2, 18).trig());   // bar 5
    e->command(cmd(Cmd::Undo));
    CHECK(track_slot(p, p.pattern, 2).length == 16 && track_slot(p, p.pattern, 2).speed == kSpeedX1);
    CHECK(step_get(p, p.pattern, 2, 4).trig() && !step_get(p, p.pattern, 2, 20).trig());
    // Absolute and clamped turns.
    e->command(cmd(Cmd::SetTrackBars, 2, 0, 0, 16));
    CHECK(track_slot(p, p.pattern, 2).speed == kSpeedQuarter && track_slot(p, p.pattern, 2).length == 64);
    e->command(cmd(Cmd::SetTrackBars, 2, 0, 0, 5, 1));
    CHECK(track_slot(p, p.pattern, 2).speed == kSpeedQuarter);
    e->command(cmd(Cmd::SetTrackBars, 2, 0, 0, -9, 1));
    CHECK(track_slot(p, p.pattern, 2).speed == kSpeedX1 && track_slot(p, p.pattern, 2).length == 16);
    CHECK(pool_valid(p));
    delete e;
}

}  // namespace

int main() {
    test_speed_choice();
    test_copy_same_speed();
    test_slower_grid();
    test_engine();
    return finish("test_engine_bars");
}
