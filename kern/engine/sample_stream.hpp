// Seekable WAVs on the storage thread. The caller owns the descriptor and output.
#pragma once
#include "../core/wav.hpp"
#include "samples.hpp"

namespace kern {
SampleLoad sample_header(int fd, WavInfo& info, uint64_t& need);
bool sample_decode(int fd, const WavInfo& info, float* pcm);
} // namespace kern
