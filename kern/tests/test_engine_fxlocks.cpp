// FX4b (docs/concept/40-effects-backlog.md §5; core/fx_addr.hpp): the two inserts' parameters have track
// addresses 32..45, so step locks, macros, scenes and recorded moves reach them. Locks set, play and clear;
// stepped fields step; a macro learns and sweeps one; a scene stores and morphs one (and drops bytes of
// another type); a recorded turn becomes locks; D4 returns one to the saved value; the file keeps all of it;
// group buses are undoable; and nothing changes for a project that uses none of it.
#include <cmath>
#include <cstring>

#include "core/fx_addr.hpp"
#include "core/macros.hpp"
#include "engine_check.hpp"
#include "ipc/fx_panel.hpp"

using namespace kern;
using namespace kern::test;
using mach::FxType;

namespace {

constexpr double kTf = 44100.0 * 60.0 / (120.0 * 96.0);   // frames per tick at 120 BPM
uint8_t g_buf[kProjectFileMax];

struct Rig {
    Engine* e = nullptr;
    EngineView* v = nullptr;
    uint64_t f0 = 0;
    float buf[2 * Engine::kBlock] = {};
    Rig() {
        e = make_engine(false);
        v = new EngineView;
        e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 120.0f));
        run_blocks(*e, 1);
        e->build_view(*v);
    }
    ~Rig() {
        delete v;
        delete e;
    }
    void send(const Command& c) { e->command(c); }
    void view() { e->build_view(*v); }
    void to(uint64_t frame) {
        while (e->frame() < frame) {
            const uint64_t left = frame - e->frame();
            e->render(buf, int(left < uint64_t(Engine::kBlock) ? left : uint64_t(Engine::kBlock)));
        }
        e->build_view(*v);
    }
    void at_step(double k) { to(f0 + uint64_t(std::llround(k * 24.0 * kTf))); }
    void play() {
        send(cmd(Cmd::PlayFromTop));
        f0 = e->frame();
    }
    const Project& p() const { return e->project(); }
    const Step& step(int t, int s) const { return step_get(p(), p().pattern, t, s); }
    // Insert 1 of track 0 as TAPE (TIME is a stepped division, FDBK a knob).
    void tape() { send(cmd(Cmd::FxSet, 0, kFxFieldType, kFxTgtInsert1, int(FxType::tape), 0)); }
    // The knob Q-Link k (1-6 the parameters, 7 MIX) of INSERT 1, as the engine's view heard it.
    float knob(int k) {
        view();
        return v->fx_knob[0][k].value;
    }
};

void test_addresses() {
    CHECK(kFxAddrBase == kTrackParams && kFxAddrs == 14 && kAddrs == kTrackParams + 14);
    for (int s = 0; s < 2; s++)
        for (int f = 0; f < kFxFields; f++) {
            const int a = fx_addr(s, f);
            CHECK(addr_is_fx(a) && fx_addr_slot(a) == s && fx_addr_field(a) == f);
            CHECK(fx_field_of_cmd(fx_cmd_field(f)) == f);
        }
    CHECK(!addr_is_fx(kTrackParams - 1) && !addr_is_fx(kAddrs));
    for (int b = 0; b <= 127; b++) CHECK(fx_value_byte(fx_byte_value(uint8_t(b))) == b);
    // A lock's one byte (0..255) holds a byte 0..127 exactly.
    for (int b = 0; b <= 127; b++) CHECK(fx_value_byte(lock_value(Lock{0, lock_byte(fx_byte_value(uint8_t(b)))})) == b);
    Step st{};
    CHECK(step_set_lock(st, kAddrs - 1, 0.5f) && !step_set_lock(st, kAddrs, 0.5f) && !step_set_lock(st, -1, 0.5f));
}

