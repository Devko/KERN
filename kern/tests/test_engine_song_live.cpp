// Performing a song (workflow review WM3-WM5; docs/concept/21-kits-and-sections.md §5).
// WM3: a field the hand moves while the chain plays (a mute, a quantized mute, the crossfader,
// ENERGY ...) stays the hand's: later sections leave it alone, BACK TO SONG gives it back at the
// line, PLAY from the top and RESET PERFORM give back theirs; a move made stopped is set-up. A
// section's RAMP glides MORPH and ENERGY over the slot, and stops where the hand takes over.
// WM4: HOLD repeats the playing slot without counting its REPEAT; NEXT lands the next slot at the
// launch line (again: cancelled). WM5: ARR REC writes the chain by playing; STOP ends the take;
// UNDO takes it back whole. Nothing allocates on the audio thread.
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <new>
#include <vector>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif

#include "core/projfile.hpp"
#include "core/song.hpp"
#include "core/params.hpp"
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

void set(Engine& e, int slot, SectionField f, int v) { e.command(cmd(Cmd::SectionSet, 0, 0, int(f), slot, v)); }
void song(Engine& e, int op, int a, int b = 0) { e.command(cmd(Cmd::Song, 0, 0, op, a, b)); }

// Runs until the bar changes; returns the pattern that plays in the new bar.
int next_bar(Engine& e) {
    const uint32_t bar = e.bar();
    g_forbid = true;
    for (int guard = 0; guard < 4000 && e.bar() == bar; guard++) run_blocks(e, 1);
    g_forbid = false;
    return e.pattern();
}

std::vector<int> play_bars(Engine& e, int bars) {
    std::vector<int> seq;
    seq.reserve(size_t(bars));
    for (int i = 0; i < bars; i++) seq.push_back(next_bar(e));
    return seq;
}

// A chain of A1, A2, A3 (empty project: each pattern one bar).
Engine* chain_rig(int slots = 3) {
    Engine* e = make_engine(false);
    for (int i = 0; i < slots; i++) e->command(cmd(Cmd::ChainAppend, 0, 0, 0, i));
    e->command(cmd(Cmd::ChainEnable, 0, 0, 0, 1));
    run_blocks(*e, 1);
    return e;
}

void test_hand_mutes_win() {
    Engine* e = chain_rig();
    const Project& p = e->project();
    // Every slot sets the mutes: nothing muted.
    set(*e, 0, SectionField::Mutes, 1);
    set(*e, 1, SectionField::Mutes, 1);
    set(*e, 2, SectionField::Mutes, 1);
    e->command(cmd(Cmd::SetMute, 3, 0, 0, 1));   // set-up, stopped: not the hand's
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 4);
    CHECK(view(*e).hand_set == 0);
    // Playing slot 1: the hand mutes track 2, and queues track 3's mute for the line.
    e->command(cmd(Cmd::SetMute, 1, 0, 0, 1));
    e->command(cmd(Cmd::QueueMute, 2, 0, 0, 1, 2));   // at the bar
    run_blocks(*e, 1);
    const EngineView& v = view(*e);
    CHECK((v.hand_set & kSecMutes) && v.hand_mutes == 0x6);
    g_allocs = 0;
    CHECK(next_bar(*e) == 1);   // slot 2's MUTES: track 4 unmuted, tracks 2 and 3 the hand's
    CHECK(g_allocs == 0);
    CHECK(p.tracks[1].mute && p.tracks[2].mute && !p.tracks[3].mute);
    CHECK(next_bar(*e) == 2);
    CHECK(p.tracks[1].mute && p.tracks[2].mute);
    // BACK TO SONG at the line (1 bar): the playing slot's mutes apply again.
    song(*e, kSongBack, 1);
    run_blocks(*e, 1);
    CHECK(view(*e).song_flags & kSongFlagBack);
    CHECK(p.tracks[1].mute);   // not before the line
    next_bar(*e);
    run_blocks(*e, 1);
    CHECK(!p.tracks[1].mute && !p.tracks[2].mute && view(*e).hand_set == 0 && view(*e).hand_mutes == 0);
    CHECK(!(view(*e).song_flags & kSongFlagBack));
    delete e;
}

