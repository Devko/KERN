// The note grid's edit (Cmd::EditNote, SQ15): add a note, move it, re-pitch it, change its length and
// velocity, each as one undo step; a note lands on a step with a note and replaces it; a step past
// the track's end and a track that is not there refuse; locks and fields go with a moved note.
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

constexpr int kT = 2;   // a track of the factory set

Engine* fresh() {
    Engine* e = make_engine();
    e->command(cmd(Cmd::ClearTrack, kT));
    run_blocks(*e, 1);
    return e;
}
const Step& at(Engine& e, int s) { return step_get(e.project(), e.project().pattern, kT, s); }
void send(Engine& e, int step, int dst, int note, int len, int vel) {
    e.command(cmd(Cmd::EditNote, kT, step, note, dst, note_edit_b(len, vel)));
    run_blocks(e, 1);
}

void test_add_and_fields() {
    Engine* e = fresh();
    send(*e, 4, -1, 60, 6, 90);   // a new note: pitch, length index 6 (2 steps), velocity
    CHECK(at(*e, 4).trig());
    CHECK(at(*e, 4).note == 60 && at(*e, 4).length == 6 && at(*e, 4).velocity == 90);
    send(*e, 4, -1, 64, -1, 0);   // pitch only: the rest stays
    CHECK(at(*e, 4).note == 64 && at(*e, 4).length == 6 && at(*e, 4).velocity == 90);
    send(*e, 4, -1, -1, 9, 0);    // length only
    CHECK(at(*e, 4).note == 64 && at(*e, 4).length == 9 && at(*e, 4).velocity == 90);
    send(*e, 4, -1, -1, -1, 33);  // velocity only
    CHECK(at(*e, 4).velocity == 33 && at(*e, 4).length == 9);
    send(*e, 4, -1, 200, 99, 0);  // clamped: note 127, the longest length index
    CHECK(at(*e, 4).note == 127 && at(*e, 4).length == kLengths - 1);
    const int d = e->undo_depth();
    send(*e, 4, -1, 127, -1, 0);   // nothing changes: no undo step
    CHECK(e->undo_depth() == d);
    delete e;
}

void test_move_is_one_undo_step() {
    Engine* e = fresh();
    send(*e, 3, -1, 55, 4, 100);
    // Fields on the note that must travel with it.
    e->command(cmd(Cmd::SetStepField, kT, 3, int(StepField::Micro), 5));
    e->command(cmd(Cmd::NudgeLock, kT, 3, 4, 0, 0, 0.2f));
    run_blocks(*e, 1);
    const Step before = at(*e, 3);
    CHECK(before.micro == 5 && before.nlocks == 1);
    send(*e, 3, 8, 59, 7, 0);   // to step 8, a third up, longer
    CHECK(!at(*e, 3).trig() && at(*e, 3).empty());   // the source is empty, locks included
    CHECK(at(*e, 8).trig() && at(*e, 8).note == 59 && at(*e, 8).length == 7);
    CHECK(at(*e, 8).micro == 5 && at(*e, 8).nlocks == 1 && at(*e, 8).velocity == 100);
    // One UNDO takes the whole gesture back.
    e->command(cmd(Cmd::Undo));
    CHECK(std::memcmp(&at(*e, 3), &before, sizeof before) == 0);
    CHECK(at(*e, 8).empty());
    e->command(cmd(Cmd::Redo));
    CHECK(at(*e, 8).trig() && at(*e, 3).empty());
    delete e;
}

void test_replace_and_refuse() {
    Engine* e = fresh();
    send(*e, 1, -1, 50, 2, 80);
    send(*e, 5, -1, 70, 3, 110);
    send(*e, 1, 5, -1, -1, 0);   // onto a step with a note: replaces it
    CHECK(at(*e, 5).note == 50 && at(*e, 5).velocity == 80 && at(*e, 1).empty());
    e->command(cmd(Cmd::Undo));
    CHECK(at(*e, 1).note == 50 && at(*e, 5).note == 70 && at(*e, 5).velocity == 110);   // both back

    // The track's length: 16 steps by default; a note cannot go to or be added on step 16.
    const int len = e->project().patterns[e->project().pattern].tracks[kT].length;
    CHECK(len == 16);
    send(*e, 1, 16, -1, -1, 0);
    CHECK(at(*e, 1).trig() && at(*e, 16).empty());
    send(*e, 16, -1, 60, -1, 0);
    CHECK(at(*e, 16).empty());
    // A track that is not there, a step past 63: harmless.
    e->command(cmd(Cmd::EditNote, 63, 0, 60, -1, note_edit_b(-1, 0)));
    e->command(cmd(Cmd::EditNote, kT, 200, 60, -1, note_edit_b(-1, 0)));
    run_blocks(*e, 1);
    CHECK(at(*e, 1).trig());
    delete e;
}

void test_longer_track() {
    Engine* e = fresh();
    e->command(cmd(Cmd::SetTrackLength, kT, 0, 0, 40));
    run_blocks(*e, 1);
    send(*e, 2, 39, 62, -1, 0);
    CHECK(at(*e, 39).trig() && at(*e, 39).note == 62);
    send(*e, 39, 40, -1, -1, 0);   // the first step past the end
    CHECK(at(*e, 39).trig() && at(*e, 40).empty());
    delete e;
}

// A step with a chord (SQ16): the grid shows and edits the lowest note; the chord's offsets stay, so a
// re-pitch or a move carries the chord with it, and at the top the chord's top note stops at 127.
void test_chord_step() {
    Engine* e = fresh();
    send(*e, 4, -1, 48, -1, 0);
    e->command(cmd(Cmd::StepChord, kT, 4, 0, 52, 1));
    e->command(cmd(Cmd::StepChord, kT, 4, 0, 55, 1));
    run_blocks(*e, 1);
    CHECK(at(*e, 4).note == 48 && at(*e, 4).chord[0] == 4 && at(*e, 4).chord[1] == 7);
    send(*e, 4, -1, 60, -1, 0);   // re-pitch the lowest note an octave up
    CHECK(at(*e, 4).note == 60 && at(*e, 4).chord[0] == 4 && at(*e, 4).chord[1] == 7);
    send(*e, 4, 9, -1, -1, 0);    // move
    CHECK(at(*e, 4).empty() && at(*e, 9).note == 60 && at(*e, 9).chord[0] == 4 && at(*e, 9).chord[1] == 7);
    send(*e, 9, -1, 127, -1, 0);  // the top of the range
    CHECK(at(*e, 9).note + at(*e, 9).chord[1] <= 127 && at(*e, 9).chord[0] == 4 && at(*e, 9).chord[1] == 7);
    delete e;
}

}  // namespace

int main() {
    test_add_and_fields();
    test_move_is_one_undo_step();
    test_replace_and_refuse();
    test_longer_track();
    test_chord_step();
    return finish("test_engine_noteedit");
}
