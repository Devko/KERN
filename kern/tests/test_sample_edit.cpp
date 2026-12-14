// Sample editing (core/sample_edit.hpp, docs/concept/32-sample-edit.md): the operations on float
// buffers, the chop and BPM finders, the WAV a result is written as.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "core/sample_edit.hpp"
#include "core/sample_zones.hpp"
#include "core/wav.hpp"
#include "engine_check.hpp"

using namespace kern;
using namespace kern::test;

namespace {

constexpr int kRate = 44100;

struct Buf {
    std::vector<float> v;
    int ch = 1;
    uint32_t frames() const { return uint32_t(v.size() / size_t(ch)); }
    SampleData data() const {
        SampleData d;
        d.data = v.data();
        d.frames = frames();
        d.channels = ch;
        d.rate = kRate;
        return d;
    }
};

// A kick on every beat (60 Hz burst, 80 ms) and a hat between the beats (noise, 15 ms), `beats`
// beats at `bpm`, starting at `lead` seconds.
Buf pulse(double bpm, int beats, double lead = 0.0, bool hats = true) {
    Buf b;
    const double beat = 60.0 / bpm;
    b.v.assign(size_t((lead + beats * beat) * kRate) + 1, 0.0f);
    unsigned seed = 12345;
    for (int k = 0; k < beats; k++) {
        const size_t at = size_t((lead + k * beat) * kRate);
        for (int i = 0; i < kRate / 12 && at + size_t(i) < b.v.size(); i++)
            b.v[at + size_t(i)] += 0.8f * std::exp(-float(i) / 1500.0f) * std::sin(6.2831853f * 60.0f * float(i) / kRate);
        if (!hats) continue;
        const size_t h = at + size_t(beat * kRate * 0.5);
        for (int i = 0; i < kRate / 60 && h + size_t(i) < b.v.size(); i++) {
            seed = seed * 1664525u + 1013904223u;
            b.v[h + size_t(i)] += 0.25f * std::exp(-float(i) / 200.0f) * (float(seed >> 8) / 8388608.0f - 1.0f);
        }
    }
    return b;
}

void test_wav() {
    const float d[8] = {0.1f, -0.2f, 0.3f, -0.4f, 0.5f, -0.6f, 0.7f, -0.8f};   // 4 stereo frames
    const uint32_t cues[2] = {1, 3};
    const size_t n = wav_build_float(d, 4, 2, 48000, 61, cues, 2, nullptr);
    std::vector<uint8_t> out(n);
    CHECK(wav_build_float(d, 4, 2, 48000, 61, cues, 2, out.data()) == n);
    WavInfo w;
    CHECK(wav_parse(out.data(), n, w));
    CHECK(w.channels == 2 && w.rate == 48000 && w.bits == 32 && w.is_float && w.frames == 4);
    CHECK(w.root_note == 61 && w.ncues == 2 && w.cues[0] == 1 && w.cues[1] == 3);
    float back[8];
    wav_decode(out.data(), w, back);
    for (int i = 0; i < 8; i++) CHECK(back[i] == d[i]);
    // No root, no cues: neither chunk.
    const size_t m = wav_build_float(d, 4, 2, 48000, -1, nullptr, 0, nullptr);
    CHECK(m == n - (8 + 36) - (8 + 4 + 48));
    std::vector<uint8_t> o2(m);
    wav_build_float(d, 4, 2, 48000, -1, nullptr, 0, o2.data());
    CHECK(wav_parse(o2.data(), m, w) && w.root_note == -1 && w.ncues == 0);
}

void test_render() {
    Buf b;
    b.v = {0.0f, 0.25f, 0.5f, -0.5f, 0.125f, 0.0f, -0.25f, 0.1f};
    SampleData s = b.data();
    std::vector<float> out(8);
    SampleEditSpec sp;
    // Trim.
    sp.op = SampleEditOp::Trim;
    sp.start = 2;
    sp.end = 5;
    CHECK(sample_edit_render(s, sp, out.data()) == 3 && out[0] == 0.5f && out[2] == 0.125f);
    sp.start = 5;
    sp.end = 5;
    sp.end = 3;
    CHECK(sample_edit_render(s, sp, out.data()) == 0);   // an empty region
    // Normalise to -0.3 dB, and to 0 dB.
    sp = SampleEditSpec{};
    sp.op = SampleEditOp::Normalise;
    sp.amount = 1;
    CHECK(sample_edit_render(s, sp, out.data()) == 8);
    CHECK(std::fabs(sample_peak(out.data(), 0, 8, 1) - std::pow(10.0f, -0.3f / 20.0f)) < 1e-5f);
    sp.amount = 0;
    sample_edit_render(s, sp, out.data());
    CHECK(std::fabs(sample_peak(out.data(), 0, 8, 1) - 1.0f) < 1e-6f && out[3] < 0.0f);   // sign kept
    // Silence stays silence.
    Buf z;
    z.v.assign(16, 0.0f);
    SampleData zs = z.data();
    std::vector<float> zo(16, 1.0f);
    CHECK(sample_edit_render(zs, sp, zo.data()) == 16 && sample_peak(zo.data(), 0, 16, 1) == 0.0f);
    // Reverse, stereo.
    Buf st;
    st.ch = 2;
    st.v = {1, 10, 2, 20, 3, 30};
    SampleData ss = st.data();
    sp = SampleEditSpec{};
    sp.op = SampleEditOp::Reverse;
    std::vector<float> so(6);
    CHECK(sample_edit_render(ss, sp, so.data()) == 3);
    CHECK(so[0] == 3 && so[1] == 30 && so[2] == 2 && so[4] == 1 && so[5] == 10);
    // Fades: 100 ms of ones, a 10 ms fade in and a 50 ms fade out.
    Buf one;
    one.v.assign(kRate / 10, 1.0f);
    SampleData os = one.data();
    std::vector<float> fo(one.v.size());
    sp = SampleEditSpec{};
    sp.op = SampleEditOp::FadeIn;
    sp.amount = 2;   // 10 ms
    sample_edit_render(os, sp, fo.data());
    CHECK(fo[0] == 0.0f && fo[100] > 0.0f && fo[100] < 1.0f && fo[441] > 0.99f && fo[2000] == 1.0f);
    for (size_t i = 1; i < 441; i++) CHECK(fo[i] >= fo[i - 1]);   // rises
    sp.op = SampleEditOp::FadeOut;
    sp.amount = 4;   // 50 ms
    sample_edit_render(os, sp, fo.data());
    CHECK(fo[0] == 1.0f && fo[fo.size() - 1] == 0.0f && fo[fo.size() - 1000] < 1.0f && fo[1000] == 1.0f);
    // A fade longer than the sample is the sample's length.
    Buf tiny;
    tiny.v.assign(100, 1.0f);
    SampleData ts = tiny.data();
    std::vector<float> to(100);
    sp.amount = 8;   // 1 s
    CHECK(sample_edit_render(ts, sp, to.data()) == 100 && to[99] == 0.0f);
}

void test_cues() {
    Buf b;
    b.v.assign(1000, 0.1f);
    SampleData s = b.data();
    s.ncues = 3;
    s.cues[0] = 100; s.cues[1] = 400; s.cues[2] = 900;
    uint32_t out[8];
    SampleEditSpec sp;
    sp.op = SampleEditOp::Trim;
    sp.start = 100;
    sp.end = 500;
    int n = sample_edit_cues(s, sp, out, 8);
    CHECK(n == 1 && out[0] == 300);   // the cue at the region's start is no slice point; 900 is outside
    sp = SampleEditSpec{};
    sp.op = SampleEditOp::Reverse;
    n = sample_edit_cues(s, sp, out, 8);
    CHECK(n == 3 && out[0] == 100 && out[1] == 600 && out[2] == 900);   // 1000 - 900, 1000 - 400, 1000 - 100
    s.cues_found = true;   // onsets AUTO found are not carried
    CHECK(sample_edit_cues(s, sp, out, 8) == 0);
}

void test_chop() {
    const Buf b = pulse(120.0, 8, 0.0, false);   // eight kicks, half a second apart
    SampleData s = b.data();
    uint32_t cues[64];
    int n = sample_chop(s, ChopMode::Transient, 2, 0.0f, cues, 64);
    CHECK(n == 7);   // the first kick starts the file: no point at 0
    for (int i = 0; i < n && i < 7; i++) CHECK(std::abs(int(cues[i]) - (i + 1) * kRate / 2) < 600);
    // Equal.
    n = sample_chop(s, ChopMode::Equal, 2, 0.0f, cues, 64);   // 8
    CHECK(n == 7 && cues[0] == s.frames / 8);
    n = sample_chop(s, ChopMode::Equal, 8, 0.0f, cues, 64);   // 64
    CHECK(n == 63);
    // Beats: 1/4 at 120 BPM is half a second, 1/8 a quarter.
    n = sample_chop(s, ChopMode::Beats, 2, 120.0f, cues, 64);
    CHECK(n == 7 && std::abs(int(cues[0]) - kRate / 2) <= 1 && std::abs(int(cues[6]) - 7 * kRate / 2) <= 1);
    n = sample_chop(s, ChopMode::Beats, 3, 120.0f, cues, 64);
    CHECK(n == 15 && std::abs(int(cues[0]) - kRate / 4) <= 1);
    CHECK(sample_chop(s, ChopMode::Beats, 3, 0.0f, cues, 64) == 0);   // no tempo
    // A lead-in of silence: the grid starts at the first kick when it is close to the start.
    const Buf late = pulse(120.0, 8, 0.1, false);
    SampleData ls = late.data();
    n = sample_chop(ls, ChopMode::Beats, 2, 120.0f, cues, 64);
    CHECK(n >= 7 && std::abs(int(cues[0]) - kRate / 10) < 600);
    // Threshold: a quiet hat between the kicks is only a point when the threshold reaches it.
    const Buf h = pulse(120.0, 8, 0.0, true);
    SampleData hs = h.data();
    const int strict = sample_chop(hs, ChopMode::Threshold, 0, 0.0f, cues, 64);   // 6 dB under the peak
    const int loose = sample_chop(hs, ChopMode::Threshold, 5, 0.0f, cues, 64);    // 36 dB
    CHECK(strict >= 6 && strict <= 8);
    CHECK(loose > strict);
    // Never more than asked, sorted, none at 0.
    n = sample_chop(hs, ChopMode::Threshold, 7, 0.0f, cues, 5);
    CHECK(n <= 5);
    for (int i = 0; i < n; i++) CHECK(cues[i] > 0 && (i == 0 || cues[i] > cues[i - 1]));
    // Silence finds nothing.
    Buf z;
    z.v.assign(kRate, 0.0f);
    SampleData zs = z.data();
    CHECK(sample_chop(zs, ChopMode::Threshold, 3, 0.0f, cues, 64) == 0);
    CHECK(sample_chop(zs, ChopMode::Transient, 2, 0.0f, cues, 64) == 0);
}

void test_bpm() {
    for (double bpm : {90.0, 100.0, 124.0, 128.0, 140.0, 150.0}) {
        // 24 beats plus a part of a beat, so no whole-beat length helps it.
        const Buf b = pulse(bpm, 24, 0.07, true);
        SampleData s = b.data();
        float found = 0.0f, conf = 0.0f;
        const bool ok = sample_detect_bpm(s, found, conf);
        CHECK(ok);
        if (!ok || std::fabs(found - float(bpm)) > bpm * 0.01) {
            std::fprintf(stderr, "bpm %.1f: found %.2f (conf %.2f)\n", bpm, double(found), double(conf));
            CHECK(false);
        }
        CHECK(conf > 0.1f);
    }
    // A loop of exactly two bars snaps to its length: 128 BPM, 8 beats.
    {
        const Buf b = pulse(128.0, 8, 0.0, true);
        SampleData s = b.data();
        s.frames = uint32_t(std::lround(8.0 * 60.0 / 128.0 * kRate));
        float found = 0.0f, conf = 0.0f;
        CHECK(sample_detect_bpm(s, found, conf) && std::fabs(found - 128.0f) < 0.1f);
    }
    // Four kicks a bar, no hats: still a pulse.
    {
        const Buf b = pulse(110.0, 32, 0.0, false);
        SampleData s = b.data();
        float found = 0.0f, conf = 0.0f;
        CHECK(sample_detect_bpm(s, found, conf) && std::fabs(found - 110.0f) < 1.5f);
    }
    // Too short, silent, and noise with no pulse: no tempo.
    float found = 1.0f, conf = 1.0f;
    Buf sh;
    sh.v.assign(kRate, 0.5f);
    SampleData ss = sh.data();
    CHECK(!sample_detect_bpm(ss, found, conf) && found == 0.0f && conf == 0.0f);
    Buf z;
    z.v.assign(kRate * 6, 0.0f);
    SampleData zs = z.data();
    CHECK(!sample_detect_bpm(zs, found, conf));
    Buf nz;
    unsigned seed = 7;
    for (int i = 0; i < kRate * 6; i++) {
        seed = seed * 1664525u + 1013904223u;
        nz.v.push_back(0.3f * (float(seed >> 8) / 8388608.0f - 1.0f));
    }
    SampleData ns = nz.data();
    CHECK(!sample_detect_bpm(ns, found, conf));
}

void test_text() {
    char t[16];
    sample_edit_amount_text(SampleEditOp::FadeIn, ChopMode::Equal, 2, t, sizeof t);
    CHECK(std::string(t) == "10ms");
    sample_edit_amount_text(SampleEditOp::FadeOut, ChopMode::Equal, 8, t, sizeof t);
    CHECK(std::string(t) == "1s");
    sample_edit_amount_text(SampleEditOp::Normalise, ChopMode::Equal, 1, t, sizeof t);
    CHECK(std::string(t) == "-0.3dB");
    sample_edit_amount_text(SampleEditOp::Chop, ChopMode::Beats, 5, t, sizeof t);
    CHECK(std::string(t) == "1/32");
    sample_edit_amount_text(SampleEditOp::Chop, ChopMode::Threshold, 3, t, sizeof t);
    CHECK(std::string(t) == "-24dB");
    sample_edit_amount_text(SampleEditOp::Reverse, ChopMode::Equal, 0, t, sizeof t);
    CHECK(std::string(t) == "-" && sample_edit_amount_steps(SampleEditOp::Reverse, ChopMode::Equal) == 0);
    for (int op = 0; op < kSampleEditOps; op++)
        for (int m = 0; m < kChopModes; m++) {
            const int n = sample_edit_amount_steps(SampleEditOp(op), ChopMode(m));
            const int d = sample_edit_amount_default(SampleEditOp(op), ChopMode(m));
            CHECK(n == 0 ? d == 0 : (d >= 0 && d < n));
            for (int k = 0; k < n; k++) {
                sample_edit_amount_text(SampleEditOp(op), ChopMode(m), k, t, sizeof t);
                CHECK(t[0] != 0 && std::strlen(t) <= 9);
            }
        }
}

}  // namespace

int main() {
    test_wav();
    test_render();
    test_cues();
    test_chop();
    test_bpm();
    test_text();
    std::printf("test_sample_edit: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
