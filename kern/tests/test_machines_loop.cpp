// LOOP (docs/concept/17-loop.md): a sample loop that follows KERN's tempo. The machine's three ways
// to follow it (REPITCH, BEATS, SMOOTH), start and length in beats, slice jumps from notes,
// reverse, gate, no clicks at jumps, wraps and stops, the registry entry, and the machine on an
// engine track with no allocation on the audio path.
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
#include "machines/loop.hpp"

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
constexpr int kBeat120 = 22050;   // frames a beat at 120 BPM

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

// Files of 4 beats at 120 BPM (2 s, AUTO reads 4 beats).
std::vector<float> impulses_every(double frames_apart, int total = 4 * kBeat120) {
    std::vector<float> v(size_t(total), 0.0f);
    for (double x = 0.0; x < double(total); x += frames_apart) v[size_t(std::lround(x))] = 1.0f;
    return v;
}
std::vector<float> sine(double hz, int total = 4 * kBeat120, float amp = 0.5f) {
    std::vector<float> v(static_cast<size_t>(total));
    for (int i = 0; i < total; i++) v[size_t(i)] = amp * float(std::sin(2.0 * M_PI * hz * double(i) / kRate));
    return v;
}
// 16 steps of a staircase: sixteenth k holds 0.05 * (k + 1).
std::vector<float> staircase(int total = 4 * kBeat120) {
    std::vector<float> v(static_cast<size_t>(total));
    for (int i = 0; i < total; i++) v[size_t(i)] = 0.05f * float(int(int64_t(i) * 16 / total) + 1);
    return v;
}

struct Rig {
    SampleStore store;
    mach::Loop lp;
    mach::TrackParams p{};
    Rig() {
        lp.init(float(kRate));
        lp.set_table(&store.table());
        for (int i = 0; i < kTrackParams; i++) {   // the knobs' defaults, as a new LOOP track has them
            const ParamDef& d = param_def(MachineId::Loop, i);
            if (d.target < mach::kTrackParams) p.v[d.target] = param_byte(d, d.def);
        }
        p.v[26] = 0;   // VEL>LEVEL off: unity gain
        lp.prepare(p);
        bpm(120.0);
    }
    void bpm(double b) { lp.set_tick_frames(float(double(kRate) * 60.0 / (b * 96.0))); }
    void set(int byte, int value) { p.v[byte] = uint8_t(value); lp.prepare(p); }
    void load(const std::vector<float>& v, int channels = 1, int slot = 0) {
        const std::vector<uint8_t> f = float_wav(v, channels);
        CHECK(store.load_memory(slot, f.data(), f.size(), "loop.wav") == SampleLoad::Ok);
        SampleMap m{};
        m.nzones = 1;
        m.zones[0] = kZoneDefault;
        m.zones[0].slot = uint8_t(slot);
        m.zones[0].serial = store.serial(slot);
        lp.set_map(m);
    }
    void note(int n, int vel = 127, uint32_t gate = 0, uint32_t frame = 0, bool held = false) {
        mach::Trig t;
        t.note = uint8_t(n);
        t.velocity = uint8_t(vel);
        t.gate_frames = gate;
        t.frame = frame;
        t.held = held;
        lp.trigger(t);
    }
    // `frames` more frames, in blocks of 64; mono into L, or L and R.
    std::vector<float> run(int frames, std::vector<float>* right = nullptr) {
        std::vector<float> l(size_t(frames), 0.0f);
        if (right) right->assign(size_t(frames), 0.0f);
        for (int i = 0; i < frames; i += 64) {
            const int n = std::min(64, frames - i);
            if (right) lp.render_add_stereo(l.data() + i, right->data() + i, n);
            else lp.render_add(l.data() + i, n);
        }
        return l;
    }
};

// Where `x` has peaks over `thr`: one frame for each run of frames over it.
std::vector<int> peaks(const std::vector<float>& x, float thr) {
    std::vector<int> out;
    for (size_t i = 0; i < x.size(); i++) {
        if (std::fabs(x[i]) < thr) continue;
        size_t best = i;
        while (i + 1 < x.size() && (std::fabs(x[i + 1]) >= thr || (i + 2 < x.size() && std::fabs(x[i + 2]) >= thr))) {
            i++;
            if (std::fabs(x[i]) > std::fabs(x[best])) best = i;
        }
        out.push_back(int(best));
    }
    return out;
}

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

