#include "headless.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <time.h>

#include "engine.hpp"

namespace kern {

namespace {

Command cmd(Cmd type, int a = 0, float f = 0.0f, int32_t b = 0, int track = 0) {
    Command c{};
    c.type = type;
    c.track = uint8_t(track);
    c.a = int16_t(a);
    c.b = b;
    c.f = f;
    return c;
}

float ramp(double x, double x0, double x1, float y0, float y1) {
    if (x <= x0) return y0;
    if (x >= x1) return y1;
    return y0 + float((x - x0) / (x1 - x0)) * (y1 - y0);
}

// The demo set, by song position in bars (124 BPM: 31 bars a minute). Patterns: A1 bars 0-7,
// A2 8-11, A3 12-15, A4 16-23, A1 again from 24.
struct Demo {
    int next = 0;
    float xf = -1.0f;
    bool xy = false;
    void step(Engine& e, double bars) {
        struct At { double bar; Command c; };
        static const At kScript[] = {
            {7.0, cmd(Cmd::QueuePattern, 1)},
            {10.0, cmd(Cmd::QueuePattern, 2)},
            {14.0, cmd(Cmd::QueuePattern, 3)},
            {15.5, cmd(Cmd::BeatRepeat, 16)},
            {15.75, cmd(Cmd::BeatRepeat, 32)},
            {16.0, cmd(Cmd::BeatRepeat, 0)},
            {21.0, cmd(Cmd::Fill, 1)},
            {22.0, cmd(Cmd::Fill, 0)},
            {23.0, cmd(Cmd::QueuePattern, 0)},
        };
        constexpr int n = int(sizeof kScript / sizeof kScript[0]);
        while (next < n && bars >= kScript[next].bar) e.command(kScript[next++].c);
        // Scenes: into the wash over the break, back for the build; again near the end.
        float x = 0.0f;
        if (bars < 11.0) x = ramp(bars, 9.0, 10.5, 0.0f, 0.7f);
        else if (bars < 13.0) x = ramp(bars, 11.0, 12.0, 0.7f, 0.0f);
        else if (bars < 30.0) x = ramp(bars, 27.0, 29.0, 0.0f, 1.0f);
        else x = ramp(bars, 30.0, 30.75, 1.0f, 0.0f);
        if (x != xf) {
            xf = x;
            e.command(cmd(Cmd::Crossfader, 0, x));
        }
        // XY over the last two bars of the build: a rising high-pass and a delay throw.
        const bool on = bars >= 14.0 && bars < 16.0;
        if (on) {
            const float u = float((bars - 14.0) / 2.0);
            e.command(cmd(Cmd::XyFx, 1, 0.5f + 0.36f * u, int32_t(450.0f * u)));
        } else if (xy) {
            e.command(cmd(Cmd::XyFx, 0, 0.5f, 0));
        }
        xy = on;
    }
};

// The performance-depth set (03 §3), 31 bars at 124 BPM: the factory patterns played from a chain
// (GROOVE x4, BREAK, GROOVE x2, BUILD, DROP x4, BREAK, GROOVE x2, BUILD, DROP x6, BREAK, GROOVE x3),
// dressed live with conditions (a pickup kick every fourth GROOVE, hat rolls every second, FILL
// trigs in the DROP), retrigs (the BUILD's snare roll speeding up, perc stutters), micro-timing (a
// laid-back clap, pushed hats), FILL held into the drops, and the lead's ARP over the middle GROOVEs.
struct DepthDemo {
    int next = 0;
    float xf = -1.0f;
    static Command field(int t, int pat_step, StepField f, int v) {
        Command c = cmd(Cmd::SetStepField, v, 0.0f, 0, t);
        c.step = uint8_t(pat_step);
        c.param = int16_t(f);
        return c;
    }
    static Command on(int t, int s) {
        Command c = cmd(Cmd::SetStep, 1, 0.0f, 0, t);
        c.step = uint8_t(s);
        return c;
    }
    static Command arp(Cmd type, int t, ArpField f, int v) {
        Command c = cmd(type, v, 0.0f, 0, t);
        c.param = int16_t(f);
        return c;
    }
    // Step edits go to the pattern being edited: switch to it, edit, come back.
    static void edit(Engine& e, int pattern, const Command* cs, int n) {
        e.command(cmd(Cmd::SwitchPattern, pattern));
        for (int i = 0; i < n; i++) e.command(cs[i]);
    }
    void setup(Engine& e) {
        // Factory tracks: 0 kick, 1 clap, 2 hat, 3 open hat, 4 bass, 5 chords, 6 lead, 7 perc.
        using F = StepField;
        const Command groove[] = {
            on(0, 14), field(0, 14, F::Velocity, 92), field(0, 14, F::Cond, 15),   // pickup kick 4:4
            field(2, 14, F::RetrigCount, 3), field(2, 14, F::RetrigRate, 2), field(2, 14, F::RetrigRamp, 1),
            field(2, 14, F::Cond, 8),                                               // hat roll 2:2
            field(1, 12, F::Micro, 3),                                              // the clap sits back
            field(7, 13, F::RetrigCount, 3), field(7, 13, F::RetrigRate, 1), field(7, 13, F::Cond, 7),
            field(1, 15, F::Cond, 6),                                               // ghost clap: not the first pass
        };
        edit(e, 0, groove, int(sizeof groove / sizeof groove[0]));
        const Command build[] = {
            field(1, 24, F::RetrigCount, 2), field(1, 25, F::RetrigCount, 2),
            field(1, 26, F::RetrigCount, 3), field(1, 26, F::RetrigRate, 1),
            field(1, 27, F::RetrigCount, 3), field(1, 27, F::RetrigRate, 1),
            field(1, 28, F::RetrigCount, 3), field(1, 28, F::RetrigRate, 2), field(1, 28, F::RetrigRamp, 1),
            field(1, 29, F::RetrigCount, 4), field(1, 29, F::RetrigRate, 3), field(1, 29, F::RetrigRamp, 1),
            field(1, 30, F::RetrigCount, 4), field(1, 30, F::RetrigRate, 4), field(1, 30, F::RetrigRamp, 1),
            field(1, 31, F::RetrigCount, 6), field(1, 31, F::RetrigRate, 4), field(1, 31, F::RetrigRamp, 1),
            field(0, 30, F::Micro, -4),
        };
        edit(e, 2, build, int(sizeof build / sizeof build[0]));
        const Command drop[] = {
            field(2, 1, F::Micro, -3), field(2, 5, F::Micro, -3), field(2, 9, F::Micro, -3), field(2, 13, F::Micro, -3),
            field(7, 14, F::RetrigCount, 4), field(7, 14, F::RetrigRate, 2), field(7, 14, F::RetrigRamp, 2),
            field(7, 14, F::Cond, 9),                                               // perc stutter 1:3
            on(0, 15), field(0, 15, F::Velocity, 100), field(0, 15, F::Cond, 1),    // FILL kick
            on(1, 14), field(1, 14, F::Velocity, 96), field(1, 14, F::Cond, 1),     // FILL claps, rolling
            field(1, 14, F::RetrigCount, 4), field(1, 14, F::RetrigRate, 2), field(1, 14, F::RetrigRamp, 1),
            on(1, 15), field(1, 15, F::Velocity, 110), field(1, 15, F::Cond, 1),
            field(1, 15, F::RetrigCount, 3), field(1, 15, F::RetrigRate, 1),
            field(0, 12, F::Cond, 2),                                               // NOT FILL: the kick drops out
        };
        edit(e, 3, drop, int(sizeof drop / sizeof drop[0]));
        e.command(cmd(Cmd::SwitchPattern, 0));
        // The lead's arp: up-down over two octaves at 1/16, short notes.
        e.command(arp(Cmd::SetArpField, 6, ArpField::Mode, 2));
        e.command(arp(Cmd::SetArpField, 6, ArpField::Rate, 3));
        e.command(arp(Cmd::SetArpField, 6, ArpField::Octaves, 2));
        e.command(arp(Cmd::SetArpField, 6, ArpField::Gate, 35));
        // The song.
        static constexpr uint8_t kSong[] = {0, 0, 0, 0, 1, 0, 0, 2, 3, 3, 3, 3, 1, 0, 0, 2, 3, 3, 3, 3, 3, 3, 1, 0, 0, 0};
        e.command(cmd(Cmd::ChainClear));
        for (uint8_t p : kSong) e.command(cmd(Cmd::ChainAppend, p));
        e.command(cmd(Cmd::ChainEnable, 1));
    }
    // Bars: GROOVE 0-3, BREAK 4-5, GROOVE 6-7, BUILD 8-9, DROP 10-13, BREAK 14-15, GROOVE 16-17,
    // BUILD 18-19, DROP 20-25, BREAK 26-27, GROOVE 28-30.
    void step(Engine& e, double bars) {
        struct At { double bar; Command c; };
        static const At kScript[] = {
            {9.75, cmd(Cmd::Fill, 1)},   {10.0, cmd(Cmd::Fill, 0)},     // fill into the drop
            {13.0, cmd(Cmd::Fill, 1)},   {14.0, cmd(Cmd::Fill, 0)},     // the drop's last bar: fill
            {15.9, arp(Cmd::ArpToggle, 6, ArpField::Mode, 1)},
            {15.95, cmd(Cmd::NoteOn, 55, 0.0f, 96, 6)}, {15.95, cmd(Cmd::NoteOn, 58, 0.0f, 96, 6)},
            {15.95, cmd(Cmd::NoteOn, 62, 0.0f, 96, 6)},
            {17.75, cmd(Cmd::NoteOff, 55, 0.0f, 0, 6)}, {17.75, cmd(Cmd::NoteOff, 58, 0.0f, 0, 6)},
            {17.75, cmd(Cmd::NoteOff, 62, 0.0f, 0, 6)},
            {18.0, arp(Cmd::ArpToggle, 6, ArpField::Mode, 0)},
            {19.5, cmd(Cmd::BeatRepeat, 16)}, {19.75, cmd(Cmd::BeatRepeat, 32)}, {20.0, cmd(Cmd::BeatRepeat, 0)},
            {24.0, cmd(Cmd::Fill, 1)},   {26.0, cmd(Cmd::Fill, 0)},     // two bars of fill at the peak
        };
        constexpr int n = int(sizeof kScript / sizeof kScript[0]);
        while (next < n && bars >= kScript[next].bar) e.command(kScript[next++].c);
        // Scenes: into the wash over each break, back for the groove.
        float x = 0.0f;
        if (bars < 6.0) x = ramp(bars, 4.0, 5.5, 0.0f, 0.6f);
        else if (bars < 14.0) x = ramp(bars, 6.0, 6.5, 0.6f, 0.0f);
        else if (bars < 16.0) x = ramp(bars, 14.0, 15.5, 0.0f, 0.7f);
        else if (bars < 26.0) x = ramp(bars, 16.0, 16.5, 0.7f, 0.0f);
        else if (bars < 28.0) x = ramp(bars, 26.0, 27.5, 0.0f, 1.0f);
        else x = ramp(bars, 28.0, 28.75, 1.0f, 0.0f);
        if (x != xf) {
            xf = x;
            e.command(cmd(Cmd::Crossfader, 0, x));
        }
    }
};

}  // namespace

// The heavy bench set: banks of tracks beyond the factory's eight, one chord each, heavy machines
// first, inserts on every other track, a group bus with an insert on each eight, RETURN B a plate.
void heavy_setup(Engine& e) {
    int want = 24;
    if (const char* s = std::getenv("KERN_BENCH_TRACKS")) want = std::atoi(s);
    want = want < 8 ? 8 : (want > kMaxTracks ? kMaxTracks : want);
    for (int t = 8; t < want; t += kBankTracks) e.command(cmd(Cmd::AddBank));
    static constexpr MachineId kMachines[] = {MachineId::VaPoly,  MachineId::PolyWerk, MachineId::SubWerk, MachineId::Fm4,
                                              MachineId::Epiano,  MachineId::WavePoly, MachineId::Strings, MachineId::Organ,
                                              MachineId::Acid,    MachineId::Va};
    static constexpr mach::FxType kFx[] = {mach::FxType::chorus, mach::FxType::digital, mach::FxType::drive, mach::FxType::phaser};
    auto fx = [&](int track, int target, int a) {
        Command c = cmd(Cmd::FxSet, a, 0.0f, 0, track);
        c.param = int16_t(target);
        c.step = uint8_t(mach::FxField::type);
        e.command(c);
    };
    for (int t = 8; t < want; t++) {
        const int i = t - 8;
        Command m = cmd(Cmd::SetMachine, int(kMachines[i % 10]), 0.0f, 0, t);
        e.command(m);
        const int root = 40 + (i * 5) % 24;
        const int chord[3] = {root, root + 7, root + 12 + (i % 3) * 4};
        for (int n : chord) e.command(cmd(Cmd::NoteOn, n, 0.0f, 90, t));
        if (i % 2 == 1) fx(t, kFxTgtInsert1, int(kFx[(i / 2) % 4]));
        const int g = 1 + (i / 8) % kGroups;
        Command ga = cmd(Cmd::GroupSet, g, 0.0f, 0, t);
        ga.param = int16_t(kGrpAssign);
        e.command(ga);
    }
    for (int g = 0; g < kGroups && 8 + 8 * g < want; g++) {   // a group's insert: edited through a track of it
        e.command(cmd(Cmd::SelectTrack, 8 + 8 * g));
        fx(8 + 8 * g, kFxTgtGroup1, int(mach::FxType::chorus));
    }
    fx(0, kFxTgtReturnB, int(mach::FxType::plate));
}

RenderStats render_offline(Engine& e, double seconds, int demo, BlockSink sink, void* user) {
    RenderStats st;
    const double rate = 44100.0;
    const uint64_t total = uint64_t(seconds * rate);
    float buf[2 * Engine::kBlock];
    double sum = 0.0, cpu_sum = 0.0;
    uint64_t blocks = 0;
    // KERN_BENCH_REALTIME=1: pace the render to the clock (the Force bench, AU6): the helpers then sleep and
    // wake as they do live, and no core is held for minutes (a spinning FIFO thread starves the kernel's RCU).
    const bool paced = std::getenv("KERN_BENCH_REALTIME") != nullptr;
    const auto pace_t0 = std::chrono::steady_clock::now();
    Demo d;
    DepthDemo dd;
    if (demo == kDemoDepth) dd.setup(e);
    if (demo == kDemoHeavy) heavy_setup(e);
    static uint32_t hist[2048];   // block render times, 2 us bins up to 4 ms (slower ones in the last)
    std::memset(hist, 0, sizeof hist);
    e.command(cmd(Cmd::PlayFromTop));
    const double bar_frames = rate * 240.0 / double(e.project().bpm);
    while (st.frames < total) {
        const int n = int(total - st.frames < uint64_t(Engine::kBlock) ? total - st.frames : Engine::kBlock);
        if (demo == kDemoSet || demo == kDemoHeavy) d.step(e, double(st.frames) / bar_frames);
        else if (demo == kDemoDepth) dd.step(e, double(st.frames) / bar_frames);
        const auto t0 = std::chrono::steady_clock::now();
        e.render(buf, n);
        const auto t1 = std::chrono::steady_clock::now();
        if (paced) {   // one block of real time per block, as the audio thread has it: the cores idle between blocks
            struct timespec at;
            const double due = double(blocks + 1) * double(n) / rate;
            const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::duration<double>(due)).count();
            const auto abs = std::chrono::duration_cast<std::chrono::nanoseconds>(pace_t0.time_since_epoch()).count() + ns;
            at.tv_sec = abs / 1000000000ll;
            at.tv_nsec = abs % 1000000000ll;
            clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &at, nullptr);
        }
        const double load = std::chrono::duration<double>(t1 - t0).count() / (double(n) / rate);
        cpu_sum += load;
        {
            const double us = std::chrono::duration<double>(t1 - t0).count() * 1e6;
            const int bin = int(us * 0.5);
            ++hist[bin < 2047 ? bin : 2047];
        }
        st.cpu_max = load > st.cpu_max ? load : st.cpu_max;
        e.set_cpu_load(float(load));
        blocks++;
        for (int i = 0; i < 2 * n; i++) {
            const float s = buf[i];
            if (!std::isfinite(s)) st.finite = false;
            const float a = std::fabs(s);
            if (a > st.peak) st.peak = a;
            if (a != 0.0f && a < 1e-30f) st.denormals++;
            sum += double(s) * double(s);
        }
        if (sink) sink(user, buf, n);
        st.frames += uint64_t(n);
    }
    st.rms = st.frames ? std::sqrt(sum / double(2 * st.frames)) : 0.0;
    st.cpu_mean = blocks ? cpu_sum / double(blocks) : 0.0;
    auto pct = [&](double q) {   // the bin's upper edge, as a share of a block's real time
        const uint64_t want = uint64_t(q * double(blocks > 0 ? blocks - 1 : 0)) + 1;
        uint64_t acc = 0;
        for (int i = 0; i < 2048; i++)
            if ((acc += hist[i]) >= want) return double(i + 1) * 2e-6 / (double(Engine::kBlock) / rate);
        return 4e-3 / (double(Engine::kBlock) / rate);
    };
    st.cpu_p50 = pct(0.5);
    st.cpu_p99 = pct(0.99);
    st.cpu_p999 = pct(0.999);
    return st;
}

