// WAVE MONO and WAVE POLY (docs/concept/19-fm4-wave.md §2): VA MONO and VA POLY's voice with a
// wavetable for the oscillators (machines/va.cpp make_wave, machines/wavetable.hpp), harvested
// from STRATA and brought to a registry machine. The registry entries and their knobs, the table
// build a piece at a time while audio plays (the sub alone until a table is in), pitch, TABLE and
// POSITION changing the sound, SCN moving each note's position in time with the tempo, every
// factory preset rendering finite and in level, and both on an engine track: chords under one
// key, the shared voice budget, no allocation on the audio path.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <vector>

#include "core/machines.hpp"
#include "core/params.hpp"
#include "core/presets.hpp"
#include "engine/machine_bank.hpp"
#include "engine_check.hpp"
#include "machines/lfo.hpp"
#include "machines/va.hpp"
#include "machines/vapoly.hpp"
#include "machines/wavetable.hpp"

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
using kern::mach::Trig;

namespace {

constexpr float kRate = 44100.0f;
constexpr uint32_t kLong = 10u * 44100u;

mach::TrackParams default_bytes(MachineId m) {
    mach::TrackParams tp{};
    for (int b = 0; b < mach::kTrackParams; b++) tp.v[b] = hidden_byte_default(m, b);
    for (int i = 0; i < kTrackParams; i++) {
        const ParamDef& d = param_def(m, i);
        if (d.target < mach::kTrackParams) tp.v[d.target] = param_byte(d, d.def);
    }
    tp.v[27] = uint8_t(0.75f * float(tp.v[25]));   // FSU follows SUSTAIN (the engine's rule for kMachVa)
    return tp;
}

mach::TrackParams preset_bytes(MachineId m, const Preset& p) {
    mach::TrackParams tp = default_bytes(m);
    const uint32_t mask = preset_mask(m);
    for (int i = 0; i < kPresetParams; i++) {
        const ParamDef& d = param_def(m, i);
        if (((mask >> i) & 1u) && d.target < mach::kTrackParams) tp.v[d.target] = param_byte(d, p.params[i]);
    }
    for (int k = 0; k < p.nvoice; k++) tp.v[p.voice[k].index] = p.voice[k].value;
    tp.v[27] = uint8_t(0.75f * float(tp.v[25]));
    return tp;
}

std::vector<float> render(mach::Machine& m, int frames) {
    std::vector<float> out(size_t(frames), 0.0f);
    for (int i = 0; i < frames; i += 64) m.render_add(out.data() + i, frames - i < 64 ? frames - i : 64);
    return out;
}

Trig note(int n, int vel = 100, uint32_t gate = kLong) {
    Trig t;
    t.note = uint8_t(n);
    t.velocity = uint8_t(vel);
    t.gate_frames = gate;
    return t;
}

double rms(const std::vector<float>& v, size_t from = 0, size_t to = 0) {
    if (to == 0 || to > v.size()) to = v.size();
    double s = 0.0;
    for (size_t i = from; i < to; i++) s += double(v[i]) * double(v[i]);
    return to > from ? std::sqrt(s / double(to - from)) : 0.0;
}
float peak(const std::vector<float>& v) {
    float p = 0.0f;
    for (float x : v) p = std::fmax(p, std::fabs(x));
    return p;
}
bool finite(const std::vector<float>& v) {
    for (float x : v)
        if (!std::isfinite(x)) return false;
    return true;
}
// The period, in frames, by autocorrelation over lags lo..hi.
double period(const std::vector<float>& v, size_t from, size_t n, int lo, int hi) {
    double best = -1e30;
    int lag = lo;
    for (int l = lo; l <= hi; l++) {
        double s = 0.0;
        for (size_t i = from; i < from + n; i++) s += double(v[i]) * double(v[i + size_t(l)]);
        if (s > best) {
            best = s;
            lag = l;
        }
    }
    return double(lag);
}
double diff_rms(const std::vector<float>& a, const std::vector<float>& b, size_t from, size_t to) {
    double s = 0.0;
    for (size_t i = from; i < to; i++) s += (double(a[i]) - double(b[i])) * (double(a[i]) - double(b[i]));
    return std::sqrt(s / double(to - from));
}

mach::WaveLibrary* g_lib = nullptr;

void test_registry() {
    const MachineDesc& w = machine_desc(MachineId::Wave);
    const MachineDesc& p = machine_desc(MachineId::WavePoly);
    CHECK(std::strcmp(w.key, "WAVE") == 0 && std::strcmp(w.name, "WAVE MONO") == 0);
    CHECK(std::strcmp(p.key, "WAVE POLY") == 0 && std::strcmp(p.name, "WAVE POLY") == 0);
    CHECK(machine_is_va(MachineId::Wave) && machine_is_va(MachineId::WavePoly));
    CHECK(machine_own_filter(MachineId::Wave) && machine_own_filter(MachineId::WavePoly));
    CHECK(!machine_has(MachineId::Wave, kMachChord) && machine_has(MachineId::WavePoly, kMachChord));
    CHECK(p.params[3].target == kTgtChord);
    CHECK((w.tags & kTagWavetable) && (p.tags & kTagWavetable));
    // TABLE's bytes are the tables va_wave_table reads; SCAN's the modes; SCAN RATE's synced.
    for (MachineId m : {MachineId::Wave, MachineId::WavePoly}) {
        const ParamDef& tbl = param_def(m, 0);
        CHECK(tbl.steps == mach::kWaveTables);
        for (int i = 0; i < tbl.steps; i++) {
            CHECK(mach::va_wave_table(param_byte(tbl, param_value_of_index(tbl, i))) == i);
            CHECK(std::strcmp(tbl.names[i], mach::WaveLibrary::long_name(i)) == 0);
        }
        const ParamDef& scn = param_def(m, 2);
        CHECK(scn.target == 40 && scn.steps == 10);
        for (int i = 0; i < scn.steps; i++) CHECK(int(mach::va_scan_mode(param_byte(scn, param_value_of_index(scn, i)))) == i);
        const ParamDef& spd = param_def(m, 8);
        CHECK(spd.target == 41);
        for (int i = 0; i < spd.steps; i++) {
            const uint8_t b = param_byte(spd, param_value_of_index(spd, i));
            CHECK(mach::lfo_sync_ticks(b) != 0);
            if (i > 0) CHECK(mach::lfo_sync_ticks(b) < mach::lfo_sync_ticks(param_byte(spd, param_value_of_index(spd, i - 1))));
        }
        CHECK(mach::lfo_sync_ticks(param_byte(spd, spd.def)) == 384);   // 1 bar
    }
    char t[16];
    param_text(MachineId::Wave, 0, param_value_of_index(param_def(MachineId::Wave, 0), 11), t, sizeof t);
    CHECK(std::strcmp(t, "VOWELS") == 0);
    param_text(MachineId::Wave, 7, 0.0f, t, sizeof t);
    CHECK(std::strcmp(t, "OFF") == 0);   // GLIDE 0
}

// The tables build a piece at a time on the main context, while the audio side plays.
void test_library_build() {
    mach::set_wave_library(nullptr);
    // No library at all: the voice plays its sub alone, and nothing breaks.
    {
        mach::VaMono m;
        m.set_wave(true);
        m.init(kRate);
        mach::TrackParams tp = default_bytes(MachineId::Wave);
        m.prepare(tp);
        m.trigger(note(48));
        const std::vector<float> out = render(m, 8192);
        CHECK(finite(out) && rms(out) > 0.001);
    }
    g_lib = new mach::WaveLibrary;
    CHECK(g_lib->reserve(mach::kWaveTables));
    g_lib->want((1u << mach::kWaveTables) - 1u);
    mach::set_wave_library(g_lib);
    // While the first table builds, a voice plays; once it is in, the same note is louder.
    mach::VaMono m;
    m.set_wave(true);
    m.init(kRate);
    mach::TrackParams tp = default_bytes(MachineId::Wave);
    tp.v[25] = 120;   // SUSTAIN: the note holds while the tables build
    m.prepare(tp);
    m.trigger(note(48));
    render(m, 2048);
    const double sub_only = rms(render(m, 4096));
    const auto t0 = std::chrono::steady_clock::now();
    int steps = 0;
    while (g_lib->step()) {
        steps++;
        if (steps % 40 == 0) g_lib->audio_block();
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("wave tables: 16 built in %d steps, %.0f ms on this host\n", steps, ms);
    for (int k = 0; k < mach::kWaveTables; k++) CHECK(g_lib->resident(k));
    CHECK(g_lib->builds() == mach::kWaveTables);
    const double full = rms(render(m, 4096));
    std::printf("wave: before the table %.4f rms (the sub), after %.4f\n", sub_only, full);
    CHECK(full > 1.5 * sub_only);
}

void test_sound() {
    // Pitch: CLASSIC at frame 0 (a saw), A3, no sub: a period of 44100 / 220 frames.
    mach::VaMono m;
    m.set_wave(true);
    m.init(kRate);
    mach::TrackParams tp = default_bytes(MachineId::Wave);
    tp.v[30] = 0;     // SUB
    tp.v[2] = 127;    // CUTOFF open
    tp.v[25] = 120;   // SUSTAIN
    m.prepare(tp);
    m.trigger(note(57));
    std::vector<float> out = render(m, 16384);
    const double per = period(out, 4096, 4096, 150, 250);
    std::printf("wave pitch: A3 period %.1f frames (%.2f Hz)\n", per, double(kRate) / per);
    CHECK(std::fabs(per - 200.45) < 1.5);
    CHECK(finite(out));

    // TABLE and POSITION change the sound.
    auto render_with = [](uint8_t tbl, uint8_t pos) {
        mach::VaMono v;
        v.set_wave(true);
        v.init(kRate);
        mach::TrackParams q = default_bytes(MachineId::Wave);
        q.v[0] = tbl;
        q.v[1] = pos;
        q.v[30] = 0;
        q.v[2] = 127;
        q.v[25] = 120;
        v.prepare(q);
        v.trigger(note(57));
        return render(v, 16384);
    };
    const std::vector<float> classic = render_with(4, 0);
    const std::vector<float> vowels = render_with(92, 0);
    const std::vector<float> classic_far = render_with(4, 127);
    const double d_tbl = diff_rms(classic, vowels, 4096, 16384);
    const double d_pos = diff_rms(classic, classic_far, 4096, 16384);
    std::printf("TABLE CLASSIC vs VOWELS %.4f, POSITION 0 vs 127 %.4f (rms %.4f)\n", d_tbl, d_pos, rms(classic, 4096));
    CHECK(d_tbl > 0.2 * rms(classic, 4096));
    CHECK(d_pos > 0.2 * rms(classic, 4096));

    // SCN LOOP synced to a 1/16 at 120 BPM: each note's position travels and wraps every
    // 5,512.5 frames.
    mach::VaMono s;
    s.set_wave(true);
    s.init(kRate);
    tp = default_bytes(MachineId::Wave);
    tp.v[40] = 3;      // LOOP
    tp.v[41] = 118;    // 1/16
    tp.v[42] = 127;
    s.set_tick_frames(kRate * 0.5f / 96.0f);   // 120 BPM
    s.prepare(tp);
    s.trigger(note(48));
    float first = -1.0f, lo = 2.0f, hi = -1.0f;
    for (int b = 0; b < 172; b++) {   // two sixteenths
        std::vector<float> blk = render(s, 64);
        const float u = s.scan_travel();
        if (first < 0.0f) first = u;
        lo = std::fmin(lo, u);
        hi = std::fmax(hi, u);
    }
    std::printf("scan: travel %.3f .. %.3f over two sixteenths\n", double(lo), double(hi));
    CHECK(lo < 0.1f && hi > 0.9f);
}

void test_factory_presets() {
    for (MachineId m : {MachineId::Wave, MachineId::WavePoly}) {
        const int n = factory_preset_count(m);
        CHECK(n >= 8);
        CHECK(std::strcmp(factory_preset_name(m, 0), "INIT") == 0);
        for (int i = 0; i < n; i++) {
            const char* name = factory_preset_name(m, i);
            CHECK(name[0] != 0 && std::strlen(name) <= 12);
            for (int k = 0; k < i; k++) CHECK(std::strcmp(factory_preset_name(m, k), name) != 0);
            Preset p;
            CHECK(factory_preset(m, i, p));
            const mach::TrackParams tp = preset_bytes(m, p);
            std::vector<float> out;
            if (m == MachineId::Wave) {
                mach::VaMono v;
                v.set_wave(true);
                v.init(kRate);
                v.set_tick_frames(kRate * 0.5f / 96.0f);
                v.prepare(tp);
                v.trigger(note(36, 100, uint32_t(kRate / 2)));
                out = render(v, int(kRate));
            } else {
                auto* v = new mach::VaPoly;
                v->set_wave(true);
                v->init(kRate);
                v->set_tick_frames(kRate * 0.5f / 96.0f);
                v->prepare(tp);
                for (int k : {48, 51, 55}) v->trigger(note(k, 100, uint32_t(kRate / 2)));
                out = render(*v, int(kRate));
                delete v;
            }
            const double r = rms(out, 0, size_t(kRate / 2));
            std::printf("%-9s %-12s rms %.3f peak %.3f\n", machine_name(m), name, r, double(peak(out)));
            CHECK(finite(out));
            CHECK(r > 0.005);
            CHECK(peak(out) < 2.0f);
        }
    }
}

void test_engine() {
    Engine* e = make_engine(false);
    MachineBank& bank = e->machine_bank();
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::WavePoly)));
    e->command(cmd(Cmd::SetMachine, 1, 0, 0, int(MachineId::Wave)));
    e->command(cmd(Cmd::SetParam, 0, 0, 3, 0, 0, param_value_of_index(param_def(MachineId::WavePoly, 3), 1)));   // MINOR
    e->command(cmd(Cmd::SetParam, 0, 0, 7, 0, 0, 0.3f));   // RELEASE short
    run_blocks(*e, 2);
    CHECK(bank.track(0).wpoly.wave() && bank.track(1).wave.wave());
    static float buf[2 * Engine::kBlock];
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 60, 110));
    e->command(cmd(Cmd::NoteOn, 1, 0, 0, 36, 110));
    float pk = 0.0f;
    for (int b = 0; b < 100; b++) {
        e->render(buf, Engine::kBlock);
        for (int i = 0; i < 2 * Engine::kBlock; i++) pk = std::fmax(pk, std::fabs(buf[i]));
    }
    std::printf("engine: WAVE POLY MINOR chord, %d voices; WAVE MONO; peak %.3f\n", bank.track(0).wpoly.busy_voices(),
                double(pk));
    CHECK(bank.track(0).wpoly.busy_voices() == 3);
    CHECK(bank.track(1).wave.active());
    CHECK(pk > 0.01f && pk < 1.5f);
    e->command(cmd(Cmd::NoteOff, 0, 0, 0, 60));
    e->command(cmd(Cmd::NoteOff, 1, 0, 0, 36));
    run_blocks(*e, 600);
    CHECK(bank.track(0).wpoly.busy_voices() == 0);
    CHECK(bank.budget_poly(MachineId::WavePoly, 0) == &bank.track(0).wpoly);

    // No allocation: notes, chords, tables and scans moved, machines switched, tempo changed.
    g_allocs = 0;
    g_forbid = true;
    for (int i = 0; i < 600; i++) {
        if (i % 40 == 0) e->command(cmd(Cmd::SetParam, 0, 0, 0, 0, 0, float((i / 40) % 16) / 16.0f + 0.03f));
        if (i % 50 == 0) e->command(cmd(Cmd::SetParam, 1, 0, 2, 0, 0, float((i / 50) % 10) / 10.0f + 0.05f));
        if (i % 3 == 0) e->command(cmd(Cmd::NoteOn, 0, 0, 0, 48 + (i * 7) % 24, 30 + i % 90));
        if (i % 4 == 0) e->command(cmd(Cmd::NoteOn, 1, 0, 0, 30 + (i * 5) % 24, 100));
        if (i % 5 == 0) e->command(cmd(Cmd::NoteOff, 0, 0, 0, 48 + (i * 3) % 24));
        if (i == 300) e->command(cmd(Cmd::SetMachine, 1, 0, 0, int(MachineId::Va)));
        if (i == 320) e->command(cmd(Cmd::SetMachine, 1, 0, 0, int(MachineId::Wave)));
        if (i == 400) e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 133.0f));
        e->render(buf, Engine::kBlock);
    }
    g_forbid = false;
    std::printf("engine: allocations on the audio path with WAVE tracks: %d\n", g_allocs);
    CHECK(g_allocs == 0);
    delete e;
}

}  // namespace

int main() {
    test_registry();
    test_library_build();
    test_sound();
    test_factory_presets();
    test_engine();
    return finish("test_machines_wave");
}
