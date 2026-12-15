// KERN: NOCTURNE, the showcase song. Melodic techno in F minor at 118 BPM, about 4:55, written as a
// KERN project with the core's own types, so the file is what the engine saves (projfile.cpp).
//
//   nocturne OUTDIR                 OUTDIR/Projects/NOCTURNE/project.kern and OUTDIR/nocturne.wav
//   nocturne OUTDIR --excerpt       a ~60 s taste check: MELODY, BREAK, BUILD, PEAK
//   nocturne OUTDIR --stems         each track of PEAK alone for 8 bars, measured (the mix table)
//   nocturne OUTDIR --no-render     the project file only
//   nocturne OUTDIR --template      OUTDIR/Templates/MELODIC/project.kern: the sounds, no steps (WM12)
//
// The harmony is i - VI - iv - v (Fm9, Dbmaj7, Bbm7, Cm7), two bars a chord: minor throughout, the
// v kept minor so nothing resolves bright, no major-key lift. After the v1 taste check (too much at
// once, the kick too heavy) it follows how Böhmer, Bodzin and the Afterlife acts build theirs: a warm
// short kick, at most seven parts at once, one melodic voice in front (the arp or the lead, never
// both loud), an off-beat eighth bass on the roots, the pad filling the space, the break pads and
// melody only. The arp is a three-note cell in eighths against the 4/4 (accents every third note);
// the lead is a WAVE MONO voice in the middle register with glide and its wavetable position on a
// slow LFO.
//
// Machines: KICK, SNARE (clap, noise riser), HAT (closed, open, ride, shaker), PERC, VA MONO
// (bass), WAVE MONO (arp, lead), VA POLY (pad, chords by step lock), WAVE POLY (the break's choir,
// kit 2), FM4 (bell), GRAIN (KERN's own factory pad sample as an air bed). Song sections set the
// mutes, the morph to scene B and the repeats; the BREAK sits in bank B, which plays kit 2.
//
// Host tool, not shipped: link it against the engine library as a test is linked
// (tools/showcase/build.sh).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <vector>

#include "core/scales.hpp"
#include "core/perffx.hpp"
#include "core/presets.hpp"
#include "core/project.hpp"
#include "core/project_samples.hpp"
#include "core/projfile.hpp"
#include "core/song.hpp"
#include "engine/engine.hpp"
#include "engine/factory_samples.hpp"
#include "engine/machine_bank.hpp"
#include "engine/samples.hpp"
#include "machines/wavetable.hpp"

using namespace kern;

