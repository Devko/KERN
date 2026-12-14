// The STRATA port in the engine (engine/perfmix.hpp): the kill EQ's knobs and switches, the
// performance mixer's effects with FX GLIDE, and the master looper. What each must do:
//   - at rest it is a wire: the factory set renders the same with nothing touched;
//   - a kill takes its band out, and coming back is where the knob is, without a click;
//   - an effect at 0 is the dry mix again; the tape stop ends in silence; the mute bus leaves the
//     tails ringing; a glide rides the amount there over its length at the tempo;
//   - the looper records its bars from the bar line, plays them with every track muted, and a
//     leave fades it out and frees it.
#include <cmath>
#include <cstring>

#include "core/perffx.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

EngineView* g_view = new EngineView;
constexpr int kB = Engine::kBlock;

// Renders `blocks` and returns the RMS of both channels; `max_jump`: the largest sample-to-sample
// step seen (a click shows as a step far above the music's own).
double render_rms(Engine& e, int blocks, float* max_jump = nullptr, float* last = nullptr) {
    static float buf[2 * kB];
    double sum = 0.0;
    float prev = last ? *last : 0.0f;
    for (int b = 0; b < blocks; b++) {
        e.render(buf, kB);
        for (int i = 0; i < 2 * kB; i++) sum += double(buf[i]) * double(buf[i]);
        if (max_jump) {
            for (int i = 0; i < kB; i++) {
                const float j = std::fabs(buf[2 * i] - prev);
                if (j > *max_jump) *max_jump = j;
                prev = buf[2 * i];
            }
        }
    }
    if (last) *last = prev;
    return std::sqrt(sum / double(2 * kB * blocks));
}

Engine* playing_engine() {
    Engine* e = make_engine();
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 700);   // ~1 s in: the reverb and delay are full
    return e;
}

void test_at_rest_is_a_wire() {
    // Two engines, one sent a no-op effect (slot 0) and every switch off: the same samples.
    Engine* a = make_engine();
    Engine* b = make_engine();
    b->command(cmd(Cmd::PerfFx, 0, 0, 1, 0, 0));
    b->command(cmd(Cmd::KillEq, 0, 0, 0, 7, 0));
    a->command(cmd(Cmd::PlayFromTop));
    b->command(cmd(Cmd::PlayFromTop));
    static float x[2 * kB], y[2 * kB];
    bool same = true;
    for (int i = 0; i < 1500 && same; i++) {
        a->render(x, kB);
        b->render(y, kB);
        same = std::memcmp(x, y, sizeof x) == 0;
    }
    CHECK(same);
    b->build_view(*g_view);
    CHECK(g_view->perf_fx == 0 && g_view->kills == 0 && g_view->looper_state == 0);
    delete a;
    delete b;
}

