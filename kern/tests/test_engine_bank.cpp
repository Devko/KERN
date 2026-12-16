// The PERFORM bank and the 8 stored scenes (the STRATA port: core/macros.hpp,
// engine/perform_bank.cpp).
//   - a macro sweeps from the live value to its end, never over a lock, and the learning macro is
//     left out;
//   - learning: the turns are heard, refused past four, go back when it ends, and become the ends;
//     a cancel keeps the macro; MASTER bank targets work like track ones;
//   - scenes: a pick moves the crossfader's end to a stored scene, swaps when it is at the other
//     end, waits for the launch line only when the side is heard; edits and captures land in the
//     stored scene at that side;
//   - all of it saves and loads, and a new project writes no PRFM chunk.
#include <cmath>
#include <cstring>

#include "core/macros.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

EngineView* g_v = new EngineView;
constexpr int kParam = 2;   // a continuous KICK parameter on track 1 (the empty project's KICK)

bool near(float a, float b, float tol = 1e-4f) { return std::fabs(a - b) <= tol; }

const char* toast_of(Engine& e) {
    e.build_view(*g_v);
    return g_v->toast;
}

void view(Engine& e) {
    run_blocks(e, 1);
    e.build_view(*g_v);
}

void test_arithmetic() {
    CHECK(macro_sweep(0.2f, 0.8f, 0.0f) == 0.2f && near(macro_sweep(0.2f, 0.8f, 0.5f), 0.5f));
    CHECK(near(macro_sweep(0.6f, 0.1f, 1.0f), 0.1f));   // an end below: the knob closes it
    Project* p = new Project;
    project_init(*p);
    MacroTarget& x = p->macros[1].targets[2];
    x.on = 1;
    x.track = 3;
    x.param = 4;
    x.high = 1.0f;
    float v[kAddrs] = {};
    v[4] = 0.5f;
    macro_apply_track(*p, 3, v, 0);
    CHECK(v[4] == 0.5f);                                // at 0 it writes what is there
    p->macro_pos[1] = 0.5f;
    macro_apply_track(*p, 3, v, 0);
    CHECK(near(v[4], 0.75f));
    v[4] = 0.5f;
    macro_apply_track(*p, 3, v, 1u << 4);
    CHECK(v[4] == 0.5f);                                // a lock wins
    macro_apply_track(*p, 3, v, 0, 1);
    CHECK(v[4] == 0.5f);                                // the learning macro is left out
    macro_apply_track(*p, 2, v, 0);
    CHECK(v[4] == 0.5f);                                // another track
    x.param = kPSteps;
    CHECK(!macro_target_usable(x, 8));                  // STEPS is not a macro's
    x.param = 4;
    x.track = 9;
    CHECK(!macro_target_usable(x, 8) && macro_target_usable(x, 16));
    CHECK(macro_count(p->macros[1], 16) == 1 && macro_count(p->macros[0], 16) == 0);
    CHECK(macros_active(*p));
    float m[kMasterParams] = {}, m2[kMaster2Params] = {};
    x.track = kMacroMaster2;
    x.param = kM2Low;
    x.high = 0.0f;                                      // a macro that kills the lows
    m2[kM2Low] = 0.5f;
    p->macro_pos[1] = 1.0f;
    macro_apply_master(*p, m, m2);
    CHECK(m2[kM2Low] == 0.0f && m[0] == 0.0f);
    delete p;
}

