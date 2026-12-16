// Clips and follow actions (BACKLOG LV37, WM17; docs/concept/30-clip-launch.md).
// A clip is one track's slot in one pattern. ClipLaunch moves one track onto another pattern's clip
// at the launch line (or now) while the other tracks play on; a pattern launch brings every track
// back to its row. A clip's follow action (NEXT, PREV, RANDOM, FIRST, STOP after 1-32 bars) moves
// its track on by itself. Checked: the trigs each track sounds, bar by bar; the queue and its
// cancel; a clip in another kit is refused; STOP; undo; copy and clear of a pattern; the project
// file keeps the actions and an older reader skips them; nothing allocates on the audio thread.
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <new>
#include <vector>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif

#include "core/follow.hpp"
#include "core/projfile.hpp"
#include "engine_check.hpp"

namespace {
bool g_forbid = false;
int g_allocs = 0;
}  // namespace

void* operator new(std::size_t n) {
    if (g_forbid) g_allocs++;
    void* p = std::malloc(n ? n : 1);
    if (p == nullptr) std::abort();
    return p;
}
void* operator new[](std::size_t n) { return operator new(n); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

using namespace kern;
using namespace kern::test;

namespace {

EngineView* g_view = new EngineView{};
uint8_t g_buf[kProjectFileMax];

const EngineView& view(Engine& e) {
    e.build_view(*g_view);
    return *g_view;
}

// Track 0 has a clip in A1, A2, A3 whose single trig tells them apart: step 0, 4, 8 of the bar.
// Track 1 plays step 0 in A1 and is silent elsewhere: the track that plays on.
constexpr int kStepOfClip[3] = {0, 4, 8};

Engine* rig() {
    Engine* e = make_engine(false);
    for (int pat = 0; pat < 3; pat++) {
        e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, pat));
        e->command(cmd(Cmd::ToggleStep, 0, kStepOfClip[pat]));
        if (pat == 0) e->command(cmd(Cmd::ToggleStep, 1, 0));
    }
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, 0));
    run_blocks(*e, 2);
    return e;
}

struct Run {
    Engine* e;
    double spf = 0.0;      // frames a step lasts
    uint64_t f0 = 0;
    uint32_t last[2] = {0, 0};
    std::vector<int> steps[2];   // absolute steps (from play) the tracks 0 and 1 sounded on
};

void start(Run& r, Engine* e) {
    r.e = e;
    r.spf = 44100.0 * 60.0 / (double(view(*e).bpm) * 4.0);
    r.f0 = view(*e).frame;
    r.steps[0].reserve(4096);   // the test's own vectors must not count as the engine's allocations
    r.steps[1].reserve(4096);
    e->command(cmd(Cmd::PlayFromTop));
}

// The blocks of `bars` bars, noting each trig of tracks 0 and 1.
void play_bars(Run& r, double bars) {
    const int blocks = int(bars * 16.0 * r.spf / Engine::kBlock);
    g_forbid = true;
    for (int i = 0; i < blocks; i++) {
        run_blocks(*r.e, 1);
        const EngineView& v = view(*r.e);
        for (int t = 0; t < 2; t++) {
            if (v.tracks[t].last_trig_frame != r.last[t] && v.tracks[t].last_trig_frame != 0) {
                r.last[t] = v.tracks[t].last_trig_frame;
                r.steps[t].push_back(int(std::lround((double(r.last[t]) - double(r.f0)) / r.spf)));
            }
        }
    }
    g_forbid = false;
}

// Which clip (0, 1, 2) each bar's trig of track 0 came from; -1 a bar with none.
std::vector<int> clips_by_bar(const Run& r, int bars) {
    std::vector<int> out(size_t(bars), -1);
    for (int s : r.steps[0]) {
        const int bar = s / 16, k = s % 16;
        if (bar < 0 || bar >= bars) continue;
        for (int c = 0; c < 3; c++)
            if (k == kStepOfClip[c]) out[size_t(bar)] = c;
    }
    return out;
}
int track1_trigs(const Run& r) { return int(r.steps[1].size()); }

