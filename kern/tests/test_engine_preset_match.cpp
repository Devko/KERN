#define main audition_original_tests
#include "test_engine_preset_audition.cpp"
#undef main

namespace {
void match_send(Engine& e, Storage& st, EngineView& v, const Command& c) {
    e.command(c);
    for (int k = 0; k < 4; k++) { run_blocks(e, 1); while (st.preset_poll(e)) {} }
    run_blocks(e, 1);
    e.build_view(v);
}
}

int main() {
    char dir[] = "/tmp/kern-match-XXXXXX";
    CHECK(mkdtemp(dir));
    Engine* e = make_engine();
    Storage st;
    CHECK(st.init(dir));
    EngineView* v = new EngineView;
    match_send(*e, st, *v, cmd(Cmd::SelectTrack, 0));
    SoundState original{};
    sound_capture(e->project().tracks[0], original);
    match_send(*e, st, *v, cmd(Cmd::PresetBrowse, 0, 0, 0, 1));
    const uint32_t generation = v->preset_gen;
    match_send(*e, st, *v, cmd(Cmd::PresetLoad, 0, 0, 0, 1, int32_t(generation)));
    CHECK(v->preset_match_pending);
    SoundState before_ready{};
    sound_capture(e->project().tracks[0], before_ready);
    CHECK(std::memcmp(&before_ready, &original, sizeof original) == 0); // previous sound stays audible until measured
    PreviewRequest req;
    CHECK(e->to_preview.pop(req));
    CHECK(req.track == 0 && req.token == e->preview_wanted_token.load());
    PreviewResult answer{req.token, req.candidate_seq, req.track, true, -6.f};
    CHECK(e->from_preview.push(answer));
    run_blocks(*e, 2);
    e->build_view(*v);
    CHECK(!v->preset_match_pending && v->preset_match_available);
    CHECK(v->preset_match_db == -6.f);
    SoundState matched{};
    sound_capture(e->project().tracks[0], matched);
    CHECK(matched.params[kPVolume] == original.params[kPVolume]); // monitor trim never writes musical data
    e->command(cmd(Cmd::PresetPreview, 0, 0, 0, 0, 1));
    run_blocks(*e, 2);
    e->build_view(*v);
    CHECK(v->preset_match_raw);
    SoundState raw{};
    sound_capture(e->project().tracks[0], raw);
    CHECK(!std::memcmp(&raw, &matched, sizeof raw));
    e->command(cmd(Cmd::PresetPreview, 0, 0, 0, 0, 0));
    run_blocks(*e, 2);
    e->build_view(*v);
    CHECK(!v->preset_match_raw);
    e->command(cmd(Cmd::PresetBrowse, 0, 0, 0, -1));
    run_blocks(*e, 2);
    SoundState cancelled{};
    sound_capture(e->project().tracks[0], cancelled);
    CHECK(!std::memcmp(&cancelled, &original, sizeof original));
    CHECK(e->preview_wanted_token.load() != req.token);
    CHECK(e->from_preview.push(answer)); // delayed answer after cancellation must stay ignored
    run_blocks(*e, 2);
    sound_capture(e->project().tracks[0], cancelled);
    CHECK(!std::memcmp(&cancelled, &original, sizeof original));
    // Explicit KEEP TRIM is the only command that writes the suggested attenuation.
    match_send(*e, st, *v, cmd(Cmd::PresetBrowse, 0, 0, 0, 1));
    match_send(*e, st, *v, cmd(Cmd::PresetLoad, 0, 0, 0, 1, int32_t(v->preset_gen)));
    CHECK(e->to_preview.pop(req));
    CHECK(e->from_preview.push(PreviewResult{req.token, req.candidate_seq, req.track, true, -6.f}));
    run_blocks(*e, 2);
    e->command(cmd(Cmd::PresetPreview, 0, 0, 0, 1));
    run_blocks(*e, 2);
    e->build_view(*v);
    CHECK(!v->preset_browsing);
    CHECK(std::fabs(e->project().tracks[0].params[kPVolume] - original.params[kPVolume] * std::pow(10.f, -6.f / 40.f)) < 1e-6f);
    // A direct project replacement must also cancel worker ownership and every temporary gain.
    match_send(*e, st, *v, cmd(Cmd::PresetBrowse, 0, 0, 0, 1));
    match_send(*e, st, *v, cmd(Cmd::PresetLoad, 0, 0, 0, 1, int32_t(v->preset_gen)));
    CHECK(e->to_preview.pop(req));
    CHECK(e->from_preview.push(PreviewResult{req.token, req.candidate_seq, req.track, true, -6.f}));
    run_blocks(*e, 2);
    Project* replacement = new Project(e->project());
    replacement->tracks[0].params[kPDelay] = replacement->tracks[0].params[kPReverb] = replacement->tracks[0].params[kPChorus] = 0;
    replacement->tracks[0].send_d = 0;
    e->set_project(*replacement);
    e->build_view(*v);
    CHECK(!v->preset_browsing && !v->preset_match_available);
    CHECK(e->preview_wanted_token.load() != req.token);
    Engine* comparison = make_engine(false);
    comparison->set_project(*replacement);
    quiet(*e);
    quiet(*comparison);
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 60, 100));
    comparison->command(cmd(Cmd::NoteOn, 0, 0, 0, 60, 100));
    const float replaced_peak = peak(*e, 40), expected_peak = peak(*comparison, 40);
    CHECK(expected_peak > 0.001f && replaced_peak > expected_peak * .85f && replaced_peak < expected_peak * 1.15f);
    delete replacement;
    delete comparison;
    delete v;
    delete e;
    return finish("test_engine_preset_match");
}