void test_hand_morph_energy_tempo() {
    Engine* e = chain_rig();
    set(*e, 1, SectionField::Morph, 100);
    set(*e, 1, SectionField::Energy, 30);
    set(*e, 1, SectionField::Tempo, 140);
    set(*e, 2, SectionField::Morph, 0);
    set(*e, 2, SectionField::Energy, -20);
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 4);
    // The crossfader (b = 1: the physical fader) and ENERGY by hand while slot 1 plays.
    e->command(cmd(Cmd::Crossfader, 0, 0, 0, 0, 1, 0.25f));
    e->command(cmd(Cmd::Energy, 0, 0, 0, 0, 10));
    run_blocks(*e, 1);
    CHECK((view(*e).hand_set & (kSecMorph | kSecEnergy)) == (kSecMorph | kSecEnergy));
    CHECK(next_bar(*e) == 1);
    CHECK(std::fabs(e->crossfader() - 0.25f) < 1e-6f && view(*e).energy == 10);
    CHECK(e->tempo() == 140.0f);   // the tempo the hand left to the song
    // RESET PERFORM gives ENERGY back: slot 3 sets it again, MORPH stays the hand's.
    e->command(cmd(Cmd::PerformReset, 0, 0, 1, 1));
    run_blocks(*e, 1);
    CHECK(view(*e).energy == 0 && !(view(*e).hand_set & kSecEnergy) && (view(*e).hand_set & kSecMorph));
    CHECK(next_bar(*e) == 2);
    CHECK(view(*e).energy == -20 && std::fabs(e->crossfader() - 0.25f) < 1e-6f);
    // PLAY from the top: the song as written (slot 1 sets nothing, slot 2 morph 100 %).
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 1);
    CHECK(view(*e).hand_set == 0);
    CHECK(next_bar(*e) == 1);
    CHECK(std::fabs(e->crossfader() - 1.0f) < 1e-6f && view(*e).energy == 30);
    delete e;
}

void test_ramp() {
    Engine* e = chain_rig(2);
    // Slot 2: ENERGY +40 and MORPH 100 % over its 2 plays (2 bars), from slot 1's 0 / 0 %.
    set(*e, 1, SectionField::Repeats, 2);
    set(*e, 1, SectionField::Energy, 40);
    set(*e, 1, SectionField::Morph, 100);
    set(*e, 1, SectionField::Ramp, 1);
    run_blocks(*e, 1);
    CHECK(e->project().section[1].ramp == 1);
    e->command(cmd(Cmd::PlayFromTop));
    CHECK(next_bar(*e) == 1);
    run_blocks(*e, 2);
    CHECK(view(*e).energy <= 2 && e->crossfader() < 0.03f);   // the slot's first step: where it was
    CHECK(view(*e).song_flags & kSongFlagRamp);
    next_bar(*e);   // half way
    run_blocks(*e, 2);
    CHECK(std::abs(view(*e).energy - 20) <= 2 && std::fabs(e->crossfader() - 0.5f) < 0.04f);
    // The hand takes ENERGY: its ramp stops there, MORPH's goes on.
    e->command(cmd(Cmd::Energy, 0, 0, 0, 0, 5));
    run_blocks(*e, 1);
    const uint32_t bar = e->bar();
    for (int guard = 0; guard < 4000 && e->bar() == bar; guard++) run_blocks(*e, 1);   // slot 1 again
    CHECK(e->pattern() == 0 && view(*e).energy == 5 && e->crossfader() > 0.95f);
    CHECK(!(view(*e).song_flags & kSongFlagRamp));
    // A ramp survives the file; an old reader's chain lands (SRMP is skipped).
    uint8_t* buf = new uint8_t[kProjectFileMax];
    const size_t n = project_bytes(e->project(), buf);
    Project* q = new Project;
    CHECK(project_read(*q, buf, n) && q->section[1].ramp == 1 && q->section[0].ramp == 0);
    delete q;
    delete[] buf;
    delete e;
}

void test_hold() {
    Engine* e = chain_rig();
    set(*e, 1, SectionField::Repeats, 2);
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 4);
    CHECK(next_bar(*e) == 1);   // slot 2, play 1 of 2
    song(*e, kSongHold, 2);
    run_blocks(*e, 1);
    CHECK(view(*e).song_flags & kSongFlagHold);
    CHECK(play_bars(*e, 4) == (std::vector<int>{1, 1, 1, 1}));
    CHECK(view(*e).chain_rep_left == 1);   // HOLD did not count
    song(*e, kSongHold, 2);
    run_blocks(*e, 1);
    CHECK(play_bars(*e, 3) == (std::vector<int>{1, 2, 0}));   // its second play, then on
    // The chain off: HOLD does nothing.
    e->command(cmd(Cmd::ChainEnable, 0, 0, 0, 0));
    song(*e, kSongHold, 1);
    run_blocks(*e, 1);
    CHECK(!(view(*e).song_flags & kSongFlagHold));
    delete e;
}

