// MIDI in (BACKLOG SM4, SM14, SM22; core/midi_in.hpp, engine/midi_in.cpp,
// surface/midi_in_parser.hpp). The parser: running status, realtime bytes inside a message, SysEx
// and system common skipped, stray data dropped, messages split across reads. The engine: SELECTED
// plays the selected track (a note off finds the track its note on went to), MULTI plays track n on
// channel n of the selected track's group of 16, OFF plays nothing, a learned controller turns its knob,
// All Notes Off ends held notes, MIDI THRU copies to the other port and never loops to the same
// kind. Tracks are MIDI machines where the test needs to see what a note did (the notes go out).
#include <vector>

#include "core/midi_in.hpp"
#include "core/midi_learn.hpp"
#include "core/settings.hpp"
#include "engine/storage.hpp"
#include "engine_check.hpp"
#include "surface/midi_in_parser.hpp"

using namespace kern;
using namespace kern::test;

namespace {

struct Msg { uint8_t s, d1, d2; int src; };

std::vector<Msg> parse(MidiInParser& p, const std::vector<uint8_t>& bytes, int src = 0) {
    std::vector<Msg> out;
    p.feed(bytes.data(), int(bytes.size()), src, [&](const Command& c) {
        CHECK(c.type == Cmd::MidiIn);
        out.push_back(Msg{uint8_t(c.a), uint8_t(c.param), uint8_t(c.b & 0x7F), (c.b >> 8) & 1});
    });
    return out;
}

void test_parser() {
    MidiInParser p;
    auto v = parse(p, {0x90, 60, 100, 0x80, 60, 0});
    CHECK(v.size() == 2 && v[0].s == 0x90 && v[0].d1 == 60 && v[0].d2 == 100 && v[1].s == 0x80 && v[1].d2 == 0);
    // Running status: one status, three notes.
    v = parse(p, {0x93, 60, 90, 62, 91, 64, 92});
    CHECK(v.size() == 3 && v[2].s == 0x93 && v[2].d1 == 64 && v[2].d2 == 92);
    // Realtime bytes inside a message, and between the bytes of one.
    v = parse(p, {0x90, 0xF8, 61, 0xFE, 100, 0xF8});
    CHECK(v.size() == 1 && v[0].d1 == 61 && v[0].d2 == 100);
    // Program change and channel pressure have one data byte.
    v = parse(p, {0xC2, 5, 0xD2, 77, 6});
    CHECK(v.size() == 3 && v[0].s == 0xC2 && v[0].d1 == 5 && v[1].s == 0xD2 && v[1].d1 == 77 &&
          v[2].s == 0xD2 && v[2].d1 == 6);
    // SysEx and system common are skipped and end running status; its data bytes are not notes.
    v = parse(p, {0x90, 60, 100, 0xF0, 0x7E, 0x00, 0x09, 0xF7, 61, 100, 0xF2, 1, 2, 62, 100});
    CHECK(v.size() == 1 && v[0].d1 == 60);
    v = parse(p, {0x90, 60, 100});   // a new status after: fine
    CHECK(v.size() == 1);
    // A status byte cuts an unfinished message short; stray data with no status is dropped.
    p.reset();
    v = parse(p, {61, 62, 0x90, 60, 0xB0, 74, 20});
    CHECK(v.size() == 1 && v[0].s == 0xB0 && v[0].d1 == 74 && v[0].d2 == 20);
    // Split across reads at every byte.
    p.reset();
    const uint8_t whole[] = {0x91, 60, 100, 0xB1, 71, 64, 0x81, 60, 0};
    std::vector<Msg> got;
    for (uint8_t b : whole) {
        auto w = parse(p, {b}, 1);
        got.insert(got.end(), w.begin(), w.end());
    }
    CHECK(got.size() == 3 && got[0].src == 1 && got[0].s == 0x91 && got[1].d1 == 71 && got[2].s == 0x81);
    // 0xE0 pitch bend, 0xA0 poly pressure: two data bytes.
    v = parse(p, {0xE0, 0, 64, 0xA0, 60, 30});
    CHECK(v.size() == 2 && v[0].d2 == 64 && v[1].d1 == 60);
}

void test_helpers() {
    CHECK(midi_in::cc_param(71) == 0 && midi_in::cc_param(94) == 23 && midi_in::cc_param(95) == -1 &&
          midi_in::cc_param(70) == -1 && midi_in::cc_param(1) == -1);
    CHECK(midi_in::chan_ok(midi_in::kSelected, midi_in::kChanAll, 5) && midi_in::chan_ok(midi_in::kSelected, 6, 5) &&
          !midi_in::chan_ok(midi_in::kSelected, 6, 4) && midi_in::chan_ok(midi_in::kMulti, 6, 4));   // MULTI plays by channel
    CHECK(midi_in::multi_track(0, 0, 8) == 0 && midi_in::multi_track(7, 3, 8) == 7 && midi_in::multi_track(8, 3, 8) == -1);
    CHECK(midi_in::multi_track(2, 20, 64) == 18 && midi_in::multi_track(15, 16, 64) == 31);
    CHECK(midi_in::thru_dest(midi_in::kThruOff, 0) == 0 && midi_in::thru_dest(midi_in::kThruOff, 1) == 0);
    CHECK(midi_in::thru_dest(midi_in::kThruDinUsb, 0) == kMidiDestUsb && midi_in::thru_dest(midi_in::kThruDinUsb, 1) == 0);
    CHECK(midi_in::thru_dest(midi_in::kThruUsbDin, 1) == kMidiDestDin && midi_in::thru_dest(midi_in::kThruUsbDin, 0) == 0);
    CHECK(midi_in::thru_dest(midi_in::kThruBoth, 0) == kMidiDestUsb && midi_in::thru_dest(midi_in::kThruBoth, 1) == kMidiDestDin);
}

Command in(int status, int d1, int d2, int src = 0) {
    return cmd(Cmd::MidiIn, 0, 0, d1, status, d2 | src << 8);
}

std::vector<MidiMsg> drain(Engine& e) {
    std::vector<MidiMsg> v;
    MidiMsg m;
    while (e.midi_out.pop(m)) v.push_back(m);
    return v;
}
int count(const std::vector<MidiMsg>& v, uint8_t s, int d1 = -1) {
    int n = 0;
    for (const MidiMsg& m : v) n += m.b[0] == s && (d1 < 0 || m.b[1] == d1);
    return n;
}

void set_mode(Engine& e, int mode, int thru = 0) {
    e.command(settings::command(settings::kMidiIn, mode));
    e.command(settings::command(settings::kMidiThru, thru));
}

// Tracks 0 and 2 are MIDI machines (their notes go out as 0x90 / 0x80 on channel 1).
Engine* midi_engine() {
    Engine* e = make_engine(false);
    run_blocks(*e, 2);
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, 9));
    e->command(cmd(Cmd::SetMachine, 2, 0, 0, 9));
    run_blocks(*e, 2);
    drain(*e);
    return e;
}

