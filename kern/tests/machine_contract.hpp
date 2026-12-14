// The machine contract, as a test any machine runs (docs/concept/52-machine-sdk.md §4, ADR-0012 stage B).
//
// `contract::run(spec, make)` checks, on a machine and on a fresh twin of it, what machines/sdk/
// machine_api.hpp promises the engine:
//
//   silent     a prepared machine that was never triggered adds exactly 0 and says inactive
//   sounds     a trig makes sound that is finite and bounded, and the machine says active while it does
//   frame      a trig `frame` frames into a block adds nothing before that frame
//   release    release(note) and release_all() end a held note: the machine goes inactive in finite time
//   kill       kill_all() is a hard cut: the next block adds exactly 0 and the machine is inactive
//   fuzz       random bytes for all parameters, changed while a note sounds (the engine re-prepares
//              every time a knob moves), single notes and chords, notes 0-127, velocity 1 and 127:
//              every sample finite and bounded, in mono and (a PolyMachine) in stereo
//   twin       the same trigs and parameters give bit-identical samples on a fresh instance
//   alloc      none of the above calls operator new (the replacement below counts it)
//   names      param_name has three characters or fewer for each of the 16 knobs; used_params 1-16
//
// and prints the cost: microseconds to render one 64-frame block of eight held notes (on the host,
// to compare machines with each other; the Force's figure is measured on the Force, 14 MR4).
//
// Include it from ONE translation unit per test binary: it replaces the global operator new to count
// allocations, as tests/test_engine_noalloc.cpp does.
#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <vector>

