// MUTATE and GEN in the engine (engine/vary.cpp): the candidate, KEEP, REVERT, UNDO, "moving on
// keeps", ALL, EVOLVE, refused while recording.
#include <cstdio>
#include <cstring>

#include "core/vary.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

EngineView g_view;

const EngineView& view(Engine& e) {
    e.build_view(g_view);
    return g_view;
}

TrackPattern steps_of(Engine& e, int t, int pat = -1) {
    TrackPattern tp{};
    const Project& p = e.project();
    track_get(p, pat < 0 ? p.pattern : pat, t, tp);
    return tp;
}

bool same(const TrackPattern& a, const TrackPattern& b) { return std::memcmp(&a, &b, sizeof a) == 0; }

int hits(const TrackPattern& tp) {
    int n = 0;
    for (int s = 0; s < tp.length; s++) n += tp.steps[s].trig() ? 1 : 0;
    return n;
}

// The busiest track of the factory project's playing pattern.
int busy_track(Engine& e) {
    int best = 0, most = -1;
    for (int t = 0; t < e.project().track_count; t++) {
        const int n = hits(steps_of(e, t));
        if (n > most) { most = n; best = t; }
    }
    return best;
}

void amount(Engine& e, int a) { e.command(cmd(Cmd::VarySet, 0, 0, 0, a)); }

}  // namespace

