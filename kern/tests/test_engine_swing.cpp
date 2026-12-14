// SQ11 (live review LP9): swing per pattern, a per-track share, a 1/16 or 1/8 grid.
//
// Swing is a time warp of the pattern cycle every track shares (core/params.hpp swing_offset): on
// the 1/16 grid the odd sixteenths move late by up to a third of a sixteenth (75 %: 12 ticks), on
// the 1/8 grid the off-beat eighths by up to a sixteenth (24 ticks) with the sixteenths between in
// proportion. A track's speed (SQ4) plays its steps where the warp puts them: 2X's half steps in
// proportion, 1/2X on the 1/16 grid straight (its steps are on even sixteenths) and swung on the
// 1/8 grid, 1/4X never (its steps are on the beat). Here, to the sample, per grid, speed and share;
// a pattern switch bringing its swing to the knob; the file round trip; a file from before SQ11
// playing its master swing on every pattern. (Bit for bit against the build before SQ11, the factory
// set and the depth demo swung at 60 % and 75 % render identically: checked when SQ11 landed.)
#include <cmath>
#include <unistd.h>
#include <cstdlib>
#include <initializer_list>

#include "engine/storage.hpp"
#include "engine_check.hpp"
#include "projfile_v6_legacy.inc"

using namespace kern;
using namespace kern::test;

namespace {

uint8_t* g_buf = new uint8_t[kProjectFileMax];
uint8_t* g_buf2 = new uint8_t[kProjectFileMax];
EngineView* g_view = new EngineView;

constexpr double kTickFrames = 44100.0 * 60.0 / (120.0 * 96.0);   // 229.6875 at 120 BPM

// Track 0 of an empty project at 120 BPM, a trig on each of its 16 steps, at `speed`, swing knob
// `knob` on `grid`, the track's share `share`: the frames of its first `count` trigs from PLAY.
int trig_frames(int speed, float knob, int grid, int share, double* out, int count) {
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 120.0f));
    for (int s = 0; s < 16; s++) e->command(cmd(Cmd::SetStep, 0, s, 0, 1));
    e->command(cmd(Cmd::SetTrackSpeed, 0, 0, 0, speed));
    e->command(cmd(Cmd::MasterNudge, 0, 0, kMSwing, 0, 0, knob - e->project().master[kMSwing]));
    e->command(cmd(Cmd::SetSwingGrid, 0, 0, 0, grid));
    e->command(cmd(Cmd::SetTrackSwing, 0, 0, 0, share));
    run_blocks(*e, 1);   // off frame 0, so the first trig's frame is not "none"
    e->command(cmd(Cmd::PlayFromTop));
    uint32_t last = 0;
    int n = 0;
    for (int b = 0; b < 20000 && n < count; b++) {
        run_blocks(*e, 1);
        e->build_view(*g_view);
        const uint32_t f = g_view->tracks[0].last_trig_frame;
        if (f != last) {
            out[n++] = double(f);
            last = f;
        }
    }
    delete e;
    return n;
}

// Each trig against the warp: step g at g * speed_ticks ticks from the first, moved by the swing.
void check_timing(const char* name, int speed, float knob, int grid, int share) {
    double got[24];
    const int n = trig_frames(speed, knob, grid, share, got, 24);
    CHECK(n == 24);
    const double depth = swing_depth(knob, grid) * double(share) / 100.0;
    // To the frame: the scheduler truncates a trig's exact frame (perform.cpp eval_trig), so each
    // lands on the frame holding it, or one before when it falls exactly on a frame's edge.
    double worst = 0.0;
    bool late = false;
    for (int i = 0; i < n; i++) {
        const double x = double(i) * double(speed_ticks(speed));
        const double want = got[0] + (x + swing_offset(x, depth, grid)) * kTickFrames;
        worst = std::fmax(worst, want - got[i]);
        late = late || got[i] > want + 1e-6;
        if (std::getenv("KERN_SWING_DEBUG")) std::printf("    %d got %.0f want %.4f\n", i, got[i], want);
    }
    std::printf("  %-28s earliest %.3f frames before the warp\n", name, worst);
    CHECK(!late && worst <= 1.0 + 1e-6);
}

