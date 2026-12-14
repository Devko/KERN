// Clicks through the whole engine: a held note (bass, chords) or a long kick, one control move
// made at a block boundary, and the splatter of the output around it: the peak above 5 kHz in the
// 12 ms after the move against the steadier side, as tests/test_machines_quality.cpp measures it,
// floored 60 dB under the signal. The held notes are dark (CUTOFF ~150 Hz) so a step stands out.
//
// Each move is held under kLimit dB. Before 2026-12-12 the worst of them, all fixed since:
//   master DJ filter out of bypass +49 dB, LP to HP +55, XY on the filter +49 (dj_wet_),
//   STOP twice / a machine change (kill_all) +27 to +32 (Engine::cut),
//   WRM off / max +22 / +26 (warm_wet_ and its glide), VA DRV 40 to 50 % +29, RES 40 to 50 % +20
//   (va.hpp tone glide), VA MOD into BP12 +21 (va.hpp mode_fade_), kick DRV +32, DRV on +39,
//   F.MODE on +41 (InsertChain::stage), kick LVL +38 (LevelGlide), master volume +6.5.
// Not held: the master delay's time (a tape-style pitch glide, by design) and the reverb's size.
//
// And the Q-Link scan (param_scan): every SOUND and FILTER parameter of every machine turned
// under a sounding note, detent by detent and fast. Its one source over kLimit, fixed since: a
// drum's F.MODE from one mode to another, +34 dB on the snare, +20 on the hat, +11 on the perc,
// +5 on the kick (InsertChain::stage, mode_xf_). The VA envelope knobs (ATK DEC SUS REL),
// including SUS at the shortest DEC and DEC / REL at their ends, measured -3 dB or less. VA POLY
// is scanned in LP24 as VA is: in the factory chord's LP12 the held MIN7's own HF floored every
// VA POLY reading at about 0 dB (SUS -0.5, DEC -3), which read as "15 dB worse than VA" and was
// the floor; in LP24 its envelope knobs measure -16 to -20 dB, as VA's do.
//
// And RESET PERFORM (perform_reset, LV30): each performance effect, and every overlay at once,
// back to neutral under a held note through their own fades and glides.
//
// And pads on VA POLY (poly_pads, poly_play): chords pressed, overlapped, stolen, retriggered and
// let go with pad pressure on CUTOFF, Q-Link moves between them measured as a null (the render
// with the move minus the render without it, so the chords' own HF cancels). Before 2026-12-12:
// a pad's NoteOff let only the root of its chord go, so with SUS up the other notes held for ever
// (-3.6 dBFS a second after the release; VaPoly::set_key), and one detent of the pulse width
// stepped its DC and edge, +10.5 dB (VaVoice's width glide). DEC and SUS measured -23 / -15 dB
// there, before and after: the envelope knobs themselves do not click.
//
// KERN_CLICKS_DUMP=dir writes each render as interleaved f32; KERN_CLICKS_DEMO=dir renders 60 s of
// both demos, whole and per solo, for a scan; KERN_CLICKS_STEAL prints the drum steal fades.
// KERN_CLICKS_SCAN_ONLY runs the scan alone, KERN_CLICKS_PADS_ONLY the pads alone;
// KERN_CLICKS_SCAN=1 prints every case of both; with
// KERN_CLICKS_JUMP=1 its single detent is a jump to the far end instead (SetParam, as a drag on
// the screen can make), for a look, not a test.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <functional>

#include "core/factory.hpp"
#include "core/params.hpp"
#include "engine/headless.hpp"
#include "engine/storage.hpp"
#include "engine_check.hpp"
#include <unistd.h>

using namespace kern;
using namespace kern::test;

