// KERN: the 16 track colours, shared by the pads (surface thread) and the screen (kern-ui), so a track
// has the same hue everywhere (08 §6, ui/DESIGN.md). TrackView::colour indexes this table.
//
// Red is not in the palette: it is reserved for recording and DELETE feedback (kRecord, kDelete).
// Neighbours differ by at least ~25 degrees of hue so adjacent tracks stay apart on the pads.
//
// Owner: surface agent. Append-only: never reorder (projects store the index).
#pragma once
#include <cstdint>

namespace kern::palette {

struct Rgb8 { uint8_t r, g, b; };

constexpr int kCount = 16;

// Screen colours (sRGB). Saturated, readable on the #0B0D10 background.
inline constexpr Rgb8 kTrack[kCount] = {
    {0xFF, 0x7A, 0x1A},   //  0 orange
    {0xFF, 0xB0, 0x00},   //  1 amber
    {0xF5, 0xE5, 0x0A},   //  2 yellow
    {0xA6, 0xE2, 0x2E},   //  3 lime
    {0x2B, 0xD4, 0x6B},   //  4 green
    {0x1F, 0xE0, 0xB0},   //  5 mint
    {0x18, 0xD4, 0xF0},   //  6 cyan
    {0x3A, 0x9B, 0xFF},   //  7 sky
    {0x4A, 0x63, 0xFF},   //  8 blue
    {0x7A, 0x5C, 0xFF},   //  9 indigo
    {0xA6, 0x4D, 0xFF},   // 10 violet
    {0xD4, 0x45, 0xF0},   // 11 purple
    {0xFF, 0x3D, 0xB8},   // 12 magenta
    {0xFF, 0x7A, 0xA8},   // 13 pink
    {0xE8, 0xC4, 0x8A},   // 14 sand
    {0xC8, 0xD8, 0xE8},   // 15 ice
};

inline constexpr const char* kNames[kCount] = {
    "orange", "amber", "yellow", "lime", "green", "mint", "cyan", "sky",
    "blue", "indigo", "violet", "purple", "magenta", "pink", "sand", "ice",
};

// Semantic colours, outside the track palette.
inline constexpr Rgb8 kRecord{0xFF, 0x20, 0x20};     // recording, armed
inline constexpr Rgb8 kDelete{0xFF, 0x20, 0x20};     // DELETE feedback (same red, 08 §6)
inline constexpr Rgb8 kPlayhead{0xFF, 0xFF, 0xFF};   // the playing step
inline constexpr Rgb8 kKeyWhite{0xD0, 0xD8, 0xE0};   // in-scale keys that are not the root

// Default colour of track n (a new bank continues the cycle; 5 is coprime with 16, so 16 tracks get
// 16 different colours and neighbours are far apart on the wheel).
constexpr uint8_t default_colour(int track) { return uint8_t((track * 5) % kCount); }

// Pad version of a screen colour: RGB LEDs mix towards white much faster than a screen does, so the
// smallest channel is pulled down to keep the hue saturated on the pads. 0..255 scale; the pad
// brightness function (personalities/step/feedback.cpp) maps it to 7 bits.
constexpr Rgb8 pad_tint(Rgb8 c) {
    const int mn = c.r < c.g ? (c.r < c.b ? c.r : c.b) : (c.g < c.b ? c.g : c.b);
    const int k = mn * 7 / 10;
    auto ch = [k](int v) { return uint8_t(v - k < 0 ? 0 : v - k); };
    return {ch(c.r), ch(c.g), ch(c.b)};
}

}  // namespace kern::palette
