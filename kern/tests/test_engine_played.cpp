// CAPTURE (WM11, engine/record.cpp): COPY + REC writes the notes just played (REC off) into the
// playing pattern: placement and swing, the length played (1, 2, 4, 8 bars from the first note's
// bar line) and a short track lengthened with its steps repeated, a 2X track keeping the last
// bars, the ARP's and note repeat's notes, held lengths, one undo step, a second CAPTURE adding
// nothing, nothing kept across PLAY from the top or while REC is on, and the panel's COPY + REC.
#include <cmath>
#include <cstring>
#include <vector>

#include "engine_check.hpp"
#include "machines/repeat.hpp"
#include "personalities/step/step_map.hpp"

using namespace kern;
using namespace kern::test;

namespace {

constexpr double kTf = 44100.0 * 60.0 / (120.0 * 96.0);   // frames per tick at 120 BPM

struct Rig {
    Engine* e = nullptr;
    EngineView* v = nullptr;
    uint64_t f0 = 0;
    float buf[2 * Engine::kBlock] = {};
    Rig() {
        e = make_engine(false);
        v = new EngineView;
        e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 120.0f));
        run_blocks(*e, 1);
        e->build_view(*v);
    }
    ~Rig() {
        delete v;
        delete e;
    }
    void send(const Command& c) { e->command(c); }
    void to(uint64_t frame) {
        while (e->frame() < frame) {
            const uint64_t left = frame - e->frame();
            e->render(buf, int(left < uint64_t(Engine::kBlock) ? left : uint64_t(Engine::kBlock)));
        }
        e->build_view(*v);
    }
    void at_tick(double tick) { to(f0 + uint64_t(std::llround(tick * kTf))); }
    void play() {
        send(cmd(Cmd::PlayFromTop));
        f0 = e->frame();
    }
    void note(int t, double tick, int n, int vel, double held_ticks) {
        at_tick(tick);
        send(cmd(Cmd::NoteOn, t, 0, 0, n, vel));
        at_tick(tick + held_ticks);
        send(cmd(Cmd::NoteOff, t, 0, 0, n));
    }
    void capture() {
        send(cmd(Cmd::CapturePlayed));
        to(e->frame() + 64);
    }
    const Step& step(int t, int s) const { return step_at(e->project(), e->project().pattern, t, s); }
    int length(int t) const { return track_slot(e->project(), e->project().pattern, t).length; }
    int trigs(int t) const {
        int n = 0;
        for (int s = 0; s < kTrackSteps; s++) n += step(t, s).trig();
        return n;
    }
    bool toast(const char* s) const { return std::strstr(v->toast, s) != nullptr; }
};

constexpr int kVa = 4;   // a VA track: notes and lengths matter

// One bar played (the second): the notes at their steps, as REC's 1/16 would, nothing else; the
// pattern did not have them before; UNDO takes the capture back whole.
void test_one_bar() {
    Rig r;
    r.play();
    r.note(kVa, 16 * 24 + 2 * 24 + 3, 60, 90, 30);    // step 2, a bit late
    r.note(kVa, 16 * 24 + 6 * 24 - 5, 63, 70, 48);    // step 6, early, two steps held
    r.note(kVa, 16 * 24 + 9 * 24 + 1, 67, 110, 5);    // step 9, short
    r.at_tick(16 * 24 + 12 * 24);
    CHECK(r.trigs(kVa) == 0);   // not recorded: REC was off
    r.capture();
    CHECK(r.toast("Captured 3 notes, 1 bar, 1 track"));
    CHECK(r.length(kVa) == 16);
    CHECK(r.trigs(kVa) == 3);
    CHECK(r.step(kVa, 2).trig() && r.step(kVa, 2).note == 60 && r.step(kVa, 2).velocity == 90);
    CHECK(r.step(kVa, 6).trig() && r.step(kVa, 6).note == 63 && r.step(kVa, 6).velocity == 70);
    CHECK(r.step(kVa, 9).trig() && r.step(kVa, 9).note == 67);
    CHECK(r.step(kVa, 2).micro == 0 && r.step(kVa, 6).micro == 0);   // record quantize 1/16
    CHECK(std::fabs(length_steps(r.step(kVa, 6).length) - 2.0f) < 0.01f);   // held 48 ticks
    CHECK(length_steps(r.step(kVa, 9).length) < 0.5f);
    // Again: nothing new.
    r.capture();
    CHECK(r.toast("in the pattern already"));
    r.send(cmd(Cmd::Undo));
    r.to(r.e->frame() + 64);
    CHECK(r.trigs(kVa) == 0);
}

