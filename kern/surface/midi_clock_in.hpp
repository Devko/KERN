// KERN: the realtime messages of the rear MIDI In (the STRATA port, ST7; engine/midiclock.cpp).
//
// The surface thread reads the MIDI Port's bytes (fmap::kPortDin) and hands them here; CLOCK,
// START, CONTINUE, STOP and SONG POSITION go to the audio thread as Cmd::MidiClockIn, stamped with
// when they were read. Everything else on that port (notes, controllers, SysEx) is dropped here, as
// before (force_protocol.hpp: the DIN port is never panel input). A realtime byte may come between
// the bytes of another message; SONG POSITION's two data bytes are collected, and any status byte
// ends it.
#pragma once
#include <cstdint>

#include "../ipc/commands.hpp"

namespace kern {

class MidiClockIn {
public:
    // Calls emit(const Command&) for each message worth the engine's time.
    template <class F>
    void feed(const uint8_t* b, int n, uint64_t t_ns, F&& emit) {
        const int32_t us = int32_t(uint32_t(t_ns / 1000u));
        for (int i = 0; i < n; ++i) {
            const uint8_t x = b[i];
            if (x >= 0xF8) {   // realtime: anywhere, even inside another message
                if (x == 0xF8 || x == 0xFA || x == 0xFB || x == 0xFC) emit(make(x, us, 0));
                continue;
            }
            if (x & 0x80) {    // a status byte: SONG POSITION starts, anything else ends it
                spp_ = x == 0xF2 ? 0 : -1;
                continue;
            }
            if (spp_ == 0) { lsb_ = x; spp_ = 1; }
            else if (spp_ == 1) { emit(make(0xF2, us, int(lsb_) | int(x) << 7)); spp_ = -1; }
        }
    }
    void reset() { spp_ = -1; }

private:
    static Command make(uint8_t s, int32_t us, int spp) {
        Command c{};
        c.type = Cmd::MidiClockIn;
        c.a = s;
        c.b = us;
        c.param = int16_t(spp);
        return c;
    }
    int spp_ = -1;      // -1 none; 0, 1: SONG POSITION data bytes seen
    uint8_t lsb_ = 0;
};

}  // namespace kern
