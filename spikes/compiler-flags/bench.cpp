// spikes/compiler-flags: one binary, built with the flags under test, that times the DSP KERN runs
// and hashes what it renders, so a flag set can be judged on speed and on sound at once.
//
//   kern-bench engine   [seconds] [reps]   factory project, the demo set (kDemoSet)
//   kern-bench depth    [seconds] [reps]   the performance-depth set (kDemoDepth)
//   kern-bench polywerk [blocks]  [reps]   pf::Synth, 8-note chord, both oscillators x4 unison
//   kern-bench subwerk  [blocks]  [reps]   sf::Synth, heavy patch, a note every 50 ms (if built in)
//   kern-bench ... --dump FILE             also writes the first rep's float output (raw, interleaved)
//
// Prints per 64-frame block: mean, p99, max in microseconds (best rep by mean), the share of the
// 1451 us block at 44.1 kHz, and an FNV-1a hash of the output's bits. The engine sets FZ itself
// (Engine::render); the synths get it from sys::set_flush_denormals, as the audio thread does.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <vector>

#include "core/factory.hpp"
#include "core/project.hpp"
#include "engine/engine.hpp"
#include "engine/headless.hpp"
#include "platform/platform.hpp"
#include "third_party/polywerk/dsp/synth.h"
#if KERN_BENCH_SUBWERK
#include "subwerk/synth.h"
#endif

namespace {

constexpr int kBlk = 64;
constexpr double kRate = 44100.0;

uint64_t now_ns() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return uint64_t(ts.tv_sec) * 1000000000ull + uint64_t(ts.tv_nsec);
}

struct Run {
    std::vector<uint32_t> ns;     // per block
    uint64_t hash = 1469598103934665603ull;
    FILE* dump = nullptr;
    void out(const float* x, int n) {
        for (int i = 0; i < n; i++) {
            uint32_t b;
            std::memcpy(&b, &x[i], 4);
            for (int k = 0; k < 4; k++) {
                hash ^= (b >> (8 * k)) & 0xFF;
                hash *= 1099511628211ull;
            }
        }
        if (dump) std::fwrite(x, sizeof(float), size_t(n), dump);
    }
};

void engine_sink(void* user, const float* stereo, int frames) {
    static_cast<Run*>(user)->out(stereo, 2 * frames);
}

// The engine times each block itself (steady_clock) but does not hand the times out; the sink is
// called right after each render, so the gap between two sink calls is one block plus the demo
// script's step, which is a few commands at most.
struct EngineTimer {
    Run* run;
    uint64_t last;
    static void sink(void* user, const float* stereo, int frames) {
        EngineTimer& t = *static_cast<EngineTimer*>(user);
        const uint64_t now = now_ns();
        t.run->ns.push_back(uint32_t(now - t.last));
        engine_sink(t.run, stereo, frames);
        t.last = now_ns();
    }
};

void run_engine(Run& r, double seconds, int demo) {
    kern::Engine* e = new kern::Engine;
    e->init(44100.0f);
    kern::Project* p = new kern::Project;
    kern::factory_project(*p);
    kern::name_factory_patterns(*p);
    e->set_project(*p);
    delete p;
    EngineTimer t{&r, now_ns()};
    kern::render_offline(*e, seconds, demo, &EngineTimer::sink, &t);
    delete e;
}

void run_polywerk(Run& r, int blocks) {
    static float L[kBlk], R[kBlk], I[2 * kBlk];
    pf::Synth* s = new pf::Synth(float(kRate));
    pf::Patch p;
    p.osc[0].unison = p.osc[1].unison = 4;
    p.osc[1].level = 0.5f;
    p.osc[1].wave = pf::OW_SAW;
    p.osc[1].pitch = 7.0f;
    p.env[0].r = 0.2f;
    s->setPatch(p);
    static const int kChord[] = {48, 55, 60, 64, 67, 72, 76, 79};
    for (int n : kChord) s->noteOn(n, 100);
    for (int b = 0; b < blocks; b++) {
        const uint64_t t0 = now_ns();
        s->render(L, R, kBlk);
        r.ns.push_back(uint32_t(now_ns() - t0));
        for (int i = 0; i < kBlk; i++) { I[2 * i] = L[i]; I[2 * i + 1] = R[i]; }
        r.out(I, 2 * kBlk);
    }
    delete s;
}

