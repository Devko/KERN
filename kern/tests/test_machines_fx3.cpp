// FX3 (docs/concept/25-effects.md): the standard inserts FLANGER, PHASER, TREMOLO, DRIVE, DISTORT,
// CRUSH, EQ, AUTOFILT, COMP.
//
// What each has to do. Every one runs on a track's insert without a NaN and changes the sound; a
// processor at MIX 0 is the dry track again, and MIX crossfades (no level jump at 127). An EQ left
// flat is a wire, its LOW boost lifts a low sine. COMP pulls a loud sine down, and its SC ducks it
// further when the kit's duck fires. DISTORT stays bounded in every CHAR. TREMOLO at full depth
// takes the level down to near nothing between its peaks. The stepped knobs step a value a click.
#include "strata_check.hpp"

#include "machines/buses.hpp"
#include "machines/chain.hpp"
#include "machines/fx.hpp"
#include "machines/track.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>

using namespace kern; using namespace kern::mach;

namespace {

constexpr float kRate = 44100.0f;
constexpr int kBlk = int(KERN_BLOCK_FRAMES);
constexpr float kBeat = 0.5f;

struct Rig {
    Mixer *mixer = new Mixer;
    TrackParams p{};
    ChainMix mix;
    float out[2 * kBlk] = {};
    long at = 0;
    float amp = 0.3f, hz = 220.0f;
    Rig() {
        mixer->init(kRate);
        p.v[5] = 64;
        p.v[13] = 64;
    }
    ~Rig() { delete mixer; }
    Rig(const Rig &) = delete;
    Rig &operator=(const Rig &) = delete;
    void block(bool duck = false) {
        MasterSettings m;
        m.compressor = 0.0f;
        m.warmth = 0.0f;
        mixer->prepare(SendSettings{}, m);
        mixer->chain(0).prepare(p, mix, true);
        if (duck) mixer->trigger_duck(0);
        mixer->begin_block(kBlk);
        float *mono = mixer->scratch();
        for (int i = 0; i < kBlk; i++) mono[i] = amp * std::sin(2.0f * 3.14159265f * hz * float(at * kBlk + i) / kRate);
        mixer->add_track(0, mono);
        mixer->finish_block(out, kBlk);
        at++;
    }
};

float max_diff(const Rig &a, const Rig &b) {
    float d = 0.0f;
    for (int i = 0; i < 2 * kBlk; i++) d = std::fmax(d, std::fabs(a.out[i] - b.out[i]));
    return d;
}
float peak(const Rig &r) {
    float p = 0.0f;
    for (int i = 0; i < 2 * kBlk; i++) p = std::fmax(p, std::fabs(r.out[i]));
    return p;
}
bool finite(const Rig &r) {
    for (int i = 0; i < 2 * kBlk; i++)
        if (!std::isfinite(r.out[i])) return false;
    return true;
}
FxSlot slot_of(FxType t) {
    FxSlot s{};
    fx_slot_set_type(s, t);
    return s;
}

constexpr FxType kFx3[] = {FxType::flanger, FxType::phaser, FxType::tremolo, FxType::drive, FxType::distort,
                           FxType::crush, FxType::eq, FxType::autofilt, FxType::comp};

}  // namespace

TEST(fx3_registry_processors_and_stepped_knobs) {
    for (FxType t : kFx3) CHECK(fx_desc(t).processor);
    CHECK(!fx_desc(FxType::digital).processor && !fx_desc(FxType::hall).processor);
    CHECK(fx_desc(FxType::tremolo).where == kFxInsert);
    // MODE steps LP, BP, HP; STAGES 4 .. 12; CHAR FUZZ .. RECT; the ends hold.
    FxSlot a = slot_of(FxType::autofilt);
    const uint8_t mode = fx_desc(FxType::autofilt).field[2];
    CHECK_EQ(int(fx_param_value(mode, a.p[2], kBeat)), 0);
    fx_slot_edit(a, int(FxField::p0) + 2, 1, false, kFxInsert);
    CHECK_EQ(int(fx_param_value(mode, a.p[2], kBeat)), 1);
    fx_slot_edit(a, int(FxField::p0) + 2, 5, false, kFxInsert);
    CHECK_EQ(int(fx_param_value(mode, a.p[2], kBeat)), 2);
    FxSlot p = slot_of(FxType::phaser);
    const uint8_t stages = fx_desc(FxType::phaser).field[3];
    CHECK_EQ(int(fx_param_value(stages, p.p[3], kBeat)), 6);
    for (int i = 0; i < 6; i++) fx_slot_edit(p, int(FxField::p0) + 3, 1, false, kFxInsert);
    CHECK_EQ(int(fx_param_value(stages, p.p[3], kBeat)), 12);
    FxSlot d = slot_of(FxType::distort);
    const uint8_t chr = fx_desc(FxType::distort).field[2];
    for (int m = 0; m < 4; m++) {
        CHECK_EQ(int(fx_param_value(chr, d.p[2], kBeat)), m);
        fx_slot_edit(d, int(FxField::p0) + 2, 1, false, kFxInsert);
    }
    // EQ's gains: 64 exactly flat, the ends +-15 dB.
    const uint8_t gain = fx_desc(FxType::eq).field[0];
    CHECK(fx_param_value(gain, 64, kBeat) == 0.0f);
    CHECK(std::fabs(fx_param_value(gain, 0, kBeat) + 15.0f) < 1e-4f);
    CHECK(std::fabs(fx_param_value(gain, 127, kBeat) - 15.0f) < 1e-4f);
    // TREMOLO's default RATE is a 1/8.
    CHECK(std::strcmp(delay_division_name(slot_of(FxType::tremolo).p[0]), "1/8") == 0);
}

