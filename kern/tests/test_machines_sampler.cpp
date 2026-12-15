// SAMPLER (docs/concept/15-sampler.md SP1-SP4): WAV files as KERN reads them (core/wav), slices and
// zones (core/sample_data.hpp), the sample bank's publish and free (engine/samples), the machine's
// modes, plays, envelope and voices (machines/sampler), and the machine on an engine track.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <vector>

#include "core/machines.hpp"
#include "core/params.hpp"
#include "core/project_samples.hpp"
#include "core/sample_data.hpp"
#include "core/wav.hpp"
#include "engine/machine_bank.hpp"
#include "engine/samples.hpp"
#include "engine_check.hpp"
#include "machines/sampler.hpp"

// The audio path never allocates (as test_engine_noalloc): any operator new while g_forbid is set
// is counted.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif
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

// --- a WAV writer for the tests ---------------------------------------------------------------
struct Wav {
    std::vector<uint8_t> b;
    void u8(uint8_t v) { b.push_back(v); }
    void u16(uint32_t v) { u8(uint8_t(v)); u8(uint8_t(v >> 8)); }
    void u32(uint32_t v) { u16(v & 0xFFFF); u16(v >> 16); }
    void id(const char* s) { for (int i = 0; i < 4; i++) u8(uint8_t(s[i])); }
    size_t open(const char* s) { id(s); u32(0); return b.size(); }
    void close(size_t at) {
        const uint32_t len = uint32_t(b.size() - at);
        for (int i = 0; i < 4; i++) b[at - 4 + i] = uint8_t(len >> (8 * i));
        if (len & 1u) u8(0);
    }
};

struct WavSpec {
    int channels = 1, rate = 44100, bits = 16, format = 1;   // 1 PCM, 3 float, 0xFFFE extensible
    int root = -1;
    int loop_start = -1, loop_end = -1;
    std::vector<uint32_t> cues;
    bool junk = false;   // an odd-length chunk before the data
};

// frames x channels values in -1..1 as the spec's format.
std::vector<uint8_t> make_wav(const WavSpec& s, const std::vector<float>& v) {
    Wav w;
    w.id("RIFF");
    w.u32(0);
    w.id("WAVE");
    size_t c = w.open("fmt ");
    const int block = s.bits / 8 * s.channels;
    w.u16(uint32_t(s.format));
    w.u16(uint32_t(s.channels));
    w.u32(uint32_t(s.rate));
    w.u32(uint32_t(s.rate * block));
    w.u16(uint32_t(block));
    w.u16(uint32_t(s.bits));
    if (s.format == 0xFFFE) {
        w.u16(22);
        w.u16(uint32_t(s.bits));
        w.u32(s.channels == 2 ? 3 : 4);
        w.u16(1);   // subformat: PCM
        for (int i = 0; i < 14; i++) w.u8(0);
    }
    w.close(c);
    if (s.junk) {
        c = w.open("LIST");
        w.u8(1); w.u8(2); w.u8(3);   // odd: padded
        w.close(c);
    }
    if (s.root >= 0) {
        c = w.open("smpl");
        for (int i = 0; i < 3; i++) w.u32(0);
        w.u32(uint32_t(s.root));
        for (int i = 0; i < 3; i++) w.u32(0);
        w.u32(s.loop_start >= 0 ? 1 : 0);
        w.u32(0);
        if (s.loop_start >= 0) {
            w.u32(0); w.u32(0);
            w.u32(uint32_t(s.loop_start)); w.u32(uint32_t(s.loop_end));
            w.u32(0); w.u32(0);
        }
        w.close(c);
    }
    if (!s.cues.empty()) {
        c = w.open("cue ");
        w.u32(uint32_t(s.cues.size()));
        for (size_t i = 0; i < s.cues.size(); i++) {
            w.u32(uint32_t(i)); w.u32(s.cues[i]); w.id("data"); w.u32(0); w.u32(0); w.u32(s.cues[i]);
        }
        w.close(c);
    }
    c = w.open("data");
    for (float x : v) {
        if (s.format == 3) {
            uint32_t u;
            std::memcpy(&u, &x, 4);
            w.u32(u);
        } else if (s.bits == 8) {
            w.u8(uint8_t(int(std::lround(x * 127.0f)) + 128));
        } else if (s.bits == 16) {
            w.u16(uint32_t(uint16_t(int16_t(std::lround(x * 32767.0f)))));
        } else if (s.bits == 24) {
            const int32_t i = int32_t(std::lround(x * 8388607.0f));
            w.u8(uint8_t(i)); w.u8(uint8_t(i >> 8)); w.u8(uint8_t(i >> 16));
        } else {
            w.u32(uint32_t(int32_t(std::lround(double(x) * 2147483647.0))));
        }
    }
    w.close(c);
    const uint32_t riff = uint32_t(w.b.size() - 8);
    for (int i = 0; i < 4; i++) w.b[4 + i] = uint8_t(riff >> (8 * i));
    return w.b;
}

bool near(float a, float b, float tol) { return std::fabs(a - b) <= tol; }