void test_selected() {
    Engine* e = midi_engine();
    EngineView* v = new EngineView;
    e->build_view(*v);
    CHECK(v->set_midi_in == midi_in::kSelected && v->set_midi_thru == 0);   // the default: a keyboard just plays
    // Selected track 0: a note on and off, any channel.
    e->command(cmd(Cmd::SelectTrack, 0));
    e->command(in(0x95, 60, 100));
    run_blocks(*e, 2);
    auto m = drain(*e);
    CHECK(count(m, 0x90, 60) == 1);
    e->command(in(0x85, 60, 0));
    run_blocks(*e, 2);
    m = drain(*e);
    CHECK(count(m, 0x80, 60) == 1);
    // A note on with velocity 0 is a note off.
    e->command(in(0x90, 62, 90));
    run_blocks(*e, 2);
    drain(*e);
    e->command(in(0x90, 62, 0));
    run_blocks(*e, 2);
    CHECK(count(drain(*e), 0x80, 62) == 1);
    // The track changes while the key is down: the note off finds the first track.
    e->command(in(0x90, 64, 100));
    run_blocks(*e, 2);
    CHECK(count(drain(*e), 0x90, 64) == 1);
    e->command(cmd(Cmd::SelectTrack, 1));
    e->command(in(0x80, 64, 0));
    run_blocks(*e, 2);
    CHECK(count(drain(*e), 0x80, 64) == 1);
    // A note off with no note on before it plays nothing.
    e->command(in(0x80, 70, 0));
    run_blocks(*e, 2);
    CHECK(drain(*e).empty());
    // Selected track 1 is not a MIDI machine: its note makes no MIDI out, but its trig shows.
    e->build_view(*v);
    const uint32_t before = v->tracks[1].last_trig_frame;
    e->command(in(0x90, 48, 100));
    run_blocks(*e, 2);
    e->build_view(*v);
    CHECK(v->tracks[1].last_trig_frame != before && drain(*e).empty());
    e->command(in(0x80, 48, 0));
    delete v;
    delete e;
}