void test_xy_live() {
    Engine* e = make_engine(false);
    view(*e);
    const float orig = g_v->params[kParam].base;
    const auto xy = [&](int op, int a) { e->command(cmd(Cmd::XyLayout, 0, 0, op, a, 1)); };
    xy(0, 1);
    xy(1, 1);
    for (int i = 0; i < 8; ++i) e->command(cmd(Cmd::SetParam, i, 0, kParam, 0, 0, .91f));
    view(*e);
    CHECK(g_v->xy_learning == 1 && near(g_v->params[kParam].value, .91f));
    CHECK(near(g_v->params[kParam].base, orig)); // preview must never enter a save
    xy(1, 2);
    e->command(cmd(Cmd::MasterNudge, 0, 0, kMFilter, 0, 1, .2f));
    xy(1, 0);
    view(*e);
    CHECK(g_v->xy_slot == 1 && !g_v->xy_learning && g_v->xy_target[1][0].on);
    CHECK(near(g_v->params[kParam].value, orig));
    for (int i = 0; i < 8; ++i) CHECK(g_v->xy_target[0][i].on && g_v->xy_target[0][i].track == i);
    e->command(cmd(Cmd::XyFx, 0, 0, 0, 1, 1000, 1.f));
    view(*e);
    CHECK(near(g_v->params[kParam].value, .91f) && near(g_v->master[kMFilter].value, .2f));
    xy(2, 1);
    e->command(cmd(Cmd::XyFx));
    view(*e);
    CHECK(g_v->xy_on && near(g_v->params[kParam].value, .91f));
    xy(2, 0);
    e->command(cmd(Cmd::XyFx));
    view(*e);
    CHECK(!g_v->xy_on && !near(g_v->params[kParam].value, orig));
    run_blocks(*e, 64);
    view(*e);
    CHECK(near(g_v->params[kParam].value, orig));
    xy(3, 0); xy(4, 0);
    view(*e);
    CHECK(g_v->xy_target[0][0].curve && g_v->xy_target[0][0].mode);
    xy(6, 0);
    view(*e);
    CHECK(!g_v->xy_target[0][0].on);
    const float prior_level = g_v->params[kPVolume].base;
    xy(1, 1);
    e->command(cmd(Cmd::SetLevel, 0, 0, 0, 0, 0, .13f));
    e->command(cmd(Cmd::NudgePan, 0, 0, 0, 0, 0, .1f));
    e->command(cmd(Cmd::SetSend, 0, 0, 0, 2, 0, .32f));
    e->command(cmd(Cmd::FxSet, 0, 0, kFxTgtSendD, 64));
    xy(1, 0);
    view(*e);
    CHECK(near(g_v->params[kPVolume].base, prior_level));
    CHECK(g_v->xy_target[0][0].on && g_v->xy_target[0][0].param == kPVolume);
    CHECK(g_v->xy_target[0][1].on && g_v->xy_target[0][1].param == kPPan);
    CHECK(g_v->xy_target[0][2].on && g_v->xy_target[0][2].param == kPChorus);
    CHECK(g_v->xy_target[0][3].on && g_v->xy_target[0][3].param == kAddrs);
    xy(1, 1);
    e->command(cmd(Cmd::SetLevel, 0, 0, 0, 0, 0, .88f));
    view(*e);
    CHECK(g_v->xy_replaced[0][0] && g_v->xy_replaced[3][0] && !g_v->xy_replaced[4][0]);
    CHECK(near(g_v->xy_target[0][0].high, .88f));
    xy(1, 3);
    view(*e);
    CHECK(!g_v->xy_replaced[0][0]);
    CHECK(near(g_v->xy_target[0][0].high, .13f));
    delete e;
}

