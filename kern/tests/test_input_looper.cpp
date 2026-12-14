// The INPUT LOOPER's DSP (engine/input_looper.hpp, BACKLOG SM19): the first pass from NOW, from a bar
// line and from a level; the loop plays what was recorded, its wrap is seamless; an overdub is a layer
// of its own, ramped in and out, and UNDO / REDO take exactly one layer; a partial layer is silent
// outside its arc; a grid loop follows the transport and is put back at its bar line; layers run out;
// the pool never overruns; nothing but finite numbers.
#include <cmath>
#include <vector>

#include "engine/input_looper.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

constexpr int kBlk = 64;
constexpr int kBarFrames = 1024;   // a 16-block bar: 4 beats of 256

// A tiny transport: bar lines every kBarFrames from PLAY.
struct Sim {
    InputLooper lp;
    bool playing = false;
    long t = 0;   // frames since PLAY
    std::vector<float> raw, heard;
    float wrap_seen = -1.0f;
    Sim() { CHECK(lp.init(1u << 17, 44100)); }   // 131072 frames: loops up to 65536
    void play() { playing = true; t = 0; }
    void stop() { playing = false; }
    // `sig(n)` gives the input at global frame n (so the loop can be compared with it)
    template <class F> void run(long frames, F sig) {
        std::vector<float> in(2 * kBlk), r(2 * kBlk), h(2 * kBlk);
        for (long done = 0; done < frames; done += kBlk) {
            for (int i = 0; i < kBlk; i++) {
                const float v = sig(gframe + i);
                in[2 * i] = v;
                in[2 * i + 1] = -v;
            }
            InputLooper::Ctx c;
            c.playing = playing;
            c.bar_frames = float(kBarFrames);
            c.bpm = 120.0f;
            if (playing) {
                const long next = ((t + kBlk - 1) / kBarFrames) * kBarFrames;   // first bar line >= t
                if (next < t + kBlk) {
                    c.bar_frame = int(next - t);
                    c.bar = int32_t(next / kBarFrames);
                }
            }
            lp.process(in.data(), kBlk, c, r.data(), h.data());
            if (lp.wrap_frame() >= 0) wrap_seen = float(lp.wrap_frame());
            raw.insert(raw.end(), r.begin(), r.end());
            heard.insert(heard.end(), h.begin(), h.end());
            for (float x : h) CHECK(std::isfinite(x));
            gframe += kBlk;
            if (playing) t += kBlk;
        }
    }
    long gframe = 0;
};

float tone(long n) { return 0.5f * std::sin(float(n) * 0.0437f); }   // a period that is not a divisor of anything
float tone2(long n) { return 0.25f * std::sin(float(n) * 0.0191f + 1.0f); }

// NOW, free: arm, 8 blocks, a press ends the pass; the loop then plays it, sample for sample after
// the seam, at the level; the wrap is continuous.
void test_free_loop() {
    Sim s;
    s.lp.set_start(InputLooper::Start::Now);
    s.lp.set_bars(0);
    const char* why = nullptr;
    CHECK(s.lp.press(&why));
    CHECK(s.lp.state() == InputLooper::State::Armed);
    s.run(kBlk * 8, tone);   // one block into the pass, it began at the first frame
    CHECK(s.lp.state() == InputLooper::State::Recording);
    CHECK(s.lp.press(&why));
    s.run(kBlk, tone);
    CHECK(s.lp.state() == InputLooper::State::Playing);
    const uint32_t len = s.lp.length();
    CHECK(len >= kBlk * 8 - kBlk && len <= kBlk * 9);   // ended at the frame after the press
    CHECK(!s.lp.grid());
    // the first cycle (the pass ended inside the block after the press): compare a stretch of the second
    s.run(long(len) * 2, tone);
    // find where the loop starts in `heard`: the pass began at global frame 0; the loop began at `len`
    // (the press landed in the block after 8 blocks, taken at its first frame: len = 8 * kBlk)
    CHECK(len == uint32_t(kBlk * 8));
    int bad = 0;
    const long L = long(len);   // (uint32_t * long is unsigned where long is 32 bits: the Force build's -Wsign-compare)
    for (long n = L + long(InputLooper::kSeam); n < L * 2; n++) {   // second pass of the loop, after the seam
        const long p = n - L;
        // loop frame p was recorded at input frame p; in the first cycle after the seam it plays it back
        if (std::fabs(s.heard[size_t(2 * n)] - tone(p)) > 1e-5f) bad++;
        if (std::fabs(s.heard[size_t(2 * n + 1)] + tone(p)) > 1e-5f) bad++;
    }
    CHECK(bad == 0);
    // the wrap is joined: no step bigger than the signal's own slope (+ a margin) across loop wraps
    float worst = 0.0f;
    for (long n = long(len) + 1; n < long(s.heard.size() / 2); n++)
        worst = std::fmax(worst, std::fabs(s.heard[size_t(2 * n)] - s.heard[size_t(2 * n - 2)]));
    CHECK(worst < 0.5f * 0.0437f * 3.0f);   // the sine's steepest step is 0.5 * 0.0437
    CHECK(s.wrap_seen >= 0.0f);
}