// --- SP1: core/wav ----------------------------------------------------------------------------
void test_wav() {
    std::vector<float> ramp;
    for (int i = 0; i < 100; i++) ramp.push_back(float(i - 50) / 64.0f);
    for (int bits : {8, 16, 24, 32}) {
        WavSpec s;
        s.bits = bits;
        s.junk = bits == 16;
        const std::vector<uint8_t> f = make_wav(s, ramp);
        WavInfo w;
        CHECK(wav_parse(f.data(), f.size(), w));
        CHECK(w.channels == 1 && w.rate == 44100 && w.bits == bits && !w.is_float && w.frames == 100);
        CHECK(w.root_note == -1 && !w.has_loop && w.ncues == 0);
        std::vector<float> out(100);
        wav_decode(f.data(), w, out.data());
        const float tol = bits == 8 ? 0.01f : 1e-4f;
        bool ok = true;
        for (int i = 0; i < 100; i++) ok = ok && near(out[size_t(i)], ramp[size_t(i)], tol);
        CHECK(ok);
    }
    {   // float, stereo, extensible
        std::vector<float> st;
        for (int i = 0; i < 50; i++) { st.push_back(0.25f); st.push_back(-0.5f); }
        st[10] = std::nanf("");
        st[11] = 100.0f;
        WavSpec s;
        s.channels = 2; s.bits = 32; s.format = 3; s.rate = 48000;
        std::vector<uint8_t> f = make_wav(s, st);
        WavInfo w;
        CHECK(wav_parse(f.data(), f.size(), w));
        CHECK(w.is_float && w.channels == 2 && w.frames == 50 && w.rate == 48000);
        std::vector<float> out(100);
        wav_decode(f.data(), w, out.data());
        CHECK(out[0] == 0.25f && out[1] == -0.5f && out[10] == 0.0f && out[11] == 4.0f);
        WavSpec x;
        x.channels = 2; x.bits = 24; x.format = 0xFFFE;
        f = make_wav(x, st);
        CHECK(wav_parse(f.data(), f.size(), w) && w.bits == 24 && w.channels == 2 && !w.is_float && w.frames == 50);
    }
    {   // smpl and cue
        WavSpec s;
        s.root = 48; s.loop_start = 20; s.loop_end = 79;
        s.cues = {60, 10, 60, 500, 30};   // unsorted, a duplicate, one past the end
        const std::vector<uint8_t> f = make_wav(s, ramp);
        WavInfo w;
        CHECK(wav_parse(f.data(), f.size(), w));
        CHECK(w.root_note == 48 && w.has_loop && w.loop_start == 20 && w.loop_end == 79);
        CHECK(w.ncues == 3 && w.cues[0] == 10 && w.cues[1] == 30 && w.cues[2] == 60);
        WavSpec bad = s;
        bad.loop_end = 100;   // past the last frame: no loop
        const std::vector<uint8_t> g = make_wav(bad, ramp);
        CHECK(wav_parse(g.data(), g.size(), w) && !w.has_loop && w.root_note == 48);
    }
    {   // refused, and a cut file
        WavInfo w;
        WavSpec s;
        std::vector<uint8_t> f = make_wav(s, ramp);
        CHECK(!wav_parse(f.data(), 11, w));
        std::vector<uint8_t> g = f;
        g[0] = 'X';
        CHECK(!wav_parse(g.data(), g.size(), w));
        g = f;
        g[20] = 2;   // ADPCM
        CHECK(!wav_parse(g.data(), g.size(), w));
        WavSpec three = s;
        three.channels = 3;
        std::vector<float> v3(300, 0.0f);
        g = make_wav(three, v3);
        CHECK(!wav_parse(g.data(), g.size(), w));
        g = f;
        g[32] = 3;   // block align no longer channels x bytes
        CHECK(!wav_parse(g.data(), g.size(), w));
        CHECK(wav_parse(f.data(), f.size() - 3, w) && w.frames == 98);   // 197 bytes of data: 98 frames
        CHECK(!wav_parse(nullptr, 0, w));
    }
}

// --- slices and zones -------------------------------------------------------------------------
void test_slices() {
    SampleData s;
    s.frames = 1000;
    uint32_t a = 0, b = 0;
    CHECK(sample_slice_count(s, 0) == 16 && sample_slice_count(s, 4) == 4);
    CHECK(sample_slice(s, 4, 0, a, b) && a == 0 && b == 250);
    CHECK(sample_slice(s, 4, 3, a, b) && a == 750 && b == 1000);
    CHECK(!sample_slice(s, 4, 4, a, b) && !sample_slice(s, 4, -1, a, b));
    s.ncues = 3;
    s.cues[0] = 100; s.cues[1] = 400; s.cues[2] = 900;
    CHECK(sample_slice_count(s, 0) == 4);   // the lead before the first cue counts
    CHECK(sample_slice(s, 0, 0, a, b) && a == 0 && b == 100);
    CHECK(sample_slice(s, 0, 1, a, b) && a == 100 && b == 400);
    CHECK(sample_slice(s, 0, 3, a, b) && a == 900 && b == 1000);
    CHECK(!sample_slice(s, 0, 4, a, b));
    CHECK(sample_slice(s, 8, 1, a, b) && a == 125 && b == 250);   // a grid ignores the cues
    s.cues[0] = 0;
    CHECK(sample_slice_count(s, 0) == 3 && sample_slice(s, 0, 0, a, b) && a == 0 && b == 400);

    SampleMap m{};
    m.nzones = 3;
    m.zones[0] = SampleZone{0, 48, 0, 59, 1, 127, 0, {}};
    m.zones[1] = SampleZone{1, 72, 60, 127, 1, 99, 0, {}};
    m.zones[2] = SampleZone{2, 72, 60, 127, 100, 127, 0, {}};
    CHECK(sample_zone_for(m, 40, 100) == 0 && sample_zone_for(m, 64, 50) == 1 && sample_zone_for(m, 64, 120) == 2);
    m.nzones = 1;
    CHECK(sample_zone_for(m, 64, 50) == -1);
}

