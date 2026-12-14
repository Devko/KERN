// Clicks on POLYWERK and SUBWERK through the whole engine: a held note, one knob of the machine moved while
// it sounds, and the splatter of the output (tests/test_engine_clicks.cpp's measure: the peak
// above 5 kHz around the move against the steadier side, floored 60 dB under the signal). Each of
// the 14 knobs around the preset is moved one encoder detent (1/128) either way, 0.4 in one block,
// and 0.4 in a fast turn (51 blocks, a detent a block, 74 ms), on a note held 0.5 s; the envelope
// knobs also 30 ms after the note-on, while it attacks or decays. The CUTOFF knob sits at 0.2 (the
// preset's cutoff / 8) so a step stands out.
//
// Then the note's own edges with the envelope knobs at 0, 0.25 and 0.5: the
// note-on held to the same limit, and the note-off with RELEASE turned down (PolyWerk::kMinRelease, SubWerk::kTimeLo).
//
// KERN_CLICKS_DUMP=dir writes each render as interleaved f32; an argument runs that knob only
// ("edges": the edges only).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "core/params.hpp"
#include "engine_check.hpp"
#include "machines/werk/polywerk.hpp"

using namespace kern;
using namespace kern::test;

namespace {

constexpr int kBlk = Engine::kBlock;
constexpr int kFrames = 1378 * kBlk;   // 2 s
float g_out[2 * kFrames];
const mach::PolyWerkTables* g_tables = nullptr;

double db(double x) { return 20.0 * std::log10(x + 1e-12); }

float hf_peak(const float* x, int from, int to, int stride) {
    const double w0 = 2.0 * 3.14159265358979 * 5000.0 / 44100.0, alpha = std::sin(w0) / (2.0 * 0.7071);
    const double c = std::cos(w0), a0 = 1.0 + alpha;
    const double b0 = (1.0 + c) / 2.0 / a0, b1 = -(1.0 + c) / a0, b2 = b0, a1 = -2.0 * c / a0, a2 = (1.0 - alpha) / a0;
    double z[2][2] = {{0, 0}, {0, 0}};
    float m = 0.0f;
    const int start = from - 2048 < 0 ? 0 : from - 2048;
    for (int i = start; i < to; i++) {
        double v = x[i * stride];
        for (int s = 0; s < 2; s++) {
            const double y = b0 * v + z[s][0];
            z[s][0] = b1 * v - a1 * y + z[s][1];
            z[s][1] = b2 * v - a2 * y;
            v = y;
        }
        if (i >= from) m = std::fabs(float(v)) > m ? std::fabs(float(v)) : m;
    }
    return m;
}

// The move spans [at, end): the jump is measured from just before `at` to 512 frames past `end`.
float splatter(const float* x, int at, int end) {
    float w = -200.0f;
    for (int ch = 0; ch < 2; ch++) {
        const float* y = x + ch;
        const float before = hf_peak(y, at - 4000, at - 8, 2);
        const float after = hf_peak(y, end + 2048, end + 6000, 2);
        const float jump = hf_peak(y, at - 8, end + 512, 2);
        float level = 0.0f;
        for (int i = at - 4000; i < end + 6000; i++) level = std::fmax(level, std::fabs(y[2 * i]));
        const float floor = std::fmax(std::fmax(before, after), 1e-3f * level);
        w = std::fmax(w, float(db(jump) - db(floor + 1e-9f)));
    }
    return w;
}

Command set_param(int t, int param, float v) { return cmd(Cmd::SetParam, t, 0, param, 0, 0, v); }

constexpr int kT = 0;   // the track
// The two machines' knobs (core/params.cpp kPolyWerk, kSubWerk): param 0 is PRESET, 1-14 the knobs.
struct Werk {
    const char* name;
    MachineId id;
    const char* knob[15];
    int cutoff, first_env, release;   // param indices
    int enum_knobs[2];                // Enum params, whose choice 0 is PRESET (none: -1)
    int (*count)();
    const char* (*preset_name)(int);
    const char* presets[6];
};
const Werk kWerks[] = {
    {"poly", MachineId::PolyWerk,
     {"preset", "tune", "wave", "position", "detune", "unison", "osc2", "drive", "cutoff", "reso", "env amt",
      "attack", "decay", "sustain", "release"},
     8, 11, 14, {2, 5}, polywerk_preset_count, polywerk_preset_name,
     {"INIT POLY", "INIT PLUCK", "WARM PAD", "LADDER BASS", "ACID BASS", "SAW LEAD"}},
    {"sub", MachineId::SubWerk,
     {"preset", "tune", "wave 1", "wave 2", "osc 2", "sub", "noise", "feedback", "cutoff", "reso", "env amt",
      "drive", "attack", "decay", "release"},
     8, 12, 14, {-1, -1}, subwerk_preset_count, subwerk_preset_name,
     {"INIT BASS", "RUBBER BASS", "FUNK PLUCK", "ACID SQUELCH", "SYNC BASS", "CLASSIC LEAD"}},
};

int preset_index(const Werk& w, const char* name) {
    for (int i = 0; i < w.count(); i++)
        if (std::strcmp(w.preset_name(i), name) == 0) return i;
    return -1;
}

// Plays the note `note_before` blocks before frame `at` (~0.5 s), then moves the knob from v0 to
// v1 in `steps` blocks from there; renders 2 s.
float run(const Werk& w, int preset, int knob, float v0, float v1, int steps, int note_before, const char* name) {
    Engine* e = make_engine(false);
    if (g_tables) e->set_werk_tables(g_tables);
    e->command(cmd(Cmd::SetMachine, kT, 0, 0, int(w.id)));
    e->command(set_param(kT, 0, (preset + 0.5f) / float(w.count())));
    e->command(set_param(kT, w.cutoff, 0.2f));
    e->command(set_param(kT, knob, v0));
    const int at = (22050 / kBlk) * kBlk, end = at + steps * kBlk;
    for (int f = 0, s = 0; f < kFrames; f += kBlk) {
        if (f == at - note_before * kBlk) e->command(cmd(Cmd::NoteOn, kT, 0, 0, 48, 100));
        if (f >= at && s < steps) {
            s++;
            e->command(set_param(kT, knob, v0 + (v1 - v0) * float(s) / float(steps)));
        }
        e->render(g_out + 2 * f, kBlk);
    }
    const float s = splatter(g_out, at, end);
    std::printf("  %-40s splatter %+6.1f dB\n", name, s);
    if (const char* dir = std::getenv("KERN_CLICKS_DUMP")) {
        char path[256];
        std::snprintf(path, sizeof path, "%s/%s.f32", dir, name);
        for (char* p = path + std::strlen(dir) + 1; *p; p++)
            if (*p == ' ') *p = '_';
        if (FILE* f = std::fopen(path, "wb")) {
            std::fwrite(g_out, sizeof(float), size_t(2 * kFrames), f);
            std::fclose(f);
        }
    }
    delete e;
    return s;
}

// The note's own edges with an envelope knob at `v`: the note-on at ~0.5 s, the note-off 0.5 s
// later; the splatter at each against the held note (and silence) around it.
void run_edges(const Werk& w, int preset, int knob, float v, const char* name, float* on, float* off) {
    Engine* e = make_engine(false);
    if (g_tables) e->set_werk_tables(g_tables);
    e->command(cmd(Cmd::SetMachine, kT, 0, 0, int(w.id)));
    e->command(set_param(kT, 0, (preset + 0.5f) / float(w.count())));
    e->command(set_param(kT, w.cutoff, 0.2f));
    e->command(set_param(kT, knob, v));
    const int at = (22050 / kBlk) * kBlk, rel = at + 344 * kBlk;
    for (int f = 0; f < kFrames; f += kBlk) {
        if (f == at) e->command(cmd(Cmd::NoteOn, kT, 0, 0, 48, 100));
        if (f == rel) e->command(cmd(Cmd::NoteOff, kT, 0, 0, 48));
        e->render(g_out + 2 * f, kBlk);
    }
    *on = splatter(g_out, at, at);
    *off = splatter(g_out, rel, rel);
    std::printf("  %-40s note-on %+6.1f dB  note-off %+6.1f dB\n", name, *on, *off);
    if (const char* dir = std::getenv("KERN_CLICKS_DUMP")) {
        char path[256];
        std::snprintf(path, sizeof path, "%s/%s.f32", dir, name);
        for (char* q = path + std::strlen(dir) + 1; *q; q++)
            if (*q == ' ') *q = '_';
        if (FILE* f = std::fopen(path, "wb")) {
            std::fwrite(g_out, sizeof(float), size_t(2 * kFrames), f);
            std::fclose(f);
        }
    }
    delete e;
}

constexpr float kLimit = 10.0f;   // dB of splatter a move may make (test_engine_clicks.cpp)

}  // namespace

