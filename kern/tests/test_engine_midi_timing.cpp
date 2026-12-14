// MIDI timing (BACKLOG SM5, SM10, SM11, SM12; core/midi_timing.hpp, engine/midi_delay.cpp,
// docs/concept/39-midi-timing.md). MIDI DELAY holds the MIDI machines' messages back (AUTO: the
// output buffer the device gave; 0-40 ms), CLOCK OFFSET moves the clock against them; order is kept
// whatever the delay does; the panic and the exit do not wait; a muted MIDI track, the performance
// mixer's mute bus and VOLUME (CC 7) reach the gear.
#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

#include <cstdlib>
#include <cstring>
#include <unistd.h>

#include "core/midi_timing.hpp"
#include "core/perffx.hpp"
#include "core/settings.hpp"
#include "engine/storage.hpp"
#include "engine_check.hpp"
#include "machines/midi.hpp"

using namespace kern;
using namespace kern::test;

namespace {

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
int index_of(const std::vector<MidiMsg>& v, uint8_t s, int d1 = -1) {
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i].b[0] == s && (d1 < 0 || v[i].b[1] == d1)) return int(i);
    return -1;
}

void set(Engine& e, settings::Id id, int i) { e.command(settings::command(id, i)); }
Command key(int status, int d1, int d2) { return cmd(Cmd::MidiIn, 0, 0, d1, status, d2); }

// Track 0 is a MIDI machine on channel 1; the output buffer is 384 frames (128 x 3), 6 blocks.
Engine* midi_engine() {
    Engine* e = make_engine(false);
    e->set_running_audio(0, 0, 384);
    run_blocks(*e, 2);
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, 9));
    run_blocks(*e, 2);
    e->command(cmd(Cmd::SelectTrack, 0));
    drain(*e);
    return e;
}

// Blocks from a key down to its Note On leaving.
int blocks_to_note(Engine& e) {
    e.command(key(0x90, 60, 100));
    for (int b = 0; b < 100; ++b) {
        run_blocks(e, 1);
        if (count(drain(e), 0x90, 60) > 0) {
            e.command(key(0x80, 60, 0));
            run_blocks(e, 120);
            drain(e);
            return b;
        }
    }
    return -1;
}

void test_pure() {
    using namespace midi_timing;
    CHECK(delay_ms(kDelayAuto) == -1 && delay_ms(1) == 0 && delay_ms(2) == 2 && delay_ms(21) == 40 && delay_ms(22) == -1);
    CHECK(offset_ms(0) == -20 && offset_ms(kOffsetDefault) == 0 && offset_ms(40) == 20 && offset_ms(41) == 0);
    // AUTO is the buffer; 10 ms at 44.1 kHz is 441 frames; the clock adds its offset and never goes below 0.
    CHECK(delay_frames(kDelayAuto, kOffsetDefault, 384, 44100.0f, false) == 384);
    CHECK(delay_frames(kDelayAuto, kOffsetDefault, 384, 44100.0f, true) == 384);
    CHECK(delay_frames(1 + 5, kOffsetDefault, 384, 44100.0f, false) == 441);
    CHECK(delay_frames(1 + 5, kOffsetDefault + 10, 384, 44100.0f, true) == 882);
    CHECK(delay_frames(1 + 5, kOffsetDefault + 10, 384, 44100.0f, false) == 441);
    CHECK(delay_frames(kDelayAuto, 0, 384, 44100.0f, true) == 0);   // -20 ms: 384 - 882 clamps
    CHECK(delay_frames(kDelayAuto, kOffsetDefault, 0, 44100.0f, false) == 0);   // no device: no delay
    // The rows: names, defaults, the stored values the view carries.
    CHECK(settings::row(settings::kMidiDelay).count == kDelayValues && settings::row(settings::kMidiDelay).def == kDelayAuto);
    CHECK(settings::row(settings::kMidiOffset).count == kOffsetValues && settings::row(settings::kMidiOffset).def == kOffsetDefault);
    CHECK(std::strcmp(settings::value_name(settings::kMidiDelay, 0), "AUTO") == 0);
    CHECK(std::strcmp(settings::value_name(settings::kMidiDelay, 21), "40 MS") == 0);
    CHECK(std::strcmp(settings::value_name(settings::kMidiOffset, 0), "-20 MS") == 0);
    CHECK(std::strcmp(settings::value_name(settings::kMidiOffset, 20), "0 MS") == 0);
    CHECK(std::strcmp(settings::value_name(settings::kMidiOffset, 40), "+20 MS") == 0);
    CHECK(settings::row_at(settings::kMidi, 6)->id == settings::kMidiDelay && settings::row_at(settings::kMidi, 7)->id == settings::kMidiOffset);
    CHECK(mach::volume_cc(0.70710678f) == 100 && mach::volume_cc(0.0f) == 0 && mach::volume_cc(1.0f) == 127 &&
          mach::volume_cc(0.5f) == 71 && mach::volume_cc(-1.0f) == 0);
}

