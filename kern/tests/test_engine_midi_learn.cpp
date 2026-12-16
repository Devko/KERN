// MIDI learn (BACKLOG SM20; core/midi_learn.hpp, engine/midi_learn.cpp, docs/concept/36-midi-learn.md)
// and the rest of MIDI in that came with it (MI8 channel filter, MI9 mod wheel, channel pressure,
// sustain). The map: bind and replace rules, the file's text. The engine: learn on, a picked knob
// takes the next control change (any channel and port, with MIDI IN off too), the controller then
// turns that knob (every target kind), DELETE + touch and CLEAR MAP forget, a learned number beats
// the built-in meaning of CC 1 and CC 64, MIDI CH filters SELECTED's notes but not a learned CC,
// the sustain pedal holds the notes, the wheel survives a key-up.
#include <cstring>
#include <vector>

#include "core/midi_in.hpp"
#include "core/midi_learn.hpp"
#include "core/settings.hpp"
#include "engine/pressure.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;
using namespace kern::midi_learn;

namespace {

Command in(int status, int d1, int d2, int src = 0) { return cmd(Cmd::MidiIn, 0, 0, d1, status, d2 | src << 8); }
Command learn(int op, Target t = {}) { return cmd(Cmd::MidiLearn, t.track, t.id, t.kind, op); }

void test_map() {
    Map m;
    CHECK(bind(m, 0, 74, {kSelParam, 3, 0}) && m.n == 1);
    CHECK(bind(m, 0, 74, {kMaster, 1, 0}) && m.n == 1 && m.e[0].t.kind == kMaster);   // the controller's old target goes
    CHECK(bind(m, 2, 21, {kMaster, 1, 0}) && m.n == 1 && m.e[0].cc == 21);             // the target's old controller goes
    CHECK(bind(m, 0, 21, {kMacro, 2, 0}) && m.n == 2);                                 // another channel: both live
    CHECK(find(m, 2, 21) >= 0 && find(m, 0, 21) >= 0 && find(m, 1, 21) < 0);
    CHECK(bind(m, 0, 21, {kMacro, 2, 0}) && m.n == 2);                                 // the same pair again: no duplicate
    CHECK(!bind(m, 0, 120, {kMacro, 0, 0}) && !bind(m, 0, 123, {kMacro, 0, 0}));        // channel mode messages are not knobs
    CHECK(!bind(m, 16, 5, {kMacro, 0, 0}) && !bind(m, 0, 5, {kMacro, 8, 0}) && !bind(m, 0, 5, {kSelParam, 24, 0}));
    CHECK(!bind(m, 0, 5, {kLevel, 0, 64}) && !bind(m, 0, 5, {kSend, 3, 0}) && !bind(m, 0, 5, {kNone, 0, 0}));
    CHECK(unbind(m, {kMacro, 2, 0}) == 1 && unbind(m, {kMacro, 2, 0}) == 0 && m.n == 1);
    // Full: a new pair is refused, a replacement is not.
    Map g;
    for (int i = 0; i < kMapMax; ++i) CHECK(bind(g, i / 16, 10 + i % 16, {kTrackParam, uint8_t(i % kParams), uint8_t(i / 24)}));
    CHECK(g.n == kMapMax && !bind(g, 0, 100, {kMaster, 0, 0}) && g.n == kMapMax);
    CHECK(bind(g, 0, 10, {kMaster, 0, 0}) && g.n == kMapMax);   // 0/10 was taken: it is replaced
}

void test_text() {
    Map m;
    CHECK(bind(m, 0, 74, {kSelParam, 3, 0}));
    CHECK(bind(m, 1, 21, {kMaster, 6, 0}));
    CHECK(bind(m, 15, 119, {kMaster2, 2, 0}));
    CHECK(bind(m, 0, 1, {kMacro, 7, 0}));
    CHECK(bind(m, 2, 7, {kLevel, 0, 4}));
    CHECK(bind(m, 2, 10, {kPan, 0, 63}));
    CHECK(bind(m, 3, 91, {kSend, 2, 9}));
    CHECK(bind(m, 3, 92, {kTrackParam, 23, 1}));
    char text[kTextMax];
    const size_t n = write(m, text, sizeof text);
    CHECK(n > 0 && n < 400);
    Map r;
    parse(r, text, n);
    CHECK(r.n == m.n);
    for (int i = 0; i < m.n; ++i) {
        const int j = find(r, m.e[i].ch, m.e[i].cc);
        CHECK(j >= 0 && same(r.e[j].t, m.e[i].t));
    }
    // Lines this build cannot place, junk and out-of-range numbers are dropped, the rest read.
    const char junk[] = "# comment\nCC 1 5 NOSUCH 3\nCC 17 5 MACRO 1\nCC 1 5 MACRO 9\nCC 1 5 LEVEL 0\nCC 1 5 LEVEL 65\nxx\n"
                        "CC 1 120 MACRO 1\nCC 1 6 MACRO 1\nCC 2 7 TRACKPARAM 3\n";
    parse(r, junk, sizeof junk - 1);
    CHECK(r.n == 1 && r.e[0].cc == 6 && r.e[0].t.kind == kMacro && r.e[0].t.id == 1);
    parse(r, "", 0);
    CHECK(r.n == 0);
    char small[8];
    CHECK(write(m, small, sizeof small) == 0);   // does not fit: nothing half written
}

EngineView* view(Engine& e) {
    static EngineView v;
    e.build_view(v);
    return &v;
}

void test_learn_flow() {
    Engine* e = make_engine(false);
    run_blocks(*e, 2);
    CHECK(view(*e)->learn_state == kStateOff && view(*e)->learn_maps == 0 && view(*e)->set_midi_chan == 0);
    // Learn off: a touched knob and a controller do nothing.
    e->command(learn(kOpPick, {kSelParam, 5, 0}));
    e->command(in(0xB0, 21, 100));
    CHECK(view(*e)->learn_state == kStateOff && e->midi_map_now().n == 0);
    // On: waits for a knob. A controller moved first: a hint, no binding.
    e->command(settings::command(settings::kMidiLearn, 1));
    CHECK(view(*e)->learn_state == kStateWaitKnob);
    e->command(in(0xB0, 21, 100));
    CHECK(e->midi_map_now().n == 0 && std::strstr(view(*e)->toast, "touch a knob"));
    // A knob picked: waits for the controller; a note is not one; channel mode messages are not.
    e->command(learn(kOpPick, {kSelParam, 5, 0}));
    CHECK(view(*e)->learn_state == kStateWaitCc && view(*e)->learn_pick == kSelParam);
    e->command(in(0x90, 60, 100));
    e->command(in(0xB0, 123, 0));
    e->command(in(0xB0, 120, 0));
    CHECK(view(*e)->learn_state == kStateWaitCc && e->midi_map_now().n == 0);
    // The next controller binds, on any channel, and learning goes on for the next knob.
    e->command(in(0xB6, 21, 100, 1));
    CHECK(view(*e)->learn_state == kStateWaitKnob && view(*e)->learn_maps == 1);
    CHECK(find(e->midi_map_now(), 6, 21) >= 0 && e->midi_map_now().e[0].t.id == 5);
    CHECK(std::strstr(view(*e)->toast, "CC 21 ch 7"));
    // The version the storage thread watches moved.
    CHECK(e->midi_map.version() >= 2);
    Map pub;
    CHECK(e->midi_map.read(pub) && pub.n == 1 && pub.e[0].cc == 21);
    // The binding turns the knob (the selected track's param 5) and is one UNDO step for a sweep.
    e->command(cmd(Cmd::SelectTrack, 2));
    e->command(in(0xB6, 21, 127));
    CHECK(view(*e)->params[5].base > 0.99f);
    e->command(in(0xB6, 21, 0));
    CHECK(view(*e)->params[5].base < 0.01f);
    // Learn the same knob on another controller: the old one lets go. Learn the same controller on
    // another knob: the old knob lets go.
    e->command(learn(kOpPick, {kSelParam, 5, 0}));
    e->command(in(0xB0, 22, 1));
    CHECK(e->midi_map_now().n == 1 && find(e->midi_map_now(), 6, 21) < 0 && find(e->midi_map_now(), 0, 22) >= 0);
    e->command(learn(kOpPick, {kSelParam, 6, 0}));
    e->command(in(0xB0, 22, 1));
    CHECK(e->midi_map_now().n == 1 && e->midi_map_now().e[0].t.id == 6);
    // A knob that has no controller (TRIG bank, kind none) says so and waits for the next knob.
    e->command(learn(kOpPick, {kNone, 0, 0}));
    CHECK(view(*e)->learn_state == kStateWaitKnob && std::strstr(view(*e)->toast, "no controller"));
    // DELETE + touch: forgotten, then nothing moves.
    e->command(learn(kOpUnbind, {kSelParam, 6, 0}));
    CHECK(e->midi_map_now().n == 0);
    // Learn off ends the wait, and the map stays.
    e->command(learn(kOpPick, {kSelParam, 1, 0}));
    e->command(in(0xB0, 30, 5));
    e->command(settings::command(settings::kMidiLearn, 0));
    CHECK(view(*e)->learn_state == kStateOff && e->midi_map_now().n == 1);
    // CLEAR MAP.
    e->command(learn(kOpClear));
    CHECK(e->midi_map_now().n == 0 && view(*e)->learn_maps == 0);
    // A project with 8 tracks: a fixed track beyond it is refused.
    e->command(settings::command(settings::kMidiLearn, 1));
    e->command(learn(kOpPick, {kLevel, 0, 20}));
    CHECK(view(*e)->learn_state == kStateWaitKnob && std::strstr(view(*e)->toast, "no controller"));
    // RESET leaves the learned map alone, and learn off.
    e->command(learn(kOpPick, {kMacro, 1, 0}));
    e->command(in(0xB0, 40, 0));
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kReset));
    CHECK(e->midi_map_now().n == 1 && view(*e)->learn_state == kStateOff);
    delete e;
}