void test_kill_eq() {
    Engine* e = playing_engine();
    const double dry = render_rms(*e, 400);
    CHECK(dry > 0.01);
    e->command(cmd(Cmd::KillEq, 0, 0, 0, 7, 1));   // all three bands
    float jump = 0.0f, last = 0.0f;
    render_rms(*e, 40, &jump, &last);               // the switch's own ramp
    const double killed = render_rms(*e, 400);
    CHECK(killed < 0.02 * dry);
    e->build_view(*g_view);
    CHECK(g_view->kills == 7);
    e->command(cmd(Cmd::KillEq, 0, 0, 0, 7, 2));   // toggle: all back
    render_rms(*e, 40);
    const double back = render_rms(*e, 400);
    CHECK(back > 0.5 * dry);

    // LOW alone takes most of a kick-led beat's energy, and the knob at 0 is the same as the switch.
    e->command(cmd(Cmd::KillEq, 0, 0, 0, 1, 1));
    render_rms(*e, 40);
    const double low_killed = render_rms(*e, 400);
    CHECK(low_killed < 0.9 * dry && low_killed > 0.05 * dry);
    e->command(cmd(Cmd::KillEq, 0, 0, 0, 1, 0));
    {   // two engines in step, one with the switch, one with the knob at 0: the same output
        Engine* s1 = playing_engine();
        Engine* s2 = playing_engine();
        s1->command(cmd(Cmd::KillEq, 0, 0, 0, 1, 1));
        s2->command(cmd(Cmd::Master2Set, 0, 0, kM2Low, 0, 0, 0.0f));
        s2->build_view(*g_view);
        CHECK(std::strcmp(g_view->master2[kM2Low].text, "KILL") == 0);
        render_rms(*s1, 40);
        render_rms(*s2, 40);
        const double r1 = render_rms(*s1, 400), r2 = render_rms(*s2, 400);
        CHECK(std::fabs(r1 - r2) < 1e-6 * (r1 + 1e-9));
        delete s1;
        delete s2;
    }

    // No click: a kill switched on and off mid-beat steps no further than the beat itself does.
    float music = 0.0f;
    last = 0.0f;
    render_rms(*e, 300, &music, &last);
    float sw = 0.0f;
    for (int k = 0; k < 6; k++) {
        e->command(cmd(Cmd::KillEq, 0, 0, 0, 7, 2));
        render_rms(*e, 37, &sw, &last);
    }
    CHECK(sw <= 1.05f * music);
    CHECK(kill_eq_gain(0.5f) == 1.0f && kill_eq_gain(0.0f) == 0.0f && kill_eq_gain(1.0f) == 2.0f);
    delete e;
}

void test_effects() {
    Engine* e = playing_engine();
    const double dry = render_rms(*e, 400);

    // TAPE STOP (slot 8) at full: two beats to a standstill, then silence.
    e->command(cmd(Cmd::PerfFx, 0, 0, 0, int(PerfFx::tape_stop), 127));
    render_rms(*e, 4);
    e->build_view(*g_view);
    CHECK(g_view->perf_fx == uint8_t(PerfFx::tape_stop) && g_view->tape_stopping == 1);
    render_rms(*e, 1000);   // 2 beats at the demo's tempo is under 1000 blocks
    CHECK(render_rms(*e, 100) < 1e-4);
    e->command(cmd(Cmd::PerfFx, 0, 0, 0, 0, 0));   // let go: the music is back
    render_rms(*e, 20);
    CHECK(render_rms(*e, 400) > 0.5 * dry);

    // MUTE BUS (slot 7): every track faded, the reverb and delay ring on, then die away.
    e->command(cmd(Cmd::PerfFx, 0, 0, 0, int(PerfFx::mute_bus), 127));
    const double tail = render_rms(*e, 30);
    CHECK(tail > 1e-4);
    render_rms(*e, 4000);
    CHECK(render_rms(*e, 200) < 0.05 * dry);
    e->command(cmd(Cmd::PerfFx, 0, 0, 0, int(PerfFx::mute_bus), 0));   // amount 0 is the dry mix
    render_rms(*e, 40);
    CHECK(render_rms(*e, 400) > 0.5 * dry);
    e->build_view(*g_view);
    CHECK(g_view->perf_amount == 0);

    // Every effect at full changes the sound and stays in range.
    for (int fx = 1; fx < int(PerfFx::count); fx++) {
        if (perf_fx_is_control(PerfFx(fx))) continue;
        e->command(cmd(Cmd::PerfFx, 0, 0, 0, fx, 127));
        const double r = render_rms(*e, 300);
        CHECK(r == r && r < 1.0);
        e->command(cmd(Cmd::PerfFx, 0, 0, 0, 0, 0));
        render_rms(*e, 300);
    }
    // The looper and the morph are not effects: refused, nothing changes.
    e->command(cmd(Cmd::PerfFx, 0, 0, 0, int(PerfFx::looper), 127));
    e->build_view(*g_view);
    CHECK(g_view->perf_fx == 0);
    delete e;
}

