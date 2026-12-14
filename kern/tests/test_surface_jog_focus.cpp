// UI19: the jog edits the value the screen was touched on (BACKLOG UI19, 10 §2.6). The screen's
// touch reaches the map through SurfaceCore::control (the panel's goes through input_bytes and sets no
// focus); the jog then turns that Q-Link's value, JOG PUSH ends it, a page change, a mode change, a
// modifier on the touch or six seconds without a touch or a turn drop it.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
#include "core/params.hpp"
#include "surface/core.hpp"
#include "surface/force_map.hpp"
#include "surface/sim_engine.hpp"
#include "personalities/step/open_map.hpp"

static int g_fail = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) {                                                                      \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c);   \
            ++g_fail;                                                                    \
        }                                                                                \
    } while (0)

using namespace kern;
constexpr uint64_t kMs = 1000000ull;

struct Rig {
    SimEngine eng;
    SurfaceCore core;
    std::vector<Command> cmds;
    uint64_t t = 1000 * kMs;
    uint8_t buf[16384];

    Rig() {
        core.set_sink({this, &Rig::push});
        sync();
    }
    static bool push(void* u, const Command& c) {
        auto* r = static_cast<Rig*>(u);
        r->cmds.push_back(c);
        r->eng.apply(c);
        return true;
    }
    void sync() { core.view(eng.view(), t); }
    void send(Control c, EventKind k, int v, uint64_t dt = 30) {
        ControlEvent e{};
        e.control = c;
        e.kind = k;
        e.value = int16_t(v);
        uint8_t b[32];
        const int n = encode_input(e, b, sizeof b);
        if (n) core.input_bytes(fmap::kInputPort, b, n, t);
        else core.control(e, t);                       // no Force message (XYFX): on-screen path
        sync();
        t += dt * kMs;
    }
    void press(Control c, int vel = 100) { send(c, EventKind::Press, vel); }
    void release(Control c) { send(c, EventKind::Release, 0); }
    void tap(Control c, int vel = 100) { press(c, vel); release(c); }
    void turn(Control c, int d, uint64_t dt = 200) { send(c, EventKind::Turn, d, dt); }
    void wait(uint64_t ms) { t += ms * kMs; }
    void clear() { cmds.clear(); }
    int count(Cmd type) const {
        int n = 0;
        for (const auto& c : cmds) n += c.type == type;
        return n;
    }
    const Command* last(Cmd type) const {
        for (auto it = cmds.rbegin(); it != cmds.rend(); ++it)
            if (it->type == type) return &*it;
        return nullptr;
    }
    const SurfaceOut& frame() {
        encode_input_panel_output(buf, core.frame(t, buf, sizeof buf));   // the panel takes Q-Link sets
        return core.panel();
    }
    Mode mode() { return core.map().mode(); }
    const SurfaceView& sv() { frame(); return core.surface_view(); }   // as of the last frame
};


// The screen touches Q-Link q (kern-ui's path: no Force message) and lets go.
static void screen_touch(Rig& r, int q) {
    ControlEvent e{};
    e.control = qlink(q);
    e.kind = EventKind::Touch;
    r.core.control(e, r.t);
    e.kind = EventKind::Untouch;
    r.core.control(e, r.t + 100 * kMs);
    r.sync();
    r.wait(150);
}

static void test_jog_selects_without_focus() {
    Rig r;
    r.turn(Control::Jog, 1);
    CHECK(r.count(Cmd::SelectTrack) == 1 && r.count(Cmd::NudgeParam) == 0);
}

static void test_jog_edits_touched_value() {
    Rig r;
    screen_touch(r, 2);
    CHECK(r.core.map().jog_focus_q(r.t) == 2);
    r.clear();
    r.turn(Control::Jog, 1);
    r.turn(Control::Jog, -1);
    CHECK(r.count(Cmd::SelectTrack) == 0 && r.count(Cmd::NudgeParam) == 2);
    const Command* c = r.last(Cmd::NudgeParam);
    CHECK(c && c->param == 2 && c->track == 0 && c->f < 0.f);
    CHECK(r.cmds.front().f > 0.f);
    r.clear();
    r.tap(Control::JogPush);       // enter: the focus ends
    CHECK(r.core.map().jog_focus_q(r.t) == -1);
    r.turn(Control::Jog, 1);
    CHECK(r.count(Cmd::SelectTrack) == 1 && r.count(Cmd::NudgeParam) == 0);
}

static void test_focus_lapses() {
    Rig r;
    screen_touch(r, 5);
    r.wait(5000);
    r.clear();
    r.turn(Control::Jog, 1);   // 5 s on: still the value; the turn renews the six seconds
    CHECK(r.count(Cmd::NudgeParam) == 1);
    r.wait(5000);
    r.turn(Control::Jog, 1);
    CHECK(r.count(Cmd::NudgeParam) == 2);
    r.wait(7000);
    r.clear();
    r.turn(Control::Jog, 1);   // 7 s without a touch or a turn: the jog selects tracks again
    CHECK(r.count(Cmd::NudgeParam) == 0 && r.count(Cmd::SelectTrack) == 1);
}

static void test_focus_follows_the_page() {
    Rig r;
    screen_touch(r, 1);
    r.tap(Control::Mixer);   // the Q-Links mean something else now: the touch no longer stands
    r.clear();
    r.turn(Control::Jog, 1);
    CHECK(r.count(Cmd::NudgeParam) == 0 && r.count(Cmd::NudgeLevel) + r.count(Cmd::NudgePan) == 0);
    r.tap(Control::StepSeq);
    screen_touch(r, 3);
    r.press(Control::Knobs);   // the next bank: the same Q-Link is another parameter
    r.release(Control::Knobs);
    r.clear();
    r.turn(Control::Jog, 1);
    CHECK(r.count(Cmd::NudgeParam) == 0);
}

static void test_focus_only_from_the_screen() {
    Rig r;
    r.send(qlink(2), EventKind::Touch, 0);   // the panel's own knob: a Force message
    r.send(qlink(2), EventKind::Untouch, 0);
    CHECK(r.core.map().jog_focus_q(r.t) == -1);
    r.clear();
    r.turn(Control::Jog, 1);
    CHECK(r.count(Cmd::SelectTrack) == 1 && r.count(Cmd::NudgeParam) == 0);
}

static void test_touch_with_a_modifier_is_no_focus() {
    Rig r;
    r.press(Control::Shift);
    screen_touch(r, 4);   // SHIFT + touch resets the value on the lift: not an edit target
    r.release(Control::Shift);
    CHECK(r.core.map().jog_focus_q(r.t) == -1);
    r.press(Control::Delete);
    screen_touch(r, 4);
    r.release(Control::Delete);
    CHECK(r.core.map().jog_focus_q(r.t) == -1);
}

static void test_menu_keeps_the_jog() {
    Rig r;
    screen_touch(r, 0);
    r.tap(Control::Menu);
    CHECK(r.core.map().jog_focus_q(r.t) == -1);
}

int main() {
    test_jog_selects_without_focus();
    test_jog_edits_touched_value();
    test_focus_lapses();
    test_focus_follows_the_page();
    test_focus_only_from_the_screen();
    test_touch_with_a_modifier_is_no_focus();
    test_menu_keeps_the_jog();
    std::printf("test_surface_jog_focus: %s\n", g_fail ? "FAILED" : "ok");
    return g_fail ? 1 : 0;
}
