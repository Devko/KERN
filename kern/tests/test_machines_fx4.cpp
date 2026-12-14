// FX12 and FX13 (docs/concept/34-sounds-effects.md): MULTITAP, AMP, HALF, VINYL, DOUBLER, TUNE and
// HARMONY. The registry rows and their knobs' texts; each engine's job on a signal it can be judged by
// (taps at their times, harmonics and the cabinet's top, the octave down, the scratch that returns, the
// drift of a double, a flat note pulled to the key, a third and a fifth above); the project's key
// reaching the pool; every type running on a track's insert; the pool's counts.
#include "strata_check.hpp"

#include "machines/buses.hpp"
#include "machines/chain.hpp"
#include "machines/fx.hpp"
#include "machines/fxdsp.hpp"
#include "core/scales.hpp"
#include "ipc/fx_panel.hpp"
#include "machines/track.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace kern; using namespace kern::mach;

namespace {

constexpr float kRate = 44100.0f;
constexpr int kBlk = int(KERN_BLOCK_FRAMES);
constexpr float kBeat = 0.5f;
constexpr FxType kNew[] = {FxType::multitap, FxType::amp, FxType::half, FxType::vinyl, FxType::doubler,
                           FxType::tune, FxType::harmony};

FxSlot slot_of(FxType t) {
    FxSlot s{};
    fx_slot_set_type(s, t);
    return s;
}
// A byte for the stepped value `index` of a curve with `steps` values.
uint8_t step_byte(int index, int steps) { return uint8_t(index == steps - 1 ? 127 : (index * 128 + 64) / steps); }

FxPool &pool() {
    static FxPool *p = [] {
        auto *q = new FxPool;
        q->init(kRate);
        return q;
    }();
    return *p;
}

struct Out {
    std::vector<float> l, r;
};
// Runs an engine of `type` on a stereo signal made by `gen(i, channel)`, `frames` long, set from `slot`.
template <class Gen>
Out run(FxType type, const FxSlot &slot, int frames, Gen gen, const uint8_t *key = nullptr) {
    FxEngine *e = pool().take(type);
    CHECK(e != nullptr);
    Out o;
    if (e == nullptr) return o;
    e->key = key;
    e->clear();
    e->set(slot.p, kBeat, true);
    o.l.assign(size_t(frames), 0.0f);
    o.r.assign(size_t(frames), 0.0f);
    std::vector<float> il(size_t{kBlk}, 0.0f), ir(size_t{kBlk}, 0.0f);
    for (int at = 0; at < frames; at += kBlk) {
        const int n = frames - at < kBlk ? frames - at : kBlk;
        for (int i = 0; i < n; i++) {
            il[size_t(i)] = gen(at + i, 0);
            ir[size_t(i)] = gen(at + i, 1);
        }
        e->process(il.data(), ir.data(), o.l.data() + at, o.r.data() + at, n, 1.0f);
    }
    CHECK(e->finite());
    e->clear();
    pool().give(e, false);
    return o;
}

double rms(const std::vector<float> &v, size_t from, size_t to) {
    if (to > v.size()) to = v.size();
    double s = 0.0;
    for (size_t i = from; i < to; i++) s += double(v[i]) * double(v[i]);
    return to > from ? std::sqrt(s / double(to - from)) : 0.0;
}
float peak_of(const std::vector<float> &v) {
    float p = 0.0f;
    for (float x : v) p = std::fmax(p, std::fabs(x));
    return p;
}
bool all_finite(const Out &o) {
    for (float x : o.l) if (!std::isfinite(x)) return false;
    for (float x : o.r) if (!std::isfinite(x)) return false;
    return true;
}
double tone_at(const std::vector<float> &v, double hz, size_t from, size_t to) {
    const double w = 2.0 * M_PI * hz / double(kRate);
    double re = 0.0, im = 0.0;
    for (size_t i = from; i < to; i++) {
        re += double(v[i]) * std::cos(w * double(i));
        im += double(v[i]) * std::sin(w * double(i));
    }
    return 2.0 * std::sqrt(re * re + im * im) / double(to - from);
}
// The frequency by upward zero crossings over [from, to).
double crossing_hz(const std::vector<float> &v, size_t from, size_t to) {
    int n = 0;
    size_t first = 0, last = 0;
    for (size_t i = from + 1; i < to; i++) {
        if (v[i - 1] <= 0.0f && v[i] > 0.0f) {
            if (n == 0) first = i;
            last = i;
            n++;
        }
    }
    return n > 1 ? double(n - 1) * double(kRate) / double(last - first) : 0.0;
}
// The frequency of the strongest line in [lo, hi] Hz over [from, to), by a Goertzel scan at 0.5 Hz.
double peak_hz(const std::vector<float> &v, double lo, double hi, size_t from, size_t to) {
    double best = 0.0, at = lo;
    for (double f = lo; f <= hi; f += 0.5) {
        const double a = tone_at(v, f, from, to);
        if (a > best) {
            best = a;
            at = f;
        }
    }
    return at;
}
auto sine(double hz, float amp = 0.3f) {
    return [=](int i, int) { return amp * float(std::sin(2.0 * M_PI * hz * double(i) / double(kRate))); };
}

}  // namespace