float max_step(const std::vector<float>& x) {
    float m = 0.0f;
    for (size_t i = 1; i < x.size(); i++) m = std::max(m, std::fabs(x[i] - x[i - 1]));
    return m;
}

// --- AUTO, registry, params ---------------------------------------------------------------------
void test_auto_and_registry() {
    CHECK(mach::loop_auto_beats(2 * kRate, kRate) == 4.0f);       // 2 s: 4 beats at 120
    CHECK(mach::loop_auto_beats(kRate, kRate) == 2.0f);           // 1 s: 2 beats at 120
    CHECK(mach::loop_auto_beats(3 * kRate, kRate) == 8.0f);       // 3 s: 8 beats at 160, not 4 at 80
    CHECK(mach::loop_auto_beats(kRate * 11 / 4, kRate) == 8.0f);  // 2.75 s: 8 beats at 174.5, not 4 at 87.3
    CHECK(mach::loop_auto_beats(kRate / 10, kRate) == 1.0f);      // shorter than a beat: 1

    const MachineDesc& d = machine_desc(MachineId::Loop);
    CHECK(int(MachineId::Loop) == 10);
    CHECK(std::strcmp(d.key, "LOOP") == 0 && d.category == MachineCategory::Sample);
    CHECK(machine_by_key("loop") == &d);
    CHECK(machine_has(MachineId::Loop, kMachStereo) && machine_has(MachineId::Loop, kMachSampleMap));
    CHECK(machine_has(MachineId::Sampler, kMachSampleMap) && !machine_has(MachineId::Kick, kMachSampleMap));
    CHECK(!machine_has(MachineId::Loop, kMachPoly) && !machine_is_drum(MachineId::Loop));
    static const char* const kNames[16] = {"TUNE", "FINE", "SYNC", "BEATS", "START", "LENGTH", "SLICES", "PLAY",
                                           "GRAIN", "ATTACK", "RELEASE", "VEL>LEVEL", "CUTOFF", "RESO", "F.MODE", "VOLUME"};
    for (int i = 0; i < 16; i++) CHECK(std::strcmp(param_def(MachineId::Loop, i).name, kNames[i]) == 0);
    char txt[16];
    const ParamDef& start = param_def(MachineId::Loop, 4);
    param_text(MachineId::Loop, 4, param_value_of_index(start, 0), txt, sizeof txt);
    CHECK(std::strcmp(txt, "1.1") == 0);
    param_text(MachineId::Loop, 4, param_value_of_index(start, 6), txt, sizeof txt);
    CHECK(std::strcmp(txt, "2.3") == 0);
    param_text(MachineId::Loop, 4, param_value_of_index(start, 127), txt, sizeof txt);
    CHECK(std::strcmp(txt, "32.4") == 0);
    param_text(MachineId::Loop, 2, param_def(MachineId::Loop, 2).def, txt, sizeof txt);
    CHECK(std::strcmp(txt, "BEATS") == 0);
    param_text(MachineId::Loop, 6, param_def(MachineId::Loop, 6).def, txt, sizeof txt);
    CHECK(std::strcmp(txt, "16") == 0);
    // Every discrete knob sends its index as the byte, and the machine reads the index.
    for (int id : {2, 3, 4, 5, 6, 7, 8}) {
        const ParamDef& p = param_def(MachineId::Loop, id);
        for (int i = 0; i < p.steps; i++) CHECK(int(param_byte(p, param_value_of_index(p, i))) == i);
    }
    // Factory presets: they build, carry knobs only.
    CHECK(factory_def_count(MachineId::Loop) == 10);
    for (int i = 0; i < factory_def_count(MachineId::Loop); i++) {
        Preset pr;
        CHECK(factory_def_build(MachineId::Loop, i, pr));
        CHECK(pr.name[0] != 0 && pr.nvoice == 0);
    }
    Preset pr;
    factory_def_build(MachineId::Loop, 6, pr);   // TURNTABLE: REPITCH
    CHECK(std::strcmp(pr.name, "TURNTABLE") == 0);
    CHECK(param_index(param_def(MachineId::Loop, 2), pr.params[2]) == 0);
}