void test_rig() {
    Engine* e = make_engine(false);
    CHECK(Engine::kRigCount == 20);
    CHECK(e->rig(Engine::kRigMidiDelay) == 0 && e->rig(Engine::kRigMidiOffset) == midi_timing::kOffsetDefault);
    CHECK(e->rig(Engine::kRigPadFloor) == 0 && e->rig(Engine::kRigMidiIn) == 1 && e->rig(Engine::kRigBrightness) == 4);
    set(*e, settings::kMidiDelay, 7);
    set(*e, settings::kMidiOffset, 33);
    CHECK(e->rig(Engine::kRigMidiDelay) == 7 && e->rig(Engine::kRigMidiOffset) == 33);
    CHECK(e->rig(Engine::kRigMidiThru) == 0 && e->rig(Engine::kRigMidiIn) == 1);   // the others stay
    EngineView* v = new EngineView;
    e->build_view(*v);
    CHECK(v->set_midi_delay == 7 && v->set_midi_offset == 13 && settings::value(*v, settings::kMidiOffset) == 33);
    CHECK(settings::value(*v, settings::kMidiDelay) == 7);
    // RESET: the defaults again.
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kReset));
    run_blocks(*e, 1);
    CHECK(e->rig(Engine::kRigMidiDelay) == 0 && e->rig(Engine::kRigMidiOffset) == 20);
    e->build_view(*v);
    CHECK(settings::value(*v, settings::kMidiOffset) == 20);
    delete v;
    delete e;
}

void test_note_delay() {
    Engine* e = midi_engine();
    // AUTO: the output buffer, 384 frames = 6 blocks (it leaves at the end of the block it falls due in).
    const int a = blocks_to_note(*e);
    CHECK(a >= 5 && a <= 6);
    // 0 MS: this block.
    set(*e, settings::kMidiDelay, 1);
    CHECK(blocks_to_note(*e) == 0);
    // 40 MS: 1764 frames, 27.6 blocks.
    set(*e, settings::kMidiDelay, 21);
    const int d = blocks_to_note(*e);
    CHECK(d >= 27 && d <= 28);
    // An engine without a device (no buffer given): AUTO is no delay.
    Engine* n = make_engine(false);
    run_blocks(*n, 2);
    n->command(cmd(Cmd::SetMachine, 0, 0, 0, 9));
    run_blocks(*n, 2);
    n->command(cmd(Cmd::SelectTrack, 0));
    drain(*n);
    CHECK(blocks_to_note(*n) == 0);
    delete n;
    delete e;
}

void test_order() {
    Engine* e = midi_engine();
    set(*e, settings::kMidiDelay, 21);   // 40 ms
    e->command(key(0x90, 60, 100));
    run_blocks(*e, 3);
    set(*e, settings::kMidiDelay, 1);    // lowered while the Note On waits: the Note Off must not pass it
    e->command(key(0x80, 60, 0));
    std::vector<MidiMsg> all;
    for (int b = 0; b < 60; ++b) {
        run_blocks(*e, 1);
        for (const MidiMsg& m : drain(*e)) all.push_back(m);
    }
    const int on = index_of(all, 0x90, 60), off = index_of(all, 0x80, 60);
    CHECK(on >= 0 && off > on);
    delete e;
}

