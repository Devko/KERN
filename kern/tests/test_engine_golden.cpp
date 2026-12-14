// Golden renders of the harvested machines, ported from STRATA's tests/test_golden.cpp: every
// drum, VA MONO (with a slide), VA POLY, the insert chain in every filter mode, the mixer with
// its sends, DJ filter, compressor, limiter and duck, beat repeat and the click.
//
// Two passes over the same patches:
//   48 kHz    against STRATA's own stored summaries: the harvest renders what STRATA rendered.
//   44.1 kHz  against KERN's (engine_golden_kern44.inc): a sound change is deliberate.
//
// A deliberate sound change regenerates the 44.1 kHz file after listening:
//   KERN_GOLDEN=print build/desktop-gcc/tests/test_engine_golden > /tmp/g.txt
//   python3 kern/tests/golden_update.py /tmp/g.txt     (rewrites engine_golden_kern44.inc)
// Each render is 24 samples at fixed positions plus the mean square, compared at 1e-7 absolute
// plus 1e-4 relative, as STRATA does.
//
// Where KERN has changed a machine on purpose, the 48 kHz pass can no longer match STRATA and
// skips that render (kKernChanged, with the reason); the 44.1 kHz pass pins the new sound.
// kern/machines/QUALITY.md, "Goldens", lists each change and its measurement.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "machines/buses.hpp"
#include "machines/chain.hpp"
#include "machines/click.hpp"
#include "machines/hat.hpp"
#include "machines/kick.hpp"
#include "machines/perc.hpp"
#include "machines/repeat.hpp"
#include "machines/snare.hpp"
#include "machines/va.hpp"
#include "machines/vapoly.hpp"

using namespace kern::mach;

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

constexpr int kBlk = 64;
constexpr int kPoints = 24;
constexpr int kSummary = kPoints + 1;
constexpr int kFltr = 4;
constexpr int kFx = 12;

struct Golden {
    const char* name;
    float values[kSummary];
};

#include "engine_golden_strata48.inc"
#include "engine_golden_kern44.inc"

// Renders KERN changed deliberately after the harvest: not compared against STRATA at 48 kHz.
const char* const kKernChanged[] = {
    "chain-",   // 2026-12-12: dry, width and send gains glide over ~4 ms (mutes, fader moves)
    "mixer/",   // the same chains; WRM and the 18 Hz subsonic high-pass on the master
    "kick/",    // 2026-12-12 sound pass: DRT a real drive, TON's range, CLK sets the tick, KNK squared
    "repeat/",  // 2026-12-12: press, release and the loop's seam crossfade over 128 frames (clicks)
    "vamono",   // 2026-12-13 (SN21): analogue drift, each oscillator a few cents off its note
    "vapoly",   // the same voice
};
int g_skipped = 0;

bool kern_changed(const char* name) {
    for (const char* prefix : kKernChanged)
        if (std::strncmp(name, prefix, std::strlen(prefix)) == 0) return true;
    return false;
}

float g_rate = 48000.0f;
const Golden* g_table = nullptr;
int g_count = 0;
const char* g_label = "";
int g_compared = 0;
float g_out[2 * 48000];

bool printing() {
    const char* mode = std::getenv("KERN_GOLDEN");
    return mode != nullptr && std::strcmp(mode, "print") == 0 && g_rate != 48000.0f;
}

void summarise(const float* x, int n, float* summary) {
    for (int k = 0; k < kPoints; k++) summary[k] = x[(int64_t(k) * n) / kPoints + 7 % n];
    double sum = 0.0;
    for (int i = 0; i < n; i++) sum += double(x[i]) * double(x[i]);
    summary[kPoints] = float(sum / double(n));
}

void check_golden(const char* name, const float* x, int n) {
    if (g_rate == 48000.0f && kern_changed(name)) {
        g_skipped++;
        return;
    }
    float got[kSummary];
    summarise(x, n, got);
    if (printing()) {
        std::printf("GOLDEN {\"%s\", {", name);
        for (int k = 0; k < kSummary; k++) std::printf("%s%.9g", k ? ", " : "", double(got[k]));
        std::printf("}},\n");
        return;
    }
    const Golden* want = nullptr;
    for (int i = 0; i < g_count; i++)
        if (std::strcmp(g_table[i].name, name) == 0) want = &g_table[i];
    if (want == nullptr) {
        std::fprintf(stderr, "    %s golden %s: none stored\n", g_label, name);
        CHECK(false);
        return;
    }
    g_compared++;
    int wrong = 0;
#if defined(__arm__) || defined(__aarch64__)
    // The goldens were stored on x86-64. armhf's libm (expf, sinf, tanhf) and NEON flush-to-zero
    // round differently; the error grows into small phase drifts, so single sample points move by
    // a few per cent of the render's scale while its energy holds. On ARM: points within 5 % of the
    // largest stored point, energy within 1 %. A real change to a machine moves far more.
    float scale = 0.0f;
    for (int k = 0; k < kPoints; k++) scale = std::fmax(scale, std::fabs(want->values[k]));
#endif
    for (int k = 0; k < kSummary; k++) {
        const float w = want->values[k];
#if defined(__arm__) || defined(__aarch64__)
        const float tolerance = k < kPoints ? 1e-6f + 0.05f * scale : 1e-9f + 0.01f * std::fabs(w);
#else
        const float tolerance = 1e-7f + 1e-4f * (w < 0.0f ? -w : w);
#endif
        const float d = got[k] - w;
        if (!(d <= tolerance && d >= -tolerance)) {
            if (wrong == 0)
                std::fprintf(stderr, "    %s golden %s: value %d is %.9g, stored %.9g\n", g_label, name, k,
                             double(got[k]), double(w));
            wrong++;
        }
    }
    CHECK(wrong == 0);
}

