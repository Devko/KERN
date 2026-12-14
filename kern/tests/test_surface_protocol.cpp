// Host tests for the Force surface protocol: parser edge cases, input round trips through the virtual
// surface's encoder, output diff -> bytes -> decoded panel round trips, OLED packing, a fuzz run.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "surface/force_map.hpp"
#include "surface/force_protocol.hpp"

static int g_fail = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) {                                                                      \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c);   \
            ++g_fail;                                                                    \
        }                                                                                \
    } while (0)

using namespace kern;

static std::vector<ControlEvent> decode(const std::vector<uint8_t>& b, int port = fmap::kInputPort) {
    ForceInputDecoder d;
    std::vector<ControlEvent> out;
    d.feed(port, b.data(), int(b.size()), 42, [&](const ControlEvent& e) { out.push_back(e); });
    return out;
}

static void test_parser() {
    // Running status: one status byte, two notes.
    auto ev = decode({0x99, fmap::pad_note(0), 100, fmap::pad_note(9), 50});
    CHECK(ev.size() == 2);
    CHECK(ev.size() == 2 && ev[0].control == Control::Pad0 && ev[0].kind == EventKind::Press && ev[0].value == 100);
    CHECK(ev.size() == 2 && ev[1].control == pad(1, 1) && ev[1].value == 50);
    // Note On velocity 0 = release; real-time bytes in the middle of a message are transparent.
    ev = decode({0x99, 0xF8, fmap::pad_note(3), 0xFE, 0});
    CHECK(ev.size() == 1 && ev[0].kind == EventKind::Release && ev[0].control == pad(0, 3));
    // A SysEx between running-status messages cancels running status: the data after it is dropped.
    ev = decode({0x90, 0x31, 0x7F, 0xF0, 0x01, 0x02, 0xF7, 0x31, 0x00});
    CHECK(ev.size() == 1 && ev[0].control == Control::Shift && ev[0].kind == EventKind::Press);
    // Unterminated SysEx followed by a status byte: the new message still parses.
    ev = decode({0xF0, 0x47, 0x00, 0x90, 0x31, 0x00});
    CHECK(ev.size() == 1 && ev[0].control == Control::Shift && ev[0].kind == EventKind::Release);
    // Oversize SysEx is dropped without overflow.
    std::vector<uint8_t> big{0xF0};
    big.insert(big.end(), 5000, 0x11);
    big.push_back(0xF7);
    big.insert(big.end(), {0xB0, 0x76, 0x7F});
    ev = decode(big);
    CHECK(ev.size() == 1 && ev[0].control == Control::Play);
    // Q-Link absolute CCs -> relative turns; the first value is only the reference.
    ev = decode({0xB0, fmap::kQlinkCcBase + 2, 40, 0xB0, fmap::kQlinkCcBase + 2, 41, 0xB0, fmap::kQlinkCcBase + 2, 38});
    CHECK(ev.size() == 2 && ev[0].control == qlink(2) && ev[0].kind == EventKind::Turn && ev[0].value == 1);
    CHECK(ev.size() == 2 && ev[1].value == -3);
    // Identity reply is noted, not turned into an event.
    ForceInputDecoder d;
    const uint8_t idr[] = {0xF0, 0x7E, 0x00, 0x06, 0x02, 0x47, 0x40, 0x00, 0x19, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0xF7};
    int n = 0;
    d.feed(1, idr, int(sizeof idr), 0, [&](const ControlEvent&) { ++n; });
    CHECK(n == 0 && d.identity_seen());
}

static void test_button_map_unique() {
    bool seen[128] = {}, led[128] = {};
    for (const auto& b : fmap::kButtons) {
        if (b.note == fmap::kNone) continue;
        CHECK(!seen[b.note]);
        seen[b.note] = led[b.note] = true;
        CHECK(!(b.note >= fmap::kQlinkTouchBase && b.note < fmap::kQlinkTouchBase + 8));   // touch notes free
    }
    for (const auto& t : fmap::kTransport) {
        CHECK(!led[t.led_cc]);                         // a transport LED lights no other button
        led[t.led_cc] = true;
        CHECK(t.cc_public != fmap::kJogCc && t.cc_public != fmap::kCrossfaderCc);
        CHECK(t.cc_public < fmap::kQlinkCcBase || t.cc_public >= fmap::kQlinkCcBase + 8);
    }
    // No input entries for buttons the panel does not have [V:S18].
    CHECK(!force_reachable(Control::Metronome) && !force_reachable(Control::Overdub) && !force_reachable(Control::XyFx));
}

