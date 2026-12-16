// End-to-end slot signals. Use the actual pool, including its project key
// and per-block transport data, and exercise both stereo channels.
#include "strata_check.hpp"
#include "machines/fx.hpp"
#include "core/fx_presets.hpp"
#include "ipc/fx_panel.hpp"

#include <algorithm>
#include <vector>

using namespace kern;
using namespace kern::mach;
namespace {
constexpr int rate = 44100, block = KERN_BLOCK_FRAMES;
constexpr double tau = 6.283185307179586;
constexpr FxType types[] = {FxType::rotary, FxType::folder, FxType::cassette, FxType::resonator,
                            FxType::vocoder, FxType::vowel, FxType::barber, FxType::spectral,
                            FxType::squash, FxType::trance, FxType::midside, FxType::shifter};

FxPool &pool() {
    static FxPool p;
    if (!p.bytes()) p.init(rate);
    return p;
}
struct Audio {
    std::vector<float> l, r;
    explicit Audio(int count) : l(count), r(count) {}
};
double power(const std::vector<float> &v, int start = 0) {
    double sum = 0;
    for (int i = start; i < int(v.size()); ++i) sum += double(v[i]) * v[i];
    return sum / (int(v.size()) - start);
}
double tone(const std::vector<float> &v, double hz) {
    double a = 0, b = 0;
    for (int i = 0; i < int(v.size()); ++i) {
        const double t = tau * hz * i / rate;
        a += v[i] * std::cos(t);
        b += v[i] * std::sin(t);
    }
    return std::sqrt(a*a + b*b) / v.size();
}
struct Rig {
    FxSlot s{};
    FxEngine *engine;
    bool quiet = true;
    explicit Rig(FxType type) : engine(pool().take(type)) {
        fx_slot_set_type(s, type);
        pool().set_clock({});
        pool().set_key(0, 0);
        clear();
    }
    void clear() {
        engine->clear();
        quiet = true;
    }
    ~Rig() { pool().give(engine, false); }
    Audio run(int frames, float hz, float amp = 0.1f, bool side = false) {
        Audio audio(frames);
        engine->set(s.p, 0.5f, quiet);
        quiet = false;
        for (int at = 0; at < frames; at += block) {
            float l[block], r[block];
            const int count = std::min(frames - at, block);
            for (int j = 0; j < count; ++j) {
                const int i = at + j;
                l[j] = hz < 0 ? (i == 0 ? amp : 0) : hz == 0 ? amp : amp * std::sin(tau * hz * i / rate);
                r[j] = side ? -l[j] : l[j];
            }
            engine->process(l, r, audio.l.data() + at, audio.r.data() + at, count, 1);
        }
        CHECK(engine->finite());
        return audio;
    }
};
}  // namespace

TEST(studio_defaults_and_presets_are_finite_and_clearable) {
    CHECK(pool().bytes() < 64 * 1024 * 1024);
    CHECK(kFxTypes <= kFxTypesMax);
    for (auto type : types) {
        Rig w(type);
        const auto &d = fx_desc(type);
        for (int i = 0; i < d.nparams; ++i) {
            char text[16];
            fx_param_text(d.field[i], d.def[i], 0.5f, text, sizeof text);
            CHECK(text[0] && std::strlen(text) <= 10);
        }
        for (int i = 0; i < fx_preset_count(type); ++i) {
            CHECK(fx_preset_apply(w.s, i, true));
            w.clear();
            auto out = w.run(rate / 3, 330, 0.2f);
            double rms = std::sqrt(power(out.l) + power(out.r));
            std::printf("  %s %d rms %.5f\n", d.name, i, rms);
            CHECK(rms > 0.0001 && rms < 3);
            w.clear();
            auto zero = w.run(rate / 4, 0, 0);
            CHECK(power(zero.l) == 0 && power(zero.r) == 0);
        }
        for (int end : {0, 127}) {
            w.clear();
            for (auto &p : w.s.p) p = uint8_t(end);
            auto out = w.run(rate / 2, 200, 1);
            CHECK(std::isfinite(power(out.l) + power(out.r)));
        }
    }
}

TEST(squash_lifts_quiet_highs_and_tames_peaks) {
    Rig w(FxType::squash);
    w.s.p[0] = 127;
    auto quiet = w.run(rate / 2, 9000, 0.01f);
    CHECK(power(quiet.l, 10000) > 0.0002);
    w.clear();
    auto loud = w.run(rate / 2, 70, 0.95f);
    CHECK(power(loud.l, 10000) < 0.22);
    w.s.p[0] = 0;
    CHECK_NEAR(power(w.run(rate, 220).l), 0.005, 1e-6);
}

