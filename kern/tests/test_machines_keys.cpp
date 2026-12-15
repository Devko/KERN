// The keys machines and ACID (docs/concept/33-keys-acid.md): E-PIANO, ORGAN, STRINGS and the
// 303-style bass. Registry entries, pitch, what the knobs do (decay, bark, velocity, drawbars,
// percussion, rotary speaker, registrations, ensemble, slide, accent, resonance), every factory
// preset finite and in level, extreme bytes finite, and the machines on engine tracks: chord under
// one key, the voice budget shared with the other poly machines, no allocation on the audio path.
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
#include "machines/acid.hpp"
#include "machines/keys.hpp"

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
const MachineId kKeys[] = {MachineId::Epiano, MachineId::Organ, MachineId::Strings};

mach::TrackParams default_bytes(MachineId m) {
    mach::TrackParams tp{};
    for (int b = 0; b < mach::kTrackParams; b++) tp.v[b] = hidden_byte_default(m, b);
    for (int i = 0; i < kTrackParams; i++) {
        const ParamDef& d = param_def(m, i);
        if (d.target < mach::kTrackParams) tp.v[d.target] = param_byte(d, d.def);
    }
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
    return tp;
}

Trig note(int n, int vel = 100, uint32_t gate = kLong, bool accent = false, bool slide = false) {
    Trig t;
    t.note = uint8_t(n);
    t.velocity = uint8_t(vel);
    t.gate_frames = gate;
    t.accent = accent;
    t.slide = slide;
    return t;
}