// Every control and event kind the panel can send survives encode_input -> decoder unchanged.
static void test_input_roundtrip() {
    int tried = 0;
    for (int c = 0; c < int(Control::kControlCount); ++c) {
        const Control ctl = Control(c);
        const EventKind kinds[] = {EventKind::Press, EventKind::Release, EventKind::Pressure, EventKind::Turn,
                                   EventKind::Touch, EventKind::Untouch, EventKind::Position};
        for (EventKind k : kinds) {
            ControlEvent e{};
            e.control = ctl;
            e.kind = k;
            e.value = int16_t(k == EventKind::Turn ? -5 : k == EventKind::Press ? (is_pad(ctl) ? 77 : 127)
                            : (k == EventKind::Pressure || k == EventKind::Position) ? 64 : 0);
            uint8_t buf[16];
            const int n = encode_input(e, buf, sizeof buf);
            if (!n) continue;
            ++tried;
            auto ev = decode(std::vector<uint8_t>(buf, buf + n));
            if (ctl == Control::Jog && k == EventKind::Turn) {   // one CC per click
                CHECK(ev.size() == 5);
                for (const auto& x : ev) CHECK(x.control == ctl && x.value == -1);
                continue;
            }
            CHECK(ev.size() == 1);
            if (ev.size() != 1) { std::fprintf(stderr, "  control %d kind %d\n", c, int(k)); continue; }
            CHECK(ev[0].control == ctl && ev[0].kind == k && ev[0].value == e.value);
        }
    }
    CHECK(tried > 150);
    // Large turns are split into several CCs and add up.
    ControlEvent e{};
    e.control = qlink(7);
    e.kind = EventKind::Turn;
    e.value = 150;
    uint8_t buf[64];
    const int n = encode_input(e, buf, sizeof buf);
    int sum = 0;
    for (const auto& x : decode(std::vector<uint8_t>(buf, buf + n))) sum += x.value;
    CHECK(sum == 150);
}

static void test_oled_pack() {
    // Bit stream round trip, and the layout (check 11): pixel (0,7) is stream bit 0 = data byte 0 bit 6;
    // pixel (0,0) is bit 7 = byte 1 bit 6; pixel (1,7) is bit 8 = byte 1 bit 5; pixel (0,15) (page 1) is
    // bit 1024 = byte 146 bit 4.
    uint8_t rows[32][16] = {}, back[32][16], pk[fmap::kOledPacked];
    for (int y = 0; y < 32; ++y) for (int b = 0; b < 16; ++b) rows[y][b] = uint8_t(rand());
    fmap::oled_stream_encode(rows, pk);
    for (uint8_t v : pk) CHECK(v < 0x80);
    fmap::oled_stream_decode(pk, back);
    CHECK(std::memcmp(rows, back, sizeof rows) == 0);
    std::memset(rows, 0, sizeof rows);
    rows[7][0] = 0x80; rows[0][0] = 0x80; rows[7][0] |= 0x40; rows[15][0] = 0x80;
    fmap::oled_stream_encode(rows, pk);
    CHECK(pk[0] == 0x40 && pk[1] == (0x40 | 0x20) && pk[146] == 0x10);
    int set = 0;
    for (uint8_t v : pk) for (int i = 0; i < 7; ++i) set += (v >> i) & 1;
    CHECK(set == 4);
}

static SurfaceOut blank() { SurfaceOut s; std::memset(&s, 0, sizeof s); return s; }

// The panel the vsurface decodes equals what the engine meant, after any sequence of changes, and
// small changes cost few bytes.
static void test_output_roundtrip() {
    ForceOutputEncoder enc;
    ForceOutputDecoder dec;
    SurfaceOut want = blank(), got = blank();
    std::vector<uint8_t> buf(16384);
    auto sync = [&]() { int n = enc.encode(want, buf.data(), int(buf.size())); dec.feed(buf.data(), n, got); return n; };
    auto same = [&]() {
        for (int i = 0; i < 64; ++i) {
            CHECK((got.pads[i].r >> 1) == (want.pads[i].r >> 1));
            CHECK((got.pads[i].g >> 1) == (want.pads[i].g >> 1));
            CHECK((got.pads[i].b >> 1) == (want.pads[i].b >> 1));
        }
        for (const auto& b : fmap::kButtons)
            if (b.note != fmap::kNone) CHECK(got.leds[uint16_t(b.control)] == want.leds[uint16_t(b.control)]);
        for (const auto& t : fmap::kTransport) CHECK(got.leds[uint16_t(t.control)] == want.leds[uint16_t(t.control)]);
        CHECK(std::memcmp(got.oled, want.oled, sizeof want.oled) == 0);
    };
    const int full = sync();   // first frame: everything
    CHECK(full > 200);
    same();
    CHECK(sync() == 0);        // nothing changed: nothing sent
    want.pads[5] = Rgb{200, 10, 30};
    CHECK(sync() == 12);       // one pad: one 12-byte message
    same();
    for (int i = 0; i < 64; ++i) want.pads[i] = Rgb{uint8_t(i * 4), 100, uint8_t(255 - i)};
    CHECK(sync() == 8 + 64 * 4);   // many pads: one 0x65 message with 64 entries, 264 bytes [V:S18 run 3]
    same();
    want.leds[uint16_t(Control::Play)] = Led::On;
    want.leds[uint16_t(Control::Shift)] = Led::Dim;
    CHECK(sync() == 6);
    same();
    oled_px(want, 3, 17, 9, true);
    const int one = sync();    // one pixel: the whole display (full-area frames only [A13])
    CHECK(one == 8 + 5 + fmap::kOledPacked);
    same();
    for (int k = 0; k < 2000; ++k) oled_px(want, rand() % 8, rand() % 128, rand() % 32, rand() & 1);
    sync();
    same();
    // A tiny output buffer: the rest goes out on later calls, and the panel converges.
    for (int i = 0; i < 64; ++i) want.pads[i] = Rgb{1, 2, uint8_t(i)};
    for (int k = 0; k < 8; ++k) for (int x = 0; x < 128; x += 3) oled_px(want, k, x, k * 3, true);
    for (int i = 0; i < 40; ++i) {
        const int n = enc.encode(want, buf.data(), 700);   // fits one full OLED frame
        CHECK(n <= 700);
        dec.feed(buf.data(), n, got);
    }
    same();
    CHECK(dec.unknown() == 0);
}

