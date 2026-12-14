// MIDI in on the surface thread (BACKLOG SM14; surface/runtime.cpp, midi_in_parser.hpp). Bytes of
// the rear MIDI In (the panel's DIN port) and of each USB MIDI device arrive at the audio thread's
// ring as whole Cmd::MidiIn messages tagged with where they came from; the DIN port's clock still
// arrives as Cmd::MidiClockIn beside them; a device whose read fails is closed and taken again.
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <thread>
#include <vector>

#include "ipc/shm.hpp"
#include "platform/platform.hpp"
#include "surface/force_map.hpp"
#include "surface/midi_in_parser.hpp"
#include "surface/runtime.hpp"

static int g_fail = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) {                                                                      \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c);   \
            ++g_fail;                                                                    \
        }                                                                                \
    } while (0)

using namespace kern;
using Bytes = std::vector<uint8_t>;

namespace {

void sleep_ms(int ms) {
    timespec ts{ms / 1000, long(ms % 1000) * 1000000L};
    nanosleep(&ts, nullptr);
}
template <class F>
bool wait_for(F done, int ms) {
    const uint64_t t0 = sys::now_ns();
    while (!done()) {
        if (sys::now_ns() - t0 > uint64_t(ms) * 1000000ull) return false;
        sleep_ms(2);
    }
    return true;
}

// The panel: what its DIN port is given to read (in chunks of up to `chunk` bytes).
struct FakePanel final : SurfacePort {
    std::mutex m;
    Bytes din_in;
    size_t chunk = 1000;
    void feed(const Bytes& b) {
        std::lock_guard<std::mutex> g(m);
        din_in.insert(din_in.end(), b.begin(), b.end());
    }
    bool open() override { return true; }
    int read(int p, uint8_t* buf, int max) override {
        if (p != fmap::kPortDin) return 0;
        std::lock_guard<std::mutex> g(m);
        const size_t n = std::min({din_in.size(), chunk, size_t(max)});
        for (size_t i = 0; i < n; ++i) buf[i] = din_in[i];
        din_in.erase(din_in.begin(), din_in.begin() + long(n));
        return int(n);
    }
    int write(int, const uint8_t*, int n) override { return n; }
    const char* name() const override { return "fake panel"; }
};

struct FakeUsb final : MidiOutPort {
    std::mutex m;
    std::atomic<bool> present[kSlots] = {};
    std::atomic<bool> fail_read[kSlots] = {};
    std::atomic<int> closes{0};
    std::atomic<uint32_t> serials[kSlots] = {};
    uint32_t next = 0;
    Bytes in[kSlots];
    void feed(int s, const Bytes& b) {
        std::lock_guard<std::mutex> g(m);
        in[s].insert(in[s].end(), b.begin(), b.end());
    }
    void scan() override {
        for (int s = 0; s < kSlots; ++s)
            if (present[s] && serials[s] == 0) serials[s] = ++next;
    }
    uint32_t serial(int s) const override { return serials[s]; }
    int write(int, const uint8_t*, int n) override { return n; }
    int read(int s, uint8_t* buf, int max) override {
        if (fail_read[s]) return -1;
        std::lock_guard<std::mutex> g(m);
        const size_t n = std::min(in[s].size(), size_t(max));
        for (size_t i = 0; i < n; ++i) buf[i] = in[s][i];
        in[s].erase(in[s].begin(), in[s].begin() + long(n));
        return int(n);
    }
    void close(int s) override {
        serials[s] = 0;
        ++closes;
    }
    const char* name(int) const override { return "fake usb"; }
};

struct Rig {
    FakePanel panel;
    FakeUsb usb;
    SpscRing<Command, 1024>* to_audio = new SpscRing<Command, 1024>;
    SurfaceRuntime* rt = make_surface_runtime();
    std::atomic<bool> quit{false};
    std::thread th;
    std::vector<Command> got;   // drained from to_audio
    void start() {
        SurfaceLinks links{};
        links.port = &panel;
        links.to_audio = to_audio;
        links.usb_midi = &usb;
        th = std::thread([this, links] { rt->run(links, quit); });
    }
    void drain() {
        Command c;
        while (to_audio->pop(c)) got.push_back(c);
    }
    int count(Cmd t) const {
        int n = 0;
        for (const Command& c : got) n += c.type == t;
        return n;
    }
    ~Rig() {
        quit = true;
        if (th.joinable()) th.join();
        delete rt;
        delete to_audio;
    }
};

void test_din_and_usb() {
    Rig r;
    r.usb.present[0] = true;
    r.usb.present[3] = true;
    r.panel.chunk = 2;   // the rear port hands bytes over in pieces
    r.start();
    // DIN: a note, the clock inside the next message, a controller by running status.
    r.panel.feed({0x91, 60, 100, 0x91, 0xF8, 62, 90, 0xB1, 71, 64, 72, 65});
    // USB 0 and USB 3: one message each, the second one split across reads.
    r.usb.feed(0, {0x90, 48, 110});
    r.usb.feed(3, {0xE2, 0, 64});
    CHECK(wait_for([&] { r.drain(); return r.count(Cmd::MidiIn) >= 6; }, 2000));
    sleep_ms(20);
    r.drain();
    std::vector<Command> din, usb0, usb3;
    for (const Command& c : r.got) {
        if (c.type != Cmd::MidiIn) continue;
        const int src = (c.b >> 8) & 1;
        if (src == 0) din.push_back(c);
        else if (c.a == 0x90) usb0.push_back(c);
        else usb3.push_back(c);
    }
    CHECK(din.size() == 4);
    CHECK(din.size() == 4 && din[0].a == 0x91 && din[0].param == 60 && (din[0].b & 0x7F) == 100);
    CHECK(din.size() == 4 && din[1].a == 0x91 && din[1].param == 62 && (din[1].b & 0x7F) == 90);
    CHECK(din.size() == 4 && din[2].a == 0xB1 && din[2].param == 71 && (din[2].b & 0x7F) == 64);
    CHECK(din.size() == 4 && din[3].a == 0xB1 && din[3].param == 72 && (din[3].b & 0x7F) == 65);
    CHECK(usb0.size() == 1 && usb0[0].a == 0x90 && usb0[0].param == 48 && ((usb0[0].b >> 8) & 1) == 1);
    CHECK(usb3.size() == 1 && usb3[0].a == 0xE2 && (usb3[0].b & 0x7F) == 64);
    CHECK(r.count(Cmd::MidiClockIn) == 1);   // the clock byte inside the note still reaches the clock
    r.quit = true;
    r.th.join();
}

// A message cut in two reads, and running status across them, on each USB device on its own: one
// device's half message is not finished by another's bytes.
void test_streams_do_not_mix() {
    Rig r;
    r.usb.present[0] = true;
    r.usb.present[1] = true;
    r.start();
    r.usb.feed(0, {0x90, 60});
    r.usb.feed(1, {0xB0, 74});
    sleep_ms(30);
    r.usb.feed(0, {100});
    r.usb.feed(1, {33});
    CHECK(wait_for([&] { r.drain(); return r.count(Cmd::MidiIn) >= 2; }, 2000));
    r.quit = true;
    r.th.join();
    r.drain();
    CHECK(r.count(Cmd::MidiIn) == 2);
    for (const Command& c : r.got) {
        if (c.a == 0x90) CHECK(c.param == 60 && (c.b & 0x7F) == 100);
        else CHECK(c.a == 0xB0 && c.param == 74 && (c.b & 0x7F) == 33);
    }
}

// A read error closes the device; the next scan takes it again with a fresh parser: a message cut
// short by the loss is not finished by the new device's first bytes.
void test_read_error_reopens() {
    Rig r;
    r.usb.present[1] = true;
    r.start();
    CHECK(wait_for([&] { return r.usb.serials[1] != 0; }, 1000));
    const uint32_t first = r.usb.serials[1];
    r.usb.feed(1, {0x90, 60});   // half a message
    sleep_ms(30);
    r.usb.fail_read[1] = true;
    CHECK(wait_for([&] { return r.usb.closes == 1; }, 1000));
    r.usb.fail_read[1] = false;
    CHECK(wait_for([&] { return r.usb.serials[1] != 0; }, 3000));
    CHECK(r.usb.serials[1] != first);
    r.usb.feed(1, {100, 0x90, 61, 90});   // 100 is stray now; the next message is whole
    CHECK(wait_for([&] { r.drain(); return r.count(Cmd::MidiIn) >= 1; }, 2000));
    sleep_ms(20);
    r.quit = true;
    r.th.join();
    r.drain();
    CHECK(r.count(Cmd::MidiIn) == 1);
    CHECK(r.got.size() >= 1 && r.got[0].param == 61);
}

// A full ring never costs a note off: it waits and goes first, in order, when the ring has room;
// a note on or a controller that finds the ring full is dropped and counted.
void test_forward_keeps_note_offs() {
    using Ring = SpscRing<Command, 8>;
    Ring* ring = new Ring;
    MidiInForward<Ring> f;
    auto msg = [](int status, int d1, int d2) {
        Command c{};
        c.type = Cmd::MidiIn;
        c.a = int16_t(status);
        c.param = int16_t(d1);
        c.b = d2;
        return c;
    };
    int sent = 0;
    for (int i = 0; i < 40; ++i) { f.send(ring, msg(0x90, 40 + i % 20, 100)); ++sent; }   // fills the ring, drops the rest
    CHECK(f.dropped() > 0 && f.waiting() == 0);
    f.send(ring, msg(0x80, 41, 0));
    f.send(ring, msg(0x90, 50, 0));     // a note on with velocity 0 is a note off
    f.send(ring, msg(0xB1, 71, 90));    // a controller: dropped
    f.send(ring, msg(0xB2, 123, 0));    // All Notes Off: kept
    f.send(ring, msg(0x90, 52, 100));   // behind waiting messages: dropped, the order stays
    CHECK(f.waiting() == 3);
    Command c;
    int ons = 0;
    while (ring->pop(c)) ++ons;
    CHECK(ons > 0);
    f.flush(ring);                       // room again: the three go, in order
    CHECK(f.waiting() == 0);
    CHECK(ring->pop(c) && c.a == 0x80 && c.param == 41);
    CHECK(ring->pop(c) && c.a == 0x90 && c.param == 50 && (c.b & 0x7F) == 0);
    CHECK(ring->pop(c) && c.a == 0xB2 && c.param == 123);
    CHECK(!ring->pop(c));
    // A bounded wait: past kHeld offs the rest are dropped, never an overflow.
    for (int i = 0; i < 7; ++i) f.send(ring, msg(0x90, 1, 1));
    for (int i = 0; i < MidiInForward<Ring>::kHeld + 50; ++i) f.send(ring, msg(0x80, i % 128, 0));
    CHECK(f.waiting() <= MidiInForward<Ring>::kHeld);
    delete ring;
}

}  // namespace

int main() {
    test_forward_keeps_note_offs();
    test_din_and_usb();
    test_streams_do_not_mix();
    test_read_error_reopens();
    if (g_fail) {
        std::fprintf(stderr, "%d check(s) failed\n", g_fail);
        return 1;
    }
    std::printf("test_surface_midi_in: all passed\n");
    return 0;
}
