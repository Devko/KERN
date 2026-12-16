// KERN: the surface thread's MIDI out queue, one per output (the rear MIDI port, each USB MIDI
// device). The audio thread hands MIDI messages to the surface thread through Engine::midi_out
// (MIDI clock, the MIDI machine); the surface thread pushes each one here and flushes the queue to
// its non-blocking port every loop.
//
// Why a queue: a non-blocking port takes what fits in its kernel buffer and no more. Writing each
// message straight to the port and dropping what it did not take could cut a message in two, and
// the receiver would then read the next message's bytes as the tail of the cut one (a wrong note,
// a stuck note). Here only whole messages go in; bytes the port did not take stay at the front and
// go first on the next flush; a message that does not fit is dropped whole and counted.
//
// Realtime bytes (F8-FF: clock, START, CONTINUE, STOP) may go out ahead of channel messages still
// waiting, even in the middle of one (MIDI allows a realtime byte anywhere; the Linux USB MIDI
// driver keeps its parser state across one), so a backlog of notes does not delay the clock. They
// never pass a system message (SONG POSITION, F2) or an earlier realtime byte still waiting in the
// main queue: CONTINUE must follow the SONG POSITION before it, and realtime bytes keep their own
// order. A realtime byte that cannot jump waits in the main queue, in order.
//
// Single thread (the surface thread), header-only so tests can drive it with a fake port.
#pragma once
#include <cstdint>
#include "../core/midi_outbox.hpp"

namespace kern {

template <int Cap, int RtCap = 256>
class MidiOutQueue {
    static_assert(Cap > 0 && (Cap & (Cap - 1)) == 0, "Cap: a power of two");
    static_assert(RtCap > 0 && (RtCap & (RtCap - 1)) == 0, "RtCap: a power of two");

public:
    static constexpr int kCapacity = Cap;

    // A whole message of n bytes (status first). False: it did not fit and was dropped (counted).
    bool push(const uint8_t* b, int n) {
        if (n <= 0) return true;
        if (n == 1 && b[0] >= 0xF8 && passed(main_.tail, barrier_)) {
            if (!rt_.put(b, 1)) return drop();
            return true;
        }
        return push_main(b, n);
    }

    // Dedicated space even on a stalled port. Finish any partial message
    // (possibly from an earlier panic) before the emergency controllers.
    // Repack the normal queue in place, retaining complete Note Offs, CCs
    // and transport in order but no obsolete Note On. Every message has
    // its own status byte and realtime uses a separate ring.
    void panic() {
        uint8_t partial[2]{};
        int n = 0;
        auto finish_partial = [&](auto& q) {
            while (n < 2 && !q.empty() && q.front() < 0x80) {
                partial[n++] = q.front();
                ++q.tail;
            }
        };
        if (!panic_.empty()) finish_partial(panic_);
        else finish_partial(main_);
        panic_.reset();
        panic_.put(partial, n);
        for (int i = 0; i < 32; ++i) {
            const auto m = MidiOutbox::panic_cc(i);
            panic_.put(m.b, m.n);
        }
        uint32_t dst = main_.tail;
        barrier_ = dst;
        for (uint32_t src = main_.tail; src != main_.head;) {
            const uint8_t status = main_.buf[src & (Cap - 1)];
            const uint32_t start = src++;
            while (src != main_.head && main_.buf[src & (Cap - 1)] < 0x80) ++src;
            if ((status & 0xf0) == 0x90 && src - start == 3 && main_.buf[(start + 2) & (Cap - 1)]) continue;
            for (uint32_t i = start; i != src; ++i) main_.buf[dst++ & (Cap - 1)] = main_.buf[i & (Cap - 1)];
            if (status >= 0xf0) barrier_ = dst;
        }
        main_.head = dst;
    }

    // Writes as much as the port takes now: panic, realtime, then the main queue. `write`
    // is int(const uint8_t*, int n): bytes taken (0 when the port is full), <0 on an error. False on
    // an error; what was not written stays queued (clear() it if the port is gone).
    template <class Write>
    bool flush(Write&& write) {
        if (!panic_.flush(write)) return false;
        if (!panic_.empty()) return true;
        if (!rt_.flush(write)) return false;
        if (!rt_.empty()) return true;   // the port is full; the main queue waits behind the clock
        return main_.flush(write);
    }

    int pending() const { return int(panic_.size() + rt_.size() + main_.size()); }
    bool empty() const { return panic_.empty() && rt_.empty() && main_.empty(); }
    uint32_t dropped() const { return dropped_; }   // messages dropped whole since the start
    void clear() {   // the port is gone: a reopened one starts clean
        panic_.reset();
        rt_.reset();
        main_.reset();
        barrier_ = 0;
    }

private:
    template <int N>
    struct Ring {
        uint8_t buf[N];
        uint32_t head = 0, tail = 0;   // running byte counts; head - tail bytes wait
        uint32_t size() const { return head - tail; }
        bool empty() const { return head == tail; }
        uint8_t front() const { return buf[tail & (N - 1)]; }
        void reset() { head = tail = 0; }
        bool put(const uint8_t* b, int n) {
            if (size() + uint32_t(n) > uint32_t(N)) return false;
            for (int i = 0; i < n; ++i) buf[(head + uint32_t(i)) & uint32_t(N - 1)] = b[i];
            head += uint32_t(n);
            return true;
        }
        template <class Write>
        bool flush(Write& write) {
            while (!empty()) {
                const uint32_t at = tail & uint32_t(N - 1);
                const uint32_t run = uint32_t(N) - at < size() ? uint32_t(N) - at : size();   // up to the wrap
                const int w = write(buf + at, int(run));
                if (w < 0) return false;
                tail += uint32_t(w);
                if (uint32_t(w) < run) break;   // the port is full
            }
            return true;
        }
    };

    // Has the main queue's write position reached `mark` (running byte counts, wrap-safe)?
    static bool passed(uint32_t pos, uint32_t mark) { return int32_t(pos - mark) >= 0; }

    bool push_main(const uint8_t* b, int n) {
        if (!main_.put(b, n)) return drop();
        if (b[0] >= 0xF0) barrier_ = main_.head;   // a system or held-back realtime message: no jumping it
        return true;
    }
    bool drop() {
        ++dropped_;
        return false;
    }

    Ring<128> panic_;   // 32 CCs plus at most two pending data bytes
    Ring<RtCap> rt_;
    Ring<Cap> main_;
    uint32_t barrier_ = 0;   // main_.head after the last system or realtime message queued there
    uint32_t dropped_ = 0;
};

}  // namespace kern
