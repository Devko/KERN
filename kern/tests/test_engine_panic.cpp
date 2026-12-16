// The panic (LV33, engine/panic.cpp): STOP twice, or SHIFT + STOP (Cmd::Stop a = 1). What it must do:
//   - a long, high-feedback delay and reverb tail falls under -90 dBFS within 60 ms and stays there;
//   - without a click: the fade's largest sample step is the tail's own, far under a plain cut;
//   - a latched perf FX that feeds the tails (the echo freeze), the XY throw and the tape stop let go;
//   - the looper stops: its loop is kept at mix 0, a take armed and not begun is dropped;
//   - MIDI out gets CC 123 and CC 120 on all 16 channels, once (Engine::midi_panic);
//   - a single STOP while playing leaves the tails ringing, as before;
//   - PLAY after it (or during its clear) sounds as before: the delay and reverb come back;
//   - the audio thread allocates nothing; the clear stays in its per-block budget, also with all
//     five send modes dirty (the mixer alone).
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <new>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif

#include "core/perffx.hpp"
#include "engine_check.hpp"
#include "machines/buses.hpp"

namespace {
bool g_forbid = false;
int g_allocs = 0;
}  // namespace

void* operator new(std::size_t n) {
    if (g_forbid) g_allocs++;
    void* p = std::malloc(n ? n : 1);
    if (p == nullptr) std::abort();
    return p;
}
void* operator new[](std::size_t n) { return operator new(n); }
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
    if (g_forbid) g_allocs++;
    return std::malloc(n ? n : 1);
}
void* operator new[](std::size_t n, const std::nothrow_t& t) noexcept { return operator new(n, t); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

using namespace kern;
using namespace kern::test;

namespace {

EngineView* g_view = new EngineView;
constexpr int kB = Engine::kBlock;
constexpr float kMinus90 = 3.1623e-5f;   // -90 dBFS
constexpr int kBlocks60ms = int(0.060 * 44100.0 / kB);   // 41

// One block's peak, RMS and largest sample-to-sample step (both channels, continuing `last`).
struct Block {
    float peak = 0.0f, step = 0.0f;
    double sq = 0.0;
};
Block block(Engine& e, float last[2]) {
    static float buf[2 * kB];
    e.render(buf, kB);
    Block b;
    for (int i = 0; i < kB; i++) {
        for (int c = 0; c < 2; c++) {
            const float v = buf[2 * i + c];
            const float a = std::fabs(v), j = std::fabs(v - last[c]);
            b.peak = a > b.peak ? a : b.peak;
            b.step = j > b.step ? j : b.step;
            b.sq += double(v) * double(v);
            last[c] = v;
        }
    }
    return b;
}

double rms(Engine& e, int blocks, float* peak = nullptr) {
    float last[2] = {};
    double sq = 0.0;
    float pk = 0.0f;
    for (int i = 0; i < blocks; i++) {
        const Block b = block(e, last);
        sq += b.sq;
        pk = b.peak > pk ? b.peak : pk;
    }
    if (peak) *peak = pk;
    return std::sqrt(sq / double(2 * kB * blocks));
}

void drain_midi(Engine& e) {
    MidiMsg m;
    while (e.midi_out.pop(m)) {
    }
}

// The factory set with every track into the delay and the reverb, the delay's feedback at the top
// (0.95) and the reverb at its longest (6.3 s): ~1.5 s of play fills both, a runaway into the
// limiter. `send` < 1 and the knob at 0.85 (feedback 0.81) is a long tail that does not clip.
Engine* loud_engine(float send = 1.0f) {
    Engine* e = make_engine();
    e->command(cmd(Cmd::MasterNudge, 0, 0, kMDelayFb, 0, 0, send < 1.0f ? -1.0f : 1.0f));
    if (send < 1.0f) e->command(cmd(Cmd::MasterNudge, 0, 0, kMDelayFb, 0, 0, 0.85f));
    e->command(cmd(Cmd::MasterNudge, 0, 0, kMReverbSize, 0, 0, 1.0f));
    for (int t = 0; t < 8; t++) {
        e->command(cmd(Cmd::SetSend, t, 0, 0, 0, 0, send));
        e->command(cmd(Cmd::SetSend, t, 0, 0, 1, 0, send));
    }
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 1000);
    return e;
}

// STOP once, and 300 ms for the voices' releases: what is left is the tails.
void stop_once(Engine& e) {
    e.command(cmd(Cmd::Stop, 0, 0, 0, 0));
    run_blocks(e, 200);
}

// Blocks after the panic until the output is under -90 dBFS for good (checked over `hold` blocks
// after); -1 if it never is.
int blocks_to_silence(Engine& e, int hold, float* worst_after = nullptr) {
    float last[2] = {};
    int first = -1;
    float worst = 0.0f;
    for (int i = 0; i < 80 + hold; i++) {
        const Block b = block(e, last);
        if (b.peak >= kMinus90) {
            first = -1;
            if (i >= 80) worst = b.peak > worst ? b.peak : worst;
        } else if (first < 0) {
            first = i;
        }
    }
    if (worst_after) *worst_after = worst;
    return first < 0 ? -1 : first + 1;
}

// (6) A single STOP while playing leaves the tails ringing, as before: no panic.
void test_single_stop_keeps_tails() {
    Engine* e = loud_engine();
    stop_once(*e);
    CHECK(!e->panicking());
    const double tail = rms(*e, 400);   // 0.3 .. 0.9 s after the STOP
    std::printf("  single STOP: tail RMS %.2e 0.3-0.9 s after\n", tail);
    CHECK(tail > 1e-3);                  // well above -60 dBFS
    e->build_view(*g_view);
    CHECK(std::strstr(g_view->toast, "PANIC") == nullptr);
    delete e;
}

// (1) and (2): STOP twice into a loud tail: silent within 60 ms and after, without a click.
void test_tails_cleared_without_click(float send) {
    std::printf("  sends at %.2f:\n", double(send));
    Engine* e = loud_engine(send);
    stop_once(*e);
    float last[2] = {};
    float before_step = 0.0f, before_peak = 0.0f;
    for (int i = 0; i < 20; i++) {   // the tail on its own, just before the second press
        const Block b = block(*e, last);
        before_step = b.step > before_step ? b.step : before_step;
        before_peak = b.peak > before_peak ? b.peak : before_peak;
    }
    CHECK(before_peak > 0.01f);   // a tail worth clearing (-40 dBFS)
    e->command(cmd(Cmd::Stop, 0, 0, 0, 1));
    CHECK(e->panicking());
    float fade_step = 0.0f;
    for (int i = 0; i < 6; i++) {   // the fade (4 blocks) and the first muted blocks
        const Block b = block(*e, last);
        fade_step = b.step > fade_step ? b.step : fade_step;
    }
    // A plain cut would step by the tail's peak; the fade adds at most peak / 256 a frame to the
    // tail's own steps.
    std::printf("  panic fade: largest step %.4f, the tail's own %.4f, its peak (a plain cut) %.4f\n",
                fade_step, before_step, before_peak);
    CHECK(fade_step <= 1.05f * before_step + before_peak / 128.0f);
    CHECK(fade_step < 0.25f * before_peak);

    float worst = 0.0f;
    const int quiet = blocks_to_silence(*e, 1400, &worst);   // and 2 s more
    std::printf("  panic: under -90 dBFS after %d blocks (%.1f ms), worst later %.2e; cleared %u bytes, "
                "at most %u a block\n",
                quiet + 6, (quiet + 6) * kB * 1000.0 / 44100.0, double(worst), e->panic_bytes(),
                e->panic_peak_bytes());
    CHECK(quiet >= 0 && quiet + 6 <= kBlocks60ms);
    CHECK(worst < kMinus90);
    CHECK(!e->panicking());
    CHECK(e->panic_peak_bytes() <= 4 * mach::Mixer::kPanicClearFloats);
    CHECK(e->panic_bytes() > 0);
    e->build_view(*g_view);
    CHECK(std::strcmp(g_view->toast, "PANIC: notes off, tails cleared") == 0);
    CHECK(g_view->playing == 0);
    delete e;
}

// SHIFT + STOP while playing is the same panic (the transport stops too).
void test_panic_while_playing() {
    Engine* e = loud_engine();
    e->command(cmd(Cmd::Stop, 0, 0, 0, 1));
    const int quiet = blocks_to_silence(*e, 700);
    std::printf("  SHIFT + STOP while playing: under -90 dBFS after %d blocks\n", quiet);
    CHECK(quiet >= 0 && quiet <= kBlocks60ms);
    delete e;
}

// (3) A latched echo freeze and the XY throw: a single STOP leaves the loop going; the panic stops it.
void test_perf_fx_let_go() {
    Engine* e = loud_engine();
    e->command(cmd(Cmd::PerfFx, 0, 0, 0, int(PerfFx::echo_freeze), 127));
    e->command(cmd(Cmd::XyFx, 0, 0, 0, 1, 800, 0.5f));
    run_blocks(*e, 400);
    stop_once(*e);
    e->build_view(*g_view);
    CHECK(g_view->perf_fx == uint8_t(PerfFx::echo_freeze) && g_view->xy_on == 1);
    const double frozen = rms(*e, 700);   // the freeze loops on, a second after the STOP
    std::printf("  echo freeze after a single STOP: RMS %.2e\n", frozen);
    CHECK(frozen > 1e-3);
    e->command(cmd(Cmd::Stop, 0, 0, 0, 1));
    const int quiet = blocks_to_silence(*e, 700);
    CHECK(quiet >= 0 && quiet <= kBlocks60ms);
    e->build_view(*g_view);
    CHECK(g_view->perf_fx == 0 && g_view->perf_amount == 0 && g_view->xy_on == 0);
    delete e;

    // A filter is not let go: it only shapes what plays.
    e = loud_engine();
    e->command(cmd(Cmd::PerfFx, 0, 0, 0, int(PerfFx::lp_sweep), 90));
    e->command(cmd(Cmd::Stop, 0, 0, 0, 1));
    run_blocks(*e, 2);
    e->build_view(*g_view);
    CHECK(g_view->perf_fx == uint8_t(PerfFx::lp_sweep) && g_view->perf_amount == 90);
    delete e;
    CHECK(perf_fx_panic_off(PerfFx::echo_riser) && perf_fx_panic_off(PerfFx::echo_freeze) &&
          perf_fx_panic_off(PerfFx::reverb_wash) && perf_fx_panic_off(PerfFx::hp_riser) &&
          perf_fx_panic_off(PerfFx::tape_stop) && perf_fx_panic_off(PerfFx::noise_riser) &&
          perf_fx_panic_off(PerfFx::build));
    CHECK(!perf_fx_panic_off(PerfFx::lp_sweep) && !perf_fx_panic_off(PerfFx::bass_kill) &&
          !perf_fx_panic_off(PerfFx::mute_bus) && !perf_fx_panic_off(PerfFx::gate) &&
          !perf_fx_panic_off(PerfFx::looper) && !perf_fx_panic_off(PerfFx::none));

    // A tape stop held: after the panic the next PLAY is heard, not stopped.
    Engine* a = loud_engine();
    Engine* b = loud_engine();
    a->command(cmd(Cmd::PerfFx, 0, 0, 0, int(PerfFx::tape_stop), 127));
    run_blocks(*a, 1000);   // two beats: stopped
    CHECK(rms(*a, 100) < 1e-3);   // stopped
    a->command(cmd(Cmd::Stop, 0, 0, 0, 1));
    b->command(cmd(Cmd::Stop, 0, 0, 0, 1));
    run_blocks(*a, 100);
    run_blocks(*b, 100);
    a->command(cmd(Cmd::PlayFromTop));
    b->command(cmd(Cmd::PlayFromTop));
    const double ra = rms(*a, 700), rb = rms(*b, 700);
    std::printf("  PLAY after a panic over a tape stop: RMS %.3f, without the tape stop %.3f\n", ra, rb);
    CHECK(ra > 0.7 * rb && ra < 1.4 * rb);
    delete a;
    delete b;
}

// (4) The looper: a loop is kept at mix 0; a take armed and not begun is dropped.
void test_looper() {
    Engine* e = loud_engine();
    e->command(cmd(Cmd::PerfLooper, 0, 0, 0, 1, 1));   // one bar from the next bar line
    run_blocks(*e, 2400);                               // ~3.5 s: recorded and playing
    e->build_view(*g_view);
    CHECK(g_view->looper_state == 3 && g_view->looper_mix == 127);
    e->command(cmd(Cmd::Stop, 0, 0, 0, 1));
    run_blocks(*e, 4);
    e->build_view(*g_view);
    CHECK(g_view->looper_state == 3 && g_view->looper_mix == 0);
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 3000);   // past a bar line: the loop stays out
    e->build_view(*g_view);
    CHECK(g_view->looper_state == 3 && g_view->looper_mix == 0);
    e->command(cmd(Cmd::PerfLooper, 0, 0, 0, 0, 127));   // VALUE on the looper: back
    run_blocks(*e, 2);
    e->build_view(*g_view);
    CHECK(g_view->looper_mix == 127);
    delete e;

    e = make_engine();
    e->command(cmd(Cmd::PerfLooper, 0, 0, 0, 1, 2));   // armed while stopped
    run_blocks(*e, 2);
    e->build_view(*g_view);
    CHECK(g_view->looper_state == 1);
    e->command(cmd(Cmd::Stop, 0, 0, 0, 1));
    run_blocks(*e, 2);
    e->build_view(*g_view);
    CHECK(g_view->looper_state == 0);
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 2000);
    e->build_view(*g_view);
    CHECK(g_view->looper_state == 0);   // nothing recorded behind the panic's back
    delete e;
}

