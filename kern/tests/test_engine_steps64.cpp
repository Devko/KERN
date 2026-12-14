// SQ3 / SQ4 (docs/BACKLOG.md): 64 steps a track, 128 patterns, a speed and a play mode per track.
// The steps live in a page pool (core/project.hpp); a track's step position comes from the one
// global clock. Checked here: a step past 32 plays, pattern 128 queues, switches, saves and
// loads; each speed's hits land on their frame; the pattern is as long as its longest track in
// time; REV, PING and RND play what they say; SPEED undoes; and a version-6 file (written by the
// build before SQ3) loads with nothing changed.
#include <cmath>
#include <vector>

#include "engine_check.hpp"
#include "projfile_v6_legacy.inc"

using namespace kern;
using namespace kern::test;

namespace {

EngineView* g_view = new EngineView;
uint8_t* g_buf = new uint8_t[kProjectFileMax];
uint8_t* g_buf2 = new uint8_t[kProjectFileMax];

double step_frames(float bpm) { return 44100.0 * 60.0 / (double(bpm) * 4.0); }

uint32_t last_trig(Engine& e, int t) {
    e.build_view(*g_view);
    return g_view->tracks[t].last_trig_frame;
}

// Runs until `n` trigs of track t have sounded (or `max_frames`); the frames they sounded at.
// Step 0 is left off by the callers: a trig at frame 0 does not change last_trig_frame.
std::vector<double> trig_frames(Engine& e, int t, size_t n, double max_frames) {
    std::vector<double> got;
    uint32_t prev = last_trig(e, t);
    while (got.size() < n && double(e.frame()) < max_frames) {
        run_blocks(e, 1);
        const uint32_t f = last_trig(e, t);
        if (f != prev) got.push_back(double(f));
        prev = f;
    }
    return got;
}

// The same legacy project the version-6 fixture was written from (by the old build).
void legacy_project(Project& p) {
    factory_project(p);
    p.patterns[15].tracks[2].length = 32;
    p.patterns[9].tracks[0].length = 7;
    for (int s = 0; s < 32; s += 3) {
        Step& st = step_at(p, 15, 2, s);
        step_make_trig(p, 2, st);
        st.note = uint8_t(40 + s);
        st.velocity = uint8_t(60 + s);
        st.cond = uint8_t(s % 5);
        st.micro = int8_t(s % 7 - 3);
        st.retrig = uint8_t(s % 4);
        st.retrig_mode = uint8_t(0x11);
        step_set_lock(st, 4, 0.25f + 0.02f * float(s));
    }
    Step& last = step_at(p, 15, 2, 31);
    step_make_trig(p, 2, last);
    step_set_lock(last, 5, 0.9f);
    Step& lk = step_at(p, 9, 0, 6);   // a lock without a trig
    lk.velocity = 90;
    step_set_lock(lk, 6, 0.4f);
    std::strncpy(p.pattern_name[15], "LAST", sizeof p.pattern_name[15]);
    p.pattern_colour[15] = 5;
}

bool has_chunk(const uint8_t* b, size_t n, const char* tag) {
    for (size_t i = 12; i + 8 <= n;) {
        if (std::memcmp(b + i, tag, 4) == 0) return true;
        const uint32_t len = uint32_t(b[i + 4]) | uint32_t(b[i + 5]) << 8 | uint32_t(b[i + 6]) << 16 | uint32_t(b[i + 7]) << 24;
        i += 8 + len;
    }
    return false;
}

// A step past 32 plays; the pattern is 64 sixteenths long (its longest track), so step 40 comes
// round again at 104.
void test_64_steps() {
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::SetTrackLength, 0, 0, 0, 64));
    CHECK(track_slot(e->project(), 0, 0).length == 64);
    e->command(cmd(Cmd::SetStep, 0, 40, 0, 1));
    e->command(cmd(Cmd::SetStep, 0, 63, 0, 1));
    CHECK(step_get(e->project(), 0, 0, 40).trig() && step_get(e->project(), 0, 0, 63).trig());
    CHECK(pattern_master_length(e->project(), 0) == 64);
    e->build_view(*g_view);
    CHECK(g_view->step_count == kTrackSteps && g_view->pattern_count == kPatternSlots);
    CHECK(((g_view->trig_mask64[0] >> 40) & 1u) && ((g_view->trig_mask64[0] >> 63) & 1u));
    CHECK(g_view->tracks[0].trig_mask == 0);   // the legacy 32-step mask: nothing in 0-31
    CHECK(g_view->cycle_steps == 64);
    e->command(cmd(Cmd::PlayFromTop));
    const double sf = step_frames(124.0f);
    const std::vector<double> got = trig_frames(*e, 0, 3, 110.0 * sf);
    CHECK(got.size() == 3);
    const double want[3] = {40.0 * sf, 63.0 * sf, 104.0 * sf};
    for (size_t i = 0; i < got.size() && i < 3; i++) CHECK(std::fabs(got[i] - want[i]) <= 1.0);
    std::printf("  64 steps: step 40 at %.0f (want %.1f), step 64 at %.0f, again at %.0f\n",
                got.size() > 0 ? got[0] : -1.0, want[0], got.size() > 1 ? got[1] : -1.0, got.size() > 2 ? got[2] : -1.0);
    // Shorter again: the steps past the end stay (as on the Force) but do not play.
    e->command(cmd(Cmd::SetTrackLength, 0, 0, 0, 32));
    CHECK(step_get(e->project(), 0, 0, 40).trig());
    CHECK(pattern_master_length(e->project(), 0) == 32);
    delete e;
}