// --- REPITCH: the tempo is the speed -------------------------------------------------------------
void test_repitch() {
    Rig g;
    g.load(impulses_every(kBeat120));   // a click on each of 4 beats
    g.set(2, 0);                         // REPITCH
    g.note(60);
    std::vector<float> x = g.run(4 * kBeat120 * 2);   // two rounds at 120
    std::vector<int> pk = peaks(x, 0.4f);
    CHECK(pk.size() == 8);
    for (size_t i = 0; i < pk.size() && i < 8; i++) CHECK(std::abs(pk[i] - int(i) * kBeat120) <= 1);
    CHECK(x[0] > 0.99f);                 // the file's first frame starts at full level
    CHECK(std::fabs(x[size_t(4 * kBeat120)]) > 0.95f);   // and again when the loop comes round
    std::printf("repitch 120: %zu clicks, first %.3f, round %.3f\n", pk.size(), double(x[0]), double(x[size_t(4 * kBeat120)]));

    // At 100 BPM the beats are 26460 frames apart, the pitch 5/6.
    Rig h;
    h.load(impulses_every(kBeat120));
    h.set(2, 0);
    h.bpm(100.0);
    h.note(60);
    const int beat = 26460;
    x = h.run(8 * beat + 100);
    pk = peaks(x, 0.4f);
    CHECK(pk.size() == 9);
    for (size_t i = 0; i < pk.size(); i++) CHECK(std::abs(pk[i] - int(i) * beat) <= 2);
    CHECK(std::fabs(h.lp.speed() - 22050.0 / 26460.0) < 1e-9);
    std::printf("repitch 100: %zu clicks, last at %d (want %d)\n", pk.size(), pk.empty() ? -1 : pk.back(), 8 * beat);

    // A tempo change mid-loop keeps the loop on the beat: 1.5 beats at 120, then 90 BPM.
    Rig k;
    k.load(impulses_every(kBeat120));
    k.set(2, 0);
    k.note(60);
    std::vector<float> a = k.run(kBeat120 * 3 / 2);
    k.bpm(90.0);
    std::vector<float> b = k.run(29400 * 2);
    pk = peaks(b, 0.4f);
    CHECK(pk.size() == 2);
    if (pk.size() == 2) {
        CHECK(std::abs(pk[0] - 14700) <= 2);           // beat 3: half a beat at 90
        CHECK(std::abs(pk[1] - 14700 - 29400) <= 2);   // beat 4
    }
}

// --- BEATS: the pitch stays, each division where it belongs --------------------------------------
void test_beats() {
    {   // A 441 Hz tone stays 441 Hz at 100 BPM; REPITCH drops it to 367.5 Hz.
        Rig g;
        g.load(sine(441.0));
        g.bpm(100.0);
        g.note(60);
        std::vector<float> x = g.run(3 * kRate);
        // Each sixteenth plays 5512 frames of its material in 6615: count inside the sound.
        int c = 0;
        for (int d = 4; d < 20; d++) c += crossings(x, d * 6615 + 200, d * 6615 + 4200);
        std::printf("beats 100: %d crossings in 16 x 4000 frames (1280 = 441 Hz)\n", c);
        CHECK(std::abs(c - 1280) <= 16);
        Rig r;
        r.load(sine(441.0));
        r.set(2, 0);
        r.bpm(100.0);
        r.note(60);
        x = r.run(3 * kRate);
        CHECK(std::abs(crossings(x, kRate, 2 * kRate) - 735) <= 4);
    }
    {   // Clicks on every sixteenth land on every sixteenth at 100 BPM, at full level (the head
        // started 1 ms early).
        Rig g;
        g.load(impulses_every(5512.0, 16 * 5512));   // sixteenths on whole frames
        g.set(3, 4);                                  // BEATS: 4 (120.01 BPM)
        g.bpm(100.0);
        g.note(60);
        std::vector<float> x = g.run(16 * 6615 + 200);
        std::vector<int> pk = peaks(x, 0.4f);
        CHECK(pk.size() == 17);
        float low = 2.0f;
        for (size_t i = 0; i < pk.size(); i++) {
            CHECK(std::abs(pk[i] - int(i) * 6615) <= 2);
            low = std::min(low, std::fabs(x[size_t(pk[i])]));
        }
        std::printf("beats 100: %zu sixteenths, quietest %.3f\n", pk.size(), double(low));
        CHECK(low > 0.85f);
    }
    {   // At 60 BPM a division lasts twice its material: a gap at its end, the start of each full.
        Rig g;
        g.load(sine(441.0));
        g.bpm(60.0);
        g.note(60);
        std::vector<float> x = g.run(4 * 11025 + 100);
        for (int d = 0; d < 4; d++) {
            CHECK(rms(x, d * 11025 + 500, d * 11025 + 5000) > 0.3f);
            CHECK(rms(x, d * 11025 + 6000, d * 11025 + 10900) < 0.01f);
        }
    }
}

