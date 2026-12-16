#include "audio_callback.hpp"

namespace kern {

static void peak(std::atomic<uint32_t>& counter, uint64_t value) {
    if (value > counter.load(std::memory_order_relaxed))
        counter.store(uint32_t(value > UINT32_MAX ? UINT32_MAX : value), std::memory_order_relaxed);
}

// The audio callback: drain both command rings at block start, render, publish ~60x a second.
void audio_cb(void* user, float* out, int out_channels, const float* in, int in_channels, int frames) {
    AudioCtx& c = *static_cast<AudioCtx*>(user);
    if (!c.rt_set) {
        sys::set_flush_denormals();
        c.rt_set = true;
    }
    const uint64_t t0 = sys::now_ns();
    const auto* pool = c.profile_pool;
    const uint64_t waited = pool ? pool->wait_ns() : 0;
    const uint32_t count = dispatch_queued(*c.surface_ring, c.shm->ui_to_engine,
                                           [&](const Command& cmd) { c.engine->command(cmd); });
    const uint64_t dispatched = pool ? sys::now_ns() : 0;
    c.engine->set_out_channels(out_channels);   // under 4: CLICK OUT plays as MAIN
    int done = 0;
    while (done < frames) {
        const int n = frames - done < Engine::kBlock ? frames - done : Engine::kBlock;
        if (in != nullptr && in_channels > 0) {   // inputs 1/2 (a mono device: on both sides)
            const int r = in_channels > 1 ? 1 : 0;
            for (int i = 0; i < n; i++) {
                const float* s = in + size_t(done + i) * size_t(in_channels);
                c.in_stereo[2 * i] = s[0];
                c.in_stereo[2 * i + 1] = s[r];
            }
            c.engine->set_input(c.in_stereo);
        } else {
            c.engine->set_input(nullptr);
        }
        c.engine->render(c.stereo, n);
        const float* cue = c.engine->cue_block();   // the click for the cue pair, and any cue mix (AU9)
        const bool cue_solo = cue != nullptr && c.engine->cue_solo();   // a track is cued: the pair carries it alone
        const int cue_ch = 2 * (out_channels >= 4 ? c.engine->cue_pair() : 1);   // CUE OUT: 3/4 (2) or 1/2 (0)
        for (int i = 0; i < n; i++) {
            float* o = out + size_t(done + i) * size_t(out_channels);
            o[0] = c.stereo[2 * i];
            if (out_channels > 1) o[1] = c.stereo[2 * i + 1];
            for (int ch = 2; ch < out_channels; ch++) o[ch] = c.stereo[2 * i + (ch & 1)];   // mix outs = main
            if (cue && out_channels >= 4) {   // the cue pair: main + the click, or the cue mix alone
                for (int k = 0; k < 2; k++) {
                    float v = cue_solo ? cue[2 * i + k] : c.stereo[2 * i + k] + cue[2 * i + k];
                    v = v < -1.0f ? -1.0f : (v > 1.0f ? 1.0f : v);
                    o[cue_ch + k] = v;
                }
            }
        }
        done += n;
    }
    c.shm->header.heartbeat.fetch_add(1, std::memory_order_release);
    c.engine->set_xruns(c.device->xruns());
    uint64_t publishing = 0;
    if (c.engine->publish_due()) {
        if (pool) publishing = sys::now_ns();
        c.engine->build_view(*c.view);
        c.shm->engine.write(*c.view);
    }
    // After the publish: building and writing the view is part of this callback's cost (review
    // AU-5); the next view shows it.
    const uint64_t end = sys::now_ns();
    const uint64_t dt = end - t0;
    const double budget = double(frames) * double(c.block_seconds) * 1e9;
    c.engine->set_cpu_load(float(double(dt) / budget));
    c.busy_ns.fetch_add(dt, std::memory_order_relaxed);
    peak(c.worst_ns, dt);
    if (pool) {
        peak(c.phases.commands, count);
        peak(c.phases.dispatch_ns, dispatched - t0);
        if (publishing) peak(c.phases.publish_ns, end - publishing);
        peak(c.phases.wait_ns, pool->wait_ns() - waited);
        if (double(dt) > budget) c.phases.late.fetch_add(1, std::memory_order_relaxed);
    }
}

}  // namespace kern
