// Undo and redo: a session of edits undone to the start and redone to the end gives the same
// project byte for byte; a knob turn is one undo step; the ring forgets the oldest past 256.
#include <cmath>
#include <cstdlib>

#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

uint8_t* g_a = new uint8_t[kProjectFileMax];
uint8_t* g_b = new uint8_t[kProjectFileMax];

bool same(const Project& x, const Project& y) {
    const size_t n = project_bytes(x, g_a), m = project_bytes(y, g_b);
    return n == m && n > 0 && std::memcmp(g_a, g_b, n) == 0;
}

void test_kit_history() {
    auto* hist = new UndoRing;
    auto* project = new Project{};
    auto& p = *project;
    p.track_count = 8;
    auto& map = p.tracks[0].smap;
    std::strcpy(p.sample_path[0], "before.xpm");
    std::strcpy(p.sample_path[1], "after.xpm");
    std::strcpy(p.sample_path[2], "swap.wav");
    map.nzones = 1;
    const auto old = map;
    map.zones[0].slot = 1;
    hist->begin_group(UndoLabel::SampleAssign);
    hist->push_samples(p, 0, old, map);
    for (int i = 0; i < 128; ++i) {
        auto& x = p.xpads[i];
        x.active = 1;
        x.note = uint8_t(i);
        x.lo = 80;
        x.replacement = 2;
    }
    hist->push_kit_pads(p, 0, false);
    for (auto& x : p.xpads) x = {};
    p.xpads[0].active = p.xpads[0].program = 1;
    p.xpads[0].note = 36;
    hist->push_kit_pads(p, 0, true);
    int touched = -1;
    std::strcpy(p.sample_path[2], "other.wav");
    CHECK(!hist->undo(p, touched));   // do not restore half a kit or alias another sound
    CHECK(hist->depth() == 1 && map.zones[0].slot == 1 && p.xpads[0].note == 36);
    std::strcpy(p.sample_path[3], "swap.wav");
    CHECK(hist->undo(p, touched));
    CHECK(map.zones[0].slot == 0);
    for (int i = 0; i < 128; ++i)
        CHECK(p.xpads[i].active && p.xpads[i].note == i && p.xpads[i].replacement == 3);
    CHECK(hist->redo(p, touched));
    CHECK(map.zones[0].slot == 1 && p.xpads[0].note == 36 && !p.xpads[1].active);
    // Expiring the first record must retire the entire multi-record recall.
    for (int i = 0; i < UndoRing::kSize - 2; ++i) hist->push_tempo(100, 110, i + 1, 0);
    CHECK(hist->depth() == UndoRing::kSize - 2);
    delete project;
    delete hist;
}

void test_round_trip() {
    Engine* e = make_engine();
    Project* start = new Project(e->project());
    const Command edits[] = {
        cmd(Cmd::ToggleStep, 0, 1), cmd(Cmd::ToggleStep, 0, 0),                 // add one, remove one
        cmd(Cmd::SetStepNote, 4, 9, 0, 50), cmd(Cmd::NudgeLock, 4, 9, 4, 0, 0, 0.2f),
        cmd(Cmd::NudgeLock, 4, 9, kPVelocity, 0, 0, 0.1f), cmd(Cmd::ClearLock, 4, 9, 4),
        cmd(Cmd::SetParam, 5, 0, 12, 0, 0, 0.9f), cmd(Cmd::ResetParam, 5, 0, 12),
        cmd(Cmd::SetMachine, 6, 0, 0, int(MachineId::Perc)), cmd(Cmd::SetTrackLength, 7, 0, 0, 7),
        cmd(Cmd::ClearTrack, 2), cmd(Cmd::CopyTrack, 0, 0, 0, 3), cmd(Cmd::CopyStep, 1, 4, 0, 6),
        cmd(Cmd::SceneEditParam, 1, 0, 4, 0, 0, 0.3f), cmd(Cmd::ClearPattern, 0, 0, 0, 3),
        cmd(Cmd::CopyPattern, 0, 0, 0, 0, 9), cmd(Cmd::NudgeParam, 0, 0, kPSteps, 0, 0, 0.2f),
    };
    const int n = int(sizeof edits / sizeof edits[0]);
    for (const Command& c : edits) {
        e->command(c);
        run_blocks(*e, 1);
    }
    Project* end = new Project(e->project());
    CHECK(!same(*start, *end));
    CHECK(e->undo_depth() == n);
    for (int i = 0; i < n; i++) e->command(cmd(Cmd::Undo));
    CHECK(e->undo_depth() == 0);
    CHECK(e->redo_depth() == n);
    CHECK(same(e->project(), *start));
    e->command(cmd(Cmd::Undo));   // nothing left: harmless
    for (int i = 0; i < n; i++) e->command(cmd(Cmd::Redo));
    CHECK(same(e->project(), *end));
    CHECK(e->redo_depth() == 0);
    // A new edit after an undo drops the redo branch.
    e->command(cmd(Cmd::Undo));
    e->command(cmd(Cmd::ToggleStep, 1, 1));
    CHECK(e->redo_depth() == 0);
    delete start;
    delete end;
    delete e;
}