// Random bytes into both decoders: no crash, no out-of-range control.
static void test_fuzz() {
    ForceInputDecoder in;
    ForceOutputDecoder out;
    SurfaceOut s = blank();
    uint32_t x = 12345;
    uint8_t buf[4096];
    for (int round = 0; round < 400; ++round) {
        for (auto& b : buf) {
            x = x * 1664525u + 1013904223u;
            const uint32_t r = x >> 24;
            // bias towards structure: many status bytes, F0/F7, the Akai header
            b = uint8_t(r < 20 ? 0xF0 : r < 40 ? 0xF7 : r < 60 ? 0x47 : r < 90 ? (0x80 | (r & 0x7F)) : (x >> 9) & 0xFF);
        }
        in.feed(round % 3, buf, int(sizeof buf), 0, [&](const ControlEvent& e) {
            CHECK(uint16_t(e.control) < uint16_t(Control::kControlCount));
        });
        out.feed(buf, int(sizeof buf), s);
    }
}

// Byte sequences copied from the first device run (docs/concept/probe/surface-2026-12-12_run1.txt),
// on Public.
static void test_run1_replay() {
    // Top-left pad: Note On 127, aftertouch 127 then falling, a final 0, then Note Off (89 nn 00).
    auto ev = decode({0x99, 0x37, 0x7F, 0xA9, 0x37, 0x7F, 0xA9, 0x37, 0x7A, 0xA9, 0x37, 0x50, 0xA9, 0x37, 0x00,
                      0x89, 0x37, 0x00}, fmap::kPortPublic);
    CHECK(ev.size() == 6);
    if (ev.size() == 6) {
        CHECK(ev[0].control == pad(0, 1) && ev[0].kind == EventKind::Press && ev[0].value == 127);
        CHECK(ev[1].kind == EventKind::Pressure && ev[1].value == 127 && ev[3].value == 80);
        CHECK(ev[4].kind == EventKind::Pressure && ev[4].value == 0);
        CHECK(ev[5].control == pad(0, 1) && ev[5].kind == EventKind::Release);
    }
    // Corners: 0x36 top left, 0x75 bottom right.
    ev = decode({0x99, 0x36, 0x7F, 0x99, 0x75, 0x57}, fmap::kPortPublic);
    CHECK(ev.size() == 2 && ev[0].control == pad(0, 0) && ev[1].control == pad(7, 7) && ev[1].value == 87);
    // Launch column 0x38-0x3F, row below the pads 0x60-0x67, next row 0x29-0x30; release = 90 nn 00.
    for (int i = 0; i < 8; ++i) {
        ev = decode({0x90, uint8_t(0x38 + i), 0x7F, 0x90, uint8_t(0x38 + i), 0x00,
                     0x90, uint8_t(0x60 + i), 0x7F, 0x90, uint8_t(0x29 + i), 0x7F}, fmap::kPortPublic);
        CHECK(ev.size() == 4);
        if (ev.size() != 4) continue;
        CHECK(ev[0].control == launch(i) && ev[0].kind == EventKind::Press);
        CHECK(ev[1].control == launch(i) && ev[1].kind == EventKind::Release);
        CHECK(ev[2].control == track_sel(i) && ev[3].control == track_assign(i));
    }
    CHECK(fmap::kInputPort == fmap::kPortPublic);
    // The virtual surface sends what the panel sends: button release as Note On velocity 0.
    ControlEvent e{};
    e.control = launch(2);
    e.kind = EventKind::Release;
    uint8_t b[4];
    CHECK(encode_input(e, b, 4) == 3 && b[0] == 0x90 && b[1] == 0x3A && b[2] == 0);
    e.control = pad(7, 7);
    CHECK(encode_input(e, b, 4) == 3 && b[0] == 0x89 && b[1] == 0x75 && b[2] == 0);
}

