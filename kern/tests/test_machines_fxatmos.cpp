// Signal tests and optional on-device timing for the four ambient returns.
#include "strata_check.hpp"
#include "machines/fx.hpp"
#include "core/fx_presets.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <vector>

using namespace kern;
using namespace kern::mach;
namespace {
constexpr int rate = 44100, block = KERN_BLOCK_FRAMES;
constexpr double tau = 6.283185307179586;
constexpr FxType types[] = {FxType::huge, FxType::shimmer, FxType::night, FxType::mosaic};

FxPool &pool() {
    static FxPool p;
    if (!p.bytes()) p.init(rate);
    return p;
}

struct Wet {
    FxSlot s{};
    FxEngine *e;
    bool quiet = true;
    explicit Wet(FxType t) : e(pool().take(t)) {
        fx_slot_set_type(s, t);
        e->clear();
    }
    ~Wet() { pool().give(e, false); }
    void clear() {
        e->clear();
        quiet = true;
    }
    // A sine for 'feed' frames, then silence. Keep both channels for energy checks.
    std::vector<float> run(int n, int feed = 0, double hz = 400, float beat = 0.5f) {
        e->set(s.p, beat, quiet);
        quiet = false;
        std::vector<float> out(n * 2);
        for (int i = 0; i < n; i += block) {
            float x[block] = {};
            const int count = std::min(block, n - i);
            for (int j = 0; j < count && i + j < feed; ++j)
                x[j] = 0.13f * std::sin(tau * (i + j) * hz / rate);
            e->process(x, x, out.data() + i, out.data() + n + i, count, 1);
        }
        CHECK(e->finite());
        return out;
    }
};
double energy(const std::vector<float> &v) {
    double sum = 0;
    for (float x : v) sum += double(x) * x;
    return sum / v.size();
}
double band(const std::vector<float> &v, double hz) {
    double total = 0;
    for (int c = 0; c < 2; ++c) {
        for (int offset = -5; offset <= 5; ++offset) {
            double a = 0, b = 0;
            for (int i = rate; i < 2 * rate; ++i) {
                const double phase = tau * (hz + offset) * i / rate;
                const float y = v[c * 2 * rate + i];
                a += y * std::cos(phase);
                b += y * std::sin(phase);
            }
            total += a * a + b * b;
        }
    }
    return total;
}
}  // namespace

TEST(ambient_returns_are_pooled_silent_and_clearable) {
    CHECK(pool().bytes() < 64 * 1024 * 1024);
    for (auto t : types) {
        CHECK(fx_desc(t).where == kFxReturn && fx_desc(t).cost == 800);
        CHECK(pool().free_of(t) >= 2);
        Wet w(t);
        CHECK(energy(w.run(rate)) == 0);
        CHECK(energy(w.run(rate, rate)) > 1e-6);
        w.clear();
        CHECK(energy(w.run(rate)) == 0);
        for (int i = 0; i < kFxParams; ++i) {
            char text[16];
            fx_param_text(fx_desc(t).field[i], w.s.p[i], 0.5f, text, sizeof text);
            CHECK(text[0] && std::strlen(text) <= 10);
        }
    }
}

TEST(network_freeze_ignores_input_sustains_and_releases) {
    for (auto t : {FxType::huge, FxType::shimmer, FxType::night}) {
        Wet a(t), b(t);
        for (auto *w : {&a, &b}) {
            w->s.p[0] = 0;
            w->run(rate, rate);
            w->s.p[4] = 127;
        }
        auto held = a.run(rate, rate, 2300);
        CHECK(held == b.run(rate));
        CHECK(a.e->holds());
        const double start = energy(held);
        a.run(8 * rate);
        const double end = energy(a.run(rate));
        std::printf("  %s hold power ratio %.3f\n", fx_desc(t).name, end / start);
        CHECK(start > 1e-6 && end > 0.7 * start && end < 1.4 * start);
        a.s.p[4] = 0;
        a.run(4 * rate);
        CHECK(!a.e->holds() && energy(a.run(rate)) < start * 0.0001);
    }
}

TEST(frozen_return_bypasses_and_recovers_after_panic) {
    FxSlot s{};
    fx_slot_set_type(s, FxType::huge);
    FxUnit unit;
    float x[block] = {}, l[block] = {}, r[block] = {};
    for (int i = 0; i < block; ++i) x[i] = 0.1f * std::sin(tau * i / block);
    for (int i = 0; i < 500; ++i) {
        unit.set(s, 0.5f, pool(), true);
        unit.process_add(x, x, l, r, block);
    }
    s.p[4] = 127;
    unit.set(s, 0.5f, pool(), true);
    CHECK(unit.engine()->holds());
    s.bypass = 1;
    unit.set(s, 0.5f, pool(), true);
    CHECK(!unit.engine()->holds());
    s.bypass = 0;
    unit.set(s, 0.5f, pool(), true);
    CHECK(unit.engine()->holds());
    RingSpan spans[16];
    int count = unit.rings(spans);
    CHECK(count == 1);
    for (int i = 0; i < count; ++i) std::fill_n(spans[i].data, spans[i].floats, 0.0f);
    unit.after_clear();
    CHECK(!unit.ringing());
    std::fill_n(l, block, 0.0f);
    std::fill_n(r, block, 0.0f);
    for (int i = 0; i < 300; ++i) unit.process_add(x, x, l, r, block);
    for (int i = 0; i < block; ++i) CHECK(l[i] == 0 && r[i] == 0);
    unit.release(pool());
    while (pool().clear_step(4096)) {}
}

