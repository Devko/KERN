#include "sample_fixture.hpp"
#include "core/settings.hpp"
#include "core/songauto.hpp"
#include <sys/resource.h>
#include <chrono>
#include <thread>

int main() {
    char dir[] = "/tmp/kern-export-regression-XXXXXX";
    CHECK(mkdtemp(dir));
    Storage st;
    st.init(dir);
    char path[600];
    std::snprintf(path, sizeof path, "%s/Samples/hit.wav", dir);
    // Opt in on a host with room for a live engine and two concurrent renderers.
    const bool stress = std::getenv("KERN_TEST_EXPORT_STRESS") != nullptr;
    auto bytes = wav16(stress ? 16 * 1024 * 1024 : 4410);
    FILE* f = std::fopen(path, "wb");
    CHECK(f);
    CHECK(std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size());
    CHECK(std::fclose(f) == 0);
    std::vector<uint8_t>().swap(bytes);
    Engine* e = make_engine(false);
    Project* p = new Project;
    project_init(*p);
    p->chain_len = 1;
    CHECK(auto_put(*auto_take(p->song_auto, 0), 0, 100));
    track_init(p->tracks[0], MachineId::Sampler, 0);
    add_zone(*p, 0, "hit.wav", 60, 0, 127);
    e->set_project(*p);
    for (auto op : {Cmd::Save, Cmd::Load}) {
        e->command(cmd(op, 0, 0, 0, 1));
        run_blocks(*e, 2);
        st.poll(*e);
        run_blocks(*e, 100);
    }
    const int live_slot = e->machine_bank().samples().find("hit.wav");
    CHECK(live_slot >= 0);
    e->command(cmd(Cmd::ToggleStep, 0, 0));
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kExSource, kExportSong));
    e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kExStems, 0));
    for (int pass = 0; pass < 2; pass++) {
        e->set_project_name("ONE", false);
        if (pass) CHECK(::unlink(path) == 0);
        e->command(cmd(Cmd::Setting, 0, 0, 0, settings::kExGo, 0));
        run_blocks(*e, 2);
        const auto& lane = e->storage_project().song_auto.lane[0];
        CHECK(lane.n == 1 && lane.pt[0].v == 100);
        if (stress && !pass) {
            CHECK(e->machine_bank().samples().bytes() >= (64u << 20));
            PreviewRequest request{};
            request.token = 7;
            request.candidate_seq = 1;
            track_init(request.reference.track, MachineId::Sampler, 0);
            request.reference.track.smap = p->tracks[0].smap;
            std::snprintf(request.reference.sample_path[0], kSamplePathLen, "preview.wav");
            request.candidate = request.reference;
            preset_capture(request.candidate.track, request.candidate_preset);
            std::snprintf(request.candidate_preset.sample, kSamplePathLen, "preview.wav");
            write_file((std::string(dir) + "/Samples/preview.wav").c_str(), wav16(1024 * 1024));
            e->preview_wanted_token.store(request.token);
            CHECK(e->to_preview.push(request));
        }
        st.poll(*e);  // starts the preview before admitting the export
        if (stress && !pass) {
            CHECK(e->export_status.state.load() == kExRunning || e->export_status.state.load() == kExDone);
            PreviewResult result{};
            for (int i = 0; i < 15000 && !e->from_preview.pop(result); ++i) {
                st.preview_poll(*e);
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            CHECK(result.token == 7 && result.ok);
            CHECK(e->machine_bank().samples().find("hit.wav") == live_slot);
            CHECK(::unlink((std::string(dir) + "/Samples/preview.wav").c_str()) == 0);
            rusage usage{};
            CHECK(getrusage(RUSAGE_SELF, &usage) == 0);
            std::printf("64 MiB decoded sample, concurrent preview and export, peak RSS %ld KiB\n", usage.ru_maxrss);
        }
        e->set_project_name("TWO", false);
        for (int i = 0; i < 6000 && e->export_status.state.load() == kExRunning; i++) {
            run_blocks(*e, 2);
            st.poll(*e);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        run_blocks(*e, 4);
        EngineView* v = new EngineView;
        e->build_view(*v);
        if (!pass) {
            CHECK(v->ex_state == kExDone);
            CHECK(std::strstr(v->toast, "Export/ONE-001"));
        } else {
            CHECK(v->ex_state == kExFailed);
            CHECK(std::strstr(v->toast, "sample"));
            CHECK(e->machine_bank().samples().find("hit.wav") == live_slot);
        }
        delete v;
    }
    { // Short render limit: keep valid labeled partial audio and its actual duration.
        Engine* render = make_engine();
        ExportOptions opt;
        opt.source = kExportPattern4;
        opt.stems = 0;
        opt.midi = 0;
        opt.max_seconds = 1;
        Project* prepared = new Project(render->project());
        CHECK(export_prepare_project(*prepared, opt));
        render->set_project(*prepared);
        delete prepared;
        char folder[512];
        int seq;
        CHECK(export_make_folder(dir, "CAP", false, folder, sizeof folder, &seq));
        ExportStatus status;
        ExportResult result;
        CHECK(export_run(*render, folder, "CAP", opt, status, &result));
        CHECK(result.capped && result.frames >= 44100 && result.frames < 10 * 44100);
        char cap_label[600];
        std::snprintf(cap_label, sizeof cap_label, "%s/CAPPED.txt", folder);
        struct stat cap_stat{};
        CHECK(::stat(cap_label, &cap_stat) == 0 && cap_stat.st_size > 0);
        delete render;
        e->export_status.seconds.store(uint32_t(result.frames / 44100));
        e->export_status.capped.store(1);
        const char* label = "CAP-001";
        for (size_t i = 0; i < 64; i++) e->export_status.folder[i].store(i < std::strlen(label) ? label[i] : 0);
        e->export_status.state.store(kExDone);
        e->export_status.run.fetch_add(1);
        run_blocks(*e, 2);
        EngineView* v = new EngineView;
        e->build_view(*v);
        CHECK(std::strstr(v->toast, " CAP"));
        CHECK(std::strstr(v->toast, "Export/CAP-001"));
        char status_text[40];
        settings::text(*v, settings::kExState, status_text, sizeof status_text);
        CHECK(std::strstr(status_text, "CAPPED"));
        delete v;
    }
    { // Completion must fit the 48-byte toast even with the longest project name.
        const char* folder = "12345678901234567890123-999";
        for (int capped = 0; capped < 2; capped++) {
            for (size_t i = 0; i < 64; i++)
                e->export_status.folder[i].store(i < std::strlen(folder) ? folder[i] : 0);
            e->export_status.seconds.store(1808);
            e->export_status.files.store(65);
            e->export_status.capped.store(uint8_t(capped));
            e->export_status.state.store(kExDone);
            e->export_status.run.fetch_add(1);
            run_blocks(*e, 2);
            EngineView* v = new EngineView;
            e->build_view(*v);
            CHECK(std::strstr(v->toast, "Export/12345678901234567890123-999"));
            CHECK(std::strstr(v->toast, "30:08"));
            CHECK(v->ex_capped == capped);
            if (capped) CHECK(std::strstr(v->toast, " CAP"));
            delete v;
        }
    }
    delete p;
    delete e;
    return finish("test_engine_export_regressions");
}
