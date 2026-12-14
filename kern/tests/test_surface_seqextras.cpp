// The sequencer extras on the panel (docs/concept/41-sequencer-extras.md §9, SQ5a): LOCK, LIVE RND and
// EUCLID on MASTER / CLIP pads, the MOD page, COPY RANGE, the mute states, the tempo ramp and VARISPEED.
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <vector>
#include "core/mod.hpp"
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
constexpr int kLockPad = 20, kLiveRndPad = 21, kEuclidPad = 34;

void test_lock() {
    Rig r;
    r.tap(Control::Master);
    r.tap(pad(kLockPad));
    const Command* c = r.last(Cmd::Lock);
    CHECK(c && c->a == 0);
    r.press(Control::Delete);
    r.tap(pad(kLockPad));
    r.release(Control::Delete);
    c = r.last(Cmd::Lock);
    CHECK(c && c->a == 1 && r.count(Cmd::Lock) == 2);
    r.t += 600 * kMs;   // the DELETE's flash is over
    r.render();
    const int dim = r.sum(kLockPad);
    r.v->lock_on = 1;
    r.sync();
    r.render();
    CHECK(r.sum(kLockPad) > dim);   // a sound kept glows
    CHECK(step::clip_master_pad(kLockPad) == step::kLockPad && step::master_live_pad(kEuclidPad) == step::kEuclidPad);
}

void test_live_rnd() {
    Rig r;
    r.tap(Control::Master);
    r.tap(pad(kLiveRndPad));
    const Command* c = r.last(Cmd::LiveRnd);
    CHECK(c && c->track == 0 && c->a == kLiveRndMax);   // the selected track plays 16 at random
    r.v->live_rnd[0] = uint8_t(kLiveRndMax);
    r.sync();
    r.tap(pad(kLiveRndPad));
    CHECK(r.last(Cmd::LiveRnd)->a == 0);                 // again: off
    r.press(Control::Shift);
    r.tap(pad(kLiveRndPad));
    r.release(Control::Shift);
    c = r.last(Cmd::LiveRnd);
    CHECK(c && c->track == 255 && c->a == kLiveRndMax);   // SHIFT: every track (none armed: all at 16)
    // Held + Q1: N.
    for (int t = 0; t < kMaxTracks; ++t) r.v->live_rnd[t] = 0;
    r.sync();
    r.press(pad(kLiveRndPad));   // the press arms 16
    CHECK(r.map.knob_page() == step::KnobPage::Seq);
    const int before = r.count(Cmd::LiveRnd);
    r.qlink(0, -2);              // two detents: one step down
    c = r.last(Cmd::LiveRnd);
    CHECK(r.count(Cmd::LiveRnd) == before + 1 && c && c->a == 15 && c->track == 0);
    r.release(pad(kLiveRndPad));
    CHECK(r.map.knob_page() != step::KnobPage::Seq);
}

void test_euclid() {
    Rig r;
    r.tap(Control::Master);
    r.press(pad(kEuclidPad));
    CHECK(r.map.knob_page() == step::KnobPage::Seq);
    r.qlink(0, 3);    // HITS 4 -> 7
    r.qlink(1, 2);    // ROTATE 0 -> 2
    r.qlink(2, 8);    // STEPS 0 -> 8
    CHECK(r.count(Cmd::Euclid) == 0);   // the release writes
    r.release(pad(kEuclidPad));
    const Command* c = r.last(Cmd::Euclid);
    CHECK(c && c->a == 7 && c->param == 2 && c->b == 8 && c->step == 0 && c->track == 0);
    r.press(Control::Shift);
    r.press(pad(kEuclidPad));
    r.release(Control::Shift);
    r.release(pad(kEuclidPad));
    c = r.last(Cmd::Euclid);
    CHECK(r.count(Cmd::Euclid) == 2 && c && c->step == 1 && c->a == 7);   // SHIFT at the press: add
    r.tap(pad(kEuclidPad));   // a tap writes with what was set
    CHECK(r.count(Cmd::Euclid) == 3);
}

void test_mod_page() {
    Rig r;
    r.press(Control::Shift);
    r.tap(Control::Mixer);
    r.release(Control::Shift);
    CHECK(r.map.knob_page() == step::KnobPage::Mod);
    r.qlink(0, 2);   // MOD 1 SHAPE, one per two detents
    const Command* c = r.last(Cmd::ModSet);
    CHECK(c && c->param == mod_param(0, ModField::Shape) && c->a == 1 && c->b == 1 && c->track == 0);
    r.qlink(3, 4);   // MOD 1 RATE: the FX bank's knob while it is not FREE: nothing
    CHECK(r.count(Cmd::ModSet) == 1);
    r.v->sel_mod[0][1] = kModFree;
    r.sync();
    r.qlink(3, 3);   // FREE: two a detent
    c = r.last(Cmd::ModSet);
    CHECK(c && c->param == mod_param(0, ModField::Rate) && c->a == 6);
    r.qlink(6, 5);   // MOD 2 DEPTH, one a detent
    c = r.last(Cmd::ModSet);
    CHECK(c && c->param == mod_param(1, ModField::Depth) && c->a == 5);
    r.qlink(7, 2);   // MOD 2 DEST
    CHECK(r.last(Cmd::ModSet)->param == mod_param(1, ModField::Dest) && r.last(Cmd::ModSet)->a == 1);
    r.qlink(5, 2);   // MOD 2 RATE on the bars: eight values across the byte
    CHECK(r.last(Cmd::ModSet)->param == mod_param(1, ModField::Rate) && r.last(Cmd::ModSet)->a == 16);
    r.press(Control::Shift);
    r.qlink(4, 2);   // SHIFT + Q5: MOD 2 RETRIG
    CHECK(r.last(Cmd::ModSet)->param == mod_param(1, ModField::Retrig));
    r.qlink(5, 2);   // SHIFT + Q6: MOD 2 FREE
    CHECK(r.last(Cmd::ModSet)->param == mod_param(1, ModField::Free));
    r.tap(Control::Mixer);   // SHIFT + MIXER again closes
    r.release(Control::Shift);
    CHECK(r.map.knob_page() != step::KnobPage::Mod);
}