// Quantize off keeps the ticks; swing: a note on a swung line goes to that line, not the next.
void test_quantize_swing() {
    Rig r;
    r.send(cmd(Cmd::SetRecQuantize, 0, 0, 0, 0));
    r.send(cmd(Cmd::MasterNudge, 0, 0, kMSwing, 0, 0, 1.0f));   // 75 %: odd steps 12 ticks late
    r.play();
    r.note(kVa, 24 + 12 + 2, 60, 100, 10);   // step 1 swung (36) + 2
    r.note(kVa, 4 * 24 - 4, 62, 100, 10);    // step 4, 4 early
    r.at_tick(6 * 24);
    r.capture();
    CHECK(r.step(kVa, 1).trig() && r.step(kVa, 1).micro == 2);
    CHECK(!r.step(kVa, 2).trig());
    CHECK(r.step(kVa, 4).trig() && r.step(kVa, 4).micro == -4);
}

// Two bars played: the 16-step track becomes 32, its own step repeating in the new bar, so the
// pattern sounds as before plus what was played. Bars from the first note's bar line.
void test_lengthen() {
    Rig r;
    r.send(cmd(Cmd::SetStep, kVa, 0, 0, 1));   // the track's own trig on step 0
    r.play();
    r.at_tick(2 * 16 * 24);                    // bar 3 (the pattern loops, the count goes on)
    r.note(kVa, 2 * 16 * 24 + 4 * 24, 60, 100, 10);   // bar 3 step 4
    r.note(kVa, 3 * 16 * 24 + 12 * 24, 62, 100, 10);  // bar 4 step 12
    r.at_tick(4 * 16 * 24 - 24);
    r.capture();
    CHECK(r.toast("Captured 2 notes, 2 bars, 1 track"));
    CHECK(r.length(kVa) == 32);
    CHECK(r.step(kVa, 0).trig() && r.step(kVa, 16).trig());   // its own step, in both bars
    CHECK(r.step(kVa, 4).trig() && r.step(kVa, 4).note == 60);
    CHECK(r.step(kVa, 28).trig() && r.step(kVa, 28).note == 62);
    CHECK(r.trigs(kVa) == 4);
    // Three bars: 4. A 2X track holds 2 bars (64 steps): the last two.
    Rig q;
    q.send(cmd(Cmd::SetTrackSpeed, kVa, 0, 0, kSpeedX2));
    q.send(cmd(Cmd::SetTrackLength, 3, 0, 0, 16));
    q.play();
    q.note(kVa, 0 * 24 + 1, 60, 100, 5);          // bar 1: not kept on the 2X track
    q.note(3, 0 * 24 + 1, 48, 100, 5);            // bar 1 on a 1X track
    q.note(kVa, 16 * 24 + 8 * 24, 62, 100, 5);    // bar 2 step 8: 2X step 16 + 16
    q.note(kVa, 2 * 16 * 24 + 0 * 24, 64, 100, 5);   // bar 3 step 0: 2X step 64 -> 0 (64 long)
    q.at_tick(2 * 16 * 24 + 4 * 24);
    CHECK(q.v->capture_notes == 3 && q.v->capture_tracks == ((1ull << 3) | (1ull << kVa)));
    CHECK(q.v->capture_min_bars == 2 && q.v->capture_bars == 4);
    q.capture();
    CHECK(q.length(kVa) == 64);
    CHECK(q.length(3) == 64);   // 1X, 4 bars
    CHECK(q.step(kVa, 48).trig() && q.step(kVa, 48).note == 62);   // bar 2 = the 2X track's second half
    CHECK(q.step(kVa, 0).trig() && q.step(kVa, 0).note == 64);
    CHECK(q.trigs(kVa) == 2);
    CHECK(q.step(3, 0).trig() && q.step(3, 0).note == 48);
}

// The ARP's notes are kept (not the keys); note repeat's hits too.
void test_arp_and_roll() {
    Rig r;
    r.send(cmd(Cmd::SelectTrack, kVa));
    r.send(cmd(Cmd::ArpToggle, kVa, 0, 0, 1));
    r.send(cmd(Cmd::SetArpField, kVa, 0, int(ArpField::Rate), 3));   // 1/16
    r.play();
    r.at_tick(4 * 24);
    r.send(cmd(Cmd::NoteOn, kVa, 0, 0, 60, 100));
    r.at_tick(8 * 24 - 2);
    r.send(cmd(Cmd::NoteOff, kVa, 0, 0, 60));
    r.at_tick(9 * 24);
    r.capture();
    CHECK(r.trigs(kVa) >= 2);
    CHECK(r.step(kVa, 4).trig() && r.step(kVa, 4).note == 60);
    Rig q;
    q.send(cmd(Cmd::RepeatRate, 0, 0, 0, int(mach::RepeatLength::sixteenth)));
    q.play();
    q.at_tick(4 * 24);
    q.send(cmd(Cmd::NoteRepeat, 2, 0, 1, 64, 100));
    q.at_tick(8 * 24 - 2);
    q.send(cmd(Cmd::NoteRepeat, 2, 0, 0, 64));
    q.at_tick(9 * 24);
    q.capture();
    CHECK(q.trigs(2) == 4);
    for (int s = 4; s < 8; s++) CHECK(q.step(2, s).trig());
}

