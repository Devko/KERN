// KERN: offline rendering, no audio device, no surface. `kern-engine --headless-render S out.wav`
// renders the loaded project; with the demo script it also performs a short set on the factory
// project (pattern queue, scenes on the crossfader, XY, beat repeat, fill), which is how the
// sound is listened to and checked in the cloud.
#pragma once
#include <cstdint>

namespace kern {

class Engine;

struct RenderStats {
    uint64_t frames = 0;
    float peak = 0.0f;          // linear, both channels
    double rms = 0.0;           // linear, both channels
    bool finite = true;         // no NaN or inf anywhere in the output
    uint64_t denormals = 0;     // output samples below 1e-30 but not 0
    double cpu_mean = 0.0;      // render time / real time
    double cpu_max = 0.0;       // worst block
    double cpu_p50 = 0.0, cpu_p99 = 0.0, cpu_p999 = 0.0;   // percentiles of the blocks' render time (2 us bins)
    uint32_t voices_min = 0, voices_max = 0;   // kDemoPoly: sounding voices (Engine::poly_voices) after the warm-up
    double voices_mean = 0.0;
};

// Calls `out` (may be null) with each rendered interleaved block. The demo script needs the
// factory project loaded.
using BlockSink = void (*)(void* user, const float* stereo, int frames);
// demo: 0 none, 1 the factory set (kDemoSet), 2 the performance-depth set (kDemoDepth): the same
// project played from a chain, with trig conditions, retrigs, micro-timing, FILL and the ARP set
// up the way a player would from the panel.
// kDemoHeavy (AU6, the render workers' bench): the factory set's performance on top of N more tracks
// (KERN_BENCH_TRACKS, 8 to 64, default 24) each holding a chord on a heavy machine, with inserts, group
// buses and a plate on RETURN B, so the tracks' jobs add up to something the helpers can share.
// kDemoPoly (the poly bench, docs/concept/56-poly-bench.md): an empty project, N tracks of one machine, each
// holding V notes, retriggered every bar with the release tails overlapping, the voice budget lifted. Env:
// KERN_BENCH_MACHINE (name, default "VA POLY"), KERN_BENCH_TRACKS (0-64, default 4), KERN_BENCH_VOICES (1-8,
// default 8), KERN_BENCH_PRESET (POLYWERK/SUBWERK: a factory preset index, -1 a different one per track),
// KERN_BENCH_INSERTS (0-2 inserts per track), KERN_BENCH_SUSTAIN (default 1: every SUSTAIN knob at full, so the voices
// hold while the gate does), KERN_BENCH_WARMUP (s skipped before the statistics, default 1).
enum : int { kDemoNone = 0, kDemoSet = 1, kDemoDepth = 2, kDemoHeavy = 3, kDemoPoly = 4 };
RenderStats render_offline(Engine& e, double seconds, int demo, BlockSink sink, void* user);
// kDemoPoly: the machine KERN_BENCH_MACHINE names, -1 if unknown (also a plain id). The engine's main sets the
// project up with this before the render (an empty one, then poly_setup runs inside render_offline).
int bench_machine_from_env();

// `kern-engine --fx-bench` (engine/fx_bench.cpp, docs/concept/58-fx-budget.md): every effect type's cost per block, no audio.
int fx_bench();

// Renders to a 16-bit stereo WAV (TPDF dither). False if the file cannot be written.
bool render_wav(Engine& e, double seconds, int demo, const char* path, RenderStats* stats);

}  // namespace kern
