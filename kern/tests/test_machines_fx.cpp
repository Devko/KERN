// The effect slots (machines/fx.hpp, docs/concept/25-effects.md FX1): the registry, a slot's edits,
// and the mixer's inserts, RETURN D and master slots, the pool, the panic.
//
// What each has to do. Every slot OFF leaves the mixer's output bit for bit as it was. An insert
// echoes where its TIME says, and MIX at 0 is the dry track again. RETURN D adds a tail only for a
// track that sends to it. A master slot works on the whole mix and BYPASS gives the mix back.
// A pool spent refuses the next slot and says so; an engine given back holding sound is cleared
// before another slot can take it. The panic leaves no slot ringing.
#include "strata_check.hpp"

#include "machines/buses.hpp"
#include "machines/chain.hpp"
#include "machines/fx.hpp"
#include "machines/track.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

using namespace kern; using namespace kern::mach;

namespace {

constexpr float kRate = 44100.0f;
constexpr int kBlk = int(KERN_BLOCK_FRAMES);
constexpr float kBeat = 0.5f;   // 120 BPM

// Two mixers, one to change and one to hold as it was.
struct Rig {
    Mixer *mixer = new Mixer;
    TrackParams p{};
    ChainMix mix;
    float out[2 * kBlk] = {};
    long at = 0;
    Rig() {
        mixer->init(kRate);
        p.v[5] = 64;    // TON flat
        p.v[13] = 64;   // PAN centre
    }
    ~Rig() { delete mixer; }
    Rig(const Rig &) = delete;
    Rig &operator=(const Rig &) = delete;
    // One block: an impulse at frame 0 of block `hit` (or a 220 Hz sine when `sine`), track 1.
    void block(bool sine, long hit = -1, bool track_on = true) {
        // No glue compressor and no WARMTH: a stage with memory would let an earlier difference
        // through to a later comparison.
        MasterSettings m;
        m.compressor = 0.0f;
        m.warmth = 0.0f;
        mixer->prepare(SendSettings{}, m);
        mixer->chain(0).prepare(p, mix, true);
        mixer->begin_block(kBlk);
        if (track_on) {
            float *mono = mixer->scratch();
            for (int i = 0; i < kBlk; i++)
                mono[i] = sine ? 0.3f * std::sin(2.0f * 3.14159265f * 220.0f * float(at * kBlk + i) / kRate) : 0.0f;
            if (at == hit) mono[0] = 0.8f;
            mixer->add_track(0, mono);
        } else {
            mixer->chain(0).idle();
        }
        mixer->finish_block(out, kBlk);
        at++;
    }
};

float peak(const float *a, int n) {
    float p = 0.0f;
    for (int i = 0; i < n; i++) p = std::fabs(a[i]) > p ? std::fabs(a[i]) : p;
    return p;
}

FxSlot slot_of(FxType t) {
    FxSlot s{};
    fx_slot_set_type(s, t);
    return s;
}

}  // namespace

TEST(fx_registry_keys_are_unique_and_round_trip) {
    for (int i = 0; i < kFxTypes; i++) {
        const FxDesc &d = fx_desc(FxType(i));
        CHECK(d.key != nullptr && d.name != nullptr);
        CHECK_EQ(int(fx_type_from_key(d.key, std::strlen(d.key))), i);
        CHECK(d.nparams <= kFxParams);
        for (int k = 0; k < d.nparams; k++)
            CHECK(d.field[k] < uint8_t(SendField::count) || d.field[k] >= kFxCurveFirst);
        for (int j = i + 1; j < kFxTypes; j++) CHECK(std::strcmp(d.key, fx_desc(FxType(j)).key) != 0);
    }
    CHECK_EQ(int(fx_type_from_key("zzz", 3)), int(FxType::count));   // not in this build
    CHECK_EQ(int(fx_desc(uint8_t(200)).nparams), 0);                    // out of range reads OFF
}

TEST(fx_type_steps_only_through_types_allowed_there) {
    // LONG is not a master type: turning TYPE on a master slot passes over it.
    FxType t = FxType::off;
    bool saw_long = false;
    for (int i = 0; i < kFxTypes + 2; i++) {
        t = fx_type_step(t, 1, kFxMaster);
        saw_long = saw_long || t == FxType::long_delay;
    }
    CHECK(!saw_long);
    CHECK_EQ(int(fx_type_step(FxType::off, -1, kFxInsert)), int(FxType::off));   // the end stops
    CHECK_EQ(int(fx_type_step(FxType::off, 1, kFxInsert)), int(FxType::digital));
    FxSlot s{};
    CHECK(fx_slot_edit(s, int(FxField::type), int(FxType::long_delay), true, kFxMaster));
    CHECK_EQ(int(s.type), int(FxType::off));   // refused there
}