TEST(huge_dark_and_long_decay) {
    Wet a(FxType::huge), b(FxType::huge);
    a.s.p[0] = b.s.p[0] = 127;
    a.s.p[2] = 0;
    b.s.p[2] = 127;
    CHECK(energy(a.run(rate, rate, 6000)) > 10 * energy(b.run(rate, rate, 6000)));
    CHECK(a.e->tail_blocks() > 100 * rate / block);
    a.clear();
    a.run(10 * rate, rate / 2, 220);
    CHECK(energy(a.run(rate)) > 1e-6);
}

TEST(shimmer_puts_the_selected_interval_in_the_tail) {
    Wet w(FxType::shimmer);
    w.s.p[1] = w.s.p[2] = w.s.p[5] = 0;
    w.s.p[3] = 127;
    auto fifth = w.run(2 * rate, rate);
    w.clear();
    w.s.p[1] = 127;
    auto octave = w.run(2 * rate, rate);
    const double f = band(fifth, 600), o = band(octave, 800);
    CHECK(f > 10 * band(octave, 600));
    CHECK(o > 10 * band(fifth, 800));
}

TEST(night_moves_on_the_selected_division) {
    Wet w(FxType::night);
    auto a = w.run(rate, rate);
    w.clear();
    auto b = w.run(rate, rate, 400, 0.25f);
    w.clear();
    w.s.p[3] = 127;
    auto c = w.run(rate, rate, 400, 0.25f);
    CHECK(std::equal(a.begin(), a.begin() + rate / 2, b.begin()));
    CHECK(a != b && b != c);
}

TEST(mosaic_repeats_a_slice_and_reads_backwards_at_two_tempos) {
    for (int hop : {2205, 4410}) {
        Wet w(FxType::mosaic);
        w.s.p[0] = 32;   // 1/32
        w.s.p[1] = w.s.p[4] = w.s.p[5] = 0;
        w.s.p[2] = 127;
        const float beat = float(hop * 8) / rate;
        auto y = w.run(4 * hop, hop, 275, beat);
        CHECK(energy(y) > 0.0001);
        CHECK(std::equal(y.begin() + hop, y.begin() + 2 * hop, y.begin() + 2 * hop));
        w.clear();
        w.s.p[1] = 64;
        y = w.run(4 * hop, hop, 275, beat);
        for (int i = 200; i < hop - 200; i += 83)
            CHECK(std::abs(y[hop + i] - 0.13 * std::sin(tau * 275 * (hop - 2 - i) / rate)) < 0.001);
    }
}

TEST(mosaic_modes_survive_wrap_and_extreme_pitch) {
    Wet w(FxType::mosaic);
    double previous = 0;
    for (int mode : {0, 38, 64, 89, 127}) {
        w.clear();
        w.s.p[1] = uint8_t(mode);
        w.s.p[3] = 127;
        w.s.p[5] = 127;
        double power = energy(w.run(7 * rate, 7 * rate));
        CHECK(power > 1e-6 && power < 1 && power != previous);
        previous = power;
    }
}

// Optional and offline only. Measure the DSP of one warm stereo return
// against the same 64-frame deadline, with the current SPACE for comparison.
static void benchmark() {
    using Clock = std::chrono::steady_clock;
    constexpr int runs = 8192;
    std::vector<double> times(runs);
    for (auto t : {FxType::space, FxType::huge, FxType::shimmer, FxType::night, FxType::mosaic}) {
        Wet w(t);
        const int variants = t == FxType::mosaic ? 5 : 1;
        for (int v = 0; v < variants; ++v) {
            if (t == FxType::mosaic) fx_preset_apply(w.s, v, false);
            w.e->clear();
            w.e->set(w.s.p, 0.5f, true);
            for (int k = -2048; k < runs; ++k) {
                float x[block], l[block] = {}, r[block] = {};
                for (int i = 0; i < block; ++i) x[i] = 0.15f * std::sin((k * block + i) * 0.044f);
                const auto start = Clock::now();
                w.e->process(x, x, l, r, block, 1);
                const auto end = Clock::now();
                if (k >= 0) times[k] = std::chrono::duration<double>(end - start).count() * 100 * rate / block;
            }
            std::sort(times.begin(), times.end());
            double sum = 0;
            for (double d : times) sum += d;
            char name[16] = {};
            if (t == FxType::mosaic) fx_param_text(fx_desc(t).field[1], w.s.p[1], 0.5f, name, sizeof name);
            std::printf("%-8s %-8s mean %.2f%% p99 %.2f%% p99.9 %.2f%% max %.2f%%\n", fx_desc(t).name,
                        name, sum / runs, times[runs * 99 / 100], times[runs * 999 / 1000], times.back());
        }
    }
}

int main() {
    if (std::getenv("KERN_FX_BENCH")) {
        benchmark();
        return 0;
    }
    return stest::run_all();
}
