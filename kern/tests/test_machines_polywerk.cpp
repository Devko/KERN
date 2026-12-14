// PolyWerk's vendored DSP (third_party/polywerk) under KERN's conditions, before it becomes a machine
// (docs/concept/12-werk-synths.md, W1): 44.1 kHz, 64-frame blocks, KERN's compiler flags.
//
//   render    every filter type in each engine mode: finite, a sane peak, no DC. Dirty is the exception:
//             its saturation inside the filter loop is asymmetric and leaves a steady offset, measured
//             2026-12-12 at up to 12% of the RMS on an 8-note chord (LP12, RES 0.8) and 2-4% on one
//             note. The bound below pins that; the KERN machine adds a DC blocker (12 §3, W2).
//   release   every voice ends after its release
//   same      two instances fed the same notes render the same samples
//   noalloc   nothing allocates after construction: notes, patches, renders, a reset
//
// And the machine around it (machines/werk/polywerk.*, 12 §3, W2; not wired into the engine yet):
//
//   tables    all 30 built-in tables build and publish
//   pool      kSize synths, a fifth acquire gets none, give_back frees one
//   knobs     at their centre the knobs leave a preset as it is; away from it they move it in range
//   presets   all 205 factory presets sound through the machine: finite, no DC, not silent
//   machine   a trig sounds from its frame; held, gated and one-shot notes let go when they should;
//             the machine goes quiet; a Dirty chord leaves no DC; no allocation while it plays
//
// With KERN_QUALITY_BENCH=1 it also times 8 voices x 1 / x 4 / x 8 unison (us per 64-frame block on
// this host; the Force's numbers come from the device bench, W5).
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

// The replacement operators below pair malloc with free on purpose; GCC cannot see that.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif

#include "core/params.hpp"
#include "machines/werk/polywerk.hpp"
#include "third_party/polywerk/dsp/synth.h"

namespace {

int g_fail = 0, g_checks = 0;
#define CHECK(c)                                                                       \
    do {                                                                               \
        g_checks++;                                                                    \
        if (!(c)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); \
            ++g_fail;                                                                  \
        }                                                                              \
    } while (0)

bool g_forbid = false;
int g_allocs = 0;

constexpr float kRate = 44100.0f;
constexpr int kBlock = 64;
constexpr int kChord[] = {48, 55, 60, 64, 67, 72, 76, 79};

struct Stats {
    double peak = 0.0, sum = 0.0, sq = 0.0;
    long n = 0, bad = 0;
    void add(float x) {
        if (!std::isfinite(x)) { bad++; return; }
        peak = std::fmax(peak, std::fabs(double(x)));
        sum += x;
        sq += double(x) * x;
        n++;
    }
    double mean() const { return n ? sum / double(n) : 0.0; }
    double rms() const { return n ? std::sqrt(sq / double(n)) : 0.0; }
};

// Holds `notes` for `held` seconds, then lets go and renders `tail` seconds more.
Stats play(pf::Synth& s, const int* notes, int count, float held, float tail, float* trace = nullptr) {
    static float L[kBlock], R[kBlock];
    Stats st;
    for (int i = 0; i < count; i++) s.noteOn(notes[i], 100);
    const int on = int(held * kRate) / kBlock, off = int(tail * kRate) / kBlock;
    for (int b = 0; b < on + off; b++) {
        if (b == on)
            for (int i = 0; i < count; i++) s.noteOff(notes[i]);
        s.render(L, R, kBlock);
        for (int i = 0; i < kBlock; i++) {
            st.add(L[i]);
            st.add(R[i]);
            if (trace) trace[b * kBlock + i] = L[i];
        }
    }
    return st;
}

pf::Patch base() {
    pf::Patch p;
    p.osc[0].unison = 4;
    p.osc[1].level = 0.5f;
    p.osc[1].wave = pf::OW_SAW;
    p.osc[1].pitch = 7.0f;
    p.env[0].r = 0.2f;
    return p;
}

