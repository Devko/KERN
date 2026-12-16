// Bounded messages between the audio owner and one background preview meter.
#pragma once
#include "../core/project.hpp"
#include "../core/presets.hpp"

namespace kern {
struct PreviewSound {
    Track track{};
    // Sample map slots are remapped to zone indices; paths never refer into a live Project.
    char sample_path[kSampleZones][kSamplePathLen]{};
};
struct PreviewRequest {
    uint32_t token = 0, candidate_seq = 0;
    uint8_t track = 0;
    bool candidate_factory = false;
    PreviewSound reference{}, candidate{};
    Preset candidate_preset{};
};
struct PreviewResult {
    uint32_t token = 0, candidate_seq = 0;
    uint8_t track = 0;
    uint8_t ok = 0;
    float trim_db = 0; // attenuation only, [-18, 0]; no measurement means ok=false
};
} // namespace kern