// Byte sequences from the second M1 run (S18, docs/concept/probe/surface-2026-12-12_run2.txt), each
// on the port it arrived on.
static void test_s18_replay() {
    using V = std::vector<uint8_t>;
    // Named buttons: 90 nn 7F / 90 nn 00 on Public.
    const struct { uint8_t note; Control c; } named[] = {
        {0x00, Control::Navigate}, {0x01, Control::Knobs}, {0x02, Control::Menu}, {0x03, Control::Matrix},
        {0x04, Control::Note}, {0x05, Control::Master}, {0x09, Control::Clip}, {0x0B, Control::Mixer},
        {0x75, Control::StepSeq}, {0x76, Control::Arp}, {0x43, Control::Undo}, {0x26, Control::Delete},
        {0x7A, Control::Copy}, {0x34, Control::Select}, {0x25, Control::Edit}, {0x31, Control::Shift},
        {0x35, Control::TapTempo}, {0x5F, Control::StopAll}, {0x5B, Control::Mute}, {0x5C, Control::Solo},
        {0x5D, Control::RecArm}, {0x5E, Control::ClipStop}, {0x70, Control::Up}, {0x71, Control::Down},
        {0x72, Control::Left}, {0x73, Control::Right}, {0x6F, Control::JogPush}, {0x23, Control::Load},
        {0x24, Control::Save}};
    for (const auto& b : named) {
        auto ev = decode(V{0x90, b.note, 0x7F, 0x90, b.note, 0x00}, fmap::kPortPublic);
        CHECK(ev.size() == 2 && ev[0].control == b.c && ev[0].kind == EventKind::Press && ev[1].kind == EventKind::Release);
    }
    // Transport: Public CC and Private note at the same millisecond -> exactly one press, one release.
    ForceInputDecoder d;
    std::vector<ControlEvent> ev;
    auto emit = [&](const ControlEvent& e) { ev.push_back(e); };
    const struct { uint8_t cc, note; Control c; } tr[] = {
        {0x76, 0x52, Control::Play}, {0x75, 0x51, Control::Stop}, {0x77, 0x49, Control::Rec}};
    for (const auto& t : tr) {
        ev.clear();
        const uint8_t pub_on[] = {0xB0, t.cc, 0x7F}, priv_on[] = {0x90, t.note, 0x7F};
        const uint8_t pub_off[] = {0xB0, t.cc, 0x00}, priv_off[] = {0x90, t.note, 0x00};
        d.feed(fmap::kPortPublic, pub_on, 3, 1, emit);
        d.feed(fmap::kPortPrivate, priv_on, 3, 1, emit);
        d.feed(fmap::kPortPrivate, priv_off, 3, 2, emit);   // Private first this time: same result
        d.feed(fmap::kPortPublic, pub_off, 3, 2, emit);
        CHECK(ev.size() == 2 && ev[0].control == t.c && ev[0].kind == EventKind::Press && ev[1].kind == EventKind::Release);
    }
    CHECK(d.duplicates() == 6 && d.unknown() == 0);
    // The "other" window: 0x74, 0x23, 0x24, 0x37, 0x36, 0x7C, 0x7B in the order pressed.
    ev = decode(V{0x90, 0x74, 0x7F, 0x90, 0x74, 0x00, 0x90, 0x23, 0x7F, 0x90, 0x24, 0x7F, 0x90, 0x37, 0x7F,
                  0x90, 0x36, 0x7F, 0x90, 0x7C, 0x7F, 0x90, 0x7B, 0x7F}, fmap::kPortPublic);
    CHECK(ev.size() == 8);
    if (ev.size() == 8) {
        CHECK(ev[0].control == Control::LaunchMode && ev[1].kind == EventKind::Release);
        CHECK(ev[2].control == Control::Load && ev[3].control == Control::Save);
        CHECK(ev[4].control == Control::Minus && ev[5].control == Control::Plus);
        CHECK(ev[6].control == Control::AssignB && ev[7].control == Control::AssignA);
    }
    // Q-Link 1: touch, 83 absolute values 4 -> 77 -> 0, untouch as Note Off 80 53 00.
    static const uint8_t q1[] = {
        0x04, 0x05, 0x06, 0x07, 0x09, 0x0A, 0x0C, 0x0E, 0x10, 0x12, 0x14, 0x15, 0x16, 0x18, 0x1A, 0x1C, 0x1E, 0x20, 0x22, 0x25,
        0x27, 0x29, 0x2B, 0x2C, 0x2E, 0x30, 0x32, 0x33, 0x35, 0x37, 0x3A, 0x3C, 0x3E, 0x3F, 0x41, 0x43, 0x45, 0x46, 0x48, 0x49,
        0x4A, 0x4B, 0x4C, 0x4D, 0x4C, 0x4B, 0x4A, 0x49, 0x47, 0x45, 0x43, 0x41, 0x3E, 0x3B, 0x39, 0x36, 0x33, 0x30, 0x2D, 0x2B,
        0x28, 0x25, 0x23, 0x20, 0x1E, 0x1B, 0x19, 0x17, 0x16, 0x15, 0x13, 0x12, 0x10, 0x0F, 0x0D, 0x0C, 0x0A, 0x08, 0x07, 0x05,
        0x03, 0x02, 0x00};
    V qb{0x90, 0x53, 0x7F};
    for (uint8_t v : q1) qb.insert(qb.end(), {0xB0, 0x10, v});
    qb.insert(qb.end(), {0x80, 0x53, 0x00});
    ev = decode(qb, fmap::kPortPublic);
    CHECK(ev.size() == 1 + 82 + 1);
    if (ev.size() == 84) {
        CHECK(ev[0].control == qlink(0) && ev[0].kind == EventKind::Touch);
        CHECK(ev[83].control == qlink(0) && ev[83].kind == EventKind::Untouch);
        int sum = 0, up = 0, mx = 0;
        for (int i = 1; i <= 82; ++i) {
            CHECK(ev[i].control == qlink(0) && ev[i].kind == EventKind::Turn);
            sum += ev[i].value;
            up += ev[i].value > 0;
            const int a = ev[i].value < 0 ? -ev[i].value : ev[i].value;
            if (a > mx) mx = a;
        }
        CHECK(sum == 0 - 4);          // net movement from the reference 4 to 0
        CHECK(up == 43 && mx == 3);   // 43 steps right, then left; steps of 1-3
    }
    // Jog: CC 0x64, 01 = right, 7F = left.
    ev = decode({0xB0, 0x64, 0x01, 0xB0, 0x64, 0x01, 0xB0, 0x64, 0x7F}, fmap::kPortPublic);
    CHECK(ev.size() == 3 && ev[0].control == Control::Jog && ev[0].value == 1 && ev[2].value == -1);
    // 0x60 is a track-row NOTE, not the jog.
    ev = decode({0x90, 0x60, 0x7F}, fmap::kPortPublic);
    CHECK(ev.size() == 1 && ev[0].control == track_sel(0));
    // Crossfader: CC 0x20, absolute.
    ev = decode({0xB0, 0x20, 0x01, 0xB0, 0x20, 0x40, 0xB0, 0x20, 0x7F, 0xB0, 0x20, 0x00}, fmap::kPortPublic);
    CHECK(ev.size() == 4 && ev[0].control == Control::Crossfader && ev[0].kind == EventKind::Position);
    CHECK(ev.size() == 4 && ev[1].value == 64 && ev[2].value == 127 && ev[3].value == 0);
    // Pads after the identity request: unchanged (ch 10, Public).
    ev = decode({0x99, 0x57, 0x34, 0xA9, 0x57, 0x10, 0x89, 0x57, 0x00}, fmap::kPortPublic);
    CHECK(ev.size() == 3 && ev[0].control == pad(4, 1) && ev[0].value == 52 && ev[2].kind == EventKind::Release);
    // Identity reply on Public and on Private (tail elided as in the log).
    ForceInputDecoder di;
    for (int p : {fmap::kPortPublic, fmap::kPortPrivate})
        di.feed(p, fmap::kIdentityReply, int(sizeof fmap::kIdentityReply), 0, [&](const ControlEvent&) { CHECK(false); });
    CHECK(di.identity_seen() && di.identity_is_force() && di.identity_replies() == 2 && di.unknown() == 0);
}

