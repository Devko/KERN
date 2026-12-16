// Storage only. Never embeds samples or serializes runtime pointers.
#pragma once
#include "../core/sample_data.hpp"

namespace kern {
struct KitFile {
    char program[kSamplePathLen];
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