// --- SP2: the bank ----------------------------------------------------------------------------
void test_store() {
    std::vector<float> v(1000, 0.5f);
    const std::vector<uint8_t> f = make_wav(WavSpec{}, v);
    SampleStore* st = new SampleStore;
    CHECK(st->load_memory(3, f.data(), f.size(), "Drums/kick.wav") == SampleLoad::Ok);
    const SampleData* d = st->table().get(3);
    CHECK(d != nullptr && d->frames == 1000 && d->channels == 1 && near(d->data[5], 0.5f, 1e-4f));
    CHECK(st->find("Drums/kick.wav") == 3 && st->find("nope.wav") == -1);
    CHECK(st->bytes() == 4000);
    CHECK(st->free_slot() == 0);
    CHECK(st->load_memory(4, f.data(), 20, "x") == SampleLoad::NotWav && st->table().get(4) == nullptr);
    CHECK(st->load_memory(kSampleSlots, f.data(), f.size(), "x") == SampleLoad::NoSlot);
    std::vector<float> lng(size_t(8000) * SampleStore::kMaxSeconds + 1, 0.0f);
    WavSpec slow;
    slow.rate = 8000;
    slow.bits = 8;
    const std::vector<uint8_t> lf = make_wav(slow, lng);
    CHECK(st->load_memory(5, lf.data(), lf.size(), "long") == SampleLoad::TooLong);

    // Retire: unpublished at once, freed only once the audio thread has passed two blocks and
    // no voice holds the slot.
    st->retire(3);
    CHECK(st->table().get(3) == nullptr && st->find("Drums/kick.wav") == -1 && st->retired() == 1);
    CHECK(st->collect() == 0 && st->bytes() == 4000);
    SampleUse held;
    held.set(3);
    st->publish_use(held);
    st->publish_use(held);
    st->publish_use(held);
    CHECK(st->collect() == 0);   // a voice still plays it
    SampleUse none;
    st->publish_use(none);
    CHECK(st->collect() == 1 && st->bytes() == 0 && st->retired() == 0);
    // Replacing a slot retires what it held.
    CHECK(st->load_memory(7, f.data(), f.size(), "a") == SampleLoad::Ok);
    CHECK(st->load_memory(7, f.data(), f.size(), "b") == SampleLoad::Ok);
    CHECK(st->retired() == 1 && st->find("a") == -1 && st->find("b") == 7);
    st->publish_use(none);
    st->publish_use(none);
    CHECK(st->collect() == 1 && st->bytes() == 4000);
    // From a file.
    const char* dir = "/tmp";
    char path[256];
    std::snprintf(path, sizeof path, "%s/kern-sampler-test-%d.wav", dir, int(f.size()));
    if (std::FILE* fp = std::fopen(path, "wb")) {
        std::fwrite(f.data(), 1, f.size(), fp);
        std::fclose(fp);
        SampleLoad why;
        const int s = st->acquire(dir, std::strrchr(path, '/') + 1, why);
        CHECK(s == 0 && why == SampleLoad::Ok && st->table().get(0)->frames == 1000);
        CHECK(st->acquire(dir, std::strrchr(path, '/') + 1, why) == s);   // loaded once
        std::remove(path);
    }
    SampleLoad why;
    CHECK(st->acquire(dir, "no-such-file.wav", why) == -1 && why == SampleLoad::NoFile);
    CHECK(sample_load_text(SampleLoad::NotWav)[0] != 0 && sample_load_text(SampleLoad::Ok)[0] == 0);
    delete st;
}

// --- SP3: the machine -------------------------------------------------------------------------
struct Rig {
    SampleStore store;
    mach::Sampler sm;
    mach::TrackParams p{};
    Rig() {
        sm.init(44100.0f);
        sm.set_table(&store.table());
        p.v[0] = 64; p.v[1] = 64; p.v[9] = 127; p.v[11] = 0; p.v[26] = 127; p.v[27] = 0;
        sm.prepare(p);
    }
    void set(int byte, int value) { p.v[byte] = uint8_t(value); sm.prepare(p); }
    void load(int slot, const WavSpec& s, const std::vector<float>& v) {
        const std::vector<uint8_t> f = make_wav(s, v);
        CHECK(store.load_memory(slot, f.data(), f.size(), "t") == SampleLoad::Ok);
    }
    void one_zone(int slot, int root) {
        SampleMap m{};
        m.nzones = 1;
        m.zones[0] = kZoneDefault;
        m.zones[0].slot = uint8_t(slot);
        m.zones[0].root = uint8_t(root);
        sm.set_map(m);
    }
    void note(int n, int vel = 127, uint32_t gate = 0, uint32_t frame = 0, bool held = false) {
        mach::Trig t;
        t.note = uint8_t(n);
        t.velocity = uint8_t(vel);
        t.gate_frames = gate;
        t.frame = frame;
        t.held = held;
        sm.trigger(t);
    }
    // n frames, stereo, in blocks of 64.
    void run(std::vector<float>& l, std::vector<float>& r, int n) {
        l.assign(size_t(n), 0.0f);
        r.assign(size_t(n), 0.0f);
        for (int at = 0; at < n; at += 64) {
            const int k = n - at < 64 ? n - at : 64;
            sm.render_add_stereo(l.data() + at, r.data() + at, k);
        }
    }
};

int mode_byte(int i, int steps) { return (i * 128 + 64) / steps; }