void test_learn_with_midi_in_off() {
    Engine* e = make_engine(false);
    run_blocks(*e, 2);
    e->command(settings::command(settings::kMidiIn, midi_in::kOff));
    e->command(settings::command(settings::kMidiLearn, 1));
    e->command(learn(kOpPick, {kSelParam, 2, 0}));
    e->command(in(0xB0, 50, 10));
    CHECK(e->midi_map_now().n == 1 && std::strstr(view(*e)->toast, "MIDI IN is OFF"));
    e->command(in(0xB0, 50, 127));   // learned, but MIDI IN is off: nothing moves
    const float before = view(*e)->params[2].base;
    CHECK(before < 0.99f);
    e->command(settings::command(settings::kMidiIn, midi_in::kSelected));
    e->command(in(0xB0, 50, 127));
    CHECK(view(*e)->params[2].base > 0.99f);
    delete e;
}

void test_targets() {
    Engine* e = make_engine(false);
    run_blocks(*e, 2);
    Map m;
    CHECK(bind(m, 0, 10, {kTrackParam, 4, 2}));
    CHECK(bind(m, 0, 11, {kMaster, 1, 0}));       // MASTER FILTER
    CHECK(bind(m, 0, 12, {kMaster2, 0, 0}));      // WARMTH
    CHECK(bind(m, 0, 13, {kMacro, 3, 0}));
    CHECK(bind(m, 0, 14, {kLevel, 0, 1}));
    CHECK(bind(m, 0, 15, {kPan, 0, 1}));
    CHECK(bind(m, 0, 16, {kSend, 1, 1}));         // send B (reverb)
    e->set_midi_map(m);
    e->command(cmd(Cmd::SelectTrack, 5));
    const float p4 = view(*e)->params[4].base;
    CHECK(p4 < 0.99f);
    e->command(in(0xB0, 10, 127));
    CHECK(view(*e)->params[4].base == p4);             // the selected track (5) is not touched ...
    e->command(cmd(Cmd::SelectTrack, 2));
    CHECK(view(*e)->params[4].base > 0.99f);           // ... the fixed track (index 2) is
    e->command(in(0xB0, 11, 127));
    CHECK(view(*e)->master[1].base > 0.99f);
    e->command(in(0xB0, 11, 0));
    CHECK(view(*e)->master[1].base < 0.01f);
    e->command(in(0xB0, 11, 64));
    CHECK(view(*e)->master[1].base > 0.49f && view(*e)->master[1].base < 0.51f);   // a value, not a delta
    e->command(in(0xB0, 12, 127));
    CHECK(view(*e)->master2[0].base > 0.99f);
    e->command(in(0xB0, 13, 127));
    CHECK(view(*e)->macro_pos[3] > 0.99f);
    e->command(in(0xB0, 14, 0));
    e->command(cmd(Cmd::SelectTrack, 1));
    CHECK(view(*e)->tracks[1].level < 0.01f);
    e->command(in(0xB0, 14, 127));
    CHECK(view(*e)->tracks[1].level > 0.99f);
    e->command(in(0xB0, 15, 0));
    CHECK(view(*e)->pan[1] < 0.01f);
    e->command(in(0xB0, 16, 127));
    CHECK(view(*e)->send[1][1] > 0.99f);
    // MULTI: a SELPARAM knob is the channel's track, a fixed one stays.
    Map s;
    CHECK(bind(s, 2, 20, {kSelParam, 0, 0}));
    e->set_midi_map(s);
    e->command(settings::command(settings::kMidiIn, midi_in::kMulti));
    e->command(cmd(Cmd::SelectTrack, 0));
    e->command(in(0xB2, 20, 127));                     // channel 3: track index 2
    CHECK(view(*e)->params[0].base < 0.99f);           // track 0 untouched ...
    e->command(cmd(Cmd::SelectTrack, 2));
    CHECK(view(*e)->params[0].base > 0.99f);           // ... track 2 moved
    delete e;
}

