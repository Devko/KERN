// Storage/worker threads only. Preserve failed output and label it for manual rescue.
#pragma once
#include <cstdio>

namespace kern {
inline void mark_audio_incomplete(const char* path) {
    char marker[720];
    std::snprintf(marker, sizeof marker, "%s.incomplete", path);
    if (FILE* f = std::fopen(marker, "wb")) {
        const char message[] = "Audio write failed. This partial file may need repair.\n";
        const bool wrote = std::fwrite(message, 1, sizeof message - 1, f) == sizeof message - 1;
        const bool closed = std::fclose(f) == 0;
        if (wrote && closed) return;
    }
    std::fprintf(stderr, "kern-engine: incomplete audio: %s\n", path);
}
} // namespace kern
