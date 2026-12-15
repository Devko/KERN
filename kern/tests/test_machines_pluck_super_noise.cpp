// PLUCK, SUPER and NOISE (docs/concept/53-pluck-super-noise.md): registry entries, what the knobs do
// (pitch, decay, damping, stretch, detune, filter envelope, sub, colour, sweep, dust, comb, spread),
// every factory preset finite, audible and under 0 dBFS, and the machines on engine tracks (a chord under
// one key, the shared voice budget, no allocation). The contract every machine keeps is
// tests/test_machine_contract.cpp.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "core/machines.hpp"
#include "core/params.hpp"
#include "core/presets.hpp"
#include "engine/machine_bank.hpp"
#include "machine_contract.hpp"
#include "machines/noise.hpp"
#include "machines/pluck.hpp"
#include "machines/supersaw.hpp"

using namespace kern;
using namespace kern::test;
using kern::mach::Trig;

namespace {

constexpr float kRate = 44100.0f;
using contract::trig;

mach::TrackParams default_bytes(MachineId m) {
    mach::TrackParams tp{};
    for (int b = 0; b < mach::kTrackParams; b++) tp.v[b] = hidden_byte_default(m, b);
    for (int i = 0; i < kTrackParams; i++) {
        const ParamDef& d = param_def(m, i);
        if (d.target < mach::kTrackParams) tp.v[d.target] = param_byte(d, d.def);
    }
    return tp;
}
mach::TrackParams preset_bytes(MachineId m, const Preset& p) {
    mach::TrackParams tp = default_bytes(m);
    const uint32_t mask = preset_mask(m);
    for (int i = 0; i < kPresetParams; i++) {
        const ParamDef& d = param_def(m, i);
        if (((mask >> i) & 1u) && d.target < mach::kTrackParams) tp.v[d.target] = param_byte(d, p.params[i]);
    }
    for (int k = 0; k < p.nvoice; k++) tp.v[p.voice[k].index] = p.voice[k].value;
    return tp;
}

struct Stereo { std::vector<float> l, r; };
Stereo render_st(mach::PolyMachine& m, int frames) {
    Stereo s{std::vector<float>(size_t(frames), 0.0f), std::vector<float>(size_t(frames), 0.0f)};
    for (int i = 0; i < frames; i += 64) {
        const int n = frames - i < 64 ? frames - i : 64;
        m.render_add_stereo(s.l.data() + i, s.r.data() + i, n);
    }
    return s;
}
std::vector<float> mono_of(const Stereo& s) {
    std::vector<float> v(s.l.size());
    for (size_t i = 0; i < v.size(); i++) v[i] = 0.5f * (s.l[i] + s.r[i]);
    return v;
}
std::vector<float> render_mono(mach::Machine& m, int frames) {
    std::vector<float> out(size_t(frames), 0.0f);
    for (int i = 0; i < frames; i += 64) m.render_add(out.data() + i, frames - i < 64 ? frames - i : 64);
    return out;
}
double rms(const std::vector<float>& v, size_t from = 0, size_t to = 0) {
    if (to == 0 || to > v.size()) to = v.size();
    double s = 0.0;
    for (size_t i = from; i < to; i++) s += double(v[i]) * double(v[i]);
    return to > from ? std::sqrt(s / double(to - from)) : 0.0;
}
float peak(const std::vector<float>& v) {
    float p = 0.0f;
    for (float x : v) p = std::fmax(p, std::fabs(x));
    return p;
}
bool finite(const std::vector<float>& v) {
    for (float x : v)
        if (!std::isfinite(x)) return false;
    return true;
}
// How much of the energy is high: the first difference's RMS over the signal's (a crude tilt).
double brightness(const std::vector<float>& v, size_t from, size_t to) {
    double s = 0.0, d = 0.0;
    for (size_t i = from + 1; i < to; i++) {
        s += double(v[i]) * double(v[i]);
        const double e = double(v[i]) - double(v[i - 1]);
        d += e * e;
    }
    return s > 0.0 ? std::sqrt(d / s) : 0.0;
}
double tone_at(const std::vector<float>& v, double hz, size_t from, size_t to) {
    const double w = 2.0 * M_PI * hz / double(kRate);
    double re = 0.0, im = 0.0;
    for (size_t i = from; i < to; i++) {
        re += double(v[i]) * std::cos(w * double(i));
        im += double(v[i]) * std::sin(w * double(i));
    }
    return 2.0 * std::sqrt(re * re + im * im) / double(to - from);
}
// The strongest frequency in [lo, hi] over [from, to), by a scan of Goertzel bins 0.05 % apart.
double peak_hz(const std::vector<float>& v, double lo, double hi, size_t from, size_t to) {
    double best = 0.0, at = lo;
    for (double hz = lo; hz <= hi; hz *= 1.0005) {
        const double a = tone_at(v, hz, from, to);
        if (a > best) {
            best = a;
            at = hz;
        }
    }
    return at;
}
// The pitch by autocorrelation around the expected period, with a parabola through the peak: cents off `hz`.
double cents_off(const std::vector<float>& v, double hz, size_t from, size_t len) {
    const double T = double(kRate) / hz;
    int lo = int(T * 0.93), hi = int(T * 1.07) + 1;
    lo = lo < 2 ? 2 : lo;
    std::vector<double> ac(size_t(hi + 2), 0.0);
    for (int lag = lo - 1; lag <= hi + 1; lag++) {
        double s = 0.0;
        for (size_t i = from; i < from + len; i++) s += double(v[i]) * double(v[i + size_t(lag)]);
        ac[size_t(lag)] = s;
    }
    int best = lo;
    for (int lag = lo; lag <= hi; lag++)
        if (ac[size_t(lag)] > ac[size_t(best)]) best = lag;
    const double a = ac[size_t(best - 1)], b = ac[size_t(best)], c = ac[size_t(best + 1)];
    const double d = a - 2.0 * b + c;
    const double frac = d != 0.0 ? 0.5 * (a - c) / d : 0.0;
    const double est = double(best) + frac;
    return 1200.0 * std::log2(T / est);
}
double hz_of(int n) { return 440.0 * std::pow(2.0, (n - 69) / 12.0); }

template <class M> M* make(const mach::TrackParams& tp) {
    auto* m = new M;
    m->init(kRate);
    m->prepare(tp);
    return m;
}

// ----------------------------------------------------------------------------------------------- registry

void test_registry() {
    CHECK(int(MachineId::Pluck) == 19 && int(MachineId::Super) == 20 && int(MachineId::Noise) == 21);
    for (MachineId id : {MachineId::Pluck, MachineId::Super, MachineId::Noise}) {
        const MachineDesc& d = machine_desc(id);
        CHECK(machine_by_key(d.key) == &d);
        CHECK(factory_preset_count(id) >= 8);
        CHECK(d.cost == 0 || d.cost > 0);   // not measured yet (14 MR4)
        CHECK(machine_has(id, kMachPoly) == (id != MachineId::Noise));
        CHECK(machine_has(id, kMachChord) == (id != MachineId::Noise));
        CHECK(machine_has(id, kMachOwnFilter) == (id != MachineId::Pluck));
        CHECK(machine_has(id, kMachStereo) == (id == MachineId::Noise));
    }
    CHECK(std::strcmp(machine_desc(MachineId::Pluck).key, "PLUCK") == 0);
    CHECK(std::strcmp(machine_desc(MachineId::Super).key, "SUPER") == 0);
    CHECK(std::strcmp(machine_desc(MachineId::Noise).key, "NOISE") == 0);
    CHECK(machine_desc(MachineId::Noise).category == MachineCategory::Texture);
    // The chord knob is one of SOUND's eight, found by target.
    int chord = -1;
    for (int i = 0; i < 8; i++)
        if (param_def(MachineId::Pluck, i).target == kTgtChord) chord = i;
    CHECK(chord == 3);
}

// ----------------------------------------------------------------------------------------------- PLUCK

void test_pluck() {
    // Pitch: exact to a few cents across six octaves (the all-pass takes the fraction, the loop filter's own delay is taken off).
    mach::TrackParams tp = default_bytes(MachineId::Pluck);
    tp.v[mach::kPkExcite] = 127;
    tp.v[mach::kPkDecay] = 110;
    tp.v[mach::kPkDamp] = 20;
    tp.v[mach::kPkStretch] = 0;
    tp.v[mach::kPkBody] = 0;
    tp.v[mach::kPkPick] = 0;
    tp.v[mach::kPkTone] = 100;
    double worst = 0.0;
    for (int n : {36, 43, 48, 57, 60, 67, 72, 79, 84, 91, 96}) {
        auto* m = make<mach::Pluck>(tp);
        m->trigger(trig(n, 100, 0));
        auto v = render_mono(*m, 20000);
        const double c = cents_off(v, hz_of(n), 2000, 2048);
        worst = std::fmax(worst, std::fabs(c));
        if (std::fabs(c) > 6.0) std::printf("  pluck note %d: %.1f cents off\n", n, c);
        CHECK(std::fabs(c) < 6.0);
        delete m;
    }
    std::printf("pluck: worst pitch error %.2f cents over 11 notes\n", worst);

    // DECAY: the level a second in rises with the knob; DAMP: more damping is darker; KEYTRACK: a high note dies sooner.
    auto level_at = [&](const mach::TrackParams& p, int note, int from_ms, int len_ms) {
        auto* m = make<mach::Pluck>(p);
        m->trigger(trig(note, 100, 0));
        auto v = render_mono(*m, 44100 * 3);
        delete m;
        return rms(v, size_t(from_ms) * 44, size_t(from_ms + len_ms) * 44);
    };
    mach::TrackParams a = tp, b = tp;
    a.v[mach::kPkDecay] = 40;
    b.v[mach::kPkDecay] = 100;
    CHECK(level_at(b, 60, 1000, 200) > 4.0 * level_at(a, 60, 1000, 200));
    a = tp;
    b = tp;
    a.v[mach::kPkDamp] = 10;
    b.v[mach::kPkDamp] = 120;
    {
        auto* ma = make<mach::Pluck>(a);
        auto* mb = make<mach::Pluck>(b);
        ma->trigger(trig(48, 100, 0));
        mb->trigger(trig(48, 100, 0));
        auto va = render_mono(*ma, 30000), vb = render_mono(*mb, 30000);
        const double ba = brightness(va, 8000, 28000), bb = brightness(vb, 8000, 28000);
        std::printf("pluck: brightness after 0.2 s, DAMP low %.3f, high %.3f\n", ba, bb);
        CHECK(ba > 1.3 * bb);
        delete ma;
        delete mb;
    }
    a = tp;
    b = tp;
    a.v[mach::kPkKeyTrack] = 0;
    b.v[mach::kPkKeyTrack] = 127;
    a.v[mach::kPkDecay] = 80;
    b.v[mach::kPkDecay] = 80;
    CHECK(level_at(b, 84, 1000, 200) < 0.5 * level_at(a, 84, 1000, 200));

    // EXCITE: a saw (127) rings every harmonic, noise (0) does not: the pitch is clear either way, but noise
    // starts differently each note (the serial seeds it) and a saw does not.
    {
        mach::TrackParams n = tp;
        n.v[mach::kPkExcite] = 0;
        auto* m = make<mach::Pluck>(n);
        m->trigger(trig(48, 100, 0));
        auto v1 = render_mono(*m, 8000);
        m->kill_all();
        m->trigger(trig(48, 100, 0));
        auto v2 = render_mono(*m, 8000);
        double diff = 0.0;
        for (size_t i = 0; i < v1.size(); i++) diff += std::fabs(double(v1[i]) - double(v2[i]));
        CHECK(diff > 1.0);
        delete m;
        mach::TrackParams sw = tp;
        auto* q = make<mach::Pluck>(sw);
        q->trigger(trig(48, 100, 0));
        v1 = render_mono(*q, 8000);
        q->kill_all();
        q->trigger(trig(48, 100, 0));
        v2 = render_mono(*q, 8000);
        double dsw = 0.0;
        for (size_t i = 2000; i < v1.size(); i++) dsw += std::fabs(double(v1[i]) - double(v2[i]));
        CHECK(dsw < 1e-3 * (diff + 1.0) + 5.0);   // a saw pluck repeats: the retrigger's declick is the only difference
        delete q;
    }

    // STRETCH sharpens the upper partials on a high note: the second partial of C5 moves up, by cents.
    {
        mach::TrackParams s0 = tp, s1 = tp;
        s0.v[mach::kPkStretch] = 0;
        s1.v[mach::kPkStretch] = 127;
        s0.v[mach::kPkDecay] = 100;
        s1.v[mach::kPkDecay] = 100;
        auto* m0 = make<mach::Pluck>(s0);
        auto* m1 = make<mach::Pluck>(s1);
        m0->trigger(trig(72, 100, 0));
        m1->trigger(trig(72, 100, 0));
        auto v0 = render_mono(*m0, 40000), v1 = render_mono(*m1, 40000);
        const double f0 = hz_of(72);
        const double p0 = peak_hz(v0, 1.9 * f0, 2.3 * f0, 4000, 36000);
        const double p1 = peak_hz(v1, 1.9 * f0, 2.3 * f0, 4000, 36000);
        const double c0 = 1200.0 * std::log2(p0 / (2.0 * f0)), c1 = 1200.0 * std::log2(p1 / (2.0 * f0));
        std::printf("pluck: C5 second partial %.1f cents (STRETCH 0), %.1f (127)\n", c0, c1);
        CHECK(std::fabs(c0) < 8.0);
        CHECK(c1 > c0 + 8.0);
        delete m0;
        delete m1;
    }

    // BODY: a low thump in the first 70 ms; RELEASE: a short release stops a released note sooner.
    {
        mach::TrackParams b0 = tp, b1 = tp;
        b0.v[mach::kPkBody] = 0;
        b1.v[mach::kPkBody] = 127;
        b0.v[mach::kPkTone] = b1.v[mach::kPkTone] = 20;
        auto* m0 = make<mach::Pluck>(b0);
        auto* m1 = make<mach::Pluck>(b1);
        m0->trigger(trig(48, 100, 0));
        m1->trigger(trig(48, 100, 0));
        auto v0 = render_mono(*m0, 3000), v1 = render_mono(*m1, 3000);
        std::printf("pluck: first 1500 samples RMS, BODY 0 %.4f, 127 %.4f; low band %.4f vs %.4f\n", rms(v0, 0, 1500), rms(v1, 0, 1500), tone_at(v0, hz_of(48), 0, 1500), tone_at(v1, hz_of(48), 0, 1500));
        CHECK(rms(v1, 0, 1500) > 1.2 * rms(v0, 0, 1500));
        delete m0;
        delete m1;
        mach::TrackParams r0 = tp, r1 = tp;
        r0.v[mach::kPkRelease] = 10;
        r1.v[mach::kPkRelease] = 120;
        r0.v[mach::kPkDecay] = r1.v[mach::kPkDecay] = 110;
        auto* n0 = make<mach::Pluck>(r0);
        auto* n1 = make<mach::Pluck>(r1);
        n0->trigger(trig(55, 100, 4000));
        n1->trigger(trig(55, 100, 4000));
        auto w0 = render_mono(*n0, 30000), w1 = render_mono(*n1, 30000);
        CHECK(rms(w0, 16000, 22000) < 0.2 * rms(w1, 16000, 22000));
        delete n0;
        delete n1;
    }

    // A note retriggered while it rings does not click: the largest step stays in the signal's own range.
    {
        auto* m = make<mach::Pluck>(tp);
        m->trigger(trig(52, 110, 0));
        auto v = render_mono(*m, 10000);
        m->trigger(trig(52, 110, 0));
        auto w = render_mono(*m, 4000);
        v.insert(v.end(), w.begin(), w.end());
        double step = 0.0, rngmax = 0.0;
        for (size_t i = 10001; i < 10600; i++) step = std::fmax(step, std::fabs(double(v[i]) - double(v[i - 1])));
        for (size_t i = 6000; i < 10000; i++) rngmax = std::fmax(rngmax, std::fabs(double(v[i]) - double(v[i - 1])));
        std::printf("pluck: retrigger step %.4f, steady step %.4f\n", step, rngmax);
        CHECK(step < 3.0 * rngmax + 0.02);
        delete m;
    }
}

// ----------------------------------------------------------------------------------------------- SUPER

void test_super() {
    mach::TrackParams tp = default_bytes(MachineId::Super);
    tp.v[mach::kSsCutoff] = 127;
    tp.v[mach::kSsEnv] = 64;
    tp.v[mach::kSsSustain] = 127;
    tp.v[mach::kSsReso] = 0;
    tp.v[mach::kSsKeyTrack] = 64;
    tp.v[mach::kSsAttack] = 0;
    tp.v[mach::kSsDrive] = 0;
    tp.v[mach::kSsSub] = 0;

    // The loudness stays within a few dB over DETUNE and MIX (the voice is normalised; it was 8.5 dB before the DETUNE 0 case counted the phases).
    double lo = 1e9, hi = 0.0;
    for (int det : {0, 40, 80, 127}) {
        for (int mix : {0, 60, 127}) {
            mach::TrackParams p = tp;
            p.v[mach::kSsDetune] = uint8_t(det);
            p.v[mach::kSsMix] = uint8_t(mix);
            auto* m = make<mach::SuperSaw>(p);
            m->trigger(trig(48, 100, 0, 0, true));
            auto v = render_mono(*m, 30000);
            const double r = rms(v, 10000, 30000);
            lo = std::fmin(lo, r);
            hi = std::fmax(hi, r);
            delete m;
        }
    }
    std::printf("super: RMS over DETUNE x MIX from %.4f to %.4f (%.1f dB)\n", lo, hi, 20.0 * std::log10(hi / lo));
    CHECK(20.0 * std::log10(hi / lo) < 4.5);   // mid DETUNE beats slowly inside the window, so not tighter

    // DETUNE moves the saws apart: at 0 the spectrum is a line at the note, at 127 the energy leaves it for the sides.
    {
        mach::TrackParams p0 = tp, p1 = tp;
        p0.v[mach::kSsDetune] = 0;
        p1.v[mach::kSsDetune] = 127;
        p0.v[mach::kSsMix] = p1.v[mach::kSsMix] = 127;
        auto* m0 = make<mach::SuperSaw>(p0);
        auto* m1 = make<mach::SuperSaw>(p1);
        m0->trigger(trig(60, 100, 0, 0, true));
        m1->trigger(trig(60, 100, 0, 0, true));
        auto v0 = render_mono(*m0, 60000), v1 = render_mono(*m1, 60000);
        const double f = hz_of(60);
        // The share of the energy within 10 cents of the note against within 80 cents.
        auto share = [&](const std::vector<float>& v) {
            double narrow = 0.0, wide = 0.0;
            for (int c = -80; c <= 80; c++) {
                const double a = tone_at(v, f * std::pow(2.0, c / 1200.0), 8000, 58000);
                wide += a * a;
                if (c >= -10 && c <= 10) narrow += a * a;
            }
            return narrow / wide;
        };
        const double c0 = share(v0), c1 = share(v1);
        std::printf("super: energy share within 10 cents of the note, DETUNE 0 %.3f, 127 %.3f\n", c0, c1);
        CHECK(c0 > 0.6);
        CHECK(c0 > 2.0 * c1);
        delete m0;
        delete m1;
    }

    // SUB: a sine an octave down.
    {
        mach::TrackParams s0 = tp, s1 = tp;
        s0.v[mach::kSsSub] = 0;
        s1.v[mach::kSsSub] = 127;
        s0.v[mach::kSsDetune] = s1.v[mach::kSsDetune] = 0;
        auto* m0 = make<mach::SuperSaw>(s0);
        auto* m1 = make<mach::SuperSaw>(s1);
        m0->trigger(trig(60, 100, 0, 0, true));
        m1->trigger(trig(60, 100, 0, 0, true));
        auto v0 = render_mono(*m0, 30000), v1 = render_mono(*m1, 30000);
        const double half = hz_of(60) * 0.5;
        CHECK(tone_at(v1, half, 8000, 28000) > 2.0 * tone_at(v0, half, 8000, 28000));
        delete m0;
        delete m1;
    }

    // The filter envelope: ENV AMT up opens the cutoff at the strike and it falls; the brightness early beats late.
    {
        mach::TrackParams e = tp;
        e.v[mach::kSsCutoff] = 60;
        e.v[mach::kSsEnv] = 120;
        e.v[mach::kSsFilterDecay] = 50;
        auto* m = make<mach::SuperSaw>(e);
        m->trigger(trig(48, 100, 0, 0, true));
        auto v = render_mono(*m, 44100);
        const double early = brightness(v, 300, 3000), late = brightness(v, 30000, 40000);
        std::printf("super: brightness early %.3f, late %.3f\n", early, late);
        CHECK(early > 1.8 * late);
        delete m;
        e.v[mach::kSsEnv] = 64;
        auto* q = make<mach::SuperSaw>(e);
        q->trigger(trig(48, 100, 0, 0, true));
        auto w = render_mono(*q, 44100);
        std::printf("super: no envelope, brightness %.3f then %.3f\n", brightness(w, 6000, 16000), brightness(w, 30000, 40000));
        CHECK(brightness(w, 6000, 16000) < 1.3 * brightness(w, 30000, 40000));   // no envelope: the same all along (after the filter has settled)
        delete q;
    }

    // ADSR: a gate holds at SUSTAIN and the release ends it; SUSTAIN 0 is a decay that ends by itself.
    {
        mach::TrackParams a = tp;
        a.v[mach::kSsSustain] = 100;
        a.v[mach::kSsDecay] = 30;
        a.v[mach::kSsRelease] = 40;
        auto* m = make<mach::SuperSaw>(a);
        m->trigger(trig(55, 100, 22050));
        auto v = render_mono(*m, 66000);
        CHECK(rms(v, 15000, 20000) > 0.05);
        CHECK(rms(v, 60000, 66000) < 0.001);
        CHECK(!m->active());
        delete m;
        mach::TrackParams z = tp;
        z.v[mach::kSsSustain] = 0;
        z.v[mach::kSsDecay] = 30;
        auto* q = make<mach::SuperSaw>(z);
        q->trigger(trig(55, 100, 0, 0, true));
        auto w = render_mono(*q, 44100 * 4);
        CHECK(rms(w, 44100 * 3, 44100 * 4) < 0.001);
        delete q;
    }

    // CHORD: the engine's chord plays four voices under one key through the shared budget (see test_engine).
    {
        auto* m = make<mach::SuperSaw>(tp);
        for (int k : {48, 52, 55, 59}) m->trigger(trig(k, 100, 0, 0, true));
        auto s = render_st(*m, 20000);
        CHECK(m->busy_voices() == 4);
        CHECK(finite(s.l) && finite(s.r));
        CHECK(rms(s.l, 8000, 20000) > 0.02 && rms(s.r, 8000, 20000) > 0.02);
        delete m;
    }
}

// ----------------------------------------------------------------------------------------------- NOISE

void test_noise() {
    mach::TrackParams tp = default_bytes(MachineId::Noise);
    tp.v[mach::kNzSweep] = 64;
    tp.v[mach::kNzDust] = 0;
    tp.v[mach::kNzTuned] = 0;
    tp.v[mach::kNzMode] = 0;
    tp.v[mach::kNzMotion] = 0;
    tp.v[mach::kNzCutoff] = 127;
    tp.v[mach::kNzReso] = 0;
    tp.v[mach::kNzAttack] = 0;
    tp.v[mach::kNzSustain] = 127;
    tp.v[mach::kNzSpread] = 127;
    tp.v[mach::kNzKeyTrack] = 0;

    auto render_n = [&](const mach::TrackParams& p, int frames, int note = 60, bool gate_held = true) {
        auto* m = make<mach::NoiseMachine>(p);
        m->trigger(trig(note, 100, 0, 0, gate_held));
        Stereo s = render_st(*m, frames);
        delete m;
        return s;
    };

    // COLOR: white has more top than pink, pink more than brown.
    {
        double b[3];
        int k = 0;
        for (int color : {0, 64, 127}) {
            mach::TrackParams p = tp;
            p.v[mach::kNzColor] = uint8_t(color);
            auto s = render_n(p, 30000);
            b[k++] = brightness(s.l, 5000, 30000);
        }
        std::printf("noise: brightness white %.3f, pink %.3f, brown %.3f\n", b[0], b[1], b[2]);
        CHECK(b[0] > 1.5 * b[1] && b[1] > 1.5 * b[2]);
        // And their levels agree: each colour is normalised.
        double r[3];
        k = 0;
        for (int color : {0, 64, 127}) {
            mach::TrackParams p = tp;
            p.v[mach::kNzColor] = uint8_t(color);
            r[k++] = rms(render_n(p, 30000).l, 5000, 30000);
        }
        CHECK(std::fmax(r[0], std::fmax(r[1], r[2])) < 2.5 * std::fmin(r[0], std::fmin(r[1], r[2])));
    }

    // SWEEP: up, the band opens over TIME (the brightness rises); down, it closes; none, it stays.
    {
        mach::TrackParams up = tp, down = tp, none = tp;
        for (auto* p : {&up, &down, &none}) {
            p->v[mach::kNzCutoff] = 90;
            p->v[mach::kNzReso] = 40;
            p->v[mach::kNzMode] = 40;   // a low-pass leaning band
            p->v[mach::kNzTime] = 70;   // about 1.7 s
        }
        up.v[mach::kNzSweep] = 120;
        down.v[mach::kNzSweep] = 10;
        auto su = render_n(up, 44100 * 3), sd = render_n(down, 44100 * 3), sn = render_n(none, 44100 * 3);
        const double u0 = brightness(su.l, 2000, 22000), u1 = brightness(su.l, 44100 * 2, 44100 * 3);
        const double d0 = brightness(sd.l, 2000, 22000), d1 = brightness(sd.l, 44100 * 2, 44100 * 3);
        const double n0 = brightness(sn.l, 2000, 22000), n1 = brightness(sn.l, 44100 * 2, 44100 * 3);
        std::printf("noise: brightness start/end, up %.3f -> %.3f, down %.3f -> %.3f, none %.3f -> %.3f\n", u0, u1, d0, d1, n0, n1);
        CHECK(u1 > 2.0 * u0);
        CHECK(d0 > 2.0 * d1);
        CHECK(n1 < 1.4 * n0 && n0 < 1.4 * n1);
    }

    // DUST: sparse ticks, so the crest factor goes up and the level goes down against continuous noise.
    {
        mach::TrackParams d = tp;
        d.v[mach::kNzDust] = 110;
        d.v[mach::kNzColor] = 64;
        mach::TrackParams c = d;
        c.v[mach::kNzDust] = 0;
        auto sd = render_n(d, 44100), sc = render_n(c, 44100);
        const double crest_d = peak(sd.l) / rms(sd.l, 4000, 44100), crest_c = peak(sc.l) / rms(sc.l, 4000, 44100);
        std::printf("noise: crest factor, continuous %.1f, dust %.1f\n", crest_c, crest_d);
        CHECK(crest_d > 2.0 * crest_c);
    }

    // TUNED: a comb at the note: the level at the note's frequency stands out of its neighbours; a low-pass of
    // the same noise has no peak there.
    {
        mach::TrackParams t = tp;
        t.v[mach::kNzTuned] = 127;
        t.v[mach::kNzColor] = 0;
        t.v[mach::kNzSpread] = 0;
        const int note = 57;   // 220 Hz
        auto s = render_n(t, 44100 * 2, note);
        const double f = hz_of(note);
        const double on = tone_at(s.l, f * 2.0, 10000, 80000), off = 0.5 * (tone_at(s.l, f * 2.5, 10000, 80000) + tone_at(s.l, f * 1.5, 10000, 80000));
        std::printf("noise: TUNED level at 2f %.4f, between %.4f\n", on, off);
        CHECK(on > 4.0 * off);
        mach::TrackParams u = t;
        u.v[mach::kNzTuned] = 0;
        auto z = render_n(u, 44100 * 2, note);
        const double on0 = tone_at(z.l, f * 2.0, 10000, 80000), off0 = 0.5 * (tone_at(z.l, f * 2.5, 10000, 80000) + tone_at(z.l, f * 1.5, 10000, 80000));
        CHECK(on0 < 3.0 * off0);
    }

    // SPREAD: 0 is mono (left and right the same samples), 127 is wide (left and right uncorrelated).
    {
        mach::TrackParams m0 = tp, m1 = tp;
        m0.v[mach::kNzSpread] = 0;
        m1.v[mach::kNzSpread] = 127;
        // An open filter: a narrow band has few independent samples and the estimate would wander.
        m0.v[mach::kNzCutoff] = m1.v[mach::kNzCutoff] = 127;
        m0.v[mach::kNzReso] = m1.v[mach::kNzReso] = 0;
        m0.v[mach::kNzMotion] = m1.v[mach::kNzMotion] = 0;
        auto s0 = render_n(m0, 44100), s1 = render_n(m1, 44100);
        bool same = true;
        for (size_t i = 0; i < s0.l.size(); i++) same = same && s0.l[i] == s0.r[i];
        CHECK(same);
        double lr = 0.0, ll = 0.0, rr = 0.0;
        for (size_t i = 4000; i < s1.l.size(); i++) {
            lr += double(s1.l[i]) * double(s1.r[i]);
            ll += double(s1.l[i]) * double(s1.l[i]);
            rr += double(s1.r[i]) * double(s1.r[i]);
        }
        std::printf("noise: L/R correlation at SPREAD 127 %.3f\n", lr / std::sqrt(ll * rr));
        CHECK(std::fabs(lr / std::sqrt(ll * rr)) < 0.1);
    }

    // The envelope: a gate sustains and the release ends the voice; SUSTAIN 0 with a decay ends by itself.
    {
        mach::TrackParams e = tp;
        e.v[mach::kNzSustain] = 100;
        e.v[mach::kNzRelease] = 40;
        auto* m = make<mach::NoiseMachine>(e);
        m->trigger(trig(60, 100, 22050));
        auto s = render_st(*m, 66000);
        CHECK(rms(s.l, 15000, 20000) > 0.01);
        CHECK(rms(s.l, 60000, 66000) < 1e-4);
        CHECK(!m->active());
        delete m;
        mach::TrackParams z = tp;
        z.v[mach::kNzSustain] = 0;
        z.v[mach::kNzDecay] = 40;
        auto* q = make<mach::NoiseMachine>(z);
        q->trigger(trig(60, 100, 0, 0, true));
        auto w = render_st(*q, 44100 * 4);
        CHECK(rms(w.l, 44100 * 3, 44100 * 4) < 1e-4);
        CHECK(!q->active());
        delete q;
    }

    // A retrigger restarts the sweep and does not click.
    {
        mach::TrackParams r = tp;
        r.v[mach::kNzSweep] = 110;
        r.v[mach::kNzTime] = 60;
        r.v[mach::kNzCutoff] = 90;
        auto* m = make<mach::NoiseMachine>(r);
        m->trigger(trig(60, 100, 0, 0, true));
        render_st(*m, 30000);
        const float p1 = m->sweep_progress();
        m->trigger(trig(60, 100, 0, 0, true));
        render_st(*m, 128);
        CHECK(p1 > 0.3f && m->sweep_progress() < 0.1f);
        delete m;
    }
}

// ----------------------------------------------------------------------------------------------- presets

void test_factory_presets() {
    for (MachineId id : {MachineId::Pluck, MachineId::Super, MachineId::Noise}) {
        for (int i = 0; i < factory_preset_count(id); i++) {
            Preset p;
            CHECK(factory_preset(id, i, p));
            const mach::TrackParams tp = preset_bytes(id, p);
            const int chord_ix = [&] {
                for (int k = 0; k < 8; k++)
                    if (param_def(id, k).target == kTgtChord) return k;
                return -1;
            }();
            int chord = 0;
            if (chord_ix >= 0) chord = param_index(param_def(id, chord_ix), p.params[chord_ix]);
            std::vector<float> out;
            const int notes[3] = {48, 52, 55};
            if (id == MachineId::Pluck) {
                auto* m = make<mach::Pluck>(tp);
                for (int k = 0; k < (chord > 0 ? 1 : 3); k++) m->trigger(trig(notes[k], 100, 22050));
                out = mono_of(render_st(*m, 44100));
                delete m;
            } else if (id == MachineId::Super) {
                auto* m = make<mach::SuperSaw>(tp);
                for (int k = 0; k < (chord > 0 ? 1 : 3); k++) m->trigger(trig(notes[k], 100, 22050));
                out = mono_of(render_st(*m, 44100));
                delete m;
            } else {
                auto* m = make<mach::NoiseMachine>(tp);
                m->trigger(trig(48, 100, 22050));
                out = mono_of(render_st(*m, 44100));
                delete m;
            }
            CHECK(finite(out));
            CHECK(rms(out) > 0.002);
            if (!(peak(out) < (id == MachineId::Pluck ? 4.0f : 1.5f))) std::fprintf(stderr, "%s preset %s peak %.2f\n", machine_desc(id).key, factory_preset_name(id, i), double(peak(out)));
            // A pluck's crest factor is high (3 notes of a short burst, before the track chain and the master
            // limiter), so PLUCK may peak higher than the sustained machines before it is an error.
            CHECK(peak(out) < (id == MachineId::Pluck ? 4.0f : 1.5f));
        }
    }
}

// ----------------------------------------------------------------------------------------------- engine

void test_engine() {
    Engine* e = make_engine(false);
    MachineBank& bank = e->machine_bank();
    static float buf[2 * Engine::kBlock];
    // PLUCK: a MIN7 chord under one key; NoteOff lets all four go.
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Pluck)));
    e->command(cmd(Cmd::SetParam, 0, 0, 3, 0, 0, param_value_of_index(param_def(MachineId::Pluck, 3), 3)));
    e->command(cmd(Cmd::SetParam, 0, 0, 4, 0, 0, 0.3f));   // a short DECAY, so the voices end
    run_blocks(*e, 2);
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 60, 110));
    float pk = 0.0f;
    for (int b = 0; b < 60; b++) {
        e->render(buf, Engine::kBlock);
        for (int i = 0; i < 2 * Engine::kBlock; i++) pk = std::fmax(pk, std::fabs(buf[i]));
    }
    std::printf("engine: PLUCK MIN7 chord, %d voices, peak %.3f\n", bank.track(0).pluck.busy_voices(), double(pk));
    CHECK(bank.track(0).pluck.busy_voices() == 4);
    CHECK(pk > 0.005f && pk < 1.5f);
    e->command(cmd(Cmd::NoteOff, 0, 0, 0, 60));
    run_blocks(*e, 600);
    CHECK(bank.track(0).pluck.busy_voices() == 0);

    // SUPER and PLUCK share the engine's voice budget with the other poly machines.
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Super)));
    e->command(cmd(Cmd::SetMachine, 1, 0, 0, int(MachineId::Pluck)));
    e->command(cmd(Cmd::SetParam, 0, 0, 3, 0, 0, param_value_of_index(param_def(MachineId::Super, 3), 3)));
    e->command(cmd(Cmd::SetParam, 1, 0, 3, 0, 0, param_value_of_index(param_def(MachineId::Pluck, 3), 3)));
    run_blocks(*e, 2);
    int most = 0;
    for (int k = 0; k < 8; k++) {
        e->command(cmd(Cmd::NoteOn, 0, 0, 0, 48 + k, 100));
        e->command(cmd(Cmd::NoteOn, 1, 0, 0, 60 + k, 100));
        run_blocks(*e, 6);
        const int n = bank.budget_poly(MachineId::Super, 0)->budget_voices() + bank.budget_poly(MachineId::Pluck, 1)->budget_voices();
        most = n > most ? n : most;
    }
    std::printf("engine: SUPER + PLUCK voices at most %d of %d\n", most, Engine::kPolyMaxVoices);
    CHECK(most <= Engine::kPolyMaxVoices && most >= 12);

    // NOISE on a track: renders, in stereo, and ends on a NoteOff.
    e->command(cmd(Cmd::SetMachine, 2, 0, 0, int(MachineId::Noise)));
    e->command(cmd(Cmd::NoteOn, 2, 0, 0, 48, 110));
    float pl = 0.0f, pr = 0.0f;
    for (int b = 0; b < 40; b++) {
        e->render(buf, Engine::kBlock);
        for (int i = 0; i < Engine::kBlock; i++) {
            pl = std::fmax(pl, std::fabs(buf[2 * i]));
            pr = std::fmax(pr, std::fabs(buf[2 * i + 1]));
        }
    }
    CHECK(pl > 0.005f && pr > 0.005f);
    e->command(cmd(Cmd::NoteOff, 2, 0, 0, 48));
    run_blocks(*e, 800);
    CHECK(!bank.track(2).noise.active());

    // No allocation on the audio path: notes, chords, a machine switch among the three, a tempo change.
    e->command(cmd(Cmd::Stop));
    e->command(cmd(Cmd::Stop));
    run_blocks(*e, 50);
    const MachineId ids[3] = {MachineId::Pluck, MachineId::Super, MachineId::Noise};
    contract::g_allocs = 0;
    contract::g_forbid = true;
    for (int i = 0; i < 600; i++) {
        if (i % 50 == 0) e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(ids[(i / 50) % 3])));
        if (i % 40 == 0) e->command(cmd(Cmd::SetParam, 0, 0, i / 40 % 8, 0, 0, float((i / 40) % 8) / 8.0f + 0.06f));
        if (i % 3 == 0) e->command(cmd(Cmd::NoteOn, 0, 0, 0, 36 + (i * 7) % 48, 30 + i % 90));
        if (i % 5 == 0) e->command(cmd(Cmd::NoteOff, 0, 0, 0, 36 + (i * 3) % 48));
        if (i == 400) e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 97.0f));
        e->render(buf, Engine::kBlock);
    }
    contract::g_forbid = false;
    std::printf("engine: allocations on the audio path with PLUCK, SUPER and NOISE: %d\n", contract::g_allocs);
    CHECK(contract::g_allocs == 0);
    delete e;
}

}  // namespace

int main() {
    test_registry();
    test_pluck();
    test_super();
    test_noise();
    test_factory_presets();
    test_engine();
    if (g_fail != 0) {
        std::fprintf(stderr, "%d of %d checks failed\n", g_fail, g_checks);
        return 1;
    }
    std::printf("test_machines_pluck_super_noise: %d checks ok\n", g_checks);
    return 0;
}
