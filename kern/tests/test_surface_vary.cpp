// MUTATE and GEN on the panel (docs/concept/20-mutate-gen.md): MASTER row 3 pads 7 / 8 and CLIP row 3
// columns 3 / 4; SHIFT = ALL; DELETE + pad = REVERT; jog push = KEEP while a candidate plays; a pad
// held + Q-Link 1 AMOUNT / DENSITY, Q-Link 2 EVOLVE, Q-Link 3 KIND; MUTATE and GEN carry the NOTE pads' key; the pads light.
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
        v->mutate_amount = 30;
        v->gen_density = 50;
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
constexpr int kMutatePad = 18, kGenPad = 19;        // MASTER row 3 columns 3 / 4 (WM10)
constexpr int kClipMutate = 18, kClipGen = 19;      // CLIP row 3 columns 3 / 4

void test_master_pads() {
    Rig r;
    r.tap(Control::Master);
    CHECK(r.map.mode() == Mode::Master);
    r.tap(pad(kMutatePad));
    const Command* c = r.last(Cmd::Mutate);
    CHECK(c && c->track == 0 && c->a == 0);
    r.press(Control::Shift);
    r.tap(pad(kMutatePad));
    r.release(Control::Shift);
    c = r.last(Cmd::Mutate);
    CHECK(c && c->a == 1 && r.count(Cmd::Mutate) == 2);   // MUTATE ALL
    r.tap(pad(kGenPad));
    c = r.last(Cmd::Generate);
    CHECK(c && c->a == 0);
    // The NOTE pads' default key: C major (MAJOR on C): C D E F G A B, root 0.
    CHECK(c && (c->b & 0xFFF) == ((1 << 0) | (1 << 2) | (1 << 4) | (1 << 5) | (1 << 7) | (1 << 9) | (1 << 11)));
    CHECK(c && ((c->b >> 12) & 15) == 0);
    r.press(Control::Shift);
    r.tap(pad(kGenPad));
    r.release(Control::Shift);
    CHECK(r.last(Cmd::Generate)->a == 1);   // GEN ALL
    // DELETE + either pad reverts.
    r.press(Control::Delete);
    r.tap(pad(kGenPad));
    r.release(Control::Delete);
    c = r.last(Cmd::VaryEnd);
    CHECK(c && c->a == 0);
    CHECK(r.count(Cmd::Generate) == 2);
}

void test_jog_push_keeps() {
    Rig r;
    r.tap(Control::Master);
    r.tap(Control::JogPush);
    CHECK(r.count(Cmd::VaryEnd) == 0);   // nothing playing: push does nothing here
    r.v->vary_kind = 1;
    r.v->vary_tracks = 1;
    r.v->vary_seq = 1;
    r.sync();
    r.tap(Control::JogPush);
    const Command* c = r.last(Cmd::VaryEnd);
    CHECK(c && c->a == 1);
    r.tap(Control::StepSeq);                 // in any pad mode
    r.tap(Control::JogPush);
    CHECK(r.count(Cmd::VaryEnd) == 2);
}

void test_hold_and_turn() {
    Rig r;
    r.tap(Control::Master);
    r.press(pad(kMutatePad));
    CHECK(r.map.knob_page() == step::KnobPage::Vary);
    r.render();
    CHECK(r.sv.vary_held == 1 && r.sv.knob_page == uint8_t(step::KnobPage::Vary));
    r.qlink(0, 1);
    const Command* c = r.last(Cmd::VarySet);
    CHECK(c && c->param == 0 && c->b == 1 && c->a >= 1);
    r.qlink(1, 2);   // two detents: one EVOLVE value
    c = r.last(Cmd::VarySet);
    CHECK(c && c->param == 1 && c->a == 1 && c->b == 1);
    const int n = r.count(Cmd::VarySet);
    r.qlink(2, 3);   // Q3 picks the kind of the next press (here, so nothing is sent)
    CHECK(r.count(Cmd::VarySet) == n);
    CHECK(((r.last(Cmd::Mutate)->b >> 16) & 15) == 0);   // this press: MIX
    r.release(pad(kMutatePad));
    CHECK(r.map.knob_page() == step::KnobPage::Master);
    r.render();
    CHECK(r.sv.vary_held == 0);
    // GEN held: Q1 is DENSITY, Q2 nothing.
    r.press(pad(kGenPad));
    r.qlink(0, -1);
    c = r.last(Cmd::VarySet);
    CHECK(c && c->param == 2 && c->a <= -1);
    const int m = r.count(Cmd::VarySet);
    r.qlink(1, 4);
    CHECK(r.count(Cmd::VarySet) == m);
    r.release(pad(kGenPad));
    // Turned while held: still one MUTATE / GEN press each, sent on the press.
    CHECK(r.count(Cmd::Mutate) == 1 && r.count(Cmd::Generate) == 1);
    // The next MUTATE carries the kind Q3 picked (three detents: one value, ROTATE <) and the key.
    r.tap(pad(kMutatePad));
    c = r.last(Cmd::Mutate);
    CHECK(c && ((c->b >> 16) & 15) == 1 && (c->b & 0xFFF) != 0);
    r.press(pad(kMutatePad));
    r.qlink(2, -40);   // held at MIX, not wrapped
    r.release(pad(kMutatePad));
    r.tap(pad(kMutatePad));
    CHECK(((r.last(Cmd::Mutate)->b >> 16) & 15) == 0);
}

void test_clip_layout() {
    Rig r;
    r.tap(Control::Clip);
    CHECK(r.map.mode() == Mode::Clip);
    CHECK(step::clip_master_pad(kClipMutate) == 22 && step::clip_master_pad(kClipGen) == 23);   // MUTATE, GEN
    CHECK(step::master_live_pad(kMutatePad) == 22 && step::master_live_pad(kGenPad) == 23);
    r.tap(pad(kClipMutate));
    r.tap(pad(kClipGen));
    CHECK(r.count(Cmd::Mutate) == 1 && r.count(Cmd::Generate) == 1);
    CHECK(r.count(Cmd::QueuePattern) == 0);
    r.press(pad(kClipGen));
    CHECK(r.map.knob_page() == step::KnobPage::Vary);
    r.release(pad(kClipGen));
}

void test_lights() {
    Rig r;
    r.tap(Control::Master);
    r.render();
    const int idle_m = r.sum(kMutatePad), idle_g = r.sum(kGenPad);
    CHECK(idle_m > 0 && idle_g > 0);       // dim, never dark: the player finds them
    r.v->vary_kind = 2;                     // a GEN candidate, a fresh draw
    r.v->vary_seq = 1;
    r.v->vary_tracks = 1;
    r.sync();
    r.render();
    CHECK(r.sum(kGenPad) > idle_g);         // the flash of a new draw
    CHECK(r.sum(kMutatePad) == idle_m);
    r.t += 400 * kMs;
    r.render();
    CHECK(r.sum(kGenPad) > idle_g);         // its candidate plays: breathing above dim
    r.tap(Control::Clip);
    r.render();
    CHECK(r.sum(kClipGen) > 0 && r.sum(kClipMutate) > 0);
}

}  // namespace

int main() {
    test_master_pads();
    test_jog_push_keeps();
    test_hold_and_turn();
    test_clip_layout();
    test_lights();
    std::printf("test_surface_vary: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
