// SPINE (core/spine.hpp): determinism, the arc, the key, the dials, locked parts, a part re-rolled
// alone, the lane -> track conversion, speed.
#include <chrono>
#include <cstdio>
#include <cstring>

#include "core/scales.hpp"
#include "core/spine.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

SpineScore g_a, g_b, g_c;

bool same_lane(const SpineLane& a, const SpineLane& b) {
    if (a.length != b.length) return false;
    return std::memcmp(a.step, b.step, sizeof(SpineStep) * a.length) == 0;
}

int total_hits(const SpineScore& s, int part) {
    int n = 0;
    for (int i = 0; i < s.sections; i++) n += s.lane[i][part].hits();
    return n;
}

bool in_key(const SpineParams& p, int note) {
    int sc = p.scale;
    if (scale_of(sc).n > 7) sc = kScaleMinor;
    return (key_mask(p.root, sc) >> (note % 12)) & 1u;
}

}  // namespace

int main() {
    SpineParams p;
    p.seed = 12345;
    p.root = 5;
    p.scale = kScaleMinor;
    p.sections = 7;
    p.section_bars = 2;

    // --- deterministic: the same parameters, the same song, to the bit ---
    spine_generate(p, nullptr, 0, g_a);
    spine_generate(p, nullptr, 0, g_b);
    bool same = g_a.sections == g_b.sections && std::memcmp(g_a.kind, g_b.kind, sizeof g_a.kind) == 0 &&
                std::memcmp(g_a.present, g_b.present, sizeof g_a.present) == 0;
    for (int s = 0; s < g_a.sections; s++)
        for (int i = 0; i < kSpineParts; i++) same = same && same_lane(g_a.lane[s][i], g_b.lane[s][i]);
    CHECK(same);
    SpineParams q = p;
    q.seed = 54321;
    spine_generate(q, nullptr, 0, g_c);
    bool differs = false;
    for (int s = 0; s < g_a.sections; s++)
        for (int i = 0; i < kSpineParts; i++) differs = differs || !same_lane(g_a.lane[s][i], g_c.lane[s][i]);
    CHECK(differs);

    // --- the arc: seven sections INTRO BUILD GROOVE DROP BREAK DROP OUTRO; the parts each has ---
    CHECK(g_a.sections == 7 && g_a.bars == 2);
    CHECK(g_a.kind[0] == uint8_t(SpineSection::intro) && g_a.kind[3] == uint8_t(SpineSection::drop) &&
          g_a.kind[4] == uint8_t(SpineSection::brk) && g_a.kind[6] == uint8_t(SpineSection::outro));
    CHECK(g_a.present[3] == 0x3F);                                  // DROP: every part
    CHECK((g_a.present[4] & 0b000111) == 0);                        // BREAK: no kick, bass, hat
    CHECK((g_a.present[0] & (1u << int(SpinePart::bass))) == 0);    // INTRO: no bass
    for (int n = 1; n <= kSpineSections; n++)
        for (int i = 0; i < n; i++) CHECK(spine_arc_parts(spine_arc_kind(n, i)) != 0);
    CHECK(spine_arc_kind(1, 0) == SpineSection::drop);

    // --- the key: every melodic note is in it; a drum part's notes are the track's (0) ---
    bool keyed = true;
    for (int sc : {1, 0, 2, 3, 4, 5, 6, 7, 8}) {
        SpineParams k = p;
        k.scale = uint8_t(sc);
        k.root = uint8_t(sc + 2);
        k.brightness = 90;
        k.tension = 60;
        spine_generate(k, nullptr, 0, g_c);
        for (int s = 0; s < g_c.sections; s++)
            for (int part : {int(SpinePart::bass), int(SpinePart::chord), int(SpinePart::arp), int(SpinePart::lead)}) {
                const SpineLane& ln = g_c.lane[s][part];
                for (int i = 0; i < ln.length; i++) {
                    if (!ln.step[i].hit()) continue;
                    keyed = keyed && in_key(k, ln.step[i].note);
                    for (int j = 0; j < kStepChordMax; j++)
                        if (ln.step[i].chord[j] > 0) keyed = keyed && in_key(k, ln.step[i].note + ln.step[i].chord[j]);
                }
            }
    }
    CHECK(keyed);
    for (int s = 0; s < g_a.sections; s++)
        for (int part : {int(SpinePart::kick), int(SpinePart::hat)})
            for (int i = 0; i < g_a.lane[s][part].length; i++) CHECK(g_a.lane[s][part].step[i].note == 0);

    // --- a lane stays inside its length, steps in range ---
    bool ranged = true;
    for (int s = 0; s < g_a.sections; s++)
        for (int i = 0; i < kSpineParts; i++) {
            const SpineLane& ln = g_a.lane[s][i];
            ranged = ranged && ln.length == 32;
            for (int j = 0; j < ln.length; j++) {
                const SpineStep& st = ln.step[j];
                if (!st.hit()) continue;
                ranged = ranged && st.vel >= 1 && st.vel <= 127 && st.len >= 1 && st.len <= 32 && st.micro >= -22 && st.micro <= 22;
            }
            for (int j = ln.length; j < kSpineLaneSteps; j++) ranged = ranged && !ln.step[j].hit();
        }
    CHECK(ranged);

    // --- the dials ---
    {
        SpineParams lo = p, hi = p;
        lo.sections = hi.sections = 1;   // a DROP: every part
        lo.density = 10;
        hi.density = 100;
        spine_generate(lo, nullptr, 0, g_a);
        spine_generate(hi, nullptr, 0, g_b);
        CHECK(total_hits(g_b, int(SpinePart::hat)) > total_hits(g_a, int(SpinePart::hat)));
        CHECK(total_hits(g_b, int(SpinePart::arp)) > total_hits(g_a, int(SpinePart::arp)));
        CHECK(total_hits(g_a, int(SpinePart::kick)) >= 8);   // the anchors stay at density 10: four a bar, two bars
    }
    {   // SPACE thins the lead
        SpineParams a = p, b = p;
        a.sections = b.sections = 1;
        a.space = 0;
        b.space = 100;
        a.density = b.density = 90;
        spine_generate(a, nullptr, 0, g_a);
        spine_generate(b, nullptr, 0, g_b);
        CHECK(total_hits(g_a, int(SpinePart::lead)) > total_hits(g_b, int(SpinePart::lead)));
    }
    {   // SWING lates the off-beat sixteenths, HUMANIZE 0 keeps the grid
        SpineParams a = p;
        a.sections = 1;
        a.humanize = 0;
        a.swing = 100;
        spine_generate(a, nullptr, 0, g_a);
        bool late = true, any = false;
        for (int i = 0; i < 32; i++) {
            const SpineStep& st = g_a.lane[0][int(SpinePart::hat)].step[i];
            if (!st.hit()) continue;
            any = true;
            late = late && st.micro == ((i & 1) ? 12 : 0);
        }
        CHECK(any && late);
    }
    {   // BRIGHTNESS lifts the chords
        SpineParams a = p, b = p;
        a.brightness = 10;
        b.brightness = 95;
        int na[5], nb[5];
        const int ma = spine_chord_notes(a, 0, 0, na), mb = spine_chord_notes(b, 0, 0, nb);
        CHECK(ma == 3 && mb == 5);
        CHECK(nb[0] >= na[0]);
        for (int i = 1; i < ma; i++) CHECK(na[i] > na[i - 1]);
    }
    {   // MUTATION 0: every section repeats the first; 100 changes them
        SpineParams a = p, b = p;
        a.sections = b.sections = 7;
        a.mutation = 0;
        b.mutation = 100;
        a.variation = b.variation = 0;
        spine_generate(a, nullptr, 0, g_a);
        spine_generate(b, nullptr, 0, g_b);
        // the DROPs (rows 3 and 5) play the same arc: they repeat each other at MUTATION 0 only
        const int diff_a = !same_lane(g_a.lane[5][int(SpinePart::hat)], g_a.lane[3][int(SpinePart::hat)]);
        const int diff_b = !same_lane(g_b.lane[5][int(SpinePart::hat)], g_b.lane[3][int(SpinePart::hat)]);
        CHECK(diff_a == 0);
        CHECK(diff_b > 0);
    }

    // --- locked parts stay through a new generation; a re-roll changes one part only ---
    {
        spine_generate(p, nullptr, 0, g_a);
        SpineParams n = p;
        n.seed = p.seed + 1;
        const uint8_t lock = uint8_t((1u << int(SpinePart::kick)) | (1u << int(SpinePart::bass)));
        spine_generate(n, &g_a, lock, g_b);
        bool locked_same = true, other_new = false;
        for (int s = 0; s < g_a.sections; s++) {
            locked_same = locked_same && same_lane(g_a.lane[s][int(SpinePart::kick)], g_b.lane[s][int(SpinePart::kick)]) &&
                          same_lane(g_a.lane[s][int(SpinePart::bass)], g_b.lane[s][int(SpinePart::bass)]);
            other_new = other_new || !same_lane(g_a.lane[s][int(SpinePart::lead)], g_b.lane[s][int(SpinePart::lead)]);
        }
        CHECK(locked_same && other_new);
        CHECK(g_b.params.seed == n.seed);

        SpineScore c = g_a;
        spine_reroll_part(c, int(SpinePart::lead));
        bool lead_new = false, rest_same = true;
        for (int s = 0; s < g_a.sections; s++)
            for (int i = 0; i < kSpineParts; i++) {
                const bool sm = same_lane(g_a.lane[s][i], c.lane[s][i]);
                if (i == int(SpinePart::lead)) lead_new = lead_new || !sm;
                else rest_same = rest_same && sm;
            }
        CHECK(lead_new && rest_same);
        CHECK(c.params.reroll[int(SpinePart::lead)] == 1);
        // the same generation in place (out == keep)
        SpineScore d = g_a;
        spine_generate(n, &d, lock, d);
        bool inplace = true;
        for (int s = 0; s < d.sections; s++)
            for (int i = 0; i < kSpineParts; i++) inplace = inplace && same_lane(d.lane[s][i], g_b.lane[s][i]);
        CHECK(inplace);
    }

    // --- lane -> track ---
    {
        spine_generate(p, nullptr, 0, g_a);
        Step tmpl{};
        tmpl.flags = kStepTrig;
        tmpl.note = 36;
        tmpl.velocity = 100;
        tmpl.length = 4;
        tmpl.prob = 100;
        TrackPattern tp{};
        spine_lane_to_track(g_a.lane[3][int(SpinePart::kick)], tmpl, true, tp);
        CHECK(tp.length == 32 && tp.speed == kSpeedX1 && tp.mode == kPlayFwd);
        CHECK(tp.steps[0].trig() && tp.steps[0].note == 36 && tp.steps[0].length == 4 && tp.steps[0].prob == 100);
        CHECK(!tp.steps[1].trig() && tp.steps[1].empty());
        spine_lane_to_track(g_a.lane[3][int(SpinePart::chord)], tmpl, false, tp);
        int chords = 0;
        for (int i = 0; i < tp.length; i++)
            if (tp.steps[i].trig() && step_chord_size(tp.steps[i]) >= 2) chords++;
        CHECK(chords > 0);
        CHECK(tp.steps[0].note == g_a.lane[3][int(SpinePart::chord)].step[0].note);
    }

    // --- speed (A28: SPINE under 100 ms; here, the whole of 7 sections x 6 parts) ---
    {
        const auto t0 = std::chrono::steady_clock::now();
        constexpr int kRuns = 200;
        for (int i = 0; i < kRuns; i++) {
            SpineParams r = p;
            r.seed = uint32_t(i + 1);
            r.section_bars = 4;
            spine_generate(r, nullptr, 0, g_c);
        }
        const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / kRuns;
        std::printf("spine_generate, 7 sections x 4 bars: %.0f us\n", us);
        CHECK(us < 20000.0);
    }

    std::printf("test_spine: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