void test_learn() {
    Engine* e = make_engine(false);
    view(*e);
    const float orig = g_v->params[kParam].base;
    const float morig = g_v->master[kMFilter].base;
    e->command(cmd(Cmd::MacroLearn, 0, 0, 0, 1, 2));
    e->command(cmd(Cmd::SetParam, 0, 0, kParam, 0, 0, 0.9f));
    e->command(cmd(Cmd::MasterNudge, 0, 0, kMFilter, 0, 0, 0.3f));
    view(*e);
    CHECK(g_v->macro_learn == 2 && g_v->macro_learn_count == 2);
    CHECK(g_v->learn_track[0] == 0 && g_v->learn_param[0] == kParam);   // what it caught, for the screen
    CHECK(g_v->learn_track[1] == kMacroMaster && g_v->learn_param[1] == kMFilter);
    CHECK(g_v->perf_glide_pos == 1.0f);   // no effect gliding
    CHECK(near(g_v->params[kParam].value, 0.9f));       // heard while it learns
    CHECK(near(g_v->master[kMFilter].value, morig + 0.3f));
    e->command(cmd(Cmd::MacroLearn, 0, 0, 0, 0));       // done: back, and the ends kept
    view(*e);
    CHECK(g_v->macro_learn == -1);
    CHECK(near(g_v->params[kParam].base, orig) && near(g_v->params[kParam].value, orig));
    CHECK(near(g_v->master[kMFilter].value, morig));
    CHECK(g_v->macro_count[2] == 2 && g_v->macro_track[2][0] == 0 && g_v->macro_param[2][0] == kParam);
    CHECK(g_v->macro_track[2][1] == kMacroMaster && g_v->macro_param[2][1] == kMFilter);
    CHECK(g_v->macro_track[2][2] == 0xFF);
    CHECK(std::strcmp(g_v->toast, "Macro 3: 2 targets") == 0);
    // The knob: top = the learnt sound, half way = half way, from where the knob is now.
    e->command(cmd(Cmd::MacroSet, 0, 0, 0, 2, 0, 1.0f));
    view(*e);
    CHECK(near(g_v->macro_pos[2], 1.0f));
    CHECK(near(g_v->params[kParam].value, 0.9f) && near(g_v->params[kParam].base, orig));
    CHECK(near(g_v->master[kMFilter].value, morig + 0.3f) && near(g_v->master[kMFilter].base, morig));
    e->command(cmd(Cmd::MacroSet, 0, 0, 0, 2, 1, -0.5f));   // a delta
    view(*e);
    CHECK(near(g_v->params[kParam].value, orig + (0.9f - orig) * 0.5f));
    e->command(cmd(Cmd::SetParam, 0, 0, kParam, 0, 0, 0.1f));   // the knob moves the live value
    view(*e);
    CHECK(near(g_v->params[kParam].value, 0.1f + (0.9f - 0.1f) * 0.5f));

    // Four targets at most; the fifth turn is refused and changes nothing.
    e->command(cmd(Cmd::MacroLearn, 0, 0, 0, 1, 4));
    for (int i = 0; i < 5; i++) e->command(cmd(Cmd::NudgeParam, 0, 0, 3 + i, 0, 0, 0.1f));
    view(*e);
    CHECK(g_v->macro_learn_count == 4);
    CHECK(std::strstr(g_v->toast, "has 4 targets") != nullptr);
    const float fifth = g_v->params[7].value;
    e->command(cmd(Cmd::MacroLearn, 0, 0, 0, 2));       // cancel: back, macro unchanged
    view(*e);
    CHECK(g_v->macro_count[4] == 0 && g_v->params[7].value == fifth);
    CHECK(std::strcmp(g_v->toast, "Macro 5 learn cancelled") == 0);
    // Touched but not moved: no target.
    e->command(cmd(Cmd::MacroLearn, 0, 0, 0, 1, 5));
    e->command(cmd(Cmd::NudgeParam, 0, 0, 4, 0, 0, 0.0f));
    e->command(cmd(Cmd::MacroLearn, 0, 0, 0, 0));
    CHECK(std::strcmp(toast_of(*e), "Macro 6 unchanged") == 0);
    e->command(cmd(Cmd::MacroClear, 0, 0, 0, 2));
    view(*e);
    CHECK(g_v->macro_count[2] == 0 && near(g_v->params[kParam].value, 0.1f));
    // A learn is not undone (no record), and a project switch ends it.
    e->command(cmd(Cmd::MacroLearn, 0, 0, 0, 1, 1));
    e->command(cmd(Cmd::Undo));
    view(*e);
    CHECK(g_v->macro_learn == 1);
    delete e;
}

