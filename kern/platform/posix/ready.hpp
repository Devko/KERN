// Launcher readiness, main threads only. An absent marker keeps a trial reversible.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <unistd.h>
namespace kern {
inline void publish_process_ready(uint32_t engine_pid = 0) {
    const char* path = std::getenv("KERN_READY_FILE");
    if (!path || !*path) return;
    if (FILE* f = std::fopen(path, "w")) {
        if (engine_pid) std::fprintf(f, "%ld %u\n", long(::getpid()), unsigned(engine_pid));
        else std::fprintf(f, "%ld\n", long(::getpid()));
        std::fclose(f);
    }
}
inline void clear_process_ready() {
    const char* path = std::getenv("KERN_READY_FILE");
    if (path && *path) ::unlink(path);
}
}