void test_lock_plays() {
    Rig r;
    r.tape();
    const int a = fx_addr(0, 1);   // FDBK
    const uint8_t own = r.p().tracks[0].fx[0].p[1];
    r.send(cmd(Cmd::SetStep, 0, 0, 0, 1));
    r.send(cmd(Cmd::SetStep, 0, 4, 0, 1));
    // A turn on a held step: a lock (the slot itself is not touched).
    r.send(cmd(Cmd::NudgeLock, 0, 0, a, 1, 0, 0.25f));
    CHECK(r.step(0, 0).find_lock(a) >= 0 && r.p().tracks[0].fx[0].p[1] == own);
    const int want = fx_value_byte(lock_value(r.step(0, 0).locks[r.step(0, 0).find_lock(a)]));
    CHECK(want > own);
    // A lock on a field the type lacks is refused (a type with fewer than six parameters in INSERT 2).
    int few = 0;
    for (int t = 1; t < mach::kFxTypes && few == 0; t++)
        if ((mach::fx_desc(FxType(t)).where & mach::kFxInsert) && mach::fx_desc(FxType(t)).nparams < 6) few = t;
    CHECK(few != 0);
    r.send(cmd(Cmd::FxSet, 0, kFxFieldType, kFxTgtInsert2, few, 0));
    const int lacks = fx_addr(1, mach::fx_desc(FxType(few)).nparams);
    r.send(cmd(Cmd::NudgeLock, 0, 0, lacks, 1, 0, 0.25f));
    CHECK(r.step(0, 0).find_lock(lacks) < 0);
    // Playing: the lock is heard from the step's trig until the next trig, which holds none.
    r.play();
    r.at_step(0.5);
    CHECK(std::fabs(r.knob(2) - fx_byte_value(uint8_t(want))) < 0.005f);
    CHECK(r.p().tracks[0].fx[0].p[1] == own);
    r.at_step(4.5);
    CHECK(std::fabs(r.knob(2) - fx_byte_value(own)) < 0.005f);
    // The held step's lock shows on the panel's knob while the view reads that step.
    r.send(cmd(Cmd::ClearLock, 0, 0, a));
    CHECK(r.step(0, 0).find_lock(a) < 0);
    // ClearLocks on the address: every lock on that knob, with a toast and undo.
    r.send(cmd(Cmd::NudgeLock, 0, 0, a, 1, 0, 0.25f));
    r.send(cmd(Cmd::NudgeLock, 0, 4, a, -1, 0, -0.25f));
    r.send(cmd(Cmd::ClearLocks, 0, 0, a));
    CHECK(r.step(0, 0).find_lock(a) < 0 && r.step(0, 4).find_lock(a) < 0);
    r.send(cmd(Cmd::Undo));
    CHECK(r.step(0, 0).find_lock(a) >= 0 && r.step(0, 4).find_lock(a) >= 0);
}

void test_stepped_lock() {
    Rig r;
    r.tape();
    r.send(cmd(Cmd::SetStep, 0, 0, 0, 1));
    const int a = fx_addr(0, 0);   // TIME: a division, one a detent
    const uint8_t own = r.p().tracks[0].fx[0].p[0];
    char t0[12], t1[12];
    mach::fx_param_text(mach::fx_desc(FxType::tape).field[0], own, 0.5f, t0, sizeof t0);
    r.send(cmd(Cmd::NudgeLock, 0, 0, a, 1, 0, 0.01f));   // a tiny turn still moves a stepped field a division
    const Step& st = r.step(0, 0);
    CHECK(st.find_lock(a) >= 0);
    const uint8_t b = fx_value_byte(lock_value(st.locks[st.find_lock(a)]));
    mach::fx_param_text(mach::fx_desc(FxType::tape).field[0], b, 0.5f, t1, sizeof t1);
    CHECK(std::strcmp(t0, t1) != 0);
}

