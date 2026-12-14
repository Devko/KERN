// SubWerk's vendored DSP (third_party/subwerk) and the SUBWERK machine around it (machines/werk/
// subwerk.*), under KERN's conditions: 44.1 kHz, 64-frame blocks, KERN's compiler flags
// (docs/concept/12-werk-synths.md, W6).
//
//   render    SubWerk's Init on a run of notes across the keyboard: finite, a sane peak, no DC
//   release   the voice goes silent after its release
//   same      two instances (the same unit) fed the same notes render the same samples
//   noalloc   nothing allocates after construction: notes, patches, renders, a reset
//   pool      kSize synths, one more acquire gets none, give_back frees one
//   knobs     at their centre the knobs leave a preset exactly as it is; away from it they move it
//             within range; TUNE moves the pitch by semitones
//   presets   every factory preset sounds through the machine: finite, not silent, no clipping run, no DC
//   machine   a trig sounds from its frame; gated, held and one-shot notes let go when they should;
//             a new step replaces the sounding one; a slid step glides without a new attack; the
//             machine goes quiet; no allocation while it plays
//
// With KERN_QUALITY_BENCH=1 it also times one sounding SubWerk (us per 64-frame block on this host;
// the Force's numbers come from the device bench, W5).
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

#include "machines/werk/subwerk.hpp"
#include "third_party/subwerk/dsp/synth.h"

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

struct Stats {
    double peak = 0.0, sum = 0.0, sq = 0.0;
    long n = 0, bad = 0;
    void add(float x) {
        if (!std::isfinite(x)) {
            bad++;
            return;
        }
        peak = std::fmax(peak, std::fabs(double(x)));
        sum += x;
        sq += double(x) * x;
        n++;
    }
    double mean() const { return n ? sum / double(n) : 0.0; }
    double rms() const { return n ? std::sqrt(sq / double(n)) : 0.0; }
};

// A bass line: `count` notes, each held `held` seconds then let go, then `tail` seconds more.
Stats play(sf::Synth& s, float held, float tail) {
    static float L[kBlock], R[kBlock];
    static const int kLine[] = {36, 48, 43, 31, 55, 60, 38, 50};
    Stats st;
    const int per = int(held * kRate) / kBlock;
    for (int note : kLine) {
        s.noteOn(note, 100);
        for (int b = 0; b < per; b++) {
            s.render(L, R, kBlock);
            for (int i = 0; i < kBlock; i++) {
                st.add(L[i]);
                if (L[i] != R[i]) st.bad++;
            }
        }
        s.noteOff(note);
    }
    for (int b = 0; b < int(tail * kRate) / kBlock; b++) {
        s.render(L, R, kBlock);
        for (int i = 0; i < kBlock; i++) st.add(L[i]);
    }
    return st;
}

void test_render() {
    sf::Synth s(kRate);
    const Stats st = play(s, 0.4f, 0.5f);
    CHECK(st.bad == 0);
    CHECK(st.peak > 0.05 && st.peak < 2.0);
    CHECK(std::fabs(st.mean()) < 0.01 * st.rms() + 1e-4);
    std::printf("render: Init line peak %.3f rms %.4f dc %.5f\n", st.peak, st.rms(), st.mean());
}

void test_release() {
    sf::Synth s(kRate);
    play(s, 0.2f, 2.0f);
    CHECK(s.activeVoices() == 0);
    CHECK(s.info().silent);
}

void test_same() {
    sf::Synth a(kRate), b(kRate);
    a.seed(7);
    b.seed(7);
    float la[kBlock], ra[kBlock], lb[kBlock], rb[kBlock];
    a.noteOn(45, 90);
    b.noteOn(45, 90);
    bool same = true;
    for (int k = 0; k < 400; k++) {
        a.render(la, ra, kBlock);
        b.render(lb, rb, kBlock);
        same = same && std::memcmp(la, lb, sizeof la) == 0;
    }
    CHECK(same);
}

void test_noalloc() {
    sf::Synth s(kRate);
    sf::Patch p;
    p.mixNoise = 0.4f;
    p.mixFeedback = 0.6f;
    p.keyMode = sf::KM_DUO;
    float L[kBlock], R[kBlock];
    g_allocs = 0;
    g_forbid = true;
    s.setPatch(p);
    s.noteOn(40, 100);
    s.noteOn(52, 100);
    for (int k = 0; k < 200; k++) s.render(L, R, kBlock);
    s.noteOff(40);
    s.allNotesOff();
    s.reset();
    s.render(L, R, kBlock);
    g_forbid = false;
    CHECK(g_allocs == 0);
}

void test_pool() {
    kern::mach::SubWerkPool pool;
    pool.init(kRate);
    constexpr int n = kern::mach::SubWerkPool::kSize;
    sf::Synth* got[n] = {};
    for (int i = 0; i < n; i++) {
        got[i] = pool.acquire();
        CHECK(got[i] != nullptr);
    }
    CHECK(pool.acquire() == nullptr);
    CHECK(pool.free_count() == 0);
    pool.give_back(got[3]);
    CHECK(pool.free_count() == 1);
    CHECK(pool.acquire() == got[3]);
}