void test_knob_turn_is_one_step() {
    Engine* e = make_engine();
    const float before = e->project().tracks[0].params[4];
    for (int i = 0; i < 100; i++) {
        e->command(cmd(Cmd::NudgeParam, 0, 0, 4, 0, 0, 0.002f));
        run_blocks(*e, 2);
    }
    CHECK(e->undo_depth() == 1);
    e->command(cmd(Cmd::Undo));
    CHECK(e->project().tracks[0].params[4] == before);
    // A second turn more than a second later is its own step.
    e->command(cmd(Cmd::NudgeParam, 0, 0, 4, 0, 0, 0.01f));
    run_blocks(*e, 44100 / 64 + 2);
    e->command(cmd(Cmd::NudgeParam, 0, 0, 4, 0, 0, 0.01f));
    CHECK(e->undo_depth() == 2);
    delete e;
}

void test_ring_limit() {
    Engine* e = make_engine(false);
    for (int i = 0; i < 300; i++) e->command(cmd(Cmd::ToggleStep, i % 8, i % 32));
    CHECK(e->undo_depth() == UndoRing::kSize);
    for (int i = 0; i < 300; i++) e->command(cmd(Cmd::Undo));
    CHECK(e->undo_depth() == 0);
    CHECK(e->redo_depth() == UndoRing::kSize);
    delete e;
}


// Live editing: a Q-Link turned while steps are held is one undo step however many steps are held
// and however many detents it moves; so is a step-field turn and the STEPS (track length) knob.
void test_turns_on_held_steps() {
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::PlayFromTop));
    e->command(cmd(Cmd::SetStep, 0, 3, 0, 1));
    e->command(cmd(Cmd::SetStep, 0, 7, 0, 1));
    const int d0 = e->undo_depth();
    Project* start = new Project(e->project());
    for (int i = 0; i < 40; i++) {   // two held steps, the surface sends one NudgeLock per step per detent
        e->command(cmd(Cmd::NudgeLock, 0, 3, 4, 0, 0, 0.01f));
        e->command(cmd(Cmd::NudgeLock, 0, 7, 4, 0, 0, 0.01f));
        run_blocks(*e, 3);
    }
    CHECK(e->undo_depth() == d0 + 1);
    CHECK(step_at(e->project(), 0, 0, 3).nlocks == 1);
    CHECK(step_at(e->project(), 0, 0, 7).nlocks == 1);
    Project* locked = new Project(e->project());
    e->command(cmd(Cmd::Undo));
    CHECK(same(e->project(), *start));
    e->command(cmd(Cmd::Redo));
    CHECK(same(e->project(), *locked));
    // Another parameter is another gesture.
    e->command(cmd(Cmd::NudgeLock, 0, 3, 5, 0, 0, 0.1f));
    e->command(cmd(Cmd::NudgeLock, 0, 7, 5, 0, 0, 0.1f));
    CHECK(e->undo_depth() == d0 + 2);
    // A step-field turn on both held steps: one more.
    for (int i = 0; i < 10; i++) {
        e->command(cmd(Cmd::NudgeStepField, 0, 3, int(StepField::Prob), -5));
        e->command(cmd(Cmd::NudgeStepField, 0, 7, int(StepField::Prob), -5));
        run_blocks(*e, 2);
    }
    CHECK(e->undo_depth() == d0 + 3);
    CHECK(step_at(e->project(), 0, 0, 7).prob == 50);
    e->command(cmd(Cmd::Undo));
    CHECK(step_at(e->project(), 0, 0, 3).prob == 100);
    CHECK(step_at(e->project(), 0, 0, 7).prob == 100);
    e->command(cmd(Cmd::Redo));
    // The same turn after more than a second is a new undo step.
    run_blocks(*e, 44100 / 64 + 2);
    e->command(cmd(Cmd::NudgeLock, 0, 3, 5, 0, 0, 0.1f));
    CHECK(e->undo_depth() == d0 + 4);
    // An edit between two turns ends the gesture.
    e->command(cmd(Cmd::ToggleStep, 0, 12));
    e->command(cmd(Cmd::NudgeLock, 0, 3, 5, 0, 0, 0.1f));
    CHECK(e->undo_depth() == d0 + 6);
    // The STEPS knob: 8 steps shorter in one turn, one undo step.
    const int len = e->project().patterns[0].tracks[0].length;
    const int d1 = e->undo_depth();
    for (int i = 0; i < 8; i++) {
        e->command(cmd(Cmd::NudgeParam, 0, 0, kPSteps, 0, 0, -1.0f / float(kMaxSteps) - 1e-4f));
        run_blocks(*e, 2);
    }
    CHECK(e->project().patterns[0].tracks[0].length == len - 8);
    CHECK(e->undo_depth() == d1 + 1);
    e->command(cmd(Cmd::Undo));
    CHECK(e->project().patterns[0].tracks[0].length == len);
    // SetTrackLength (a pad) stays one step each.
    e->command(cmd(Cmd::SetTrackLength, 0, 0, 0, 5));
    e->command(cmd(Cmd::SetTrackLength, 0, 0, 0, 6));
    CHECK(e->undo_depth() == d1 + 2);
    delete start;
    delete locked;
    delete e;
}

