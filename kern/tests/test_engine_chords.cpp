// Chords on a step (SQ16, docs/concept/43-chords-on-steps.md): the Step helpers, StepChord and
// SetStepNote, what a chord step plays (every note on a poly machine, the lowest on the others), a
// chord recorded from keys struck together, DELETE + key taking one note out, the project file and
// undo.
#include <algorithm>
#include <cmath>
#include <vector>

#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

EngineView* g_view = new EngineView;

void test_helpers() {
    Step s{};
    s.flags = kStepTrig;
    s.note = 60;
    CHECK(step_chord_size(s) == 0 && !step_chord_edit(s, 60, 0));       // the only note stays
    CHECK(step_chord_edit(s, 67, 0) && step_chord_edit(s, 64, 1));
    CHECK(s.note == 60 && s.chord[0] == 4 && s.chord[1] == 7 && s.chord[2] == 0 && step_chord_size(s) == 2);
    CHECK(!step_chord_edit(s, 64, 1));                                   // add what is there: nothing
    CHECK(step_chord_edit(s, 64, 0) && step_chord_size(s) == 1 && s.chord[0] == 7);   // toggle takes it out
    CHECK(step_chord_edit(s, 48, 1) && s.note == 48 && s.chord[0] == 12 && s.chord[1] == 19);   // a lower note is the new lowest
    CHECK(step_chord_edit(s, 48, 2) && s.note == 60 && s.chord[0] == 7 && step_chord_size(s) == 1);   // and out again
    CHECK(step_chord_edit(s, 64, 1) && step_chord_edit(s, 70, 1) && step_chord_edit(s, 72, 1));
    CHECK(step_chord_size(s) == 4 && !step_chord_edit(s, 74, 1));        // five notes: full
    int n[5];
    CHECK(step_notes(s, n) == 5 && n[0] == 60 && n[1] == 64 && n[2] == 67 && n[3] == 70 && n[4] == 72);
    CHECK(step_has_note(s, 70) && !step_has_note(s, 71));
    const int one = 50;
    step_set_notes(s, &one, 1);
    CHECK(s.note == 50 && step_chord_size(s) == 0);
    const int many[] = {127, 100, 100, 3};
    step_set_notes(s, many, 4);
    CHECK(s.note == 3 && s.chord[0] == 97 && s.chord[1] == 124 && s.chord[2] == 0);
}

Engine* poly_engine() {
    Engine* e = make_engine(false);
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 120.0f));
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::VaPoly)));   // track 0: plays chords
    e->command(cmd(Cmd::SetMachine, 1, 0, 0, int(MachineId::Va)));       // track 1: mono
    run_blocks(*e, 2);
    return e;
}

std::vector<int> latest(const Engine& e, int count) {
    std::vector<int> v;
    for (int k = 0; k < count; k++) v.push_back(e.trig_note_back(k));
    std::sort(v.begin(), v.end());
    return v;
}

void test_commands_and_view() {
    Engine* e = poly_engine();
    e->command(cmd(Cmd::StepChord, 0, 0, 0, 64, 1));   // no trig on the step: nothing
    CHECK(!step_get(e->project(), e->project().pattern, 0, 0).trig());
    e->command(cmd(Cmd::SetStepNote, 0, 0, 0, 48));    // makes the trig
    e->command(cmd(Cmd::StepChord, 0, 0, 0, 52, 1));
    e->command(cmd(Cmd::StepChord, 0, 0, 0, 55, 0));
    Step s = step_get(e->project(), e->project().pattern, 0, 0);
    CHECK(s.trig() && s.note == 48 && s.chord[0] == 4 && s.chord[1] == 7);
    e->build_view(*g_view);
    CHECK(g_view->version == kViewVersion && g_view->step_note64[0] == 48);   // the view (selected track 0)
    CHECK(g_view->step_chord64[0][0] == 4 && g_view->step_chord64[0][1] == 7 && g_view->step_chord64[0][2] == 0);
    // The note knob moves the whole chord; at the top it stops where the chord's top note is 127.
    e->command(cmd(Cmd::SetStepField, 0, 0, int(StepField::Note), 60));
    s = step_get(e->project(), e->project().pattern, 0, 0);
    CHECK(s.note == 60 && s.chord[0] == 4 && s.chord[1] == 7);
    e->command(cmd(Cmd::SetStepField, 0, 0, int(StepField::Note), 127));
    s = step_get(e->project(), e->project().pattern, 0, 0);
    CHECK(s.note == 120 && s.note + s.chord[1] == 127);
    // Undo takes the knob and the chord notes back one by one; a single note replaces the chord.
    e->command(cmd(Cmd::SetStepNote, 0, 0, 0, 40));
    s = step_get(e->project(), e->project().pattern, 0, 0);
    CHECK(s.note == 40 && s.chord[0] == 0);
    e->command(cmd(Cmd::Undo));
    s = step_get(e->project(), e->project().pattern, 0, 0);
    CHECK(s.note == 120 && s.chord[1] == 7);
    // A cleared step loses it; copying a step copies it.
    e->command(cmd(Cmd::CopyStep, 0, 0, 0, 3));
    CHECK(step_get(e->project(), e->project().pattern, 0, 3).chord[1] == 7);
    e->command(cmd(Cmd::ClearStep, 0, 0));
    CHECK(step_get(e->project(), e->project().pattern, 0, 0).chord[0] == 0);
    delete e;
}

