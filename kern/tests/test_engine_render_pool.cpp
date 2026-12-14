// Render workers (BACKLOG AU6, docs/concept/49-render-workers.md): the pool runs every job exactly once
// whatever the lane count and however often the helpers sleep, and the engine's output with helpers
// is the output without them, bit for bit: the factory set and its demo performance, a rig with group
// buses, inserts, a return, the crossfader and the cue, machine changes (fades out of a machine), a
// NaN injected into a track (AU-1b), and the AUTO setting's switches between one core and three.
#include <atomic>
#include <cmath>
#include <cstring>
#include <vector>

#include "engine/headless.hpp"
#include "engine/render_pool.hpp"
#include "ipc/fx_panel.hpp"
#include "machines/buses.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

// --- the pool ---------------------------------------------------------------------------------------

struct Count {
    std::atomic<uint32_t> ran[RenderPool::kMaxJobs];
    std::atomic<uint32_t> lane_jobs[RenderPool::kLanes];
    std::atomic<int> bad_lane{0};
};

void count_job(void* ctx, int index, int lane) {
    Count* c = static_cast<Count*>(ctx);
    if (lane < 0 || lane >= RenderPool::kLanes) c->bad_lane.fetch_add(1);
    c->ran[index].fetch_add(1, std::memory_order_relaxed);
    c->lane_jobs[lane].fetch_add(1, std::memory_order_relaxed);
    volatile float x = 0;   // a little work, so a second lane gets a turn
    for (int i = 0; i < 200 * (index % 7); i++) x = x + float(i);
}

void test_pool(int helpers, int spin_us) {
    RenderPool pool;
    const int started = pool.start(helpers, nullptr, 0, spin_us);
    CHECK(started == helpers && pool.helpers() == helpers);
    Count c;
    for (auto& r : c.ran) r = 0;
    for (auto& l : c.lane_jobs) l = 0;
    uint32_t ns[RenderPool::kMaxJobs];
    uint64_t total = 0;
    for (int run = 0; run < 3000; run++) {
        const int n = 1 + run % RenderPool::kMaxJobs;
        for (int i = 0; i < n; i++) c.ran[i].store(0);
        pool.wake();
        pool.run(&count_job, &c, n, ns);
        bool once = true;
        for (int i = 0; i < n; i++) once = once && c.ran[i].load() == 1;
        CHECK(once);   // every job exactly once, and finished when run() returns
        total += uint64_t(n);
        if (run % 500 == 499) {   // let the helpers fall asleep, then wake them with a run
            struct timespec ts = {0, 3 * 1000 * 1000};
            nanosleep(&ts, nullptr);
        }
    }
    uint64_t lanes = 0;
    for (int l = 0; l <= helpers; l++) lanes += c.lane_jobs[l].load();
    CHECK(lanes == total && c.bad_lane.load() == 0);
    CHECK(pool.runs() == (helpers > 0 ? 3000u : 0u));   // without helpers the audio thread runs the list at once
    if (helpers > 0) CHECK(c.lane_jobs[1].load() > 0);   // the helper shared
    pool.stop();
    CHECK(pool.helpers() == 0);
    // After stop the audio thread runs the list alone.
    for (int i = 0; i < 5; i++) c.ran[i].store(0);
    pool.run(&count_job, &c, 5, nullptr);
    bool once = true;
    for (int i = 0; i < 5; i++) once = once && c.ran[i].load() == 1;
    CHECK(once);
    std::fprintf(stderr, "  pool %d helpers, spin %d us: %llu jobs, lane jobs %u/%u/%u, helper sleeps %llu\n", helpers, spin_us,
                 static_cast<unsigned long long>(total), unsigned(c.lane_jobs[0].load()), unsigned(c.lane_jobs[1].load()),
                 unsigned(c.lane_jobs[2].load()), static_cast<unsigned long long>(pool.sleeps()));
}

// --- the engine -------------------------------------------------------------------------------------

struct Hash {
    uint64_t h = 1469598103934665603ull;
    void add(const float* p, int n) {
        for (int i = 0; i < n; i++) {
            uint32_t u;
            std::memcpy(&u, &p[i], 4);
            h = (h ^ u) * 1099511628211ull;
        }
    }
};

void sink(void* user, const float* stereo, int frames) { static_cast<Hash*>(user)->add(stereo, 2 * frames); }

Command fx(int track, int target, int field, int a, int b = 0) { return cmd(Cmd::FxSet, track, field, target, a, b); }