TEST(fx_slot_edit_sets_defaults_steps_params_and_bypass) {
    FxSlot s{};
    CHECK(fx_slot_edit(s, int(FxField::type), 1, false, kFxInsert));
    CHECK_EQ(int(s.type), int(FxType::digital));
    const FxDesc &d = fx_desc(FxType::digital);
    for (int i = 0; i < d.nparams; i++) CHECK_EQ(int(s.p[i]), int(d.def[i]));
    CHECK_EQ(int(s.mix), int(d.mix_def));
    // TIME steps a division a unit: one up from 1/8D is 1/4.
    CHECK(fx_slot_edit(s, int(FxField::p0), 1, false, kFxInsert));
    CHECK(std::strcmp(delay_division_name(s.p[0]), "1/4") == 0);
    CHECK(fx_slot_edit(s, int(FxField::bypass), 1, false, kFxInsert));
    CHECK_EQ(int(s.bypass), 1);
    CHECK(!fx_slot_on(s));
    CHECK(!fx_slot_edit(s, int(FxField::p0) + d.nparams, 3, true, kFxInsert));   // DIGITAL has 4
    CHECK(fx_slot_edit(s, int(FxField::mix), 500, true, kFxInsert));
    CHECK_EQ(int(s.mix), 127);
}

TEST(fx_all_slots_off_is_bit_exact) {
    Rig a, b;
    for (int k = 0; k < 400; k++) {
        a.mixer->set_insert(0, 0, FxSlot{}, kBeat);
        a.mixer->set_insert(0, 1, FxSlot{}, kBeat);
        for (int k = 0; k < Mixer::kReturns; k++) a.mixer->set_return(k, FxSlot{}, kBeat);   // A-C STOCK
        a.mixer->set_master_fx(0, FxSlot{}, kBeat);
        a.block(true, 10);
        b.block(true, 10);
        CHECK(std::memcmp(a.out, b.out, sizeof a.out) == 0);
    }
}

float max_diff(const Rig &a, const Rig &b) {
    float d = 0.0f;
    for (int i = 0; i < 2 * kBlk; i++) d = std::fmax(d, std::fabs(a.out[i] - b.out[i]));
    return d;
}

TEST(fx_insert_digital_echoes_at_its_time_and_mix_0_is_dry) {
    Rig r, dry;
    FxSlot s = slot_of(FxType::digital);
    s.p[1] = 0;     // FDBK 0: one echo
    s.p[3] = 0;     // no ping-pong
    r.mixer->set_insert(0, 0, s, kBeat);
    // 1/8D at 120 BPM: 0.375 s = 16537.5 frames, block 258 after the hit.
    const int echo_block = 20 + int(0.375f * kRate) / kBlk;
    float before = 0.0f, at = 0.0f;
    for (int b = 0; b < echo_block + 4; b++) {
        r.mixer->set_insert(0, 0, s, kBeat);
        r.block(false, 20);
        dry.block(false, 20);
        // MIX 64: the dry hit at full, the echo the only difference.
        if (b < echo_block - 1) before = std::fmax(before, max_diff(r, dry));
        else at = std::fmax(at, max_diff(r, dry));
    }
    std::printf("    between %.5f, at the echo %.4f\n", double(before), double(at));
    CHECK(before < 1e-4f);
    CHECK(at > 0.05f);
    CHECK(r.mixer->insert(0, 0).on());

    // MIX 0: after the fade the track is its dry self, as a rig with no insert.
    s.mix = 0;
    for (int b = 0; b < 600; b++) {
        r.mixer->set_insert(0, 0, s, kBeat);
        r.block(true);
        dry.block(true);
    }
    const float diff = max_diff(r, dry);
    std::printf("    MIX 0 against dry: %.2e\n", double(diff));
    CHECK(diff < 1e-5f);
}

TEST(fx_return_d_rings_only_for_a_track_that_sends) {
    Rig r, dry;
    const FxSlot hall = slot_of(FxType::hall);
    for (int b = 0; b < 40; b++) {   // no SEND D: the same as no RETURN D at all
        r.mixer->set_return_d(hall, kBeat);
        r.block(false, 2);
        dry.block(false, 2);
        CHECK(std::memcmp(r.out, dry.out, sizeof r.out) == 0);
    }
    r.mix.send_d = 1.0f;
    dry.mix.send_d = 1.0f;   // sends, to a return that is OFF
    float tail = 0.0f;
    for (int b = 0; b < 200; b++) {
        r.mixer->set_return_d(hall, kBeat);
        r.block(false, 50);
        dry.block(false, 50);
        if (r.at > 60) tail = std::fmax(tail, max_diff(r, dry));
    }
    std::printf("    hall tail peak %.4f\n", double(tail));
    CHECK(tail > 1e-3f);
    CHECK(r.mixer->return_d().on());
}