void test_one() {
    Rig g;
    std::vector<float> v;
    for (int i = 0; i < 2000; i++) v.push_back(0.5f * std::sin(float(i) * 0.05f));
    g.load(0, WavSpec{}, v);
    g.one_zone(0, 60);
    std::vector<float> l, r;
    g.note(60, 127, 0, 10);
    CHECK(g.sm.active() && g.sm.budget_voices() == 1);
    g.run(l, r, 2100);
    bool zero_lead = true, exact = true;
    for (int i = 0; i < 10; i++) zero_lead = zero_lead && l[size_t(i)] == 0.0f;
    for (int i = 0; i < 2000; i++) exact = exact && near(l[size_t(10 + i)], v[size_t(i)], 2e-4f) && l[size_t(10 + i)] == r[size_t(10 + i)];
    CHECK(zero_lead);   // starts on its frame
    CHECK(exact);       // at its root, no attack: the sample as it is, mono in the middle
    CHECK(l[2050] == 0.0f && !g.sm.active());
    // An octave up: twice as fast, done in half the time.
    g.note(72);
    g.run(l, r, 1100);
    int last = 0;
    for (int i = 0; i < 1100; i++) if (l[size_t(i)] != 0.0f) last = i;
    CHECK(last > 950 && last < 1001);
    CHECK(near(l[100], v[200], 0.01f));
    // TUNE -12: half speed (byte * 49 / 128 - 24 == -12).
    g.set(0, 33);
    g.note(60);
    g.run(l, r, 4200);
    last = 0;
    for (int i = 0; i < 4200; i++) if (l[size_t(i)] != 0.0f) last = i;
    CHECK(last > 3900 && last < 4001);
    g.set(0, 64);
    // A missing sample is silent.
    g.one_zone(9, 60);
    g.note(60);
    CHECK(!g.sm.active());
    SampleMap empty{};
    g.sm.set_map(empty);
    g.note(60);
    CHECK(!g.sm.active());
}

void test_slice_multi() {
    Rig g;
    std::vector<float> v;
    for (int k = 0; k < 4; k++) for (int i = 0; i < 1000; i++) v.push_back(0.1f * float(k + 1));
    WavSpec s;
    s.cues = {0, 1000, 2000, 3000};
    g.load(0, s, v);
    g.one_zone(0, 60);
    g.set(2, mode_byte(1, 3));   // SLICE
    CHECK(g.sm.mode() == mach::SamplerMode::slice);
    std::vector<float> l, r;
    for (int k = 0; k < 4; k++) {
        g.note(60 + k);
        g.run(l, r, 1100);
        CHECK(near(l[500], 0.1f * float(k + 1), 1e-4f));   // the slice's level, past the 2 ms fade
        CHECK(l[1050] == 0.0f);                              // and only the slice
        if (k == 0) CHECK(near(l[0], 0.1f, 1e-4f));          // the file's start: no fade
        else CHECK(std::fabs(l[0]) < 0.1f * float(k + 1) * 0.1f);   // a cut-in fades
    }
    g.note(64);   // past the last slice: nothing
    CHECK(!g.sm.active());
    g.set(3, mode_byte(1, 10));   // SLICES 2: two halves
    g.note(61);
    g.run(l, r, 2100);
    CHECK(near(l[500], 0.3f, 1e-4f) && near(l[1500], 0.4f, 1e-4f) && l[2050] == 0.0f);
    // START 50 % inside the slice (AUTO again: the cues).
    g.set(3, 0);
    g.set(8, 64);
    g.note(60);
    g.run(l, r, 2100);
    CHECK(near(l[200], 0.1f, 1e-4f) && l[600] == 0.0f && !g.sm.active());
    g.set(8, 0);

    // MULTI: two samples split at C4, a velocity layer above.
    Rig m;
    m.load(0, WavSpec{}, std::vector<float>(1000, 0.2f));
    m.load(1, WavSpec{}, std::vector<float>(1000, 0.4f));
    m.load(2, WavSpec{}, std::vector<float>(1000, 0.6f));
    SampleMap map{};
    map.nzones = 3;
    map.zones[0] = SampleZone{0, 48, 0, 59, 1, 127, 0, {}};
    map.zones[1] = SampleZone{1, 72, 60, 127, 1, 99, 0, {}};
    map.zones[2] = SampleZone{2, 72, 60, 127, 100, 127, 0, {}};
    m.sm.set_map(map);
    m.set(2, mode_byte(2, 3));
    m.note(48);
    m.run(l, r, 200);
    CHECK(near(l[100], 0.2f, 1e-4f));
    m.sm.kill_all();
    m.note(72, 50);
    m.run(l, r, 200);
    CHECK(near(l[100], 0.4f, 1e-4f));
    m.sm.kill_all();
    m.note(72, 110);
    m.run(l, r, 200);
    CHECK(near(l[100], 0.6f, 1e-4f));
    m.sm.kill_all();
    // VEL>LEVEL 100 %: velocity 64 plays at (64/127)^2.
    m.set(11, 127);
    m.note(48, 64);
    m.run(l, r, 200);
    CHECK(near(l[100], 0.2f * (64.0f / 127.0f) * (64.0f / 127.0f), 1e-4f));
}

