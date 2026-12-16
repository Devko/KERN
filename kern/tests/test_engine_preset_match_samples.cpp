#define main samples_original_tests
#include "test_engine_samples.cpp"
#undef main

int main() {
    // Original sample data cannot be retired to make room while CANCEL still promises it back.
    SampleStore bank;
    auto wav = wav16(128);
    CHECK(bank.load_memory(0, wav.data(), wav.size(), "original.wav") == SampleLoad::Ok);
    bank.preview_pin(0);
    bool keep[kSampleSlots]{};
    CHECK(bank.retire_unused(keep) == 0);
    CHECK(bank.find("original.wav") == 0);
    bank.preview_defer_unpin(); // CANCEL while a storage assignment still owns the request
    CHECK(bank.retire_unused(keep) == 0);
    bank.preview_release_deferred();
    CHECK(bank.retire_unused(keep) == 1);

    Engine* e = make_engine(false);
    Project* project = new Project;
    project_init(*project);
    track_set_machine(project->tracks[0], MachineId::Sampler);
    CHECK(e->machine_bank().samples().load_memory(0, wav.data(), wav.size(), "original.wav") == SampleLoad::Ok);
    add_zone(*project, 0, "original.wav", 60, 0, 127);
    project->sample_slot[0] = 0;
    const uint32_t original_serial = e->machine_bank().samples().serial(0);
    project->sample_serial[0] = original_serial;
    e->set_project(*project);
    PresetListData* list = new PresetListData{};
    list->machine = uint8_t(MachineId::Sampler);
    list->gen = 9;
    list->count = list->nuser = 1;
    preset_capture(project->tracks[0], list->user[0]);
    std::snprintf(list->user[0].name, kPresetNameLen, "CANDIDATE");
    std::snprintf(list->user[0].sample, kSamplePathLen, "candidate.wav");
    std::snprintf(list->e[0].name, kPresetNameLen, "CANDIDATE");
    e->preset_list.write(*list);
    run_blocks(*e, 2);
    e->command(cmd(Cmd::PresetBrowse, 0, 0, 0, 1));
    e->command(cmd(Cmd::PresetLoad, 0, 0, 0, 0, 9));
    PreviewRequest request;
    CHECK(e->to_preview.pop(request));
    CHECK(e->from_preview.push(PreviewResult{request.token, request.candidate_seq, 0, false, 0}));
    run_blocks(*e, 2);
    StorageRequest sample{};
    bool assignment = false;
    while (e->to_samples.pop(sample)) if (sample.op == StorageOp::SampleAssignPath) { assignment = true; break; }
    CHECK(assignment);
    e->command(cmd(Cmd::PresetBrowse, 0, 0, 0, -1));
    // A queued candidate storage operation may attempt memory-pressure eviction after CANCEL.
    CHECK(e->machine_bank().samples().retire_unused(keep) == 0);
    CHECK(e->machine_bank().samples().find("original.wav") == 0);
    SampleResult late{};
    late.preset = late.ok = late.n = 1;
    late.track = 0;
    late.zone = -1;
    late.preset_generation = sample.gen;
    std::snprintf(late.z[0].path, kSamplePathLen, "candidate.wav");
    late.z[0].serial = 1;
    late.z[0].key_hi = late.z[0].vel_hi = 127;
    late.z[0].vel_lo = 1;
    CHECK(e->from_samples.push(late));
    run_blocks(*e, 2);
    CHECK(e->project().tracks[0].smap.nzones == 1);
    const int restored_index = e->project().tracks[0].smap.zones[0].slot;
    CHECK(!std::strcmp(e->project().sample_path[restored_index], "original.wav"));
    CHECK(e->project().sample_serial[restored_index] == original_serial);
    CHECK(e->machine_bank().samples().table().get(0) != nullptr);
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 60, 100));
    float buffer[2 * Engine::kBlock], peak = 0;
    for (int block = 0; block < 8; block++) {
        e->render(buffer, Engine::kBlock);
        for (float value : buffer) peak = std::fmax(peak, std::fabs(value));
    }
    CHECK(peak > .001f);
    // A normal preset load may return after a pattern bank switches to a copied kit.
    e->command(cmd(Cmd::PresetLoad, 0, 0, 0, 0, 9));
    assignment = false;
    while (e->to_samples.pop(sample)) if (sample.op == StorageOp::SampleAssignPath) { assignment = true; break; }
    CHECK(assignment);
    late.preset_generation = sample.gen;
    e->command(cmd(Cmd::KitSet, 0, 0, 0, 0, 1));
    CHECK(e->from_samples.push(late));
    run_blocks(*e, 2);
    CHECK(e->project().kit_live == 1 && e->project().tracks[0].smap.zones[0].slot == restored_index);
    CHECK(!e->project().sample_path[1][0]);
    delete list;
    delete project;
    delete e;
    return finish("test_engine_preset_match_samples");
}
