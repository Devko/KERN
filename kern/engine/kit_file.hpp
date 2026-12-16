// Storage only. Never embeds samples or serializes runtime pointers.
#pragma once
#include "../core/sample_data.hpp"

namespace kern {
struct KitFile {
    char program[kSamplePathLen];
    KeyPerformance performance;
    uint8_t count; // 0 for XPM, otherwise a native multisample map
    struct Zone { char path[kSamplePathLen]; SampleZone zone; } zones[kSampleZones];
    struct Hit {
        uint8_t active;
        PadVoice pad;
        XpadShape shape;
        uint8_t lo;
        char path[kSamplePathLen];
    } hits[129];
};

bool kit_save(const char* dir, int slot, const KitFile&);
bool kit_load(const char* dir, int slot, KitFile&);
void kit_names(const char* dir, char names[32][32]);
} // namespace kern
