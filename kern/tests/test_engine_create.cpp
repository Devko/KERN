#include "engine_check.hpp"
#include "core/song.hpp"

using namespace kern;
using namespace kern::test;

int main() {
    Engine* e = make_engine(false);
    auto step = [&](int t, int s) { return step_get(e->project(), e->project().pattern, t, s); };
    auto note = [&](int t, int s, int n) { e->command(cmd(Cmd::SetStepNote, t, s, 0, n)); };
    note(0, 1, 60);
    e->command(cmd(Cmd::SetStepField, 0, 1, int(StepField::Micro), 8));
    e->command(cmd(Cmd::SetStepField, 0, 1, int(StepField::Velocity), 80));
    note(1, 1, 68);
    e->command(cmd(Cmd::SetStepField, 1, 1, int(StepField::Velocity), 100));
    e->command(cmd(Cmd::MusicCreate, 1, 50, kMusicGroove, 0));
    CHECK(step(1, 1).micro == 4 && step(1, 1).velocity == 90 && step(1, 1).note == 68);
    e->command(cmd(Cmd::Undo));
    CHECK(step(1, 1).micro == 0 && step(1, 1).velocity == 100);
    e->command(cmd(Cmd::MusicCreate, 1, 100, kMusicGroove, 255));
    CHECK(step(1, 1).micro == 0);
    e->command(cmd(Cmd::MusicCreate, 0, 0, kMusicCopyGroove));
    e->command(cmd(Cmd::SetStepField, 0, 1, int(StepField::Micro), 2));
    e->command(cmd(Cmd::MusicCreate, 1, 100, kMusicGroove, 255));
    CHECK(step(1, 1).micro == 8 && step(1, 1).velocity == 80);
    e->command(cmd(Cmd::Undo));
    e->command(cmd(Cmd::Undo));
    note(1, 0, 60);
    note(1, 3, 60);
    const Step anchor = step(1, 0), protected_note = step(1, 1);
    for (int level = 1; level <= 3; ++level) {
        const Step prior = step(1, 3);
        e->command(cmd(Cmd::MusicCreate, 1, level, kMusicVary, 2));
        Step one = step(1, 0), two = step(1, 1), four = step(1, 3);
        CHECK(!std::memcmp(&one, &anchor, sizeof one));
        CHECK(!std::memcmp(&two, &protected_note, sizeof two));
        CHECK(std::memcmp(&four, &prior, sizeof four));
        e->command(cmd(Cmd::Undo));
        four = step(1, 3);
        CHECK(!std::memcmp(&four, &prior, sizeof four));
    }
    note(0, 8, 67);
    note(0, 12, 64);
    e->command(cmd(Cmd::StepChord, 0, 12, 0, 67, 1));
    e->command(cmd(Cmd::StepChord, 0, 12, 0, 72, 1));
    e->command(cmd(Cmd::StepChord, 0, 1, 0, 64, 1));
    e->command(cmd(Cmd::StepChord, 0, 1, 0, 67, 1));
    e->command(cmd(Cmd::MusicCreate, 4, 0, kMusicBass, 0));
    CHECK(step(4, 1).trig() && step(4, 1).note % 12 == 0 && step(4, 1).note < 48);
    CHECK(step(4, 8).trig() && step(4, 8).note % 12 == 7);
    CHECK(step(4, 12).trig() && step(4, 12).note % 12 == 0);   // E G C first inversion
    CHECK(step(4, 1).chord[0] == 0 && step(4, 1).micro == 8);
    e->command(cmd(Cmd::Undo));
    CHECK(!step(4, 1).trig());
    note(4, 10, 78);
    e->command(cmd(Cmd::MusicCreate, 4, 0, kMusicBass, 0));
    CHECK(!step(4, 8).trig() && step(4, 10).note % 12 == 7);
    e->command(cmd(Cmd::Undo));
    CHECK(step(4, 10).note == 78);
    e->command(cmd(Cmd::SetTrackLength, 0, 0, 0, 64));
    e->command(cmd(Cmd::MusicCreate, 0, 0, kMusicPhrase));
    CHECK(e->project().chain_len == 4);
    CHECK(e->project().section[0].energy < 0 && e->project().section[3].energy > 0);
    CHECK(e->project().section[3].ramp);
    e->command(cmd(Cmd::Undo));
    CHECK(!e->project().chain_len);
    e->command(cmd(Cmd::Redo));
    e->command(cmd(Cmd::ChainEnable, 0, 0, 0, 1));
    e->command(cmd(Cmd::PlayFromTop));
    EngineView* section = new EngineView;
    for (int i = 0; i <= 16; ++i) {
        for (int wait = 0; e->bar() < unsigned(i) && wait < 4000; ++wait) run_blocks(*e, 1);
        run_blocks(*e, 1);
        e->build_view(*section);
        CHECK(section->chain_pos == i / 4 % 4);
        if (i == 15) CHECK(section->energy > 0);
    }
    delete section;
    delete e;

    e = make_engine(false);
    e->command(cmd(Cmd::RecordArm, 0, 0, 0, 1));
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 1);
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 60, 100));
    e->command(cmd(Cmd::NoteOff, 0, 0, 0, 60));
    e->command(cmd(Cmd::RecordArm));
    CHECK(step(0, 0).trig());
    e->command(cmd(Cmd::MusicCreate, 0, 0, kMusicBefore));
    CHECK(!step(0, 0).trig());
    e->command(cmd(Cmd::MusicCreate, 0, 0, kMusicAfter));
    CHECK(step(0, 0).trig());
    note(0, 4, 70);
    e->command(cmd(Cmd::MusicCreate, 0, 0, kMusicBefore));
    CHECK(step(0, 4).trig());
    EngineView* v = new EngineView;
    e->build_view(*v);
    CHECK(v->playing);
    delete v;
    delete e;
    return finish("music creation");
}