namespace {

constexpr double kRate = 44100.0;
constexpr float kBpm = 118.0f;   // v4: more relaxed (Roland), was 122
const char* const kPadSample = "KERN Factory/Pad/Pad C3.wav";

enum : int { KICK = 0, CLAP, HAT, OPEN, RIDE, PERC, SHAKER, NOISE, BASS, ARP, PAD, LEAD, BELL, ATMOS, kTracks = 16 };
// Patterns: bank A plays kit 1, bank B (BREAK) kit 2.
enum : int { P_INTRO = 0, P_GROOVE, P_THEME, P_MELODY, P_BUILD, P_PEAK, P_RELEASE, P_OUTRO, P_BREAK = 8 };
// Length table indices (length_steps): 0.5, 0.75, 1, 2, 3, 4, 6, 8, 12, 16 steps, held.
enum : int { L05 = 2, L075 = 3, L1 = 4, L2 = 6, L3 = 7, L4 = 8, L6 = 9, L8 = 10, L12 = 11, L16 = 12, LHOLD = 15 };
// CHORD indices (VA POLY / WAVE POLY param 3).
enum : int { kMin7 = 3, kMaj7 = 4, kMin9 = 7 };

// --- helpers --------------------------------------------------------------------------------------

float index_value(const Track& t, int param, int index) {
    return param_value_of_index(param_def(MachineId(t.machine), param), index);
}
void set(Track& t, int param, float v) { t.params[param] = v; }
void set_index(Track& t, int param, int index) { t.params[param] = index_value(t, param, index); }

void voice(Track& tr, int t, MachineId m, const char* preset, const char* name, int colour) {
    track_init(tr, m, t);
    bool found = false;
    for (int i = 0; i < factory_preset_count(m); i++) {
        if (std::strcmp(factory_preset_name(m, i), preset) != 0) continue;
        Preset pr;
        factory_preset(m, i, pr);
        preset_apply(pr, tr, false);   // without the preset's inserts (13 §8): the song was mixed before they existed
        found = true;
        break;
    }
    if (!found) {
        std::fprintf(stderr, "no factory preset %s on %s\n", preset, machine_name(m));
        std::exit(1);
    }
    std::snprintf(tr.name, sizeof tr.name, "%s", name);
    tr.colour = uint8_t(colour);
}

Step& trig(Project& p, int pat, int t, int s, int note, int vel, int len = L1, int prob = 100) {
    Step& st = step_at(p, pat, t, s);
    step_make_trig(p, t, st);
    st.note = uint8_t(note);
    st.velocity = uint8_t(std::clamp(vel, 1, 127));
    st.length = uint8_t(len);
    st.prob = uint8_t(prob);
    return st;
}

void lock(Project& p, int pat, int t, int s, int param, float v) {
    Step& st = step_at(p, pat, t, s);
    step_set_lock(st, param, v);
}

void shape(Project& p, int pat, int len = 64, int speed = kSpeedX1) {
    for (int t = 0; t < kTracks; t++) {
        track_slot(p, pat, t).length = uint8_t(len);
        track_slot(p, pat, t).speed = uint8_t(speed);
    }
}

void scene(Project& p, int sc, int t, int param, float v) {
    p.scenes[sc].mask[t] |= 1u << param;
    p.scenes[sc].value[t][param] = v;
}

// --- the harmony ----------------------------------------------------------------------------------

struct Chord {
    int bass;       // VA MONO note (its SUB an octave under)
    int pad;        // VA POLY root
    int type;       // CHORD index
    int tones[5];   // the arp's notes, low to high
    int air;        // GRAIN note (the pad sample is C3 = 60)
};
// F minor: Fm9, Dbmaj7, Bbm7, Cm7, one bar each.
const Chord kProg[4] = {
    {41, 53, kMin9, {65, 68, 72, 75, 79}, 53},
    {37, 49, kMaj7, {65, 68, 72, 73, 77}, 49},
    {46, 58, kMin7, {65, 68, 70, 73, 77}, 46},
    {48, 60, kMin7, {67, 70, 72, 75, 79}, 48},
};

// --- the sounds -----------------------------------------------------------------------------------

void sounds(Project& p) {
    Track* T = p.tracks;
    voice(T[KICK], KICK, MachineId::Kick, "TECHNO", "KICK", 0);
    set(T[KICK], 0, 0.355f);                  // TUNE: 43.7 Hz, F
    set(T[KICK], 4, 0.46f);                   // DECAY: warm and short, a subtle tail
    set(T[KICK], kPVolume, 0.66f);

    voice(T[CLAP], CLAP, MachineId::Snare, "TECHNO CLAP", "CLAP", 6);
    set(T[CLAP], kPReverb, 0.40f);
    set(T[CLAP], kPVolume, 0.40f);

    voice(T[HAT], HAT, MachineId::Hat, "TIGHT", "HAT", 2);
    set(T[HAT], kPPan, 0.56f);
    set(T[HAT], 13, 0.3f);                    // WIDTH
    set(T[HAT], kPVolume, 0.40f);
    set(T[HAT], kPDuck, 0.15f);

    voice(T[OPEN], OPEN, MachineId::Hat, "OPEN", "OPEN HAT", 10);
    set(T[OPEN], kPPan, 0.44f);
    set(T[OPEN], 13, 0.3f);
    set(T[OPEN], kPReverb, 0.10f);
    set(T[OPEN], kPVolume, 0.38f);
    set(T[OPEN], kPDuck, 0.25f);

    voice(T[RIDE], RIDE, MachineId::Hat, "RIDE", "RIDE", 11);
    set(T[RIDE], kPPan, 0.62f);
    set(T[RIDE], 13, 0.4f);
    set(T[RIDE], kPReverb, 0.15f);
    set(T[RIDE], kPVolume, 0.36f);

    voice(T[PERC], PERC, MachineId::Perc, "RIM", "RIM", 3);
    set(T[PERC], kPPan, 0.36f);
    set(T[PERC], kPDelay, 0.30f);
    set(T[PERC], kPReverb, 0.20f);
    set(T[PERC], kPVolume, 0.46f);

    voice(T[SHAKER], SHAKER, MachineId::Hat, "SHAKER", "SHAKER", 12);
    set(T[SHAKER], kPPan, 0.66f);
    set(T[SHAKER], 13, 0.35f);
    set(T[SHAKER], kPVolume, 0.31f);

    voice(T[NOISE], NOISE, MachineId::Snare, "WASH", "RISER", 14);
    set_index(T[NOISE], 11, 5);               // F.MODE HP12: air, no body
    set(T[NOISE], 9, 0.45f);                  // CUTOFF (locked up the build)
    set(T[NOISE], kPReverb, 0.55f);
    set(T[NOISE], kPDelay, 0.25f);
    set(T[NOISE], kPVolume, 0.42f);

    voice(T[BASS], BASS, MachineId::Va, "REESE", "REESE", 4);   // v3: Roland asked for a reese
    set(T[BASS], 3, 0.50f);                   // SUB: the weight under the detuned saws
    set(T[BASS], 4, 0.47f);                   // CUTOFF: ~540 Hz, the beating in the low mids
    set(T[BASS], 10, 0.40f);                  // DRIVE: warm, not snarling
    set(T[BASS], kPDuck, 0.55f);
    set(T[BASS], kPVolume, 0.66f);
    set_index(T[BASS], kPLfoRate, 6);         // 4 bars
    set(T[BASS], kPLfoDepth, 0.62f);
    set_index(T[BASS], kPLfoDest, 5);         // CUTOFF

    voice(T[ARP], ARP, MachineId::Wave, "PLUCK SWEEP", "ARP", 8);
    set(T[ARP], kPPan, 0.42f);
    set(T[ARP], kPDelay, 0.36f);
    set(T[ARP], kPReverb, 0.30f);
    set(T[ARP], kPDuck, 0.40f);
    set(T[ARP], kPVolume, 0.54f);
    set_index(T[ARP], kPLfoRate, 5);          // 2 bars
    set(T[ARP], kPLfoDepth, 0.64f);
    set_index(T[ARP], kPLfoDest, 5);          // CUTOFF

    voice(T[PAD], PAD, MachineId::VaPoly, "WARM PAD", "PAD", 13);
    set(T[PAD], kPReverb, 0.50f);
    set(T[PAD], kPChorus, 0.50f);
    set(T[PAD], kPDuck, 0.60f);
    set(T[PAD], kPVolume, 0.46f);
    set_index(T[PAD], kPLfoRate, 7);          // 8 bars
    set(T[PAD], kPLfoDepth, 0.60f);
    set_index(T[PAD], kPLfoDest, 5);          // CUTOFF

    voice(T[LEAD], LEAD, MachineId::Wave, "SCAN LEAD", "LEAD", 9);
    set(T[LEAD], 7, 0.30f);                   // GLIDE
    set(T[LEAD], 4, 0.68f);                   // CUTOFF: ~1.6 kHz, filtered (v3), not 5.5
    set(T[LEAD], 5, 0.26f);                   // RESO: a little edge at the corner
    set(T[LEAD], kPDelay, 0.34f);
    set(T[LEAD], kPReverb, 0.34f);
    set(T[LEAD], kPDuck, 0.30f);
    set(T[LEAD], kPPan, 0.52f);
    set(T[LEAD], kPVolume, 0.74f);
    set_index(T[LEAD], kPLfoRate, 6);         // 4 bars
    set(T[LEAD], kPLfoDepth, 0.66f);
    set_index(T[LEAD], kPLfoDest, 2);         // POSITION (param 1)

    voice(T[BELL], BELL, MachineId::Fm4, "GLASS", "BELL", 7);
    set(T[BELL], kPPan, 0.66f);
    set(T[BELL], kPDelay, 0.46f);
    set(T[BELL], kPReverb, 0.46f);
    set(T[BELL], kPVolume, 0.50f);

    voice(T[ATMOS], ATMOS, MachineId::Grain, "LOW CLOUD", "AIR", 15);
    set(T[ATMOS], kPReverb, 0.55f);
    set(T[ATMOS], kPVolume, 0.27f);
    set(T[ATMOS], kPDuck, 0.30f);
    {   // KERN's own pad sample (engine/factory_samples.cpp), one zone over every key.
        const int i = project_sample_add(p, kPadSample);
        SampleMap& m = T[ATMOS].smap;
        m.nzones = 1;
        m.zones[0] = kZoneDefault;
        m.zones[0].slot = uint8_t(i);
    }

    // Scene B, DEEP: everything melodic further into the sends and darker, the bass under the kick.
    scene(p, 1, BASS, 4, 0.30f);
    scene(p, 1, ARP, 4, 0.30f);
    scene(p, 1, ARP, kPDelay, 0.60f);
    scene(p, 1, PAD, kPReverb, 0.80f);
    scene(p, 1, LEAD, kPDelay, 0.55f);
    scene(p, 1, LEAD, kPReverb, 0.60f);
    scene(p, 1, BELL, kPReverb, 0.70f);
    scene(p, 1, HAT, 4, 0.30f);
    scene(p, 1, PERC, kPDelay, 0.60f);

    // The PERFORM bank: 1 ARP OPEN, 2 SPACE, 3 BASS DRIVE, 4 DARK (the master filter).
    auto target = [&](int m, int k, int t, int param, float high) {
        p.macros[m].targets[k] = MacroTarget{1, uint8_t(t), uint8_t(param), 0, high};
    };
    target(0, 0, ARP, 4, 0.95f);
    target(0, 1, ARP, 5, 0.60f);
    target(1, 0, PAD, kPReverb, 0.95f);
    target(1, 1, LEAD, kPDelay, 0.80f);
    target(1, 2, ARP, kPDelay, 0.80f);
    target(1, 3, BELL, kPDelay, 0.80f);
    target(2, 0, BASS, 10, 0.80f);
    target(2, 1, BASS, 5, 0.60f);
    target(3, 0, kMacroMaster, kMFilter, 0.15f);
}

// The break's kit (kit 2, bank B): the pad becomes WAVE POLY's choir, the air wider.
void break_kit(Project& p) {
    Kit& k = p.kits[1];
    for (int t = 0; t < kMaxTracks; t++) k.tracks[t] = p.tracks[t];
    Track& pad = k.tracks[PAD];
    voice(pad, PAD, MachineId::WavePoly, "CHOIR", "CHOIR", 13);
    set(pad, kPReverb, 0.70f);
    set(pad, kPChorus, 0.40f);
    set(pad, kPVolume, 0.50f);
    set(k.tracks[ATMOS], kPReverb, 0.75f);
    set(k.tracks[LEAD], kPReverb, 0.50f);
    set(k.tracks[LEAD], kPDelay, 0.45f);
    p.bank_kit[1] = 1;
}

// --- the parts ------------------------------------------------------------------------------------

void kick(Project& p, int pat, int bars = 4) {
    for (int s = 0; s < 16 * bars; s += 4) trig(p, pat, KICK, s, 60, s % 16 == 0 ? 124 : 116);
}
void clap(Project& p, int pat) {
    for (int bar = 0; bar < 4; bar++) {
        trig(p, pat, CLAP, bar * 16 + 4, 60, 108);
        trig(p, pat, CLAP, bar * 16 + 12, 60, 112);
    }
}
void hats(Project& p, int pat, bool closed, bool open) {
    static const int kVel[4] = {58, 40, 0, 46};
    for (int s = 0; s < 64; s++) {
        if (s % 4 == 2) {
            if (open) trig(p, pat, OPEN, s, 60, 100);
            else if (closed) trig(p, pat, HAT, s, 60, 74);
        } else if (closed) {
            trig(p, pat, HAT, s, 60, kVel[s % 4], L1, s % 4 == 1 ? 70 : 100);
        }
    }
}
void ride(Project& p, int pat) {
    for (int s = 0; s < 64; s += 2) trig(p, pat, RIDE, s, 60, s % 4 == 2 ? 92 : 58);
}
void shaker(Project& p, int pat) {
    static const int kVel[4] = {44, 30, 70, 36};
    for (int s = 0; s < 64; s++) trig(p, pat, SHAKER, s, 60, kVel[s % 4]);
}
void perc(Project& p, int pat) {   // a rim figure that answers the clap, a second voice by TUNE lock
    static const int kHit[] = {3, 10, 14, 19, 27, 30, 35, 42, 46, 51, 58, 61};
    for (int i = 0; i < int(sizeof kHit / sizeof kHit[0]); i++) {
        const int s = kHit[i];
        Step& st = trig(p, pat, PERC, s, 60, (s % 4 == 3) ? 84 : 100, L1, (i % 3 == 2) ? 70 : 100);
        (void)st;
        if (s % 8 == 3) lock(p, pat, PERC, s, 0, 0.52f);   // TUNE: a lower knock
    }
}
// The bass pulses on the off-beat eighths (the track at half speed: 64 eighths, two bars a chord),
// the last one of each chord an octave up into the next.
void bass(Project& p, int pat) {
    for (int ch = 0; ch < 4; ch++) {
        const Chord& c = kProg[ch];
        for (int e = 1; e < 16; e += 2) {
            const int s = ch * 16 + e;
            trig(p, pat, BASS, s, e == 15 ? c.bass + 12 : c.bass, e % 4 == 3 ? 112 : 96, L1);
        }
    }
}
// The arp: a three-note cell walking over the chord, accents every third 16th. `open`: the cutoff,
// `ramp`: locks rising over the pattern from `open` to `ramp`.
void arp(Project& p, int pat, float open, float ramp = -1.0f, int vel = 96) {
    static const int kCellA[3] = {0, 3, 2}, kCellB[3] = {1, 4, 2};
    for (int s = 0; s < 64; s++) {
        const Chord& c = kProg[s / 16];
        const int i = ((s / 3) % 2 == 0 ? kCellA : kCellB)[s % 3];
        trig(p, pat, ARP, s, c.tones[i], s % 3 == 0 ? vel : vel - 26, L075);
        if (ramp >= 0.0f) lock(p, pat, ARP, s, 4, open + (ramp - open) * float(s) / 63.0f);
    }
    if (ramp < 0.0f) {
        // The track's own cutoff for this pattern is not per pattern; lock the bar lines instead.
        for (int s = 0; s < 64; s++) lock(p, pat, ARP, s, 4, open);
    }
}
void pad(Project& p, int pat, int vel = 96) {
    for (int bar = 0; bar < 4; bar++) {
        const Chord& c = kProg[bar];
        trig(p, pat, PAD, bar * 16, c.pad, vel, L16);
        lock(p, pat, PAD, bar * 16, 3, index_value(p.tracks[PAD], 3, c.type));
    }
}
void choir(Project& p, int pat) {   // kit 2's pad: WAVE POLY, chords by lock as the VA POLY's
    const Track& t = p.kits[1].tracks[PAD];
    for (int bar = 0; bar < 4; bar++) {
        const Chord& c = kProg[bar];
        trig(p, pat, PAD, bar * 16, c.pad, 100, L16);
        lock(p, pat, PAD, bar * 16, 3, index_value(t, 3, c.type));
    }
}
void air(Project& p, int pat) {
    for (int bar = 0; bar < 4; bar++) trig(p, pat, ATMOS, bar * 16, kProg[bar].air, 100, L16);
}

// The melody, four bars over the four chords. {step, note, length index, slide}.
struct Note { int s, note, len, slide; };
const Note kTheme[] = {
    {0, 72, L6, 0}, {6, 68, L2, 1}, {8, 70, L4, 1}, {12, 72, L4, 1},     // Fm9: C, Ab, Bb, C
    {16, 73, L8, 1}, {24, 72, L4, 1}, {28, 68, L4, 0},                   // Dbmaj7: Db, C, Ab
    {32, 77, L6, 0}, {38, 75, L2, 1}, {40, 73, L4, 1}, {44, 72, L4, 1},  // Bbm7: F, Eb, Db, C
    {48, 70, L8, 1}, {56, 67, L8, 1},                                    // Cm7: Bb, G
};
const Note kAnswer[] = {   // PEAK: the same opening, the second half a step higher, the Db on Cm7 dark
    {0, 72, L6, 0}, {6, 68, L2, 1}, {8, 70, L4, 1}, {12, 72, L4, 1},
    {16, 73, L8, 1}, {24, 72, L4, 1}, {28, 75, L4, 1},
    {32, 80, L6, 0}, {38, 79, L2, 1}, {40, 77, L4, 1}, {44, 75, L4, 1},
    {48, 75, L6, 1}, {54, 73, L2, 1}, {56, 72, L8, 1},
};
template <int N>
void lead(Project& p, int pat, const Note (&m)[N], int vel = 100, int shift = 0) {
    for (const Note& n : m) {
        Step& st = trig(p, pat, LEAD, n.s, n.note + shift, n.s % 16 == 0 ? vel : vel - 10, n.len);
        if (n.slide) st.flags |= kStepSlide;
    }
}
void bell(Project& p, int pat, int vel = 80) {   // the 9ths and 11ths over the chords, off the grid
    static const int kN[4][2] = {{79, 75}, {77, 72}, {80, 77}, {79, 75}};
    for (int bar = 0; bar < 4; bar++) {
        trig(p, pat, BELL, bar * 16 + 6, kN[bar][0] + 12, vel, L2);
        trig(p, pat, BELL, bar * 16 + 14, kN[bar][1] + 12, vel - 18, L2, 80);
    }
}

// The melodic tracks run at half speed: a pattern is eight bars, two a chord. The drums stay at 1X
// and loop twice. At most seven parts play at once; each section adds one and takes one away.
void half(Project& p, int pat) {
    for (int t : {NOISE, BASS, ARP, PAD, LEAD, BELL, ATMOS}) track_slot(p, pat, t).speed = kSpeedHalf;
}

void patterns(Project& p) {
    for (int pat : {P_INTRO, P_GROOVE, P_THEME, P_MELODY, P_PEAK, P_RELEASE, P_OUTRO, P_BREAK}) {
        shape(p, pat);
        half(p, pat);
    }

    // INTRO: the air and the arp out of the dark; the kick and the hat join for the second pass.
    kick(p, P_INTRO);
    hats(p, P_INTRO, true, false);
    air(p, P_INTRO);
    arp(p, P_INTRO, 0.18f, 0.38f, 80);

    // GROOVE: + the clap and the bass; the rim answers the clap.
    kick(p, P_GROOVE);
    clap(p, P_GROOVE);
    hats(p, P_GROOVE, true, false);
    perc(p, P_GROOVE);
    bass(p, P_GROOVE);
    arp(p, P_GROOVE, 0.40f, -1.0f, 84);

    // THEME: the pad takes the rim's place, the open hat comes in.
    kick(p, P_THEME);
    clap(p, P_THEME);
    hats(p, P_THEME, true, true);
    bass(p, P_THEME);
    arp(p, P_THEME, 0.44f, -1.0f, 84);
    pad(p, P_THEME, 88);

    // MELODY: the lead takes the arp's place.
    kick(p, P_MELODY);
    clap(p, P_MELODY);
    hats(p, P_MELODY, true, true);
    bass(p, P_MELODY);
    pad(p, P_MELODY, 92);
    lead(p, P_MELODY, kTheme);

    // BREAK (bank B, kit 2): no drums but the shaker; the choir, the lead, the bell between its
    // phrases, the air.
    shaker(p, P_BREAK);
    choir(p, P_BREAK);
    lead(p, P_BREAK, kTheme, 88);
    bell(p, P_BREAK, 70);
    air(p, P_BREAK);

    // BUILD: eight bars at half speed (64 eighths). Kick on the beats, the clap from the backbeat to
    // 16ths, the riser opening, the arp opening, a gap before the drop.
    shape(p, P_BUILD, 64, kSpeedHalf);
    track_slot(p, P_BUILD, HAT).speed = kSpeedX1;
    for (int s = 0; s < 62; s += 2) trig(p, P_BUILD, KICK, s, 60, s < 48 ? 112 : 100 + (s - 48) / 2);
    for (int bar = 0; bar < 8; bar++) {
        for (int e = 0; e < 8; e++) {
            const int s = bar * 8 + e;
            if (s >= 63) break;
            const bool on = bar < 4 ? (e == 2 || e == 6) : bar < 6 ? (e % 2 == 0) : true;
            if (!on) continue;
            Step& st = trig(p, P_BUILD, CLAP, s, 60, 58 + s / 3);
            if (bar == 7) st.retrig = 2;
        }
        for (int e = 0; e < 8; e += 2) {
            const int s = bar * 8 + e;
            trig(p, P_BUILD, NOISE, s, 60, 36 + s, L2);
            lock(p, P_BUILD, NOISE, s, 9, 0.30f + 0.65f * float(s) / 63.0f);
        }
    }
    hats(p, P_BUILD, true, false);
    arp(p, P_BUILD, 0.30f, 0.62f, 88);
    pad(p, P_BUILD, 80);

    // PEAK: the lead's answer over the groove, the arp back under it, the shaker for lift.
    kick(p, P_PEAK);
    clap(p, P_PEAK);
    hats(p, P_PEAK, true, true);
    shaker(p, P_PEAK);
    bass(p, P_PEAK);
    pad(p, P_PEAK, 96);
    lead(p, P_PEAK, kAnswer, 104);
    arp(p, P_PEAK, 0.40f, -1.0f, 76);

    // RELEASE: the lead goes, the bell answers the pad.
    kick(p, P_RELEASE);
    clap(p, P_RELEASE);
    hats(p, P_RELEASE, true, true);
    bass(p, P_RELEASE);
    pad(p, P_RELEASE, 88);
    bell(p, P_RELEASE, 70);

    // OUTRO: the intro's elements, the arp closing.
    kick(p, P_OUTRO);
    hats(p, P_OUTRO, true, false);
    perc(p, P_OUTRO);
    air(p, P_OUTRO);
    arp(p, P_OUTRO, 0.40f, 0.16f, 80);

    static const char* kNames[] = {"INTRO", "GROOVE", "THEME", "MELODY", "BUILD", "PEAK", "RELEASE", "OUTRO"};
    static const int kColour[] = {12, 4, 13, 9, 6, 0, 10, 12};
    for (int i = 0; i < 8; i++) {
        pattern_set_name(p, i, kNames[i]);
        p.pattern_colour[i] = uint8_t(kColour[i]);
    }
    pattern_set_name(p, P_BREAK, "BREAK");
    p.pattern_colour[P_BREAK] = 7;
}

// --- the song -------------------------------------------------------------------------------------

uint64_t mutes(std::initializer_list<int> t) {
    uint64_t m = 0;
    for (int i : t) m |= uint64_t(1) << i;
    return m;
}

struct Slot { int pattern, repeats, morph; uint64_t mutes; };

const Slot kSong[] = {   // every pattern is eight bars
    {P_INTRO, 1, 0, mutes({KICK, HAT})},   // the air and the arp
    {P_INTRO, 1, 0, 0},
    {P_GROOVE, 2, 0, 0},
    {P_THEME, 2, 0, 0},
    {P_MELODY, 2, 0, 0},
    {P_BREAK, 2, 45, 0},                    // kit 2, half way to scene B
    {P_BUILD, 1, 20, 0},
    {P_PEAK, 3, 0, 0},
    {P_RELEASE, 2, 10, 0},
    {P_OUTRO, 1, 0, 0},
    {P_OUTRO, 1, 25, mutes({KICK, PERC})},
};
const Slot kExcerpt[] = {
    {P_MELODY, 1, 0, 0},
    {P_BREAK, 1, 45, 0},
    {P_BUILD, 1, 20, 0},
    {P_PEAK, 1, 0, 0},
};

template <int N>
double chain(Project& p, const Slot (&song)[N]) {
    p.chain_on = 1;
    p.chain_len = uint8_t(N);
    double bars = 0.0;
    for (int i = 0; i < N; i++) {
        p.chain[i] = uint8_t(song[i].pattern);
        Section& s = p.section[i];
        section_default(s);
        s.repeats = uint8_t(song[i].repeats);
        s.set = kSecMorph | kSecMutes | kSecSceneA | kSecSceneB;
        s.scene_a = 0;
        s.scene_b = 1;
        s.morph = uint8_t(song[i].morph);
        s.mutes = song[i].mutes;
        bars += song[i].repeats * pattern_master_length(p, song[i].pattern) / 16.0;
    }
    return bars;
}

void build(Project& p) {
    project_init(p);
    p.bpm = kBpm;
    p.key_root = 5;              // WM1: F minor (the NOTE pads, GEN and TRANSPOSE IN KEY follow it)
    p.key_scale = kScaleMinor;
    p.key_follow = kKeyIn;       // IN KEY: TRANSPOSE by degrees, chords from the key (WM2); the MELODIC template too
    p.track_count = kTracks;
    for (int t = 0; t < kTracks; t++) track_init(p.tracks[t], MachineId::Kick, t);
    kits_init(p);
    sounds(p);
    break_kit(p);
    patterns(p);
    p.master[kMVolume] = 0.92f;
    p.master[kMComp] = 0.42f;
    p.master[kMReverbSize] = 0.70f;
    p.master[kMReverbTone] = 0.40f;
    // DLY TIME stays at its default, 1/8 dotted.
    p.master[kMDelayFb] = 0.48f;
    p.master2[kM2Warmth] = 0.35f;
    for (int pat = 0; pat < kPatternSlots; pat++) p.patterns[pat].swing = 0.14f;   // 53.5 %: a looser 16th
    p.pattern = P_INTRO;
}

// --- the template (workflow review WM12) -----------------------------------------------------------

// MELODIC: NOCTURNE's sounds, both kits, sends, master, scenes, PERFORM macros, tempo and swing,
// with no steps: patterns A1-B8 shaped as the song's (8 bars: the drums 4 bars at 1X looping, the
// melodic tracks 64 steps at 1/2X), default names, no chain, no sections. NEW held on MENU offers it.
void make_template(Project& p) {
    for (int pat = 0; pat < kPatternSlots; pat++) {
        for (int t = 0; t < kMaxTracks; t++) track_slot_clear(p, pat, t);
        motion_pattern_clear(p, pat);
        pattern_identity_default(p, pat);
    }
    pool_collect(p);
    for (int pat = 0; pat < 16; pat++) {
        shape(p, pat);
        half(p, pat);
    }
    p.chain_on = 0;
    p.chain_len = 0;
    for (int i = 0; i < kChainLen; i++) section_default(p.section[i]);
    p.pattern = 0;
}

// --- rendering and measuring ----------------------------------------------------------------------

struct Biquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    double run(double x) {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};
void k_weighting(Biquad& shelf, Biquad& hp) {   // BS.1770 at 44.1 kHz
    shelf = {1.53084, -2.65100, 1.16916, -1.66364, 0.71259};
    hp = {1.0, -2.0, 1.0, -1.98916, 0.98919};
}

struct Stats { double lufs, peak_db, balance_db, low_side_db, max_jump; double jump_at; };

Stats measure(const std::vector<float>& v, double from_s = 0.0) {
    Biquad s[2], h[2];
    k_weighting(s[0], h[0]);
    k_weighting(s[1], h[1]);
    const size_t n = v.size() / 2, a = size_t(from_s * kRate);
    const size_t blk = size_t(0.4 * kRate), hop = size_t(0.1 * kRate);
    std::vector<double> sq(n);
    double peak = 0, el = 0, er = 0, lm = 0, ls = 0;
    double lpL = 0, lpR = 0;
    const double cl = 1.0 - std::exp(-2.0 * M_PI * 120.0 / kRate);
    double jump = 0, jump_at = 0;
    double hpL[2] = {0, 0};
    for (size_t i = 0; i < n; i++) {
        const double L = v[2 * i], R = v[2 * i + 1];
        const double yl = h[0].run(s[0].run(L)), yr = h[1].run(s[1].run(R));
        sq[i] = yl * yl + yr * yr;
        const double mid = 0.5 * (L + R);
        const double d2 = std::fabs(mid - 2 * hpL[0] + hpL[1]);
        hpL[1] = hpL[0];
        hpL[0] = mid;
        if (i < a) continue;
        peak = std::max({peak, std::fabs(L), std::fabs(R)});
        el += L * L;
        er += R * R;
        lpL += cl * (L - lpL);
        lpR += cl * (R - lpR);
        lm += 0.25 * (lpL + lpR) * (lpL + lpR);
        ls += 0.25 * (lpL - lpR) * (lpL - lpR);
        // A click: the second difference of the mid (the largest one, for a look at that spot).
        if (d2 > jump) { jump = d2; jump_at = double(i) / kRate; }
    }
    // Gated integrated loudness (BS.1770-4).
    std::vector<double> blocks;
    for (size_t b = a; b + blk <= n; b += hop) {
        double sum = 0;
        for (size_t i = b; i < b + blk; i++) sum += sq[i];
        blocks.push_back(sum / double(blk));
    }
    auto lufs_of = [](double ms) { return -0.691 + 10.0 * std::log10(ms + 1e-20); };
    double sum = 0;
    int cnt = 0;
    for (double b : blocks) if (lufs_of(b) > -70.0) { sum += b; cnt++; }
    const double rel = lufs_of(cnt ? sum / cnt : 0) - 10.0;
    sum = 0;
    cnt = 0;
    for (double b : blocks) if (lufs_of(b) > rel) { sum += b; cnt++; }
    return {lufs_of(cnt ? sum / cnt : 0), 20 * std::log10(peak + 1e-12), 10 * std::log10((el + 1e-20) / (er + 1e-20)),
            10 * std::log10((ls + 1e-20) / (lm + 1e-20)), jump, jump_at};
}

bool write_wav24(const std::string& path, const std::vector<float>& v) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const uint32_t frames = uint32_t(v.size() / 2), data = frames * 6;
    auto u32 = [&](uint32_t x) { std::fwrite(&x, 4, 1, f); };
    auto u16 = [&](uint16_t x) { std::fwrite(&x, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f);
    u32(36 + data);
    std::fwrite("WAVEfmt ", 1, 8, f);
    u32(16);
    u16(1);
    u16(2);
    u32(44100);
    u32(44100 * 6);
    u16(6);
    u16(24);
    std::fwrite("data", 1, 4, f);
    u32(data);
    uint32_t seed = 1;
    for (float x : v) {
        seed = seed * 1664525u + 1013904223u;
        const float r1 = float(seed >> 8) / 16777216.0f;
        seed = seed * 1664525u + 1013904223u;
        const float r2 = float(seed >> 8) / 16777216.0f;
        const double d = std::clamp(double(x), -1.0, 1.0) * 8388607.0 + (r1 - r2);
        const int32_t s = int32_t(std::lround(std::clamp(d, -8388608.0, 8388607.0)));
        const uint8_t b[3] = {uint8_t(s), uint8_t(s >> 8), uint8_t(s >> 16)};
        std::fwrite(b, 1, 3, f);
    }
    return std::fclose(f) == 0;
}

// The pad sample from KERN's factory set, into the engine's sample store (the storage thread's job
// on the Force), and the project pointed at it.
void load_samples(Engine& e, Project& p, const std::string& tmp) {
    const std::string root = tmp + "/Samples";
    mkdir(tmp.c_str(), 0755);
    mkdir(root.c_str(), 0755);
    factory_samples_install(root.c_str());
    SampleStore& store = e.machine_bank().samples();
    for (int i = 0; i < kProjectSamples; i++) {
        if (!p.sample_path[i][0]) continue;
        const std::string path = root + "/" + p.sample_path[i];
        if (store.load_file(i, path.c_str(), p.sample_path[i]) != SampleLoad::Ok) {
            std::fprintf(stderr, "cannot load %s\n", path.c_str());
            std::exit(1);
        }
        p.sample_slot[i] = uint8_t(i);
        p.sample_serial[i] = store.serial(i);
    }
}

float g_gr_max = 0.0f, g_gr_mean = 0.0f;   // the last render's gain reduction (WM15), dB

// perf_fx > 0: the performance effect (core/perffx.hpp slot) pressed at `perf_from_s` at amount perf_amount,
// at once (Cmd::PerfFx param 0), as a Q-Link or the VALUE knob would.
std::vector<float> render(const Project& song, double seconds, const std::string& tmp, uint64_t solo_mask = 0,
                          int perf_fx = 0, int perf_amount = 0, double perf_from_s = 0.0, int throw_track = -1) {
    Project* p = new Project(song);
    if (solo_mask) {
        p->chain_on = 0;
        for (int i = 0; i < kChainLen; i++) p->section[i].mutes = ~solo_mask;
        for (int t = 0; t < kTracks; t++) p->tracks[t].mute = (solo_mask >> t) & 1 ? 0 : 1;
    }
    Engine* e = new Engine;
    e->init(float(kRate));
    load_samples(*e, *p, tmp);
    e->set_project(*p);
    e->command(Command{Cmd::PlayFromTop, 0, 0, 0, 0, 0, 0.0f});
    const size_t total = size_t(seconds * kRate), tail = size_t(6.0 * kRate);
    std::vector<float> out(2 * (total + tail));
    size_t done = 0;
    // WM15: the limiter's gain reduction as the meter shows it, read every 64 blocks while playing.
    EngineView* view = new EngineView;
    double gr_sum = 0.0;
    int gr_n = 0, block = 0;
    g_gr_max = 0.0f;
    while (done < total + tail) {
        if (done >= total && done < total + Engine::kBlock) e->command(Command{Cmd::Stop, 0, 0, 0, 0, 0, 0.0f});
        if (perf_fx > 0 && done >= size_t(perf_from_s * kRate) && done < size_t(perf_from_s * kRate) + Engine::kBlock)
            e->command(Command{Cmd::PerfFx, 0, 0, 0, int16_t(perf_fx), perf_amount, 0.0f});
        if (throw_track >= 0 && done >= size_t(perf_from_s * kRate) && done < size_t(perf_from_s * kRate) + Engine::kBlock)
            e->command(Command{Cmd::SendThrow, uint8_t(throw_track), 0, 0, 1, 0, 0.0f});   // THROW held (WM16)
        const int n = int(std::min<size_t>(Engine::kBlock, total + tail - done));
        e->render(&out[2 * done], n);
        done += size_t(n);
        if (++block % 64 == 0 && done < total) {
            e->build_view(*view);
            g_gr_max = std::max(g_gr_max, view->master_gr);
            gr_sum += view->master_gr;
            gr_n++;
        }
    }
    g_gr_mean = gr_n ? float(gr_sum / gr_n) : 0.0f;
    delete view;
    delete e;
    delete p;
    return out;
}

void report(const char* what, const std::vector<float>& v, double from_s = 0.0) {
    const Stats s = measure(v, from_s);
    std::printf("%-12s %6.1f LUFS  peak %5.1f dBFS  L/R %+5.2f dB  side<120Hz %6.1f dB  max d2 %.3f at %.2f s"
                "  GR max %.1f mean %.1f dB\n", what, s.lufs, s.peak_db, s.balance_db, s.low_side_db, s.max_jump,
                s.jump_at, double(g_gr_max), double(g_gr_mean));
}

// Momentary loudness (BS.1770 K-weighted, 400 ms blocks every 100 ms) of the seconds [from, to): the mean and
// the highest block, in LUFS. The dry mix against each performance effect, to bring an effect under the song.
void momentary(const std::vector<float>& v, double from, double to, double& mean, double& top) {
    Biquad s[2], h[2];
    k_weighting(s[0], h[0]);
    k_weighting(s[1], h[1]);
    const size_t n = v.size() / 2;
    std::vector<double> sq(n);
    for (size_t i = 0; i < n; i++) {
        const double yl = h[0].run(s[0].run(v[2 * i])), yr = h[1].run(s[1].run(v[2 * i + 1]));
        sq[i] = yl * yl + yr * yr;
    }
    const size_t blk = size_t(0.4 * kRate), hop = size_t(0.1 * kRate);
    double sum = 0;
    int cnt = 0;
    top = -200.0;
    for (size_t b = size_t(from * kRate); b + blk <= std::min(n, size_t(to * kRate)); b += hop) {
        double m = 0;
        for (size_t i = b; i < b + blk; i++) m += sq[i];
        m /= double(blk);
        sum += m;
        cnt++;
        top = std::max(top, -0.691 + 10.0 * std::log10(m + 1e-20));
    }
    mean = -0.691 + 10.0 * std::log10((cnt ? sum / cnt : 0) + 1e-20);
}

// --perf-fx: PEAK playing, each performance effect at 127 (and 64) from 4 s on, over 8 bars. The level of the
// effect against the song without it, and its highest momentary block.
void perf_fx_levels(const Project& p, const std::string& tmp, const char* only) {
    Project* q = new Project(p);
    q->chain_on = 0;
    q->pattern = P_PEAK;
    const double s8 = 8 * 4.0 * 60.0 / kBpm;
    const double from = 4.0 * 60.0 / kBpm * 2;   // two bars in: the effect is pressed on the bar
    double dry_mean, dry_top;
    const std::vector<float> dry = render(*q, s8, tmp);
    momentary(dry, from, s8, dry_mean, dry_top);
    std::printf("dry PEAK: mean %.1f LUFS, top %.1f LUFS (momentary, from %.1f s)\n", dry_mean, dry_top, from);
    if (!only || !std::strcmp(only, "THROW")) {   // the THROW pad (WM16): one track into the delay, held from the same bar
        for (int t : {int(CLAP), int(HAT), int(BASS), int(ARP), int(LEAD)}) {
            double mean, top;
            const std::vector<float> v = render(*q, s8, tmp, 0, 0, 0, from, t);
            momentary(v, from, s8, mean, top);
            std::printf("THROW %-8s    : mean %6.1f (%+5.1f dB)  top %6.1f (%+5.1f dB)\n", p.tracks[t].name, mean,
                        mean - dry_mean, top, top - dry_top);
        }
        if (only) return;
    }
    for (int fx = 1; fx <= kPerfSlots; fx++) {
        if (fx == int(PerfFx::morph) || fx == int(PerfFx::looper)) continue;
        if (only && std::strcmp(only, perf_fx_short(PerfFx(fx))) != 0) continue;
        for (int amount : {127, 96, 64}) {
            double mean, top;
            const std::vector<float> v = render(*q, s8, tmp, 0, fx, amount, from);
            momentary(v, from, s8, mean, top);
            std::printf("%-12s %3d: mean %6.1f (%+5.1f dB)  top %6.1f (%+5.1f dB)\n", perf_fx_name(PerfFx(fx)), amount, mean,
                        mean - dry_mean, top, top - dry_top);
        }
    }
    delete q;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: nocturne OUTDIR [--excerpt | --stems | --no-render | --template | --perf-fx [SHORT]]\n");
        return 2;
    }
    const std::string out = argv[1];
    const bool excerpt = argc > 2 && !std::strcmp(argv[2], "--excerpt");
    const bool stems = argc > 2 && !std::strcmp(argv[2], "--stems");
    const bool no_render = argc > 2 && !std::strcmp(argv[2], "--no-render");
    const bool tmpl = argc > 2 && !std::strcmp(argv[2], "--template");
    const bool perf_fx = argc > 2 && !std::strcmp(argv[2], "--perf-fx");   // argv[3]: one effect's short name