// Absolute Q-Link edge cases: 7-bit wrap, repeats, reconnect.
static void test_qlink_absolute() {
    CHECK(fmap::qlink_delta(127, 0) == 1 && fmap::qlink_delta(0, 127) == -1);
    CHECK(fmap::qlink_delta(126, 2) == 4 && fmap::qlink_delta(2, 126) == -4);
    CHECK(fmap::qlink_delta(10, 10) == 0 && fmap::qlink_delta(0, 64) == 64 && fmap::qlink_delta(64, 0) == 64 && fmap::qlink_delta(1, 66) == -63);
    ForceInputDecoder d;
    std::vector<ControlEvent> ev;
    auto feed = [&](std::initializer_list<uint8_t> b) {
        const std::vector<uint8_t> v(b);
        d.feed(fmap::kPortPublic, v.data(), int(v.size()), 0, [&](const ControlEvent& e) { ev.push_back(e); });
    };
    feed({0xB0, 0x13, 126, 0xB0, 0x13, 127, 0xB0, 0x13, 0, 0xB0, 0x13, 2, 0xB0, 0x13, 2});   // Q-Link 4 across 127 -> 0
    CHECK(ev.size() == 3 && ev[0].control == qlink(3) && ev[0].value == 1 && ev[1].value == 1 && ev[2].value == 2);
    ev.clear();
    feed({0xB0, 0x13, 125});                                    // and back down across 0 -> 127
    CHECK(ev.size() == 1 && ev[0].value == -5);
    // Each Q-Link keeps its own reference.
    ev.clear();
    feed({0xB0, 0x17, 50, 0xB0, 0x17, 52, 0xB0, 0x13, 124});
    CHECK(ev.size() == 2 && ev[0].control == qlink(7) && ev[0].value == 2 && ev[1].control == qlink(3) && ev[1].value == -1);
    // Reconnect: the MCU moved on while KERN was not listening; the first value is a new reference.
    d.reset_references();
    ev.clear();
    feed({0xB0, 0x13, 30, 0xB0, 0x13, 31});
    CHECK(ev.size() == 1 && ev[0].value == 1);
    // The virtual surface: a fresh decoder after many turns still sees the right deltas.
    ForceInputEncoder enc;
    ControlEvent e{};
    e.control = qlink(5);
    e.kind = EventKind::Turn;
    uint8_t b[64];
    for (int i = 0; i < 40; ++i) { e.value = 7; enc.encode(e, fmap::kPortPublic, b, sizeof b); }   // 64 + 280: wraps twice
    e.value = -2;
    const int n = enc.encode(e, fmap::kPortPublic, b, sizeof b);
    auto out = decode(std::vector<uint8_t>(b, b + n));
    CHECK(out.size() == 1 && out[0].control == qlink(5) && out[0].value == -2);
    CHECK(enc.encode(e, fmap::kPortPrivate, b, sizeof b) == 0);   // Q-Links only on Public
    // PLAY on both ports, as the panel sends it.
    e.control = Control::Play;
    e.kind = EventKind::Press;
    CHECK(enc.encode(e, fmap::kPortPublic, b, sizeof b) == 3 && b[0] == 0xB0 && b[1] == 0x76 && b[2] == 0x7F);
    CHECK(enc.encode(e, fmap::kPortPrivate, b, sizeof b) == 3 && b[0] == 0x90 && b[1] == 0x52 && b[2] == 0x7F);
    e.control = Control::Rec;
    e.kind = EventKind::Release;
    CHECK(enc.encode(e, fmap::kPortPublic, b, sizeof b) == 3 && b[0] == 0xB0 && b[1] == 0x77 && b[2] == 0x00);
    CHECK(enc.encode(e, fmap::kPortPrivate, b, sizeof b) == 3 && b[0] == 0x90 && b[1] == 0x49 && b[2] == 0x00);
    // Q-Link untouch is a Note Off, buttons a Note On 0.
    e.control = qlink(1);
    e.kind = EventKind::Untouch;
    CHECK(enc.encode(e, fmap::kPortPublic, b, sizeof b) == 3 && b[0] == 0x80 && b[1] == 0x54 && b[2] == 0);
}

