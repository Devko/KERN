// Presets for every machine (docs/concept/13-presets.md §3) and the factory samples behind the
// SAMPLER's and LOOP's (15 SP8): every machine has factory presets; every factory preset of a
// sample machine names a factory sample; the samples are written as WAVs KERN reads back (roots,
// the pad's loop, the loops' cues), the same bytes every time, once; a factory preset fills an
// empty track and leaves a filled one alone; a user preset brings its own samples back; one UNDO
// takes sound and samples together; the SAMPLE line of a .kpre round-trips.
#include <cmath>
#include <cstdio>
#include <string>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include "core/presets.hpp"
#include "core/machines.hpp"
#include "core/wav.hpp"
#include "engine/factory_samples.hpp"
#include "engine/storage.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

std::vector<uint8_t> read_file(const char* path) {
    std::vector<uint8_t> b;
    FILE* f = std::fopen(path, "rb");
    if (!f) return b;
    std::fseek(f, 0, SEEK_END);
    b.resize(size_t(std::ftell(f)));
    std::fseek(f, 0, SEEK_SET);
    if (std::fread(b.data(), 1, b.size(), f) != b.size()) b.clear();
    std::fclose(f);
    return b;
}

int count_wavs(const char* dir) {
    int n = 0;
    if (DIR* d = opendir(dir)) {
        while (dirent* de = readdir(d)) {
            if (de->d_name[0] == '.') continue;
            char p[700];
            std::snprintf(p, sizeof p, "%s/%s", dir, de->d_name);
            struct stat st;
            if (::stat(p, &st) != 0) continue;
            if (S_ISDIR(st.st_mode)) n += count_wavs(p);
            else if (std::strstr(de->d_name, ".wav")) n++;
        }
        closedir(d);
    }
    return n;
}

// A factory file, or a folder that holds factory files.
bool names_factory(const char* path) {
    if (factory_sample_find(path) >= 0) return true;
    const size_t n = std::strlen(path);
    for (int i = 0; i < factory_sample_count(); i++)
        if (std::strncmp(factory_sample_path(i), path, n) == 0 && factory_sample_path(i)[n] == '/') return true;
    return false;
}

int factory_index(MachineId m, const char* name) {
    for (int i = 0; i < factory_preset_count(m); i++)
        if (std::strcmp(factory_preset_name(m, i), name) == 0) return i;
    return -1;
}

void test_every_machine_has_presets() {
    for (int m = 0; m < kMachineCount; m++) {
        const MachineId id = MachineId(m);
        const int n = factory_preset_count(id);
        CHECK(n >= 8);
        if (n < 8) std::printf("  %s: %d factory presets\n", machine_desc(id).key, n);
        int dup = 0, bad_sample = 0;
        for (int i = 0; i < n; i++) {
            CHECK(factory_preset_name(id, i)[0] != 0);
            for (int k = 0; k < i; k++) dup += std::strcmp(factory_preset_name(id, i), factory_preset_name(id, k)) == 0;
            Preset p;
            CHECK(factory_preset(id, i, p));
            if (machine_has(id, kMachSampleMap)) bad_sample += !(p.sample[0] && names_factory(p.sample));
            else bad_sample += p.sample[0] != 0;
        }
        CHECK(dup == 0);
        CHECK(bad_sample == 0);
        if (bad_sample) std::printf("  %s: %d presets with a wrong sample\n", machine_desc(id).key, bad_sample);
    }
}