#if KERN_BENCH_SUBWERK
void run_subwerk(Run& r, int blocks) {
    static float L[kBlk], R[kBlk], I[2 * kBlk];
    sf::Synth* s = new sf::Synth(float(kRate));
    sf::Patch p;   // PERFORMANCE.md's heavy case: Duo, noise and feedback on, Analog full
    p.keyMode = sf::KM_DUO;
    p.mixSub = 0.5f;
    p.mixOsc2 = 0.6f;
    p.mixNoise = 0.3f;
    p.mixFeedback = 0.4f;
    p.res = 0.6f;
    p.drive = 0.6f;
    p.drift = 1.0f;
    s->setPatch(p);
    s->seed(1);
    const int every = int(0.05 * kRate) / kBlk;
    int note = 0;
    for (int b = 0; b < blocks; b++) {
        if (b % every == 0) {
            s->noteOn(36 + (note % 24), 0);
            note += 7;
            s->noteOn(36 + (note % 24), 100);
        }
        const uint64_t t0 = now_ns();
        s->render(L, R, kBlk);
        r.ns.push_back(uint32_t(now_ns() - t0));
        for (int i = 0; i < kBlk; i++) { I[2 * i] = L[i]; I[2 * i + 1] = R[i]; }
        r.out(I, 2 * kBlk);
    }
    delete s;
}
#endif

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: kern-bench engine|depth|polywerk|subwerk [len] [reps] [--dump FILE]\n");
        return 2;
    }
    const char* what = argv[1];
    const char* dump = nullptr;
    std::vector<const char*> pos;
    for (int i = 2; i < argc; i++) {
        if (!std::strcmp(argv[i], "--dump") && i + 1 < argc) dump = argv[++i];
        else pos.push_back(argv[i]);
    }
    const double len = pos.size() > 0 ? std::atof(pos[0]) : 0.0;
    const int reps = pos.size() > 1 ? std::atoi(pos[1]) : 3;
    kern::sys::set_flush_denormals();

    double best_mean = 1e30, best_p99 = 0, best_max = 0;
    uint64_t hash = 0;
    bool same = true;
    size_t blocks = 0;
    for (int rep = 0; rep < reps; rep++) {
        Run r;
        if (rep == 0 && dump) r.dump = std::fopen(dump, "wb");
        if (!std::strcmp(what, "engine")) run_engine(r, len > 0 ? len : 30.0, kern::kDemoSet);
        else if (!std::strcmp(what, "depth")) run_engine(r, len > 0 ? len : 30.0, kern::kDemoDepth);
        else if (!std::strcmp(what, "polywerk")) run_polywerk(r, len > 0 ? int(len) : 3000);
#if KERN_BENCH_SUBWERK
        else if (!std::strcmp(what, "subwerk")) run_subwerk(r, len > 0 ? int(len) : 6000);
#endif
        else {
            std::fprintf(stderr, "kern-bench: unknown or not built: %s\n", what);
            return 2;
        }
        if (r.dump) std::fclose(r.dump);
        if (rep == 0) hash = r.hash;
        else same = same && hash == r.hash;
        std::vector<uint32_t> s = r.ns;
        std::sort(s.begin(), s.end());
        double sum = 0;
        for (uint32_t v : s) sum += v;
        const double mean = sum / double(s.size()) / 1000.0;
        if (mean < best_mean) {
            best_mean = mean;
            best_p99 = s[size_t(double(s.size() - 1) * 0.99)] / 1000.0;
            best_max = s.back() / 1000.0;
        }
        blocks = s.size();
    }
    const double budget = 1e6 * kBlk / kRate;
    std::printf("%-8s blocks %zu reps %d  mean %8.2f us (%5.2f%%)  p99 %8.2f us (%5.2f%%)  max %8.2f us  hash %016llx%s\n",
                what, blocks, reps, best_mean, 100.0 * best_mean / budget, best_p99, 100.0 * best_p99 / budget, best_max,
                static_cast<unsigned long long>(hash), same ? "" : "  (REPS DIFFER)");
    return same ? 0 : 1;
}