void test_wheel_sustain_pressure() {
    Engine* e = make_engine(false);
    run_blocks(*e, 2);
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, 9));   // a MIDI machine: notes come out as bytes
    run_blocks(*e, 2);
    MidiMsg mm;
    while (e->midi_out.pop(mm)) {}
    auto drain = [&](int status) {
        int n = 0;
        while (e->midi_out.pop(mm)) n += mm.b[0] == status;
        return n;
    };
    // The mod wheel and channel pressure: the track's pressure, kept through a key-up.
    const float amt = e->pressure().amount(0);
    CHECK(amt > 0.f);
    e->command(in(0xB0, 1, 127));
    CHECK(e->pressure().ext(0) > 0.9f);
    e->command(in(0x90, 60, 100));
    e->command(in(0x80, 60, 0));
    run_blocks(*e, 2);
    CHECK(e->pressure().ext(0) > 0.9f);                // the wheel is still up
    e->command(in(0xB0, 1, 0));
    CHECK(e->pressure().ext(0) == 0.f);
    e->command(in(0xD3, 64, 0));                       // channel pressure, any channel in SELECTED
    CHECK(e->pressure().ext(0) > 0.3f);
    CHECK(e->pressure().aftertouch(0) > .3f && e->pressure().wheel(0) == 0.f);
    e->command(in(0xB0, 1, 127));
    CHECK(e->pressure().wheel(0) > .9f && e->pressure().aftertouch(0) < .6f);
    e->command(settings::command(settings::kMidiIn, midi_in::kOff));   // a mode change lets go
    CHECK(e->pressure().ext(0) == 0.f);
    CHECK(e->pressure().wheel(0) == 0.f && e->pressure().aftertouch(0) == 0.f);
    e->command(settings::command(settings::kMidiIn, midi_in::kSelected));
    drain(0);
    // Sustain: the off waits for the pedal.
    e->command(in(0xB0, 64, 127));
    e->command(in(0x90, 62, 100));
    e->command(in(0x90, 64, 100));
    e->command(in(0x80, 62, 0));
    run_blocks(*e, 2);
    CHECK(drain(0x80) == 0);                           // held by the pedal
    e->command(in(0x90, 62, 100));                     // struck again: off, on
    run_blocks(*e, 2);
    CHECK(drain(0x80) == 1);
    e->command(in(0x80, 62, 0));
    e->command(in(0x80, 64, 0));
    run_blocks(*e, 2);
    CHECK(drain(0x80) == 0);
    e->command(in(0xB0, 64, 0));                       // up: both end
    run_blocks(*e, 2);
    CHECK(drain(0x80) == 2);
    e->command(in(0xB0, 64, 0));                       // a pedal already up: nothing
    run_blocks(*e, 2);
    CHECK(drain(0x80) == 0);
    // A held key with the pedal up ends as it did; CC 123 ends the sustained ones.
    e->command(in(0x90, 70, 100));
    e->command(in(0x80, 70, 0));
    run_blocks(*e, 2);
    CHECK(drain(0x80) == 1);
    e->command(in(0xB0, 64, 127));
    e->command(in(0x90, 71, 100));
    e->command(in(0x80, 71, 0));
    e->command(in(0xB0, 123, 0));
    run_blocks(*e, 2);
    CHECK(drain(0x80) == 1);
    e->command(in(0xB0, 64, 0));
    run_blocks(*e, 2);
    CHECK(drain(0x80) == 0);                           // nothing left to end
    // A learned CC 1 and CC 64 are knobs, not wheel and pedal.
    Map m;
    CHECK(bind(m, 0, 1, {kMacro, 0, 0}) && bind(m, 0, 64, {kMacro, 1, 0}));
    e->set_midi_map(m);
    e->command(in(0xB0, 1, 127));
    e->command(in(0xB0, 64, 127));
    CHECK(e->pressure().ext(0) == 0.f && view(*e)->macro_pos[0] > 0.99f && view(*e)->macro_pos[1] > 0.99f);
    e->command(in(0x90, 66, 100));
    e->command(in(0x80, 66, 0));
    run_blocks(*e, 2);
    CHECK(drain(0x80) == 1);                           // no pedal
    delete e;
}