TrackParams patch(int which) {
    TrackParams p{};
    for (int i = 0; i < kParams; i++) p.set(i, which == 0 ? uint8_t(64) : uint8_t((i * 37 + 11 + which * 23) % 128));
    return p;
}

Trig trig(uint8_t note, uint8_t velocity, uint32_t frame, bool accent = false, uint32_t length = 0) {
    Trig t;
    t.note = note;
    t.velocity = velocity;
    t.frame = frame;
    t.accent = accent;
    t.gate_frames = length;
    return t;
}

void render(Machine& m, const TrackParams& params, const Trig* trigs, int count, int frames) {
    for (int i = 0; i < frames; i++) g_out[i] = 0.0f;
    for (int at = 0; at < frames; at += kBlk) {
        m.prepare(params);
        for (int k = 0; k < count; k++) {
            if (int(trigs[k].frame) >= at && int(trigs[k].frame) < at + kBlk) {
                Trig t = trigs[k];
                t.frame = uint32_t(int(t.frame) - at);
                m.trigger(t);
            }
        }
        m.render_add(g_out + at, kBlk);
    }
}

template <typename M>
void golden_machine(const char* name, int which, const Trig* trigs, int count, int frames = 24000) {
    static M machine;
    machine.init(g_rate);
    render(machine, patch(which), trigs, count, frames);
    check_golden(name, g_out, frames);
}

void golden_drums() {
    const Trig hits[] = {trig(60, 110, 0), trig(60, 70, 9000, true), trig(48, 127, 15000)};
    for (int which = 0; which < 2; which++) {
        char name[32];
        std::snprintf(name, sizeof name, "kick/%d", which);
        golden_machine<Kick>(name, which, hits, 3);
        std::snprintf(name, sizeof name, "snare/%d", which);
        golden_machine<Snare>(name, which, hits, 3);
        std::snprintf(name, sizeof name, "hat/%d", which);
        golden_machine<Hat>(name, which, hits, 3);
        std::snprintf(name, sizeof name, "perc/%d", which);
        golden_machine<Perc>(name, which, hits, 3);
    }
}

void golden_vas() {
    const Trig mono[] = {trig(48, 100, 0, false, 6000), trig(55, 120, 8000, true, 0), trig(60, 90, 16000, false, 4000)};
    Trig slid[3] = {mono[0], mono[1], mono[2]};
    slid[2].slide = true;
    const Trig chord[] = {trig(48, 100, 0, false, 9000), trig(55, 100, 0, false, 18000),
                          trig(63, 90, 0, false, 18000), trig(70, 127, 12000, true, 6000)};
    for (int which = 0; which < 2; which++) {
        char name[32];
        std::snprintf(name, sizeof name, "vamono/%d", which);
        golden_machine<VaMono>(name, which, mono, 3);
        std::snprintf(name, sizeof name, "vamono-slide/%d", which);
        golden_machine<VaMono>(name, which, slid, 3);
        std::snprintf(name, sizeof name, "vapoly/%d", which);
        golden_machine<VaPoly>(name, which, chord, 4);
    }
    // KERN only: DRV up, through its anti-aliased input clip (valoops.ti.c, va_drive_ad).
    if (g_rate != 48000.0f) {
        static VaMono va;
        va.init(g_rate);
        TrackParams p = patch(1);
        p.set(kOscFirst + 3, 96);
        render(va, p, mono, 3, 24000);
        check_golden("vamono-drv/1", g_out, 24000);
    }
}

void golden_chain() {
    for (int mode = 0; mode < 7; mode++) {
        TrackParams p = patch(1);
        p.set(kFltr + 0, 90);
        p.set(kFltr + 1, uint8_t(20 + mode * 15));
        p.set(kFltr + 2, 70);
        p.set(kFltr + 3, uint8_t(mode * 21));
        InsertChain chain;
        chain.init(g_rate);
        ChainMix mix;
        mix.level = 0.8f;
        mix.duck = 0.5f;
        static float l[12800], r[12800], a[12800], b[12800], duck[kBlk];
        for (int i = 0; i < kBlk; i++) duck[i] = 0.3f;
        const int frames = 12800;
        for (int at = 0; at < frames; at += kBlk) {
            float mono[kBlk];
            for (int i = 0; i < kBlk; i++) {
                const int n = at + i;
                mono[i] = 0.5f * float((n * 7) % 100 - 50) / 50.0f + (n % 3000 == 0 ? 0.9f : 0.0f);
            }
            ChainOut out;
            out.dry_l = l + at;
            out.dry_r = r + at;
            out.send_a = a + at;
            out.send_b = b + at;
            out.duck = (at / kBlk) % 2 ? duck : nullptr;
            for (int i = 0; i < kBlk; i++) l[at + i] = r[at + i] = a[at + i] = b[at + i] = 0.0f;
            chain.prepare(p, mix);
            chain.process(mono, kBlk, out);
        }
        char name[32];
        std::snprintf(name, sizeof name, "chain-l/%d", mode);
        check_golden(name, l, frames);
        std::snprintf(name, sizeof name, "chain-r/%d", mode);
        check_golden(name, r, frames);
        std::snprintf(name, sizeof name, "chain-a/%d", mode);
        check_golden(name, a, frames);
        std::snprintf(name, sizeof name, "chain-b/%d", mode);
        check_golden(name, b, frames);
    }
}

