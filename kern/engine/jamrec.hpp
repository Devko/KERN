// KERN: JAM REC (the STRATA port, ST6): the whole set, as heard, to a WAV file on the card.
//
// <data>/Jams/jam-NNN.wav: 24-bit stereo PCM at the engine's rate (44.1 kHz, about 0.95 GB an
// hour). The audio thread copies every finished block (after the safety clamp: what the DAC gets
// on outputs 1/2, the click and count-in included when on, unless CLICK OUT is 3/4, LV26) into a
// lock-free ring; the storage thread empties the ring into the file. NNN is one more than the highest jam number in the folder, so a jam never
// overwrites an earlier one. It runs across project switches, STOP and PLAY: it is the set.
//
// The protocol (each state change has one writer):
//   audio    Idle -> Recording        Cmd::JamRec a = 1. Writes the ring only while Recording;
//                                      a block that does not fit is dropped and counted.
//            Recording -> Stopping    Cmd::JamRec a = 0.
//            Failed -> Stopping       the audio side has seen the failure and writes no more.
//   storage  Recording, no file       opens the next jam-NNN.wav.
//            Recording -> Failed      the folder or file cannot be made, or a write falls short
//                                      (card full, card gone): what was written is closed as a
//                                      valid file.
//            Stopping -> Idle         once the ring is empty: the header, the file closed.
// A start while Stopping or Failed is refused ("still saving"). The header is rewritten every 2 s
// of audio and the data synced every 10 s, so a cut power leaves a file that plays up to the last
// seconds. A file closes at kMaxBytes (exFAT and the WAV size field stop at 4 GiB; 4 h 11 min at 44.1 kHz): the
// jam goes on in the next number without a gap.
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>

namespace kern {

struct JamRing {
    enum State : uint8_t { Idle, Recording, Stopping, Failed };
    enum Why : uint8_t { None, NoFolder, WriteFailed };
    static constexpr uint32_t kFrames = 1u << 19;   // 11.9 s at 44.1 kHz: the card's slow moments

    // Not real-time. frames: a power of two.
    bool init(uint32_t frames = kFrames);
    ~JamRing();

    // Audio thread, while Recording: the block, or nothing (and counted) if it does not fit.
    bool push(const float* stereo, int frames);
    uint32_t capacity() const { return cap_; }

    float* buf = nullptr;                 // 2 * capacity() floats, interleaved L R
    std::atomic<uint32_t> w{0};           // frames written (audio), free running
    std::atomic<uint32_t> r{0};           // frames read (storage), free running
    std::atomic<uint8_t> state{Idle};
    std::atomic<uint8_t> why{None};       // storage: why the last jam stopped on its own
    std::atomic<uint32_t> dropped{0};     // audio: frames of this jam that did not fit
    std::atomic<uint32_t> first{0};       // storage: this jam's first file number (0: none yet)
    std::atomic<uint32_t> number{0};      // storage: the file being written, or the last one

private:
    uint32_t cap_ = 0;
};

// The storage thread's side: the file.
class JamWriter {
public:
    static constexpr uint64_t kMaxBytes = 4000000000ull / 6 * 6;   // of audio a file, then the next
    ~JamWriter();
    // One pass: opens, writes what the ring holds, closes. True if it did anything.
    bool service(JamRing& g, const char* data_dir, uint32_t rate);
    // Main thread, after the audio has stopped: the jam (if any) written out and closed.
    void shutdown(JamRing& g, const char* data_dir, uint32_t rate);
    void set_limit(uint64_t bytes) { limit_ = bytes / 6 * 6; }   // tests

private:
    bool open_next(JamRing& g, const char* dir, uint32_t rate);
    bool write_header();
    bool close_file();
    void fail(JamRing& g, JamRing::Why why);
    bool drain(JamRing& g, const char* dir, uint32_t rate);   // false: failed

    FILE* f_ = nullptr;
    char path_[600] = {};
    bool failed_ = false;           // this jam failed: no file until it is Idle again
    uint32_t next_ = 0;             // the next file number (0: not scanned yet)
    uint32_t rate_ = 44100;
    uint64_t bytes_ = 0;            // of audio in the open file
    uint64_t header_at_ = 0;        // bytes_ at the last header rewrite
    uint64_t sync_at_ = 0;          // bytes_ at the last sync
    uint64_t limit_ = kMaxBytes;
    static constexpr int kChunk = 2048;   // frames a write
    uint8_t conv_[kChunk * 6] = {};
};

}  // namespace kern