void test_channel_filter() {
    Engine* e = make_engine(false);
    run_blocks(*e, 2);
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, 9));
    run_blocks(*e, 2);
    MidiMsg mm;
    auto count = [&](int status) {
        int n = 0;
        while (e->midi_out.pop(mm)) n += mm.b[0] == status;
        return n;
    };
    count(0);
    e->command(settings::command(settings::kMidiChan, 3));   // channel 3
    CHECK(view(*e)->set_midi_chan == 3 && e->rig(Engine::kRigMidiChan) == 3);
    e->command(in(0x90, 60, 100));                           // channel 1: not heard
    e->command(in(0x92, 61, 100));                           // channel 3: heard
    e->command(in(0xD0, 100, 0));                            // channel pressure on channel 1: not heard
    run_blocks(*e, 2);
    CHECK(count(0x90) == 1 && e->pressure().ext(0) == 0.f);
    e->command(in(0xD2, 100, 0));
    CHECK(e->pressure().ext(0) > 0.f);
    e->command(in(0x80, 60, 0));
    e->command(in(0x82, 61, 0));
    run_blocks(*e, 2);
    CHECK(count(0x80) == 1);
    // A learned controller names its own channel: the filter does not apply.
    Map m;
    CHECK(bind(m, 0, 20, {kMacro, 0, 0}));
    e->set_midi_map(m);
    e->command(in(0xB0, 20, 127));
    CHECK(view(*e)->macro_pos[0] > 0.99f);
    // MULTI plays by channel: the filter is not consulted.
    e->command(settings::command(settings::kMidiIn, midi_in::kMulti));
    e->command(in(0x90, 62, 100));
    run_blocks(*e, 2);
    CHECK(count(0x90) == 1);
    // RESET: back to ALL.
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kReset));
    CHECK(view(*e)->set_midi_chan == 0);
    delete e;
}