int main() {
    // --- MUTATE, REVERT ---
    {
        Engine* e = make_engine(true);
        const int t = busy_track(*e);
        const TrackPattern orig = steps_of(*e, t);
        CHECK(hits(orig) > 0);
        amount(*e, 100);
        CHECK(view(*e).mutate_amount == 100);
        e->command(cmd(Cmd::Mutate, t));
        CHECK(view(*e).vary_kind == 1 && view(*e).vary_tracks == (1ull << t));
        const TrackPattern cand = steps_of(*e, t);
        CHECK(!same(cand, orig));
        CHECK(cand.length == orig.length && cand.speed == orig.speed && cand.mode == orig.mode);
        e->command(cmd(Cmd::VaryEnd, 0, 0, 0, 0));   // REVERT
        CHECK(same(steps_of(*e, t), orig));
        CHECK(view(*e).vary_kind == 0 && view(*e).vary_tracks == 0);
        e->command(cmd(Cmd::Undo));                   // nothing of it is in the ring
        CHECK(same(steps_of(*e, t), orig));
        delete e;
    }
    // --- a press again draws from the same steps; KEEP is one undo step; REDO ---
    {
        Engine* e = make_engine(true);
        const int t = busy_track(*e);
        const TrackPattern orig = steps_of(*e, t);
        amount(*e, 100);
        e->command(cmd(Cmd::Mutate, t));
        const TrackPattern first = steps_of(*e, t);
        e->command(cmd(Cmd::Mutate, t));
        const TrackPattern second = steps_of(*e, t);
        CHECK(!same(first, second));
        CHECK(view(*e).vary_seq == 2);
        e->command(cmd(Cmd::VaryEnd, 0, 0, 0, 1));   // KEEP
        CHECK(view(*e).vary_kind == 0);
        CHECK(same(steps_of(*e, t), second));
        e->command(cmd(Cmd::Undo));
        CHECK(same(steps_of(*e, t), orig));           // one step back: the steps before the first press
        e->command(cmd(Cmd::Redo));
        CHECK(same(steps_of(*e, t), second));
        delete e;
    }
    // --- UNDO while a candidate plays is REVERT; an edit of steps keeps it first ---
    {
        Engine* e = make_engine(true);
        const int t = busy_track(*e);
        const TrackPattern orig = steps_of(*e, t);
        amount(*e, 100);
        e->command(cmd(Cmd::Mutate, t));
        e->command(cmd(Cmd::Undo));
        CHECK(same(steps_of(*e, t), orig) && view(*e).vary_kind == 0);

        e->command(cmd(Cmd::Mutate, t));
        const TrackPattern cand = steps_of(*e, t);
        int empty = -1;
        for (int s = 0; s < cand.length && empty < 0; s++) if (cand.steps[s].empty()) empty = s;
        CHECK(empty >= 0);
        e->command(cmd(Cmd::ToggleStep, t, empty));   // an edit: the candidate is kept first
        CHECK(view(*e).vary_kind == 0);
        CHECK(steps_of(*e, t).steps[empty].trig());
        e->command(cmd(Cmd::Undo));                   // the toggle
        CHECK(same(steps_of(*e, t), cand));
        e->command(cmd(Cmd::Undo));                   // the MUTATE
        CHECK(same(steps_of(*e, t), orig));
        delete e;
    }
    // --- GEN on an empty track, then MUTATE of the generated part; REVERT goes back to before GEN ---
    {
        Engine* e = make_engine(false);
        const TrackPattern orig = steps_of(*e, 0);
        CHECK(hits(orig) == 0);
        const int32_t key = gen_key_pack(GenKey{0, 9});   // A minor
        e->command(cmd(Cmd::Generate, 0, 0, 0, 0, key));
        CHECK(view(*e).vary_kind == 2);
        const TrackPattern gen = steps_of(*e, 0);
        CHECK(hits(gen) > 0);
        e->command(cmd(Cmd::Mutate, 0));
        CHECK(view(*e).vary_kind == 1);
        const TrackPattern mut = steps_of(*e, 0);
        CHECK(hits(mut) > 0);
        e->command(cmd(Cmd::VaryEnd, 0, 0, 0, 0));
        CHECK(same(steps_of(*e, 0), orig));
        // GEN density 0 vs 100 on a hat-like track: every role writes something
        for (int t = 0; t < e->project().track_count; t++) {
            e->command(cmd(Cmd::VarySet, 0, 0, 2, 100));
            e->command(cmd(Cmd::Generate, t, 0, 0, 0, key));
            CHECK(hits(steps_of(*e, t)) > 0);
            e->command(cmd(Cmd::VaryEnd, 0, 0, 0, 1));
        }
        delete e;
    }
    // --- ALL: muted tracks are left alone; one undo step for every track ---
    {
        Engine* e = make_engine(true);
        const int n = e->project().track_count;
        TrackPattern before[16];
        for (int t = 0; t < n && t < 16; t++) before[t] = steps_of(*e, t);
        e->command(cmd(Cmd::SetMute, 1, 0, 0, 1));
        amount(*e, 100);
        e->command(cmd(Cmd::Mutate, 0, 0, 0, 1));
        const uint64_t mask = view(*e).vary_tracks;
        CHECK(((mask >> 1) & 1u) == 0 && (mask & 1u));
        CHECK(same(steps_of(*e, 1), before[1]));
        e->command(cmd(Cmd::VaryEnd, 0, 0, 0, 1));
        e->command(cmd(Cmd::Undo));
        for (int t = 0; t < n && t < 16; t++) CHECK(same(steps_of(*e, t), before[t]));
        delete e;
    }
    // --- refused while recording; REC keeps a candidate first ---
    {
        Engine* e = make_engine(true);
        const int t = busy_track(*e);
        e->command(cmd(Cmd::Mutate, t));
        CHECK(view(*e).vary_kind == 1);
        e->command(cmd(Cmd::Play));
        e->command(cmd(Cmd::RecordArm, 0, 0, 0, 1));
        CHECK(view(*e).vary_kind == 0);   // kept
        e->command(cmd(Cmd::Mutate, t));
        CHECK(view(*e).vary_kind == 0);   // refused
        delete e;
    }
    // --- a pattern change keeps; the candidate's undo is in the pattern it played in ---
    {
        Engine* e = make_engine(true);
        const int t = busy_track(*e);
        const int pat = e->project().pattern;
        const TrackPattern orig = steps_of(*e, t);
        amount(*e, 100);
        e->command(cmd(Cmd::Mutate, t));
        const TrackPattern cand = steps_of(*e, t);
        e->command(cmd(Cmd::SwitchPattern, 0, 0, 0, (pat + 1) % 8));
        CHECK(view(*e).vary_kind == 0);
        CHECK(same(steps_of(*e, t, pat), cand));
        e->command(cmd(Cmd::Undo));
        CHECK(same(steps_of(*e, t, pat), orig));
        delete e;
    }
    // --- EVOLVE: the candidate drifts on the bar lines; REVERT goes all the way back ---
    {
        Engine* e = make_engine(true);
        const int t = busy_track(*e);
        const TrackPattern orig = steps_of(*e, t);
        e->command(cmd(Cmd::VarySet, 0, 0, 1, 1));    // 1 bar
        CHECK(view(*e).evolve == 1);
        amount(*e, 80);
        e->command(cmd(Cmd::Mutate, t));
        const TrackPattern first = steps_of(*e, t);
        const uint32_t seq = view(*e).vary_seq;
        e->command(cmd(Cmd::Play));
        // 120 BPM: a bar is 2 s, 1378 blocks; run a little over two bars
        const int blocks = int(2.0 * 60.0 / double(e->project().bpm) * 4.0 * 44100.0 / Engine::kBlock) + 50;
        run_blocks(*e, blocks);
        CHECK(view(*e).vary_seq >= seq + 2);
        CHECK(!same(steps_of(*e, t), first));
        e->command(cmd(Cmd::VaryEnd, 0, 0, 0, 0));
        CHECK(same(steps_of(*e, t), orig));
        delete e;
    }
    // --- MUTATE's kinds: ROTATE goes on from what plays; EVOLVE ORBIT stays around the press,
    //     DRIFT adds up ---
    {
        auto rot = [](const TrackPattern& in, int n) {
            TrackPattern o = in;
            const int len = in.length;
            for (int s = 0; s < len; s++) o.steps[((s + n) % len + len) % len] = in.steps[s];
            return o;
        };
        const int32_t rotate_r = int32_t(MutateKind::rotate_r) << 16;
        Engine* e = make_engine(true);
        const int t = busy_track(*e);
        const TrackPattern orig = steps_of(*e, t);
        e->command(cmd(Cmd::Mutate, t, 0, 0, 0, rotate_r));
        CHECK(same(steps_of(*e, t), rot(orig, 1)));
        e->command(cmd(Cmd::Mutate, t, 0, 0, 0, rotate_r));
        CHECK(same(steps_of(*e, t), rot(orig, 2)));   // twice: two steps
        e->command(cmd(Cmd::VaryEnd, 0, 0, 0, 1));    // KEEP: one undo step for both
        e->command(cmd(Cmd::Undo));
        CHECK(same(steps_of(*e, t), orig));

        const int blocks = int(4.0 * 60.0 / double(e->project().bpm) * 4.0 * 44100.0 / Engine::kBlock) + 50;
        for (int drift = 0; drift < 2; drift++) {
            Engine* f = make_engine(true);
            const TrackPattern o = steps_of(*f, t);
            f->command(cmd(Cmd::VarySet, 0, 0, 1, drift ? 5 : 1));   // ORBIT / DRIFT, every bar
            f->command(cmd(Cmd::Mutate, t, 0, 0, 0, rotate_r));
            const uint32_t seq = view(*f).vary_seq;
            f->command(cmd(Cmd::Play));
            run_blocks(*f, blocks);
            const int turns = int(view(*f).vary_seq - seq);
            CHECK(turns >= 3);
            // ORBIT: each turn rotates the press's candidate (one more step, always the same);
            // DRIFT: each turn one step further.
            CHECK(same(steps_of(*f, t), rot(o, drift ? 1 + turns : 2)));
            f->command(cmd(Cmd::VaryEnd, 0, 0, 0, 0));
            CHECK(same(steps_of(*f, t), o));
            delete f;
        }
        delete e;
    }
    // --- a MUTATE that changes nothing starts no candidate ---
    {
        Engine* e = make_engine(true);
        e->command(cmd(Cmd::ClearTrack, 2));
        const TrackPattern empty = steps_of(*e, 2);
        e->command(cmd(Cmd::Mutate, 2));
        CHECK(view(*e).vary_kind == 0 && view(*e).vary_tracks == 0);
        CHECK(same(steps_of(*e, 2), empty));
        delete e;
    }
    // --- settings: clamped, turned ---
    {
        Engine* e = make_engine(false);
        e->command(cmd(Cmd::VarySet, 0, 0, 0, 500, 1));
        CHECK(view(*e).mutate_amount == 100);
        e->command(cmd(Cmd::VarySet, 0, 0, 0, -30, 1));
        CHECK(view(*e).mutate_amount == 70);
        e->command(cmd(Cmd::VarySet, 0, 0, 1, 9));
        CHECK(view(*e).evolve == kEvolveChoices - 1);
        CHECK(view(*e).gen_density == kGenDensityDefault);
        delete e;
    }
    return finish("test_engine_vary");
}
