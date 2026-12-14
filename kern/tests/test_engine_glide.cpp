// LV29 (live review LP7): TEMPO GLIDE for a project change at the launch line. OFF: the new tempo
// replaces the old on the line, as before (D1). 1, 2, 4 bars: the tempo glides from the open
// project's to the waiting one's over that many bars before the line, linearly in song position,
// so the line lands at the new tempo; MIDI clock out follows the glided tempo. The line is pushed
// far enough ahead for the glide; a cancel goes back to the open project's own tempo, which the
// glide never wrote; session.cfg keeps the setting. (The sends' tails through the swap:
// tests/test_engine_clicks.cpp, project_swap_tails.)
#include <cmath>
#include <cstdlib>
#include <sys/stat.h>
#include <unistd.h>

#include "engine/storage.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

void send_name(Engine& e, const char* name) {
    char buf[kProjectNameLen] = {};
    std::strncpy(buf, name, kProjectNameLen - 1);
    for (int k = 0; k < 3; k++) {
        Command c = cmd(Cmd::ProjectName, 0, 0, 0, k);
        std::memcpy(&c.b, buf + 8 * k, 4);
        std::memcpy(&c.f, buf + 8 * k + 4, 4);
        e.command(c);
    }
}

void round_trip(Engine& e, Storage& st, const Command& c) {
    e.command(c);
    run_blocks(e, 1);
    CHECK(st.poll(e));
    run_blocks(e, 40);
}

int find(const EngineView& v, const char* name) {
    for (int i = 0; i < v.proj_count; i++)
        if (std::strcmp(v.proj[i].name, name) == 0) return i;
    return -1;
}

// Two saved projects, SLOW (90) and FAST (140); FAST open and playing from the top for a beat.
struct Rig {
    char dir[64] = "/tmp/kern-glide-XXXXXX";
    Engine* e = nullptr;
    Storage* st = nullptr;
    EngineView* v = new EngineView;
    uint64_t play_frame = 0, wait_frame = 0;   // PLAY from the top; the block that found the line
    explicit Rig(int glide) {
        CHECK(mkdtemp(dir) != nullptr);
        e = new Engine;
        e->init(44100.0f);
        st = new Storage;
        st->init(dir);
        st->startup(*e, true);
        e->command(cmd(Cmd::MidiClockMode, 0, 0, 0, kClockSend));
        send_name(*e, "SLOW");
        e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 90.0f));
        round_trip(*e, *st, cmd(Cmd::ProjectSaveAs, 0, 0, 0, 0));
        send_name(*e, "FAST");
        e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 140.0f));
        round_trip(*e, *st, cmd(Cmd::ProjectSaveAs, 0, 0, 0, 0));
        e->command(cmd(Cmd::TempoGlide, 0, 0, 0, glide));
        e->command(cmd(Cmd::PlayFromTop));
        play_frame = e->frame();
        run_blocks(*e, 100);   // into the first bar
        drain();
    }
    ~Rig() {
        delete v;
        delete st;
        delete e;
    }
    int drain() {   // MIDI clock out: the F8s since the last call
        MidiMsg m;
        int n = 0;
        while (e->midi_out.pop(m))
            if (m.b[0] == 0xF8) n++;
        return n;
    }
    void load(const char* name) {
        e->build_view(*v);
        e->command(cmd(Cmd::ProjectLoad, 0, 0, 0, find(*v, name), int32_t(v->proj_gen)));
        run_blocks(*e, 1);
        while (st->poll(*e)) {}
        wait_frame = e->frame();   // the next block reads the answer and finds the line
        run_blocks(*e, 1);
        e->build_view(*v);
    }
    // Ticks played at 140 when the line was found.
    double wait_ticks() const { return double(wait_frame - play_frame) * 140.0 * 96.0 / (60.0 * 44100.0); }
};

// What one run to the line saw, block by block.
struct Trace {
    int blocks_before = 0;           // blocks rendered before the swap
    float last_before = 0.0f;        // the tempo in the last block before the swap
    float first_glide = 0.0f;        // the tempo in the first gliding block
    bool monotonic = true;           // the glided tempo only fell (FAST to SLOW)
    bool fixed_until_glide = true;   // 140 exactly until the glide began
    uint64_t glide_from = 0, line_at = 0;   // frames: the first gliding block, the swap block
    int f8_glide = 0;                // MIDI clocks from the first gliding block to the swap
    bool saw_glide = false;
};

