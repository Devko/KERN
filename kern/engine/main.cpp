// kern-engine: the audio thread, the surface thread and the storage thread of KERN (02 §3).
//
//   kern-engine [--data DIR] [--factory] [--restarted]
//                                                  live: shared memory, audio device, surface.
//                                                  --restarted: kern-launch restarts the engine
//                                                  after a crash in this session (D7): the newest
//                                                  autosave reopens by itself, and the crashed
//                                                  engine's tempo, pattern, launch quantization,
//                                                  mutes and solos carry over from its last view
//   kern-engine --headless-render SECONDS out.wav [--no-demo | --depth-demo | --heavy]
//                                                  offline: the factory project to a WAV, no
//                                                  device, no surface (how the sound is checked)
//
// DIR is KERN-DATA (02 §8): Projects/<name>/project.kern, autosave/, Trash/, session.cfg
// (engine/storage.hpp). Start-up opens the session's project (--factory: the factory set); a clean
// exit (SIGINT, SIGTERM, or the power key on the Force: status 10) autosaves unsaved edits after the
// audio has stopped.
#include <atomic>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <unistd.h>

#include "../core/factory.hpp"
#include "../core/machines.hpp"
#include "../core/presets.hpp"
#include "../core/projfile.hpp"
#include "../machines/wavetable.hpp"
#include "../machines/werk/polywerk.hpp"
#include "../machines/werk/subwerk.hpp"
#include "../ipc/shm.hpp"
#include "../platform/platform.hpp"
#include "../platform/posix/ready.hpp"
#include "../surface/runtime.hpp"
#include "core_load.hpp"
#include "engine.hpp"
#include "headless.hpp"
#include "render_pool.hpp"
#include "storage.hpp"
#include "../core/settings.hpp"

namespace {

std::atomic<bool> g_quit{false};
std::atomic<bool> g_poweroff{false};   // the power key: exit status 10, kern-launch powers off
std::atomic<bool> g_update_restart{false};   // INSTALL / PREVIOUS: exit status 11, kern-launch swaps the build
void on_signal(int) { g_quit.store(true, std::memory_order_release); }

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
    std::atomic<uint32_t> blocks{0};
    std::atomic<uint32_t> worst_ns{0};
};

