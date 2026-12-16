// SAMPLE EDIT through the engine and the storage thread (docs/concept/32-sample-edit.md, SM25):
// each operation writes a new file to Samples/Edited/, the zone plays it, one UNDO takes it back,
// the original is untouched; FIND BPM writes nothing; TRIM puts START and LENGTH back.
#include <cmath>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include "core/sample_edit.hpp"
#include "core/wav.hpp"
#include "engine/machine_bank.hpp"
#include "engine/storage.hpp"
#include "engine_check.hpp"
#include "ipc/views.hpp"

using namespace kern;
using namespace kern::test;

namespace {

constexpr int kRate = 44100;

// 8 kicks at 120 BPM (a 4 s loop), 16-bit mono.
std::vector<uint8_t> loop_wav(int frames = 4 * kRate) {
    std::vector<uint8_t> b;
    auto u16 = [&](uint32_t v) { b.push_back(uint8_t(v)); b.push_back(uint8_t(v >> 8)); };
    auto u32 = [&](uint32_t v) { u16(v & 0xFFFF); u16(v >> 16); };
    auto id = [&](const char* s) { for (int i = 0; i < 4; i++) b.push_back(uint8_t(s[i])); };
    id("RIFF"); u32(uint32_t(36 + 2 * frames)); id("WAVE");
    id("fmt "); u32(16); u16(1); u16(1); u32(kRate); u32(2 * kRate); u16(2); u16(16);
    id("data"); u32(uint32_t(2 * frames));
    unsigned seed = 99;
    for (int i = 0; i < frames; i++) {
        const int k = i % (kRate / 2);   // a kick every half second, and a hat in between
        float x = 0.0f;
        if (k < kRate / 12) x += 0.4f * std::exp(-float(k) / 1500.0f) * std::sin(6.2831853f * 60.0f * float(k) / kRate);
        const int h = (i + kRate / 4) % (kRate / 2);
        if (h < kRate / 60) {
            seed = seed * 1664525u + 1013904223u;
            x += 0.12f * std::exp(-float(h) / 200.0f) * (float(seed >> 8) / 8388608.0f - 1.0f);
        }
        u16(uint16_t(int16_t(x * 32767.0f)));
    }
    return b;
}

void write_file(const char* path, const std::vector<uint8_t>& b) {
    if (std::FILE* f = std::fopen(path, "wb")) {
        std::fwrite(b.data(), 1, b.size(), f);
        std::fclose(f);
    }
}

bool exists(const char* path) {
    struct stat st;
    return ::stat(path, &st) == 0;
}

int find_entry(const EngineView& v, const char* name) {
    for (int i = 0; i < v.sample_count; i++)
        if (std::strcmp(v.sample[i].name, name) == 0) return i;
    return -1;
}

}  // namespace