void follow(Engine& e, int pat, int action, int bars_index) {
    e.command(cmd(Cmd::FollowSet, 0, 0, 0, pat, action));
    e.command(cmd(Cmd::FollowSet, 0, 0, 1, pat, bars_index));
}

// ---------------------------------------------------------------------------------------------

void test_pure_functions() {
    CHECK(follow_make(kFollowOff, 3) == 0);
    const uint8_t f = follow_make(kFollowRandom, 4);
    CHECK(follow_action(f) == kFollowRandom && follow_bars(f) == 16);
    CHECK(follow_action(0xFF) == kFollowOff);   // a byte from nowhere reads as OFF
    CHECK(follow_bars_index(0xFF) == kFollowBarsDefault);
    Engine* e = rig();
    const Project& p = e->project();
    int c[16];
    CHECK(follow_candidates(p, 0, 1, c) == 3 && c[0] == 0 && c[2] == 2);
    CHECK(follow_pick(p, 0, 0, kFollowNext, 0) == 1);
    CHECK(follow_pick(p, 0, 2, kFollowNext, 0) == 0);      // wraps
    CHECK(follow_pick(p, 0, 0, kFollowPrev, 0) == 2);
    CHECK(follow_pick(p, 0, 2, kFollowFirst, 0) == 0);
    CHECK(follow_pick(p, 0, 1, kFollowStop, 0) == -1);
    for (uint32_t r = 0; r < 20; r++) CHECK(follow_pick(p, 0, 1, kFollowRandom, r) != 1);   // never the same clip
    CHECK(follow_pick(p, 1, 0, kFollowNext, 0) == 0);      // track 1 has one clip: it plays again
    CHECK(follow_pick(p, 1, 5, kFollowNext, 0) == 0);      // from an empty clip: on to the one with steps
    CHECK(follow_pick(p, 5, 3, kFollowNext, 0) == 3);      // a track with no clips at all: stays
    delete e;
}

void test_launch_at_the_line() {
    Engine* e = rig();
    Run r;
    start(r, e);
    play_bars(r, 0.5);
    e->command(cmd(Cmd::ClipLaunch, 0, 0, 0, 1, 0));   // A2's clip on track 0, at the bar line
    CHECK(view(*e).clip_queued[0] == 1);
    CHECK(view(*e).clip_pat[0] == kClipOwn);
    CHECK(view(*e).clip_queued[1] == kClipOwn);
    play_bars(r, 2.5);                                  // bars 1 and 2 (and a half)
    CHECK(view(*e).clip_pat[0] == 1);
    CHECK(view(*e).clip_queued[0] == kClipOwn);
    CHECK(e->pattern() == 0);
    // The matrix's data (v50): every track's used bits and follow bytes, not only the selected track's.
    CHECK(view(*e).clip_used_all[1][0] != 0);
    CHECK(follow_action(view(*e).clip_follow_all[0][1]) == follow_action(track_slot(e->project(), 1, 0).follow));                           // the pattern did not move
    const std::vector<int> by_bar = clips_by_bar(r, 3);
    CHECK(by_bar[0] == 0 && by_bar[1] == 1 && by_bar[2] == 1);
    CHECK(track1_trigs(r) >= 3);                        // track 1 played on, every bar
    for (size_t i = 0; i < r.steps[1].size(); i++) CHECK(r.steps[1][i] % 16 == 0);
    delete e;
}

void test_launch_now_and_cancel() {
    Engine* e = rig();
    Run r;
    start(r, e);
    play_bars(r, 0.25);
    e->command(cmd(Cmd::ClipLaunch, 0, 0, 0, 2, 0));
    CHECK(view(*e).clip_queued[0] == 2);
    e->command(cmd(Cmd::ClipLaunch, 0, 0, 0, 2, 0));   // again: cancelled
    CHECK(view(*e).clip_queued[0] == kClipOwn);
    play_bars(r, 1.0);
    CHECK(view(*e).clip_pat[0] == kClipOwn);
    // Now: the clip starts at the next step line, from its first step.
    e->command(cmd(Cmd::ClipLaunch, 0, 0, 0, 2, 1));
    CHECK(view(*e).clip_pat[0] == 2);
    play_bars(r, 2.0);
    // The clip loops from the line it began on: its trigs are a whole bar apart.
    CHECK(r.steps[0].size() >= 2);
    const int a = r.steps[0][r.steps[0].size() - 2], b = r.steps[0].back();
    CHECK(b - a == 16);
    delete e;
}