// --- SMOOTH: the pitch stays, the level holds ----------------------------------------------------
void test_smooth() {
    for (double bpm : {80.0, 100.0, 150.0}) {
        Rig g;
        g.load(sine(440.0));
        g.set(2, 2);   // SMOOTH
        g.bpm(bpm);
        g.note(60);
        std::vector<float> x = g.run(4 * kRate);
        const int c = crossings(x, kRate, 3 * kRate);
        float lo = 1.0f, hi = 0.0f;
        for (int w = kRate; w + 1024 <= 3 * kRate; w += 512) {
            const float r = rms(x, w, w + 1024);
            lo = std::min(lo, r);
            hi = std::max(hi, r);
        }
        std::printf("smooth %.0f: %d crossings in 2 s (1760), rms %.3f-%.3f, max step %.4f\n", bpm, c,
                    double(lo), double(hi), double(max_step(x)));
        CHECK(std::abs(c - 1760) <= 60);
        CHECK(lo > 0.30f && hi < 0.40f);   // a 0.5 sine is 0.354 rms: within about +-1.5 dB
        CHECK(max_step(x) < 0.08f);
    }
}

// --- slices, reverse, START / LENGTH, gate --------------------------------------------------------
void test_slices() {
    Rig g;
    g.load(staircase());
    g.set(2, 0);   // REPITCH: the staircase plays as it is
    g.note(60 + 5);   // slice 6 of 16
    std::vector<float> x = g.run(256);
    CHECK(std::fabs(x[200] - 0.30f) < 1e-3f);
    g.note(60 + 16 + 2);   // past 16: wraps to slice 3
    x = g.run(256);
    CHECK(std::fabs(x[200] - 0.15f) < 1e-3f);
    g.note(59);   // below C3: the last slice
    x = g.run(256);
    CHECK(std::fabs(x[200] - 0.80f) < 1e-3f);
    g.set(10, 2);   // SLICES 8
    g.note(61);
    x = g.run(256);
    CHECK(std::fabs(x[200] - 0.15f) < 1e-3f);   // slice 2 of 8 is sixteenth 3

    // Reversed: C3 starts at the end, at full level; the staircase goes down.
    Rig r;
    r.load(staircase());
    r.set(2, 0);
    r.set(11, 1);   // LOOP REV
    r.note(60);
    x = r.run(kBeat120 / 4 * 3);
    CHECK(std::fabs(x[0] - 0.80f) < 1e-3f);
    CHECK(std::fabs(x[100] - 0.80f) < 1e-3f);
    CHECK(std::fabs(x[size_t(kBeat120 / 4 + 300)] - 0.75f) < 1e-3f);

    // START 1 beat (4 sixteenths) and LENGTH 1 beat: sixteenths 5-8 round and round.
    Rig s;
    s.load(staircase());
    s.set(2, 0);
    s.set(8, 4);
    s.set(9, 3);
    s.note(60);
    x = s.run(kBeat120 * 3);
    CHECK(std::fabs(x[300] - 0.25f) < 1e-3f);
    CHECK(std::fabs(x[size_t(kBeat120 / 4 * 3 + 300)] - 0.40f) < 1e-3f);
    CHECK(std::fabs(x[size_t(kBeat120 + 300)] - 0.25f) < 1e-3f);   // round again after one beat
    CHECK(std::fabs(x[size_t(2 * kBeat120 + 300)] - 0.25f) < 1e-3f);
    CHECK(std::fabs(s.lp.region_frames() - double(kBeat120)) < 1.0);

    // A trig where the loop already is changes nothing: C3 just before the loop comes round.
    Rig a, b;
    for (Rig* q : {&a, &b}) {
        q->load(sine(440.0));
        q->note(60);
    }
    std::vector<float> xa = a.run(4 * kBeat120 - 128);
    std::vector<float> xb = b.run(4 * kBeat120 - 128);
    b.note(60, 127, 0, 20);   // 108 frames before the round: within 10 ms
    xa = a.run(4096);
    xb = b.run(4096);
    CHECK(xa == xb);
    // Further off, it jumps.
    b.note(60, 127, 0, 0);
    a.run(64);
    const std::vector<float> jb = b.run(64);
    CHECK(b.lp.timeline() < 100.0);
}