void test_macro_learns_and_sweeps() {
    Rig r;
    r.tape();
    const int a = fx_addr(0, 1);
    const uint8_t own = r.p().tracks[0].fx[0].p[1];
    r.send(cmd(Cmd::MacroLearn, 0, 0, 0, 1, 0));   // macro 1 learns
    r.send(cmd(Cmd::FxSet, 0, kFxFieldP0 + 1, kFxTgtInsert1, 3, 2, 0.4f));   // FDBK up
    CHECK(r.p().tracks[0].fx[0].p[1] > own);
    r.view();
    const int undo_now = r.v->undo_depth;
    r.send(cmd(Cmd::FxSet, 0, kFxFieldP0 + 1, kFxTgtInsert1, 3, 2, 0.4f));
    r.view();
    CHECK(r.v->undo_depth == undo_now);   // heard, not undone, while learning (the type's own change before it was)
    r.send(cmd(Cmd::MacroLearn, 0, 0, 0, 0, 0));   // done: the byte goes back, the macro keeps where it was
    CHECK(r.p().tracks[0].fx[0].p[1] == own);
    CHECK(r.p().macros[0].targets[0].on == 1 && r.p().macros[0].targets[0].param == a);
    CHECK(r.p().macros[0].targets[0].high > fx_byte_value(own));
    // The knob at the top plays the learnt value; the stored byte stays.
    r.send(cmd(Cmd::MacroSet, 0, 0, 0, 0, 0, 1.0f));
    run_blocks(*r.e, 4);
    CHECK(std::fabs(r.knob(2) - r.p().macros[0].targets[0].high) < 0.01f);
    CHECK(r.p().tracks[0].fx[0].p[1] == own);
    r.send(cmd(Cmd::MacroSet, 0, 0, 0, 0, 0, 0.0f));
    run_blocks(*r.e, 4);
    CHECK(std::fabs(r.knob(2) - fx_byte_value(own)) < 0.005f);
    // A target past the addresses is unusable.
    MacroTarget bad{1, 0, uint8_t(kAddrs), 0, 0.5f};
    CHECK(!macro_target_usable(bad, 8));
    MacroTarget ok{1, 0, uint8_t(kAddrs - 1), 0, 0.5f};
    CHECK(macro_target_usable(ok, 8));
}

void test_scene() {
    Rig r;
    r.tape();
    const int a = fx_addr(0, 1);
    const uint8_t own = r.p().tracks[0].fx[0].p[1];
    // Scene A stores FDBK higher; B stores nothing for it. At the crossfader's A end it is heard, at B the track's own.
    r.send(cmd(Cmd::SceneEditParam, 0, 0, a, 0, 1, 0.3f));
    CHECK(scene_has(r.p(), scene_slot(r.p(), 0), 0, a) && r.p().tracks[0].fx[0].p[1] == own);
    const float va = scene_value(r.p(), scene_slot(r.p(), 0), 0, a);
    CHECK(va > fx_byte_value(own));
    r.send(cmd(Cmd::Crossfader, 0, 0, 0, 0, 0, 0.0f));
    run_blocks(*r.e, 8);
    CHECK(std::fabs(r.knob(2) - va) < 0.01f);
    r.send(cmd(Cmd::Crossfader, 0, 0, 0, 0, 0, 1.0f));
    run_blocks(*r.e, 8);
    CHECK(std::fabs(r.knob(2) - fx_byte_value(own)) < 0.01f);
    r.send(cmd(Cmd::Crossfader, 0, 0, 0, 0, 0, 0.5f));
    run_blocks(*r.e, 8);
    CHECK(std::fabs(r.knob(2) - (va + fx_byte_value(own)) * 0.5f) < 0.02f);   // a knob morphs
    // Undo takes the scene's value away again.
    r.send(cmd(Cmd::Undo));
    CHECK(!scene_has(r.p(), scene_slot(r.p(), 0), 0, a));
    r.send(cmd(Cmd::Redo));
    CHECK(scene_has(r.p(), scene_slot(r.p(), 0), 0, a));
    // The file keeps it (by the type's key); another type in the slot hides it.
    size_t n = project_bytes(r.p(), g_buf);
    Project* b = new Project;
    CHECK(n > 0 && project_read(*b, g_buf, n));
    CHECK(scene_has(*b, scene_slot(*b, 0), 0, a) && scene_value(*b, scene_slot(*b, 0), 0, a) == va);
    b->tracks[0].fx[0].type = uint8_t(FxType::hall);
    CHECK(!scene_has(*b, scene_slot(*b, 0), 0, a));
    delete b;
    // A capture takes every parameter of an insert that holds a type; OFF's are dropped.
    r.send(cmd(Cmd::SceneCapture, 0, 0, 0, 1, 0));
    const int sl = scene_slot(r.p(), 1);
    CHECK(scene_has(r.p(), sl, 0, fx_addr(0, 0)) && scene_has(r.p(), sl, 0, fx_addr(0, kFxMixField)));
    CHECK(!scene_has(r.p(), sl, 0, fx_addr(1, 0)));   // INSERT 2 is OFF
    r.send(cmd(Cmd::SceneClear, 0, 0, 0, 1, 0));
    CHECK(!scene_has(r.p(), sl, 0, fx_addr(0, 0)));
}

