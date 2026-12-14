// Note repeat and the fuller beat repeat (the STRATA port: engine/rolls.cpp).
//   - a held key rolls at the rate, stopped or playing, and stops when it is let go;
//   - the rate steps along 1/4 .. 1/32 with the triplets between, and is in the view;
//   - a rolling muted track is silent; STOP twice ends every roll;
//   - the beat repeat takes 1/4 .. 1/32T and the pitch drop, and refuses other divisions.
#include <cmath>
#include <cstring>

#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

EngineView* g_v = new EngineView;
constexpr int kB = Engine::kBlock;

// Onsets in `blocks` blocks: a block much louder than the average of the eight before it, at
// least 30 blocks (44 ms) after the last one. A SNARE's tail is long; its attack still jumps.
int onsets(Engine& e, int blocks) {
    static float buf[2 * kB];
    double hist[8] = {};
    int n = 0, since = 1000;
    for (int b = 0; b < blocks; b++) {
        e.render(buf, kB);
        double s = 0.0;
        for (int i = 0; i < kB; i++) s += double(buf[2 * i]) * double(buf[2 * i]);
        const double r = std::sqrt(s / kB);
        double avg = 0.0;
        for (double h : hist) avg += h / 8.0;
        if (r > 0.05 && r > 1.6 * avg && since > 30) {
            n++;
            since = 0;
        }
        since++;
        for (int i = 7; i > 0; i--) hist[i] = hist[i - 1];
        hist[0] = r;
    }
    return n;
}

void view(Engine& e) { e.build_view(*g_v); }

void test_roll_stopped() {
    Engine* e = make_engine(false);   // 124 BPM: a 1/16 is 5334 frames, 83 blocks
    e->command(cmd(Cmd::NoteRepeat, 2, 0, 1, 60, 110));   // track 3: HAT (a short decay: clear onsets)
    view(*e);
    CHECK(g_v->rolling_lo == 4u && g_v->roll_rate == 2);
    const int n = onsets(*e, 83 * 8 - 10);               // eight sixteenths: the press and 7 more
    CHECK(n >= 7 && n <= 9);
    e->command(cmd(Cmd::NoteRepeat, 2, 0, 0, 60));
    view(*e);
    CHECK(g_v->rolling_lo == 0);
    onsets(*e, 400);                                       // the tail
    CHECK(onsets(*e, 400) == 0);
    // Faster: 1/32 doubles the hits.
    e->command(cmd(Cmd::RepeatRate, 0, 0, 0, 3));
    e->command(cmd(Cmd::NoteRepeat, 2, 0, 1, 60, 110));
    const int m = onsets(*e, 83 * 8 - 10);
    CHECK(m >= 14 && m <= 18);
    // Muted: silent while it rolls; STOP twice ends it.
    e->command(cmd(Cmd::SetMute, 2, 0, 0, 1));
    onsets(*e, 400);
    CHECK(onsets(*e, 400) == 0);
    e->command(cmd(Cmd::Stop, 0, 0, 0, 1));
    view(*e);
    CHECK(g_v->rolling_lo == 0);
    delete e;
}

void test_roll_playing() {
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 20);
    e->command(cmd(Cmd::NoteRepeat, 2, 0, 1, 60, 110));
    const int n = onsets(*e, 83 * 16);                     // a bar of sixteenths
    CHECK(n >= 15 && n <= 17);
    e->command(cmd(Cmd::NoteRepeat, 2, 0, 2, 60, 30));    // pressure: a softer roll
    e->command(cmd(Cmd::NoteRepeat, 2, 0, 0, 60));
    delete e;
}

void test_rate() {
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::RepeatRate, 0, 0, 1, 1));          // 1/16 -> 1/16T
    view(*e);
    CHECK(g_v->roll_rate == 6 && std::strcmp(g_v->toast, "Note repeat 1/16T") == 0);
    e->command(cmd(Cmd::RepeatRate, 0, 0, 1, -3));         // 1/16T -> 1/8 -> 1/8T... slower: 1/8
    view(*e);
    CHECK(g_v->roll_rate == 1);                            // 1/16T, 1/16, 1/8T, 1/8
    e->command(cmd(Cmd::RepeatRate, 0, 0, 1, -9));         // stops at 1/4
    view(*e);
    CHECK(g_v->roll_rate == 0);
    e->command(cmd(Cmd::RepeatRate, 0, 0, 0, 9));          // out of range: refused
    view(*e);
    CHECK(g_v->roll_rate == 0);
    delete e;
}

void test_beat_repeat() {
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::BeatRepeat, 0, 0, 0, 12, 1));      // 1/8T, pitched down
    view(*e);
    CHECK(g_v->repeat == 12 && g_v->repeat_pitch == 1);
    e->command(cmd(Cmd::BeatRepeat, 0, 0, 0, 48));         // 1/32T
    view(*e);
    CHECK(g_v->repeat == 48 && g_v->repeat_pitch == 0);
    e->command(cmd(Cmd::BeatRepeat, 0, 0, 0, 10));         // not a division: off
    view(*e);
    CHECK(g_v->repeat == 0);
    // Playing: a triplet repeat waits for its grid, then holds; release returns to live.
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 30);
    e->command(cmd(Cmd::BeatRepeat, 0, 0, 0, 6));
    run_blocks(*e, 2000);
    view(*e);
    CHECK(g_v->repeat == 6);
    e->command(cmd(Cmd::BeatRepeat, 0, 0, 0, 0));
    view(*e);
    CHECK(g_v->repeat == 0);
    delete e;
}

}  // namespace

int main() {
    test_roll_stopped();
    test_roll_playing();
    test_rate();
    test_beat_repeat();
    return finish("test_engine_rolls");
}