// LEVEL: nothing is recorded until the input passes -36 dBFS.
void test_level_start() {
    Sim s;
    s.lp.set_start(InputLooper::Start::Level);
    s.lp.press(nullptr);
    s.run(kBlk * 4, [](long) { return 0.001f; });
    CHECK(s.lp.state() == InputLooper::State::Armed);
    s.run(kBlk * 2, [](long n) { return n < kBlk * 5 ? 0.001f : 0.3f; });
    CHECK(s.lp.state() == InputLooper::State::Recording);
    CHECK(s.lp.recorded() < uint32_t(kBlk * 2));   // began at the first loud frame, not at the block's start
    CHECK(s.lp.recorded() > 0);
}

// A pass that is shorter than kMinFrames is a press by mistake: dropped, nothing plays.
void test_short_pass() {
    Sim s;
    s.lp.set_start(InputLooper::Start::Now);
    s.lp.press(nullptr);
    s.run(kBlk, tone);
    s.lp.press(nullptr);
    s.run(kBlk, tone);
    CHECK(s.lp.state() == InputLooper::State::Idle && !s.lp.has_loop());
}

// Overdub: a press adds a layer on top, in time with the loop; the loop plays base + layer the next
// cycle; UNDO takes the layer off (a ramp, not a cut), REDO puts it back; UNDO of the base empties.
void test_overdub_undo() {
    Sim s;
    s.lp.set_start(InputLooper::Start::Now);
    s.lp.press(nullptr);
    s.run(kBlk * 16, tone);
    s.lp.press(nullptr);
    s.run(kBlk, tone);
    const long len = s.lp.length();
    CHECK(len == kBlk * 16);
    // a whole cycle without input; then a layer for one whole cycle (a press at a wrap, the next at
    // the wrap after)
    long at = s.gframe;
    const long mine = (len - (at - len) % len) % len;   // frames to the next wrap
    s.run(mine, [](long) { return 0.0f; });
    CHECK(s.lp.position() == 0);
    CHECK(s.lp.press(nullptr));   // punch in at loop frame 0
    CHECK(s.lp.state() == InputLooper::State::Overdub);
    s.run(len - 16, tone2);       // 16 frames short of a cycle
    CHECK(s.lp.press(nullptr));   // punch out
    s.run(16, tone2);             // the ramp out runs over kRamp frames (96): input still counted
    CHECK(s.lp.state() == InputLooper::State::Playing);
    CHECK(s.lp.layers() == 2);
    s.run(len, [](long) { return 0.0f; });   // one clean cycle of base + layer
    const size_t n0 = s.heard.size() / 2;
    s.run(len, [](long) { return 0.0f; });
    // the cycle just played: loop frame p = n - n0 (the loop is at 0 at n0 since the press was at a wrap
    // and every cycle is `len`), base = tone(p)
    // the layer is tone2 of the frames it was written at: loop frame p got tone2(g) with g = (at+mine) + p
    const long base_g = at + mine;
    int bad = 0, with_layer = 0;
    for (size_t n = n0; n < n0 + size_t(len); n++) {
        const long p = long(n) % len;
        if (p <= long(InputLooper::kSeam) + 8 || p >= len - 120) continue;
        if (p > long(InputLooper::kRamp) + 8) {   // the ramp in: the first kRamp frames are partly there
            with_layer++;
            if (std::fabs(s.heard[2 * n] - (tone(p) + tone2(base_g + p))) > 1e-4f) bad++;
        }
    }
    CHECK(with_layer > 100 && bad == 0);

    // UNDO: the layer fades out over kRamp frames; then the base only
    CHECK(s.lp.undo());
    CHECK(s.lp.layers() == 1 && s.lp.can_redo());
    s.run(len * 2, [](long) { return 0.0f; });
    int bad2 = 0, seen2 = 0;
    for (size_t n = s.heard.size() / 2 - size_t(len); n < s.heard.size() / 2; n++) {
        const long p = long(n) % len;
        if (p < long(InputLooper::kSeam) + 8) continue;
        seen2++;
        if (std::fabs(s.heard[2 * n] - tone(p)) > 1e-4f) bad2++;
    }
    CHECK(bad2 == 0 && seen2 > 500);
    // no click on the undo: the step from block to block stays within the signal's slope + the layer's fade
    CHECK(s.lp.redo() && s.lp.layers() == 2);
    s.run(len * 2, [](long) { return 0.0f; });
    int bad3 = 0, seen3 = 0;
    for (size_t n = s.heard.size() / 2 - size_t(len); n < s.heard.size() / 2; n++) {
        const long p = long(n) % len;
        if (p < long(InputLooper::kSeam) + 8 || p > len - 120) continue;
        seen3++;
        if (std::fabs(s.heard[2 * n] - (tone(p) + tone2(base_g + p))) > 1e-4f) bad3++;
    }
    CHECK(bad3 == 0 && seen3 > 400);
    // UNDO twice empties the loop (REDO comes back), CLEAR forgets it
    CHECK(s.lp.undo() && s.lp.undo());
    CHECK(!s.lp.has_loop() && s.lp.can_redo() && s.lp.state() == InputLooper::State::Idle);
    s.run(len, [](long) { return 0.0f; });
    CHECK(s.lp.redo() && s.lp.has_loop());
    s.lp.clear();
    s.run(len, [](long) { return 0.0f; });
    CHECK(!s.lp.has_loop() && !s.lp.can_redo());
    // the fully faded loop is silent
    float tail = 0.0f;
    for (size_t n = s.heard.size() - 2 * size_t(kBlk) * 4; n < s.heard.size(); n++) tail = std::fmax(tail, std::fabs(s.heard[n]));
    CHECK(tail == 0.0f);
}