void test_glide() {
    Engine* e = playing_engine();
    const float bpm = e->project().bpm;
    e->command(cmd(Cmd::PerfGlide, 0, 0, 0, int(PerfGlide::beat)));
    e->command(cmd(Cmd::PerfFx, 0, 0, 1, int(PerfFx::lp_sweep), 127));   // a pad: ride
    const double beat_blocks = 44100.0 * 60.0 / double(bpm) / kB;
    run_blocks(*e, int(beat_blocks * 0.5));
    e->build_view(*g_view);
    CHECK(g_view->perf_fx == uint8_t(PerfFx::lp_sweep));
    CHECK(g_view->perf_amount > 40 && g_view->perf_amount < 90);   // half way up
    CHECK(g_view->perf_target_amount == 127 && g_view->perf_glide == uint8_t(PerfGlide::beat));
    run_blocks(*e, int(beat_blocks * 0.6));
    e->build_view(*g_view);
    CHECK(g_view->perf_amount == 127);
    // Let go: back to rest within a 1/16.
    e->command(cmd(Cmd::PerfFx, 0, 0, 1, int(PerfFx::lp_sweep), 0));
    run_blocks(*e, int(beat_blocks * 0.25) + 2);
    e->build_view(*g_view);
    CHECK(g_view->perf_amount == 0);
    // A Q-Link (param 0) sets at once.
    e->command(cmd(Cmd::PerfFx, 0, 0, 0, int(PerfFx::crush), 64));
    run_blocks(*e, 1);
    e->build_view(*g_view);
    CHECK(g_view->perf_fx == uint8_t(PerfFx::crush) && g_view->perf_amount == 64);
    delete e;
}

void test_looper() {
    Engine* e = playing_engine();
    const double dry = render_rms(*e, 200);
    const double bar_blocks = 44100.0 * 60.0 * 4.0 / double(e->project().bpm) / kB;
    e->command(cmd(Cmd::PerfLooper, 0, 0, 0, 1, 1));   // one bar
    run_blocks(*e, 1);
    e->build_view(*g_view);
    CHECK(g_view->looper_state == 1 || g_view->looper_state == 2);
    CHECK(g_view->looper_bars == 1);
    run_blocks(*e, int(2.2 * bar_blocks));   // to the bar line, then the bar
    e->build_view(*g_view);
    CHECK(g_view->looper_state == 3);
    CHECK(g_view->looper_mix == 127);
    // Every track muted: the loop is what is heard.
    for (int t = 0; t < e->project().track_count; t++) e->command(cmd(Cmd::SetMute, t, 0, 0, 1));
    render_rms(*e, 40);
    const double looped = render_rms(*e, int(bar_blocks));
    CHECK(looped > 0.3 * dry);
    e->build_view(*g_view);
    CHECK(g_view->looper_pos >= 0.0f && g_view->looper_pos < 1.0f);
    // Leave: it fades out and frees the buffer; the muted set is silent but for its tails.
    e->command(cmd(Cmd::PerfLooper, 0, 0, 0, 2));
    run_blocks(*e, 4);
    e->build_view(*g_view);
    CHECK(g_view->looper_state == 0 && g_view->looper_bars == 0);
    render_rms(*e, 4000);
    CHECK(render_rms(*e, 200) < 0.05 * dry);
    // STOP under a take throws it away.
    for (int t = 0; t < e->project().track_count; t++) e->command(cmd(Cmd::SetMute, t, 0, 0, 0));
    e->command(cmd(Cmd::PerfLooper, 0, 0, 0, 1, 4));
    run_blocks(*e, int(1.2 * bar_blocks));
    e->command(cmd(Cmd::Stop));
    run_blocks(*e, 2);
    e->build_view(*g_view);
    CHECK(g_view->looper_state == 0);
    delete e;
}

}  // namespace

int main() {
    test_at_rest_is_a_wire();
    test_kill_eq();
    test_effects();
    test_glide();
    test_looper();
    return finish("test_engine_perfmix");
}