// Two channels of one source play the same note on the same track: it ends with the last key up.
void test_shared_note() {
    Engine* e = midi_engine();
    e->command(cmd(Cmd::SelectTrack, 0));
    e->command(in(0x90, 60, 100));
    e->command(in(0x91, 60, 100));
    run_blocks(*e, 2);
    drain(*e);
    e->command(in(0x80, 60, 0));   // channel 1 up: channel 2 still holds it
    run_blocks(*e, 2);
    CHECK(count(drain(*e), 0x80, 60) == 0);
    e->command(in(0x81, 60, 0));
    run_blocks(*e, 2);
    CHECK(count(drain(*e), 0x80, 60) == 1);
    // The same key twice on one channel with no off between: the first ends, no count is left over.
    e->command(in(0x90, 62, 100));
    run_blocks(*e, 2);
    e->command(in(0x90, 62, 100));
    run_blocks(*e, 2);
    e->command(in(0x80, 62, 0));
    run_blocks(*e, 2);
    auto m = drain(*e);
    CHECK(count(m, 0x90, 62) == 2 && count(m, 0x80, 62) >= 2);   // (the MIDI machine ends a repeated key itself too)
    CHECK(!m.empty() && m.back().b[0] == 0x80 && m.back().b[1] == 62);   // and the last thing is the off
    e->command(in(0x80, 62, 0));                                          // nothing left to end
    run_blocks(*e, 2);
    CHECK(drain(*e).empty());
    // All Notes Off on one channel leaves the other channel's hold.
    e->command(in(0x90, 64, 100));
    e->command(in(0x91, 64, 100));
    e->command(in(0xB0, 123, 0));
    run_blocks(*e, 2);
    drain(*e);
    e->command(in(0x81, 64, 0));
    run_blocks(*e, 2);
    CHECK(count(drain(*e), 0x80, 64) == 1);
    delete e;
}