namespace {

constexpr int kBlk = Engine::kBlock;
constexpr int kFrames = 1378 * kBlk;   // 2 s
float g_out[2 * kFrames];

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

struct Splat {
    float rel;    // dB over the steadier side (floored 60 dB under the signal)
    float abs;    // the jump's HF peak, dBFS
};

// Both channels of the interleaved output; the worse one.
Splat splatter(const float* x, int at) {
    Splat w{-200.0f, -200.0f};
    for (int ch = 0; ch < 2; ch++) {
        const float* y = x + ch;
        const float before = hf_peak(y, at - 4000, at - 8, 2);
        const float after = hf_peak(y, at + 2048, at + 6000, 2);
        const float jump = hf_peak(y, at - 8, at + 512, 2);
        float level = 0.0f;
        for (int i = at - 4000; i < at + 6000; i++) level = std::fmax(level, std::fabs(y[2 * i]));
        const float floor = std::fmax(std::fmax(before, after), 1e-3f * level);
        const float rel = float(db(jump) - db(floor + 1e-9f));
        if (rel > w.rel) w = Splat{rel, float(db(jump))};
    }
    return w;
}

using Setup = std::function<void(Engine&)>;

// Renders 1 s, applies `act` at the block starting at frame 0.5 s (rounded to a block), renders
// on to 2 s, and measures the splatter there.
Splat run(const Setup& setup, const Setup& act, const char* name) {
    Engine* e = make_engine();
    setup(*e);
    const int at = (22050 / kBlk) * kBlk;
    for (int f = 0; f < kFrames; f += kBlk) {
        if (f == at) act(*e);
        e->render(g_out + 2 * f, kBlk);
    }
    const Splat s = splatter(g_out, at);
    std::printf("  %-34s splatter %+6.1f dB  (HF peak %6.1f dBFS)\n", name, s.rel, s.abs);
    if (const char* dir = std::getenv("KERN_CLICKS_DUMP")) {
        char path[256];
        std::snprintf(path, sizeof path, "%s/%s.f32", dir, name);
        if (FILE* f = std::fopen(path, "wb")) {
            std::fwrite(g_out, sizeof(float), size_t(2 * kFrames), f);
            std::fclose(f);
        }
    }
    delete e;
    return s;
}

Command set_param(int t, int param, float v) { return cmd(Cmd::SetParam, t, 0, param, 0, 0, v); }

// A held bass: factory track 4, SUSTAIN up so the note holds, the other tracks silent (stopped).
void held(Engine& e, int t, int note) {
    e.command(set_param(t, 13, 1.0f));   // SUSTAIN
    e.command(set_param(t, 4, 0.25f));   // CUTOFF ~150 Hz: little above 5 kHz, so a click stands out
    e.command(set_param(t, 5, 0.0f));    // RESO
    e.command(set_param(t, 6, 0.0f));    // ENV AMT: none
    e.command(set_param(t, 10, 0.0f));   // DRIVE
    Command c = cmd(Cmd::NoteOn, t, 0, 0, note, 100);
    e.command(c);
}

void demo_dump(const char* dir) {
    for (int solo = -1; solo < 8; solo++) {
        for (int demo : {int(kDemoSet), int(kDemoDepth)}) {
            Engine* e = make_engine();
            if (solo >= 0) e->command(cmd(Cmd::SetSolo, solo, 0, 0, 1));
            char path[256];
            std::snprintf(path, sizeof path, "%s/demo%d-solo%d.f32", dir, demo, solo);
            FILE* f = std::fopen(path, "wb");
            render_offline(*e, 60.0, demo, [](void* u, const float* s, int n) {
                std::fwrite(s, sizeof(float), size_t(2 * n), static_cast<FILE*>(u));
            }, f);
            std::fclose(f);
            delete e;
        }
    }
}

// A drum steal: hits at 0 and 50 ms take both voices, a third at 100 ms steals the older. With
// the third at velocity 1 what is left is the old voice's fade; at full velocity, the new hit.
void drum_steals() {
    struct D { int track; int decay_param; } ds[] = {{kFKick, 4}, {kFClap, 4}, {kFHat, 4}, {kFOpenHat, 4}, {kFPerc, 4}};
    for (const D& d : ds) {
        for (int vel : {1, 100}) {
            for (float dec : {0.6f, 1.0f}) {
                Engine* e = make_engine();
                e->command(set_param(d.track, d.decay_param, dec));
                const int b0 = 22050 / kBlk * kBlk, b1 = b0 + 2240, b2 = b0 + 4416;
                for (int f = 0; f < kFrames; f += kBlk) {
                    if (f == b0 || f == b1) e->command(cmd(Cmd::NoteOn, d.track, 0, 0, 60, 120));
                    if (f == b2) e->command(cmd(Cmd::NoteOn, d.track, 0, 0, 60, vel));
                    e->render(g_out + 2 * f, kBlk);
                }
                float lvl = 0.0f;
                for (int i = b2 - 256; i < b2; i++) lvl = std::fmax(lvl, std::fabs(g_out[2 * i]));
                const float before = hf_peak(g_out, b2 - 1500, b2 - 8, 2);
                const float jump = hf_peak(g_out, b2 - 8, b2 + 300, 2);
                std::printf("  steal track %d dec %.1f vel %3d: old level %6.1f dBFS, HF before %6.1f, at steal %6.1f dBFS\n",
                            d.track, dec, vel, db(lvl), db(before), db(jump));
                delete e;
            }
        }
    }
}

constexpr float kLimit = 10.0f;     // dB of splatter a move may make
constexpr float kNoLimit = 1e9f;    // measured and printed, not held

void check(const char* name, const Splat& s, float limit) {
    if (s.rel > limit) std::fprintf(stderr, "  %s: %+.1f dB of splatter over %.0f\n", name, s.rel, limit);
    CHECK(s.rel <= limit);
}

// A long kick (TAIL at the top: a 49 Hz sine for most of a second) with one knob moved half way.
void kick_moves() {
    struct Move { const char* name; int param; float v0, v1; } moves[] = {
        {"tune", 0, 0.5f, 0.6f}, {"sweep", 1, 0.6f, 0.2f}, {"decay", 4, 1.0f, 0.6f}, {"tone", 5, 0.5f, 0.9f},
        {"dirt", 6, 0.3f, 0.9f}, {"punch", 7, 0.8f, 0.2f}, {"drive", 8, 0.2f, 0.7f}, {"drive on", 8, 0.0f, 0.3f},
        {"cutoff", 9, 1.0f, 0.5f}, {"reso", 10, 0.2f, 0.9f}, {"f.mode lp24", 11, 0.0f, 2.5f / 7.0f},
        {"lofi", 12, 0.0f, 0.5f}, {"width", 13, 0.0f, 1.0f}, {"level", 14, 0.85f, 0.4f}, {"volume", kPVolume, 0.8f, 0.3f},
    };
    for (const Move& m : moves) {
        char name[64];
        std::snprintf(name, sizeof name, "kick %s", m.name);
        const Splat s = run([&](Engine& e) {
                e.command(set_param(kFKick, 4, 1.0f));
                e.command(set_param(kFKick, m.param, m.v0));
                e.command(cmd(Cmd::NoteOn, kFKick, 0, 0, 60, 120));
            },
            [&](Engine& e) { e.command(set_param(kFKick, m.param, m.v1)); }, name);
        check(name, s, kLimit);
    }
}


// The Q-Link scan: every // The Q-Link scan: every SOUND and FILTER parameter of every machine, turned under a sounding
// note the way a Q-Link turns it (Cmd::NudgeParam through Engine::edit_param): one 1/128 detent
// from either end of the range, and a fast turn, three detents of 2/128 a block for 8 blocks,
// from the bottom, the middle and the top. VA and VA POLY hold a pad note (NoteOn, no NoteOff)
// in the envelope's states: SUS 1; SUS 0.5 with DEC at its shortest (the sustain stage follows
// SUS at DEC's rate); and, for the envelope knobs, let go 23 ms before the turn (the release).
// The drums are a hit with DECAY at the top, and for the FILTER bank also with the insert's
// filter in (LP24, half way, RES 50 %). One engine a parameter, the voices cut and the knobs put
// back between cases.
struct ScanWorst { float rel = -200.0f; float abs = -200.0f; char how[48] = ""; };

constexpr int kScanAt = 94 * kBlk;            // the turn, 136 ms in
constexpr int kScanFrames = 2 * kScanAt;      // and as long after it

ScanWorst scan_case(Engine& e, int t, MachineId m, int param, float v0, int ctx, bool sweep, bool verbose) {
    const bool va = machine_is_va(m);
    const int note = m == MachineId::VaPoly ? 48 : (va ? 36 : 60);
    if (va) {
        e.command(set_param(t, 13, 1.0f));   // SUSTAIN
        e.command(set_param(t, 4, 0.25f));   // CUTOFF ~150 Hz: little above 5 kHz, so a click stands out
        e.command(set_param(t, 5, 0.0f));    // RESO
        e.command(set_param(t, 6, 0.0f));    // ENV AMT
        e.command(set_param(t, 10, 0.0f));   // DRIVE
        // VA POLY in LP24 too, as the bass is: the factory chord's LP12 leaves the held MIN7 at
        // -55 dBFS above 5 kHz, which floored every VA POLY reading at about 0 dB whatever the
        // move did (SUS -0.5, DEC -3: the floor, not a click). In LP24, -16 to -20 dB, as VA.
        if (m == MachineId::VaPoly && param != 8) e.command(set_param(t, 8, 0.0f));
        if (ctx == 1) {
            e.command(set_param(t, 13, 0.5f));
            e.command(set_param(t, 12, 0.0f));   // DECAY at its shortest, and FLT DECAY with it
            e.command(set_param(t, 9, 0.0f));
            e.command(set_param(t, 6, 0.5f));    // ENV AMT: FSU follows SUS (Engine::resolve_track)
        }
    } else {
        e.command(set_param(t, 4, 1.0f));        // DECAY at the top: a long hit
        if (ctx == 1) {
            e.command(set_param(t, 11, 2.5f / 7.0f));   // F.MODE LP24
            e.command(set_param(t, 9, 0.5f));           // CUTOFF ~700 Hz
            e.command(set_param(t, 10, 0.5f));          // RESO
        }
    }
    e.command(set_param(t, param, v0));
    e.command(cmd(Cmd::NoteOn, t, 0, 0, note, 100));
    const float dir = v0 > 0.5f ? -1.0f : 1.0f;
    for (int f = 0; f < kScanFrames; f += kBlk) {
        if (ctx == 2 && f == kScanAt - 1024) e.command(cmd(Cmd::NoteOff, t, 0, 0, note));
        if (!sweep && f == kScanAt) {
            if (std::getenv("KERN_CLICKS_JUMP")) e.command(set_param(t, param, v0 > 0.5f ? 0.0f : 1.0f));
            else e.command(cmd(Cmd::NudgeParam, t, 0, param, 0, 0, dir / 128.0f));
        }
        if (sweep && f >= kScanAt && f < kScanAt + 8 * kBlk)
            for (int k = 0; k < 3; k++) e.command(cmd(Cmd::NudgeParam, t, 0, param, 0, 0, dir * 2.0f / 128.0f));
        e.render(g_out + 2 * f, kBlk);
    }
    if (ctx != 2) e.command(cmd(Cmd::NoteOff, t, 0, 0, note));
    const Splat s = splatter(g_out, kScanAt);
    ScanWorst w;
    // Under -100 dBFS above 5 kHz is not a click anyone hears, whatever it is over the floor.
    w.rel = s.abs < -100.0f ? -200.0f : s.rel;
    w.abs = s.abs;
    static const char* const ctxs[] = {"sus 1", "sus .5 dec 0", "released"};
    std::snprintf(w.how, sizeof w.how, "%s from %.2f, %s", sweep ? "sweep" : "nudge", double(v0),
                  va ? ctxs[ctx] : (ctx ? "hit, LP24" : "hit"));
    if (verbose) std::printf("    %-8s %-10s %-34s %+6.1f dB (%6.1f dBFS)\n", machine_name(m),
                             param_def(m, param).name, w.how, double(s.rel), double(s.abs));
    return w;
}

ScanWorst scan_param(MachineId m, int t, int param, bool verbose) {
    Engine* e = make_engine();
    // The track alone and dry: no send tails from one case into the next.
    for (int p : {int(kPDelay), int(kPReverb), int(kPChorus), int(kPDuck)}) e->command(set_param(t, p, 0.0f));
    float saved[kTrackParams];
    for (int i = 0; i < kTrackParams; i++) saved[i] = e->project().tracks[t].params[i];
    const bool va = machine_is_va(m);
    const bool env = va && param >= 11 && param <= 14;
    const int nctx = va ? (env ? 3 : 2) : (param >= 8 ? 2 : 1);
    static float quiet[2 * kBlk];
    ScanWorst worst;
    for (int ctx = 0; ctx < nctx; ctx++) {
        struct C { float v0; bool sweep; } cs[] = {{0.0f, false}, {1.0f, false}, {0.0f, true}, {0.5f, true}, {1.0f, true}};
        for (const C& c : cs) {
            const ScanWorst w = scan_case(*e, t, m, param, c.v0, ctx, c.sweep, verbose);
            if (w.rel > worst.rel) worst = w;
            // Cut (STOP twice), the knobs back, and 50 ms for the cut's fade and the filter's ring.
            e->command(cmd(Cmd::Stop, 0, 0, 0, 1));
            for (int i = 0; i < kTrackParams; i++)
                if (e->project().tracks[t].params[i] != saved[i]) e->command(set_param(t, i, saved[i]));
            for (int b = 0; b < 35; b++) e->render(quiet, kBlk);
        }
    }
    delete e;
    return worst;
}

void param_scan() {
    const bool verbose = std::getenv("KERN_CLICKS_SCAN") != nullptr;
    struct M { MachineId m; int track; } ms[] = {
        {MachineId::Kick, kFKick}, {MachineId::Snare, kFClap}, {MachineId::Hat, kFHat},
        {MachineId::Perc, kFPerc}, {MachineId::Va, kFBass}, {MachineId::VaPoly, kFChords},
    };
    for (const M& mm : ms) {
        for (int param = 0; param < 16; param++) {
            const ParamDef& d = param_def(mm.m, param);
            if (d.target == kTgtNone) continue;
            if (!shard_take()) continue;   // make test runs this in shards
            // Switches too (WAVE's and OSC 2's zones, CLAP, GROUP, CHORD, F.MODE): none clicks.
            const ScanWorst worst = scan_param(mm.m, mm.track, param, verbose);
            std::printf("  scan %-8s %-10s worst %+6.1f dB (%6.1f dBFS) %s\n", machine_name(mm.m), d.name,
                        double(worst.rel), double(worst.abs), worst.how);
            char name[64];
            std::snprintf(name, sizeof name, "scan %s %s", machine_name(mm.m), d.name);
            check(name, Splat{worst.rel, worst.abs}, kLimit);
        }
    }
}


// --- pads on VA POLY ---------------------------------------------------------------------------
//
// A performance as events on frames; `group` >= 0 marks the events a null leaves out together.
struct PEv { int frame; Command c; int group; };   // group: events removed together for the null
constexpr int kPolyFrames = 1378 * kBlk;
float g_pa[2 * kPolyFrames], g_pb[2 * kPolyFrames];

void poly_render(const PEv* ev, int nev, int skip_group, float* out, const Setup& setup) {
    Engine* e = make_engine();
    const int t = kFChords;
    for (int p : {int(kPDelay), int(kPReverb), int(kPChorus), int(kPDuck)}) e->command(set_param(t, p, 0.0f));
    setup(*e);
    int k = 0;
    for (int f = 0; f < kPolyFrames; f += kBlk) {
        while (k < nev && ev[k].frame <= f) {
            if (ev[k].group != skip_group || ev[k].group < 0) e->command(ev[k].c);
            k++;
        }
        e->render(out + 2 * f, kBlk);
    }
    delete e;
}

// The null: B (all) minus A (the group left out), HF of the difference at the move against after it.
Splat null_splat(const float* a, const float* b, int at) {
    static float d[2 * kPolyFrames];
    for (int i = 0; i < 2 * kPolyFrames; i++) d[i] = b[i] - a[i];
    Splat w{-200.0f, -200.0f};
    for (int ch = 0; ch < 2; ch++) {
        const float* y = d + ch;
        const float after = hf_peak(y, at + 2048, at + 6000, 2);
        const float jump = hf_peak(y, at - 8, at + 512, 2);
        float level = 0.0f;
        for (int i = at - 4000; i < at + 6000; i++) level = std::fmax(level, std::fabs(b[2 * i + ch]));
        const float floor = std::fmax(after, 1e-3f * level);
        const float rel = float(db(jump) - db(floor + 1e-9f));
        if (rel > w.rel) w = Splat{rel, float(db(jump))};
    }
    return w;
}

// Pads played on VA POLY the way a player does, with Q-Link moves between them, each move
// measured as a null: the render with it against the same render without it (null_splat). The
// chord's own HF cancels, so what is left at the move is what the move did.
//
// The pads (MIN7, four voices each, eight slots): a chord, a second over it (all eight voices),
// a third that steals, the first let go, the second let go and pressed again, both let go into
// their release, a last one alone. Pressure follows every held pad from 72 ms on in 10 ms steps
// (engine/pressure.hpp: CUTOFF by default). The moves fall between the pads, a detent or a fast
// turn (three detents of 2/128 a block for 8 blocks), up and down in turn.
constexpr int kPolyMoves[] = {200, 420, 680, 950, 1150, 1420, 1700};   // ms

float poly_play_param(int param, float sus, float dec, bool verbose) {
    const int t = kFChords;
    static PEv ev[2048];
    int n = 0;
    auto add = [&](int ms, Command c, int g) { ev[n++] = PEv{(ms * 441 / 10 / kBlk) * kBlk, c, g}; };
    struct Pad { int on, note, off; } pads[] = {
        {20, 48, 560}, {120, 55, 780}, {330, 51, 1080}, {820, 55, 1080}, {1300, 60, 1600},
    };
    for (const Pad& pd : pads) {
        add(pd.on, cmd(Cmd::NoteOn, t, 0, 0, pd.note, 100), -1);
        for (int ms = pd.on + 72; ms < pd.off; ms += 10)
            add(ms, cmd(Cmd::PadPressure, t, 0, 0, 0, 0, 0.3f + 0.25f * std::sin(float(ms) * 0.013f)), -1);
        add(pd.off, cmd(Cmd::NoteOff, t, 0, 0, pd.note), -1);
    }
    int g = 0;
    for (int ms : kPolyMoves) {
        const float dir = (g / 2) % 2 ? -1.0f : 1.0f;
        if (g % 2 == 0) add(ms, cmd(Cmd::NudgeParam, t, 0, param, 0, 0, dir / 128.0f), g);
        else
            for (int b = 0; b < 8; b++)
                for (int r = 0; r < 3; r++) {
                    ev[n++] = PEv{(ms * 441 / 10 / kBlk + b) * kBlk, cmd(Cmd::NudgeParam, t, 0, param, 0, 0, dir * 2.0f / 128.0f), g};
                }
        g++;
    }
    std::stable_sort(ev, ev + n, [](const PEv& x, const PEv& y) { return x.frame < y.frame; });
    const Setup setup = [&](Engine& e) {
        e.command(cmd(Cmd::KeySet, 0, 0, 1, 0));   // FREE (WM2): the fixed MIN7 on every pad, as measured before
        e.command(set_param(t, 8, 0.0f));      // F.MODE LP24: the chord dark, so a click stands out
        e.command(set_param(t, 4, 0.3f));      // CUTOFF ~250 Hz
        e.command(set_param(t, 5, 0.2f));      // RESO
        e.command(set_param(t, 6, 0.6f));      // ENV AMT: some sweep
        e.command(set_param(t, 10, 0.0f));     // DRIVE
        e.command(set_param(t, 12, dec));      // DECAY
        e.command(set_param(t, 13, sus));      // SUSTAIN
        e.command(set_param(t, 14, 0.3f));     // RELEASE ~0.4 s
    };
    poly_render(ev, n, -2, g_pb, setup);
    float worst = -200.0f;
    for (int gg = 0; gg < g; gg++) {
        poly_render(ev, n, gg, g_pa, setup);
        const Splat s = null_splat(g_pa, g_pb, (kPolyMoves[gg] * 441 / 10 / kBlk) * kBlk);
        // Under -100 dBFS above 5 kHz is not a click anyone hears, whatever it is over the floor.
        const float rel = s.abs < -100.0f ? -200.0f : s.rel;
        if (verbose)
            std::printf("    %-10s sus %.1f dec %.1f move %d at %4d ms %+6.1f dB (%6.1f dBFS)\n",
                        param_def(MachineId::VaPoly, param).name, double(sus), double(dec), gg, kPolyMoves[gg],
                        double(s.rel), double(s.abs));
        if (rel > worst) worst = rel;
    }
    return worst;
}

void poly_play() {
    const bool verbose = std::getenv("KERN_CLICKS_SCAN") != nullptr;
    for (int param = 0; param < 16; param++) {
        const ParamDef& d = param_def(MachineId::VaPoly, param);
        if (d.target == kTgtNone || param == 3) continue;   // CHORD changes what the next pad plays
        float worst = -200.0f;
        // SUS up (the chords overlap, steal and release into each other) and SUS 0 at the
        // shortest DEC (one-shots, the sustain stage following SUS at DEC's rate).
        worst = std::fmax(worst, poly_play_param(param, 0.6f, 0.5f, verbose));
        worst = std::fmax(worst, poly_play_param(param, 0.0f, 0.0f, verbose));
        std::printf("  pads VA POLY %-10s worst %+6.1f dB\n", d.name, double(worst));
        char name[64];
        std::snprintf(name, sizeof name, "pads VA POLY %s", d.name);
        check(name, Splat{worst, 0.0f}, kLimit);
    }
}

// Pads alone on VA POLY: chords held, then one more press on the block of the measure. ATTACK slow
// (~150 ms) and the sound dark, so the new chord's own onset is quiet above 5 kHz and what is left
// at the press is what it did to the voices already sounding: a steal, a retrigger, the cutoff a
// squeeze has the held chord gliding to, a choke for the shared budget.
void poly_pads() {
    const int t = kFChords;
    const auto dark = [](Engine& e, int tt) {
        for (int p : {int(kPDelay), int(kPReverb), int(kPChorus), int(kPDuck)}) e.command(set_param(tt, p, 0.0f));
        e.command(set_param(tt, 13, 0.6f));    // SUSTAIN
        e.command(set_param(tt, 11, 0.4f));    // ATTACK ~150 ms
        e.command(set_param(tt, 4, 0.25f));    // CUTOFF ~150 Hz
        e.command(set_param(tt, 5, 0.0f));     // RESO
        e.command(set_param(tt, 6, 0.5f));     // ENV AMT 0
    };
    struct Case { const char* name; int held1, held2, press, squeeze_ms; bool budget; };
    const Case cs[] = {
        {"pads free press", -1, -1, 51, -1, false},
        {"pads press over a chord", 48, -1, 51, -1, false},
        {"pads press that steals", 48, 55, 51, -1, false},
        {"pads press that retriggers", 48, 55, 55, -1, false},
        {"pads press over a squeeze", 48, -1, 55, 25, false},
        {"pads press over a squeeze, steals", 48, 51, 55, 25, false},
        {"pads press that chokes (budget)", 48, 55, 62, -1, true},
    };
    const int at = (22050 / kBlk) * kBlk;
    for (const Case& c : cs) {
        Engine* e = make_engine();
        const int t2 = kFLead;   // the budget case: a second VA POLY track, eight voices held
        dark(*e, t);
        if (c.budget) {
            e->command(cmd(Cmd::SetMachine, t2, 0, 0, int(MachineId::VaPoly)));
            dark(*e, t2);
            e->command(set_param(t2, 3, param_value_of_index(param_def(MachineId::VaPoly, 3), 3)));   // MIN7
        }
        for (int f = 0; f < kFrames; f += kBlk) {
            if (f == kBlk * 10 && c.held1 >= 0) e->command(cmd(Cmd::NoteOn, t, 0, 0, c.held1, 100));
            if (f == kBlk * 20 && c.held2 >= 0) e->command(cmd(Cmd::NoteOn, t, 0, 0, c.held2, 100));
            if (c.budget && f == kBlk * 30) e->command(cmd(Cmd::NoteOn, t2, 0, 0, 50, 100));
            if (c.budget && f == kBlk * 40) e->command(cmd(Cmd::NoteOn, t2, 0, 0, 57, 100));
            if (c.squeeze_ms > 0 && f == at - c.squeeze_ms * 44 / kBlk * kBlk)
                e->command(cmd(Cmd::PadPressure, t, 0, 0, 0, 0, 1.0f));
            if (f == at) e->command(cmd(Cmd::NoteOn, c.budget ? t2 : t, 0, 0, c.press, 100));
            e->render(g_out + 2 * f, kBlk);
        }
        const Splat s = splatter(g_out, at);
        std::printf("  %-34s splatter %+6.1f dB  (HF peak %6.1f dBFS)\n", c.name, double(s.rel), double(s.abs));
        check(c.name, s, kLimit);
        delete e;
    }

    // A pad let go lets its whole chord go. NoteOff released the root alone, so with SUS up the
    // other three notes of a MIN7 held for ever (-3.7 dBFS a second after the release): the slots
    // filled with old chords and every new press stole from the chord still held.
    {
        Engine* e = make_engine();
        for (int p : {int(kPDelay), int(kPReverb), int(kPChorus), int(kPDuck)}) e->command(set_param(t, p, 0.0f));
        e->command(set_param(t, 13, 0.6f));
        float pk = 0.0f;
        for (int f = 0; f < kFrames; f += kBlk) {
            if (f == kBlk * 10) e->command(cmd(Cmd::NoteOn, t, 0, 0, 48, 100));
            if (f == at) e->command(cmd(Cmd::NoteOff, t, 0, 0, 48));
            e->render(g_out + 2 * f, kBlk);
            if (f >= at + 44100) for (int i = 0; i < 2 * kBlk; i++) pk = std::fmax(pk, std::fabs(g_out[2 * f + i]));
        }
        std::printf("  pads chord let go: %6.1f dBFS a second after\n", db(pk));
        CHECK(db(pk) < -90.0);
        delete e;
    }
}
}  // namespace