namespace {

struct WavOut {
    FILE* f;
    uint32_t rng = 0x12345678u;
    uint64_t frames = 0;
    float dither() {
        rng = rng * 1664525u + 1013904223u;
        const float a = float(rng >> 8) * (1.0f / 16777216.0f);
        rng = rng * 1664525u + 1013904223u;
        const float b = float(rng >> 8) * (1.0f / 16777216.0f);
        return a - b;   // TPDF, +-1 LSB
    }
};

void put_le(FILE* f, uint32_t v, int bytes) {
    for (int i = 0; i < bytes; i++) std::fputc(int((v >> (8 * i)) & 0xFF), f);
}

void wav_header(FILE* f, uint32_t frames) {
    const uint32_t data = frames * 4u;
    std::fwrite("RIFF", 1, 4, f);
    put_le(f, 36u + data, 4);
    std::fwrite("WAVEfmt ", 1, 8, f);
    put_le(f, 16, 4);
    put_le(f, 1, 2);        // PCM
    put_le(f, 2, 2);        // stereo
    put_le(f, 44100, 4);
    put_le(f, 44100 * 4, 4);
    put_le(f, 4, 2);
    put_le(f, 16, 2);
    std::fwrite("data", 1, 4, f);
    put_le(f, data, 4);
}

void wav_sink(void* user, const float* s, int n) {
    WavOut& w = *static_cast<WavOut*>(user);
    int16_t out[2 * Engine::kBlock];
    for (int i = 0; i < 2 * n; i++) {
        float v = s[i] * 32767.0f + w.dither();
        v = v > 32767.0f ? 32767.0f : (v < -32768.0f ? -32768.0f : v);
        out[i] = int16_t(std::lrint(v));
    }
    std::fwrite(out, sizeof(int16_t), size_t(2 * n), w.f);   // little-endian host
    w.frames += uint64_t(n);
}

}  // namespace

bool render_wav(Engine& e, double seconds, int demo, const char* path, RenderStats* stats) {
    FILE* f = std::fopen(path, "wb");
    if (f == nullptr) return false;
    wav_header(f, 0);
    WavOut w{f};
    const RenderStats st = render_offline(e, seconds, demo, wav_sink, &w);
    std::fseek(f, 0, SEEK_SET);
    wav_header(f, uint32_t(w.frames));
    const bool ok = std::fclose(f) == 0;
    if (stats) *stats = st;
    return ok;
}

}  // namespace kern