// (5) MIDI out: CC 123 and CC 120 on every channel, once (Engine::midi_panic; panic.cpp adds none).
void test_panic_full_ring() {
    auto* e = make_engine();
    MidiMsg m{{0x90, 60, 127}, 3, kMidiDestBoth};
    while (e->midi_out.push(m)) {}
    e->command(cmd(Cmd::Panic));
    uint32_t off = 0, silence = 0;
    while (e->midi_out.pop(m)) {
        if ((m.b[0] & 0xf0) != 0xb0 || m.dest != kMidiDestBoth) continue;
        if (m.b[1] == 123) off |= 1u << (m.b[0] & 15);
        if (m.b[1] == 120) silence |= 1u << (m.b[0] & 15);
    }
    CHECK(off == 0xffff && silence == 0xffff);
    CHECK(e->midi_dropped() == 0);
    delete e;
}

void test_midi() {
    Engine* e = make_engine();
    run_blocks(*e, 10);
    drain_midi(*e);
    e->command(cmd(Cmd::Stop, 0, 0, 0, 0));   // a plain STOP sends none
    run_blocks(*e, 2);
    MidiMsg m;
    int other = 0;
    while (e->midi_out.pop(m)) other += (m.b[0] & 0xF0) == 0xB0;
    CHECK(other == 0);
    e->command(cmd(Cmd::Stop, 0, 0, 0, 1));
    uint32_t got[2] = {};   // bit ch: CC 123, CC 120 seen
    int n = 0, bad = 0;
    while (e->midi_out.pop(m)) {
        const int ch = m.b[0] & 0x0F;
        if ((m.b[0] & 0xF0) != 0xB0 || m.n != 3 || m.b[2] != 0) { bad++; continue; }
        if (m.b[1] == 123) got[0] |= 1u << ch;
        else if (m.b[1] == 120) got[1] |= 1u << ch;
        else bad++;
        n++;
    }
    CHECK(n == 32 && bad == 0 && got[0] == 0xFFFFu && got[1] == 0xFFFFu);

    delete e;
}

