// FX9's phase 2 types (docs/concept/40-effects-backlog.md): DUB, REVERSE, ROOM, SPRING, GATED, TAPE SAT, COMB,
// GATE, TRANSIENT, RING, SHIFT, STUTTER, GRAIN. The registry rows and their knobs' texts; each engine's job on
// a signal it can be judged by (echoes at their times, a tail that is held then cut, harmonics, a comb's lines,
// the sidebands of a ring and a shift, repeats equal to each other, a grain pitched an octave up); every type
// running on a track's insert, silent in silent out, finite throughout.
#include "strata_check.hpp"

#include "core/scales.hpp"
#include "ipc/fx_panel.hpp"
#include "machines/buses.hpp"
#include "machines/chain.hpp"
#include "machines/fx.hpp"
#include "machines/fxdsp.hpp"
#include "machines/track.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

using namespace kern; using namespace kern::mach;

namespace {

constexpr float kRate = 44100.0f;
constexpr int kBlk = int(KERN_BLOCK_FRAMES);
constexpr float kBeat = 0.5f;
constexpr FxType kNew[] = {FxType::dub,       FxType::reverse_delay, FxType::room,   FxType::spring, FxType::gated,
                           FxType::tape_sat,  FxType::comb,          FxType::gate,   FxType::transient, FxType::ring,
                           FxType::shifter,   FxType::stutter,       FxType::grain};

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
auto sine(double hz, float amp = 0.3f) {
    return [=](int i, int) { return amp * float(std::sin(2.0 * M_PI * hz * double(i) / double(kRate))); };
}

}  // namespace

namespace {

// A deterministic white noise, amplitude `amp`.
auto noise(float amp, uint32_t seed = 12345u) {
    auto st = std::make_shared<uint32_t>(seed);
    auto cache = std::make_shared<std::vector<float>>();
    return [=](int i, int c) mutable {
        const size_t k = size_t(i) * 2 + size_t(c);
        while (cache->size() <= k) {
            *st = *st * 1664525u + 1013904223u;
            cache->push_back(amp * (float(*st >> 8) * (1.0f / 8388608.0f) - 1.0f));
        }
        return (*cache)[k];
    };
}
int secs(double s) { return int(s * double(kRate)); }
// The byte of `field`'s curve whose value is nearest `want`.
int byte_for(FxType t, int param, double want) {
    int best = 0;
    double err = 1e9;
    for (int b = 0; b < 128; b++) {
        const double d = std::fabs(double(fx_param_value(fx_desc(t).field[param], uint8_t(b), kBeat)) - want);
        if (d < err) {
            err = d;
            best = b;
        }
    }
    return best;
}
double value_of(const FxSlot &s, int param) {
    return double(fx_param_value(fx_desc(FxType(s.type)).field[param], s.p[param], kBeat));
}

}  // namespace

