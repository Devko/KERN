// Compare the pre-slot signal against the heard signal. Test level, release and
// ownership, without fixing the timbre of a machine or an effect.
#include "machines/fx_listen.hpp"
#include "machines/buses.hpp"
#include "engine_check.hpp"
#include <cmath>

using namespace kern;
using namespace kern::test;

int main() {
    mach::FxListen meter;
    float l[64], r[64];
    auto block = [&](float dry, float wet) {
        for (int i = 0; i < 64; ++i) l[i] = r[i] = dry;
        meter.before(l, r, 64);
        for (int i = 0; i < 64; ++i) l[i] = wet, r[i] = -wet;
        meter.after(l, r, 64);
    };
    meter.start(44100.f);
    for (int k = 0; k < 220; ++k) block(0.f, .2f);
    CHECK(!meter.ready() && r[63] == -.2f);
    meter.start(44100.f);
    for (int k = 0; k < 320; ++k) block(.4f, .2f);
    CHECK(meter.ready() && std::fabs(meter.db() + 6.0206f) < .02f);
    CHECK(std::fabs(r[63] - .2f) < .001f);
    meter.release();
    block(.4f, .2f);
    CHECK(std::fabs(r[0] - .2f) < .00001f);
    float previous = r[0];
    for (int k = 0; k < 16; ++k) {
        if (k) block(.4f, .2f);
        for (float sample : r) {
            CHECK(sample <= previous + .000001f && previous - sample < .0007f);
            previous = sample;
        }
    }
    CHECK(!meter.active() && r[63] == -.2f);
    meter.start(44100.f);
    for (int k = 0; k < 320; ++k) block(.001f, .9f);
    CHECK(meter.db() <= 6.01f);
    auto* e = make_engine();
    static EngineView v;
    e->command(cmd(Cmd::FxSet, 0, kFxFieldType, kFxTgtMaster1, int(mach::FxType::chorus)));
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 30);
    auto saved = e->project().fx_master[0];
    e->command(cmd(Cmd::FxListen, 0, 0, kFxPanelMaster1, 1));
    run_blocks(*e, 360);
    e->build_view(v);
    CHECK(v.fx_listen == kFxPanelMaster1 + 1 && v.fx_listen_ready);
    CHECK(!std::memcmp(&e->project().fx_master[0], &saved, sizeof saved));
    e->command(cmd(Cmd::FxListen, 0, 0, kFxPanelMaster1, 0));
    run_blocks(*e, 36);
    e->build_view(v);
    CHECK(!v.fx_listen);
    for (int slot = 2; slot < 5; ++slot) {
        e->command(cmd(Cmd::FxListen, 0, 0, slot, 1));
        run_blocks(*e, 360);
        e->build_view(v);
        CHECK(v.fx_listen == slot + 1 && v.fx_listen_ready);
        e->command(cmd(Cmd::FxListen, 0, 0, slot, 0));
        run_blocks(*e, 36);
    }
    e->command(cmd(Cmd::FxListen, 0, 0, 88, 1));
    e->build_view(v);
    CHECK(!v.fx_listen);
    delete e;
    return finish("test_engine_fx_listen");
}