void test_multi() {
    Engine* e = midi_engine();
    set_mode(*e, midi_in::kMulti);
    EngineView* v = new EngineView;
    e->build_view(*v);
    CHECK(v->set_midi_in == midi_in::kMulti);
    e->command(cmd(Cmd::SelectTrack, 5));   // not a MIDI track: MULTI does not care which is selected
    // Channel 3 is track 3 (index 2, a MIDI machine); channel 1 is track 1 (index 0, a MIDI machine);
    // channel 2 is track 2, a drum machine: its trig shows in the view only.
    e->command(in(0x92, 60, 100));
    e->command(in(0x90, 61, 100));
    run_blocks(*e, 2);
    auto m = drain(*e);
    CHECK(count(m, 0x90, 60) == 1 && count(m, 0x90, 61) == 1);
    e->build_view(*v);
    const uint32_t before = v->tracks[1].last_trig_frame;
    e->command(in(0x91, 40, 100));
    run_blocks(*e, 2);
    e->build_view(*v);
    CHECK(v->tracks[1].last_trig_frame != before);
    CHECK(v->tracks[5].last_trig_frame == 0);   // the selected one heard nothing
    // A channel past the project's tracks (8 here) plays nothing and its off neither.
    e->command(in(0x9F, 50, 100));
    e->command(in(0x8F, 50, 0));
    run_blocks(*e, 2);
    CHECK(drain(*e).empty());
    // The note offs.
    e->command(in(0x82, 60, 0));
    e->command(in(0x80, 61, 0));
    run_blocks(*e, 2);
    m = drain(*e);
    CHECK(count(m, 0x80, 60) == 1 && count(m, 0x80, 61) == 1);
    delete v;
    delete e;
}

void test_off_and_release() {
    Engine* e = midi_engine();
    e->command(cmd(Cmd::SelectTrack, 0));
    set_mode(*e, midi_in::kOff);
    e->command(in(0x90, 60, 100));
    run_blocks(*e, 2);
    CHECK(drain(*e).empty());
    // All Notes Off (CC 123) on a channel ends the notes it holds, and only those.
    set_mode(*e, midi_in::kSelected);
    e->command(in(0x90, 60, 100));
    e->command(in(0x90, 62, 100));
    e->command(in(0x91, 64, 100));
    run_blocks(*e, 2);
    drain(*e);
    e->command(in(0xB0, 123, 0));
    run_blocks(*e, 2);
    auto m = drain(*e);
    CHECK(count(m, 0x80, 60) == 1 && count(m, 0x80, 62) == 1 && count(m, 0x80, 64) == 0);
    e->command(in(0x81, 64, 0));
    run_blocks(*e, 2);
    CHECK(count(drain(*e), 0x80, 64) == 1);
    // Keys held through a change of mode end with it.
    e->command(in(0x90, 67, 100));
    run_blocks(*e, 2);
    drain(*e);
    set_mode(*e, midi_in::kOff);
    run_blocks(*e, 2);
    CHECK(count(drain(*e), 0x80, 67) == 1);
    e->command(in(0x80, 67, 0));   // the late note off finds nothing to end
    run_blocks(*e, 2);
    CHECK(drain(*e).empty());
    delete e;
}

// Controllers turn what MIDI learn mapped them to (tests/test_engine_midi_learn.cpp has the learning
// itself); here the map is set directly. MULTI: a SELPARAM knob is the channel's track.
// A controller nothing was learnt for falls back to 71-94 = the SOUND, FILTER, FX Q-Links.
void test_fallback() {
    Engine* e = make_engine(false);
    run_blocks(*e, 2);
    EngineView* v = new EngineView;
    e->command(cmd(Cmd::SelectTrack, 2));
    CHECK(e->midi_map_now().n == 0);
    e->command(in(0xB0, 71, 127));   // SOUND Q1
    e->command(in(0xB5, 79, 0));     // FILTER Q1 (param 8), any channel
    e->command(in(0xB0, 94, 127));   // FX Q8 (param 23)
    e->build_view(*v);
    CHECK(v->params[0].base > 0.99f && v->params[8].base < 0.01f && v->params[23].base > 0.99f);
    // A learnt binding of the same number and channel wins: CC 71 on channel 1 is MASTER FILTER now,
    // param 0 stays; the same number on channel 2 still falls back.
    midi_learn::Map m;
    CHECK(midi_learn::bind(m, 0, 71, {midi_learn::kMaster, 2, 0}));
    e->set_midi_map(m);
    e->command(in(0xB0, 71, 0));
    e->build_view(*v);
    CHECK(v->params[0].base > 0.99f && v->master[2].base < 0.01f);
    e->command(in(0xB1, 71, 0));
    e->build_view(*v);
    CHECK(v->params[0].base < 0.01f);
    // Forgotten again (the map empty): the fallback is back.
    e->set_midi_map(midi_learn::Map{});
    e->command(in(0xB0, 71, 127));
    e->build_view(*v);
    CHECK(v->params[0].base > 0.99f);
    // MIDI CH applies to the fallback (it is no explicit binding): channel 3 only.
    e->command(settings::command(settings::kMidiChan, 3));
    e->command(in(0xB0, 72, 127));   // channel 1: ignored
    e->command(in(0xB2, 73, 127));   // channel 3
    e->build_view(*v);
    CHECK(v->params[1].base < 0.99f && v->params[2].base > 0.99f);
    // MULTI: the channel's track (channel 1 is track index 0).
    e->command(settings::command(settings::kMidiChan, 0));
    set_mode(*e, midi_in::kMulti);
    e->command(in(0xB0, 74, 127));
    e->command(cmd(Cmd::SelectTrack, 0));
    e->build_view(*v);
    CHECK(v->params[3].base > 0.99f);
    delete v;
    delete e;
}

