// MUTATE and GEN as pure functions (core/vary.hpp): what they keep, what they never touch, the key.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

#include "core/vary.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

Step trig(int note, int vel = 100) {
    Step s{};
    s.flags = kStepTrig;
    s.note = uint8_t(note);
    s.velocity = uint8_t(vel);
    s.length = 4;
    s.prob = 100;
    return s;
}

int hits(const TrackPattern& tp, int from = 0, int to = kTrackSteps) {
    int n = 0;
    for (int s = from; s < to; s++) n += tp.steps[s].trig() ? 1 : 0;
    return n;
}

bool same(const Step& a, const Step& b) { return std::memcmp(&a, &b, sizeof a) == 0; }
bool same(const TrackPattern& a, const TrackPattern& b) { return std::memcmp(&a, &b, sizeof a) == 0; }

// A techno bar over 32 steps: kick on the beats, a conditioned crash, a lock-only sweep step.
TrackPattern kick_pattern() {
    TrackPattern tp{};
    tp.length = 32;
    tp.speed = 0;
    tp.mode = 0;
    for (int s = 0; s < 32; s += 4) tp.steps[s] = trig(36, 110);
    tp.steps[14] = trig(36, 80);
    tp.steps[30] = trig(36, 90);
    tp.steps[30].cond = 1;   // FILL
    tp.steps[22].nlocks = 1;  // a lock, no trig
    tp.steps[22].locks[0] = {3, 200};
    return tp;
}

TrackPattern line_pattern() {
    TrackPattern tp{};
    tp.length = 16;
    const int notes[] = {36, 36, 39, 43, 36, 48};
    int i = 0;
    for (int s = 2; s < 16; s += 2) tp.steps[s] = trig(notes[i++ % 6]);
    return tp;
}

bool in_key_c_minor(int note) {
    const int pc = note % 12;
    return pc == 0 || pc == 2 || pc == 3 || pc == 5 || pc == 7 || pc == 8 || pc == 10;
}

}  // namespace

