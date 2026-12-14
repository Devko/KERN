// KERN platform: setup-time logging to stderr (kern-launch sends stderr to the log file).
// Never call from a real-time loop: fprintf takes a lock and may block.
#pragma once
#include <cstdarg>
#include <cstdio>

namespace kern::plat {

[[gnu::format(printf, 1, 2)]] inline void plog(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    std::fprintf(stderr, "[platform] %s\n", buf);
}

}  // namespace kern::plat