void test_render() {
    for (int type = pf::F_OFF; type < pf::kNumFilterModes; type++) {
        for (int engine : {int(pf::EN_CLEAN), int(pf::EN_NORMAL), int(pf::EN_DIRTY)}) {
            const double dc = engine == pf::EN_DIRTY ? 0.1 : 0.01;
            pf::Synth s(kRate);
            pf::Patch p = base();
            p.engine = engine;
            p.flt[0].type = type;
            p.flt[0].res = 0.8f;
            p.flt[0].drive = 0.5f;
            s.setPatch(p);
            const Stats st = play(s, kChord, 8, 1.0f, 0.5f);
            if (st.bad || st.peak < 0.01 || st.peak > 4.0 || std::fabs(st.mean()) > dc)
                std::fprintf(stderr, "filter %d engine %d: peak %.3f mean %.4f bad %ld\n", type, engine, st.peak,
                             st.mean(), st.bad);
            CHECK(st.bad == 0);
            CHECK(st.peak > 0.01 && st.peak < 4.0);
            CHECK(std::fabs(st.mean()) < dc);
        }
    }
}

void test_release() {
    pf::Synth s(kRate);
    s.setPatch(base());
    play(s, kChord, 8, 0.5f, 0.0f);
    CHECK(s.activeVoices() == 8);
    play(s, kChord, 0, 0.0f, 1.5f);
    for (int i = 0; i < 8; i++) s.noteOff(kChord[i]);
    play(s, kChord, 0, 0.0f, 1.5f);
    CHECK(s.activeVoices() == 0);
}

void test_same() {
    static float a[2 * 44100], b[2 * 44100];
    pf::Synth s1(kRate), s2(kRate);
    s1.setPatch(base());
    s2.setPatch(base());
    play(s1, kChord, 8, 1.0f, 0.5f, a);
    play(s2, kChord, 8, 1.0f, 0.5f, b);
    int diff = 0;
    for (int i = 0; i < int(1.5f * kRate) / kBlock * kBlock; i++) diff += a[i] != b[i];
    CHECK(diff == 0);
}

void test_noalloc() {
    pf::Synth s(kRate);
    pf::Patch p = base();
    s.setPatch(p);
    g_allocs = 0;
    g_forbid = true;
    play(s, kChord, 8, 0.5f, 0.2f);
    p.flt[0].type = pf::F_COMB_PLUS;
    p.flt[1].type = pf::F_VOWEL;
    p.osc[0].unison = 8;
    s.setPatch(p);
    play(s, kChord, 8, 0.5f, 0.2f);
    s.reset();
    play(s, kChord, 4, 0.2f, 0.2f);
    g_forbid = false;
    if (g_allocs) std::fprintf(stderr, "noalloc: %d allocations after construction\n", g_allocs);
    CHECK(g_allocs == 0);
}

// --- the machine (machines/werk/polywerk.*) --------------------------------------------------

using kern::mach::PolyWerk;
using kern::mach::PolyWerkPool;
using kern::mach::PolyWerkPresets;
using kern::mach::PolyWerkTables;

PolyWerkTables* g_tables = nullptr;

// One block of the machine in stereo; returns the block's samples in L, R.
void block(PolyWerk& m, float* L, float* R) {
    for (int i = 0; i < kBlock; i++) L[i] = R[i] = 0.0f;
    m.render_add_stereo(L, R, kBlock);
}

kern::mach::Trig trig(int note, uint32_t frame, uint32_t gate, bool held = false) {
    kern::mach::Trig t;
    t.note = uint8_t(note);
    t.velocity = 100;
    t.frame = frame;
    t.gate_frames = gate;
    t.held = held;
    return t;
}

bool gate_of(const PolyWerk& m, int note) {
    for (int i = 0; i < pf::kMaxVoices; i++) {
        const auto v = m.synth()->voiceInfo(i);
        if (v.active && v.gate && v.note == note) return true;
    }
    return false;
}

void test_tables() {
    g_tables = new PolyWerkTables;
    CHECK(g_tables->get(5) == nullptr);
    CHECK(g_tables->build_all() == PolyWerkTables::kCount);
    for (int i = 0; i < PolyWerkTables::kCount; i++) CHECK(g_tables->get(i) != nullptr);
    CHECK(g_tables->get(0) == &pf::classicBuiltin());
}

void test_pool() {
    PolyWerkPool pool;
    pool.init(kRate);
    pf::Synth* s[PolyWerkPool::kSize];
    for (auto& p : s) {
        p = pool.acquire();
        CHECK(p != nullptr);
    }
    CHECK(pool.acquire() == nullptr);
    CHECK(pool.free_count() == 0);
    pool.give_back(s[1]);
    CHECK(pool.free_count() == 1);
    CHECK(pool.acquire() == s[1]);
}