void test_clock() {
    Engine* e = midi_engine();
    e->command(cmd(Cmd::MidiClockMode, 0, 0, 0, kClockSend));
    auto start_blocks = [&]() {
        run_blocks(*e, 2);
        e->command(cmd(Cmd::Stop));
        run_blocks(*e, 120);
        drain(*e);
        e->command(cmd(Cmd::PlayFromTop));
        for (int b = 0; b < 200; ++b) {
            run_blocks(*e, 1);
            if (count(drain(*e), 0xFA) > 0) return b;
        }
        return -1;
    };
    // AUTO: clock and notes both wait the buffer: 6 blocks.
    const int a = start_blocks();
    CHECK(a >= 5 && a <= 6);
    // 0 MS and +10 ms: 441 frames, 6.9 blocks.
    set(*e, settings::kMidiDelay, 1);
    set(*e, settings::kMidiOffset, midi_timing::kOffsetDefault + 10);
    const int b = start_blocks();
    CHECK(b >= 6 && b <= 7);
    // The notes are not moved by the offset.
    CHECK(blocks_to_note(*e) == 0);
    // AUTO and -20 ms: the buffer (384) less 882 is 0: no delay; it never goes negative.
    set(*e, settings::kMidiDelay, 0);
    set(*e, settings::kMidiOffset, 0);
    CHECK(start_blocks() == 0);
    // START, clocks and STOP keep their order through a delay.
    set(*e, settings::kMidiOffset, midi_timing::kOffsetDefault);
    e->command(cmd(Cmd::Stop));
    run_blocks(*e, 120);
    drain(*e);
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 2);
    e->command(cmd(Cmd::Stop));
    std::vector<MidiMsg> all;
    for (int i = 0; i < 40; ++i) {
        run_blocks(*e, 1);
        for (const MidiMsg& m : drain(*e)) all.push_back(m);
    }
    const int fa = index_of(all, 0xFA), fc = index_of(all, 0xFC);
    CHECK(fa == 0 && fc > fa);
    delete e;
}

void test_panic_does_not_wait() {
    Engine* e = midi_engine();   // AUTO: 6 blocks
    e->command(key(0x90, 60, 100));
    run_blocks(*e, 1);
    CHECK(drain(*e).empty());   // the Note On waits
    e->command(cmd(Cmd::Stop, 0, 0, 0, 1));   // STOP twice
    run_blocks(*e, 1);
    std::vector<MidiMsg> v = drain(*e);
    int ccs = 0;
    for (const MidiMsg& m : v) ccs += (m.b[0] & 0xF0) == 0xB0 && (m.b[1] == 123 || m.b[1] == 120);
    CHECK(ccs == 32);
    // The Note On that waited is out first and the panic ends it; its Note Off follows (the note was held).
    const int on = index_of(v, 0x90, 60);
    CHECK(on >= 0 && on < index_of(v, 0xB0, 123));
    CHECK(count(v, 0x80, 60) == 1);
    run_blocks(*e, 20);
    CHECK(count(drain(*e), 0x90) == 0);   // nothing is left waiting
    delete e;
}