// CopyStepTo: a step with its locks onto another track; undoable; bad targets do nothing.
void test_copy_step_to() {
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::SetStepNote, 0, 2, 0, 48));
    e->command(cmd(Cmd::NudgeLock, 0, 2, 4, 0, 0, 0.3f));
    const Step src = step_at(e->project(), 0, 0, 2);
    const int d0 = e->undo_depth();
    e->command(cmd(Cmd::CopyStepTo, 0, 2, 0, 3, 9));
    const Step& dst = step_at(e->project(), 0, 3, 9);
    CHECK(std::memcmp(&dst, &src, sizeof src) == 0);
    CHECK(e->undo_depth() == d0 + 1);
    e->command(cmd(Cmd::Undo));
    CHECK(step_at(e->project(), 0, 3, 9).empty());
    e->command(cmd(Cmd::Redo));
    CHECK(step_at(e->project(), 0, 3, 9).note == 48);
    e->command(cmd(Cmd::CopyStepTo, 0, 2, 0, 3, 9));     // same content: no new undo step
    e->command(cmd(Cmd::CopyStepTo, 0, 2, 0, 0, 2));     // onto itself
    e->command(cmd(Cmd::CopyStepTo, 0, 2, 0, 60, 2));    // track not active
    e->command(cmd(Cmd::CopyStepTo, 0, 2, 0, 1, kTrackSteps));   // no step 65 (SQ3: 33-64 are there)
    CHECK(e->undo_depth() == d0 + 1);
    delete e;
}

const char* toast_of(Engine& e) {
    static EngineView* v = new EngineView;
    e.build_view(*v);
    return v->toast;
}

