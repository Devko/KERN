// KERN: the master out's spectrum for the visualizer (BACKLOG UI24, docs/concept/26-visualizer.md).
//
//   audio thread   push(): the block as the DAC gets it, mono, into a ring. One store a frame.
//   main thread    analyse(): the newest kN samples, Hann window, FFT, kVizBands band powers in dB
//                  (core/viz.hpp viz::band_edge_hz). kern-engine's main loop calls it about 60 times
//                  a second; nothing on the audio thread waits for it.
//   audio thread   read(): the newest analysis into the view (build_view), kVizBands loads.
//
// The ring and the result are atomics (relaxed): a reader may see a block half new, half old,
// which a picture cannot show. No allocation after init(); init() before the audio starts.
#pragma once
#include <atomic>
#include <cstdint>
#include "../ipc/views.hpp"

namespace kern {

class Spectrum {
public:
    static constexpr int kN = 2048;          // 46 ms at 44.1 kHz, 21.5 Hz a bin
    static constexpr int kRing = 4096;       // power of two, > kN + a period

    void init(float rate);
    void push(const float* stereo, int frames);   // audio thread
    // Main thread (never the audio thread): one analysis of the newest kN samples. False when no
    // audio arrived since the last one (nothing done).
    bool analyse();
    void read(float* db, uint32_t* seq) const;    // audio thread: the newest analysis
    uint32_t seq() const { return seq_.load(std::memory_order_acquire); }

private:
    void fft();   // in place on re_ / im_, radix 2

    std::atomic<float> ring_[kRing] = {};
    std::atomic<uint32_t> written_{0};   // samples pushed so far (wraps; only differences count)
    uint32_t analysed_at_ = 0;
    float win_[kN] = {};
    float re_[kN] = {}, im_[kN] = {};
    float cos_[kN / 2] = {}, sin_[kN / 2] = {};
    uint16_t rev_[kN] = {};
    float edge_bin_[kVizBands + 1] = {};  // band edges in bins (fractional)
    std::atomic<float> db_[kVizBands] = {};
    std::atomic<uint32_t> seq_{0};
};

}  // namespace kern