void test_pattern_launch_brings_tracks_home() {
    Engine* e = rig();
    Run r;
    start(r, e);
    e->command(cmd(Cmd::ClipLaunch, 0, 0, 0, 1, 1));
    play_bars(r, 1.25);
    CHECK(view(*e).clip_pat[0] == 1);
    e->command(cmd(Cmd::QueuePattern, 0, 0, 0, 2));
    play_bars(r, 1.0);
    CHECK(e->pattern() == 2);
    CHECK(view(*e).clip_pat[0] == kClipOwn);
    play_bars(r, 1.5);
    const std::vector<int> by_bar = clips_by_bar(r, 4);
    CHECK(by_bar[2] == 2);                              // A3's own clip now
    delete e;
}

void test_follow_next_chain() {
    Engine* e = rig();
    follow(*e, 0, kFollowNext, 0);   // A1 -> A2 after 1 bar
    follow(*e, 1, kFollowNext, 0);   // A2 -> A3
    follow(*e, 2, kFollowNext, 0);   // A3 -> A1
    CHECK(follow_action(e->project().patterns[0].tracks[0].follow) == kFollowNext);
    CHECK(follow_bars(e->project().patterns[0].tracks[0].follow) == 1);
    CHECK(e->project().patterns[0].tracks[1].follow == 0);   // another track's clip untouched
    Run r;
    start(r, e);
    play_bars(r, 6.5);
    const std::vector<int> by_bar = clips_by_bar(r, 6);
    const std::vector<int> want = {0, 1, 2, 0, 1, 2};
    CHECK(by_bar == want);
    CHECK(e->pattern() == 0);
    CHECK(track1_trigs(r) >= 6);                        // track 1 has no action: its clip loops on
    delete e;
}

void test_follow_after_n_bars_and_countdown() {
    Engine* e = rig();
    follow(*e, 0, kFollowNext, 1);   // A1 -> A2 after 2 bars
    CHECK(follow_bars(e->project().patterns[0].tracks[0].follow) == 2);
    Run r;
    start(r, e);
    play_bars(r, 0.5);
    CHECK(view(*e).clip_bars_left[0] == 2);              // the bar in progress counts
    CHECK(view(*e).clip_bars_left[1] == 0);              // no action on track 1
    play_bars(r, 1.0);
    CHECK(view(*e).clip_bars_left[0] == 1);
    play_bars(r, 1.0);                                   // now in bar 3: A2 plays, no action on it
    CHECK(view(*e).clip_pat[0] == 1);
    CHECK(view(*e).clip_bars_left[0] == 0);
    const std::vector<int> by_bar = clips_by_bar(r, 4);
    CHECK(by_bar[0] == 0 && by_bar[1] == 0 && by_bar[2] == 1);
    delete e;
}

void test_follow_stop_and_random() {
    Engine* e = rig();
    follow(*e, 0, kFollowStop, 0);   // A1 plays one bar, then track 0 falls silent
    Run r;
    start(r, e);
    play_bars(r, 3.5);
    const std::vector<int> by_bar = clips_by_bar(r, 3);
    CHECK(by_bar[0] == 0 && by_bar[1] == -1 && by_bar[2] == -1);
    CHECK(view(*e).clip_pat[0] == kClipStopped);
    CHECK(track1_trigs(r) >= 3);
    // A pattern launch brings it back (the same pattern again counts).
    e->command(cmd(Cmd::QueuePattern, 0, 0, 0, 0));   // the playing pattern, with a track off its row: brings it home
    CHECK(e->queued() == 0);
    play_bars(r, 1.0);
    CHECK(view(*e).clip_pat[0] == kClipOwn);
    delete e;

    e = rig();
    follow(*e, 0, kFollowRandom, 0);
    follow(*e, 1, kFollowRandom, 0);
    follow(*e, 2, kFollowRandom, 0);
    Run q;
    start(q, e);
    play_bars(q, 12.5);
    const std::vector<int> seq = clips_by_bar(q, 12);
    bool seen[3] = {false, false, false};
    for (size_t i = 0; i < seq.size(); i++) {
        CHECK(seq[i] >= 0);
        if (seq[i] >= 0) seen[seq[i]] = true;
        if (i > 0) CHECK(seq[i] != seq[i - 1]);        // RANDOM never repeats the clip it leaves
    }
    CHECK(int(seen[0]) + int(seen[1]) + int(seen[2]) >= 2);
    delete e;
}