// UNDO's toast names what came back (11 §4 item 2): a label per undo group.
void test_undo_toast_names() {
    Engine* e = make_engine();
    e->command(cmd(Cmd::ClearPattern, 0, 0, 0, 3));
    e->command(cmd(Cmd::Undo));
    CHECK(std::strcmp(toast_of(*e), "Undo: clear pattern A4") == 0);
    e->command(cmd(Cmd::Redo));
    CHECK(std::strcmp(toast_of(*e), "Redo: clear pattern A4") == 0);
    e->command(cmd(Cmd::CopyPattern, 0, 0, 0, 0, 9));
    e->command(cmd(Cmd::Undo));
    CHECK(std::strcmp(toast_of(*e), "Undo: copy to pattern B2") == 0);
    e->command(cmd(Cmd::ClearTrack, 2));
    e->command(cmd(Cmd::Undo));
    CHECK(std::strcmp(toast_of(*e), "Undo: clear track 3") == 0);
    e->command(cmd(Cmd::ToggleStep, 1, 4));
    e->command(cmd(Cmd::Undo));
    CHECK(std::strcmp(toast_of(*e), "Undo: step 5, track 2") == 0);
    e->command(cmd(Cmd::SetMachine, 6, 0, 0, int(MachineId::Perc)));
    e->command(cmd(Cmd::Undo));
    CHECK(std::strcmp(toast_of(*e), "Undo: track 7 machine") == 0);
    e->command(cmd(Cmd::SceneCapture, 0, 0, 0, 1));
    e->command(cmd(Cmd::Undo));
    CHECK(std::strcmp(toast_of(*e), "Undo: scene 2 capture") == 0);
    // A knob turn: the parameter's name and the value it is back at.
    char want[64];
    const float before = e->project().tracks[4].params[4];
    e->command(cmd(Cmd::NudgeParam, 4, 0, 4, 0, 0, 0.1f));
    e->command(cmd(Cmd::Undo));
    char text[kNameLen];
    param_text(track_machine(e->project(), 4), 4, before, text, sizeof text);
    std::snprintf(want, sizeof want, "Undo: T5 %s %s", param_def(track_machine(e->project(), 4), 4).name, text);
    CHECK(std::strcmp(toast_of(*e), want) == 0);
    e->command(cmd(Cmd::Undo));
    e->command(cmd(Cmd::Undo));
    e->command(cmd(Cmd::Undo));
    e->command(cmd(Cmd::Undo));
    e->command(cmd(Cmd::Undo));
    e->command(cmd(Cmd::Undo));
    e->command(cmd(Cmd::Undo));
    CHECK(std::strcmp(toast_of(*e), "Nothing to undo") == 0);
    delete e;
}

// Tempo is undoable, one step per gesture (D5): a tap series, a jog turn, a pause starts a new one.
void test_tempo_gesture() {
    Engine* e = make_engine();
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 120.0f));
    run_blocks(*e, int(Engine::kTempoGesture / Engine::kBlock) + 2);
    const int d0 = e->undo_depth();
    // A jog turn: twelve detents, one step.
    for (int i = 0; i < 12; i++) {
        e->command(cmd(Cmd::NudgeTempo, 0, 0, 0, 0, 0, 1.0f));
        run_blocks(*e, 100);   // ~0.15 s apart
    }
    CHECK(e->project().bpm == 132.0f);
    CHECK(e->undo_depth() == d0 + 1);
    run_blocks(*e, int(Engine::kTempoGesture / Engine::kBlock) + 2);
    // A tap series at 100 BPM (0.6 s apart): one more step.
    for (int i = 0; i < 4; i++) {
        e->command(cmd(Cmd::Tap));
        run_blocks(*e, int(0.6 * 44100.0 / Engine::kBlock));
    }
    CHECK(std::fabs(e->project().bpm - 100.0f) < 1.0f);
    CHECK(e->undo_depth() == d0 + 2);
    e->command(cmd(Cmd::Undo));
    CHECK(e->project().bpm == 132.0f);
    CHECK(std::strcmp(toast_of(*e), "Undo: tempo 132.0 BPM") == 0);
    e->command(cmd(Cmd::Undo));
    CHECK(e->project().bpm == 120.0f);
    e->command(cmd(Cmd::Redo));
    CHECK(e->project().bpm == 132.0f);
    CHECK(std::strcmp(toast_of(*e), "Redo: tempo 132.0 BPM") == 0);
    // A single tap changes nothing: no step.
    const int d1 = e->undo_depth();
    run_blocks(*e, int(Engine::kTempoGesture / Engine::kBlock) + 2);
    e->command(cmd(Cmd::Tap));
    CHECK(e->undo_depth() == d1);
    delete e;
}
}  // namespace

int main() {
    test_undo_toast_names();
    test_tempo_gesture();
    test_kit_history();
    test_round_trip();
    test_knob_turn_is_one_step();
    test_ring_limit();
    test_turns_on_held_steps();
    test_copy_step_to();
    return finish("test_engine_undo");
}