bool same_patch(const sf::Patch& a, const sf::Patch& b) {
    return a.osc[0].wave == b.osc[0].wave && a.osc[1].wave == b.osc[1].wave && a.mixOsc2 == b.mixOsc2 &&
           a.mixSub == b.mixSub && a.mixNoise == b.mixNoise && a.mixFeedback == b.mixFeedback &&
           a.cutoffHz == b.cutoffHz && a.res == b.res && a.envAmount == b.envAmount && a.drive == b.drive &&
           a.fenv.attack == b.fenv.attack && a.aenv.attack == b.aenv.attack && a.fenv.decay == b.fenv.decay &&
           a.aenv.decay == b.aenv.decay && a.fenv.release == b.fenv.release && a.aenv.release == b.aenv.release &&
           a.tune == b.tune;
}

void test_knobs() {
    using kern::mach::SubWerk;
    kern::mach::SubWerkPresets presets;
    for (int i = 0; i < presets.kCount; i++) {
        sf::Patch p = *presets.get(i);
        for (int k = 0; k < SubWerk::kKnobs; k++) SubWerk::apply_knob(p, k, SubWerk::kCentre);
        CHECK(same_patch(p, *presets.get(i)));
    }
    const sf::Patch base = *presets.get(1);   // Init Bass
    for (int k = 0; k < SubWerk::kKnobs; k++) {
        bool moved = false;   // at one end or the other (a level already at 0 stays there at 0)
        for (uint8_t b : {uint8_t(0), uint8_t(127)}) {
            sf::Patch p = base;
            SubWerk::apply_knob(p, k, b);
            CHECK(p.osc[0].wave >= 0.0f && p.osc[0].wave <= 1.0f && p.osc[1].wave >= 0.0f && p.osc[1].wave <= 1.0f);
            CHECK(p.mixOsc2 >= 0.0f && p.mixOsc2 <= 1.0f && p.mixSub >= 0.0f && p.mixSub <= 1.0f);
            CHECK(p.res >= 0.0f && p.res <= 1.0f && p.drive >= 0.0f && p.drive <= 1.0f);
            CHECK(p.envAmount >= -1.0f && p.envAmount <= 1.0f);
            CHECK(p.cutoffHz >= 20.0f && p.cutoffHz <= 20000.0f);
            CHECK(p.aenv.decay > 0.0f && p.aenv.decay <= 20.0f);
            moved = moved || !same_patch(p, base);
        }
        CHECK(moved);
    }
    sf::Patch p = base;
    SubWerk::apply_knob(p, SubWerk::kTune, 64 + 32);
    CHECK(std::fabs(p.tune - 12.0f) < 1e-4f);
    p = base;
    SubWerk::apply_knob(p, SubWerk::kCutoff, 127);
    CHECK(std::fabs(p.cutoffHz / base.cutoffHz - 16.0f) < 0.01f);   // +4 octaves
}

void prepare_centre(kern::mach::SubWerk& m) {
    kern::mach::TrackParams tp{};
    for (int k = 0; k < kern::mach::SubWerk::kKnobs; k++) tp.v[kern::mach::SubWerk::kKnobByte[k]] = 64;
    m.prepare(tp);
}

void test_presets() {
    using kern::mach::SubWerk;
    kern::mach::SubWerkPresets presets;
    kern::mach::SubWerkPool pool;
    pool.init(kRate);
    static float out[kBlock];
    int silent = 0, loud = 0, offset = 0;
    for (int i = 0; i < presets.kCount; i++) {
        SubWerk m;
        m.init(kRate);
        m.set_unit(uint32_t(i + 1));
        m.attach(pool.acquire());
        m.set_preset(presets.get(i));
        prepare_centre(m);
        Stats st;
        static const int kNotes[] = {36, 43, 48, 55};
        for (int note : kNotes) {
            kern::mach::Trig t;
            t.note = uint8_t(note);
            t.gate_frames = uint32_t(0.3f * kRate);
            m.trigger(t);
            for (int b = 0; b < int(0.4f * kRate) / kBlock; b++) {
                std::memset(out, 0, sizeof out);
                m.render_add(out, kBlock);
                for (float x : out) st.add(x);
            }
        }
        const bool ok_silent = st.rms() > 1e-3, ok_loud = st.peak < 4.0 && st.bad == 0,
                   ok_dc = std::fabs(st.mean()) < 0.05 * st.rms() + 1e-4;
        if (!ok_silent || !ok_loud || !ok_dc)
            std::printf("  preset %d: peak %.3f rms %.4f dc %.5f bad %ld\n", i, st.peak, st.rms(), st.mean(), st.bad);
        silent += !ok_silent;
        loud += !ok_loud;
        offset += !ok_dc;
        pool.give_back(m.detach());
    }
    CHECK(silent == 0);
    CHECK(loud == 0);
    CHECK(offset == 0);
    std::printf("presets: %d played, %d silent, %d too loud, %d offset\n", presets.kCount, silent, loud, offset);
}