TEST(fx4_registry_rows_texts_and_pool) {
    for (FxType t : kNew) {
        const FxDesc &d = fx_desc(t);
        CHECK(d.nparams >= 4 && d.nparams <= kFxParams);
        CHECK(fx_type_from_key(d.key, std::strlen(d.key)) == t);
        CHECK(fx_category_index(t) >= 0);
        CHECK(pool().free_of(t) >= 4);
        FxSlot s = slot_of(t);
        CHECK(s.type == uint8_t(t) && s.mix == d.mix_def);
        // Every byte of every knob has a text that fits the OLED, and a value that is finite.
        for (int i = 0; i < d.nparams; i++) {
            for (int b = 0; b < 128; b++) {
                char buf[16] = {};
                fx_param_text(d.field[i], uint8_t(b), kBeat, buf, 11);
                CHECK(std::strlen(buf) > 0 && std::strlen(buf) <= 10);
                CHECK(std::isfinite(fx_param_value(d.field[i], uint8_t(b), kBeat)));
            }
        }
    }
    CHECK(std::strcmp(fx_desc(FxType::multitap).category, "DELAY") == 0);
    CHECK(std::strcmp(fx_desc(FxType::doubler).category, "MOD") == 0);
    CHECK(std::strcmp(fx_desc(FxType::amp).category, "DRIVE") == 0);
    for (FxType t : {FxType::half, FxType::vinyl, FxType::tune, FxType::harmony})
        CHECK(fx_category_index(t) == 6);   // SPECIAL
    CHECK(fx_desc(FxType::amp).processor && fx_desc(FxType::half).processor && fx_desc(FxType::vinyl).processor &&
          fx_desc(FxType::tune).processor);
    CHECK(!fx_desc(FxType::multitap).processor && !fx_desc(FxType::doubler).processor &&
          !fx_desc(FxType::harmony).processor);
    CHECK(kFxTypes <= kFxTypesMax);   // ipc/fx_panel.hpp kFxTypesMax
    // Stepped values: TAPS 2..8, INTERVAL -7..+7, KEY C..B then PROJ.
    const FxDesc &mt = fx_desc(FxType::multitap), &hm = fx_desc(FxType::harmony);
    CHECK(int(fx_param_value(mt.field[3], 0, kBeat)) == 2 && int(fx_param_value(mt.field[3], 127, kBeat)) == 8);
    CHECK(int(fx_param_value(hm.field[2], 0, kBeat)) == -7 && int(fx_param_value(hm.field[2], 127, kBeat)) == 7);
    CHECK(int(fx_param_value(hm.field[2], step_byte(7, 15), kBeat)) == 0);
    CHECK(int(fx_param_value(hm.field[2], hm.def[2], kBeat)) == 2 && int(fx_param_value(hm.field[3], hm.def[3], kBeat)) == 4);
    CHECK(int(fx_param_value(hm.field[0], 127, kBeat)) == 12 && int(fx_param_value(hm.field[0], 0, kBeat)) == 0);
    char t[16];
    fx_param_text(hm.field[0], 127, kBeat, t, 11);
    CHECK(std::strcmp(t, "PROJ") == 0);
    fx_param_text(hm.field[2], step_byte(7, 15), kBeat, t, 11);
    CHECK(std::strcmp(t, "OFF") == 0);
    // A click on KEY steps one value.
    FxSlot hs = slot_of(FxType::harmony);
    fx_slot_edit(hs, int(FxField::p0), -1, false, kFxInsert);
    CHECK(int(fx_param_value(hm.field[0], hs.p[0], kBeat)) == 11);
    // The key reaches the engines.
    pool().set_key(7, 5);
    FxEngine *e = pool().take(FxType::tune);
    CHECK(e != nullptr && e->key != nullptr && e->key[0] == 7 && e->key[1] == 5);
    pool().give(e, false);
    pool().set_key(0, 0);
}

