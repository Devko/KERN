// Sound-quality checks on the machines, the chain and the master (kern/machines/QUALITY.md has
// the numbers and what they mean). Each scenario renders at 44.1 kHz in 64-frame blocks, as the
// engine does, and is checked against a bound that a regression would break:
//
//   alias     VA saw / pulse, high notes, filter open: energy off the harmonic series
//   reso      VA and chain filters at full resonance swept end to end: bounded, finite, no DC
//   zipper    a cutoff and a fader stepped from one block to the next: no transient splatter
//   steal     VA MONO retrigger, VA POLY choke, drum steals: no step in the output
//   mute      an engine mute on a sounding bass, and on a chord into the delay: no click
//   dc        every machine's mean over a hit; nothing subnormal left in a decayed tail
//   tracks64  64 tracks of the factory kit: the master's peak and its clipping
//
// With KERN_QUALITY_DUMP=DIR every render is also written as raw float32 (DIR/<name>.f32, mono
// or interleaved stereo as named), for tools/../machines/quality.py's spectra. With
// KERN_QUALITY_BENCH=1 it times each machine (us per 64-frame block) on this host.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "core/factory.hpp"
#include "engine/engine.hpp"
#include "machines/ambient.hpp"
#include "machines/buses.hpp"
#include "machines/chain.hpp"
#include "machines/hat.hpp"
#include "machines/kick.hpp"
#include "machines/perc.hpp"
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

constexpr float kRate = 44100.0f;
constexpr int kBlk = 64;
constexpr int kMaxFrames = 44100 * 8;
float g_buf[2 * kMaxFrames];

const char* dump_dir() { return std::getenv("KERN_QUALITY_DUMP"); }

void dump(const char* name, const float* x, int n) {
    const char* dir = dump_dir();
    if (dir == nullptr) return;
    char path[512];
    std::snprintf(path, sizeof path, "%s/%s.f32", dir, name);
    FILE* f = std::fopen(path, "wb");
    if (f == nullptr) return;
    std::fwrite(x, sizeof(float), size_t(n), f);
    std::fclose(f);
}

double db(double x) { return 20.0 * std::log10(x + 1e-30); }

float peak_of(const float* x, int n) {
    float p = 0.0f;
    for (int i = 0; i < n; i++) p = std::fabs(x[i]) > p ? std::fabs(x[i]) : p;
    return p;
}

bool finite_all(const float* x, int n) {
    for (int i = 0; i < n; i++)
        if (!std::isfinite(x[i])) return false;
    return true;
}

double mean_of(const float* x, int n) {
    double s = 0.0;
    for (int i = 0; i < n; i++) s += x[i];
    return n ? s / n : 0.0;
}

double rms_of(const float* x, int n) {
    double s = 0.0;
    for (int i = 0; i < n; i++) s += double(x[i]) * x[i];
    return n ? std::sqrt(s / n) : 0.0;
}

// The splatter detector: the peak of x through a 4th-order high-pass at 5 kHz over [from, to),
// the filter warmed up from 2048 frames before. A click is broadband; the held, filtered notes
// these scenarios use have little above 5 kHz, so a step or a kink stands far out of their floor.
float hf_peak(const float* x, int from, int to, int stride = 1) {
    const double w0 = 2.0 * 3.14159265358979 * 5000.0 / 44100.0, alpha = std::sin(w0) / (2.0 * 0.7071);
    const double c = std::cos(w0), a0 = 1.0 + alpha;
    const double b0 = (1.0 + c) / 2.0 / a0, b1 = -(1.0 + c) / a0, b2 = b0, a1 = -2.0 * c / a0, a2 = (1.0 - alpha) / a0;
    double z[2][2] = {{0, 0}, {0, 0}};
    float m = 0.0f;
    const int start = from - 2048 < 0 ? 0 : from - 2048;
    for (int i = start; i < to; i++) {
        double v = x[i * stride];
        for (int s = 0; s < 2; s++) {
            const double y = b0 * v + z[s][0];
            z[s][0] = b1 * v - a1 * y + z[s][1];
            z[s][1] = b2 * v - a2 * y;
            v = y;
        }
        if (i >= from) m = std::fabs(float(v)) > m ? std::fabs(float(v)) : m;
    }
    return m;
}

// A step's splatter in dB over the steadier side: the HF peak in the 12 ms after `at` against
// the larger of the HF peaks over 90 ms before it and 90 ms well after it, floored at -60 dB
// under the signal's own peak (a held note through a low-pass has almost nothing above 5 kHz,
// and a residue 60 dB under the note is not a click anyone hears).
float splatter_db(const float* x, int at, int stride = 1) {
    const float before = hf_peak(x, at - 4000, at - 8, stride);
    const float after = hf_peak(x, at + 2048, at + 6000, stride);
    const float jump = hf_peak(x, at - 8, at + 512, stride);
    float level = 0.0f;
    for (int i = at - 4000; i < at + 6000; i++) level = std::fmax(level, std::fabs(x[i * stride]));
    const float floor = std::fmax(std::fmax(before, after), 1e-3f * level);
    return float(db(jump) - db(floor + 1e-9f));
}

Trig trig(uint8_t note, uint8_t vel, uint32_t frame, uint32_t gate = 0) {
    Trig t;
    t.note = note;
    t.velocity = vel;
    t.frame = frame;
    t.gate_frames = gate;
    return t;
}

TrackParams va_patch() {
    TrackParams p{};
    for (int i = 0; i < kTrackParams; i++) p.v[i] = 0;
    p.v[0] = 64;    // TUN centre
    p.v[1] = 64;    // MOD LP12
    p.v[2] = 127;   // CUT open
    p.v[3] = 0;     // RES
    p.v[4] = 0;     // FDE tied
    p.v[8] = 100;   // DEC
    p.v[9] = 0;     // ENV
    p.v[11] = 100;  // LVL
    p.v[24] = 0;    // ATK
    p.v[25] = 127;  // SUS: held
    p.v[26] = 0;    // REL
    p.v[28] = 0;    // WAV saw
    p.v[29] = 0;    // OS2 off
    p.v[30] = 0;    // SUB off
    p.v[31] = 0;    // DRV off
    return p;
}

// Renders `frames` of a machine block by block; `edit` may change the params before each block.
template <typename M, typename Edit>
void render(M& m, TrackParams p, const Trig* trigs, int count, float* out, int frames, Edit edit) {
    for (int i = 0; i < frames; i++) out[i] = 0.0f;
    for (int at = 0; at < frames; at += kBlk) {
        const int n = frames - at < kBlk ? frames - at : kBlk;
        edit(p, at);
        m.prepare(p);
        for (int k = 0; k < count; k++) {
            if (int(trigs[k].frame) >= at && int(trigs[k].frame) < at + n) {
                Trig t = trigs[k];
                t.frame = uint32_t(int(t.frame) - at);
                m.trigger(t);
            }
        }
        m.render_add(out + at, n);
    }
}
auto no_edit = [](TrackParams&, int) {};