void test_plays() {
    std::vector<float> v(20000, 0.5f);
    std::vector<float> l, r;
    {   // ONE SHOT plays out past the note's length; GATE ends with it
        Rig g;
        g.load(0, WavSpec{}, v);
        g.one_zone(0, 60);
        g.set(27, 20);   // RELEASE ~15 ms
        g.note(60, 127, 1000);
        g.run(l, r, 10000);
        CHECK(near(l[9000], 0.5f, 1e-4f));
        g.sm.kill_all();
        g.set(10, mode_byte(1, 4));
        CHECK(g.sm.play() == mach::SamplerPlay::gate);
        g.note(60, 127, 1000);
        g.run(l, r, 10000);
        CHECK(near(l[900], 0.5f, 1e-4f) && l[1100] < 0.5f && l[3000] == 0.0f && !g.sm.active());
        // A held note ends on release.
        g.note(60, 127, 0, 0, true);
        g.run(l, r, 500);
        CHECK(near(l[400], 0.5f, 1e-4f));
        g.sm.release(60);
        g.run(l, r, 3000);
        CHECK(l[2500] == 0.0f && !g.sm.active());
    }
    {   // LOOP: holds past the end of the sample while the note lasts; the file's loop when it has one
        Rig g;
        std::vector<float> ramp;
        for (int i = 0; i < 1000; i++) ramp.push_back(float(i) / 1000.0f);
        WavSpec s;
        s.root = 60; s.loop_start = 500; s.loop_end = 999;
        g.load(0, s, ramp);
        SampleMap m{};
        m.nzones = 1;
        m.zones[0] = kZoneDefault;
        m.zones[0].slot = 0;
        m.zones[0].root = kZoneFileRoot;
        g.sm.set_map(m);
        g.set(10, mode_byte(2, 4));
        g.note(60, 127, 5000);
        g.run(l, r, 8000);
        CHECK(l[4000] >= 0.49f && l[4000] <= 1.0f);   // still inside the loop at 4000 frames
        CHECK(near(l[1700], float(500 + (1700 - 1000) % 500) / 1000.0f, 0.01f));
        CHECK(l[7500] == 0.0f && !g.sm.active());
        // A one-shot trig in LOOP: once round the loop, then the release.
        g.set(27, 0);
        g.note(60);
        g.run(l, r, 3000);
        // (The last 250 frames before the loop end cross into the audio before its start: AU-10.)
        CHECK(near(l[700], 0.7f, 0.01f) && l[1100] < l[1000] && l[1500] == 0.0f && !g.sm.active());
    }
    {   // REVERSE: from the end back to the start
        Rig g;
        std::vector<float> ramp;
        for (int i = 0; i < 1000; i++) ramp.push_back(float(i) / 1000.0f);
        g.load(0, WavSpec{}, ramp);
        g.one_zone(0, 60);
        g.set(10, mode_byte(3, 4));
        g.note(60);
        g.run(l, r, 1100);
        CHECK(near(l[100], 0.899f, 1e-3f) && near(l[900], 0.099f, 1e-3f) && l[1050] == 0.0f);
    }
    {   // the envelope: ATTACK ramps, DECAY to SUSTAIN
        Rig g;
        g.load(0, WavSpec{}, v);
        g.one_zone(0, 60);
        g.set(24, 64);   // 0.5 ms x 2^6 = 32 ms
        g.set(25, 30);
        g.set(26, 64);
        g.note(60);
        g.run(l, r, 12000);
        CHECK(l[200] < 0.1f && l[200] > 0.0f);
        CHECK(near(l[11000], 0.5f * 64.0f / 127.0f, 1e-3f));
    }
}

// Round-2 review AU-10: a loop whose ends do not meet clicked once a cycle. A sine whose loop cuts
// it mid-cycle: the largest change from one frame to the next stays near the sine's own (0.031 at
// 0.5 and 437 Hz), with audio past the loop end (seam 1), before its start (seam 2), or neither,
// a loop over the whole file (seam 3). A hard wrap jumps by up to the whole amplitude.
void test_loop_seams() {
    std::vector<float> l, r;
    std::vector<float> sine(20000);
    for (int i = 0; i < 20000; i++) sine[size_t(i)] = 0.5f * std::sin(6.2831853f * 437.0f * float(i) / 44100.0f);
    auto worst = [&](const std::vector<float>& x, int from) {
        float w = 0.0f;
        for (size_t i = size_t(from) + 1; i < x.size(); i++) {
            const float d = std::fabs(x[i] - x[i - 1]);
            w = d > w ? d : w;
        }
        return w;
    };
    struct Case { int ls, le; const char* what; };
    const Case cases[] = {{1000, 5049, "seam 1 (tail)"}, {5000, 19949, "seam 2 (before)"}, {-1, -1, "seam 3 (whole file)"}};
    for (const Case& c : cases) {
        Rig g;
        WavSpec s;
        s.root = 60;
        s.loop_start = c.ls;
        s.loop_end = c.le;
        g.load(0, s, sine);
        g.one_zone(0, 60);
        g.set(10, mode_byte(2, 4));   // LOOP
        const int le = c.le < 0 ? 19999 : c.le, ls = c.ls < 0 ? 0 : c.ls;
        const float hard = std::fabs(sine[size_t(le)] - sine[size_t(ls)]);
        g.note(60, 127, 0, 0, true);
        g.run(l, r, 60000);   // several turns of each loop
        const float w = worst(l, 0);
        std::printf("  loop %s: hard step %.3f, worst frame-to-frame %.3f\n", c.what, double(hard), double(w));
        CHECK(hard > 0.2f);   // the test means something: a hard wrap would click
        CHECK(w < 0.06f);
        CHECK(g.sm.active());
    }
}