TEST(fx4_multitap_taps_sit_at_their_times_and_spread_pans_them) {
    FxSlot s = slot_of(FxType::multitap);
    const FxDesc &d = fx_desc(FxType::multitap);
    s.p[0] = 127;   // the longest TIME (a division), read back below
    const float total = fx_param_value(d.field[0], s.p[0], kBeat);
    s.p[1] = 0;     // FDBK
    s.p[3] = step_byte(2, 7);   // 4 taps
    s.p[4] = step_byte(0, 4);   // EVEN
    s.p[5] = 0;     // SPREAD 0
    const int frames = int(kRate * (total + 0.2f));
    auto imp = [](int i, int) { return i == 0 ? 1.0f : 0.0f; };
    Out o = run(FxType::multitap, s, frames, imp);
    CHECK(all_finite(o));
    int found = 0;
    double last_amp = 10.0;
    for (int k = 1; k <= 4; k++) {
        const int at = int(total * kRate * float(k) / 4.0f);
        float p = 0.0f;
        for (int i = at - 8; i <= at + 8; i++) p = std::fmax(p, std::fabs(o.l[size_t(i)]));
        if (p > 0.02f) found++;
        CHECK(p < last_amp);   // each tap quieter than the one before
        last_amp = p;
    }
    CHECK_EQ(found, 4);
    // Between the taps: silence.
    CHECK(peak_of(std::vector<float>(o.l.begin() + int(total * kRate * 0.30f), o.l.begin() + int(total * kRate * 0.45f))) < 1e-4f);
    // SPREAD 0 is centred; SPREAD up moves taps to one side each.
    double diff0 = 0.0;
    for (size_t i = 0; i < o.l.size(); i++) diff0 += std::fabs(double(o.l[i]) - double(o.r[i]));
    CHECK(diff0 < 1e-6);
    s.p[5] = 127;
    Out w = run(FxType::multitap, s, frames, imp);
    double diff1 = 0.0;
    for (size_t i = 0; i < w.l.size(); i++) diff1 += std::fabs(double(w.l[i]) - double(w.r[i]));
    CHECK(diff1 > 0.1);
    // More FDBK: the pattern comes round again after TIME.
    s.p[5] = 0;
    s.p[1] = 100;
    Out f = run(FxType::multitap, s, int(kRate * (2.0f * total + 0.2f)), imp);
    CHECK(rms(f.l, size_t(total * kRate * 1.1f), size_t(total * kRate * 1.9f)) > 1e-3);
    // RIT bunches the taps early, ACCEL late: the first tap's time against EVEN's.
    double first[3];
    for (int p = 0; p < 3; p++) {
        FxSlot q = s;
        q.p[1] = 0;
        q.p[4] = step_byte(p == 0 ? 0 : (p == 1 ? 1 : 2), 4);
        Out x = run(FxType::multitap, q, frames, imp);
        size_t at = 0;
        while (at < x.l.size() && std::fabs(x.l[at]) < 0.02f) at++;
        first[p] = double(at) / double(kRate);
    }
    CHECK(first[1] < first[0] && first[0] < first[2]);
    // 8 taps: eight peaks.
    s.p[3] = 127;
    Out e8 = run(FxType::multitap, s, frames, imp);
    int peaks = 0;
    for (size_t i = 1; i + 1 < e8.l.size(); i++)
        if (std::fabs(e8.l[i]) > 0.01f && std::fabs(e8.l[i]) >= std::fabs(e8.l[i - 1]) && std::fabs(e8.l[i]) > std::fabs(e8.l[i + 1])) peaks++;
    CHECK_EQ(peaks, 8);
}