void test_text() {
    Preset p;
    CHECK(factory_preset(MachineId::Loop, factory_index(MachineId::Loop, "VOCAL"), p));
    CHECK(std::strcmp(p.sample, "KERN Factory/Loops/Vox 120 BPM.wav") == 0);
    char buf[2048];
    const size_t n = preset_write_text(p, buf, sizeof buf);
    CHECK(n > 0 && std::strstr(buf, "SAMPLE = KERN Factory/Loops/Vox 120 BPM.wav\n") != nullptr);
    Preset q;
    CHECK(preset_read_text(q, MachineId::Loop, buf, n));
    CHECK(std::strcmp(q.sample, p.sample) == 0);
    // Out of Samples/: ignored. A machine that plays no samples: ignored.
    const char* evil = "KERN PRESET 1\nMACHINE SAMPLER\nSAMPLE = ../../etc/passwd\n";
    CHECK(preset_read_text(q, MachineId::Sampler, evil, std::strlen(evil)) && q.sample[0] == 0);
    const char* abs = "KERN PRESET 1\nMACHINE SAMPLER\nSAMPLE = /etc/passwd\n";
    CHECK(preset_read_text(q, MachineId::Sampler, abs, std::strlen(abs)) && q.sample[0] == 0);
    const char* va = "KERN PRESET 1\nMACHINE VA\nSAMPLE = a.wav\n";
    CHECK(preset_read_text(q, MachineId::Va, va, std::strlen(va)) && q.sample[0] == 0);
    // Which samples a track should take.
    CHECK(std::strcmp(preset_sample_wanted(p, true, false), p.sample) == 0);   // factory, empty track
    CHECK(preset_sample_wanted(p, true, true)[0] == 0);                          // factory, filled: kept
    CHECK(std::strcmp(preset_sample_wanted(p, false, true), p.sample) == 0);   // user: always
}

void test_capture_samples() {
    Project* pr = new Project;
    project_init(*pr);
    Track& t = pr->tracks[0];
    t.machine = uint8_t(MachineId::Sampler);
    std::snprintf(pr->sample_path[0], kSamplePathLen, "Kits/A/kick.wav");
    std::snprintf(pr->sample_path[1], kSamplePathLen, "Kits/A/snare.wav");
    std::snprintf(pr->sample_path[2], kSamplePathLen, "Kits/B/hat.wav");
    std::snprintf(pr->sample_path[3], kSamplePathLen, "top.wav");
    Preset p;
    t.smap = SampleMap{};
    preset_capture_samples(*pr, 0, p);
    CHECK(p.sample[0] == 0);
    t.smap.nzones = 1;
    t.smap.zones[0].slot = 0;
    preset_capture_samples(*pr, 0, p);
    CHECK(std::strcmp(p.sample, "Kits/A/kick.wav") == 0);
    t.smap.nzones = 2;
    t.smap.zones[1].slot = 1;
    preset_capture_samples(*pr, 0, p);
    CHECK(std::strcmp(p.sample, "Kits/A") == 0);
    t.smap.zones[1].slot = 2;   // two folders: no one path
    preset_capture_samples(*pr, 0, p);
    CHECK(p.sample[0] == 0);
    t.smap.zones[0].slot = 3;   // the top of Samples/: no folder
    t.smap.zones[1].slot = 3;
    preset_capture_samples(*pr, 0, p);
    CHECK(p.sample[0] == 0);
    t.machine = uint8_t(MachineId::Va);
    t.smap.nzones = 1;
    preset_capture_samples(*pr, 0, p);
    CHECK(p.sample[0] == 0);
    delete pr;
}

