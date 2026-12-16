// Synthetic sources. Compare event offsets to actually splitting a render at the note.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include "machines/sampler.hpp"

using namespace kern;

namespace {
int checks = 0, failed = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failed; std::fprintf(stderr, "%d: %s\n", __LINE__, #x); } } while (0)

struct Rig {
    float data[32768]{};
    SampleData source{}, other{}, parent{};
    SampleKit kit{};
    SampleTable table;
    KeyPerformance perf{};
    mach::Sampler sampler;

    Rig() {
        source.data = data;
        source.frames = 32768;
        source.rate = 44100;
        other = source;
        parent = source;
        parent.kit = &kit;
        table.slot[1].store(&parent);
        SampleMap map{};
        map.nzones = 1;
        map.zones[0] = kZoneDefault;
        map.zones[0].slot = 1;
        sampler.init(44100.f);
        sampler.set_table(&table);
        sampler.set_map(map);
    }

    void hit(int note, int frame = 0) {
        mach::Trig t{};
        t.note = note;
        t.frame = frame;
        t.velocity = 127;
        t.held = true;
        sampler.trigger(t);
    }
};

struct Take { float l[192]{}, r[192]{}; };

Take strike(int offset, bool split, bool stereo, int layers, bool glide) {
    Rig r;
    for (int i = 0; i < 32768; ++i) r.data[i] = .2f + .1f * std::sin(i * .05f);
    r.kit.keygroup = true;
    for (int n : {60, 61}) {
        auto& pad = r.kit.notes[n];
        pad.count = n == 60 ? 1 : layers;
        for (int j = 0; j < pad.count; ++j) {
            auto& layer = pad.layers[j];
            layer = {j ? &r.other : &r.source, 1, 127, float(n-60), 1.f / pad.count, j ? .8f : 0.f};
            layer.env.attack = .4f;
        }
    }
    r.perf.mode = 2;
    r.perf.glide = glide ? 40 : 0;
    r.sampler.key_performance(&r.perf);
    r.hit(60);
    float lead[384]{};
    r.sampler.render_add(lead, 384);
    Take out;
    auto play = [&](int start, int count) {
        if (stereo) r.sampler.render_add_stereo(out.l + start, out.r + start, count);
        else r.sampler.render_add(out.l + start, count);
    };
    if (split && offset) play(0, offset);
    r.hit(61, split ? 0 : offset);
    const int first = split ? offset : 0;
    play(first, 64 - first);
    r.sampler.release(60);
    play(64, 128);
    CHECK(r.sampler.budget_voices() == layers);
    return out;
}

void timing() {
    for (bool stereo : {false, true}) for (int layers : {1, 2}) for (int offset : {0, 1, 32, 63}) {
        const auto ref = strike(offset, true, stereo, layers, stereo);
        const auto got = strike(offset, false, stereo, layers, stereo);
        float error = 0;
        for (int i = 0; i < 192; ++i)
            error = std::max({error, std::abs(got.l[i] - ref.l[i]), std::abs(got.r[i] - ref.r[i])});
        CHECK(error < 1.e-5f && got.l[176] > .05f);
    }

    // Two queued strikes across a block boundary. Releasing the replaced keys
    // must not silence the last one. The attack continues through both links.
    Rig r;
    std::fill_n(r.data, 32768, .25f);
    r.kit.keygroup = true;
    for (int n : {60, 61, 62}) {
        auto& pad = r.kit.notes[n];
        pad.count = 1;
        pad.layers[0] = {&r.source, 1, 127, float(n-60), 1.f, 0.f};
        pad.layers[0].env.attack = .4f;
    }
    r.perf.mode = 2;
    r.sampler.key_performance(&r.perf);
    r.hit(60);
    r.hit(61, 30);
    r.hit(62, 64);
    float data[256]{};
    r.sampler.render_add(data, 64);
    r.sampler.render_add(data + 64, 64);
    r.sampler.release(60);
    r.sampler.release(61);
    r.sampler.render_add(data + 128, 128);
    CHECK(r.sampler.sounding_voices() == 1);
    CHECK(std::abs(data[255] - .25f * 256 / (.0005f * 44100 * std::exp2(4.8f))) < 1.e-5f);
    r.hit(61, 20);
    r.sampler.kill_all();
    r.sampler.render_add(data, 64);
    CHECK(!r.sampler.active());
}

// Four layers on each note of a five-note step were capable of filling every
// voice before the last mono note got through. Its negative polarity identifies it.
void dense_mono() {
    Rig r;
    std::fill_n(r.data, 16384, .25f);
    std::fill_n(r.data + 16384, 16384, -.25f);
    r.source.frames = r.other.frames = 16384;
    r.other.data = r.data + 16384;
    r.kit.keygroup = true;
    for (int n = 60; n <= 65; ++n) {
        auto& pad = r.kit.notes[n];
        pad.count = 4;
        for (auto& layer : pad.layers)
            layer = {n == 65 ? &r.other : &r.source, 1, 127, 0.f, .25f, 0.f};
    }
    r.sampler.key_performance(&r.perf);
    for (int mode : {1, 2}) for (int spacing : {0, 7}) {
        r.sampler.kill_all();
        r.perf.mode = mode;
        r.hit(60);
        float lead[64]{}, out[256]{};
        r.sampler.render_add(lead, 64);
        for (int i = 0; i < 5; ++i) r.hit(61 + i, 16 + spacing*i);
        r.hit(66, 16 + spacing*4); // no mapping, so keep the last valid note
        CHECK(r.sampler.budget_voices() <= mach::Sampler::kVoices);
        r.sampler.render_add(out, 64);
        r.sampler.release(61);
        r.sampler.render_add(out + 64, 192);
        CHECK(std::abs(out[15] - .25f) < 1.e-6f);
        CHECK(std::abs(out[255] + .25f) < 1.e-6f && r.sampler.sounding_voices() == 4);
    }
    r.sampler.kill_all();
    r.hit(65, 16);
    SampleUse use{};
    r.sampler.add_use(use);
    CHECK(use.has(1));
    r.sampler.release_all();
    float silence[64]{};
    r.sampler.render_add(silence, 64);
    CHECK(!r.sampler.active() && silence[63] == 0.f);
    // Bank reused before the onset: a queued strike cannot sound a new program.
    r.hit(65, 16);
    ++r.parent.serial;
    r.sampler.render_add(silence, 64);
    CHECK(!r.sampler.active() && silence[63] == 0.f);
    // Deliberately submit offsets out of order, covering the whole block.
    for (int i = 63; i >= 1; --i) r.hit(i == 63 ? 65 : 60, i);
    float dense[256]{};
    r.sampler.render_add(dense, 64);
    r.sampler.render_add(dense + 64, 192);
    CHECK(std::abs(dense[255] + .25f) < 1.e-6f && r.sampler.sounding_voices() == 4);
}

// Output peak inferred from the RMS of a long sine after the initial filter boundary.
float tone(int rate, int note, float hz) {
    Rig r;
    r.table.slot[1].store(&r.source);
    r.source.rate = rate;
    for (int i = 0; i < 32768; ++i)
        r.data[i] = .5f * float(std::sin(6.283185307179586 * i * hz / rate));
    r.hit(note);
    float y[4160]{};
    r.sampler.render_add(y, 4160);
    double sum = 0.;
    for (int i = 64; i < 4160; ++i) sum += double(y[i]) * y[i];
    return float(std::sqrt(sum * 2. / 4096.));
}

void spectrum() {
    for (int rate : {44100, 48000}) for (int note : {67, 72, 84}) {
        const float pass = tone(rate, note, 2000);
        const float folded = tone(rate, note, note == 84 ? 12000 : note == 72 ? 16000 : 20000);
        std::printf("rate %d note %d pass %.5f folded %.5f\n", rate, note, pass, folded);
        CHECK(pass > .45f && pass < .52f);
        CHECK(folded < .025f);
    }
    Rig r;
    r.table.slot[1].store(&r.source);
    r.data[0] = 1.f;
    r.data[1] = -.7f;
    r.hit(60);
    float y[32]{};
    r.sampler.render_add(y, 32);
    CHECK(std::equal(y, y + 32, r.data));

    // The entire input can be shorter than a kernel. Clamp each channel separately.
    r.sampler.kill_all();
    r.source.channels = 2;
    r.source.frames = 4;
    for (int i = 0; i < 4; ++i) {
        r.data[2*i] = .25f;
        r.data[2*i+1] = -.5f;
    }
    float l[4]{}, rr[4]{};
    r.hit(72);
    r.sampler.render_add_stereo(l, rr, 4);
    CHECK(std::abs(l[1] - .25f) < 1.e-6f && std::abs(rr[1] + .5f) < 1.e-6f);
    CHECK(!r.sampler.active() && l[2] == 0.f && rr[2] == 0.f);
}

// Optional local throughput comparison. No time-based pass/fail in the test suite.
void bench(int note) {
    Rig r;
    r.table.slot[1].store(&r.source);
    r.source.channels = 2;
    r.source.frames /= 2;
    for (int i = 0; i < 32768; ++i) r.data[i] = std::sin(.1f * i);
    float l[64]{}, rr[64]{};
    auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 2000; ++i) {
        r.hit(note);
        for (int j = 0; j < 60; ++j) r.sampler.render_add_stereo(l, rr, 64);
        r.sampler.kill_all();
    }
    const double ns = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() * 1.e9;
    std::printf("stereo note %d %.2f ns/frame, sum %.2f\n", note, ns / (2000*60*64), l[0] + rr[0]);
}
void bench_glide() {
    Rig r;
    r.kit.keygroup = true;
    r.perf.mode = 2;
    r.perf.glide = 24;
    r.sampler.key_performance(&r.perf);
    r.source.channels = 2;
    r.source.frames /= 2;
    r.source.has_loop = true;
    r.source.loop_start = 1000;
    r.source.loop_end = 15000;
    for (int i = 0; i < 32768; ++i) r.data[i] = std::sin(.1f * i);
    for (int n : {60, 84}) {
        auto& pad = r.kit.notes[n];
        pad.count = 1;
        pad.layers[0] = {&r.source, 1, 127, float(n-60), 1.f, 0.f};
    }
    float l[64]{}, rr[64]{};
    auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 120000; ++i) {
        // Two octaves every eight blocks, while the previous glide is still in flight.
        if (!(i % 8)) r.hit(i & 8 ? 84 : 60, 31);
        r.sampler.render_add_stereo(l, rr, 64);
    }
    const double ns = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() * 1.e9;
    std::printf("stereo rapid glide %.2f ns/frame, sum %.2f\n", ns / (120000*64), l[0] + rr[0]);
}
}  // namespace

int main(int argc, char**) {
    timing();
    dense_mono();
    spectrum();
    if (argc > 1) for (int note : {60, 67, 72}) bench(note);
    if (argc > 1) bench_glide();
    std::printf("test_sampler_pitch: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
