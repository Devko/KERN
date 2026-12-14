// Surface robustness (code review 2026-12-12, docs/reviews/2026-12-12-code-review.md): MIDI on the
// rear DIN port is not panel input (SF-1); HOLD TRACK ends on its button's release even when the
// bank changed while it was held (SF-2); a lost panel port releases what it held and is reopened
// (SF-3); a control held from the panel and the screen at once is one hold, and a restarted
// kern-ui releases what the old one held (SF-4).
#include <cstdio>
#include <atomic>
#include <cstring>
#include <thread>
#include <vector>
#include "platform/platform.hpp"
#include "surface/core.hpp"
#include "surface/force_map.hpp"
#include "surface/force_protocol.hpp"
#include "surface/runtime.hpp"
#include "surface/sim_engine.hpp"

static int g_fail = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) {                                                                      \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c);   \
            ++g_fail;                                                                    \
        }                                                                                \
    } while (0)

using namespace kern;
constexpr uint64_t kMs = 1000000ull;

struct Rig {
    SimEngine eng;
    SurfaceCore core;
    std::vector<Command> cmds;
    uint64_t t = 1000 * kMs;
    uint8_t buf[16384];

    Rig() {
        core.set_sink({this, &Rig::push});
        sync();
    }
    static bool push(void* u, const Command& c) {
        auto* r = static_cast<Rig*>(u);
        r->cmds.push_back(c);
        r->eng.apply(c);
        return true;
    }
    void sync() { core.view(eng.view(), t); }
    void send(Control c, EventKind k, int v, uint64_t dt = 30) {
        ControlEvent e{};
        e.control = c;
        e.kind = k;
        e.value = int16_t(v);
        uint8_t b[32];
        const int n = encode_input(e, b, sizeof b);
        if (n) core.input_bytes(fmap::kInputPort, b, n, t);
        else core.control(e, t);                       // no Force message (XYFX): on-screen path
        sync();
        t += dt * kMs;
    }
    void press(Control c, int vel = 100) { send(c, EventKind::Press, vel); }
    void release(Control c) { send(c, EventKind::Release, 0); }
    void tap(Control c) { press(c); release(c); }
    void turn(Control c, int d, uint64_t dt = 200) { send(c, EventKind::Turn, d, dt); }
    void wait(uint64_t ms) { t += ms * kMs; }
    void clear() { cmds.clear(); }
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
    const SurfaceOut& frame() {
        encode_input_panel_output(buf, core.frame(t, buf, sizeof buf));   // the panel takes Q-Link sets
        return core.panel();
    }
    Mode mode() { return core.map().mode(); }
    const SurfaceView& sv() { frame(); return core.surface_view(); }   // as of the last frame
};

static Control step_pad(int s) { return pad(s / 8, s % 8); }

// SF-4: the same pad held from the panel and the screen is one hold: one press and one release
// reach the map, whatever order the two lift in.
static void test_panel_and_screen_one_hold() {
    for (int order = 0; order < 2; ++order) {
        Rig r;
        ControlEvent e{};
        e.control = step_pad(4);
        r.press(step_pad(4));                       // the panel
        e.kind = EventKind::Press;
        e.value = 100;
        r.core.control(e, r.t);                     // and the screen
        r.sync();
        e.kind = EventKind::Release;
        if (order == 0) { r.core.control(e, r.t); r.sync(); r.release(step_pad(4)); }
        else { r.release(step_pad(4)); r.core.control(e, r.t); r.sync(); }
        CHECK(r.count(Cmd::SetStep) == 1);          // a tap: on at press, nothing more
        CHECK(r.sv().held_step == 255);
    }
}

// SF-4: a screen press whose release never came (kern-ui crashed) ends when kern-ui attaches again.
static void test_screen_lost_releases() {
    Rig r;
    ControlEvent e{};
    e.control = step_pad(2);
    e.kind = EventKind::Press;
    e.value = 100;
    r.core.control(e, r.t);
    r.sync();
    r.wait(600);
    CHECK(r.sv().held_step == 2);
    r.core.screen_lost(r.t);
    r.sync();
    CHECK(r.sv().held_step == 255);
}

// SF-3: the panel port lost: what the panel held is released.
static void test_panel_lost_releases() {
    Rig r;
    r.press(track_sel(0));
    CHECK(r.sv().held_track == 0);
    r.core.panel_lost(r.t);
    r.sync();
    CHECK(r.sv().held_track == 255);
}

// SF-3: a port whose reads fail is closed and opened again (it was never reopened: the panel was
// dead for the rest of the set).
struct FlakyPort final : SurfacePort {
    std::atomic<int> opens{0}, closes{0}, reads{0};
    bool open() override { ++opens; return true; }
    void close() override { ++closes; }
    int read(int, uint8_t*, int) override { return ++reads == 5 ? -1 : 0; }
    int write(int, const uint8_t*, int n) override { return n; }
    const char* name() const override { return "flaky"; }
};