// The warp itself: what each grid moves, and what each speed's steps get of it.
void test_warp() {
    const double d16 = swing_depth(1.0f, kSwingGrid16), d8 = swing_depth(1.0f, kSwingGrid8);
    CHECK(d16 == 12.0 && d8 == 24.0 && swing_depth(0.0f, kSwingGrid16) == 0.0);
    // 1/16: odd sixteenths a third late, even ones in place; the old master swing exactly.
    for (int k = 0; k < 16; k++) CHECK(swing_offset(24.0 * k, d16, kSwingGrid16) == ((k & 1) ? d16 : 0.0));
    // 1/8: per beat 0, 1/2, 1, 1/2 of the depth on the four sixteenths.
    const double want8[4] = {0.0, 12.0, 24.0, 12.0};
    for (int k = 0; k < 16; k++) CHECK(swing_offset(24.0 * k, d8, kSwingGrid8) == want8[k & 3]);
    // 2X's half steps: halfway between their neighbours' places.
    for (int k = 0; k < 16; k++) {
        const double a = 24.0 * k, b = a + 24.0;
        for (int g : {int(kSwingGrid16), int(kSwingGrid8)}) {
            const double d = g == kSwingGrid8 ? d8 : d16;
            const double mid = 0.5 * ((a + swing_offset(a, d, g)) + (b + swing_offset(b, d, g)));
            CHECK(std::fabs(a + 12.0 + swing_offset(a + 12.0, d, g) - mid) < 1e-9);
        }
    }
    // 1/2X on 1/16 and 1/4X on either: straight. 1/2X on 1/8: every second step a sixteenth late.
    for (int j = 0; j < 8; j++) {
        CHECK(swing_offset(48.0 * j, d16, kSwingGrid16) == 0.0);
        CHECK(swing_offset(96.0 * j, d8, kSwingGrid8) == 0.0);
        CHECK(swing_offset(48.0 * j, d8, kSwingGrid8) == ((j & 1) ? d8 : 0.0));
    }
}

void test_timing() {
    check_timing("1X 1/16 75 %", kSpeedX1, 1.0f, kSwingGrid16, 100);
    check_timing("1X 1/16 75 %, share 50 %", kSpeedX1, 1.0f, kSwingGrid16, 50);
    check_timing("1X 1/16 62 %, share 0 %", kSpeedX1, 0.5f, kSwingGrid16, 0);
    check_timing("1X 1/8 75 %", kSpeedX1, 1.0f, kSwingGrid8, 100);
    check_timing("1X 1/8 62 %, share 30 %", kSpeedX1, 0.5f, kSwingGrid8, 30);
    check_timing("2X 1/16 75 %", kSpeedX2, 1.0f, kSwingGrid16, 100);
    check_timing("2X 1/8 75 %", kSpeedX2, 1.0f, kSwingGrid8, 100);
    check_timing("1/2X 1/16 75 % (straight)", kSpeedHalf, 1.0f, kSwingGrid16, 100);
    check_timing("1/2X 1/8 75 %", kSpeedHalf, 1.0f, kSwingGrid8, 100);
    check_timing("1/4X 1/8 75 % (straight)", kSpeedQuarter, 1.0f, kSwingGrid8, 100);
    // And the swung step lands where it should in absolute terms: 1X 1/16 75 %, step 2 a sixteenth
    // and a third after step 1.
    double got[3];
    CHECK(trig_frames(kSpeedX1, 1.0f, kSwingGrid16, 100, got, 3) == 3);
    CHECK(std::fabs((got[1] - got[0]) - 36.0 * kTickFrames) <= 1.0);
    CHECK(std::fabs((got[2] - got[0]) - 48.0 * kTickFrames) <= 1.0);
}

