// KERN: WAV files for the sample layer (docs/concept/15-sampler.md §1). Parses a whole file in
// memory: the format, the sample data, the `smpl` chunk's root note and first loop, the `cue `
// markers (slice points); converts the data to 32-bit float. No I/O and no allocation: the caller
// (the storage thread) reads the file and owns the buffers.
#pragma once
#include <cstddef>
#include <cstdint>

namespace kern {

constexpr int kWavMaxCues = 64;

struct WavInfo {
    int channels = 0;            // 1 or 2
    int rate = 0;                // frames per second
    int bits = 0;                // 8, 16, 24 or 32
    bool is_float = false;       // 32-bit IEEE float
    uint32_t frames = 0;
    size_t data_offset = 0;      // the data chunk's payload in the buffer
    int root_note = -1;          // smpl: MIDI unity note; -1 none
    bool has_loop = false;       // smpl: the first loop, frames [loop_start, loop_end]
    uint32_t loop_start = 0, loop_end = 0;
    int ncues = 0;               // cue: sorted, unique, inside the data
    uint32_t cues[kWavMaxCues] = {};
};

// The file's format and chunks. False when it is not a WAV KERN plays: not RIFF/WAVE, no fmt or
// data chunk, more than 2 channels, a format other than PCM 8/16/24/32 or float 32, or a data
// chunk cut short (a cut file plays what it has, rounded down to whole frames).
bool wav_parse(const uint8_t* buf, size_t n, WavInfo& out);

// Same parser for seekable inputs. Read only the headers and bounded metadata,
// including chunks after the audio data. The reader must supply exactly count bytes.
using WavReader = bool (*)(const void* context, size_t offset, uint8_t* dst, size_t count);
bool wav_parse_reader(WavReader read, const void* context, size_t n, WavInfo& out);

// The data as float, interleaved by channel, info.frames * info.channels values into `out`.
void wav_decode(const uint8_t* buf, const WavInfo& info, float* out);

}  // namespace kern
