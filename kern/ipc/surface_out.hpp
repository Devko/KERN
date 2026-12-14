// KERN: what the surface shows, as a shadow state (02 §6). The control map writes it; the surface
// backend diffs it at most 60 times a second and sends the minimum (single pads, the batch message
// [A10], LED CCs [A12], OLED dirty rectangles [A13]). The virtual surface draws the same state.
//
// Owner: thread session. Change only by appending fields at the end.
#pragma once
#include <cstdint>
#include <cstring>
#include "controls.hpp"

namespace kern {

struct Rgb { uint8_t r, g, b; };

// Button LEDs: the Force's buttons have one or two brightness levels [A12]; KERN uses
// off / dim / on, and the control map animates blinking by toggling between frames.
enum class Led : uint8_t { Off = 0, Dim = 1, On = 2 };

constexpr int kOledW = 128, kOledH = 32, kOledCount = 8;

struct SurfaceOut {
    Rgb pads[64];                                   // index = Control::Pad0 + n, row 0 top
    Led leds[uint16_t(Control::kControlCount)];     // pads ignored here
    uint8_t oled[kOledCount][kOledH][kOledW / 8];   // 1 bit per pixel, MSB = left pixel
    uint32_t oled_dirty;                            // bit n: OLED n changed since last flush
    uint32_t frame;                                 // incremented on every write pass
    // The two button rows under the pads are RGB buttons, lit like pads (spikes/surface check 12,
    // 2026-12-13; LED CCs leave them dark). 0-7: the track select row (directly under the pads), 8-15:
    // the track assign row (the bottom row), left to right. leds[] for these controls is unused.
    Rgb rows[16];
};

// Index into SurfaceOut::rows for a track-row control, -1 for any other control.
inline int surface_row(Control c) {
    const int s = index_in_group(c, Control::TrackSel1), a = index_in_group(c, Control::TrackAssign1);
    return s >= 0 && s < 8 ? s : a >= 0 && a < 8 ? 8 + a : -1;
}

inline void oled_clear(SurfaceOut& s, int n) { std::memset(s.oled[n], 0, sizeof s.oled[n]); s.oled_dirty |= 1u << n; }
inline void oled_px(SurfaceOut& s, int n, int x, int y, bool on) {
    if (unsigned(x) >= unsigned(kOledW) || unsigned(y) >= unsigned(kOledH)) return;
    uint8_t& b = s.oled[n][y][x >> 3];
    const uint8_t m = uint8_t(0x80u >> (x & 7));
    b = on ? uint8_t(b | m) : uint8_t(b & ~m);
}

}  // namespace kern
