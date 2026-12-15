// Song sections (SQ7; docs/concept/21-kits-and-sections.md): each chain slot plays its pattern
// REPEAT times; when the chain starts a slot, the state it sets (scenes at A and B, the crossfader,
// ENERGY, TRANSPOSE, tempo, mutes) lands on that line and every field left at KEEP stays as the
// performer left it. A turn from KEEP starts at the live value; turns within a second are one
// undo step; EDIT's capture takes the state now; deleting a slot moves the sections with it;
// changing the playing slot's REPEAT counts the plays already made; a chain into another bank
// brings its kit (SQ10). Nothing allocates on the audio thread.
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <new>
#include <vector>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif

#include "core/song.hpp"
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

void set(Engine& e, int slot, SectionField f, int v) { e.command(cmd(Cmd::SectionSet, 0, 0, int(f), slot, v)); }

// The patterns that start, one entry per pattern start, over `bars` bars of 16 steps (each
// pattern here is one bar).
std::vector<int> play_bars(Engine& e, int bars) {
    std::vector<int> seq;
    seq.reserve(size_t(bars));   // no allocation while the engine runs (the check)
    int last_bar = -1;
    for (int guard = 0; guard < bars * 2000 && int(seq.size()) < bars; guard++) {
        g_forbid = true;
        run_blocks(e, 1);
        g_forbid = false;
        const int bar = int(e.bar());
        if (bar != last_bar) {
            last_bar = bar;
            seq.push_back(e.pattern());
        }
    }
    return seq;
}

// A chain of A1, A2 (empty project: 16 steps a pattern, one bar).
Engine* chain_rig() {
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::ChainAppend, 0, 0, 0, 0));
    e->command(cmd(Cmd::ChainAppend, 0, 0, 0, 1));
    e->command(cmd(Cmd::ChainEnable, 0, 0, 0, 1));
    run_blocks(*e, 1);
    return e;
}

void test_repeats() {
    Engine* e = chain_rig();
    set(*e, 0, SectionField::Repeats, 2);
    run_blocks(*e, 1);
    CHECK(section_repeats(e->project().section[0]) == 2);
    e->command(cmd(Cmd::PlayFromTop));
    g_allocs = 0;
    const std::vector<int> seq = play_bars(*e, 6);
    CHECK(g_allocs == 0);
    const std::vector<int> want = {0, 0, 1, 0, 0, 1};
    CHECK(seq == want);
    delete e;
}

void test_state_lands_on_the_line() {
    Engine* e = chain_rig();
    const Project& p = e->project();
    // Slot 2: tempo 100, TRANSPOSE +3, ENERGY -10, scenes 3 / 4, crossfader 50 %, tracks 2 and 3 muted.
    set(*e, 1, SectionField::Tempo, 100);
    set(*e, 1, SectionField::Transpose, 3);
    set(*e, 1, SectionField::Energy, -10);
    set(*e, 1, SectionField::SceneA, 2);
    set(*e, 1, SectionField::SceneB, 3);
    set(*e, 1, SectionField::Morph, 50);
    e->command(cmd(Cmd::SetMute, 1, 0, 0, 1));
    e->command(cmd(Cmd::SetMute, 2, 0, 0, 1));
    set(*e, 1, SectionField::Mutes, 1);   // the mutes as they are now
    e->command(cmd(Cmd::SetMute, 1, 0, 0, 0));
    e->command(cmd(Cmd::SetMute, 2, 0, 0, 0));
    e->command(cmd(Cmd::SetMute, 5, 0, 0, 1));   // muted now, not in the section: unmuted by it
    run_blocks(*e, 1);
    CHECK(p.section[1].mutes == 0x6);
    const float bpm = p.bpm;
    e->command(cmd(Cmd::PlayFromTop));
    int guard = 0;
    while (e->pattern() == 0 && guard++ < 4000) {
        run_blocks(*e, 1);
        if (e->pattern() == 0) CHECK(e->tempo() == bpm);   // nothing before the line
    }
    CHECK(e->pattern() == 1);
    const EngineView& v = view(*e);
    CHECK(e->tempo() == 100.0f && v.transpose == 3 && v.energy == -10);
    CHECK(p.scene_ab[0] == 2 && p.scene_ab[1] == 3 && std::fabs(e->crossfader() - 0.5f) < 1e-6f);
    CHECK(p.tracks[1].mute && p.tracks[2].mute && !p.tracks[5].mute && !p.tracks[0].mute);
    // Slot 1 sets nothing: at the next line all stays as slot 2 left it.
    guard = 0;
    while (e->pattern() == 1 && guard++ < 4000) run_blocks(*e, 1);
    CHECK(e->pattern() == 0 && e->tempo() == 100.0f && view(*e).transpose == 3 && p.tracks[1].mute);
    delete e;
}