// A layer punched in half way through the loop and out three quarters: silent outside its arc.
void test_partial_layer() {
    Sim s;
    s.lp.set_start(InputLooper::Start::Now);
    s.lp.press(nullptr);
    s.run(kBlk * 16, [](long) { return 0.0f; });   // a silent base
    s.lp.press(nullptr);
    s.run(kBlk, [](long) { return 0.0f; });
    const long len = s.lp.length();
    const long into = len / 2;
    s.run(into - kBlk, [](long) { return 0.0f; });   // block 0 was spent above: the loop is `kBlk` in
    s.lp.press(nullptr);
    const uint32_t start = s.lp.position();
    s.run(len / 4, [](long) { return 0.2f; });
    s.lp.press(nullptr);
    s.run(len * 2, [](long) { return 0.0f; });
    // read two cycles: the layer is 0.2 on [start + kRamp, start + len / 4) only
    const size_t n0 = s.heard.size() / 2 - size_t(len);
    int outside = 0, inside = 0;
    const long a = long(start) + long(InputLooper::kRamp) + 4, b = long(start) + len / 4 - 4;
    for (long p = 0; p < len; p++) {
        const float v = s.heard[2 * (n0 + size_t(p))];
        // find the loop position of that heard frame: the loop wraps at len and began at `len`
        const long lp = (long(n0) + p) % len;
        if (lp >= a && lp < b) { if (std::fabs(v - 0.2f) < 1e-5f) inside++; }
        else if (lp < long(start) || lp > long(start) + len / 4 + 2 * long(InputLooper::kRamp)) { if (std::fabs(v) > 1e-6f) outside++; }
    }
    CHECK(inside > 100 && outside == 0);
}

// A loop from a bar line: grid, whole bars; it follows the transport (silent stopped, in time again at
// its bar line), and an overdub ends where the transport stops.
void test_grid_loop() {
    Sim s;
    s.lp.set_start(InputLooper::Start::Bar);
    s.lp.set_bars(2);
    s.lp.press(nullptr);
    s.run(kBlk * 4, tone);   // stopped: no bar line, it waits for PLAY
    CHECK(s.lp.state() == InputLooper::State::Armed);
    s.play();
    s.run(kBarFrames * 2 - kBlk, tone);   // PLAY's first bar line begins it
    CHECK(s.lp.state() == InputLooper::State::Recording);
    s.run(kBlk * 2, tone);                 // the bar line after 2 bars ends it
    CHECK(s.lp.state() == InputLooper::State::Playing);
    CHECK(s.lp.grid() && s.lp.bars() == 2 && s.lp.length() == uint32_t(2 * kBarFrames));
    // it is at its start at the bar line: loop frame 0 heard at the frame after
    // run 2 more cycles; its wrap lands on the bar lines (wrap_seen is per block, so look at the position)
    s.run(kBarFrames * 4 + 8 * kBlk, [](long) { return 0.0f; });
    CHECK(s.lp.position() == uint32_t((s.t % (2 * kBarFrames))));
    // overdub then stop: the layer ends, the loop falls silent and waits
    CHECK(s.lp.press(nullptr));
    s.run(kBlk * 2, [](long) { return 0.1f; });
    s.stop();
    s.run(kBlk * 24, [](long) { return 0.0f; });
    CHECK(s.lp.state() == InputLooper::State::Playing && s.lp.waiting());
    float peak = 0.0f;
    for (size_t n = s.heard.size() - 2 * kBlk; n < s.heard.size(); n++) peak = std::fmax(peak, std::fabs(s.heard[n]));
    CHECK(peak < 1e-3f);                       // faded out
    CHECK(!s.lp.press(nullptr));               // no punch in while it waits for its bar line
    // PLAY again: back from its first frame at the bar line (bar 0, origin was 1 of an even cycle: it is its own bar)
    s.play();
    s.run(kBarFrames + kBlk, [](long) { return 0.0f; });
    CHECK(!s.lp.waiting());
    CHECK(s.lp.position() == uint32_t((s.t % (2 * kBarFrames))));
}

