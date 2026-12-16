// Preset audition (BACKLOG SN14b, docs/concept/13-presets.md §5): loading a preset while the
// track is not playing its pattern plays one note at the track's NOTE; while the track plays its
// pattern (LV27) nothing extra sounds; the AUDITION setting (default ON, session.cfg
// preset_audition=) turns it off; an FX preset does the same.
#include "preset_fixture.hpp"

namespace {

void test_audition() {
    char dir[] = "/tmp/kern-audition-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Engine* e = make_engine(true);
    Storage* st = new Storage;
    CHECK(st->init(dir));
    EngineView* v = new EngineView;
    const int va = track_of(e->project(), MachineId::Va);
    const int kick = track_of(e->project(), MachineId::Kick);
    CHECK(va >= 0 && kick >= 0);
    // Only the track under test can sound; the factory project's patterns stay put (stopped).
    for (int t = 0; t < e->project().track_count; t++)
        if (t != va) send(*e, *st, *v, cmd(Cmd::SetMute, t, 0, 0, 1));
    send(*e, *st, *v, cmd(Cmd::SelectTrack, va));
    CHECK(v->version == kViewVersion && v->set_audition == 1);   // default ON
    CHECK(e->rig(Engine::kRigAudition) == 1);

    // Stopped: - / + (a load at once) plays the track's note.
    quiet(*e);
    send(*e, *st, *v, cmd(Cmd::PresetStep, va, 0, 0, 1));
    CHECK(v->preset_current >= 0);
    CHECK(peak(*e, 40) > 0.01f);

    // The browser's jog (step = 1) loads too while stopped, and so does a push on the cursor.
    quiet(*e);
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, va, 0, 0, 1));
    send(*e, *st, *v, cmd(Cmd::PresetStep, va, 1, 0, 1));
    CHECK(peak(*e, 40) > 0.01f);
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, va, 0, 0, 0));   // CANCEL: the old sound back, no note
    quiet(*e);
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, va, 0, 0, 1));
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, va, 0, 0, 0));
    CHECK(peak(*e, 40) < 1e-4f);

    // PresetLoad by index.
    quiet(*e);
    send(*e, *st, *v, cmd(Cmd::PresetLoad, va, 0, 0, 2, int32_t(v->preset_gen)));
    CHECK(peak(*e, 40) > 0.01f);

    // Off: nothing sounds.
    send(*e, *st, *v, settings::command(settings::kAudition, 0));
    CHECK(e->rig(Engine::kRigAudition) == 0);
    CHECK(v->set_audition == 0);
    quiet(*e);
    send(*e, *st, *v, cmd(Cmd::PresetStep, va, 0, 0, 1));
    CHECK(peak(*e, 40) < 1e-4f);
    send(*e, *st, *v, settings::command(settings::kAudition, 1));

    // A drum: its hit, not a held note.
    send(*e, *st, *v, cmd(Cmd::SetMute, kick, 0, 0, 0));
    send(*e, *st, *v, cmd(Cmd::SelectTrack, kick));
    quiet(*e);
    send(*e, *st, *v, cmd(Cmd::PresetStep, kick, 0, 0, 1));
    CHECK(peak(*e, 40) > 0.01f);
    send(*e, *st, *v, cmd(Cmd::SetMute, kick, 0, 0, 1));
    send(*e, *st, *v, cmd(Cmd::SelectTrack, va));

    // Playing and heard: no extra note (the pattern is the audition), the jog only moves a cursor.
    send(*e, *st, *v, cmd(Cmd::SetMute, va, 0, 0, 0));
    send(*e, *st, *v, cmd(Cmd::Play));
    CHECK(v->playing == 1);
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, va, 0, 0, 1));
    CHECK(v->preset_quiet == 1);
    const int cur = v->preset_current;
    send(*e, *st, *v, cmd(Cmd::PresetStep, va, 1, 0, 1));
    CHECK(v->preset_current == cur);
    send(*e, *st, *v, cmd(Cmd::PresetBrowse, va, 0, 0, 0));
    send(*e, *st, *v, cmd(Cmd::Stop));

    // An FX preset: the selected track plays its note while stopped (absolute type pick: b = 0).
    send(*e, *st, *v, cmd(Cmd::FxSet, va, int(mach::FxField::type), kFxTgtInsert1, int(mach::FxType::digital), 0));
    CHECK(e->project().tracks[va].fx[0].type == uint8_t(mach::FxType::digital));
    quiet(*e);
    send(*e, *st, *v, cmd(Cmd::FxPreset, va, 0, kFxTgtInsert1, 1));
    CHECK(peak(*e, 40) > 0.01f);
    send(*e, *st, *v, settings::command(settings::kAudition, 0));
    quiet(*e);
    send(*e, *st, *v, cmd(Cmd::FxPreset, va, 0, kFxTgtInsert1, 2));
    CHECK(peak(*e, 40) < 1e-4f);
    send(*e, *st, *v, settings::command(settings::kAudition, 1));

    delete v;
    delete st;
    delete e;
}

}  // namespace

int main() {
    test_audition();
    return finish("test_engine_preset_audition");
}
