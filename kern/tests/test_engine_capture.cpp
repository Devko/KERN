// Performance capture (backlog LV34; core/motion.hpp, engine/capture.cpp, engine/record.cpp):
// the motion lane's storage and file chunk; knob moves recorded as locks on every step passed and
// lock steps (no trig) moving the sound that rings; MASTER knobs, macros and the performance effect
// recorded into lanes at 1/16 and 1/64 and played back; the clears per track, per param and per
// lane with their undo; pattern clear and copy carrying lanes; the panel's gestures; and no
// allocation on the audio path while all of it runs.
#include <cmath>
#include <cstdlib>
#include <new>
#include <vector>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif

#include "core/macros.hpp"
#include "engine_check.hpp"
#include "personalities/step/step_map.hpp"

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
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
    if (g_forbid) g_allocs++;
    return std::malloc(n ? n : 1);
}
void* operator new[](std::size_t n, const std::nothrow_t& t) noexcept { return operator new(n, t); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

using namespace kern;
using namespace kern::test;

namespace {

constexpr double kTf = 44100.0 * 60.0 / (120.0 * 96.0);   // frames per tick at 120 BPM
uint8_t g_buf[kProjectFileMax];

struct Rig {
    Engine* e = nullptr;
    EngineView* v = nullptr;
    uint64_t f0 = 0;
    float buf[2 * Engine::kBlock] = {};
    explicit Rig(bool factory = false) {
        e = make_engine(factory);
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
    void at_tick(double tick) { to(f0 + uint64_t(std::llround(tick * kTf))); }
    void at_step(double k) { at_tick(k * 24.0); }
    void play() {
        send(cmd(Cmd::PlayFromTop));
        f0 = e->frame();
    }
    const Project& p() const { return e->project(); }
    const Step& step(int t, int s) const { return step_get(p(), p().pattern, t, s); }
};

int first_knob_param() {
    int param = 0;
    while (param == kPSteps || step_field_param(param)) param++;
    return param;
}

// --- the lane's storage --------------------------------------------------------------------------

void test_store() {
    Project* p = new Project;
    project_init(*p);
    CHECK(motion_lanes(*p, 0) == 0 && motion_valid(*p));
    // A point holds for a sixteenth (4 slots) and no longer.
    CHECK(motion_set(*p, 3, kLaneMaster0, 8, 200));
    uint8_t v = 0;
    CHECK(motion_get(*p, 3, kLaneMaster0, 8, &v) && v == 200);
    CHECK(!motion_get(*p, 3, kLaneMaster0, 9, nullptr));
    CHECK(motion_value_at(*p, 3, kLaneMaster0, 11, &v) && v == 200);
    CHECK(!motion_value_at(*p, 3, kLaneMaster0, 12, &v));
    CHECK(!motion_value_at(*p, 3, kLaneMaster0, 7, &v));
    CHECK(motion_set(*p, 3, kLaneMaster0, 10, 50));   // a finer point takes over
    CHECK(motion_value_at(*p, 3, kLaneMaster0, 11, &v) && v == 50);
    CHECK(motion_lanes(*p, 3) == (1u << kLaneMaster0) && p->motion.used == 1);
    // Bar 16 of the longest pattern; a second bar takes a second page.
    CHECK(motion_set(*p, 3, kLaneMaster0, kMotionSlots - 1, 9) && p->motion.used == 2);
    CHECK(!motion_set(*p, 3, kLaneMaster0, kMotionSlots, 9));
    // Eight lanes a pattern, the ninth refused (and counted).
    for (int lane = 0; lane < 7; lane++) CHECK(motion_set(*p, 3, kLaneMacro0 + lane, 0, 1));
    CHECK(!motion_set(*p, 3, kLaneMaster2, 0, 1) && p->motion.fails == 1);
    CHECK(motion_set(*p, 4, kLaneMaster2, 0, 1));   // another pattern has its own eight
    // By value and back; copy and clear.
    MotionLaneData* d = new MotionLaneData;
    motion_lane_get(*p, 3, kLaneMaster0, *d);
    CHECK(!d->empty() && d->v[10] == 50 && ((d->has[0] >> 8) & 1u));
    CHECK(motion_pattern_copy(*p, 3, 9));
    CHECK(motion_lanes(*p, 9) == motion_lanes(*p, 3));
    CHECK(motion_get(*p, 9, kLaneMaster0, 10, &v) && v == 50);
    motion_lane_clear(*p, 3, kLaneMaster0);
    CHECK(!((motion_lanes(*p, 3) >> kLaneMaster0) & 1u) && ((motion_lanes(*p, 9) >> kLaneMaster0) & 1u));
    CHECK(motion_lane_put(*p, 3, kLaneMaster0, *d));
    CHECK(motion_get(*p, 3, kLaneMaster0, kMotionSlots - 1, &v) && v == 9);
    motion_pattern_clear(*p, 9);
    CHECK(motion_lanes(*p, 9) == 0 && motion_valid(*p));
    // The pool runs dry gracefully.
    int ok = 0;
    for (int pat = 0; pat < kPatternSlots; pat++)
        for (int bar = 0; bar < kMotionBars; bar++) ok += motion_set(*p, pat, kLanePerfFx, bar * kMotionPageSlots, 1) ? 1 : 0;
    CHECK(motion_free_pages(*p) == 0 && ok < kPatternSlots * kMotionBars && motion_valid(*p));
    delete d;
    delete p;
}

// MOTN and RECS's resolution survive a save; a project without moves writes no MOTN.
void test_file() {
    Project* a = new Project;
    Project* b = new Project;
    project_init(*a);
    size_t n = project_write(*a, g_buf, kProjectFileMax);
    bool motn = false;
    for (size_t i = 0; i + 4 <= n; i++) motn = motn || std::memcmp(g_buf + i, "MOTN", 4) == 0;
    CHECK(n > 0 && !motn);
    a->motion.res = 2;
    motion_set(*a, 0, kLaneMacro0 + 2, 0, 10);
    motion_set(*a, 0, kLaneMacro0 + 2, 5, 11);
    motion_set(*a, 127, kLanePerfFx, 900, 4);
    motion_set(*a, 127, kLanePerfAmount, 900, 99);
    n = project_write(*a, g_buf, kProjectFileMax);
    ProjectReadNotes notes{};
    CHECK(n > 0 && project_read(*b, g_buf, n, &notes) && !notes.motion_lost);
    CHECK(b->motion.res == 2 && motion_valid(*b));
    uint8_t v = 0;
    CHECK(motion_get(*b, 0, kLaneMacro0 + 2, 5, &v) && v == 11);
    CHECK(motion_get(*b, 127, kLanePerfAmount, 900, &v) && v == 99);
    CHECK(motion_lanes(*b, 0) == (1u << (kLaneMacro0 + 2)));
    // A lock step (no trig) is kept by the file.
    Step& st = step_at(*a, 1, 2, 7);
    step_set_lock(st, 3, 0.5f);
    n = project_write(*a, g_buf, kProjectFileMax);
    CHECK(project_read(*b, g_buf, n));
    CHECK(!step_get(*b, 1, 2, 7).trig() && step_get(*b, 1, 2, 7).nlocks == 1);
    delete a;
    delete b;
}

// --- track knobs: locks on every step passed, lock steps heard -------------------------------------

void test_lock_steps() {
    Rig r;
    const int t = 4;   // a VA: one long note on step 0, nothing else
    const int param = first_knob_param();
    r.send(cmd(Cmd::SetStep, t, 0, 0, 1));
    r.send(cmd(Cmd::SelectTrack, t));
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 1, 0));   // OVERDUB: the trig stays
    r.play();
    r.at_step(0.25);
    r.send(cmd(Cmd::MotionTouch, t, 0, param, 1));
    for (int k = 0; k < 16; k++) {
        r.at_step(k + 0.5);
        r.send(cmd(Cmd::SetParam, t, 0, param, 0, 0, 0.05f + 0.05f * float(k)));
    }
    r.at_step(16.5);
    r.send(cmd(Cmd::MotionTouch, t, 0, param, 0));
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 0));
    // Every step took a lock: step 0 its trig's, 1-15 lock steps with no trig.
    int lock_steps = 0;
    for (int s = 0; s < 16; s++) {
        const Step& st = r.step(t, s);
        CHECK(st.find_lock(param) >= 0);
        lock_steps += !st.trig() && st.nlocks > 0;
    }
    CHECK(lock_steps == 15 && r.step(t, 0).trig());
    // Played back (cycle 3): mid-step k, the knob is where it was turned over step k.
    const MachineId m = MachineId(r.p().tracks[t].machine);
    for (int k = 1; k < 16; k++) {
        r.at_step(32 + k + 0.5);
        const float want = param_quantize(param_def(m, param), lock_value(Lock{0, lock_byte(0.05f + 0.05f * float(k - 1))}));
        CHECK(std::fabs(r.e->effective(t, param) - want) < 0.01f);
    }
    // The ENERGY ghosts leave lock steps alone; the VA plays one note a cycle, as before.
}