void test_stop_launch() {
    Engine* e = rig();
    Run r;
    start(r, e);
    e->command(cmd(Cmd::ClipLaunch, 0, 0, 0, -1, 1));   // stop track 0 now
    CHECK(view(*e).clip_pat[0] == kClipStopped);
    play_bars(r, 2.5);
    CHECK(r.steps[0].empty());
    CHECK(track1_trigs(r) >= 2);
    e->command(cmd(Cmd::ClipLaunch, 0, 0, 0, 2, 0));   // a clip launch starts it again, at the line
    play_bars(r, 2.0);
    CHECK(view(*e).clip_pat[0] == 2);
    CHECK(!r.steps[0].empty());
    delete e;
}

void test_launch_while_stopped_and_stop() {
    Engine* e = rig();
    e->command(cmd(Cmd::ClipLaunch, 0, 0, 0, 2, 1));   // stopped: waits for the first line of play, even "now"
    CHECK(view(*e).clip_queued[0] == 2 && view(*e).clip_pat[0] == kClipOwn);
    Run r;
    start(r, e);                                        // PLAY FROM TOP keeps it
    play_bars(r, 1.5);
    CHECK(view(*e).clip_pat[0] == 2);
    const std::vector<int> by_bar = clips_by_bar(r, 1);
    CHECK(by_bar[0] == 2);                              // A3's clip from the very first bar
    e->command(cmd(Cmd::Stop));                         // STOP puts the track back on its row
    CHECK(view(*e).clip_pat[0] == kClipOwn);
    delete e;
}

void test_other_kit_refused() {
    Engine* e = rig();
    e->command(cmd(Cmd::KitSet, 0, 0, 0, 1, 1));   // bank B (patterns 9-16... bank index 1) plays kit 2
    Run r;
    start(r, e);
    play_bars(r, 0.25);
    e->command(cmd(Cmd::ClipLaunch, 0, 0, 0, 8, 1));   // A pattern of bank 1
    CHECK(view(*e).clip_pat[0] == kClipOwn);
    CHECK(view(*e).clip_queued[0] == kClipOwn);
    delete e;
}

void test_undo_and_clear_copy() {
    Engine* e = rig();
    follow(*e, 0, kFollowRandom, 3);
    const uint8_t f = e->project().patterns[0].tracks[0].follow;
    CHECK(follow_action(f) == kFollowRandom && follow_bars(f) == 8);
    e->command(cmd(Cmd::Undo));   // the action and its bars were one gesture: one step
    CHECK(e->project().patterns[0].tracks[0].follow == 0);
    e->command(cmd(Cmd::Redo));
    CHECK(e->project().patterns[0].tracks[0].follow == f);
    // A turn is one value a detent, and BARS means nothing while the action is OFF.
    e->command(cmd(Cmd::FollowSet, 0, 1, 0, 3, 1));   // A4, track 0: a turn of ACTION from OFF
    CHECK(follow_action(e->project().patterns[3].tracks[0].follow) == kFollowNext);
    e->command(cmd(Cmd::FollowSet, 0, 0, 1, 4, 2));   // BARS on a clip with no action: nothing
    CHECK(e->project().patterns[4].tracks[0].follow == 0);
    // The action goes with COPY and is cleared with CLEAR.
    e->command(cmd(Cmd::CopyPattern, 0, 0, 0, 0, 5));
    CHECK(e->project().patterns[5].tracks[0].follow == f);
    e->command(cmd(Cmd::ClearPattern, 0, 0, 0, 5));
    CHECK(e->project().patterns[5].tracks[0].follow == 0);
    e->command(cmd(Cmd::Undo));
    CHECK(e->project().patterns[5].tracks[0].follow == f);   // one undo step took the whole clear back
    CHECK(!track_empty(e->project(), 5, 0));
    delete e;
}

