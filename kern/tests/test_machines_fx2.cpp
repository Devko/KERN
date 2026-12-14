// FX2 (docs/concept/25-effects.md): the new types TAPE, PLATE, SPACE, ENSEMBLE, and RETURN A-C as
// slots with STOCK, bypass and FEED.
//
// What each has to do. A STOCK return set explicitly is the mixer as it was, bit for bit, with every
// send up. A type on A replaces the stock delay: at LEVEL 0 nothing of A is heard. A stock return
// bypassed stops its feed. FEED A sends A's wet on into B, and B rings with no track sending to it.
// TAPE echoes at its TIME and, at full FDBK, roars but stays bounded. PLATE and SPACE ring and die
// away; SPACE's FREEZE holds its tail. ENSEMBLE comes back at about its input's level. No type
// leaves a NaN; the pool's memory stays under 64 MiB.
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
constexpr float kBeat = 0.5f;   // 120 BPM
constexpr int kSendA = page_first(Page::fx) + 2, kSendB = page_first(Page::fx) + 3;

struct Rig {
    Mixer *mixer = new Mixer;
    TrackParams p{};
    ChainMix mix;
    SendSettings sends{};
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
    // One block: an impulse at frame 0 of block `hit` (or a 220 Hz sine), track 1.
    void block(bool sine, long hit = -1) {
        MasterSettings m;
        m.compressor = 0.0f;
        m.warmth = 0.0f;
        mixer->prepare(sends, m);
        mixer->chain(0).prepare(p, mix, true);
        mixer->begin_block(kBlk);
        float *mono = mixer->scratch();
        for (int i = 0; i < kBlk; i++)
            mono[i] = sine ? 0.3f * std::sin(2.0f * 3.14159265f * 220.0f * float(at * kBlk + i) / kRate) : 0.0f;
        if (at == hit) mono[0] = 0.8f;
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

float peak(const float *x, int n) {
    float p = 0.0f;
    for (int i = 0; i < n; i++) p = std::fmax(p, std::fabs(x[i]));
    return p;
}

bool finite(const float *x, int n) {
    for (int i = 0; i < n; i++)
        if (!std::isfinite(x[i])) return false;
    return true;
}

FxSlot slot_of(FxType t) {
    FxSlot s{};
    fx_slot_set_type(s, t);
    return s;
}

// The wet of one type as a return on its own: an impulse into return D, out the mix minus a dry rig.
struct Wet {
    Rig r, dry;
    FxSlot s;
    explicit Wet(FxType t) : s(slot_of(t)) {
        s.mix = 127;
        r.mix.send_d = 1.0f;
    }
    // One block; the wet's peak in it.
    float step(bool sine, long hit) {
        r.mixer->set_return_d(s, kBeat);
        r.block(sine, hit);
        dry.block(sine, hit);
        return max_diff(r, dry);
    }
};

}  // namespace

TEST(fx2_types_are_where_25_puts_them) {
    // SPACE is a return only; the rest go anywhere.
    CHECK(fx_desc(FxType::space).where == kFxReturn);
    for (FxType t : {FxType::tape, FxType::plate, FxType::ensemble})
        CHECK((fx_desc(t).where & (kFxInsert | kFxReturn | kFxMaster)) == (kFxInsert | kFxReturn | kFxMaster));
    // TYPE on an insert never lands on SPACE; on a return it does.
    bool insert_space = false, return_space = false;
    FxType a = FxType::off, b = FxType::off;
    for (int i = 0; i < kFxTypes + 2; i++) {
        a = fx_type_step(a, 1, kFxInsert);
        b = fx_type_step(b, 1, kFxReturn);
        insert_space = insert_space || a == FxType::space;
        return_space = return_space || b == FxType::space;
    }
    CHECK(!insert_space);
    CHECK(return_space);
    // VOICES steps a voice a click, FREEZE is a switch, FEED survives a TYPE change.
    FxSlot e = slot_of(FxType::ensemble);
    CHECK_EQ(int(fx_param_value(fx_desc(FxType::ensemble).field[2], e.p[2], kBeat)), 3);
    CHECK(fx_slot_edit(e, int(FxField::p0) + 2, -1, false, kFxReturn));
    CHECK_EQ(int(fx_param_value(fx_desc(FxType::ensemble).field[2], e.p[2], kBeat)), 2);
    FxSlot sp = slot_of(FxType::space);
    CHECK(fx_slot_edit(sp, int(FxField::p0) + 5, 1, false, kFxReturn));
    CHECK_EQ(int(sp.p[5]), 127);
    CHECK(fx_slot_edit(sp, int(FxField::feed), 90, true, kFxReturn));
    CHECK(fx_slot_edit(sp, int(FxField::type), -1, false, kFxReturn));
    CHECK_EQ(int(sp.type), int(FxType::plate));
    CHECK_EQ(int(sp.feed), 90);
}

TEST(fx2_stock_returns_set_explicitly_are_bit_exact_with_every_send_up) {
    Rig a, b;
    for (Rig *r : {&a, &b}) {
        r->p.v[kSendA] = 100;
        r->p.v[kSendB] = 100;
        r->mix.chorus = 0.8f;
        r->sends.delay_to_reverb = 0.3f;
        r->sends.chorus_to_reverb = 0.2f;
        r->sends.reverb_hall = true;
    }
    for (int k = 0; k < 600; k++) {
        for (int ret = 0; ret < Mixer::kReturns; ret++) a.mixer->set_return(ret, FxSlot{}, kBeat);
        a.block(true, 10);
        b.block(true, 10);
        CHECK(std::memcmp(a.out, b.out, sizeof a.out) == 0);
    }
}

TEST(fx2_a_type_on_a_replaces_the_stock_delay) {
    Rig r, dry;
    r.p.v[kSendA] = 127;
    dry.p.v[kSendA] = 0;
    FxSlot tape = slot_of(FxType::tape);
    tape.mix = 0;   // LEVEL 0: nothing of A heard, the stock delay neither
    float d = 0.0f;
    for (int b = 0; b < 400; b++) {
        r.mixer->set_return(0, tape, kBeat);
        r.block(false, 5);
        dry.block(false, 5);
        d = std::fmax(d, max_diff(r, dry));
    }
    std::printf("    TAPE on A at LEVEL 0 against no send: %.2e\n", double(d));
    CHECK(d < 1e-6f);
    CHECK(r.mixer->return_slot(0).on());

    // LEVEL up: the tape's echo is heard.
    tape.mix = 127;
    float wet = 0.0f;
    for (int b = 0; b < 600; b++) {
        r.mixer->set_return(0, tape, kBeat);
        r.block(false, 420);
        dry.block(false, 420);
        wet = std::fmax(wet, max_diff(r, dry));
    }
    std::printf("    TAPE on A, echo peak %.3f\n", double(wet));
    CHECK(wet > 0.05f);
}

TEST(fx2_a_stock_return_bypassed_stops_its_feed) {
    Rig r, dry;
    r.p.v[kSendA] = 127;
    FxSlot cut{};
    cut.bypass = 1;
    float d = 0.0f;
    for (int b = 0; b < 400; b++) {
        r.mixer->set_return(0, cut, kBeat);
        r.block(true);
        dry.block(true);
        d = std::fmax(d, max_diff(r, dry));
    }
    std::printf("    STOCK A bypassed against no send: %.2e\n", double(d));
    CHECK(d < 1e-6f);
}

TEST(fx2_feed_a_sends_the_delay_on_into_b) {
    // Only send A is up. B is a PLATE; with FEED A 0 nothing reaches it, with FEED A it rings.
    float b_peak[2] = {};
    for (int f = 0; f < 2; f++) {
        Rig r;
        r.p.v[kSendA] = 127;
        FxSlot a = slot_of(FxType::digital);
        a.p[1] = 0;     // one echo
        a.mix = 0;      // A itself silent: what is heard is B
        a.feed = f ? 127 : 0;
        const FxSlot b = slot_of(FxType::plate);
        for (int blk = 0; blk < 700; blk++) {
            r.mixer->set_return(0, a, kBeat);
            r.mixer->set_return(1, b, kBeat);
            r.block(false, 5);
            if (blk > 40) b_peak[f] = std::fmax(b_peak[f], peak(r.out, 2 * kBlk));
        }
    }
    std::printf("    B after the hit: FEED 0 %.2e, FEED full %.4f\n", double(b_peak[0]), double(b_peak[1]));
    CHECK(b_peak[0] < 0.01f * b_peak[1]);   // FEED 0: only the dry hit's own tail
    CHECK(b_peak[1] > 1e-3f);
}

TEST(fx2_tape_echoes_at_its_time_and_full_feedback_stays_bounded) {
    Wet w(FxType::tape);
    w.s.p[1] = 0;   // FDBK 0
    w.s.p[3] = 0;   // no wow: the echo lands on its frame
    w.s.p[5] = 0;
    const int echo_block = 20 + int(0.375f * kRate) / kBlk;   // 1/8D at 120 BPM
    float before = 0.0f, at = 0.0f;
    for (int b = 0; b < echo_block + 4; b++) {
        const float d = w.step(false, 20);
        if (b < echo_block - 1) before = std::fmax(before, d);
        else at = std::fmax(at, d);
    }
    std::printf("    TAPE: between %.2e, at the echo %.4f\n", double(before), double(at));
    CHECK(before < 1e-5f);
    CHECK(at > 0.05f);

    // FDBK full, SAT full: a roar, held by the loop's saturation.
    Wet roar(FxType::tape);
    roar.s.p[1] = 127;
    roar.s.p[4] = 127;
    float top = 0.0f;
    bool ok = true;
    for (int b = 0; b < int(20.0f * kRate) / kBlk; b++) {
        top = std::fmax(top, roar.step(b < 100, -1));
        ok = ok && finite(roar.r.out, 2 * kBlk);
    }
    std::printf("    TAPE roar over 20 s: peak %.3f\n", double(top));
    CHECK(ok);
    CHECK(top < 4.0f);
    CHECK(top > 0.05f);
}

TEST(fx2_plate_and_space_ring_then_die_and_freeze_holds) {
    for (FxType t : {FxType::plate, FxType::space}) {
        Wet w(t);
        float early = 0.0f, late = 0.0f;
        bool ok = true;
        // PLATE 2.5 s, SPACE 12 s: listen 0.5 s in, then after twice the decay.
        const float decay = t == FxType::plate ? 2.5f : 12.0f;
        const int late_from = int((2.0f * decay + 1.0f) * kRate) / kBlk;
        for (int b = 0; b < late_from + 200; b++) {
            const float d = w.step(false, 2);
            ok = ok && finite(w.r.out, 2 * kBlk);
            if (b > 10 && b < 400) early = std::fmax(early, d);
            if (b >= late_from) late = std::fmax(late, d);
        }
        std::printf("    %s: early %.4f, after 2x decay %.2e\n", fx_desc(t).name, double(early), double(late));
        CHECK(ok);
        CHECK(early > 1e-3f);
        CHECK(late < early * 0.01f);
    }

    // SPACE at its shortest (2 s) with FREEZE: still ringing 8 s on.
    Wet w(FxType::space);
    w.s.p[0] = 0;
    float early = 0.0f, late = 0.0f;
    for (int b = 0; b < int(9.0f * kRate) / kBlk; b++) {
        if (b == 120) w.s.p[5] = 127;   // freeze about 0.17 s after the hit
        const float d = w.step(b < 100, -1);
        if (b > 120 && b < 200) early = std::fmax(early, d);
        if (b > int(8.0f * kRate) / kBlk) late = std::fmax(late, d);
    }
    std::printf("    SPACE frozen: early %.4f, 8 s on %.4f\n", double(early), double(late));
    CHECK(late > early * 0.3f);
    CHECK(w.r.mixer->return_d().ringing());
}

TEST(fx2_shimmer_stays_bounded) {
    Wet w(FxType::space);
    w.s.p[0] = 127;   // 60 s
    w.s.p[4] = 127;   // shimmer full
    float top = 0.0f;
    bool ok = true;
    for (int b = 0; b < int(30.0f * kRate) / kBlk; b++) {
        top = std::fmax(top, w.step(true, -1));
        ok = ok && finite(w.r.out, 2 * kBlk);
    }
    std::printf("    SPACE 60 s, shimmer full, 30 s of sine: peak %.3f\n", double(top));
    CHECK(ok);
    CHECK(top < 8.0f);
}

TEST(fx2_ensemble_comes_back_at_its_input_level) {
    Wet w(FxType::ensemble);
    float wet = 0.0f;
    for (int b = 0; b < 300; b++) {
        const float d = w.step(true, -1);
        if (b > 50) wet = std::fmax(wet, d);
    }
    std::printf("    ENSEMBLE wet peak for a 0.3 sine: %.3f\n", double(wet));
    CHECK(wet > 0.1f);
    CHECK(wet < 0.6f);
}

TEST(fx2_pool_memory_stays_under_64_mib) {
    Mixer *m = new Mixer;
    m->init(kRate);
    const double mib = double(m->fx_pool().bytes()) / (1024.0 * 1024.0);
    std::printf("    pool lines: %.1f MiB\n", mib);
    CHECK(mib < 64.0);
    CHECK_EQ(m->fx_pool().free_of(FxType::space), FxPool::kSpace);
    delete m;
}

KERN_STRATA_TEST_MAIN