// The XY pad held and let go over a sounding bass (review AU-2): the throw into the delay and the
// delay feedback XY Y pushes used to step, and the delay recorded the step, so it clicked again
// in every echo: -24 dBFS above 5 kHz in the tail on the dark bass, +56 dB over before the touch;
// -73 dBFS (+8 dB) since the throw ramps and the feedback glides per 16 frames.
// Measured over the echo tails, after the pad lands and after it lifts, against before the touch.
void xy_throw_tail() {
    Engine* e = make_engine();
    e->command(set_param(kFBass, kPDelay, 0.4f));
    held(*e, kFBass, 36);
    const int on = (22050 / kBlk) * kBlk, off = on + (13230 / kBlk) * kBlk;   // 0.5 s, 0.8 s
    for (int f = 0; f < kFrames; f += kBlk) {
        if (f == on) e->command(cmd(Cmd::XyFx, 0, 0, 0, 1, 1000, 0.5f));
        if (f == off) e->command(cmd(Cmd::XyFx, 0, 0, 0, 0, 1000, 0.5f));
        e->render(g_out + 2 * f, kBlk);
    }
    float before = 0.0f, held_tail = 0.0f, lift_tail = 0.0f;
    for (int ch = 0; ch < 2; ch++) {
        before = std::fmax(before, hf_peak(g_out + ch, on - 8000, on - 8, 2));
        held_tail = std::fmax(held_tail, hf_peak(g_out + ch, on + 512, off - 8, 2));
        lift_tail = std::fmax(lift_tail, hf_peak(g_out + ch, off + 512, kFrames - kBlk, 2));
    }
    std::printf("  %-34s HF before %6.1f dBFS, held %6.1f, after the lift %6.1f\n", "xy throw tail", db(before),
                db(held_tail), db(lift_tail));
    check("xy throw tail, held", Splat{float(db(held_tail) - db(before + 1e-9f)), float(db(held_tail))}, kLimit);
    check("xy throw tail, lifted", Splat{float(db(lift_tail) - db(before + 1e-9f)), float(db(lift_tail))}, kLimit);
    delete e;
}