void golden_mixer() {
    Mixer* mixer = new Mixer;
    mixer->init(g_rate);
    for (int variant = 0; variant < 3; variant++) {
        SendSettings sends;
        sends.delay_feedback = 0.6f;
        sends.delay_to_reverb = 0.4f;
        sends.reverb_decay_s = 3.0f;
        MasterSettings master;
        master.dj = variant == 0 ? -0.5f : (variant == 1 ? 0.6f : 0.0f);
        master.compressor = 0.8f;
        master.limit = 0.5f;
        mixer->set_duck(0.002f, 0.02f, 0.15f);
        const int frames = 24000;
        for (int at = 0; at < frames; at += kBlk) {
            if (at % 6000 == 0) mixer->trigger_duck(0);
            mixer->prepare(sends, master);
            ChainMix mix;
            mix.duck = 0.7f;
            for (int t = 0; t < 2; t++) {
                TrackParams p = patch(t + variant);
                p.set(kFx + 2, 100);
                p.set(kFx + 3, 90);
                mixer->chain(t).prepare(p, mix);
            }
            mixer->begin_block(kBlk);
            for (int t = 0; t < 2; t++) {
                float* mono = mixer->scratch();
                for (int i = 0; i < kBlk; i++) {
                    const int n = at + i;
                    mono[i] = (n % (4000 + t * 1500) < 300) ? float((n * (5 + t)) % 64 - 32) / 40.0f : 0.0f;
                }
                mixer->add_track(t, mono);
            }
            mixer->finish_block(g_out + 2 * at, kBlk);
        }
        char name[32];
        std::snprintf(name, sizeof name, "mixer/%d", variant);
        check_golden(name, g_out, 2 * frames);
    }
    delete mixer;
}

void golden_repeat() {
    BeatRepeat* repeat = new BeatRepeat;
    CHECK(repeat->init(g_rate));
    for (int pitch = 0; pitch < 2; pitch++) {
        repeat->set(3000, pitch != 0);
        const int frames = 24000;
        for (int at = 0; at < frames; at += kBlk) {
            for (int i = 0; i < kBlk; i++) {
                const int n = at + i;
                g_out[2 * n] = float((n * 3) % 200 - 100) / 120.0f;
                g_out[2 * n + 1] = float((n * 5) % 160 - 80) / 100.0f;
            }
            repeat->hold(at >= 6000 && at < 18000);
            repeat->process(g_out + 2 * at, kBlk);
        }
        char name[32];
        std::snprintf(name, sizeof name, "repeat/%d", pitch);
        check_golden(name, g_out, 2 * frames);
    }
    delete repeat;
}

void golden_click() {
    static Click click;
    click.init(g_rate);
    const int frames = 12000;
    for (int i = 0; i < 2 * frames; i++) g_out[i] = 0.0f;
    const int at_frames[] = {0, 3013, 6100, 6500, 9050};
    const bool bars[] = {true, false, false, true, false};
    for (int at = 0, next = 0; at < frames; at += kBlk) {
        while (next < 5 && at_frames[next] < at + kBlk) {
            click.trigger(uint32_t(at_frames[next] - at), bars[next]);
            next++;
        }
        click.render_add(g_out + 2 * at, kBlk);
    }
    check_golden("click", g_out, 2 * frames);
}

void run_all() {
    golden_drums();
    golden_vas();
    golden_chain();
    golden_mixer();
    golden_repeat();
    golden_click();
}

}  // namespace

int main() {
    g_rate = 48000.0f;
    g_table = kStrataGolden48;
    g_count = int(sizeof kStrataGolden48 / sizeof kStrataGolden48[0]);
    g_label = "STRATA 48k";
    run_all();
    const int strata = g_compared;

    g_rate = 44100.0f;
    g_table = kKernGolden44;
    g_count = int(sizeof kKernGolden44 / sizeof kKernGolden44[0]);
    g_label = "KERN 44.1k";
    g_compared = 0;
    run_all();
    if (printing()) return 0;
    std::printf("test_engine_golden: %d STRATA 48 kHz (%d changed in KERN, skipped) and %d KERN 44.1 kHz renders, "
                "%d checks, %d failed\n", strata, g_skipped, g_compared, g_checks, g_fail);
    return g_fail ? 1 : 0;
}