void test_machine() {
    using kern::mach::SubWerk;
    kern::mach::SubWerkPool pool;
    pool.init(kRate);
    kern::mach::SubWerkPresets presets;
    SubWerk m;
    m.init(kRate);
    m.set_unit(3);
    m.attach(pool.acquire());
    m.set_preset(presets.get(1));   // Init Bass
    prepare_centre(m);
    float out[kBlock];
    auto block = [&] {
        std::memset(out, 0, sizeof out);
        m.render_add(out, kBlock);
    };

    // From its frame, and not before.
    g_allocs = 0;
    g_forbid = true;
    kern::mach::Trig t;
    t.note = 36;
    t.frame = 20;
    t.gate_frames = 4410;   // 100 ms
    m.trigger(t);
    block();
    bool before = true, after = false;
    for (int i = 0; i < 20; i++) before = before && out[i] == 0.0f;
    for (int i = 20; i < kBlock; i++) after = after || out[i] != 0.0f;
    CHECK(before);
    CHECK(after);
    CHECK(m.synth()->info().gate);
    for (int b = 0; b < 4410 / kBlock + 1; b++) block();
    CHECK(!m.synth()->info().gate);   // the gate let go on its frame
    for (int b = 0; b < int(2.0f * kRate) / kBlock; b++) block();
    CHECK(!m.active());

    // A held note sustains until release.
    t = {};
    t.note = 40;
    t.held = true;
    m.trigger(t);
    for (int b = 0; b < int(1.0f * kRate) / kBlock; b++) block();
    CHECK(m.synth()->info().gate);
    m.release(40);
    block();
    CHECK(!m.synth()->info().gate);
    for (int b = 0; b < int(2.0f * kRate) / kBlock; b++) block();
    CHECK(!m.active());

    // A one-shot lets go by itself.
    t = {};
    t.note = 43;
    m.trigger(t);
    for (int b = 0; b < int(3.0f * kRate) / kBlock; b++) block();
    CHECK(!m.synth()->info().gate);
    for (int b = 0; b < int(2.0f * kRate) / kBlock; b++) block();
    CHECK(!m.active());

    // A new step replaces the sounding one; a slid step glides into its note without a new attack.
    t = {};
    t.note = 36;
    t.gate_frames = 44100;
    m.trigger(t);
    for (int b = 0; b < 100; b++) block();
    t.note = 48;
    m.trigger(t);   // not slid: Init Bass has no glide, so the pitch jumps
    block();
    CHECK(m.synth()->info().note1 == 48 && std::fabs(m.synth()->info().pitch1 - 48.0f) < 1e-3f);
    CHECK(m.synth()->info().held == 1);
    for (int b = 0; b < 100; b++) block();
    const float env_before = m.synth()->info().ampEnv;
    t.note = 60;
    t.slide = true;
    m.trigger(t);
    block();
    const auto in = m.synth()->info();
    CHECK(in.note1 == 60 && in.held == 1);
    CHECK(in.pitch1 > 48.0f && in.pitch1 < 54.0f);       // gliding, not there yet
    CHECK(std::fabs(in.ampEnv - env_before) < 0.05f);   // no new attack from where it was
    for (int b = 0; b < int(0.3f * kRate) / kBlock; b++) block();
    CHECK(std::fabs(m.synth()->info().pitch1 - 60.0f) < 0.01f);
    m.release_all();
    for (int b = 0; b < int(2.0f * kRate) / kBlock; b++) block();
    CHECK(!m.active());

    // TUNE and the LFO's pitch: both reach the synth as Patch::tune.
    m.set_pitch_mod(0.5f);
    CHECK(std::fabs(m.patch().tune - 0.5f) < 1e-6f);
    m.set_pitch_mod(0.0f);
    m.kill_all();
    g_forbid = false;
    CHECK(g_allocs == 0);
    pool.give_back(m.detach());
    CHECK(pool.free_count() == kern::mach::SubWerkPool::kSize);
}

void bench() {
    sf::Synth s(kRate);
    float L[kBlock], R[kBlock];
    s.noteOn(36, 100);
    const int n = 20000;
    const auto a = std::chrono::steady_clock::now();
    for (int i = 0; i < n; i++) s.render(L, R, kBlock);
    const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - a).count() / n;
    std::printf("bench: one note %.2f us per 64-frame block (%.1f%% of %.0f us)\n", us, 100.0 * us / 1451.0, 1451.0);
}

}  // namespace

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
    test_pool();
    test_knobs();
    test_presets();
    test_machine();
    if (const char* b = std::getenv("KERN_QUALITY_BENCH"); b && *b == '1') bench();
    std::printf("test_machines_subwerk: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