// The crossfader across 50 % and back inside the machine change's fade, with scene B playing
// another machine on the bass (review AU-4). Going back used to drop the fade: the half-faded
// machine jumped to full, +18.6 dB. And a fader resting on the centre (63 <-> 64 in 7 bits) swapped
// machines every few blocks; now it takes 48 % to go back to A once at B.
void xfader_back_and_forth() {
    for (int mode = 0; mode < 2; mode++) {
        Project* p = new Project;
        factory_project(*p);
        p->scenes[1].machine[kFBass] = uint8_t(int(MachineId::VaPoly) + 1);
        Engine* e = new Engine;
        e->init(44100.0f);
        e->set_project(*p);
        delete p;
        e->command(cmd(Cmd::Crossfader, 0, 0, 0, 0, mode, 0.0f));   // mode 1: the panel's fader
        held(*e, kFBass, 36);
        const int at = (22050 / kBlk) * kBlk, flicker = 64 * kBlk;
        static EngineView v;
        int swaps = 0, heard = -1;
        for (int f = 0; f < kFrames; f += kBlk) {
            if (mode == 0) {   // across and straight back, one block apart
                if (f == at) e->command(cmd(Cmd::Crossfader, 0, 0, 0, 0, 0, 0.51f));
                if (f == at + kBlk) e->command(cmd(Cmd::Crossfader, 0, 0, 0, 0, 0, 0.45f));
            } else if (f >= at && f < at + flicker) {   // the panel's fader resting on the centre
                e->command(cmd(Cmd::Crossfader, 0, 0, 0, 0, 1, (f / kBlk) % 3 ? 64.0f / 127.0f : 63.0f / 127.0f));
            }
            e->render(g_out + 2 * f, kBlk);
            e->build_view(v);
            if (heard >= 0 && v.machine_heard[kFBass] != heard) swaps++;
            heard = v.machine_heard[kFBass];
        }
        const char* name = mode == 0 ? "xfader across 50 % and back" : "xfader resting on 50 %";
        if (mode == 1) CHECK(swaps == 1);   // to B once, not back and forth with the flicker
        Splat s = splatter(g_out, at);
        if (mode == 1) {   // the whole flicker, against before it
            float before = 0.0f, during = 0.0f;
            for (int ch = 0; ch < 2; ch++) {
                before = std::fmax(before, hf_peak(g_out + ch, at - 4000, at - 8, 2));
                during = std::fmax(during, hf_peak(g_out + ch, at + 512, at + flicker, 2));
            }
            s = Splat{float(db(during) - db(before + 1e-9f)), float(db(during))};
        }
        std::printf("  %-34s splatter %+6.1f dB  (HF peak %6.1f dBFS)\n", name, s.rel, s.abs);
        check(name, s, kLimit);
        delete e;
    }
}