TEST(fx9_registry_rows_texts_and_pool) {
    int per_cat[8] = {};
    for (int t = 1; t < kFxTypes; t++) per_cat[fx_category_index(FxType(t))]++;
    for (int c = 0; c < kFxCategories; c++) CHECK(per_cat[c] <= 8);   // a category is one row of pads
    CHECK(kFxTypes <= kFxTypesMax);
    for (FxType t : kNew) {
        const FxDesc &d = fx_desc(t);
        CHECK(d.nparams >= 4 && d.nparams <= kFxParams);
        CHECK(fx_type_from_key(d.key, std::strlen(d.key)) == t);
        CHECK(fx_category_index(t) >= 0);
        CHECK(pool().free_of(t) >= 4);
        for (int i = 0; i < d.nparams; i++) {
            CHECK(d.param[i][0] != 0);
            char text[16];
            fx_param_text(d.field[i], d.def[i], kBeat, text, sizeof text);
            CHECK(text[0] != 0 && std::strlen(text) <= 10);
        }
    }
    char t[16];
    const FxDesc &gate = fx_desc(FxType::gate), &ring = fx_desc(FxType::ring), &sh = fx_desc(FxType::shifter);
    const FxDesc &gr = fx_desc(FxType::grain), &cb = fx_desc(FxType::comb);
    fx_param_text(gate.field[2], 0, kBeat, t, sizeof t);
    CHECK(std::strcmp(t, "GATE") == 0);
    fx_param_text(gate.field[2], 127, kBeat, t, sizeof t);
    CHECK(std::strcmp(t, "PAT 8") == 0);
    fx_param_text(gr.field[2], 64, kBeat, t, sizeof t);
    CHECK(std::strcmp(t, "0st") == 0);
    fx_param_text(sh.field[0], 64, kBeat, t, sizeof t);
    CHECK(std::strcmp(t, "0Hz") == 0);
    fx_param_text(ring.field[1], 127, kBeat, t, sizeof t);
    CHECK(std::strcmp(t, "SAW") == 0);
    fx_param_text(cb.field[0], 45, kBeat, t, sizeof t);
    CHECK(std::strcmp(t, "A3") == 0);
    // Stepped: PITCH is whole semitones -24..+24, each reached by its own byte.
    for (int i = 0; i < 49; i++) CHECK(int(fx_param_value(gr.field[2], step_byte(i, 49), kBeat)) == i - 24);
    CHECK(fx_curve_steps(gr.field[2]) == 49 && fx_curve_steps(gate.field[2]) == 9 && fx_curve_steps(cb.field[0]) == 61);
    CHECK(fx_field_bipolar(gr.field[2]) && fx_field_bipolar(sh.field[0]));
    // SHIFT: quadratic, symmetric about 64.
    CHECK(std::fabs(fx_param_value(sh.field[0], 127, kBeat) - 2000.0f) < 1.0f);
    CHECK(std::fabs(fx_param_value(sh.field[0], 0, kBeat) + 2000.0f) < 1.0f);
    CHECK(std::fabs(fx_param_value(sh.field[0], 64, kBeat)) < 0.01f);
    // Processors and wets: a filter-like type crossfades, an echo or reverb adds.
    for (FxType p : {FxType::tape_sat, FxType::comb, FxType::gate, FxType::transient, FxType::ring, FxType::shifter, FxType::stutter})
        CHECK(fx_desc(p).processor);
    for (FxType p : {FxType::dub, FxType::reverse_delay, FxType::room, FxType::spring, FxType::gated, FxType::grain})
        CHECK(!fx_desc(p).processor);
    // Every type may go where the table says (25 §3).
    CHECK(fx_desc(FxType::room).where == (kFxInsert | kFxReturn | kFxMaster) && fx_desc(FxType::gate).where == kFxInsert);
}

TEST(fx9_silence_stays_silent_and_noise_stays_finite) {
    for (FxType t : kNew) {
        FxSlot s = slot_of(t);
        Out o = run(t, s, secs(0.6), [](int, int) { return 0.0f; });
        CHECK(peak_of(o.l) < 1.0e-6f && peak_of(o.r) < 1.0e-6f);
        // Hard input and the knobs at the ends.
        for (uint8_t v : {uint8_t(0), uint8_t(127)}) {
            FxSlot e = s;
            for (int i = 0; i < kFxParams; i++) e.p[i] = v;
            Out n = run(t, e, secs(1.2), noise(0.9f));
            CHECK(all_finite(n));
            CHECK(peak_of(n.l) < 20.0f);
        }
    }
}

