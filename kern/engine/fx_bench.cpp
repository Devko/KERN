// The effects' cost bench (docs/concept/58-fx-budget.md, FX8): `kern-engine --fx-bench`. Every type runs in an FxUnit
// as the mixer runs it (set once a block, then process_insert, or process_add for a return-only type) on a steady
// signal, and the block time is read per block: the default bytes, and three extremes (every byte 0, 64, 127) as the
// worst of a knob sweep. Prints one line a type, a percent of the 1451 us block on this host, and a table in
// per-mille that FxDesc::cost (machines/fx.cpp, hundredths of a percent) is filled from (x the Force factor, doc 58 section 3).
// Writes nothing, opens no audio device. Env: KERN_FXB_BLOCKS (blocks a run, default 20000), KERN_FXB_REPS (default 3,
// the fastest rep counts: the host's other work only adds), KERN_FXB_TYPE (one type's key).
#include "headless.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <vector>

#include "../machines/fx.hpp"

namespace kern {
namespace {

using namespace mach;
constexpr int kBlk = int(KERN_BLOCK_FRAMES);
constexpr double kBlockUs = 1e6 * double(kBlk) / 44100.0;

int env_or(const char* name, int def) {
    const char* s = std::getenv(name);
    return s != nullptr && *s != '\0' ? std::atoi(s) : def;
}

struct Cost {
    double mean_us = 0.0, p99_us = 0.0;
};

// A saw at 110 Hz under noise, about -14 dBFS: every line of a delay or reverb has something to hold.
struct Source {
    uint32_t rng = 0x2545F491u;
    float ph = 0.0f;
    void block(float* l, float* r) {
        for (int i = 0; i < kBlk; i++) {
            rng = rng * 1664525u + 1013904223u;
            const float n = float(int32_t(rng)) * (1.0f / 2147483648.0f);
            ph += 110.0f / 44100.0f;
            if (ph >= 1.0f) ph -= 1.0f;
            l[i] = 0.12f * (2.0f * ph - 1.0f) + 0.08f * n;
            r[i] = 0.12f * (2.0f * ph - 1.0f) - 0.08f * n;
        }
    }
};

Cost run(FxPool& pool, const FxSlot& slot, bool insert, int blocks, int reps) {
    Cost best;
    best.mean_us = 1e30;
    std::vector<float> us(static_cast<size_t>(blocks));
    for (int rep = 0; rep < reps; rep++) {
        FxUnit unit;
        Source src;
        float l[kBlk], r[kBlk], ol[kBlk], orr[kBlk];
        const int warm = 3000;   // the engine's fade-in, the lines filled
        for (int b = 0; b < warm + blocks; b++) {
            src.block(l, r);
            std::memset(ol, 0, sizeof ol);
            std::memset(orr, 0, sizeof orr);
            const auto t0 = std::chrono::steady_clock::now();
            unit.set(slot, 0.5f, pool, !insert);
            if (unit.refused()) {   // no engine of the type: what is timed would be a wire, not the effect
                std::fprintf(stderr, "fx-bench: the pool has no engine of type %d\n", int(slot.type));
                std::exit(1);
            }
            if (insert) unit.process_insert(l, r, kBlk);
            else unit.process_add(l, r, ol, orr, kBlk);
            const auto t1 = std::chrono::steady_clock::now();
            if (b >= warm) us[size_t(b - warm)] = float(std::chrono::duration<double, std::micro>(t1 - t0).count());
        }
        unit.release(pool);
        while (pool.clear_step(1u << 20)) {   // the engine comes back dirty: until it is cleared the pool has no engine of the type
        }
        double sum = 0.0;
        for (float u : us) sum += double(u);
        std::sort(us.begin(), us.end());
        const double mean = sum / double(blocks);
        if (mean < best.mean_us) {
            best.mean_us = mean;
            best.p99_us = double(us[size_t(double(blocks) * 0.99)]);
        }
    }
    return best;
}

}  // namespace

int fx_bench() {
    const int blocks = std::max(1000, env_or("KERN_FXB_BLOCKS", 20000));
    const int reps = std::max(1, env_or("KERN_FXB_REPS", 3));
    const char* only = std::getenv("KERN_FXB_TYPE");
    std::unique_ptr<FxPool> pool(new (std::nothrow) FxPool);
    if (!pool || !pool->init(44100.0f)) {
        std::fprintf(stderr, "fx-bench: cannot initialize effect pool\n");
        return 1;
    }
    std::printf("fx-bench: %d blocks x %d reps a setting, block %.0f us; mean and p99 per block as %% of it (this host)\n", blocks,
                reps, kBlockUs);
    std::printf("%-10s %-3s %8s %8s | %8s %8s  worst setting\n", "type", "at", "def mean", "def p99", "max mean", "max p99");
    std::vector<std::pair<const char*, double>> table;
    for (int t = 1; t < kFxTypes; t++) {
        const FxDesc& d = fx_desc(t);
        if (only != nullptr && *only != '\0' && std::strcmp(only, d.key) != 0) continue;
        const bool insert = (d.where & kFxInsert) != 0;
        FxSlot def{};
        fx_slot_set_type(def, FxType(t));
        def.mix = insert ? 64 : 127;   // the wet at full: a type that defaults to a dry slot is still measured running
        const Cost c0 = run(*pool, def, insert, blocks, reps);
        Cost worst = c0;
        int worst_v = -1;
        for (int v : {0, 64, 127}) {
            FxSlot s = def;
            for (int i = 0; i < d.nparams; i++) s.p[i] = uint8_t(v);
            const Cost c = run(*pool, s, insert, blocks, reps);
            if (c.mean_us > worst.mean_us) {
                worst = c;
                worst_v = v;
            }
        }
        std::printf("%-10s %-3s %7.2f%% %7.2f%% | %7.2f%% %7.2f%%  %s\n", d.key, insert ? "ins" : "ret", 100.0 * c0.mean_us / kBlockUs,
                    100.0 * c0.p99_us / kBlockUs, 100.0 * worst.mean_us / kBlockUs, 100.0 * worst.p99_us / kBlockUs,
                    worst_v < 0 ? "default" : (worst_v == 0 ? "all 0" : (worst_v == 64 ? "all 64" : "all 127")));
        table.emplace_back(d.key, 1000.0 * worst.mean_us / kBlockUs);
    }
    std::printf("\nper-mille of a block, worst mean (the table of core/fx_budget.hpp):\n");
    for (const auto& e : table) std::printf("  %-10s %.1f\n", e.first, e.second);
    return 0;
}

}  // namespace kern
