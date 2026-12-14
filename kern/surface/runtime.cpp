// KERN: SurfaceCore and the surface thread (SurfaceRuntime, surface/runtime.hpp).
#include "runtime.hpp"
#include "midi_clock_in.hpp"
#include "midi_in_parser.hpp"
#include "midi_out_queue.hpp"
#include <poll.h>
#include <cstdio>
#include <cstring>
#include <ctime>
#include "../platform/platform.hpp"
#include "core.hpp"
#include "force_map.hpp"

namespace kern {

// ---------------------------------------------------------------- SurfaceCore

SurfaceCore::SurfaceCore() {
    std::memset(&out_, 0, sizeof out_);
    std::memset(&sv_, 0, sizeof sv_);
}

void SurfaceCore::input_bytes(int port, const uint8_t* b, int n, uint64_t now) {
    in_.feed(port, b, n, now, [&](const ControlEvent& e) { route(e, now, panel_held_, screen_held_); });
}

void SurfaceCore::control(const ControlEvent& e, uint64_t now) {
    route(e, now, screen_held_, panel_held_);
    if (e.kind == EventKind::Touch) {   // UI19: the jog edits the value the screen was touched on
        const int q = index_in_group(e.control, Control::Qlink1);
        if (q >= 0 && q < 8) map_.screen_touch(q, now);
    }
}

void SurfaceCore::route(const ControlEvent& e, uint64_t now, Held& mine, const Held& other) {
    const unsigned c = unsigned(e.control);
    if (c < unsigned(Control::kControlCount)) {
        const int w = int(c / 64);
        const uint64_t bit = 1ull << (c % 64);
        const bool press = e.kind == EventKind::Press || e.kind == EventKind::Release;
        const bool touch = e.kind == EventKind::Touch || e.kind == EventKind::Untouch;
        if (press || touch) {
            uint64_t* m = press ? mine.press : mine.touch;
            const uint64_t* o = press ? other.press : other.touch;
            const bool down = e.kind == EventKind::Press || e.kind == EventKind::Touch;
            const bool was = (m[w] & bit) != 0;
            if (down) m[w] |= bit;
            else m[w] &= ~bit;
            // Held from the other side too: this press adds nothing, this release ends nothing.
            if ((o[w] & bit) != 0 && (down || was)) return;
        }
    }
    ++events_;
    map_.on_event(e, now);
}

void SurfaceCore::release_all(Held& h, const Held& other, uint64_t now) {
    for (int w = 0; w < kWords; ++w)
        for (int k = 0; k < 2; ++k) {
            uint64_t& bits = k == 0 ? h.press[w] : h.touch[w];
            const uint64_t o = k == 0 ? other.press[w] : other.touch[w];
            for (int b = 0; b < 64; ++b) {
                if ((bits & (1ull << b)) == 0) continue;
                bits &= ~(1ull << b);
                if (o & (1ull << b)) continue;   // still held on the other side
                ControlEvent e{};
                e.control = Control(uint16_t(w * 64 + b));
                e.kind = k == 0 ? EventKind::Release : EventKind::Untouch;
                ++events_;
                map_.on_event(e, now);
            }
        }
}

void SurfaceCore::panel_lost(uint64_t now) { release_all(panel_held_, screen_held_, now); }
void SurfaceCore::screen_lost(uint64_t now) { release_all(screen_held_, panel_held_, now); }

int SurfaceCore::frame(uint64_t now, uint8_t* out, int cap) {
    map_.render(out_, sv_, now);
    // The OLEDs of the Q-Links touched or turned in the last second go first (11 §4 item 4): with
    // the A47 budget a bank change otherwise takes up to 1 s to reach the knob in the hand.
    uint8_t hands = sv_.qlink_touched;
    for (int k = 0; k < 8; ++k)
        if (sv_.qlink_last_turn_s[k] < 1.f) hands = uint8_t(hands | (1u << k));
    enc_.prefer_oleds(hands);
    enc_.tick(now);
    const int n = enc_.encode(out_, out, cap);
    return n + in_.qlink_recentre(now, out + n, cap - n);   // Q-Links at rest back to the centre (PL22)
}

int SurfaceCore::clear(uint8_t* out, int cap) {
    std::memset(&out_, 0, sizeof out_);
    enc_.set_oled_limit(0);   // going dark is not rate-limited: blank every OLED now
    enc_.invalidate();
    return enc_.encode(out_, out, cap);
}

// ---------------------------------------------------------------- the surface thread

namespace {

constexpr uint64_t kFrameNs = 16666667;   // panel refresh cap: 60 Hz (08 §8)

void log(const char* msg, const char* arg = "") { std::fprintf(stderr, "[surface] %s%s\n", msg, arg); }

// Non-blocking port: write what the kernel buffer takes now and say how much that was; -1 on a
// write error (the port is gone). The caller keeps the rest (review SF-5: write_all gave up after
// 10 ms and dropped the tail the encoder had already marked sent, so LEDs stayed wrong and a cut
// OLED SysEx could latch a screen dark, R22).
int write_some(SurfacePort* port, int p, const uint8_t* b, int n) {
    int done = 0;
    while (done < n) {
        const int w = port->write(p, b + done, n - done);
        if (w < 0) return -1;
        if (w == 0) break;
        done += w;
    }
    return done;
}

bool push_ring(void* user, const Command& c) { return static_cast<SpscRing<Command, 1024>*>(user)->push(c); }

// Output waits for the identity reply after each open (every lit output in S18 followed a request,
// the one before any lit nothing, A12), or this long if no reply comes.
constexpr uint64_t kIdentityWaitNs = 300000000;
// After MPC stops, the panel clears whatever it receives once during its first seconds and keeps
// later output (surface spike, commit 773d898). Resend the full state at these times after open.
constexpr uint64_t kResendNs[] = {3000000000ull, 6000000000ull};
// Longest the exit waits for the panel to take the clear.
constexpr uint64_t kExitDrainNs = 500000000;
// Longest the exit waits for the MIDI queues to empty (the exit's Note Offs, SM10).
constexpr uint64_t kExitMidiNs = 100000000;

// MIDI out (Engine::midi_out -> the rear MIDI port and USB MIDI devices). Each output has a queue
// of whole messages (midi_out_queue.hpp). 2 KiB is ~0.65 s of the 31.25 kbaud DIN port, and holds a
// full midi_out ring (512 messages of at most 3 bytes) at once, so a burst the ring could carry is
// never cut here: the engine pushes at most ~64 channel messages a block plus 32 for a panic (CC
// 123 and 120 on 16 channels) and the note-offs of the notes held, and this loop drains the ring
// about every millisecond (one or two blocks). What is dropped is a message that finds the queue
// still full of earlier ones: a port that takes less than is sent, for longer than ~0.6 s.
constexpr int kMidiQueueBytes = 2048;
static_assert(512 * 3 <= kMidiQueueBytes, "a full midi_out ring fits an empty queue");
using MidiQueue = MidiOutQueue<kMidiQueueBytes>;
constexpr uint64_t kUsbScanNs = 2000000000ull;        // look for USB MIDI devices plugged in or out
constexpr uint64_t kMidiDropLogNs = 10000000000ull;   // at most one "dropped" line per 10 s

void send_identity(SurfacePort* port) {
    // Public and Private, not the DIN port [V:S18: the MCU answers on both].
    port->write(fmap::kPortPublic, fmap::kIdentityRequest, int(sizeof fmap::kIdentityRequest));
    port->write(fmap::kPortPrivate, fmap::kIdentityRequest, int(sizeof fmap::kIdentityRequest));
}

class StepRuntime final : public SurfaceRuntime {
public:
    void run(const SurfaceLinks& L, const std::atomic<bool>& quit) override;

private:
    SurfaceCore core_;
    MidiClockIn clock_in_;   // the rear MIDI In's realtime messages (midi_clock_in.hpp)
    // MIDI in (SM14): whole channel messages of the rear MIDI In and of each USB MIDI device, for
    // the engine (Cmd::MidiIn; midi_in_parser.hpp).
    MidiInParser din_parser_;
    MidiInForward<SpscRing<Command, 1024>> in_fwd_;   // never drops a note off (midi_in_parser.hpp)
    MidiInParser usb_parser_[MidiOutPort::kSlots];
    EngineView view_;
    uint8_t in_[1024];
    uint8_t out_[16384];
    // Bytes of earlier frames the port has not taken yet. While any wait, new frames encode nothing,
    // so the encoder's idea of what the panel shows stays true; they go before anything new.
    uint8_t pend_[16384];
    int pend_n_ = 0;
    // MIDI out: the rear port's queue and one per USB MIDI slot, with the serial of the device the
    // slot's queue was filled for (a new device in the slot starts with an empty queue).
    MidiQueue din_q_;
    MidiQueue usb_q_[MidiOutPort::kSlots];
    uint32_t usb_serial_[MidiOutPort::kSlots] = {};
    uint64_t usb_scan_at_ = 0, drop_log_at_ = 0;
    uint32_t drops_logged_ = 0;
    void midi_out(const SurfaceLinks& L, bool din_open, uint64_t now);
    // Push out pend_ as far as the port takes it; false on a write error.
    bool flush(SurfacePort* port) {
        const int w = write_some(port, fmap::kOutputPort, pend_, pend_n_);
        if (w < 0) return false;
        pend_n_ -= w;
        if (pend_n_ > 0 && w > 0) std::memmove(pend_, pend_ + w, size_t(pend_n_));
        return true;
    }
};

void StepRuntime::run(const SurfaceLinks& L, const std::atomic<bool>& quit) {
    core_.set_sink({L.to_audio, L.to_audio ? push_ring : nullptr});
    core_.set_oled_limit(fmap::kOledFramesPerSec);
    bool open = L.port && L.port->open();
    uint64_t opened_at = sys::now_ns();
    if (!open) log("panel port did not open; running for on-screen controls only: ", L.port ? L.port->name() : "none");
    else {
        log("panel: ", L.port->name());
        send_identity(L.port);
    }
    uint32_t view_seq = 0, id_count = 0;
    uint64_t last_frame = 0, last_open_try = sys::now_ns();
    bool identity_logged = false;
    int resends = 0;
    bool qlink_off_logged = false;
    // A read or write error, or the poll saying the device is gone: close, release what the panel
    // held, and reopen every 2 s like a port that never opened (review SF-3: the panel stayed dead
    // for the rest of the set, and an fd in error may make poll() return at once, a busy loop).
    bool port_failed = false;
    auto lose_port = [&](uint64_t now, const char* why) {
        log("panel port lost, reopening every 2 s: ", why);
        L.port->close();
        open = false;
        pend_n_ = 0;   // a reopened panel gets the full state (port_opened), not a stale tail
        din_q_.clear();
        last_open_try = now;
        core_.panel_lost(now);
    };
    while (!quit.load(std::memory_order_relaxed)) {
        const uint64_t now = sys::now_ns();
        if (open && port_failed) {
            port_failed = false;
            lose_port(now, "poll error");
        }
        if (open) {
            for (int p = 0; open && p < fmap::kPorts; ++p)
                for (int guard = 0; guard < 16; ++guard) {
                    const int n = L.port->read(p, in_, int(sizeof in_));
                    if (n < 0) { lose_port(now, "read error"); break; }
                    if (n == 0) break;
                    if (p == fmap::kPortDin && L.to_audio) {   // its clock (ST7) and notes (SM14), for the engine
                        clock_in_.feed(in_, n, now, [&](const Command& c) { L.to_audio->push(c); });
                        din_parser_.feed(in_, n, midi_in::kSrcDin, [&](const Command& c) { in_fwd_.send(L.to_audio, c); });
                    }
                    core_.input_bytes(p, in_, n, now);
                }
            if (!identity_logged && core_.decoder().identity_seen()) {
                log("panel answered the identity request", core_.decoder().identity_is_force() ? " (Force)" : " (not a Force?)");
                identity_logged = true;
            }
        } else if (L.port && now - last_open_try > 2000000000ull) {
            last_open_try = now;
            open = L.port->open();
            if (open) {
                log("panel: ", L.port->name());
                core_.port_opened();
                clock_in_.reset();
                din_parser_.reset();
                send_identity(L.port);
                opened_at = now;
                resends = 0;
                id_count = core_.decoder().identity_replies();   // wait for a new reply
                identity_logged = false;
            }
        }
        midi_out(L, open, now);
        if (L.ui_controls) {
            ControlEvent e;
            while (L.ui_controls->pop(e)) {
                if (e.control == Control::kControlCount) core_.screen_lost(now);   // kern-ui (re)attached
                else core_.control(e, now);
            }
        }
        if (L.engine_view && L.engine_view->version() != view_seq) {
            view_seq = L.engine_view->version();
            if (L.engine_view->read(view_)) core_.view(view_, now);
        }
        if (open && resends < int(sizeof kResendNs / sizeof kResendNs[0]) && now - opened_at >= kResendNs[resends]) {
            core_.resend_all();
            ++resends;
            log("panel: full state resent");
        }
        if (now - last_frame >= kFrameNs) {
            last_frame = now;
            // Hold panel output until the identity reply (or kIdentityWaitNs); frames still render, so
            // the screen and surface_view stay live. At most kFrameBudget bytes per frame (A47).
            bool ok = !open || flush(L.port);
            const bool hold = open && (pend_n_ > 0 || (core_.decoder().identity_replies() == id_count &&
                                                       now - opened_at < kIdentityWaitNs));
            const int n = core_.frame(now, out_, hold ? 0 : fmap::kFrameBudget);
            if (!core_.decoder().qlink_recentre_on() && !qlink_off_logged) {   // PL22: what the panel does
                qlink_off_logged = true;
                log("Q-Link counter sets ignored by the panel: recentring off");
            }
            if (open && ok && n > 0) {
                const int w = write_some(L.port, fmap::kOutputPort, out_, n);
                ok = w >= 0;
                if (ok && w < n) {
                    std::memcpy(pend_, out_ + w, size_t(n - w));
                    pend_n_ = n - w;
                }
            }
            if (!ok) lose_port(now, "write error");
            if (L.surface_out) L.surface_out->write(core_.panel());
            if (L.surface_view) L.surface_view->write(core_.surface_view());
        }
        // Wait for input or the next millisecond: input latency is bounded by 1 ms here, plus the
        // USB poll on the Force [A36].
        const int fd = open ? L.port->poll_fd() : -1;
        if (fd >= 0) {
            pollfd pf{fd, POLLIN, 0};
            if (poll(&pf, 1, 1) > 0 && (pf.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) port_failed = true;
        } else {
            timespec ts{0, 1000000};
            nanosleep(&ts, nullptr);
        }
    }
    // What the engine sent last, as far as the ports take it: the exit's Note Offs (SM10) among it, so
    // for up to kExitMidiNs the queues get their chance to empty (a DIN port takes ~3 bytes a ms).
    for (const uint64_t t0 = sys::now_ns();;) {
        const uint64_t t = sys::now_ns();
        midi_out(L, open, t);
        bool waiting = !din_q_.empty() && open;
        for (int s = 0; s < MidiOutPort::kSlots; ++s) waiting = waiting || (usb_serial_[s] && !usb_q_[s].empty());
        if (!waiting || t - t0 >= kExitMidiNs) break;
        timespec ts{0, 1000000};
        nanosleep(&ts, nullptr);
    }
    // Exit: the panel goes dark before MPC or a reboot takes over (02 §6).
    // The clear is ~5.2 KB, past the 4 KB rawmidi buffer, and the link drains ~53 KB/s [A47]: write
    // it as the port takes it, for up to kExitDrainNs (~100 ms needed), after any pending tail.
    if (open) {
        const int n = core_.clear(out_, int(sizeof out_));
        bool ok = true;
        if (pend_n_ + n <= int(sizeof pend_)) {
            std::memcpy(pend_ + pend_n_, out_, size_t(n));
            pend_n_ += n;
        } else {
            pend_n_ = 0;   // cannot happen with the frame budget; never cut into a half-sent SysEx
        }
        for (const uint64_t t0 = sys::now_ns(); ok && pend_n_ > 0 && sys::now_ns() - t0 < kExitDrainNs;) {
            ok = flush(L.port);
            timespec ts{0, 1000000};
            if (ok && pend_n_ > 0) nanosleep(&ts, nullptr);
        }
        if (pend_n_ > 0) log("panel: exit clear cut short");
    }
    log("stopped");
}

// MIDI out, once a loop: the USB scan when due, the audio thread's messages into the queues of the
// outputs they are for, then each queue to its port as far as the port takes it. Never blocks.
void StepRuntime::midi_out(const SurfaceLinks& L, bool din_open, uint64_t now) {
    MidiOutPort* usb = L.usb_midi;
    if (usb && (usb_scan_at_ == 0 || now - usb_scan_at_ >= kUsbScanNs)) {
        usb_scan_at_ = now ? now : 1;
        usb->scan();
    }
    if (usb)
        for (int s = 0; s < MidiOutPort::kSlots; ++s)
            if (usb->serial(s) != usb_serial_[s]) {
                usb_serial_[s] = usb->serial(s);
                usb_q_[s].clear();
                usb_parser_[s].reset();
                if (usb_serial_[s]) log("USB MIDI: ", usb->name(s));
            }
    if (L.to_audio) in_fwd_.flush(L.to_audio);   // note offs that found the ring full
    if (usb && L.to_audio)   // MIDI in (SM14): what the devices sent since the last loop
        for (int s = 0; s < MidiOutPort::kSlots; ++s) {
            if (!usb_serial_[s]) continue;
            for (int guard = 0; guard < 8; ++guard) {
                const int n = usb->read(s, in_, int(sizeof in_));
                if (n < 0) {
                    log("USB MIDI: read error, closed: ", usb->name(s));
                    usb->close(s);   // pulled out, most likely; the next scan opens what is still there
                    usb_serial_[s] = 0;
                    usb_q_[s].clear();
                    break;
                }
                if (n == 0) break;
                usb_parser_[s].feed(in_, n, midi_in::kSrcUsb, [&](const Command& c) { in_fwd_.send(L.to_audio, c); });
            }
        }
    if (L.midi_out) {
        MidiMsg m;
        while (L.midi_out->pop(m)) {
            const int n = m.n <= 3 ? m.n : 3;
            // A closed rear port drops its messages here, as before: the panel's own writes find it gone.
            if ((m.dest & kMidiDestDin) && din_open) din_q_.push(m.b, n);
            if ((m.dest & kMidiDestUsb) && usb)
                for (int s = 0; s < MidiOutPort::kSlots; ++s)
                    if (usb_serial_[s]) usb_q_[s].push(m.b, n);
        }
    }
    if (din_open && !din_q_.empty() &&
        !din_q_.flush([&](const uint8_t* b, int n) { return L.port->write(fmap::kPortDin, b, n); }))
        din_q_.clear();   // as before, a lost port shows on the panel's own writes, which reopen it
    if (usb)
        for (int s = 0; s < MidiOutPort::kSlots; ++s) {
            if (!usb_serial_[s] || usb_q_[s].empty()) continue;
            if (!usb_q_[s].flush([&](const uint8_t* b, int n) { return usb->write(s, b, n); })) {
                log("USB MIDI out: write error, closed: ", usb->name(s));
                usb->close(s);   // pulled out, most likely; the next scan opens what is still there
                usb_serial_[s] = 0;
                usb_q_[s].clear();
            }
        }
    // Messages dropped whole because a queue was full: a slow or stuck port. Said now and then,
    // not per message.
    uint32_t drops = din_q_.dropped();
    for (const MidiQueue& q : usb_q_) drops += q.dropped();
    if (drops != drops_logged_ && now - drop_log_at_ >= kMidiDropLogNs) {
        drop_log_at_ = now;
        drops_logged_ = drops;
        std::fprintf(stderr, "[surface] MIDI out: %u messages dropped so far, the port took less than was sent\n",
                     drops);
    }
}

}  // namespace

SurfaceRuntime* make_surface_runtime() { return new StepRuntime(); }

}  // namespace kern