void test_mute_states() {
    Rig r;
    r.tap(Control::Mixer);
    CHECK(r.map.mode() == Mode::Mixer);
    r.press(Control::Shift);
    r.tap(pad(3));
    r.release(Control::Shift);
    const Command* c = r.last(Cmd::MuteState);
    CHECK(c && c->a == 3 && c->b == 1);   // recall 4
    r.press(Control::Edit);
    r.tap(pad(5));
    r.release(Control::Edit);
    c = r.last(Cmd::MuteState);
    CHECK(c && c->a == 5 && c->b == 0);   // store 6
    r.press(Control::Delete);
    r.tap(pad(7));
    r.release(Control::Delete);
    c = r.last(Cmd::MuteState);
    CHECK(c && c->a == 7 && c->b == 2);   // clear 8
    r.tap(pad(2));
    CHECK(r.count(Cmd::MuteState) == 3);   // a plain press is still the level
}

void test_tempo_ramp_and_varispeed() {
    Rig r;
    r.press(Control::TapTempo);
    CHECK(r.map.knob_page() == step::KnobPage::Tempo);
    r.qlink(1, 4);   // RAMP TO: from the tempo now, a BPM a detent
    r.qlink(2, 4);   // BARS 4 -> 6
    r.tap(Control::JogPush);
    const Command* c = r.last(Cmd::TempoRamp);
    CHECK(c && c->a == 6 && c->f > 120.f);
    r.v->tramp_bars_left_x10 = 40;
    r.sync();
    r.tap(Control::JogPush);   // while it runs: stop
    CHECK(r.last(Cmd::TempoRamp)->a == 0 && r.count(Cmd::TempoRamp) == 2);
    r.qlink(3, 2);   // VARISPEED: 5 tenths a detent
    c = r.last(Cmd::VariSpeed);
    CHECK(c && c->a == 1 && c->b == 10);
    r.press(Control::Shift);
    r.ev(kern::qlink(3), EventKind::Touch);
    r.ev(kern::qlink(3), EventKind::Untouch);
    r.release(Control::Shift);
    c = r.last(Cmd::VariSpeed);
    CHECK(c && c->a == 2);   // SHIFT + touch, let go: back to 0
    // SQ13: Q5 turns the METER's beats (a beat a detent pair), Q6 the beat's note; SHIFT + touch: 4/4
    r.qlink(4, 2);
    c = r.last(Cmd::SetMeter);
    CHECK(c && c->param == 1 && c->a == 1);
    r.qlink(5, -2);
    c = r.last(Cmd::SetMeter);
    CHECK(c && c->param == 2 && c->b == -1);
    r.press(Control::Shift);
    r.ev(kern::qlink(4), EventKind::Touch);
    r.ev(kern::qlink(4), EventKind::Untouch);
    r.release(Control::Shift);
    c = r.last(Cmd::SetMeter);
    CHECK(c && c->param == 0 && c->a == kMeterNumDefault && c->b == kMeterDenDefault);
    r.release(Control::TapTempo);
}

void test_copy_range() {
    Rig r;
    r.tap(Control::StepSeq);
    r.press(Control::Copy);
    r.press(pad(2));          // the first step of the range, held
    r.press(pad(5));          // a second while the first is held: the range ends there
    r.release(pad(5));
    r.release(pad(2));
    CHECK(r.map.knob_page() == step::KnobPage::Seq && r.count(Cmd::CopyRange) == 0);
    r.qlink(0, 4);            // TRANSPOSE +2
    r.qlink(1, -3);           // NUDGE -3
    r.tap(pad(9));            // the destination
    const Command* c = r.last(Cmd::CopyRange);
    CHECK(c && c->track == 0 && c->step == 2 && c->a == 4 && c->param == -1);
    CHECK(c && copy_range_dst(c->b) == 9 && copy_range_transpose(c->b) == 2 && copy_range_nudge(c->b) == -3);
    r.release(Control::Copy);
    CHECK(r.map.knob_page() != step::KnobPage::Seq);
    // A plain COPY of one step is as before.
    r.press(Control::Copy);
    r.tap(pad(1));
    r.tap(pad(4));
    r.release(Control::Copy);
    CHECK(r.count(Cmd::CopyStep) == 1 && r.count(Cmd::CopyRange) == 1);
}

}  // namespace

int main() {
    test_lock();
    test_live_rnd();
    test_euclid();
    test_mod_page();
    test_mute_states();
    test_tempo_ramp_and_varispeed();
    test_copy_range();
    std::printf("test_surface_seqextras: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
