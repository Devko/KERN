// KERN: the factory samples (factory_samples.hpp). Every sound is made here from sines, additive
// saws and seeded noise; each file has its own seed, so a file comes out the same whichever is
// written first. Python's tools/make-test-samples.py made the first kit and keys; these are its
// sounds carried over, plus the pad and the loops.
#include "factory_samples.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <vector>

namespace kern {

const char* const kFactorySampleDir = "KERN Factory";

namespace {

constexpr int kRate = 44100;
constexpr double kPi = 3.14159265358979323846;
using Buf = std::vector<float>;

// --- building blocks --------------------------------------------------------------------------

struct Rng {   // xorshift32: the same numbers on every machine
    uint32_t s;
    float uni() {   // -1..1
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return float(s) / 2147483648.0f - 1.0f;
    }
};

double env(int i, double attack, double decay) {
    const double t = double(i) / kRate;
    const double a = attack > 0 ? std::min(1.0, t / attack) : 1.0;
    return a * std::exp(-t / decay);
}

Buf noise(int n, uint32_t seed) {
    Rng r{seed};
    Buf x(static_cast<size_t>(n));
    for (float& v : x) v = r.uni();
    return x;
}

void lowpass(Buf& x, double a) {
    double y = 0;
    for (float& v : x) {
        y += a * (v - y);
        v = float(y);
    }
}

void highpass(Buf& x, double a) {
    double y = 0;
    for (float& v : x) {
        y += a * (v - y);
        v = float(v - y);
    }
}

double note_hz(double note) { return 440.0 * std::pow(2.0, (note - 69.0) / 12.0); }

// A saw of `harm` harmonics, each dying away faster than the last (a struck string, roughly).
void add_keys_note(Buf& out, int at, int len, double note, double gain, double decay, double attack) {
    const double f = note_hz(note);
    const int harm = std::min(10, int(9000.0 / f));
    for (int i = 0; i < len && at + i < int(out.size()); i++) {
        const double t = double(i) / kRate;
        double s = 0;
        for (int k = 1; k <= harm; k++) s += std::sin(2 * kPi * f * k * t) / k * std::exp(-t * k * 0.9);
        double e = env(i, attack, decay);
        const int tail = len - i;   // the last 20 ms fade out: no click where the note is cut
        if (tail < kRate / 50) e *= double(tail) / (kRate / 50);
        out[size_t(at + i)] += float(gain * s * e);
    }
}

// --- the kit (carried over from tools/make-test-samples.py) -----------------------------------

Buf kick() {
    const int n = kRate / 2;
    Buf out(static_cast<size_t>(n));
    double ph = 0;
    for (int i = 0; i < n; i++) {
        const double t = double(i) / kRate;
        ph += 2 * kPi * (45 + 110 * std::exp(-t / 0.035)) / kRate;
        out[size_t(i)] = float(std::sin(ph) * env(i, 0.001, 0.18) + 0.3 * std::sin(ph * 0.5) * env(i, 0.001, 0.05));
    }
    return out;
}

Buf snare() {
    const int n = int(0.35 * kRate);
    Buf nz = noise(n, 0x5A4E);
    highpass(nz, 0.08);
    Buf out(static_cast<size_t>(n));
    for (int i = 0; i < n; i++)
        out[size_t(i)] = float(0.6 * std::sin(2 * kPi * 185 * i / kRate) * env(i, 0.001, 0.06) +
                               0.8 * nz[size_t(i)] * env(i, 0.001, 0.09));
    return out;
}

Buf clap() {
    const int n = int(0.4 * kRate);
    Buf nz = noise(n, 0xC1A9);
    lowpass(nz, 0.5);
    highpass(nz, 0.1);
    Buf out(static_cast<size_t>(n));
    for (int i = 0; i < n; i++) {
        const double t = double(i) / kRate;
        double bursts = 0;
        for (double d : {0.0, 0.011, 0.022})
            if (t >= d) bursts += std::exp(-(t - d) / 0.008);
        out[size_t(i)] = float(nz[size_t(i)] * (0.5 * bursts + env(i, 0.03, 0.12)));
    }
    return out;
}

Buf hat(double decay, uint32_t seed) {
    const int n = int((decay * 6 + 0.02) * kRate);
    Buf nz = noise(n, seed);
    highpass(nz, 0.55);
    for (int i = 0; i < n; i++) nz[size_t(i)] *= float(env(i, 0.0005, decay));
    return nz;
}

Buf tom() {
    const int n = int(0.6 * kRate);
    Buf out(static_cast<size_t>(n));
    double ph = 0;
    for (int i = 0; i < n; i++) {
        ph += 2 * kPi * (95 + 60 * std::exp(-double(i) / kRate / 0.08)) / kRate;
        out[size_t(i)] = float(std::sin(ph) * env(i, 0.001, 0.22));
    }
    return out;
}

Buf rim() {
    const int n = int(0.12 * kRate);
    Buf out(static_cast<size_t>(n));
    for (int i = 0; i < n; i++)
        out[size_t(i)] = float((std::sin(2 * kPi * 820 * i / kRate) + 0.6 * std::sin(2 * kPi * 1660 * i / kRate)) *
                               env(i, 0.0003, 0.012));
    return out;
}

Buf perc() {
    const int n = kRate / 2;
    Buf out(static_cast<size_t>(n));
    for (int i = 0; i < n; i++) {
        const double t = double(i) / kRate;
        const double m = std::sin(2 * kPi * 540 * t) * 3.0 * env(i, 0.0005, 0.05);
        out[size_t(i)] = float(std::sin(2 * kPi * 360 * t + m) * env(i, 0.001, 0.14));
    }
    return out;
}

Buf keys(int note) {
    Buf out(static_cast<size_t>(kRate * 16 / 10));
    add_keys_note(out, 0, int(out.size()), note, 0.5, 0.7, 0.004);
    return out;
}

// --- pad: three detuned additive saws, slow in; looped from 1.5 s to 3.5 s ----------------------

constexpr int kPadLoopStart = kRate * 3 / 2, kPadLoopEnd = kRate * 7 / 2, kPadFade = kRate * 3 / 10;

Buf pad() {
    const int n = kRate * 4;
    Buf out(static_cast<size_t>(n));
    const double f = note_hz(60);
    const double det[3] = {1.0, 1.0041, 0.9962};
    for (int i = 0; i < n; i++) {
        const double t = double(i) / kRate;
        double s = 0;
        for (double d : det)
            for (int k = 1; k <= 14; k++) s += std::sin(2 * kPi * f * d * k * t + k * d) / (k * (1.0 + 0.08 * k * k));
        out[size_t(i)] = float(s * std::min(1.0, t / 0.45));
    }
    lowpass(out, 0.18);
    // The loop's last 0.3 s cross into the 0.3 s before its start, so the jump back is seamless;
    // the tail after it (heard on release) is the loop's start again, fading out.
    for (int k = 0; k < kPadFade; k++) {
        const double w = double(k) / kPadFade;
        const size_t a = size_t(kPadLoopEnd - kPadFade + k), b = size_t(kPadLoopStart - kPadFade + k);
        out[a] = float(out[a] * (1 - w) + out[b] * w);
    }
    for (int k = 0; kPadLoopEnd + k < n; k++)
        out[size_t(kPadLoopEnd + k)] = float(out[size_t(kPadLoopStart + k)] * (1.0 - double(k) / (n - kPadLoopEnd)));
    return out;
}

// --- loops: two bars at 120 BPM in 4/4, a sixteenth 0.125 s -----------------------------------

constexpr int kLoopSteps = 32, kLoopFrames = kRate * 4;
int step_at(int s) { return s * kRate / 8; }   // a sixteenth is 5512.5 frames: rounded down, no drift

struct Kit {
    Buf kick, snare, clap, hat_c, hat_o, rim;
};

Kit make_kit() { return Kit{kick(), snare(), clap(), hat(0.03, 0x4A7C), hat(0.16, 0x4A70), rim()}; }

void place(Buf& out, const Buf& x, int step, double gain) {
    for (size_t i = 0; i < x.size(); i++) {
        const size_t j = size_t(step_at(step)) + i;
        if (j >= out.size()) break;
        out[j] += float(x[i] * gain);
    }
}

struct Hit {
    const Buf* x;
    int step;
    float gain;
};

Buf beat(const Kit& k, std::vector<uint32_t>& cues) {
    Buf out(static_cast<size_t>(kLoopFrames));
    for (int s : {0, 6, 8, 16, 22, 24, 27}) place(out, k.kick, s, 1.0);
    for (int s : {4, 12, 20, 28, 31}) place(out, k.snare, s, 1.0);
    for (int s = 0; s < kLoopSteps; s += 2)
        if (s != 14 && s != 30) place(out, k.hat_c, s, 0.8);
    for (int s : {14, 30}) place(out, k.hat_o, s, 0.8);
    for (int s : {12, 28}) place(out, k.clap, s, 1.0);
    for (int s : {0, 4, 6, 8, 12, 14, 16, 20, 22, 24, 27, 28, 30, 31}) cues.push_back(uint32_t(step_at(s)));
    return out;
}

// Busier: ghost snares, sixteenth hats with accents, a rim answer.
Buf brk(const Kit& k, std::vector<uint32_t>& cues) {
    Buf out(static_cast<size_t>(kLoopFrames));
    for (int s : {0, 3, 10, 16, 19, 26}) place(out, k.kick, s, 1.0);
    for (int s : {4, 12, 20, 28}) place(out, k.snare, s, 1.0);
    for (int s : {7, 9, 15, 23, 25, 30}) place(out, k.snare, s, 0.3);
    for (int s = 0; s < kLoopSteps; s++)
        if (s != 22) place(out, k.hat_c, s, s % 2 ? 0.35 : 0.7);
    place(out, k.hat_o, 22, 0.7);
    for (int s : {14, 29}) place(out, k.rim, s, 0.6);
    for (int s : {0, 3, 4, 7, 9, 10, 12, 14, 15, 16, 19, 20, 22, 23, 25, 26, 28, 29, 30}) cues.push_back(uint32_t(step_at(s)));
    return out;
}

// Four chords of two beats: Cm7, Abmaj7, Fm7, Gm7, played soft and held, low-passed.
Buf chords(std::vector<uint32_t>& cues) {
    Buf out(static_cast<size_t>(kLoopFrames));
    const int ch[4][4] = {{60, 63, 67, 70}, {56, 60, 63, 67}, {53, 56, 60, 63}, {55, 58, 62, 65}};
    for (int c = 0; c < 4; c++) {
        for (int note : ch[c]) add_keys_note(out, c * kRate, kRate, note, 0.18, 1.6, 0.012);
        add_keys_note(out, c * kRate, kRate, ch[c][0] - 24, 0.3, 1.0, 0.006);   // a bass note
        cues.push_back(uint32_t(c * kRate));
    }
    lowpass(out, 0.35);
    return out;
}

// A sung line: one vowel a beat, additive harmonics shaped by three formants, a late vibrato.
Buf vox(std::vector<uint32_t>& cues) {
    Buf out(static_cast<size_t>(kLoopFrames));
    struct Vowel {
        double f[3], bw[3], g[3];
    };
    const Vowel A{{730, 1090, 2440}, {90, 110, 160}, {1.0, 0.5, 0.25}};
    const Vowel E{{530, 1840, 2480}, {80, 110, 160}, {1.0, 0.45, 0.3}};
    const Vowel I{{300, 2290, 3010}, {60, 120, 180}, {1.0, 0.3, 0.25}};
    const Vowel O{{570, 840, 2410}, {80, 90, 160}, {1.0, 0.6, 0.15}};
    const Vowel U{{320, 870, 2240}, {60, 90, 160}, {1.0, 0.35, 0.1}};
    const Vowel* seq[8] = {&A, &O, &E, &I, &A, &U, &O, &A};
    const int notes[8] = {60, 63, 67, 65, 63, 60, 58, 60};
    Buf breath = noise(int(out.size()), 0xB2EA);
    lowpass(breath, 0.3);
    highpass(breath, 0.05);
    const int beat = kRate / 2;
    for (int b = 0; b < 8; b++) {
        const Vowel& v = *seq[b];
        const double f0 = note_hz(notes[b] - 12);
        double ph = 0;
        for (int i = 0; i < beat; i++) {
            const double t = double(i) / kRate;
            const double vib = t > 0.15 ? 0.3 * std::sin(2 * kPi * 5.5 * (t - 0.15)) * std::min(1.0, (t - 0.15) / 0.1) : 0;
            const double f = f0 * std::pow(2.0, vib / 12.0);
            ph += 2 * kPi * f / kRate;
            double s = 0;
            for (int k = 1; k * f < 4500; k++) {
                double a = 0;
                for (int j = 0; j < 3; j++) {
                    const double x = (k * f - v.f[j]) / (v.bw[j] * 0.5);
                    a += v.g[j] / (1 + x * x);
                }
                s += a / std::sqrt(double(k)) * std::sin(k * ph);
            }
            double e = std::min(1.0, t / 0.03);
            if (i > beat - kRate * 6 / 100) e *= double(beat - i) / (kRate * 6 / 100);
            const size_t j = size_t(b * beat + i);
            out[j] = float(0.3 * s * e + 0.04 * breath[j] * e);
        }
        cues.push_back(uint32_t(b * beat));
    }
    return out;
}

// --- the files --------------------------------------------------------------------------------

enum class Gen : uint8_t { Kick, Snare, Clap, HatC, HatO, Tom, Rim, Perc, Keys2, Keys3, Keys4, Pad, Beat, Break, Chords, Vox };

struct File {
    const char* path;   // below Samples/
    Gen gen;
};

const File kFiles[] = {
    {"KERN Factory/Kit/01 Kick.wav", Gen::Kick},
    {"KERN Factory/Kit/02 Snare.wav", Gen::Snare},
    {"KERN Factory/Kit/03 Clap.wav", Gen::Clap},
    {"KERN Factory/Kit/04 Hat Closed.wav", Gen::HatC},
    {"KERN Factory/Kit/05 Hat Open.wav", Gen::HatO},
    {"KERN Factory/Kit/06 Tom.wav", Gen::Tom},
    {"KERN Factory/Kit/07 Rim.wav", Gen::Rim},
    {"KERN Factory/Kit/08 Perc.wav", Gen::Perc},
    {"KERN Factory/Keys/Keys C2.wav", Gen::Keys2},
    {"KERN Factory/Keys/Keys C3.wav", Gen::Keys3},
    {"KERN Factory/Keys/Keys C4.wav", Gen::Keys4},
    {"KERN Factory/Pad/Pad C3.wav", Gen::Pad},
    {"KERN Factory/Loops/Beat 120 BPM.wav", Gen::Beat},
    {"KERN Factory/Loops/Break 120 BPM.wav", Gen::Break},
    {"KERN Factory/Loops/Chords 120 BPM.wav", Gen::Chords},
    {"KERN Factory/Loops/Vox 120 BPM.wav", Gen::Vox},
};
constexpr int kFileCount = int(sizeof kFiles / sizeof kFiles[0]);

struct Rendered {
    Buf x;
    int root = -1;
    bool loop = false;
    uint32_t loop_start = 0, loop_end = 0;
    std::vector<uint32_t> cues;
};

Rendered render(Gen g) {
    Rendered r;
    switch (g) {
        case Gen::Kick: r.x = kick(); break;
        case Gen::Snare: r.x = snare(); break;
        case Gen::Clap: r.x = clap(); break;
        case Gen::HatC: r.x = hat(0.03, 0x4A7C); break;
        case Gen::HatO: r.x = hat(0.16, 0x4A70); break;
        case Gen::Tom: r.x = tom(); break;
        case Gen::Rim: r.x = rim(); break;
        case Gen::Perc: r.x = perc(); break;
        case Gen::Keys2: r.x = keys(48); r.root = 48; break;
        case Gen::Keys3: r.x = keys(60); r.root = 60; break;
        case Gen::Keys4: r.x = keys(72); r.root = 72; break;
        case Gen::Pad:
            r.x = pad();
            r.root = 60;
            r.loop = true;
            r.loop_start = kPadLoopStart;
            r.loop_end = kPadLoopEnd - 1;   // smpl's end is the loop's last frame
            break;
        case Gen::Beat: { const Kit k = make_kit(); r.x = beat(k, r.cues); break; }
        case Gen::Break: { const Kit k = make_kit(); r.x = brk(k, r.cues); break; }
        case Gen::Chords: r.x = chords(r.cues); break;
        case Gen::Vox: r.x = vox(r.cues); break;
    }
    return r;
}

void put32(std::vector<uint8_t>& b, uint32_t v) {
    for (int i = 0; i < 4; i++) b.push_back(uint8_t(v >> (8 * i)));
}
void put16(std::vector<uint8_t>& b, uint16_t v) {
    b.push_back(uint8_t(v));
    b.push_back(uint8_t(v >> 8));
}
void put_id(std::vector<uint8_t>& b, const char* id) { b.insert(b.end(), id, id + 4); }

// RIFF/WAVE: fmt, then smpl (root and loop) and cue (slice points) when there are any, then data.
std::vector<uint8_t> wav_bytes(const Rendered& r) {
    float peak = 1e-9f;
    for (float v : r.x) peak = std::max(peak, std::fabs(v));
    const float gain = 0.89f / peak;   // -1 dBFS
    std::vector<uint8_t> b;
    put_id(b, "RIFF");
    put32(b, 0);   // filled in below
    put_id(b, "WAVE");
    put_id(b, "fmt ");
    put32(b, 16);
    put16(b, 1);
    put16(b, 1);
    put32(b, kRate);
    put32(b, kRate * 2);
    put16(b, 2);
    put16(b, 16);
    if (r.root >= 0 || r.loop) {
        put_id(b, "smpl");
        put32(b, 36 + (r.loop ? 24 : 0));
        put32(b, 0);                                    // manufacturer
        put32(b, 0);                                    // product
        put32(b, 1000000000u / kRate);                  // sample period, ns
        put32(b, uint32_t(r.root >= 0 ? r.root : 60));  // unity note
        put32(b, 0);                                    // pitch fraction
        put32(b, 0);                                    // SMPTE format
        put32(b, 0);                                    // SMPTE offset
        put32(b, r.loop ? 1 : 0);
        put32(b, 0);                                    // sampler data
        if (r.loop) {
            put32(b, 0);                                // cue id
            put32(b, 0);                                // forward
            put32(b, r.loop_start);
            put32(b, r.loop_end);
            put32(b, 0);
            put32(b, 0);                                // play count: forever
        }
    }
    if (!r.cues.empty()) {
        put_id(b, "cue ");
        put32(b, uint32_t(4 + 24 * r.cues.size()));
        put32(b, uint32_t(r.cues.size()));
        for (size_t i = 0; i < r.cues.size(); i++) {
            put32(b, uint32_t(i + 1));
            put32(b, r.cues[i]);
            put_id(b, "data");
            put32(b, 0);
            put32(b, 0);
            put32(b, r.cues[i]);
        }
    }
    put_id(b, "data");
    put32(b, uint32_t(r.x.size() * 2));
    for (float v : r.x) {
        const float s = std::max(-1.0f, std::min(1.0f, v * gain));
        put16(b, uint16_t(int16_t(std::lrint(s * 32767.0f))));
    }
    const uint32_t riff = uint32_t(b.size() - 8);
    std::memcpy(&b[4], &riff, 4);   // little-endian hosts only, as the rest of KERN
    return b;
}

// Every folder of root/path up to its last '/'.
void make_dirs(const char* root, const char* path) {
    char p[512];
    std::snprintf(p, sizeof p, "%s/%s", root, path);
    const size_t base = std::strlen(root) + 1;
    for (size_t i = base; p[i]; i++) {
        if (p[i] != '/') continue;
        p[i] = 0;
        ::mkdir(p, 0755);   // fine if it is there
        p[i] = '/';
    }
}

}  // namespace

int factory_sample_count() { return kFileCount; }

const char* factory_sample_path(int i) { return i >= 0 && i < kFileCount ? kFiles[i].path : nullptr; }

int factory_sample_find(const char* path) {
    for (int i = 0; i < kFileCount; i++)
        if (std::strcmp(path, kFiles[i].path) == 0) return i;
    return -1;
}

bool factory_sample_write(const char* samples_root, int i) {
    if (i < 0 || i >= kFileCount) return false;
    make_dirs(samples_root, kFiles[i].path);
    const std::vector<uint8_t> bytes = wav_bytes(render(kFiles[i].gen));
    char path[512], tmp[520];
    std::snprintf(path, sizeof path, "%s/%s", samples_root, kFiles[i].path);
    std::snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE* f = std::fopen(tmp, "wb");
    if (f == nullptr) return false;
    const bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    if (std::fclose(f) != 0 || !ok || std::rename(tmp, path) != 0) {
        std::remove(tmp);
        return false;
    }
    return true;
}

int factory_samples_install(const char* samples_root) {
    char dir[512];
    std::snprintf(dir, sizeof dir, "%s/%s", samples_root, kFactorySampleDir);
    struct stat st;
    if (::stat(dir, &st) == 0) return 0;
    int n = 0;
    for (int i = 0; i < kFileCount; i++) {
        if (!factory_sample_write(samples_root, i)) return -1;
        n++;
    }
    return n;
}

}  // namespace kern
