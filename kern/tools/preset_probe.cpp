// KERN: the factory presets' level check and listening tour (docs/concept/13-presets.md §5).
//
// Every factory preset of a built-in machine is rendered alone, through the master as heard, on a
// two-bar phrase that suits its category (a kick on the beat, a rolling 16th bass at C2, an acid
// line around C3, a stab on the offbeats with its chord, a pad held a bar...), twice, and the
// second pass is measured: its loudest 400 ms, K-weighted (ITU-R BS.1770 momentary loudness,
// ungated), the peak, and the gap to its machine's median. STRATA levelled its factory sounds to
// within about 1.5 dB of their machine's middle the same way (its core/sounds.cpp, 2026-11-27).
//
//   preset_probe                 the table
//   preset_probe --wav DIR       also DIR/presets-<machine>.wav: each preset's phrase, a gap between
//   preset_probe --only VA       one machine
//   preset_probe --dry           without the presets' inserts (13 §8; they are on by default)
//   preset_probe --ab DIR "A,B"  with --only: DIR/presets-ab-<machine>.wav, each named preset twice, without its
//                                inserts and then with them, for listening (a pause between the pairs)
//   preset_probe --compare       each preset with its inserts and without: the level they change, and
//                                a mark past 2 dB (a factory preset's inserts should not re-level it)
//
// Host tool, not shipped: link it against the engine objects as a test is linked.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <algorithm>

#include "core/presets.hpp"
#include "core/project.hpp"
#include "engine/engine.hpp"
#include "machines/wavetable.hpp"

using namespace kern;