int main(int argc, char** argv) {
    auto* tables = new mach::PolyWerkTables;
    CHECK(tables->build_all() == mach::PolyWerkTables::kCount);
    g_tables = tables;
    const char* only = argc > 1 ? argv[1] : nullptr;
    for (const Werk& w : kWerks) {
        if (only && (std::strcmp(only, "poly") == 0 || std::strcmp(only, "sub") == 0) && std::strcmp(only, w.name) != 0) continue;
        const bool all = !only || std::strcmp(only, w.name) == 0;
        for (const char* pname : w.presets) {
            const int p = preset_index(w, pname);
            CHECK(p >= 0);
            if (p < 0) continue;
            for (int k = 1; k <= 14; k++) {
                if (!all && std::strcmp(only, w.knob[k]) != 0) continue;
                const bool is_enum = k == w.enum_knobs[0] || k == w.enum_knobs[1];
                // Enum knobs start from their first real choice (choice 0 is PRESET): WAVE's
                // classic saw (3 of 37), UNISON's 1 (1 of 5).
                const float base = k == w.cutoff ? 0.2f : !is_enum ? 0.5f : k == 2 ? 3.5f / 37.0f : 1.5f / 5.0f;
                const bool env = k >= w.first_env;
                struct Way { const char* how; float d; int steps; int before; } ways[] = {
                    {"detent up", 1.0f / 128.0f, 1, 344}, {"detent down", -1.0f / 128.0f, 1, 344},
                    {"jump up", 0.4f, 1, 344}, {"jump down", -0.4f, 1, 344},
                    {"turn up", 0.4f, 51, 344}, {"turn down", -0.4f, 51, 344},
                    {"jump up early", 0.4f, 1, 20}, {"jump down early", -0.4f, 1, 20},
                    {"turn up early", 0.4f, 51, 20}, {"turn down early", -0.4f, 51, 20}};
                for (const Way& way : ways) {
                    if (way.before < 100 && !env) continue;
                    if (is_enum && way.d < 0) continue;
                    if (!shard_take()) continue;   // make test runs this in shards
                    char name[80];
                    std::snprintf(name, sizeof name, "%s %s %s", pname, w.knob[k], way.how);
                    const float s = run(w, p, k, base, base + way.d, way.steps, way.before, name);
                    if (s > kLimit) std::fprintf(stderr, "  %s: %+.1f dB of splatter over %.0f\n", name, s, kLimit);
                    CHECK(s <= kLimit);
                }
            }
            if (only && std::strcmp(only, "edges") != 0 && !all) continue;
            if (only && all && false) continue;
            for (int k = w.first_env; k <= 14; k++)
                for (float v : {0.0f, 0.25f, 0.5f}) {
                    if (!shard_take()) continue;
                    char name[80];
                    std::snprintf(name, sizeof name, "%s %s at %.2f", pname, w.knob[k], v);
                    float on = 0, off = 0;
                    run_edges(w, p, k, v, name, &on, &off);
                    // The note-on: up to +12.5 dB (a pluck) while POLYWERK's cutoff and env amount
                    // smoothers glided from where they were left at the last sound (Synth::setPatch).
                    // RELEASE turned down: up to +22 dB at the note-off before the knob floors.
                    if (on > kLimit) std::fprintf(stderr, "  %s: note-on %+.1f dB over %.0f\n", name, on, kLimit);
                    CHECK(on <= kLimit);
                    if (k == w.release) {
                        if (off > kLimit) std::fprintf(stderr, "  %s: note-off %+.1f dB over %.0f\n", name, off, kLimit);
                        CHECK(off <= kLimit);
                    }
                }
        }
    }
    delete tables;
    return finish("test_werk_clicks");
}