// Pattern 128 (P8, index 127): edit, queue, switch at the bar, save, load.
void test_pattern_128() {
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, kPatternSlots - 1));
    CHECK(e->pattern() == kPatternSlots - 1);
    e->command(cmd(Cmd::SetStep, 3, 50, 0, 1));
    e->command(cmd(Cmd::SetTrackLength, 3, 0, 0, 64));
    CHECK(step_get(e->project(), kPatternSlots - 1, 3, 50).trig());
    CHECK(pattern_used(e->project(), kPatternSlots - 1));
    e->build_view(*g_view);
    CHECK((g_view->pattern_used[1] >> 63) & 1u);
    CHECK(std::strcmp(g_view->pattern_names[kPatternSlots - 1], "P8") == 0);   // letters A-P, 8 each
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, 0));
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 10);
    e->command(cmd(Cmd::QueuePattern, 0, 0, 0, kPatternSlots - 1));
    CHECK(e->queued() == kPatternSlots - 1);
    const double bar = 16.0 * step_frames(124.0f);
    while (double(e->frame()) < bar - 64.0) run_blocks(*e, 1);
    CHECK(e->pattern() == 0);
    run_blocks(*e, 2);
    CHECK(e->pattern() == kPatternSlots - 1);
    // Out of range is ignored.
    e->command(cmd(Cmd::QueuePattern, 0, 0, 0, kPatternSlots));
    CHECK(e->queued() == 255);

    // The file: pattern 128's track goes in a PATX chunk and comes back whole.
    const size_t n = project_write(e->project(), g_buf, kProjectFileMax);
    CHECK(n > 0);
    CHECK(has_chunk(g_buf, n, "PATX"));
    Project* q = new Project;
    CHECK(project_read(*q, g_buf, n));
    CHECK(pool_valid(*q));
    CHECK(step_get(*q, kPatternSlots - 1, 3, 50).trig());
    CHECK(track_slot(*q, kPatternSlots - 1, 3).length == 64);
    CHECK(project_write(*q, g_buf2, kProjectFileMax) == n);
    CHECK(std::memcmp(g_buf, g_buf2, n) == 0);
    delete q;
    delete e;
}

