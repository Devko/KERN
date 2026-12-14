// GEN in the engine (engine/spine.cpp): the candidate in a block of patterns, KEEP, REVERT, UNDO,
// the dials, a part re-rolled, locks, PREVIOUS, a part left out of a section, "moving on keeps", the
// part -> track map.
#include <cstdio>
#include <chrono>
#include <cstring>
#include <vector>

#include "core/spine.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

EngineView g_view;
const EngineView& view(Engine& e) {
    e.build_view(g_view);
    return g_view;
}

// Every track of every pattern, as bytes.
std::vector<TrackPattern> snapshot(Engine& e) {
    std::vector<TrackPattern> v;
    const Project& p = e.project();
    for (int pat = 0; pat < kPatternSlots; pat++)
        for (int t = 0; t < p.track_count; t++) {
            TrackPattern tp{};
            track_get(p, pat, t, tp);
            v.push_back(tp);
        }
    return v;
}
bool same(const std::vector<TrackPattern>& a, const std::vector<TrackPattern>& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(TrackPattern)) == 0;
}
TrackPattern at(Engine& e, int pat, int t) {
    TrackPattern tp{};
    track_get(e.project(), pat, t, tp);
    return tp;
}
bool same(const TrackPattern& a, const TrackPattern& b) { return std::memcmp(&a, &b, sizeof a) == 0; }
int hits(const TrackPattern& tp) {
    int n = 0;
    for (int s = 0; s < tp.length; s++) n += tp.steps[s].trig() ? 1 : 0;
    return n;
}

Command spine(int op, int step = 0, int a = 0, int32_t b = 0, int track = 0) {
    return cmd(Cmd::Spine, track, step, op, a, b);
}
void gen(Engine& e, uint32_t seed = 99) { e.command(spine(kSpineOpGenerate, 0, 0, int32_t(seed))); }
void dial(Engine& e, int d, int v) { e.command(spine(kSpineOpDial, d, v)); }

// The factory project: T1 KICK, T3 HAT, T5 and T7 VA MONO (lead), T6 VA POLY (chords); no bass track.
constexpr int kKick = 0, kHat = 2, kLead = 4, kChord = 5, kArp = 6;

}  // namespace