void test_turns_and_undo() {
    Engine* e = chain_rig();
    const Project& p = e->project();
    const int depth = e->undo_depth();
    // TEMPO from KEEP: a turn right starts at the tempo now (124), the next ones move it.
    e->command(cmd(Cmd::SectionSet, 0, 1, int(SectionField::Tempo), 0, 1));
    run_blocks(*e, 1);
    CHECK(section_field_value(p.section[0], SectionField::Tempo) == 124);
    e->command(cmd(Cmd::SectionSet, 0, 1, int(SectionField::Tempo), 0, 3));
    run_blocks(*e, 1);
    CHECK(section_field_value(p.section[0], SectionField::Tempo) == 127);
    CHECK(e->undo_depth() == depth + 1);   // one gesture, one step
    // A turn left from KEEP stays KEEP; turned down past its range, a field is KEEP again.
    e->command(cmd(Cmd::SectionSet, 0, 1, int(SectionField::Transpose), 0, -1));
    run_blocks(*e, 1);
    CHECK(!(p.section[0].set & kSecTranspose));
    e->command(cmd(Cmd::SectionSet, 0, 1, int(SectionField::Tempo), 0, -200));
    run_blocks(*e, 1);
    CHECK(!(p.section[0].set & kSecTempo));
    e->command(cmd(Cmd::Undo));
    run_blocks(*e, 1);
    CHECK(p.section[0].set == 0 && e->undo_depth() == depth);
    // EDIT + slot: the state now. ENERGY and TRANSPOSE set live, then captured.
    e->command(cmd(Cmd::Energy, 0, 0, 0, 0, 20));
    e->command(cmd(Cmd::Transpose, 0, 0, 0, 0, -2));
    e->command(cmd(Cmd::SectionCapture, 0, 0, 0, 1));
    run_blocks(*e, 1);
    const Section& s = p.section[1];
    CHECK(s.set == kSecAll && s.energy == 20 && s.transpose == -2 && s.bpm == p.bpm && s.scene_a == 0 && s.scene_b == 1);
    // Deleting slot 1 moves slot 2's section to slot 1.
    e->command(cmd(Cmd::ChainDelete, 0, 0, 0, 0));
    run_blocks(*e, 1);
    CHECK(p.chain_len == 1 && p.section[0].set == kSecAll && p.section[0].energy == 20);
    e->command(cmd(Cmd::Undo));
    run_blocks(*e, 1);
    CHECK(p.chain_len == 2 && p.section[1].energy == 20 && p.section[0].set == 0);
    e->command(cmd(Cmd::SectionClear, 0, 0, 0, 1));
    run_blocks(*e, 1);
    CHECK(p.section[1].set == 0 && section_repeats(p.section[1]) == 1);
    delete e;
}

void test_repeat_change_while_playing() {
    Engine* e = chain_rig();
    set(*e, 0, SectionField::Repeats, 4);
    e->command(cmd(Cmd::PlayFromTop));
    std::vector<int> seq = play_bars(*e, 2);   // two plays of A1 started
    CHECK(seq == (std::vector<int>{0, 0}));
    CHECK(view(*e).chain_rep_left == 2);
    set(*e, 0, SectionField::Repeats, 3);      // one more play, then slot 2
    run_blocks(*e, 1);
    CHECK(view(*e).chain_rep_left == 1);
    seq = play_bars(*e, 3);   // the second play goes on, a third, then slot 2
    CHECK(seq == (std::vector<int>{0, 0, 1}));
    delete e;
}

