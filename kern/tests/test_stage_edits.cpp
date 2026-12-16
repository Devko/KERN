// Stage copy storage policy: full project snapshots, atomic writes and bounded retention.
#include <cstdlib>
#include <memory>
#include <sys/stat.h>

#include "core/projfile.hpp"
#include "engine/stage_edits.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

int main() {
    char folder[] = "/tmp/kern-stage-XXXXXX";
    CHECK(mkdtemp(folder) != nullptr);
    auto project = std::make_unique<Project>();
    auto restored = std::make_unique<Project>();
    auto scratch = std::make_unique<uint8_t[]>(kProjectFileMax);
    project_init(*project);
    constexpr std::time_t now = 1797415200;

    char primary[512];
    std::snprintf(primary, sizeof primary, "%s/project.kern", folder);
    project->bpm = 90.f;
    CHECK(project_save_file(*project, primary, scratch.get(), kProjectFileMax));
    const size_t primary_size = file_read(primary, scratch.get(), kProjectFileMax);
    CHECK(primary_size > 0);
    const std::vector<uint8_t> primary_bytes(scratch.get(), scratch.get() + primary_size);

    for (int i = 0; i <= stage_edits::kKeep; ++i) {
        project->bpm = float(120 + i);
        CHECK(stage_edits::preserve(folder, i == 19 ? "" : "OPENER", *project, scratch.get(), now));
    }
    const auto files = stage_edits::list(folder);
    CHECK(files.size() == stage_edits::kKeep);
    if (files.size() == stage_edits::kKeep) {
        CHECK(std::strcmp(files[0].name, "OPENER") == 0);
        CHECK(std::strcmp(files[1].name, "Untitled") == 0);
        CHECK(project_load_file(*restored, files.front().path, scratch.get(), kProjectFileMax));
        CHECK(restored->bpm == 140.f);
        CHECK(project_load_file(*restored, files.back().path, scratch.get(), kProjectFileMax));
        CHECK(restored->bpm == 121.f);
    }
    CHECK(file_read(primary, scratch.get(), kProjectFileMax) == primary_size &&
          std::memcmp(scratch.get(), primary_bytes.data(), primary_size) == 0);

    file_fault_inject(4);
    CHECK(!stage_edits::preserve(folder, "OPENER", *project, scratch.get(), now + 1));
    const auto after_cut = stage_edits::list(folder);
    CHECK(after_cut.size() == files.size());
    if (!after_cut.empty() && !files.empty()) {
        CHECK(std::strcmp(after_cut.front().path, files.front().path) == 0);
        CHECK(std::strcmp(after_cut.back().path, files.back().path) == 0);
    }
    // A changed device clock must not cause pruning of the just-committed snapshot.
    CHECK(stage_edits::preserve(folder, "CLOCK RESET", *project, scratch.get(), now - 60));
    const auto after_reset = stage_edits::list(folder);
    CHECK(after_reset.size() == stage_edits::kKeep);
    if (!after_reset.empty()) CHECK(std::strcmp(after_reset.back().name, "CLOCK RESET") == 0);
    return finish("test_stage_edits");
}