// Output: singles only, the per-frame budget, coalescing, no starvation, bytes as the panel takes them.
static void test_output_budget() {
    // One pad: exactly the message that lit pads in S18.
    {
        ForceOutputEncoder enc;
        SurfaceOut want = blank();
        std::vector<uint8_t> buf(16384);
        while (enc.pending()) enc.encode(want, buf.data(), int(buf.size()));
        want.pads[9] = Rgb{254, 0, 2};
        const int n = enc.encode(want, buf.data(), int(buf.size()));
        const uint8_t msg[] = {0xF0, 0x47, 0x00, 0x40, 0x65, 0x00, 0x04, 0x09, 0x7F, 0x00, 0x01, 0xF7};
        CHECK(n == 12 && std::memcmp(buf.data(), msg, 12) == 0);
        // Transport LED and a button LED: CC on channel 1.
        want.leds[uint16_t(Control::Rec)] = Led::On;
        want.leds[uint16_t(Control::Undo)] = Led::Dim;
        const int m = enc.encode(want, buf.data(), int(buf.size()));
        CHECK(m == 6);
        bool rec = false, undo = false;
        for (int i = 0; i + 2 < m; i += 3) {
            rec |= buf[i] == 0xB0 && buf[i + 1] == 0x49 && buf[i + 2] == 3;
            undo |= buf[i] == 0xB0 && buf[i + 1] == 0x43 && buf[i + 2] == 1;
        }
        CHECK(rec && undo);
    }
    // A full repaint under the frame budget: never a batch, pads + LEDs in the first frame, OLEDs
    // finish within a few frames, and the decoded panel equals the state.
    ForceOutputEncoder enc;
    ForceOutputDecoder dec;
    SurfaceOut want = blank(), got = blank();
    for (int i = 0; i < 64; ++i) want.pads[i] = Rgb{uint8_t(i * 4), uint8_t(255 - i), 77};
    for (int c = 0; c < int(Control::kControlCount); ++c) want.leds[c] = (c & 1) ? Led::On : Led::Dim;
    for (int k = 0; k < kOledCount; ++k)
        for (int y = 0; y < kOledH; ++y)
            for (int x = 0; x < kOledW; ++x) oled_px(want, k, x, y, ((x + y + k) % 3) == 0);
    std::vector<uint8_t> buf(fmap::kFrameBudget);
    int frames = 0, first = 0;
    while (enc.pending() && frames < 60) {
        const int n = enc.encode(want, buf.data(), fmap::kFrameBudget);
        CHECK(n <= fmap::kFrameBudget);
        for (int i = 0; i + 4 < n; ++i) CHECK(!(buf[i] == 0xF0 && buf[i + 4] == fmap::kSxPadAll));
        if (frames == 0) first = n;
        dec.feed(buf.data(), n, got);
        ++frames;
    }
    CHECK(!enc.pending());
    CHECK(first >= 8 + 64 * 4);
    CHECK(frames <= 10);  // 8 full OLED frames of 599 bytes, one per 1 KB frame
    for (int i = 0; i < 64; ++i) CHECK(got.pads[i].r >> 1 == want.pads[i].r >> 1 && got.pads[i].g >> 1 == want.pads[i].g >> 1);
    CHECK(std::memcmp(got.oled, want.oled, sizeof want.oled) == 0);
    CHECK(dec.unknown() == 0);
    // Constant pad animation at the budget: OLED changes still get through (no starvation).
    want.oled[6][20][12] ^= 0x08;
    for (int f = 0; f < 4; ++f) {
        for (int i = 0; i < 64; ++i) want.pads[i] = Rgb{uint8_t(f * 50 + i), uint8_t(i), uint8_t(f * 9)};
        const int n = enc.encode(want, buf.data(), fmap::kFrameBudget);
        dec.feed(buf.data(), n, got);
    }
    CHECK(std::memcmp(got.oled, want.oled, sizeof want.oled) == 0);
    // Several changes between frames coalesce: only the last colour is sent.
    want.pads[3] = Rgb{10, 10, 10};
    want.pads[3] = Rgb{200, 0, 0};
    std::vector<uint8_t> big(16384);
    int n = enc.encode(want, big.data(), int(big.size()));
    CHECK(n == 0 || n == fmap::kPadMsgBytes);   // one entry
    // The panel (and the virtual surface) ignore the batch message.
    SurfaceOut s = blank();
    uint8_t rgb[192];
    std::memset(rgb, 0x7F, sizeof rgb);
    const int w = akai_sysex(big.data(), int(big.size()), fmap::kSxPadAll, rgb, 192);
    ForceOutputDecoder d2;
    d2.feed(big.data(), w, s);
    CHECK(d2.batches_ignored() == 1 && s.pads[0].r == 0);
    // The identity request is what the runtime sends at start-up.
    const uint8_t idr[] = {0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7};
    CHECK(std::memcmp(fmap::kIdentityRequest, idr, sizeof idr) == 0);
    ForceOutputDecoder d3;
    d3.feed(fmap::kIdentityRequest, int(sizeof fmap::kIdentityRequest), s);
    CHECK(d3.identity_requests() == 1);
    CHECK(fmap::kOutputPort == fmap::kPortPublic && fmap::kInputPort == fmap::kPortPublic);
}