TEST(fx4_amp_adds_harmonics_the_cabinet_takes_the_top_and_level_holds) {
    const FxDesc &d = fx_desc(FxType::amp);
    FxSlot s = slot_of(FxType::amp);
    const int frames = int(kRate * 0.6f);
    // GAIN: the third harmonic grows against the fundamental.
    double h3[2];
    for (int g = 0; g < 2; g++) {
        FxSlot q = s;
        q.p[0] = uint8_t(g ? 100 : 5);
        Out o = run(FxType::amp, q, frames, sine(220.0, 0.1f));
        CHECK(all_finite(o));
        h3[g] = tone_at(o.l, 660.0, 8820, size_t(frames)) / tone_at(o.l, 220.0, 8820, size_t(frames));
    }
    std::printf("    AMP third harmonic %.3f (GAIN low) %.3f (GAIN up)\n", h3[0], h3[1]);
    CHECK(h3[1] > 2.0 * h3[0] + 0.02);
    // Level: a -18 dBFS-ish sine comes out within a few dB of what went in, at the defaults and up.
    for (int g : {5, int(d.def[0]), 100, 127}) {
        FxSlot q = s;
        q.p[0] = uint8_t(g);
        Out o = run(FxType::amp, q, frames, sine(220.0, 0.1f));
        const double ratio = rms(o.l, 8820, size_t(frames)) / (0.1 / std::sqrt(2.0));
        std::printf("    AMP GAIN %3d: level %+.1f dB\n", g, 20.0 * std::log10(ratio));
        CHECK(ratio > 0.25 && ratio < 3.0);
    }
    // Full scale at the top GAIN stays bounded.
    {
        FxSlot q = s;
        q.p[0] = 127;
        q.p[5] = 127;
        Out o = run(FxType::amp, q, frames, sine(110.0, 1.0f));
        CHECK(peak_of(o.l) < 1.3f);
    }
    // CAB: the cabinet takes the top (8 kHz against 1 kHz), OFF leaves it.
    double top[4];
    for (int c = 0; c < 4; c++) {
        FxSlot q = s;
        q.p[0] = 5;   // a clean preamp, so the filters are what is measured
        q.p[4] = step_byte(c, 4);
        Out hi = run(FxType::amp, q, frames, sine(8000.0, 0.1f));
        Out mid = run(FxType::amp, q, frames, sine(1000.0, 0.1f));
        top[c] = rms(hi.l, 8820, size_t(frames)) / rms(mid.l, 8820, size_t(frames));
    }
    std::printf("    AMP 8 kHz against 1 kHz: OFF %.3f 1X12 %.3f 4X12 %.3f BASS %.3f\n", top[0], top[1], top[2], top[3]);
    CHECK(top[1] < 0.35 * top[0] && top[2] < 0.35 * top[0] && top[3] < 0.5 * top[0]);
    // TONE STACK: BASS up lifts a low sine against it flat.
    double lo[2];
    for (int b = 0; b < 2; b++) {
        FxSlot q = s;
        q.p[0] = 5;
        q.p[4] = 0;   // OFF
        q.p[1] = uint8_t(b ? 127 : 64);
        Out o = run(FxType::amp, q, frames, sine(100.0, 0.1f));
        lo[b] = rms(o.l, 8820, size_t(frames));
    }
    CHECK(lo[1] > 1.8 * lo[0]);
}