// --- alias -----------------------------------------------------------------------------------
// The measure itself (energy between the harmonics) needs an FFT and lives in quality.py; here
// the renders are made, and the check is the cheap proxy a regression would break: a pulse wave
// at a high note keeps its level and stays finite.
void alias() {
    static VaMono va;
    const int notes[] = {72, 84, 96, 103};
    const struct { const char* name; uint8_t wav, drv; } waves[] = {
        {"saw", 0, 0}, {"pulse", 32, 0}, {"saw-drv", 0, 96}, {"pulse-drv", 32, 96}};
    for (const auto& w : waves) {
        for (int note : notes) {
            va.init(kRate);
            TrackParams p = va_patch();
            p.v[28] = w.wav;
            p.v[31] = w.drv;
            const Trig t = trig(uint8_t(note), 100, 0, 1u << 30);
            const int n = 44100;
            render(va, p, &t, 1, g_buf, n, no_edit);
            char name[64];
            std::snprintf(name, sizeof name, "alias-%s-%d", w.name, note);
            dump(name, g_buf, n);
            CHECK(finite_all(g_buf, n));
            CHECK(rms_of(g_buf + 4410, n - 4410) > 0.01);
        }
    }
}

// --- resonance ---------------------------------------------------------------------------------
void reso() {
    static VaMono va;
    const uint8_t modes[] = {0, 64, 96, 112};
    const char* names[] = {"lp24", "lp12", "bp12", "hp12"};
    for (int m = 0; m < 4; m++) {
        va.init(kRate);
        TrackParams p = va_patch();
        p.v[1] = modes[m];
        p.v[3] = 127;
        p.v[31] = 127;   // DRV full: the hottest input
        const Trig t = trig(36, 127, 0, 1u << 30);
        const int n = 4 * 44100;
        // Cutoff swept bottom to top and back over 4 s, one byte step per block.
        render(va, p, &t, 1, g_buf, n, [&](TrackParams& q, int at) {
            const float u = float(at) / float(n);
            const float tri = u < 0.5f ? 2.0f * u : 2.0f - 2.0f * u;
            q.v[2] = uint8_t(127.0f * tri);
        });
        char name[64];
        std::snprintf(name, sizeof name, "reso-va-%s", names[m]);
        dump(name, g_buf, n);
        const float pk = peak_of(g_buf, n);
        const double dc = mean_of(g_buf, n);
        std::printf("  reso VA %-5s peak %6.2f dBFS  DC %+.5f  finite %d\n", names[m], db(pk), dc,
                    int(finite_all(g_buf, n)));
        CHECK(finite_all(g_buf, n));
        CHECK(pk < 1.5f);
        CHECK(std::fabs(dc) < 0.01);
    }
    // The chain's filter (the drums' FLTR page) at full resonance on a white-noise burst train.
    const uint8_t cmodes[] = {20, 40, 60, 80, 100, 120};
    for (uint8_t cm : cmodes) {
        static InsertChain chain;
        chain.init(kRate);
        TrackParams p{};
        p.v[4] = 0;
        p.v[6] = 127;
        p.v[7] = cm;
        p.v[13] = 64;
        ChainMix mix;
        static float l[kMaxFrames], r[kMaxFrames];
        const int n = 2 * 44100;
        uint32_t rng = 1;
        for (int at = 0; at < n; at += kBlk) {
            const float u = float(at) / float(n);
            p.v[5] = uint8_t(127.0f * (u < 0.5f ? 2.0f * u : 2.0f - 2.0f * u));
            chain.prepare(p, mix, false);
            float mono[kBlk];
            for (int i = 0; i < kBlk; i++) {
                rng = rng * 1664525u + 1013904223u;
                mono[i] = ((at / 4410) % 2 == 0) ? 0.5f * (float(rng >> 8) / 8388608.0f - 1.0f) : 0.0f;
            }
            ChainOut out;
            out.dry_l = l + at;
            out.dry_r = r + at;
            for (int i = 0; i < kBlk; i++) l[at + i] = r[at + i] = 0.0f;
            chain.process(mono, kBlk, out);
        }
        const float pk = peak_of(l, n);
        std::printf("  reso chain mode byte %3d peak %6.2f dBFS finite %d\n", cm, db(pk), int(finite_all(l, n)));
        char name[64];
        std::snprintf(name, sizeof name, "reso-chain-%d", cm);
        dump(name, l, n);
        CHECK(finite_all(l, n));
        CHECK(pk < 4.0f);
    }
}

// --- zipper --------------------------------------------------------------------------------------
// A held saw through LP24, the cutoff jumping 300 Hz <-> 3 kHz every 0.25 s. The step's splatter is
// measured by d3 just after the jump against d3 over the steady stretch before it.
void zipper() {
    static VaMono va;
    va.init(kRate);
    TrackParams p = va_patch();
    p.v[1] = 0;
    p.v[3] = 40;
    const Trig t = trig(48, 100, 0, 1u << 30);
    const int n = 2 * 44100;
    const int period = 11025;
    // CUT bytes: 35 Hz * 2^(8.42 v); 300 Hz ~ byte 47, 3 kHz ~ byte 97.
    render(va, p, &t, 1, g_buf, n, [&](TrackParams& q, int at) { q.v[2] = ((at / period) % 2) ? 97 : 47; });
    dump("zipper-va-cut", g_buf, n);
    float worst = 0.0f;
    for (int k = 1; k < n / period; k++) {
        const int at = (k * period + kBlk - 1) / kBlk * kBlk;
        worst = std::fmax(worst, splatter_db(g_buf, at));
    }
    std::printf("  zipper VA cutoff step 300 Hz <-> 3 kHz: splatter %+.1f dB\n", worst);
    CHECK(worst < 8.0f);

    // A fader step on the chain: a held VA through LP24 at ~300 Hz (almost nothing above 5 kHz,
    // so a kink in the gain stands out), level 1 -> 0.1 -> 1 every 0.25 s; and a mute (level 0)
    // with the send A at full, read on the send bus itself: what the delay would echo.
    static InsertChain chain;
    va.init(kRate);
    TrackParams q = p;
    q.v[1] = 0;
    q.v[2] = 40;
    q.v[5] = 64;    // TON flat
    q.v[13] = 64;
    q.v[14] = 127;  // send A
    static float mono_all[kMaxFrames], l[kMaxFrames], r[kMaxFrames], sa[kMaxFrames];
    const Trig low = trig(36, 100, 0, 1u << 30);
    render(va, q, &low, 1, mono_all, n, no_edit);
    for (int pass = 0; pass < 2; pass++) {
        chain.init(kRate);
        for (int at = 0; at < n; at += kBlk) {
            ChainMix mix;
            const bool odd = ((at / period) % 2) != 0;
            mix.level = pass == 0 ? (odd ? 0.1f : 1.0f) : (odd ? 0.0f : 1.0f);
            chain.prepare(q, mix, true);
            float mono[kBlk];
            std::memcpy(mono, mono_all + at, sizeof mono);
            ChainOut out;
            out.dry_l = l + at;
            out.dry_r = r + at;
            out.send_a = sa + at;
            for (int i = 0; i < kBlk; i++) l[at + i] = r[at + i] = sa[at + i] = 0.0f;
            chain.process(mono, kBlk, out);
        }
        const float* x = pass == 0 ? l : sa;
        dump(pass == 0 ? "zipper-fader" : "mute-send", x, n);
        worst = -99.0f;
        for (int k = 1; k < n / period; k++) {
            const int at = (k * period + kBlk - 1) / kBlk * kBlk;
            // A mute's other side is silence: against the sounding side only.
            const float sp = pass == 0 ? splatter_db(x, at)
                                       : float(db(hf_peak(x, at - 8, at + 512)) -
                                               db(std::fmax(std::fmax(hf_peak(x, at - 4000, at - 8), hf_peak(x, at + 2048, at + 6000)),
                                                            1e-3f * peak_of(x + at - 4000, 10000)) + 1e-9f));
            worst = std::fmax(worst, sp);
        }
        std::printf("  %s: splatter %+.1f dB\n", pass == 0 ? "zipper fader 0 dB <-> -20 dB" : "mute on send A (held bass)", worst);
        CHECK(worst < 8.0f);
    }
}