// RESET PERFORM (LV30) under a held note: every overlay goes back through its own fade or glide.
// The note held with each performance effect at full (the reset rides it out over FX GLIDE's
// release), and with all of them at once: an effect, two kills, the XY field, a macro on CUTOFF,
// ENERGY, TRANSPOSE, and the beat repeat; the reset lands at once (SHIFT), at a block start.
void perform_reset() {
    for (int t : {int(kFBass), int(kFChords)}) {
        const int note = t == kFBass ? 36 : 48;
        const char* tn = t == kFBass ? "bass" : "chords";
        auto base = [&](Engine& e) {
            e.command(set_param(t, kPDelay, 0.4f));
            e.command(set_param(t, kPReverb, 0.4f));
            held(e, t, note);
        };
        const Command reset = cmd(Cmd::PerformReset, 0, 0, 1, 1);
        char name[64];
        for (int slot = 1; slot <= 15; slot++) {
            if (slot == 13) continue;   // MORPH: the crossfader's, not a pad's
            std::snprintf(name, sizeof name, "%s reset fx %d", tn, slot);
            const Splat s = run([&](Engine& e) { base(e); e.command(cmd(Cmd::PerfFx, 0, 0, 0, slot, 127)); },
                                [&](Engine& e) { e.command(reset); }, name);
            check(name, s, kLimit);
        }
        for (int with_repeat = 0; with_repeat < 2; with_repeat++) {
            std::snprintf(name, sizeof name, "%s reset all%s", tn, with_repeat ? " + repeat" : "");
            auto all = [&](Engine& e) {
                    base(e);
                    e.command(cmd(Cmd::MacroLearn, 0, 0, 0, 1, 0));   // macro 1: CUTOFF up
                    e.command(set_param(t, 4, 0.7f));
                    e.command(cmd(Cmd::MacroLearn, 0, 0, 0, 0));
                    e.command(cmd(Cmd::MacroSet, 0, 0, 0, 0, 0, 1.0f));
                    e.command(cmd(Cmd::PerfFx, 0, 0, 0, 1, 127));
                    e.command(cmd(Cmd::KillEq, 0, 0, 0, 1 | 4, 1));
                    e.command(cmd(Cmd::XyFx, 0, 0, 0, 1, 500, 0.9f));
                    e.command(cmd(Cmd::Energy, 0, 0, 0, 0, -30));
                    e.command(cmd(Cmd::Transpose, 0, 0, 0, 0, 3));
            };
            if (!with_repeat) {
                check(name, run(all, [&](Engine& e) { e.command(reset); }, name), kLimit);
                continue;
            }
            // The beat repeat engaged 0.25 s in (on what it has heard), the reset 0.25 s later.
            Engine* e = make_engine();
            all(*e);
            const int on = (11025 / kBlk) * kBlk, at = (22050 / kBlk) * kBlk;
            for (int f = 0; f < kFrames; f += kBlk) {
                if (f == on) e->command(cmd(Cmd::BeatRepeat, 0, 0, 0, 16));
                if (f == at) e->command(reset);
                e->render(g_out + 2 * f, kBlk);
            }
            const Splat sp = splatter(g_out, at);
            std::printf("  %-34s splatter %+6.1f dB  (HF peak %6.1f dBFS)\n", name, sp.rel, sp.abs);
            check(name, sp, kLimit);
            delete e;
        }
    }
}