TEST(fx4_half_plays_the_signal_an_octave_down_per_halving) {
    FxSlot s = slot_of(FxType::half);
    s.p[3] = 0;   // WOW off
    s.p[4] = 0;   // FDBK off
    s.p[2] = 127; // TONE open
    const int frames = int(kRate * 2.5f);
    // A rich tone (the first six harmonics of 220 Hz): replayed at half speed its lines are those of 110 Hz.
    // Only multiples of 220 go in, so a line at 110 Hz, or at 55 Hz at a quarter speed, was made by the effect.
    auto rich = [](int i, int) {
        double v = 0.0;
        for (int h = 1; h <= 6; h++) v += std::sin(2.0 * M_PI * 220.0 * h * double(i) / double(kRate)) / double(h);
        return 0.2f * float(v);
    };
    const double sub[3] = {110.0, 55.0, 27.5};
    for (int sp = 0; sp < 3; sp++) {
        FxSlot q = s;
        q.p[0] = step_byte(sp, 3);
        Out o = run(FxType::half, q, frames, rich);
        CHECK(all_finite(o));
        const double at = tone_at(o.l, sub[sp], size_t(kRate * 1.0), size_t(frames));
        const double in = tone_at(o.l, 220.0 * 4.0, size_t(kRate * 1.0), size_t(frames));
        std::printf("    HALF 1/%d: %.1f Hz %.4f (made by the effect), 880 Hz %.4f\n", 2 << sp, sub[sp], at, in);
        CHECK(at > 0.005);
    }
    // FDBK at its top stays bounded.
    FxSlot f = s;
    f.p[4] = 127;
    Out o = run(FxType::half, f, frames, [](int i, int) { return i < 4410 ? 0.9f * float(std::sin(0.05 * i)) : 0.0f; });
    CHECK(all_finite(o) && peak_of(o.l) < 2.0f);
}

TEST(fx4_vinyl_noise_scratch_wow_and_age) {
    FxSlot s = slot_of(FxType::vinyl);
    const int frames = int(kRate * 5.0f);
    auto silent = [](int, int) { return 0.0f; };
    // All the noises off: silence from silence. Each one on makes its own level, bounded.
    {
        FxSlot q = s;
        for (int i = 0; i < 6; i++) q.p[i] = 0;
        Out o = run(FxType::vinyl, q, frames, silent);
        CHECK(peak_of(o.l) < 1e-6f);
    }
    for (int k = 0; k < 5; k++) {
        FxSlot q = s;
        for (int i = 0; i < 6; i++) q.p[i] = 0;
        q.p[k == 3 ? 4 : (k == 4 ? 0 : k)] = 127;   // DUST, POPS, HISS, RUMBLE, DUST again
        if (k == 4) q.p[5] = 127;
        Out o = run(FxType::vinyl, q, frames, silent);
        const double r = rms(o.l, 0, o.l.size());
        std::printf("    VINYL noise %d: rms %.5f peak %.3f\n", k, r, double(peak_of(o.l)));
        CHECK(all_finite(o));
        CHECK(r > 1e-5 && peak_of(o.l) < 1.0f);
    }
    // POPS alone: the scratch comes back every turn (1.8 s): at 0.67 s, 2.47 s and 4.27 s.
    {
        FxSlot q = s;
        for (int i = 0; i < 6; i++) q.p[i] = 0;
        q.p[1] = 127;
        Out o = run(FxType::vinyl, q, frames, silent);
        for (double t : {0.37 * 1.8, 0.37 * 1.8 + 1.8, 0.37 * 1.8 + 3.6}) {
            float p = 0.0f;
            for (size_t i = size_t((t - 0.003) * kRate); i < size_t((t + 0.03) * kRate); i++) p = std::fmax(p, std::fabs(o.l[i]));
            std::printf("    VINYL scratch near %.2f s: %.3f\n", t, double(p));
            CHECK(p > 0.08f);
        }
    }
    // WOW moves the pitch of a steady tone: the frequency in successive windows differs.
    {
        FxSlot q = s;
        for (int i = 0; i < 6; i++) q.p[i] = 0;
        q.p[3] = 127;
        Out o = run(FxType::vinyl, q, frames, sine(1000.0, 0.3f));
        double lo = 1e9, hi = 0.0;
        for (size_t at = size_t(kRate); at + 4410 < o.l.size(); at += 2205) {
            const double f = crossing_hz(o.l, at, at + 4410);
            lo = std::fmin(lo, f);
            hi = std::fmax(hi, f);
        }
        std::printf("    VINYL WOW: 1 kHz between %.1f and %.1f Hz\n", lo, hi);
        CHECK((hi - lo) / 1000.0 > 0.002);
        // and without it the pitch is steady
        q.p[3] = 0;
        Out p = run(FxType::vinyl, q, frames, sine(1000.0, 0.3f));
        CHECK(std::fabs(crossing_hz(p.l, size_t(kRate), size_t(frames)) - 1000.0) < 3.0);
    }
    // AGE takes the top off.
    {
        FxSlot q = s;
        for (int i = 0; i < 6; i++) q.p[i] = 0;
        double r[2];
        for (int a = 0; a < 2; a++) {
            q.p[5] = uint8_t(a ? 127 : 0);
            Out o = run(FxType::vinyl, q, int(kRate), sine(9000.0, 0.3f));
            r[a] = rms(o.l, 8820, o.l.size());
        }
        CHECK(r[1] < 0.3 * r[0]);
    }
}