// Each speed against the global clock, to the frame: 2X hits every half sixteenth (the second of
// each pair half way to the next line), 1/2X every second, 1/4X every fourth.
void test_speed_timing() {
    const double sf = step_frames(124.0f);
    const struct { uint8_t speed; double per_step; const char* name; } cases[] = {
        {kSpeedX1, 1.0, "1X"}, {kSpeedX2, 0.5, "2X"}, {kSpeedHalf, 2.0, "1/2X"}, {kSpeedQuarter, 4.0, "1/4X"},
    };
    for (const auto& c : cases) {
        Engine* e = make_engine(false);
        for (int s = 1; s < 16; s++) e->command(cmd(Cmd::SetStep, 0, s, 0, 1));
        e->command(cmd(Cmd::SetTrackSpeed, 0, 0, 0, c.speed));
        CHECK(track_slot(e->project(), 0, 0).speed == c.speed);
        // The pattern is its longest track in time: 16 steps at 1/4X are 4 bars, at 2X the other
        // (empty) tracks' 16 sixteenths still rule.
        const int want_len = c.speed == kSpeedHalf ? 32 : c.speed == kSpeedQuarter ? 64 : 16;
        CHECK(pattern_master_length(e->project(), 0) == want_len);
        e->command(cmd(Cmd::PlayFromTop));
        const std::vector<double> got = trig_frames(*e, 0, 6, 30.0 * sf);
        CHECK(got.size() == 6);
        double worst = 0.0;
        for (size_t i = 0; i < got.size(); i++) {
            const double want = double(i + 1) * c.per_step * sf;
            worst = std::fmax(worst, std::fabs(got[i] - want));
            CHECK(std::fabs(got[i] - want) <= 1.0);
        }
        std::printf("  speed %-4s: 6 hits, worst %.2f frames off\n", c.name, worst);
        delete e;
    }
    // 2X loops twice in a 16-sixteenth pattern: its step 1 again at sixteenth 8.5.
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::SetStep, 0, 1, 0, 1));
    e->command(cmd(Cmd::SetTrackSpeed, 0, 0, 0, kSpeedX2));
    e->command(cmd(Cmd::PlayFromTop));
    const std::vector<double> got = trig_frames(*e, 0, 3, 20.0 * sf);
    CHECK(got.size() == 3);
    const double want[3] = {0.5 * sf, 8.5 * sf, 16.5 * sf};
    for (size_t i = 0; i < got.size() && i < 3; i++) CHECK(std::fabs(got[i] - want[i]) <= 1.0);
    delete e;
}

// The relative form turns along the knob's order, 1/4X .. 2X, and stops at the ends; a speed
// change is one undo step.
void test_speed_turn_and_undo() {
    Engine* e = make_engine(false);
    const int d0 = e->undo_depth();
    e->command(cmd(Cmd::SetTrackSpeed, 2, 0, 0, 1, 1));     // 1X -> 2X
    CHECK(track_slot(e->project(), 0, 2).speed == kSpeedX2);
    e->command(cmd(Cmd::SetTrackSpeed, 2, 0, 0, 1, 1));     // stays
    CHECK(track_slot(e->project(), 0, 2).speed == kSpeedX2);
    e->command(cmd(Cmd::SetTrackSpeed, 2, 0, 0, -3, 1));    // down to 1/4X
    CHECK(track_slot(e->project(), 0, 2).speed == kSpeedQuarter);
    e->command(cmd(Cmd::SetPlayMode, 2, 0, 0, kPlayPing));
    CHECK(track_slot(e->project(), 0, 2).mode == kPlayPing);
    e->build_view(*g_view);
    CHECK(g_view->track_speed[2] == kSpeedQuarter && g_view->track_mode[2] == kPlayPing);
    CHECK(e->undo_depth() > d0);
    e->command(cmd(Cmd::SetPlayMode, 2, 0, 0, 9));           // out of range: nothing
    CHECK(track_slot(e->project(), 0, 2).mode == kPlayPing);
    while (e->undo_depth() > d0) e->command(cmd(Cmd::Undo));
    CHECK(track_slot(e->project(), 0, 2).speed == kSpeedX1);
    CHECK(track_slot(e->project(), 0, 2).mode == kPlayFwd);
    // CLEAR keeps the track's shape: its length, speed and mode are not trigs.
    e->command(cmd(Cmd::SetTrackSpeed, 2, 0, 0, kSpeedHalf));
    e->command(cmd(Cmd::SetStep, 2, 3, 0, 1));
    e->command(cmd(Cmd::ClearTrack, 2));
    CHECK(!step_get(e->project(), 0, 2, 3).trig());
    CHECK(track_slot(e->project(), 0, 2).speed == kSpeedHalf);
    delete e;
}