int main() {
    // --- the key ---
    const GenKey cmin{0, 0};   // mask 0: natural minor on C
    CHECK(gen_key_note(cmin, 48, 0) == 48);
    CHECK(gen_key_note(cmin, 50, 0) == 48);    // the root at or below
    CHECK(gen_key_note(cmin, 48, 2) == 51);    // Eb
    CHECK(gen_key_note(cmin, 48, 7) == 60);    // the octave
    CHECK(gen_key_note(cmin, 48, -1) == 46);   // Bb below
    const GenKey dmaj{uint16_t((1 << 2) | (1 << 4) | (1 << 6) | (1 << 7) | (1 << 9) | (1 << 11) | (1 << 1)), 2};
    CHECK(gen_key_note(dmaj, 60, 0) == 50);    // D below 60
    CHECK(gen_key_note(dmaj, 60, 2) == 54);    // F#
    CHECK(gen_key_unpack(gen_key_pack(dmaj)).mask == dmaj.mask && gen_key_unpack(gen_key_pack(dmaj)).root == 2);

    // --- roles ---
    CHECK(vary_role(EnergyTier::kick, 36) == VaryRole::kick);
    CHECK(vary_role(EnergyTier::line, 36) == VaryRole::bass);
    CHECK(vary_role(EnergyTier::line, 60) == VaryRole::lead);
    CHECK(vary_role(EnergyTier::pad, 48) == VaryRole::chord);
    CHECK(vary_role(EnergyTier::midi, 30) == VaryRole::lead);
    CHECK(std::strcmp(vary_role_name(VaryRole::hats), "HATS") == 0);

    // --- MUTATE ---
    const TrackPattern kick = kick_pattern();
    TrackPattern out{}, out2{};
    mutate_track(kick, out, VaryRole::kick, 1234, 0);
    CHECK(same(out, kick));   // amount 0: the input to the bit
    int changed = 0;
    for (uint32_t seed = 1; seed <= 300; seed++) {
        mutate_track(kick, out, VaryRole::kick, seed, 100);
        for (int s = 0; s < 32; s += 4) CHECK(out.steps[s].trig());   // the kick's beats are anchors
        CHECK(same(out.steps[30], kick.steps[30]));   // a conditioned trig is structure
        CHECK(same(out.steps[22], kick.steps[22]));   // a lock-only step is a sweep
        CHECK(out.length == kick.length && out.speed == kick.speed && out.mode == kick.mode);
        for (int s = 32; s < kTrackSteps; s++) CHECK(out.steps[s].empty());   // past the length
        changed += same(out, kick) ? 0 : 1;
        mutate_track(kick, out2, VaryRole::kick, seed, 100);
        CHECK(same(out, out2));   // the same seed, the same variation
    }
    CHECK(changed > 250);   // at 100 % nearly every draw changes something

    // A lone hat on a 16th never comes out silent.
    TrackPattern lone{};
    lone.length = 16;
    lone.steps[7] = trig(42);
    for (uint32_t seed = 1; seed <= 300; seed++) {
        mutate_track(lone, out, VaryRole::hats, seed, 100);
        CHECK(hits(out) >= 1);
    }

    // Melodic: every note is one of the line's own, or an octave of one.
    const TrackPattern line = line_pattern();
    for (uint32_t seed = 1; seed <= 200; seed++) {
        mutate_track(line, out, VaryRole::bass, seed, 80);
        for (int s = 0; s < 16; s++) {
            if (!out.steps[s].trig()) continue;
            const int n = out.steps[s].note;
            bool ok = false;
            for (int m : {36, 39, 43, 48, 24, 27, 31, 51, 55, 60}) ok = ok || n == m;
            CHECK(ok);
        }
    }
    // More amount, more change (counted over many seeds).
    int diff_lo = 0, diff_hi = 0;
    for (uint32_t seed = 1; seed <= 200; seed++) {
        mutate_track(line, out, VaryRole::lead, seed, 15);
        for (int s = 0; s < 16; s++) diff_lo += same(out.steps[s], line.steps[s]) ? 0 : 1;
        mutate_track(line, out, VaryRole::lead, seed, 90);
        for (int s = 0; s < 16; s++) diff_hi += same(out.steps[s], line.steps[s]) ? 0 : 1;
    }
    CHECK(diff_hi > 2 * diff_lo);

    // --- GEN ---
    TrackPattern shape{};
    shape.length = 16;
    Step tmpl = trig(36, 100);
    TrackPattern g{}, g2{};
    for (uint32_t seed = 1; seed <= 100; seed++) {
        generate_track(shape, tmpl, VaryRole::kick, cmin, seed, 50, g);
        for (int s = 0; s < 16; s += 4) CHECK(g.steps[s].trig());   // four on the floor
        generate_track(shape, tmpl, VaryRole::snare, cmin, seed, 50, g);
        CHECK(g.steps[4].trig() && g.steps[12].trig());           // the backbeat
        generate_track(shape, tmpl, VaryRole::snare, cmin, seed, 0, g);
        CHECK(!g.steps[4].trig() && g.steps[12].trig());          // half time at the bottom
        generate_track(shape, tmpl, VaryRole::hats, cmin, seed, 10, g);
        const int sparse = hits(g);
        generate_track(shape, tmpl, VaryRole::hats, cmin, seed, 100, g);
        CHECK(hits(g) == 16 && sparse == 4);                       // off-beat 8ths .. every 16th
        generate_track(shape, tmpl, VaryRole::perc, cmin, seed, 50, g2);
        generate_track(shape, tmpl, VaryRole::perc, cmin, seed, 50, g);
        CHECK(same(g, g2));                                        // deterministic
    }
    // Melodic roles stay in the key, around the track's note.
    for (uint32_t seed = 1; seed <= 200; seed++) {
        const VaryRole roles[3] = {VaryRole::bass, VaryRole::lead, VaryRole::chord};
        const int base[3] = {36, 60, 48};
        for (int r = 0; r < 3; r++) {
            Step t = trig(base[r]);
            TrackPattern sh{};
            sh.length = 64;
            for (int d : {0, 50, 100}) {
                generate_track(sh, t, roles[r], cmin, seed, d, g);
                CHECK(hits(g) > 0);
                for (int s = 0; s < 64; s++) {
                    if (!g.steps[s].trig()) continue;
                    CHECK(in_key_c_minor(g.steps[s].note));
                    CHECK(g.steps[s].note >= base[r] - 24 && g.steps[s].note <= base[r] + 24);   // two octaves
                }
                CHECK(hits(g, 48, 64) > 0);   // every bar of a 64-step track is written
            }
        }
    }
    // The track's shape stays; nothing past its length.
    TrackPattern odd{};
    odd.length = 12;
    odd.speed = 2;
    odd.mode = 1;
    odd.steps[20] = trig(40);   // stale steps past the length go too: GEN writes the track new
    generate_track(odd, tmpl, VaryRole::hats, cmin, 7, 100, odd);
    CHECK(odd.length == 12 && odd.speed == 2 && odd.mode == 1);
    CHECK(hits(odd) == 12 && hits(odd, 12) == 0);
    // New trigs start from the track's defaults: the template's length and accent carry over.
    Step acc = trig(36, 90);
    acc.length = 6;
    acc.flags |= kStepAccent;
    generate_track(shape, acc, VaryRole::kick, cmin, 3, 0, g);
    CHECK(g.steps[0].trig() && g.steps[0].length == 6 && (g.steps[0].flags & kStepAccent));
    CHECK(g.steps[0].nlocks == 0 && g.steps[0].cond == 0);


    // --- GEN keeps what was programmed (STRATA): a conditioned step, locks, a trig's micro ---
    {
        TrackPattern prog{};
        prog.length = 32;
        prog.steps[5].nlocks = 1;              // a sweep step, no trig
        prog.steps[5].locks[0] = {3, 77};
        prog.steps[28] = trig(36, 90);         // a FILL crash
        prog.steps[28].cond = 1;
        prog.steps[0] = trig(36, 100);         // a late kick, half chance
        prog.steps[0].micro = 6;
        prog.steps[0].prob = 50;
        prog.steps[0].nlocks = 1;
        prog.steps[0].locks[0] = {4, 11};
        for (uint32_t seed = 1; seed <= 100; seed++) {
            generate_track(prog, tmpl, VaryRole::kick, cmin, seed, 50, g);
            CHECK(g.steps[5].nlocks == 1 && g.steps[5].locks[0].param == 3 && g.steps[5].locks[0].value == 77);
            CHECK(same(g.steps[28], prog.steps[28]));
            CHECK(g.steps[0].trig() && g.steps[0].micro == 6 && g.steps[0].prob == 50);
            CHECK(g.steps[0].nlocks == 1 && g.steps[0].locks[0].value == 11);
        }
    }
    // GEN's velocities sit in STRATA's ranges: kick beats 112-127, snare backbeat 105-125.
    for (uint32_t seed = 1; seed <= 100; seed++) {
        generate_track(shape, tmpl, VaryRole::kick, cmin, seed, 50, g);
        for (int s = 0; s < 16; s += 4) CHECK(g.steps[s].velocity >= 112 && g.steps[s].velocity <= 127);
        generate_track(shape, tmpl, VaryRole::snare, cmin, seed, 50, g);
        CHECK(g.steps[12].velocity >= 105 && g.steps[12].velocity <= 125);
    }
    // A snare's last bar of two or more may end in a fill (13, 14, 15 rising); never a one-bar track.
    {
        TrackPattern sh2{};
        sh2.length = 32;
        int fills = 0;
        for (uint32_t seed = 1; seed <= 200; seed++) {
            generate_track(sh2, tmpl, VaryRole::snare, cmin, seed, 100, g);
            const bool fill = g.steps[29].trig() && g.steps[30].trig() && g.steps[31].trig() &&
                              g.steps[29].velocity < g.steps[30].velocity && g.steps[30].velocity < g.steps[31].velocity;
            fills += fill ? 1 : 0;
        }
        CHECK(fills > 100 && fills < 200);   // 80 % at density 100
        int one_bar = 0;
        for (uint32_t seed = 1; seed <= 200; seed++) {
            generate_track(shape, tmpl, VaryRole::snare, cmin, seed, 100, g);
            one_bar += g.steps[13].trig() && g.steps[14].trig() && g.steps[15].retrig == 2 ? 1 : 0;
        }
        CHECK(one_bar < 40);
    }

    // --- MUTATE's kinds (STRATA's mutations) ---
    {
        const TrackPattern k = kick_pattern();
        TrackPattern a{}, b{};
        // ROTATE: the whole part, wrapping at the length; < undoes >.
        mutate_kind(k, a, VaryRole::kick, MutateKind::rotate_r, cmin, 5, 0);
        for (int s = 0; s < 32; s++) CHECK(same(a.steps[(s + 1) % 32], k.steps[s]));
        mutate_kind(a, b, VaryRole::kick, MutateKind::rotate_l, cmin, 9, 70);
        CHECK(same(b, k));
        for (int kind = int(MutateKind::denser); kind < kMutateKinds; kind++) {
            mutate_kind(k, a, VaryRole::kick, MutateKind(kind), cmin, 3, 0);
            CHECK(same(a, k));   // amount 0: unchanged
        }
        for (uint32_t seed = 1; seed <= 200; seed++) {
            // DENSER: more hits on empty steps only; what was there stays.
            mutate_kind(k, a, VaryRole::kick, MutateKind::denser, cmin, seed, 50);
            CHECK(hits(a) == hits(k) + 1 + 50 * 2 * 3 / 100);
            for (int s = 0; s < 32; s++)
                if (!k.steps[s].empty()) CHECK(same(a.steps[s], k.steps[s]));
            // SPARSER: plain non-anchor hits go; the beats and the FILL stay.
            mutate_kind(k, a, VaryRole::kick, MutateKind::sparser, cmin, seed, 100);
            for (int s = 0; s < 32; s += 4) CHECK(a.steps[s].trig());
            CHECK(same(a.steps[30], k.steps[30]) && same(a.steps[22], k.steps[22]));
            CHECK(!a.steps[14].trig());   // the only plain off-beat kick
            // VELOCITY, MICRO, CHANCE: within their spans; conditioned steps untouched.
            mutate_kind(k, a, VaryRole::kick, MutateKind::velocity, cmin, seed, 100);
            mutate_kind(k, b, VaryRole::kick, MutateKind::micro, cmin, seed, 50);
            for (int s = 0; s < 32; s++) {
                CHECK(std::abs(int(a.steps[s].velocity) - int(k.steps[s].velocity)) <= 48);
                CHECK(std::abs(int(b.steps[s].micro)) <= 12);
            }
            CHECK(same(a.steps[30], k.steps[30]) && same(b.steps[30], k.steps[30]));
            mutate_kind(k, a, VaryRole::kick, MutateKind::chance, cmin, seed, 100);
            for (int s = 0; s < 32; s++) {
                if (s % 4 == 0) CHECK(a.steps[s].prob == 100);   // anchors keep their chance
                if (a.steps[s].trig()) CHECK(a.steps[s].prob >= 1 && a.steps[s].prob <= 100);
            }
            // NOTES: in the key, at most three degrees (here: within a 5th and a bit) away.
            const TrackPattern ln = line_pattern();
            mutate_kind(ln, a, VaryRole::bass, MutateKind::notes, cmin, seed, 100);
            for (int s = 0; s < 16; s++) {
                if (!a.steps[s].trig()) continue;
                CHECK(in_key_c_minor(a.steps[s].note));
                CHECK(std::abs(int(a.steps[s].note) - int(ln.steps[s].note)) <= 7);
            }
        }
        // MIX is mutate_track.
        mutate_kind(k, a, VaryRole::kick, MutateKind::mix, cmin, 77, 60);
        mutate_track(k, b, VaryRole::kick, 77, 60);
        CHECK(same(a, b));
        CHECK(std::strcmp(mutate_kind_name(int(MutateKind::rotate_r)), "ROTATE >") == 0);
        CHECK(evolve_drift(5) && !evolve_drift(4) && kEvolveBars[8] == 8);
    }

    // EVOLVE turns every track on the bar line itself: what 64 tracks of MIX cost (host).
    {
        TrackPattern full{};
        full.length = 64;
        for (int s = 0; s < 64; s += 2) full.steps[s] = trig(36 + s % 12);
        const auto t0 = std::chrono::steady_clock::now();
        uint32_t sink = 0;
        for (int t = 0; t < 64; t++) {
            mutate_track(full, out, VaryRole::hats, 99u + uint32_t(t), 50);
            sink += out.steps[t].velocity;
        }
        const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        std::printf("test_vary: 64 tracks x 64 steps of MUTATE in %.0f us (sink %u)\n", us, sink);
    }

    return finish("test_vary");
}