// A47: with a limit, OLED frames never exceed it, pads still go out every frame, and every display
// converges to its latest image.
static void test_oled_rate_limit() {
    ForceOutputEncoder enc;
    ForceOutputDecoder dec;
    enc.set_oled_limit(4);
    SurfaceOut want = blank(), got = blank();
    std::vector<uint8_t> buf(fmap::kFrameBudget);
    uint64_t t = 1000000000ull;
    int oled_msgs = 0, pad_frames = 0;
    for (int f = 0; f < 120; ++f, t += 16666667ull) {   // 2 s at 60 Hz, everything changing
        for (int i = 0; i < 64; ++i) want.pads[i] = Rgb{uint8_t(f * 2), uint8_t(i), 9};
        for (int k = 0; k < kOledCount; ++k) oled_px(want, k, f % 128, k, true);
        enc.tick(t);
        const int n = enc.encode(want, buf.data(), fmap::kFrameBudget);
        bool pads = false;
        for (int i = 0; i + 4 < n; ++i) {
            if (buf[i] == 0xF0 && buf[i + 4] == fmap::kSxOled) ++oled_msgs;
            if (buf[i] == 0xF0 && buf[i + 4] == fmap::kSxPadOne) pads = true;
        }
        pad_frames += pads;
        dec.feed(buf.data(), n, got);
    }
    CHECK(oled_msgs >= 7 && oled_msgs <= 9);   // 4/s for 2 s, plus the first token
    CHECK(pad_frames >= 119);
    for (int f = 0; f < 180; ++f, t += 16666667ull) {   // 3 s quiet: every display catches up
        enc.tick(t);
        const int n = enc.encode(want, buf.data(), fmap::kFrameBudget);
        dec.feed(buf.data(), n, got);
    }
    CHECK(std::memcmp(got.oled, want.oled, sizeof want.oled) == 0);
}

// 11 §4 item 4: the OLED of the Q-Link in the hand goes first; while it keeps changing it takes
// about half the budget and the other displays still converge.
static void test_oled_prefer() {
    ForceOutputEncoder enc;
    ForceOutputDecoder dec;
    enc.set_oled_limit(8);
    SurfaceOut want = blank(), got = blank();
    std::vector<uint8_t> buf(fmap::kFrameBudget);
    uint64_t t = 1000000000ull;
    auto first_oled = [&](int n) {
        for (int i = 0; i + 5 < n; ++i)
            if (buf[i] == 0xF0 && buf[i + 4] == fmap::kSxOled) return int(buf[i + 7]);
        return -1;
    };
    // Settle, then a bank change: every display changes, Q-Link 6 is touched.
    for (int f = 0; f < 120; ++f, t += 16666667ull) { enc.tick(t); dec.feed(buf.data(), enc.encode(want, buf.data(), fmap::kFrameBudget), got); }
    for (int k = 0; k < kOledCount; ++k) oled_px(want, k, 5, 5, true);
    enc.prefer_oleds(1u << 5);
    int first = -1, sent5 = 0, sent_other = 0;
    for (int f = 0; f < 120; ++f, t += 16666667ull) {   // 2 s, display 6 changing every frame
        oled_px(want, 5, f % 128, 20, true);
        enc.tick(t);
        const int n = enc.encode(want, buf.data(), fmap::kFrameBudget);
        for (int i = 0; i + 5 < n; ++i)
            if (buf[i] == 0xF0 && buf[i + 4] == fmap::kSxOled) (buf[i + 7] == 5 ? sent5 : sent_other)++;
        if (first < 0) first = first_oled(n);
        dec.feed(buf.data(), n, got);
    }
    CHECK(first == 5);
    CHECK(sent5 >= 6 && sent_other >= 7);              // shared, nobody starves
    enc.prefer_oleds(0);
    for (int f = 0; f < 120; ++f, t += 16666667ull) { enc.tick(t); dec.feed(buf.data(), enc.encode(want, buf.data(), fmap::kFrameBudget), got); }
    CHECK(std::memcmp(got.oled, want.oled, sizeof want.oled) == 0);
}

// The track rows are RGB buttons (spikes/surface check 12, UI14): they go out in the pads' 0x65
// message as pads 64-79 (72-79 the select row, 64-71 the assign row, left to right), never as LED CCs.
static void test_track_rows_rgb() {
    ForceOutputEncoder enc;
    ForceOutputDecoder dec;
    SurfaceOut want = blank(), got = blank();
    std::vector<uint8_t> buf(16384);
    auto sync = [&]() { int n = enc.encode(want, buf.data(), int(buf.size())); dec.feed(buf.data(), n, got); return n; };
    sync();
    CHECK(fmap::row_colour_index(0) == 72 && fmap::row_colour_index(7) == 79);
    CHECK(fmap::row_colour_index(8) == 64 && fmap::row_colour_index(15) == 71);
    CHECK(surface_row(track_sel(2)) == 2 && surface_row(track_assign(5)) == 13 && surface_row(Control::Play) == -1);
    want.rows[surface_row(track_sel(2))] = Rgb{200, 100, 0};
    int n = sync();
    CHECK(n == 12 && buf[4] == fmap::kSxPadOne && buf[7] == 74 && buf[8] == 100 && buf[9] == 50 && buf[10] == 0);
    want.rows[surface_row(track_assign(0))] = Rgb{0, 0, 254};
    n = sync();
    CHECK(n == 12 && buf[7] == 64 && buf[10] == 127);
    CHECK(got.rows[2].r >> 1 == 100 && got.rows[8].b >> 1 == 127);
    // LED states on the rows send nothing (the rows ignore CCs; values above 3 light other buttons).
    want.leds[uint16_t(track_sel(1))] = Led::On;
    want.leds[uint16_t(track_assign(1))] = Led::Dim;
    CHECK(sync() == 0);
    // A full repaint sends all 16 rows with the 64 pads: one message of 80 entries.
    enc.invalidate();
    CHECK(sync() > 8 + 80 * 4 - 1);
    CHECK(dec.unknown() == 0);
}


