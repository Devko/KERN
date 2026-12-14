// QUANTIZE and HUMANIZE after recording (SQ17, core/quantize.hpp, engine/quantize_engine.cpp):
// micro-timing pulled to the step lines or a coarser grid at a strength, moves that carry locks,
// moves into a taken step, the wrap at the track's end, a range, HUMANIZE's bounds, and the command
// as one undo step over several tracks.
#include <cstdlib>
#include <cstring>

#include "core/quantize.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

TrackPattern make(int len = 16) {
    TrackPattern tp{};
    tp.length = uint8_t(len);
    tp.speed = kSpeedX1;
    return tp;
}
void put(TrackPattern& tp, int s, int micro, int vel = 100, int note = 60) {
    Step& st = tp.steps[s];
    st.flags = kStepTrig;
    st.note = uint8_t(note);
    st.velocity = uint8_t(vel);
    st.prob = 100;
    st.micro = int8_t(micro);
}

void test_step_grid() {
    TrackPattern tp = make();
    put(tp, 2, 5);
    put(tp, 3, -7);
    put(tp, 4, 11);    // a late hit, still nearest its own step
    put(tp, 5, 14);    // past half a step: the nearest line is the next step
    put(tp, 8, 0);
    CHECK(quantize_pattern(tp, 0, 100) == 4);   // step 8 was on the line already
    CHECK(tp.steps[2].micro == 0 && tp.steps[3].micro == 0 && tp.steps[4].micro == 0);
    CHECK(!tp.steps[5].trig() && tp.steps[6].trig() && tp.steps[6].micro == 0);   // 5 * 24 + 14 = 134: nearer step 6 (144)
    CHECK(tp.steps[8].trig() && tp.steps[8].micro == 0);
    CHECK(quantize_pattern(tp, 0, 100) == 0);   // already quantized: nothing to do
}

void test_strength_and_grid() {
    TrackPattern tp = make();
    put(tp, 2, 10);
    put(tp, 5, -8);
    CHECK(quantize_pattern(tp, 0, 50) == 2);
    CHECK(tp.steps[2].micro == 5 && tp.steps[5].micro == -4);   // halfway
    CHECK(quantize_pattern(tp, 0, 0) == 0);
    // A 2 STEPS grid (1/8): step 3 (an offbeat sixteenth) moves to the nearest eighth, 2 or 4.
    TrackPattern g = make();
    put(g, 3, 0);
    put(g, 5, 6);
    put(g, 6, 0);
    CHECK(quantize_pattern(g, 1, 100) >= 2);
    CHECK(!g.steps[3].trig() && g.steps[6].trig());
    CHECK(g.steps[4].trig() || g.steps[2].trig());       // step 3 is exactly between 2 and 4: it goes to one of them
    CHECK(g.steps[6].trig() && g.steps[6].micro == 0);
    int n = 0;
    for (int s = 0; s < 16; ++s) n += g.steps[s].trig();
    CHECK(n == 3);                                       // none lost
}

void test_locks_and_conflicts() {
    TrackPattern tp = make();
    put(tp, 4, 9);
    tp.steps[4].nlocks = 1;
    tp.steps[4].locks[0].param = 8;
    tp.steps[4].locks[0].value = 77;
    tp.steps[4].chord[0] = 4;
    put(tp, 5, -20);   // 100 ticks: nearer step 4's line (96), but step 4 holds a trig: stays, as early as it can be
    TrackPattern a = tp;
    CHECK(quantize_pattern(a, 0, 100) == 2);
    CHECK(a.steps[4].nlocks == 1 && a.steps[4].locks[0].value == 77 && a.steps[4].chord[0] == 4 && a.steps[4].micro == 0);
    CHECK(a.steps[5].trig() && a.steps[5].micro == -23);
    // A trig that moves takes its locks and chord along: step 4 (micro 9) with step 5's neighbour gone.
    TrackPattern m = make();
    put(m, 4, 14);
    m.steps[4].nlocks = 1;
    m.steps[4].locks[0].param = 8;
    m.steps[4].locks[0].value = 33;
    m.steps[4].chord[0] = 7;
    CHECK(quantize_pattern(m, 0, 100) == 1 && !m.steps[4].trig() && m.steps[5].trig());
    CHECK(m.steps[5].nlocks == 1 && m.steps[5].locks[0].value == 33 && m.steps[5].chord[0] == 7 && m.steps[5].micro == 0);
    // Two trigs that want the same step: the second stays where it is.
    TrackPattern c = make();
    put(c, 3, 14);     // 3 * 24 + 14 = 86 -> nearest line 96 (step 4)
    put(c, 4, 1);      // already there
    CHECK(quantize_pattern(c, 0, 100) >= 1);
    CHECK(c.steps[3].trig() && c.steps[4].trig());       // step 3 could not move into step 4: it stays, micro as far as it reaches
    CHECK(c.steps[3].micro == 23 && c.steps[4].micro == 0);
}