void test_exit() {
    Engine* e = midi_engine();
    e->command(key(0x90, 60, 100));
    e->command(key(0x90, 64, 100));
    run_blocks(*e, 10);   // both Note Ons have left; the keys are down
    drain(*e);
    std::atomic<bool> ok{false}, done{false};
    std::thread main_thread([&] {
        ok = e->midi_exit_request(2000);
        done = true;
    });
    for (int i = 0; i < 2000 && !done; ++i) {   // the audio thread: blocks until main has what it asked for
        run_blocks(*e, 1);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    main_thread.join();
    CHECK(ok);
    std::vector<MidiMsg> v = drain(*e);
    CHECK(count(v, 0x80, 60) == 1 && count(v, 0x80, 64) == 1);
    // No new notes after it.
    e->command(key(0x90, 67, 100));
    run_blocks(*e, 20);
    CHECK(count(drain(*e), 0x90) == 0);
    delete e;
    // Nobody renders: it says no (after its wait), not hang.
    Engine* n = midi_engine();
    CHECK(!n->midi_exit_request(20));
    delete n;
}

void test_volume_and_bus() {
    Engine* e = midi_engine();
    set(*e, settings::kMidiDelay, 1);   // no delay: read it block by block
    run_blocks(*e, 20);
    CHECK(count(drain(*e), 0xB0, 7) == 0);   // a fresh track sends nothing
    e->command(cmd(Cmd::SetParam, 0, 0, kPVolume, 0, 0, 0.35355339f));
    run_blocks(*e, 20);
    std::vector<MidiMsg> v = drain(*e);
    CHECK(count(v, 0xB0, 7) == 1);
    for (const MidiMsg& m : v)
        if (m.b[0] == 0xB0 && m.b[1] == 7) CHECK(m.b[2] == 50 && m.n == 3);
    // Back to the default: CC 7 at the rest level goes out once (the gear has 50 now).
    e->command(cmd(Cmd::SetParam, 0, 0, kPVolume, 0, 0, 0.70710678f));
    run_blocks(*e, 20);
    v = drain(*e);
    CHECK(count(v, 0xB0, 7) == 1 && v[index_of(v, 0xB0, 7)].b[2] == 100);
    // A sweep is rate-limited (5 ms), the last value arrives.
    for (int i = 0; i <= 40; ++i) {
        e->command(cmd(Cmd::SetParam, 0, 0, kPVolume, 0, 0, 0.1f + 0.01f * float(i)));
        run_blocks(*e, 1);
    }
    run_blocks(*e, 20);
    v = drain(*e);
    CHECK(count(v, 0xB0, 7) >= 2 && count(v, 0xB0, 7) <= 15);
    int last = -1;
    for (const MidiMsg& m : v)
        if (m.b[0] == 0xB0 && m.b[1] == 7) last = m.b[2];
    CHECK(last == mach::volume_cc(0.5f));
    // The mute bus: shut, a held note ends and a new key plays nothing; open, it plays again.
    e->command(key(0x90, 60, 100));
    run_blocks(*e, 3);
    CHECK(count(drain(*e), 0x90, 60) == 1);
    e->command(cmd(Cmd::PerfFx, 0, 0, 0, int(PerfFx::mute_bus), 127));
    run_blocks(*e, 4);
    CHECK(count(drain(*e), 0x80, 60) == 1);
    e->command(key(0x90, 62, 100));
    run_blocks(*e, 4);
    CHECK(count(drain(*e), 0x90) == 0);
    e->command(cmd(Cmd::PerfFx, 0, 0, 0, int(PerfFx::mute_bus), 0));
    run_blocks(*e, 4);
    e->command(key(0x90, 64, 100));
    run_blocks(*e, 4);
    CHECK(count(drain(*e), 0x90, 64) == 1);
    // Half closed (tracks gain 0.25) leaves them playing.
    e->command(cmd(Cmd::PerfFx, 0, 0, 0, int(PerfFx::mute_bus), 64));
    run_blocks(*e, 4);
    e->command(key(0x90, 65, 100));
    run_blocks(*e, 4);
    CHECK(count(drain(*e), 0x90, 65) == 1);
    delete e;
}

// The two rows are the rig's: session.cfg keeps them, and the rows beside them stay as they were.
void test_session_keeps_them() {
    char dir[] = "/tmp/kern-mtime-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    {
        Storage st;
        st.init(dir);
        Engine* e = make_engine();
        st.startup(*e, true);
        set(*e, settings::kMidiDelay, 9);
        set(*e, settings::kMidiOffset, 3);
        set(*e, settings::kMidiThru, 2);
        st.poll(*e);
        delete e;
    }
    Storage st;
    st.init(dir);
    Engine* e = make_engine();
    st.startup(*e, true);
    CHECK(e->rig(Engine::kRigMidiDelay) == 9 && e->rig(Engine::kRigMidiOffset) == 3 && e->rig(Engine::kRigMidiThru) == 2);
    delete e;
}

}  // namespace

int main() {
    test_pure();
    test_rig();
    test_note_delay();
    test_order();
    test_clock();
    test_panic_does_not_wait();
    test_exit();
    test_volume_and_bus();
    test_session_keeps_them();
    return finish("test_engine_midi_timing");
}
