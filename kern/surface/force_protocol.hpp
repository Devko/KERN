// KERN: the Force surface MIDI protocol, both directions, for both sides of the wire.
//
//   kern-engine (surface thread):  bytes from the panel -> ControlEvent   (ForceInputDecoder)
//                                  SurfaceOut diff      -> bytes          (ForceOutputEncoder)
//   kern-vsurface (desktop):       ControlEvent         -> bytes          (encode_input)
//                                  bytes                -> SurfaceOut     (ForceOutputDecoder)
//
// The vsurface uses the same tables in reverse, so the protocol is exercised on the desktop (05 §3).
// Message numbers live in force_map.hpp. No allocation; safe on hostile input (fuzzed in tests).
//
// Owner: surface agent.
#pragma once
#include <cstddef>
#include <cstdint>
#include "../ipc/controls.hpp"
#include "../ipc/surface_out.hpp"

namespace kern {

// Incremental MIDI 1.0 byte parser: running status, SysEx of bounded length, real-time bytes anywhere
// (ignored, they do not break running status or SysEx), system common messages cancel running status.
class MidiParser {
public:
    static constexpr int kSysexMax = 1024;
    enum class Result : uint8_t { None, Message, Sysex };

    Result feed(uint8_t b);
    // Valid after Result::Message.
    uint8_t status() const { return msg_[0]; }
    uint8_t d1() const { return msg_[1]; }
    uint8_t d2() const { return msg_[2]; }
    int length() const { return 1 + need_; }
    // Valid after Result::Sysex: the whole message from F0 to F7 inclusive.
    const uint8_t* sysex() const { return sx_; }
    int sysex_length() const { return sxn_; }
    uint32_t dropped() const { return dropped_; }   // stray data, oversize or unterminated SysEx
    void reset() { *this = MidiParser{}; }

private:
    uint8_t run_ = 0;          // running status, 0 = none
    uint8_t cur_ = 0;          // status of the message being assembled, 0 = none
    uint8_t msg_[3] = {};
    uint8_t n_ = 0, need_ = 0;
    bool in_sx_ = false, sx_over_ = false;
    int sxn_ = 0;
    uint32_t dropped_ = 0;
    uint8_t sx_[kSysexMax] = {};
};

// Panel bytes -> ControlEvents. One parser per port; every port is accepted.
//
// Q-Links send absolute values [V:S18]; the decoder keeps the last value per Q-Link and emits the
// difference as a relative Turn (fmap::qlink_delta, 7-bit wrap aware), so the control map sees detents
// as before. Edge cases:
//  - the first value after start (or after reset_references) only sets the reference: that one
//    message's movement (1-3 steps) is lost, but nothing jumps;
//  - after a reconnect the runtime calls reset_references, so a value the MCU reached while KERN was
//    not listening is taken as the new reference, not as a turn;
//  - crossing 127 <-> 0 reads the short way round (+1, not -127) in case the MCU wraps [A11];
//  - a repeated value is a delta of 0 and emits nothing.
// PLAY / STOP / REC: the Public CC is taken, the duplicate Private note dropped (fmap::kTransport).
class ForceInputDecoder {
public:
    ForceInputDecoder();
    // Calls emit(const ControlEvent&) for each decoded event.
    template <class F>
    void feed(int port, const uint8_t* b, int n, uint64_t t_ns, F&& emit) {
        // Only the panel's two ports are controls. Port 2 is the rear DIN MIDI In: a keyboard or
        // drum machine there must not press pads, hold SHIFT or DELETE, or start the transport.
        // The runtime still reads it, so its buffer cannot fill.
        if (port != 0 && port != 1) return;   // fmap::kPortPublic, fmap::kPortPrivate
        for (int i = 0; i < n; ++i) {
            const auto r = parsers_[port].feed(b[i]);
            ControlEvent ev;
            if (r == MidiParser::Result::Message) {
                if (translate(port, parsers_[port], t_ns, ev)) emit(ev);
            } else if (r == MidiParser::Result::Sysex) {
                on_sysex(parsers_[port].sysex(), parsers_[port].sysex_length());
            }
        }
    }
    // Forget the Q-Link references and any half-parsed message: call when the port (re)opens.
    void reset_references();
    // CCs that set each Q-Link at rest (unknown, or kQlinkRecentreNs after its last message) and more
    // than fmap::kQlinkMaxPlausible from the centre back to fmap::kQlinkCentre, so it can always turn both ways (PL22); the reference
    // follows. Returns bytes written (3 per Q-Link), only whole messages that fit in cap.
    int qlink_recentre(uint64_t now_ns, uint8_t* out, int cap);
    // Whether the panel takes the sets: a turn right after a set that starts from the old value means
    // it did not; that turn still counts from the old value. Two such and none taken: recentring off.
    bool qlink_recentre_on() const { return recentre_on_; }
    uint32_t qlink_sets_taken() const { return sets_taken_; }
    uint32_t qlink_sets_ignored() const { return sets_ignored_; }
    bool identity_seen() const { return identity_seen_; }
    bool identity_is_force() const { return identity_force_; }   // family 0x40, model 0x19 [V:S18]
    uint32_t identity_replies() const { return id_replies_; }
    uint32_t unknown() const { return unknown_; }       // well-formed messages with no mapping
    uint32_t duplicates() const { return duplicates_; } // Private transport notes dropped

private:
    bool translate(int port, const MidiParser& p, uint64_t t_ns, ControlEvent& ev);
    void on_sysex(const uint8_t* b, int n);
    MidiParser parsers_[3];
    Control button_[128];      // channel 1 note -> control, kControlCount = none
    uint8_t qref_[8];          // last absolute Q-Link value, 0xFF = none yet
    uint64_t qlast_ns_[8] = {};   // time of each Q-Link's last turn message
    uint8_t qpre_[8] = {};        // the reference before the last set (0xFF none)
    bool qpending_[8] = {};       // a set went out, no turn since
    bool recentre_on_ = true;     // off once the panel ignored two sets and took none
    uint32_t sets_taken_ = 0, sets_ignored_ = 0, ignored_streak_ = 0;
    bool identity_seen_ = false, identity_force_ = false;
    uint32_t unknown_ = 0, duplicates_ = 0, id_replies_ = 0;
};

// ControlEvent -> the bytes the panel would send on `port` (virtual surface). Keeps each Q-Link's
// absolute value, as the MCU does. Returns bytes written; 0 when the control sends nothing on that
// port, has no known message (fmap kNone), or the event kind does not apply.
//  - PLAY / STOP / REC: CC on Public, note on Private, as the panel sends both.
//  - Q-Link turn: the current value first, then the new value(s), at most kQlinkMaxStep apart, 7-bit
//    wrapping. The panel never repeats a value; the virtual surface does, so a kern-engine that starts
//    after it gets a reference and does not swallow the first move (a repeat is a delta of 0).
//  - Jog: one CC per click (01 = right, 7F = left), as the panel does.
class ForceInputEncoder {
public:
    ForceInputEncoder();
    int encode(const ControlEvent& ev, int port, uint8_t* out, int cap);
    // The host set Q-Link q's counter (ForceOutputDecoder::take_qlink_set), as the MCU takes it.
    void set_qlink(int q, uint8_t v) { if (q >= 0 && q < 8) qval_[q] = uint8_t(v & 0x7F); }

private:
    uint8_t qval_[8];
};
// Public-port bytes from one shared ForceInputEncoder (tests, single-port callers).
int encode_input(const ControlEvent& ev, uint8_t* out, int cap);
// Bytes KERN sent to the panel, as the panel takes them: Q-Link counter sets (PL22) reach
// encode_input's encoder, so its next turn starts from the value KERN set (tests).
void encode_input_panel_output(const uint8_t* b, int n);

// The MIDI note / CC a control uses on the Force (transport: the Public CC), or -1 when unknown.
int force_button_note(Control c);
bool force_reachable(Control c);

// SurfaceOut -> the minimum bytes: one 0x65 message for the changed pads, LED CCs [A12], whole OLED
// frames on change [A13], at most set_oled_limit() of them per second (A47: OLED traffic starves pad
// pressure; the link saturates near 53 KB/s). Keeps a copy of what the panel shows, so changes
// between two calls coalesce into the latest state. Give it at most fmap::kFrameBudget per 60 Hz
// frame (A47).
class ForceOutputEncoder {
public:
    ForceOutputEncoder();
    void invalidate();                           // the next calls send the whole state
    // OLED frames per second, all displays together; 0 = no limit (tests, desktop). The budget refills
    // from tick(now); a frame waits for a whole token, so bursts are at most one frame.
    void set_oled_limit(int frames_per_s) { oled_limit_ = frames_per_s; oled_tokens_ = 1.0f; }
    void tick(uint64_t now_ns);
    // Displays to send ahead of the rotation (bit n = OLED n): the ones the hands are on (11 §4
    // item 4). A preferred display never goes twice in a row while another is owed, so a knob that
    // keeps changing gets about half the budget and the rest still converge.
    void prefer_oleds(uint8_t mask) { oled_prefer_ = mask; }
    // Writes up to cap bytes. Pads first, then LEDs, then OLEDs (the lowest priority, 02 §6: coalesce
    // OLEDs first; a whole frame waits for a call with room and a token). Anything that did not
    // fit is sent by a later call; pads resume where the last call stopped, OLEDs rotate their start,
    // so nothing starves under a constant stream of changes.
    int encode(const SurfaceOut& cur, uint8_t* out, int cap);
    const SurfaceOut& shown() const { return sent_; }
    uint32_t bytes_total() const { return bytes_total_; }
    bool pending() const;                        // a full repaint is not yet complete

private:
    SurfaceOut sent_;
    bool pad_full_[64] = {}, led_full_[128] = {};   // must send regardless (full repaint)
    bool row_full_[16] = {};                         // the RGB track rows (SurfaceOut::rows)
    uint8_t oled_from_[kOledCount] = {};             // full repaint: rows >= this still owed (kOledH = none)
    uint8_t oled_next_ = 0;
    uint8_t oled_prefer_ = 0;
    int oled_last_ = -1;                             // the display sent last
    int oled_limit_ = 0;
    float oled_tokens_ = 1.0f;
    uint64_t oled_tick_ns_ = 0;
    uint32_t bytes_total_ = 0;
};

// Bytes sent to the panel -> SurfaceOut (virtual surface). Unknown messages are counted and ignored.
class ForceOutputDecoder {
public:
    ForceOutputDecoder();
    void feed(const uint8_t* b, int n, SurfaceOut& s);
    uint32_t unknown() const { return unknown_; }
    uint32_t identity_requests() const { return idreq_; }
    uint32_t batches_ignored() const { return batch_; }   // 0x64: lit nothing on the panel [V:S18]
    // The last Q-Link counter the host set for q since the previous call, or -1 (PL22 recentring).
    int take_qlink_set(int q) { const int v = qset_[q]; qset_[q] = -1; return v; }

private:
    void on_sysex(const uint8_t* b, int n, SurfaceOut& s);
    MidiParser parser_;
    Control led_of_[128];
    uint32_t unknown_ = 0, idreq_ = 0, batch_ = 0;
    int qset_[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
};

// Helpers both sides use.
int akai_sysex(uint8_t* out, int cap, uint8_t cmd, const uint8_t* data, int n);   // 0 if it does not fit
uint8_t pad7(uint8_t v8);   // 0..255 -> 0..127

}  // namespace kern