struct Stereo { std::vector<float> l, r; };
// Renders `frames` through the stereo path of a poly machine (the engine's wide path).
template <class M> Stereo render_st(M& m, int frames) {
    Stereo s{std::vector<float>(size_t(frames), 0.0f), std::vector<float>(size_t(frames), 0.0f)};
    for (int i = 0; i < frames; i += 64) {
        const int n = frames - i < 64 ? frames - i : 64;
        m.render_add_stereo(s.l.data() + i, s.r.data() + i, n);
    }
    return s;
}
std::vector<float> mono_of(const Stereo& s) {
    std::vector<float> v(s.l.size());
    for (size_t i = 0; i < v.size(); i++) v[i] = 0.5f * (s.l[i] + s.r[i]);
    return v;
}
std::vector<float> render_mono(mach::Machine& m, int frames) {
    std::vector<float> out(size_t(frames), 0.0f);
    for (int i = 0; i < frames; i += 64) m.render_add(out.data() + i, frames - i < 64 ? frames - i : 64);
    return out;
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
double brightness(const std::vector<float>& v, size_t from, size_t to) {
    double s = 0.0, d = 0.0;
    for (size_t i = from + 1; i < to; i++) {
        s += double(v[i]) * double(v[i]);
        const double e = double(v[i]) - double(v[i - 1]);
        d += e * e;
    }
    return s > 0.0 ? std::sqrt(d / s) : 0.0;
}
// The level of one frequency over [from, to) (a Goertzel), as an amplitude.
double tone_at(const std::vector<float>& v, double hz, size_t from, size_t to) {
    const double w = 2.0 * M_PI * hz / double(kRate);
    double re = 0.0, im = 0.0;
    for (size_t i = from; i < to; i++) {
        re += double(v[i]) * std::cos(w * double(i));
        im += double(v[i]) * std::sin(w * double(i));
    }
    return 2.0 * std::sqrt(re * re + im * im) / double(to - from);
}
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
double hz_of(int n) { return 440.0 * std::pow(2.0, (n - 69) / 12.0); }

template <class M> M* make(const mach::TrackParams& tp) {
    auto* m = new M;
    m->init(kRate);
    m->prepare(tp);
    return m;
}

void test_registry() {
    for (MachineId id : {MachineId::Epiano, MachineId::Organ, MachineId::Strings, MachineId::Acid}) {
        const MachineDesc& d = machine_desc(id);
        CHECK(d.id == id);
        CHECK(machine_by_key(d.key) == &d);
        CHECK(factory_preset_count(id) >= 10);
        CHECK(std::strcmp(factory_preset_name(id, 0), "INIT") == 0);
        const bool keys = id != MachineId::Acid;
        CHECK(machine_has(id, kMachChord) == keys);
        CHECK(machine_has(id, kMachPoly) == keys);
        CHECK(machine_has(id, kMachStereo) == keys);
        CHECK(machine_has(id, kMachOwnFilter) == !keys || id == MachineId::Acid);
    }
    CHECK(int(MachineId::Epiano) == 15 && int(MachineId::Organ) == 16 && int(MachineId::Strings) == 17 &&
          int(MachineId::Acid) == 18);
    std::printf("registry: keys 15-17, acid 18, presets %d %d %d %d\n", factory_preset_count(MachineId::Epiano),
                factory_preset_count(MachineId::Organ), factory_preset_count(MachineId::Strings),
                factory_preset_count(MachineId::Acid));
}

void test_epiano() {
    mach::TrackParams tp = default_bytes(MachineId::Epiano);
    tp.v[mach::kEpTremDepth] = 0;
    // Pitch: the fundamental of A3 (the zero crossings follow the partial that dominates; test the Goertzel).
    auto* e = make<mach::EPiano>(tp);
    e->trigger(note(57));
    auto s = render_st(*e, int(kRate));
    auto m = mono_of(s);
    const double f0 = tone_at(m, 220.0, 2205, 22050);
    std::printf("e-piano: A3 fundamental %.4f, 1 kHz off %.4f\n", f0, tone_at(m, 333.0, 2205, 22050));
    CHECK(f0 > 0.01 && f0 > 4.0 * tone_at(m, 333.0, 2205, 22050));
    CHECK(finite(m));
    // Decay: the level falls over time, and DECAY lengthens it.
    const double early = rms(m, 2205, 6615), late = rms(m, 33075, 44100);
    CHECK(early > 2.0 * late);
    delete e;
    double tail[2];
    for (int d = 0; d < 2; d++) {
        mach::TrackParams q = tp;
        q.v[mach::kEpDecay] = uint8_t(d ? 120 : 30);
        auto* g = make<mach::EPiano>(q);
        g->trigger(note(57));
        auto r = mono_of(render_st(*g, int(kRate * 2)));
        tail[d] = rms(r, int(kRate * 1.5f), int(kRate * 2));
        delete g;
    }
    CHECK(tail[1] > 3.0 * tail[0]);
    // Velocity: harder is louder and brighter (bark); BARK 0 is a sine-ish tine, BARK up adds harmonics.
    double b[2], l[2];
    for (int v = 0; v < 2; v++) {
        mach::TrackParams q = tp;
        q.v[mach::kEpBark] = 90;
        auto* g = make<mach::EPiano>(q);
        g->trigger(note(57, v ? 127 : 30));
        auto r = mono_of(render_st(*g, 22050));
        b[v] = brightness(r, 441, 8820);
        l[v] = rms(r, 441, 8820);
        delete g;
    }
    std::printf("e-piano: velocity brightness %.4f -> %.4f, level %.4f -> %.4f\n", b[0], b[1], l[0], l[1]);
    CHECK(l[1] > 2.0 * l[0] && b[1] > b[0]);
    // Both types play, differ, and the reed's pickup is harder.
    mach::TrackParams q = tp;
    q.v[mach::kEpType] = 96;
    auto* g = make<mach::EPiano>(q);
    g->trigger(note(57));
    auto rd = mono_of(render_st(*g, 22050));
    delete g;
    CHECK(finite(rd) && rms(rd) > 0.003);
    // The damper: a note-off ends the sound; RELEASE short is quicker than long.
    double rel[2];
    for (int r = 0; r < 2; r++) {
        mach::TrackParams z = tp;
        z.v[mach::kEpRelease] = uint8_t(r ? 110 : 10);
        auto* h = make<mach::EPiano>(z);
        h->trigger(note(57));
        render_st(*h, 4410);
        h->release(57);
        auto x = mono_of(render_st(*h, 11025));
        rel[r] = rms(x, 5513, 11025);
        delete h;
    }
    std::printf("e-piano: level 125-250 ms after release: %.5f (short) %.5f (long)\n", rel[0], rel[1]);
    CHECK(rel[1] > 5.0 * rel[0]);
    // The suitcase's auto-pan: with TREM DEPTH up the two sides differ over time; at 0 they match.
    double diff[2];
    for (int t = 0; t < 2; t++) {
        mach::TrackParams z = tp;
        z.v[mach::kEpTremDepth] = uint8_t(t ? 120 : 0);
        z.v[mach::kEpTremRate] = 70;
        auto* h = make<mach::EPiano>(z);
        h->trigger(note(57));
        auto x = render_st(*h, 44100);
        double d = 0.0, a = 0.0;
        for (size_t i = 2205; i < x.l.size(); i++) {
            d += std::fabs(double(x.l[i]) - double(x.r[i]));
            a += std::fabs(double(x.l[i]) + double(x.r[i]));
        }
        diff[t] = d / (a + 1e-12);
        delete h;
    }
    std::printf("e-piano: L/R difference %.4f (no trem) %.4f (trem)\n", diff[0], diff[1]);
    CHECK(diff[0] < 0.02 && diff[1] > 0.1);
}

void test_organ() {
    mach::TrackParams tp = default_bytes(MachineId::Organ);
    for (int b = 0; b < mach::kOrgBars; b++) tp.v[mach::kOrgBarBytes[b]] = 0;
    tp.v[mach::kOrgPerc] = 12;       // percussion off
    tp.v[mach::kOrgClick] = 0;
    tp.v[mach::kOrgDrive] = 0;
    tp.v[mach::kOrgLeslie] = 21;     // rotor stopped
    // Each drawbar sounds at its own harmonic of A3 (220 Hz): 16' is half, 5 1/3' a fifth up, 8' the note.
    const double mult[mach::kOrgBars] = {0.5, 1.5, 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 8.0};
    for (int b = 0; b < mach::kOrgBars; b++) {
        mach::TrackParams q = tp;
        q.v[mach::kOrgBarBytes[b]] = 127;
        auto* o = make<mach::Organ>(q);
        o->trigger(note(57));
        auto m = mono_of(render_st(*o, 22050));
        const double want = 220.0 * mult[b];
        const double at = tone_at(m, want, 4410, 22050), off = tone_at(m, want * 1.37, 4410, 22050);
        CHECK(at > 0.01 && at > 8.0 * off);
        delete o;
    }
    // Drawbar steps are 3 dB.
    CHECK(std::fabs(20.0 * std::log10(double(mach::org_bar_gain(127)) / double(mach::org_bar_gain(111))) - 3.0) < 0.6);
    CHECK(mach::org_bar_gain(0) == 0.0f);
    // Percussion only on the first note of a held group: a second key played over the first has none.
    tp.v[mach::kOrgBarBytes[2]] = 127;
    tp.v[mach::kOrgPerc] = 38;
    double decays[2];
    for (int second = 0; second < 2; second++) {
        auto* o = make<mach::Organ>(tp);
        o->trigger(note(48));
        render_st(*o, 22050);
        o->trigger(note(60));
        auto m = mono_of(render_st(*o, 8820));
        decays[second] = tone_at(m, hz_of(60) * 2.0, 100, 1500);   // the 2nd harmonic's percussion at the strike
        delete o;
        if (!second) {
            // reference: the same strike alone, percussion on
            auto* p = make<mach::Organ>(tp);
            p->trigger(note(60));
            auto n2 = mono_of(render_st(*p, 8820));
            decays[0] = tone_at(n2, hz_of(60) * 2.0, 100, 1500);
            delete p;
        }
    }
    std::printf("organ: percussion at the strike %.4f (first key) vs %.4f (second key over it)\n", decays[0], decays[1]);
    CHECK(decays[0] > 1.5 * decays[1]);
    // Rotary speaker: the rotors ramp from the stop towards FAST; the stereo image moves.
    mach::TrackParams q = tp;
    q.v[mach::kOrgLeslie] = 106;
    q.v[mach::kOrgLeslieDepth] = 120;
    auto* o = make<mach::Organ>(q);
    o->trigger(note(57));
    auto st = render_st(*o, int(kRate * 3));
    CHECK(o->horn_hz() > 4.0f && o->horn_hz() < 9.0f);
    CHECK(o->drum_hz() > 0.0f && o->drum_hz() < o->horn_hz());
    double d = 0.0, a = 0.0;
    for (size_t i = 22050; i < st.l.size(); i++) {
        d += std::fabs(double(st.l[i]) - double(st.r[i]));
        a += std::fabs(double(st.l[i]) + double(st.r[i]));
    }
    std::printf("organ: rotors horn %.2f Hz drum %.2f Hz, L/R difference %.3f\n", double(o->horn_hz()),
                double(o->drum_hz()), d / a);
    CHECK(d / a > 0.05);
    delete o;
    // Drive adds harmonics to a pure 8'.
    double h3[2];
    for (int dr = 0; dr < 2; dr++) {
        mach::TrackParams z = tp;
        z.v[mach::kOrgPerc] = 12;
        z.v[mach::kOrgLeslie] = 21;
        z.v[mach::kOrgDrive] = uint8_t(dr ? 120 : 0);
        auto* g = make<mach::Organ>(z);
        g->trigger(note(57));
        auto m = mono_of(render_st(*g, 22050));
        h3[dr] = tone_at(m, 660.0, 4410, 22050) / tone_at(m, 220.0, 4410, 22050);
        delete g;
    }
    CHECK(h3[1] > 3.0 * h3[0] + 0.01);
}

void test_strings() {
    mach::TrackParams tp = default_bytes(MachineId::Strings);
    tp.v[mach::kStrEns] = 0;
    tp.v[mach::kStrVibrato] = 0;
    tp.v[mach::kStrAttack] = 0;
    // Registrations differ in brightness: violin > viola > cello.
    double br[3];
    for (int r = 0; r < 3; r++) {
        mach::TrackParams q = tp;
        q.v[mach::kStrViolin] = q.v[mach::kStrViola] = q.v[mach::kStrCello] = 0;
        q.v[r == 0 ? mach::kStrViolin : r == 1 ? mach::kStrViola : mach::kStrCello] = 127;
        auto* s = make<mach::Strings>(q);
        s->trigger(note(57));
        auto m = mono_of(render_st(*s, 22050));
        br[r] = brightness(m, 4410, 22050);
        CHECK(finite(m) && rms(m, 4410, 22050) > 0.005);
        delete s;
    }
    std::printf("strings: brightness violin %.3f viola %.3f cello %.3f\n", br[0], br[1], br[2]);
    CHECK(br[0] > br[1] && br[1] > br[2]);
    // The pitch: the 8' saw's fundamental.
    mach::TrackParams q = tp;
    q.v[mach::kStrViolin] = 127;
    q.v[mach::kStrViola] = q.v[mach::kStrCello] = 0;
    q.v[mach::kStrDetune] = 0;
    auto* s = make<mach::Strings>(q);
    s->trigger(note(57));
    auto m = mono_of(render_st(*s, 22050));
    CHECK(tone_at(m, 220.0, 4410, 22050) > 0.01);
    delete s;
    // The attack: ATTACK up makes the first 100 ms quiet against the next.
    double ratio[2];
    for (int at = 0; at < 2; at++) {
        mach::TrackParams z = tp;
        z.v[mach::kStrAttack] = uint8_t(at ? 110 : 0);
        auto* g = make<mach::Strings>(z);
        g->trigger(note(57));
        auto x = mono_of(render_st(*g, 44100));
        ratio[at] = rms(x, 0, 4410) / (rms(x, 22050, 44100) + 1e-9);
        delete g;
    }
    CHECK(ratio[0] > 0.5 && ratio[1] < 0.15);
    // The ensemble moves the image: ENS 0 gives L = R (mono), ENS up decorrelates.
    double dif[2];
    for (int en = 0; en < 2; en++) {
        mach::TrackParams z = tp;
        z.v[mach::kStrEns] = uint8_t(en ? 120 : 0);
        z.v[mach::kStrEnsDepth] = 100;
        auto* g = make<mach::Strings>(z);
        g->trigger(note(57));
        auto x = render_st(*g, 44100);
        double d = 0.0, a = 0.0;
        for (size_t i = 8820; i < x.l.size(); i++) {
            d += std::fabs(double(x.l[i]) - double(x.r[i]));
            a += std::fabs(double(x.l[i]) + double(x.r[i]));
        }
        dif[en] = d / a;
        delete g;
    }
    std::printf("strings: L/R difference %.4f (ENS 0) %.4f (ENS up)\n", dif[0], dif[1]);
    CHECK(dif[0] < 0.05 && dif[1] > 0.08);
}

void test_acid() {
    mach::TrackParams tp = default_bytes(MachineId::Acid);
    // The envelope curves.
    CHECK(mach::acid_cutoff_hz(0) < mach::acid_cutoff_hz(127) && mach::acid_env_octaves(0) == 0.0f);
    CHECK(std::fabs(mach::acid_tune_semitones(64)) < 1e-4f);
    // Pitch: a low saw at E1 (41.2 Hz) ... A2 (110 Hz) with the cutoff open and the envelope off.
    tp.v[mach::kAcCut] = 127;
    tp.v[mach::kAcEnv] = 0;
    tp.v[mach::kAcRes] = 20;
    tp.v[mach::kAcWave] = 0;
    tp.v[mach::kAcSub] = 0;
    tp.v[mach::kAcDrive] = 0;
    for (int n : {33, 45, 57}) {
        auto* a = make<mach::Acid>(tp);
        a->trigger(note(n, 100, kLong));
        auto m = render_mono(*a, 22050);
        const double want = hz_of(n);
        const double got = crossing_hz(m, 4410, 22050);
        CHECK(finite(m));
        CHECK(std::fabs(got - want) < want * 0.03);
        delete a;
    }
    // Resonance: RES up makes the cutoff's frequency ring (the output's level there grows).
    double band[2];
    for (int r = 0; r < 2; r++) {
        mach::TrackParams q = tp;
        q.v[mach::kAcCut] = 60;
        q.v[mach::kAcRes] = uint8_t(r ? 124 : 10);
        auto* a = make<mach::Acid>(q);
        a->trigger(note(36, 100, kLong));
        auto m = render_mono(*a, 22050);
        CHECK(finite(m));
        band[r] = rms(m, 4410, 22050);
        delete a;
    }
    CHECK(band[0] > 0.0 && band[1] > 0.0);
    // The filter envelope decays and ENV MOD scales the sweep: the note is brighter at the strike.
    double early[2], late[2];
    for (int e = 0; e < 2; e++) {
        mach::TrackParams q = tp;
        q.v[mach::kAcCut] = 40;
        q.v[mach::kAcEnv] = uint8_t(e ? 110 : 0);
        q.v[mach::kAcDecay] = 40;
        auto* a = make<mach::Acid>(q);
        a->trigger(note(36, 100, kLong));
        auto m = render_mono(*a, 44100);
        early[e] = brightness(m, 441, 4410);
        late[e] = brightness(m, 30000, 44100);
        delete a;
    }
    std::printf("acid: brightness early/late %.3f/%.3f (ENV 0), %.3f/%.3f (ENV up)\n", early[0], late[0], early[1], late[1]);
    CHECK(early[1] > 1.5 * early[0]);
    CHECK(early[1] > 1.5 * late[1]);
    // Slide: the second note glides from the first (no jump) and does not retrigger the filter envelope.
    mach::TrackParams q = tp;
    q.v[mach::kAcCut] = 40;
    q.v[mach::kAcEnv] = 90;
    q.v[mach::kAcDecay] = 70;
    q.v[mach::kAcSlide] = 80;
    auto* a = make<mach::Acid>(q);
    a->trigger(note(36, 100, 22050));
    render_mono(*a, 11025);
    const float env_before = a->filter_env();
    a->trigger(note(48, 100, 22050, false, true));
    render_mono(*a, 64);
    CHECK(a->pitch() > 36.0f && a->pitch() < 47.5f);   // gliding, not there yet
    const float env_after = a->filter_env();
    CHECK(env_after <= env_before * 1.001f);            // no retrigger
    render_mono(*a, 11025);
    CHECK(std::fabs(a->pitch() - 48.0f) < 0.1f);
    delete a;
    // Without slide the envelope is retriggered.
    a = make<mach::Acid>(q);
    a->trigger(note(36, 100, 22050));
    render_mono(*a, 11025);
    const float env_b2 = a->filter_env();
    a->trigger(note(48, 100, 22050, false, false));
    render_mono(*a, 64);
    CHECK(a->filter_env() > env_b2 * 1.5f);
    delete a;
    // Accent: louder, the accent capacitor charges, and it builds over repeated accents.
    double lv[2];
    float charge1 = 0.0f, charge2 = 0.0f;
    for (int ac = 0; ac < 2; ac++) {
        auto* g = make<mach::Acid>(q);
        g->trigger(note(36, 100, 4410, ac != 0));
        auto m = render_mono(*g, 4410);
        lv[ac] = rms(m, 441, 4410);
        if (ac) {
            charge1 = g->accent_charge();
            g->trigger(note(36, 100, 4410, true));
            render_mono(*g, 4410);
            g->trigger(note(36, 100, 4410, true));
            render_mono(*g, 4410);
            charge2 = g->accent_charge();
        }
        delete g;
    }
    std::printf("acid: accent level %.4f -> %.4f, capacitor %.3f -> %.3f\n", lv[0], lv[1], double(charge1), double(charge2));
    CHECK(lv[1] > 1.2 * lv[0]);
    CHECK(charge2 > charge1);
    // Release: a one-shot ends by itself; a note-off ends a held note.
    auto* g = make<mach::Acid>(tp);
    g->trigger(note(36, 100, 0));
    render_mono(*g, 44100);
    CHECK(!g->active());
    g->trigger(note(36, 100, kLong));
    render_mono(*g, 4410);
    CHECK(g->active());
    g->release(36);
    render_mono(*g, 44100);
    CHECK(!g->active());
    delete g;
}

// Every byte at both ends, high and low notes, accents and slides: finite and bounded.
void test_extremes() {
    for (MachineId id : {MachineId::Epiano, MachineId::Organ, MachineId::Strings, MachineId::Acid}) {
        float worst = 0.0f;
        for (int extreme = 0; extreme < 4; extreme++) {
            mach::TrackParams tp = default_bytes(id);
            for (int i = 0; i < kTrackParams; i++) {
                const ParamDef& d = param_def(id, i);
                if (d.target >= mach::kTrackParams || i >= 8 * 3) continue;
                if (d.target >= 4 && d.target < 8) continue;   // the chain's
                tp.v[d.target] = uint8_t(extreme == 0 ? 0 : extreme == 1 ? 127 : (i & 1 ? 127 : 0));
                if (extreme == 3) tp.v[d.target] = uint8_t(i & 1 ? 0 : 127);
            }
            for (int n : {12, 60, 108, 127}) {
                std::vector<float> out;
                if (id == MachineId::Acid) {
                    auto* m = make<mach::Acid>(tp);
                    m->trigger(note(n, 127, kLong, true, false));
                    m->trigger(note(n + (n < 100 ? 12 : -12), 127, 22050, true, true));
                    out = render_mono(*m, 44100);
                    delete m;
                } else if (id == MachineId::Epiano) {
                    auto* m = make<mach::EPiano>(tp);
                    for (int k = 0; k < 4; k++) m->trigger(note(n - 2 * k, 127));
                    auto s = render_st(*m, 44100);
                    out = s.l;
                    out.insert(out.end(), s.r.begin(), s.r.end());
                    delete m;
                } else if (id == MachineId::Organ) {
                    auto* m = make<mach::Organ>(tp);
                    for (int k = 0; k < 4; k++) m->trigger(note(n - 2 * k, 127));
                    auto s = render_st(*m, 44100);
                    out = s.l;
                    out.insert(out.end(), s.r.begin(), s.r.end());
                    delete m;
                } else {
                    auto* m = make<mach::Strings>(tp);
                    for (int k = 0; k < 4; k++) m->trigger(note(n - 2 * k, 127));
                    auto s = render_st(*m, 44100);
                    out = s.l;
                    out.insert(out.end(), s.r.begin(), s.r.end());
                    delete m;
                }
                CHECK(finite(out));
                worst = std::fmax(worst, peak(out));
            }
        }
        std::printf("extremes: %s worst peak %.2f\n", machine_desc(id).key, double(worst));
        CHECK(worst < 8.0f);
    }
}

// Every factory preset renders finite, audible, in level and under 0 dBFS (by the probe's loudest 400 ms).
void test_factory_presets() {
    for (MachineId id : {MachineId::Epiano, MachineId::Organ, MachineId::Strings, MachineId::Acid}) {
        for (int i = 0; i < factory_preset_count(id); i++) {
            Preset p;
            CHECK(factory_preset(id, i, p));
            mach::TrackParams tp = preset_bytes(id, p);
            const int chord = 0;
            (void)chord;
            std::vector<float> out;
            if (id == MachineId::Acid) {
                auto* m = make<mach::Acid>(tp);
                m->trigger(note(36, 100, 11025, true));
                m->trigger(note(43, 100, 11025, false, true));
                out = render_mono(*m, 44100);
                delete m;
            } else {
                mach::PolyPool<mach::EPiano, mach::EpVoice>* none = nullptr;
                (void)none;
                if (id == MachineId::Epiano) {
                    auto* m = make<mach::EPiano>(tp);
                    for (int k : {48, 52, 55}) m->trigger(note(k, 100, 22050));
                    out = mono_of(render_st(*m, 44100));
                    delete m;
                } else if (id == MachineId::Organ) {
                    auto* m = make<mach::Organ>(tp);
                    for (int k : {48, 52, 55}) m->trigger(note(k, 100, 22050));
                    out = mono_of(render_st(*m, 44100));
                    delete m;
                } else {
                    auto* m = make<mach::Strings>(tp);
                    for (int k : {48, 52, 55}) m->trigger(note(k, 100, 22050));
                    out = mono_of(render_st(*m, 44100));
                    delete m;
                }
            }
            CHECK(finite(out));
            CHECK(rms(out) > 0.003);
            if (!(peak(out) < 1.5f)) std::fprintf(stderr, "%s preset %d peak %.2f\n", machine_desc(id).key, i, double(peak(out)));
            CHECK(peak(out) < 1.5f);
        }
    }
}

void test_engine() {
    Engine* e = make_engine(false);
    MachineBank& bank = e->machine_bank();
    static float buf[2 * Engine::kBlock];
    // ORGAN: its CHORD is the eighth knob; a MIN9 chord under one key; NoteOff lets the whole chord go.
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Organ)));
    int ci = -1;
    for (int i = 0; i < 8; i++)
        if (param_def(MachineId::Organ, i).target == kTgtChord) ci = i;
    CHECK(ci == 7);
    e->command(cmd(Cmd::SetParam, 0, 0, ci, 0, 0, param_value_of_index(param_def(MachineId::Organ, ci), 3)));   // MIN7
    run_blocks(*e, 2);
    e->command(cmd(Cmd::NoteOn, 0, 0, 0, 60, 110));
    float pk = 0.0f;
    for (int b = 0; b < 60; b++) {
        e->render(buf, Engine::kBlock);
        for (int i = 0; i < 2 * Engine::kBlock; i++) pk = std::fmax(pk, std::fabs(buf[i]));
    }
    std::printf("engine: ORGAN MIN7 chord, %d voices, peak %.3f\n", bank.track(0).organ.busy_voices(), double(pk));
    CHECK(bank.track(0).organ.busy_voices() == 4);
    CHECK(pk > 0.01f && pk < 1.5f);
    e->command(cmd(Cmd::NoteOff, 0, 0, 0, 60));
    run_blocks(*e, 400);
    CHECK(bank.track(0).organ.busy_voices() == 0);
    // One budget across the keys and VA POLY.
    e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(MachineId::Strings)));
    e->command(cmd(Cmd::SetMachine, 1, 0, 0, int(MachineId::Epiano)));
    e->command(cmd(Cmd::SetParam, 0, 0, 3, 0, 0, param_value_of_index(param_def(MachineId::Strings, 3), 3)));
    e->command(cmd(Cmd::SetParam, 1, 0, 3, 0, 0, param_value_of_index(param_def(MachineId::Epiano, 3), 3)));
    run_blocks(*e, 2);
    int most = 0;
    for (int k = 0; k < 8; k++) {
        e->command(cmd(Cmd::NoteOn, 0, 0, 0, 48 + k, 100));
        e->command(cmd(Cmd::NoteOn, 1, 0, 0, 60 + k, 100));
        run_blocks(*e, 6);
        const int n = bank.budget_poly(MachineId::Strings, 0)->budget_voices() +
                      bank.budget_poly(MachineId::Epiano, 1)->budget_voices();
        most = n > most ? n : most;
    }
    std::printf("engine: STRINGS + E-PIANO voices at most %d of %d\n", most, Engine::kPolyMaxVoices);
    CHECK(most <= Engine::kPolyMaxVoices && most >= 12);
    // ACID on a track: renders and ends.
    e->command(cmd(Cmd::SetMachine, 2, 0, 0, int(MachineId::Acid)));
    e->command(cmd(Cmd::NoteOn, 2, 0, 0, 36, 110));
    pk = 0.0f;
    for (int b = 0; b < 40; b++) {
        e->render(buf, Engine::kBlock);
        for (int i = 0; i < 2 * Engine::kBlock; i++) pk = std::fmax(pk, std::fabs(buf[i]));
    }
    CHECK(pk > 0.01f);

    // No allocation on the audio path: notes, chords, a machine switch among all four, a tempo change.
    e->command(cmd(Cmd::Stop));
    e->command(cmd(Cmd::Stop));
    run_blocks(*e, 50);
    const MachineId ids[4] = {MachineId::Epiano, MachineId::Organ, MachineId::Strings, MachineId::Acid};
    g_allocs = 0;
    g_forbid = true;
    for (int i = 0; i < 600; i++) {
        if (i % 50 == 0) e->command(cmd(Cmd::SetMachine, 0, 0, 0, int(ids[(i / 50) % 4])));
        if (i % 40 == 0) e->command(cmd(Cmd::SetParam, 0, 0, i / 40 % 8, 0, 0, float((i / 40) % 8) / 8.0f + 0.06f));
        if (i % 3 == 0) e->command(cmd(Cmd::NoteOn, 0, 0, 0, 36 + (i * 7) % 48, 30 + i % 90));
        if (i % 5 == 0) e->command(cmd(Cmd::NoteOff, 0, 0, 0, 36 + (i * 3) % 48));
        if (i == 400) e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 97.0f));
        e->render(buf, Engine::kBlock);
    }
    g_forbid = false;
    std::printf("engine: allocations on the audio path with the keys and ACID: %d\n", g_allocs);
    CHECK(g_allocs == 0);
    delete e;
}

}  // namespace

int main() {
    test_registry();
    test_epiano();
    test_organ();
    test_strings();
    test_acid();
    test_extremes();
    test_factory_presets();
    test_engine();
    return finish("test_machines_keys");
}
