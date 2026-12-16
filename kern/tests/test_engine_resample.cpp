// RESAMPLE (BACKLOG SM2, docs/concept/22-resample.md; engine/resample.hpp): a take of the master,
// a track or the input, through the storage thread to KERN-DATA/Samples/Resample/rs-NNN.wav, then
// onto a SAMPLER or LOOP track as one zone, one undo step. A take on the bar grid is whole bars
// from PLAY's bar line and holds exactly what the DAC got; a track's take is its sound before the
// fader; an input take starts at the level; a dropped take leaves no file; no allocation.
#include <cmath>
#include <cstdlib>
#include <new>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

// The replacement operators below pair malloc with free on purpose; GCC cannot see that.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif

#include "engine/resample.hpp"
#include "engine/storage.hpp"
#include "core/mastering.hpp"
#include "engine_check.hpp"

namespace {
bool g_forbid = false;   // set around render() only: the audio path never allocates
int g_allocs = 0;
}  // namespace

void* operator new(std::size_t n) {
    if (g_forbid) g_allocs++;
    void* p = std::malloc(n ? n : 1);
    if (p == nullptr) std::abort();
    return p;
}
void* operator new[](std::size_t n) { return operator new(n); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

using namespace kern;
using namespace kern::test;

namespace {

struct Wav {
    bool ok = false;
    uint32_t rate = 0, frames = 0;
    std::vector<float> s;   // interleaved L R
};

uint32_t rd32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }
uint16_t rd16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }

// The take's file: RIFF, fmt (float, stereo, 18 bytes), fact, data; every size field right.
Wav read_take(const char* path) {
    Wav w;
    FILE* f = std::fopen(path, "rb");
    if (f == nullptr) return w;
    std::vector<uint8_t> b;
    uint8_t tmp[4096];
    size_t n;
    while ((n = std::fread(tmp, 1, sizeof tmp, f)) > 0) b.insert(b.end(), tmp, tmp + n);
    std::fclose(f);
    if (b.size() < 58 || std::memcmp(b.data(), "RIFF", 4) != 0 || std::memcmp(b.data() + 8, "WAVEfmt ", 8) != 0) return w;
    if (rd32(&b[16]) != 18 || rd16(&b[20]) != 3 || rd16(&b[22]) != 2 || rd16(&b[32]) != 8 || rd16(&b[34]) != 32) return w;
    if (std::memcmp(&b[38], "fact", 4) != 0 || std::memcmp(&b[50], "data", 4) != 0) return w;
    if (rd32(&b[4]) != uint32_t(b.size() - 8) || rd32(&b[54]) != uint32_t(b.size() - 58)) return w;
    w.rate = rd32(&b[24]);
    w.frames = rd32(&b[54]) / 8;
    if (rd32(&b[46]) != w.frames) return w;
    w.s.resize(size_t(w.frames) * 2);
    std::memcpy(w.s.data(), &b[58], w.s.size() * sizeof(float));
    w.ok = true;
    return w;
}

bool exists(const char* path) {
    struct stat st;
    return ::stat(path, &st) == 0;
}

// The test's storage thread: the rings, then the sample answers (none come here: they go to the
// engine through from_samples, read by render()).
void serve(Engine& e, Storage& st) { st.poll(e); }

// Renders `blocks` with the guard up, keeping the output; the storage thread every 8 blocks.
void play(Engine& e, Storage& st, int blocks, std::vector<float>* keep, const float* input = nullptr) {
    float out[2 * Engine::kBlock];
    for (int i = 0; i < blocks; i++) {
        if (input) e.set_input(input);
        g_forbid = true;
        e.render(out, Engine::kBlock);
        g_forbid = false;
        if (keep) keep->insert(keep->end(), out, out + 2 * Engine::kBlock);
        if ((i + 1) % 8 == 0) serve(e, st);
    }
}

// Until the take is saved and answered.
void settle(Engine& e, Storage& st, EngineView& v) {
    for (int i = 0; i < 200; i++) {
        serve(e, st);
        play(e, st, 1, nullptr);
        e.build_view(v);
        if (v.rs_state == 0 && e.take().state.load() == JamRing::Idle) break;
    }
    play(e, st, 2, nullptr);
    e.build_view(v);
}

