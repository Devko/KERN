// Storage-thread admission for optional renderers. Never read procfs on the audio thread.
#pragma once
#include <cstdint>
#include <cstdio>

namespace kern::render_memory {

// A second live engine added ~129 MiB RSS on the host. Keep room for the
// renderer's project, scratch space and allocator overhead even without the live rings.
constexpr uint64_t kRenderer = 160ull << 20;
constexpr uint64_t kPreviewSamples = 16ull << 20;
constexpr uint64_t kHeadroom = 48ull << 20;

inline uint64_t available() {
    unsigned long long kb = 0;
    if (FILE* f = std::fopen("/proc/meminfo", "r")) {
        char line[160];
        while (std::fgets(line, sizeof line, f))
            if (std::sscanf(line, "MemAvailable: %llu kB", &kb) == 1) break;
        std::fclose(f);
    }
    return kb * 1024;   // unknown means decline optional work
}

constexpr bool preview_fits(uint64_t free_bytes, bool cached) {
    return free_bytes >= kHeadroom + kPreviewSamples + (cached ? 0 : kRenderer);
}

// Export initialization and sample loading are synchronous on the storage thread.
// Only a running preview can still allocate its pools while we are starting up.
constexpr bool export_fits(uint64_t free_bytes, bool preview_running, uint64_t& sample_limit) {
    const uint64_t reserved = kHeadroom + kRenderer + (preview_running ? kRenderer + kPreviewSamples : 0);
    sample_limit = free_bytes > reserved ? free_bytes - reserved : 0;
    return free_bytes >= reserved;
}

}  // namespace kern::render_memory