void test_files() {
    char a[] = "/tmp/kern-fs-a-XXXXXX", b[] = "/tmp/kern-fs-b-XXXXXX";
    CHECK(mkdtemp(a) != nullptr && mkdtemp(b) != nullptr);
    CHECK(factory_samples_install(a) == factory_sample_count());
    CHECK(factory_samples_install(a) == 0);   // there: nothing written again
    CHECK(count_wavs(a) == factory_sample_count());
    CHECK(factory_sample_count() == 16);
    // A deleted file stays deleted; asked for, it comes back the same.
    char p[700];
    std::snprintf(p, sizeof p, "%s/%s", a, factory_sample_path(0));
    const std::vector<uint8_t> kick = read_file(p);
    CHECK(::unlink(p) == 0);
    CHECK(factory_samples_install(a) == 0 && count_wavs(a) == factory_sample_count() - 1);
    CHECK(factory_sample_write(a, 0) && read_file(p) == kick);
    CHECK(factory_samples_install(b) == factory_sample_count());
    size_t total = 0;
    for (int i = 0; i < factory_sample_count(); i++) {
        char pa[700], pb[700];
        std::snprintf(pa, sizeof pa, "%s/%s", a, factory_sample_path(i));
        std::snprintf(pb, sizeof pb, "%s/%s", b, factory_sample_path(i));
        const std::vector<uint8_t> x = read_file(pa);
        CHECK(!x.empty() && x == read_file(pb));   // the same bytes every run
        total += x.size();
        WavInfo w;
        CHECK(wav_parse(x.data(), x.size(), w));
        CHECK(w.channels == 1 && w.rate == 44100 && w.bits == 16 && w.frames > 1000);
        std::vector<float> f(w.frames);
        wav_decode(x.data(), w, f.data());
        float peak = 0;
        for (float s : f) peak = std::max(peak, std::fabs(s));
        CHECK(peak > 0.85f && peak < 0.9f);   // -1 dBFS
        const char* path = factory_sample_path(i);
        if (std::strstr(path, "/Keys/")) CHECK(w.root_note == 48 || w.root_note == 60 || w.root_note == 72);
        if (std::strstr(path, "/Pad/")) CHECK(w.root_note == 60 && w.has_loop && w.loop_end > w.loop_start + 44100);
        if (std::strstr(path, "/Loops/")) CHECK(w.frames == 4 * 44100 && w.ncues >= 4 && w.cues[0] == 0);
    }
    std::printf("factory samples: %d files, %zu bytes\n", factory_sample_count(), total);
    CHECK(total < 3u * 1024 * 1024);
    CHECK(factory_sample_find("KERN Factory/Kit/01 Kick.wav") == 0 && factory_sample_find("x.wav") < 0);
}

// Through the engine and the storage thread.
struct Rig {
    char dir[32] = "/tmp/kern-fsr-XXXXXX";
    Engine* e = nullptr;
    Storage* st = nullptr;
    EngineView* v = nullptr;
    Rig(bool factory_files) {
        CHECK(mkdtemp(dir) != nullptr);
        e = make_engine(false);
        st = new Storage;
        CHECK(st->init(dir));
        st->set_factory_samples(factory_files);
        v = new EngineView;
    }
    ~Rig() {
        delete v;
        delete st;
        delete e;
    }
    void serve() {
        for (int k = 0; k < 4; k++) {
            run_blocks(*e, 1);
            while (st->preset_poll(*e)) {}
            while (st->sample_poll(*e)) {}
        }
        run_blocks(*e, 1);
        e->build_view(*v);
    }
    void send(const Command& c) {
        e->command(c);
        serve();
    }
    const Track& track(int t) const { return e->project().tracks[t]; }
    const char* zone_path(int t, int z) const {
        const SampleMap& m = track(t).smap;
        return z < m.nzones && m.zones[z].slot < kProjectSamples ? e->project().sample_path[m.zones[z].slot] : "";
    }
};