// After STOP, 300 ms, then the tail's RMS over 0.5 s: the delay and reverb at work.
double tail_after_play(Engine& e) {
    e.command(cmd(Cmd::PlayFromTop));
    run_blocks(e, 1000);
    stop_once(e);
    return rms(e, 350);
}

// (7) PLAY after the panic, and PLAY while it still clears: the sends sound as before.
void test_play_after() {
    Engine* ref = loud_engine();
    ref->command(cmd(Cmd::Stop, 0, 0, 0, 0));
    run_blocks(*ref, 100);
    const double want = tail_after_play(*ref);

    Engine* e = loud_engine();
    stop_once(*e);
    e->command(cmd(Cmd::Stop, 0, 0, 0, 1));
    run_blocks(*e, 100);
    CHECK(!e->panicking());
    const double got = tail_after_play(*e);

    Engine* d = loud_engine();
    stop_once(*d);
    d->command(cmd(Cmd::Stop, 0, 0, 0, 1));
    run_blocks(*d, 5);   // the fade is over, the clear runs
    CHECK(d->panicking());
    d->command(cmd(Cmd::PlayFromTop));
    int muted = 5;
    while (d->panicking() && muted < 200) {
        run_blocks(*d, 1);
        muted++;
    }
    const double during = tail_after_play(*d);
    std::printf("  PLAY after: tail RMS %.4f (no panic %.4f); PLAY during the clear: %.4f, returns back "
                "%d blocks (%.1f ms) after the press\n",
                got, want, during, muted, muted * kB * 1000.0 / 44100.0);
    CHECK(muted * kB <= int(0.050 * 44100.0));
    CHECK(want > 1e-3);
    CHECK(got > 0.7 * want && got < 1.4 * want);
    CHECK(during > 0.7 * want && during < 1.4 * want);
    delete ref;
    delete e;
    delete d;
}