void take_path(char* out, size_t n, const char* dir, const char* name) {
    std::snprintf(out, n, "%s/Samples/Resample/%s", dir, name);
}

void test_direct_instrument() {
    char dir[] = "/tmp/kern-rs-inst-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Storage st;
    st.init(dir);
    Engine* e = make_engine(false);
    static EngineView v;
    auto* p = new Project;
    project_init(*p);
    p->tracks[3].machine = uint8_t(MachineId::Sampler);
    p->tracks[3].smap.nzones = 1;
    std::strcpy(p->sample_path[0], "USB/Test/Expansions/Pack/Hit.wav");
    track_set_name(p->tracks[1], "KEEP");
    e->set_project(*p);
    delete p;
    e->command(cmd(Cmd::ResampleSet, 0, 0, kResampleStart, kResampleNow));
    e->command(cmd(Cmd::ResampleSet, 0, 0, kResampleLength, 0));
    e->command(cmd(Cmd::Resample, 3, 0, kResampleInstrument, 1));
    e->build_view(v);
    CHECK(v.rs_state == 0);
    e->command(cmd(Cmd::Resample, 0, 0, 0, 1));   // master also contains the expansion
    e->build_view(v);
    CHECK(v.rs_state == 0);
    e->command(cmd(Cmd::Resample, 0, 0, kResampleInstrument, 1));
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 60, 110));
    play(*e, st, 50, nullptr);
    e->build_view(v);
    CHECK(v.rs_state == 2 && v.rs_track == 2 && v.rs_take_source == kResampleTrack0);
    e->command(cmd(Cmd::Resample, 2, 0, 0, 1));
    settle(*e, st, v);
    const auto& dst = e->project().tracks[2];
    CHECK(v.selected_track == 2 && dst.machine == uint8_t(MachineId::Sampler) && dst.smap.nzones == 1);
    CHECK(dst.params[2] < .34f && dst.smap.zones[0].root == 60);
    e->command(cmd(Cmd::Undo));
    CHECK(!dst.smap.nzones && dst.machine == uint8_t(MachineId::Hat));

    // Reusing an empty lane while the take runs must leave our edits intact.
    e->command(cmd(Cmd::Resample, 0, 0, kResampleInstrument, 1));
    play(*e, st, 30, nullptr);
    e->command(cmd(Cmd::SetParam, 2, 0, 0, 0, 0, .35f));
    const auto changed = dst.params[0];
    e->command(cmd(Cmd::Resample, 2, 0, 0, 1));
    settle(*e, st, v);
    CHECK(!dst.smap.nzones && dst.params[0] == changed && dst.machine == uint8_t(MachineId::Hat));

    // Even otherwise empty tracks are reserved by user names.
    p = new Project;
    project_init(*p);
    for (int t = 1; t < p->track_count; ++t) track_set_name(p->tracks[t], "KEEP");
    e->set_project(*p);
    delete p;
    e->command(cmd(Cmd::Resample, 0, 0, kResampleInstrument, 1));
    e->build_view(v);
    CHECK(!v.rs_state && std::strstr(v.toast, "No empty track"));
    delete e;
}