// PL22: the MCU's Q-Link counter stops at 0 and 127 [A11] and starts at 0, so a left turn there sent
// nothing. KERN sets each Q-Link at rest back to 64; a jump that crossed the set in flight is dropped.
static void test_qlink_recentre() {
    ForceInputDecoder d;
    int mcu = 0;   // the MCU's counter for Q-Link 1, as after MPC stops
    uint64_t t = 1000000000ull;
    int turned = 0, events = 0;
    auto feed = [&](uint8_t v) {
        const uint8_t b[] = {0xB0, fmap::kQlinkCcBase, v};
        d.feed(fmap::kPortPublic, b, 3, t, [&](const ControlEvent& e) { turned += e.value; ++events; });
    };
    auto click = [&](int s) {   // one panel message: the counter moves, stops at the ends, sends on change
        const int n = mcu + s < 0 ? 0 : mcu + s > 127 ? 127 : mcu + s;
        t += 10000000ull;
        if (n == mcu) return;
        mcu = n;
        feed(uint8_t(mcu));
    };
    auto recentre = [&]() {     // a frame: the MCU takes the counter KERN sets
        uint8_t out[64];
        const int n = d.qlink_recentre(t, out, int(sizeof out));
        for (int i = 0; i + 2 < n; i += 3)
            if (out[i] == 0xB0 && out[i + 1] == fmap::kQlinkCcBase) mcu = out[i + 2];
        return n;
    };
    CHECK(recentre() == 8 * 3 && mcu == 64);           // first frame: all eight to the centre
    CHECK(recentre() == 0);
    click(-1);
    CHECK(turned == -1);                               // the first left click counts
    for (int i = 0; i < 40; ++i) click(-2);            // down to the stop at 0
    CHECK(mcu == 0 && turned == -64);
    CHECK(recentre() == 0);                            // still turning: no set
    t += 300000000ull;
    CHECK(recentre() == 3 && mcu == 64);               // at rest: back to the centre
    turned = 0;
    for (int i = 0; i < 5; ++i) click(-2);
    CHECK(turned == -10);                              // turns left again
    t += 300000000ull;
    CHECK(recentre() == 0);                            // at rest near the centre (54): left alone
    for (int i = 0; i < 5; ++i) click(-2);
    // A value sent before the MCU took the set (in flight) only moves the reference.
    t += 300000000ull;
    CHECK(mcu == 44 && recentre() == 3);
    turned = events = 0;
    feed(43);                                          // stale: 44 - 1, counts from 44
    CHECK(turned == -1 && events == 1);
    feed(63);                                          // the set landing late: reference only
    CHECK(events == 1);
    feed(62);
    CHECK(turned == -2 && events == 2);
    CHECK(d.qlink_recentre_on());
    // A panel that ignores the sets: no turn is lost after a set, and recentring stops (the regression
    // of 2026-12-13: one-click turns after a rest read as jumps and were dropped).
    {
        ForceInputDecoder di;
        int ctr = 0, sum = 0, evs = 0;
        uint64_t ti = 1000000000ull;
        auto turn1 = [&](int s) {
            ctr += s;
            ti += 10000000ull;
            const uint8_t b[] = {0xB0, fmap::kQlinkCcBase, uint8_t(ctr)};
            di.feed(fmap::kPortPublic, b, 3, ti, [&](const ControlEvent& e) { sum += e.value; ++evs; });
        };
        uint8_t out[64];
        CHECK(di.qlink_recentre(ti, out, int(sizeof out)) == 24);   // ignored: the counter stays at 0
        turn1(1);                                                    // first value: reference only
        turn1(1);
        CHECK(sum == 1);
        for (int i = 0; i < 20; ++i) turn1(2);
        CHECK(sum == 41);
        ti += 300000000ull;
        CHECK(di.qlink_recentre(ti, out, int(sizeof out)) == 3);     // 42 is far from 64: a set, ignored
        turn1(1);                                                    // one click after the rest still counts
        CHECK(sum == 42 && evs == 22);
        CHECK(!di.qlink_recentre_on() && di.qlink_sets_ignored() >= 2 && di.qlink_sets_taken() == 0);
        ti += 300000000ull;
        CHECK(di.qlink_recentre(ti, out, int(sizeof out)) == 0);     // off
        turn1(-1);
        CHECK(sum == 41);
    }
    // The virtual surface takes the set too.
    ForceOutputDecoder od;
    SurfaceOut so{};
    const uint8_t set[] = {0xB0, uint8_t(fmap::kQlinkCcBase + 3), 64};
    od.feed(set, 3, so);
    CHECK(od.take_qlink_set(3) == 64 && od.take_qlink_set(3) == -1 && od.unknown() == 0);
}

int main() {
    test_qlink_recentre();
    test_track_rows_rgb();
    test_parser();
    test_button_map_unique();
    test_input_roundtrip();
    test_oled_pack();
    test_oled_rate_limit();
    test_oled_prefer();
    test_output_roundtrip();
    test_fuzz();
    test_run1_replay();
    test_s18_replay();
    test_qlink_absolute();
    test_output_budget();
    if (g_fail) { std::fprintf(stderr, "%d checks failed\n", g_fail); return 1; }
    std::printf("surface protocol: ok\n");
    return 0;
}