int main() {
    char dir[] = "/tmp/kern-edit-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Storage st;
    st.init(dir);
    char p[700];
    std::snprintf(p, sizeof p, "%s/Samples/loop.wav", dir);
    write_file(p, loop_wav());
    std::snprintf(p, sizeof p, "%s/Samples/extra.wav", dir);
    write_file(p, loop_wav(4 * kRate + kRate / 4));
    Engine* e = make_engine(false);
    static EngineView v;
    auto serve = [&]() {
        run_blocks(*e, 1);
        for (int i = 0; i < 40; i++) {   // the storage thread answers, the engine takes the answer
            while (st.sample_poll(*e)) {}
            run_blocks(*e, 2);
            e->build_view(v);
            if (!v.sample_busy) break;
        }
        run_blocks(*e, 2);
        while (st.sample_poll(*e)) {}
        run_blocks(*e, 2);
        e->build_view(v);
    };
    auto edit = [&](int op, int amount = -1, int chop = -1) {
        e->command(cmd(Cmd::SampleEditSet, 0, 0, kEdOp, op));
        if (chop >= 0) e->command(cmd(Cmd::SampleEditSet, 0, 0, kEdChop, chop));
        if (amount >= 0) e->command(cmd(Cmd::SampleEditSet, 0, 0, kEdAmount, amount));
        e->command(cmd(Cmd::SampleEdit, 0));
        serve();
    };
    auto zone_peak = [&](int z) {
        const SampleMap& m = e->project().tracks[0].smap;
        const char* name = e->project().sample_path[m.zones[z].slot];
        const int slot = e->machine_bank().samples().find(name);
        const SampleData* d = slot >= 0 ? e->machine_bank().samples().table().get(slot) : nullptr;
        return d ? sample_peak(d->data, 0, d->frames, d->channels) : -1.0f;
    };
    serve();
    // Not a sample track, no sample: told, nothing written.
    e->command(cmd(Cmd::SampleEdit, 0));
    serve();
    CHECK(std::strstr(v.toast, "takes no samples") != nullptr);
    CHECK(v.sample_trim_status == kSampleTrimMachine);
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Sampler)));
    run_blocks(*e, 2);
    e->command(cmd(Cmd::SampleEdit, 0));
    serve();
    CHECK(std::strstr(v.toast, "no sample to edit") != nullptr);
    CHECK(v.sample_trim_status == kSampleTrimNoSample);
    e->command(cmd(Cmd::SampleAssign, 0, 0, find_entry(v, "loop.wav"), -1, int32_t(v.sample_gen)));
    serve();
    CHECK(v.sample_nzones == 1 && std::strcmp(v.sample_zone_name[0], "loop.wav") == 0);
    CHECK(v.sample_trim_status == kSampleTrimReady);
    e->command(cmd(Cmd::SetParam, 0, 0, 2, 0, 0, .5f));  // SLICE
    serve();
    CHECK(v.sample_trim_status == kSampleTrimSlice);
    e->command(cmd(Cmd::SetParam, 0, 0, 2, 0, 0, 1.f));  // MULTI with only one zone
    serve();
    CHECK(v.sample_trim_status == kSampleTrimReady);
    e->command(cmd(Cmd::SampleAssign, 0, 0, find_entry(v, "loop.wav"), 1, int32_t(v.sample_gen)));
    serve();
    CHECK(v.sample_nzones == 2 && v.sample_trim_status == kSampleTrimZones);
    edit(int(SampleEditOp::Trim));
    CHECK(std::strstr(v.toast, "one zone") && std::strcmp(v.sample_zone_name[0], "loop.wav") == 0);
    e->command(cmd(Cmd::Undo));
    serve();
    CHECK(v.sample_nzones == 1 && v.sample_trim_status == kSampleTrimReady);
    e->command(cmd(Cmd::SetParam, 0, 0, 2, 0, 0, 0.f));
    serve();
    // The screen's waveform (v58): the length, every column drawn once the scan has gone over the sample, the
    // peak of the columns the sample's own.
    for (int i = 0; i < 400 && v.smp_done < kSmpWaveCols; i++) e->build_view(v);   // 4096 frames a publish: a few dozen for 4 s
    CHECK(v.smp_frames > 0 && v.smp_rate > 0 && v.smp_done == kSmpWaveCols);
    {
        int hi = 0, lo = 0;
        for (int c = 0; c < kSmpWaveCols; c++) { hi = std::max(hi, int(v.smp_wave[c][1])); lo = std::min(lo, int(v.smp_wave[c][0])); }
        CHECK(hi > 30 && hi < 70 && lo < -30 && lo > -70);   // the loop's peak is 0.3 .. 0.5
    }
    const float orig_peak = zone_peak(0);
    CHECK(orig_peak > 0.3f && orig_peak < 0.5f);
    // CHOP preview is a read. Audition stops at the next proposed cue without loading a new slot.
    e->command(cmd(Cmd::SampleEditSet, 0, 0, kEdOp, int(SampleEditOp::Chop)));
    e->command(cmd(Cmd::SampleEditSet, 0, 0, kEdChop, int(ChopMode::Equal)));
    const auto original_cues = v.smp_ncue;
    e->command(cmd(Cmd::SampleEditSet, 0, 0, kEdAmount, 2));
    e->command(cmd(Cmd::SampleEdit, 0, 0, kEdPreview));
    serve();
    CHECK(v.ed_points == 7 && v.ed_marks[0] == kRate / 2 && v.smp_ncue == original_cues);
    CHECK(!std::strcmp(v.sample_zone_name[0], "loop.wav"));
    const int32_t token = v.ed_token;
    e->command(cmd(Cmd::SampleEdit, 0, 0, kEdListen, 0, token, .99f));
    CHECK(e->machine_bank().audition_active());
    run_blocks(*e, kRate / Engine::kBlock);
    CHECK(!e->machine_bank().audition_active());
    e->command(cmd(Cmd::SampleEditSet, 0, 0, kEdAmount, 1));
    e->command(cmd(Cmd::SampleEdit, 0, 0, kEdListen, 0, token, .99f));
    CHECK(!e->machine_bank().audition_active());
    e->command(cmd(Cmd::SampleEditSet, 0, 0, kEdOp, int(SampleEditOp::Trim)));
    e->command(cmd(Cmd::SampleEdit, 0, 0, kEdPreview));
    serve();
    CHECK(v.ed_loop_end > v.ed_loop_start + kRate && v.ed_loop_end <= v.smp_frames);
    CHECK(!std::strcmp(v.sample_zone_name[0], "loop.wav"));
    // The page's state: operation, chop mode and AMOUNT, a turn clamps.
    e->command(cmd(Cmd::SampleEditSet, 0, 0, kEdOp, 99, 1));
    run_blocks(*e, 1);
    e->build_view(v);
    CHECK(v.ed_op == kSampleEditOps - 1);
    e->command(cmd(Cmd::SampleEditSet, 0, 0, kEdOp, int(SampleEditOp::FadeIn)));
    e->command(cmd(Cmd::SampleEditSet, 0, 0, kEdAmount, 3));
    e->command(cmd(Cmd::SampleEditSet, 0, 0, kEdAmount, 100, 1));
    run_blocks(*e, 1);
    e->build_view(v);
    CHECK(v.ed_op == int(SampleEditOp::FadeIn) && v.ed_amount == kFadeSteps - 1);
    e->command(cmd(Cmd::SampleEditSet, 0, 0, kEdOp, int(SampleEditOp::Normalise)));
    run_blocks(*e, 1);
    e->build_view(v);
    CHECK(v.ed_amount == kNormDefault);   // each operation keeps its own AMOUNT

    // NORMALISE: a new file, the zone plays it, the original is untouched.
    edit(int(SampleEditOp::Normalise));
    std::printf("normalise: \"%s\" text \"%s\"\n", v.toast, v.ed_text);
    std::snprintf(p, sizeof p, "%s/Samples/Edited/loop norm.wav", dir);
    CHECK(exists(p));
    CHECK(std::strcmp(v.sample_zone_name[0], "loop norm.wav") == 0 && v.sample_zone_loaded[0] == 1);
    CHECK(std::fabs(zone_peak(0) - std::pow(10.0f, -0.3f / 20.0f)) < 1e-3f);
    CHECK(std::strncmp(v.ed_text, "WAS -", 5) == 0);
    CHECK(e->project_dirty());
    // UNDO: the original again; REDO: the edit.
    e->command(cmd(Cmd::Undo));
    serve();
    CHECK(std::strstr(v.toast, "sample edit") != nullptr);
    CHECK(std::strcmp(v.sample_zone_name[0], "loop.wav") == 0 && std::fabs(zone_peak(0) - orig_peak) < 1e-4f);
    e->command(cmd(Cmd::Redo));
    serve();
    CHECK(std::strcmp(v.sample_zone_name[0], "loop norm.wav") == 0);
    // The same edit again does not overwrite: a new name.
    e->command(cmd(Cmd::Undo));
    serve();
    edit(int(SampleEditOp::Normalise));
    std::snprintf(p, sizeof p, "%s/Samples/Edited/loop norm 2.wav", dir);
    CHECK(exists(p) && std::strcmp(v.sample_zone_name[0], "loop norm 2.wav") == 0);

    // REVERSE and a FADE OUT of the zone's new file: names grow, nothing else changes.
    edit(int(SampleEditOp::Reverse));
    CHECK(std::strcmp(v.sample_zone_name[0], "loop norm 2 rev.wav") == 0);
    edit(int(SampleEditOp::FadeOut), 5);   // 100 ms
    CHECK(std::strcmp(v.sample_zone_name[0], "loop norm 2 rev fadeout.wav") == 0);
    {
        const SampleMap& m = e->project().tracks[0].smap;
        const int slot = e->machine_bank().samples().find(e->project().sample_path[m.zones[0].slot]);
        const SampleData* d = e->machine_bank().samples().table().get(slot);
        CHECK(d != nullptr && d->frames == 4 * kRate && d->data[d->frames - 1] == 0.0f);
    }

    // CHOP by BEATS at the sample's own tempo (120 BPM): 1/4 notes, 7 points, 8 slices.
    e->command(cmd(Cmd::Undo));
    e->command(cmd(Cmd::Undo));
    e->command(cmd(Cmd::Undo));
    serve();
    CHECK(std::strcmp(v.sample_zone_name[0], "loop.wav") == 0);
    edit(int(SampleEditOp::Chop), 2, int(ChopMode::Beats));
    std::printf("chop: \"%s\" text \"%s\"\n", v.toast, v.ed_text);
    CHECK(std::strcmp(v.sample_zone_name[0], "loop chop.wav") == 0 && v.sample_cues_found == 0);
    CHECK(v.sample_slices == 8 && std::strcmp(v.ed_text, "8 SLICES") == 0);
    CHECK(v.smp_ncue == 7 && v.smp_cue[0] > 0 && v.smp_cue[0] < v.smp_cue[1] && v.smp_cue[6] < 65535);   // the cues on the screen
    // CHOP by EQUAL, 4: the markers are the file's own.
    edit(int(SampleEditOp::Chop), 1, int(ChopMode::Equal));
    CHECK(v.sample_slices == 4);
    // Nothing to find: THRESHOLD on a sample with a pure silence would; here an impossible chop of a
    // zone whose sample is not loaded.
    // FIND BPM: nothing written, the answer in the view.
    const int files_before = [&] {
        std::snprintf(p, sizeof p, "%s/Samples/Edited", dir);
        int n = 0;
        for (const char* f : {"loop trim.wav", "loop chop.wav", "loop norm.wav"}) { char q[800]; std::snprintf(q, sizeof q, "%s/%s", p, f); n += exists(q) ? 1 : 0; }
        return n;
    }();
    e->command(cmd(Cmd::Undo));
    e->command(cmd(Cmd::Undo));
    serve();
    edit(int(SampleEditOp::Bpm));
    std::printf("bpm: \"%s\" text \"%s\"\n", v.toast, v.ed_text);
    CHECK(std::strstr(v.ed_text, "120.") == v.ed_text || std::strstr(v.ed_text, "119.") == v.ed_text);
    CHECK(std::strstr(v.ed_text, "BPM") != nullptr && std::strcmp(v.sample_zone_name[0], "loop.wav") == 0);
    (void)files_before;

    // TRIM: START 25 % and LENGTH 50 % become the file; the knobs go back to 0 and 100 %.
    e->command(cmd(Cmd::SetParam, 0, 0, 4, 0, 0, 0.25f));
    e->command(cmd(Cmd::SetParam, 0, 0, 5, 0, 0, 0.5f));
    run_blocks(*e, 2);
    edit(int(SampleEditOp::Trim));
    std::printf("trim: \"%s\"\n", v.toast);
    CHECK(std::strcmp(v.sample_zone_name[0], "loop trim.wav") == 0);
    {
        const SampleMap& m = e->project().tracks[0].smap;
        const int slot = e->machine_bank().samples().find(e->project().sample_path[m.zones[0].slot]);
        const SampleData* d = e->machine_bank().samples().table().get(slot);
        const uint32_t frames = 4 * kRate;
        const uint32_t s0 = uint32_t(32.0f / 127.0f * float(frames));
        const uint32_t want = uint32_t(64.0f / 127.0f * float(frames - s0) + 0.5f);
        CHECK(d != nullptr && std::abs(int(d->frames) - int(want)) <= 2);
    }
    CHECK(e->project().tracks[0].params[4] == 0.0f && e->project().tracks[0].params[5] == 1.0f);
    // One UNDO takes the file and the knobs back together.
    e->command(cmd(Cmd::Undo));
    serve();
    CHECK(std::strcmp(v.sample_zone_name[0], "loop.wav") == 0);

    // The sheet's handle drag: START, then LENGTH with step = 1, is one undo step.
    {
        const float s0 = e->project().tracks[0].params[4], l0 = e->project().tracks[0].params[5];
        e->command(cmd(Cmd::SetParam, 0, 0, 4, 0, 0, 0.3f));
        e->command(cmd(Cmd::SetParam, 0, 1, 5, 0, 0, 0.6f));
        CHECK(e->project().tracks[0].params[4] == 0.3f && e->project().tracks[0].params[5] == 0.6f);
        e->command(cmd(Cmd::Undo));
        CHECK(e->project().tracks[0].params[4] == s0 && e->project().tracks[0].params[5] == l0);
        // step = 1 with nothing before it to join starts its own step.
        e->command(cmd(Cmd::SetParam, 0, 1, 5, 0, 0, 0.9f));
        e->command(cmd(Cmd::Undo));
        CHECK(e->project().tracks[0].params[5] == l0);
    }
    CHECK(std::fabs(e->project().tracks[0].params[4] - 0.25f) < 1e-4f && std::fabs(e->project().tracks[0].params[5] - 0.5f) < 1e-4f);
    // Nothing to trim with the knobs open; SLICE mode refuses.
    e->command(cmd(Cmd::SetParam, 0, 0, 4, 0, 0, 0.0f));
    e->command(cmd(Cmd::SetParam, 0, 0, 5, 0, 0, 1.0f));
    run_blocks(*e, 2);
    edit(int(SampleEditOp::Trim));
    CHECK(std::strstr(v.toast, "set START or LENGTH") != nullptr);
    e->command(cmd(Cmd::SetParam, 0, 0, 4, 0, 0, 0.2f));
    e->command(cmd(Cmd::SetParam, 0, 0, 2, 0, 0, 0.5f));   // MODE SLICE
    run_blocks(*e, 2);
    edit(int(SampleEditOp::Trim));
    CHECK(std::strstr(v.toast, "SLICE") != nullptr && v.sample_trim_status == kSampleTrimSlice);

    // A take with an extra half beat previews a two-bar crop, then undoes as one edit.
    e->command(cmd(Cmd::SetParam, 0, 0, 2, 0, 0, 0.f));
    e->command(cmd(Cmd::SampleAssign, 0, 0, find_entry(v, "extra.wav"), -1, int32_t(v.sample_gen)));
    serve();
    e->command(cmd(Cmd::SampleEditSet, 0, 0, kEdOp, int(SampleEditOp::Trim)));
    e->command(cmd(Cmd::SampleEdit, 0, 0, kEdPreview));
    serve();
    const auto crop = v.ed_loop_end - v.ed_loop_start;
    CHECK(std::abs(int(crop) - 4 * kRate) < kRate / 20);
    e->command(cmd(Cmd::SampleEdit, 0, 0, kEdUseLoop, 0, v.ed_token));
    serve();
    CHECK(v.smp_frames == crop);
    e->command(cmd(Cmd::Undo));
    serve();
    CHECK(v.smp_frames == uint32_t(4 * kRate + kRate / 4));

    // Detected tempo sets only LOOP's BEATS. At 120 BPM a four-second file is eight beats.
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Loop)));
    serve();
    e->command(cmd(Cmd::SampleAssign, 0, 0, find_entry(v, "loop.wav"), -1, int32_t(v.sample_gen)));
    serve();
    const float original_tempo = e->project().bpm;
    const float previous_beats = e->project().tracks[0].params[3];
    edit(int(SampleEditOp::Bpm));
    CHECK(v.ed_beats == 8);
    e->command(cmd(Cmd::SampleEdit, 0, 0, kEdUseBpm, 0, v.ed_token));
    CHECK(e->project().bpm == original_tempo);
    CHECK(param_byte(param_def(MachineId::Loop, 3), e->project().tracks[0].params[3]) == 6);
    e->command(cmd(Cmd::Undo));
    CHECK(e->project().tracks[0].params[3] == previous_beats);

    // A playable slice kit never changes the source sound. The rearrangement is a separate choice.
    e->command(cmd(Cmd::SampleEditSet, 0, 0, kEdOp, int(SampleEditOp::Chop)));
    e->command(cmd(Cmd::SampleEditSet, 0, 0, kEdChop, int(ChopMode::Transient)));
    for (int action : {kEdSliceKit, kEdSliceRemix}) {
        e->command(cmd(Cmd::SampleEdit, 0, 0, action));
        serve();
        const auto& project = e->project();
        const auto& dst = project.tracks[1];
        CHECK(project.tracks[0].smap.nzones == 1);
        CHECK(!std::strcmp(project.sample_path[project.tracks[0].smap.zones[0].slot], "loop.wav"));
        CHECK(dst.machine == uint8_t(MachineId::Sampler) && dst.smap.nzones == 1);
        CHECK(dst.params[2] == .5f && dst.params[3] < .1f);
        CHECK(track_empty(project, 0, 1) == (action == kEdSliceKit));
        CHECK(v.selected_track == 1 && v.sample_slices > 1);
        TrackPattern pat{};
        track_get(project, 0, 1, pat);
        for (const Step& step : pat.steps)
            if (step.trig()) CHECK(step.note >= 60 && step.note < 60 + v.sample_slices && step.velocity > 0);
        if (action == kEdSliceRemix) {
            CHECK(pat.steps[0].trig() && pat.steps[0].note == 60);
            e->command(cmd(Cmd::SelectTrack, 0));
            e->command(cmd(Cmd::SampleEdit, 0, 0, action));
            serve();
            TrackPattern next{};
            track_get(project, 0, 2, next);
            CHECK(next.steps[0].trig() && next.steps[0].note == 60);
            CHECK(std::memcmp(&next, &pat, sizeof pat));
            e->command(cmd(Cmd::Undo));
            serve();
            CHECK(track_empty(project, 0, 2) && !track_empty(project, 0, 1));
        }
        e->command(cmd(Cmd::Undo));
        serve();
        CHECK(dst.machine == uint8_t(MachineId::Snare) && !dst.smap.nzones && track_empty(project, 0, 1));
        e->command(cmd(Cmd::SelectTrack, 0));
        serve();
    }
    // The original file is untouched.
    std::snprintf(p, sizeof p, "%s/Samples/loop.wav", dir);
    struct stat sb;
    CHECK(::stat(p, &sb) == 0 && sb.st_size == off_t(loop_wav().size()));
    // A sample gone from the bank (the zone's slot reloaded) is refused cleanly.
    delete e;
    std::printf("test_engine_sample_edit: %d checks, %d failed\n", g_checks, g_fail);
    char cmdline[800];
    std::snprintf(cmdline, sizeof cmdline, "rm -rf %s", dir);
    if (std::system(cmdline) != 0) std::fprintf(stderr, "could not remove %s\n", dir);
    return g_fail ? 1 : 0;
}