// Round-2 review (docs/reviews/2026-12-12-code-review-2.md, AU-9): LOOP wrapped its read position
// one loop length per turn of a while loop. With START at 100 % the loop is one frame long, and a
// high note on a 96 kHz file steps ~13,000 frames a sample: 13,000 turns a sample, 3.1 ms of work
// for a 1.45 ms block on a desktop x86 (8 voices), so the Force's audio would drop out. The wrap is
// one subtraction, then a modulo when the step is longer than the loop: the cost no longer depends
// on pitch or loop length. Measured against the same voices at an ordinary pitch and loop.
double render_ms(Rig& g, int blocks) {
    float l[64], r[64];
    const auto t0 = std::chrono::steady_clock::now();
    for (int b = 0; b < blocks; b++) {
        for (int i = 0; i < 64; i++) l[i] = r[i] = 0.0f;
        g.sm.render_add_stereo(l, r, 64);
        for (int i = 0; i < 64; i++) CHECK(std::isfinite(l[i]) && std::isfinite(r[i]));
    }
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

void test_loop_cost() {
    std::vector<float> v;
    for (int i = 0; i < 2 * 48000; i++) v.push_back(0.5f * std::sin(float(i) * 0.01f));
    WavSpec spec;
    spec.channels = 2;
    spec.rate = 96000;
    auto play = [&](int start, int tune, int root, int first_note) {
        Rig g;
        g.load(0, spec, v);
        g.one_zone(0, root);
        g.set(10, mode_byte(2, 4));   // LOOP
        g.set(8, start);
        g.set(0, tune);
        for (int n = 0; n < 8; n++) g.note(first_note + n, 127, 0, 0, true);
        CHECK(g.sm.sounding_voices() == 0 && g.sm.budget_voices() == 8);
        const double ms = render_ms(g, 345);   // 0.5 s
        CHECK(g.sm.sounding_voices() == 8);
        return ms;
    };
    const double plain = play(0, 64, 60, 60);         // START 0, at the root: a whole-file loop
    const double extreme = play(127, 127, 0, 120);    // START 100 % (a 1-frame loop), +24 and 120..127 over root 0
    std::printf("  loop cost: %.2f ms plain, %.2f ms at the extremes (0.5 s of audio)\n", plain, extreme);
    CHECK(extreme < 4.0 * plain + 5.0);
}

void test_voices() {
    Rig g;
    std::vector<float> v(44100, 0.1f);
    std::vector<float> st;
    for (int i = 0; i < 1000; i++) { st.push_back(0.3f); st.push_back(-0.2f); }
    WavSpec s2;
    s2.channels = 2;
    g.load(0, WavSpec{}, v);
    g.load(1, s2, st);
    g.one_zone(0, 60);
    std::vector<float> l, r;
    for (int n = 0; n < 12; n++) g.note(48 + n);
    CHECK(g.sm.budget_voices() <= mach::PolyMachine::kVoices);
    g.run(l, r, 2000);
    bool finite = true;
    for (size_t i = 0; i < l.size(); i++) finite = finite && std::isfinite(l[i]) && std::fabs(l[i]) < 2.0f;
    CHECK(finite);
    CHECK(g.sm.budget_voices() == mach::PolyMachine::kVoices && g.sm.sounding_voices() == mach::PolyMachine::kVoices);
    SampleUse use;
    g.sm.add_use(use);
    CHECK(use.has(0) && !use.has(1));
    // The same note again: the old voice is cut in 2 ms, the new one plays.
    g.sm.kill_all();
    g.note(60);
    g.run(l, r, 200);
    g.note(60);
    CHECK(g.sm.budget_voices() == 1);
    g.run(l, r, 200);
    CHECK(g.sm.sounding_voices() == 1);
    // A stereo sample keeps its sides.
    g.sm.kill_all();
    g.one_zone(1, 60);
    g.note(60);
    g.run(l, r, 500);
    CHECK(near(l[300], 0.3f, 1e-3f) && near(r[300], -0.2f, 1e-3f));
    // Mono render: the sides summed in half.
    g.sm.kill_all();
    g.note(60);
    std::vector<float> mono(64, 0.0f);
    for (int b = 0; b < 4; b++) { std::fill(mono.begin(), mono.end(), 0.0f); g.sm.render_add(mono.data(), 64); }
    CHECK(near(mono[10], 0.05f, 1e-3f));
    g.sm.kill_all();
    CHECK(!g.sm.active() && g.sm.budget_voices() == 0);
}

// --- SP4: registry and engine -----------------------------------------------------------------
void test_registry() {
    const MachineDesc& d = machine_desc(MachineId::Sampler);
    CHECK(int(MachineId::Sampler) == 8);
    CHECK(std::strcmp(d.key, "SAMPLER") == 0 && d.category == MachineCategory::Sample);
    CHECK(machine_has(MachineId::Sampler, kMachPoly) && machine_has(MachineId::Sampler, kMachStereo));
    CHECK(!machine_own_filter(MachineId::Sampler) && !machine_is_drum(MachineId::Sampler));
    CHECK(machine_by_key("sampler") == &d);
    CHECK(std::strcmp(param_def(MachineId::Sampler, 2).name, "MODE") == 0);
    CHECK(std::strcmp(param_def(MachineId::Sampler, 12).name, "CUTOFF") == 0);
    CHECK(std::strcmp(param_def(MachineId::Sampler, kPVolume).name, "VOLUME") == 0);
    char txt[16];
    param_text(MachineId::Sampler, 0, param_def(MachineId::Sampler, 0).def, txt, sizeof txt);
    CHECK(std::strcmp(txt, "+0st") == 0);
    // The machine reads each enum's step as the table sends it.
    for (int i = 0; i < 3; i++) {
        const ParamDef& p = param_def(MachineId::Sampler, 2);
        CHECK(int(param_byte(p, param_value_of_index(p, i))) * 3 / 128 == i);
    }
    for (int i = 0; i < 10; i++) {
        const ParamDef& p = param_def(MachineId::Sampler, 3);
        CHECK(int(param_byte(p, param_value_of_index(p, i))) * 10 / 128 == i);
    }
    for (int i = 0; i < 49; i++) {
        const ParamDef& p = param_def(MachineId::Sampler, 0);
        CHECK(int(param_byte(p, param_value_of_index(p, i))) * 49 / 128 == i);
    }
}

// A project whose track 1 is a SAMPLER playing test.wav from bank slot `slot`, as the storage
// thread hands it over (sample_slot / serial filled).
void sampler_project(Engine& e, SampleStore& store, int slot) {
    Project* p = new Project;
    project_init(*p);
    track_init(p->tracks[0], MachineId::Sampler, 0);
    const int i = project_sample_add(*p, "test.wav");
    SampleMap& m = p->tracks[0].smap;
    m.nzones = 1;
    m.zones[0] = kZoneDefault;
    m.zones[0].slot = uint8_t(i);
    p->sample_slot[i] = uint8_t(slot);
    p->sample_serial[i] = store.serial(slot);
    e.set_project(*p);
    delete p;
}

void test_engine() {
    Engine* e = make_engine(false);
    MachineBank& bank = e->machine_bank();
    std::vector<float> v;
    for (int i = 0; i < 22050; i++) { v.push_back(0.4f * std::sin(float(i) * 0.03f)); v.push_back(0.0f); }
    WavSpec s;
    s.channels = 2;
    const std::vector<uint8_t> f = make_wav(s, v);
    SampleStore& store = bank.samples();
    CHECK(store.load_memory(0, f.data(), f.size(), "test.wav") == SampleLoad::Ok);
    sampler_project(*e, store, 0);
    run_blocks(*e, 2);
    static float buf[2 * Engine::kBlock];
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 60, 120));
    float pl = 0.0f, pr = 0.0f;
    for (int b = 0; b < 100; b++) {
        e->render(buf, Engine::kBlock);
        for (int i = 0; i < Engine::kBlock; i++) {
            pl = std::fmax(pl, std::fabs(buf[2 * i]));
            pr = std::fmax(pr, std::fabs(buf[2 * i + 1]));
        }
    }
    CHECK(pl > 0.01f && pl < 2.0f);
    CHECK(pr < pl);   // the right side is silent in the file: only the sends reach it
    std::printf("engine: SAMPLER peak L %.3f R %.3f\n", double(pl), double(pr));
    // Retired while it plays: not freed until the voice has gone.
    store.retire(0);
    run_blocks(*e, 4);
    CHECK(store.collect() == 0 && store.retired() == 1);
    e->command(cmd(Cmd::NoteOff, 0, 0, 0, 60));
    run_blocks(*e, 400);   // to its end: 0.5 s
    CHECK(!bank.track(0).sampler.active());
    run_blocks(*e, 2);
    CHECK(store.collect() == 1 && store.bytes() == 0);
    // A slot reloaded with another sample: the project's serial no longer matches, the zone is silent.
    CHECK(store.load_memory(0, f.data(), f.size(), "other.wav") == SampleLoad::Ok);
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 60, 120));
    run_blocks(*e, 2);
    CHECK(!bank.track(0).sampler.active());
    store.retire(0);
    run_blocks(*e, 3);
    store.collect();

    // No allocation on the audio path: slices played in every mode and play, voices stolen, the
    // machine switched away and back, a sample retired under a playing voice.
    CHECK(store.load_memory(1, f.data(), f.size(), "test.wav") == SampleLoad::Ok);
    sampler_project(*e, store, 1);
    g_allocs = 0;
    g_forbid = true;
    for (int i = 0; i < 400; i++) {
        if (i % 50 == 0) e->command(cmd(Cmd::SetParam, 0, 0, 2, 0, 0, float((i / 50) % 3) / 3.0f + 0.1f));    // MODE
        if (i % 70 == 0) e->command(cmd(Cmd::SetParam, 0, 0, 6, 0, 0, float((i / 70) % 4) / 4.0f + 0.1f));    // PLAY
        e->command(cmd(Cmd::NoteOn, 0, 0, 0, 48 + (i * 7) % 24, 30 + i % 90));
        if (i % 3 == 0) e->command(cmd(Cmd::NoteOff, 0, 0, 0, 48 + (i * 5) % 24));
        if (i == 200) e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Kick)));
        if (i == 220) e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Sampler)));
        if (i == 300) {
            g_forbid = false;
            store.retire(1);   // the storage thread's side
            g_forbid = true;
        }
        e->render(buf, Engine::kBlock);
    }
    g_forbid = false;
    std::printf("engine: allocations on the audio path with a SAMPLER: %d\n", g_allocs);
    CHECK(g_allocs == 0);
    delete e;
}

