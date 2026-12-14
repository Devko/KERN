// Song automation (backlog SQ14; docs/concept/27-song-automation.md): knob lines over the chain.
// The data (sorted points, interpolation, reduction of a recorded move, the chain's edits), the
// playing of a line across a slot and its slots, the hand taking a line and BACK TO SONG giving it
// back, AUTO REC (a move becomes a line, one undo step), the lines in the file, and the audio
// thread allocating nothing.
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <new>
#include <vector>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif

#include "core/projfile.hpp"
#include "core/songauto.hpp"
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
const EngineView& view(Engine& e) {
    e.build_view(*g_view);
    return *g_view;
}
void song(Engine& e, int op, int a, int b = 0, float f = 0.0f) { e.command(cmd(Cmd::Song, 0, 0, op, a, b, f)); }
const int kFilter = lane_of_master(kMFilter);
const int kFilterParam = kMFilter;

float heard(Engine& e) { return view(e).master[kFilterParam].value; }

// A chain of `slots` one-bar slots: the whole bar is one slot's whole play.
Engine* chain_rig(int slots = 2) {
    Engine* e = make_engine(false);
    for (int i = 0; i < slots; i++) e->command(cmd(Cmd::ChainAppend, 0, 0, 0, 0));
    e->command(cmd(Cmd::ChainEnable, 0, 0, 0, 1));
    run_blocks(*e, 1);
    return e;
}

void point(Engine& e, int target, int slot, int pos, float v) {
    song(e, kSongAutoPoint, target, slot * kAutoPos + pos, v);
}

// The heard value block by block while the chain plays `bars` bars: (bar, value).
std::vector<std::pair<uint32_t, float>> trace(Engine& e, int bars) {
    std::vector<std::pair<uint32_t, float>> out;
    const uint32_t b0 = e.bar();
    out.reserve(4000);
    for (int guard = 0; guard < 4000 * bars && e.bar() < b0 + uint32_t(bars); guard++) {
        g_forbid = true;
        run_blocks(e, 1);
        g_forbid = false;
        out.emplace_back(e.bar(), heard(e));
    }
    return out;
}

void test_data() {
    SongAuto a{};
    AutoLane* l = auto_take(a, kFilter);
    CHECK(l != nullptr && auto_find(a, kFilter) == l && auto_take(a, kFilter) == l);
    CHECK(auto_take(a, kAutoTargets) == nullptr && auto_take(a, -1) == nullptr);
    float v;
    CHECK(!auto_value(*l, 100, &v));   // no points
    CHECK(auto_put(*l, auto_key(1, 100), 255) && auto_put(*l, auto_key(0, 4000), 0) && auto_put(*l, auto_key(1, 100), 128));
    CHECK(l->n == 2 && l->pt[0].slot == 0 && l->pt[1].slot == 1 && l->pt[1].v == 128 && auto_valid(a));
    CHECK(!auto_value(*l, auto_key(0, 3999), &v));   // before the first point: the knob's
    CHECK(auto_value(*l, auto_key(0, 4000), &v) && v == 0.0f);
    const uint32_t mid = (auto_key(0, 4000) + auto_key(1, 100)) / 2;
    CHECK(auto_value(*l, mid, &v) && std::fabs(v - 0.25f) < 0.01f);   // linear: (0 + 128/255) / 2
    CHECK(auto_value(*l, auto_key(5, 0), &v) && std::fabs(v - 128.0f / 255.0f) < 1e-5f);   // the last value held
    CHECK(auto_targets(a) == 1u << kFilter);
    CHECK(auto_remove(*l, auto_key(1, 100)) && !auto_remove(*l, auto_key(1, 100)) && l->n == 1);
    // Full lane.
    for (int i = 0; i < kAutoPoints + 4; i++) auto_put(*l, auto_key(i % 60, 1 + i), uint8_t(i));
    CHECK(l->n == kAutoPoints && !auto_put(*l, auto_key(63, 4000), 1) && auto_valid(a));
    CHECK(auto_erase(*l, 0, auto_key(63, 4095)) == kAutoPoints && l->n == 0);
    auto_trim(a);
    CHECK(auto_find(a, kFilter) == nullptr);
    // Eight lanes, a ninth is refused.
    for (int t = 0; t < kAutoLanes; t++) CHECK(auto_take(a, t) != nullptr);
    CHECK(auto_take(a, 9) == nullptr);
}

