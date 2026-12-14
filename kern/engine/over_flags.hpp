// The clip indicator (BACKLOG LV42, docs/concept/51-clip-indicator.md): which tracks, group buses and the
// master went over 0 dBFS, so a red CLIP chip on every page and a red cap on the MIXER strip say it when no
// one is watching the meters.
//
//   detect   once a block on the audio thread, from numbers the mixer already has:
//            a track: the peak of its chain's output (strip, inserts, duck, fader, pan), before the crossfader;
//            a group bus: the peak of its sum after its inserts and its fader;
//            the master: what CLP and the soft limiter take off the block's peak (Mixer::gain_reduction_db, the
//            number the GR meter shows).
//            "Over" is a peak above kLevel (1.0, 0 dBFS) on a track or a group bus: a sample the DAC would have
//            clipped. The master cannot clip: its glue compressor and limiter hold the output under full
//            scale, and the limiter's input sits 0 dBFS and more in a loud mix (the factory set peaks at
//            +4.6 dBFS there, GR 5 dB), so 0 dBFS at the limiter would be red all the time. The master is
//            over when the limiter has to take kMasterGrDb (5.5 dB: under the 6 dB of the GR warning, over the
//            factory set's 5.0 dB) off one block. A mix pushed as hard as the compressor allows takes 6 dB.
//   sticky   a source stays flagged until Cmd::OverClear (a touch on its MIXER strip, the master column);
//            `last` is the newest one and when, so the chip can say what clipped and hold for kHoldMs.
//
// Plain flags and a frame count: no locks, no allocation. The engine writes and publishes them (EngineView
// over_*) from the one audio thread.
#pragma once
#include <cstdint>

namespace kern {

struct OverFlags {
    static constexpr float kLevel = 1.0f;         // a track or a group bus: 0 dBFS
    static constexpr float kMasterGrDb = 5.5f;    // the master: gain reduction in one block, dB
    static constexpr uint16_t kHoldMs = 2000;   // how long the chip stays after the last clip
    enum Kind : uint8_t { kNone = 0, kTrack = 1, kGroup = 2, kMaster = 3 };

    uint64_t tracks = 0;   // bit t: track t went over since it was cleared
    uint8_t groups = 0;    // bit g: group bus g (0-based)
    uint8_t master = 0;
    uint8_t last_kind = kNone, last_idx = 0;
    uint64_t last_frame = 0;

    void track(int t, uint64_t frame) {
        if (t < 0 || t >= 64) return;
        tracks |= 1ull << t;
        mark(kTrack, uint8_t(t), frame);
    }
    void group(int g, uint64_t frame) {
        if (g < 0 || g >= 8) return;
        groups = uint8_t(groups | 1u << g);
        mark(kGroup, uint8_t(g), frame);
    }
    void master_over(uint64_t frame) {
        master = 1;
        mark(kMaster, 0, frame);
    }
    // Cmd::OverClear: kind kNone clears everything; else that one source. The chip goes with its source.
    void clear(uint8_t kind, int idx) {
        switch (kind) {
        case kNone: tracks = 0; groups = 0; master = 0; last_kind = kNone; return;
        case kTrack: if (idx >= 0 && idx < 64) tracks &= ~(1ull << idx); break;
        case kGroup: if (idx >= 0 && idx < 8) groups = uint8_t(groups & ~(1u << idx)); break;
        case kMaster: master = 0; break;
        default: return;
        }
        if (last_kind == kind && (kind == kMaster || last_idx == idx)) last_kind = kNone;
    }
    // Milliseconds since the last clip, saturating; 65535 when there is none.
    uint16_t age_ms(uint64_t frame, float rate) const {
        if (last_kind == kNone || rate <= 0.f) return 65535;
        const double ms = double(frame - last_frame) * 1000.0 / double(rate);
        return ms >= 65534.0 ? uint16_t(65534) : uint16_t(ms);
    }

private:
    void mark(uint8_t kind, uint8_t idx, uint64_t frame) {
        last_kind = kind;
        last_idx = idx;
        last_frame = frame;
    }
};

}  // namespace kern