// The play modes: where step 1 of a 4-step track plays, as the engine plays it.
void test_play_modes() {
    CHECK(track_play_step(4, kPlayFwd, 5, 0) == 1);
    CHECK(track_play_step(4, kPlayRev, 0, 0) == 3 && track_play_step(4, kPlayRev, 3, 0) == 0);
    const int ping[8] = {0, 1, 2, 3, 2, 1, 0, 1};
    for (int g = 0; g < 8; g++) CHECK(track_play_step(4, kPlayPing, uint64_t(g), 0) == ping[g]);
    CHECK(track_play_step(1, kPlayPing, 7, 0) == 0);
    int hist[4] = {};
    for (int g = 0; g < 400; g++) {
        const int s = track_play_step(4, kPlayRnd, uint64_t(g), 5);
        CHECK(s >= 0 && s < 4);
        if (s >= 0 && s < 4) hist[s]++;
        CHECK(s == track_play_step(4, kPlayRnd, uint64_t(g), 5));   // a fixed draw
    }
    for (int s = 0; s < 4; s++) CHECK(hist[s] > 60);
    // PING's pass count: a pass is a whole walk there and back.
    CHECK(track_play_loop(4, kPlayPing, 5, 0) == 0 && track_play_loop(4, kPlayPing, 6, 0) == 1);

    const double sf = step_frames(124.0f);
    for (int mode = 0; mode < kPlayModes; mode++) {
        Engine* e = make_engine(false);
        e->command(cmd(Cmd::SetTrackLength, 1, 0, 0, 4));
        e->command(cmd(Cmd::SetStep, 1, 1, 0, 1));
        e->command(cmd(Cmd::SetPlayMode, 1, 0, 0, mode));
        e->command(cmd(Cmd::PlayFromTop));
        // The sixteenths where step 1 comes up in the first 15 (16 is the pattern's end).
        std::vector<double> want;
        for (int g = 1; g < 16; g++)
            if (track_play_step(4, mode, uint64_t(g), 1) == 1) want.push_back(double(g) * sf);
        const std::vector<double> got = trig_frames(*e, 1, want.size(), 15.5 * sf);
        CHECK(got.size() == want.size());
        for (size_t i = 0; i < got.size() && i < want.size(); i++) CHECK(std::fabs(got[i] - want[i]) <= 1.0);
        std::printf("  %s: step 2 plays %zu times in a bar\n", play_mode_name(mode), got.size());
        delete e;
    }
}