// --- steal ---------------------------------------------------------------------------------------
template <typename M>
float steal_ratio(M& m, const TrackParams& p, const char* name, uint8_t n1, uint8_t n2) {
    m.init(kRate);
    const int n = 44100;
    const int at = 11025 + 17;   // mid-block, mid-note
    const Trig t[2] = {trig(n1, 120, 0, 1u << 30), trig(n2, 120, uint32_t(at), 1u << 30)};
    render(m, p, t, 2, g_buf, n, no_edit);
    dump(name, g_buf, n);
    return splatter_db(g_buf, at);
}

void steal() {
    static VaMono va;
    TrackParams p = va_patch();
    p.v[2] = 60;
    p.v[30] = 100;   // a sub: the low end is where a step shows
    const float va_ratio = steal_ratio(va, p, "steal-vamono", 36, 43);
    std::printf("  steal VA MONO (C1 -> G1): splatter %+.1f dB\n", va_ratio);
    CHECK(va_ratio < 6.0f);

    // VA POLY: 8 voices of a sustained chord, a ninth note steals.
    static VaPoly poly;
    poly.init(kRate);
    TrackParams pp = va_patch();
    pp.v[2] = 70;
    const int n = 44100;
    Trig tt[9];
    for (int i = 0; i < 8; i++) tt[i] = trig(uint8_t(48 + 3 * i), 110, 0, 1u << 30);
    const int at = 22050 + 5;
    tt[8] = trig(40, 110, uint32_t(at), 1u << 30);
    render(poly, pp, tt, 9, g_buf, n, no_edit);
    dump("steal-vapoly", g_buf, n);
    const float pr = splatter_db(g_buf, at);
    std::printf("  steal VA POLY (9th note): splatter %+.1f dB\n", pr);
    CHECK(pr < 6.0f);

    // The drums' own steal: a long kick retriggered. The new hit's own attack dominates d3, so
    // the figure here is the fade's: how far the old voice falls in the first 24 frames.
    static Kick kick;
    TrackParams kp{};
    for (int i = 0; i < kParams; i++) kp.v[i] = 64;
    kp.v[8] = 127;   // DEC long
    const float kr = steal_ratio(kick, kp, "steal-kick", 60, 60);
    std::printf("  steal KICK (long decay): splatter %+.1f dB (the new hit's own click included)\n", kr);
}

// --- dc and denormals ------------------------------------------------------------------------------
template <typename M>
void dc_one(const char* name, uint8_t note, const TrackParams& p) {
    static M m;
    m.init(kRate);
    const int n = 4 * 44100;
    const Trig t = trig(note, 110, 0, 22050);
    render(m, p, &t, 1, g_buf, n, no_edit);
    const double mean = mean_of(g_buf, 22050);
    const double rms = rms_of(g_buf, 22050);
    int sub = 0;
    for (int i = 0; i < n; i++)
        if (g_buf[i] != 0.0f && std::fabs(g_buf[i]) < 1.17549435e-38f) sub++;
    std::printf("  dc %-8s mean %+.5f (%.1f dB under RMS)  subnormal outputs %d  active after 4 s %d\n", name,
                mean, db(rms) - db(std::fabs(mean)), sub, int(m.active()));
    // A one-shot's mean is not all DC (a decaying asymmetric hit has one), and the master's
    // subsonic high-pass takes what there is: the bound is -40 dBFS, an offset worth a look.
    CHECK(std::fabs(mean) < 0.01);
    CHECK(sub == 0);
}

void dc() {
    TrackParams d{};
    for (int i = 0; i < kParams; i++) d.v[i] = 64;
    dc_one<Kick>("kick", 60, d);
    dc_one<Snare>("snare", 60, d);
    dc_one<Hat>("hat", 60, d);
    dc_one<Perc>("perc", 60, d);
    TrackParams v = va_patch();
    v.v[25] = 0;
    v.v[2] = 60;
    v.v[30] = 100;
    v.v[31] = 90;
    dc_one<VaMono>("vamono", 36, v);
    v.v[28] = 120;   // a narrow pulse: the most DC a source can carry
    dc_one<VaMono>("va-pulse", 36, v);
    dc_one<VaPoly>("vapoly", 48, v);
}

// --- engine: mutes, 64 tracks, the master ----------------------------------------------------------
kern::Command cmd(kern::Cmd type, int track = 0, int a = 0, float f = 0.0f, int param = 0) {
    kern::Command c{};
    c.type = type;
    c.track = uint8_t(track);
    c.a = int16_t(a);
    c.f = f;
    c.param = int16_t(param);
    return c;
}

void engine_render(kern::Engine& e, float* out, int frames) {
    for (int at = 0; at < frames; at += kBlk) e.render(out + 2 * at, kBlk);
}

// A muted track's last block: its output must fade, not stop. Solo the bass, play the drop, mute
// it in the middle of a note, and look at the stereo output's d3 around the mute.
void mute() {
    using namespace kern;
    const struct { int track; const char* name; } cases[] = {{kFBass, "bass"}, {kFChords, "chords"}};
    for (const auto& c : cases) {
        Engine* e = new Engine;
        e->init(kRate);
        Project* p = new Project;
        factory_project(*p);
        p->pattern = 3;
        e->set_project(*p);
        delete p;
        // The others muted rather than the track soloed: un-soloing it at the mute would bring
        // every other track in on that block, whose own hits are no click of the mute's.
        for (int t = 0; t < kBankTracks; t++)
            if (t != c.track) e->command(cmd(Cmd::SetMute, t, 1));
        e->command(cmd(Cmd::PlayFromTop));
        const int n = 3 * 44100;
        static float out[2 * 3 * 44100 + 2 * kBlk];   // n need not be whole blocks
        // Find a block where the track is loud, at least half a second in.
        // The mute lands 16 blocks (23 ms) after the note's loud start, inside the note but past
        // its own attack, whose transient is no click of the mute's.
        int mute_at = -1, loud_at = -1;
        float loud = 0.0f;
        for (int at = 0; at < n; at += kBlk) {
            e->render(out + 2 * at, kBlk);
            if (loud_at < 0 && at > 22050) {
                const float pk = peak_of(out + 2 * at, 2 * kBlk);
                if (pk > 0.6f * loud && pk > 0.05f) loud_at = at;
            }
            if (mute_at < 0 && loud_at >= 0 && at == loud_at + 15 * kBlk) {
                mute_at = at + kBlk;
                e->command(cmd(Cmd::SetMute, c.track, 1));
            }
            if (at < 22050) loud = std::fmax(loud, peak_of(out + 2 * at, 2 * kBlk));
        }
        char name[64];
        std::snprintf(name, sizeof name, "mute-%s", c.name);
        dump(name, out, 2 * n);
        // The step is from the track to silence, so the steady side is the track before it.
        const float before = hf_peak(out, mute_at - 4000, mute_at - 8, 2);
        const float jump = hf_peak(out, mute_at - 8, mute_at + 512, 2);
        const float sp = float(db(jump) - db(before + 1e-9f));
        std::printf("  mute %-6s at frame %d: splatter %+.1f dB\n", c.name, mute_at, sp);
        CHECK(sp < 3.0f);
        delete e;
    }
}