TEST(fx9_ring_puts_the_sidebands_either_side) {
    FxSlot s = slot_of(FxType::ring);
    s.p[0] = uint8_t(byte_for(FxType::ring, 0, 200.0));
    s.p[2] = 127;
    s.p[3] = 0;
    Out o = run(FxType::ring, s, secs(1.0), sine(1000.0));
    const double lo = tone_at(o.l, 800.0, secs(0.2), secs(1.0)), hi = tone_at(o.l, 1200.0, secs(0.2), secs(1.0));
    const double mid = tone_at(o.l, 1000.0, secs(0.2), secs(1.0));
    std::printf("    RING 1000 x 200: 800 %.3f, 1200 %.3f, 1000 %.3f\n", lo, hi, mid);
    CHECK(lo > 0.1 && hi > 0.1 && mid < 0.2 * lo);
}

TEST(fx9_shift_moves_every_partial_by_the_shift) {
    for (int dir = 0; dir < 2; dir++) {
        FxSlot s = slot_of(FxType::shifter);
        s.p[0] = uint8_t(dir == 0 ? 84 : 44);   // about +/- 200 Hz
        s.p[1] = 0;
        s.p[2] = 127;
        const double hz = value_of(s, 0);
        Out o = run(FxType::shifter, s, secs(1.0), sine(1000.0));
        const double want = 1000.0 + hz, other = 1000.0 - hz;
        const double a = tone_at(o.l, want, secs(0.3), secs(1.0)), b = tone_at(o.l, other, secs(0.3), secs(1.0));
        std::printf("    SHIFT %+.0f Hz: at %.0f %.3f, at %.0f %.3f\n", hz, want, a, other, b);
        CHECK(a > 0.15 && b < 0.2 * a);
    }
    // 0 Hz is the input back (the Hilbert pair's phase is 90 degrees, the oscillator at rest).
    FxSlot z = slot_of(FxType::shifter);
    z.p[0] = 64;
    z.p[1] = 0;
    z.p[2] = 127;
    Out o = run(FxType::shifter, z, secs(0.8), sine(1000.0));
    CHECK(tone_at(o.l, 1000.0, secs(0.3), secs(0.8)) > 0.25);
}

TEST(fx9_comb_rings_at_its_note_and_its_harmonics) {
    FxSlot s = slot_of(FxType::comb);
    s.p[0] = 45;    // A3 220 Hz
    s.p[1] = 121;   // FDBK about +0.9
    s.p[2] = 127;
    s.p[3] = 0;
    Out o = run(FxType::comb, s, secs(1.5), noise(0.2f));
    const double a = tone_at(o.l, 220.0, secs(0.3), secs(1.5)), b = tone_at(o.l, 330.0, secs(0.3), secs(1.5));
    const double c = tone_at(o.l, 440.0, secs(0.3), secs(1.5));
    std::printf("    COMB A3: 220 %.4f, 330 %.4f, 440 %.4f\n", a, b, c);
    CHECK(a > 4.0 * b && c > 4.0 * b);
    // Negative feedback: the odd multiples of half the note (110, 330 ...), the note itself the trough.
    s.p[1] = 7;
    Out n = run(FxType::comb, s, secs(1.5), noise(0.2f));
    const double a2 = tone_at(n.l, 220.0, secs(0.3), secs(1.5)), c2 = tone_at(n.l, 330.0, secs(0.3), secs(1.5));
    CHECK(c2 > 4.0 * a2);
}

TEST(fx9_gate_closes_below_threshold_and_trance_pattern_steps) {
    FxSlot s = slot_of(FxType::gate);
    s.p[0] = 48;    // about -30 dB
    s.p[1] = 20;
    s.p[2] = 0;
    s.p[4] = 127;
    auto loud_then_quiet = [](int i, int) {
        const float amp = i < secs(0.4) ? 0.3f : 0.003f;
        return amp * float(std::sin(2.0 * M_PI * 440.0 * double(i) / double(kRate)));
    };
    Out o = run(FxType::gate, s, secs(1.0), loud_then_quiet);
    const double loud = rms(o.l, size_t(secs(0.1)), size_t(secs(0.35))), quiet = rms(o.l, size_t(secs(0.7)), size_t(secs(1.0)));
    std::printf("    GATE: loud %.4f, quiet %.6f\n", loud, quiet);
    CHECK(loud > 0.15 && quiet < 0.0003);
    // PAT 1 is x.x.x.x.: even steps on, odd off.
    FxSlot t = slot_of(FxType::gate);
    t.p[2] = step_byte(1, 9);
    t.p[4] = 127;
    t.p[5] = 0;
    const double step = value_of(t, 3);
    Out p = run(FxType::gate, t, secs(step * 9), sine(440.0));
    for (int k = 0; k < 8; k++) {
        const size_t a = size_t((double(k) + 0.25) * step * double(kRate)), b = size_t((double(k) + 0.75) * step * double(kRate));
        const double r = rms(p.l, a, b);
        if (k % 2 == 0) CHECK(r > 0.15);
        else CHECK(r < 0.02);
    }
}

