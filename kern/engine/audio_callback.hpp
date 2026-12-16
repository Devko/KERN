#pragma once
#include "../platform/platform.hpp"
#include "engine.hpp"

namespace kern {

// Snapshot both queues before dispatch. Include every pending note release and panic,
// but never chase a producer that keeps refilling a ring during the callback.
template<class Consume>
uint32_t dispatch_queued(SpscRing<Command, 1024>& surface, SpscRing<Command, 1024>& ui, Consume consume) {
    const uint32_t ns = surface.size(), nu = ui.size();
    Command cmd;
    for (uint32_t i = 0; i < ns && surface.pop(cmd); ++i) consume(cmd);
    for (uint32_t i = 0; i < nu && ui.pop(cmd); ++i) consume(cmd);
    return ns + nu;
}

struct CallbackPhases {
    struct Peaks { uint32_t commands, dispatch_ns, publish_ns, wait_ns, late; };
    std::atomic<uint32_t> commands{0}, dispatch_ns{0}, publish_ns{0}, wait_ns{0}, late{0};

    // Main thread only. Each peak has one writer on the audio thread.
    Peaks take() {
        return {commands.exchange(0), dispatch_ns.exchange(0), publish_ns.exchange(0),
                wait_ns.exchange(0), late.exchange(0)};
    }
};

struct AudioCtx {
    kern::Engine* engine;
    kern::ShmLayout* shm;
    kern::SpscRing<kern::Command, 1024>* surface_ring;
    kern::AudioDevice* device;
    kern::EngineView* view;          // scratch, built here and copied into the seqlock
    float stereo[2 * kern::Engine::kBlock];
    float in_stereo[2 * kern::Engine::kBlock];   // the input's block for the engine (RESAMPLE)
    float block_seconds;
    bool rt_set;
    // AU6: what the audio callback cost, for the log's per-core line (main thread reads and resets).
    std::atomic<uint64_t> busy_ns{0};
    RenderPool* profile_pool = nullptr;  // configured before start, null disables the phase clocks
    CallbackPhases phases;
    std::atomic<uint32_t> worst_ns{0};
};

void audio_cb(void* user, float* out, int out_channels, const float* in, int in_channels, int frames);

}  // namespace kern