void test_file_round_trip() {
    Engine* e = rig();
    follow(*e, 0, kFollowNext, 2);
    follow(*e, 2, kFollowStop, 5);
    const size_t n = project_write(e->project(), g_buf, kProjectFileMax);
    CHECK(n > 0);
    Project* q = new Project;
    project_init(*q);
    CHECK(project_read(*q, g_buf, n, nullptr));
    CHECK(q->patterns[0].tracks[0].follow == e->project().patterns[0].tracks[0].follow);
    CHECK(q->patterns[2].tracks[0].follow == e->project().patterns[2].tracks[0].follow);
    CHECK(follow_bars(q->patterns[2].tracks[0].follow) == 32);
    CHECK(q->patterns[1].tracks[0].follow == 0);
    // A project with no follow action writes no chunk (the file is what it was).
    Engine* plain = rig();
    const size_t m = project_write(plain->project(), g_buf, kProjectFileMax);
    bool found = false;
    for (size_t i = 12; i + 4 <= m; i++) found = found || std::memcmp(g_buf + i, "FOLW", 4) == 0;
    CHECK(!found);
    delete plain;
    delete q;
    delete e;
}

// The trigs of pattern `pat`'s clip of track `t`, as a bit mask of its first 32 steps.
uint32_t clip_trigs(const Engine& e, int pat, int t) {
    uint32_t m = 0;
    for (int s = 0; s < 32; s++)
        if (step_get(e.project(), pat, t, s).trig()) m |= 1u << s;
    return m;
}

// CL2: step edits address the clip a track plays, not the pattern shown.
void test_edits_address_the_clip() {
    Engine* e = rig();
    Run r;
    start(r, e);
    play_bars(r, 0.25);
    e->command(cmd(Cmd::ClipLaunch, 0, 0, 0, 2, 1));   // track 0 plays A3's clip now
    CHECK(view(*e).clip_pat[0] == 2);
    CHECK(clip_trigs(*e, 2, 0) == (1u << 8));
    e->command(cmd(Cmd::ToggleStep, 0, 12));
    CHECK(clip_trigs(*e, 2, 0) == ((1u << 8) | (1u << 12)));   // A3's clip took it
    CHECK(clip_trigs(*e, 0, 0) == 1u);                           // A1's did not
    CHECK((view(*e).trig_mask64[0] >> 12 & 1u) == 1u);          // the step view shows what the track plays
    e->command(cmd(Cmd::ToggleStep, 1, 5));                      // track 1 is on its row: the playing pattern
    CHECK(clip_trigs(*e, 0, 1) == ((1u << 0) | (1u << 5)));
    e->command(cmd(Cmd::Undo));
    CHECK(clip_trigs(*e, 0, 1) == 1u);
    e->command(cmd(Cmd::Undo));                                  // undo follows the pattern it recorded
    CHECK(clip_trigs(*e, 2, 0) == (1u << 8));
    e->command(cmd(Cmd::ToggleStep, 0, 12));
    e->command(cmd(Cmd::ClipLaunch, 0, 0, 0, -1, 1));            // stopped: its edits go to the playing pattern's clip
    e->command(cmd(Cmd::ToggleStep, 0, 3));
    CHECK(clip_trigs(*e, 0, 0) == ((1u << 0) | (1u << 3)));
    e->command(cmd(Cmd::ClearTrack, 0));
    CHECK(clip_trigs(*e, 0, 0) == 0u);
    CHECK(clip_trigs(*e, 2, 0) == ((1u << 8) | (1u << 12)));
    delete e;
}