void test_next() {
    Engine* e = chain_rig();
    set(*e, 0, SectionField::Repeats, 4);
    e->command(cmd(Cmd::SetLaunchQuantize, 0, 0, 0, 5));   // 1/4
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 30);   // inside the first beat
    song(*e, kSongHold, 1);
    song(*e, kSongNext, 2);
    run_blocks(*e, 1);
    CHECK(view(*e).song_flags & kSongFlagNext);
    for (int guard = 0; guard < 4000 && e->pattern() == 0; guard++) run_blocks(*e, 1);
    CHECK(e->pattern() == 1 && e->bar() == 0);   // the beat line, mid-bar
    CHECK(view(*e).chain_pos == 1 && !(view(*e).song_flags & (kSongFlagHold | kSongFlagNext)));
    // Again while it waits: cancelled.
    song(*e, kSongNext, 2);
    song(*e, kSongNext, 2);
    run_blocks(*e, 1);
    CHECK(!(view(*e).song_flags & kSongFlagNext) && view(*e).queued_pattern == 255);
    // SHIFT: now.
    song(*e, kSongNext, 2, 1);
    run_blocks(*e, 1);
    CHECK(e->pattern() == 2 && view(*e).chain_pos == 2);
    delete e;
}

void test_arr_rec() {
    Engine* e = chain_rig(2);   // an old chain: A1, A2, taken back by UNDO
    const Project& p = e->project();
    set(*e, 1, SectionField::Energy, 9);
    run_blocks(*e, 1);
    const int depth = e->undo_depth();
    song(*e, kSongArrRec, 2);
    run_blocks(*e, 1);
    CHECK(view(*e).song_flags & kSongFlagArmed);
    e->command(cmd(Cmd::ChainEnable, 0, 0, 0, 0));   // (on, PLAY from the top would start at its slot 1)
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, 4));   // A5
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 2);
    CHECK((view(*e).song_flags & kSongFlagTaking) && p.chain_len == 1 && !p.chain_on);
    next_bar(*e);   // A5 twice
    e->command(cmd(Cmd::QueuePattern, 0, 0, 0, 6));   // A7 at the bar, track 3 muted with it
    e->command(cmd(Cmd::SetMute, 2, 0, 0, 1));
    run_blocks(*e, 1);
    CHECK(next_bar(*e) == 6);
    next_bar(*e);   // A7 twice
    e->command(cmd(Cmd::SetMute, 2, 0, 0, 0));   // the same pattern, another state: a new slot
    run_blocks(*e, 1);
    next_bar(*e);
    run_blocks(*e, 1);
    e->command(cmd(Cmd::Stop));
    run_blocks(*e, 1);
    CHECK(!(view(*e).song_flags & (kSongFlagArmed | kSongFlagTaking)));
    CHECK(p.chain_on && p.chain_len == 3);
    CHECK(p.chain[0] == 4 && p.chain[1] == 6 && p.chain[2] == 6);
    CHECK(section_repeats(p.section[0]) == 2 && section_repeats(p.section[1]) == 2 && section_repeats(p.section[2]) == 1);
    // Only the mutes changed: the rest is KEEP.
    CHECK(p.section[0].set == kSecMutes && p.section[1].set == kSecMutes && p.section[2].set == kSecMutes);
    CHECK(p.section[0].mutes == 0 && p.section[1].mutes == 0x4 && p.section[2].mutes == 0);
    CHECK(e->undo_depth() == depth + 1);
    // It plays back.
    e->command(cmd(Cmd::PlayFromTop));
    CHECK(play_bars(*e, 5) == (std::vector<int>{4, 6, 6, 6, 4}));
    e->command(cmd(Cmd::Stop));
    e->command(cmd(Cmd::Undo));
    run_blocks(*e, 1);
    CHECK(p.chain_len == 2 && p.chain[0] == 0 && p.chain[1] == 1 && p.section[1].energy == 9 && p.section[0].set == 0);
    delete e;
}

}  // namespace

// The chain's END (Cmd::ChainEnable param 1): LOOP wraps, LAST keeps the last slot's pattern,
// STOP stops the transport past the last slot with slot 1 ready; saved in CHAN.
void end(Engine& e, int v) { e.command(cmd(Cmd::ChainEnable, 0, 0, 1, v)); }

