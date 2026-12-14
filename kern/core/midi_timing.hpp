// KERN: MIDI timing (BACKLOG SM5, SM12; docs/concept/39-midi-timing.md). KERN's audio leaves the DAC
// about one output buffer after the audio thread made it; MIDI leaves within a block. Two rig
// settings move the MIDI to where the audio is heard:
//
//   MIDI DELAY    how long a note, controller or program change waits before it is sent. AUTO is the
//                 output buffer of this start (BUFFER's period x periods); 0 to 40 ms in 2 ms steps.
//   CLOCK OFFSET  the clock (and START, CONTINUE, STOP, SONG POSITION) is sent MIDI DELAY plus this
//                 much later, -20 to +20 ms in 1 ms steps; the delay can not go below 0.
//
// Pure functions, header-only, shared by the engine and its tests; no allocation.
#pragma once
#include <cstdint>

namespace kern::midi_timing {

constexpr int kDelayValues = 22;   // index 0 AUTO, then 0, 2 .. 40 ms
constexpr int kDelayAuto = 0, kDelayDefault = kDelayAuto;
constexpr int kDelayStepMs = 2;

constexpr int kOffsetValues = 41;  // -20 .. +20 ms
constexpr int kOffsetDefault = 20; // index of 0 ms
constexpr int kOffsetMinMs = -20;

// MIDI DELAY's index as milliseconds; -1 for AUTO.
inline int delay_ms(int index) {
    if (index <= kDelayAuto || index >= kDelayValues) return -1;
    return (index - 1) * kDelayStepMs;
}
// CLOCK OFFSET's index as milliseconds (out of range: 0).
inline int offset_ms(int index) {
    if (index < 0 || index >= kOffsetValues) return 0;
    return index + kOffsetMinMs;
}

// Frames a note waits (clock = false) or the clock waits (clock = true) at `rate`. buffer_frames is
// the output buffer (period x periods) AUTO stands for. Never negative.
inline uint32_t delay_frames(int delay_index, int offset_index, uint32_t buffer_frames, float rate, bool clock) {
    const int d = delay_ms(delay_index);
    int64_t f = d < 0 ? int64_t(buffer_frames) : int64_t(float(d) * rate * 0.001f + 0.5f);
    if (clock) f += int64_t(float(offset_ms(offset_index)) * rate * 0.001f + (offset_ms(offset_index) < 0 ? -0.5f : 0.5f));
    return f < 0 ? 0u : uint32_t(f);
}

}  // namespace kern::midi_timing