// CL2: REC writes into the clip the track plays, counted from where the clip began.
void test_record_into_the_clip() {
    Engine* e = rig();
    Run r;
    start(r, e);
    play_bars(r, 0.25);                                          // 4 steps in
    e->command(cmd(Cmd::ClipLaunch, 0, 0, 0, 2, 1));            // the clip begins here: its step 0
    play_bars(r, 0.25);                                          // its step 4 (the cycle's step 8)
    e->command(cmd(Cmd::RecordArm, 0, 0, 0, 1, 0));
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 60, 100));
    play_bars(r, 0.05);
    const uint32_t m = clip_trigs(*e, 2, 0);
    CHECK((m & (1u << 8)) != 0);                                 // the clip's own trig is still there
    CHECK(__builtin_popcount(m) == 2);                           // the note made a second one
    const uint32_t added = m & ~(1u << 8);
    CHECK(added != 0 && added >= (1u << 3) && added <= (1u << 6));   // at the clip's step 4, not the cycle's 8
    CHECK(clip_trigs(*e, 0, 0) == 1u);                           // A1's clip is as it was
    e->command(cmd(Cmd::RecordArm, 0, 0, 0, 0, 0));
    delete e;
}

// CL2: MUTATE works on the playing pattern's row only: a track off it is refused.
void test_mutate_refused_off_the_row() {
    Engine* e = rig();
    Run r;
    start(r, e);
    play_bars(r, 0.25);
    e->command(cmd(Cmd::ClipLaunch, 0, 0, 0, 2, 1));
    const uint32_t before = clip_trigs(*e, 0, 0);
    e->command(cmd(Cmd::Mutate, 0));
    CHECK(clip_trigs(*e, 0, 0) == before && clip_trigs(*e, 2, 0) == (1u << 8));
    CHECK(view(*e).vary_kind == 0);
    delete e;
}

// CL9: ClipCopy / ClipClear move one track's clip, with its follow action, in one undo step.
void test_clip_copy_and_clear() {
    Engine* e = rig();
    follow(*e, 1, kFollowNext, 3);                                  // A2's clip of track 0: NEXT after 8 bars
    e->command(cmd(Cmd::ClipCopy, 0, 0, -1, 1, 4));                 // track 0: A2 -> A5
    CHECK(clip_trigs(*e, 4, 0) == (1u << 4));
    CHECK(e->project().patterns[4].tracks[0].follow == e->project().patterns[1].tracks[0].follow);
    CHECK(clip_trigs(*e, 4, 1) == 0u);                              // the other tracks of A5 are not touched
    CHECK(clip_trigs(*e, 1, 0) == (1u << 4));
    e->command(cmd(Cmd::Undo));                                     // one step: steps and action
    CHECK(clip_trigs(*e, 4, 0) == 0u && e->project().patterns[4].tracks[0].follow == 0);
    e->command(cmd(Cmd::Redo));
    CHECK(clip_trigs(*e, 4, 0) == (1u << 4));
    e->command(cmd(Cmd::ClipCopy, 0, 0, 1, 0, 3));                  // track 0's A1 clip onto track 1 of A4
    CHECK(clip_trigs(*e, 3, 1) == 1u && clip_trigs(*e, 3, 0) == 0u);
    e->command(cmd(Cmd::ClipClear, 0, 0, 0, 4));
    CHECK(clip_trigs(*e, 4, 0) == 0u && e->project().patterns[4].tracks[0].follow == 0);
    CHECK(clip_trigs(*e, 1, 0) == (1u << 4));                       // the source stays
    e->command(cmd(Cmd::Undo));
    CHECK(clip_trigs(*e, 4, 0) == (1u << 4));
    e->command(cmd(Cmd::ClipCopy, 0, 0, -1, 0, 0));                 // onto itself: nothing
    e->command(cmd(Cmd::ClipCopy, 200, 0, -1, 0, 1));               // a track that is not there: nothing
    CHECK(clip_trigs(*e, 1, 0) == (1u << 4));
    delete e;
}