void test_take_view_and_grid_stop() {
    char dir[] = "/tmp/kern-rs-view-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Storage st;
    st.init(dir);
    Engine* e = make_engine(false);
    static EngineView v;
    e->command(cmd(Cmd::SetMachine, 7, 0, 0, int(MachineId::Loop)));
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 240.f));
    e->command(cmd(Cmd::ResampleSet, 0, 0, kResampleLength, 0));
    e->command(cmd(Cmd::Resample, 7, 0, 0, 1));
    e->command(cmd(Cmd::SelectTrack, 2));
    e->command(cmd(Cmd::ResampleSet, 0, 0, kResampleSource, kResampleTrack0));
    e->command(cmd(Cmd::ResampleSet, 0, 0, kResampleLength, 2));
    e->command(cmd(Cmd::ResampleSet, 0, 0, kResampleStart, kResampleNow));
    const auto check_active = [&] {
        CHECK(v.selected_track == 2 && v.rs_track == 7);
        CHECK(v.rs_source == kResampleTrack0 && v.rs_length == 2 && v.rs_start == kResampleNow);
        CHECK(v.rs_take_source == kResampleMaster && v.rs_take_length == 0 && v.rs_take_start == kResampleBar);
        CHECK(v.rs_take_flags & kResampleTakeAssign);
    };
    e->build_view(v);
    CHECK(v.rs_state == 1);
    check_active();
    e->command(cmd(Cmd::PlayFromTop));
    play(*e, st, 100, nullptr);
    e->command(cmd(Cmd::Resample, 7, 0, 0, 1));
    e->build_view(v);
    CHECK(v.rs_state == 2 && (v.rs_take_flags & (kResampleTakeGrid | kResampleTakeEnding)) ==
                             (kResampleTakeGrid | kResampleTakeEnding));
    check_active();
    run_blocks(*e, 600);
    e->build_view(v);
    CHECK(v.rs_state == 3);
    check_active();
    settle(*e, st, v);
    char path[600];
    take_path(path, sizeof path, dir, "rs-001.wav");   // FREE has no fixed bar count when the writer opens
    const Wav w = read_take(path);
    CHECK(w.ok && std::abs(int(w.frames) - 44100) <= 1);
    CHECK(e->project().tracks[7].smap.nzones == 1);
    CHECK(e->project().tracks[2].smap.nzones == 0);

    // A second normal press while waiting for the bar stops immediately.
    e->command(cmd(Cmd::ResampleSet, 0, 0, kResampleStart, kResampleBar));
    e->command(cmd(Cmd::ResampleSet, 0, 0, kResampleLength, 0));
    e->command(cmd(Cmd::Resample, 2, 0, 0, 1));
    e->command(cmd(Cmd::PlayFromTop));
    play(*e, st, 100, nullptr);
    e->command(cmd(Cmd::Resample, 2, 0, 0, 1));
    e->build_view(v);
    CHECK((v.rs_take_flags & kResampleTakeEnding) && !(v.rs_take_flags & kResampleTakeAssign));
    e->command(cmd(Cmd::Resample, 2, 0, 0, 1));
    e->build_view(v);
    CHECK(v.rs_state == 3 && v.rs_frames == 100 * Engine::kBlock);
    settle(*e, st, v);
    delete e;
}

// MASTER, 1 bar, START BAR, armed while stopped: the take starts with PLAY and is exactly the bar
// the DAC played; it lands on the LOOP track as one zone; UNDO takes it off.
void test_destination() {
    for (int zones : {0, 2}) {
        char dir[] = "/tmp/kern-dest-XXXXXX";
        CHECK(mkdtemp(dir) != nullptr);
        Storage st;
        st.init(dir);
        Engine* e = make_engine();
        auto* p = new Project(e->project());
        p->tracks[0].machine = uint8_t(MachineId::Sampler);
        p->tracks[0].smap.nzones = uint8_t(zones);
        e->set_project(*p);
        delete p;
        static EngineView v;
        e->command(cmd(Cmd::ResampleSet, 0, 0, kResampleStart, kResampleNow));
        if (!zones) e->command(cmd(Cmd::ResampleSet, 0, 0, kResampleDestination, 1));
        e->command(cmd(Cmd::Resample, 0, 0, 0, 1));
        // A setting change or track selection after arming cannot redirect this take.
        e->command(cmd(Cmd::ResampleSet, 0, 0, kResampleDestination, 0));
        e->command(cmd(Cmd::SelectTrack, 2));
        play(*e, st, 30, nullptr);
        e->command(cmd(Cmd::Resample, 2, 0, 0, 1));
        settle(*e, st, v);
        char path[600];
        take_path(path, sizeof path, dir, "rs-001.wav");
        CHECK(read_take(path).frames == 30 * Engine::kBlock);
        CHECK(e->project().tracks[0].smap.nzones == zones);
        CHECK(std::strstr(v.toast, "file only") != nullptr);
        delete e;
    }
}