// The knobs at their centre (64) leave a preset exactly as it is; away from it they move it, within
// range. WAVE and UNISON's first choice is the preset's own.
void test_knobs() {
    const PolyWerkPresets presets;
    CHECK(PolyWerkPresets::kCount == 205);
    CHECK(kern::polywerk_preset_count() == PolyWerkPresets::kCount);   // core's names, the same list
    CHECK(std::strcmp(kern::polywerk_preset_name(2), "INIT POLY") == 0);
    for (int i = 0; i < PolyWerkPresets::kCount; i += 17) {
        const pf::Patch& base = presets.get(i)->patch;
        pf::Patch p = base;
        for (int k = 0; k < PolyWerk::kKnobs; k++) {
            const uint8_t centre = k == PolyWerk::kWave ? PolyWerk::wave_byte(0) : (k == PolyWerk::kUnison ? 0 : 64);
            CHECK(PolyWerk::apply_knob(p, k, centre, g_tables) == -1);
        }
        CHECK(std::memcmp(&p, &base, sizeof p) == 0);
    }
    CHECK(PolyWerk::offset(64) == 0.0f);
    CHECK(PolyWerk::offset(0) == -1.0f && PolyWerk::offset(127) == 1.0f);
    pf::Patch p;
    PolyWerk::apply_knob(p, PolyWerk::kCutoff, 127, g_tables);
    CHECK(std::fabs(p.flt[0].cutoffHz - 16.0f * pf::Patch{}.flt[0].cutoffHz) < 1.0f);
    PolyWerk::apply_knob(p, PolyWerk::kCutoff, 127, g_tables);
    CHECK(p.flt[0].cutoffHz == 20000.0f);
    PolyWerk::apply_knob(p, PolyWerk::kReso, 0, g_tables);
    CHECK(p.flt[0].res == 0.0f);
    for (int c = 1; c < PolyWerk::kWaves; c++) {
        pf::Patch q;
        const int t = PolyWerk::apply_knob(q, PolyWerk::kWave, PolyWerk::wave_byte(c), g_tables);
        if (c <= PolyWerk::kClassicWaves) {
            CHECK(t == -1);
            CHECK(q.osc[0].wave == pf::OW_SINE + c - 1);
        } else {
            CHECK(t == c - 1 - PolyWerk::kClassicWaves);
            CHECK(q.osc[0].wave == pf::OW_TABLE);
            CHECK(q.osc[0].table == g_tables->get(t));
        }
    }
    for (int u = 1; u <= PolyWerk::kMaxUnison; u++) {
        pf::Patch q;
        PolyWerk::apply_knob(q, PolyWerk::kUnison, uint8_t((u * 128 + 64) / PolyWerk::kUnisonChoices), g_tables);
        CHECK(q.osc[0].unison == u);
    }
}

// Every factory preset plays through the machine: sound, finite, no DC, and it lets go.
void test_presets() {
    static float L[kBlock], R[kBlock];
    const PolyWerkPresets presets;
    PolyWerkPool pool;
    pool.init(kRate);
    PolyWerk m;
    m.init(kRate);
    m.set_tables(g_tables);
    m.attach(pool.acquire());
    kern::mach::TrackParams tp{};
    for (int k = 0; k < PolyWerk::kKnobs; k++) tp.set(PolyWerk::kKnobByte[k], 64);
    tp.set(PolyWerk::kKnobByte[PolyWerk::kWave], PolyWerk::wave_byte(0));
    tp.set(PolyWerk::kKnobByte[PolyWerk::kUnison], 0);
    m.prepare(tp);
    int silent = 0, loud = 0, bad = 0, dc = 0;
    for (int i = 0; i < PolyWerkPresets::kCount; i++) {
        m.kill_all();
        m.set_preset(presets.get(i));
        CHECK(m.patch().osc[0].unison <= PolyWerk::kMaxUnison);
        for (int n : {48, 55, 60}) m.trigger(trig(n, 0, uint32_t(0.6f * kRate)));
        double peak = 0.0, sum = 0.0;
        long count = 0;
        for (int b = 0; b < int(1.0f * kRate) / kBlock; b++) {
            block(m, L, R);
            for (int j = 0; j < kBlock; j++) {
                if (!std::isfinite(L[j]) || !std::isfinite(R[j])) bad++;
                peak = std::fmax(peak, std::fmax(std::fabs(double(L[j])), std::fabs(double(R[j]))));
                sum += L[j];
                count++;
            }
        }
        if (peak < 0.003) {
            silent++;
            std::fprintf(stderr, "preset %d: silent (peak %.5f)\n", i, peak);
        }
        if (peak > 4.0) {
            loud++;
            std::fprintf(stderr, "preset %d: peak %.2f\n", i, peak);
        }
        if (std::fabs(sum / double(count)) > 0.01) {
            dc++;
            std::fprintf(stderr, "preset %d: mean %.4f\n", i, sum / double(count));
        }
    }
    CHECK(bad == 0);
    CHECK(silent == 0);
    CHECK(loud == 0);
    CHECK(dc == 0);
}