void test_record_reduction() {
    AutoLane l{};
    l.target1 = 1;
    // A straight ramp of 100 samples is two points.
    std::vector<AutoPoint> s;
    for (int i = 0; i < 100; i++) s.push_back(AutoPoint{0, uint8_t(i * 2), uint16_t(i * 40)});
    CHECK(auto_record(l, s.data(), int(s.size()), 3) && l.n == 2 && l.pt[0].v == 0 && l.pt[1].v == 198);
    // A corner is kept.
    s.clear();
    for (int i = 0; i < 100; i++) s.push_back(AutoPoint{0, uint8_t(i < 50 ? i * 4 : 200 - (i - 50) * 4), uint16_t(i * 40)});
    AutoLane m{};
    m.target1 = 1;
    CHECK(auto_record(m, s.data(), int(s.size()), 3) && m.n == 3 && m.pt[1].pos == 50 * 40);
    // A new move replaces the points over its time and leaves the others.
    AutoLane k{};
    k.target1 = 1;
    auto_put(k, auto_key(0, 0), 10);
    auto_put(k, auto_key(0, 2000), 99);
    auto_put(k, auto_key(2, 0), 50);
    std::vector<AutoPoint> r = {{1, 0, 0}, {1, 100, 1000}, {1, 200, 2000}};
    CHECK(auto_record(k, r.data(), 3, 3));
    CHECK(k.n == 5 && k.pt[0].v == 10 && k.pt[1].v == 99 && k.pt[2].slot == 1 && k.pt[4].slot == 2 && auto_valid(SongAuto{}) );
    // A wiggle longer than the lane: the tolerance grows until it fits, the ends stay.
    AutoLane w{};
    w.target1 = 1;
    s.clear();
    for (int i = 0; i < 200; i++) s.push_back(AutoPoint{uint8_t(i / 50), uint8_t(i % 2 ? 200 : 20), uint16_t((i % 50) * 80)});
    CHECK(auto_record(w, s.data(), int(s.size()), 3) && w.n <= kAutoPoints && w.n >= 2);
    CHECK(auto_key(w.pt[0]) == auto_key(s.front()) && auto_key(w.pt[w.n - 1]) == auto_key(s.back()));
    // The chain's edits.
    SongAuto a{};
    AutoLane* f = auto_take(a, 3);
    auto_put(*f, auto_key(0, 0), 1);
    auto_put(*f, auto_key(2, 10), 2);
    auto_put(*f, auto_key(3, 0), 3);
    auto_slot_removed(a, 2);
    CHECK(f->n == 2 && f->pt[1].slot == 2 && f->pt[1].v == 3 && auto_valid(a));
    auto_drop_from(a, 0);
    CHECK(auto_find(a, 3) == nullptr && auto_targets(a) == 0);
}

// The screen's drag of a point (SQ14a): one command moves it, one UNDO puts it back.
void test_move_one_step() {
    Engine* e = chain_rig(2);
    const Project& p = e->project();
    point(*e, kFilter, 0, 0, 0.2f);
    point(*e, kFilter, 0, 2048, 0.4f);
    point(*e, kFilter, 1, 0, 0.6f);
    CHECK(p.song_auto.lane[0].n == 3);
    e->command(cmd(Cmd::Song, kFilter, 0 /* slot */, kSongAutoMove, 2048, int(1 * kAutoPos + 1024), 0.9f));
    const AutoLane& l = p.song_auto.lane[0];
    CHECK(l.n == 3 && l.pt[0].slot == 0 && l.pt[0].pos == 0 && l.pt[1].slot == 1 && l.pt[1].pos == 0 && l.pt[2].slot == 1 && l.pt[2].pos == 1024);
    CHECK(l.pt[2].v == uint8_t(0.9f * 255.f + .5f));
    e->command(cmd(Cmd::Undo));
    CHECK(l.n == 3 && l.pt[1].slot == 0 && l.pt[1].pos == 2048 && l.pt[2].slot == 1 && l.pt[2].pos == 0);   // one UNDO: all back
    delete e;
}