void test_copy_under_pressure() {
    auto* p = new Project;
    project_init(*p);
    p->track_count = kMaxTracks;
    auto put = [&](int pattern, int track, int step) {
        step_at(*p, pattern, track, step).flags = kStepTrig;
    };
    put(0, 0, 0);
    put(0, 0, 16);
    p->patterns[0].tracks[0].length = 32;
    put(0, 1, 7); // CopyTrack destination
    put(1, 0, 5); // ClipCopy and CopyPattern destination
    p->patterns[1].tracks[0].follow = follow_make(kFollowNext, 2);
    p->patterns[1].swing = .72f;
    CHECK(motion_set(*p, 1, 0, 0, 46));
    for (int pat = 2; pat < kPatternSlots && pool_free_pages(*p); ++pat)
        for (int t = 0; t < kMaxTracks && pool_free_pages(*p); ++t) put(pat, t, 0);
    CHECK(pool_valid(*p) && !pool_free_pages(*p));
    auto* e = make_engine(false);
    auto refuse = [&](Command c, const char* message) {
        e->set_project(*p);
        const auto before = project_bytes(e->project(), g_buf);
        static uint8_t after[kProjectFileMax];
        const bool dirty = view(*e).project_dirty;
        g_allocs = 0;
        g_forbid = true;
        e->command(c);
        g_forbid = false;
        CHECK(g_allocs == 0);
        const auto& v = view(*e);
        CHECK(std::strstr(v.toast, message) != nullptr && !std::strstr(v.toast, "copied"));
        CHECK(e->undo_depth() == 0 && v.project_dirty == dirty);
        CHECK(before > 0 && project_bytes(e->project(), after) == before && !std::memcmp(g_buf, after, before));
        CHECK(pool_valid(e->project()) && motion_valid(e->project()));
    };
    refuse(cmd(Cmd::ClipCopy, 0, 0, -1, 0, 1), "Pattern memory full");
    refuse(cmd(Cmd::CopyTrack, 0, 0, 0, 1), "Pattern memory full");
    refuse(cmd(Cmd::CopyPattern, 0, 0, 0, 0, 1), "Pattern memory full");
    // A full pool can still replace a clip using only its destination page.
    e->command(cmd(Cmd::ClipCopy, 1, 0, 0, 0, 1));
    CHECK(clip_trigs(*e, 1, 0) == (1u << 7));
    e->command(cmd(Cmd::Undo));
    CHECK(clip_trigs(*e, 1, 0) == (1u << 5));
    CHECK(e->project().patterns[1].tracks[0].follow == follow_make(kFollowNext, 2));
    // A formerly occupied page can be reclaimed even though the bitmap is full.
    step_at(*p, 2, 0, 0) = {};
    e->set_project(*p);
    e->command(cmd(Cmd::ClipCopy, 0, 0, -1, 0, 1));
    CHECK(clip_trigs(*e, 1, 0) == ((1u << 16) | 1u) && pool_valid(e->project()));
    // Plenty of step pages, insufficient motion pages: still refuse the whole pattern.
    for (int t = 0; t < kMaxTracks; ++t) track_slot_clear(*p, 2, t);
    CHECK(motion_set(*p, 0, 0, 0, 31) && motion_set(*p, 0, 0, kMotionPageSlots, 32));
    for (int pat = 2; pat < kPatternSlots && motion_free_pages(*p); ++pat)
        for (int bar = 0; bar < kMotionBars && motion_free_pages(*p); ++bar)
            CHECK(motion_set(*p, pat, 0, bar * kMotionPageSlots, 1));
    CHECK(motion_valid(*p) && !motion_free_pages(*p));
    refuse(cmd(Cmd::CopyPattern, 0, 0, 0, 0, 1), "Motion");
    // Both pools full, but the destination has enough pages in later tracks
    // and different lanes. Undo and redo must release pages before reuse too.
    motion_lane_clear(*p, 1, 0);
    motion_lane_clear(*p, 2, 0);
    CHECK(motion_set(*p, 1, 3, 0, 47) && motion_set(*p, 1, 3, kMotionPageSlots, 48));
    for (int bar = 0; bar < kMotionBars && motion_free_pages(*p); ++bar)
        CHECK(motion_set(*p, 2, 0, bar * kMotionPageSlots, 1));
    put(1, 3, 4);
    put(1, 3, 20);
    for (int t = 0; t < kMaxTracks && pool_free_pages(*p); ++t) put(2, t, 0);
    CHECK(!pool_free_pages(*p) && !motion_free_pages(*p));
    e->set_project(*p);
    e->command(cmd(Cmd::CopyPattern, 0, 0, 0, 0, 1));
    CHECK(clip_trigs(*e, 1, 0) == ((1u << 16) | 1u) && motion_lanes(e->project(), 1) == 1u);
    e->command(cmd(Cmd::Undo));
    CHECK(clip_trigs(*e, 1, 0) == (1u << 5) && motion_lanes(e->project(), 1) == (1u << 3));
    CHECK(clip_trigs(*e, 1, 3) == ((1u << 4) | (1u << 20)));
    e->command(cmd(Cmd::Redo));
    CHECK(clip_trigs(*e, 1, 0) == ((1u << 16) | 1u) && motion_lanes(e->project(), 1) == 1u);
    CHECK(pool_valid(e->project()) && motion_valid(e->project()));
    delete e;
    delete p;
}