void test_machine() {
    static float L[kBlock], R[kBlock];
    PolyWerkPool pool;
    pool.init(kRate);
    static kern::mach::PolyWerkPreset base;
    base.patch.env[0].a = 0.0f;
    base.patch.env[0].r = 0.05f;
    base.patch.osc[0].wave = pf::OW_SQUARE;
    base.patch.osc[0].unison = 8;   // capped to 4 by the machine
    PolyWerk m;
    m.init(kRate);
    m.set_tables(g_tables);
    m.set_preset(&base);
    m.attach(pool.acquire());
    CHECK(m.synth() != nullptr);
    CHECK(m.patch().osc[0].unison == PolyWerk::kMaxUnison);
    CHECK(!m.active());

    // Sample accuracy: silence up to the trig's frame, sound from it.
    m.trigger(trig(60, 37, 0, true));
    block(m, L, R);
    float before = 0.0f, after = 0.0f;
    for (int i = 0; i < 37; i++) before = std::fmax(before, std::fabs(L[i]));
    for (int i = 37; i < kBlock; i++) after = std::fmax(after, std::fabs(L[i]));
    CHECK(before == 0.0f);
    CHECK(after > 0.0f);   // the attack starts from 0 on the trig's frame: small in its first frames
    CHECK(gate_of(m, 60));
    block(m, L, R);
    float next = 0.0f;
    for (int i = 0; i < kBlock; i++) next = std::fmax(next, std::fabs(L[i]));
    CHECK(next > 0.05f);

    // A held note ends with release().
    m.release(60);
    block(m, L, R);
    CHECK(!gate_of(m, 60));

    // A gate lets go on its frame: 1000 frames from frame 10 is frame 50 of the 16th block.
    m.trigger(trig(64, 10, 1000));
    for (int b = 0; b < 15; b++) block(m, L, R);
    CHECK(gate_of(m, 64));
    block(m, L, R);
    CHECK(!gate_of(m, 64));

    // A one-shot (no gate, no release coming) lets go after attack and decay (0 + 0.4 s here).
    m.trigger(trig(67, 0, 0));
    for (int b = 0; b < int(0.3f * kRate) / kBlock; b++) block(m, L, R);
    CHECK(gate_of(m, 67));
    for (int b = 0; b < int(0.2f * kRate) / kBlock; b++) block(m, L, R);
    CHECK(!gate_of(m, 67));

    // Everything rings out, the DC blocker's tail too, and the machine goes quiet.
    for (int b = 0; b < int(2.0f * kRate) / kBlock && m.active(); b++) block(m, L, R);
    CHECK(!m.active());

    // DC: a Dirty chord through the machine leaves no offset (12 §3.9).
    static kern::mach::PolyWerkPreset dirty;
    dirty.patch.engine = pf::EN_DIRTY;
    dirty.patch.flt[0].type = pf::F_LP12;
    dirty.patch.flt[0].res = 0.8f;
    m.set_preset(&dirty);
    kern::mach::TrackParams tp{};
    for (int k = 0; k < PolyWerk::kKnobs; k++) tp.set(PolyWerk::kKnobByte[k], 64);
    tp.set(PolyWerk::kKnobByte[PolyWerk::kWave], PolyWerk::wave_byte(0));
    tp.set(PolyWerk::kKnobByte[PolyWerk::kUnison], 0);
    m.prepare(tp);
    CHECK(m.patch().engine == pf::EN_DIRTY);
    CHECK(std::fabs(m.patch().flt[0].res - 0.8f) < 0.01f);
    g_allocs = 0;
    g_forbid = true;
    for (int n : kChord) m.trigger(trig(n, 0, 0, true));
    double sum = 0.0, sq = 0.0;
    long count = 0;
    for (int b = 0; b < int(3.0f * kRate) / kBlock; b++) {
        if (b == 5) {   // a knob turn and the LFO on TUNE, mid-note
            tp.set(PolyWerk::kKnobByte[PolyWerk::kCutoff], 90);
            m.prepare(tp);
            m.set_pitch_mod(0.5f);
        }
        block(m, L, R);
        if (b > int(1.0f * kRate) / kBlock)
            for (int i = 0; i < kBlock; i++) {
                sum += L[i];
                sq += double(L[i]) * L[i];
                count++;
            }
    }
    g_forbid = false;
    const double mean = sum / double(count), rms = std::sqrt(sq / double(count));
    if (std::fabs(mean) > 0.002) std::fprintf(stderr, "machine: Dirty chord mean %.4f rms %.4f\n", mean, rms);
    CHECK(rms > 0.05);
    CHECK(std::fabs(mean) < 0.002);
    CHECK(g_allocs == 0);
    m.kill_all();
    CHECK(m.synth()->activeVoices() == 0);
    pool.give_back(m.detach());
    CHECK(m.synth() == nullptr);
    CHECK(pool.free_count() == PolyWerkPool::kSize);
}

