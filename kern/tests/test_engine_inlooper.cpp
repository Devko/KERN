// The INPUT LOOPER in the engine (BACKLOG SM19, docs/concept/31-input-looper.md): the commands, the
// loop heard in the master, the layers, UNDO / REDO, MUTE, the export of one cycle into a sample on a
// LOOP track through RESAMPLE's writer, the panic, and no allocation on the audio path.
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

#include "engine/input_looper.hpp"
#include "engine/resample.hpp"
#include "engine/storage.hpp"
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



// The input: a sawtooth of period 4096 frames, 0.8 peak to peak, so the file can be read back against
// the frame it was recorded at. `g` counts the frames given since the start of the test.
struct Feed {
    long g = 0;
    bool on = true;
    float in[2 * Engine::kBlock] = {};
    static float saw(long n) { return (float(n % 4096) / 4096.0f - 0.5f) * 0.8f; }
    const float* block() {
        for (int i = 0; i < Engine::kBlock; i++) {
            in[2 * i] = on ? saw(g + i) : 0.0f;
            in[2 * i + 1] = on ? -saw(g + i) : 0.0f;
        }
        g += Engine::kBlock;
        return in;
    }
};

// Renders `blocks` with the guard up, keeping the output; the storage thread every 8 blocks.
void play(Engine& e, Storage& st, Feed& f, int blocks, std::vector<float>* keep) {
    float out[2 * Engine::kBlock];
    for (int i = 0; i < blocks; i++) {
        e.set_input(f.block());
        g_forbid = true;
        e.render(out, Engine::kBlock);
        g_forbid = false;
        if (keep) keep->insert(keep->end(), out, out + 2 * Engine::kBlock);
        if ((i + 1) % 8 == 0) st.poll(e);
    }
}

float peak_of(const std::vector<float>& v, size_t from, size_t to) {
    float p = 0.0f;
    for (size_t i = from; i < to && i < v.size(); i++) p = std::fmax(p, std::fabs(v[i]));
    return p;
}

int bar_blocks_of(float bpm) { return int(std::ceil(4.0 * 60.0 / double(bpm) * 44100.0 / 64.0)); }

void settle(Engine& e, Storage& st, Feed& f, EngineView& v) {
    for (int i = 0; i < 200; i++) {
        st.poll(e);
        play(e, st, f, 1, nullptr);
        e.build_view(v);
        if (v.rs_state == 0 && e.take().state.load() == JamRing::Idle) break;
    }
    play(e, st, f, 2, nullptr);
    e.build_view(v);
}

