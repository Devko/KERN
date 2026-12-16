// KERN: RESAMPLE (BACKLOG SM2, docs/concept/22-resample.md): a take of the master, the line input
// or one track, saved to KERN-DATA/Samples/Resample/rs-NNN.wav and put on a SAMPLER or LOOP track.
//
// The audio thread copies the take's frames into a lock-free ring (JAM REC's, engine/jamrec.hpp);
// the storage thread writes them to the file as they come, and when the take ends it closes the
// file, loads it into the sample bank (engine/samples.hpp) and hands the slot back to the engine
// through Engine::from_samples, as an assign's answer. The engine puts it on the take's track as
// one zone over all keys, one undo step. The audio thread never allocates, never touches a file.
//
// What a source gives (always stereo, 32-bit float, so a hot track is not clipped):
//   MASTER   the block as the DAC gets it, as JAM REC has it (the click too while CLICK OUT is MAIN
//            or BOTH)
//   INPUT    the audio input 1/2 as the codec delivers it, before any processing
//   TRACK t  the track after its machine and insert chain (drive, filter, lo-fi, SLAP), before the
//            duck, the fader, the pan and the sends (InsertChain's bounce tap, harvested from STRATA)
//
// When a take starts (START): BAR on the next bar line while playing, or on PLAY's first bar
// while stopped; NOW at once; LEVEL at the first frame the source passes kResampleLevel. A take
// that starts on a bar line is on the bar grid: it ends on the bar line LENGTH bars later, or for
// FREE on the next bar line after the stop press, so a LOOP track plays it in time; STOP ends it
// where the transport stops. Any other take ends after LENGTH bars at the tempo it started with,
// or at the stop press. A take ends by itself at SampleStore::kMaxSeconds.
//
// The ring protocol is JamRing's (jamrec.hpp), one writer for each change:
//   audio    Idle -> Recording        the take starts (its track, tempo and bars set before)
//            Recording -> Stopping    the take ends; `abort` set first: drop it
//            Failed -> Stopping       the audio side has seen the failure
//   storage  Recording, no file       opens the next rs-NNN
//            Recording -> Failed      the folder or the file cannot be written
//            Stopping -> Idle         the file closed, loaded and answered (or deleted, aborted)
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>

#include "../core/sample_data.hpp"
#include "jamrec.hpp"

namespace kern {

class Engine;

// The input looper's export (engine/input_looper_engine.cpp) is a take like any other: its source is
// the loop's block (not a kResample* setting, which the panel sets) and it starts at the loop's start.
constexpr uint8_t kTakeLooper = 254;   // Engine::rs_src_
constexpr uint8_t kStartLoop = 3;      // Engine::rs_take_start_

struct TakeRing : JamRing {
    // Set by the audio thread before Idle -> Recording; read by the storage thread after it.
    std::atomic<uint8_t> track{0};       // where the take goes
    std::atomic<uint8_t> bars{0};        // on the bar grid: its bars (the file name); 0 free
    std::atomic<uint16_t> bpm_x10{0};    // the tempo it started at, in 0.1 BPM
    std::atomic<uint8_t> abort{0};       // set before Recording -> Stopping: the take is dropped
};

// The storage thread's side.
class TakeWriter {
public:
    static constexpr const char* kFolder = "Resample";   // below KERN-DATA/Samples/
    ~TakeWriter();
    // One pass: opens, writes what the ring holds; once the take ends, closes the file, loads it
    // and answers the engine. True if it did anything.
    bool service(Engine& e, const char* data_dir);
    // Main thread, after the audio has stopped: a take still running is written out and closed (it
    // is on the card for the next session; nothing is loaded).
    void shutdown(Engine& e, const char* data_dir);

private:
    bool open_next(TakeRing& g, const char* dir, uint32_t rate);
    bool write_header();
    bool close_file();
    void fail(TakeRing& g, JamRing::Why why);
    bool drain(TakeRing& g);
    void finish(Engine& e, TakeRing& g, const char* dir, bool load);

    FILE* f_ = nullptr;
    bool failed_ = false;
    uint32_t next_ = 0;                   // the next file number (0: not scanned yet)
    uint32_t rate_ = 44100;
    uint64_t bytes_ = 0;                  // of audio in the open file
    uint64_t header_at_ = 0;
    char rel_[kSamplePathLen] = {};       // the file below Samples/
    char path_[600] = {};
    static constexpr int kChunk = 2048;   // frames a write
    float conv_[kChunk * 2] = {};
};

}  // namespace kern