int main() {
    // --- a generation is a candidate in a free block; REVERT puts everything back ---
    {
        Engine* e = make_engine(true);
        const auto before = snapshot(*e);
        gen(*e);
        const EngineView& v = view(*e);
        CHECK(v.gen_have && v.gen_cand && v.vary_kind == 3);
        CHECK(v.gen_sections == 4 && v.gen_bars == 2);
        CHECK(v.gen_part_track[int(SpinePart::kick)] == kKick && v.gen_part_track[int(SpinePart::hat)] == kHat &&
              v.gen_part_track[int(SpinePart::chord)] == kChord && v.gen_part_track[int(SpinePart::lead)] == kLead &&
              v.gen_part_track[int(SpinePart::arp)] == kArp && v.gen_part_track[int(SpinePart::bass)] == 255);
        CHECK((v.gen_placed & (1u << int(SpinePart::bass))) == 0 && (v.gen_placed & (1u << int(SpinePart::kick))) != 0);
        const int block = v.gen_block;
        CHECK(hits(at(*e, block, kKick)) > 0);                       // the first section is an INTRO: kick and hat
        CHECK(hits(at(*e, block, kChord)) == 0);                     //   but no chords
        CHECK(at(*e, block, kKick).length == 32);
        CHECK(!same(snapshot(*e), before));
        e->command(cmd(Cmd::VaryEnd, 0, 0, 0, 0));   // REVERT
        CHECK(same(snapshot(*e), before));
        CHECK(!view(*e).gen_cand && view(*e).vary_kind == 0);
        e->command(cmd(Cmd::Undo));                   // nothing of it is in the ring
        CHECK(same(snapshot(*e), before));
        delete e;
    }
    // --- UNDO while a candidate plays is REVERT ---
    {
        Engine* e = make_engine(true);
        const auto before = snapshot(*e);
        gen(*e);
        CHECK(!same(snapshot(*e), before));
        e->command(cmd(Cmd::Undo));
        CHECK(same(snapshot(*e), before) && !view(*e).gen_cand);
        delete e;
    }
    // --- KEEP: one undo step, the section patterns on the chain (CLIP) ---
    {
        Engine* e = make_engine(true);
        const auto before = snapshot(*e);
        gen(*e);
        const int block = view(*e).gen_block;
        const auto cand = snapshot(*e);
        e->command(cmd(Cmd::VaryEnd, 0, 0, 0, 1));    // KEEP
        CHECK(!view(*e).gen_cand && same(snapshot(*e), cand));
        const Project& p = e->project();
        CHECK(p.chain_len == 4);
        for (int s = 0; s < 4; s++) CHECK(p.chain[s] == block + s);
        e->command(cmd(Cmd::Undo));                   // one step takes the lot back
        CHECK(same(snapshot(*e), before) && e->project().chain_len == 0);
        e->command(cmd(Cmd::Redo));
        CHECK(same(snapshot(*e), cand) && e->project().chain_len == 4);
        delete e;
    }
    // --- TO STEP: the patterns only; a second generation lands in the next free block ---
    {
        Engine* e = make_engine(true);
        dial(*e, kSpineDialTo, 0);
        gen(*e);
        const int b1 = view(*e).gen_block;
        e->command(spine(kSpineOpKeep));
        CHECK(e->project().chain_len == 0);
        gen(*e, 7);
        CHECK(view(*e).gen_block == b1 + 4);
        delete e;
    }
    // --- the dials move the draft at once; a part re-rolled changes only its track ---
    {
        Engine* e = make_engine(true);
        gen(*e);
        const int block = view(*e).gen_block;
        auto hat_hits = [&]() {
            int n = 0;
            for (int s = 0; s < 4; s++) n += hits(at(*e, block + s, kHat));
            return n;
        };
        dial(*e, kSpineDialDensity, 5);
        const int lo = hat_hits();
        dial(*e, kSpineDialDensity, 100);
        CHECK(hat_hits() > lo && view(*e).gen_dial[kSpineDialDensity] == 100);
        const auto a = snapshot(*e);
        e->command(spine(kSpineOpReroll, int(SpinePart::lead)));
        const auto b = snapshot(*e);
        bool lead_changed = false, rest_same = true;
        const int T = e->project().track_count;
        for (size_t i = 0; i < a.size(); i++) {
            const int t = int(i % size_t(T));
            const bool sm = std::memcmp(&a[i], &b[i], sizeof(TrackPattern)) == 0;
            if (t == kLead) lead_changed = lead_changed || !sm;
            else rest_same = rest_same && sm;
        }
        CHECK(lead_changed && rest_same);
        // sections and bars
        dial(*e, kSpineDialSections, 2);
        CHECK(view(*e).gen_sections == 2 && hits(at(*e, block + 3, kKick)) == hits(at(*e, block + 3, kKick)));
        dial(*e, kSpineDialBars, 2);   // 4 bars: 64 steps
        CHECK(at(*e, block, kKick).length == 64);
        e->command(spine(kSpineOpRevert));
        delete e;
    }
    // --- a locked part stays through a new generation; PREVIOUS brings the one before back ---
    {
        Engine* e = make_engine(true);
        gen(*e, 11);
        const int block = view(*e).gen_block;
        e->command(spine(kSpineOpLock, int(SpinePart::kick)));
        CHECK(view(*e).gen_locked == (1u << int(SpinePart::kick)));
        // 11 -> 22: the kick (locked) is the same, the lead is not
        const TrackPattern k1 = at(*e, block + 2, kKick), l1 = at(*e, block + 2, kLead);
        gen(*e, 22);
        CHECK(view(*e).gen_block == block);   // a draw on a draw stays in the block
        CHECK(same(at(*e, block + 2, kKick), k1) && !same(at(*e, block + 2, kLead), l1));
        CHECK(view(*e).gen_hist == 1 && view(*e).gen_seed == 22);
        e->command(spine(kSpineOpPrev));
        CHECK(view(*e).gen_seed == 11 && view(*e).gen_hist == 0);
        CHECK(same(at(*e, block + 2, kLead), l1));
        e->command(spine(kSpineOpPrev));   // nothing earlier
        CHECK(view(*e).gen_seed == 11);
        delete e;
    }
    // --- a part left out of a section (the pad toggles) ---
    {
        Engine* e = make_engine(true);
        gen(*e);
        const int block = view(*e).gen_block;
        CHECK((view(*e).gen_present[1] & (1u << int(SpinePart::hat))) != 0);   // BUILD has hats
        CHECK(hits(at(*e, block + 1, kHat)) > 0);
        e->command(spine(kSpineOpPresent, int(SpinePart::hat), 1));
        CHECK(hits(at(*e, block + 1, kHat)) == 0 && (view(*e).gen_present[1] & (1u << int(SpinePart::hat))) == 0);
        e->command(spine(kSpineOpPresent, int(SpinePart::hat), 1));
        CHECK(hits(at(*e, block + 1, kHat)) > 0);
        delete e;
    }
    // --- moving on keeps: an edit of steps keeps the candidate first ---
    {
        Engine* e = make_engine(true);
        const auto before = snapshot(*e);
        gen(*e);
        const auto cand = snapshot(*e);
        e->command(cmd(Cmd::ToggleStep, 7, 15));   // an edit of the playing pattern, another track
        CHECK(!view(*e).gen_cand);
        e->command(cmd(Cmd::Undo));                // the edit goes first ...
        e->command(cmd(Cmd::Undo));                // ... then the generation
        CHECK(same(snapshot(*e), before));
        (void)cand;
        delete e;
    }
    // --- an assigned track ---
    {
        Engine* e = make_engine(true);
        e->command(spine(kSpineOpAssign, int(SpinePart::bass), 0, 0, 6));   // the bass on T7
        gen(*e);
        const EngineView& v = view(*e);
        CHECK(v.gen_part_track[int(SpinePart::bass)] == 6 && v.gen_part_track[int(SpinePart::arp)] == 255);
        CHECK(hits(at(*e, v.gen_block + 2, 6)) > 0);
        e->command(spine(kSpineOpRevert));
        delete e;
    }
    // --- MUTATE and GEN SONG share the keys: MUTATE keeps a candidate first ---
    {
        Engine* e = make_engine(true);
        gen(*e);
        e->command(cmd(Cmd::Mutate, kKick, 0, 0, 0, 0));
        CHECK(!view(*e).gen_cand);   // kept
        e->command(cmd(Cmd::VaryEnd, 0, 0, 0, 0));
        delete e;
    }
    // --- the engine renders with a candidate playing, a project load drops it ---
    {
        Engine* e = make_engine(true);
        gen(*e);
        e->command(cmd(Cmd::Play));
        run_blocks(*e, 200);
        CHECK(view(*e).gen_cand);
        Project* p = new Project;
        factory_project(*p);
        e->set_project(*p);
        delete p;
        CHECK(!view(*e).gen_cand && !view(*e).gen_have);
        delete e;
    }
    // --- the cost of a generation and of a dial turn on the engine's thread (7 sections x 4 bars, 5 tracks) ---
    {
        Engine* e = make_engine(true);
        dial(*e, kSpineDialSections, 7);
        dial(*e, kSpineDialBars, 2);
        gen(*e, 5);
        constexpr int kRuns = 100;
        auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < kRuns; i++) gen(*e, uint32_t(100 + i));
        const double gen_us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / kRuns;
        t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < kRuns; i++) dial(*e, kSpineDialTension, i % 2 ? 20 : 80);
        const double dial_us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / kRuns;
        std::printf("GEN, 7 sections x 4 bars: a generation %.0f us, a dial turn %.0f us\n", gen_us, dial_us);
        CHECK(gen_us < 5000.0 && dial_us < 5000.0);
        delete e;
    }
    return finish("test_engine_spine");
}