// 1 bar from the bar line (START BAR): armed while stopped it waits for PLAY; the pass is one bar; the
// loop plays in the master (and nothing but the loop: the project is empty); the layers, UNDO and
// REDO, MUTE; then the loop's cycle is exported into a LOOP track.
void test_grid_loop_and_export() {
    char dir[] = "/tmp/kern-il-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Storage st;
    st.init(dir);
    Engine* e = make_engine(false);
    static EngineView v;
    Feed f;
    f.on = false;
    // no audio input yet: refused
    e->command(cmd(Cmd::InLooper, 0, 0, 0, kInLoopPress));
    run_blocks(*e, 1);
    e->build_view(v);
    CHECK(v.il_state == 0 && std::strstr(v.toast, "no audio input") != nullptr && (v.il_flags & kInLoopFlagNoInput));
    CHECK(v.il_length == 0 && v.il_monitor == 0 && v.il_level == kInLoopLevelDefault && !(v.il_flags & kInLoopFlagNoMem));

    e->command(cmd(Cmd::SetMachine, 7, 0, 0, int(MachineId::Loop)));
    e->command(cmd(Cmd::SelectTrack, 7));
    e->command(cmd(Cmd::InLooperSet, 0, 0, kInLoopLength, 1));   // 1 bar
    play(*e, st, f, 2, nullptr);
    e->build_view(v);
    CHECK(v.il_length == 1 && !(v.il_flags & kInLoopFlagNoInput));
    std::vector<float> heard;
    play(*e, st, f, 4, &heard);
    CHECK(peak_of(heard, 0, heard.size()) == 0.0f);   // idle looper, empty project: silence
    e->command(cmd(Cmd::InLooper, 0, 0, 0, kInLoopPress));
    play(*e, st, f, 2, nullptr);
    e->build_view(v);
    CHECK(v.il_state == 1 && std::strstr(v.toast, "with PLAY") != nullptr);
    f.on = true;
    e->command(cmd(Cmd::PlayFromTop));
    const int bar = bar_blocks_of(v.bpm);
    play(*e, st, f, 3, nullptr);
    e->build_view(v);
    CHECK(v.il_state == 2);   // recording from PLAY's first bar line
    play(*e, st, f, bar, nullptr);   // the bar line a bar later ends it
    e->build_view(v);
    CHECK(v.il_state == 3 && v.il_layers == 1 && v.il_bars == 1 && (v.il_flags & kInLoopFlagGrid));
    const double want = 4.0 * 60.0 / double(v.bpm) * 44100.0;
    CHECK(std::fabs(double(v.il_frames) - want) <= 2.0);
    const uint32_t len = v.il_frames;
    f.on = false;
    heard.clear();
    play(*e, st, f, bar * 2, &heard);   // two cycles with the input silent: the loop is what is heard
    CHECK(peak_of(heard, 0, heard.size()) > 0.1f);
    e->build_view(v);
    CHECK(v.il_pos >= 0.0f && v.il_pos < 1.0f);

    // a layer: press, a cycle of input, press
    f.on = true;
    e->command(cmd(Cmd::InLooper, 0, 0, 0, kInLoopPress));
    play(*e, st, f, 2, nullptr);
    e->build_view(v);
    CHECK(v.il_state == 4 && v.il_layers == 2);
    play(*e, st, f, bar, nullptr);
    e->command(cmd(Cmd::InLooper, 0, 0, 0, kInLoopPress));
    play(*e, st, f, 4, nullptr);
    e->build_view(v);
    CHECK(v.il_state == 3 && v.il_layers == 2 && !(v.il_flags & kInLoopFlagRedo));
    e->command(cmd(Cmd::InLooper, 0, 0, 0, kInLoopUndo));
    play(*e, st, f, 4, nullptr);
    e->build_view(v);
    CHECK(v.il_layers == 1 && (v.il_flags & kInLoopFlagRedo));
    e->command(cmd(Cmd::InLooper, 0, 0, 0, kInLoopRedo));
    play(*e, st, f, 4, nullptr);
    e->build_view(v);
    CHECK(v.il_layers == 2 && !(v.il_flags & kInLoopFlagRedo));
    e->command(cmd(Cmd::InLooper, 0, 0, 0, kInLoopUndo));   // back to the base alone for the export check
    f.on = false;
    play(*e, st, f, 40, nullptr);

    // MUTE: silent, still running in time
    e->command(cmd(Cmd::InLooper, 0, 0, 0, kInLoopMute));
    heard.clear();
    play(*e, st, f, 40, &heard);
    e->build_view(v);
    CHECK((v.il_flags & kInLoopFlagMuted) && peak_of(heard, heard.size() - 2 * 64 * 8, heard.size()) < 1e-3f);
    e->command(cmd(Cmd::InLooper, 0, 0, 0, kInLoopMute));

    // EXPORT: one cycle, from the loop's start, into T8 (a LOOP track): the file is the loop's cycle
    e->command(cmd(Cmd::InLooper, 7, 0, 0, kInLoopExport));
    play(*e, st, f, 2, nullptr);
    e->build_view(v);
    CHECK(v.rs_state == 1 && (v.il_flags & kInLoopFlagExport) && std::strstr(v.toast, "T8") != nullptr);
    play(*e, st, f, bar * 2 + 20, nullptr);
    settle(*e, st, f, v);
    CHECK(v.rs_state == 0 && v.rs_number == 1 && v.rs_dropped == 0);
    char name[64], path[600];
    std::snprintf(name, sizeof name, "rs-001-%dbpm.wav", int(v.bpm + 0.5f));
    std::snprintf(path, sizeof path, "%s/Samples/Resample/%s", dir, name);
    const Wav w = read_take(path);
    CHECK(w.ok && w.frames == len);
    // The file is the base layer: the sawtooth as it was at the frame the pass began, past the seam.
    // The pass began at a bar line: find where in the saw's period it began from one sample.
    bool same = w.ok && w.frames > 600;
    if (same) {
        const long k = 400;
        const float want400 = w.s[size_t(2 * k)];
        long n0mod = -1;   // saw(n) = (n % 4096 / 4096 - 0.5) * 0.8
        const long at = long(std::lround((double(want400) / 0.8 + 0.5) * 4096.0));
        n0mod = ((at - k) % 4096 + 4096) % 4096;
        for (uint32_t p = 300; same && p < w.frames; p++) {
            const float exp = Feed::saw(n0mod + long(p));
            same = std::fabs(w.s[2 * p] - exp) < 1e-4f && std::fabs(w.s[2 * p + 1] + exp) < 1e-4f;
        }
    }
    CHECK(same);
    CHECK(e->project().tracks[7].smap.nzones == 1);
    CHECK(std::strncmp(e->project().sample_path[e->project().tracks[7].smap.zones[0].slot], "Resample/rs-001-", 16) == 0);

    // CLEAR: the loop fades out and is gone; an export with no loop is refused
    e->command(cmd(Cmd::InLooper, 0, 0, 0, kInLoopClear));
    play(*e, st, f, 40, nullptr);
    e->build_view(v);
    CHECK(v.il_state == 0 && v.il_layers == 0 && !(v.il_flags & kInLoopFlagRedo));
    e->command(cmd(Cmd::InLooper, 7, 0, 0, kInLoopExport));
    run_blocks(*e, 1);
    e->build_view(v);
    CHECK(std::strstr(v.toast, "no loop") != nullptr);
    delete e;
}

