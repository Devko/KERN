// The idle saver on the panel (BACKLOG UI35, docs/concept/46-idle-saver.md, personalities/step/
// saver_panel.cpp): it starts after the idle time without input with the transport stopped (not
// before, not while playing, recording or the visualizer is up, not when SAVER is OFF); any input
// wakes it and does nothing else (the event and the rest of its gesture stay away from the map: no
// command, the next press plays); a release of something held before it started still ends that
// hold; every kind lights a few pads and all eight OLEDs; each start shows the next kind.
#include <cstdio>
#include <cstring>
#include <vector>
#include "core/settings.hpp"
#include "core/viz.hpp"
#include "personalities/step/step_map.hpp"

static int g_fail = 0, g_checks = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        ++g_checks;                                                                      \
        if (!(c)) {                                                                      \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c);   \
            ++g_fail;                                                                    \
        }                                                                                \
    } while (0)

using namespace kern;
using kern::step::kMs;

namespace {

constexpr uint64_t kSec = 1000 * kMs;

struct Rig {
    step::StepMap map;
    std::vector<Command> cmds;
    EngineView* v = new EngineView{};
    SurfaceOut out{};
    SurfaceView sv{};
    uint64_t t = 1000 * kMs;

    explicit Rig(int saver = 1, int time_idx = 0) {   // 1 MIN unless said
        map.set_sink({this, &Rig::push});
        v->version = kViewVersion;
        v->track_count = 8;
        v->queued_pattern = 255;
        v->bpm = 120.f;
        v->set_saver = uint8_t(saver);
        v->set_saver_time = uint8_t(time_idx);
        sync();
        render();
    }
    ~Rig() { delete v; }
    static bool push(void* u, const Command& c) {
        static_cast<Rig*>(u)->cmds.push_back(c);
        return true;
    }
    void sync() { map.on_view(*v, t); }
    void ev(Control c, EventKind k, int val = 0) {
        ControlEvent e{};
        e.control = c;
        e.kind = k;
        e.value = int16_t(val);
        map.on_event(e, t);
    }
    void press(Control c) { ev(c, EventKind::Press, 127); }
    void release(Control c) { ev(c, EventKind::Release); }
    void render() { map.render(out, sv, t); }
    // Time passes: frames every second (the saver only looks at the clock).
    void wait(int seconds) {
        for (int i = 0; i < seconds; ++i) {
            t += kSec;
            render();
        }
    }
    int lit_pads() const {
        int n = 0;
        for (int i = 0; i < 64; ++i) n += (out.pads[i].r | out.pads[i].g | out.pads[i].b) != 0;
        return n;
    }
    bool oled_lit(int k) const {
        for (int y = 0; y < kOledH; ++y)
            for (int x = 0; x < kOledW / 8; ++x)
                if (out.oled[k][y][x]) return true;
        return false;
    }
};

void test_starts_after_the_idle_time() {
    Rig r;
    CHECK(!r.sv.saver);
    r.wait(55);
    CHECK(!r.sv.saver && !r.map.saver_on());
    r.wait(10);
    CHECK(r.sv.saver == 1 && r.map.saver_on());
    CHECK(r.sv.saver_kind == 0);
    // Pads and OLEDs are drawn: a few pads, never all of the panel dark.
    r.wait(4);
    CHECK(r.lit_pads() >= 4);
    for (int k = 0; k < 8; ++k) CHECK(r.oled_lit(k));
}

void test_times_and_off() {
    Rig r(1, 2);   // 5 MIN
    r.wait(299);
    CHECK(!r.sv.saver);
    r.wait(3);
    CHECK(r.sv.saver);
    Rig off(0, 0);
    off.wait(600);
    CHECK(!off.sv.saver);
    for (int i = 0; i < settings::kSaverTimes; ++i) CHECK(settings::saver_minutes(i) > 0);
    CHECK(settings::saver_minutes(settings::kSaverTimeDefault) == 5);
    CHECK(settings::row(settings::kSaver).def == 1 && settings::row(settings::kSaverTime).def == settings::kSaverTimeDefault);
}

void test_not_while_running() {
    Rig r;
    r.v->playing = 1;
    r.sync();
    r.wait(180);
    CHECK(!r.sv.saver);
    r.v->playing = 0;   // the idle time counts from the stop
    r.sync();
    r.wait(50);
    CHECK(!r.sv.saver);
    r.wait(15);
    CHECK(r.sv.saver);
    r.v->recording = 1;   // running again: the saver steps aside at once
    r.sync();
    r.wait(1);
    CHECK(!r.sv.saver);
}

void test_wake_does_nothing() {
    Rig r;
    r.wait(70);
    CHECK(r.sv.saver);
    // A pad: the press wakes it and plays nothing; its release too; the next press plays.
    r.cmds.clear();
    r.press(pad(5, 3));
    r.render();
    CHECK(!r.sv.saver);
    CHECK(r.cmds.empty());
    r.release(pad(5, 3));
    CHECK(r.cmds.empty());
    r.press(pad(5, 3));
    r.release(pad(5, 3));
    CHECK(!r.cmds.empty());
    // A knob: the first turn only wakes it; with the touch swallowed, its turns stay away until it is let go.
    r.wait(70);
    CHECK(r.sv.saver);
    r.cmds.clear();
    r.ev(qlink(2), EventKind::Touch);
    r.ev(qlink(2), EventKind::Turn, 3);
    r.ev(qlink(2), EventKind::Untouch);
    CHECK(r.cmds.empty() && !r.map.saver_on());
    r.ev(qlink(2), EventKind::Touch);
    r.ev(qlink(2), EventKind::Turn, 3);
    r.ev(qlink(2), EventKind::Untouch);
    CHECK(!r.cmds.empty());
    // The jog, a button, the crossfader: the same.
    for (int i = 0; i < 3; ++i) {
        r.wait(70);
        CHECK(r.sv.saver);
        r.cmds.clear();
        if (i == 0) r.ev(Control::Jog, EventKind::Turn, 1);
        if (i == 1) { r.press(Control::Play); r.release(Control::Play); }
        if (i == 2) r.ev(Control::Crossfader, EventKind::Position, 90);
        r.render();
        CHECK(r.cmds.empty() && !r.sv.saver);
    }
}

void test_screen_touch() {
    Rig r;
    r.wait(70);
    CHECK(r.sv.saver);
    r.cmds.clear();
    r.press(Control::ScreenTouch);
    r.render();
    CHECK(!r.sv.saver && r.cmds.empty());
    r.release(Control::ScreenTouch);
    // Not up: a touch is input (restarts the idle time) and never acts.
    r.wait(50);
    r.press(Control::ScreenTouch);
    r.release(Control::ScreenTouch);
    r.wait(50);
    CHECK(!r.sv.saver);
    r.wait(15);
    CHECK(r.sv.saver);
    CHECK(r.cmds.empty());
}

void test_input_restarts_the_time() {
    Rig r;
    r.wait(50);
    r.press(pad(0, 0));
    r.release(pad(0, 0));
    r.wait(50);
    CHECK(!r.sv.saver);
    r.wait(15);
    CHECK(r.sv.saver);
}

void test_held_release_passes() {
    Rig r;
    r.press(Control::Shift);
    r.render();
    CHECK(r.sv.shift);
    r.wait(70);   // held through the idle time: it is not "input" any more, the saver starts
    CHECK(r.sv.saver);
    r.release(Control::Shift);   // wakes it, and the map still hears the release
    r.render();
    CHECK(!r.sv.saver && !r.sv.shift);
}

void test_visualizer_blocks() {
    Rig r;
    r.press(Control::Master);
    r.release(Control::Master);
    r.press(pad(7, 0));   // MASTER pad 57: the visualizer
    r.release(pad(7, 0));
    r.render();
    CHECK(r.sv.viz == 1);
    r.wait(200);
    CHECK(r.sv.viz == 1 && !r.sv.saver);
    r.press(pad(0, 0));   // a pad leaves it; the idle time counts from there
    r.release(pad(0, 0));
    r.render();
    CHECK(!r.sv.viz);
    r.wait(50);
    CHECK(!r.sv.saver);
    r.wait(15);
    CHECK(r.sv.saver);
}

void test_kinds_rotate_and_draw() {
    Rig r;
    for (int round = 0; round < viz::kSaverKinds + 1; ++round) {
        r.wait(70);
        CHECK(r.sv.saver);
        CHECK(r.sv.saver_kind == round % viz::kSaverKinds);
        r.wait(5);
        const int pads = r.lit_pads();
        CHECK(pads >= 3 && pads < 64);   // a picture, not a wash
        for (int k = 0; k < 8; ++k) CHECK(r.oled_lit(k));
        r.ev(Control::Jog, EventKind::Turn, 1);   // wake
        r.render();
        CHECK(!r.sv.saver);
    }
    CHECK(viz::saver_info(0).name && viz::saver_info(viz::kSaverKinds - 1).name);
}

}  // namespace

int main() {
    test_starts_after_the_idle_time();
    test_times_and_off();
    test_not_while_running();
    test_wake_does_nothing();
    test_screen_touch();
    test_input_restarts_the_time();
    test_held_release_passes();
    test_visualizer_blocks();
    test_kinds_rotate_and_draw();
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