void test_play_and_hand() {
    Engine* e = chain_rig(2);
    const Project& p = e->project();
    // Slot 1: filter from 0 to 1 over the slot. Slot 2: a point at its start, a drop at its end.
    point(*e, kFilter, 0, 0, 0.0f);
    point(*e, kFilter, 0, kAutoPos - 1, 1.0f);
    point(*e, kFilter, 1, 0, 0.8f);
    point(*e, kFilter, 1, kAutoPos - 1, 0.2f);
    CHECK(p.song_auto.lane[0].n == 4 && (view(*e).auto_mask[kFilter / 8] >> (kFilter % 8) & 1));
    // The view (v50) carries the line for the screen: target + 1, its points in order.
    CHECK(view(*e).auto_target[0] == kFilter + 1 && view(*e).auto_n[0] == 4);
    CHECK(view(*e).auto_pt[0][0].slot == 0 && view(*e).auto_pt[0][0].pos == 0 && view(*e).auto_pt[0][0].v == 0);
    CHECK(view(*e).auto_pt[0][1].pos == kAutoPos - 1 && view(*e).auto_pt[0][1].v == 255);
    CHECK(view(*e).auto_pt[0][2].slot == 1 && view(*e).auto_target[1] == 0 && view(*e).auto_n[1] == 0);
    const float knob = heard(*e);
    run_blocks(*e, 8);
    CHECK(std::fabs(heard(*e) - knob) < 1e-6f);   // stopped: the knob
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 1);
    const auto t = trace(*e, 1);   // slot 1's bar
    CHECK(t.size() > 20);
    // The last block already belongs to the next bar's slot.
    bool up = true;
    for (size_t i = 1; i + 1 < t.size(); i++) up = up && t[i].second >= t[i - 1].second - 1e-4f;
    CHECK(up && t.front().second < 0.15f && t[t.size() - 2].second > 0.95f);
    CHECK(std::fabs(t[t.size() / 2].second - 0.5f) < 0.1f);
    CHECK(std::fabs(t.back().second - 0.8f) < 0.05f);   // slot 2 starts at its first point
    const auto u = trace(*e, 1);   // slot 2's: down from 0.8 to 0.2
    CHECK(u.front().second > 0.6f && u[u.size() - 2].second < 0.25f && u.front().second > u[u.size() - 2].second);
    // The loop: slot 1 again; the hand takes the knob in the middle of the line.
    trace(*e, 1);
    for (int i = 0; i < 100; i++) run_blocks(*e, 1);   // to about the middle of the bar
    const float mid = heard(*e);
    e->command(cmd(Cmd::MasterNudge, 0, 0, kFilterParam, 0, 0, 0.1f));
    run_blocks(*e, 1);
    CHECK(std::fabs(heard(*e) - (mid + 0.1f)) < 0.06f);   // from where the line was, plus the nudge
    const float held = heard(*e);
    for (int i = 0; i < 50; i++) run_blocks(*e, 1);
    CHECK(std::fabs(heard(*e) - held) < 1e-6f);   // the line does not take it back
    song(*e, kSongBack, 1, 1);
    run_blocks(*e, 2);
    for (int i = 0; i < 30; i++) run_blocks(*e, 1);
    CHECK(std::fabs(heard(*e) - held) > 0.01f);   // the song's again
    // Chain off: the knob's value again, whatever the line.
    e->command(cmd(Cmd::ChainEnable, 0, 0, 0, 0));
    run_blocks(*e, 2);
    CHECK(std::fabs(heard(*e) - e->project().master[kFilterParam]) < 1e-6f);
    delete e;
}

// A knob moved with the transport stopped is a plain move: no hold, from its own value.
void test_stopped_knob_is_plain() {
    Engine* e = chain_rig(1);
    point(*e, kFilter, 0, 0, 0.9f);
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 6);
    CHECK(std::fabs(heard(*e) - 0.9f) < 0.01f);
    e->command(cmd(Cmd::Stop));
    run_blocks(*e, 4);
    const float knob = e->project().master[kFilterParam];
    e->command(cmd(Cmd::MasterNudge, 0, 0, kFilterParam, 0, 0, 0.05f));
    run_blocks(*e, 1);
    CHECK(std::fabs(e->project().master[kFilterParam] - (knob + 0.05f)) < 1e-5f);
    CHECK(view(*e).hand_set == 0);
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 6);
    CHECK(std::fabs(heard(*e) - 0.9f) < 0.01f);   // the line plays: nothing was held
    delete e;
}

void test_pattern_lane_wins_and_stop() {
    Engine* e = chain_rig(1);
    point(*e, kFilter, 0, 0, 0.9f);
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 4);
    CHECK(std::fabs(heard(*e) - 0.9f) < 0.01f);
    e->command(cmd(Cmd::Stop));
    run_blocks(*e, 4);
    CHECK(std::fabs(heard(*e) - 0.9f) > 0.05f);
    delete e;
}