TEST(fx4_doubler_two_drifting_copies) {
    FxSlot s = slot_of(FxType::doubler);
    const int frames = int(kRate * 4.0f);
    s.p[4] = 127;   // TONE open
    Out o = run(FxType::doubler, s, frames, sine(440.0, 0.3f));
    CHECK(all_finite(o));
    const double level = rms(o.l, 22050, size_t(frames)) / (0.3 / std::sqrt(2.0));
    CHECK(level > 0.6 && level < 1.5);
    // The two sides differ (the copies drift apart) with WIDTH up; WIDTH 0 gives the mid alone.
    double d1 = 0.0, d0 = 0.0;
    for (size_t i = 22050; i < o.l.size(); i++) d1 += std::fabs(double(o.l[i]) - double(o.r[i]));
    CHECK(d1 / double(o.l.size()) > 0.01);
    FxSlot q = s;
    q.p[3] = 0;
    Out m = run(FxType::doubler, q, frames, sine(440.0, 0.3f));
    for (size_t i = 22050; i < m.l.size(); i++) d0 += std::fabs(double(m.l[i]) - double(m.r[i]));
    CHECK(d0 < 1e-6);
    // DETUNE: the pitch of a copy wanders; none and it is steady.
    double span[2];
    for (int dt = 0; dt < 2; dt++) {
        FxSlot z = s;
        z.p[1] = uint8_t(dt ? 127 : 0);
        Out p = run(FxType::doubler, z, frames, sine(1000.0, 0.3f));
        double lo = 1e9, hi = 0.0;
        for (size_t at = size_t(kRate); at + 2205 < p.l.size(); at += 1102) {
            const double f = crossing_hz(p.l, at, at + 2205);
            lo = std::fmin(lo, f);
            hi = std::fmax(hi, f);
        }
        span[dt] = (hi - lo) / 1000.0;
    }
    std::printf("    DOUBLER pitch span %.4f (DETUNE 0) %.4f (DETUNE up)\n", span[0], span[1]);
    CHECK(span[0] < 0.004 && span[1] > 0.01);
}

namespace {
// A voice-like tone: a fundamental and four harmonics.
auto voice(double hz, float amp = 0.25f) {
    return [=](int i, int) {
        double s = 0.0;
        for (int h = 1; h <= 4; h++) s += std::sin(2.0 * M_PI * hz * h * double(i) / double(kRate)) / double(h);
        return amp * float(s);
    };
}
}  // namespace