void test_playback() {
    Engine* e = poly_engine();
    e->command(cmd(Cmd::SetStepNote, 0, 0, 0, 48));
    e->command(cmd(Cmd::StepChord, 0, 0, 0, 52, 1));
    e->command(cmd(Cmd::StepChord, 0, 0, 0, 55, 1));
    e->command(cmd(Cmd::SetStepNote, 1, 0, 0, 36));   // the mono track gets the same chord
    e->command(cmd(Cmd::StepChord, 1, 0, 0, 40, 1));
    e->command(cmd(Cmd::StepChord, 1, 0, 0, 43, 1));
    const uint32_t before = e->machine_trigs();
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 8);   // the first step lands in the first blocks
    // Both tracks' step 0 played: three notes on the poly track, the lowest one on the mono track.
    CHECK(e->machine_trigs() - before == 4);
    std::vector<int> notes = latest(*e, 4);
    CHECK(notes[0] == 36 && notes[1] == 48 && notes[2] == 52 && notes[3] == 55);
    delete e;
}

// LOCK RND (SQ5) lives in step flag bits 4-7 and kEvChord is bit 7 of an event's flags: a chord step with LOCK RND at
// its top must still play its own three notes and take no second chord from the machine's CHORD knob (the engine
// masks a step's flags to bits 0-2 and adds kEvChord itself, perform.cpp).
void test_chord_and_lock_rnd() {
    for (int rnd : {0, 15}) {
        Engine* e = poly_engine();
        e->command(cmd(Cmd::SetParam, 0, 0, 3, 0, 0, 0.45f));   // the machine's CHORD: a chord of its own
        e->command(cmd(Cmd::SetStepNote, 0, 0, 0, 48));
        e->command(cmd(Cmd::StepChord, 0, 0, 0, 52, 1));
        e->command(cmd(Cmd::StepChord, 0, 0, 0, 55, 1));
        e->command(cmd(Cmd::SetStepField, 0, 0, int(StepField::LockRnd), rnd));
        const uint32_t before = e->machine_trigs();
        e->command(cmd(Cmd::PlayFromTop));
        run_blocks(*e, 8);
        CHECK(e->machine_trigs() - before == 3);   // the step's own notes only, whatever LOCK RND is
        std::vector<int> notes = latest(*e, 3);
        CHECK(notes[0] == 48 && notes[1] == 52 && notes[2] == 55);
        delete e;
    }
}

void test_recording() {
    Engine* e = poly_engine();
    e->command(cmd(Cmd::SetRecQuantize, 0, 0, 0, 1));
    e->command(cmd(Cmd::RecordArm, 0, 0, 0, 1, 0));
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 2);
    // Three keys in one go: one step, one chord.
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 60, 100));
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 64, 90));
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 67, 80));
    int found = -1;
    for (int s = 0; s < 16; s++)
        if (step_get(e->project(), e->project().pattern, 0, s).trig()) found = s;
    CHECK(found >= 0);
    Step s = step_get(e->project(), e->project().pattern, 0, found);
    CHECK(s.note == 60 && s.chord[0] == 4 && s.chord[1] == 7 && s.chord[2] == 0 && s.velocity == 100);
    // A key long after, on the same step: it replaces the chord (as a note always replaced the note).
    run_blocks(*e, 40);   // about 0.04 s per 8 blocks at 128 frames: well past kChordMs
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 72, 100));
    s = step_get(e->project(), e->project().pattern, 0, found);
    CHECK(s.note == 72 && s.chord[0] == 0);
    delete e;
}

void test_file() {
    Engine* e = poly_engine();
    e->command(cmd(Cmd::SetStepNote, 0, 0, 0, 48));
    e->command(cmd(Cmd::StepChord, 0, 0, 0, 52, 1));
    e->command(cmd(Cmd::StepChord, 0, 0, 0, 55, 1));
    e->command(cmd(Cmd::SetStepNote, 0, 5, 0, 50));
    e->command(cmd(Cmd::StepChord, 0, 5, 0, 57, 1));
    uint8_t* buf = new uint8_t[kProjectFileMax];
    const size_t n = project_bytes(e->project(), buf);
    CHECK(n > 0);
    Project* q = new Project;
    project_init(*q);
    CHECK(project_read(*q, buf, n));
    const Step a = step_get(*q, q->pattern, 0, 0), b = step_get(*q, q->pattern, 0, 5);
    CHECK(a.note == 48 && a.chord[0] == 4 && a.chord[1] == 7 && a.chord[2] == 0);
    CHECK(b.note == 50 && b.chord[0] == 7 && b.chord[1] == 0);
    CHECK(step_get(*q, q->pattern, 0, 1).chord[0] == 0);
    // Written again it is the same bytes.
    uint8_t* buf2 = new uint8_t[kProjectFileMax];
    CHECK(project_bytes(*q, buf2) == n && std::memcmp(buf, buf2, n) == 0);
    delete[] buf;
    delete[] buf2;
    delete q;
    delete e;
}

}  // namespace

int main() {
    test_helpers();
    test_commands_and_view();
    test_playback();
    test_chord_and_lock_rnd();
    test_recording();
    test_file();
    return finish("engine chords");
}