namespace {

constexpr double kRate = 44100.0;
bool g_dry = false;   // --dry: the presets' inserts are left out

struct Biquad {
    double b0, b1, b2, a1, a2, z1 = 0, z2 = 0;
    double run(double x) {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

// BS.1770 K-weighting at any rate (libebur128's derivation of the 48 kHz coefficients).
void k_weighting(Biquad& shelf, Biquad& hp) {
    double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
    double K = std::tan(M_PI * f0 / kRate);
    const double Vh = std::pow(10.0, G / 20.0), Vb = std::pow(Vh, 0.4996667741545416);
    double a0 = 1.0 + K / Q + K * K;
    shelf = {(Vh + Vb * K / Q + K * K) / a0, 2.0 * (K * K - Vh) / a0, (Vh - Vb * K / Q + K * K) / a0,
             2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0};
    f0 = 38.13547087602444;
    Q = 0.5003270373238773;
    K = std::tan(M_PI * f0 / kRate);
    a0 = 1.0 + K / Q + K * K;
    hp = {1.0, -2.0, 1.0, 2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0};
}

enum Phrase { kBeat, kBackbeat, kEighths, kOffbeats, kPercLine, kRolling, kAcid, kLead, kDrone, kStabs, kHeld, kArp };

Phrase phrase_for(MachineId m, const char* cat) {
    auto is = [&](const char* c) { return std::strcmp(cat, c) == 0; };
    switch (m) {
        case MachineId::Kick: return kBeat;
        case MachineId::Snare: return is("NOISE") ? kOffbeats : kBackbeat;
        case MachineId::Hat: return is("CLOSED") || is("SHAKER") ? kEighths : kOffbeats;
        case MachineId::Perc: return kPercLine;
        case MachineId::Va: return is("ACID") ? kAcid : is("LEAD") ? kLead : is("DRONE") ? kDrone : kRolling;
        case MachineId::VaPoly: return is("PAD") ? kHeld : is("PLUCK") ? kArp : is("KEYS") ? kHeld : kStabs;
        case MachineId::Wave: return is("ACID") ? kAcid : is("LEAD") ? kLead : is("PLUCK") ? kArp : kRolling;
        case MachineId::WavePoly: return is("PAD") ? kHeld : is("PLUCK") ? kArp : is("KEYS") ? kHeld : kStabs;
        case MachineId::Fm4:
            return is("PAD") ? kHeld : is("BELL") ? kArp : is("BASS") ? kRolling : is("KEYS") ? kHeld : kStabs;
        case MachineId::Epiano:
        case MachineId::Organ:
            return is("STAB") ? kStabs : is("BASS") ? kRolling : is("BELL") ? kArp : kHeld;
        case MachineId::Strings: return is("STAB") ? kStabs : is("PLUCK") ? kArp : is("DRONE") ? kDrone : kHeld;
        case MachineId::Acid: return kAcid;
        case MachineId::Pluck:
            return is("STAB") ? kStabs : is("BASS") ? kRolling : is("PAD") || is("DRONE") ? kHeld : kArp;
        case MachineId::Super:
            return is("STAB") ? kStabs : is("BASS") ? kRolling : is("PAD") ? kHeld : is("PLUCK") ? kArp : kLead;
        case MachineId::Noise: return is("HIT") ? kStabs : is("DRONE") || is("TONAL") ? kDrone : kHeld;
        case MachineId::PolyWerk:
        case MachineId::SubWerk:
            return is("BASS") ? kRolling : is("LEAD") ? kLead : is("PAD") || is("KEYS") || is("STRINGS") || is("VOCAL") ||
                                                                      is("BRASS & WIND")
                                                                  ? kHeld
                   : is("SYNTH") ? kStabs
                   : is("DRUM & PERC") ? kBeat
                                       : kArp;
        default: return kBeat;
    }
}

// Length indices (core/params.cpp kLengthSteps): 2 = 1/2 step, 4 = 1, 8 = 4, 10 = 8, 12 = 16.
void trig(Project& p, int s, int note, int vel, int len, bool accent = false, bool slide = false) {
    Step& st = step_at(p, 0, 0, s);
    step_make_trig(p, 0, st);
    st.note = uint8_t(note);
    st.velocity = uint8_t(vel);
    st.length = uint8_t(len);
    if (accent) st.flags |= kStepAccent;
    if (slide) st.flags |= kStepSlide;
}

void write_phrase(Project& p, Phrase ph) {
    track_slot(p, 0, 0).length = 32;
    switch (ph) {
        case kBeat: for (int s = 0; s < 32; s += 4) trig(p, s, 60, 110, 4); break;
        case kBackbeat: for (int s = 4; s < 32; s += 8) trig(p, s, 60, 105, 4); break;
        case kEighths: for (int s = 0; s < 32; s += 2) trig(p, s, 60, (s % 4) ? 70 : 100, 4); break;
        case kOffbeats: for (int s = 2; s < 32; s += 4) trig(p, s, 60, 100, 4); break;
        case kPercLine: {
            static const int k[] = {0, 3, 6, 10, 12, 16, 19, 22, 26, 28};
            for (int s : k) trig(p, s, 60, 100, 4);
            break;
        }
        case kRolling: {   // the factory DROP's bass, at C2
            static const int n[16] = {0, 48, 48, 48, 0, 48, 48, 51, 0, 48, 48, 48, 0, 46, 48, 50};
            for (int s = 0; s < 32; s++)
                if (n[s % 16]) trig(p, s, n[s % 16], (s % 4) == 2 ? 118 : 88, 2);
            break;
        }
        case kAcid: {
            static const int n[16] = {48, 48, 60, 48, 51, 48, 58, 48, 48, 55, 48, 60, 46, 48, 51, 53};
            for (int s = 0; s < 32; s++) trig(p, s, n[s % 16] + 12, 96, 3, (s % 4) == 2, (s % 8) == 3);
            break;
        }
        case kLead: {
            static const int k[][3] = {{0, 72, 8}, {6, 75, 6}, {8, 79, 6}, {12, 77, 6}, {16, 72, 8}, {22, 70, 6}, {24, 67, 10}};
            for (auto& e : k) trig(p, e[0], e[1], 100, e[2]);
            break;
        }
        case kDrone: trig(p, 0, 48, 100, 12); trig(p, 16, 51, 100, 12); break;
        case kStabs: for (int s = 2; s < 32; s += 4) trig(p, s, 55, 100, 4); break;
        case kHeld: trig(p, 0, 55, 100, 12); trig(p, 16, 51, 100, 12); break;
        case kArp: {
            static const int n[8] = {55, 58, 62, 65, 67, 65, 62, 58};
            for (int s = 0; s < 32; s += 2) trig(p, s, n[(s / 2) % 8], 96, 2);
            break;
        }
    }
}

struct Result {
    double momentary_max;   // LUFS
    double peak_db;
};

Result render(MachineId m, int index, std::vector<float>* tour) {
    Project* p = new Project;
    project_init(*p);
    track_set_machine(p->tracks[0], m);
    Preset pr;
    factory_preset(m, index, pr);
    preset_apply(pr, p->tracks[0], !g_dry);
    write_phrase(*p, phrase_for(m, pr.category));
    Engine* e = new Engine;
    e->init(float(kRate));
    e->set_project(*p);
    e->command(Command{Cmd::Play, 0, 0, 0, 0, 0, 0.0f});
    const double bar_s = 4.0 * 60.0 / p->bpm;
    const int frames_pass = int(2.0 * bar_s * kRate);
    std::vector<float> out(size_t(2 * (2 * frames_pass + int(kRate))));
    int done = 0;
    const int total = int(out.size() / 2);
    while (done < total) {
        const int n = std::min(int(Engine::kBlock), total - done);
        e->render(&out[size_t(2 * done)], n);
        done += n;
    }
    // Measure the second pass and the tail after it (the tail of the last held note).
    Biquad s[2], h[2];
    k_weighting(s[0], h[0]);
    k_weighting(s[1], h[1]);
    std::vector<double> sq;
    double peak = 0.0;
    for (int i = 0; i < total; i++) {
        double acc = 0.0;
        for (int c = 0; c < 2; c++) {
            const double x = out[size_t(2 * i + c)];
            const double y = h[c].run(s[c].run(x));
            acc += y * y;
            if (i >= frames_pass) peak = std::max(peak, std::fabs(x));
        }
        sq.push_back(acc);
    }
    const int win = int(0.4 * kRate), hop = int(0.1 * kRate);
    double best = 1e-12;
    for (int a = frames_pass; a + win <= total; a += hop) {
        double sum = 0.0;
        for (int i = a; i < a + win; i++) sum += sq[size_t(i)];
        best = std::max(best, sum / win);
    }
    if (tour) {
        tour->insert(tour->end(), out.begin() + 2 * frames_pass, out.end());
        tour->insert(tour->end(), size_t(2 * kRate * 0.3), 0.0f);
    }
    delete e;
    delete p;
    return {-0.691 + 10.0 * std::log10(best), 20.0 * std::log10(peak + 1e-12)};
}

bool write_wav(const char* path, const std::vector<float>& v) {
    FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    const uint32_t frames = uint32_t(v.size() / 2), bytes = frames * 4;
    auto u32 = [&](uint32_t x) { std::fwrite(&x, 4, 1, f); };
    auto u16 = [&](uint16_t x) { std::fwrite(&x, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f); u32(36 + bytes); std::fwrite("WAVEfmt ", 1, 8, f);
    u32(16); u16(1); u16(2); u32(44100); u32(44100 * 4); u16(4); u16(16);
    std::fwrite("data", 1, 4, f); u32(bytes);
    uint32_t rng = 12345;
    for (float x : v) {
        rng = rng * 1664525u + 1013904223u;
        const float d = (float(rng >> 8) / 16777216.0f - 0.5f) / 32768.0f;
        float y = (x + d) * 32767.0f;
        y = y > 32767.0f ? 32767.0f : (y < -32768.0f ? -32768.0f : y);
        const int16_t s = int16_t(std::lrint(y));
        std::fwrite(&s, 2, 1, f);
    }
    std::fclose(f);
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    const char* wav_dir = nullptr;
    const char* only = nullptr;
    bool compare = false;
    const char* ab_dir = nullptr;
    const char* ab_names = nullptr;
    for (int i = 1; i < argc; i++) {
        if (!std::strcmp(argv[i], "--wav") && i + 1 < argc) wav_dir = argv[++i];
        else if (!std::strcmp(argv[i], "--only") && i + 1 < argc) only = argv[++i];
        else if (!std::strcmp(argv[i], "--dry")) g_dry = true;
        else if (!std::strcmp(argv[i], "--ab") && i + 2 < argc) { ab_dir = argv[++i]; ab_names = argv[++i]; }
        else if (!std::strcmp(argv[i], "--compare")) compare = true;
    }
    static const MachineId kMachines[] = {MachineId::Kick, MachineId::Snare, MachineId::Hat, MachineId::Perc,
                                          MachineId::Va,   MachineId::VaPoly, MachineId::Wave, MachineId::WavePoly,
                                          MachineId::Fm4, MachineId::Epiano, MachineId::Organ, MachineId::Strings,
                                          MachineId::Acid, MachineId::PolyWerk, MachineId::SubWerk,
                                          MachineId::Pluck, MachineId::Super, MachineId::Noise};
    // The WAVE pair's tables, all of them, before anything renders.
    auto* waves = new mach::WaveLibrary;
    if (!waves->init()) std::fprintf(stderr, "wave tables did not build\n");
    mach::set_wave_library(waves);
    for (MachineId m : kMachines) {
        if (only && std::strcmp(only, machine_name(m)) != 0) continue;
        const int n = factory_preset_count(m);
        if (ab_dir) {
            std::vector<float> tour;
            for (int i = 0; i < n; i++) {
                const char* nm = factory_preset_name(m, i);
                bool want = false;
                for (const char* q = ab_names; *q && !want;) {
                    const char* e2 = std::strchr(q, ',');
                    const size_t len = e2 ? size_t(e2 - q) : std::strlen(q);
                    want = std::strlen(nm) == len && std::strncmp(nm, q, len) == 0;
                    q = e2 ? e2 + 1 : q + len;
                }
                if (!want) continue;
                g_dry = true;
                render(m, i, &tour);
                g_dry = false;
                render(m, i, &tour);
                tour.insert(tour.end(), size_t(2 * kRate * 0.8), 0.0f);
                std::printf("%s %s\n", machine_name(m), nm);
            }
            char path[512];
            std::snprintf(path, sizeof path, "%s/presets-ab-%s.wav", ab_dir, machine_name(m));
            for (char* c = path + std::strlen(ab_dir); *c; c++) if (*c == ' ') *c = '-';
            if (!write_wav(path, tour)) std::fprintf(stderr, "cannot write %s\n", path);
            continue;
        }
        if (compare) {
            std::printf("%s\n", machine_name(m));
            for (int i = 0; i < n; i++) {
                Preset pr;
                factory_preset(m, i, pr);
                if (!pr.fx_has || (pr.fx[0].type == 0 && pr.fx[1].type == 0)) continue;
                g_dry = false;
                const Result w = render(m, i, nullptr);
                g_dry = true;
                const Result d = render(m, i, nullptr);
                g_dry = false;
                const double dl = w.momentary_max - d.momentary_max;
                std::printf("  %-14s %-9s %-26s %-26s %6.1f -> %6.1f LUFS  %+5.1f dB  peak %6.1f -> %6.1f%s\n", pr.name, pr.category,
                            pr.fx[0].type ? mach::fx_desc(pr.fx[0].type).key : "-",
                            pr.fx[1].type ? mach::fx_desc(pr.fx[1].type).key : "-", d.momentary_max, w.momentary_max,
                            dl, d.peak_db, w.peak_db, std::fabs(dl) > 2.0 ? "  <-" : "");
            }
            continue;
        }
        std::vector<Result> r(static_cast<size_t>(n));
        std::vector<float> tour;
        for (int i = 0; i < n; i++) r[size_t(i)] = render(m, i, wav_dir ? &tour : nullptr);
        std::vector<double> l;
        for (auto& x : r) l.push_back(x.momentary_max);
        std::sort(l.begin(), l.end());
        const double median = l[l.size() / 2];
        std::printf("%s (median %.1f LUFS, INIT %.1f)\n", machine_name(m), median, r[0].momentary_max);
        for (int i = 0; i < n; i++) {
            const double d = r[size_t(i)].momentary_max - median;
            std::printf("  %-12s %-8s %6.1f LUFS  %+5.1f dB  peak %6.1f dBFS%s\n", factory_preset_name(m, i),
                        factory_preset_category(m, i), r[size_t(i)].momentary_max, d, r[size_t(i)].peak_db,
                        std::fabs(d) > 1.5 ? "  <-" : "");
        }
        if (wav_dir) {
            char path[512];
            std::snprintf(path, sizeof path, "%s/presets-%s.wav", wav_dir, machine_name(m));
            for (char* c = path + std::strlen(wav_dir); *c; c++) if (*c == ' ') *c = '-';
            if (!write_wav(path, tour)) std::fprintf(stderr, "cannot write %s\n", path);
        }
    }
    return 0;
}