TEST(fx9_transient_shapes_the_onset_and_the_tail) {
    auto burst = [](int i, int) {
        if (i < secs(0.1)) return 0.0f;
        const double t = double(i - secs(0.1)) / double(kRate);
        return 0.4f * float(std::exp(-t / 0.12) * std::sin(2.0 * M_PI * 200.0 * t));
    };
    double on[2], tail[2];
    for (int k = 0; k < 2; k++) {
        FxSlot s = slot_of(FxType::transient);
        s.p[0] = k == 0 ? 127 : 0;   // ATTACK + / -
        s.p[1] = k == 0 ? 0 : 127;   // SUSTAIN - / +
        s.p[3] = 64;
        Out o = run(FxType::transient, s, secs(0.7), burst);
        on[k] = rms(o.l, size_t(secs(0.1)), size_t(secs(0.115)));
        tail[k] = rms(o.l, size_t(secs(0.38)), size_t(secs(0.5)));
    }
    std::printf("    TRANSIENT onset: attack+ %.3f vs attack- %.3f; tail: sustain- %.4f vs sustain+ %.4f\n", on[0], on[1], tail[0], tail[1]);
    CHECK(on[0] > 1.5 * on[1]);
    CHECK(tail[1] > 1.5 * tail[0]);
}

TEST(fx9_tape_sat_adds_harmonics_and_bump) {
    auto bass = sine(100.0, 0.5f);
    double h3[2];
    for (int k = 0; k < 2; k++) {
        FxSlot s = slot_of(FxType::tape_sat);
        s.p[0] = k == 0 ? 0 : 127;
        s.p[1] = 127;
        s.p[2] = 0;
        s.p[3] = 0;
        Out o = run(FxType::tape_sat, s, secs(1.0), bass);
        h3[k] = tone_at(o.l, 300.0, secs(0.3), secs(1.0));
    }
    std::printf("    TAPE SAT 3rd harmonic: drive 0 %.4f, drive max %.4f\n", h3[0], h3[1]);
    CHECK(h3[1] > 5.0 * h3[0] + 0.01);
    double a[2];
    for (int k = 0; k < 2; k++) {
        FxSlot s = slot_of(FxType::tape_sat);
        s.p[0] = 0;
        s.p[1] = 127;
        s.p[2] = k == 0 ? 0 : 127;
        s.p[3] = 0;
        Out o = run(FxType::tape_sat, s, secs(1.0), sine(60.0, 0.2f));
        a[k] = tone_at(o.l, 60.0, secs(0.3), secs(1.0));
    }
    std::printf("    TAPE SAT bump at 60 Hz: %.4f -> %.4f\n", a[0], a[1]);
    CHECK(a[1] > 1.4 * a[0]);
}

