// KERN: every Force surface message, in one table, each tagged with where its number comes from.
//
// Tags: [V:S18] = measured on the owner's Force with MPC stopped (M1, spikes/surface, three runs on
// 2026-12-12; raw logs docs/concept/probe/surface-2026-12-12_{run1,run2,lights-private}.txt; the
// protocol table in 01 §5). [Ann] = still assumed, with its entry in docs/concept/ASSUMPTIONS.md and
// the source it rests on:
//   S4  = the Akai MPC/Force protocol notes summarised in 01 §5,
//   S10 = TheKikGen, MPCLiveXplore-libs, src/tkgl_midimapper.h, FORCE_BT_* / FORCEPADS_NOTE_OFFSET /
//         COLOR_* constants (https://github.com/TheKikGen/MPCLiveXplore-libs, fetched 2026-12-12).
//         Licence: CC BY-NC 4.0, not CC0: no text or code is copied from it; only the numbers it
//         documents are used here as facts, with this citation.
// Where S4 and S10 disagreed, S18 mostly confirmed S10.
//
// Only messages MPC itself sends to the surface are used for output, plus the Universal Identity
// Request. Nothing here concerns the Linux <-> surface MCU authentication.
//
// Owner: surface agent.
#pragma once
#include <cstdint>
#include "../ipc/controls.hpp"