// A version-6 file, written by the build before SQ3, loads unchanged: the same project as built
// here, every step, lock and name. Written again, only the version and each track's STEPS knob
// default (a range of 64 now; unused, the length is the pattern's) differ: PATT, STPX, PNAM and
// CHAN bytes are the old ones, so a v6 build reads what a legacy project saves.
void test_old_file_loads() {
    Project* a = new Project;
    Project* b = new Project;
    ProjectReadNotes notes{};
    CHECK(project_read(*a, kLegacyV6, sizeof kLegacyV6, &notes));
    CHECK(notes.missing_tracks == 0 && notes.steps_lost == 0);
    CHECK(pool_valid(*a));
    legacy_project(*b);
    for (int t = 0; t < kMaxTracks; t++) a->tracks[t].params[kPSteps] = b->tracks[t].params[kPSteps];
    CHECK(a->key_root == 0 && a->key_scale == 0 && a->key_follow == 0);   // WM1: without KEY: C MAJOR, SEMI
    a->key_root = b->key_root;   // the factory's G minor, IN KEY
    a->key_scale = b->key_scale;
    a->key_follow = b->key_follow;
    const size_t na = project_write(*a, g_buf, kProjectFileMax);
    const size_t nb = project_write(*b, g_buf2, kProjectFileMax);
    CHECK(na > 0 && na == nb && std::memcmp(g_buf, g_buf2, na) == 0);
    // The steps themselves.
    CHECK(track_slot(*a, 15, 2).length == 32 && track_slot(*a, 9, 0).length == 7);
    const Step& s31 = step_get(*a, 15, 2, 31);
    CHECK(s31.trig() && s31.nlocks == 1 && s31.locks[0].param == 5);
    const Step& s30 = step_get(*a, 15, 2, 30);
    CHECK(s30.trig() && s30.note == 70 && s30.cond == 0 && s30.micro == -1 && s30.retrig == 2);
    CHECK(!step_get(*a, 9, 0, 6).trig() && step_get(*a, 9, 0, 6).nlocks == 1);
    CHECK(std::strcmp(a->pattern_name[15], "LAST") == 0 && a->pattern_colour[15] == 5);
    for (int pat = 0; pat < kPatternSlots; pat++)
        for (int t = 0; t < kMaxTracks; t++) {
            CHECK(track_slot(*a, pat, t).speed == kSpeedX1);
            CHECK(track_slot(*a, pat, t).mode == kPlayFwd);
        }
    // Saved again: no PATX, and byte for byte the v6 file but for the version and STEPS.
    CHECK(!has_chunk(g_buf, na, "PATX"));
    CHECK(na == sizeof kLegacyV6 + 11);   // and a KEY chunk (WM1: IN KEY is set above)
    project_read(*a, kLegacyV6, sizeof kLegacyV6);   // the file's own STEPS values
    const size_t n2 = project_write(*a, g_buf, kProjectFileMax);
    CHECK(n2 == sizeof kLegacyV6);
    // The old build left bytes past a name's 0 (track_init's "KICK 1" under the factory's "KICK");
    // a read clears them (24-track-names.md), so compare with the file's names cleared the same way.
    uint8_t* v6 = g_buf2;
    std::memcpy(v6, kLegacyV6, sizeof kLegacyV6);
    for (size_t i = 12; i + 8 <= sizeof kLegacyV6;) {
        const uint32_t len = uint32_t(v6[i + 4]) | uint32_t(v6[i + 5]) << 8 | uint32_t(v6[i + 6]) << 16 | uint32_t(v6[i + 7]) << 24;
        if (std::memcmp(v6 + i, "TRCK", 4) == 0) {
            uint8_t* nm = v6 + i + 8 + 5;
            bool end = false;
            for (int k = 0; k < kNameLen; k++) { end = end || nm[k] == 0; if (end) nm[k] = 0; }
        }
        i += 8 + len;
    }
    int diff = 0;
    for (size_t i = 0; i < n2 && i < sizeof kLegacyV6; i++) diff += g_buf[i] != v6[i];
    CHECK(diff == 1);   // the version
    CHECK(g_buf[8] == kProjectFileVersion && kLegacyV6[8] == 6);
    delete a;
    delete b;
}

// A track a v6 build cannot hold (speed, 64 steps) is written as PATX only; the legacy tracks
// next to it stay PATT, which a v6 build reads.
void test_patx_only_when_needed() {
    Project* p = new Project;
    project_init(*p);
    step_make_trig(*p, 0, step_at(*p, 0, 0, 3));
    step_make_trig(*p, 1, step_at(*p, 0, 1, 3));
    track_slot(*p, 0, 1).speed = kSpeedHalf;
    const size_t n = project_write(*p, g_buf, kProjectFileMax);
    CHECK(has_chunk(g_buf, n, "PATT") && has_chunk(g_buf, n, "PATX"));
    Project* q = new Project;
    CHECK(project_read(*q, g_buf, n));
    CHECK(step_get(*q, 0, 0, 3).trig() && step_get(*q, 0, 1, 3).trig());
    CHECK(track_slot(*q, 0, 1).speed == kSpeedHalf && track_slot(*q, 0, 0).speed == kSpeedX1);
    delete q;
    delete p;
}

}  // namespace

int main() {
    test_64_steps();
    test_pattern_128();
    test_speed_timing();
    test_speed_turn_and_undo();
    test_play_modes();
    test_old_file_loads();
    test_patx_only_when_needed();
    return finish("test_engine_steps64");
}