TEST(fx9_stutter_repeats_the_slice_it_caught) {
    FxSlot s = slot_of(FxType::stutter);
    const int len = int(value_of(s, 0) * double(kRate));
    s.p[2] = 127;   // GATE full
    s.p[3] = 0;     // DECAY none
    s.p[4] = 64;    // PITCH 0
    Out o = run(FxType::stutter, s, 4 * len + 100, noise(0.3f));
    auto in = noise(0.3f);
    const int fade = 80;
    int bad = 0, bad2 = 0;
    for (int k = fade; k < len - fade; k++) {
        if (std::fabs(o.l[size_t(k)] - in(k, 0)) > 1e-5f) bad++;
        if (std::fabs(o.l[size_t(len + k)] - in(k, 0)) > 1e-5f) bad2++;   // the first repeat is the catch
        if (std::fabs(o.l[size_t(2 * len + k)] - o.l[size_t(len + k)]) > 1e-5f) bad2++;
    }
    std::printf("    STUTTER slice %d samples: pass-through off %d, repeats off %d\n", len, bad, bad2);
    CHECK(bad == 0 && bad2 == 0);
    // DECAY makes each repeat quieter.
    s.p[3] = 127;
    Out d = run(FxType::stutter, s, 4 * len + 100, noise(0.3f));
    const double r1 = rms(d.l, size_t(len + len / 4), size_t(len + 3 * len / 4)), r2 = rms(d.l, size_t(2 * len + len / 4), size_t(2 * len + 3 * len / 4));
    CHECK(r2 < 0.8 * r1 && r1 > 0.05);
}

TEST(fx9_grain_moves_the_pitch_up_an_octave) {
    FxSlot s = slot_of(FxType::grain);
    s.p[2] = step_byte(36, 49);   // +12 st
    s.p[3] = 0;                   // SPREAD none
    s.p[5] = 0;                   // FDBK none
    Out o = run(FxType::grain, s, secs(1.5), sine(1000.0));
    // The grains' windows spread each partial into sidebands at the grain rate: the power of a band round
    // each, not one line.
    auto band = [&](double centre) {
        double sum = 0.0;
        for (double f = centre - 250.0; f <= centre + 250.0; f += 5.0) {
            const double a = tone_at(o.l, f, secs(0.6), secs(1.5));
            sum += a * a;
        }
        return std::sqrt(sum);
    };
    const double up = band(2000.0), same = band(1000.0);
    std::printf("    GRAIN +12: band at 2000 Hz %.3f, at 1000 Hz %.3f\n", up, same);
    CHECK(up > 3.0 * same && up > 0.05);
}

TEST(fx9_reverse_plays_the_last_stretch_backwards) {
    FxSlot s = slot_of(FxType::reverse_delay);
    s.p[1] = 0;
    s.p[2] = 127;
    const double len = value_of(s, 0);
    // Two clicks, the second 0.1 s after the first: heard in the other order, the later one first.
    const int c0 = 0, c1 = secs(0.1);
    auto clicks = [=](int i, int) { return i == c0 || i == c1 ? 0.5f : 0.0f; };
    Out o = run(FxType::reverse_delay, s, secs(len + 0.3), clicks);
    auto peak_near = [&](double t) {
        float p = 0.0f;
        for (int i = secs(t) - 12; i < secs(t) + 12; i++) p = std::fmax(p, std::fabs(o.l[size_t(i)]));
        return p;
    };
    const double t_first = len, t_second = len - 0.1;   // the click at 0.1 comes out 0.1 s ahead of the first
    std::printf("    REVERSE %.3f s: at %.3f %.3f, at %.3f %.3f\n", len, t_second, peak_near(t_second), t_first, peak_near(t_first));
    CHECK(peak_near(t_first) > 0.2f && peak_near(t_second) > 0.1f);
    CHECK(peak_near(t_second) < peak_near(t_first));          // the earlier-heard one sits lower in the window
    CHECK(peak_near(0.5 * (t_first + t_second)) < 0.02f);
}