// --- MASTER knobs and macros into lanes ------------------------------------------------------------

void test_master_lane() {
    Rig r;
    const float knob = r.p().master[kMFilter];
    r.view();
    const int depth0 = r.v->undo_depth;
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 1, 0));
    r.play();
    r.at_step(0.25);
    r.send(cmd(Cmd::LaneTouch, 0, 0, 0, kLaneMaster0, 1));   // FILTER held
    for (int k = 0; k < 8; k++) {
        r.at_step(k + 0.5);
        r.send(cmd(Cmd::MasterNudge, 0, 0, kMFilter, 0, 0, -0.04f));
        r.to(r.e->frame() + 64);
        CHECK(std::fabs(r.v->master[kMFilter].value - (knob - 0.04f * float(k + 1))) < 0.002f);   // heard at once
        CHECK(r.v->rec_lanes == (1u << kLaneMaster0));
    }
    r.at_step(8.5);
    r.send(cmd(Cmd::LaneTouch, 0, 0, 0, kLaneMaster0, 0));
    r.at_step(9.5);
    CHECK(r.v->rec_lanes == 0 && r.p().master[kMFilter] == knob);   // the knob's own value stays
    CHECK(r.v->motion_lanes == (1u << kLaneMaster0));
    int points = 0;
    for (int s = 0; s < kMotionSlots; s++) points += motion_get(r.p(), r.p().pattern, kLaneMaster0, s, nullptr);
    CHECK(points >= 8 && points <= 10);   // one a sixteenth over the steps it moved
    // After the run the knob has FILTER back.
    r.at_step(12.5);
    CHECK(r.v->master[kMFilter].value == knob && !r.v->master[kMFilter].locked_here);
    // Played back next cycle: step 5's value (as the knob stood at its line), marked as recorded.
    r.at_step(16 + 5.5);
    CHECK(std::fabs(r.v->master[kMFilter].value - (knob - 0.04f * 5.0f)) < 0.005f);
    CHECK(r.v->master[kMFilter].locked_here && ((r.v->lanes_heard >> kLaneMaster0) & 1u));
    // A knob without touch (kern-ui) records until it rests a quarter second.
    r.at_step(16 + 10.5);
    r.send(cmd(Cmd::Master2Nudge, 0, 0, kM2Warmth, 0, 0, 0.1f));
    r.at_step(16 + 15.5);
    int warm = 0;
    for (int s = 0; s < kMotionSlots; s++) warm += motion_get(r.p(), r.p().pattern, kLaneMaster2, s, nullptr);
    CHECK(warm >= 1 && warm <= 3);
    // One pass, one undo step: the lanes go with it.
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 0));
    r.view();
    CHECK(r.v->undo_depth == depth0 + 1);
    r.send(cmd(Cmd::Undo));
    CHECK(motion_lanes(r.p(), r.p().pattern) == 0);
    r.send(cmd(Cmd::Redo));
    CHECK(motion_lanes(r.p(), r.p().pattern) == ((1u << kLaneMaster0) | (1u << kLaneMaster2)));
    // Not recording, the knob moves the project's value as before.
    r.send(cmd(Cmd::MasterNudge, 0, 0, kMFilter, 0, 0, 0.05f));
    CHECK(std::fabs(r.p().master[kMFilter] - (knob + 0.05f)) < 1e-5f);
}

