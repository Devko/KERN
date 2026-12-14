// KERN: MIDI in on the surface thread (BACKLOG SM14; core/midi_in.hpp). One parser for each input
// byte stream (the rear MIDI In, each USB device). Turns bytes into whole channel messages, with
// running status; realtime bytes (clock, start, active sensing ...) may come anywhere and are left
// to MidiClockIn; SysEx and system common messages are skipped, and end running status, as the
// MIDI spec says. A data byte with no status before it is dropped.
#pragma once
#include <cstdint>
#include <cstring>

#include "../core/midi_in.hpp"
#include "../ipc/commands.hpp"

namespace kern {

class MidiInParser {
public:
    // Calls emit(const Command&) for each whole channel message: Cmd::MidiIn, a = status byte,
    // param = data 1, b = data 2 | src << 8.
    template <class F>
    void feed(const uint8_t* b, int n, int src, F&& emit) {
        for (int i = 0; i < n; ++i) {
            const uint8_t x = b[i];
            if (x >= 0xF8) continue;               // realtime: not ours, and no effect on a message
            if (x & 0x80) {
                if (x >= 0xF0) { status_ = 0; need_ = 0; continue; }   // SysEx, system common, EOX
                status_ = x;
                need_ = midi_in::data_bytes(x);
                have_ = 0;
                continue;
            }
            if (status_ == 0) continue;            // SysEx data, or a stray byte
            d_[have_++] = x;
            if (have_ == need_) {
                Command c{};
                c.type = Cmd::MidiIn;
                c.a = status_;
                c.param = d_[0];
                c.b = int32_t(need_ == 2 ? d_[1] : 0) | (src << 8);
                have_ = 0;                          // running status: the next data byte starts another
                emit(c);
            }
        }
    }
    void reset() { status_ = 0; need_ = 0; have_ = 0; }

private:
    uint8_t status_ = 0, need_ = 0, have_ = 0;
    uint8_t d_[2] = {0, 0};
};

// The way to the audio thread's ring. A full ring drops what it must, but never a message that ends
// something: a note off, All Notes Off / All Sound Off. Those wait here (up to kHeld of them) and go
// first, in order, as soon as the ring has room (flush() each loop); a note on or a controller that
// finds the ring full, or finds a waiting message ahead of it, is dropped and counted.
template <class Ring>
class MidiInForward {
public:
    static constexpr int kHeld = 256;
    void flush(Ring* ring) {
        int k = 0;
        while (k < n_ && ring->push(held_[k])) ++k;
        if (k > 0) {
            std::memmove(held_, held_ + k, size_t(n_ - k) * sizeof(Command));
            n_ -= k;
        }
    }
    void send(Ring* ring, const Command& c) {
        flush(ring);
        if (n_ == 0 && ring->push(c)) return;
        if (essential(c) && n_ < kHeld) held_[n_++] = c;
        else ++dropped_;
    }
    static bool essential(const Command& c) {
        const int type = c.a & 0xF0;
        return type == 0x80 || (type == 0x90 && (c.b & 0x7F) == 0) ||
               (type == 0xB0 && (c.param == midi_in::kCcAllSoundOff || c.param == midi_in::kCcAllNotesOff));
    }
    int waiting() const { return n_; }
    uint32_t dropped() const { return dropped_; }
    void clear() { n_ = 0; }

private:
    Command held_[kHeld];
    int n_ = 0;
    uint32_t dropped_ = 0;
};

}  // namespace kern