void test_auto_rec_and_undo() {
    Engine* e = chain_rig(2);
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 2);
    song(*e, kSongAutoRec, 1);
    run_blocks(*e, 1);
    CHECK(view(*e).song_flags & kSongFlagAutoArmed);
    // A sweep up over most of slot 1: the Q-Link held, 0.02 a few blocks.
    e->command(cmd(Cmd::LaneTouch, 0, 0, 0, kFilter, 1));
    for (int i = 0; i < 200; i++) {
        if (i % 4 == 0) e->command(cmd(Cmd::MasterNudge, 0, 0, kFilterParam, 0, 0, 0.012f));
        run_blocks(*e, 1);
    }
    CHECK(view(*e).song_flags & kSongFlagAutoRec);
    CHECK(heard(*e) > e->project().master[kFilterParam] + 0.1f);   // heard while made; the knob itself stays
    e->command(cmd(Cmd::LaneTouch, 0, 0, 0, kFilter, 0));
    run_blocks(*e, 2);
    const AutoLane* l = auto_find(e->project().song_auto, kFilter);
    CHECK(l != nullptr && l->n >= 2 && l->n <= 12);
    CHECK(!(view(*e).song_flags & kSongFlagAutoRec));
    if (l) {
        bool up = true;
        for (int i = 1; i < l->n; i++) up = up && l->pt[i].v >= l->pt[i - 1].v;
        CHECK(up && l->pt[l->n - 1].v > l->pt[0].v + 40);
    }
    // One undo step takes the whole move back, redo puts it again.
    const uint8_t n = l ? l->n : 0;
    e->command(cmd(Cmd::Undo));
    run_blocks(*e, 1);
    CHECK(auto_find(e->project().song_auto, kFilter) == nullptr);
    e->command(cmd(Cmd::Redo));
    run_blocks(*e, 1);
    CHECK(auto_find(e->project().song_auto, kFilter) != nullptr && auto_find(e->project().song_auto, kFilter)->n == n);
    song(*e, kSongAutoRec, 0);
    run_blocks(*e, 1);
    CHECK(!(view(*e).song_flags & kSongFlagAutoArmed));
    delete e;
}

void test_commands_and_chain_edits() {
    Engine* e = chain_rig(3);
    Project& p = const_cast<Project&>(e->project());
    point(*e, kFilter, 0, 0, 0.1f);
    point(*e, kFilter, 1, 0, 0.5f);
    point(*e, kFilter, 2, 0, 0.9f);
    CHECK(p.song_auto.lane[0].n == 3);
    // Remove the point nearest to a key.
    song(*e, kSongAutoRemove, kFilter, kAutoPos + 30);
    CHECK(p.song_auto.lane[0].n == 2 && p.song_auto.lane[0].pt[1].slot == 2);
    e->command(cmd(Cmd::Undo));
    CHECK(p.song_auto.lane[0].n == 3);
    // Deleting slot 2 takes its point, moves slot 3's down; undo gives them back.
    e->command(cmd(Cmd::ChainDelete, 0, 0, 0, 1));
    CHECK(p.chain_len == 2 && p.song_auto.lane[0].n == 2 && p.song_auto.lane[0].pt[1].slot == 1 && p.song_auto.lane[0].pt[1].v == 230);
    e->command(cmd(Cmd::Undo));
    CHECK(p.chain_len == 3 && p.song_auto.lane[0].n == 3 && p.song_auto.lane[0].pt[1].slot == 1 && p.song_auto.lane[0].pt[2].slot == 2);
    // Clearing a slot's points, then the line.
    song(*e, kSongAutoClear, kFilter, 1);
    CHECK(p.song_auto.lane[0].n == 2);
    song(*e, kSongAutoClear, -1, -1);
    CHECK(auto_targets(p.song_auto) == 0 && auto_valid(p.song_auto));
    e->command(cmd(Cmd::Undo));
    CHECK(auto_targets(p.song_auto) == 1u << kFilter && p.song_auto.lane[0].n == 2);
    // The chain cleared: no lines left.
    e->command(cmd(Cmd::ChainClear));
    CHECK(auto_targets(p.song_auto) == 0);
    delete e;
}

void test_file() {
    Engine* e = chain_rig(2);
    point(*e, kFilter, 0, 5, 0.25f);
    point(*e, kFilter, 1, 4000, 0.75f);
    point(*e, kLaneMacro0 + 2, 1, 0, 1.0f);
    static uint8_t buf[kProjectFileMax];
    const size_t n = project_bytes(e->project(), buf);
    CHECK(n > 0);
    Project* q = new Project;
    CHECK(project_read(*q, buf, n));
    CHECK(auto_valid(q->song_auto) && auto_targets(q->song_auto) == ((1u << kFilter) | (1u << (kLaneMacro0 + 2))));
    const AutoLane* l = auto_find(q->song_auto, kFilter);
    CHECK(l && l->n == 2 && l->pt[0].pos == 5 && l->pt[1].slot == 1 && l->pt[1].pos == 4000 && l->pt[1].v == lock_byte(0.75f));
    delete q;
    // No lines: no chunk, so a file from before reads as it did.
    Engine* f = chain_rig(1);
    static uint8_t buf2[kProjectFileMax];
    const size_t n2 = project_bytes(f->project(), buf2);
    CHECK(n2 + 8 < n);
    delete f;
    delete e;
}

}  // namespace

int main() {
    test_data();
    test_record_reduction();
    test_move_one_step();
    test_play_and_hand();
    test_stopped_knob_is_plain();
    test_pattern_lane_wins_and_stop();
    test_auto_rec_and_undo();
    test_commands_and_chain_edits();
    test_file();
    CHECK(g_allocs == 0);
    return finish("test_engine_songauto");
}