namespace kern::fmap {

// ---- ports (01 §5): rawmidi subdevices of card "Force" ----
constexpr int kPortPublic = 0, kPortPrivate = 1, kPortDin = 2, kPorts = 3;
// [V:S18] All input arrives on Public (pads ch 10; buttons, Q-Links, jog, crossfader ch 1), with no
// start-up sequence and no keep-alive (A07). The only Private input is a duplicate of PLAY / STOP / REC
// (kTransport). The decoder still reads every port.
constexpr int kInputPort = kPortPublic;
// [V:S18] Pad colours, button LEDs and OLEDs light on Public and on Private alike. Public is used: MPC
// writes the bulk of its output there (01 §5, S12) and every lit attempt in S18 included it.
constexpr int kOutputPort = kPortPublic;

// ---- SysEx ----
// Header F0 47 00 40 <cmd> <lenH> <lenL> <data> F7, len = data bytes (spikes/surface/surf.c `akai`).
constexpr uint8_t kSxManufacturer = 0x47, kSxDevice = 0x00, kSxProduct = 0x40;
constexpr uint8_t kSxPadOne = 0x65;    // <pad> <r> <g> <b>, 7-bit: lit pads one by one   [V:S4; V:S18]
constexpr uint8_t kSxPadAll = 0x64;    // 192 bytes RGB as S4 gives it: lit NOTHING [V:S18]; the working
                                       // format is [A10]. Never sent; kern-vsurface ignores it as the
                                       // panel does.
constexpr uint8_t kSxOled = 0x0B;      // <id y0 y1 x0 x1> <packed>: accepted [V:S18]; layout [A13]
// 62 00 01 02 ("clear pads" per MockbaMod, "set MIDI port?" per S4): input still arrived after it
// [V:S18], meaning [A10]. Not used; KERN clears with black single-pad messages.

// Identity request (device 7F = all). The MCU answers on Public and on Private:
// F0 7E 00 06 02 47 40 00 19 ... F7 = Akai, family 0x0040, model 0x0019 [V:S18]. Sent at start-up on
// both ports, before any output: every lit output in S18 came after one, the one attempt before any
// lit nothing [A12].
inline constexpr uint8_t kIdentityRequest[] = {0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7};
constexpr uint8_t kIdentityFamily = 0x40, kIdentityModel = 0x19;   // reply bytes 6 and 8 [V:S18]
// The reply as far as S18 printed it; the panel sends 20 more bytes (not printed: may hold a serial)
// before F7. kern-vsurface answers with this prefix and F7.
inline constexpr uint8_t kIdentityReply[] = {0xF0, 0x7E, 0x00, 0x06, 0x02, 0x47, 0x40, 0x00,
                                             0x19, 0x00, 0x00, 0x04, 0x03, 0x7F, 0xF7};

// ---- pads [V:S18] (A08, A09) ----
// Notes 0x36 + n, n = row * 8 + col, row 0 top: 0x36 top left .. 0x75 bottom right, row by row.
// Channel 10 (status 0x99 / 0x89 / 0xA9): Note On, Note Off (89 nn 00), polyphonic aftertouch.
//  - Note On velocity is 127 on every firm press; only glancing or neighbour touches send less (1..87,
//    often 5-30 ms long). The velocity is real but saturates almost at once.
//  - Poly aftertouch starts 67-77 ms after the Note On (median 72), then follows the finger every
//    10 ms, only on change, 0..127; the first value is usually 127. A final 0 precedes the Note Off.
//  Hence KERN takes velocity from the Note On (no added latency; personalities/step: VelMode) and
//  uses aftertouch as a continuous performance control, never to derive the hit's velocity.
constexpr uint8_t kPadChannel = 9;
constexpr uint8_t kPadNoteBase = 0x36;
constexpr int kAftertouchOnsetMs = 72;    // [V:S18] Note On -> first poly aftertouch (67-77)
constexpr int kAftertouchPeriodMs = 10;   // [V:S18] cadence while the pressure changes
// Pad index in the colour messages = n (row 0 top). [V:S18] single messages lit the pads one by one;
// that the index order matches the note order is [A10] (the order was not noted).

// ---- buttons, LEDs [V:S18] ----
// Every button: 90 nn 7F on press, 90 nn 00 (Note On, velocity 0) on release, channel 1, Public.
// LED: CC on channel 1, CC number = the button's note; lit on Public and on Private, bright and dim
// told apart [V:S18]. Values 0 off, 1 dim, 2 flash, 3 full [S4; A12] (flash not confirmed). KERN
// blinks itself, so only 0 / 1 / 3 are sent.
constexpr uint8_t kButtonChannel = 0;
constexpr uint8_t kNone = 0xFF;          // no known message: the control is not reachable on the Force
constexpr uint8_t kLedOff = 0, kLedDim = 1, kLedOn = 3;

struct ButtonNote { Control control; uint8_t note; const char* src; };

// The panel has no XYFX, METRONOME or OVERDUB button [V:S18] (A61): XYFX keeps kNone so the virtual
// surface and the screen can still offer it; METRONOME and OVERDUB have no entry.
inline constexpr ButtonNote kButtons[] = {
    {Control::Navigate, 0x00, "V:S18"},
    {Control::Knobs, 0x01, "V:S18"},
    {Control::Menu, 0x02, "V:S18"},
    {Control::Matrix, 0x03, "V:S18; 0x0B once in an unlit try, A11"},
    {Control::Note, 0x04, "V:S18"},
    {Control::Master, 0x05, "V:S18"},
    {Control::Clip, 0x09, "V:S18"},
    {Control::Mixer, 0x0B, "V:S18"},
    {Control::StepSeq, 0x75, "V:S18 (S10; S4 had 0x53)"},
    {Control::Arp, 0x76, "V:S18 (S10; S4 had 0x25)"},
    {Control::XyFx, kNone, "V:S18: no such button (A61)"},
    {Control::Undo, 0x43, "V:S18"},
    {Control::Delete, 0x26, "V:S18"},
    {Control::Copy, 0x7A, "V:S18"},
    {Control::Select, 0x34, "V:S18"},
    {Control::Edit, 0x25, "V:S18"},
    {Control::Shift, 0x31, "V:S18"},
    {Control::TapTempo, 0x35, "V:S18"},
    {Control::StopAll, 0x5F, "V:S18"},
    {Control::Mute, 0x5B, "V:S18"},
    {Control::Solo, 0x5C, "V:S18"},
    {Control::RecArm, 0x5D, "V:S18"},
    {Control::ClipStop, 0x5E, "V:S18"},
    {Control::Up, 0x70, "V:S18"},
    {Control::Down, 0x71, "V:S18"},
    {Control::Left, 0x72, "V:S18"},
    {Control::Right, 0x73, "V:S18"},
    {Control::JogPush, 0x6F, "V:S18"},
    {Control::Load, 0x23, "number V:S18; label S10, A11"},
    {Control::Save, 0x24, "number V:S18; label S10, A11"},
    // Pressed in one free window whose order was not noted [V:S18]: numbers measured, labels S10 / A62,
    // which is which A11. 0x37 / 0x36 presumably - / +.
    {Control::LaunchMode, 0x74, "number V:S18; label S10 LAUNCH, A11"},
    {Control::AssignA, 0x7B, "number V:S18; label S10, A11"},
    {Control::AssignB, 0x7C, "number V:S18; label S10, A11"},
    {Control::Minus, 0x37, "number V:S18; label A11 A62"},
    {Control::Plus, 0x36, "number V:S18; label A11 A62"},
    // launch column, top to bottom
    {launch(0), 0x38, "V:S18"}, {launch(1), 0x39, "V:S18"}, {launch(2), 0x3A, "V:S18"}, {launch(3), 0x3B, "V:S18"},
    {launch(4), 0x3C, "V:S18"}, {launch(5), 0x3D, "V:S18"}, {launch(6), 0x3E, "V:S18"}, {launch(7), 0x3F, "V:S18"},
    // The two rows below the pads, left to right [V:S18]: the row directly below sends 0x60-0x67, the
    // next row down 0x29-0x30. Which row is which FUNCTION is [A44]: directly below = track select (S10
    // "column pads"), the next row = the assign row MUTE / SOLO / REC ARM / CLIP STOP (S10 "mute pads").
    {track_sel(0), 0x60, "V:S18; role A44"}, {track_sel(1), 0x61, "V:S18; role A44"},
    {track_sel(2), 0x62, "V:S18; role A44"}, {track_sel(3), 0x63, "V:S18; role A44"},
    {track_sel(4), 0x64, "V:S18; role A44"}, {track_sel(5), 0x65, "V:S18; role A44"},
    {track_sel(6), 0x66, "V:S18; role A44"}, {track_sel(7), 0x67, "V:S18; role A44"},
    {track_assign(0), 0x29, "V:S18; role A44"}, {track_assign(1), 0x2A, "V:S18; role A44"},
    {track_assign(2), 0x2B, "V:S18; role A44"}, {track_assign(3), 0x2C, "V:S18; role A44"},
    {track_assign(4), 0x2D, "V:S18; role A44"}, {track_assign(5), 0x2E, "V:S18; role A44"},
    {track_assign(6), 0x2F, "V:S18; role A44"}, {track_assign(7), 0x30, "V:S18; role A44"},
};

// ---- transport [V:S18] ----
// PLAY / STOP / REC each send TWO messages per press, at the same millisecond: CC on Public (127 press,
// 0 release) and a note on Private (90 nn 7F / 90 nn 00). The decoder takes the Public CC and drops the
// Private note (counted in duplicates()): Public carries every other control, so one stream keeps the
// exact order of transport against pads and SHIFT / REC chords, and the result does not depend on the
// order in which two ports are read. Dropping by port, not by time, cannot double-fire on a fast tap.
// The CCs 0x75 / 0x76 equal the NOTES of STEP SEQ / ARP; different message types, no clash.
// LED: CC = the S10 note (0x52 / 0x51 / 0x49), since CC 0x75 / 0x76 already light STEP SEQ / ARP
// [A12: transport LED numbers not measured].
struct TransportButton { Control control; uint8_t cc_public, note_private, led_cc; };
inline constexpr TransportButton kTransport[] = {
    {Control::Play, 0x76, 0x52, 0x52},
    {Control::Stop, 0x75, 0x51, 0x51},
    {Control::Rec, 0x77, 0x49, 0x49},
};

// ---- Q-Links, jog, crossfader ----
// Q-Link turn [V:S18 for Q-Link 1, A11 for 2-8 = 0x11-0x17]: an ABSOLUTE CC 0x10 + n, 0..127, steps of
// 1-3 per 10 ms message (S4 and S10 had it relative). The decoder turns it back into relative Turn
// deltas (ForceInputDecoder, qlink_delta below), so the control map keeps getting detents.
constexpr uint8_t kQlinkCcBase = 0x10;
// Touch: Note On 0x53 + n (90 nn 7F), release as Note OFF (80 nn 00, unlike the buttons) [V:S18].
constexpr uint8_t kQlinkTouchBase = 0x53;
// Jog: CC 0x64, one message per click, 1 = right, 127 = left [V:S18]. (0x60 is a track-row note.)
constexpr uint8_t kJogCc = 0x64;
// Crossfader: CC 0x20, absolute 0..127, about 100 messages per full sweep [V:S18].
constexpr uint8_t kCrossfaderCc = 0x20;
// Master and headphone volume: analog, send nothing [V:S18].

// Delta between two absolute Q-Link values, 7-bit wrap aware: the shorter way round, -63..+64.
// [A11] whether the MCU wraps 127 -> 0 or stops at the ends: S18 saw 4..77..0, and the turn ended
// at exactly 0, which may be a stop. If it stops, turning further at an end sends nothing and KERN
// cannot see it (A11: can the value be set by a message?). If it wraps, 127 -> 0 is +1 here.
// A step of 64 or more in one message (S18's largest was 3) is ambiguous; it is read the short way.
constexpr int qlink_delta(uint8_t last, uint8_t now) {
    int d = int(now & 0x7F) - int(last & 0x7F);
    if (d > 64) d -= 128;
    else if (d <= -64) d += 128;
    return d;
}
// The largest step the virtual surface puts in one message (the panel sends 1-3 [V:S18]); no more
// than kQlinkMaxPlausible below, which the decoder still takes as a turn.
constexpr int kQlinkMaxStep = 16;
// The MCU's counter starts at 0 when MPC stops and S18 saw a turn end at exactly 0: if it stops at
// the ends [A11], a left turn at 0 (or a right turn at 127) sends nothing, so the knob seems dead in
// one direction (the owner, 2026-12-13, BACKLOG PL22). The host can set the counter [V:S18: CC 0x10 =
// 100, the next click gave 101], so KERN puts a Q-Link back to the centre when the port opens and
// when it rests (kQlinkRecentreNs after its last message) more than kQlinkMaxPlausible away from it.
// A jump larger than kQlinkMaxPlausible in one message only moves the reference: so a value sent
// before the MCU took the set (in flight) never reads as a turn.
constexpr uint8_t kQlinkCentre = 64;
constexpr uint64_t kQlinkRecentreNs = 250000000ull;
constexpr int kQlinkMaxPlausible = 16;

// ---- pad output budget [V:S18 measurement, A47 estimate] ----
// The batch 0x64 lit nothing (A10), so every pad goes as a 12-byte single message: a full repaint is
// 64 x 12 = 768 bytes. S18 measured 200-byte writes draining in 0.87 ms (~230 KB/s) at 60 Hz with pad
// input unharmed. KERN caps one 60 Hz frame at kFrameBudget bytes (61 KB/s, ~27 % of the measured
// drain rate, ~4.5 ms of link time): a full pad repaint plus every LED fits in one frame; OLED
// rectangles take the rest and are split by rows, so they finish over a few frames instead of
// starving. Changes between frames coalesce (the encoder diffs against what the panel shows).
// [A47] that the MCU keeps up with 1 KB per frame: not measured beyond 200 bytes.
constexpr int kFrameBudget = 1024;
constexpr int kPadMsgBytes = 12;   // a 0x65 message with one entry; n entries = 8 + 4n bytes

// ---- OLEDs: full-area frames only, bit-stream encoding (surface spike checks 10-11, commit 9f0213b) ----
// Message: F0 47 00 40 0B 04 4F <id> 00 1F 00 7F <586 data bytes> F7. Partial windows are the prime
// suspect for OLEDs stuck dark until a power cycle (even in MPC), so KERN never sends them [A13].
// Settled by check 11 (A13, cbc2679): standard page bytes (8 vertical pixels, bit 0 = top row, top page
// first, columns 0..127) read as one stream highest bit first, cut into 7-bit MIDI bytes filled highest
// bit first. Stream bit k: x = (k / 8) % 128, row = 8 * (k / 1024) + 7 - k % 8, into data byte k / 7 at
// bit 6 - k % 7. 4096 bits -> 586 bytes, last padded. Reference: oled_encode in spikes/surface/surf.c.
constexpr int kOledPacked = (128 * 32 + 6) / 7;   // 586
constexpr bool kOledRowsTopFirst = false;         // row = 8 * page + 7 - k % 8 [A13 settled, check 11]
// OLED frames per second, all 8 displays together (A47, spike check 12): the link saturates near
// 53 KB/s and OLED traffic starved poly aftertouch (215/s -> 1-6/s, first pressure 72 -> ~120 ms).
// The follow-up test set the budget [A47]: on change only, 8 frames/s across all 8 displays by
// default, 16/s at most, latest state only. 8 frames/s = 4.8 KB/s next to pads at 60 Hz
// (15.8 KB/s); a full repaint of all 8 takes 1 s.
constexpr int kOledFramesPerSec = 8;
constexpr int kOledFramesPerSecMax = 16;
static_assert(kOledFramesPerSec <= kOledFramesPerSecMax, "OLED budget above the A47 hard max");
constexpr bool kOledLsbFirst = false;             // MIDI byte filled from bit 6 down [A13 settled]

// rows[y][bx]: KERN's layout (MSB of byte bx = pixel x = 8 * bx).
inline void oled_stream_encode(const uint8_t rows[32][16], uint8_t out[kOledPacked]) {
    for (int i = 0; i < kOledPacked; ++i) out[i] = 0;
    for (int k = 0; k < 4096; ++k) {
        const int x = (k / 8) % 128, r = kOledRowsTopFirst ? k % 8 : 7 - k % 8, y = (k / 1024) * 8 + r;
        if ((rows[y][x >> 3] >> (7 - (x & 7))) & 1)
            out[k / 7] = uint8_t(out[k / 7] | (1u << (kOledLsbFirst ? k % 7 : 6 - k % 7)));
    }
}

inline void oled_stream_decode(const uint8_t in[kOledPacked], uint8_t rows[32][16]) {
    for (int y = 0; y < 32; ++y) for (int b = 0; b < 16; ++b) rows[y][b] = 0;
    for (int k = 0; k < 4096; ++k) {
        const int x = (k / 8) % 128, r = kOledRowsTopFirst ? k % 8 : 7 - k % 8, y = (k / 1024) * 8 + r;
        if ((in[k / 7] >> (kOledLsbFirst ? k % 7 : 6 - k % 7)) & 1)
            rows[y][x >> 3] = uint8_t(rows[y][x >> 3] | (0x80u >> (x & 7)));
    }
}

// The two button rows under the pads take the pads' 0x65 colour message, as pads 64-79: 64-71 the
// bottom row (track assign, notes 0x29-0x30), 72-79 the row directly under the pads (track select,
// 0x60-0x67), left to right. LED CCs leave them dark; values above 3 light other buttons instead
// [V:S18 check 12, 2026-12-13, the owner watching]. k: SurfaceOut::rows index (0-7 select, 8-15 assign).
constexpr uint8_t kRowPadAssign0 = 64, kRowPadSelect0 = 72;
constexpr uint8_t row_colour_index(int k) { return uint8_t(k < 8 ? kRowPadSelect0 + k : kRowPadAssign0 + (k - 8)); }

// Pad index in the colour messages and pad note offset for pad n (row 0 top) [A08].
constexpr uint8_t pad_colour_index(int n) { return uint8_t(n); }
constexpr uint8_t pad_note(int n) { return uint8_t(kPadNoteBase + n); }

}  // namespace kern::fmap