TEST(fx3_every_insert_runs_changes_the_sound_and_mix_0_is_dry) {
    for (FxType t : kFx3) {
        Rig r, dry;
        FxSlot s = slot_of(t);
        if (t == FxType::eq) s.p[0] = 110;   // a flat EQ would change nothing
        if (t == FxType::autofilt) s.p[5] = 90;
        float diff = 0.0f;
        bool ok = true;
        for (int b = 0; b < 300; b++) {
            r.mixer->set_insert(0, 0, s, kBeat);
            r.block();
            dry.block();
            ok = ok && finite(r);
            if (b > 20) diff = std::fmax(diff, max_diff(r, dry));
        }
        s.mix = 0;
        for (int b = 0; b < 100; b++) {
            r.mixer->set_insert(0, 0, s, kBeat);
            r.block();
            dry.block();
        }
        const float back = max_diff(r, dry);
        std::printf("    %-8s against dry %.4f, MIX 0 %.1e\n", fx_desc(t).name, double(diff), double(back));
        CHECK(ok);
        CHECK(diff > 1e-3f);
        CHECK(back < 1e-5f);
    }
}

TEST(fx3_a_flat_eq_is_a_wire_and_low_lifts_a_low_sine) {
    Rig r, dry;
    r.hz = dry.hz = 60.0f;
    FxSlot s = slot_of(FxType::eq);
    for (int b = 0; b < 100; b++) {
        r.mixer->set_insert(0, 0, s, kBeat);
        r.block();
        dry.block();
    }
    CHECK(max_diff(r, dry) < 1e-6f);
    s.p[0] = 127;   // LOW +15 dB
    float lifted = 0.0f, base = 0.0f;
    for (int b = 0; b < 200; b++) {
        r.mixer->set_insert(0, 0, s, kBeat);
        r.block();
        dry.block();
        if (b > 100) {
            lifted = std::fmax(lifted, peak(r));
            base = std::fmax(base, peak(dry));
        }
    }
    std::printf("    60 Hz: flat %.3f, LOW +15 dB %.3f\n", double(base), double(lifted));
    CHECK(lifted > 3.0f * base);
}

TEST(fx3_comp_pulls_a_loud_sine_down_and_sc_ducks_it) {
    Rig r, sc;
    r.amp = sc.amp = 0.8f;
    FxSlot s = slot_of(FxType::comp);
    s.p[0] = 30;    // about -36 dB
    s.p[1] = 127;   // 20:1
    FxSlot s2 = s;
    s2.p[5] = 127;  // SC full
    float plain = 0.0f, ducked = 1.0f;
    for (int b = 0; b < 400; b++) {
        const bool hit = b == 300;
        r.mixer->set_insert(0, 0, s, kBeat);
        sc.mixer->set_insert(0, 0, s2, kBeat);
        r.block(hit);
        sc.block(hit);
        if (b > 200 && b < 300) plain = std::fmax(plain, peak(r));
        if (b == 302) ducked = peak(sc) / std::fmax(peak(r), 1e-9f);
    }
    std::printf("    0.8 sine through -36 dB 20:1: %.3f; SC against none 2 blocks after a kick: %.3f\n",
                double(plain), double(ducked));
    CHECK(plain < 0.25f);
    CHECK(ducked < 0.5f);
}

TEST(fx3_distort_stays_bounded_in_every_char) {
    for (int m = 0; m < 4; m++) {
        Rig r;
        r.amp = 0.9f;
        FxSlot s = slot_of(FxType::distort);
        s.p[0] = 127;   // +48 dB
        s.p[1] = 127;
        s.p[2] = uint8_t(m * 32 + 16);
        float top = 0.0f;
        bool ok = true;
        for (int b = 0; b < 300; b++) {
            r.mixer->set_insert(0, 0, s, kBeat);
            r.block();
            ok = ok && finite(r);
            if (b > 20) top = std::fmax(top, peak(r));
        }
        std::printf("    DISTORT CHAR %d at +48 dB: peak %.3f\n", m, double(top));
        CHECK(ok);
        CHECK(top < 1.5f);
        CHECK(top > 0.02f);
    }
}

TEST(fx3_tremolo_at_full_depth_dips_to_near_nothing) {
    Rig r;
    r.hz = 1000.0f;
    FxSlot s = slot_of(FxType::tremolo);
    s.p[1] = 127;
    s.p[2] = 127;   // square
    float lo = 1.0f, hi = 0.0f;
    for (int b = 0; b < 400; b++) {
        r.mixer->set_insert(0, 0, s, kBeat);
        r.block();
        if (b > 50) {
            lo = std::fmin(lo, peak(r));
            hi = std::fmax(hi, peak(r));
        }
    }
    std::printf("    TREMOLO block peaks: %.4f .. %.4f\n", double(lo), double(hi));
    CHECK(lo < 0.1f * hi);
}

TEST(fx3_pool_still_under_64_mib) {
    Mixer *m = new Mixer;
    m->init(kRate);
    const double mib = double(m->fx_pool().bytes()) / (1024.0 * 1024.0);
    std::printf("    pool lines: %.1f MiB, %d engines\n", mib, FxPool::kEngines);
    CHECK(mib < 64.0);
    CHECK_EQ(m->fx_pool().free_of(FxType::eq), FxPool::kEq);
    delete m;
}

KERN_STRATA_TEST_MAIN