// SM24: zones with the same keys and velocities take turns (round robin); velocity layers crossfade
// over kLayerXfade steps each side of their border.
void test_round_robin_crossfade() {
    std::vector<float> l, r;
    {
        Rig g;
        g.load(0, WavSpec{}, std::vector<float>(1000, 0.2f));
        g.load(1, WavSpec{}, std::vector<float>(1000, 0.4f));
        g.load(2, WavSpec{}, std::vector<float>(1000, 0.8f));   // another note's one zone
        SampleMap map{};
        map.nzones = 3;
        map.zones[0] = SampleZone{0, 60, 0, 59, 1, 127, 0, {}};     // two takes of one note
        map.zones[1] = SampleZone{1, 60, 0, 59, 1, 127, 0, {}};
        map.zones[2] = SampleZone{2, 72, 60, 127, 1, 127, 0, {}};
        g.sm.set_map(map);
        g.set(2, mode_byte(2, 3));   // MULTI
        const float want[5] = {0.2f, 0.4f, 0.2f, 0.4f, 0.2f};
        for (int k = 0; k < 5; k++) {
            g.sm.kill_all();
            g.note(48, 127);
            g.run(l, r, 200);
            CHECK(near(l[100], want[k], 1e-4f));
        }
        g.sm.kill_all();
        g.note(72, 127);   // a single zone does not count a turn
        g.run(l, r, 200);
        CHECK(near(l[100], 0.8f, 1e-4f));
        // Each group has its own turn: the other note in between did not move it (5 takes so far: next is 2).
        g.sm.kill_all();
        g.note(48, 127);
        g.run(l, r, 200);
        CHECK(near(l[100], 0.4f, 1e-4f));
    }
    {
        Rig g;
        g.load(0, WavSpec{}, std::vector<float>(1000, 0.2f));
        g.load(1, WavSpec{}, std::vector<float>(1000, 0.6f));
        g.load(2, WavSpec{}, std::vector<float>(1000, 0.9f));
        SampleMap map{};
        map.nzones = 3;
        map.zones[0] = SampleZone{0, 60, 0, 127, 1, 59, 0, {}};     // soft
        map.zones[1] = SampleZone{1, 60, 0, 127, 60, 99, 0, {}};    // medium
        map.zones[2] = SampleZone{2, 60, 0, 127, 100, 127, 0, {}};  // hard
        g.sm.set_map(map);
        g.set(2, mode_byte(2, 3));
        auto level = [&](int vel) {
            g.sm.kill_all();
            g.note(60, vel);
            g.run(l, r, 200);
            return l[100];
        };
        CHECK(near(level(30), 0.2f, 1e-4f));    // well inside the soft layer
        CHECK(near(level(49), 0.2f, 1e-4f));    // 10 under the border: not yet
        CHECK(near(level(80), 0.6f, 1e-4f));    // the middle of the medium layer
        CHECK(near(level(127), 0.9f, 1e-4f));
        // Next to a border both play, equal power: cos + sin of the position across it.
        auto want_at = [](int vel, int border, float lo, float hi) {
            const float p = (float(vel) + 0.5f - float(border) + float(kLayerXfade)) / float(2 * kLayerXfade);
            return lo * std::cos(p * 1.5707963f) + hi * std::sin(p * 1.5707963f);
        };
        for (int vel : {51, 55, 59, 60, 64, 69}) CHECK(near(level(vel), want_at(vel, 60, 0.2f, 0.6f), 1e-4f));
        for (int vel : {91, 95, 99, 100, 104, 109}) CHECK(near(level(vel), want_at(vel, 100, 0.6f, 0.9f), 1e-4f));
        // The border itself is the middle: no jump across it.
        CHECK(near(level(59), level(60), 0.04f) && near(level(99), level(100), 0.04f));
        // Both voices end with the note, and the same note again cuts both.
        g.sm.kill_all();
        g.set(10, mode_byte(1, 4));   // GATE
        g.note(60, 99, 0, 0, true);
        g.run(l, r, 128);
        CHECK(g.sm.sounding_voices() == 2);
        g.note(60, 99, 0, 0, true);   // the same note again cuts both and plays two
        g.run(l, r, 400);
        CHECK(g.sm.sounding_voices() == 2);
        g.sm.release(60);
        g.run(l, r, 4000);
        CHECK(!g.sm.active());
        // The layers also crossfade when a zone has two takes: each layer's turn is its own.
        Rig h;
        h.load(0, WavSpec{}, std::vector<float>(1000, 0.2f));
        h.load(1, WavSpec{}, std::vector<float>(1000, 0.4f));
        h.load(2, WavSpec{}, std::vector<float>(1000, 0.6f));
        h.load(3, WavSpec{}, std::vector<float>(1000, 0.8f));
        SampleMap m2{};
        m2.nzones = 4;
        m2.zones[0] = SampleZone{0, 60, 0, 127, 1, 99, 0, {}};
        m2.zones[1] = SampleZone{1, 60, 0, 127, 1, 99, 0, {}};
        m2.zones[2] = SampleZone{2, 60, 0, 127, 100, 127, 0, {}};
        m2.zones[3] = SampleZone{3, 60, 0, 127, 100, 127, 0, {}};
        h.sm.set_map(m2);
        h.set(2, mode_byte(2, 3));
        h.note(60, 20);   // take 1 of the soft layer
        h.run(l, r, 200);
        CHECK(near(l[100], 0.2f, 1e-4f));
        h.sm.kill_all();
        h.note(60, 20);   // take 2
        h.run(l, r, 200);
        CHECK(near(l[100], 0.4f, 1e-4f));
        h.sm.kill_all();
        h.note(60, 120);  // the hard layer's own turn: its take 1
        h.run(l, r, 200);
        CHECK(near(l[100], 0.6f, 1e-4f));
    }
    {   // At full polyphony the crossfade's second voice never takes the first layer's slot (review of PR 55).
        Rig g;
        g.load(0, WavSpec{}, std::vector<float>(1000, 0.2f));
        g.load(1, WavSpec{}, std::vector<float>(1000, 0.6f));
        g.load(2, WavSpec{}, std::vector<float>(1000, 0.0f));   // silent: only holds voices
        SampleMap map{};
        map.nzones = 3;
        map.zones[0] = SampleZone{0, 60, 60, 60, 1, 59, 0, {}};
        map.zones[1] = SampleZone{1, 60, 60, 60, 60, 127, 0, {}};
        map.zones[2] = SampleZone{2, 60, 0, 59, 1, 127, 0, {}};
        g.sm.set_map(map);
        g.set(2, mode_byte(2, 3));
        g.set(10, mode_byte(1, 4));   // GATE: the held notes keep their voices
        for (int n = 20; n < 31; n++) g.note(uint8_t(n), 100, 0, 0, true);
        g.run(l, r, 256);
        g.note(60, 60, 0, 0, true);   // on the border: 0.2 and 0.6 at about half each
        g.run(l, r, 200);
        const float p = (60.0f + 0.5f - 60.0f + float(kLayerXfade)) / float(2 * kLayerXfade);
        CHECK(near(l[150], 0.2f * std::cos(p * 1.5707963f) + 0.6f * std::sin(p * 1.5707963f), 1e-3f));
    }
}

}  // namespace

int main() {
    test_wav();
    test_slices();
    test_store();
    test_one();
    test_slice_multi();
    test_round_robin_crossfade();
    test_plays();
    test_loop_cost();
    test_loop_seams();
    test_voices();
    test_registry();
    test_engine();
    return finish("test_machines_sampler");
}