void test_macro_lane_fine() {
    Rig r;
    const int t = 4;
    const int param = first_knob_param();
    // Macro 3 drives the VA's first knob to 1.0.
    Project* q = new Project;
    *q = r.p();
    q->macros[2].targets[0] = MacroTarget{1, uint8_t(t), uint8_t(param), 0, 1.0f};
    r.e->set_project(*q);
    delete q;
    r.send(cmd(Cmd::SetMotionRes, 0, 0, 0, 2));   // 1/64
    r.send(cmd(Cmd::SetStep, t, 0, 0, 1));
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 1, 0));
    r.play();
    r.at_step(0.1);
    r.send(cmd(Cmd::LaneTouch, 0, 0, 0, kLaneMacro0 + 2, 1));
    r.send(cmd(Cmd::MacroSet, 0, 0, 0, 2, 0, 0.5f));
    r.at_step(1.9);
    r.send(cmd(Cmd::LaneTouch, 0, 0, 0, kLaneMacro0 + 2, 0));
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 0));
    CHECK(r.p().macro_pos[2] == 0.0f);   // the knob stays at rest
    int points = 0;
    for (int s = 0; s < 8; s++) points += motion_get(r.p(), r.p().pattern, kLaneMacro0 + 2, s, nullptr);
    CHECK(points == 8);   // four a sixteenth over two steps
    // Next cycle: macro 3 at half way for two steps, then at rest.
    const MachineId m = MachineId(r.p().tracks[t].machine);
    const float base = r.p().tracks[t].params[param];
    r.at_step(16.5);
    CHECK(std::fabs(r.e->effective(t, param) - param_quantize(param_def(m, param), macro_sweep(base, 1.0f, 0.5f))) < 0.01f);
    r.at_step(19.5);
    CHECK(std::fabs(r.e->effective(t, param) - param_quantize(param_def(m, param), base)) < 0.01f);
    r.view();
    CHECK(r.v->motion_res == 2);
}