    auto* waves = new mach::WaveLibrary;
    if (!waves->init()) std::fprintf(stderr, "wave tables did not build\n");
    mach::set_wave_library(waves);

    Project* p = new Project;
    build(*p);
    if (tmpl) {   // OUTDIR/Templates/MELODIC/project.kern (WM12)
        make_template(*p);
        const std::string dir = out + "/Templates/MELODIC";
        mkdir(out.c_str(), 0755);
        mkdir((out + "/Templates").c_str(), 0755);
        mkdir(dir.c_str(), 0755);
        std::vector<uint8_t> buf(kProjectFileMax);
        const size_t n = project_write(*p, buf.data(), buf.size());
        Project* back = new Project;
        if (n == 0 || !project_read(*back, buf.data(), n) || track_slot(*back, 0, ARP).speed != kSpeedHalf ||
            track_slot(*back, 0, KICK).length != 64 || pattern_used(*back, 0)) {
            std::fprintf(stderr, "template does not write or read back as built\n");
            return 1;
        }
        FILE* f = std::fopen((dir + "/project.kern").c_str(), "wb");
        if (!f || std::fwrite(buf.data(), 1, n, f) != n || std::fclose(f) != 0) {
            std::fprintf(stderr, "cannot write %s/project.kern\n", dir.c_str());
            return 1;
        }
        std::printf("%s/project.kern: %zu bytes\n", dir.c_str(), n);
        delete back;
        return 0;
    }
    const double bars = excerpt ? chain(*p, kExcerpt) : chain(*p, kSong);
    const double seconds = bars * 4.0 * 60.0 / kBpm;