TEST(fx4_tune_pulls_a_flat_note_to_the_key_and_amount_0_leaves_it) {
    FxSlot s = slot_of(FxType::tune);
    s.p[0] = 0;                       // KEY C
    s.p[1] = step_byte(0, kScaleCount);
    s.p[2] = 0;                       // SPEED: hard
    const int frames = int(kRate * 2.0f);
    // 450 Hz is 39 cents above A4 (440 Hz, in C major): pulled to 440.
    const double in_hz = 450.0;
    Out o = run(FxType::tune, s, frames, voice(in_hz));
    CHECK(all_finite(o));
    const double got = peak_hz(o.l, 400.0, 480.0, size_t(kRate * 1.2), size_t(frames));
    std::printf("    TUNE: %.1f Hz in, %.1f Hz out (A4 440)\n", in_hz, got);
    CHECK(std::fabs(got - 440.0) < 1.0);
    // AMOUNT 0 leaves it as it was.
    FxSlot z = s;
    z.p[3] = 0;
    Out n = run(FxType::tune, z, frames, voice(in_hz));
    CHECK(std::fabs(peak_hz(n.l, 400.0, 480.0, size_t(kRate * 1.2), size_t(frames)) - in_hz) < 1.0);
    // KEY PROJ follows the project's key: A minor and C major hold the same notes; F# major (root 6) pulls 450 Hz
    // (A4 + 39 cents) to A#4 (466.2) or A4? A is not in F# major; nearest is G#4 (415.3) or A#4 (466.2): A#4.
    FxSlot k = s;
    k.p[0] = 127;
    const uint8_t fsharp[2] = {6, 0};
    Out f = run(FxType::tune, k, frames, voice(in_hz), fsharp);
    const double fg = peak_hz(f.l, 400.0, 520.0, size_t(kRate * 1.2), size_t(frames));
    std::printf("    TUNE PROJ F# major: %.1f Hz out (A#4 466.2)\n", fg);
    CHECK(std::fabs(fg - 466.16) < 2.0);
    // Noise in: finite, and not pitched.
    uint32_t seed = 12345;
    Out w = run(FxType::tune, s, frames, [&](int, int) {
        seed = seed * 1664525u + 1013904223u;
        return 0.2f * float(int32_t(seed)) * (1.0f / 2147483648.0f);
    });
    CHECK(all_finite(w) && peak_of(w.l) < 1.0f);
}

TEST(fx4_harmony_voices_sit_a_third_and_a_fifth_above) {
    FxSlot s = slot_of(FxType::harmony);
    s.p[0] = 0;   // C
    s.p[1] = step_byte(0, kScaleCount);   // MAJOR
    s.p[4] = 85;
    const int frames = int(kRate * 2.0f);
    const uint8_t off = step_byte(7, 15);
    // A3 (220 Hz) in C major: +2 steps is C4 (261.6 Hz), +4 steps E4 (329.6 Hz).
    FxSlot a = s;
    a.p[2] = step_byte(9, 15);
    a.p[3] = off;
    Out o = run(FxType::harmony, a, frames, voice(220.0));
    CHECK(all_finite(o));
    const double v1 = peak_hz(o.l, 200.0, 330.0, size_t(kRate * 1.2), size_t(frames));
    // The voice sits left with WIDTH 85: left carries it fully, right nothing.
    CHECK(rms(o.r, size_t(kRate * 1.2), size_t(frames)) < 0.2 * rms(o.l, size_t(kRate * 1.2), size_t(frames)));
    std::printf("    HARMONY V1 +2: %.1f Hz (C4 261.6)\n", v1);
    CHECK(std::fabs(v1 - 261.63) < 4.0);
    FxSlot b = s;
    b.p[2] = off;
    b.p[3] = step_byte(11, 15);
    Out p = run(FxType::harmony, b, frames, voice(220.0));
    const double v2 = peak_hz(p.r, 250.0, 400.0, size_t(kRate * 1.2), size_t(frames));
    std::printf("    HARMONY V2 +4: %.1f Hz (E4 329.6)\n", v2);
    CHECK(std::fabs(v2 - 329.63) < 5.0);
    // Both off: nothing.
    FxSlot c = s;
    c.p[2] = c.p[3] = off;
    Out q = run(FxType::harmony, c, frames, voice(220.0));
    CHECK(peak_of(q.l) < 1e-6f);
    // A fifth below (-4 steps) from C4 (261.6 Hz) in C major: F3 (174.6 Hz)... C4 minus 4 steps is F3.
    FxSlot d = s;
    d.p[2] = step_byte(3, 15);
    d.p[3] = off;
    Out r = run(FxType::harmony, d, frames, voice(261.63));
    const double lo = peak_hz(r.l, 120.0, 230.0, size_t(kRate * 1.2), size_t(frames));
    std::printf("    HARMONY -4 from C4: %.1f Hz (F3 174.6)\n", lo);
    CHECK(std::fabs(lo - 174.61) < 3.0);
}