// The knob edits the playing pattern's swing; a switch brings the new pattern's; another track's
// share and the grid stay where they were set. Playing, a queued switch's odd steps follow the
// new pattern's (straight) swing at once.
void test_pattern_switch() {
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::MasterNudge, 0, 0, kMSwing, 0, 0, 1.0f));
    e->command(cmd(Cmd::SetSwingGrid, 0, 0, 0, kSwingGrid8));
    run_blocks(*e, 1);
    CHECK(e->project().patterns[0].swing == 1.0f && e->project().patterns[0].swing_grid == kSwingGrid8);
    CHECK(e->project().patterns[1].swing == 0.0f && e->project().patterns[1].swing_grid == kSwingGrid16);
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, 1));
    run_blocks(*e, 1);
    e->build_view(*g_view);
    CHECK(e->project().master[kMSwing] == 0.0f && g_view->master[kMSwing].value == 0.0f);
    CHECK(g_view->swing_grid == kSwingGrid16);
    e->command(cmd(Cmd::MasterNudge, 0, 0, kMSwing, 0, 0, 0.5f));
    run_blocks(*e, 1);
    CHECK(e->project().patterns[1].swing == 0.5f && e->project().patterns[0].swing == 1.0f);
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, 0));
    run_blocks(*e, 1);
    e->build_view(*g_view);
    CHECK(e->project().master[kMSwing] == 1.0f && g_view->swing_grid == kSwingGrid8);
    // A copy takes the groove along.
    e->command(cmd(Cmd::CopyPattern, 0, 0, 0, 0, 5));
    CHECK(e->project().patterns[5].swing == 1.0f && e->project().patterns[5].swing_grid == kSwingGrid8);
    // Shares are the track's, in every pattern.
    e->command(cmd(Cmd::SetTrackSwing, 2, 0, 0, 40));
    e->command(cmd(Cmd::SetTrackSwing, 2, 0, 0, -50, 1));   // a turn, clamped
    e->build_view(*g_view);
    CHECK(e->project().tracks[2].swing == 0 && g_view->track_swing[2] == 0 && g_view->track_swing[0] == 100);
    e->command(cmd(Cmd::SetTrackSwing, 2, 0, 0, 120));
    CHECK(e->project().tracks[2].swing == 100);
    delete e;

    // Playing: A1 swung 75 % on 1/16, A2 straight; A2 queued, its odd steps straight from its top.
    e = make_engine(false);
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 120.0f));
    for (int pat = 0; pat < 2; pat++) {
        e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, pat));
        for (int s = 0; s < 16; s++) e->command(cmd(Cmd::SetStep, 0, s, 0, 1));
    }
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, 0));
    run_blocks(*e, 1);
    e->command(cmd(Cmd::MasterNudge, 0, 0, kMSwing, 0, 0, 1.0f));
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 2);
    e->command(cmd(Cmd::QueuePattern, 0, 0, 0, 1));
    double got[20];
    e->build_view(*g_view);
    uint32_t last = g_view->tracks[0].last_trig_frame;   // step 0, at PLAY
    int n = 0;
    for (int b = 0; b < 20000 && n < 20; b++) {
        run_blocks(*e, 1);
        e->build_view(*g_view);
        const uint32_t f = g_view->tracks[0].last_trig_frame;
        if (f != last) got[n++] = double(f), last = f;
    }
    CHECK(n == 20 && e->pattern() == 1 && e->project().master[kMSwing] == 0.0f);
    // got[0] is step 1 of A1 (step 0 sounded before the first look), got[15] A2's top.
    CHECK(std::fabs((got[1] - got[0]) - 12.0 * kTickFrames) <= 1.0);   // A1: 1 (36) -> 2 (48)
    CHECK(std::fabs((got[2] - got[1]) - 36.0 * kTickFrames) <= 1.0);   // A1: 2 (48) -> 3 (84)
    CHECK(std::fabs((got[16] - got[15]) - 24.0 * kTickFrames) <= 1.0);  // A2: straight
    CHECK(std::fabs((got[17] - got[16]) - 24.0 * kTickFrames) <= 1.0);
    delete e;
}