void test_gate_and_stop() {
    Rig g;
    g.load(sine(440.0));
    g.set(11, 2);   // GATE
    g.set(25, 0);   // RELEASE 5 ms
    g.note(60, 127, 10000);
    std::vector<float> x = g.run(14000);
    CHECK(rms(x, 8000, 9900) > 0.3f);
    CHECK(rms(x, 11000, 14000) < 1e-4f);
    CHECK(!g.lp.active() && !g.lp.playing());
    CHECK(max_step(x) < 0.08f);
    // LOOP ignores the note's length.
    g.set(11, 0);
    g.note(60, 127, 10000);
    x = g.run(14000);
    CHECK(rms(x, 11000, 14000) > 0.3f && g.lp.playing());
    // STOP: the release, then nothing.
    g.lp.release_all();
    x = g.run(4000);
    CHECK(rms(x, 3000, 4000) < 1e-4f && !g.lp.active());
    CHECK(max_step(x) < 0.08f);
    // A held key in GATE: let go, it ends.
    g.set(11, 3);   // GATE REV
    g.note(64, 127, 0, 0, true);
    x = g.run(4000);
    CHECK(rms(x, 2000, 4000) > 0.3f);
    g.lp.release(64);
    x = g.run(4000);
    CHECK(rms(x, 3000, 4000) < 1e-4f);
    // No sample: a trig plays nothing and holds nothing.
    Rig n;
    n.note(60);
    x = n.run(256);
    CHECK(rms(x, 0, 256) == 0.0f && !n.lp.active());
}

// --- live jumps on the sixteenth grid (LO6) ------------------------------------------------------
void test_live_grid() {
    const int six = kBeat120 / 4;   // 5512 frames, a sixteenth at 120 (the trig fields carry frames)
    auto live = [&](Rig& g, int note, uint32_t since, uint32_t frame = 0) {
        mach::Trig t;
        t.note = uint8_t(note);
        t.velocity = 127;
        t.held = true;
        t.frame = frame;
        t.since_line = since;
        t.to_line = uint32_t(six) - since;
        g.lp.trigger(t);
    };
    {   // Half way to the next line: the loop plays on, then jumps on the line.
        Rig g;
        g.load(staircase());
        g.set(2, 0);
        g.note(60);
        g.run(2 * six);                  // on the line of sixteenth 3
        live(g, 60 + 8, 2000, 0);        // 2000 frames past it, 3512 to the next
        std::vector<float> x = g.run(6000);
        CHECK(std::fabs(x[3000] - 0.15f) < 1e-3f);    // still sixteenth 3
        CHECK(std::fabs(x[3600] - 0.45f) < 1e-3f);    // slice 9 from the line on
        CHECK(std::fabs(g.lp.timeline() - (8.0 * 5512.5 + (6000.0 - 3512.0))) < 2.0);
        // Let go before the line in GATE: the slice still sounds a sixteenth.
        g.set(11, 2);
        g.set(25, 0);
        live(g, 60 + 2, 2500, 0);
        g.lp.release(62);
        x = g.run(3012 + 5600);
        CHECK(std::fabs(x[3200] - 0.15f) < 1e-3f && std::fabs(x[3012 + 5000] - 0.15f) < 1e-3f);
        x = g.run(2000);
        CHECK(rms(x, 1000, 2000) < 1e-4f);
    }
    {   // 10 ms late for a line: at once, from where the slice is 10 ms after its start.
        Rig g;
        g.load(staircase());
        g.set(2, 0);
        live(g, 60 + 4, 441, 0);
        g.run(64);
        CHECK(g.lp.playing());
        CHECK(std::fabs(g.lp.timeline() - (4.0 * 5512.5 + 441.0 + 64.0)) < 1.0);
        // Stopped transport (both 0): at once, from the slice's start.
        live(g, 60 + 4, 0, 0);
        mach::Trig t;   // the fields at 0
        t.note = 64;
        t.held = true;
        g.lp.trigger(t);
        g.run(64);
        CHECK(std::fabs(g.lp.timeline() - (4.0 * 5512.5 + 64.0)) < 1.0);
    }
}