// NOW, FREE: a free loop, not tied to the transport; it plays with the transport stopped; the monitor
// puts the input into the mix while recording; STOP twice mutes it.
void test_free_loop_monitor_panic() {
    char dir[] = "/tmp/kern-il-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Storage st;
    st.init(dir);
    Engine* e = make_engine(false);
    static EngineView v;
    Feed f;
    e->command(cmd(Cmd::ResampleSet, 0, 0, kResampleStart, kResampleNow));
    e->command(cmd(Cmd::InLooperSet, 0, 0, kInLoopMonitor, 1));   // REC
    play(*e, st, f, 2, nullptr);
    e->command(cmd(Cmd::InLooper, 0, 0, 0, kInLoopPress));
    std::vector<float> heard;
    play(*e, st, f, 30, &heard);
    e->build_view(v);
    CHECK(v.il_state == 2 && !(v.il_flags & kInLoopFlagGrid));
    CHECK(peak_of(heard, 0, heard.size()) > 0.1f);   // the monitor: the input is heard while it records
    e->command(cmd(Cmd::InLooper, 0, 0, 0, kInLoopPress));
    f.on = false;
    heard.clear();
    play(*e, st, f, 60, &heard);
    e->build_view(v);
    CHECK(v.il_state == 3 && v.il_bars == 0 && !v.playing && v.il_frames == 30 * 64);
    CHECK(peak_of(heard, 0, heard.size()) > 0.1f);   // the loop plays with the transport stopped, the monitor off
    CHECK(peak_of(heard, 4 * 128, 8 * 128) > 0.0f);
    // STOP twice: the loop is muted
    f.on = true;
    e->command(cmd(Cmd::InLooperSet, 0, 0, kInLoopMonitor, 2));   // ALWAYS is a separate raw feed
    e->command(cmd(Cmd::Stop, 0, 0, 0, 1));   // STOP twice (a = 1)
    heard.clear();
    play(*e, st, f, 40, &heard);
    e->build_view(v);
    CHECK(v.il_monitor == 2 && (v.il_flags & kInLoopFlagMuted) &&
          peak_of(heard, heard.size() - 2 * 64 * 8, heard.size()) < 1e-3f);
    e->command(cmd(Cmd::InLooperSet, 0, 0, kInLoopMonitor, 0));
    f.on = false;
    // the level knob and a mute: LEVEL 0 is silent too
    e->command(cmd(Cmd::InLooper, 0, 0, 0, kInLoopMute));   // heard again
    e->command(cmd(Cmd::InLooperSet, 0, 0, kInLoopLevel, 0));
    heard.clear();
    play(*e, st, f, 40, &heard);
    CHECK(peak_of(heard, heard.size() - 2 * 64 * 8, heard.size()) < 1e-3f);
    e->command(cmd(Cmd::InLooperSet, 0, 0, kInLoopLevel, 100));
    heard.clear();
    play(*e, st, f, 40, &heard);
    CHECK(peak_of(heard, heard.size() - 2 * 64 * 8, heard.size()) > 0.05f);
    // armed and cancelled
    e->command(cmd(Cmd::InLooper, 0, 0, 0, kInLoopClear));
    play(*e, st, f, 40, nullptr);
    e->command(cmd(Cmd::InLooper, 0, 0, 0, kInLoopPress));
    play(*e, st, f, 2, nullptr);
    e->build_view(v);
    CHECK(v.il_state == 2 || v.il_state == 1);
    e->command(cmd(Cmd::InLooper, 0, 0, 0, kInLoopPress));
    play(*e, st, f, 2, nullptr);
    delete e;
}

