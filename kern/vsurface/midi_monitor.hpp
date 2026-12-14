// kern-vsurface: the MIDI port's monitor. What KERN sends out of the Force's MIDI port
// (fmap::kPortDin: the MIDI machine's notes and CCs, MIDI clock) has no socket on the desktop;
// kern-vsurface shows it in a box on the panel instead (main.cpp draw_midi).
//
// Owner: surface agent.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstdio>
#include "../surface/force_protocol.hpp"

namespace kern::vs {

struct MidiMonitor {
    MidiParser parser;
    char lines[6][48] = {};    // the last six messages, newest at lines[(next + 5) % 6]
    int next = 0;
    uint32_t messages = 0, clocks = 0;
    double clock_t[25] = {};   // times of the last 25 clocks (24 a beat) for the tempo
    int clock_n = 0;
    double last_clock = -10, now = 0;
    bool running = false;
    float note_lit[16] = {};   // per channel, 1 at a note on, decays

    char* line() {
        char* l = lines[next];
        next = (next + 1) % 6;
        return l;
    }
    const char* newest() const { return lines[(next + 5) % 6]; }

    void feed(const uint8_t* buf, int n) {
        constexpr int L = sizeof lines[0];
        for (int i = 0; i < n; ++i) {
            const uint8_t b = buf[i];
            if (b == 0xF8) {
                ++clocks;
                last_clock = now;
                clock_t[clock_n % 25] = now;
                ++clock_n;
                continue;
            }
            if (b == 0xFA || b == 0xFB) { running = true; std::snprintf(line(), L, "%s", b == 0xFA ? "START" : "CONTINUE"); continue; }
            if (b == 0xFC) { running = false; std::snprintf(line(), L, "STOP"); continue; }
            if (b >= 0xF8) continue;
            if (parser.feed(b) != MidiParser::Result::Message) continue;
            ++messages;
            const int st = parser.status(), ch = (st & 0x0F) + 1, d1 = parser.d1(), d2 = parser.d2();
            switch (st & 0xF0) {
            case 0x90:
                if (d2) {
                    std::snprintf(line(), L, "ch%-2d NOTE ON  %3d vel %d", ch, d1, d2);
                    note_lit[ch - 1] = 1.f;
                } else {
                    std::snprintf(line(), L, "ch%-2d NOTE OFF %3d", ch, d1);
                }
                break;
            case 0x80: std::snprintf(line(), L, "ch%-2d NOTE OFF %3d", ch, d1); break;
            case 0xB0: std::snprintf(line(), L, "ch%-2d CC %3d = %d", ch, d1, d2); break;
            case 0xC0: std::snprintf(line(), L, "ch%-2d PROGRAM %d", ch, d1 + 1); break;
            case 0xE0: std::snprintf(line(), L, "ch%-2d BEND %d", ch, (d2 << 7 | d1) - 8192); break;
            case 0xA0: std::snprintf(line(), L, "ch%-2d POLY AT %d = %d", ch, d1, d2); break;
            case 0xD0: std::snprintf(line(), L, "ch%-2d PRESSURE %d", ch, d1); break;
            default: break;
            }
        }
    }
    void tick(double dt) {
        now += dt;
        for (float& l : note_lit) l = std::fmax(0.f, l - float(dt) * 4.f);
    }
    double bpm() const {   // from the last 24 clock intervals; 0 when the clock has stopped
        if (clock_n < 25 || now - last_clock > 0.5) return 0;
        const double span = clock_t[(clock_n - 1) % 25] - clock_t[clock_n % 25];
        return span > 0 ? 60.0 / span : 0;
    }
};

}  // namespace kern::vs
