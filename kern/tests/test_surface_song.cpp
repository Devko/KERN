// Kits and song sections on the panel (SQ10, SQ7; docs/concept/21-kits-and-sections.md):
// CLIP or NAVIGATE, a pattern pad held + Q-Link 1 turns its bank's kit (one per two detents);
// NAVIGATE, a chain slot tapped jumps at the pattern's end (on release), held + a Q-Link edits its
// section and does not jump, SHIFT + slot still jumps now on the press, EDIT + slot captures.
#include <cstdio>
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
        v->chain_len = 3;
        v->chain[0] = 0;
        v->chain[1] = 8;
        v->chain[2] = 1;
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
    void turn(int k, int d) { ev(qlink(k), EventKind::Turn, d); }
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
};

Control pad(int n) { return Control(uint16_t(Control::Pad0) + n); }

void test_kit_turn() {
    for (Control mode : {Control::Clip, Control::Navigate}) {
        Rig r;
        r.tap(mode);
        // CLIP: column 2 row 1 is B1 (the bank of 16 A1-B8); NAVIGATE: row 5 col 1 is A1, col 1 of
        // row 6 is B1 (pads 32.. and 40..).
        const int p = mode == Control::Clip ? 1 : 40;
        r.press(pad(p));
        r.cmds.clear();
        r.turn(0, 1);   // half a step
        CHECK(r.count(Cmd::KitSet) == 0);
        r.turn(0, 1);
        const Command* c = r.last(Cmd::KitSet);
        CHECK(c != nullptr && c->a == 1 && c->param == 1 && c->b == 1);   // bank B, a turn of +1
        r.turn(0, -2);
        c = r.last(Cmd::KitSet);
        CHECK(c != nullptr && c->a == 1 && c->b == -1 && r.count(Cmd::KitSet) == 2);
        CHECK(r.count(Cmd::NudgeParam) == 0);   // not the track's knob
        r.release(pad(p));
        r.cmds.clear();
        r.turn(0, 2);   // nothing held: Q-Link 1 is the track's again
        CHECK(r.count(Cmd::KitSet) == 0);
    }
}

void test_slot_hold_and_tap() {
    Rig r;
    r.tap(Control::Navigate);
    r.cmds.clear();
    // Tap slot 2: the jump at the pattern's end, on release.
    r.press(pad(1));
    CHECK(r.count(Cmd::ChainJump) == 0);
    r.render();
    CHECK(r.sv.held_slot == 1);
    r.release(pad(1));
    const Command* j = r.last(Cmd::ChainJump);
    CHECK(j != nullptr && j->a == 1 && j->b == 0);
    r.render();
    CHECK(r.sv.held_slot == 255);
    // Hold slot 3 + Q-Link 6 (TEMPO): a section turn, one value a detent; no jump.
    r.cmds.clear();
    r.press(pad(2));
    r.turn(5, 1);
    const Command* s = r.last(Cmd::SectionSet);
    CHECK(s != nullptr && s->a == 2 && s->param == int(SectionField::Tempo) && s->b == 1 && s->step == 1);
    r.turn(0, 1);   // REPEAT: one per two detents
    CHECK(r.count(Cmd::SectionSet) == 1);
    r.turn(0, 1);
    s = r.last(Cmd::SectionSet);
    CHECK(s != nullptr && s->param == int(SectionField::Repeats) && s->b == 1);
    r.release(pad(2));
    CHECK(r.count(Cmd::ChainJump) == 0);
    // SHIFT + slot: now, on the press.
    r.cmds.clear();
    r.press(Control::Shift);
    r.press(pad(0));
    j = r.last(Cmd::ChainJump);
    CHECK(j != nullptr && j->a == 0 && j->b == 1);
    r.release(pad(0));
    r.release(Control::Shift);
    CHECK(r.count(Cmd::ChainJump) == 1);
    // EDIT + slot: capture.
    r.cmds.clear();
    r.press(Control::Edit);
    r.tap(pad(1));
    r.release(Control::Edit);
    const Command* cap = r.last(Cmd::SectionCapture);
    CHECK(cap != nullptr && cap->a == 1 && r.count(Cmd::ChainJump) == 0);
    // An empty slot pad: nothing.
    r.cmds.clear();
    r.tap(pad(5));
    CHECK(r.cmds.empty());
}

}  // namespace

// WM3-WM5: CLIP's LAUNCH 1 / 2 steer the song: HOLD, NEXT (SHIFT: now), BACK TO SONG (DELETE +
// LAUNCH 1), ARR REC (SHIFT + LAUNCH 1); LAUNCH 1 lit while the engine holds, off with the chain off.
void test_clip_song_buttons() {
    Rig r;
    r.v->chain_on = 1;
    r.sync();
    r.tap(Control::Clip);
    const auto song = [&](int op, int a, int b) {
        const Command* c = r.last(Cmd::Song);
        return c && c->param == op && c->a == a && c->b == b;
    };
    r.tap(launch(0));
    CHECK(song(kSongHold, 2, 0));
    r.tap(launch(1));
    CHECK(song(kSongNext, 2, 0));
    r.press(Control::Shift);
    r.tap(launch(1));
    CHECK(song(kSongNext, 2, 1));
    r.tap(launch(0));
    CHECK(song(kSongArrRec, 2, 0));
    r.release(Control::Shift);
    r.press(Control::Delete);
    r.tap(launch(0));
    CHECK(song(kSongBack, 2, 0));
    r.release(Control::Delete);
    CHECK(r.count(Cmd::Song) == 5 && r.count(Cmd::ChainEnable) == 0);
    // LEDs: dim with the chain on, lit while held, off with the chain off.
    r.render();
    CHECK(r.out.leds[uint16_t(launch(0))] == Led::Dim && r.out.leds[uint16_t(launch(1))] == Led::Dim);
    r.v->song_flags = kSongFlagHold;
    r.sync();
    r.render();
    CHECK(r.out.leds[uint16_t(launch(0))] == Led::On);
    r.v->song_flags = 0;
    r.v->chain_on = 0;
    r.sync();
    r.render();
    CHECK(r.out.leds[uint16_t(launch(0))] == Led::Off && r.out.leds[uint16_t(launch(1))] == Led::Off);
    // In STEP the same buttons stay the step pages.
    r.tap(Control::StepSeq);
    const size_t n = r.cmds.size();
    r.tap(launch(0));
    CHECK(r.count(Cmd::Song) == 5 && r.cmds.size() >= n);
}

int main() {
    test_clip_song_buttons();
    test_kit_turn();
    test_slot_hold_and_tap();
    std::printf("test_surface_song: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