// --- no clicks: random jumps, rounds, tempo, direction and mode changes on a steady tone ----------
void test_clicks() {
    uint32_t rng = 12345;
    auto rnd = [&]() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; };
    float worst = 0.0f;
    for (int sync = 0; sync < 3; sync++) {
        for (int play : {0, 1}) {
            Rig g;
            g.load(sine(437.0));   // does not loop seamlessly: the round needs its crossfade
            g.set(2, sync);
            g.set(11, play);
            g.set(25, 20);
            g.bpm(133.0);
            g.note(60);
            std::vector<float> all;
            for (int blk = 0; blk < 3000; blk++) {
                if (blk < 2900 && rnd() % 23 == 0) g.note(48 + int(rnd() % 32), 127, 0, rnd() % 64);
                if (blk == 1000) g.bpm(87.0);
                if (blk == 1500) g.set(11, 1 - play);   // turned round while playing
                if (blk == 2000) g.set(2, (sync + 1) % 3);
                if (blk == 2500) g.set(10, 5);           // SLICES 64
                if (blk == 2900) g.lp.release_all();
                std::vector<float> x = g.run(64);
                all.insert(all.end(), x.begin(), x.end());
            }
            const float m = max_step(all);
            worst = std::max(worst, m);
            CHECK(m < 0.08f);   // the tone alone moves up to 0.5 x 2 pi x 437 x 1.5 / 44100 = 0.047
            CHECK(!g.lp.active());
        }
    }
    std::printf("clicks: worst step %.4f over random jumps in every mode\n", double(worst));
}

// --- stereo ------------------------------------------------------------------------------------
void test_stereo() {
    Rig g;
    std::vector<float> v;
    for (float s : sine(440.0)) {
        v.push_back(s);
        v.push_back(0.0f);
    }
    g.load(v, 2);
    g.note(60);
    std::vector<float> r;
    std::vector<float> l = g.run(8192, &r);
    CHECK(rms(l, 4096, 8192) > 0.3f && rms(r, 4096, 8192) == 0.0f);
    SampleUse use;
    g.lp.add_use(use);
    CHECK(use.has(0) && !use.has(1));
}

