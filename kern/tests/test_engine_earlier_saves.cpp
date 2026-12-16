// Named project history through real request queues, atomic saves and the startup loader.
#include "project_fixture.hpp"
#include "engine/stage_edits.hpp"

namespace {

void list(RecoveryRig& r, const char* name) {
    r.e->build_view(*r.v);
    const int row = find(*r.v, name);
    CHECK(row >= 0);
    round_trip(*r.e, *r.st, cmd(Cmd::ProjectEarlier, 0, 0, 0, row, int32_t(r.v->proj_gen)), *r.v);
    CHECK(!std::strcmp(r.v->project_earlier.name, name));
}

void save(RecoveryRig& r, float tempo) {
    r.tempo(tempo);
    round_trip(*r.e, *r.st, cmd(Cmd::ProjectSave), *r.v);
}

std::string bytes_at(const char* path) {
    const size_t n = file_read(path, g_buf, kProjectFileMax);
    CHECK(n > 0);
    return std::string(reinterpret_cast<char*>(g_buf), n);
}

void test_same_name_and_archive_only_project() {
    RecoveryRig r;
    r.save("GIG", 90.0f);
    r.tempo(91.0f);
    send_name(*r.e, "gig");
    round_trip(*r.e, *r.st, cmd(Cmd::ProjectSaveAs), *r.v);
    CHECK(!std::strcmp(r.e->project_name(), "GIG"));
    list(r, "GIG");
    CHECK(r.v->project_earlier.count == 1);
    r.save("OTHER", 120.0f);
    char primary[512], bak[520];
    CHECK(r.st->project_path("GIG", primary, sizeof primary));
    std::snprintf(bak, sizeof bak, "%s.bak", primary);
    CHECK(::unlink(primary) == 0);
    CHECK(::unlink(bak) == 0);
    round_trip(*r.e, *r.st, cmd(Cmd::ProjectRescan), *r.v);
    const int row = find(*r.v, "GIG");
    CHECK(row >= 0 && (r.v->proj[row].flags & kProjBroken));
    list(r, "GIG");
    CHECK(r.v->project_earlier.count == 1);
    r.open("GIG");
    CHECK(r.e->project().bpm == 90.0f);
}

void test_history_and_restore() {
    RecoveryRig r;
    r.save("GIG", 90.0f);
    for (int i = 1; i <= 7; ++i) save(r, 90.0f + i);
    char primary[512], directory[512];
    CHECK(r.st->project_path("GIG", primary, sizeof primary));
    std::snprintf(directory, sizeof directory, "%s/Projects/GIG/Earlier", r.dir);
    CHECK(count_entries(directory) == 5);
    const auto current = bytes_at(primary);

    round_trip(*r.e, *r.st, cmd(Cmd::ProjectSave), *r.v);   // a no-op save keeps every earlier slot
    CHECK(count_entries(directory) == 5);
    const auto at_restore = bytes_at(primary);
    CHECK(at_restore != current);   // explicit SAVE still starts a fresh recovery lineage

    list(r, "GIG");
    CHECK(r.v->project_earlier.count == 5);
    CHECK(r.v->project_earlier.entry[4].bytes > 0);
    // Rapid saves may share their timestamp. Read the stored tempo, not the live 97 BPM.
    for (int i = 0; i < 5; ++i) {
        CHECK(r.v->project_earlier.cue[i].bpm == 96.f - i);
        CHECK(r.v->project_earlier.cue[i].pattern == 0);
    }
    const auto gen = r.v->project_earlier.generation;
    round_trip(*r.e, *r.st, cmd(Cmd::ProjectEarlierOpen, 0, 0, 0, 4, int32_t(gen)), *r.v);
    CHECK(r.e->project().bpm == 92.0f);   // newest five previous saves are 96 through 92
    CHECK(std::strcmp(r.e->project_name(), "GIG") == 0 && r.v->project_dirty);
    CHECK(bytes_at(primary) == at_restore);
    CHECK(r.v->saved_bpm == 97.0f);
    round_trip(*r.e, *r.st, cmd(Cmd::ProjectSave), *r.v);
    CHECK(!r.v->project_dirty && bytes_at(primary) != at_restore);
    list(r, "GIG");
    const int latest = 0;
    round_trip(*r.e, *r.st, cmd(Cmd::ProjectEarlierOpen, 0, 0, 0, latest, int32_t(r.v->project_earlier.generation)), *r.v);
    CHECK(r.e->project().bpm == 97.0f && r.v->project_dirty);
}

void test_interrupted_save_and_fallback() {
    RecoveryRig r;
    r.save("GIG", 90.0f);
    save(r, 91.0f);
    save(r, 92.0f);
    char primary[512], bak[520];
    CHECK(r.st->project_path("GIG", primary, sizeof primary));
    std::snprintf(bak, sizeof bak, "%s.bak", primary);
    const auto before = bytes_at(primary);
    list(r, "GIG");
    CHECK(r.v->project_earlier.count == 2);

    file_fault_inject(5);   // the archive's atomic rename is interrupted
    save(r, 93.0f);
    CHECK(bytes_at(primary) == before);
    list(r, "GIG");
    CHECK(r.v->project_earlier.count == 2);

    auto scratch = new Project;
    CHECK(project_history::preserve(primary, *scratch, g_buf));
    delete scratch;
    file_fault_inject(5);   // archive already durable: interrupt the actual primary replacement
    save(r, 94.0f);
    r.boot();
    CHECK(r.e->project().bpm == 92.0f);
    save(r, 95.0f);
    CHECK(r.e->project().bpm == 95.0f);
    r.st->shutdown(*r.e);
    const uint8_t cut[] = {1, 2, 3};
    CHECK(file_write_atomic(primary, cut, sizeof cut, false));
    CHECK(file_write_atomic(bak, cut, sizeof cut, false));
    r.boot();
    CHECK(r.e->project().bpm == 92.0f);
    CHECK(std::strstr(r.v->toast, "opened earlier save"));
}

void test_history_follows_rename() {
    RecoveryRig r;
    r.save("GIG", 90.0f);
    save(r, 91.0f);
    list(r, "GIG");
    const uint32_t old_generation = r.v->project_earlier.generation;
    CHECK(r.v->project_earlier.count == 1);
    char old_primary[512];
    CHECK(r.st->project_path("GIG", old_primary, sizeof old_primary));
    project_history::File old[kProjectEarlierMax];
    auto* scratch = new Project;
    const int count = project_history::list(old_primary, old, *scratch, g_buf);
    delete scratch;
    CHECK(count == 1);
    if (count != 1) return;

    send_name(*r.e, "MOVED GIG");
    round_trip(*r.e, *r.st, cmd(Cmd::ProjectRename, 0, 0, 0, find(*r.v, "GIG"), int32_t(r.v->proj_gen)), *r.v);
    CHECK(std::strcmp(r.e->project_name(), "MOVED GIG") == 0);
    round_trip(*r.e, *r.st, cmd(Cmd::ProjectEarlierOpen, 0, 0, 0, 0, int32_t(old_generation)), *r.v);
    CHECK(!r.v->project_dirty && r.e->project().bpm == 91.0f);
    CHECK(std::strstr(r.v->toast, "Could not open earlier save"));

    // A card edit can reuse the old name without refreshing the in-memory history list.
    // A readable replacement at the old archive path still needs the expected saved revision.
    r.save("OTHER", 112.0f);
    char other[512], old_folder[512], old_earlier[512];
    CHECK(r.st->project_path("OTHER", other, sizeof other));
    std::snprintf(old_folder, sizeof old_folder, "%s/Projects/GIG", r.dir);
    std::snprintf(old_earlier, sizeof old_earlier, "%s/Projects/GIG/Earlier", r.dir);
    CHECK(::mkdir(old_folder, 0755) == 0);
    CHECK(::mkdir(old_earlier, 0755) == 0);
    const size_t other_size = file_read(other, g_buf, kProjectFileMax);
    CHECK(other_size > 0);
    CHECK(file_write_atomic(old_primary, g_buf, other_size, false));
    CHECK(file_write_atomic(old[0].path, g_buf, other_size, false));
    CHECK(r.v->project_earlier.generation == old_generation);
    round_trip(*r.e, *r.st, cmd(Cmd::ProjectEarlierOpen, 0, 0, 0, 0, int32_t(old_generation)), *r.v);
    CHECK(std::strcmp(r.e->project_name(), "OTHER") == 0 && !r.v->project_dirty);
    CHECK(std::strstr(r.v->toast, "Could not open earlier save"));

    list(r, "MOVED GIG");
    CHECK(r.v->project_earlier.count == 1);
    round_trip(*r.e, *r.st,
               cmd(Cmd::ProjectEarlierOpen, 0, 0, 0, 0, int32_t(r.v->project_earlier.generation)), *r.v);
    CHECK(std::strcmp(r.e->project_name(), "MOVED GIG") == 0 && r.v->project_dirty);
    CHECK(r.e->project().bpm == 90.0f);
}

void test_dirty_rename_recovers() {
    for (bool pending : {false, true}) {
        RecoveryRig r;
        r.save("GIG", 90.0f);
        r.autosave(111.0f);
        r.tempo(112.0f);
        const auto journal = r.session() + "recovery_previous=GIG\npending_rename=RENAMED\n";
        send_name(*r.e, "RENAMED");
        round_trip(*r.e, *r.st, cmd(Cmd::ProjectRename, 0, 0, 0, find(*r.v, "GIG"), int32_t(r.v->proj_gen)), *r.v);
        CHECK(std::strcmp(r.e->project_name(), "RENAMED") == 0 && r.v->project_dirty);
        if (pending) r.session(journal); // simulate a cut after moving the folder, before publishing its new name
        r.boot();
        CHECK(r.v->recovery && r.e->project().bpm == 90.f);
        round_trip(*r.e, *r.st, cmd(Cmd::ProjectRecover, 0, 0, 0, 1), *r.v);
        CHECK(std::strcmp(r.e->project_name(), "RENAMED") == 0 && r.v->project_dirty);
        CHECK(r.e->project().bpm == 112.f);
    }
}

void test_existing_name_save_as_keeps_history() {
    RecoveryRig r;
    r.save("GIG", 90.f);
    save(r, 91.f);
    r.save("GIG", 92.f);
    list(r, "GIG");
    CHECK(r.v->project_earlier.count == 2);
    round_trip(*r.e, *r.st, cmd(Cmd::ProjectEarlierOpen, 0, 0, 0, 0, int32_t(r.v->project_earlier.generation)), *r.v);
    CHECK(r.e->project().bpm == 91.f && r.v->project_dirty);
}

void test_pending_recover_rechecks_primary() {
    for (bool restart : {false, true}) {
        RecoveryRig r;
        r.save("GIG", 100.f);
        r.autosave(102.f);
        r.boot();
        CHECK(r.v->recovery);
        char path[512];
        CHECK(r.st->project_path("GIG", path, sizeof path));
        auto* p = new Project(r.e->project());
        p->bpm = 103.f;
        CHECK(project_save_file(*p, path, g_buf, kProjectFileMax));
        delete p;
        if (!restart) {
            round_trip(*r.e, *r.st, cmd(Cmd::ProjectRecover, 0, 0, 0, 1), *r.v);
            CHECK(!r.v->recovery && r.e->project().bpm == 100.f && !r.v->project_dirty);
        }
        r.boot();
        CHECK(!r.v->recovery && r.e->project().bpm == 103.f);
    }
}

void test_resumed_history_keeps_saved_reference() {
    RecoveryRig r;
    r.save("GIG", 90.f);
    save(r, 91.f);
    list(r, "GIG");
    round_trip(*r.e, *r.st, cmd(Cmd::ProjectEarlierOpen, 0, 0, 0, 0, int32_t(r.v->project_earlier.generation)), *r.v);
    CHECK(r.e->project().bpm == 90.f && r.v->saved_bpm == 91.f && r.v->project_dirty);
    r.st->shutdown(*r.e);
    r.boot();
    CHECK(r.e->project().bpm == 90.f && r.v->saved_bpm == 91.f && r.v->project_dirty);
}

void settle_workflow(RecoveryRig& r) {
    for (int i = 0; i < 120; ++i) {
        while (r.st->poll(*r.e)) {}
        run_blocks(*r.e, 1);
    }
    r.e->build_view(*r.v);
}

// Exercise the audio thread's partial snapshots, not just the project codec.
// The active kit's insert must match the stored scene type after reopening.
void test_performance_snapshots() {
    RecoveryRig r;
    auto* p = new Project;
    auto setup = [&](int value) {
        factory_project(*p);
        p->kit_live = 3;
        p->bank_kit[0] = 3;
        p->chain_len = 1;
        p->chain[0] = 0;
        p->tracks[0].fx[0].type = uint8_t(mach::FxType::drive);
        if (value) {
            p->xf_side[0] = uint8_t(1 + value % 2);
            CHECK(auto_put(*auto_take(p->song_auto, 0), 0, uint8_t(value)));
            auto& sc = p->scenes[0];
            sc.fx_mask[0] = 1;
            sc.fx_type[0][0] = p->tracks[0].fx[0].type;
            sc.fx_val[0][0] = uint8_t(value);
        }
        r.e->set_project(*p);
    };
    auto verify = [&](const char* path, int value, float bpm) {
        CHECK(project_load_file(*p, path, g_buf, kProjectFileMax));
        CHECK(p->bpm == bpm && p->kit_live == 3 && p->tracks[0].fx[0].type == uint8_t(mach::FxType::drive));
        CHECK(p->xf_side[0] == (value ? 1 + value % 2 : 0));
        const auto* lane = auto_find(p->song_auto, 0);
        CHECK(value ? lane && lane->n == 1 && lane->pt[0].v == value : lane == nullptr);
        auto& sc = p->scenes[0];
        CHECK(sc.fx_mask[0] == (value ? 1 : 0));
        CHECK(!value || (sc.fx_type[0][0] == p->tracks[0].fx[0].type && sc.fx_val[0][0] == value));
    };
    char path[512];
    // A non-default live kit and longer path tables can span several
    // snapshot slices. Exercise the normal render/storage handoff until settled.
    setup(91);
    r.tempo(101.f);
    send_name(*r.e, "GIG");
    r.e->command(cmd(Cmd::ProjectSaveAs));
    settle_workflow(r);
    CHECK(!std::strcmp(r.e->project_name(), "GIG"));
    CHECK(r.st->project_path("GIG", path, sizeof path));
    verify(path, 91, 101.f);
    setup(0); // a reused snapshot must also forget assignments that were cleared
    r.tempo(102.f);
    r.e->command(cmd(Cmd::ProjectSave));
    settle_workflow(r);
    verify(path, 0, 102.f);
    setup(92);
    r.autosave(103.f);
    r.st->autosave_path(0, path, sizeof path);
    verify(path, 92, 103.f);
    setup(93);
    r.tempo(104.f);
    r.e->command(cmd(Cmd::ProjectNew));
    settle_workflow(r);
    const auto files = stage_edits::list(r.dir);
    CHECK(files.size() == 1);
    if (!files.empty()) verify(files[0].path, 93, 104.f);
    delete p;
}

void write_two_song_list(RecoveryRig& r) {
    char path[512];
    std::snprintf(path, sizeof path, "%s/setlist.txt", r.dir);
    const uint8_t entries[] = {'A', '\n', 'B', '\n'};
    CHECK(file_write_atomic(path, entries, sizeof entries, false));
    r.boot();
}

void test_setlist_deferred_row_keeps_identity() {
    RecoveryRig r;
    r.save("A", 90.f);
    r.save("B", 91.f);
    r.save("C", 92.f);
    write_two_song_list(r);
    r.tempo(110.f);
    r.interval(); // pending autosave defers the request
    r.e->command(cmd(Cmd::SetListGo, 0, 0, 0, 0, int32_t(r.v->setlist_gen)));
    r.e->command(cmd(Cmd::SetListMove, 0, 0, 0, 0, 1));
    settle_workflow(r);
    CHECK(std::strcmp(r.e->project_name(), "B") != 0);
}

void test_history_keeps_outgoing_edits() {
    RecoveryRig r;
    r.save("GIG", 90.f);
    save(r, 94.f);
    list(r, "GIG");
    r.tempo(121.f);
    r.e->command(cmd(Cmd::ProjectEarlierOpen, 0, 0, 0, 0, int32_t(r.v->project_earlier.generation)));
    settle_workflow(r);
    CHECK(r.e->project().bpm == 90.f && r.v->project_dirty && r.v->saved_bpm == 94.f);
    const auto files = stage_edits::list(r.dir);
    CHECK(files.size() == 1);
    if (!files.empty()) {
        auto* p = new Project;
        CHECK(project_load_file(*p, files[0].path, g_buf, kProjectFileMax) && p->bpm == 121.f);
        delete p;
    }
}

void test_live_launch_with_slow_card() {
    enum Result { complete, write_error, shutdown };
    for (Result result : {complete, write_error, shutdown}) {
        const bool fail = result == write_error;
        RecoveryRig r;
        r.save("A", 90.f);
        r.save("B", 91.f);
        r.save("C", 92.f);
        write_two_song_list(r);
        settle_workflow(r);
        r.tempo(120.f);
        r.e->command(cmd(Cmd::PlayFromTop));
        run_blocks(*r.e, 64);
        r.e->command(cmd(Cmd::SetListGo, 0, 0, 0, 0, int32_t(r.v->setlist_gen)));
        run_blocks(*r.e, 100);
        r.e->build_view(*r.v);
        CHECK(r.v->proj_queued == 2 && r.v->proj_queued_bar == 1);
        // Keep the worker asleep through the scheduled line. The snapshot must remain immutable.
        run_blocks(*r.e, 1250);
        CHECK(!std::strcmp(r.e->project_name(), "A"));
        r.e->build_view(*r.v);
        CHECK(r.v->checkpoint_pending && !r.v->checkpoint_failed);
        r.tempo(115.f);
        if (result == shutdown) {
            r.st->shutdown(*r.e);
            r.boot();
            const auto files = stage_edits::list(r.dir);
            CHECK(files.size() == 1 && !std::strcmp(files[0].name, "C"));
            CHECK(!std::strcmp(r.e->project_name(), "A"));
            continue;
        }
        if (fail) file_fault_inject(4);
        CHECK(r.st->poll(*r.e));
        run_blocks(*r.e, 1);
        r.e->build_view(*r.v);
        CHECK(!r.v->checkpoint_pending && bool(r.v->checkpoint_failed) == fail);
        if (fail) CHECK(std::strstr(r.v->toast, "Stage edits not kept: C") && !std::strcmp(r.v->checkpoint_name, "C"));
        else {
            const auto files = stage_edits::list(r.dir);
            CHECK(files.size() == 1);
            if (!files.empty()) {
                auto* p = new Project;
                CHECK(project_load_file(*p, files[0].path, g_buf, kProjectFileMax));
                CHECK(!std::strcmp(files[0].name, "C") && p->bpm == 120.f);
                delete p;
            }
        }
    }
}

void test_dirty_launch_waits_for_current_checkpoint() {
    RecoveryRig r;
    r.save("A", 90.f);
    r.save("B", 91.f);
    r.save("C", 92.f);
    write_two_song_list(r);
    settle_workflow(r);   // read ahead before testing the launch boundary
    CHECK(r.v->setlist_preload == 2);
    r.tempo(110.f);
    r.e->command(cmd(Cmd::SetListGo, 0, 0, 0, 0, int32_t(r.v->setlist_gen)));
    run_blocks(*r.e, 64); // the card has not acknowledged the checkpoint
    CHECK(std::strcmp(r.e->project_name(), "C") == 0);
    r.tempo(112.f); // advances the outgoing revision while the old write is in flight
    settle_workflow(r);
    CHECK(std::strcmp(r.e->project_name(), "A") == 0);
    const auto files = stage_edits::list(r.dir);
    CHECK(!files.empty());
    if (!files.empty()) {
        auto* p = new Project;
        CHECK(std::strcmp(files.front().name, "C") == 0);
        CHECK(project_load_file(*p, files.front().path, g_buf, kProjectFileMax));
        CHECK(p->bpm == 112.f);
        delete p;
    }
}

void test_new_keeps_edits_and_stage_failure_still_opens() {
    for (bool fail : {false, true}) {
        RecoveryRig r;
        r.save("GIG", 100.f);
        r.tempo(119.f);
        r.e->command(cmd(Cmd::ProjectNew));
        run_blocks(*r.e, 1);
        CHECK(r.st->poll(*r.e)); // NEW has created the next project on card
        run_blocks(*r.e, 64);
        CHECK(std::strcmp(r.e->project_name(), "GIG") == 0);
        if (fail) file_fault_inject(4);
        settle_workflow(r);
        CHECK(std::strcmp(r.e->project_name(), "PROJECT 01") == 0);
        const auto files = stage_edits::list(r.dir);
        if (fail) {
            CHECK(files.empty());
            CHECK(std::strstr(r.v->toast, "Stage edits not kept"));
        } else {
            CHECK(files.size() == 1);
            if (files.size() == 1) {
                auto* p = new Project;
                CHECK(project_load_file(*p, files[0].path, g_buf, kProjectFileMax));
                CHECK(p->bpm == 119.f);
                delete p;
            }
        }
    }
}

void test_stage_restore_and_discard() {
    RecoveryRig r;
    r.save("GIG", 100.f);
    r.tempo(119.f);
    r.e->command(cmd(Cmd::ProjectNew));
    settle_workflow(r);
    CHECK(r.v->project_stage.count == 1);
    CHECK(std::strcmp(r.v->project_stage.entry[0].name, "GIG") == 0);
    const uint32_t gen = r.v->project_stage.generation;
    auto disc = [&](uint32_t g) { return cmd(Cmd::ProjectStageDiscard, 0, 0, 0, 0, int32_t(g)); };
    round_trip(*r.e, *r.st, disc(gen - 1), *r.v);
    CHECK(stage_edits::list(r.dir).size() == 1);
    round_trip(*r.e, *r.st, cmd(Cmd::ProjectStageOpen, 0, 0, 0, 0, int32_t(gen)), *r.v);
    CHECK(r.e->project().bpm == 119.f && r.v->project_dirty && !r.e->project_name()[0]);
    while (r.st->poll(*r.e)) {}
    run_blocks(*r.e, 2);
    round_trip(*r.e, *r.st, disc(gen), *r.v);
    CHECK(r.v->project_stage.count == 0 && stage_edits::list(r.dir).empty());
    char path[512];
    std::snprintf(path, sizeof path, "%s/Trash", r.dir);
    CHECK(count_entries(path) == 1);
    CHECK(r.st->project_path("GIG", path, sizeof path));
    auto* p = new Project;
    CHECK(project_load_file(*p, path, g_buf, kProjectFileMax));
    CHECK(p->bpm == 100.f);
    delete p;
}

}  // namespace

int main() {
    test_performance_snapshots();
    test_history_and_restore();
    test_same_name_and_archive_only_project();
    test_interrupted_save_and_fallback();
    test_history_follows_rename();
    test_dirty_rename_recovers();
    test_existing_name_save_as_keeps_history();
    test_pending_recover_rechecks_primary();
    test_resumed_history_keeps_saved_reference();
    test_setlist_deferred_row_keeps_identity();
    test_dirty_launch_waits_for_current_checkpoint();
    test_live_launch_with_slow_card();
    test_history_keeps_outgoing_edits();
    test_new_keeps_edits_and_stage_failure_still_opens();
    test_stage_restore_and_discard();
    return finish("test_engine_earlier_saves");
}
