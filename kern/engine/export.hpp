// KERN: EXPORT (BACKLOG SM26, docs/concept/35-export.md): the song, a pattern or a loop of it to WAV
// faster than real time, with a stem for every track and a MIDI file, from the stopped engine.
//
// Offline. The audio thread never renders for it: a second Engine, built on a worker thread from a
// copy of the project the storage thread was handed (Storage::export_start), plays the song from its
// top at the speed the processor allows. The live engine runs on as ever (only while the transport
// is stopped: Engine::export_request). This file is the worker's side and has no thread of its own;
// tests call export_run() with any engine.
//
// What a run writes, into KERN-DATA/Export/<project>-NNN/:
//   <project>.wav          the master as heard (the audio device's block), 24 bit unless asked
//   stems/NN <track>.wav   each track after its inserts, duck, fader and pan; silent tracks left out
//   stems/FX.wav           what the stems miss: drum bus, send returns, master FX slots, the line input
//   <project>.mid          the notes the sequencer played, one MIDI track a KERN track
//   CAPPED.txt             a duration-limited partial export, with its rendered duration
// Failed audio is retained with a .incomplete marker for manual rescue.
// The stems and FX.wav add up to the mix before the master chain (the DJ filter, the kill EQ, the
// master FX, the glue compressor, the limiter and the clipper, which only the main WAV has).
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "../core/project.hpp"