// --- the machine on an engine track ---------------------------------------------------------------
void loop_project(Engine& e, SampleStore& store, int slot) {
    Project* p = new Project;
    project_init(*p);
    track_init(p->tracks[0], MachineId::Loop, 0);
    const int i = project_sample_add(*p, "loop.wav");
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
    CHECK(store.load_memory(0, f.data(), f.size(), "loop.wav") == SampleLoad::Ok);
    loop_project(*e, store, 0);
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 100.0f));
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
    std::printf("engine: LOOP peak L %.3f R %.3f, speed %.4f\n", double(pl), double(pr), bank.track(0).loop.speed());
    CHECK(pl > 0.01f && pr > 0.01f && pr < pl);
    CHECK(bank.track(0).loop.playing());
    CHECK(std::fabs(bank.track(0).loop.speed() - 22050.0 / 26460.0) < 1e-4);   // the engine's tempo
    // The view's slice count is the LOOP's SLICES.
    static EngineView view;
    e->build_view(view);
    CHECK(view.sample_nzones == 1 && view.sample_slices == 16);
    // Retired while it plays: held until the loop stops.
    store.retire(0);
    run_blocks(*e, 4);
    CHECK(store.collect() == 0);
    e->command(cmd(Cmd::Stop));
    e->command(cmd(Cmd::Stop));
    run_blocks(*e, 200);
    CHECK(!bank.track(0).loop.active());
    run_blocks(*e, 2);
    CHECK(store.collect() == 1);

    // A pad half way through a sixteenth while playing: the loop jumps on the next line (LO6).
    {
        CHECK(store.load_memory(2, f.data(), f.size(), "loop.wav") == SampleLoad::Ok);
        loop_project(*e, store, 2);
        e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 120.0f));
        e->command(cmd(Cmd::SetParam, 0, 0, 2, 0, 0, 0.1f));   // REPITCH: the timeline is the file
        run_blocks(*e, 2);
        e->command(cmd(Cmd::Play));
        run_blocks(*e, 300);   // 19200 frames: 3.48 sixteenths in
        e->command(cmd(Cmd::NoteOn, 0, 0, 0, 60 + 8, 120));
        run_blocks(*e, 1);
        const mach::Loop& lp = bank.track(0).loop;
        CHECK(!lp.playing());   // waiting for the line
        run_blocks(*e, 60);     // past it
        CHECK(lp.playing());
        // Where the timeline is: slice 9 plus the frames since the line at 4 sixteenths (22050).
        const double since = double(2 + 300 + 1 + 60) * 64.0 - 2.0 * 64.0 - 22050.0;
        std::printf("engine: live jump on the line, timeline %.0f (want %.0f)\n", lp.timeline(), 8.0 * 5512.5 + since);
        CHECK(std::fabs(lp.timeline() - (8.0 * 5512.5 + since)) < 80.0);
        e->command(cmd(Cmd::NoteOff, 0, 0, 0, 68));
        e->command(cmd(Cmd::Stop));
        e->command(cmd(Cmd::Stop));
        run_blocks(*e, 100);
        store.retire(2);
        run_blocks(*e, 3);
        store.collect();
    }

    // No allocation on the audio path: jumps, every SYNC and PLAY, SLICES, tempo changes, the
    // machine switched away and back, the sample retired under the playing loop.
    CHECK(store.load_memory(1, f.data(), f.size(), "loop.wav") == SampleLoad::Ok);
    loop_project(*e, store, 1);
    g_allocs = 0;
    g_forbid = true;
    for (int i = 0; i < 600; i++) {
        if (i % 50 == 0) e->command(cmd(Cmd::SetParam, 0, 0, 2, 0, 0, float((i / 50) % 3) / 3.0f + 0.1f));   // SYNC
        if (i % 70 == 0) e->command(cmd(Cmd::SetParam, 0, 0, 7, 0, 0, float((i / 70) % 4) / 4.0f + 0.1f));   // PLAY
        if (i % 90 == 0) e->command(cmd(Cmd::SetParam, 0, 0, 6, 0, 0, float((i / 90) % 6) / 6.0f + 0.05f));  // SLICES
        if (i % 110 == 0) e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 80.0f + float(i % 7) * 15.0f));
        if (i % 4 == 0) e->command(cmd(Cmd::NoteOn, 0, 0, 0, 48 + (i * 7) % 24, 30 + i % 90));
        if (i % 6 == 0) e->command(cmd(Cmd::NoteOff, 0, 0, 0, 48 + (i * 5) % 24));
        if (i == 300) e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Kick)));
        if (i == 320) e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Loop)));
        if (i == 450) {
            g_forbid = false;
            store.retire(1);   // the storage thread's side
            g_forbid = true;
        }
        e->render(buf, Engine::kBlock);
    }
    g_forbid = false;
    std::printf("engine: allocations on the audio path with a LOOP: %d\n", g_allocs);
    CHECK(g_allocs == 0);
    delete e;
}

}  // namespace

int main() {
    test_auto_and_registry();
    test_repitch();
    test_beats();
    test_smooth();
    test_slices();
    test_gate_and_stop();
    test_live_grid();
    test_clicks();
    test_stereo();
    test_engine();
    return finish("test_machines_loop");
}