void test_controllers() {
    Engine* e = make_engine(false);
    midi_learn::Map m;
    CHECK(midi_learn::bind(m, 0, 71, {midi_learn::kSelParam, 0, 0}));
    CHECK(midi_learn::bind(m, 4, 79, {midi_learn::kSelParam, 8, 0}));
    CHECK(midi_learn::bind(m, 0, 74, {midi_learn::kSelParam, 3, 0}));
    CHECK(midi_learn::bind(m, 0, 72, {midi_learn::kSelParam, 1, 0}));
    e->set_midi_map(m);
    run_blocks(*e, 2);
    EngineView* v = new EngineView;
    e->command(cmd(Cmd::SelectTrack, 3));
    e->command(in(0xB0, 71, 127));   // SOUND Q1 to the top
    e->command(in(0xB4, 79, 0));     // FILTER Q1 (param 8) to the bottom, on channel 5
    e->command(in(0xB0, 74, 64));    // SOUND Q4 to the middle
    e->build_view(*v);
    CHECK(v->params[0].base > 0.99f);
    CHECK(v->params[8].base < 0.01f);
    CHECK(v->params[3].base > 0.49f && v->params[3].base < 0.51f);
    // A controller nothing is mapped to and no fallback covers (sustain and the mod wheel are not
    // knobs here, 95, 70): no knob moves.
    const float p4 = v->params[4].base;
    e->command(in(0xB0, 1, 127));
    e->command(in(0xB0, 64, 127));
    e->command(in(0xB0, 95, 127));
    e->command(in(0xB0, 70, 127));
    e->build_view(*v);
    CHECK(v->params[4].base == p4 && v->params[3].base > 0.49f);
    // A stream of 200 controller moves is one gesture for UNDO's depth, not 200 records.
    for (int i = 0; i < 200; ++i) e->command(in(0xB0, 72, i % 128));
    e->build_view(*v);
    CHECK(v->undo_depth < 20);
    // MULTI: the channel's track.
    set_mode(*e, midi_in::kMulti);
    e->command(in(0xB0, 71, 0));     // channel 1 -> track 1 (index 0); the selected track 3 keeps its value
    e->build_view(*v);
    CHECK(v->params[0].base > 0.99f);
    e->command(cmd(Cmd::SelectTrack, 0));
    e->build_view(*v);
    CHECK(v->params[0].base < 0.01f);
    // MIDI IN OFF: a bound controller does nothing.
    set_mode(*e, midi_in::kOff);
    e->command(in(0xB0, 71, 127));
    e->build_view(*v);
    CHECK(v->params[0].base < 0.01f);
    delete v;
    delete e;
}