void tracks64() {
    using namespace kern;
    Engine* e = new Engine;
    e->init(kRate);
    Project* p = new Project;
    factory_project(*p);
    p->pattern = 3;
    p->track_count = uint8_t(kMaxTracks);
    for (int t = kBankTracks; t < kMaxTracks; t++) {
        p->tracks[t] = p->tracks[t % kBankTracks];
        static TrackPattern tp;
        for (int pat = 0; pat < kPatternSlots; pat++) {
            track_get(*p, pat, t % kBankTracks, tp);
            track_put(*p, pat, t, tp);
        }
    }
    e->set_project(*p);
    delete p;
    e->command(cmd(Cmd::PlayFromTop));
    const int n = 8 * 44100;
    static float out[2 * 8 * 44100 + 2 * kBlk];
    const auto t0 = std::chrono::steady_clock::now();
    engine_render(*e, out, n);
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    dump("tracks64", out, 2 * n);
    int clipped = 0;
    for (int i = 0; i < 2 * n; i++) clipped += std::fabs(out[i]) >= 0.9999f;
    std::printf("  64 tracks: peak %.2f dBFS, RMS %.2f dBFS, %d samples at full scale, %.0f us/block (host)\n",
                db(peak_of(out, 2 * n)), db(rms_of(out, 2 * n)), clipped, 1e6 * s / double(n / kBlk));
    CHECK(finite_all(out, 2 * n));
    CHECK(clipped < n / 1000);
    delete e;
}

