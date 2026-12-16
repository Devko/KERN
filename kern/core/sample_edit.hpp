// KERN: editing a loaded sample on the unit (docs/concept/32-sample-edit.md, BACKLOG SM25): the
// operations as pure functions on float buffers, the chop and BPM finders, and the WAV a result is
// written as. No I/O here, and no allocation except in sample_chop and sample_detect_bpm (an
// envelope): the storage thread (engine/storage_samples.cpp) reads a sample from the bank, calls
// these, writes the result to KERN-DATA/Samples/Edited/ and loads it. The original file is never
// changed.
#pragma once
#include <cstddef>
#include <cstdint>

#include "sample_data.hpp"

namespace kern {

enum class MachineId : uint8_t;
enum SampleTrimStatus : uint8_t {
    kSampleTrimNoSample, kSampleTrimReady, kSampleTrimMachine, kSampleTrimZones, kSampleTrimSlice,
};
constexpr int kSampleTrimModeParam = 2;  // SAMPLER's MODE knob
SampleTrimStatus sample_trim_status(MachineId machine, int zones, float mode, bool loaded);

// What the page's Q1 chooses. The operations apply to zone 1 of the selected track's sample.
enum class SampleEditOp : uint8_t {
    Trim = 0,     // keeps what START and LENGTH leave of the file (SAMPLER)
    Normalise,    // the peak to the level AMOUNT names
    Reverse,      // the audio backwards (the cue markers mirrored)
    FadeIn,       // a fade at the start, AMOUNT milliseconds
    FadeOut,      // a fade at the end
    Chop,         // slice points found by CHOP BY, written as the file's cue markers
    Bpm,          // finds the tempo; nothing is written
};
constexpr int kSampleEditOps = 7;

enum class ChopMode : uint8_t {
    Transient = 0,   // rises in the energy, as AUTO slices find them; AMOUNT: how sensitive
    Threshold,       // where the level passes a threshold below the peak; AMOUNT: how far below
    Beats,           // a grid of note lengths at the sample's tempo; AMOUNT: the note
    Equal,           // an equal grid; AMOUNT: how many
};
constexpr int kChopModes = 4;

// The AMOUNT knob: a step index, its count and text depend on what it sets.
constexpr int kFadeSteps = 9;
constexpr float kFadeMs[kFadeSteps] = {2, 5, 10, 20, 50, 100, 250, 500, 1000};
constexpr int kNormSteps = 5;
constexpr float kNormDb[kNormSteps] = {0.0f, -0.3f, -1.0f, -3.0f, -6.0f};   // the peak after NORMALISE
constexpr int kNormDefault = 1;
constexpr int kChopSensSteps = 5;
constexpr float kChopRiseDb[kChopSensSteps] = {12.0f, 9.0f, 6.0f, 4.5f, 3.0f};   // LOW .. HIGH
constexpr int kChopThreshSteps = 8;           // peak - 6 dB x (index + 1)
constexpr int kChopBeatSteps = 6;
constexpr int kChopBeatDiv[kChopBeatSteps] = {1, 2, 4, 8, 16, 32};   // slices a 4/4 bar (1 = a bar, 4 = a beat)
constexpr int kChopEqualSteps = 9;
constexpr int kChopEqual[kChopEqualSteps] = {2, 4, 8, 12, 16, 24, 32, 48, 64};

// A sample longer than this is not edited on the unit (three copies are in memory while it runs).
constexpr int kEditMaxSeconds = 120;
// SampleResult::err for an edit, besides SampleLoad's values (engine/samples.hpp) and 255, a sample
// that changed since the request.
constexpr uint8_t kEditErrNoPulse = 250, kEditErrNoPoints = 251, kEditErrWrite = 252, kEditErrTooLong = 253;

// The steps the AMOUNT knob has for `op` (and `chop` when op is Chop); 0: it sets nothing.
int sample_edit_amount_steps(SampleEditOp op, ChopMode chop);
// The default step of the amount for `op` / `chop`.
int sample_edit_amount_default(SampleEditOp op, ChopMode chop);
// Text for the amount, at most 9 characters ("10ms", "-0.3dB", "1/16", "16", "MEDIUM").
void sample_edit_amount_text(SampleEditOp op, ChopMode chop, int step, char* out, int n);
const char* sample_edit_op_name(SampleEditOp op);
const char* sample_chop_mode_name(ChopMode m);

// The absolute peak over frames [start, end), all channels.
float sample_peak(const float* d, uint32_t start, uint32_t end, int channels);

// What to do.
struct SampleEditSpec {
    SampleEditOp op = SampleEditOp::Normalise;
    uint32_t start = 0, end = 0;   // the region kept, [start, end) frames; Trim: from the knobs, else the file
    int amount = 0;                // the AMOUNT step (kFadeMs, kNormDb)
};

// Writes the edited audio of `s` over the spec's region into `out`: (end - start) * channels
// floats; returns the frames written (0: nothing to do or a bad region). Trim copies, Normalise
// scales (silence stays silence), Reverse flips, FadeIn / FadeOut ramp (a cosine, 2 ms at least).
// Chop and Bpm change no audio: they copy.
uint32_t sample_edit_render(const SampleData& s, const SampleEditSpec& spec, float* out);

// The cue markers the edited file carries: the original's own markers (not onsets AUTO found)
// inside the region, moved to the new start, mirrored for Reverse. At most kSampleMaxCues,
// sorted, unique, inside the new length. Returns how many.
int sample_edit_cues(const SampleData& s, const SampleEditSpec& spec, uint32_t* out, int max);

// Slice points of `s` for Chop: at most `max`, sorted, unique, none at frame 0. `amount` is the
// step of the mode's knob; `bpm` is the tempo BEATS uses. Returns how many.
int sample_chop(const SampleData& s, ChopMode mode, int amount, float bpm, uint32_t* out, int max);

// The sample's tempo, 55-200 BPM, from the pulse of its energy; a file that is a whole number of
// beats long within 1.5 % is snapped to that length. False (and bpm 0) when no pulse stands out
// or the sample is shorter than 1.5 s. `confidence` is 0..1.
bool sample_detect_bpm(const SampleData& s, float& bpm, float& confidence);

// A float WAV of `frames` frames: format 3, 32-bit, with a `smpl` chunk when root >= 0 and a
// `cue ` chunk when ncues > 0. With out == nullptr only the size is computed; otherwise `out`
// must hold that many bytes. Returns the size in bytes.
size_t wav_build_float(const float* data, uint32_t frames, int channels, int rate, int root,
                       const uint32_t* cues, int ncues, uint8_t* out);

}  // namespace kern