Trace run_to_line(Rig& r) {
    Trace t;
    float prev = 140.0f;
    for (int b = 0; b < 20000 && r.e->project().bpm != 90.0f; b++) {
        const uint64_t f = r.e->frame();
        static float buf[2 * Engine::kBlock];
        r.e->render(buf, Engine::kBlock);
        r.e->build_view(*r.v);
        const int f8 = r.drain();
        if (r.e->project().bpm == 90.0f) {   // this block swapped
            t.line_at = f;
            break;
        }
        t.blocks_before++;
        const float bpm = r.e->tempo();
        CHECK(r.v->bpm == bpm);
        if (r.v->tempo_gliding) {
            if (!t.saw_glide) {
                t.saw_glide = true;
                t.glide_from = f;
                t.first_glide = bpm;
            }
            t.f8_glide += f8;
            if (bpm > prev) t.monotonic = false;
        } else if (bpm != 140.0f) {
            t.fixed_until_glide = false;
        }
        t.last_before = bpm;
        prev = bpm;
    }
    return t;
}

// `ticks` with the tempo linear in position from b0 to b1: their length in frames.
double glided_frames(double b0, double b1, double ticks) {
    return 44100.0 * 60.0 / 96.0 * ticks / (b1 - b0) * std::log(b1 / b0);
}

// OFF: as before. 140 to the line, 90 from it; nothing glides.
void test_off() {
    Rig r(kTempoGlideOff);
    r.load("SLOW");
    CHECK(r.v->proj_queued == 2 && r.v->proj_queued_bar == 1 && r.v->tempo_glide == kTempoGlideOff);
    const Trace t = run_to_line(r);
    CHECK(!t.saw_glide && t.fixed_until_glide && t.last_before == 140.0f);
    CHECK(r.e->tempo() == 90.0f && r.e->bar() == 1);
    std::printf("off: swap after %d blocks at 140\n", t.blocks_before);
}

// 1, 2 and 4 bars: the glide covers exactly the last bars before the line, falls monotonically,
// lands at 90 on the line (the new project's own tempo from the line on), and the line sits that
// many bars or more after the press. MIDI clock out counts 24 a beat through it.
void test_glide(int mode) {
    const int bars = tempo_glide_bars(mode);
    Rig r(mode);
    r.load("SLOW");
    CHECK(r.v->proj_queued == 2 && r.v->tempo_glide == mode);
    const uint32_t line_bar = r.v->proj_queued_bar;   // 0-based bar the line starts
    // The press was in bar 0's first beat: the line N bars on, the glide over what is left of them.
    CHECK(r.wait_ticks() < 96.0 && line_bar == uint32_t(bars));
    const double span = double(line_bar) * 384.0 - r.wait_ticks();
    char want[48];
    std::snprintf(want, sizeof want, "SLOW at bar %u", line_bar + 1);
    CHECK(std::strcmp(r.v->toast, want) == 0);
    const Trace t = run_to_line(r);
    CHECK(t.saw_glide && t.monotonic && t.fixed_until_glide);
    // The glide's last block is within a block's worth of the glide from 90; the line is 90 exactly.
    const double per_block = 50.0 * (Engine::kBlock * 140.0 * 96.0 / (60.0 * 44100.0)) / span;
    CHECK(t.last_before > 90.0f && double(t.last_before) - 90.0 <= 1.5 * per_block);
    CHECK(double(t.first_glide) < 140.0 && 140.0 - double(t.first_glide) <= 1.5 * per_block);
    CHECK(r.e->tempo() == 90.0f && r.e->project().bpm == 90.0f);
    run_blocks(*r.e, 2);
    r.e->build_view(*r.v);
    CHECK(r.v->bpm == 90.0f && r.v->tempo_gliding == 0);
    CHECK(r.e->bar() == line_bar);   // the new project from its top, on the line
    // The glide's length: the integral of a linear tempo over its bars, to a couple of blocks.
    const double want_frames = glided_frames(140.0, 90.0, span);
    const double got = double(t.line_at - t.glide_from);
    std::printf("glide %d bar(s): %.0f frames (want %.0f), clocks %d, last %.3f BPM, line at bar %u\n", bars, got,
                want_frames, t.f8_glide, double(t.last_before), line_bar + 1);
    CHECK(std::fabs(got - want_frames) <= 3.0 * Engine::kBlock);
    // MIDI clock out through the glide: 24 a beat, give or take the line block's own.
    CHECK(std::abs(double(t.f8_glide) - span / 4.0) <= 2.0);
    // A bar at the new tempo after the line: 96 clocks in 117600 frames, the tempo SLOW was saved at.
    r.drain();
    const int blocks = int(117600 / Engine::kBlock);
    run_blocks(*r.e, blocks);
    const int f8 = r.drain();
    CHECK(f8 >= 95 && f8 <= 97);
}

