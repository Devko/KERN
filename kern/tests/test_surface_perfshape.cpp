// Each performance effect's DEPTH and TIME on the panel (2026-12-13): an effect pad held on MASTER
// (rows 2-3) or CLIP (columns 7-8) turns the Q-Links into that effect's DEPTH (Q1) and TIME (Q2,
// one value per two detents); SHIFT + touch, let go, puts the default back; the others turn
// nothing. Held on the latched effect, a tap still lets go and a turn keeps it latched.
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <vector>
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

struct Rig {
    step::StepMap map;
    std::vector<Command> cmds;
    EngineView* v = new EngineView{};
    SurfaceOut out{};
    SurfaceView sv{};
    uint64_t t = 1000 * kMs;

    Rig() {
        map.set_sink({this, &Rig::push});
        v->version = kViewVersion;
        v->track_count = 8;
        v->queued_pattern = 255;
        v->bpm = 120.f;
        for (int i = 0; i < 16; ++i) v->perf_depth[i] = 127;
        sync();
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
        t += 30 * kMs;
    }
    void press(Control c) { ev(c, EventKind::Press, 127); }
    void release(Control c) { ev(c, EventKind::Release); }
    void tap(Control c) { press(c); release(c); }
    void qlink(int k, int d) { ev(kern::qlink(k), EventKind::Turn, d); }
    void render() { map.render(out, sv, t); }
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
    int sum(int pad) const { return out.pads[pad].r + out.pads[pad].g + out.pads[pad].b; }
};

Control pad(int n) { return Control(uint16_t(Control::Pad0) + n); }
constexpr int kLp = 6, kHp = 14, kTape = 7;   // MASTER pads (WM10, CLIP's shape): slots 1, 2, 8

void test_hold_and_turn() {
    Rig r;
    r.tap(Control::Master);
    r.press(pad(kLp));
    const Command* c = r.last(Cmd::PerfFx);
    CHECK(c && c->a == 1 && c->b == 127 && c->param == 1);
    CHECK(r.map.knob_page() == step::KnobPage::PerfFx);
    r.render();
    CHECK(r.sv.perf_held == 1 && r.sv.knob_page == uint8_t(step::KnobPage::PerfFx));
    r.qlink(0, -3);                                  // Q1: DEPTH down
    c = r.last(Cmd::PerfShape);
    CHECK(c && c->param == 0 && c->a == 1 && c->b == 0 && c->f < 0.f);
    r.qlink(1, 1);                                   // Q2: TIME, two detents a value
    CHECK(r.count(Cmd::PerfShape) == 1);
    r.qlink(1, 1);
    c = r.last(Cmd::PerfShape);
    CHECK(r.count(Cmd::PerfShape) == 2 && c->param == 1 && c->a == 1 && c->f == 1.f);
    const size_t n = r.cmds.size();
    r.qlink(4, 3);                                   // the rest turn nothing while held
    CHECK(r.cmds.size() == n);
    r.press(Control::Shift);                         // SHIFT + touch Q2, let go: TIME back to AUTO
    r.ev(kern::qlink(1), EventKind::Touch);
    r.release(Control::Shift);
    r.ev(kern::qlink(1), EventKind::Untouch);
    c = r.last(Cmd::PerfShape);
    CHECK(c && c->param == 1 && c->a == 1 && c->b == 1);
    r.release(pad(kLp));                             // a held effect still lets go
    c = r.last(Cmd::PerfFx);
    CHECK(c && c->a == 1 && c->b == 0);
    CHECK(r.map.knob_page() == step::KnobPage::Master);
    r.render();
    CHECK(r.sv.perf_held == 0);
    // The tape stop's TIME.
    r.press(pad(kTape));
    r.qlink(1, 2);
    c = r.last(Cmd::PerfShape);
    CHECK(c && c->param == 1 && c->a == 8);
    r.release(pad(kTape));
}

void test_latched() {
    Rig r;
    r.tap(Control::Master);
    r.press(Control::Shift);                         // latch HP SWEEP
    r.tap(pad(kHp));
    r.release(Control::Shift);
    CHECK(r.count(Cmd::PerfFx) == 1 && r.last(Cmd::PerfFx)->b == 127);
    CHECK(r.map.knob_page() == step::KnobPage::Master);
    r.press(pad(kHp));                               // held: its Q-Links, nothing sent
    CHECK(r.count(Cmd::PerfFx) == 1 && r.map.knob_page() == step::KnobPage::PerfFx);
    r.qlink(0, 2);
    CHECK(r.last(Cmd::PerfShape) && r.last(Cmd::PerfShape)->a == 2 && r.last(Cmd::PerfShape)->f > 0.f);
    r.release(pad(kHp));                             // turned: still latched
    CHECK(r.count(Cmd::PerfFx) == 1);
    r.press(Control::Shift);                         // SHIFT + hold and turn: still latched too
    r.press(pad(kHp));
    r.release(Control::Shift);
    r.qlink(1, 2);
    r.release(pad(kHp));
    CHECK(r.count(Cmd::PerfFx) == 1);
    r.tap(pad(kHp));                                 // a tap lets go
    CHECK(r.count(Cmd::PerfFx) == 2 && r.last(Cmd::PerfFx)->a == 2 && r.last(Cmd::PerfFx)->b == 0);
    r.press(Control::Shift);                         // latch again; SHIFT + tap: off, as before
    r.tap(pad(kHp));
    r.tap(pad(kHp));
    r.release(Control::Shift);
    CHECK(r.count(Cmd::PerfFx) == 4 && r.last(Cmd::PerfFx)->b == 0);
}

void test_two_pads() {
    Rig r;
    r.tap(Control::Master);
    r.press(pad(kLp));
    r.press(pad(kHp));                               // the newest pad's effect
    CHECK(r.map.knob_page() == step::KnobPage::PerfFx);
    r.qlink(0, 1);
    CHECK(r.last(Cmd::PerfShape)->a == 2);
    r.release(pad(kHp));                             // the other one still held: its Q-Links
    r.qlink(0, 1);
    CHECK(r.last(Cmd::PerfShape)->a == 1);
    r.release(pad(kLp));
    CHECK(r.map.knob_page() == step::KnobPage::Master);
}

void test_clip() {
    Rig r;
    r.tap(Control::Clip);
    r.press(pad(6));                                 // CLIP column 7 row 1: LP SWEEP
    CHECK(r.last(Cmd::PerfFx) && r.last(Cmd::PerfFx)->a == 1);
    CHECK(r.map.knob_page() == step::KnobPage::PerfFx);
    r.qlink(0, 1);
    CHECK(r.last(Cmd::PerfShape) && r.last(Cmd::PerfShape)->a == 1);
    r.release(pad(6));
    CHECK(r.map.knob_page() != step::KnobPage::PerfFx);
}

}  // namespace

int main() {
    test_hold_and_turn();
    test_latched();
    test_two_pads();
    test_clip();
    std::printf("test_surface_perfshape: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