void test_engine() {
    {   // The first sample request writes KERN Factory/ when the card has none.
        Rig r(true);
        r.serve();
        char p[700];
        std::snprintf(p, sizeof p, "%s/Samples", r.dir);
        CHECK(count_wavs(p) == factory_sample_count());
        bool listed = false;
        for (int i = 0; i < r.v->sample_count; i++) listed = listed || std::strcmp(r.v->sample[i].name, "KERN Factory") == 0;
        CHECK(listed);
    }
    Rig r(false);   // no files yet: each preset writes what it names
    r.send(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Sampler)));
    r.send(cmd(Cmd::SelectTrack, 0));
    CHECK(r.v->preset_machine == uint8_t(MachineId::Sampler));
    char before_preset[kPresetNameLen];
    std::memcpy(before_preset, r.track(0).preset, sizeof before_preset);
    // CHOP 16 on an empty track: its break loads, joined to the load's undo step.
    const int chop = factory_index(MachineId::Sampler, "CHOP 16");
    r.send(cmd(Cmd::PresetLoad, 0, 0, 0, chop, int32_t(r.v->preset_gen)));
    std::printf("preset with sample: \"%s\"\n", r.v->toast);
    CHECK(r.track(0).smap.nzones == 1 && std::strcmp(r.zone_path(0, 0), "KERN Factory/Loops/Break 120 BPM.wav") == 0);
    CHECK(r.v->sample_nzones == 1 && r.v->sample_zone_loaded[0] == 1);
    char p[700];
    std::snprintf(p, sizeof p, "%s/Samples", r.dir);
    CHECK(count_wavs(p) == 1);
    // KEYS next (the same browse gesture): the break stays, the sound merges into the same step.
    r.send(cmd(Cmd::PresetLoad, 0, 0, 0, factory_index(MachineId::Sampler, "KEYS"), int32_t(r.v->preset_gen)));
    CHECK(std::strcmp(r.track(0).preset, "KEYS") == 0);
    CHECK(r.track(0).smap.nzones == 1 && std::strcmp(r.zone_path(0, 0), "KERN Factory/Loops/Break 120 BPM.wav") == 0);
    CHECK(count_wavs(p) == 1);
    // One UNDO: the sound and the samples as before the first load.
    r.send(cmd(Cmd::Undo));
    CHECK(r.track(0).smap.nzones == 0);
    CHECK(std::strcmp(r.track(0).preset, before_preset) == 0);
    // KEYS on the empty track: the three-zone folder.
    r.send(cmd(Cmd::PresetLoad, 0, 0, 0, factory_index(MachineId::Sampler, "KEYS"), int32_t(r.v->preset_gen)));
    CHECK(r.track(0).smap.nzones == 3 && std::strstr(r.zone_path(0, 0), "KERN Factory/Keys/") == r.zone_path(0, 0));
    CHECK(count_wavs(p) == 4);
    // Saved as a user preset: the folder goes with it.
    r.send(cmd(Cmd::PresetSave, 0, 0, 0, 1));
    char kpre[700];
    std::snprintf(kpre, sizeof kpre, "%s/Presets/SAMPLER/KEYS 2.kpre", r.dir);
    const std::vector<uint8_t> text = read_file(kpre);
    CHECK(!text.empty());
    const std::string s(text.begin(), text.end());
    CHECK(s.find("SAMPLE = KERN Factory/Keys\n") != std::string::npos);
    // On track 1, filled with a hit by INIT, the user preset brings its keys.
    r.send(cmd(Cmd::SetMachine, 1, 0, 0, int(MachineId::Sampler)));
    r.send(cmd(Cmd::SelectTrack, 1));
    r.send(cmd(Cmd::PresetLoad, 1, 0, 0, 0, int32_t(r.v->preset_gen)));
    CHECK(r.track(1).smap.nzones == 1 && std::strcmp(r.zone_path(1, 0), "KERN Factory/Kit/01 Kick.wav") == 0);
    int user = -1;
    for (int i = 0; i < r.v->preset_count; i++)
        if (std::strcmp(r.v->preset[i].name, "KEYS 2") == 0) user = i;
    CHECK(user >= r.v->preset_factory);
    r.send(cmd(Cmd::PresetLoad, 1, 0, 0, user, int32_t(r.v->preset_gen)));
    CHECK(r.track(1).smap.nzones == 3);
    // LOOP: INIT on an empty track plays the beat.
    r.send(cmd(Cmd::SetMachine, 2, 0, 0, int(MachineId::Loop)));
    r.send(cmd(Cmd::SelectTrack, 2));
    r.send(cmd(Cmd::PresetLoad, 2, 0, 0, factory_index(MachineId::Loop, "VOCAL"), int32_t(r.v->preset_gen)));
    CHECK(r.track(2).smap.nzones == 1 && std::strcmp(r.zone_path(2, 0), "KERN Factory/Loops/Vox 120 BPM.wav") == 0);
    // A machine that plays no samples asks for none.
    r.send(cmd(Cmd::SetMachine, 3, 0, 0, int(MachineId::Va)));
    r.send(cmd(Cmd::SelectTrack, 3));
    r.send(cmd(Cmd::PresetLoad, 3, 0, 0, 1, int32_t(r.v->preset_gen)));
    CHECK(r.track(3).smap.nzones == 0);
}

}  // namespace

int main() {
    test_every_machine_has_presets();
    test_text();
    test_capture_samples();
    test_files();
    test_engine();
    return finish("test_factory_samples");
}