void test_scenes() {
    Engine* e = make_engine(false);
    view(*e);
    CHECK(g_v->scene_ab[0] == 0 && g_v->scene_ab[1] == 1 && g_v->scene_slots_used == 0);
    CHECK(g_v->scene_pick_side == -1);
    // Stopped: a pick is at once. Capture lands in the stored scene at that side.
    e->command(cmd(Cmd::ScenePick, 0, 0, 0, 0, 5));
    e->command(cmd(Cmd::SceneCapture, 0, 0, 0, 0));
    view(*e);
    CHECK(g_v->scene_ab[0] == 5 && g_v->scene_slots_used == (1u << 5) && (g_v->scene_used & 1u));
    CHECK(std::strcmp(g_v->toast, "Scene 6 captured") == 0);
    e->command(cmd(Cmd::Undo));
    CHECK(std::strcmp(toast_of(*e), "Undo: scene 6 capture") == 0);
    e->command(cmd(Cmd::Redo));
    // Editing B edits the scene at B, not stored scene 1.
    e->command(cmd(Cmd::ScenePick, 0, 0, 0, 1, 4));
    e->command(cmd(Cmd::SceneEditParam, 0, 0, kParam, 1, 0, 0.2f));
    CHECK(scene_has(e->project(), 4, 0, kParam) && !scene_has(e->project(), 1, 0, kParam));
    view(*e);
    CHECK(g_v->scene_value[1][kParam] >= 0.0f);
    // The morph is between the picked scenes: full B plays stored scene 4's value.
    const float b_value = e->project().scenes[4].value[0][kParam];
    e->command(cmd(Cmd::Crossfader, 0, 0, 0, 0, 0, 1.0f));
    view(*e);
    CHECK(near(g_v->params[kParam].value, b_value));
    // A scene already at the other end swaps.
    e->command(cmd(Cmd::ScenePick, 0, 0, 0, 0, 4));
    view(*e);
    CHECK(g_v->scene_ab[0] == 4 && g_v->scene_ab[1] == 5);
    CHECK(std::strcmp(g_v->toast, "Scenes swapped: A 5, B 6") == 0);
    // Out of range: refused.
    e->command(cmd(Cmd::ScenePick, 0, 0, 0, 0, 8));
    e->command(cmd(Cmd::ScenePick, 0, 0, 0, 2, 1));
    view(*e);
    CHECK(g_v->scene_ab[0] == 4 && g_v->scene_ab[1] == 5);

    // Playing, 1-bar launch quantize, fader at B: picking B waits for the line, A does not.
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 30);
    e->command(cmd(Cmd::ScenePick, 0, 0, 0, 1, 2));
    e->command(cmd(Cmd::ScenePick, 0, 0, 0, 0, 7));
    view(*e);
    CHECK(g_v->scene_ab[1] == 5 && g_v->scene_pick_side == 1 && g_v->scene_pick_slot == 2);
    CHECK(g_v->scene_ab[0] == 7);
    const int bar = int(44100.0 * 60.0 / 124.0 * 4.0 / Engine::kBlock) + 2;
    run_blocks(*e, bar);
    e->build_view(*g_v);
    CHECK(g_v->scene_ab[1] == 2 && g_v->scene_pick_side == -1);
    // SHIFT (param 1): now.
    e->command(cmd(Cmd::ScenePick, 0, 0, 1, 1, 3));
    view(*e);
    CHECK(g_v->scene_ab[1] == 3);
    // The same scene again cancels a waiting pick.
    e->command(cmd(Cmd::ScenePick, 0, 0, 0, 1, 6));
    e->command(cmd(Cmd::ScenePick, 0, 0, 0, 1, 3));
    view(*e);
    CHECK(g_v->scene_pick_side == -1 && g_v->scene_ab[1] == 3);
    // STOP lands a waiting pick.
    e->command(cmd(Cmd::ScenePick, 0, 0, 0, 1, 6));
    e->command(cmd(Cmd::Stop));
    view(*e);
    CHECK(g_v->scene_ab[1] == 6 && g_v->scene_pick_side == -1);
    delete e;
}

