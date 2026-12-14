// The resolved-parameter cache (engine/track_rt.hpp TrackRt::Resolved) changes no sample: two
// engines take the same long random stream of commands, one resolving every track from scratch
// every block (Engine::set_resolve_cache(false), the engine before the cache) and one from the
// cache, and their output and every effective parameter must be equal to the bit, block by block.
//
// The stream: knob edits (absolute, nudges, resets, restores), locks on steps and their trigs,
// scene edits, captures, clears and picks, the crossfader swept and snapped, macros turned and
// learned, machine changes, pattern switches and queues, ENERGY and TRANSPOSE, undo and redo,
// presets stepped (with a storage thread run in step), a project swap, motion recording, LFOs and
// pad pressure (which move every block on top of the cached base), mutes and solos, pad notes.
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "engine/storage.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

struct Rng {
    uint32_t s;
    uint32_t next() {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
    int below(int n) { return int(next() % uint32_t(n)); }
    float unit() { return float(next() >> 8) * (1.0f / 16777216.0f); }
    bool chance(float p) { return unit() < p; }
};

struct Rig {
    Engine* e = nullptr;
    Storage st;
    char dir[64] = {};
    void init(bool cache, const char* tag) {
        std::snprintf(dir, sizeof dir, "/tmp/kern-paramcache-%s-XXXXXX", tag);
        CHECK(mkdtemp(dir) != nullptr);
        st.init(dir);
        e = make_engine(true);
        e->set_resolve_cache(cache);
    }
    void send(const Command& c) { e->command(c); }
    void block(float* out) {
        e->render(out, Engine::kBlock);
        while (st.poll(*e)) {}
        while (st.preset_poll(*e)) {}
    }
};

// One random command, the same for both rigs.
Command random_command(Rng& g, const Project& p, float& fader) {
    const int tc = p.track_count;
    const int t = g.below(tc);
    const int param = g.below(kTrackParams);
    switch (g.below(30)) {
        case 0: case 1: return cmd(Cmd::SetParam, t, 0, param, 0, 0, g.unit());
        case 2: case 3: return cmd(Cmd::NudgeParam, t, 0, param, 0, 0, (g.unit() - 0.5f) * 0.2f);
        case 4: return cmd(Cmd::ResetParam, t, 0, param);
        case 5: return cmd(Cmd::RestoreParam, t, 0, param);
        case 6: case 7: {   // a lock on a step with a trig
            const int s = g.below(16);
            return cmd(Cmd::NudgeLock, t, s, g.below(24), 0, 0, (g.unit() - 0.5f) * 0.6f);
        }
        case 8: return cmd(Cmd::SetStep, t, g.below(16), 0, 1);
        case 9: return cmd(Cmd::ClearLock, t, g.below(16), g.below(24));
        case 10: return cmd(Cmd::SceneEditParam, t, 0, param, g.below(2), 0, (g.unit() - 0.5f) * 0.4f);
        case 11: return cmd(Cmd::SceneCapture, 0, 0, 0, g.below(kSceneSlots));
        case 12: return g.chance(0.3f) ? cmd(Cmd::SceneClear, 0, 0, 0, g.below(kSceneSlots))
                                       : cmd(Cmd::ScenePick, 0, 0, g.below(2), g.below(2), g.below(kSceneSlots));
        case 13: fader = g.unit(); return cmd(Cmd::Crossfader, 0, 0, 0, 0, 0, fader);
        case 14: return cmd(Cmd::SceneRecall, 0, 0, 0, g.below(2), g.below(2) - 1);
        case 15: return cmd(Cmd::MacroSet, 0, 0, 0, g.below(kMacros), g.below(2), g.unit() * (g.chance(0.5f) ? 1.0f : 0.2f));
        case 16: return cmd(Cmd::MacroLearn, 0, 0, 0, g.below(3), g.below(kMacros));
        case 17: return g.chance(0.4f) ? cmd(Cmd::SetMachine, t, 0, 0, g.below(kMachineCount)) : cmd(Cmd::Energy, 0, 0, 0, 1, g.below(9) - 4);
        case 18: return g.chance(0.5f) ? cmd(Cmd::SwitchPattern, 0, 0, 0, g.below(4)) : cmd(Cmd::QueuePattern, 0, 0, 0, g.below(4));
        case 19: return cmd(Cmd::Transpose, 0, 0, 0, 1, g.below(5) - 2);
        case 20: return cmd(g.chance(0.6f) ? Cmd::Undo : Cmd::Redo);
        case 21: return cmd(Cmd::PresetStep, t, 0, g.below(2), g.chance(0.5f) ? 1 : -1);
        case 22: return cmd(Cmd::SetParam, t, 0, kPLfoRate + g.below(3), 0, 0, g.unit());   // RATE DEPTH DEST
        case 23: return cmd(Cmd::PadPressure, t, 0, 0, 0, g.chance(0.2f) ? 1 : 0, g.unit());
        case 24: return cmd(Cmd::SetPressureAmount, t, 0, 0, 0, 0, g.unit() * 2.0f - 1.0f);
        case 25: return cmd(g.chance(0.5f) ? Cmd::SetMute : Cmd::SetSolo, t, 0, 0, g.below(2));
        case 26: return cmd(Cmd::MotionTouch, t, 0, param, g.below(3));
        case 27: return cmd(Cmd::RecordArm, 0, 0, 0, g.below(2), g.below(2));
        case 28: return cmd(Cmd::SelectTrack, t);
        default: return g.chance(0.5f) ? cmd(Cmd::NoteOn, t, 0, 0, 36 + g.below(36), 100) : cmd(Cmd::NoteOff, t, 0, 0, 36 + g.below(36));
    }
}

}  // namespace