// Written and read back: each pattern's swing and grid, each track's share, the knob showing the
// playing pattern's. A project with one swing everywhere writes no SWNG chunk: what a file before
// SQ11 held.
bool has_chunk(const uint8_t* b, size_t n, const char* tag) {
    for (size_t i = 12; i + 8 <= n;) {
        if (std::memcmp(b + i, tag, 4) == 0) return true;
        const uint32_t len = uint32_t(b[i + 4]) | uint32_t(b[i + 5]) << 8 | uint32_t(b[i + 6]) << 16 | uint32_t(b[i + 7]) << 24;
        i += 8 + len;
    }
    return false;
}

// The same bytes without one chunk, as a build before it wrote them, at `version`.
size_t strip_chunk(const uint8_t* b, size_t n, const char* tag, uint8_t* out, uint16_t version) {
    std::memcpy(out, b, 12);
    out[8] = uint8_t(version);
    out[9] = uint8_t(version >> 8);
    size_t o = 12;
    for (size_t i = 12; i + 8 <= n;) {
        const uint32_t len = uint32_t(b[i + 4]) | uint32_t(b[i + 5]) << 8 | uint32_t(b[i + 6]) << 16 | uint32_t(b[i + 7]) << 24;
        if (std::memcmp(b + i, tag, 4) != 0) {
            std::memcpy(out + o, b + i, 8 + len);
            o += 8 + len;
        }
        i += 8 + len;
    }
    return o;
}

void test_file() {
    Project* a = new Project;
    Project* b = new Project;
    factory_project(*a);
    a->master[kMSwing] = 0.6f;
    pattern_swing_from_master(*a);
    size_t n = project_write(*a, g_buf, kProjectFileMax);
    CHECK(n > 0 && !has_chunk(g_buf, n, "SWNG"));
    CHECK(project_read(*b, g_buf, n));
    for (const Pattern& pt : b->patterns) CHECK(pt.swing == 0.6f && pt.swing_grid == kSwingGrid16);

    a->pattern = 3;
    a->patterns[3].swing = 0.9f;
    a->master[kMSwing] = 0.9f;   // the knob mirrors the playing pattern's
    a->patterns[3].swing_grid = kSwingGrid8;
    a->patterns[0].swing = 0.2f;
    a->patterns[127].swing_grid = kSwingGrid8;
    a->tracks[1].swing = 0;
    a->tracks[6].swing = 55;
    n = project_write(*a, g_buf, kProjectFileMax);
    CHECK(n > 0 && has_chunk(g_buf, n, "SWNG") && g_buf[8] == kProjectFileVersion && kProjectFileVersion >= 8);
    CHECK(project_read(*b, g_buf, n));
    for (int pat = 0; pat < kPatternSlots; pat++) {
        CHECK(b->patterns[pat].swing == a->patterns[pat].swing);
        CHECK(b->patterns[pat].swing_grid == a->patterns[pat].swing_grid);
    }
    for (int t = 0; t < kMaxTracks; t++) CHECK(b->tracks[t].swing == a->tracks[t].swing);
    CHECK(b->master[kMSwing] == 0.9f && b->pattern == 3);
    const size_t n2 = project_write(*b, g_buf2, kProjectFileMax);
    CHECK(n2 == n && std::memcmp(g_buf, g_buf2, n) == 0);   // round trip, byte for byte

    // A file from before SQ11 (no SWNG; v7): HEAD's master swing on every pattern, 1/16, all 100 %.
    const size_t n7 = strip_chunk(g_buf, n, "SWNG", g_buf2, 7);
    CHECK(n7 < n && project_read(*b, g_buf2, n7));
    for (const Pattern& pt : b->patterns) CHECK(pt.swing == 0.9f && pt.swing_grid == kSwingGrid16);
    for (int t = 0; t < kMaxTracks; t++) CHECK(b->tracks[t].swing == 100);
    // ... and it plays its master swing on any pattern: the knob shows it after a switch too.
    Engine* e = new Engine;
    e->init(44100.0f);
    e->set_project(*b);
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, 77));
    run_blocks(*e, 1);
    CHECK(e->project().master[kMSwing] == 0.9f);
    delete e;

    // The v6 file of the SQ3 tests: its master swing everywhere.
    CHECK(project_read(*b, kLegacyV6, sizeof kLegacyV6));
    for (const Pattern& pt : b->patterns) CHECK(pt.swing == b->master[kMSwing] && pt.swing_grid == kSwingGrid16);
    CHECK(b->key_root == 0 && b->key_scale == 0 && b->key_follow == 0);   // WM1: no KEY: C MAJOR, SEMI as it played

    // A damaged SWNG entry: out of range values fall back, the rest of the file still loads.
    a->patterns[3].swing_grid = kSwingGrid8;
    n = project_write(*a, g_buf, kProjectFileMax);
    bool patched = false;
    for (size_t i = 12; i + 8 <= n && !patched;) {
        const uint32_t len = uint32_t(g_buf[i + 4]) | uint32_t(g_buf[i + 5]) << 8 | uint32_t(g_buf[i + 6]) << 16 |
                             uint32_t(g_buf[i + 7]) << 24;
        if (std::memcmp(g_buf + i, "SWNG", 4) == 0) {
            g_buf[i + 8 + 1 + 1 + 4] = 9;   // the first entry's grid
            patched = true;
        }
        i += 8 + len;
    }
    CHECK(patched && project_read(*b, g_buf, n));
    CHECK(b->patterns[0].swing_grid == kSwingGrid16 && b->patterns[0].swing == 0.2f);
    delete a;
    delete b;
}