// Review 2026-12-12 (docs/reviews): WK-2, a table built after the last prepare is taken at the
// next render, not when a knob next moves; WK-9, more long gates than the table holds still all
// end (a dropped gate left its voice sounding for good).
void test_review() {
    static float L[kBlock], R[kBlock];
    PolyWerkPool pool;
    pool.init(kRate);
    auto* late = new PolyWerkTables;   // not built yet
    static kern::mach::PolyWerkPreset want;
    want.table[0] = 5;
    PolyWerk m;
    m.init(kRate);
    m.set_tables(late);
    m.set_preset(&want);
    m.attach(pool.acquire());
    kern::mach::TrackParams tp;
    for (auto& b : tp.v) b = 64;
    tp.v[1] = PolyWerk::wave_byte(0);   // WAVE: the preset's
    tp.v[8] = 0;                        // UNISON: the preset's
    m.prepare(tp);
    CHECK(m.patch().osc[0].table == nullptr);   // Classic until it is built
    CHECK(late->build_all() == PolyWerkTables::kCount);
    block(m, L, R);
    CHECK(m.patch().osc[0].table == late->get(5));

    static kern::mach::PolyWerkPreset quick;
    quick.patch.env[0].r = 0.05f;
    m.set_preset(&quick);
    for (int n = 0; n < 40; n++) m.trigger(trig(30 + n, 0, 2000));   // 40 gates of 45 ms; the table holds 32
    for (int b = 0; b < 1000 && m.synth()->activeVoices() > 0; b++) block(m, L, R);
    CHECK(m.synth()->activeVoices() == 0);
    m.detach();
    delete late;
}

void bench() {
    static float L[kBlock], R[kBlock];
    for (int unison : {1, 4, 8}) {
        pf::Synth s(kRate);
        pf::Patch p = base();
        p.osc[0].unison = p.osc[1].unison = unison;
        s.setPatch(p);
        for (int n : kChord) s.noteOn(n, 100);
        for (int b = 0; b < 100; b++) s.render(L, R, kBlock);
        const int blocks = 4000;
        const auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < blocks; b++) s.render(L, R, kBlock);
        const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        std::printf("bench: 8 voices x %d unison (both oscillators): %.1f us per 64-frame block on this host\n",
                    unison, us / blocks);
    }
}

}  // namespace

// As tests/test_engine_noalloc.cpp: count what is allocated while g_forbid is set.
void* operator new(std::size_t n) {
    if (g_forbid) g_allocs++;
    void* p = std::malloc(n ? n : 1);
    if (!p) std::abort();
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

int main() {
    test_render();
    test_release();
    test_same();
    test_noalloc();
    test_tables();
    test_pool();
    test_knobs();
    test_presets();
    test_machine();
    test_review();
    if (const char* b = std::getenv("KERN_QUALITY_BENCH"); b && *b == '1') bench();
    std::printf("test_machines_polywerk: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