// Cancel while it glides: back to the open project's tempo, which the glide never wrote.
void test_cancel() {
    Rig r(1);
    r.load("SLOW");
    for (int b = 0; b < 20000; b++) {
        run_blocks(*r.e, 1);
        r.e->build_view(*r.v);
        if (r.v->tempo_gliding && r.e->tempo() < 120.0f) break;
    }
    CHECK(r.v->tempo_gliding == 1 && r.e->project().bpm == 140.0f);
    r.load("SLOW");   // the waiting project again: cancels
    run_blocks(*r.e, 1);
    r.e->build_view(*r.v);
    CHECK(r.v->proj_queued == 0 && r.v->tempo_gliding == 0 && r.e->tempo() == 140.0f && r.v->bpm == 140.0f);
    CHECK(r.v->project_dirty == 0);   // not an edit
    run_blocks(*r.e, 2000);
    CHECK(r.e->project().bpm == 140.0f && r.e->tempo() == 140.0f);
}

// A tempo the waiting project shares: nothing to glide, and the line is not pushed out for it.
void test_same_tempo() {
    Rig r(3);
    r.e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 90.0f));
    run_blocks(*r.e, 1);
    r.load("SLOW");
    CHECK(r.v->proj_queued == 2 && r.v->proj_queued_bar == 1);
    const Trace t = run_to_line(r);
    CHECK(!t.saw_glide);
}

// STOP while a glide runs: the change opens at once, at the new project's tempo.
void test_stop() {
    Rig r(2);
    r.load("SLOW");
    for (int b = 0; b < 20000; b++) {
        run_blocks(*r.e, 1);
        r.e->build_view(*r.v);
        if (r.v->tempo_gliding) break;
    }
    r.e->command(cmd(Cmd::Stop));
    run_blocks(*r.e, 40);
    r.e->build_view(*r.v);
    CHECK(std::strcmp(r.v->project_name, "SLOW") == 0 && r.v->tempo_gliding == 0 && r.e->tempo() == 90.0f);
}

// session.cfg tempo_glide=: written when it changes on the panel, read at start-up; a rig without
// the line (or with a bad value) starts OFF.
void test_session() {
    char dir[] = "/tmp/kern-glides-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    {
        Engine* e = new Engine;
        e->init(44100.0f);
        Storage* st = new Storage;
        st->init(dir);
        st->startup(*e, true);
        CHECK(e->tempo_glide() == kTempoGlideOff);
        e->command(cmd(Cmd::TempoGlide, 0, 0, 0, 3));
        EngineView* v = new EngineView;
        e->build_view(*v);
        CHECK(v->tempo_glide == 3 && std::strcmp(v->toast, "Tempo glide: 4 BARS") == 0);
        st->poll(*e);
        delete v;
        delete st;
        delete e;
    }
    char path[128];
    std::snprintf(path, sizeof path, "%s/session.cfg", dir);
    FILE* f = std::fopen(path, "rb");
    char text[512] = {};
    if (f) {
        const size_t n = std::fread(text, 1, sizeof text - 1, f);
        text[n] = 0;
        std::fclose(f);
    }
    CHECK(std::strstr(text, "tempo_glide=3\n") != nullptr);
    {
        Engine* e = new Engine;
        e->init(44100.0f);
        Storage* st = new Storage;
        st->init(dir);
        st->startup(*e, false);
        CHECK(e->tempo_glide() == 3);
        delete st;
        delete e;
    }
    Engine* e = new Engine;   // an engine alone (tests, the headless render): OFF
    e->init(44100.0f);
    CHECK(e->tempo_glide() == kTempoGlideOff);
    e->command(cmd(Cmd::TempoGlide, 0, 0, 0, 9));   // out of range: OFF
    CHECK(e->tempo_glide() == kTempoGlideOff);
    delete e;
}

}  // namespace

int main() {
    test_off();
    for (int m = 1; m < kTempoGlides; m++) test_glide(m);
    test_cancel();
    test_same_tempo();
    test_stop();
    test_session();
    return finish("test_engine_glide");
}