void test_master_bar() {
    char dir[] = "/tmp/kern-rs-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Storage st;
    st.init(dir);
    Engine* e = make_engine();
    static EngineView v;
    e->command(cmd(Cmd::SetMachine, 7, 0, 0, int(MachineId::Loop)));
    e->command(cmd(Cmd::SelectTrack, 7));
    e->command(cmd(Cmd::ResampleSet, 0, 0, kResampleLength, 1));   // 1 bar
    run_blocks(*e, 2);
    e->build_view(v);
    CHECK(v.rs_state == 0 && v.rs_source == kResampleMaster && v.rs_length == 1 && v.rs_start == kResampleBar);
    const float bpm = v.bpm;
    e->command(cmd(Cmd::Resample, 7, 0, 0, 1));
    run_blocks(*e, 5);   // stopped: it waits for PLAY
    e->build_view(v);
    CHECK(v.rs_state == 1 && v.rs_track == 7);
    CHECK(std::strstr(v.toast, "with PLAY") != nullptr);
    e->command(cmd(Cmd::PlayFromTop));
    std::vector<float> heard;
    const int bar_blocks = int(std::ceil(4.0 * 60.0 / double(bpm) * 44100.0 / 64.0));
    play(*e, st, bar_blocks + 20, &heard);
    e->build_view(v);
    CHECK(v.rs_state == 3 || v.rs_state == 0);   // ended on the bar line by itself
    settle(*e, st, v);
    CHECK(v.rs_state == 0 && v.rs_number == 1 && v.rs_dropped == 0);
    std::printf("master take: \"%s\"\n", v.toast);
    char name[64], path[600];
    std::snprintf(name, sizeof name, "rs-001-%dbpm.wav", int(bpm + 0.5f));
    take_path(path, sizeof path, dir, name);
    const Wav w = read_take(path);
    CHECK(w.ok && w.rate == 44100);
    const double bar = 4.0 * 60.0 / double(bpm) * 44100.0;
    CHECK(std::fabs(double(w.frames) - bar) <= 1.0);
    bool same = w.frames > 0 && heard.size() >= w.s.size();
    for (size_t i = 0; same && i < w.s.size(); i++) same = w.s[i] == heard[i];
    CHECK(same);
    float pk = 0.0f;
    for (float x : w.s) pk = std::fabs(x) > pk ? std::fabs(x) : pk;
    CHECK(pk > 0.05f);   // the factory set is playing
    // On the LOOP track: one zone, loaded, the take's file.
    const Project& p = e->project();
    CHECK(p.tracks[7].smap.nzones == 1);
    CHECK(std::strncmp(p.sample_path[p.tracks[7].smap.zones[0].slot], "Resample/rs-001-", 16) == 0);
    CHECK(v.sample_track == 7 && v.sample_nzones == 1 && v.sample_zone_loaded[0] == 1);
    CHECK(std::strstr(v.toast, "rs-001") != nullptr);
    CHECK(e->project_dirty());
    e->command(cmd(Cmd::Undo));
    run_blocks(*e, 1);
    CHECK(e->project().tracks[7].smap.nzones == 0);
    // A second take numbers on.
    e->command(cmd(Cmd::ResampleSet, 0, 0, kResampleStart, kResampleNow));
    e->command(cmd(Cmd::Resample, 7, 0, 0, 1));
    play(*e, st, 30, nullptr);
    e->command(cmd(Cmd::Resample, 7, 0, 0, 1));   // NOW, 1 bar: a press ends it at once
    settle(*e, st, v);
    take_path(path, sizeof path, dir, "rs-002.wav");   // off the grid: no tempo in the name
    const Wav w2 = read_take(path);
    CHECK(w2.ok && w2.frames == 30 * 64);
    CHECK(e->project().tracks[7].smap.nzones == 1);
    delete e;
}

