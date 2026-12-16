// Named project history through real request queues, atomic saves and the startup loader.
#define main project_tests_main
#include "test_engine_projects.cpp"
#undef main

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

}  // namespace

int main() {
    test_history_and_restore();
    test_interrupted_save_and_fallback();
    test_history_follows_rename();
    return finish("test_engine_earlier_saves");
}
