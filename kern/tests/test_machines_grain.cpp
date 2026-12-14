// GRAIN (docs/concept/18-grain.md): granular playback of a track's sample. POSITION, SCAN, SPRAY,
// SIZE and DENSITY placing the grains, the note's pitch, PITCH RND, VariSpeed, reverse, an even
// level across SIZE, DENSITY and WINDOW, GATE and HOLD, four streams and stealing, the grain pool,
// stereo SPREAD, no clicks and no read past the file's ends, the registry entry and presets, and
// the machine on an engine track with no allocation on the audio path.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <vector>

#include "core/machines.hpp"
#include "core/params.hpp"
#include "core/presets.hpp"
#include "core/presets_factory.hpp"
#include "core/project_samples.hpp"
#include "core/sample_data.hpp"
#include "engine/machine_bank.hpp"
#include "engine/samples.hpp"
#include "engine_check.hpp"
#include "machines/grain.hpp"

// The audio path never allocates (as test_engine_noalloc): any operator new while g_forbid is set
// is counted.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif
namespace {
bool g_forbid = false;
int g_allocs = 0;
}  // namespace
void* operator new(std::size_t n) {
    if (g_forbid) g_allocs++;
    void* p = std::malloc(n ? n : 1);
    if (p == nullptr) std::abort();
    return p;
}
void* operator new[](std::size_t n) { return operator new(n); }
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
    if (g_forbid) g_allocs++;
    return std::malloc(n ? n : 1);
}
void* operator new[](std::size_t n, const std::nothrow_t& t) noexcept { return operator new(n, t); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

using namespace kern;
using namespace kern::test;

namespace {

constexpr int kRate = 44100;
constexpr int kFile = 2 * kRate;   // the test files: 2 s

// Bytes (machines/grain.hpp).
enum : int { kTune = 0, kPos = 1, kSpray = 2, kSize = 3, kDens = 8, kScan = 9, kPrnd = 10, kSpread = 11,
             kAtk = 24, kRel = 25, kPlay = 26, kWindow = 27 };
// SIZE and DENSITY bytes for a time and a rate (the knobs' curves).
int size_byte(double ms) { return int(std::lround(std::log2(ms / 5.0) / 7.6439 * 127.0)); }
int dens_byte(double hz) { return int(std::lround(std::log2(hz) / 7.0 * 127.0)); }

// A 32-bit float WAV of `channels` interleaved channels.
std::vector<uint8_t> float_wav(const std::vector<float>& v, int channels) {
    std::vector<uint8_t> b;
    auto u8 = [&](uint8_t x) { b.push_back(x); };
    auto u16 = [&](uint32_t x) { u8(uint8_t(x)); u8(uint8_t(x >> 8)); };
    auto u32 = [&](uint32_t x) { u16(x & 0xFFFF); u16(x >> 16); };
    auto id = [&](const char* s) { for (int i = 0; i < 4; i++) u8(uint8_t(s[i])); };
    const uint32_t data = uint32_t(v.size() * 4);
    id("RIFF"); u32(36 + data); id("WAVE");
    id("fmt "); u32(16); u16(3); u16(uint32_t(channels)); u32(kRate); u32(uint32_t(kRate * 4 * channels));
    u16(uint32_t(4 * channels)); u16(32);
    id("data"); u32(data);
    for (float x : v) {
        uint32_t u;
        std::memcpy(&u, &x, 4);
        u32(u);
    }
    return b;
}

std::vector<float> dc(float level, int total = kFile) { return std::vector<float>(size_t(total), level); }
std::vector<float> sine(double hz, float amp = 0.5f, int total = kFile) {
    std::vector<float> v(static_cast<size_t>(total));
    for (int i = 0; i < total; i++) v[size_t(i)] = amp * float(std::sin(2.0 * M_PI * hz * double(i) / kRate));
    return v;
}
// 16 steps: sixteenth k of the file holds 0.05 * (k + 1).
std::vector<float> staircase(int total = kFile) {
    std::vector<float> v(static_cast<size_t>(total));
    for (int i = 0; i < total; i++) v[size_t(i)] = 0.05f * float(int(int64_t(i) * 16 / total) + 1);
    return v;
}
std::vector<float> ramp(int total = kFile) {
    std::vector<float> v(static_cast<size_t>(total));
    for (int i = 0; i < total; i++) v[size_t(i)] = float(i) / float(total);
    return v;
}
std::vector<float> noise(int total = kFile) {
    std::vector<float> v(static_cast<size_t>(total));
    uint32_t s = 12345u;
    for (int i = 0; i < total; i++) {
        s = s * 1664525u + 1013904223u;
        v[size_t(i)] = float(int32_t(s)) * (0.5f / 2147483648.0f);
    }
    return v;
}

struct Rig {
    SampleStore store;
    mach::Grain gr;
    mach::TrackParams p{};
    Rig() {
        gr.init(float(kRate));
        gr.set_table(&store.table());
        for (int i = 0; i < kTrackParams; i++) {   // the knobs' defaults, as a new GRAIN track has them
            const ParamDef& d = param_def(MachineId::Grain, i);
            if (d.target < mach::kTrackParams) p.v[d.target] = param_byte(d, d.def);
        }
        gr.prepare(p);
    }
    // One grain at a time, read straight: FLAT, no spray, no spread, no attack, 30 ms grains 5 a
    // second, HOLD (a trig with no length would otherwise go straight into its release).
    void plain() {
        p.v[kPlay] = 1;
        p.v[kWindow] = 2;
        p.v[kSpray] = 0;
        p.v[kSpread] = 0;
        p.v[kAtk] = 0;
        p.v[kSize] = uint8_t(size_byte(30.0));
        p.v[kDens] = uint8_t(dens_byte(5.0));
        gr.prepare(p);
    }
    void set(int byte, int value) { p.v[byte] = uint8_t(value); gr.prepare(p); }
    void load(const std::vector<float>& v, int channels = 1, int slot = 0) {
        const std::vector<uint8_t> f = float_wav(v, channels);
        CHECK(store.load_memory(slot, f.data(), f.size(), "grain.wav") == SampleLoad::Ok);
        SampleMap m{};
        m.nzones = 1;
        m.zones[0] = kZoneDefault;
        m.zones[0].slot = uint8_t(slot);
        m.zones[0].serial = store.serial(slot);
        gr.set_map(m);
    }
    void note(int n, int vel = 127, uint32_t gate = 0, uint32_t frame = 0, bool held = false) {
        mach::Trig t;
        t.note = uint8_t(n);
        t.velocity = uint8_t(vel);
        t.gate_frames = gate;
        t.frame = frame;
        t.held = held;
        gr.trigger(t);
    }
    // `frames` more frames, in blocks of 64; mono into L, or L and R.
    std::vector<float> run(int frames, std::vector<float>* right = nullptr) {
        std::vector<float> l(size_t(frames), 0.0f);
        if (right) right->assign(size_t(frames), 0.0f);
        for (int i = 0; i < frames; i += 64) {
            const int n = std::min(64, frames - i);
            if (right) gr.render_add_stereo(l.data() + i, right->data() + i, n);
            else gr.render_add(l.data() + i, n);
        }
        return l;
    }
};

int crossings(const std::vector<float>& x, int from, int to) {
    int n = 0;
    for (int i = from + 1; i < to; i++) n += (x[size_t(i - 1)] < 0.0f) != (x[size_t(i)] < 0.0f) ? 1 : 0;
    return n;
}

float rms(const std::vector<float>& x, int from, int to) {
    double s = 0.0;
    for (int i = from; i < to; i++) s += double(x[size_t(i)]) * double(x[size_t(i)]);
    return float(std::sqrt(s / double(to - from)));
}

float peak(const std::vector<float>& x, int from, int to) {
    float m = 0.0f;
    for (int i = from; i < to; i++) m = std::max(m, std::fabs(x[size_t(i)]));
    return m;
}

float max_step(const std::vector<float>& x) {
    float m = 0.0f;
    for (size_t i = 1; i < x.size(); i++) m = std::max(m, std::fabs(x[i] - x[i - 1]));
    return m;
}

float db(float a, float b) { return 20.0f * std::log10(a / b); }

// --- registry, params, presets -------------------------------------------------------------------
void test_registry() {
    const MachineDesc& d = machine_desc(MachineId::Grain);
    CHECK(std::strcmp(d.key, "GRAIN") == 0 && d.category == MachineCategory::Sample);
    CHECK(machine_by_key("grain") == &d);
    CHECK(machine_has(MachineId::Grain, kMachStereo) && machine_has(MachineId::Grain, kMachSampleMap));
    CHECK(machine_has(MachineId::Grain, kMachPoly) && !machine_is_drum(MachineId::Grain));
    static const char* const kNames[16] = {"TUNE", "POSITION", "SPRAY", "SIZE", "DENSITY", "SCAN", "PITCH RND", "SPREAD",
                                           "ATTACK", "RELEASE", "PLAY", "WINDOW", "CUTOFF", "RESO", "F.MODE", "VOLUME"};
    for (int i = 0; i < 16; i++) CHECK(std::strcmp(param_def(MachineId::Grain, i).name, kNames[i]) == 0);
    char txt[16];
    param_text(MachineId::Grain, 3, 0.0f, txt, sizeof txt);
    CHECK(std::strcmp(txt, "5.0ms") == 0);
    param_text(MachineId::Grain, 3, 1.0f, txt, sizeof txt);
    CHECK(std::strcmp(txt, "1.00s") == 0);
    param_text(MachineId::Grain, 4, 1.0f, txt, sizeof txt);
    CHECK(std::strcmp(txt, "128Hz") == 0);
    param_text(MachineId::Grain, 5, param_def(MachineId::Grain, 5).def, txt, sizeof txt);
    CHECK(std::strcmp(txt, "+0%") == 0);
    CHECK(param_byte(param_def(MachineId::Grain, 5), param_def(MachineId::Grain, 5).def) == 64);   // SCAN still
    param_text(MachineId::Grain, 10, param_def(MachineId::Grain, 10).def, txt, sizeof txt);
    CHECK(std::strcmp(txt, "GATE") == 0);
    param_text(MachineId::Grain, 11, param_def(MachineId::Grain, 11).def, txt, sizeof txt);
    CHECK(std::strcmp(txt, "SMOOTH") == 0);
    // The two discrete knobs send their index as the byte, and the machine reads the index.
    for (int id : {10, 11}) {
        const ParamDef& p = param_def(MachineId::Grain, id);
        for (int i = 0; i < p.steps; i++) CHECK(int(param_byte(p, param_value_of_index(p, i))) == i);
    }
    mach::Grain g;
    g.init(float(kRate));
    CHECK(std::strcmp(g.param_name(1), "POSITION") == 0 && std::strcmp(g.param_name(9), "SCAN") == 0);
    // Factory presets: they build and carry knobs only.
    CHECK(factory_def_count(MachineId::Grain) == 10);
    for (int i = 0; i < factory_def_count(MachineId::Grain); i++) {
        Preset pr;
        CHECK(factory_def_build(MachineId::Grain, i, pr));
        CHECK(pr.name[0] != 0 && pr.nvoice == 0);
    }
    Preset pr;
    factory_def_build(MachineId::Grain, 1, pr);   // FREEZE: HOLD, SCAN still
    CHECK(std::strcmp(pr.name, "FREEZE") == 0);
    CHECK(param_index(param_def(MachineId::Grain, 10), pr.params[10]) == 1);
    CHECK(param_byte(param_def(MachineId::Grain, 5), pr.params[5]) == 64);
}

// --- a note starts its first grain at its frame ----------------------------------------------------
void test_trig_frame() {
    Rig g;
    g.load(dc(0.5f));
    g.plain();
    g.note(60, 127, 0, 100);
    std::vector<float> x = g.run(4096);
    CHECK(peak(x, 0, 101) == 0.0f);          // nothing before its frame (and the window's first point is 0)
    CHECK(std::fabs(x[300]) > 0.01f);         // coming in
    CHECK(std::fabs(x[100 + 700] - 0.5f) < 1e-4f);   // the flat of the FLAT window: the file's level
    CHECK(g.gr.grains_started() == 1);
    std::printf("trig frame: x[100] %.4f x[300] %.4f x[800] %.4f\n", double(x[100]), double(x[300]), double(x[800]));
}

// --- POSITION, SCAN, reverse --------------------------------------------------------------------------
void test_position_and_scan() {
    // POSITION picks the step of the staircase a grain reads.
    const int step = kFile / 16;
    for (int k : {0, 5, 8, 15}) {
        Rig g;
        g.load(staircase());
        g.plain();
        // A byte whose place is a little into step k (the last: the grain is moved inwards to fit).
        const int byte = k == 15 ? 127 : int(std::ceil((double(k) * step + 600.0) / double(kFile - 1) * 127.0));
        g.set(kPos, byte);
        g.note(60);
        std::vector<float> x = g.run(2048);
        const float want = 0.05f * float(k + 1);
        std::printf("position %3d: peak %.4f, step %d's level %.2f\n", byte, double(peak(x, 0, 2048)), k, double(want));
        CHECK(std::fabs(peak(x, 0, 2048) - want) < 1e-4f);
    }
    // SCAN +100 %: the stream's place moves at the file's own speed, so the grain launched at 1 s
    // reads the middle of the file.
    {
        Rig g;
        g.load(staircase());
        g.plain();
        g.set(kScan, 127);
        g.note(60);
        std::vector<float> x = g.run(kRate);
        const double at = g.gr.place(60);
        x = g.run(2048);
        std::printf("scan +100%%: place after 1 s %.4f, the grain there %.4f\n", at, double(peak(x, 0, 2048)));
        CHECK(std::fabs(at - 0.5) < 0.002);
        CHECK(std::fabs(peak(x, 0, 2048) - 0.45f) < 1e-4f);   // step 8
        CHECK(g.gr.grains_started() == 6);   // 5 a second, the first at the trig
    }
    // SCAN -100 % from POSITION 50 %: back to a quarter after half a second; still at 0.
    {
        Rig g;
        g.load(staircase());
        g.plain();
        g.set(kPos, 64);
        g.set(kScan, 0);
        g.note(60);
        g.run(kRate / 2);
        const double back = g.gr.place(60);
        Rig h;
        h.load(staircase());
        h.plain();
        h.set(kPos, 64);
        h.note(60);
        h.run(kRate);
        std::printf("scan -100%%: place %.4f after 0.5 s; still: %.4f after 1 s\n", back, h.gr.place(60));
        CHECK(std::fabs(back - (64.0 / 127.0 - 0.25)) < 0.002);
        CHECK(std::fabs(h.gr.place(60) - 64.0 / 127.0) < 1e-4);
    }
    // REV reads each grain backwards: on a ramp the flat of the grain falls.
    for (int play : {1, 3}) {
        Rig g;
        g.load(ramp());
        g.plain();
        g.set(kPos, 64);
        g.set(kPlay, play);
        g.note(60);
        std::vector<float> x = g.run(2048);
        const float d = x[1000] - x[400];
        std::printf("%s: x[400] %.4f x[1000] %.4f\n", play == 3 ? "HOLD REV" : "HOLD", double(x[400]), double(x[1000]));
        CHECK(play == 3 ? d < -0.005f : d > 0.005f);
    }
}

// --- pitch: the note, TUNE, PITCH RND, VariSpeed ----------------------------------------------------
// Zero crossings over the flat of grain `k` (100 ms grains, 5 a second).
int grain_crossings(const std::vector<float>& x, int k) {
    const int at = k * kRate / 5;
    return crossings(x, at + 600, at + 3800);
}

void test_pitch() {
    auto count = [](int note, int tune, float mod, int prnd, int grains, std::vector<int>& out) {
        Rig g;
        g.load(sine(441.0));
        g.plain();
        g.set(kSize, size_byte(100.0));
        g.set(kTune, tune);
        g.set(kPrnd, prnd);
        if (mod != 0.0f) g.gr.set_pitch_mod(mod);
        g.note(note);
        std::vector<float> x = g.run(grains * kRate / 5);
        out.clear();
        for (int k = 0; k < grains; k++) out.push_back(grain_crossings(x, k));
    };
    std::vector<int> c;
    count(60, 64, 0.0f, 0, 1, c);   // 441 Hz over 3200 frames: 64 crossings
    CHECK(std::abs(c[0] - 64) <= 1);
    count(72, 64, 0.0f, 0, 1, c);   // an octave up
    CHECK(std::abs(c[0] - 128) <= 1);
    count(60, 96, 0.0f, 0, 1, c);   // TUNE +12
    CHECK(std::abs(c[0] - 128) <= 1);
    count(60, 64, 12.0f, 0, 1, c);  // VariSpeed +12
    CHECK(std::abs(c[0] - 128) <= 1);
    count(48, 64, 0.0f, 0, 1, c);   // an octave down
    CHECK(std::abs(c[0] - 32) <= 1);
    count(60, 64, 0.0f, 0, 5, c);   // every grain the same
    for (int n : c) CHECK(std::abs(n - 64) <= 1);
    count(60, 64, 0.0f, 127, 8, c); // PITCH RND 100 %: up to an octave either way, grain by grain
    const int lo = *std::min_element(c.begin(), c.end()), hi = *std::max_element(c.begin(), c.end());
    std::printf("pitch: PITCH RND 100%% crossings %d..%d over 8 grains\n", lo, hi);
    CHECK(hi - lo > 20 && lo >= 30 && hi <= 130);
}

// --- an even level across SIZE, DENSITY and WINDOW ----------------------------------------------------
void test_level() {
    auto level = [](double ms, double hz, int window) {
        Rig g;
        g.load(noise());
        g.plain();
        g.set(kSpray, 127);   // grains from anywhere: uncorrelated
        g.set(kSize, size_byte(ms));
        g.set(kDens, dens_byte(hz));
        g.set(kWindow, window);
        g.set(kPlay, 1);
        g.note(60);
        g.run(kRate / 2);
        std::vector<float> x = g.run(2 * kRate);
        return rms(x, 0, 2 * kRate);
    };
    const float src = rms(noise(), 0, kFile);
    const float a = level(100.0, 20.0, 0), b = level(200.0, 60.0, 0), c = level(50.0, 128.0, 0);
    const float d = level(100.0, 60.0, 1), e = level(100.0, 60.0, 2), f = level(30.0, 40.0, 0);
    std::printf("level: source rms %.3f; SMOOTH 100ms/20 %.3f, 200ms/60 %.3f, 50ms/128 %.3f, 30ms/40 %.3f; "
                "PERC %.3f FLAT %.3f (100ms/60)\n",
                double(src), double(a), double(b), double(c), double(f), double(d), double(e));
    const float lv[] = {a, b, c, d, e, f};
    float lo = 1e9f, hi = 0.0f;
    for (float v : lv) {
        lo = std::min(lo, v);
        hi = std::max(hi, v);
    }
    CHECK(db(hi, lo) < 3.0f);                          // within 3 dB of each other
    CHECK(db(a, src) > -6.0f && db(a, src) < 0.0f);    // a cloud a little under the file
}

// --- GATE, HOLD, STOP ----------------------------------------------------------------------------------
void test_gate_and_hold() {
    // GATE: the note's length, then RELEASE (100 ms: byte 55).
    {
        Rig g;
        g.load(dc(0.5f));
        g.set(kRel, 55);
        g.note(60, 127, kRate / 4);
        std::vector<float> x = g.run(kRate);
        std::printf("gate: rms while held %.3f, 0.5 s after the end %.5f\n", double(rms(x, 2000, kRate / 4)),
                    double(rms(x, 3 * kRate / 4, kRate)));
        CHECK(rms(x, 2000, kRate / 4) > 0.1f);
        CHECK(rms(x, 3 * kRate / 4, kRate) == 0.0f);
        CHECK(!g.gr.active());
    }
    // A held key: until it is let go.
    {
        Rig g;
        g.load(dc(0.5f));
        g.set(kRel, 55);
        g.note(60, 127, 0, 0, true);
        g.run(kRate);
        CHECK(g.gr.streams_on() == 1);
        g.gr.release(60);
        std::vector<float> x = g.run(kRate / 2);
        CHECK(rms(x, kRate / 4, kRate / 2) == 0.0f && !g.gr.active());
    }
    // A trig with no length and no release coming: its attack, then its release.
    {
        Rig g;
        g.load(dc(0.5f));
        g.set(kRel, 55);
        g.note(60);
        std::vector<float> x = g.run(kRate);
        CHECK(rms(x, 0, 4000) > 0.05f);
        CHECK(rms(x, kRate / 2, kRate) == 0.0f && !g.gr.active());
    }
    // HOLD: the note's length is ignored; a C3 again changes nothing; STOP releases.
    {
        Rig g;
        g.load(dc(0.5f));
        g.set(kRel, 55);
        g.set(kPlay, 1);
        g.note(60, 127, kRate / 4);
        g.run(kRate);
        g.note(60, 127, kRate / 4);
        std::vector<float> x = g.run(kRate);
        CHECK(g.gr.streams_on() == 1 && rms(x, kRate / 2, kRate) > 0.1f);
        g.gr.release(60);   // a key let go: HOLD keeps going
        x = g.run(kRate / 4);
        CHECK(rms(x, 0, kRate / 4) > 0.1f);
        g.gr.release_all();
        x = g.run(kRate / 2);
        CHECK(rms(x, kRate / 4, kRate / 2) == 0.0f && !g.gr.active());
    }
    // kill_all: silent at once.
    {
        Rig g;
        g.load(dc(0.5f));
        g.set(kPlay, 1);
        g.note(60);
        g.run(4096);
        g.gr.kill_all();
        std::vector<float> x = g.run(256);
        CHECK(peak(x, 0, 256) == 0.0f && !g.gr.active());
    }
}

// --- four streams, stealing, the grain pool ----------------------------------------------------------
void test_streams() {
    Rig g;
    g.load(sine(220.0));
    g.set(kPlay, 1);
    for (int n : {60, 64, 67, 71}) g.note(n);
    g.run(4096);
    CHECK(g.gr.streams_on() == 4);
    g.note(74);   // a fifth: the oldest fades out
    g.run(64);
    CHECK(g.gr.streams_on() == 4 && g.gr.place(74) >= 0.0 && g.gr.place(60) < 0.0);
    std::vector<float> x = g.run(4096);
    CHECK(g.gr.streams_on() == 4);
    // Dense and long: the pool fills, extra grains are skipped.
    g.set(kSize, 127);
    g.set(kDens, 127);
    int most = 0;
    for (int b = 0; b < 200; b++) {
        g.run(64);
        most = std::max(most, g.gr.grains_on());
        CHECK(g.gr.grains_on() <= mach::Grain::kGrains);
    }
    std::printf("streams: pool at most %d grains, %u skipped of %u\n", most, g.gr.grains_skipped(), g.gr.grains_started());
    CHECK(most == mach::Grain::kGrains && g.gr.grains_skipped() > 0);
    SampleUse use;
    g.gr.add_use(use);
    CHECK(use.has(0) && !use.has(1));
}

// --- stereo -----------------------------------------------------------------------------------------
void test_stereo() {
    {
        Rig g;   // SPREAD 0: both sides the same
        g.load(noise());
        g.set(kSpread, 0);
        g.set(kPlay, 1);
        g.note(60);
        std::vector<float> r;
        std::vector<float> l = g.run(8192, &r);
        bool same = true;
        for (int i = 0; i < 8192; i++) same = same && l[size_t(i)] == r[size_t(i)];
        CHECK(same && rms(l, 4096, 8192) > 0.05f);
    }
    {
        Rig g;   // SPREAD 100 %: grains placed apart
        g.load(noise());
        g.set(kSpread, 127);
        g.set(kPlay, 1);
        g.note(60);
        std::vector<float> r;
        std::vector<float> l = g.run(16384, &r);
        double diff = 0.0;
        for (int i = 4096; i < 16384; i++) diff += std::fabs(double(l[size_t(i)] - r[size_t(i)]));
        CHECK(diff > 10.0 && rms(l, 4096, 16384) > 0.03f && rms(r, 4096, 16384) > 0.03f);
    }
    {
        Rig g;   // a stereo file keeps its image
        std::vector<float> v;
        for (float s : sine(440.0)) {
            v.push_back(s);
            v.push_back(0.0f);
        }
        g.load(v, 2);
        g.set(kSpread, 0);
        g.set(kPlay, 1);
        g.note(60);
        std::vector<float> r;
        std::vector<float> l = g.run(8192, &r);
        CHECK(rms(l, 4096, 8192) > 0.1f && rms(r, 4096, 8192) == 0.0f);
    }
}

// --- no clicks, never past the file's ends ------------------------------------------------------------
void test_clicks() {
    // A file that ends loud at both ends (a ramp from -0.8 to 0.8): grains at POSITION 0 and 100 %,
    // forwards and backwards, high and low, never read past an end.
    {
        std::vector<float> v(static_cast<size_t>(kFile));
        for (int i = 0; i < kFile; i++) v[size_t(i)] = -0.8f + 1.6f * float(i) / float(kFile);
        Rig g;
        g.load(v);
        g.set(kSize, 127);   // 1 s grains
        g.set(kSpray, 127);
        for (int pos : {0, 127}) {
            for (int play : {0, 2}) {
                g.set(kPos, pos);
                g.set(kPlay, play);
                for (int n : {24, 60, 96}) g.note(n, 100, kRate / 2);
                std::vector<float> x = g.run(kRate);
                CHECK(max_step(x) < 0.01f);
            }
        }
        CHECK(!g.gr.read_outside());
        // A file shorter than a grain: the grain is shortened to fit.
        Rig h;
        h.load(std::vector<float>(v.begin(), v.begin() + 3000));
        h.set(kSize, 127);
        h.note(96, 100, kRate / 4);
        std::vector<float> x = h.run(kRate / 2);
        CHECK(!h.gr.read_outside() && h.gr.grains_started() > 0 && rms(x, 0, kRate / 4) > 0.01f);
    }
    // A session of knob turns, notes, steals and STOPs on a sine: the largest step between frames
    // stays small (the sine alone moves up to 0.016 a frame).
    {
        Rig g;
        g.load(sine(220.0));
        uint32_t s = 99u;
        auto r = [&](int n) {
            s = s * 1664525u + 1013904223u;
            return int((s >> 8) % uint32_t(n));
        };
        std::vector<float> all;
        for (int b = 0; b < 3000; b++) {
            if (b % 37 == 0) {
                g.set(kPos, r(128));
                g.set(kSpray, r(128));
                g.set(kSize, r(128));
                g.set(kDens, r(128));
                g.set(kScan, r(128));
                g.set(kPrnd, r(128));
                g.set(kSpread, r(128));
                g.set(kPlay, r(4));
                g.set(kWindow, r(3));
                g.set(kAtk, r(60));
                g.set(kRel, r(110));
            }
            if (b % 5 == 0) g.note(36 + r(48), 1 + r(127), uint32_t(r(20000)), uint32_t(r(64)));
            if (b % 400 == 399) g.gr.release_all();
            std::vector<float> x = g.run(64);
            all.insert(all.end(), x.begin(), x.end());
        }
        std::printf("clicks: largest step %.4f over %zu frames, %u grains, %u skipped\n", double(max_step(all)),
                    all.size(), g.gr.grains_started(), g.gr.grains_skipped());
        CHECK(max_step(all) < 0.1f);
        CHECK(!g.gr.read_outside());
    }
}

// --- the machine on an engine track ---------------------------------------------------------------
void grain_project(Engine& e, SampleStore& store, int slot) {
    Project* p = new Project;
    project_init(*p);
    track_init(p->tracks[0], MachineId::Grain, 0);
    const int i = project_sample_add(*p, "grain.wav");
    SampleMap& m = p->tracks[0].smap;
    m.nzones = 1;
    m.zones[0] = kZoneDefault;
    m.zones[0].slot = uint8_t(i);
    p->sample_slot[i] = uint8_t(slot);
    p->sample_serial[i] = store.serial(slot);
    e.set_project(*p);
    delete p;
}

void test_engine() {
    Engine* e = make_engine(false);
    MachineBank& bank = e->machine_bank();
    std::vector<float> v;
    for (float s : sine(440.0)) {
        v.push_back(s);
        v.push_back(0.5f * s);
    }
    const std::vector<uint8_t> f = float_wav(v, 2);
    SampleStore& store = bank.samples();
    CHECK(store.load_memory(0, f.data(), f.size(), "grain.wav") == SampleLoad::Ok);
    grain_project(*e, store, 0);
    run_blocks(*e, 2);
    static float buf[2 * Engine::kBlock];
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 60, 120));
    float pl = 0.0f, pr = 0.0f;
    for (int b = 0; b < 400; b++) {
        e->render(buf, Engine::kBlock);
        for (int i = 0; i < Engine::kBlock; i++) {
            pl = std::fmax(pl, std::fabs(buf[2 * i]));
            pr = std::fmax(pr, std::fabs(buf[2 * i + 1]));
        }
    }
    std::printf("engine: GRAIN peak L %.3f R %.3f, %d grains\n", double(pl), double(pr), bank.track(0).grain.grains_on());
    CHECK(pl > 0.01f && pr > 0.01f);
    CHECK(bank.track(0).grain.streams_on() == 1 && bank.track(0).grain.grains_on() > 0);
    // The SAMPLES view: one zone, no slices.
    static EngineView view;
    e->build_view(view);
    CHECK(view.sample_nzones == 1 && view.sample_slices == 0);
    // Retired while it plays: held until the grains stop.
    store.retire(0);
    run_blocks(*e, 4);
    CHECK(store.collect() == 0);
    e->command(cmd(Cmd::Stop));
    e->command(cmd(Cmd::Stop));
    run_blocks(*e, 400);
    CHECK(!bank.track(0).grain.active());
    run_blocks(*e, 2);
    CHECK(store.collect() == 1);

    // No allocation on the audio path: notes, every PLAY and WINDOW, SIZE and DENSITY, the machine
    // switched away and back, the sample retired under the playing grains.
    CHECK(store.load_memory(1, f.data(), f.size(), "grain.wav") == SampleLoad::Ok);
    grain_project(*e, store, 1);
    g_allocs = 0;
    g_forbid = true;
    for (int i = 0; i < 600; i++) {
        if (i % 50 == 0) e->command(cmd(Cmd::SetParam, 0, 0, 10, 0, 0, float((i / 50) % 4) / 4.0f + 0.1f));   // PLAY
        if (i % 70 == 0) e->command(cmd(Cmd::SetParam, 0, 0, 11, 0, 0, float((i / 70) % 3) / 3.0f + 0.1f));   // WINDOW
        if (i % 90 == 0) e->command(cmd(Cmd::SetParam, 0, 0, 3, 0, 0, float((i / 90) % 5) / 5.0f));           // SIZE
        if (i % 60 == 0) e->command(cmd(Cmd::SetParam, 0, 0, 4, 0, 0, float((i / 60) % 6) / 5.0f));           // DENSITY
        if (i % 4 == 0) e->command(cmd(Cmd::NoteOn, 0, 0, 0, 48 + (i * 7) % 24, 30 + i % 90));
        if (i % 6 == 0) e->command(cmd(Cmd::NoteOff, 0, 0, 0, 48 + (i * 5) % 24));
        if (i == 300) e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Kick)));
        if (i == 320) e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Grain)));
        if (i == 450) {
            g_forbid = false;
            store.retire(1);   // the storage thread's side
            g_forbid = true;
        }
        e->render(buf, Engine::kBlock);
    }
    g_forbid = false;
    std::printf("engine: allocations on the audio path with a GRAIN: %d\n", g_allocs);
    CHECK(g_allocs == 0);
    delete e;
}

}  // namespace

int main() {
    test_registry();
    test_trig_frame();
    test_position_and_scan();
    test_pitch();
    test_level();
    test_gate_and_hold();
    test_streams();
    test_stereo();
    test_clicks();
    test_engine();
    return finish("test_machines_grain");
}
