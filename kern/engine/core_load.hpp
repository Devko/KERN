// KERN: per-core CPU load from /proc/stat (BACKLOG AU6, docs/concept/49-render-workers.md). One read of
// a small file, made from the main thread every few seconds, so the Force bench can see which cores the
// render pool really uses. Linux only; where /proc/stat is missing it reports no cores.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace kern {

class CoreLoad {
public:
    static constexpr int kMaxCores = 8;

    // Cores found, with each one's busy percentage since the previous call (the first call: since
    // boot). 0 when /proc/stat cannot be read.
    int sample(float pct[kMaxCores]) {
        FILE* f = std::fopen("/proc/stat", "r");
        if (f == nullptr) return 0;
        char line[256];
        int n = 0;
        while (std::fgets(line, sizeof line, f) != nullptr) {
            if (std::strncmp(line, "cpu", 3) != 0) break;
            if (line[3] < '0' || line[3] > '9') continue;   // the "cpu " total
            int id = 0;
            unsigned long long v[8] = {};
            const char* p = line + 3;
            id = 0;
            while (*p >= '0' && *p <= '9') id = id * 10 + (*p++ - '0');
            if (std::sscanf(p, "%llu %llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5],
                            &v[6], &v[7]) < 4 ||
                id >= kMaxCores)
                continue;
            uint64_t total = 0;
            for (unsigned long long x : v) total += x;
            const uint64_t idle = v[3] + v[4];   // idle + iowait
            const uint64_t dt = total - total_[id], di = idle - idle_[id];
            pct[id] = dt > 0 ? 100.0f * float(dt - di) / float(dt) : 0.0f;
            total_[id] = total;
            idle_[id] = idle;
            if (id + 1 > n) n = id + 1;
        }
        std::fclose(f);
        return n;
    }

private:
    uint64_t total_[kMaxCores] = {};
    uint64_t idle_[kMaxCores] = {};
};

}  // namespace kern