namespace kern {

class Engine;

enum : uint8_t { kExportSong = 0, kExportPattern = 1, kExportPattern4 = 2, kExportSources = 3 };
enum : uint8_t { kExportPcm24 = 0, kExportPcm16 = 1, kExportFloat32 = 2, kExportFormats = 3 };
constexpr int kExportMaxSeconds = 30 * 60;   // a longer song stops here (the files are closed, valid)
constexpr int kExportTailMaxSeconds = 8;     // the tail rung out after the last bar, at most
constexpr float kExportTailFloor = 1e-4f;    // -80 dBFS: quiet for kExportQuietSeconds ends the tail
constexpr float kExportQuietSeconds = 0.5f;

struct ExportOptions {
    uint8_t source = kExportSong;
    uint8_t format = kExportPcm24;
    uint8_t stems = 1;
    uint8_t midi = 1;
    uint32_t max_seconds = kExportMaxSeconds; // bounded render limit; shorter in regression probes
};

enum : uint8_t { kExIdle = 0, kExRunning = 1, kExDone = 2, kExFailed = 3, kExCancelled = 4 };
enum : uint8_t {
    kExErrNone = 0,
    kExErrEmpty,      // source SONG with no chain: nothing to render
    kExErrFolder,     // KERN-DATA/Export/ cannot be made
    kExErrWrite,      // a file would not write (the card is full or gone)
    kExErrMemory,     // no memory for the second engine
    kExErrBusy,       // an export is running
    kExErrSamples,    // required source samples could not be resolved
};

// Shared between the worker (writes) and the audio thread (reads for the view, sets `cancel`).
struct ExportStatus {
    std::atomic<uint8_t> state{kExIdle};
    std::atomic<uint8_t> percent{0};        // 0..100 while running (an estimate: tempo changes move it)
    std::atomic<uint8_t> err{kExErrNone};
    std::atomic<uint8_t> cancel{0};         // the audio thread sets it; the worker stops at the next block
    std::atomic<uint16_t> seq{0};           // the folder's number (-NNN) of the last run
    std::atomic<uint16_t> files{0};         // files written by the last run
    std::atomic<uint32_t> seconds{0};       // rendered length of the last run, whole seconds
    std::atomic<uint8_t> capped{0};
    std::atomic<char> folder[64]{};         // actual job folder basename, independent of live project
    std::atomic<uint32_t> run{0};           // +1 at completion (the engine toasts the change)
};

// What a run did (tests, the log).
struct ExportResult {
    uint64_t frames = 0;        // the mix's length
    int stems = 0;              // stem files kept (FX.wav included)
    int notes = 0;              // notes in the MIDI file
    bool midi = false;
    bool ok = false;
    bool cancelled = false;
    bool capped = false;        // stopped at kExportMaxSeconds
    uint8_t err = kExErrNone;
    double cpu_x = 0.0;         // seconds of music per second of work
    char folder[512] = {};
};

// The project as the export plays it: the song from slot 1 (the chain ends the transport), or the
// selected pattern once or four times, with the count-in, the click, the loop-back and any queued
// pattern out of the way. False when source SONG has no chain.
bool export_prepare_project(Project& p, const ExportOptions& opt);
// Bars the prepared project plays (the chain's slots times their repeats, in patterns' cycles), for
// the progress estimate: sixteenths and, at the project's tempo, frames.
uint64_t export_estimate_frames(const Project& p, float rate);

// The project's name as a file name: printable ASCII without path characters, 40 characters at most,
// "KERN" for an empty name. The folder and the mix and MIDI files are called by it.
void export_folder_name(char* out, size_t n, const char* project);
// A free "<root>/Export/<name>-NNN" (NNN one past the highest there), made on disk with its stems/
// folder when `stems`. `seq` gets NNN. False when it cannot be made.
bool export_make_folder(const char* data_dir, const char* name, bool stems, char* folder, size_t n, int* seq);

// Plays the engine's project from the top into the files below `folder` (made by export_make_folder).
// `eng` is a fresh engine with the project loaded and its samples resolved; nothing else uses it.
// Updates `st` as it goes; stops at `st.cancel`.
bool export_run(Engine& eng, const char* folder, const char* name, const ExportOptions& opt, ExportStatus& st,
                ExportResult* res);

// --- the file writers (also for the tests) ---------------------------------------------------------

// A stereo WAV written as the blocks come: 16 bit (TPDF dither), 24 bit, or 32 bit float. The header is
// rewritten at close, so a run cut short leaves a file that plays.
class ExportWav {
public:
    ~ExportWav() { close(); }
    bool open(const char* path, int format, uint32_t rate);
    bool write(const float* left, const float* right, int frames);   // planes
    bool close();                                                     // false: a write failed
    uint64_t frames() const { return frames_; }
    bool failed() const { return failed_; }
    bool is_open() const { return f_ != nullptr; }
    void discard(const char* path);    // close and delete (a silent stem)

private:
    void header();
    std::FILE* f_ = nullptr;
    int format_ = kExportPcm24;
    uint32_t rate_ = 44100;
    uint64_t frames_ = 0;
    uint32_t rng_ = 0x2545F491u;
    bool failed_ = false;
    char path_[640] = {};
};

// The MIDI file (type 1, 480 per quarter). Ticks arrive as the engine counts them: 96 to the quarter.
class ExportMidi {
public:
    static constexpr int kPpq = 480;
    void tempo(double tick96, float bpm);
    void note(int track, int machine, uint8_t note, uint8_t velocity, double tick96, double len96);
    void name_track(int track, const char* name);
    // SQ13: the project's time signature, written as the file's FF 58 (default 4/4).
    void set_meter(int num, int den_index) { meter_num_ = num; meter_den_ = den_index; }
    // The file's bytes.
    std::vector<uint8_t> build(const char* project_name) const;
    int notes() const { return notes_; }

    // A drum machine's note in the file: General MIDI's kick, snare, closed hat, hand clap (PERC).
    static uint8_t drum_note(int machine);
    // The channel (0-15) of a track: drum machines share 10, the rest take 1, 2, ... and skip 10.
    static int channel_of(int track, bool drum);

private:
    struct Note {
        uint32_t tick, len;
        uint8_t note, vel;
    };
    struct Lane {
        std::vector<Note> notes;
        char name[kNameLen] = {};
        bool drum = false;
    };
    struct Tempo {
        uint32_t tick;
        uint32_t us;
    };
    Lane lanes_[kMaxTracks];
    std::vector<Tempo> tempos_;
    int notes_ = 0;
    int meter_num_ = 4, meter_den_ = 0;
};

}  // namespace kern
