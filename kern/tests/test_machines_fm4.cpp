// FM4 (docs/concept/19-fm4-wave.md §3, machines/fm4.hpp): the registry entry and its knobs, pitch,
// what INDEX, ALGO, FEEDBACK and the ceilings do, the envelopes, retrigger and choke without
// clicks, every factory preset rendering finite and in level, and the machine on an engine track:
// chords under one key, the voice budget it shares with VA POLY and WAVE POLY, no allocation on
// the audio path.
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
#include "machines/fm4.hpp"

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
using kern::mach::Fm4;
using kern::mach::Trig;

namespace {

constexpr float kRate = 44100.0f;

// The machine's bytes as a fresh track has them: every knob's default, the hidden defaults.
mach::TrackParams default_bytes(MachineId m) {
    mach::TrackParams tp{};
    for (int b = 0; b < mach::kTrackParams; b++) tp.v[b] = hidden_byte_default(m, b);
    for (int i = 0; i < kTrackParams; i++) {
        const ParamDef& d = param_def(m, i);
        if (d.target < mach::kTrackParams) tp.v[d.target] = param_byte(d, d.def);
    }
    return tp;
}

// A preset's bytes, as the engine plays it on its own track.
mach::TrackParams preset_bytes(MachineId m, const Preset& p) {
    mach::TrackParams tp = default_bytes(m);
    const uint32_t mask = preset_mask(m);
    for (int i = 0; i < kPresetParams; i++) {
        const ParamDef& d = param_def(m, i);
        if (((mask >> i) & 1u) && d.target < mach::kTrackParams) tp.v[d.target] = param_byte(d, p.params[i]);
    }
    for (int k = 0; k < p.nvoice; k++) tp.v[p.voice[k].index] = p.voice[k].value;
    return tp;
}

std::vector<float> render(mach::Machine& m, int frames) {
    std::vector<float> out(size_t(frames), 0.0f);
    for (int i = 0; i < frames; i += 64) m.render_add(out.data() + i, frames - i < 64 ? frames - i : 64);
    return out;
}

// A held SUS needs a gate (or a release to come): a one-shot lets go at once (PolyPool).
constexpr uint32_t kLong = 10u * 44100u;

Trig note(int n, int vel = 100, uint32_t gate = 0) {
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
// Brightness: the first difference's RMS against the signal's (a crude spectral centroid).
double brightness(const std::vector<float>& v, size_t from, size_t to) {
    double s = 0.0, d = 0.0;
    for (size_t i = from + 1; i < to; i++) {
        s += double(v[i]) * double(v[i]);
        const double e = double(v[i]) - double(v[i - 1]);
        d += e * e;
    }
    return s > 0.0 ? std::sqrt(d / s) : 0.0;
}
// Upward zero crossings a second over [from, to).
double crossing_hz(const std::vector<float>& v, size_t from, size_t to) {
    int n = 0;
    size_t first = 0, last = 0;
    for (size_t i = from + 1; i < to; i++) {
        if (v[i - 1] <= 0.0f && v[i] > 0.0f) {
            if (n == 0) first = i;
            last = i;
            n++;
        }
    }
    return n > 1 ? double(n - 1) * double(kRate) / double(last - first) : 0.0;
}

Fm4* make_fm(const mach::TrackParams& tp) {
    auto* f = new Fm4;
    f->init(kRate);
    f->prepare(tp);
    return f;
}

void test_registry() {
    const MachineDesc& d = machine_desc(MachineId::Fm4);
    CHECK(std::strcmp(d.key, "FM4") == 0 && std::strcmp(d.name, "FM4") == 0);
    CHECK(machine_by_key("fm4") == &d);
    CHECK(d.category == MachineCategory::Synth);
    CHECK(machine_has(MachineId::Fm4, kMachChord) && machine_has(MachineId::Fm4, kMachPoly));
    CHECK(!machine_has(MachineId::Fm4, kMachOwnFilter));   // the chain's filter is its filter
    CHECK(d.params[3].target == kTgtChord);
    CHECK((d.tags & kTagFm) != 0);
    // The knobs' bytes decode to the step the screen names.
    const ParamDef& alg = param_def(MachineId::Fm4, 0);
    CHECK(alg.steps == mach::kFm4Algorithms);
    for (int i = 0; i < alg.steps; i++) CHECK(mach::fm4_algorithm(param_byte(alg, param_value_of_index(alg, i))) == i);
    for (int id : {1, 2, 7}) {
        const ParamDef& r = param_def(MachineId::Fm4, id);
        CHECK(r.steps == mach::kFm4Ratios);
        for (int i = 0; i < r.steps; i++) CHECK(mach::fm4_ratio_index(param_byte(r, param_value_of_index(r, i))) == i);
    }
    CHECK(mach::kFm4RatioTable[mach::fm4_ratio_index(param_byte(param_def(MachineId::Fm4, 1), param_def(MachineId::Fm4, 1).def))] == 1.0f);
    // Text: "x1", the algorithm's wiring, a decay in ms.
    char t[16];
    param_text(MachineId::Fm4, 1, param_def(MachineId::Fm4, 1).def, t, sizeof t);
    CHECK(std::strcmp(t, "x1") == 0);
    param_text(MachineId::Fm4, 0, param_value_of_index(alg, 4), t, sizeof t);
    CHECK(std::strcmp(t, "4>3, 2>1") == 0);
    // Carriers.
    CHECK(mach::fm4_carriers(0) == 1 && mach::fm4_carriers(4) == 2 && mach::fm4_carriers(5) == 3 && mach::fm4_carriers(7) == 4);
    CHECK(mach::fm4_is_carrier(4, 2) && !mach::fm4_is_carrier(4, 1) && mach::fm4_is_carrier(7, 3));
    // Curves at their ends.
    CHECK(std::fabs(mach::fm4_decay_seconds(0) - 0.010f) < 1e-5f && std::fabs(mach::fm4_decay_seconds(127) - 8.0f) < 0.01f);
    CHECK(std::fabs(mach::fm4_release_seconds(127) - 8.0f) < 0.01f);
    CHECK(std::fabs(mach::fm4_attack_seconds(127) - 5.0f) < 0.01f);
    CHECK(mach::fm4_index_turns(0) == 0.0f && std::fabs(mach::fm4_index_turns(127) - mach::kFm4IndexMax) < 1e-5f);
    // The ceiling falls with the modulator's pitch, to nothing near Nyquist.
    CHECK(mach::fm4_index_ceiling(100.0f / kRate) == mach::kFm4IndexMax);
    CHECK(mach::fm4_index_ceiling(8000.0f / kRate) < 0.3f && mach::fm4_index_ceiling(0.45f) < 1e-4f && mach::fm4_index_ceiling(0.46f) == 0.0f);   // 0.45: the edge, a reciprocal's rounding (ARM) leaves ~1e-7
    // The chain's cap (STRATA's fm_index_cap): a stack's bands multiply, so its cap is lower
    // than two pairs' and falls with the key; an additive algorithm has nothing to cap; a
    // modulator past 0.45 of the rate gets no index, unless TILT leaves it out.
    const auto all = [](float hz, float out[4]) { for (int k = 0; k < 4; k++) out[k] = hz / kRate; };
    float a4[4], c6[4], c3[4];
    all(440.0f, a4);
    all(1046.5f, c6);
    all(130.8f, c3);
    const float stack_a4 = mach::fm4_index_cap(0, a4, 1.0f, 0.0f, mach::kFm4BandLimit);
    std::printf("chain cap: stack C3 %.3f A4 %.3f C6 %.3f, pairs A4 %.3f turns\n",
                mach::fm4_index_cap(0, c3, 1.0f, 0.0f, mach::kFm4BandLimit), stack_a4,
                mach::fm4_index_cap(0, c6, 1.0f, 0.0f, mach::kFm4BandLimit),
                mach::fm4_index_cap(4, a4, 1.0f, 0.0f, mach::kFm4BandLimit));
    CHECK(stack_a4 > 0.4f && stack_a4 < 0.7f);
    CHECK(mach::fm4_index_cap(0, c6, 1.0f, 0.0f, mach::kFm4BandLimit) < stack_a4);
    CHECK(mach::fm4_index_cap(0, c3, 1.0f, 0.0f, mach::kFm4BandLimit) > stack_a4);
    CHECK(mach::fm4_index_cap(4, a4, 1.0f, 0.0f, mach::kFm4BandLimit) > stack_a4);
    CHECK(mach::fm4_index_cap(0, a4, 0.5f, 0.0f, mach::kFm4BandLimit) > stack_a4);   // a mellow tilt
    CHECK(mach::fm4_index_cap(0, a4, 1.0f, 0.2f, mach::kFm4BandLimit) < stack_a4);   // feedback widens op 4
    CHECK(mach::fm4_index_cap(7, c6, 1.0f, 0.0f, mach::kFm4BandLimit) == mach::kFm4IndexMax);
    const float high4[4] = {440.0f / kRate, 440.0f / kRate, 440.0f / kRate, 0.46f};
    CHECK(mach::fm4_index_cap(4, high4, 1.0f, 0.0f, mach::kFm4BandLimit) == 0.0f);
    CHECK(mach::fm4_index_cap(4, high4, 0.0f, 0.0f, mach::kFm4BandLimit) > 0.0f);
}

void test_factory_presets() {
    const MachineId m = MachineId::Fm4;
    const int n = factory_preset_count(m);
    CHECK(n >= 8);
    CHECK(std::strcmp(factory_preset_name(m, 0), "INIT") == 0);
    double ref = 0.0;
    for (int i = 0; i < n; i++) {
        const char* name = factory_preset_name(m, i);
        CHECK(name[0] != 0 && std::strlen(name) <= 12);
        for (int k = 0; k < i; k++) CHECK(std::strcmp(factory_preset_name(m, k), name) != 0);
        Preset p;
        CHECK(factory_preset(m, i, p));
        CHECK(p.nvoice <= kVoiceBytes);
        const mach::TrackParams tp = preset_bytes(m, p);
        Fm4* f = make_fm(tp);
        // A C3 chord's worth (three notes) held half a second, then let go.
        for (int k : {48, 55, 63}) f->trigger(note(k, 100, uint32_t(kRate / 2)));
        const std::vector<float> out = render(*f, int(kRate * 1.5f));
        const double r = rms(out, 0, size_t(kRate / 2));
        std::printf("FM4 %-12s rms %.3f peak %.3f\n", name, r, double(peak(out)));
        CHECK(finite(out));
        CHECK(r > 0.005);
        CHECK(peak(out) < 2.0f);
        if (i == 0) ref = r;
        delete f;
    }
    CHECK(ref > 0.0);
}

void test_pitch_and_index() {
    mach::TrackParams tp = default_bytes(MachineId::Fm4);
    tp.v[mach::kFm4Index] = 0;     // no modulation: operator 1 alone, a sine
    tp.v[mach::kFm4Sustain] = 127;
    Fm4* f = make_fm(tp);
    f->trigger(note(69, 100, kLong));
    std::vector<float> out = render(*f, int(kRate));
    const double hz = crossing_hz(out, 4410, 44100);
    std::printf("pitch: A4 at %.2f Hz, brightness %.4f\n", hz, brightness(out, 4410, 44100));
    CHECK(std::fabs(hz - 440.0) < 1.0);
    const double pure = brightness(out, 4410, 44100);
    CHECK(std::fabs(pure - 2.0 * std::sin(M_PI * 440.0 / kRate)) < 0.01);   // a sine's
    delete f;

    // INDEX up: brighter, at the same pitch (under the chain's cap, about 0.54 turns here).
    double last = pure;
    for (int idx : {30, 50, 64}) {
        tp.v[mach::kFm4Index] = uint8_t(idx);
        tp.v[mach::kFm4ModSustain] = 127;   // the index held, so the whole window is at its peak
        Fm4* g = make_fm(tp);
        g->trigger(note(69, 100, kLong));
        out = render(*g, int(kRate));
        const double b = brightness(out, 4410, 44100);
        std::printf("INDEX %3d: brightness %.4f\n", idx, b);
        CHECK(b > last * 1.05);
        last = b;
        delete g;
    }

    // The index envelope: MOD DECAY short, MOD SUS 0: bright at the strike, a sine a second later.
    tp.v[mach::kFm4Index] = 100;
    tp.v[mach::kFm4ModSustain] = 0;
    tp.v[mach::kFm4ModDecay] = 40;
    Fm4* h = make_fm(tp);
    h->trigger(note(57, 100, kLong));
    out = render(*h, int(kRate));
    const double early = brightness(out, 100, 2205), late = brightness(out, 33075, 44100);
    std::printf("index envelope: brightness %.4f early, %.4f late\n", early, late);
    CHECK(early > 2.0 * late);
    CHECK(std::fabs(late - 2.0 * std::sin(M_PI * 220.0 / kRate)) < 0.01);
    delete h;

    // KEYTRACK: two octaves over middle C at KTR 127 the index is a quarter, so the note is
    // duller than with KTR 0; at middle C and under it changes nothing.
    tp.v[mach::kFm4Index] = 50;
    tp.v[mach::kFm4ModSustain] = 127;
    double kt_b[2][2] = {};
    for (int kt = 0; kt < 2; kt++) {
        tp.v[mach::kFm4KeyTrack] = uint8_t(kt ? 127 : 0);
        for (int n = 0; n < 2; n++) {
            Fm4* g = make_fm(tp);
            g->trigger(note(n ? 84 : 48, 100, kLong));
            out = render(*g, int(kRate));
            kt_b[kt][n] = brightness(out, 4410, 44100);
            delete g;
        }
    }
    std::printf("keytrack: C3 %.4f / %.4f, C6 %.4f / %.4f (KTR 0 / 127)\n", kt_b[0][0], kt_b[1][0], kt_b[0][1], kt_b[1][1]);
    CHECK(std::fabs(kt_b[0][0] - kt_b[1][0]) < 1e-6);
    CHECK(kt_b[1][1] < 0.8 * kt_b[0][1]);
    tp.v[mach::kFm4KeyTrack] = 0;

    // Every algorithm, ratios at both ends, high notes, full index and feedback: finite, bounded.
    float worst_peak = 0.0f;
    for (int a = 0; a < mach::kFm4Algorithms; a++) {
        for (int ratio : {0, 127}) {
            mach::TrackParams q = default_bytes(MachineId::Fm4);
            q.v[mach::kFm4Alg] = uint8_t(16 * a + 8);
            q.v[mach::kFm4RatioA] = q.v[mach::kFm4RatioB] = q.v[mach::kFm4RatioC] = uint8_t(ratio);
            q.v[mach::kFm4Index] = 127;
            q.v[mach::kFm4Feedback] = 127;
            q.v[mach::kFm4Tilt] = 127;
            q.v[mach::kFm4Sustain] = 127;
            q.v[mach::kFm4ModSustain] = 127;
            Fm4* g = make_fm(q);
            for (int k : {24, 60, 96, 120}) g->trigger(note(k, 127, kLong));
            out = render(*g, 8192);
            CHECK(finite(out));
            worst_peak = std::fmax(worst_peak, peak(out));
            CHECK(peak(out) < 3.0f);   // four notes at full velocity
            CHECK(rms(out) > 0.01);
            delete g;
        }
    }
    std::printf("every algorithm at full index, four notes: peak %.3f\n", double(worst_peak));
    // FEEDBACK on the additive algorithm turns operator 4's sine into something brighter.
    mach::TrackParams q = default_bytes(MachineId::Fm4);
    q.v[mach::kFm4Alg] = 120;
    q.v[mach::kFm4Sustain] = 127;
    double b0 = 0.0;
    for (int fb : {0, 127}) {
        q.v[mach::kFm4Feedback] = uint8_t(fb);
        Fm4* g = make_fm(q);
        g->trigger(note(57, 100, kLong));
        out = render(*g, 22050);
        const double b = brightness(out, 2205, 22050);
        std::printf("FEEDBACK %3d: brightness %.4f\n", fb, b);
        if (fb == 0) b0 = b;
        else CHECK(b > 1.2 * b0);
        delete g;
    }
}

void test_envelopes_and_clicks() {
    // SUS 0: a one-shot whose length is DECAY, even with no gate.
    mach::TrackParams tp = default_bytes(MachineId::Fm4);
    tp.v[mach::kFm4Decay] = 40;   // ~80 ms
    Fm4* f = make_fm(tp);
    f->trigger(note(60));
    render(*f, int(kRate));
    CHECK(!f->active());
    delete f;

    // SUS up: held for the gate, then the release.
    tp.v[mach::kFm4Sustain] = 100;
    tp.v[mach::kFm4Release] = 30;   // ~35 ms
    f = make_fm(tp);
    f->trigger(note(60, 100, uint32_t(kRate / 2)));
    std::vector<float> out = render(*f, int(kRate * 0.45f));
    CHECK(f->active() && rms(out, size_t(kRate * 0.35f), size_t(kRate * 0.45f)) > 0.02);
    render(*f, int(kRate * 0.4f));
    CHECK(!f->active());
    delete f;

    // KEYS: held (no gate), let go by NoteOff.
    f = make_fm(tp);
    Trig held = note(60);
    held.held = true;
    f->trigger(held);
    render(*f, 22050);
    CHECK(f->active());
    f->release(60);
    render(*f, 22050);
    CHECK(!f->active());
    delete f;

    // Retriggering a sounding note, and the voice budget's choke: no step bigger than the
    // waveform's own slope allows.
    tp.v[mach::kFm4Sustain] = 127;
    tp.v[mach::kFm4Index] = 0;
    f = make_fm(tp);
    f->trigger(note(48, 100, kLong));
    std::vector<float> a = render(*f, 4096);
    Trig again = note(48, 100, kLong);
    again.frame = 30;
    f->trigger(again);
    std::vector<float> b = render(*f, 4096);
    float worst = 0.0f;
    for (size_t i = 1; i < b.size(); i++) worst = std::fmax(worst, std::fabs(b[i] - b[i - 1]));
    worst = std::fmax(worst, std::fabs(b[0] - a.back()));
    const float slope = 2.0f * float(M_PI) * 130.8f / kRate * peak(a) * 1.5f;
    std::printf("retrigger: largest step %.4f (a sine's slope %.4f)\n", double(worst), double(slope));
    CHECK(worst < slope);
    int slot = -1;
    for (int i = 0; i < Fm4::kVoices; i++)
        if (f->voice_note(i) == 48) slot = i;
    CHECK(slot >= 0);
    f->choke(slot);
    std::vector<float> c = render(*f, 512);
    worst = std::fabs(c[0] - b.back());
    for (size_t i = 1; i < c.size(); i++) worst = std::fmax(worst, std::fabs(c[i] - c[i - 1]));
    CHECK(worst < slope);
    CHECK(rms(c, 256, 512) < 1e-4);   // gone within ~3 ms
    CHECK(!f->active());
    delete f;
}

void test_engine() {
    Engine* e = make_engine(false);
    MachineBank& bank = e->machine_bank();
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Fm4)));
    e->command(cmd(Cmd::SetParam, 0, 0, 14, 0, 0, 0.5f));   // RELEASE, ~200 ms
    e->command(cmd(Cmd::SetParam, 0, 0, 13, 0, 0, 0.8f));   // SUSTAIN
    const ParamDef& chord = param_def(MachineId::Fm4, 3);
    e->command(cmd(Cmd::SetParam, 0, 0, 3, 0, 0, param_value_of_index(chord, 3)));   // MIN7
    run_blocks(*e, 2);
    static float buf[2 * Engine::kBlock];
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 60, 110));
    float pk = 0.0f;
    for (int b = 0; b < 100; b++) {
        e->render(buf, Engine::kBlock);
        for (int i = 0; i < 2 * Engine::kBlock; i++) pk = std::fmax(pk, std::fabs(buf[i]));
    }
    std::printf("engine: FM4 MIN7 chord, %d voices, peak %.3f\n", bank.track(0).fm4.busy_voices(), double(pk));
    CHECK(bank.track(0).fm4.busy_voices() == 4);
    CHECK(pk > 0.01f && pk < 1.5f);
    e->command(cmd(Cmd::NoteOff, 0, 0, 0, 60));   // the key lets the whole chord go
    run_blocks(*e, 400);
    CHECK(bank.track(0).fm4.busy_voices() == 0);

    // One budget across VA POLY and FM4: never more than 16 voices between them.
    e->command(cmd(Cmd::SetMachine, 1, 0, 0, int(MachineId::VaPoly)));
    e->command(cmd(Cmd::SetParam, 1, 0, 3, 0, 0, param_value_of_index(param_def(MachineId::VaPoly, 3), 3)));
    e->command(cmd(Cmd::SetParam, 1, 0, 14, 0, 0, 0.9f));   // VA POLY SUSTAIN
    run_blocks(*e, 2);
    int most = 0;
    for (int k = 0; k < 8; k++) {
        e->command(cmd(Cmd::NoteOn, 0, 0, 0, 48 + k, 100));
        e->command(cmd(Cmd::NoteOn, 1, 0, 0, 60 + k, 100));
        run_blocks(*e, 6);
        const int n = bank.budget_poly(MachineId::Fm4, 0)->budget_voices() +
                      bank.budget_poly(MachineId::VaPoly, 1)->budget_voices();
        most = n > most ? n : most;
    }
    std::printf("engine: FM4 + VA POLY voices at most %d of %d\n", most, Engine::kPolyMaxVoices);
    CHECK(most <= Engine::kPolyMaxVoices && most >= 12);
    CHECK(bank.budget_poly(MachineId::Kick, 0) == nullptr && bank.budget_poly(MachineId::Wave, 0) == nullptr);

    // No allocation on the audio path: notes, chords, every algorithm, a machine switch, tempo.
    e->command(cmd(Cmd::Stop));
    e->command(cmd(Cmd::Stop));
    run_blocks(*e, 50);
    g_allocs = 0;
    g_forbid = true;
    for (int i = 0; i < 600; i++) {
        if (i % 40 == 0) e->command(cmd(Cmd::SetParam, 0, 0, 0, 0, 0, float((i / 40) % 8) / 8.0f + 0.06f));
        if (i % 30 == 0) e->command(cmd(Cmd::SetParam, 0, 0, 3, 0, 0, float((i / 30) % 10) / 10.0f + 0.05f));
        if (i % 3 == 0) e->command(cmd(Cmd::NoteOn, 0, 0, 0, 36 + (i * 7) % 48, 30 + i % 90));
        if (i % 5 == 0) e->command(cmd(Cmd::NoteOff, 0, 0, 0, 36 + (i * 3) % 48));
        if (i == 300) e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Kick)));
        if (i == 320) e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Fm4)));
        if (i == 400) e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 97.0f));
        e->render(buf, Engine::kBlock);
    }
    g_forbid = false;
    std::printf("engine: allocations on the audio path with FM4: %d\n", g_allocs);
    CHECK(g_allocs == 0);
    delete e;
}

}  // namespace

int main() {
    test_registry();
    test_factory_presets();
    test_pitch_and_index();
    test_envelopes_and_clicks();
    test_engine();
    return finish("test_machines_fm4");
}