// TRACK 1 (the kick), NOW, FREE: the take is the track's own sound before its fader: with the
// fader down the master loses it, the take keeps it. Into a SAMPLER track.
void test_track_tap() {
    char dir[] = "/tmp/kern-rs-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Storage st;
    st.init(dir);
    Engine* e = make_engine();
    static EngineView v;
    e->command(cmd(Cmd::SetMachine, 6, 0, 0, int(MachineId::Sampler)));
    e->command(cmd(Cmd::SetLevel, 0, 0, 0, 0, 0, 0.0f));   // track 1's fader down
    e->command(cmd(Cmd::ResampleSet, 0, 0, kResampleSource, kResampleTrack0 + 0));
    e->command(cmd(Cmd::ResampleSet, 0, 0, kResampleLength, 0));   // FREE
    e->command(cmd(Cmd::ResampleSet, 0, 0, kResampleStart, kResampleNow));
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 4);
    e->command(cmd(Cmd::Resample, 6, 0, 0, 1));
    play(*e, st, 700, nullptr);   // 1 s: two kicks at least
    e->build_view(v);
    CHECK(v.rs_state == 2 && v.rs_source == kResampleTrack0 && v.rs_frames == 700 * 64);
    CHECK(std::fabs(v.rs_bars_done - float(700 * 64) / (384.0f * 44100.0f * 60.0f / (v.bpm * 96.0f))) < 0.01f);
    e->command(cmd(Cmd::Resample, 6, 0, 0, 1));   // FREE off the grid: ends now
    settle(*e, st, v);
    char path[600];
    take_path(path, sizeof path, dir, "rs-001.wav");
    const Wav w = read_take(path);
    CHECK(w.ok && w.frames == 700 * 64);
    float pk = 0.0f;
    bool mono = true;
    for (size_t i = 0; i < w.s.size(); i += 2) {
        pk = std::fabs(w.s[i]) > pk ? std::fabs(w.s[i]) : pk;
        mono = mono && w.s[i] == w.s[i + 1];   // a mono track: its block on both sides
    }
    CHECK(pk > 0.1f && mono);
    CHECK(e->project().tracks[6].smap.nzones == 1);
    std::printf("track take: \"%s\", peak %.3f\n", v.toast, double(pk));
    delete e;
}

Engine* make_monitor_engine() {
    auto* e = new Engine;
    e->init(44100.f);
    auto* p = new Project;
    project_init(*p);
    p->mastering[kMgMono] = 0; // isolate the monitor's stereo balance from the master's mono bass
    e->set_project(*p);
    delete p;
    return e;
}