void test_recorded_turn() {
    Rig r;
    r.tape();
    const int a = fx_addr(0, 1);
    r.send(cmd(Cmd::SetStep, 0, 0, 0, 1));
    r.send(cmd(Cmd::SelectTrack, 0));
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 1, 0));
    r.play();
    r.at_step(0.25);
    r.send(cmd(Cmd::MotionTouch, 0, 0, a, 1));
    for (int k = 0; k < 6; k++) {
        r.at_step(k + 0.5);
        r.send(cmd(Cmd::FxSet, 0, kFxFieldP0 + 1, kFxTgtInsert1, 4, 2, 0.1f));
    }
    r.view();
    CHECK(r.v->rec_motion_fx != 0);
    r.at_step(6.5);
    r.send(cmd(Cmd::MotionTouch, 0, 0, a, 0));
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 0));
    int locked = 0;
    uint8_t last = 0;
    for (int s = 0; s < 6; s++) {
        const Step& st = r.step(0, s);
        if (st.find_lock(a) >= 0) {
            locked++;
            const uint8_t b = fx_value_byte(lock_value(st.locks[st.find_lock(a)]));
            CHECK(b >= last);   // the turns went up
            last = b;
        }
    }
    CHECK(locked >= 5);
}

void test_saved_value() {
    Rig r;
    r.tape();
    const int a = fx_addr(0, 1);
    const uint8_t own = r.p().tracks[0].fx[0].p[1];
    // The project as it opened had no insert: the slot's type is another now, so SHIFT + touch means the default.
    r.send(cmd(Cmd::FxSet, 0, kFxFieldP0 + 1, kFxTgtInsert1, 10, 0));
    CHECK(r.p().tracks[0].fx[0].p[1] == 10);
    run_blocks(*r.e, 800);   // past the merge window
    r.send(cmd(Cmd::RestoreParam, 0, 0, a));
    CHECK(r.p().tracks[0].fx[0].p[1] == mach::fx_desc(FxType::tape).def[1]);
    r.send(cmd(Cmd::Undo));
    CHECK(r.p().tracks[0].fx[0].p[1] == 10);
    (void)own;
}

void test_group_undo() {
    Rig r;
    r.send(cmd(Cmd::GroupSet, 2, 0, kGrpLevel, 1, 2, 0.2f));   // group 3's fader up
    const uint8_t up = r.p().group[2].level;
    CHECK(up != kGroupUnity);
    r.send(cmd(Cmd::Undo));
    CHECK(r.p().group[2].level == kGroupUnity);
    r.send(cmd(Cmd::Redo));
    CHECK(r.p().group[2].level == up);
    r.send(cmd(Cmd::GroupSet, 1, 0, kGrpMute, 1));
    CHECK(r.p().group[1].mute == 1);
    r.send(cmd(Cmd::Undo));
    CHECK(r.p().group[1].mute == 0);
    r.send(cmd(Cmd::GroupSet, 3, 0, kGrpAssign, 2));   // track 3 into group 2
    CHECK(r.p().track_group[3] == 2);
    r.send(cmd(Cmd::Undo));
    CHECK(r.p().track_group[3] == 0);
}

void test_plain_project_unchanged() {
    // Nothing locked, no scene, no macro: the inserts reach the mixer as stored (the heard bytes equal the slot's).
    Rig r;
    r.tape();
    r.send(cmd(Cmd::FxPreset, 0, 0, kFxTgtInsert1, 1, 0));
    run_blocks(*r.e, 8);
    r.view();
    for (int k = 1; k <= 7; k++) {
        const int field = k <= 6 ? k - 1 : kFxMixField;
        if (!fx_field_live(r.p().tracks[0].fx[0], field)) continue;
        CHECK(std::fabs(r.v->fx_knob[0][k].value - r.v->fx_knob[0][k].base) < 0.0001f);
        CHECK(r.v->fx_knob[0][k].locked_here == 0);
    }
}

}  // namespace

int main() {
    test_addresses();
    test_lock_plays();
    test_stepped_lock();
    test_macro_learns_and_sweeps();
    test_scene();
    test_recorded_turn();
    test_saved_value();
    test_group_undo();
    test_plain_project_unchanged();
    return finish("test_engine_fxlocks");
}