TEST(fx4_pitch_trackers_start_in_different_blocks_of_their_hop) {
    // The eight TUNE and HARMONY engines of a pool analyse in eight different blocks of a hop, not all in one.
    FxEngine *e[8];
    int n = 0;
    for (int i = 0; i < 4; i++) e[n++] = pool().take(FxType::tune);
    for (int i = 0; i < 4; i++) e[n++] = pool().take(FxType::harmony);
    bool seen[128 / 16] = {};
    int distinct = 0;
    for (int i = 0; i < 8; i++) {
        CHECK(e[i] != nullptr);
        const int ph = vocal_tracker_phase(e[i]);
        CHECK(ph >= 0 && ph < 128 && ph % 16 == 0);   // a block (64 samples at a quarter the rate) apart
        if (ph >= 0 && ph < 128 && !seen[ph / 16]) {
            seen[ph / 16] = true;
            distinct++;
        }
        pool().give(e[i], false);
    }
    CHECK_EQ(distinct, 8);
    CHECK(vocal_tracker_phase(nullptr) == -1);
    FxEngine *d = pool().take(FxType::doubler);
    CHECK(vocal_tracker_phase(d) == -1);
    pool().give(d, false);
}

TEST(fx4_every_new_type_runs_on_a_track_insert) {
    for (FxType t : kNew) {
        if (!(fx_desc(t).where & kFxInsert)) continue;
        Mixer *mixer = new Mixer;
        mixer->init(kRate);
        TrackParams p{};
        p.v[5] = 64;
        p.v[13] = 64;
        ChainMix mix;
        float out[2 * kBlk] = {};
        FxSlot s = slot_of(t);
        bool ok = true;
        float pk = 0.0f;
        for (int b = 0; b < 400; b++) {
            MasterSettings m;
            m.compressor = 0.0f;
            m.warmth = 0.0f;
            mixer->prepare(SendSettings{}, m);
            mixer->chain(0).prepare(p, mix, true);
            mixer->set_key(0, 0);
            mixer->set_insert(0, 0, s, kBeat);
            mixer->begin_block(kBlk);
            float *mono = mixer->scratch();
            for (int i = 0; i < kBlk; i++) mono[i] = 0.25f * std::sin(2.0f * 3.14159265f * 220.0f * float(b * kBlk + i) / kRate);
            mixer->add_track(0, mono);
            mixer->finish_block(out, kBlk);
            for (float x : out) {
                ok = ok && std::isfinite(x);
                pk = std::fmax(pk, std::fabs(x));
            }
        }
        std::printf("    %-9s on an insert: peak %.3f\n", fx_desc(t).name, double(pk));
        CHECK(ok);
        CHECK(pk > 0.001f && pk < 2.0f);
        delete mixer;
    }
}

KERN_STRATA_TEST_MAIN