// CL10: a gate's release (ClipLaunch a = -3) sends the track back to the clip before the launch, at the line;
// a launch that had not landed is only dropped.
void test_gate_release() {
    Engine* e = rig();
    Run r;
    start(r, e);
    play_bars(r, 0.25);
    e->command(cmd(Cmd::ClipLaunch, 0, 0, 0, 1, 1));         // A2 now
    CHECK(view(*e).clip_pat[0] == 1);
    e->command(cmd(Cmd::ClipLaunch, 0, 0, 0, -3, 0));        // the pad is let go: back to its row at the line
    CHECK(view(*e).clip_pat[0] == 1);
    play_bars(r, 1.0);
    CHECK(view(*e).clip_pat[0] == kClipOwn);
    e->command(cmd(Cmd::ClipLaunch, 0, 0, 0, 2, 0));         // queued, then let go before the line: dropped
    CHECK(view(*e).clip_queued[0] == 2);
    e->command(cmd(Cmd::ClipLaunch, 0, 0, 0, -3, 0));
    CHECK(view(*e).clip_queued[0] == kClipOwn);
    play_bars(r, 1.0);
    CHECK(view(*e).clip_pat[0] == kClipOwn);
    e->command(cmd(Cmd::ClipLaunch, 0, 0, 0, 1, 1));         // from another clip: back goes to that one
    e->command(cmd(Cmd::ClipLaunch, 0, 0, 0, 2, 1));
    e->command(cmd(Cmd::ClipLaunch, 0, 0, 0, -3, 1));
    CHECK(view(*e).clip_pat[0] == 1);
    delete e;
}

// CL11: a follow action waits while the track's take is recording, and goes on when the take ends.
void test_follow_waits_for_the_take() {
    Engine* e = rig();
    follow(*e, 0, kFollowNext, 0);                           // A1 -> A2 after one bar
    Run r;
    start(r, e);
    e->command(cmd(Cmd::RecordArm, 0, 0, 0, 1, 0));
    play_bars(r, 2.5);
    CHECK(view(*e).clip_pat[0] == kClipOwn);                 // still A1's clip
    e->command(cmd(Cmd::RecordArm, 0, 0, 0, 0, 0));
    play_bars(r, 1.2);
    CHECK(view(*e).clip_pat[0] != kClipOwn);                 // the action fires once the take is over
    delete e;
}

void test_noalloc_view() {
    Engine* e = rig();
    follow(*e, 0, kFollowNext, 0);
    Run r;
    start(r, e);
    g_allocs = 0;
    e->command(cmd(Cmd::ClipLaunch, 0, 0, 0, 2, 0));
    play_bars(r, 3.0);   // play_bars forbids allocation around its blocks
    CHECK(g_allocs == 0);
    delete e;
}

}  // namespace

int main() {
    test_pure_functions();
    test_launch_at_the_line();
    test_launch_now_and_cancel();
    test_pattern_launch_brings_tracks_home();
    test_follow_next_chain();
    test_follow_after_n_bars_and_countdown();
    test_follow_stop_and_random();
    test_stop_launch();
    test_launch_while_stopped_and_stop();
    test_other_kit_refused();
    test_undo_and_clear_copy();
    test_file_round_trip();
    test_edits_address_the_clip();
    test_record_into_the_clip();
    test_mutate_refused_off_the_row();
    test_clip_copy_and_clear();
    test_copy_under_pressure();
    test_gate_release();
    test_follow_waits_for_the_take();
    test_noalloc_view();
    return finish("test_engine_clips");
}