// test_engine_paramcache [blocks] [seed]
int main(int argc, char** argv) {
    const int blocks = argc > 1 ? std::atoi(argv[1]) : 60000;   // ~87 s of audio
    Rig off, on;
    off.init(false, "off");
    on.init(true, "on");
    static float a[2 * Engine::kBlock], b[2 * Engine::kBlock];

    Rng g{argc > 2 ? uint32_t(std::strtoul(argv[2], nullptr, 0)) | 1u : 0x1234567u};
    float fader = 0.0f, sweep = 0.0f;
    bool sweeping = false;
    const Command play = cmd(Cmd::Play);
    off.send(play);
    on.send(play);
    // Every track's LFO on its CUTOFF-ish first knob at full depth now and then, so the LFO path
    // over a cached base is heard.
    for (int t = 0; t < 8; t++) {
        const Command dest = cmd(Cmd::SetParam, t, 0, kPLfoDest, 0, 0, 0.1f + 0.1f * float(t % 4));
        const Command depth = cmd(Cmd::SetParam, t, 0, kPLfoDepth, 0, 0, t & 1 ? 1.0f : 0.0f);
        off.send(dest), on.send(dest), off.send(depth), on.send(depth);
    }

    int first_bad = -1, bad_blocks = 0, commands = 0;
    float peak = 0.0f;
    for (int k = 0; k < blocks; k++) {
        // Busy stretches (the cache is made again every block), sparse ones, and quiet ones where
        // only the sequencer's trigs and locks, pad notes and pressure and the crossfader move.
        const int phase = (k / 1500) % 3;
        const int n = phase == 0 ? g.below(3) : phase == 1 ? (g.chance(0.05f) ? 1 : 0) : 0;
        for (int i = 0; i < n; i++) {
            const Command c = random_command(g, off.e->project(), fader);
            off.send(c);
            on.send(c);
            commands++;
        }
        if (phase == 2 && g.chance(0.05f)) {   // performance moves that leave the cache's key alone
            const int t = g.below(off.e->project().track_count);
            const Command c = g.chance(0.4f) ? cmd(Cmd::PadPressure, t, 0, 0, 0, g.chance(0.3f) ? 1 : 0, g.unit())
                              : g.chance(0.5f) ? cmd(Cmd::NoteOn, t, 0, 0, 36 + g.below(36), 100)
                                               : cmd(Cmd::NoteOff, t, 0, 0, 36 + g.below(36));
            off.send(c);
            on.send(c);
        }
        if (k % 997 == 0) sweeping = !sweeping;   // the crossfader swept for a while
        if (sweeping) {
            sweep += 0.004f;
            if (sweep > 1.0f) sweep -= 1.0f;
            const Command c = cmd(Cmd::Crossfader, 0, 0, 0, 0, 0, sweep);
            off.send(c);
            on.send(c);
        }
        if (k == blocks / 2) {   // a project swap: the demo project, read by the storage thread
            const Command c = cmd(Cmd::ProjectNew, 0, 0, 0, 1);
            off.send(c);
            on.send(c);
        }
        off.block(a);
        on.block(b);
        bool same = std::memcmp(a, b, sizeof a) == 0;
        for (int t = 0; t < kMaxTracks && same; t++)
            for (int i = 0; i < kTrackParams && same; i++) {
                const float x = off.e->effective(t, i), y = on.e->effective(t, i);
                same = std::memcmp(&x, &y, sizeof x) == 0;
            }
        for (float x : b) peak = x > peak ? x : (-x > peak ? -x : peak);
        if (!same) {
            if (first_bad < 0) first_bad = k;
            bad_blocks++;
        }
    }
    if (first_bad >= 0) std::fprintf(stderr, "first difference at block %d, %d blocks differ\n", first_bad, bad_blocks);
    CHECK(first_bad < 0);
    CHECK(commands > 1000);
    CHECK(peak > 0.05f);   // not silent: the comparison means something
    std::printf("paramcache: %d blocks, %d commands, peak %.3f\n", blocks, commands, double(peak));
    delete off.e;
    delete on.e;
    return finish("test_engine_paramcache");
}