void test_settings_rows() {
    const settings::Row& r = settings::row(settings::kMidiLearn);
    CHECK(r.section == settings::kMidi && r.kind == settings::Kind::Choice && r.count == 2);
    CHECK(settings::command(settings::kMidiLearn, 1).type == Cmd::MidiLearn && settings::command(settings::kMidiLearn, 1).a == kOpOn);
    CHECK(settings::command(settings::kMidiLearn, 0).a == kOpOff);
    CHECK(settings::command(settings::kMidiChan, 16).type == Cmd::Setting && settings::command(settings::kMidiChan, 16).b == 16);
    CHECK(settings::row(settings::kMidiChan).count == midi_in::kChans);
    EngineView v{};
    v.learn_maps = 12;
    char out[32], none[32];
    settings::text(v, settings::kMidiMapClear, out, sizeof out);
    CHECK(std::strcmp(out, "12 MAPPED") == 0);
    v.learn_state = kStateWaitCc;
    CHECK(settings::value(v, settings::kMidiLearn) == 1);
    v.learn_state = kStateOff;
    CHECK(settings::value(v, settings::kMidiLearn) == 0);
    (void)none;
}

}  // namespace

int main() {
    test_map();
    test_text();
    test_learn_flow();
    test_learn_with_midi_in_off();
    test_targets();
    test_wheel_sustain_pressure();
    test_channel_filter();
    test_settings_rows();
    return finish("test_engine_midi_learn");
}