void test_perf_lane() {
    Rig r;
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 1, 0));
    r.play();
    r.at_step(2.2);
    r.send(cmd(Cmd::PerfFx, 0, 0, 0, 2, 100));   // HP SWEEP at once
    r.at_step(5.2);
    r.send(cmd(Cmd::PerfFx, 0, 0, 0, 0, 0));     // let go
    r.at_step(8.5);
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 0));
    uint8_t fx = 0, amount = 0;
    CHECK(motion_get(r.p(), r.p().pattern, kLanePerfFx, 3 * kMotionSub, &fx) && fx == 2);
    CHECK(motion_get(r.p(), r.p().pattern, kLanePerfAmount, 3 * kMotionSub, &amount) && amount == 100);
    CHECK(!motion_get(r.p(), r.p().pattern, kLanePerfFx, 7 * kMotionSub, nullptr));
    // Played back: heard on steps 2-5, not after; a hand-played effect wins.
    r.at_step(16 + 3.5);
    CHECK(((r.v->lanes_heard >> kLanePerfFx) & 1u) && r.v->perf_fx == 0);
    r.at_step(16 + 8.5);
    CHECK(!((r.v->lanes_heard >> kLanePerfFx) & 1u));
}

// --- the clears ------------------------------------------------------------------------------------