// LV29 (live review LP7): a project change at the launch line fades the tracks' way into the buses,
// not the output, so the reverb's tail rings through the swap into the next project. TAILS plays
// with every track sending into a long reverb; QUIET (every track muted) waits for the line. Before
// LV29 the output was silent from the fade's end to the line and a little after (the whole output
// faded); now the quietest 6 ms anywhere from the fade to after the line still holds the tail, and
// neither the fade nor the swap clicks.
void project_swap_tails() {
    char dir[] = "/tmp/kern-tails-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    Engine* e = new Engine;
    e->init(44100.0f);
    Storage* st = new Storage;
    st->init(dir);
    st->startup(*e, true);
    auto name = [&](const char* n) {
        char buf[kProjectNameLen] = {};
        std::strncpy(buf, n, kProjectNameLen - 1);
        for (int k = 0; k < 3; k++) {
            Command c = cmd(Cmd::ProjectName, 0, 0, 0, k);
            std::memcpy(&c.b, buf + 8 * k, 4);
            std::memcpy(&c.f, buf + 8 * k + 4, 4);
            e->command(c);
        }
    };
    auto serve = [&](const Command& c) {
        e->command(c);
        run_blocks(*e, 1);
        while (st->poll(*e)) {}
        run_blocks(*e, 40);
    };
    const int tracks = e->project().track_count;
    for (int t = 0; t < tracks; t++) e->command(cmd(Cmd::SetMute, t, 0, 0, 1));
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 100.0f));
    name("QUIET");
    serve(cmd(Cmd::ProjectSaveAs, 0, 0, 0, 0));
    for (int t = 0; t < tracks; t++) {
        e->command(cmd(Cmd::SetMute, t, 0, 0, 0));
        e->command(set_param(t, kPReverb, 0.8f));
    }
    e->command(cmd(Cmd::MasterNudge, 0, 0, kMReverbSize, 0, 0, 1.0f));   // the longest reverb
    e->command(cmd(Cmd::SetTempo, 0, 0, 0, 0, 0, 120.0f));
    e->command(cmd(Cmd::SetLaunchQuantize, 0, 0, 0, 5));   // 1/4: the line half a second on
    name("TAILS");
    serve(cmd(Cmd::ProjectSaveAs, 0, 0, 0, 0));
    static EngineView v;
    e->build_view(v);
    int quiet = -1;
    for (int i = 0; i < v.proj_count; i++)
        if (std::strcmp(v.proj[i].name, "QUIET") == 0) quiet = i;
    CHECK(quiet >= 0);
    e->command(cmd(Cmd::PlayFromTop));
    const int n = 4 * 44100 / kBlk * kBlk;
    static float out[2 * 4 * 44100];
    int fade_at = -1, line_at = -1;
    const int press = (44100 / kBlk) * kBlk;   // 1 s in, the reverb full
    for (int f = 0; f < n; f += kBlk) {
        if (f == press) e->command(cmd(Cmd::ProjectLoad, 0, 0, 0, quiet, int32_t(v.proj_gen)));
        if (f == press + kBlk) while (st->poll(*e)) {}
        e->render(out + 2 * f, kBlk);
        if (fade_at < 0 && e->switching()) fade_at = f;
        if (line_at < 0 && e->project().bpm == 100.0f) line_at = f;
    }
    CHECK(fade_at > press && line_at > fade_at && line_at + 12000 < n);
    if (fade_at > press && line_at > fade_at && line_at + 12000 < n) {
        auto rms = [&](int from, int len) {
            double s = 0.0;
            for (int i = from; i < from + len; i++) s += 0.5 * (double(out[2 * i]) * out[2 * i] + double(out[2 * i + 1]) * out[2 * i + 1]);
            return std::sqrt(s / len);
        };
        const double tail = rms(line_at + 2048, 4410);   // QUIET is muted: the reverb alone
        double least = 1.0;
        for (int at = fade_at; at + 256 <= line_at + 2048; at += 64) least = std::min(least, rms(at, 256));
        const Splat fade = splatter(out, fade_at), line = splatter(out, line_at);
        std::printf("  %-34s tail %6.1f dBFS, quietest 6 ms %6.1f dBFS; fade %+5.1f dB, line %+5.1f dB\n",
                    "project change, reverb tail", db(tail), db(least), fade.rel, line.rel);
        CHECK(tail > 1e-3);           // the reverb rings on into QUIET
        CHECK(least > 0.25 * tail);   // no hole: it rang through the swap
        check("project change: the fade", fade, kLimit);
        check("project change: the line", line, kLimit);
    }
    delete st;
    delete e;
}