void test_file() {
    Engine* e = make_engine(false);
    static uint8_t buf[kProjectFileMax];
    size_t n = project_bytes(e->project(), buf);
    bool prfm = false;
    for (size_t i = 0; i + 4 <= n; i++) prfm = prfm || std::memcmp(buf + i, "PRFM", 4) == 0;
    CHECK(n > 0 && !prfm);                              // a new project: no chunk
    e->command(cmd(Cmd::ScenePick, 0, 0, 0, 0, 6));
    e->command(cmd(Cmd::SceneCapture, 0, 0, 0, 0));
    e->command(cmd(Cmd::MacroLearn, 0, 0, 0, 1, 7));
    e->command(cmd(Cmd::SetParam, 0, 0, kParam, 0, 0, 0.95f));
    e->command(cmd(Cmd::Master2Set, 0, 0, kM2High, 0, 0, 0.0f));
    e->command(cmd(Cmd::MacroLearn, 0, 0, 0, 0));
    e->command(cmd(Cmd::MacroSet, 0, 0, 0, 7, 0, 0.25f));
    n = project_bytes(e->project(), buf);
    Project* q = new Project;
    CHECK(project_read(*q, buf, n));
    const Project& p = e->project();
    CHECK(q->scene_ab[0] == 6 && q->scene_ab[1] == 1);
    CHECK(std::memcmp(q->scenes[6].mask, p.scenes[6].mask, sizeof(uint32_t) * p.track_count) == 0);
    CHECK(q->scenes[6].value[0][kParam] == p.scenes[6].value[0][kParam]);
    CHECK(near(q->macro_pos[7], 0.25f));
    CHECK(q->macros[7].targets[0].on && q->macros[7].targets[0].track == 0 && near(q->macros[7].targets[0].high, 0.95f));
    CHECK(q->macros[7].targets[1].track == kMacroMaster2 && q->macros[7].targets[1].param == kM2High);
    CHECK(q->macros[7].targets[1].high == 0.0f && !q->macros[7].targets[2].on);
    // A file from before (no PRFM): A and B are stored scenes 1 and 2.
    project_init(*q);
    CHECK(q->scene_ab[0] == 0 && q->scene_ab[1] == 1 && !macros_active(*q));
    delete q;
    delete e;
}

// Everything a project can hold still fits the file buffer: 64 tracks, the whole step pool full
// of locked steps with every performance field set (SQ3: 4096 pages, 65536 steps), every stored
// scene on every track.
void test_worst_case_fits() {
    Project* p = new Project;
    project_init(*p);
    p->track_count = kMaxTracks;
    TrackPattern* tp = new TrackPattern;
    track_pattern_clear(*tp);
    tp->length = kTrackSteps;
    tp->speed = kSpeedHalf;
    tp->mode = kPlayPing;
    for (Step& s : tp->steps) {
        s.flags = kStepTrig;
        s.prob = 50;
        s.cond = 3;
        s.micro = -5;
        s.retrig = 4;
        s.retrig_mode = 0x12;
        for (int l = 0; l < kMaxLocks; l++) step_set_lock(s, l, 0.5f);
    }
    int filled = 0;
    for (int pat = 0; pat < kPatternSlots && pool_free_pages(*p) >= kTrackPages; pat++)
        for (int t = 0; t < kMaxTracks && pool_free_pages(*p) >= kTrackPages; t++) {
            CHECK(track_put(*p, pat, t, *tp));
            filled++;
        }
    CHECK(filled * kTrackPages == kStepPages && pool_free_pages(*p) == 0 && pool_valid(*p));
    // One more step finds the pool full: refused, counted, nothing else moves.
    Step& sink = step_at(*p, kPatternSlots - 1, kMaxTracks - 1, 0);
    CHECK(&sink == &p->pool.sink && p->pool.fails == 1 && pool_valid(*p));
    delete tp;
    for (int sc = 0; sc < kSceneSlots; sc++)
        for (int t = 0; t < kMaxTracks; t++) {
            p->scenes[sc].mask[t] = 0xFFFFFFFFu;
            p->scenes[sc].machine[t] = 1;
        }
    static uint8_t buf[kProjectFileMax];
    const size_t n = project_write(*p, buf, kProjectFileMax);
    CHECK(n > 0);
    Project* q = new Project;   // and reads back whole
    CHECK(project_read(*q, buf, n) && q->pool.used == uint32_t(kStepPages) && pool_valid(*q));
    CHECK(std::memcmp(&step_get(*q, 63, 63, 63), &step_get(*p, 63, 63, 63), sizeof(Step)) == 0);
    delete q;
    delete p;
}

}  // namespace

int main() {
    test_arithmetic();
    test_xy_live();
    test_learn();
    test_scenes();
    test_file();
    test_worst_case_fits();
    return finish("test_engine_bank");
}
