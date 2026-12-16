// Temporary fader reference: scoped capture/recall, bounded ramp, manual takeover,
// four sends, project reset and refusal after changing the scene editing scope.
#include "engine_check.hpp"
#include <cmath>
using namespace kern;
using namespace kern::test;

int main() {
    Engine* e = make_engine(false);
    EngineView* v = new EngineView;
    e->command(cmd(Cmd::SetLevel, 0, 0, 0, 0, 0, .3f));
    e->command(cmd(Cmd::SetPan, 0, 0, 0, 0, 0, .2f));
    e->command(cmd(Cmd::SetSend, 0, 0, 0, 0, 0, .6f));
    e->command(cmd(Cmd::SetSend, 0, 0, 0, 1, 0, .4f));
    e->command(cmd(Cmd::SetSend, 0, 0, 0, 2, 0, .2f));
    e->command(cmd(Cmd::FxSet, 0, 0, kFxTgtSendD, 80));
    e->command(cmd(Cmd::MixReference, 0, 0, 0, 0));
    e->command(cmd(Cmd::SetLevel, 0, 0, 0, 0, 0, .8f));
    e->command(cmd(Cmd::SetPan, 0, 0, 0, 0, 0, .8f));
    e->command(cmd(Cmd::SetSend, 0, 0, 0, 0, 0, .1f));
    e->command(cmd(Cmd::SetSend, 0, 0, 0, 1, 0, .8f));
    e->command(cmd(Cmd::SetSend, 0, 0, 0, 2, 0, .9f));
    e->command(cmd(Cmd::FxSet, 0, 0, kFxTgtSendD, 20));
    e->build_view(*v);
    CHECK(v->mix_ref_valid && (v->mix_ref_changed & 1));
    e->command(cmd(Cmd::MixReference, 0, 0, 0, 1));
    run_blocks(*e, 1);
    CHECK(e->project().tracks[0].params[kPVolume] > .3f && e->project().tracks[0].params[kPVolume] < .8f);
    run_blocks(*e, 50);
    CHECK(std::fabs(e->effective(0, kPVolume) - .3f) < 1e-5f);
    CHECK(std::fabs(e->project().tracks[0].params[kPVolume] - .3f) < 1e-5f);
    CHECK(std::fabs(e->project().tracks[0].params[kPPan] - .2f) < 1e-5f);
    CHECK(std::fabs(e->project().tracks[0].params[kPDelay] - .6f) < 1e-5f);
    CHECK(std::fabs(e->project().tracks[0].params[kPReverb] - .4f) < 1e-5f);
    CHECK(std::fabs(e->project().tracks[0].params[kPChorus] - .2f) < 1e-5f);
    CHECK(e->project().tracks[0].send_d == 80);
    e->build_view(*v);
    CHECK(!(v->mix_ref_changed & 1) && v->mix_ref_ramping == 0);
    e->command(cmd(Cmd::SetLevel, 0, 0, 0, 0, 0, .9f));
    e->command(cmd(Cmd::MixReference, 0, 0, 0, 1));
    run_blocks(*e, 2);
    e->command(cmd(Cmd::SetLevel, 0, 0, 0, 0, 0, .7f));
    run_blocks(*e, 50);
    CHECK(std::fabs(e->project().tracks[0].params[kPVolume] - .7f) < 1e-5f);
    e->command(cmd(Cmd::MixReference, 0, 0, 0, 1));
    run_blocks(*e, 2);
    e->command(cmd(Cmd::SetParam, 0, 0, kPPan, 0, 0, .9f));
    run_blocks(*e, 50);
    CHECK(std::fabs(e->project().tracks[0].params[kPPan] - .9f) < 1e-5f);
    // A project replacement discards the session reference.
    Project* p = new Project(e->project());
    e->set_project(*p);
    e->build_view(*v);
    CHECK(!v->mix_ref_valid && v->mix_ref_changed == 0);
    // Recall all restores both strips without altering masks or song lines.
    e->command(cmd(Cmd::MixReference, 0, 0, 0, 0));
    const float ref1 = e->project().tracks[1].params[kPVolume];
    e->command(cmd(Cmd::SetLevel, 1, 0, 0, 0, 0, .1f));
    e->command(cmd(Cmd::MixReference, 0, 0, 0, 2));
    run_blocks(*e, 50);
    CHECK(std::fabs(e->project().tracks[1].params[kPVolume] - ref1) < 1e-5f);
    e->command(cmd(Cmd::SetLevel, 0, 0, 0, 0, 0, .1f));
    e->command(cmd(Cmd::MixReference, 0, 0, 0, 1));
    run_blocks(*e, 2);
    e->command(cmd(Cmd::RestoreParam, 0, 0, kPVolume));
    const float restored = e->project().tracks[0].params[kPVolume];
    run_blocks(*e, 50);
    CHECK(e->project().tracks[0].params[kPVolume] == restored);
    // Scene-side scope changed: refuse instead of replaying A's reference into B.
    p->scenes[0].mask[0] |= 1u << kPVolume;
    p->scenes[0].value[0][kPVolume] = .25f;
    p->scenes[1].mask[0] |= 1u << kPVolume;
    p->scenes[1].value[0][kPVolume] = .75f;
    e->set_project(*p);
    e->command(cmd(Cmd::Crossfader, 0, 0, 0, 0, 0, 0.f));
    e->command(cmd(Cmd::MixReference, 0, 0, 0, 0));
    e->command(cmd(Cmd::Crossfader, 0, 0, 0, 0, 0, 1.f));
    e->command(cmd(Cmd::MixReference, 0, 0, 0, 2));
    run_blocks(*e, 50);
    e->build_view(*v);
    CHECK(std::strstr(v->toast, "scope changed"));
    CHECK(e->project().scenes[1].value[0][kPVolume] == .75f);
    CHECK(e->project().scenes[0].mask[0] == p->scenes[0].mask[0]);
    delete p;
    delete v;
    delete e;
    return finish("test_engine_mix_reference");
}