// (8) No allocation on the audio thread through a panic, its clear and a PLAY after.
void test_no_alloc() {
    Engine* e = loud_engine();
    e->command(cmd(Cmd::PerfFx, 0, 0, 0, int(PerfFx::echo_freeze), 127));
    e->command(cmd(Cmd::PerfLooper, 0, 0, 0, 1, 1));
    run_blocks(*e, 400);
    g_allocs = 0;
    g_forbid = true;
    e->command(cmd(Cmd::Stop, 0, 0, 0, 0));
    run_blocks(*e, 10);
    e->command(cmd(Cmd::Stop, 0, 0, 0, 1));
    run_blocks(*e, 60);
    e->command(cmd(Cmd::Stop, 0, 0, 0, 1));
    e->command(cmd(Cmd::PlayFromTop));
    run_blocks(*e, 200);
    e->build_view(*g_view);
    g_forbid = false;
    std::printf("  allocations through the panic: %d\n", g_allocs);
    CHECK(g_allocs == 0);
    delete e;
}

// The worst case, on the mixer alone: all five send modes have run (KERN plays the classic three),
// so all their lines are cleared. The bytes a block stay within the budget and the returns are
// back within 50 ms.
void test_mixer_worst_case() {
    mach::Mixer* m = new mach::Mixer;
    m->init(44100.0f);
    mach::TrackParams p{};
    p.v[13] = 64;    // PAN centre
    p.v[14] = 127;   // SNA
    p.v[15] = 127;   // SNB
    mach::ChainMix mix;
    mix.chorus = 1.0f;
    static float out[2 * kB];
    uint32_t seed = 1;
    auto run = [&](int blocks, bool feed) {
        for (int b = 0; b < blocks; b++) {
            m->chain(0).prepare(p, mix);
            m->begin_block(kB);
            if (feed) {
                float* x = m->scratch();
                for (int i = 0; i < kB; i++) {
                    seed = seed * 1664525u + 1013904223u;
                    x[i] = 0.3f * (float(seed >> 8) * (1.0f / 8388608.0f) - 1.0f);
                }
                m->add_track(0, x);
            }
            m->finish_block(out, kB);
        }
    };
    mach::SendSettings s;
    s.delay_feedback = 0.9f;
    s.delay_long = true;
    s.reverb_hall = true;
    s.reverb_decay_s = 20.0f;
    m->prepare(s, mach::MasterSettings{});
    run(300, true);
    s.delay_long = false;
    s.reverb_hall = false;
    m->prepare(s, mach::MasterSettings{});
    run(300, true);   // the classic modes fed, the ambient ones ringing out
    m->panic();
    int blocks = 0;
    float peak = 0.0f;
    while (m->panicking() && blocks < 400) {
        run(1, false);
        blocks++;
    }
    run(200, false);
    for (int i = 0; i < 2 * kB; i++) peak = std::fabs(out[i]) > peak ? std::fabs(out[i]) : peak;
    const double ms = blocks * kB * 1000.0 / 44100.0;
    std::printf("  mixer, every mode dirty: %u bytes cleared (%.2f MiB), at most %u a block, returns back "
                "after %d blocks (%.1f ms)\n",
                m->panic_bytes(), m->panic_bytes() / 1048576.0, m->panic_peak_bytes(), blocks, ms);
    CHECK(m->panic_peak_bytes() == 4 * mach::Mixer::kPanicClearFloats);
    CHECK(ms <= 50.0);
    CHECK(peak < kMinus90);
    CHECK(!m->long_delay_running() && !m->hall_running() && !m->delay_running());

    // The delay works again: fed, it rings on once its feed stops.
    s.delay_feedback = 0.6f;
    m->prepare(s, mach::MasterSettings{});
    run(40, true);
    run(20, false);
    peak = 0.0f;
    for (int i = 0; i < 2 * kB; i++) peak = std::fabs(out[i]) > peak ? std::fabs(out[i]) : peak;
    CHECK(peak > 1e-3f);
    delete m;
}

}  // namespace