// The audio callback: drain both command rings at block start, render, publish ~60x a second.
void audio_cb(void* user, float* out, int out_channels, const float* in, int in_channels, int frames) {
    AudioCtx& c = *static_cast<AudioCtx*>(user);
    if (!c.rt_set) {
        kern::sys::set_flush_denormals();
        c.rt_set = true;
    }
    const uint64_t t0 = kern::sys::now_ns();
    kern::Command cmd;
    while (c.surface_ring->pop(cmd)) c.engine->command(cmd);
    while (c.shm->ui_to_engine.pop(cmd)) c.engine->command(cmd);
    c.engine->set_out_channels(out_channels);   // under 4: CLICK OUT plays as MAIN
    int done = 0;
    while (done < frames) {
        const int n = frames - done < kern::Engine::kBlock ? frames - done : kern::Engine::kBlock;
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
    if (c.engine->publish_due()) {
        c.engine->build_view(*c.view);
        c.shm->engine.write(*c.view);
    }
    // After the publish: building and writing the view is part of this callback's cost (review
    // AU-5); the next view shows it.
    const float load = float(double(kern::sys::now_ns() - t0) * 1e-9 / (double(frames) * double(c.block_seconds)));
    c.engine->set_cpu_load(load);
    const uint64_t dt = kern::sys::now_ns() - t0;
    c.busy_ns.fetch_add(dt, std::memory_order_relaxed);
    c.blocks.fetch_add(uint32_t(frames), std::memory_order_relaxed);
    if (dt > c.worst_ns.load(std::memory_order_relaxed)) c.worst_ns.store(uint32_t(dt > 0xffffffffu ? 0xffffffffu : dt), std::memory_order_relaxed);
}

int usage() {
    std::fprintf(stderr,
                 "usage: kern-engine [--data DIR] [--factory] [--restarted]\n"
                 "       kern-engine --headless-render SECONDS out.wav [--no-demo | --depth-demo | --heavy | --poly-bench]\n"
                 "       kern-engine --fx-bench\n");
    return 2;
}

int headless(double seconds, const char* path, int demo) {
    kern::Engine* e = new kern::Engine;
    e->init(44100.0f);
    kern::Project* p = new kern::Project;
    if (demo == kern::kDemoPoly) {
        kern::project_init(*p);   // the poly bench: an empty project, headless.cpp adds its tracks
    } else {
        kern::factory_project(*p);
        kern::name_factory_patterns(*p);
    }
    e->set_project(*p);
    delete p;
    if (demo == kern::kDemoPoly) {
        // The tables a machine reads while it plays are part of its cost: build them here, not on a thread as live.
        const int bm = kern::bench_machine_from_env();
        if (bm < 0) {
            std::fprintf(stderr, "kern-engine: KERN_BENCH_MACHINE is not a machine name\n");
            delete e;
            return 2;
        }
        const auto id = kern::MachineId(bm);
        if (id == kern::MachineId::Wave || id == kern::MachineId::WavePoly) {
            auto* waves = new kern::mach::WaveLibrary;
            if (waves->reserve(kern::mach::kWaveTables)) {
                waves->want((1u << kern::mach::kWaveTables) - 1u);
                while (waves->step()) {
                }
                kern::mach::set_wave_library(waves);
            }
        }
        if (id == kern::MachineId::PolyWerk) {
            auto* tables = new kern::mach::PolyWerkTables;
            tables->build_all();
            e->set_werk_tables(tables);
        }
    }
    // AU6 bench: KERN_RENDER_CORES 0-3 as the RENDER setting (default 0), helpers pinned like the engine's.
    // On the Force the render thread takes kern-audio's place on core 3 so the numbers are comparable.
    kern::RenderPool pool;
    int setting = 0;
    if (const char* env = std::getenv("KERN_RENDER_CORES")) setting = std::atoi(env);
    setting = setting < 0 ? 0 : (setting > 3 ? 3 : setting);
    {
        static constexpr int kHelpers[4] = {0, 2, 1, 2};
        int cores[2] = {-1, -1};
        int fifo = 0;
#if defined(KERN_TARGET_FORCE)
        cores[0] = 2;
        cores[1] = 1;
        fifo = 79;
#endif
        int spin_us = 250;
        if (const char* env = std::getenv("KERN_RENDER_SPIN_US")) spin_us = std::atoi(env);
        const int n = setting > 0 ? pool.start(kHelpers[setting], cores, fifo, spin_us) : 0;
#if defined(KERN_TARGET_FORCE)
        // After the helpers: they are created from an unpinned thread and move themselves (pool.start waits).
        kern::sys::set_thread_realtime("kern-bench", 80, 3);
#endif
        e->set_render_pool(&pool, setting);
        std::fprintf(stderr, "kern-engine: render: %d helper%s (RENDER %d)\n", n, n == 1 ? "" : "s", setting);
    }
    kern::RenderStats st;
    if (!kern::render_wav(*e, seconds, demo, path, &st)) {
        std::fprintf(stderr, "kern-engine: cannot write %s\n", path);
        pool.stop();
        delete e;
        return 1;
    }
    const double peak_db = st.peak > 0.0f ? 20.0 * std::log10(double(st.peak)) : -999.0;
    const double rms_db = st.rms > 0.0 ? 20.0 * std::log10(st.rms) : -999.0;
    std::printf("rendered %.1f s to %s: peak %.2f dBFS, RMS %.2f dBFS, %s, %llu denormals, cpu mean %.2f%% p50 %.1f%% p99 %.1f%% p99.9 %.1f%% max %.1f%% (this host)\n",
                double(st.frames) / 44100.0, path, peak_db, rms_db, st.finite ? "finite" : "NOT FINITE",
                static_cast<unsigned long long>(st.denormals), 100.0 * st.cpu_mean, 100.0 * st.cpu_p50, 100.0 * st.cpu_p99, 100.0 * st.cpu_p999, 100.0 * st.cpu_max);
    if (demo == kern::kDemoPoly) {
        std::printf("poly: %s, %s tracks, %s voices each, preset %s, inserts %s, pools PolyWerk %d SubWerk %d | sounding voices min %u mean %.1f max %u\n",
                    kern::machine_name(kern::MachineId(kern::bench_machine_from_env())),
                    std::getenv("KERN_BENCH_TRACKS") ? std::getenv("KERN_BENCH_TRACKS") : "4",
                    std::getenv("KERN_BENCH_VOICES") ? std::getenv("KERN_BENCH_VOICES") : "8",
                    std::getenv("KERN_BENCH_PRESET") ? std::getenv("KERN_BENCH_PRESET") : "0",
                    std::getenv("KERN_BENCH_INSERTS") ? std::getenv("KERN_BENCH_INSERTS") : "0",
                    int(kern::mach::PolyWerkPool::kSize), int(kern::mach::SubWerkPool::kSize), st.voices_min, st.voices_mean, st.voices_max);
    }
    {
        const kern::Engine::RenderStats rs = e->take_render_stats();
        std::printf("render: %llu blocks, %llu shared, %llu with shared group inserts, jobs max %u; lane jobs %llu / %llu / %llu, lane busy %.0f / %.0f / %.0f ms; audio waited %llu us, helper sleeps %llu\n",
                    static_cast<unsigned long long>(rs.blocks), static_cast<unsigned long long>(rs.shared),
                    static_cast<unsigned long long>(rs.groups_shared), rs.jobs_max,
                    static_cast<unsigned long long>(pool.lane_stats(0).jobs), static_cast<unsigned long long>(pool.lane_stats(1).jobs),
                    static_cast<unsigned long long>(pool.lane_stats(2).jobs), double(pool.lane_stats(0).busy_ns) * 1e-6,
                    double(pool.lane_stats(1).busy_ns) * 1e-6, double(pool.lane_stats(2).busy_ns) * 1e-6,
                    static_cast<unsigned long long>(pool.wait_ns() / 1000u), static_cast<unsigned long long>(pool.sleeps()));
    }
    pool.stop();
    delete e;
    return st.finite ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    const char* data = nullptr;
    bool factory = false;
    bool restarted = false;
    int demo = kern::kDemoSet;
    double render_s = -1.0;
    const char* render_path = nullptr;
    for (int i = 1; i < argc; i++) {
        if (!std::strcmp(argv[i], "--data") && i + 1 < argc) data = argv[++i];
        else if (!std::strcmp(argv[i], "--factory")) factory = true;
        else if (!std::strcmp(argv[i], "--restarted")) restarted = true;
        else if (!std::strcmp(argv[i], "--no-demo")) demo = kern::kDemoNone;
        else if (!std::strcmp(argv[i], "--depth-demo")) demo = kern::kDemoDepth;
        else if (!std::strcmp(argv[i], "--heavy")) demo = kern::kDemoHeavy;
        else if (!std::strcmp(argv[i], "--poly-bench")) demo = kern::kDemoPoly;
        else if (!std::strcmp(argv[i], "--fx-bench")) return kern::fx_bench();
        else if (!std::strcmp(argv[i], "--headless-render") && i + 2 < argc) {
            render_s = std::atof(argv[++i]);
            render_path = argv[++i];
        } else {
            return usage();
        }
    }
    if (render_path != nullptr) return render_s > 0.0 ? headless(render_s, render_path, demo) : usage();

    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);
    kern::sys::lock_memory();

    char data_dir[400];
    if (data != nullptr) std::snprintf(data_dir, sizeof data_dir, "%s", data);
    else std::snprintf(data_dir, sizeof data_dir, "%s/.kern", std::getenv("HOME") ? std::getenv("HOME") : ".");

    kern::Engine* engine = new kern::Engine;
    engine->init(44100.0f);
    // POLYWERK's 30 built-in wavetables (13.7 MiB, docs/concept/12 section 3.7) build on a thread of
    // their own while the set loads; a track that wants one before it is there plays Classic. Never
    // freed: the engine reads them until the process ends. Every way out of main stops and joins the
    // build (between two tables), so it never runs into exit's teardown (review MS-8).
    struct TableBuild {
        std::atomic<bool> stop{false};
        std::thread th;
        ~TableBuild() {
            stop.store(true, std::memory_order_relaxed);
            if (th.joinable()) th.join();
        }
    } table_build;
    {
        // The WAVE pair's 16 tables (2.5 MiB, machines/wavetable.hpp) first, one piece at a time, then
        // POLYWERK's. Until a table is in, a WAVE voice plays its sub alone (va.cpp render_wave).
        auto* waves = new kern::mach::WaveLibrary;
        if (waves->reserve(kern::mach::kWaveTables)) {
            waves->want((1u << kern::mach::kWaveTables) - 1u);
            kern::mach::set_wave_library(waves);
        } else {
            std::fprintf(stderr, "kern-engine: no memory for the WAVE tables\n");
            waves = nullptr;
        }
        auto* werk_tables = new kern::mach::PolyWerkTables;
        engine->set_werk_tables(werk_tables);
        table_build.th = std::thread([waves, werk_tables, &table_build] {
            while (waves && !table_build.stop.load(std::memory_order_relaxed) && waves->step()) {
            }
            werk_tables->build_all(&table_build.stop);
        });
    }
    kern::Storage storage;
    storage.init(data_dir);
    storage.set_factory_samples(true);   // KERN Factory/ in Samples/, once, on the storage thread

    // The project: the session's (storage.hpp: its file, or the exit autosave after a clean exit
    // with unsaved edits; recovery offered after a cut), else the factory set.
    // D7: after a crash the dead engine's segment is still there; its last view says how the set
    // stood. Read before shm_create() replaces it.
    kern::EngineView* prev = nullptr;
    if (restarted) {
        prev = new kern::EngineView{};
        if (!kern::shm_read_previous(*prev)) {
            delete prev;
            prev = nullptr;
        }
    }
    storage.startup(*engine, factory, restarted);
    if (restarted) engine->restart_after_crash(prev, storage.restart_autosave());
    delete prev;

    kern::ShmLayout* shm = kern::shm_create();
    if (shm == nullptr) {
        std::fprintf(stderr, "kern-engine: cannot create shared memory\n");
        return 1;
    }
    shm->header.engine_pid = uint32_t(getpid());
    {   // The machines, once, for kern-ui's names and browser (ipc/catalog.hpp, 14 MR5).
        auto* catalog = new kern::MachineCatalog;
        kern::machine_catalog(*catalog);
        kern::machine_catalog_presets(*catalog);   // which machines have presets (14 MR6)
        shm->catalog.write(*catalog);
        delete catalog;
        auto* index = new kern::PresetIndex;      // the search's factory presets (14 §7)
        if (!kern::preset_index_build(*index)) std::fprintf(stderr, "kern-engine: preset index full at %d\n", kern::kPresetIndexMax);
        shm->preset_index.write(*index);
        delete index;
    }
    auto* surface_ring = new kern::SpscRing<kern::Command, 1024>;
    engine->set_surface_view(&shm->surface);

    AudioCtx ctx{};
    ctx.engine = engine;
    ctx.shm = shm;
    ctx.surface_ring = surface_ring;
    ctx.view = new kern::EngineView{};
    ctx.block_seconds = 1.0f / 44100.0f;
    // A first view before audio starts, so the UI has something to draw at once.
    engine->build_view(*ctx.view);
    shm->engine.write(*ctx.view);

    // AU6 (docs/concept/49-render-workers.md): render helpers for the tracks' jobs, before the audio
    // thread starts. The RENDER setting (or KERN_RENDER_CORES, 0-3, which wins): 0 the audio thread
    // alone, 1 AUTO (two helpers join while the set is heavy), 2 and 3 (one or two helpers always).
    // On the Force the helpers are pinned to cores 2 and 1 at FIFO 79, beside kern-audio on core 3.
    kern::RenderPool render_pool;
    int render_setting = storage.rig(kern::Engine::kRigRender);
    if (const char* env = std::getenv("KERN_RENDER_CORES")) {
        const int v = std::atoi(env);
        if (v >= 0 && v <= 3) render_setting = v;
    }
    {
        static constexpr int kHelpers[4] = {0, 2, 1, 2};
        int cores[2] = {-1, -1};
        int fifo = 0;
#if defined(KERN_TARGET_FORCE)
        cores[0] = 2;
        cores[1] = 1;
        fifo = 79;
#endif
        int spin_us = 250;
        if (const char* env = std::getenv("KERN_RENDER_SPIN_US")) spin_us = std::atoi(env);
        const int n = render_setting > 0 ? render_pool.start(kHelpers[render_setting], cores, fifo, spin_us) : 0;
        engine->set_render_pool(&render_pool, render_setting);
        std::fprintf(stderr, "kern-engine: render: %d helper%s (RENDER %d%s)\n", n, n == 1 ? "" : "s", render_setting,
                     render_setting == 1 ? ", AUTO" : "");
    }

    kern::AudioDevice* dev = kern::make_audio_device();
    ctx.device = dev;
    kern::AudioConfig cfg;
    // SETTINGS (docs/concept/23-settings.md): INPUT and BUFFER as session.cfg has them; the
    // environment (KERN_AUDIO_INPUT, KERN_ALSA_PERIOD/PERIODS) still wins in the backend.
    cfg.in_channels = storage.rig(kern::Engine::kRigInput) ? 2 : 0;   // inputs 1/2 for RESAMPLE's INPUT
    {
        const int b = storage.rig(kern::Engine::kRigBuffer);
        if (b >= 0 && b < kern::settings::kBuffers) {
            cfg.period = kern::settings::kBufferPeriod[b];
            cfg.periods = kern::settings::kBufferPeriods[b];
        }
    }
    if (!dev->open(cfg)) std::fprintf(stderr, "kern-engine: audio device did not open, running silent\n");
    engine->set_running_audio(dev->config().in_channels > 0,
                              kern::settings::buffer_index(dev->config().period, dev->config().periods),
                              uint32_t(dev->config().period) * uint32_t(dev->config().periods));
    ctx.block_seconds = 1.0f / float(dev->config().rate);
    // The DMA's period interrupt beside kern-audio on its isolated core, above every KERN thread
    // (platform.hpp): on core 0 a busy panel delayed it into clicks no xrun counter saw.
    kern::sys::tune_audio_irqs(3, 85);
    const bool audio_started = dev->start(audio_cb, &ctx);
    if (!audio_started) std::fprintf(stderr, "kern-engine: audio did not start\n");
    if (audio_started) kern::publish_process_ready();
    std::fprintf(stderr, "kern-engine: audio %s, %d Hz, %d-frame period\n", dev->name(), dev->config().rate,
                 dev->config().period);

    std::thread storage_thread([&] { storage.run(*engine, g_quit); });   // ordinary priority: files
    kern::usb_storage_start(data_dir);   // SM16: sticks on the host ports mount read-only under Samples/USB

    // The surface thread outlives g_quit by the exit's Note Offs (SM10): main asks the audio thread for
    // them, and only then lets the surface thread go, so it sends them on its way out.
    std::atomic<bool> surface_quit{false};
    std::thread surface_thread([&] {
        kern::sys::set_thread_realtime("kern-surface", 70, 0);
        kern::SurfacePort* port = kern::make_surface_port();
        if (port != nullptr && !port->open()) std::fprintf(stderr, "kern-engine: surface port did not open\n");
        kern::SurfaceRuntime* rt = kern::make_surface_runtime();
        // USB MIDI out (the MIDI machine's USB port): devices are looked for from the surface loop.
        kern::MidiOutPort* usb_midi = kern::make_usb_midi_out();
        kern::SurfaceLinks links{port, surface_ring, &shm->engine, &shm->surface, &shm->surface_out, &shm->ui_controls,
                                 &engine->midi_out, usb_midi};
        rt->run(links, surface_quit);
        delete rt;
        delete usb_midi;
        delete port;
    });

    kern::sys::watch_power_key(g_quit, g_poweroff);
    uint32_t resets_seen = 0;
    // The per-core line (AU6): every KERN_CPU_LOG seconds (default 10 with helpers running, else off).
    int cpu_log_s = render_pool.helpers() > 0 ? 10 : 0;
    if (const char* env = std::getenv("KERN_CPU_LOG")) cpu_log_s = std::atoi(env);
    kern::CoreLoad core_load;
    float core_pct[kern::CoreLoad::kMaxCores] = {};
    uint64_t cpu_log_next = kern::sys::now_ns() + uint64_t(cpu_log_s > 0 ? cpu_log_s : 1) * 1000000000ull;
    uint64_t cpu_log_last = kern::sys::now_ns(), lane_busy_last[kern::RenderPool::kLanes] = {};
    if (cpu_log_s > 0) core_load.sample(core_pct);   // the baseline
    while (!g_quit.load(std::memory_order_acquire)) {
        usleep(16000);
        if (engine->update_restart_requested()) {   // the card updater's request is written: autosave on the way out, then swap
            std::fprintf(stderr, "kern-engine: restarting for a card update\n");
            g_update_restart.store(true, std::memory_order_release);
            g_quit.store(true, std::memory_order_release);
            break;
        }
        engine->analyse_viz();   // the visualizer (UI24): the master's spectrum for the next view
        if (cpu_log_s > 0 && kern::sys::now_ns() >= cpu_log_next) {
            const uint64_t now = kern::sys::now_ns();
            const double wall = double(now - cpu_log_last);
            const int nc = core_load.sample(core_pct);
            char cores[96] = "";
            for (int i = 0, at = 0; i < nc && at < int(sizeof cores) - 12; i++) at += std::snprintf(cores + at, sizeof cores - size_t(at), "%sc%d %.0f%%", i ? " " : "", i, double(core_pct[i]));
            const uint64_t busy = ctx.busy_ns.exchange(0, std::memory_order_relaxed);
            const uint32_t worst = ctx.worst_ns.exchange(0, std::memory_order_relaxed);
            ctx.blocks.store(0, std::memory_order_relaxed);
            const kern::Engine::RenderStats rs = engine->take_render_stats();
            char lanes[96] = "";
            for (int l = 0, at = 0; l <= render_pool.helpers() && at < int(sizeof lanes) - 16; l++) {
                const uint64_t b = render_pool.lane_stats(l).busy_ns;
                at += std::snprintf(lanes + at, sizeof lanes - size_t(at), "%sL%d %.0f%%", l ? " " : "", l, 100.0 * double(b - lane_busy_last[l]) / wall);
                lane_busy_last[l] = b;
            }
            std::fprintf(stderr,
                         "kern-engine: cores %s | audio callback %.0f%% of a core, worst %u us | render: %llu blocks, shared %llu, jobs max %u, "
                         "jobs per block mean %.0f us max %.0f us | job time per lane %s | audio waited %llu us total, helper sleeps %llu\n",
                         cores, 100.0 * double(busy) / wall, worst / 1000u, static_cast<unsigned long long>(rs.blocks),
                         static_cast<unsigned long long>(rs.shared), rs.jobs_max,
                         rs.blocks ? double(rs.job_ns_sum) / double(rs.blocks) * 1e-3 : 0.0, double(rs.job_ns_max) * 1e-3, lanes,
                         static_cast<unsigned long long>(render_pool.wait_ns() / 1000u), static_cast<unsigned long long>(render_pool.sleeps()));
            cpu_log_last = now;
            cpu_log_next = now + uint64_t(cpu_log_s) * 1000000000ull;
        }
        // AU-1b: the audio thread reset a module after a NaN; it may not write the log itself.
        const uint32_t resets = engine->audio_resets();
        if (resets != resets_seen) {
            char what[32];
            engine->audio_reset_name(what, sizeof what);
            std::fprintf(stderr, "kern-engine: audio reset after a NaN: %s (%u so far)\n", what, resets);
            resets_seen = resets;
        }
    }

    // SM10: every note a MIDI track holds ends before the MIDI ports close (the audio thread does it
    // at its next block; 100 ms is far more than a block, and covers an audio device that never ran).
    if (!engine->midi_exit_request(100)) std::fprintf(stderr, "kern-engine: MIDI exit Note Offs not sent (audio not running)\n");
    surface_quit.store(true, std::memory_order_release);
    surface_thread.join();
    storage_thread.join();
    kern::usb_storage_stop();   // no mount may be left on the card
    dev->stop();
    render_pool.stop();   // AU6: the audio thread is gone, the helpers have nothing to wait for
    kern::sys::restore_audio_irqs();
    // The audio thread is stopped: the project is ours to read. Unsaved edits go to an autosave,
    // and session.cfg records the clean exit.
    storage.shutdown(*engine);
    delete dev;
    delete ctx.view;
    delete surface_ring;
    delete engine;
    return g_poweroff.load(std::memory_order_acquire) ? 10 : g_update_restart.load(std::memory_order_acquire) ? 11 : 0;
}
