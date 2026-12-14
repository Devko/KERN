// The project's time signature (BACKLOG SQ13, docs/concept/48-time-signatures.md). KERN counts in
// sixteenths (24 ticks each, 96 to the quarter, whatever the meter): a METER only says how many of
// them make a bar and a beat. The tempo stays quarter notes a minute, the MIDI clock stays 24 to the
// quarter and song position stays in sixteenths (6 to a MIDI beat); only what a "bar" means moves:
// launch quantization lines of 1 bar and more, the click's accent, the bar counter, the looper's and
// RESAMPLE's bar lines, BARS, count-in, LFO rates in bars, tempo glide / ramp bars, follow actions and
// the MIDI file's time signature.
//
//   num / den    num 1..16 beats of 1/den; den is one of 4, 8, 16 (stored as an index)
//   bar16        num x 16 / den sixteenths: 4/4 16, 3/4 12, 7/8 14, 6/8 12, 5/4 20, 7/16 7
//   beat16       16 / den: 4, 2 or 1 sixteenths (the click's and the beat counter's unit)
//
// Pure functions of two bytes: no allocation, safe on the audio thread.
#pragma once
#include <cstdint>

namespace kern {

constexpr int kMeterDens = 3;
constexpr uint8_t kMeterDen[kMeterDens] = {4, 8, 16};
constexpr int kMeterNumMax = 16;
constexpr int kMeterNumDefault = 4;
constexpr int kMeterDenDefault = 0;   // index into kMeterDen: 4

inline int meter_num_clamp(int num) { return num < 1 ? 1 : (num > kMeterNumMax ? kMeterNumMax : num); }
inline int meter_den_clamp(int den_ix) { return den_ix < 0 ? 0 : (den_ix >= kMeterDens ? kMeterDens - 1 : den_ix); }
// The bar in sixteenths: 1 .. 64 (16 / 4), 16 for 4/4.
inline int meter_bar16(int num, int den_ix) { return meter_num_clamp(num) * 16 / kMeterDen[meter_den_clamp(den_ix)]; }
// The beat in sixteenths: 4 (x/4), 2 (x/8), 1 (x/16).
inline int meter_beat16(int den_ix) { return 16 / kMeterDen[meter_den_clamp(den_ix)]; }
inline int meter_bar_ticks(int num, int den_ix) { return meter_bar16(num, den_ix) * 24; }
inline bool meter_is_44(int num, int den_ix) { return meter_num_clamp(num) == 4 && meter_den_clamp(den_ix) == 0; }

// "4/4", "7/8": into `out` (at least 6 bytes).
inline void meter_name(int num, int den_ix, char* out) {
    const int n = meter_num_clamp(num), d = kMeterDen[meter_den_clamp(den_ix)];
    int i = 0;
    if (n >= 10) out[i++] = char('0' + n / 10);
    out[i++] = char('0' + n % 10);
    out[i++] = '/';
    if (d >= 10) out[i++] = char('0' + d / 10);
    out[i++] = char('0' + d % 10);
    out[i] = 0;
}

// The bar, beat and sixteenth of a sixteenth count (0-based): what the header shows as 3 . 2 . 1.
struct BarPos { uint32_t bar, beat, sixteenth; };
inline BarPos meter_pos(uint64_t pos16, int num, int den_ix) {
    const uint64_t bar16 = uint64_t(meter_bar16(num, den_ix)), beat16 = uint64_t(meter_beat16(den_ix));
    const uint64_t in_bar = pos16 % bar16;
    return {uint32_t(pos16 / bar16), uint32_t(in_bar / beat16), uint32_t(in_bar % beat16)};
}

}  // namespace kern