// SHIFT + STOP ALL (Cmd::Panic): the panic with the transport running. Every track muted so the
// tails are all that sounds: silent within 60 ms, still playing, the looper left as it was, MIDI out
// once; unmuted, the song is heard at once without PLAY.
void test_panic_playing_on() {
    Engine* e = loud_engine();
    for (int t = 0; t < 8; t++) e->command(cmd(Cmd::SetMute, t, 0, 0, 1));
    run_blocks(*e, 200);
    CHECK(e->playing());
    CHECK(rms(*e, 20) > 1e-3);   // the tails ring on behind the mutes
    drain_midi(*e);
    g_forbid = true;
    g_allocs = 0;
    e->command(cmd(Cmd::Panic));
    run_blocks(*e, 1);
    g_forbid = false;
    CHECK(g_allocs == 0);
    CHECK(e->playing() && e->panicking());
    MidiMsg m;
    int ccs = 0;
    while (e->midi_out.pop(m)) ccs += (m.b[0] & 0xF0) == 0xB0 && (m.b[1] == 123 || m.b[1] == 120);
    CHECK(ccs == 32);
    float worst = 0.0f;
    const int quiet = blocks_to_silence(*e, 700, &worst);
    std::printf("  panic playing on: under -90 dBFS after %d blocks (%.1f ms), worst later %.2e\n", quiet + 1,
                (quiet + 1) * kB * 1000.0 / 44100.0, double(worst));
    CHECK(quiet >= 0 && quiet + 1 <= kBlocks60ms);
    CHECK(worst < kMinus90);
    e->build_view(*g_view);
    CHECK(std::strcmp(g_view->toast, "PANIC: notes off, tails cleared, playing on") == 0);
    CHECK(g_view->playing == 1);
    for (int t = 0; t < 8; t++) e->command(cmd(Cmd::SetMute, t, 0, 0, 0));
    run_blocks(*e, 20);
    const double back = rms(*e, 400);
    std::printf("  unmuted after it, no PLAY: RMS %.3f\n", back);
    CHECK(back > 0.05);
    CHECK(e->playing());
    delete e;

    // The looper plays on: a loop at full mix keeps its mix.
    e = make_engine();
    e->command(cmd(Cmd::PlayFromTop));
    e->command(cmd(Cmd::PerfLooper, 0, 0, 0, 1, 2));
    run_blocks(*e, 6000);
    e->command(cmd(Cmd::PerfLooper, 0, 0, 0, 0, 127));
    run_blocks(*e, 2);
    e->build_view(*g_view);
    const uint8_t state = g_view->looper_state;
    e->command(cmd(Cmd::Panic));
    run_blocks(*e, 2);
    e->build_view(*g_view);
    std::printf("  looper before the panic: state %d; after: state %d mix %d\n", state, g_view->looper_state,
                g_view->looper_mix);
    CHECK(g_view->looper_state == state && g_view->looper_mix == 127);
    delete e;
}