// INPUT, LEVEL, into a track that takes no samples: the take starts at the first frame over
// -36 dBFS, holds the input as it came, and is saved as a file only. Without an input INPUT is
// refused; a dropped take leaves nothing on the card.
void test_input_level_and_drop() {
    char dir[] = "/tmp/kern-rs-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Storage st;
    st.init(dir);
    Engine* e = make_monitor_engine();
    static EngineView v;
    e->command(cmd(Cmd::ResampleSet, 0, 0, kResampleSource, kResampleInput));
    e->command(cmd(Cmd::Resample, 0, 0, 0, 1));
    run_blocks(*e, 1);
    e->build_view(v);
    CHECK(v.rs_state == 0 && v.rs_input == 0 && std::strstr(v.toast, "no audio input") != nullptr);

    static float quiet[2 * Engine::kBlock], loud[2 * Engine::kBlock];
    for (int i = 0; i < Engine::kBlock; i++) {
        quiet[2 * i] = quiet[2 * i + 1] = 0.001f;   // -60 dBFS: under the level
        loud[2 * i] = i < 20 ? 0.001f : 0.5f * std::sin(0.1f * float(i));
        loud[2 * i + 1] = i < 20 ? -0.001f : 0.25f;
    }
    play(*e, st, 2, nullptr, quiet);
    e->command(cmd(Cmd::InputMonitor, 0, 0, kInputMonitorEnabled, 0, 0, 1.f));
    e->command(cmd(Cmd::InputMonitor, 0, 0, kInputMonitorPan, 0, 0, 0.f));
    // The raw take must stay stereo and bit exact even while the monitor is panned and attenuated.
    e->command(cmd(Cmd::ResampleSet, 0, 0, kResampleStart, kResampleLevelStart));
    e->command(cmd(Cmd::Resample, 0, 0, 0, 1));
    play(*e, st, 10, nullptr, quiet);
    e->build_view(v);
    CHECK(v.rs_state == 1 && v.rs_input == 1 && v.rs_in_peak > 0.0009f && v.rs_in_peak < 0.0011f);
    play(*e, st, 1, nullptr, loud);   // over the level at frame 21 (the sine's first rise past it)
    play(*e, st, 9, nullptr, loud);
    e->command(cmd(Cmd::Resample, 0, 0, 0, 0));
    settle(*e, st, v);
    std::printf("input take: \"%s\"\n", v.toast);
    CHECK(std::strstr(v.toast, "Saved rs-001.wav (T1: no samples)") != nullptr);
    char path[600];
    take_path(path, sizeof path, dir, "rs-001.wav");
    const Wav w = read_take(path);
    int first = 20;
    while (first < Engine::kBlock && std::fabs(loud[2 * first]) <= kResampleLevel && loud[2 * first + 1] <= kResampleLevel) first++;
    CHECK(w.ok && w.frames == uint32_t(10 * 64 - first));
    bool same = w.ok && w.frames > 0;
    for (uint32_t i = 0; same && i < w.frames; i++) {
        const int k = int((uint32_t(first) + i) % 64);
        same = w.s[2 * i] == loud[2 * k] && w.s[2 * i + 1] == loud[2 * k + 1];
    }
    CHECK(same);
    CHECK(e->project().tracks[0].smap.nzones == 0);

    // Dropped: SHIFT + the pad while it records.
    e->command(cmd(Cmd::ResampleSet, 0, 0, kResampleStart, kResampleNow));
    e->command(cmd(Cmd::Resample, 0, 0, 0, 1));
    play(*e, st, 40, nullptr, loud);
    e->command(cmd(Cmd::Resample, 0, 0, 0, 2));
    run_blocks(*e, 1);
    e->build_view(v);
    CHECK(std::strstr(v.toast, "dropped") != nullptr);
    settle(*e, st, v);
    take_path(path, sizeof path, dir, "rs-002.wav");
    CHECK(!exists(path));
    // Armed, then the pad again: cancelled, nothing written.
    e->command(cmd(Cmd::ResampleSet, 0, 0, kResampleStart, kResampleLevelStart));
    e->command(cmd(Cmd::Resample, 0, 0, 0, 1));
    play(*e, st, 3, nullptr, quiet);
    e->command(cmd(Cmd::Resample, 0, 0, 0, 1));
    play(*e, st, 3, nullptr, loud);
    e->build_view(v);
    CHECK(v.rs_state == 0 && std::strstr(v.toast, "cancelled") != nullptr);
    CHECK(e->take().state.load() == JamRing::Idle);

    // The MASTER tap includes the monitor exactly as heard, after pan and gain.
    e->command(cmd(Cmd::ResampleSet, 0, 0, kResampleSource, kResampleMaster));
    e->command(cmd(Cmd::ResampleSet, 0, 0, kResampleStart, kResampleNow));
    e->command(cmd(Cmd::Resample, 0, 0, 0, 1));
    std::vector<float> heard;
    play(*e, st, 30, &heard, loud);
    e->command(cmd(Cmd::Resample, 0, 0, 0, 0));
    settle(*e, st, v);
    char name[32];
    std::snprintf(name, sizeof name, "rs-%03u.wav", unsigned(v.rs_number));
    take_path(path, sizeof path, dir, name);
    const Wav master = read_take(path);
    CHECK(master.ok && master.s == heard);
    float left = 0.f, right = 0.f;
    for (size_t i = 0; i < heard.size(); i += 2) {
        left = std::max(left, std::fabs(heard[i]));
        right = std::max(right, std::fabs(heard[i + 1]));
    }
    CHECK(left > .02f && right < .001f);
    delete e;
}

// A folder that cannot be written: the take stops with a toast and the engine is free again.
void test_no_folder() {
    char dir[] = "/tmp/kern-rs-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    char samples[600];
    std::snprintf(samples, sizeof samples, "%s/Samples", dir);
    FILE* f = std::fopen(samples, "wb");   // a file where the folder should be
    std::fputs("x", f);
    std::fclose(f);
    Storage st;
    st.init(dir);
    Engine* e = make_engine();
    static EngineView v;
    e->command(cmd(Cmd::ResampleSet, 0, 0, kResampleStart, kResampleNow));
    e->command(cmd(Cmd::PlayFromTop));
    e->command(cmd(Cmd::Resample, 0, 0, 0, 1));
    play(*e, st, 40, nullptr);
    e->build_view(v);
    CHECK(std::strstr(v.toast, "cannot write Samples/Resample") != nullptr);
    settle(*e, st, v);
    CHECK(v.rs_state == 0 && e->take().state.load() == JamRing::Idle);
    e->command(cmd(Cmd::Resample, 0, 0, 0, 1));   // a new take may start (and fail) again
    run_blocks(*e, 1);
    e->build_view(v);
    CHECK(v.rs_state == 2);
    delete e;
}