// Layers run out: the longest loop gets two (the pool is twice it), a short one eight; a full pool refuses.
void test_layers_full() {
    Sim s;
    s.lp.set_start(InputLooper::Start::Now);
    s.lp.press(nullptr);
    s.run(kBlk * 16, tone);
    s.lp.press(nullptr);
    s.run(kBlk, tone);
    CHECK(s.lp.max_layers() == InputLooper::kMaxLayers);
    const char* why = nullptr;
    for (int i = 0; i < InputLooper::kMaxLayers - 1; i++) {
        CHECK(s.lp.press(&why));
        s.run(kBlk * 2, tone2);
        CHECK(s.lp.press(&why));
        s.run(kBlk * 2, tone2);
    }
    CHECK(s.lp.layers() == InputLooper::kMaxLayers);
    CHECK(!s.lp.press(&why) && why != nullptr && why[0] != 0);
    // a long first pass: the pool's half
    Sim b;
    b.lp.set_start(InputLooper::Start::Now);
    b.lp.press(nullptr);
    b.run(kBlk * 2000, tone);   // 128000 frames: past the cap of 65536
    CHECK(b.lp.state() == InputLooper::State::Playing);
    CHECK(b.lp.length() == b.lp.capacity() && b.lp.max_layers() == 2);
}

// Monitor: REC hears the input while armed / recording / overdubbing, ALWAYS always, OFF never.
void test_monitor() {
    for (int m = 0; m < 3; m++) {
        Sim s;
        s.lp.set_start(InputLooper::Start::Now);
        s.lp.set_monitor(InputLooper::Monitor(m));
        s.run(kBlk, [](long) { return 0.3f; });   // idle
        const bool idle_heard = std::fabs(s.heard[10] - 0.3f) < 1e-6f;
        s.lp.press(nullptr);
        s.run(kBlk * 2, [](long) { return 0.3f; });   // recording
        const bool rec_heard = std::fabs(s.heard[s.heard.size() - 10] - 0.3f) < 1e-6f;
        s.lp.press(nullptr);
        s.run(kBlk * 4, [](long) { return 0.0f; });   // playing
        CHECK(idle_heard == (m == 2));
        CHECK(rec_heard == (m >= 1));
    }
}

// The level and the mute scale what is heard, not what is exported (raw).
void test_level_mute() {
    Sim s;
    s.lp.set_start(InputLooper::Start::Now);
    s.lp.press(nullptr);
    s.run(kBlk * 64, [](long) { return 0.4f; });   // 4096 frames
    s.lp.press(nullptr);
    s.run(kBlk * 4, [](long) { return 0.0f; });
    s.lp.set_level(0.5f);
    // 1000 frames to settle, then the last block of a window where the loop's position is past the seam
    auto settle = [&](int blocks) {
        s.run(kBlk * blocks, [](long) { return 0.0f; });
        while (s.lp.position() < 1000 || s.lp.position() > 3000) s.run(kBlk, [](long) { return 0.0f; });
    };
    settle(40);
    size_t e = s.heard.size() - 2 * 10;
    CHECK(std::fabs(s.heard[e] - 0.2f) < 1e-3f);
    CHECK(std::fabs(s.raw[e] - 0.4f) < 1e-6f);
    s.lp.set_muted(true);
    settle(40);
    e = s.heard.size() - 2 * 10;
    CHECK(std::fabs(s.heard[e]) < 1e-3f);
    CHECK(std::fabs(s.raw[e] - 0.4f) < 1e-6f);   // still running in time
}

}  // namespace

int main() {
    test_free_loop();
    test_level_start();
    test_short_pass();
    test_overdub_undo();
    test_partial_layer();
    test_grid_loop();
    test_layers_full();
    test_monitor();
    test_level_mute();
    return finish("test_input_looper");
}