// While a MIDI clock is followed, STOP (and so STOP twice) is refused; SHIFT + STOP ALL is not.
void test_panic_following() {
    Engine* e = loud_engine();
    e->command(cmd(Cmd::MidiClockMode, 0, 0, 0, kClockFollow));
    uint32_t t_us = 1000000;
    auto clocks = [&](int blocks) {
        for (int b = 0; b < blocks; b++) {
            e->command(cmd(Cmd::MidiClockIn, 0, 0, 0, 0xF8, int32_t(t_us)));
            t_us += 1451;   // one block
            run_blocks(*e, 1);
        }
    };
    clocks(50);
    e->command(cmd(Cmd::Stop, 0, 0, 0, 1));
    run_blocks(*e, 1);
    CHECK(!e->panicking());
    e->build_view(*g_view);
    CHECK(std::strncmp(g_view->toast, "Following MIDI clock", 20) == 0);
    e->command(cmd(Cmd::Panic));
    run_blocks(*e, 1);
    CHECK(e->panicking());
    clocks(5);
    e->build_view(*g_view);
    CHECK(std::strcmp(g_view->toast, "PANIC: notes off, tails cleared, playing on") == 0);
    delete e;
}

int main() {
    test_panic_playing_on();
    test_panic_following();
    test_single_stop_keeps_tails();
    test_tails_cleared_without_click(1.0f);
    test_tails_cleared_without_click(0.4f);
    test_panic_while_playing();
    test_perf_fx_let_go();
    test_looper();
    test_panic_full_ring();
    test_midi();
    test_play_after();
    test_no_alloc();
    test_mixer_worst_case();
    return finish("test_engine_panic");
}