TEST(fx9_dub_echoes_ping_pong_and_can_sing) {
    FxSlot s = slot_of(FxType::dub);
    const double T = value_of(s, 0);
    s.p[1] = 80;
    s.p[3] = 0;
    s.p[4] = 0;
    s.p[5] = 0;
    auto burst = [](int i, int) { return i < secs(0.05) ? 0.4f * float(std::sin(2.0 * M_PI * 500.0 * double(i) / double(kRate))) : 0.0f; };
    Out o = run(FxType::dub, s, secs(T * 4 + 0.2), burst);
    auto win = [&](const std::vector<float> &v, double k) { return rms(v, size_t(secs(k * T + 0.01)), size_t(secs(k * T + 0.05))); };
    std::printf("    DUB T %.3f: L %.3f %.3f %.3f, R %.3f %.3f\n", T, win(o.l, 1), win(o.l, 2), win(o.l, 3), win(o.r, 1), win(o.r, 2));
    CHECK(win(o.l, 1) > 0.05 && win(o.r, 1) < 0.2 * win(o.l, 1));   // the first echo is on the left
    CHECK(win(o.r, 2) > 0.2 * win(o.l, 1) && win(o.l, 2) < 0.2 * win(o.r, 2));   // then it crosses to the right
    // FDBK past 1: it holds, where 0.5 falls away.
    double held[2];
    for (int k = 0; k < 2; k++) {
        FxSlot f = slot_of(FxType::dub);
        f.p[0] = uint8_t(byte_for(FxType::dub, 0, 0.12));
        f.p[1] = k == 0 ? 64 : 127;
        f.p[3] = 0;
        f.p[5] = 0;
        Out h = run(FxType::dub, f, secs(2.5), burst);
        held[k] = rms(h.l, size_t(secs(2.0)), size_t(secs(2.5)));
    }
    std::printf("    DUB tail at 2 s: fdbk 0.5 %.5f, fdbk 1.05 %.5f\n", held[0], held[1]);
    CHECK(held[1] > 5.0 * held[0] && held[1] > 0.02);
}

TEST(fx9_room_spring_and_gated_tails) {
    auto burst = [](int i, int c) { static auto n = noise(0.4f, 99u); return i < secs(0.06) ? n(i, c) : 0.0f; };
    for (FxType t : {FxType::room, FxType::spring}) {
        double tail[2];
        for (int k = 0; k < 2; k++) {
            FxSlot s = slot_of(t);
            s.p[0] = k == 0 ? 15 : 110;   // DECAY short / long
            Out o = run(t, s, secs(2.0), burst);
            tail[k] = rms(o.l, size_t(secs(0.8)), size_t(secs(1.2)));
            if (k == 1) {
                const double early = rms(o.l, size_t(secs(0.06)), size_t(secs(0.3)));
                std::printf("    %s decay long: %.4f early, %.4f at 1 s\n", fx_desc(t).name, early, tail[k]);
                CHECK(early > 0.002 && early < 1.0);
            }
        }
        CHECK(tail[1] > 4.0 * tail[0] + 1e-5);
    }
    // ER up or down changes the first 60 ms of a room.
    double er[2];
    for (int k = 0; k < 2; k++) {
        FxSlot s = slot_of(FxType::room);
        s.p[1] = 0;
        s.p[4] = k == 0 ? 0 : 127;
        Out o = run(FxType::room, s, secs(0.3), burst);
        er[k] = rms(o.l, size_t(secs(0.003)), size_t(secs(0.04)));
    }
    CHECK(er[1] > 1.3 * er[0]);
    // GATED: loud during the hold, shut after HOLD + CLOSE.
    FxSlot g = slot_of(FxType::gated);
    Out o = run(FxType::gated, g, secs(1.6), burst);
    const double during = rms(o.l, size_t(secs(0.1)), size_t(secs(0.3))), after = rms(o.l, size_t(secs(0.8)), size_t(secs(1.4)));
    std::printf("    GATED: during the hold %.4f, after %.7f\n", during, after);
    CHECK(during > 0.002 && after < 0.02 * during);
}

TEST(fx9_every_new_type_runs_on_a_track_insert) {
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