void test_thru() {
    Engine* e = midi_engine();
    e->command(cmd(Cmd::SelectTrack, 1));
    set_mode(*e, midi_in::kOff, midi_in::kThruDinUsb);
    // DIN -> USB: every channel message, as it came (data bytes kept, program change two bytes).
    e->command(in(0x93, 60, 100, 0));
    e->command(in(0xB3, 1, 40, 0));
    e->command(in(0xC3, 9, 0, 0));
    e->command(in(0xE3, 0, 64, 0));
    e->command(in(0x93, 60, 100, 1));   // from USB: not copied under DIN>USB
    auto m = drain(*e);
    CHECK(m.size() == 4);
    for (const MidiMsg& x : m) CHECK(x.dest == kMidiDestUsb);
    CHECK(m.size() == 4 && m[0].b[0] == 0x93 && m[0].b[1] == 60 && m[0].b[2] == 100 && m[0].n == 3);
    CHECK(m.size() == 4 && m[1].b[0] == 0xB3 && m[1].b[1] == 1 && m[1].b[2] == 40);
    CHECK(m.size() == 4 && m[2].b[0] == 0xC3 && m[2].b[1] == 9 && m[2].n == 2);
    CHECK(m.size() == 4 && m[3].b[0] == 0xE3 && m[3].b[2] == 64);
    // USB -> DIN.
    e->command(settings::command(settings::kMidiThru, midi_in::kThruUsbDin));
    e->command(in(0x90, 61, 100, 1));
    e->command(in(0x90, 62, 100, 0));
    m = drain(*e);
    CHECK(m.size() == 1 && m[0].dest == kMidiDestDin && m[0].b[1] == 61);
    // BOTH: each to the other port, never the same one.
    e->command(settings::command(settings::kMidiThru, midi_in::kThruBoth));
    e->command(in(0x90, 63, 100, 0));
    e->command(in(0x90, 64, 100, 1));
    m = drain(*e);
    CHECK(m.size() == 2 && m[0].dest == kMidiDestUsb && m[1].dest == kMidiDestDin);
    // OFF: nothing. THRU does not depend on MIDI IN: MIDI IN SELECTED plays and copies.
    e->command(settings::command(settings::kMidiThru, midi_in::kThruOff));
    e->command(in(0x90, 65, 100, 0));
    CHECK(drain(*e).empty());
    e->command(settings::command(settings::kMidiThru, midi_in::kThruDinUsb));
    set_mode(*e, midi_in::kSelected, midi_in::kThruDinUsb);
    e->command(cmd(Cmd::SelectTrack, 0));
    e->command(in(0x90, 66, 100, 0));
    run_blocks(*e, 2);
    m = drain(*e);
    CHECK(count(m, 0x90, 66) == 2);   // the copy and the MIDI machine's own note
    // A full ring drops whole messages and counts them; nothing hangs.
    for (int i = 0; i < 700; ++i) e->command(in(0xB0, 1, i % 128, 0));
    CHECK(e->midi_dropped() > 0);
    drain(*e);
    delete e;
}

void test_noalloc_and_garbage() {
    Engine* e = midi_engine();
    // Any byte combination the parser could emit is safe: out-of-range statuses, an empty project.
    for (int s = 0; s < 256; ++s)
        for (int d = 0; d < 128; d += 31) {
            e->command(cmd(Cmd::MidiIn, 0, 0, d, s, d | (s & 1) << 8));
            e->command(in(s, d, 127 - d, 1));
        }
    run_blocks(*e, 4);
    drain(*e);
    delete e;
}

}  // namespace

int main() {
    test_parser();
    test_helpers();
    test_selected();
    test_shared_note();
    test_multi();
    test_off_and_release();
    test_controllers();
    test_fallback();
    test_thru();
    test_noalloc_and_garbage();
    return finish("test_engine_midi_in");
}