void test_clears() {
    Rig r;
    const int t = 2;
    for (int s = 0; s < 8; s++) r.send(cmd(Cmd::SetStep, t, s * 2, 0, 1));
    Project* q = new Project;
    *q = r.p();
    for (int s = 0; s < 16; s++) {
        Step& st = step_at(*q, q->pattern, t, s);
        step_set_lock(st, 5, 0.25f);
        step_set_lock(st, 6, 0.75f);
    }
    motion_set(*q, q->pattern, kLaneMacro0, 0, 1);
    motion_set(*q, q->pattern, kLaneMaster0 + 1, 4, 1);
    motion_set(*q, q->pattern, kLanePerfFx, 4, 3);
    motion_set(*q, q->pattern, kLanePerfAmount, 4, 90);
    r.e->set_project(*q);
    delete q;
    // One param of one track.
    r.send(cmd(Cmd::ClearLocks, t, 0, 5));
    for (int s = 0; s < 16; s++) CHECK(r.step(t, s).find_lock(5) < 0 && r.step(t, s).find_lock(6) >= 0);
    // Every param: the lock steps are empty again, the trigs stay.
    r.send(cmd(Cmd::ClearLocks, t, 0, -1));
    for (int s = 0; s < 16; s++) CHECK(r.step(t, s).nlocks == 0 && r.step(t, s).trig() == (s % 2 == 0) && (s % 2 == 0 || r.step(t, s).empty()));
    r.send(cmd(Cmd::Undo));
    for (int s = 0; s < 16; s++) CHECK(r.step(t, s).find_lock(6) >= 0 && r.step(t, s).find_lock(5) < 0);
    r.send(cmd(Cmd::Undo));
    for (int s = 0; s < 16; s++) CHECK(r.step(t, s).find_lock(5) >= 0);
    // Lanes: one (either PERF FX lane takes both), then all.
    const int pat = r.p().pattern;
    r.send(cmd(Cmd::ClearMotion, 0, 0, 0, kLanePerfAmount));
    CHECK(motion_lanes(r.p(), pat) == ((1u << kLaneMacro0) | (1u << (kLaneMaster0 + 1))));
    r.send(cmd(Cmd::ClearMotion, 0, 0, 0, -1));
    CHECK(motion_lanes(r.p(), pat) == 0);
    r.send(cmd(Cmd::Undo));
    CHECK(motion_lanes(r.p(), pat) == ((1u << kLaneMacro0) | (1u << (kLaneMaster0 + 1))));
    r.send(cmd(Cmd::Undo));
    CHECK(motion_lanes(r.p(), pat) ==
          ((1u << kLaneMacro0) | (1u << (kLaneMaster0 + 1)) | (1u << kLanePerfFx) | (1u << kLanePerfAmount)));
    CHECK(motion_valid(r.p()));
    // Pattern copy and clear take the lanes, undoably.
    r.send(cmd(Cmd::CopyPattern, 0, 0, 0, pat, pat + 1));
    CHECK(motion_lanes(r.p(), pat + 1) == motion_lanes(r.p(), pat));
    r.send(cmd(Cmd::Undo));
    CHECK(motion_lanes(r.p(), pat + 1) == 0);
    r.send(cmd(Cmd::ClearPattern, 0, 0, 0, pat));
    CHECK(motion_lanes(r.p(), pat) == 0);
    r.send(cmd(Cmd::Undo));
    CHECK(motion_lanes(r.p(), pat) != 0 && motion_valid(r.p()));
}

// --- the panel --------------------------------------------------------------------------------------

struct Panel {
    Rig r;
    step::StepMap map;
    std::vector<Command> sent;
    uint64_t now = 1000 * step::kMs;
    Panel() {
        map.set_sink({this, &Panel::push});
        sync();
    }
    static bool push(void* u, const Command& c) {
        auto* p = static_cast<Panel*>(u);
        p->sent.push_back(c);
        p->r.e->command(c);
        return true;
    }
    void sync() {
        r.to(r.e->frame() + 64);
        map.on_view(*r.v, now);
    }
    void ev(Control c, EventKind k, int v = 100) {
        ControlEvent e{};
        e.control = c;
        e.kind = k;
        e.value = int16_t(v);
        map.on_event(e, now);
        now += 30 * step::kMs;
        sync();
    }
    void tap(Control c) { ev(c, EventKind::Press); ev(c, EventKind::Release, 0); }
    const Command* last(Cmd t) const {
        for (auto it = sent.rbegin(); it != sent.rend(); ++it)
            if (it->type == t) return &*it;
        return nullptr;
    }
};

