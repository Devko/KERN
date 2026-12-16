// Engine-local MIDI handoff. A panic is one ordered marker, expanded on
// the consumer side. No normal message can occupy its reserved space.
#pragma once
#include "../ipc/shm.hpp"

namespace kern {

class MidiOutbox {
    // At most 512 ordinary messages plus one panic marker. SpscRing needs
    // a power-of-two capacity, so use the next power above that limit.
    static constexpr int kNormal = 512;
    SpscRing<MidiMsg, 2 * kNormal> ring_;
    int next_cc_ = 32; // consumer only

public:
    bool push(const MidiMsg& m) {
        return m.n && ring_.size() < kNormal && ring_.push(m);
    }
    void panic() {
        // If above the limit, the last queued item must already be a panic,
        // with no intervening notes. Only the producer adds items.
        if (ring_.size() <= kNormal) ring_.push(MidiMsg{});
    }

    static MidiMsg panic_cc(int i) {
        return MidiMsg{{uint8_t(0xb0 | (i / 2)), uint8_t(i % 2 ? 120 : 123), 0}, 3, kMidiDestBoth};
    }

    // One consumer per outbox. Surface ports handle a panic atomically
    // (n == 0). A message-by-message reader can use pop instead.
    bool pop_event(MidiMsg& m) { return ring_.pop(m); }
    bool pop(MidiMsg& m) {
        if (next_cc_ == 32) {
            if (!pop_event(m)) return false;
            if (m.n) return true;
            next_cc_ = 0;
        }
        m = panic_cc(next_cc_++);
        return true;
    }
};

} // namespace kern