// The factory set with more going on: two group buses with an insert, inserts on tracks, a return,
// the crossfader's sides, tracks on the cue.
void rig(Engine& e) {
    for (int t = 0; t < 3; t++) e.command(cmd(Cmd::GroupSet, t, 0, kGrpAssign, 1));
    for (int t = 3; t < 6; t++) e.command(cmd(Cmd::GroupSet, t, 0, kGrpAssign, 2));
    e.command(cmd(Cmd::SelectTrack, 4));
    e.command(fx(4, kFxTgtGroup1, int(mach::FxField::type), int(mach::FxType::chorus)));   // group 2's insert
    e.command(cmd(Cmd::SelectTrack, 1));
    e.command(fx(1, kFxTgtGroup2, int(mach::FxField::type), int(mach::FxType::plate)));   // group 1's: two buses share the helpers
    e.command(fx(6, kFxTgtInsert1, int(mach::FxField::type), int(mach::FxType::digital)));
    e.command(fx(7, kFxTgtInsert2, int(mach::FxField::type), int(mach::FxType::drive)));
    e.command(fx(0, kFxTgtReturnB, int(mach::FxField::type), int(mach::FxType::plate)));
    for (int t = 0; t < 8; t++) e.command(cmd(Cmd::XfSide, t, 0, 0, t < 4 ? kXfA : kXfB));
    e.command(cmd(Cmd::Cue, 3, 0, 0, 1));
    e.command(cmd(Cmd::Crossfader, 0, 0, 0, 0, 0, 0.3f));
    // One of nearly every machine, holding a chord: the Werk synths and the keys, the sample players
    // (silent: nothing loaded), a MIDI track (its notes go to the MIDI ring, on the audio thread).
    e.command(cmd(Cmd::AddBank));   // tracks 9-16
    e.command(cmd(Cmd::AddBank));   // 17-24
    static constexpr MachineId kMachines[] = {MachineId::Sampler, MachineId::Loop,   MachineId::Grain, MachineId::PolyWerk,
                                              MachineId::SubWerk, MachineId::Fm4,    MachineId::Epiano, MachineId::Midi,
                                              MachineId::Organ,   MachineId::Strings, MachineId::Acid,  MachineId::WavePoly};
    for (int i = 0; i < int(sizeof kMachines / sizeof kMachines[0]); i++) {
        const int t = 8 + i;
        e.command(cmd(Cmd::SetMachine, t, 0, 0, int(kMachines[i])));
        e.command(cmd(Cmd::NoteOn, t, 0, 0, 52 + i, 100));
        e.command(cmd(Cmd::NoteOn, t, 0, 0, 59 + i, 90));
    }
}

// What happens at a block, on top of the rig: a track changes group, a machine changes (the old
// one fades out), a NaN lands in a track, the crossfader moves.
void script(Engine& e, int block) {
    switch (block) {
    case 300: e.command(cmd(Cmd::GroupSet, 1, 0, kGrpAssign, 2)); break;   // a group change: the track cross-fades
    case 500: e.command(cmd(Cmd::SetMachine, 5, 0, 0, int(MachineId::Perc))); break;
    case 600: e.command(cmd(Cmd::GroupSet, 3, 0, kGrpAssign, 0)); break;
    case 700: e.test_nan(2, 3); break;
    case 800: e.command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::VaPoly))); break;
    case 900: e.command(cmd(Cmd::Crossfader, 0, 0, 0, 0, 0, 0.9f)); break;
    case 1000: e.command(cmd(Cmd::SetMute, 2, 0, 0, 1)); break;
    default: break;
    }
}

constexpr int kBlocks = 1800;   // 2.6 s

uint64_t play_rig(RenderPool* pool, int setting, uint64_t* shared_blocks, uint64_t* group_blocks = nullptr) {
    Engine* e = make_engine(true);
    e->set_render_pool(pool, setting);
    rig(*e);
    e->command(cmd(Cmd::Play));
    Hash h;
    float buf[2 * Engine::kBlock];
    for (int b = 0; b < kBlocks; b++) {
        script(*e, b);
        e->render(buf, Engine::kBlock);
        h.add(buf, 2 * Engine::kBlock);
    }
    const Engine::RenderStats st = e->take_render_stats();
    if (shared_blocks) *shared_blocks = st.shared;
    if (group_blocks) *group_blocks = st.groups_shared;
    CHECK(e->audio_resets() > 0);   // the injected NaN was met and reset, on whichever lane
    delete e;
    return h.h;
}

uint64_t play_demo(RenderPool* pool, int setting, int demo) {
    Engine* e = make_engine(true);
    e->set_render_pool(pool, setting);
    Hash h;
    render_offline(*e, 9.0, demo, &sink, &h);
    delete e;
    return h.h;
}

void test_identical() {
    RenderPool two, one;
    CHECK(two.start(2, nullptr, 0, 100) == 2);
    CHECK(one.start(1, nullptr, 0, 100) == 1);

    // The factory set with its demo performance (a scene morph at the crossfader, fills, beat repeat).
    const uint64_t demo0 = play_demo(nullptr, 0, kDemoSet);
    CHECK(demo0 == play_demo(nullptr, 0, kDemoSet));   // the render itself is deterministic
    CHECK(play_demo(&two, 3, kDemoSet) == demo0);
    CHECK(play_demo(&one, 2, kDemoSet) == demo0);
    CHECK(play_demo(&two, 1, kDemoSet) == demo0);
    const uint64_t depth0 = play_demo(nullptr, 0, kDemoDepth);
    CHECK(play_demo(&two, 3, kDemoDepth) == depth0);

    // The rig: groups, inserts, a return, the cue, machine changes, a NaN.
    const uint64_t rig0 = play_rig(nullptr, 0, nullptr);
    CHECK(rig0 == play_rig(nullptr, 0, nullptr));
    uint64_t shared = 0, groups = 0;
    CHECK(play_rig(&two, 3, &shared, &groups) == rig0);
    CHECK(shared > uint64_t(kBlocks) / 2);   // the helpers really took part
    CHECK(groups > uint64_t(kBlocks) / 2);   // and shared the group buses' inserts
    CHECK(play_rig(&one, 2, &shared) == rig0);
    CHECK(shared > uint64_t(kBlocks) / 2);
    CHECK(play_rig(&two, 1, nullptr) == rig0);   // AUTO: whichever blocks it shared
    // The pool handed to an engine with setting 0 is not used.
    CHECK(play_rig(&two, 0, &shared) == rig0 && shared == 0);
    two.stop();
    one.stop();
}

}  // namespace

int main() {
    std::fprintf(stderr, "render pool\n");
    for (int helpers = 0; helpers <= 2; helpers++) {
        test_pool(helpers, 50);     // helpers sleep between bursts
        test_pool(helpers, 20000);  // helpers mostly spin
    }
    test_identical();
    std::fprintf(stderr, "test_engine_render_pool: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail != 0;
}