    if (!excerpt && !perf_fx) {   // the project file
        const std::string dir = out + "/Projects/NOCTURNE";
        mkdir(out.c_str(), 0755);
        mkdir((out + "/Projects").c_str(), 0755);
        mkdir(dir.c_str(), 0755);
        std::vector<uint8_t> buf(kProjectFileMax);
        const size_t n = project_write(*p, buf.data(), buf.size());
        Project* back = new Project;
        if (n == 0 || !project_read(*back, buf.data(), n)) {
            std::fprintf(stderr, "project does not write or read back\n");
            return 1;
        }
        FILE* f = std::fopen((dir + "/project.kern").c_str(), "wb");
        if (!f || std::fwrite(buf.data(), 1, n, f) != n || std::fclose(f) != 0) {
            std::fprintf(stderr, "cannot write %s/project.kern\n", dir.c_str());
            return 1;
        }
        std::printf("%s/project.kern: %zu bytes, %d chain slots, %.0f bars, %.1f s\n", dir.c_str(), n, int(p->chain_len),
                    bars, seconds);
        delete back;
    }
    if (no_render) return 0;
    const std::string tmp = out + "/.render";

    if (perf_fx) {
        perf_fx_levels(*p, tmp, argc > 3 ? argv[3] : nullptr);
        return 0;
    }
    if (stems) {
        Project* q = new Project(*p);
        q->chain_on = 0;
        q->pattern = P_PEAK;
        const double s8 = 8 * 4.0 * 60.0 / kBpm;
        const std::vector<float> all = render(*q, s8, tmp, ~uint64_t(0) >> (64 - kTracks));
        report("PEAK mix", all, 2.0);
        for (int t = 0; t <= ATMOS; t++) {
            Project* r = new Project(*q);
            r->pattern = (t == ATMOS) ? P_INTRO : P_PEAK;
            const std::vector<float> v = render(*r, s8, tmp, uint64_t(1) << t);
            report(p->tracks[t].name, v, 2.0);
            delete r;
        }
        delete q;
        return 0;
    }

    const std::vector<float> v = render(*p, seconds, tmp);
    const std::string wav = out + (excerpt ? "/nocturne-excerpt.wav" : "/nocturne.wav");
    if (!write_wav24(wav, v)) {
        std::fprintf(stderr, "cannot write %s\n", wav.c_str());
        return 1;
    }
    report(excerpt ? "excerpt" : "song", v);
    std::printf("%s: %.1f s\n", wav.c_str(), double(v.size() / 2) / kRate);
    return 0;
}