void test_idle_monitor_panic_and_input_loss() {
    char dir[] = "/tmp/kern-il-monitor-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Storage st;
    st.init(dir);
    Engine* e = make_engine(false);
    Feed f;
    static EngineView v;
    play(*e, st, f, 1, nullptr);
    const auto monitor = [&](int mode) { e->command(cmd(Cmd::InLooperSet, 0, 0, kInLoopMonitor, mode)); };
    monitor(2);
    std::vector<float> heard;
    const auto peak = [&] {
        heard.clear();
        play(*e, st, f, 96, &heard);
        return peak_of(heard, 32 * 128, heard.size()); // sample one full input period after settling
    };
    CHECK(peak() > .1f);
    e->build_view(v);
    CHECK(v.input_monitor_status & kInputMonitorLooperLive);
    e->command(cmd(Cmd::Stop, 0, 0, 0, 1));
    CHECK(peak() < .001f);
    e->build_view(v);
    CHECK(v.il_state == 0 && v.il_monitor == 2 && v.input_monitor_status == kInputMonitorLooperPaused);
    monitor(2); // explicitly reselecting the same setting restores the feed
    CHECK(peak() > .1f);
    e->set_input(nullptr);
    run_blocks(*e, 1);
    e->build_view(v);
    CHECK(!v.rs_input && (v.il_flags & kInLoopFlagNoInput) && v.input_monitor_status == kInputMonitorLooperPaused);
    CHECK(peak() < .001f); // no automatic rearm when capture returns
    monitor(2);
    CHECK(peak() > .1f);
    delete e;
}

}  // namespace

int main() {
    test_grid_loop_and_export();
    test_free_loop_monitor_panic();
    test_idle_monitor_panic_and_input_loss();
    CHECK(g_allocs == 0);
    std::printf("allocations on the audio path: %d\n", g_allocs);
    return finish("test_engine_inlooper");
}