void test_panel() {
    Panel p;
    // DELETE + Q-Link touch on the track page: that knob's locks on the selected track.
    p.ev(Control::Delete, EventKind::Press);
    p.ev(qlink(2), EventKind::Touch);
    p.ev(qlink(2), EventKind::Untouch, 0);
    p.ev(Control::Delete, EventKind::Release, 0);
    const Command* c = p.last(Cmd::ClearLocks);
    CHECK(c && c->param == 2 && c->track == p.r.v->selected_track);
    // DELETE + REC: every lock of the selected track.
    p.ev(Control::Delete, EventKind::Press);
    p.tap(Control::Rec);
    p.ev(Control::Delete, EventKind::Release, 0);
    c = p.last(Cmd::ClearLocks);
    CHECK(c && c->param == -1);
    CHECK(!p.last(Cmd::RecordArm));   // not a REC press
    // MASTER: DELETE + touch clears that knob's lane; DELETE + REC every lane.
    p.tap(Control::Master);
    p.ev(Control::Delete, EventKind::Press);
    p.ev(qlink(1), EventKind::Touch);                   // WM7: MASTER Q2 is FILTER
    p.ev(qlink(1), EventKind::Untouch, 0);
    p.tap(Control::Rec);
    p.ev(Control::Delete, EventKind::Release, 0);
    const Command* lane = nullptr;
    int n = 0;
    for (const Command& x : p.sent)
        if (x.type == Cmd::ClearMotion) {
            if (!lane) lane = &x;
            n++;
        }
    CHECK(n == 2 && lane && lane->a == kLaneMaster0 && p.last(Cmd::ClearMotion)->a == -1);
    // Recording and playing on MASTER: touch holds the lane, let go ends it.
    p.tap(Control::Rec);
    p.tap(Control::Play);
    p.ev(qlink(5), EventKind::Touch);                   // WM7: MASTER Q6 is the kill EQ's LOW
    c = p.last(Cmd::LaneTouch);
    CHECK(c && c->a == kLaneMaster2 + 1 && c->b == 1);
    p.ev(qlink(5), EventKind::Untouch, 0);
    c = p.last(Cmd::LaneTouch);
    CHECK(c && c->b == 0);
    // Record page Q6: MOTION RES.
    p.tap(Control::Rec);
    p.ev(Control::Shift, EventKind::Press);
    p.tap(Control::Rec);
    p.ev(Control::Shift, EventKind::Release, 0);
    CHECK(p.map.knob_page() == step::KnobPage::Record);
    p.ev(qlink(5), EventKind::Turn, 2);
    c = p.last(Cmd::SetMotionRes);
    CHECK(c && c->a == 1 && p.r.p().motion.res == 1);
}

// --- no allocation -------------------------------------------------------------------------------

void test_noalloc() {
    Rig r;
    r.send(cmd(Cmd::SetStep, 4, 0, 0, 1));
    r.send(cmd(Cmd::SelectTrack, 4));
    r.play();
    run_blocks(*r.e, 8);
    g_forbid = true;
    g_allocs = 0;
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 1, 0));
    r.send(cmd(Cmd::MotionTouch, 4, 0, first_knob_param(), 1));
    r.send(cmd(Cmd::LaneTouch, 0, 0, 0, kLaneMaster0, 1));
    for (int b = 0; b < 800; b++) {
        if (b % 40 == 0) {
            r.send(cmd(Cmd::NudgeParam, 4, 0, first_knob_param(), 0, 0, 0.01f));
            r.send(cmd(Cmd::MasterNudge, 0, 0, kMFilter, 0, 0, 0.01f));
            r.send(cmd(Cmd::MacroSet, 0, 0, 0, 1, 1, 0.02f));
        }
        if (b == 300) r.send(cmd(Cmd::PerfFx, 0, 0, 0, 1, 80));
        if (b == 500) r.send(cmd(Cmd::PerfFx, 0, 0, 0, 0, 0));
        run_blocks(*r.e, 1);
        r.e->build_view(*r.v);
    }
    r.send(cmd(Cmd::RecordArm, 0, 0, 0, 0));
    r.send(cmd(Cmd::ClearLocks, 4, 0, -1));
    r.send(cmd(Cmd::ClearMotion, 0, 0, 0, -1));
    r.send(cmd(Cmd::Undo));
    run_blocks(*r.e, 400);
    g_forbid = false;
    CHECK(g_allocs == 0);
}

}  // namespace

int main() {
    test_store();
    test_file();
    test_lock_steps();
    test_master_lane();
    test_macro_lane_fine();
    test_perf_lane();
    test_clears();
    test_panel();
    test_noalloc();
    return finish("test_engine_capture");
}
