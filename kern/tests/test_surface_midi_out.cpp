// The surface thread's MIDI out (surface/midi_out_queue.hpp, surface/runtime.cpp; the MIDI machine
// spec's "Surface / port side"). The queue: whole messages only, bytes a port did not take go first
// on the next flush and in order, a message that does not fit is dropped whole and counted,
// realtime bytes go ahead of waiting channel messages but never ahead of SONG POSITION or an
// earlier realtime byte. The runtime: MidiMsg.dest picks the rear port, the USB devices or both; a
// full midi_out ring (a burst of notes plus a panic) fits a port that takes nothing for a while; a
// USB device whose write fails is closed and taken again on the next scan.
#include <atomic>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>
#include "ipc/shm.hpp"
#include "platform/platform.hpp"
#include "surface/force_map.hpp"
#include "surface/midi_out_queue.hpp"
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
using Q = MidiOutQueue<2048>;

namespace {

// A port that takes at most `budget` bytes per flush (each flush is a surface loop), -1: all.
struct Port {
    Bytes got;
    int budget = -1;
    bool fail = false;
    int write(const uint8_t* b, int n) {
        if (fail) return -1;
        const int w = budget < 0 || n < budget ? n : budget;
        got.insert(got.end(), b, b + w);
        if (budget >= 0) budget -= w;
        return w;
    }
    bool flush(Q& q, int bytes) {
        budget = bytes;
        return q.flush([this](const uint8_t* b, int n) { return write(b, n); });
    }
};

void push(Q& q, Bytes& want, uint8_t s, uint8_t d1, uint8_t d2, int n = 3) {
    const uint8_t b[3] = {s, d1, d2};
    if (q.push(b, n)) want.insert(want.end(), b, b + n);
}

// The stream is whole messages: each status byte has its data bytes (realtime bytes may sit
// anywhere). Returns the channel and system messages without the realtime bytes, or false.
bool parse(const Bytes& s, Bytes* msgs, int* realtime) {
    int need = 0;
    *realtime = 0;
    for (const uint8_t b : s) {
        if (b >= 0xF8) { ++*realtime; continue; }
        if (b & 0x80) {
            if (need) return false;   // a message cut short
            need = (b & 0xF0) == 0xC0 || (b & 0xF0) == 0xD0 ? 1 : b == 0xF2 ? 2 : b >= 0xF0 ? 0 : 2;
        } else if (need-- <= 0) {
            return false;             // a data byte with no status
        }
        msgs->push_back(b);
    }
    return need == 0;
}

void test_whole_messages_in_order() {
    Q q;
    Port p;
    Bytes want;
    for (int i = 0; i < 100; ++i) push(q, want, uint8_t(0x90 | (i & 15)), uint8_t(i), 100);
    push(q, want, 0xC3, 5, 0, 2);
    CHECK(p.flush(q, -1));
    CHECK(p.got == want);
    CHECK(q.empty() && q.dropped() == 0);
}

// A port that takes a few bytes a loop: the tail of a cut message goes first next loop.
void test_partial_writes_resume() {
    Q q;
    Port p;
    Bytes want;
    for (int i = 0; i < 50; ++i) {
        push(q, want, 0x91, uint8_t(i), 64);
        push(q, want, 0xB1, 74, uint8_t(i));
        CHECK(p.flush(q, 2));
    }
    for (int loop = 0; loop < 1000 && !q.empty(); ++loop) CHECK(p.flush(q, 5));
    CHECK(p.got == want);
    CHECK(q.dropped() == 0);
}

// A port that takes nothing: the queue fills with whole messages and drops the rest whole.
void test_overflow_drops_whole() {
    Q q;
    Port p;
    Bytes want;
    CHECK(p.flush(q, 0));
    push(q, want, 0x90, 60, 100);
    CHECK(p.flush(q, 1));   // a message cut: its tail must stay at the front
    int tried = 1;
    while (q.dropped() == 0) {
        push(q, want, 0x80, uint8_t(tried & 127), 0);
        ++tried;
    }
    for (int i = 0; i < 9; ++i) push(q, want, 0x80, 1, 0);
    CHECK(q.dropped() == 10);
    CHECK(int(want.size()) == 3 * (tried - 1));
    CHECK(q.pending() <= Q::kCapacity && q.pending() > Q::kCapacity - 3);
    CHECK(p.flush(q, -1));
    CHECK(p.got == want);
    Bytes msgs;
    int rt = 0;
    CHECK(parse(p.got, &msgs, &rt) && rt == 0);
    // Room again: messages go in.
    const uint8_t on[3] = {0x90, 1, 1};
    CHECK(q.push(on, 3) && q.dropped() == 10);
}

// Complete a partial message, silence the port ahead of its backlog and
// discard obsolete note starts. A held clock barrier still protects SPP.
void test_panic_stalled_port() {
    Q q;
    Port p;
    Bytes old;
    push(q, old, 0x90, 60, 110);
    CHECK(p.flush(q, 1));
    push(q, old, 0xF2, 8, 0);
    push(q, old, 0xFB, 0, 0, 1);
    while (!q.dropped()) push(q, old, 0x91, 62, 120);
    q.panic();
    CHECK(p.flush(q, 0));
    CHECK(p.flush(q, 3)); // complete old note + first status of panic
    q.panic();            // another panic during a partial CC
    Bytes fresh;
    push(q, fresh, 0x90, 67, 100);
    while (!q.empty()) CHECK(p.flush(q, 5));
    Bytes msgs;
    int rt = 0;
    CHECK(parse(p.got, &msgs, &rt) && rt == 1);
    CHECK(msgs.size() == 3 + 3 + 96 + 3 + 3);
    CHECK(msgs.size() >= 9 && msgs[0] == 0x90 && msgs[3] == 0xb0 && msgs[6] == 0xb0);
    CHECK(msgs.size() >= 6 && msgs[msgs.size()-6] == 0xf2 && msgs[msgs.size()-2] == 67);
    CHECK(p.got.size() >= 4 && p.got[p.got.size()-4] == 0xfb);
}

void test_write_error() {
    Q q;
    Port p;
    Bytes want;
    push(q, want, 0x90, 60, 100);
    p.fail = true;
    CHECK(!p.flush(q, -1));
    CHECK(q.pending() == 3);   // kept; the caller clears it when the port is gone
    q.clear();
    CHECK(q.empty());
    p.fail = false;
    push(q, want, 0x80, 60, 0);
    CHECK(p.flush(q, -1));
    CHECK(p.got == Bytes({0x80, 60, 0}));
}

// Realtime bytes go ahead of channel messages still waiting, even inside one.
void test_realtime_jumps_channel_messages() {
    Q q;
    Port p;
    Bytes want;
    for (int i = 0; i < 20; ++i) push(q, want, 0x92, uint8_t(i), 90);
    CHECK(p.flush(q, 4));   // 92 00 5A 92 | 01 5A ...
    const uint8_t clock = 0xF8;
    CHECK(q.push(&clock, 1));
    CHECK(p.flush(q, 1));
    CHECK(p.got.size() == 5 && p.got[4] == 0xF8);
    CHECK(q.push(&clock, 1));
    CHECK(p.flush(q, -1));
    CHECK(p.got[5] == 0xF8 && p.got[6] == 1 && p.got[7] == 90);
    Bytes msgs;
    int rt = 0;
    CHECK(parse(p.got, &msgs, &rt) && rt == 2 && msgs == want);
}

// ... but never ahead of SONG POSITION, or of a realtime byte waiting behind it: CONTINUE stays
// after the position it continues from, and realtime bytes keep their order.
void test_realtime_keeps_system_order() {
    Q q;
    Port p;
    Bytes want;
    const uint8_t clock = 0xF8, cont = 0xFB, start = 0xFA;
    CHECK(p.flush(q, 0));
    push(q, want, 0x90, 60, 100);                 // waits
    CHECK(q.push(&clock, 1));                     // jumps the note
    push(q, want, 0xF2, 8, 0);                    // SONG POSITION: a barrier
    CHECK(q.push(&cont, 1));                      // behind it
    CHECK(q.push(&clock, 1));                     // behind CONTINUE
    push(q, want, 0x80, 60, 0);
    CHECK(p.flush(q, -1));
    CHECK(p.got == Bytes({0xF8, 0x90, 60, 100, 0xF2, 8, 0, 0xFB, 0xF8, 0x80, 60, 0}));
    // The barrier written: realtime jumps again.
    p.got.clear();
    want.clear();
    push(q, want, 0x90, 61, 100);
    CHECK(q.push(&start, 1));
    CHECK(p.flush(q, -1));
    CHECK(p.got == Bytes({0xFA, 0x90, 61, 100}));
}

// ---------------------------------------------------------------- the runtime

constexpr uint64_t kMs = 1000000ull;

void sleep_ms(int ms) {
    timespec ts{ms / 1000, long(ms % 1000) * 1000000L};
    nanosleep(&ts, nullptr);
}

template <class F>
bool wait_for(F done, int ms) {
    const uint64_t t0 = sys::now_ns();
    while (!done()) {
        if (sys::now_ns() - t0 > uint64_t(ms) * kMs) return false;
        sleep_ms(2);
    }
    return true;
}

// The panel: only its DIN port (the rear MIDI Out) is looked at. din_budget: bytes it takes per
// write, -1 all, 0 none (a stalled port).
struct FakePanel final : SurfacePort {
    std::atomic<int> din_budget{-1};
    Bytes din;
    std::atomic<size_t> din_n{0};
    bool open() override { return true; }
    int read(int, uint8_t*, int) override { return 0; }
    int write(int p, const uint8_t* b, int n) override {
        if (p != fmap::kPortDin) return n;
        const int budget = din_budget.load();
        const int w = budget < 0 || n < budget ? n : budget;
        din.insert(din.end(), b, b + w);
        din_n = din.size();
        return w;
    }
    const char* name() const override { return "fake panel"; }
};

struct FakeUsb final : MidiOutPort {
    std::atomic<bool> present[kSlots] = {};
    std::atomic<bool> fail[kSlots] = {};
    std::atomic<int> scans{0}, closes{0};
    std::atomic<uint32_t> serials[kSlots] = {};
    uint32_t next = 0;
    Bytes got[kSlots];
    std::atomic<size_t> got_n[kSlots] = {};
    void scan() override {
        ++scans;
        for (int s = 0; s < kSlots; ++s)
            if (present[s] && serials[s] == 0) serials[s] = ++next;
    }
    uint32_t serial(int s) const override { return serials[s]; }
    int write(int s, const uint8_t* b, int n) override {
        if (fail[s]) return -1;
        got[s].insert(got[s].end(), b, b + n);
        got_n[s] = got[s].size();
        return n;
    }
    void close(int s) override {
        serials[s] = 0;
        ++closes;
    }
    const char* name(int) const override { return "fake usb"; }
};

struct RuntimeRig {
    FakePanel panel;
    FakeUsb usb;
    MidiOutbox* ring = new MidiOutbox;
    SurfaceRuntime* rt = make_surface_runtime();
    std::atomic<bool> quit{false};
    std::thread th;
    void start() {
        SurfaceLinks links{};
        links.port = &panel;
        links.midi_out = ring;
        links.usb_midi = &usb;
        th = std::thread([this, links] { rt->run(links, quit); });
    }
    ~RuntimeRig() {
        quit = true;
        if (th.joinable()) th.join();
        delete rt;
        delete ring;
    }
};

MidiMsg msg(uint8_t s, uint8_t d1, uint8_t d2, int n, uint8_t dest) {
    MidiMsg m{};
    m.b[0] = s;
    m.b[1] = d1;
    m.b[2] = d2;
    m.n = uint8_t(n);
    m.dest = dest;
    return m;
}

// A full ring at once (the worst burst the engine can hand over: a block of notes, then a panic's
// CC 123 and CC 120 on 16 channels, with the clock running) while the rear port takes nothing: every
// message still arrives, whole and in order, when the port drains; each goes only where its dest
// says; the clock is not held behind the notes.
void test_runtime_burst_and_routing() {
    RuntimeRig r;
    r.usb.present[0] = true;
    r.usb.present[2] = true;
    r.panel.din_budget = 0;
    Bytes din_want, usb_want;
    int clocks = 0;
    for (int i = 0; i < 512; ++i) {
        MidiMsg m;
        if (i % 16 == 15) {
            m = msg(0xF8, 0, 0, 1, kMidiDestDin);   // the clock: DIN only (the default dest)
            ++clocks;
        } else if (i >= 512 - 32) {
            const int k = i - (512 - 32);           // the panic: CC 123 and 120 by channel, both ports
            m = msg(uint8_t(0xB0 | (k / 2)), k % 2 ? 120 : 123, 0, 3, kMidiDestBoth);
        } else {
            const uint8_t dest = i % 3 == 0 ? kMidiDestDin : i % 3 == 1 ? kMidiDestUsb : kMidiDestBoth;
            m = msg(uint8_t(0x90 | (i % 16)), uint8_t(i & 127), 100, 3, dest);
        }
        CHECK(r.ring->push(m));
        if (m.b[0] == 0xF8) continue;
        if (m.dest & kMidiDestDin) din_want.insert(din_want.end(), m.b, m.b + m.n);
        if (m.dest & kMidiDestUsb) usb_want.insert(usb_want.end(), m.b, m.b + m.n);
    }
    r.start();
    CHECK(wait_for([&] { return r.usb.got_n[0] >= usb_want.size() && r.usb.got_n[2] >= usb_want.size(); }, 2000));
    sleep_ms(20);
    CHECK(r.panel.din_n == 0);
    r.panel.din_budget = 7;   // a slow port: cut messages, resumed
    CHECK(wait_for([&] { return r.panel.din_n >= din_want.size() + size_t(clocks); }, 3000));
    sleep_ms(20);
    // After the stall the clock bytes go first, then the waiting messages.
    r.quit = true;
    r.th.join();
    Bytes msgs;
    int rt = 0;
    CHECK(parse(r.panel.din, &msgs, &rt));
    CHECK(rt == clocks);
    CHECK(msgs == din_want);
    CHECK(r.panel.din.size() >= size_t(clocks) && r.panel.din[0] == 0xF8 && r.panel.din[clocks - 1] == 0xF8);
    CHECK(r.usb.got[0] == usb_want);
    CHECK(r.usb.got[2] == usb_want);
    CHECK(r.usb.got[1].empty() && r.usb.got[3].empty());
}

// Overflow a stalled DIN port while USB keeps playing. Each must get one panic.
void test_panic_runtime() {
    RuntimeRig r;
    r.panel.din_budget = 0;
    r.usb.present[0] = true;
    r.start();
    for (int batch = 0; batch < 2; ++batch) {
        for (int i = 0; i < 512; ++i) CHECK(r.ring->push(msg(0x90, 60, 127, 3, kMidiDestBoth)));
        CHECK(wait_for([&]{ return r.usb.got_n[0] == size_t(batch+1)*512*3; }, 2000));
    }
    r.ring->panic();
    CHECK(wait_for([&]{ return r.usb.got_n[0] == 1024*3+96; }, 2000));
    CHECK(r.panel.din_n == 0);
    r.panel.din_budget = 3;
    CHECK(wait_for([&]{ return r.panel.din_n >= 96; }, 2000));
    r.quit = true;
    r.th.join();
    Bytes expected;
    for (int ch = 0; ch < 16; ++ch)
        for (uint8_t cc : {123,120}) expected.insert(expected.end(), {uint8_t(0xb0 | ch),cc,0});
    CHECK(r.panel.din == expected);
    CHECK(r.usb.got[0].size() == 1024*3+96 &&
        !std::memcmp(r.usb.got[0].data()+1024*3, expected.data(), expected.size()));
}

// A USB device whose write fails is closed; the next scan (every 2 s) takes it again, with an
// empty queue: what was waiting for the old device is not sent to the new one.
void test_runtime_usb_error_reopens() {
    RuntimeRig r;
    r.usb.present[1] = true;
    r.start();
    CHECK(wait_for([&] { return r.usb.serials[1] != 0; }, 1000));
    const uint32_t first = r.usb.serials[1];
    CHECK(r.ring->push(msg(0x90, 60, 100, 3, kMidiDestUsb)));
    CHECK(wait_for([&] { return r.usb.got_n[1] == 3; }, 1000));
    r.usb.fail[1] = true;
    CHECK(r.ring->push(msg(0x80, 60, 0, 3, kMidiDestUsb)));
    CHECK(wait_for([&] { return r.usb.closes == 1; }, 1000));
    r.usb.fail[1] = false;
    CHECK(wait_for([&] { return r.usb.serials[1] != 0; }, 3000));
    CHECK(r.usb.serials[1] != first);
    sleep_ms(20);
    CHECK(r.ring->push(msg(0x90, 62, 100, 3, kMidiDestBoth)));
    CHECK(wait_for([&] { return r.usb.got_n[1] == 6; }, 1000));
    r.quit = true;
    r.th.join();
    CHECK(r.usb.got[1] == Bytes({0x90, 60, 100, 0x90, 62, 100}));
    CHECK(r.panel.din == Bytes({0x90, 62, 100}));
}

}  // namespace

int main() {
    test_whole_messages_in_order();
    test_partial_writes_resume();
    test_overflow_drops_whole();
    test_panic_stalled_port();
    test_write_error();
    test_realtime_jumps_channel_messages();
    test_realtime_keeps_system_order();
    test_runtime_burst_and_routing();
    test_panic_runtime();
    test_runtime_usb_error_reopens();
    if (g_fail) {
        std::fprintf(stderr, "%d check(s) failed\n", g_fail);
        return 1;
    }
    std::printf("test_surface_midi_out: all passed\n");
    return 0;
}