TEST(fx_master_chorus_changes_the_mix_and_bypass_gives_it_back) {
    Rig r, dry;
    FxSlot ch = slot_of(FxType::chorus);
    float diff = 0.0f;
    for (int b = 0; b < 200; b++) {
        r.mixer->set_master_fx(0, ch, kBeat);
        r.block(true);
        dry.block(true);
        if (b > 100)
            for (int i = 0; i < 2 * kBlk; i++) diff = std::fmax(diff, std::fabs(r.out[i] - dry.out[i]));
    }
    CHECK(diff > 1e-3f);
    ch.bypass = 1;
    for (int b = 0; b < 200; b++) {
        r.mixer->set_master_fx(0, ch, kBeat);
        r.block(true);
        dry.block(true);
    }
    diff = 0.0f;
    for (int i = 0; i < 2 * kBlk; i++) diff = std::fmax(diff, std::fabs(r.out[i] - dry.out[i]));
    std::printf("    bypassed against dry: %.2e\n", double(diff));
    CHECK(diff < 1e-5f);
}

TEST(fx_pool_refuses_when_spent_and_clears_what_comes_back) {
    Rig r;
    const FxSlot hall = slot_of(FxType::hall);
    // FxPool::kHall halls: the first that many inserts take one, the next is refused.
    for (int t = 0; t <= FxPool::kHall; t++) r.mixer->set_insert(t, 0, hall, kBeat);
    for (int t = 0; t < FxPool::kHall; t++) CHECK(r.mixer->insert(t, 0).on());
    CHECK(!r.mixer->insert(FxPool::kHall, 0).on());
    CHECK(r.mixer->fx_refused());
    CHECK_EQ(r.mixer->fx_pool().free_of(FxType::hall), 0);

    // Track 1 plays into its hall, then its slot goes OFF: the hall fades, goes back dirty, and is
    // only free again once its lines are cleared.
    for (int b = 0; b < 30; b++) {
        for (int t = 0; t < FxPool::kHall; t++) r.mixer->set_insert(t, 0, hall, kBeat);
        r.block(true);
    }
    int blocks = 0;
    for (; blocks < 400 && r.mixer->fx_pool().free_of(FxType::hall) == 0; blocks++) {
        r.mixer->set_insert(0, 0, FxSlot{}, kBeat);
        for (int t = 1; t < FxPool::kHall; t++) r.mixer->set_insert(t, 0, hall, kBeat);
        r.block(true);
    }
    std::printf("    a played hall free again after %d blocks\n", blocks);
    CHECK_EQ(r.mixer->fx_pool().free_of(FxType::hall), 1);
    CHECK(blocks > 2);   // the fade, then the clear: not at once
    // And the slot that was refused gets it now.
    r.mixer->set_insert(FxPool::kHall, 0, hall, kBeat);
    CHECK(r.mixer->insert(FxPool::kHall, 0).on());
    CHECK(!r.mixer->fx_refused());
}

TEST(fx_bypass_releases_tape_inserts_but_keeps_return_tails) {
    Rig r;
    FxSlot s = slot_of(FxType::tape);
    constexpr int inserts = FxPool::kTape - 1;
    auto process = [&](int blocks) {
        for (int b = 0; b < blocks; ++b) {
            for (int t = 0; t < inserts; ++t) r.mixer->set_insert(t, 0, s, kBeat);
            r.mixer->set_return(0, s, kBeat);
            r.block(true);
        }
    };
    process(32);
    CHECK_EQ(r.mixer->fx_pool().free_of(FxType::tape), 0);
    r.mixer->set_insert(inserts, 0, s, kBeat);
    CHECK(!r.mixer->insert(inserts, 0).on());
    s.bypass = 1;
    process(400);
    CHECK_EQ(r.mixer->fx_pool().free_of(FxType::tape), inserts);
    s.bypass = 0;
    r.mixer->set_insert(inserts, 0, s, kBeat);
    CHECK(r.mixer->insert(inserts, 0).on());
}

TEST(fx_panic_leaves_no_slot_ringing) {
    Rig r;
    FxSlot dly = slot_of(FxType::digital);
    dly.p[1] = 110;   // a long feedback
    const FxSlot hall = slot_of(FxType::hall);
    r.mix.send_d = 1.0f;
    for (int b = 0; b < 100; b++) {
        r.mixer->set_insert(0, 0, dly, kBeat);
        r.mixer->set_return_d(hall, kBeat);
        r.block(false, 5);
    }
    CHECK(peak(r.out, 2 * kBlk) > 1e-3f);   // ringing
    r.mixer->panic();
    for (int b = 0; b < 200 && r.mixer->panicking(); b++) {
        r.mixer->set_insert(0, 0, dly, kBeat);
        r.mixer->set_return_d(hall, kBeat);
        r.block(false, -1, false);
    }
    CHECK(!r.mixer->panicking());
    float after = 0.0f;
    for (int b = 0; b < 50; b++) {
        r.mixer->set_insert(0, 0, dly, kBeat);
        r.mixer->set_return_d(hall, kBeat);
        r.block(false, -1, false);
        after = std::fmax(after, peak(r.out, 2 * kBlk));
    }
    std::printf("    after the panic: %.2e\n", double(after));
    CHECK(after == 0.0f);
}

KERN_STRATA_TEST_MAIN