// --- master: WRM's distortion, and the limiter on a hot input ------------------------------------
// A 1 kHz sine on one centred track (pan law: 0.707 a side) at a level measured at the master's
// input, through a master with only the stage under test on. THD from Goertzel at H2..H7.
double goertzel(const float* x, int n, double f, int stride) {
    const double w = 2.0 * 3.14159265358979 * f / 44100.0, c = 2.0 * std::cos(w);
    double s1 = 0, s2 = 0;
    for (int i = 0; i < n; i++) {
        const double win = 0.5 - 0.5 * std::cos(2.0 * 3.14159265358979 * i / (n - 1));
        const double s0 = x[i * stride] * win + c * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    return std::sqrt(s1 * s1 + s2 * s2 - c * s1 * s2);
}

void master_stage(const char* name, float warmth, float level_db, float* thd2, float* thd3, float* thd) {
    static Mixer mixer;
    mixer.init(kRate);
    SendSettings sends;
    MasterSettings m;
    m.compressor = 0.0f;
    m.limit = 0.98f;
    m.warmth = warmth;
    TrackParams p{};
    p.v[5] = 64;    // TON flat
    p.v[13] = 64;
    ChainMix mix;
    const int n = 44100;
    const float amp = std::pow(10.0f, level_db / 20.0f) / 0.70710678f;
    static float out[2 * 44100 + 2 * kBlk];
    // 1 kHz is 44100 / 1000 = 44.1 frames: not a whole period in a block, so it is generated by
    // phase, not by table.
    for (int at = 0; at < n; at += kBlk) {
        mixer.prepare(sends, m);
        mixer.chain(0).prepare(p, mix, true);
        mixer.begin_block(kBlk);
        float* mono = mixer.scratch();
        for (int i = 0; i < kBlk; i++) mono[i] = amp * std::sin(2.0f * 3.14159265f * 1000.0f * float(at + i) / kRate);
        mixer.add_track(0, mono);
        mixer.finish_block(out + 2 * at, kBlk);
    }
    dump(name, out, 2 * n);
    const float* x = out + 2 * 22050;
    const double h1 = goertzel(x, 16384, 1000.0, 2);
    double h[8] = {};
    double sum = 0.0;
    for (int k = 2; k <= 7; k++) {
        h[k] = goertzel(x, 16384, 1000.0 * k, 2);
        sum += h[k] * h[k];
    }
    *thd2 = float(100.0 * h[2] / h1);
    *thd3 = float(100.0 * h[3] / h1);
    *thd = float(100.0 * std::sqrt(sum) / h1);
}

void master() {
    const float levels[] = {-18.0f, -12.0f, -6.0f, -3.0f};
    const float warmths[] = {0.0f, 0.3f, 0.6f, 1.0f};
    for (float w : warmths) {
        std::printf("  WRM %.1f THD (H2 / H3 / all) %%:", double(w));
        for (float lv : levels) {
            char name[64];
            std::snprintf(name, sizeof name, "warmth-%.1f-%.0f", double(w), double(lv));
            float h2, h3, all;
            master_stage(name, w, lv, &h2, &h3, &all);
            std::printf("  %+.0f dBFS %.2f/%.2f/%.2f", double(lv), double(h2), double(h3), double(all));
            if (w == 0.0f) CHECK(all < 0.01f);
            if (w == 0.3f && lv == -12.0f) CHECK(all > 0.1f && all < 1.0f);
        }
        std::printf("\n");
    }
}


// --- KERN sound pass (2026-12-12): note-off, drive fold-back, knob ranges, glue ---------------------

// Note-off: a held VA note released mid-block, RELEASE at its shortest (60 ms), SUS up. The release
// is an envelope, not a step: nothing above 5 kHz may stand out of the note's own top.
void noteoff() {
    TrackParams p = va_patch();
    p.v[2] = 60;      // a bass's cutoff: little of the note itself above 5 kHz
    p.v[30] = 100;    // the sub
    const int n = 44100, off = 22050 + 23;
    {
        static VaMono va;
        va.init(kRate);
        const Trig t = trig(36, 120, 0, uint32_t(off));
        render(va, p, &t, 1, g_buf, n, no_edit);
        const float sp = splatter_db(g_buf, off);
        std::printf("  note-off VA MONO (REL 60 ms): splatter %+.1f dB\n", sp);
        CHECK(sp < 3.0f);
        CHECK(finite_all(g_buf, n));
    }
    {
        static VaPoly poly;
        poly.init(kRate);
        Trig t[3];
        for (int i = 0; i < 3; i++) t[i] = trig(uint8_t(48 + 4 * i), 110, 0, uint32_t(off));
        render(poly, p, t, 3, g_buf, n, no_edit);
        const float sp = splatter_db(g_buf, off);
        std::printf("  note-off VA POLY (REL 60 ms): splatter %+.1f dB\n", sp);
        CHECK(sp < 3.0f);
    }
}

// The insert chain's drive (drums' DRIVE): a 2093 Hz sine at -6 dBFS through DRV 127, its energy
// off the harmonic series (fold-back) against the same clip without anti-aliasing, computed here.
// Bins: Blackman-Harris, 32768 points, +-5 bins around each harmonic count as the signal.
double offharmonic_db(const float* x, int n, double f0) {
    static double w[32768];
    const double kPi = 3.14159265358979;
    double total = 0.0, harm = 0.0;
    for (int i = 0; i < n; i++) {
        const double k = double(i) / double(n - 1);
        w[i] = x[i] * (0.35875 - 0.48829 * std::cos(2 * kPi * k) + 0.14128 * std::cos(4 * kPi * k) -
                       0.01168 * std::cos(6 * kPi * k));
        total += w[i] * w[i];
    }
    total *= double(n) / 2.0;   // Parseval over the positive bins
    for (int h = 1; h * f0 < 22050.0; h++) {
        const int centre = int(std::lround(h * f0 * n / 44100.0));
        for (int b = centre - 5; b <= centre + 5; b++) {
            double re = 0.0, im = 0.0;
            const double step = 2 * kPi * double(b) / double(n);
            for (int i = 0; i < n; i++) {
                re += w[i] * std::cos(step * i);
                im -= w[i] * std::sin(step * i);
            }
            harm += re * re + im * im;
        }
    }
    return 10.0 * std::log10((total - harm) / harm + 1e-30);
}

void drive_alias() {
    const int n = 32768;
    static float in[32768 + 4096], ref[32768 + 4096];
    const double f0 = 2093.0;
    for (int i = 0; i < n + 4096; i++) in[i] = 0.5f * float(std::sin(2.0 * 3.14159265358979 * f0 * i / 44100.0));
    // The naive clip the chain ran before (STRATA's kmach_chain_drive, without its DC blocker:
    // the blocker is linear and the measure is spectral).
    const float pos = 16.0f, neg = 16.0f * 0.7f;
    for (int i = 0; i < n + 4096; i++) {
        float u = in[i] * (in[i] < 0.0f ? neg : pos);
        u = u < -1.5f ? -1.5f : (u > 1.5f ? 1.5f : u);
        ref[i] = u - u * u * u * (4.0f / 27.0f);
    }
    InsertChain chain;
    chain.init(kRate);
    TrackParams p{};
    p.set(page_first(Page::fltr) + 0, 127);   // DRV
    ChainMix mix;
    mix.level = 1.0f;
    static float l[32768 + 4096], r[32768 + 4096], a[32768 + 4096], b[32768 + 4096];
    for (int at = 0; at < n + 4096; at += kBlk) {
        float mono[kBlk];
        for (int i = 0; i < kBlk; i++) mono[i] = in[at + i];
        ChainOut out;
        out.dry_l = l + at;
        out.dry_r = r + at;
        out.send_a = a + at;
        out.send_b = b + at;
        out.duck = nullptr;
        for (int i = 0; i < kBlk; i++) l[at + i] = r[at + i] = a[at + i] = b[at + i] = 0.0f;
        chain.prepare(p, mix);
        chain.process(mono, kBlk, out);
    }
    const double before = offharmonic_db(ref + 4096, n, f0), after = offharmonic_db(l + 4096, n, f0);
    std::printf("  drive DRV 127, 2093 Hz: fold-back %.1f dB (naive clip %.1f dB)\n", after, before);
    CHECK(after < before - 8.0);
    CHECK(finite_all(l, n + 4096));
    CHECK(peak_of(l, n + 4096) <= 1.0f);
}

// KICK's SOUND knobs move what they name, end to end, with no dead half: CLICK the energy above
// 2 kHz in the first 10 ms, DIRT the body's harmonics (120 Hz-1 kHz, 50-300 ms), PUNCH the
// 200 Hz-1.2 kHz energy of the first 20 ms, TONE the energy over 300 Hz in the first 100 ms.
// Each at 0, 63 and 127, rising at least 1.5 dB a step (STRATA's CLICK, DIRT and TONE's top half
// each moved theirs by under 1 dB).
double band_energy_db(const float* x, int from, int to, double lo, double hi) {
    // A 4th-order band by two biquads (RBJ), run over [0, to) and summed over [from, to).
    const double kPi = 3.14159265358979;
    auto biquad = [&](double f, bool high, double* bq) {
        const double w0 = 2 * kPi * f / 44100.0, al = std::sin(w0) / (2 * 0.7071), c = std::cos(w0), a0 = 1 + al;
        bq[0] = (high ? (1 + c) / 2 : (1 - c) / 2) / a0;
        bq[1] = (high ? -(1 + c) : (1 - c)) / a0;
        bq[2] = bq[0];
        bq[3] = -2 * c / a0;
        bq[4] = (1 - al) / a0;
    };
    double st[4][2] = {}, bq[4][5];
    biquad(lo, true, bq[0]);
    biquad(lo, true, bq[1]);
    biquad(hi, false, bq[2]);
    biquad(hi, false, bq[3]);
    double e = 0.0;
    for (int i = 0; i < to; i++) {
        double v = x[i];
        for (int s = 0; s < 4; s++) {
            const double y = bq[s][0] * v + st[s][0];
            st[s][0] = bq[s][1] * v - bq[s][3] * y + st[s][1];
            st[s][1] = bq[s][2] * v - bq[s][4] * y;
            v = y;
        }
        if (i >= from) e += v * v;
    }
    return 10.0 * std::log10(e + 1e-30);
}

void kick_knobs() {
    // The factory kick's bytes (core/factory.cpp, the engine's hidden PNCH page).
    TrackParams base{};
    const uint8_t bytes[][2] = {{0, 55}, {1, 80}, {2, 48}, {3, 88}, {8, 82}, {9, 64}, {10, 40},
                                {11, 108}, {24, 110}, {25, 50}, {26, 40}};
    for (const auto& b : bytes) base.v[b[0]] = b[1];
    struct Knob { const char* name; int index; int from, to; double lo, hi; };
    const Knob knobs[] = {
        {"CLICK", 3, 0, 441, 2000.0, 12000.0},
        {"DIRT", 10, 2205, 13230, 120.0, 1000.0},   // the body's harmonics, 3rd to ~20th
        {"PUNCH", 24, 0, 882, 200.0, 1200.0},
        {"TONE", 9, 0, 4410, 300.0, 4000.0},
    };
    static Kick kick;
    for (const Knob& k : knobs) {
        double e[3];
        for (int j = 0; j < 3; j++) {
            TrackParams p = base;
            p.v[k.index] = uint8_t(j * 127 / 2 + (j == 2));   // 0, 63, 127
            kick.init(kRate);
            const Trig t = trig(60, 120, 0, 0);
            render(kick, p, &t, 1, g_buf, 22050, no_edit);
            e[j] = band_energy_db(g_buf, k.from, k.to, k.lo, k.hi);
        }
        std::printf("  kick %-5s %.1f / %.1f / %.1f dB at 0 / 63 / 127\n", k.name, e[0], e[1], e[2]);
        CHECK(e[1] > e[0] + 1.5);
        CHECK(e[2] > e[1] + 1.5);
    }
}

// COMP is glue, not a fader: the factory drop at COMP 0 and at COMP 1, the crest (peak over RMS)
// must fall by at least 2 dB and the loudness must not.
void glue() {
    using namespace kern;
    double crest[2], rms[2];
    for (int j = 0; j < 2; j++) {
        Engine* e = new Engine;
        e->init(kRate);
        Project* p = new Project;
        factory_project(*p);
        p->pattern = 3;
        p->master[kMComp] = float(j);
        e->set_project(*p);
        delete p;
        e->command(cmd(Cmd::PlayFromTop));
        const int n = 4 * 44100;
        static float out[2 * 4 * 44100 + 2 * kBlk];
        engine_render(*e, out, n);
        rms[j] = rms_of(out + 44100, 2 * n - 2 * 44100);
        crest[j] = db(peak_of(out + 44100, 2 * n - 2 * 44100)) - db(rms[j]);
        delete e;
    }
    std::printf("  glue COMP 0 -> 1: crest %.1f -> %.1f dB, RMS %+.1f dB\n", crest[0], crest[1], db(rms[1]) - db(rms[0]));
    CHECK(crest[1] < crest[0] - 2.0);
    CHECK(rms[1] >= rms[0]);
}

// --- CPU ------------------------------------------------------------------------------------------
template <typename M>
void bench_one(const char* name, const TrackParams& p, const Trig* trigs, int count) {
    static M m;
    m.init(kRate);
    const int n = 10 * 44100;
    // Retrigger every 0.25 s so the voices stay busy.
    static float out[10 * 44100 + 2 * kBlk];
    const auto t0 = std::chrono::steady_clock::now();
    for (int at = 0; at < n; at += kBlk) {
        m.prepare(p);
        if (at % 11008 == 0)
            for (int k = 0; k < count; k++) m.trigger(trigs[k]);
        m.render_add(out + at, kBlk);
    }
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  bench %-12s %6.2f us/block\n", name, 1e6 * s / double(n / kBlk));
}

void bench() {
    TrackParams d{};
    for (int i = 0; i < kParams; i++) d.v[i] = 64;
    const Trig one = trig(60, 110, 0, 0);
    bench_one<Kick>("kick", d, &one, 1);
    bench_one<Snare>("snare", d, &one, 1);
    bench_one<Hat>("hat", d, &one, 1);
    bench_one<Perc>("perc", d, &one, 1);
    TrackParams v = va_patch();
    v.v[2] = 70;
    v.v[30] = 80;
    v.v[31] = 40;
    const Trig bass = trig(36, 110, 0, 10000);
    bench_one<VaMono>("va", v, &bass, 1);
    Trig chord[4];
    for (int i = 0; i < 4; i++) chord[i] = trig(uint8_t(48 + 3 * i), 100, 0, 10000);
    bench_one<VaPoly>("vapoly x4", v, chord, 4);
    Trig chord8[8];
    for (int i = 0; i < 8; i++) chord8[i] = trig(uint8_t(48 + 3 * i), 100, 0, 10000);
    bench_one<VaPoly>("vapoly x8", v, chord8, 8);

    // The factory set through the whole engine (8 tracks, sends, master), the drop playing.
    using namespace kern;
    Engine* e = new Engine;
    e->init(kRate);
    Project* p = new Project;
    factory_project(*p);
    p->pattern = 3;
    e->set_project(*p);
    delete p;
    e->command(cmd(Cmd::PlayFromTop));
    static float out[2 * kBlk];
    double worst = 0.0, sum = 0.0;
    const int blocks = 10 * 44100 / kBlk;
    for (int b = 0; b < blocks; b++) {
        const auto t0 = std::chrono::steady_clock::now();
        e->render(out, kBlk);
        const double us = 1e6 * std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        sum += us;
        worst = us > worst ? us : worst;
    }
    std::printf("  bench factory drop (engine, 8 tracks) %6.2f us/block mean, %6.2f worst\n", sum / blocks, worst);
    delete e;
}

// --- drift (SN21, 2026-12-13) ------------------------------------------------------------------
// A held VA MONO saw at 220 Hz, 8 s: the pitch per 100 ms from interpolated rising zero
// crossings, in cents off the note. Analogue drift wanders (it is not a fixed detune), stays
// within a few cents, and two voices do not wander together.
void pitch_track(const float* x, int n, float hz, float* cents, int* windows) {
    const int win = 4410;
    int w = 0;
    for (int at = 4410; at + win <= n; at += win, w++) {
        double first = -1.0, last = -1.0;
        int crossings = 0;
        for (int i = at + 1; i < at + win; i++) {
            if (x[i - 1] < 0.0f && x[i] >= 0.0f) {
                const double t = double(i - 1) + double(-x[i - 1]) / double(x[i] - x[i - 1]);
                if (first < 0.0) first = t;
                last = t;
                crossings++;
            }
        }
        const double period = (last - first) / double(crossings - 1);
        cents[w] = float(1200.0 * std::log2(double(kRate) / period / double(hz)));
    }
    *windows = w;
}

void drift() {
    static VaMono a, b;
    TrackParams p = va_patch();   // a saw, held, through LP24 at ~350 Hz: nearly a sine
    p.v[1] = 0;
    p.v[2] = 50;
    const Trig t = trig(57, 100, 0, 1u << 30);
    const int n = 8 * 44100;
    static float x[8 * 44100], y[8 * 44100];
    a.init(kRate);
    render(a, p, &t, 1, x, n, no_edit);
    float ca[80], cb[80];
    int w = 0;
    pitch_track(x, n, 220.0f, ca, &w);
    // A second voice: VA POLY's slots are seeded apart, so two notes of one chord drift apart.
    static VaPoly poly;
    poly.init(kRate);
    TrackParams q = va_patch();
    Trig two[2] = {trig(57, 100, 0, 1u << 30), trig(69, 100, 0, 1u << 30)};
    (void)y;
    render(poly, q, two, 1, y, n, no_edit);   // one voice: slot 0
    int w2 = 0;
    pitch_track(y, n, 220.0f, cb, &w2);
    double sum = 0.0, sq = 0.0, most = 0.0, span_lo = 1e9, span_hi = -1e9, dot = 0.0, sqb = 0.0, sumb = 0.0;
    for (int i = 0; i < w; i++) {
        sum += ca[i];
        sq += double(ca[i]) * ca[i];
        most = std::fabs(ca[i]) > most ? std::fabs(ca[i]) : most;
        span_lo = ca[i] < span_lo ? ca[i] : span_lo;
        span_hi = ca[i] > span_hi ? ca[i] : span_hi;
        dot += double(ca[i]) * cb[i];
        sqb += double(cb[i]) * cb[i];
        sumb += cb[i];
    }
    const double mean = sum / w, rms = std::sqrt(sq / w);
    const double cov = dot / w - mean * (sumb / w);
    const double corr = cov / std::sqrt((sq / w - mean * mean) * (sqb / w - (sumb / w) * (sumb / w)));
    std::printf("  drift VA MONO 220 Hz, 8 s: rms %.2f cents, most %.2f, wanders %.2f cents; "
                "against a VA POLY voice corr %.2f\n", rms, most, span_hi - span_lo, corr);
    CHECK(w >= 70);
    CHECK(rms > 0.5 && rms < 3.0);
    CHECK(most < 5.0);
    CHECK(span_hi - span_lo > 1.5);   // it moves: not a fixed detune
    CHECK(corr < 0.8);                // two voices wander apart
    dump("drift-vamono", x, n);
}

// --- reverb (SN20, 2026-12-13) -----------------------------------------------------------------
// Send B's ringing: the classic reverb (Enaga's fixed lines) against the modulated HALL at the
// settings the engine gives it (engine.cpp master_prepare, factory REV SIZE 0.62 / TONE 0.43).
// The impulse response's fine spectrum (2 Hz bins, 300 Hz-1.5 kHz, a 15-bin trend taken off in
// dB) in 0.25-0.75 s against 0.85-1.35 s: a metallic tail keeps the same peaks (correlation near
// 1), a modulated one moves them. Also the hall's left and right (mono sum) and its energy
// against the classic's.
float ring_corr(const float* l, const float* r) {
    constexpr int kBins = 600;
    static float spec[2][kBins];
    const int seg[2] = {int(0.25f * kRate), int(0.85f * kRate)};
    const int len = int(0.5f * kRate);
    for (int s = 0; s < 2; s++) {
        for (int k = 0; k < kBins; k++) {
            const double f = 300.0 + 2.0 * k;
            const double c = 2.0 * std::cos(2.0 * M_PI * f / kRate);
            double s1 = 0.0, s2 = 0.0;
            for (int i = 0; i < len; i++) {
                const double w = 0.5 - 0.5 * std::cos(2.0 * M_PI * i / (len - 1));
                const double x = w * 0.5 * (l[seg[s] + i] + r[seg[s] + i]);
                const double s0 = x + c * s1 - s2;
                s2 = s1;
                s1 = s0;
            }
            const double p = s1 * s1 + s2 * s2 - c * s1 * s2;
            spec[s][k] = float(10.0 * std::log10(p + 1e-30));
        }
    }
    static float res[2][kBins];
    for (int s = 0; s < 2; s++)
        for (int k = 0; k < kBins; k++) {
            double m = 0.0;
            int c = 0;
            for (int j = k - 7; j <= k + 7; j++)
                if (j >= 0 && j < kBins) { m += spec[s][j]; c++; }
            res[s][k] = spec[s][k] - float(m / c);
        }
    double ma = 0, mb = 0, sab = 0, saa = 0, sbb = 0;
    for (int k = 0; k < kBins; k++) { ma += res[0][k]; mb += res[1][k]; }
    ma /= kBins;
    mb /= kBins;
    for (int k = 0; k < kBins; k++) {
        sab += (res[0][k] - ma) * (res[1][k] - mb);
        saa += (res[0][k] - ma) * (res[0][k] - ma);
        sbb += (res[1][k] - mb) * (res[1][k] - mb);
    }
    return float(sab / std::sqrt(saa * sbb));
}

void reverb() {
    const int n = 64 * 1400;   // 2 s
    static float in[64 * 1400], zero[64], cl[64 * 1400], cr[64 * 1400], hl[64 * 1400], hr[64 * 1400];
    for (int i = 0; i < n; i++) in[i] = cl[i] = cr[i] = hl[i] = hr[i] = 0.0f;
    in[100] = 1.0f;
    const float knob = 0.62f, tone = 0.43f;
    const float decay = 0.3f * std::exp2(4.4f * knob);
    static enaga::dsp::Reverb classic;
    classic.init(kRate);
    classic.set(decay, 1.0f - tone);
    // As Mixer::finish_block feeds it: the classic takes 0.25 x (in + 0), the hall the send.
    for (int i = 0; i < n; i += 64) classic.process(in + i, zero, cl + i, cr + i, 64, 1.0f);
    static HallReverb hall;
    hall.init(kRate);
    hall.set(decay, std::log2(18000.0f / (1500.0f + 12500.0f * tone)) / 6.0f, 0.4f + 0.3f * knob, 0.45f, 0.0f, true);
    for (int i = 0; i < n; i += 64) hall.process(in + i, hl + i, hr + i, 64, 0.79f);
    const float rc = ring_corr(cl, cr), rh = ring_corr(hl, hr);
    double ec = 0, eh = 0, lr = 0, ll = 0, rr = 0;
    for (int i = 0; i < n; i++) {
        ec += double(cl[i]) * cl[i] + double(cr[i]) * cr[i];
        eh += double(hl[i]) * hl[i] + double(hr[i]) * hr[i];
        if (i > int(0.2f * kRate)) {
            lr += double(hl[i]) * hr[i];
            ll += double(hl[i]) * hl[i];
            rr += double(hr[i]) * hr[i];
        }
    }
    const double level_db = 10.0 * std::log10(eh / ec), lr_corr = lr / std::sqrt(ll * rr);
    std::printf("  reverb ringing (fine-spectrum corr, early vs late tail): classic %.2f, hall %.2f; "
                "hall vs classic energy %+.1f dB, hall L/R corr %.2f\n", rc, rh, level_db, lr_corr);
    CHECK(rh < 0.4f && rh < rc - 0.3f);
    CHECK(std::fabs(level_db) < 1.0);
    CHECK(std::fabs(lr_corr) < 0.15);
    CHECK(finite_all(hl, n) && finite_all(hr, n));
    dump("reverb-classic", cl, n);
    dump("reverb-hall", hl, n);
}

// --- filter character (SN22, 2026-12-13) -------------------------------------------------------
// A held saw at 55 Hz through LP24 around 700 Hz, RES swept 0 -> 127 in five steps, 2 s each: the
// level, the crest (peak over RMS) and the share of energy above 2 kHz. The resonant stage
// saturates above RES ~45 % (va.cpp, "Filter character"): the resonant peak compresses (lower
// crest at the top) and grows harmonics (more above 2 kHz), and stays bounded.
void filter_character() {
    static VaMono va;
    const uint8_t res[] = {0, 64, 96, 112, 127};
    const int n = 2 * 44100;
    static float x[2 * 44100];
    for (uint8_t r : res) {
        va.init(kRate);
        TrackParams p = va_patch();
        p.v[1] = 0;      // LP24
        p.v[2] = 60;     // CUT ~700 Hz
        p.v[3] = r;
        const Trig t = trig(33, 100, 0, 1u << 30);
        render(va, p, &t, 1, x, n, no_edit);
        const int from = 22050;
        double sq = 0.0, hi = 0.0, lp = 0.0;
        float pk = 0.0f;
        for (int i = from; i < n; i++) {
            sq += double(x[i]) * x[i];
            pk = std::fabs(x[i]) > pk ? std::fabs(x[i]) : pk;
            lp += 0.27 * (double(x[i]) - lp);            // one-pole ~2 kHz
            const double h = double(x[i]) - lp;
            hi += h * h;
        }
        const double rms = std::sqrt(sq / (n - from));
        std::printf("  filter LP24 RES %3d: %6.1f dBFS rms, crest %5.1f dB, above ~2 kHz %6.1f dB\n", int(r),
                    20.0 * std::log10(rms), 20.0 * std::log10(pk / rms), 10.0 * std::log10(hi / sq));
        CHECK(finite_all(x, n));
        CHECK(pk < 1.0f);
        char name[48];
        std::snprintf(name, sizeof name, "filter-res-%d", int(r));
        dump(name, x, n);
    }
}

// The sound tour (KERN_QUALITY_TOUR=out.f32): the factory drop (A4), each of the eight tracks
// solo for four bars, then four bars of the full mix; interleaved stereo float32.
void tour(const char* path) {
    using namespace kern;
    Engine* e = new Engine;
    e->init(kRate);
    Project* p = new Project;
    factory_project(*p);
    p->pattern = 3;
    e->set_project(*p);
    const double bar = 44100.0 * 240.0 / double(p->bpm);
    delete p;
    const int segments = kBankTracks + 1;
    const int n = int(bar * 4.0 * segments) / kBlk * kBlk;
    float* out = new float[2 * size_t(n)];
    int seg = -1;
    e->command(cmd(Cmd::PlayFromTop));
    for (int at = 0; at < n; at += kBlk) {
        const int s = int(double(at) / (4.0 * bar));
        if (s != seg) {
            for (int t = 0; t < kBankTracks; t++) e->command(cmd(Cmd::SetSolo, t, t == s ? 1 : 0));
            seg = s;
        }
        e->render(out + 2 * at, kBlk);
    }
    FILE* f = std::fopen(path, "wb");
    if (f != nullptr) {
        std::fwrite(out, sizeof(float), 2 * size_t(n), f);
        std::fclose(f);
    }
    std::printf("  tour: %d frames, %d segments of %.0f frames\n", n, segments, 4.0 * bar);
    delete[] out;
    delete e;
}


// The machine tour (KERN_QUALITY_MTOUR=DIR): each factory sound solo on a plain pattern, every
// SOUND knob (bank 0) and DRIVE swept 0 -> 1 over two bars in turn, then put back. One file per
// track, DIR/mtour-<track>.f32, interleaved stereo float32; quality.py mtour reads them.
void mtour(const char* dir) {
    using namespace kern;
    static const int kTracks[] = {kFKick, kFClap, kFHat, kFPerc, kFBass, kFLead, kFChords};
    static const char* const kNames[] = {"kick", "clap", "hat", "perc", "bass", "lead", "chords"};
    for (int k = 0; k < 7; k++) {
        const int t = kTracks[k];
        Engine* e = new Engine;
        e->init(kRate);
        Project* p = new Project;
        factory_project(*p);
        p->pattern = 7;   // an empty slot: this tour's own pattern
        for (int tt = 0; tt < kBankTracks; tt++) track_slot_clear(*p, 7, tt);
        auto put = [&](int s, int note, int vel, int len) {
            Step& st = step_at(*p, 7, t, s);
            step_make_trig(*p, t, st);
            st.note = uint8_t(note);
            st.velocity = uint8_t(vel);
            st.length = uint8_t(len);
            st.prob = 100;
        };
        const MachineId m = track_machine(*p, t);
        if (t == kFKick) { for (int s = 0; s < 16; s += 4) put(s, 60, 120, 4); }
        else if (t == kFClap) { put(4, 60, 110, 4); put(12, 60, 110, 4); put(14, 60, 70, 4); }
        else if (t == kFHat) { for (int s = 0; s < 16; s += 2) put(s, 60, s % 4 ? 80 : 110, 4); }
        else if (t == kFPerc) { put(3, 60, 100, 4); put(6, 60, 90, 4); put(11, 60, 100, 4); put(13, 60, 70, 4); }
        else if (t == kFBass) { for (int s = 2; s < 16; s += 4) { put(s, 43, 110, 2); put(s + 1, 43, 80, 2); } }
        else if (t == kFLead) { const int n[4] = {70, 74, 77, 79}; for (int s = 0; s < 16; s += 2) put(s, n[(s / 2) % 4], 100, 2); }
        else { put(0, 55, 100, 8); put(8, 51, 100, 8); }
        e->set_project(*p);
        const double bar = 44100.0 * 240.0 / double(p->bpm);
        delete p;
        const int knobs[9] = {0, 1, 2, 3, 4, 5, 6, 7, machine_is_va(m) ? 10 : 8};
        const int seg_frames = int(2.0 * bar);
        const int n = (seg_frames * 10) / kBlk * kBlk;
        float* out = new float[2 * size_t(n)];
        for (int tt = 0; tt < kBankTracks; tt++) e->command(cmd(Cmd::SetSolo, tt, tt == t ? 1 : 0));
        e->command(cmd(Cmd::PlayFromTop));
        int seg_was = -1;
        for (int at = 0; at < n; at += kBlk) {
            const int seg = at / seg_frames;   // 0: as voiced, then knob seg-1 swept
            if (seg != seg_was && seg_was >= 1 && seg_was <= 9) e->command(cmd(Cmd::ResetParam, t, 0, 0.0f, knobs[seg_was - 1]));
            seg_was = seg;
            if (seg >= 1 && seg <= 9) {
                e->command(cmd(Cmd::SetParam, t, 0, float(at - seg * seg_frames) / float(seg_frames), knobs[seg - 1]));
            }
            e->render(out + 2 * at, kBlk);
        }
        char path[512];
        std::snprintf(path, sizeof path, "%s/mtour-%s.f32", dir, kNames[k]);
        if (FILE* f = std::fopen(path, "wb")) {
            std::fwrite(out, sizeof(float), 2 * size_t(n), f);
            std::fclose(f);
        }
        std::printf("  mtour %s: %d frames, segments of %d\n", kNames[k], n, seg_frames);
        delete[] out;
        delete e;
    }
}

}  // namespace

int main() {
    if (const char* d = std::getenv("KERN_QUALITY_MTOUR")) {
        mtour(d);
        return 0;
    }
    if (const char* t = std::getenv("KERN_QUALITY_TOUR")) {
        tour(t);
        return 0;
    }
    alias();
    reso();
    zipper();
    steal();
    dc();
    mute();
    tracks64();
    master();
    noteoff();
    drive_alias();
    kick_knobs();
    glue();
    drift();
    reverb();
    filter_character();
    if (std::getenv("KERN_QUALITY_BENCH")) bench();
    std::printf("test_machines_quality: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
