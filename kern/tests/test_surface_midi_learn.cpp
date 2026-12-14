// MIDI learn on the panel (BACKLOG SM20; personalities/step/learn.cpp, docs/concept/36-midi-learn.md):
// with MIDI LEARN on, touching a Q-Link names its knob for the engine (Cmd::MidiLearn, kOpPick), DELETE +
// touch takes its controller away (kOpUnbind); off, a touch sends nothing of the kind. The target is
// what the knob turns on its page: TRACK (the selected track's param, or a held track's), MIXER, MASTER.
#include <cstdio>
#include <vector>
#include "core/midi_learn.hpp"
#include "core/params.hpp"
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
using namespace kern::midi_learn;

namespace {

struct Rig {
    step::StepMap map;
    std::vector<Command> cmds;
    EngineView* v = new EngineView{};
    uint64_t t = 1000 * kMs;

    Rig() {
        map.set_sink({this, &Rig::push});
        v->version = kViewVersion;
        v->track_count = 8;
        v->queued_pattern = 255;
        v->bpm = 120.f;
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
    void touch(int k) { ev(qlink(k), EventKind::Touch); ev(qlink(k), EventKind::Untouch); }
    void learn(int state) { v->learn_state = uint8_t(state); sync(); }
    const Command* last() const {
        for (auto it = cmds.rbegin(); it != cmds.rend(); ++it)
            if (it->type == Cmd::MidiLearn) return &*it;
        return nullptr;
    }
    int count() const {
        int n = 0;
        for (const auto& c : cmds) n += c.type == Cmd::MidiLearn;
        return n;
    }
};

void test_off_and_track() {
    Rig r;
    r.touch(0);
    CHECK(r.count() == 0);                          // learn off: a touch is a touch
    r.learn(kStateWaitKnob);
    r.touch(0);                                     // TRACK page, bank 0: SOUND Q1
    const Command* c = r.last();
    CHECK(c && c->a == kOpPick && c->param == kSelParam && c->step == 0);
    r.touch(2);
    c = r.last();
    CHECK(r.count() == 2 && c->param == kSelParam && c->step == 2);
    // A track select button held: that track, fixed.
    r.press(track_sel(2));
    r.touch(4);
    c = r.last();
    CHECK(c->a == kOpPick && c->param == kTrackParam && c->step == 4 && c->track == 2);
    r.release(track_sel(2));
    // DELETE + touch: unmap.
    r.press(Control::Delete);
    r.touch(1);
    c = r.last();
    CHECK(c->a == kOpUnbind && c->param == kSelParam && c->step == 1);
    r.release(Control::Delete);
    // The engine may be waiting for a controller already: still a pick (it replaces the knob).
    r.learn(kStateWaitCc);
    r.touch(3);
    CHECK(r.last()->a == kOpPick && r.last()->step == 3);
}

void test_pages() {
    Rig r;
    r.learn(kStateWaitKnob);
    r.tap(Control::Mixer);
    r.touch(2);                                     // MIXER, LEVEL: track 3's fader
    const Command* c = r.last();
    CHECK(c && c->param == kLevel && c->track == 2);
    r.tap(Control::Master);
    r.touch(1);                                     // MASTER bank 1, Q2: FILTER
    c = r.last();
    CHECK(c->param == kMaster && c->step == kMFilter);
    r.touch(0);
    CHECK(r.last()->param == kMaster && r.last()->step == kMVolume);
    r.touch(2);                                     // ENERGY: no controller (kind none; the engine says so)
    CHECK(r.last()->param == kNone);
    r.touch(3);                                     // TRANSPOSE
    CHECK(r.last()->param == kNone);
}

}  // namespace

int main() {
    test_off_and_track();
    test_pages();
    std::printf("test_surface_midi_learn: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