void test_chain_brings_the_kit() {
    Engine* e = make_engine(false);
    const Project& p = e->project();
    e->command(cmd(Cmd::KitSet, 0, 0, 0, 1, 1));   // bank B: kit 2
    e->command(cmd(Cmd::ChainAppend, 0, 0, 0, 0));   // A1
    e->command(cmd(Cmd::ChainAppend, 0, 0, 0, 8));   // B1
    e->command(cmd(Cmd::ChainEnable, 0, 0, 0, 1));
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, 8));
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Va)));
    e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, 0));
    run_blocks(*e, 1);
    CHECK(p.kit_live == 0);
    e->command(cmd(Cmd::PlayFromTop));
    const std::vector<int> seq = play_bars(*e, 3);
    CHECK(seq == (std::vector<int>{0, 8, 0}));
    CHECK(p.kit_live == 0);
    int guard = 0;
    while (e->pattern() != 8 && guard++ < 4000) run_blocks(*e, 1);
    CHECK(p.kit_live == 1 && view(*e).machine_heard[0] == int(MachineId::Va));
    delete e;
}

}  // namespace

// The song chain edited on the pads (ChainSet): a slot takes another pattern and keeps its section;
// a slot past the end appends; param 1 inserts before a slot, the sections and the song lines'
// points moving up with the slots after it; each is one undo step.
void test_chain_set_and_insert() {
    Engine* e = chain_rig();   // A1 A2
    const Project& p = e->project();
    set(*e, 1, SectionField::Repeats, 3);
    AutoLane* l = auto_take(const_cast<Project&>(p).song_auto, 3);   // a song line, to follow the slots
    auto_put(*l, auto_key(1, 10), 77);
    const int depth = e->undo_depth();
    // Replace slot 1: the pattern changes, the section stays, one undo step.
    e->command(cmd(Cmd::ChainSet, 0, 0, 0, 1, 9));
    run_blocks(*e, 1);
    CHECK(p.chain_len == 2 && p.chain[1] == 9 && section_repeats(p.section[1]) == 3);
    CHECK(e->undo_depth() == depth + 1);
    e->command(cmd(Cmd::ChainSet, 0, 0, 0, 1, 9));   // the same pattern: nothing changes, no step
    CHECK(e->undo_depth() == depth + 1);
    // The slot past the end (or any slot past it) appends.
    e->command(cmd(Cmd::ChainSet, 0, 0, 0, 255, 5));
    run_blocks(*e, 1);
    CHECK(p.chain_len == 3 && p.chain[2] == 5 && section_repeats(p.section[2]) == 1);
    CHECK(e->undo_depth() == depth + 2);
    // Insert before slot 1: A1 [7] A10 A6; the old slot 1 (with its REPEAT 3) is slot 2 now.
    e->command(cmd(Cmd::ChainSet, 0, 1, 1, 1, 7));
    run_blocks(*e, 1);
    CHECK(p.chain_len == 4 && p.chain[0] == 0 && p.chain[1] == 7 && p.chain[2] == 9 && p.chain[3] == 5);
    CHECK(section_repeats(p.section[1]) == 1 && section_repeats(p.section[2]) == 3);
    CHECK(e->undo_depth() == depth + 3);
    const AutoLane* al = auto_find(p.song_auto, 3);
    CHECK(al && al->n == 1 && al->pt[0].slot == 2 && al->pt[0].v == 77);   // the line followed its slot
    // UNDO takes the insert back whole: the slots, the sections and the line's point.
    e->command(cmd(Cmd::Undo));
    run_blocks(*e, 1);
    CHECK(p.chain_len == 3 && p.chain[1] == 9 && section_repeats(p.section[1]) == 3 && e->undo_depth() == depth + 2);
    al = auto_find(p.song_auto, 3);
    CHECK(al && al->n == 1 && al->pt[0].slot == 1);
    // Insert at the end appends; a full chain refuses, the chain unchanged.
    e->command(cmd(Cmd::ChainSet, 0, 0, 1, 40, 2));
    run_blocks(*e, 1);
    CHECK(p.chain_len == 4 && p.chain[3] == 2);
    for (int i = p.chain_len; i < kChainLen; i++) e->command(cmd(Cmd::ChainAppend, 0, 0, 0, 0));
    const int full = e->undo_depth();
    e->command(cmd(Cmd::ChainSet, 0, 0, 1, 0, 4));
    CHECK(p.chain_len == kChainLen && p.chain[0] == 0 && e->undo_depth() == full);
    delete e;
}

int main() {
    test_chain_set_and_insert();
    test_repeats();
    test_state_lands_on_the_line();
    test_turns_and_undo();
    test_repeat_change_while_playing();
    test_chain_brings_the_kit();
    delete g_view;
    return finish("test_engine_sections");
}