#include "engine_check.hpp"
#include "machines/sdk/machine_api.hpp"

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif
namespace kern::test::contract {
inline bool g_forbid = false;
inline int g_allocs = 0;
}  // namespace kern::test::contract
void* operator new(std::size_t n) {
    if (kern::test::contract::g_forbid) kern::test::contract::g_allocs++;
    void* p = std::malloc(n ? n : 1);
    if (p == nullptr) std::abort();
    return p;
}
void* operator new[](std::size_t n) { return operator new(n); }
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
    if (kern::test::contract::g_forbid) kern::test::contract::g_allocs++;
    return std::malloc(n ? n : 1);
}
void* operator new[](std::size_t n, const std::nothrow_t& t) noexcept { return operator new(n, t); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

namespace kern::test::contract {

constexpr int kBlock = int(KERN_BLOCK_FRAMES);

struct Spec {
    const char* name = "?";
    float rate = 44100.0f;
    bool makes_sound = true;                 // plays by itself after a trig (false: MIDI, a sampler with no sample)
       // set when it renders stereo too (the engine's wide path)
    mach::TrackParams defaults{};            // what a new track of it plays (every byte 64 if you set none)
    int fuzz_sets = 16;
    float peak_limit = 64.0f;                // a sample above this is a bug, however loud a knob is meant to be
    bool exempt_hard_cut = false;            // kill_all leaves a tail (a machine that says so in its header)
    bool exempt_frame = false;               // a trig's frame is not honoured to the sample (say why in the machine's header)
    bool exact_replay = true;                // after init(), the same trigs give the same bits (rule 6)
    bool strict_names = true;                // param_name is 1-3 characters (the UI's encoder labels)
};

inline mach::Trig trig(int note, int velocity = 100, uint32_t gate = 0, uint32_t frame = 0, bool held = false) {
    mach::Trig t;
    t.note = uint8_t(note);
    t.velocity = uint8_t(velocity);
    t.gate_frames = gate;
    t.frame = frame;
    t.held = held;
    return t;
}

// A deterministic stream of bytes (an LCG), so a failure reproduces.
struct Bytes {
    uint32_t s;
    explicit Bytes(uint32_t seed) : s(seed * 2654435761u + 12345u) {}
    uint8_t next() {
        s = s * 1664525u + 1013904223u;
        return uint8_t((s >> 24) & 127u);
    }
};

inline bool finite_bounded(const float* a, int n, float limit, float* peak = nullptr) {
    bool ok = true;
    float p = 0.0f;
    for (int i = 0; i < n; i++) {
        if (!std::isfinite(a[i]) || std::fabs(a[i]) > limit) ok = false;
        if (std::isfinite(a[i])) p = std::fmax(p, std::fabs(a[i]));
    }
    if (peak) *peak = std::fmax(*peak, p);
    return ok;
}

inline bool all_zero(const float* a, int n) {
    for (int i = 0; i < n; i++)
        if (a[i] != 0.0f) return false;
    return true;
}

// One block through the mono path, or the stereo one (L then R in `out`, 2 * kBlock).
inline void block_mono(mach::Machine& m, float* out) {
    std::memset(out, 0, sizeof(float) * kBlock);
    m.render_add(out, kBlock);
}
inline void block_stereo(mach::PolyMachine& m, float* out) {
    std::memset(out, 0, sizeof(float) * 2 * kBlock);
    m.render_add_stereo(out, out + kBlock, kBlock);
}

// Runs every check. `make` returns a fresh, initialised machine each call (never a machine used before);
// `drop` gives one back (a no-op for machines that live in a bank); `as_poly` returns a Machine's
// PolyMachine face, or nullptr, so the stereo path is checked too. Machines are prepared with spec.defaults.
template <class Make, class Drop, class AsPoly>
void run(const Spec& spec, Make make, Drop drop, AsPoly as_poly) {
    const int fails_before = g_fail;
    const char* name = spec.name;
    float cost_us = 0.0f;
    float peak = 0.0f;
    float buf[2 * kBlock];

    mach::Machine* m = make();
    m->prepare(spec.defaults);

    // names
    CHECK(m->used_params() >= 1 && m->used_params() <= mach::kParams);
    for (int i = 0; i < mach::kParams; i++) {
        const char* n = m->param_name(i);
        const bool ok = n != nullptr && std::strlen(n) >= (spec.strict_names ? 1u : 0u) &&
                        std::strlen(n) <= (spec.strict_names ? 3u : 10u);
        CHECK(ok);
        if (!ok) std::printf("  %s: param_name(%d) is \"%s\"\n", name, i, n ? n : "(null)");
    }

    g_allocs = 0;
    g_forbid = true;

    // silent
    CHECK(!m->active());
    for (int b = 0; b < 4; b++) {
        block_mono(*m, buf);
        CHECK(all_zero(buf, kBlock));
    }

    // sounds, active while it does, bounded
    m->trigger(trig(60, 100, 0, 0, true));
    bool loud = false;
    bool was_active = false;
    for (int b = 0; b < 200; b++) {
        block_mono(*m, buf);
        CHECK(finite_bounded(buf, kBlock, spec.peak_limit, &peak));
        loud = loud || !all_zero(buf, kBlock);
        was_active = was_active || m->active();
    }
    if (spec.makes_sound) {
        CHECK(loud);
        CHECK(was_active);
        CHECK(peak > 1e-4f);
        if (!loud) std::printf("  %s: a trig made no sound\n", name);
    }

    // release(note): a held note ends in finite time
    m->release(60);
    int blocks = 0;
    while (m->active() && blocks < 20 * 44100 / kBlock) {
        block_mono(*m, buf);
        CHECK(finite_bounded(buf, kBlock, spec.peak_limit));
        blocks++;
    }
    CHECK(!m->active());
    if (m->active()) std::printf("  %s: still active 20 s after release(60)\n", name);

    // release_all(): a long gate ends too
    m->trigger(trig(64, 100, 44100u * 600u));
    for (int b = 0; b < 10; b++) block_mono(*m, buf);
    m->release_all();
    blocks = 0;
    while (m->active() && blocks < 20 * 44100 / kBlock) {
        block_mono(*m, buf);
        blocks++;
    }
    CHECK(!m->active());
    if (m->active()) std::printf("  %s: still active 20 s after release_all()\n", name);

    // kill: a hard cut
    m->trigger(trig(67, 110, 44100u * 600u));
    for (int b = 0; b < 10; b++) block_mono(*m, buf);
    m->kill_all();
    block_mono(*m, buf);
    if (!spec.exempt_hard_cut) CHECK(all_zero(buf, kBlock));
    if (!spec.exempt_hard_cut) CHECK(!m->active());
    if (!all_zero(buf, kBlock) && !spec.exempt_hard_cut) std::printf("  %s: kill_all left a tail\n", name);

    // frame: nothing before the trig's frame
    if (spec.makes_sound) {
        m->kill_all();
        for (int b = 0; b < 8; b++) block_mono(*m, buf);   // a tail of a post stage (an ensemble, a rotary speaker) ends
        m->trigger(trig(60, 100, 0, 40, true));
        block_mono(*m, buf);
        bool early = false;
        for (int i = 0; i < 40; i++) early = early || buf[i] != 0.0f;
        if (!spec.exempt_frame) CHECK(!early);
        if (early && !spec.exempt_frame) std::printf("  %s: sound before the trig's frame\n", name);
        m->kill_all();
    }

    // fuzz: random bytes, moved while notes sound, single notes and a chord, extreme notes
    {
        static const int kNotes[] = {0, 24, 60, 96, 127};
        Bytes rnd(7);
        for (int set = 0; set < spec.fuzz_sets; set++) {
            mach::TrackParams p{};
            for (int i = 0; i < mach::kTrackParams; i++) p.v[i] = rnd.next();
            m->prepare(p);
            const int note = kNotes[set % 5];
            const int vel = (set & 1) ? 127 : 1;
            if (set % 4 == 3) {   // a chord
                for (int k = 0; k < 4; k++) m->trigger(trig(note > 100 ? note - 7 * k : note + 4 * k, vel, 0, 0, true));
            } else {
                m->trigger(trig(note, vel, 0, 0, true));
            }
            for (int b = 0; b < 40; b++) {
                if (b % 4 == 0) {   // a knob moves while it sounds
                    for (int i = 0; i < mach::kTrackParams; i++)
                        if (rnd.next() < 40) p.v[i] = rnd.next();
                    m->prepare(p);
                }
                block_mono(*m, buf);
                CHECK(finite_bounded(buf, kBlock, spec.peak_limit));
                if (!finite_bounded(buf, kBlock, spec.peak_limit)) {
                    std::printf("  %s: fuzz set %d block %d not finite or over %.0f\n", name, set, b, double(spec.peak_limit));
                    break;
                }
            }
            m->release_all();
            for (int b = 0; b < 20; b++) {
                block_mono(*m, buf);
                CHECK(finite_bounded(buf, kBlock, spec.peak_limit));
            }
            m->kill_all();
        }
        m->prepare(spec.defaults);
    }

    g_forbid = false;
    CHECK(g_allocs == 0);
    if (g_allocs != 0) std::printf("  %s: %d allocation(s) on the audio path\n", name, g_allocs);

    // twin: the same notes after init() give the same samples, bit for bit, and a repeated prepare changes nothing.
    {
        mach::Machine* x = make();
        std::vector<float> first, second;
        for (int pass = 0; pass < 2; pass++) {
            x->init(spec.rate);
            x->prepare(spec.defaults);
            if (pass == 1) x->prepare(spec.defaults);
            Bytes ra(11);
            float a[kBlock];
            std::vector<float>& rec = pass == 0 ? first : second;
            for (int b = 0; b < 80; b++) {
                if (b % 8 == 0) {
                    const int n = 40 + int(ra.next() % 40), v = 50 + int(ra.next() % 70), f = int(ra.next() % kBlock);
                    x->trigger(trig(n, v, 3000u, uint32_t(f)));
                }
                block_mono(*x, a);
                rec.insert(rec.end(), a, a + kBlock);
            }
        }
        const bool same = first.size() == second.size() &&
                          std::memcmp(first.data(), second.data(), first.size() * sizeof(float)) == 0;
        if (spec.exact_replay) CHECK(same);
        if (!same && spec.exact_replay) std::printf("  %s: init() then the same trigs gives different samples\n", name);
        drop(x);
    }

    // stereo path of a PolyMachine, on a fresh instance
    mach::Machine* sm = make();
    mach::PolyMachine* poly = as_poly(sm);
    if (poly != nullptr) {
        float st[2 * kBlock];
        poly->prepare(spec.defaults);
        poly->trigger(trig(60, 100, 0, 0, true));
        poly->trigger(trig(64, 100, 0, 0, true));
        bool loud_st = false;
        for (int b = 0; b < 120; b++) {
            block_stereo(*poly, st);
            CHECK(finite_bounded(st, 2 * kBlock, spec.peak_limit));
            loud_st = loud_st || !all_zero(st, 2 * kBlock);
        }
        if (spec.makes_sound) CHECK(loud_st);
        poly->release_all();
        blocks = 0;
        while (poly->active() && blocks < 20 * 44100 / kBlock) {
            block_stereo(*poly, st);
            blocks++;
        }
        CHECK(!poly->active());
        poly->kill_all();
        // The budget questions answer without crashing, for every note.
        for (int n = 0; n < 128; n += 9) {
            (void)poly->would_add_voice(uint8_t(n));
            float lvl = 0.0f;
            (void)poly->quietest_voice(lvl);
            (void)poly->budget_voices();
        }
    }

    // cost: eight held notes, the median of 200 blocks
    if (spec.makes_sound) {
        m->kill_all();
        m->prepare(spec.defaults);
        for (int k = 0; k < 8; k++) m->trigger(trig(48 + 3 * k, 100, 44100u * 600u));
        for (int b = 0; b < 20; b++) block_mono(*m, buf);   // warm up
        std::vector<float> us;
        for (int b = 0; b < 200; b++) {
            const auto t0 = std::chrono::steady_clock::now();
            block_mono(*m, buf);
            const auto t1 = std::chrono::steady_clock::now();
            us.push_back(float(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()) * 0.001f);
        }
        std::sort(us.begin(), us.end());
        cost_us = us[us.size() / 2];
        m->kill_all();
    }

    drop(sm);
    drop(m);
    std::printf("  %-12s %s  %7.1f us / 64-frame block, 8 notes (host)\n", name, g_fail == fails_before ? "ok  " : "FAIL",
                double(cost_us));
}


// For machines with no stereo path to check.
template <class Make, class Drop>
void run(const Spec& spec, Make make, Drop drop) {
    run(spec, make, drop, [](mach::Machine*) -> mach::PolyMachine* { return nullptr; });
}

}  // namespace kern::test::contract