TEST(trance_gate_tracks_pattern_and_resets_inside_the_block) {
    Rig w(FxType::trance);
    w.s.p[2] = 127;
    w.s.p[3] = w.s.p[4] = 0;
    pool().set_clock({0.26, 2.0 / rate, -1});   // off sixteenth
    CHECK(power(w.run(512, 0).l, 256) < 1e-8);
    pool().set_clock({0.26, 2.0 / rate, 16});
    auto edge = w.run(block, 0);
    CHECK(edge.l[15] < 0.001f && edge.l[63] > 0.08f);
    w.s.p[2] = 0;
    w.s.p[3] = 127;
    pool().set_clock({0.26, 2.0 / rate, -1});
    auto dull = w.run(2048, 8000);
    pool().set_clock({0, 2.0 / rate, -1});
    auto bright = w.run(2048, 8000);
    CHECK(power(dull.l, 1024) < power(bright.l, 1024) * 0.01);
}

TEST(resonator_tracks_the_project_third) {
    Rig w(FxType::resonator);
    w.s.p[2] = 127;
    auto major = w.run(rate, -1, 1);
    pool().set_key(0, 1);
    w.clear();
    auto minor = w.run(rate, -1, 1);
    CHECK(tone(major.l, 164.81) > 5 * tone(major.l, 155.56));
    CHECK(tone(minor.l, 155.56) > 5 * tone(minor.l, 164.81));
    CHECK(tone(minor.l, 130.81) > 1e-5 && tone(minor.l, 196.0) > 1e-5);
}

TEST(vocoder_carrier_and_formant_motion) {
    Rig w(FxType::vocoder);
    w.s.p[0] = 20;   // A2
    w.s.p[3] = 0;
    auto y = w.run(rate, 450);
    CHECK(tone(y.l, 440) > 4 * tone(y.l, 450));
    w.s.p[0] = 26;   // C3
    auto z = w.run(rate, 450);
    CHECK(tone(z.l, 392.44) > 3 * tone(z.l, 440));
    Rig v(FxType::vowel);
    v.s.p[3] = 0;
    auto a = v.run(rate / 4, 1150);
    v.s.p[0] = 64;
    auto i = v.run(rate / 4, 1150);
    CHECK(power(a.l) > 5 * power(i.l));
}

TEST(fold_harmonics_barber_direction_and_rotary_motion) {
    Rig w(FxType::folder);
    auto y = w.run(rate, 220, 0.6f);
    CHECK(tone(y.l, 660) > 0.01);
    Rig b(FxType::barber);
    auto up = b.run(rate, 660);
    b.clear();
    b.s.p[0] = 35;
    auto down = b.run(rate, 660);
    CHECK(std::abs(power(up.l, rate / 2) - power(down.l, rate / 2)) > 1e-5);
    Rig r(FxType::rotary);
    r.s.p[0] = 127;
    auto spin = r.run(rate, 880);
    CHECK(spin.l != spin.r);
    CHECK(tone(spin.l, 886.7) > 0.001);
}

TEST(midside_preserves_sum_and_narrows_only_the_low_end) {
    Rig w(FxType::midside);
    w.s.p[1] = 85;
    auto bass = w.run(rate / 2, 40, 0.1f, true);
    auto high = w.run(rate / 2, 4000, 0.1f, true);
    CHECK(power(bass.l) < power(high.l) * 0.05);
    CHECK(power(high.l) > 0.006);
    for (int i = 0; i < 1000; i += 29) CHECK_NEAR(high.l[i] + high.r[i], 0, 1e-6);
}

TEST(cassette_dropouts_reduce_the_level) {
    Rig w(FxType::cassette);
    w.s.p[2] = w.s.p[3] = 0;
    auto even = w.run(rate * 3, 440);
    w.clear();
    w.s.p[2] = 127;
    auto worn = w.run(rate * 3, 440);
    CHECK(power(worn.l) < power(even.l) * 0.97);
}

TEST(spectral_holds_the_input_pitch_and_releases_to_silence) {
    Rig w(FxType::spectral);
    w.s.p[0] = w.s.p[1] = w.s.p[2] = 0;
    w.run(rate, 440);
    w.s.p[4] = 127;
    auto y = w.run(rate, 900);
    CHECK(w.engine->holds());
    CHECK(tone(y.l, 440) > 0.02 && tone(y.l, 900) < 0.001);
    auto hold = w.run(rate, 0, 0);
    CHECK(power(hold.l) > 0.002);
    w.s.p[4] = 0;
    CHECK(power(w.run(rate, 0, 0).l, rate / 2) < 1e-10);
    CHECK(!w.engine->holds());
    w.s.p[0] = w.s.p[1] = 110;
    w.run(rate / 2, 440);
    auto tail = w.run(rate, 0, 0);
    CHECK(power(tail.l, rate / 2) > 1e-6);
}

KERN_STRATA_TEST_MAIN
