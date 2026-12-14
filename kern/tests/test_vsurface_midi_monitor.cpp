// Host test: kern-vsurface's MIDI OUT box (vsurface/midi_monitor.hpp) reads what KERN sends out of
// the MIDI port: notes, CCs, running status, real-time bytes inside a message, and the clock's tempo.
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "vsurface/midi_monitor.hpp"

using namespace kern::vs;

namespace {

int g_fail = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) {                                                                      \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c);   \
            ++g_fail;                                                                    \
        }                                                                                \
    } while (0)

void feed(MidiMonitor& m, std::initializer_list<uint8_t> b) { m.feed(b.begin(), int(b.size())); }

}  // namespace

int main() {
    MidiMonitor m;
    CHECK(m.messages == 0 && m.newest()[0] == 0);

    feed(m, {0x92, 60, 100});
    CHECK(m.messages == 1);
    CHECK(std::strcmp(m.newest(), "ch3  NOTE ON   60 vel 100") == 0);
    CHECK(m.note_lit[2] == 1.f);

    // running status, a clock byte in the middle of the message
    feed(m, {62, 0xF8, 90});
    CHECK(m.messages == 2 && m.clocks == 1);
    CHECK(std::strcmp(m.newest(), "ch3  NOTE ON   62 vel 90") == 0);

    feed(m, {0x92, 62, 0});   // note on with velocity 0 is a note off
    CHECK(std::strcmp(m.newest(), "ch3  NOTE OFF  62") == 0);
    feed(m, {0xB0, 123, 0});
    CHECK(std::strcmp(m.newest(), "ch1  CC 123 = 0") == 0);
    feed(m, {0xE0, 0, 64});
    CHECK(std::strcmp(m.newest(), "ch1  BEND 0") == 0);

    // Clock at 120 BPM: 48 clocks a second. The tempo shows once 25 have arrived.
    MidiMonitor c;
    feed(c, {0xFA});
    CHECK(c.running);
    for (int i = 0; i < 30; ++i) {
        feed(c, {0xF8});
        c.tick(1.0 / 48.0);
    }
    const double bpm = c.bpm();
    CHECK(bpm > 119.0 && bpm < 121.0);
    c.tick(1.0);   // no clock for a second: stopped
    CHECK(c.bpm() == 0);
    feed(c, {0xFC});
    CHECK(!c.running && std::strcmp(c.newest(), "STOP") == 0);

    // the light decays
    m.tick(0.5);
    CHECK(m.note_lit[2] == 0.f);

    if (g_fail) { std::fprintf(stderr, "%d checks failed\n", g_fail); return 1; }
    std::printf("test_vsurface_midi_monitor: ok\n");
    return 0;
}