// Nothing kept: across PLAY from the top, while stopped before play, with REC on (REC writes).
void test_nothing() {
    Rig r;
    r.capture();
    CHECK(r.toast("nothing played"));
    r.play();
    r.note(kVa, 2 * 24, 60, 100, 10);
    r.play();   // from the top: the count starts again
    r.at_tick(4 * 24);
    r.capture();
    CHECK(r.toast("nothing played") && r.trigs(kVa) == 0);
    r.note(kVa, 6 * 24, 60, 100, 10);
    r.send(cmd(Cmd::Stop));
    r.to(r.e->frame() + 4096);
    r.capture();   // stopped: what was played before STOP is still there
    CHECK(r.trigs(kVa) == 1 && r.step(kVa, 6).trig());
    Rig q;
    q.send(cmd(Cmd::RecordArm, 0, 0, 0, 1, 0));
    q.play();
    q.at_tick(2 * 24);
    q.capture();
    CHECK(q.toast("REC is on"));
}

// The panel: COPY + REC sends CAPTURE (and not REC); the notes go in.
void test_panel() {
    Rig r;
    step::StepMap map;
    std::vector<Command> sent;
    struct Sink {
        static bool push(void* u, const Command& c) {
            auto* s = static_cast<std::pair<Rig*, std::vector<Command>*>*>(u);
            s->second->push_back(c);
            s->first->e->command(c);
            return true;
        }
    };
    std::pair<Rig*, std::vector<Command>*> ctx{&r, &sent};
    map.set_sink({&ctx, &Sink::push});
    uint64_t now = 1000 * step::kMs;
    auto ev = [&](Control c, EventKind k, int v) {
        ControlEvent e{};
        e.control = c;
        e.kind = k;
        e.value = int16_t(v);
        map.on_event(e, now);
        now += 30 * step::kMs;
        r.to(r.e->frame() + 64);
        map.on_view(*r.v, now);
    };
    map.on_view(*r.v, now);
    r.play();
    r.note(0, 2 * 24, 60, 100, 10);
    r.at_tick(4 * 24);
    ev(Control::Copy, EventKind::Press, 100);
    ev(Control::Rec, EventKind::Press, 100);
    ev(Control::Rec, EventKind::Release, 0);
    ev(Control::Copy, EventKind::Release, 0);
    bool cap = false, arm = false;
    for (const Command& c : sent) {
        cap = cap || c.type == Cmd::CapturePlayed;
        arm = arm || c.type == Cmd::RecordArm;
    }
    CHECK(cap && !arm);
    CHECK(!r.v->recording);
    CHECK(r.step(0, 2).trig());
}

}  // namespace

void test_capture_availability() {
    Rig r;
    r.play();
    r.note(0, 24, 60, 100, 8);
    r.note(1, 2 * 24, 62, 100, 8);
    r.e->build_view(*r.v);
    CHECK(r.v->capture_notes == 2 && r.v->capture_tracks == 3);
    CHECK(r.v->capture_bars == 1 && r.v->capture_min_bars == 1);
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 1));
    r.e->build_view(*r.v);
    CHECK(r.v->capture_notes == 0);
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 0));
    r.send(cmd(Cmd::PlayFromTop));
    r.e->build_view(*r.v);
    CHECK(r.v->capture_notes == 0);
    // Eight bars follows the meter: in 3/4, input older than 96 sixteenths expires.
    r.send(cmd(Cmd::SetMeter, 0, 0, 0, 3, 0));
    r.play();
    r.note(0, 24, 60, 100, 8);
    r.at_tick(100 * 24);
    CHECK(r.v->capture_notes == 0 && r.v->capture_tracks == 0);
}

int main() {
    test_one_bar();
    test_quantize_swing();
    test_lengthen();
    test_arp_and_roll();
    test_nothing();
    test_panel();
    test_capture_availability();
    return finish("test_engine_played");
}