int main() {
    if (std::getenv("KERN_CLICKS_PADS")) { poly_pads(); return 0; }
    if (std::getenv("KERN_CLICKS_STEAL")) {
        drum_steals();
        return 0;
    }
    if (const char* d = std::getenv("KERN_CLICKS_DEMO")) {
        demo_dump(d);
        return 0;
    }
    if (std::getenv("KERN_CLICKS_SCAN_ONLY")) {
        param_scan();
        return finish("test_engine_clicks");
    }
    if (std::getenv("KERN_CLICKS_PADS_ONLY")) {
        poly_pads();
        poly_play();
        return finish("test_engine_clicks");
    }
    param_scan();   // sharded per parameter inside
    if (shard_take()) poly_pads();
    if (shard_take()) poly_play();
    if (shard_take()) kick_moves();
    if (shard_take()) perform_reset();
    if (shard_take()) xy_throw_tail();
    if (shard_take()) xfader_back_and_forth();
    if (shard_take()) project_swap_tails();
    struct Move { const char* name; float v0, v1; int param; float limit; };
    for (int t : {int(kFBass), int(kFChords)}) {
        const int note = t == kFBass ? 36 : 48;
        const char* tn = t == kFBass ? "bass" : "chords";
        char name[64];
        const Move moves[] = {
            {"cutoff", 0.3f, 0.8f, 4, kLimit}, {"reso", 0.1f, 0.9f, 5, kLimit}, {"env amt", 0.2f, 0.9f, 6, kLimit},
            {"tune", 0.5f, 0.6f, 0, kLimit}, {"wave", 0.0f, 0.8f, 1, kLimit}, {"osc2", 0.0f, 0.8f, 2, kLimit},
            {"sub/chord", 0.0f, 0.9f, 3, kLimit}, {"glide/detune", 0.0f, 0.9f, 7, kLimit},
            {"f.mode lp24 -> bp12", 0.0f, 0.6f, 8, kLimit}, {"f.mode lp24 -> lp12", 0.0f, 0.3f, 8, kLimit},
            {"f.mode lp24 -> hp12", 0.0f, 0.9f, 8, kLimit},
            // DRV from 0 to the top in one block: the input stage switching in, then the tone
            // glide over the whole range (+33 to +35 dB before).
            {"drive 0 -> 100%", 0.0f, 1.0f, 10, 16.0f},
            {"drive 0 -> 2%", 0.0f, 0.02f, 10, kLimit}, {"drive 40 -> 50%", 0.4f, 0.5f, 10, kLimit},
            {"reso 40 -> 50%", 0.4f, 0.5f, 5, kLimit},
            {"sustain", 1.0f, 0.3f, 13, kLimit}, {"volume", 0.8f, 0.2f, 15, kLimit}, {"pan", 0.0f, 1.0f, kPPan, kLimit},
            {"delay send", 0.0f, 1.0f, kPDelay, kLimit}, {"reverb send", 0.0f, 1.0f, kPReverb, kLimit},
            {"chorus", 0.0f, 1.0f, kPChorus, kLimit}, {"duck", 0.0f, 1.0f, kPDuck, kLimit},
        };
        for (const Move& m : moves) {
            if (!shard_take()) continue;
            std::snprintf(name, sizeof name, "%s %s", tn, m.name);
            const Splat s = run([&](Engine& e) { e.command(set_param(t, m.param, m.v0)); held(e, t, note); },
                                [&](Engine& e) { e.command(set_param(t, m.param, m.v1)); }, name);
            check(name, s, m.limit);
        }
        struct Act { const char* name; Command c; float limit; };
        const Act acts[] = {
            {"mute", cmd(Cmd::SetMute, t, 0, 0, 1), kLimit},
            {"solo other", cmd(Cmd::SetSolo, 0, 0, 0, 1), kLimit},
            {"level", cmd(Cmd::SetLevel, t, 0, 0, 0, 0, 0.2f), kLimit},
            {"clip stop", cmd(Cmd::ClipStop, t, 0, 0, 1), kLimit},
            {"stop", cmd(Cmd::Stop, 0, 0, 0, 0), kLimit},
            {"stop twice", cmd(Cmd::Stop, 0, 0, 0, 1), kLimit},
            {"stop all", cmd(Cmd::StopAll, 0, 0, 0, 1), kLimit},
            {"set machine", cmd(Cmd::SetMachine, t, 0, 0, t == kFBass ? int(MachineId::VaPoly) : int(MachineId::Va)), kLimit},
            // To a drum machine: the fading tail used to jump onto the drum bus (+37 dB, AU-3).
            {"set machine kick", cmd(Cmd::SetMachine, t, 0, 0, int(MachineId::Kick)), kLimit},
            {"set machine hat", cmd(Cmd::SetMachine, t, 0, 0, int(MachineId::Hat)), kLimit},
            {"note off", cmd(Cmd::NoteOff, t, 0, 0, note), kLimit},
            {"retrig same", cmd(Cmd::NoteOn, t, 0, 0, note, 100), kLimit},
            {"retrig other", cmd(Cmd::NoteOn, t, 0, 0, note + 7, 100), kLimit},
            {"master volume", cmd(Cmd::MasterNudge, 0, 0, kMVolume, 0, 0, -0.6f), kLimit},
            {"master filter lp", cmd(Cmd::MasterNudge, 0, 0, kMFilter, 0, 0, -0.3f), kLimit},
            {"master filter hp", cmd(Cmd::MasterNudge, 0, 0, kMFilter, 0, 0, 0.3f), kLimit},
            {"master filter lp step", cmd(Cmd::MasterNudge, 0, 0, kMFilter, 0, 0, -0.05f), kLimit},
            {"master filter lp -> hp", cmd(Cmd::MasterNudge, 0, 0, kMFilter, 0, 0, 0.6f), kLimit},
            {"master comp", cmd(Cmd::MasterNudge, 0, 0, kMComp, 0, 0, 0.6f), kLimit},
            {"master comp off", cmd(Cmd::MasterNudge, 0, 0, kMComp, 0, 0, -1.0f), kLimit},
            {"master delay time", cmd(Cmd::MasterNudge, 0, 0, kMDelayTime, 0, 0, 0.4f), kNoLimit},
            {"master rev size", cmd(Cmd::MasterNudge, 0, 0, kMReverbSize, 0, 0, 0.4f), kNoLimit},
            {"warmth off", cmd(Cmd::Master2Set, 0, 0, kM2Warmth, 0, 0, 0.0f), kLimit},
            {"warmth max", cmd(Cmd::Master2Set, 0, 0, kM2Warmth, 0, 0, 1.0f), kLimit},
            {"xy on", cmd(Cmd::XyFx, 0, 0, 0, 1, 500, 0.9f), kLimit},
            {"xy on lp", cmd(Cmd::XyFx, 0, 0, 0, 1, 0, 0.1f), kLimit},
            {"crossfader", cmd(Cmd::Crossfader, 0, 0, 0, 0, 0, 1.0f), kLimit},
            {"beat repeat", cmd(Cmd::BeatRepeat, 0, 0, 0, 16), kLimit},
            {"metronome", cmd(Cmd::Metronome, 0, 0, 0, 1), kLimit},
            {"tempo", cmd(Cmd::NudgeTempo, 0, 0, 0, 0, 0, 20.0f), kLimit},
            {"duck by a quiet kick", cmd(Cmd::NoteOn, kFKick, 0, 0, 60, 100), kLimit},
        };
        const int at = (22050 / kBlk) * kBlk;
        for (const Act& a : acts) {
            std::snprintf(name, sizeof name, "%s %s", tn, a.name);
            const Splat s = run([&](Engine& e) {
                    e.command(set_param(t, kPDelay, 0.4f));
                    e.command(set_param(t, kPReverb, 0.4f));
                    if (std::strcmp(a.name, "duck by a quiet kick") == 0) {
                        e.command(set_param(t, kPDuck, 1.0f));
                        e.command(set_param(kFKick, kPVolume, 0.01f));
                    }
                    if (std::strcmp(a.name, "master filter lp -> hp") == 0 ||
                        std::strcmp(a.name, "master filter lp step") == 0)
                        e.command(cmd(Cmd::MasterNudge, 0, 0, kMFilter, 0, 0, -0.3f));
                    held(e, t, note);
                },
                [&](Engine& e) { e.command(a.c); }, name);
            check(name, s, a.limit);
            if (std::strcmp(a.name, "beat repeat") == 0) {
                // The loop's seams, for the rest of the render: each used to cut the held note
                // mid-cycle, -30 dBFS above 5 kHz on the dark bass, +48 dB over its HF before the
                // press. A 128-frame crossfade between two phases of the note still leaves +11
                // to +12 dB of that (-66 dBFS).
                float before = 0.0f, during = 0.0f;
                for (int ch = 0; ch < 2; ch++) {
                    before = std::fmax(before, hf_peak(g_out + ch, at - 8000, at - 8, 2));
                    during = std::fmax(during, hf_peak(g_out + ch, at + 512, kFrames - kBlk, 2));
                }
                std::printf("  %-34s HF over the hold %6.1f dBFS, before %6.1f dBFS\n", name, db(during), db(before));
                CHECK(db(during) < db(before) + 20.0f);
            }
        }
    }
    return finish("test_engine_clicks");
}