void test_chain_end() {
    Engine* e = chain_rig();
    CHECK(view(*e).chain_end == kChainEndLoop);
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 1);
    CHECK(play_bars(*e, 4) == (std::vector<int>{1, 2, 0, 1}));
    delete e;

    e = chain_rig();
    end(*e, kChainEndLast);
    set(*e, 2, SectionField::Repeats, 2);
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 1);
    CHECK(view(*e).chain_end == kChainEndLast);
    CHECK(play_bars(*e, 6) == (std::vector<int>{1, 2, 2, 2, 2, 2}));
    CHECK(view(*e).chain_pos == 2 && view(*e).chain_next == 2);
    delete e;

    e = chain_rig();
    end(*e, 3);   // the next END: LOOP -> LAST
    end(*e, 3);   // LAST -> STOP
    CHECK(e->project().chain_end == kChainEndStop);
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 1);
    CHECK(play_bars(*e, 2) == (std::vector<int>{1, 2}));
    for (int guard = 0; guard < 4000 && e->playing(); guard++) run_blocks(*e, 1);
    CHECK(!e->playing() && e->pattern() == 0 && view(*e).chain_pos == 0);
    e->command(cmd(Cmd::Play));   // PLAY: the song again from slot 1
    run_blocks(*e, 1);
    CHECK(e->playing() && e->pattern() == 0);
    CHECK(play_bars(*e, 2) == (std::vector<int>{1, 2}));
    // A jump to slot 1 from the last slot is the hand's: no stop.
    for (int guard = 0; guard < 4000 && e->pattern() != 2; guard++) run_blocks(*e, 1);
    e->command(cmd(Cmd::ChainJump, 0, 0, 0, 0, 0));
    run_blocks(*e, 1);
    CHECK(next_bar(*e) == 0 && e->playing());

    // Saved: the END rides at the end of CHAN; LOOP writes what older builds wrote.
    static uint8_t buf[kProjectFileMax];
    Project* a = new Project(e->project());
    Project* b = new Project;
    size_t n = project_write(*a, buf, kProjectFileMax);
    CHECK(n > 0 && project_read(*b, buf, n) && b->chain_end == kChainEndStop && b->chain_len == 3);
    a->chain_end = kChainEndLoop;
    const size_t n2 = project_write(*a, buf, kProjectFileMax);
    CHECK(n2 + 1 == n && project_read(*b, buf, n2) && b->chain_end == kChainEndLoop);
    delete a;
    delete b;
    delete e;
}

void test_stage() {
    Engine& e = *make_engine(false);
    auto stage = [&](int op, int a = 0, int b = 0) { e.command(cmd(Cmd::Stage, 0, 0, op, a, b)); };
    const float original = e.project().tracks[0].params[kPVolume];
    auto xy = [&](int op, int a) { e.command(cmd(Cmd::XyLayout, 0, 0, op, a, 1)); };
    xy(0, 1);
    xy(1, 1);
    stage(kStageStore);
    CHECK(view(e).stage_mask == 0 && view(e).xy_learning == 1);
    xy(1, 3);
    stage(kStageStore);
    CHECK(view(e).stage_mask == 1);
    xy(0, 2);
    xy(1, 2);
    stage(kStageRecall);
    CHECK(view(e).xy_learning == 2 && view(e).xy_slot == 2 && !view(e).stage_ramping);
    xy(1, 3);
    stage(kStageLevel, 0, -20);
    stage(kStageEnergy, 0, 16);
    CHECK(e.project().tracks[0].params[kPVolume] == original && view(e).energy == 0);
    e.command(cmd(Cmd::Play));
    run_blocks(e, 8);
    stage(kStageLaunch, 0, 1);
    CHECK(e.pattern() == 0 && view(e).stage_pending == 1);
    CHECK(next_bar(e) == 1);
    run_blocks(e, 300);
    CHECK(view(e).xy_slot == 1);
    CHECK(view(e).stage_ramping && view(e).energy > 0 && view(e).energy < 16);
    e.command(cmd(Cmd::SetLevel, 0, 0, 0, 0, 0, .12f));
    e.command(cmd(Cmd::SetPan, 0, 0, 0, 0, 0, .36f));
    e.command(cmd(Cmd::MasterNudge, 0, 0, kMFilter, 0, 1, .79f));
    run_blocks(e, 1400);
    CHECK(std::fabs(e.project().tracks[0].params[kPVolume] - .12f) < .001f);
    CHECK(std::fabs(e.project().tracks[0].params[kPPan] - .36f) < .001f);
    CHECK(std::fabs(e.project().master[kMFilter] - .79f) < .001f);
    CHECK(!view(e).stage_ramping);
    CHECK(e.project().tracks[0].params[kPVolume] < original && view(e).energy == 16);
    stage(kStageVariation);
    e.command(cmd(Cmd::Fill, 0, 0, 0, 1));
    CHECK(view(e).stage_fill && view(e).fill);
    e.command(cmd(Cmd::Fill));
    CHECK(!view(e).stage_fill && !view(e).fill && view(e).energy == 16);
    stage(kStageTouchFill, 1);
    CHECK(view(e).stage_fill && view(e).fill);
    e.command(cmd(Cmd::Fill, 0, 0, 0, 1));
    stage(kStageTouchFill, 0);
    CHECK(view(e).fill);   // a hardware hold outlives the screen finger
    e.command(cmd(Cmd::Fill));
    stage(kStageLaunch, 0, 2);
    stage(kStageCancel);
    CHECK(!view(e).stage_pending && next_bar(e) == 1);
    stage(kStageLaunch, 0, 2);
    stage(kStageTouchFill, 1);
    e.command(cmd(Cmd::Stop));
    CHECK(!view(e).stage_fill);
    CHECK(!view(e).stage_pending && view(e).queued_pattern == 255);
    auto* reload = new Project(e.project());
    e.set_project(*reload);
    CHECK(!view(e).stage_mask && !view(e).stage_variation);
    delete reload;
    delete &e;
}

