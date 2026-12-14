// The review's seams in the STRATA port's performance DSP (docs/reviews/2026-12-12-code-review.md,
// WK-4, WK-5, WK-6, WK-10; WK-7 is in test_machines_tapestop). Each is measured as the largest
// step between two output samples, against the same step of the plain sine going in: a click is
// a step many times the sine's own.
#include "strata_check.hpp"

#include "engine/perfmix.hpp"
#include "ipc/commands.hpp"
#include "machines/looper.hpp"
#include "machines/tapestop.hpp"

using namespace kern;
using namespace kern::mach;

namespace {

constexpr float kRate = 44100.0f;
constexpr int kFrames = 64;
constexpr float kAmp = 0.5f;
constexpr float kHz = 441.3f;   // no period divides the loops below

// The sine's own largest step: 2 pi f / rate * amplitude.
constexpr float kSineStep = 6.2831853f * kHz / kRate * kAmp;

struct Sine {
    double phase = 0.0;
    void fill(float* io, int n) {
        for (int i = 0; i < n; i++) {
            const float v = kAmp * float(std::sin(phase));
            io[2 * i] = v;
            io[2 * i + 1] = -v;
            phase += 6.283185307179586 * double(kHz) / double(kRate);
        }
    }
};

struct Steps {
    float last = 0.0f;
    bool have = false;
    float worst = 0.0f;
    void add(const float* io, int n) {
        for (int i = 0; i < n; i++) {
            if (have) worst = std::fmax(worst, std::fabs(io[2 * i] - last));
            last = io[2 * i];
            have = true;
        }
    }
};

int16_t g_buf[2 * (100000 + kLoopSeamFrames)];
Looper g_looper;
PerfMix g_perf;
TapeStop g_tape;

}  // namespace

// WK-4: a loop whose length is no whole number of the sine's periods wrapped with a step of
// about 0.4; the seam's crossfade from the tail into the head keeps it near the sine's own.
TEST(looper_wraps_without_a_click) {
    g_looper.attach(g_buf, 100000 + kLoopSeamFrames);
    CHECK(g_looper.arm(10000, 1));
    g_looper.on_bar(0, 0);
    Sine s;
    Steps st;
    float io[2 * kFrames];
    for (int b = 0; b < 1000; b++) {   // 64000 frames: the take, then six wraps
        s.fill(io, kFrames);
        g_looper.process(io, kFrames, 1.0f, true);
        st.add(io, kFrames);
    }
    CHECK(g_looper.playing());
    CHECK(st.worst < 1.5f * kSineStep);
}

// WK-6: a resync that moves the read (the clock moved under the loop) crossfades.
TEST(looper_resync_jump_crossfades) {
    g_looper.attach(g_buf, 100000 + kLoopSeamFrames);
    CHECK(g_looper.arm(20000, 2));
    g_looper.on_bar(0, 0);
    Sine s;
    Steps st;
    float io[2 * kFrames];
    for (int b = 0; b < 400; b++) {   // the take (20000 frames), then some of the loop
        s.fill(io, kFrames);
        g_looper.process(io, kFrames, 1.0f, true);
    }
    CHECK(g_looper.playing());
    st.last = io[2 * (kFrames - 1)];   // the step into the block after the move counts
    st.have = true;
    const uint32_t before = g_looper.position();
    g_looper.on_bar(1, -3000);   // bar 1 of 2: lost by far more than kLoopLostFrames
    CHECK(g_looper.position() != before);
    for (int b = 0; b < 20; b++) {
        s.fill(io, kFrames);
        g_looper.process(io, kFrames, 1.0f, true);
        st.add(io, kFrames);
    }
    CHECK(st.worst < 1.5f * kSineStep);
}

// WK-5: a take armed over a loop still playing, then cleared: the loop fades instead of being cut.
TEST(clearing_an_armed_take_fades_the_loop) {
    CHECK(g_perf.init(kRate));
    const float bar = 4.0f * 60.0f / 120.0f * kRate;   // 88200 frames at 120 BPM
    Command c{};
    c.type = Cmd::PerfLooper;
    c.a = 1;
    c.b = 1;
    CHECK(g_perf.command(c, 120.0f, bar) == nullptr);
    Sine s;
    float io[2 * kFrames];
    // Bar 0 at the first block's start: the take, then the loop playing alone over silence.
    for (int b = 0; b < 1500; b++) {
        s.fill(io, kFrames);
        g_perf.process_mix(io, kFrames, true, b == 0 ? 0 : -1, 0, 0.0f, 0.0f);
    }
    CHECK(g_perf.looper_state() == uint8_t(Looper::State::playing));
    for (int b = 0; b < 10; b++) {
        for (float& v : io) v = 0.0f;
        g_perf.process_mix(io, kFrames, true, -1, 0, 0.0f, 0.0f);
    }
    float peak = 0.0f;
    for (int i = 0; i < kFrames; i++) peak = std::fmax(peak, std::fabs(io[2 * i]));
    CHECK(peak > 0.3f);   // the loop is what is heard
    CHECK(g_perf.command(c, 120.0f, bar) == nullptr);   // a new take armed: the loop plays on
    c.a = 2;
    CHECK(g_perf.command(c, 120.0f, bar) == nullptr);   // and cleared
    Steps st;
    st.last = io[2 * (kFrames - 1)];
    st.have = true;
    for (int b = 0; b < 4; b++) {
        for (float& v : io) v = 0.0f;
        g_perf.process_mix(io, kFrames, true, -1, 0, 0.0f, 0.0f);
        st.add(io, kFrames);
    }
    CHECK(st.worst < 0.05f);
    CHECK(std::fabs(io[2 * (kFrames - 1)]) < 1e-6f);   // gone
    CHECK(g_perf.looper_state() == uint8_t(Looper::State::idle));
}

// WK-10: the tape stop pressed again during its release's fade goes on from where it is.
TEST(tape_stop_double_press_does_not_click) {
    CHECK(g_tape.init(kRate));
    g_tape.set(0.5f * kRate);
    Sine s;
    Steps st;
    float io[2 * kFrames];
    g_tape.hold(true);
    for (int b = 0; b < 200; b++) {   // most of the way down
        s.fill(io, kFrames);
        g_tape.process(io, kFrames);
        st.add(io, kFrames);
    }
    g_tape.hold(false);
    s.fill(io, kFrames);
    g_tape.process(io, kFrames);   // a quarter of the release's fade
    st.add(io, kFrames);
    g_tape.hold(true);
    for (int b = 0; b < 20; b++) {
        s.fill(io, kFrames);
        g_tape.process(io, kFrames);
        st.add(io, kFrames);
    }
    CHECK(g_tape.running());
    CHECK(st.worst < 0.1f);   // the old reset jumped by most of the wet side at once
}

KERN_STRATA_TEST_MAIN