void test_input_monitor() {
    Engine* e = make_monitor_engine();
    static EngineView v;
    float input[2 * Engine::kBlock], out[2 * Engine::kBlock];
    for (int i = 0; i < Engine::kBlock; ++i)
        input[2 * i] = input[2 * i + 1] = 0.4f * std::sin(6.2831853f * i / Engine::kBlock);
    const auto set = [&](int field, float value) {
        e->command(cmd(Cmd::InputMonitor, 0, 0, field, 0, 0, value));
    };
    const auto render = [&](const float* in, int n) {
        for (int i = 0; i < n; ++i) {
            e->set_input(in);
            g_forbid = true;
            e->render(out, Engine::kBlock);
            g_forbid = false;
        }
    };
    const auto peak = [&](int channel) {
        float p = 0.f;
        for (int i = channel; i < 2 * Engine::kBlock; i += 2) p = std::max(p, std::fabs(out[i]));
        return p;
    };

    set(kInputMonitorEnabled, 1.f); // explicit activation requires a device input block
    render(input, 16);
    e->build_view(v);
    CHECK(v.rs_input && v.rs_in_peak > .39f && !v.input_monitor_enabled);
    CHECK(peak(0) == 0.f && peak(1) == 0.f);

    set(kInputMonitorEnabled, 1.f);
    set(kInputMonitorPan, 0.f);
    render(input, 64);
    CHECK(peak(0) > .05f && peak(1) < .001f);
    const float quiet = peak(0);
    set(kInputMonitorLevel, .8f);
    render(input, 64);
    CHECK(peak(0) > 2.f * quiet);
    set(kInputMonitorPan, 1.f);
    render(input, 64);
    CHECK(peak(1) > .1f && peak(0) < .001f);
    CHECK(!e->project_dirty());

    // Only the delay tail can sound after mute and after the raw input disappears.
    set(kInputMonitorSendA, 1.f);
    render(input, 50);
    set(kInputMonitorEnabled, 0.f);
    float echo = 0.f;
    for (int i = 0; i < 1300; ++i) {
        render(nullptr, 1);
        if (i > 12) echo = std::max(echo, std::max(peak(0), peak(1)));
    }
    CHECK(echo > .01f);
    e->build_view(v);
    CHECK(!v.input_monitor_enabled && v.input_monitor_send[0] == 1.f);
    CHECK(v.input_monitor_level == .8f && v.input_monitor_pan == 1.f);

    CHECK(!v.rs_input && v.rs_in_peak == 0.f);
    set(kInputMonitorEnabled, 1.f);
    e->build_view(v);
    CHECK(!v.input_monitor_enabled && std::strstr(v.toast, "unavailable"));
    render(input, 16);
    e->build_view(v);
    CHECK(v.rs_input && !v.input_monitor_enabled);

    set(kInputMonitorEnabled, 1.f);
    e->command(cmd(Cmd::Stop));
    e->command(cmd(Cmd::Panic)); // SHIFT + STOP ALL keeps the monitor live
    render(input, 64);
    e->build_view(v);
    CHECK(v.input_monitor_enabled && peak(1) > .1f);
    render(nullptr, 1);
    e->build_view(v);
    CHECK(!v.rs_input && !v.input_monitor_enabled);
    render(input, 64);
    e->build_view(v);
    CHECK(v.rs_input && !v.input_monitor_enabled);
    set(kInputMonitorEnabled, 1.f);
    e->command(cmd(Cmd::Stop, 0, 0, 0, 1)); // STOP twice
    render(input, 64);
    e->build_view(v);
    CHECK(!v.input_monitor_enabled && peak(0) < .001f && peak(1) < .001f);
    CHECK(v.input_monitor_send[0] == 1.f && v.input_monitor_level == .8f);
    delete e;
}

}  // namespace

int main() {
    test_direct_instrument();
    test_take_view_and_grid_stop();
    test_destination();
    test_master_bar();
    test_track_tap();
    test_input_level_and_drop();
    test_input_monitor();
    test_no_folder();
    CHECK(g_allocs == 0);
    std::printf("allocations on the audio path: %d\n", g_allocs);
    return finish("test_engine_resample");
}