// Through the engine's own save (the snapshot copied over blocks, AU-5) to the card and back.
void test_save() {
    char dir[] = "/tmp/kern-swing-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Engine* e = new Engine;
    e->init(44100.0f);
    Storage* st = new Storage;
    st->init(dir);
    st->startup(*e, true);
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, 9));
    run_blocks(*e, 1);
    e->command(cmd(Cmd::MasterNudge, 0, 0, kMSwing, 0, 0, 0.7f - e->project().master[kMSwing]));
    e->command(cmd(Cmd::SetSwingGrid, 0, 0, 0, kSwingGrid8));
    e->command(cmd(Cmd::SetTrackSwing, 3, 0, 0, 25));
    run_blocks(*e, 1);
    const char name[8] = "GROOVE";
    for (int k = 0; k < 3; k++) {
        Command c = cmd(Cmd::ProjectName, 0, 0, 0, k);
        char buf[kProjectNameLen] = {};
        std::memcpy(buf, name, sizeof name);
        std::memcpy(&c.b, buf + 8 * k, 4);
        std::memcpy(&c.f, buf + 8 * k + 4, 4);
        e->command(c);
    }
    e->command(cmd(Cmd::ProjectSaveAs, 0, 0, 0, 0));
    for (int b = 0; b < 200; b++) {
        run_blocks(*e, 1);
        while (st->poll(*e)) {}
    }
    char path[256];
    std::snprintf(path, sizeof path, "%s/Projects/GROOVE/project.kern", dir);
    Project* q = new Project;
    CHECK(project_load_file(*q, path, g_buf, kProjectFileMax));
    CHECK(q->pattern == 9 && q->patterns[9].swing == 0.7f && q->patterns[9].swing_grid == kSwingGrid8);
    CHECK(q->master[kMSwing] == 0.7f && q->patterns[0].swing == 0.0f && q->tracks[3].swing == 25);
    delete q;
    delete st;
    delete e;
}

}  // namespace

int main() {
    test_warp();
    test_timing();
    test_pattern_switch();
    test_file();
    test_save();
    return finish("test_engine_swing");
}