void test_wrap_range_speed() {
    TrackPattern w = make(8);
    put(w, 0, -9);
    put(w, 7, 20);     // late on the last step: 7 * 24 + 20 = 188, nearest line 192 = step 0 of the next cycle
    TrackPattern z = w;
    CHECK(quantize_pattern(z, 0, 100) == 2);
    CHECK(z.steps[0].trig() && z.steps[0].micro == 0);
    CHECK(z.steps[7].trig() && z.steps[7].micro == 23);   // step 0 is taken: it stays, as late as it can be
    TrackPattern wrap = make(8);
    put(wrap, 7, 20);
    CHECK(quantize_pattern(wrap, 0, 100) == 1 && wrap.steps[0].trig() && !wrap.steps[7].trig() && wrap.steps[0].micro == 0);
    TrackPattern r = make();
    put(r, 1, 5);
    put(r, 9, 5);
    CHECK(quantize_pattern(r, 0, 100, 0, 8) == 1);        // steps 1-8 only
    CHECK(r.steps[1].micro == 0 && r.steps[9].micro == 5);
    TrackPattern d = make();
    d.speed = kSpeedX2;                                    // a step is 12 ticks: micro up to 11
    put(d, 2, 5);
    CHECK(quantize_pattern(d, 0, 100) == 1 && d.steps[2].trig() && d.steps[2].micro == 0);
}

void test_humanize() {
    TrackPattern tp = make();
    for (int s = 0; s < 16; ++s) put(tp, s, 0, 100);
    TrackPattern a = tp, b = tp;
    CHECK(humanize_pattern(a, 6, 10, 1234) > 0);
    humanize_pattern(b, 6, 10, 1234);
    CHECK(std::memcmp(&a, &b, sizeof a) == 0);             // the same seed, the same result
    bool moved = false, louder = false, softer = false;
    for (int s = 0; s < 16; ++s) {
        CHECK(a.steps[s].micro >= -6 && a.steps[s].micro <= 6);
        CHECK(a.steps[s].velocity >= 90 && a.steps[s].velocity <= 110);
        moved = moved || a.steps[s].micro != 0;
        louder = louder || a.steps[s].velocity > 100;
        softer = softer || a.steps[s].velocity < 100;
    }
    CHECK(moved && louder && softer);
    TrackPattern edge = make();
    put(edge, 1, 22, 125);
    humanize_pattern(edge, 23, 63, 5);
    CHECK(edge.steps[1].micro <= 23 && edge.steps[1].micro >= -23 && edge.steps[1].velocity <= 127 && edge.steps[1].velocity >= 1);
    CHECK(humanize_pattern(edge, 0, 0, 5) == 0);
}

void test_engine() {
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::SetStepNote, 0, 2, 0, 60));
    e->command(cmd(Cmd::SetStepField, 0, 2, int(StepField::Micro), 9));
    e->command(cmd(Cmd::SetStepNote, 1, 4, 0, 60));
    e->command(cmd(Cmd::SetStepField, 1, 4, int(StepField::Micro), -6));
    e->command(cmd(Cmd::SetStepNote, 2, 6, 0, 60));   // already on the line
    auto micro = [&](int t, int s) { return int(step_get(e->project(), e->project().pattern, t, s).micro); };
    CHECK(micro(0, 2) == 9 && micro(1, 4) == -6);
    e->command(cmd(Cmd::Quantize, 0, 0, 0, 0, 100));          // track 0 only
    CHECK(micro(0, 2) == 0 && micro(1, 4) == -6);
    e->command(cmd(Cmd::Quantize, 255, 0, 0, 0, 100));        // every track
    CHECK(micro(1, 4) == 0);
    e->command(cmd(Cmd::Undo));                                // one step undone: track 1, whole command
    CHECK(micro(1, 4) == -6 && micro(0, 2) == 0);
    e->command(cmd(Cmd::Undo));
    CHECK(micro(0, 2) == 9);
    Step before[3];
    const int where[3] = {2, 4, 6};
    for (int t = 0; t < 3; ++t) before[t] = step_get(e->project(), e->project().pattern, t, where[t]);
    e->command(cmd(Cmd::Humanize, 255, 0, 0, 8, 12));
    int moved = 0;
    for (int t = 0; t < 3; ++t) {
        const Step st = step_get(e->project(), e->project().pattern, t, where[t]);
        moved += st.micro != before[t].micro || st.velocity != before[t].velocity;
        CHECK(std::abs(st.micro - before[t].micro) <= 8 && std::abs(st.velocity - before[t].velocity) <= 12);
    }
    CHECK(moved >= 1);
    e->command(cmd(Cmd::Undo));
    for (int t = 0; t < 3; ++t) CHECK(std::memcmp(&before[t], &step_get(e->project(), e->project().pattern, t, where[t]), sizeof(Step)) == 0);
    delete e;
}

}  // namespace

int main() {
    test_step_grid();
    test_strength_and_grid();
    test_locks_and_conflicts();
    test_wrap_range_speed();
    test_humanize();
    test_engine();
    return finish("engine quantize");
}