void test_stage_variation() {
    Engine* a = make_engine();
    Engine* b = make_engine();
    a->command(cmd(Cmd::Stage, 0, 0, kStageVariation));
    for (auto* engine : {a, b}) {
        engine->command(cmd(Cmd::Fill, 0, 0, 0, 1));
        engine->command(cmd(Cmd::PlayFromTop));
    }
    bool different = false;
    float x[2 * Engine::kBlock], y[2 * Engine::kBlock];
    for (int i = 0; i < 1600; i++) {
        a->render(x, Engine::kBlock);
        b->render(y, Engine::kBlock);
        different |= std::memcmp(x, y, sizeof x) != 0;
    }
    CHECK(different);
    a->command(cmd(Cmd::Fill));
    CHECK(!view(*a).stage_fill && !view(*a).energy);
    static uint8_t one[kProjectFileMax], two[kProjectFileMax];
    const auto n = project_write(a->project(), one, sizeof one);
    CHECK(n && n == project_write(b->project(), two, sizeof two) && !std::memcmp(one, two, n));
    delete a;
    delete b;
}

void test_arr_gesture() {
    Engine& e = *make_engine(false);
    e.command(cmd(Cmd::Stage, 0, 0, kStageGestures));
    song(e, kSongArrRec, 2);
    e.command(cmd(Cmd::Play));
    run_blocks(e, 80);
    e.command(cmd(Cmd::MasterNudge, 0, 0, kMFilter, 0, 1, .3f));
    run_blocks(e, 160);
    e.command(cmd(Cmd::MasterNudge, 0, 0, kMFilter, 0, 1, .7f));
    e.command(cmd(Cmd::Stop));
    const auto* lane = auto_find(e.project().song_auto, lane_of_master(kMFilter));
    CHECK(lane && lane->n >= 3 && lane->pt[0].pos == 0);
    const auto old = e.project().song_auto;
    song(e, kSongArrRec, 2);
    e.command(cmd(Cmd::PlayFromTop));
    run_blocks(e, 180);
    e.command(cmd(Cmd::MasterNudge, 0, 0, kMFilter, 0, 1, .9f));
    e.command(cmd(Cmd::Stop));
    CHECK(!std::memcmp(&old, &e.project().song_auto, sizeof old));
    e.command(cmd(Cmd::Undo));
    e.command(cmd(Cmd::Undo));
    CHECK(!auto_find(e.project().song_auto, lane_of_master(kMFilter)));
    delete &e;
}

int main() {
    test_stage();
    test_stage_variation();
    test_arr_gesture();
    test_hand_mutes_win();
    test_hand_morph_energy_tempo();
    test_ramp();
    test_hold();
    test_next();
    test_arr_rec();
    test_chain_end();
    delete g_view;
    return finish("test_engine_song_live");
}