static void test_runtime_reopens() {
    FlakyPort port;
    SurfaceLinks links{};
    links.port = &port;
    SurfaceRuntime* rt = make_surface_runtime();
    std::atomic<bool> quit{false};
    std::thread th([&] { rt->run(links, quit); });
    const uint64_t t0 = sys::now_ns();
    while (port.opens.load() < 2 && sys::now_ns() - t0 < 4000000000ull) {
        timespec ts{0, 10000000};
        nanosleep(&ts, nullptr);
    }
    quit = true;
    th.join();
    delete rt;
    CHECK(port.closes.load() >= 1);
    CHECK(port.opens.load() == 2);
}

// SF-5: a panel link that drains slowly behind a 4 KB kernel buffer, like the Force's rawmidi port
// (~53 KB/s, A47). write() takes what fits now. Bytes taken on the output port are kept in order.
struct SlowPort final : SurfacePort {
    int bytes_per_ms = 20;
    double fill = 0;
    uint64_t last = 0;
    std::vector<uint8_t> got;
    std::atomic<size_t> taken{0};   // got.size(), readable from the test thread
    bool open() override { last = sys::now_ns(); return true; }
    int read(int, uint8_t*, int) override { return 0; }
    int write(int p, const uint8_t* b, int n) override {
        const uint64_t now = sys::now_ns();
        fill -= double(now - last) * 1e-6 * bytes_per_ms;
        if (fill < 0) fill = 0;
        last = now;
        const int room = 4096 - int(fill);
        const int w = n < room ? n : (room > 0 ? room : 0);
        fill += w;
        if (p == fmap::kOutputPort) {
            got.insert(got.end(), b, b + w);
            taken = got.size();
        }
        return w;
    }
    const char* name() const override { return "slow"; }
};

// Every SysEx the panel got is whole: nothing but data bytes between F0 and F7, no F7 outside one,
// and the stream does not stop inside one.
static bool whole_sysex(const std::vector<uint8_t>& s, int* frames) {
    bool in = false;
    *frames = 0;
    for (const uint8_t b : s) {
        if (b == 0xF0) { if (in) return false; in = true; }
        else if (b == 0xF7) { if (!in) return false; in = false; ++*frames; }
        else if (in && b >= 0x80) return false;
    }
    return !in;
}

static void test_slow_link_keeps_tails() {
    SlowPort port;
    SurfaceLinks links{};
    links.port = &port;
    SurfaceRuntime* rt = make_surface_runtime();
    std::atomic<bool> quit{false};
    std::thread th([&] { rt->run(links, quit); });
    timespec ts{1, 200000000};   // past the identity wait, the first full state and some OLED frames
    nanosleep(&ts, nullptr);
    const size_t before_exit = port.taken.load();
    quit = true;
    th.join();
    delete rt;
    int frames = 0;
    CHECK(whole_sysex(port.got, &frames));
    CHECK(frames > 8);
    // The exit clear (~5.2 KB, more than the kernel buffer) arrived after the running frames.
    CHECK(port.got.size() >= before_exit + 4096);
}

// SF-1: a keyboard on DIN sending ch10 notes 54.. (the pad notes), ch1 note 38 (DELETE) or the
// transport CCs pressed pads, held DELETE and started the transport.
static void test_din_is_not_panel() {
    ForceInputDecoder d;
    int events = 0;
    const uint8_t din[] = {0x99, fmap::pad_note(0), 100, 0x90, 38, 100, 0x99, fmap::pad_note(1), 100,
                           0xB0, 118, 127, 0xB0, 16, 5, 0x89, fmap::pad_note(0), 0};
    d.feed(fmap::kPortDin, din, int(sizeof din), 42, [&](const ControlEvent&) { events++; });
    CHECK(events == 0);
    d.feed(fmap::kPortPublic, din, 3, 43, [&](const ControlEvent&) { events++; });
    CHECK(events == 1);   // the same bytes on the panel's port still press a pad

    Rig r;
    r.core.input_bytes(fmap::kPortDin, din, int(sizeof din), r.t);
    r.sync();
    CHECK(r.cmds.empty());
}

// SF-2: hold T1, change the bank (RIGHT or the jog), release T1. HOLD TRACK stayed on, so every
// Q-Link turn after that edited track 1 whatever track was selected.
static void test_hold_track_survives_bank_change() {
    Rig r;
    r.press(Control::Shift);
    r.tap(Control::Right);                       // add bank 2: 16 tracks
    r.release(Control::Shift);
    CHECK(r.eng.view().track_count == 16);
    r.tap(Control::Left);
    CHECK(r.core.map().track_bank() == 0);
    r.press(track_sel(0));
    CHECK(r.sv().held_track == 0);
    r.tap(Control::Right);                       // bank 1 while T1 is held
    r.release(track_sel(0));
    CHECK(r.sv().held_track == 255);
    r.tap(track_sel(1));                         // select track 10
    r.clear();
    r.turn(Control::Qlink1, 1);
    const Command* n = r.last(Cmd::NudgeParam);
    CHECK(n && n->track == 9);
}

int main() {
    test_slow_link_keeps_tails();
    test_din_is_not_panel();
    test_hold_track_survives_bank_change();
    test_panel_and_screen_one_hold();
    test_screen_lost_releases();
    test_panel_lost_releases();
    test_runtime_reopens();
    if (g_fail) { std::fprintf(stderr, "%d checks failed\n", g_fail); return 1; }
    std::printf("surface robust: ok\n");
    return 0;
}
