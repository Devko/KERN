#include "ui/data/demo.hpp"
#include "core/mod.hpp"
#include "core/follow.hpp"
#include "core/sample_edit.hpp"
#include "core/machines.hpp"
#include "core/motion.hpp"
#include "core/mod.hpp"
#include "core/params.hpp"
#include "core/spine.hpp"
#include "personalities/step/song_view.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <new>
#include <strings.h>

namespace kern::ui {
namespace {

constexpr double kPi = 3.14159265358979;
constexpr double kRate = 44100.0;
constexpr double kLoop = 205.0;  // script period, seconds (64 s of performance, the cancels, the panel pages' blocks, presets, the PERFORM bank, mbrowse 140-160, machines2 160-172, kits 172-191, vary 191-205)
constexpr double kBootPlay = 3.2;   // --page start / recover / restart: PLAY pressed this long after power-on
// The open project (EngineView v7): name, last save (2026-12-12 13:40 UTC), the autosave on offer.
constexpr const char* kProject = "LIVE SET 12-12";
constexpr uint32_t kSavedAt = 1797082800u, kAutosaveAt = kSavedAt + 12 * 60;
constexpr int kDemoTracks = 16;  // two banks: the second one quieter, so the bank overview has content
constexpr int kOutro = 18;         // C3: the chain's last pattern, in bank 2 (SQ4: 128 patterns, banks of 16)

void copy_name(char* dst, const char* src) {
    std::size_t i = 0;
    for (; i + 1 < std::size_t(kNameLen) && src[i]; ++i) dst[i] = src[i];
    dst[i] = 0;
}

uint32_t bits(std::initializer_list<int> l) {
    uint32_t m = 0;
    for (int b : l) m |= 1u << b;
    return m;
}
constexpr uint64_t bit64(int b) { return uint64_t(1) << (b & 63); }

// Deterministic hash noise 0..1.
float hash01(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    return float(x & 0xFFFFFF) / float(0x1000000);
}

const char* kMachineParams[8][8] = {
    {"TUNE", "DECAY", "PUNCH", "SWEEP", "CLICK", "DRIVE", "TONE", "LEVEL"},
    {"TUNE", "DECAY", "SNAP", "NOISE", "TONE", "DRIVE", "BODY", "LEVEL"},
    {"TUNE", "DECAY", "COLOR", "RING", "HPF", "DRIVE", "SPREAD", "LEVEL"},
    {"TUNE", "DECAY", "FM AMT", "FM RATIO", "NOISE", "DRIVE", "PAN", "LEVEL"},
    {"WAVE", "DETUNE", "SUB", "PW", "GLIDE", "OCT", "NOISE", "LEVEL"},
    {"WAVE", "DETUNE", "SPREAD", "PW", "CHORD", "OCT", "VOICES", "LEVEL"},
    {"PRESET", "MORPH", "TIMBRE", "DETUNE", "SPREAD", "MOTION", "VOICES", "LEVEL"},   // POLYWERK
    {"PRESET", "TUNE", "SUB", "DRIVE", "GLIDE", "OCT", "NOISE", "LEVEL"},             // SUBWERK
};

// Presets (EngineView v18, docs/concept/13-presets.md): POLYWERK's factory list (names and
// categories as the engine's, core/polywerk_presets.inc), then the user presets on the card.
#include "core/polywerk_presets.inc"
constexpr int kPolyWerk = int(MachineId::PolyWerk);
constexpr int kUserMax = 12;
// Every other machine gets a name only (no list in the demo): what SOUND's preset row shows.
constexpr const char* kTrackPreset[kDemoTracks] = {"DEEP KICK", "TIGHT SNARE", "CRISP CLAP", "CLOSED TICK", "OPEN SIZZLE",
                                                    "WOOD PERC", "ROLLING SUB", "WARM PAD", "BOOM KICK", "RIM SHOT",
                                                    "SHAKER", "LOW TOM", "HOUSE STAB", "ARP SAW", "AIR PAD", "NOISE SWEEP"};
const char* kBankParams[3][8] = {
    {"CUTOFF", "RESO", "ENV AMT", "TYPE", "ATTACK", "DECAY", "SUSTAIN", "RELEASE"},
    {"DRIVE", "CRUSH", "REVERB", "DELAY", "PAN", "WIDTH", "LFO RATE", "LFO AMT"},
    {"NOTE", "VELO", "LENGTH", "MICRO", "COND", "PROB", "RTRG", "RTRG N"},
};
const char* kMasterParams[8] = {"VOLUME", "COMP", "LIMIT", "SWING", "FILTER", "DLY SEND", "REVERB", "WIDTH"};

bool is_bipolar(const char* n) {
    return !std::strcmp(n, "ENV AMT") || !std::strcmp(n, "PAN") || !std::strcmp(n, "MICRO") ||
           !std::strcmp(n, "LFO AMT") || !std::strcmp(n, "TUNE") || !std::strcmp(n, "FILTER");
}

void note_name(char* out, std::size_t n, int note) {
    static const char* names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    std::snprintf(out, n, "%s%d", names[((note % 12) + 12) % 12], note / 12 - 1);
}

// Parameter text the way the engine would format it.
void format_param(char* dst, const char* name, float v) {
    char b[32];
    if (!std::strcmp(name, "CUTOFF")) {
        const float hz = 20.f * std::pow(1000.f, v);
        if (hz >= 1000.f) std::snprintf(b, sizeof b, "%.1fk", double(hz / 1000.f));
        else std::snprintf(b, sizeof b, "%dHz", int(hz));
    } else if (!std::strcmp(name, "LEVEL") || !std::strcmp(name, "VOLUME")) {
        if (v < 0.001f) std::snprintf(b, sizeof b, "-inf");
        else std::snprintf(b, sizeof b, "%.1fdB", double(40.f * std::log10(v / 0.8f)));
    } else if (!std::strcmp(name, "ATTACK") || !std::strcmp(name, "DECAY") || !std::strcmp(name, "RELEASE") ||
               !std::strcmp(name, "LENGTH")) {
        const float ms = 1.f + 1999.f * v * v;
        if (ms >= 1000.f) std::snprintf(b, sizeof b, "%.2fs", double(ms / 1000.f));
        else std::snprintf(b, sizeof b, "%dms", int(ms));
    } else if (!std::strcmp(name, "TYPE")) {
        static const char* t[3] = {"LP24", "BP12", "HP24"};
        std::snprintf(b, sizeof b, "%s", t[std::min(2, int(v * 3.f))]);
    } else if (!std::strcmp(name, "PAN")) {
        const int p = int(std::lround((v - .5f) * 200.f));
        if (p == 0) std::snprintf(b, sizeof b, "C");
        else std::snprintf(b, sizeof b, "%c%d", p < 0 ? 'L' : 'R', std::abs(p));
    } else if (!std::strcmp(name, "NOTE")) {
        note_name(b, sizeof b, 24 + int(v * 72.f));
    } else if (!std::strcmp(name, "TUNE") || !std::strcmp(name, "MICRO") || !std::strcmp(name, "ENV AMT") ||
               !std::strcmp(name, "LFO AMT")) {
        std::snprintf(b, sizeof b, "%+d", int(std::lround((v - .5f) * 100.f)));
    } else if (!std::strcmp(name, "PROB")) {
        std::snprintf(b, sizeof b, "%d%%", int(std::lround(v * 100.f)));
    } else if (!std::strcmp(name, "WAVE")) {
        static const char* t[4] = {"SAW", "SQR", "TRI", "SIN"};
        std::snprintf(b, sizeof b, "%s", t[std::min(3, int(v * 4.f))]);
    } else if (!std::strcmp(name, "OCT")) {
        std::snprintf(b, sizeof b, "%+d", int(std::lround(v * 4.f)) - 2);
    } else {
        std::snprintf(b, sizeof b, "%d", int(std::lround(v * 100.f)));
    }
    copy_name(dst, b);
}

struct Trk {
    const char* name;
    uint8_t colour, machine, len;
    float level, tau;
    uint64_t trig[kPatternSlots];   // SQ3 / SQ4: 64 steps, 128 patterns
    uint8_t vel[kTrackSteps], note[kTrackSteps], prob[kTrackSteps];
    uint8_t mute, solo;
    float params[kTrackParams];
    float scene[kScenes][kTrackParams];
    int8_t lock_param[kTrackSteps][kMaxLocks];
    float lock_value[kTrackSteps][kMaxLocks];
    // Performance depth (v6): condition, micro-timing, retrig hits / rate / ramp, length index.
    uint8_t cond[kTrackSteps], rtrg[kTrackSteps], rrate[kTrackSteps], rramp[kTrackSteps], glen[kTrackSteps];
    int8_t micro[kTrackSteps];
    // SQ4: speed (kSpeed*) and play mode (kPlay*), the same in every pattern here; SQ3: long_pat, the
    // pattern in which the track runs 64 steps (255: none; len everywhere).
    uint8_t speed, mode, long_pat;
    uint64_t lock_only;   // EngineView v25: steps of long_pat that hold a lock and no trig
    bool arp;
    float env;
    uint32_t last_trig;
    int step;
};

// SQ3 / SQ4 as the engine plays them: a track's length in pattern `pat`, its time per step (1/2X and
// 1/4X: two and four sixteenths, 2X: two steps a sixteenth), its cycle in sixteenths, and the step
// it plays after `e` steps from the pattern's start in its play mode.
int trk_len(const Trk& tr, int pat) { return tr.long_pat == pat ? kTrackSteps : std::max<int>(1, tr.len); }
int trk_div(const Trk& tr) { return tr.speed == kSpeedHalf ? 2 : tr.speed == kSpeedQuarter ? 4 : 1; }
int trk_cycle16(const Trk& tr, int pat) {
    const int l = trk_len(tr, pat);
    return tr.speed == kSpeedX2 ? (l + 1) / 2 : l * trk_div(tr);
}
int trk_step(const Trk& tr, int len, int64_t e, uint32_t salt) {
    e = std::max<int64_t>(0, e);
    switch (tr.mode) {
    case kPlayRev: return len - 1 - int(e % len);
    case kPlayPing: {
        if (len < 2) return 0;
        const int period = 2 * len - 2, i = int(e % period);
        return i < len ? i : period - i;
    }
    case kPlayRnd: return std::min(len - 1, int(hash01(uint32_t(e) * 2654435761u + salt) * float(len)));
    default: return int(e % len);
    }
}
// Steps played after `e16` sixteenths, at the track's speed (2X: the second of the pair once the
// sixteenth is half through).
int64_t trk_elapsed(const Trk& tr, int64_t e16, double frac = 0.0) {
    if (tr.speed == kSpeedX2) return e16 * 2 + (frac >= 0.5 ? 1 : 0);
    return e16 / trk_div(tr);
}

// Scripted Q-Link turning: knob `knob` follows a smooth gesture between t0 and t1 (loop time).
struct Turn { double t0, t1; int knob; float amp, rate; };
constexpr Turn kTurns[] = {
    {2.4, 5.0, 0, 0.30f, 0.55f},    // CUTOFF on BASS, PERFORM
    {13.5, 15.8, 1, 0.35f, 0.7f},   // RESO lock on held step 9
    {24.0, 26.5, 2, 0.25f, 0.6f},   // CLAP level, MIXER
    {34.5, 37.0, 0, 0.30f, 0.8f},   // CUTOFF lock on step 5, STEP page
    {42.0, 44.0, 5, 0.30f, 0.6f},   // DECAY, SOUND page
    {51.0, 53.0, 0, 0.30f, 0.7f},   // scene B CUTOFF while holding LAUNCH 5
    {109.3, 110.5, 6, 0.25f, 0.4f}, // SUSTAIN, SOUND page: away from the saved value (D4)
    {119.7, 120.9, 0, 0.22f, 0.45f}, // CUTOFF on CHORDS (POLYWERK) while browsing: MODIFIED
};

}  // namespace

// ---- The STRATA port (EngineView v14 / v16): the PERFORM bank's macros, the 8 stored scenes and the
// performance mixer, as the engine keeps them (engine/perform_bank.cpp, engine/perfmix.hpp). The
// block at 126-140 s drives it; the screen's commands work on it as on the engine's.
struct PerfBankDemo {
    uint8_t perform = 0, perform_macro = 0, master_bank = 0;   // knob_page 9; SurfaceView.perform_macro
    float macro_pos[kMacros] = {};
    uint8_t macro_count[kMacros] = {};
    uint8_t macro_track[kMacros][kMacroTargets] = {}, macro_param[kMacros][kMacroTargets] = {};
    int8_t learn = -1;
    uint8_t learn_count = 0;
    uint8_t learn_track[kMacroTargets] = {}, learn_param[kMacroTargets] = {};   // v21: what it caught
    uint8_t scene_ab[2] = {0, 1}, scene_used = 0x1B;          // 1, 2, 4, 5 store something
    int8_t pick_side = -1, pick_slot = -1;
    uint8_t fx = 0, amount = 0, target_fx = 0, target_amount = 0, glide = 2;
    uint8_t from_fx = 0, from_amount = 0;
    double ride_t0 = -1, ride_len = 0;
    uint8_t kills = 0, loop_state = 0, loop_bars = 0, loop_mix = 127;
    int64_t loop_start16 = 0;
    int8_t energy = 0, transpose = 0;
    float low = 0.5f, mid = 0.5f, high = 0.5f;               // the kill EQ's band gains (MASTER 2 Q2-Q4)
    void reset() {
        *this = PerfBankDemo{};
        for (auto& t : macro_track)
            for (auto& x : t) x = 0xFF;
        // The set's macros: 1 opens BASS (CUTOFF, RESO), 2 washes (MASTER REVERB, CHORDS REVERB),
        // 3 thins the top (HAT CL and HAT OP VOLUME, MASTER FILTER), 6 drives the kick; the rest empty.
        auto set = [&](int k, int i, uint8_t t, uint8_t p) {
            macro_track[k][i] = t;
            macro_param[k][i] = p;
            macro_count[k] = uint8_t(std::max<int>(macro_count[k], i + 1));
        };
        set(0, 0, 6, 8); set(0, 1, 6, 9);
        set(1, 0, 0xFE, 6); set(1, 1, 7, 17);
        set(2, 0, 3, 15); set(2, 1, 4, 15); set(2, 2, 0xFE, 4);
        set(5, 0, 0, 16);
        macro_pos[0] = 0.32f; macro_pos[1] = 0.12f; macro_pos[2] = 0.25f; macro_pos[5] = 0.6f;
    }
};

// ---- mbrowse: the browser's machine and sample levels (14 MR6, 15 SP7) and the MIDI machine ---------
// (16), the block at 140-160 s. CHORDS (T8, POLYWERK) opens the browser (140.5), turns into a SAMPLER
// there (142.0: the sheet stays up on its SAMPLES level, the card is read), DRUMS opens, the folder
// 808 KIT becomes the track's zones (144.6, loading until 145.0), 808 KIT opens (146.0: the files with
// their zones), 808 HAT OP is auditioned (146.9: loading until 147.15, then sounding), KEEP (148.0:
// the sheet's close stops it): SOUND's zone map. PAD (T15) is a SAMPLER from the project whose RHODES
// C5 is missing on the card (150.0, MULTI); ARP (T14) a MIDI track on DIN+USB with two CC lanes
// (152.0), its presets in the browser (154.0-156.0). The screen's own commands (a machine tapped, a
// folder opened, an assign, CLEAR, an audition) work on this state as on the engine's: SetMachine starts the
// machine from its defaults (core/params.cpp) and ends a browse on the track, as engine.cpp does.
namespace {

constexpr int kMbSampler = int(MachineId::Sampler), kMbMidi = int(MachineId::Midi);
constexpr int kMbChords = 7, kMbArp = 13, kMbPad = 14;

// The demo card's Samples/ folder: each folder's sub-folders, then its files (both by name).
struct MbDir { const char* path; const char* dirs[4]; const char* files[10]; int loops; };
const MbDir kMbCard[] = {
    {"", {"DRUMS", "KEYS", "LOOPS", "VOX"}, {"AMEN BREAK.wav"}, 0},
    {"DRUMS", {"808 KIT", "909 KIT", "BREAKS"}, {"CRASH 01.wav", "KICK DEEP.wav", "RIM SHOT.wav"}, 0},
    {"DRUMS/808 KIT", {}, {"808 CLAP D#1.wav", "808 COWBELL G#2.wav", "808 HAT CL F#1.wav", "808 HAT OP A#1.wav",
                           "808 KICK C1.wav", "808 RIM C#1.wav", "808 SNARE D1.wav", "808 TOM LO G1.wav"}, 0},
    {"DRUMS/909 KIT", {}, {"909 CLAP D#1.wav", "909 HAT F#1.wav", "909 KICK C1.wav", "909 SNARE D1.wav"}, 0},
    {"DRUMS/BREAKS", {}, {"AMEN BREAK.wav", "FUNKY DRUMMER.wav", "THINK BREAK.wav"}, 0},
    {"KEYS", {"RHODES"}, {"PIANO C3.wav"}, 0},
    {"KEYS/RHODES", {}, {"RHODES C1.wav", "RHODES C2.wav", "RHODES C3.wav", "RHODES C4.wav"}, 0},
    {"LOOPS", {}, {}, 150},   // more than the view carries: sample_more
    {"VOX", {}, {"VOX HEY.wav", "VOX YEAH.wav"}, 0},
};
const MbDir* mb_dir(const char* path) {
    for (const MbDir& d : kMbCard)
        if (!std::strcmp(d.path, path)) return &d;
    return nullptr;
}
// The folder's entries as the view lists them; *more when it holds more than kSampleListMax.
int mb_entries(const char* path, SampleEntry* out, bool* more) {
    *more = false;
    const MbDir* d = mb_dir(path);
    if (!d) return 0;
    int n = 0;
    for (const char* e : d->dirs)
        if (e && n < kSampleListMax) { out[n] = SampleEntry{}; std::snprintf(out[n].name, kSampleEntryLen, "%s", e); out[n++].flags = kSampleEntryDir; }
    for (const char* e : d->files)
        if (e && n < kSampleListMax) { out[n] = SampleEntry{}; std::snprintf(out[n++].name, kSampleEntryLen, "%s", e); }
    for (int i = 0; i < d->loops; ++i) {
        if (n >= kSampleListMax) { *more = true; break; }
        out[n] = SampleEntry{};
        std::snprintf(out[n++].name, kSampleEntryLen, "LOOP %03d %d BPM.wav", i + 1, 90 + (i * 7) % 60);
    }
    return n;
}
// The root a file name gives (core/sample_zones: the last token like "C1", "F#2"; MIDI 60 = C3).
int mb_root(const char* name) {
    char b[kSampleEntryLen];
    std::snprintf(b, sizeof b, "%s", name);
    if (char* dot = std::strrchr(b, '.')) *dot = 0;
    const char* tok = std::strrchr(b, ' ');
    tok = tok ? tok + 1 : b;
    static const int kSemi[7] = {9, 11, 0, 2, 4, 5, 7};   // A B C D E F G
    if (tok[0] < 'A' || tok[0] > 'G') return -1;
    int semi = kSemi[tok[0] - 'A'], i = 1;
    if (tok[i] == '#') { ++semi; ++i; }
    if (tok[i] < '0' || tok[i] > '9' || tok[i + 1]) return -1;
    return std::clamp((tok[i] - '0' + 2) * 12 + semi, 0, 127);
}

struct MbZone { char name[kSampleEntryLen]; uint8_t root, klo, khi, vlo, vhi, loaded; };
struct MbTrackZones { MbZone z[kSampleViewZones]; int n = 0; };
// A folder's files as zones: roots from the names, each zone up to the middle between its root and
// the next; one file alone over all keys.
void mb_zones_from(const char* path, MbTrackZones& tz) {
    SampleEntry e[kSampleListMax];
    bool more = false;
    const int n = mb_entries(path, e, &more);
    struct R { int root; const char* name; } r[kSampleViewZones];
    int k = 0;
    for (int i = 0; i < n && k < kSampleViewZones; ++i)
        if (!(e[i].flags & kSampleEntryDir) && mb_root(e[i].name) >= 0) r[k++] = {mb_root(e[i].name), e[i].name};
    std::sort(r, r + k, [](const R& a, const R& b) { return a.root < b.root; });
    tz.n = k;
    for (int i = 0; i < k; ++i) {
        MbZone& z = tz.z[i];
        std::snprintf(z.name, sizeof z.name, "%s", r[i].name);
        z.root = uint8_t(r[i].root);
        z.klo = uint8_t(i == 0 ? 0 : (r[i - 1].root + r[i].root) / 2 + 1);
        z.khi = uint8_t(i == k - 1 ? 127 : (r[i].root + r[i + 1].root) / 2);
        z.vlo = 1;
        z.vhi = 127;
        z.loaded = 1;
    }
}

// SAMPLER's and MIDI's factory presets as the engine lists them (core/presets_factory.cpp).
struct MbPreset { const char* name; const char* cat; };
const MbPreset kMbSamplerPresets[] = {
    {"INIT", "HITS"}, {"DYNAMIC HIT", "HITS"}, {"TIGHT HIT", "HITS"}, {"LOW + DUSTY", "HITS"}, {"CHOP 16", "CHOPS"},
    {"CHOP 8", "CHOPS"}, {"CUE CHOPS", "CHOPS"}, {"REV CHOPS", "CHOPS"}, {"KEYS", "KEYS"}, {"SUSTAIN", "KEYS"},
    {"PAD SWELL", "TEXTURE"}, {"REVERSE", "TEXTURE"},
};
const MbPreset kMbMidiPresets[] = {
    {"INIT", "SETUP"}, {"GM DRUMS", "SETUP"}, {"PRG 1 ON", "SETUP"}, {"FILTER", "LANES"}, {"MOD + EXPR", "LANES"},
    {"SOUND CTRL", "LANES"}, {"VOL + PAN", "LANES"}, {"FX SENDS", "LANES"}, {"PEDAL", "LANES"}, {"GLIDE", "LANES"},
};
// machines2: GRAIN's, FM4's and WAVE POLY's (core/presets_factory.cpp), for the block at 160-172 s.
const MbPreset kM2GrainPresets[] = {
    {"INIT", "CLOUD"}, {"FREEZE", "TEXTURE"}, {"STRETCH", "TEXTURE"}, {"SHIMMER", "TEXTURE"}, {"CHORUS PAD", "CLOUD"},
    {"LOW CLOUD", "CLOUD"}, {"SCATTER", "RHYTHM"}, {"DUST", "RHYTHM"}, {"BUZZ", "RHYTHM"}, {"REVERSE BED", "TEXTURE"},
};
const MbPreset kM2Fm4Presets[] = {
    {"INIT", "KEYS"}, {"E-PIANO", "KEYS"}, {"BELL", "BELL"}, {"CHIME", "BELL"}, {"MARIMBA", "BELL"}, {"FM BASS", "BASS"},
    {"ORGAN", "KEYS"}, {"GLASS PAD", "PAD"}, {"BRASS", "PAD"}, {"METAL STAB", "STAB"}, {"DIGI CHORD", "STAB"},
};
const MbPreset kM2WavePolyPresets[] = {
    {"INIT", "PAD"}, {"GLASS PAD", "PAD"}, {"VOWEL CHOIR", "PAD"}, {"SWEEP PAD", "PAD"}, {"EP CHORDS", "KEYS"},
    {"DIGI STAB", "STAB"}, {"PWM STRINGS", "PAD"}, {"MALLETS", "PLUCK"}, {"FM KEYS", "KEYS"}, {"GROWL STAB", "STAB"},
};
int mb_presets(int machine, const MbPreset** out) {
    if (machine == kMbSampler) { *out = kMbSamplerPresets; return int(sizeof kMbSamplerPresets / sizeof kMbSamplerPresets[0]); }
    if (machine == kMbMidi) { *out = kMbMidiPresets; return int(sizeof kMbMidiPresets / sizeof kMbMidiPresets[0]); }
    if (machine == int(MachineId::Grain)) { *out = kM2GrainPresets; return int(sizeof kM2GrainPresets / sizeof kM2GrainPresets[0]); }
    if (machine == int(MachineId::Fm4)) { *out = kM2Fm4Presets; return int(sizeof kM2Fm4Presets / sizeof kM2Fm4Presets[0]); }
    if (machine == int(MachineId::WavePoly)) { *out = kM2WavePolyPresets; return int(sizeof kM2WavePolyPresets / sizeof kM2WavePolyPresets[0]); }
    *out = nullptr;
    return 0;
}

}  // namespace

struct MbDemo {
    char dir[kSampleDirLen] = {};
    uint32_t gen = 0;                 // 0: the card not read yet (SampleBrowse a = 0 reads it)
    double read_until = -1;           // a read in progress
    double busy_until = -1;           // an assign loading files
    struct Pending { int track = -1, zone = -1; char path[kSampleDirLen + kSampleEntryLen] = {}; bool dir = false; } pending;
    int aud_entry = -1;               // SampleAudition (v31): the file heard, -1 none
    double aud_loaded = -1, aud_end = -1;   // loading until aud_loaded, sounding until aud_end
    MbTrackZones zones[kDemoTracks];
    int pcur[kDemoTracks] = {};       // SAMPLER / MIDI preset index, -1 none
    // v33 (14 §7): the card's recent machines (newest first), the stars, POLYWERK's starred presets.
    uint8_t recent[16];
    uint64_t fav = 0, fav_pw[4] = {};
    void reset() {
        std::memset(recent, 255, sizeof recent);
        const uint8_t r[] = {uint8_t(MachineId::PolyWerk), uint8_t(MachineId::Loop), uint8_t(MachineId::Kick), uint8_t(MachineId::Va)};
        std::memcpy(recent, r, sizeof r);
        fav = 1ull << int(MachineId::VaPoly) | 1ull << int(MachineId::Loop);
        fav_pw[0] = fav_pw[1] = fav_pw[2] = fav_pw[3] = 0;
        fav_pw[0] = 1ull << 3;   // one starred POLYWERK preset
        dir[0] = 0;
        gen = 0;
        read_until = busy_until = -1;
        pending = Pending{};
        aud_entry = -1;
        aud_loaded = aud_end = -1;
        for (auto& z : zones) z.n = 0;
        for (int& p : pcur) p = -1;
    }
};
// ---- end mbrowse (State member and its uses below are marked "mbrowse") ------------------------------

// ---- MUTATE and GEN (20, EngineView / SurfaceView v32), the block at 191-205 s ("vary" below) -------
// The candidate as engine/vary.cpp keeps it, on the demo's steps: the steps as they were (orig), what
// a press again draws from (base), the live settings, the pad held. The draws are the demo's own
// (core/vary is not linked into kern-ui): drops and moves off the anchors, velocity nudges, ghosts on
// the off-beats; GEN a bar from the track's role. The block puts every track back at its end.
struct VaryDemo {
    uint8_t kind = 0, pattern = 0, amount = 30, density = 50, evolve = 0, held = 0;
    bool hold_song = false;   // the block's patterns stay (the scripted queue waits), so a candidate is not kept by a switch
    uint64_t tracks = 0;
    uint32_t seq = 0, draws = 0;
    int64_t last_bar = -1;
    uint64_t orig[kDemoTracks] = {}, base[kDemoTracks] = {};
    uint8_t orig_vel[kDemoTracks][kTrackSteps] = {}, base_vel[kDemoTracks][kTrackSteps] = {};
    // The block's snapshot: every track's steps as the block found them.
    uint64_t snap[kDemoTracks] = {};
    uint8_t snap_vel[kDemoTracks][kTrackSteps] = {};
};
// ---- end vary -----------------------------------------------------------------------------------

// The screens of 2026-12-14 (BACKLOG SQ14a song lines, CL3 clip matrix, FX11 groups, IL3 input looper, RS3
// RESAMPLE): their state in the view's own terms, edited by the commands the screens send and published
// by sc_publish (below). Display only: the demo's sounds do not change.
struct ScreensDemo {
    uint8_t a_target[kAutoViewLines] = {}, a_n[kAutoViewLines] = {};   // target + 1, points
    AutoPointView a_pt[kAutoViewLines][kAutoViewPoints] = {};
    uint32_t a_held = 0;
    uint8_t a_armed = 0;
    uint8_t c_pat[kDemoTracks], c_queued[kDemoTracks], c_bars_left[kDemoTracks];
    double c_t_q[kDemoTracks] = {};
    double rs_t0 = 0;
    uint8_t c_follow[kDemoTracks][kPatternSlots] = {};
    uint8_t g_of[kDemoTracks] = {};
    uint8_t g_level[kGroupBuses] = {100, 88, 100, 100};
    uint8_t g_muted = 0, g_byp = 0;
    uint8_t g_ins[kGroupBuses][2] = {};
    uint8_t il_state = 0, il_layers = 0, il_max = 8, il_flags = 0, il_length = 3, il_monitor = 1, il_level = 127, il_bars = 0;
    double il_t0 = 0, il_seconds = 0;
    uint8_t rs_state = 0, rs_source = kResampleMaster, rs_length = 3, rs_start = kResampleBar, rs_track = 0, rs_input = 1;
    uint16_t rs_number = 12;
    float rs_bars_done = 0, rs_in_peak = 0;
    uint8_t ed_op = 0, ed_chop = 0;      // SAMPLE EDIT's rig state (ED3)
    int8_t ed_amt[8][4] = {};
    char ed_text[16] = {};
    double ed_busy_t = -10;
    float ed_start = 0.06f, ed_len = 0.872f;   // START / LENGTH of the demo's sample track (a SAMPLER, scene 6)
    uint8_t scene = 0;   // 1 clips, 2 groups, 3 capture (looper), 4 capture (a take), 5 lines, 6 sample edit: what --page set up
};

struct Demo::State {
    ScreensDemo sc;
    Trk trk[kDemoTracks];
    char renamed[kDemoTracks][kNameLen];   // SetTrackName (24): "" keeps the demo's name
    int track_count = kDemoTracks;
    uint8_t track_bank = 0, mixer_page = 0;
    float pan[kDemoTracks] = {}, send[2][kDemoTracks] = {};
    double pad_t = 0;
    bool pad_was_on = false;
    int sel = 6;
    int pattern = 0, queued = 255;
    uint64_t used[2] = {0x1Fu | uint64_t(1) << 18, 0};   // A1-A5 and C3 (OUTRO, bank 2: SQ4)
    uint8_t step_page = 0;          // STEP SEQ's pads: steps 1-32 / 33-64 (LAUNCH 1 / 2)
    uint8_t pattern_page = 0;       // CLIP's pads: A1-H8 / I1-P8 (UP / DOWN)
    uint8_t pattern_bank = 0;       // NAVIGATE's pads: the bank of 16 (LEFT / RIGHT)
    uint32_t pool_free = 3712;      // step pages free (of 4096); low over SOUND at 109-113 s
    uint8_t click_out = 1;          // LV26: 3/4, the default
    uint8_t perf_reset_pending = 0; // LV30: RESET PERFORM waits for the line (EngineView v27)
    uint32_t perf_reset_seq = 0;    // ... resets done
    uint8_t note_layout = 0;        // LV31: NOTE's pads, 0 KEYS, 1 DRUMS (SurfaceView v27)
    uint8_t tempo_glide = 1;        // LV29: TEMPO GLIDE (session setting), 1 BAR
    uint8_t swing_grid = 0;         // SQ11: the playing pattern's grid, 1/16
    uint8_t swing_off[kDemoTracks] = {};   // SQ11: 100 - each track's share of the swing
    uint8_t motion_res = 0;         // LV34: MOTION RES 1/16
    uint32_t motion_cleared = 0;    // LV34: lanes DELETE cleared (ClearMotion), until the loop starts over
    float bpm = 124.f;
    bool playing = true;
    double t_start = 0;           // time the transport started
    double prev_t = -1;
    int64_t s16 = -1;             // last processed sixteenth
    int64_t pat_start16 = 0;
    uint64_t frame = 0;
    float xf = 0, xy_x = .5f, xy_y = .5f;
    bool xy_on = false;
    uint8_t fill = 0, repeat = 0, recording = 0;
    Mode mode = Mode::StepSeq;
    uint8_t bank = 1, held_step = 255, held_track = 255, held_scene = 255, touched = 0, shift = 0, edit = 0;
    double last_turn_t[8] = {-100, -100, -100, -100, -100, -100, -100, -100};
    float turn_base[8] = {};
    char toast[48] = {};
    uint32_t toast_seq = 0;
    uint8_t undo = 12, redo = 0;
    float master[8] = {0.8f, 0.35f, 0.6f, 0.15f, 0.5f, 0.3f, 0.4f, 0.5f};
    float mm[2] = {0, 0};
    uint64_t hb = 0;
    uint32_t publish = 0;
    // Pattern identity (v5) as state, so the screen can rename and recolour in the demo.
    char pat_name[kPatternSlots][kPatternNameLen] = {};
    uint8_t pat_col[kPatternSlots] = {};
    // ARP of the selected track (v6): settings, held notes, what it played last.
    uint8_t arp_mode = 2, arp_rate = 3, arp_oct = 2, arp_gate = 60, arp_latch = 1, arp_held = 0;
    uint8_t click_page = 0, note_page = 0;   // SHIFT + TAP TEMPO, SHIFT + NOTE: latched settings pages
    uint8_t arp_notes[16] = {45, 48, 52, 55};
    uint8_t arp_count = 4, arp_last = 255, arp_index = 255;
    // The chain (v6).
    uint8_t chain[kChainLen] = {0, 1, 1, 2, 3, 4, 1, 18};   // OUTRO lives at C3 (bank 2)
    int chain_len = 8, chain_pos = 0, chain_next = 1;
    bool chain_on = true;
    uint8_t chain_edit = 0, trig_page = 0;
    // KS3 (SQ10, SQ7; EngineView v34, docs/concept/21-kits-and-sections.md): the kit each pattern
    // bank plays and each chain slot's song section (ks_reset). kit_live follows the playing
    // pattern's bank; display only: the demo's sounds do not change with the kit, and a section's
    // state (scenes, morph, ENERGY, tempo, TRANSPOSE, mutes) is shown, not applied. REPEAT is: every
    // slot plays once until 176 s (the timeline as before), the "kits" block (172-191 s) gives one
    // three plays.
    uint8_t bank_kit[kKitBanks] = {};
    Section section[kChainLen] = {};
    int rep_left = 0;
    uint8_t held_slot = 255, held_pat = 255;
    // Live recording (v8), scripted at 38.4 .. 46.2 s: the record settings page, then REC on the
    // selected track (replace one cycle, then overdub), motion on the touched Q-Links, one erase.
    uint8_t rec_page = 0, rec_mode = 0, rec_last = 255;
    int rec_replace_left = 0, rec_erase_knob = -1;
    uint64_t rec_written = 0;
    uint32_t rec_seq = 0;
    uint16_t rec_notes = 0;
    // Held and armed states for the mode pill and the next-action prompt (hints.cpp), the held-modifier
    // overlays (shift_map.cpp) and the action receipts (feedback_fx): SurfaceView.modifier (bit 0
    // DELETE, 1 COPY, 2 SELECT) with COPY's source, EDIT and KNOBS held, a mode button held (peek);
    // mutes and solos waiting for the launch line (they land on the bar line in tick()).
    uint8_t modifier = 0, copy_src = 255, edit_held = 0, knobs_held = 0;
    int peek = -1;
    uint64_t pend_mute = 0, pend_solo = 0;
    // The open project: unsaved edits since the last save (a Q-Link turn, a step, a paste ...),
    // when it was saved, an autosave on offer after an unclean end (--page recover).
    uint8_t dirty = 0, recovery = 0;
    uint32_t saved_at = kSavedAt;
    // The live set flow's decisions (11 §4-§5, EngineView / SurfaceView v12-v13). PERFORM, 70-90 s:
    // DELETE armed on the playing pattern, then on a track (D2); the crossfader waiting to pick up
    // after a scene snap (D3); a project waiting for the launch line, landing, and UNDO's swap back
    // (D1). The overlays, 90-102 s: the same load from the header and the toasts, SHIFT + UNDO.
    // D7 (--page restart): the engine restarted after a crash, the autosave reopened, PLAY resumes.
    // A press anywhere (last_control, press_seq).
    uint8_t del_armed = 0, del_index = 0, del_playing = 0;
    float fader_pos = -1;
    uint8_t fader_held = 0;
    uint8_t restarted = 0;
    char project[kProjectNameLen] = {};
    uint8_t proj_queued = 0, proj_queued_back = 0, proj_undo_back = 0;
    uint32_t proj_queued_bar = 0;
    char proj_queued_name[kProjectNameLen] = {}, proj_back_name[kProjectNameLen] = {};
    uint16_t last_control = uint16_t(Control::kControlCount);
    uint32_t press_seq = 0;
    // D4 (EngineView v13): the project as loaded (every track's parameters, its mix, the master,
    // the tempo) and the last restore (SHIFT + touch), scripted at 111.1, 115.0 and 116.0 s; MASTER 2
    // (v11): WARMTH.
    float saved[kDemoTracks][kTrackParams] = {};
    float saved_level[kDemoTracks] = {}, saved_pan[kDemoTracks] = {}, saved_send[2][kDemoTracks] = {};
    float saved_master[8] = {};
    float warmth = 0.3f, saved_warmth = 0.3f;
    uint32_t restore_seq = 0;
    uint8_t restore_kind = 0, restore_track = 0, restore_param = 0;
    // Presets (v18), the block at 117-126 s: CHORDS on POLYWERK, the browser opened while the card is
    // read, the jog through the pads, a Q-Link edit (MODIFIED), a user preset, KEEP. The screen's
    // own commands (a row tapped, SAVE, RENAME, DELETE) work on this state as on the engine's.
    struct UserPreset { char name[kPresetNameLen]; char cat[kPresetCatLen]; };
    UserPreset user[kUserMax] = {};
    int nuser = 0;
    int preset_cur[kDemoTracks] = {};               // list index on POLYWERK, else -1
    char preset_name[kDemoTracks][kPresetNameLen] = {};
    float preset_params[kDemoTracks][15] = {};      // the sound as loaded: MODIFIED when it differs
    uint8_t browsing = 0, browse_track = 0;
    int before_cur = -1;
    int browse_cursor = -1;   // LV27: where the jog went without loading (playing, the track heard)
    char before_name[kPresetNameLen] = {};
    float before_params[15] = {};
    uint32_t preset_gen = 1, preset_seq = 0;
    double read_until = -1, busy_until = -1;      // the list being read; a write on the card
    char staged[kPresetNameLen] = {};
    // Note repeat (v17) and JAM REC (v19), the header's REPEAT tag and JAM badge: BASS rolls on NOTE
    // at 32.3-33.2 s (1/16, then 1/32); a jam runs over XYFX and the cancels, 58.0-69.0 s, the card
    // falls behind at 66.8 (frames lost), SHIFT + pad 4 stops it at 69.0 and the file closes. The
    // screen's commands (JamRec, NoteRepeat, RepeatRate, BeatRepeat's pitch) work on this state too.
    uint64_t rolling = 0;
    uint8_t note_repeat = 0;                      // v21: NOTE REPEAT latched (SurfaceView.note_repeat)
    uint8_t roll_rate = 2, repeat_pitch = 0, jam_state = 0;
    uint16_t jam_number = 6;
    uint32_t jam_dropped = 0, jam_secs = 0;
    double now = 0, jam_t0 = 0, jam_closed = -1;
    PerfBankDemo pb;   // the STRATA port's PERFORM bank, scenes and performance mixer (126-140 s)
    MbDemo mb;         // mbrowse: the browser's machine and sample levels, MIDI (140-160 s)
    VaryDemo vd;       // vary: MUTATE and GEN (191-205 s)
};

namespace {

// The demo's preset list for POLYWERK: factory, then the user presets by name (as the engine's).
int preset_count(const Demo::State& s);
const char* preset_entry_name(const Demo::State& s, int i) {
    return i < KERN_POLYWERK_PRESETS ? kPolyWerkPresetNames[i] : s.user[i - KERN_POLYWERK_PRESETS].name;
}
const char* preset_entry_cat(const Demo::State& s, int i) {
    return i < KERN_POLYWERK_PRESETS ? kPolyWerkPresetCategories[i] : s.user[i - KERN_POLYWERK_PRESETS].cat;
}
int preset_count(const Demo::State& s) { return KERN_POLYWERK_PRESETS + s.nuser; }
int preset_find(const Demo::State& s, const char* name) {
    for (int i = 0; i < preset_count(s); ++i)
        if (!strcasecmp(preset_entry_name(s, i), name)) return i;
    return -1;
}
void sort_user(Demo::State& s) {
    std::sort(s.user, s.user + s.nuser, [](const Demo::State::UserPreset& a, const Demo::State::UserPreset& b) {
        return strcasecmp(a.name, b.name) < 0;
    });
}
// A load: the preset's params (a hash of its index), its name; MODIFIED clears; the engine's toast.
void preset_load(Demo::State& s, int t, int i, bool quiet = false) {
    if (i < 0 || i >= preset_count(s)) return;
    Trk& k = s.trk[t];
    for (int p = 1; p < 15; ++p) k.params[p] = 0.15f + 0.7f * hash01(uint32_t(i * 131 + p * 7));
    // PRESET (param 0) is a factory index: a user preset's is the factory one it was made from
    // ("GLASS PAD 2" from GLASS PAD), else WARM PAD's.
    int src = i;
    if (i >= KERN_POLYWERK_PRESETS) {
        char base[kPresetNameLen];
        std::snprintf(base, sizeof base, "%.17s", preset_entry_name(s, i));
        char* sp = std::strrchr(base, ' ');
        if (sp && sp[1] >= '0' && sp[1] <= '9') *sp = 0;
        src = preset_find(s, base);
        if (src < 0 || src >= KERN_POLYWERK_PRESETS) src = 54;
    }
    k.params[0] = (float(src) + .5f) / float(KERN_POLYWERK_PRESETS);
    s.preset_cur[t] = i;
    char nm[kPresetNameLen] = {};   // via a copy: the entry's name may be state too (a user preset)
    std::snprintf(nm, sizeof nm, "%.17s", preset_entry_name(s, i));
    std::memcpy(s.preset_name[t], nm, sizeof nm);
    std::memcpy(s.preset_params[t], k.params, sizeof s.preset_params[t]);
    if (quiet) return;
    ++s.preset_seq;
    char tx[96];
    std::snprintf(tx, sizeof tx, "%.17s  %d/%d  %.11s", preset_entry_name(s, i), i + 1, preset_count(s), preset_entry_cat(s, i));
    std::snprintf(s.toast, sizeof s.toast, "%.47s", tx);
    ++s.toast_seq;
    s.dirty = 1;
}
// After the list changed (a save, rename, delete): every POLYWERK track finds its preset by name.
void preset_relink(Demo::State& s) {
    ++s.preset_gen;
    for (int t = 0; t < kDemoTracks; ++t)
        if (s.trk[t].machine == kPolyWerk) s.preset_cur[t] = preset_find(s, s.preset_name[t]);
}

}  // namespace

// KS3: the demo's kits and sections. Bank C (OUTRO at C3) plays kit 2, every other bank kit 1;
// sections on BREAK (scene 1 / 2 from A, ENERGY -16), BUILD (ENERGY +24, morph 50 %), DROP (scenes
// 1 / 2, morph 100 %, ENERGY +40, PERC and PAD muted) and OUTRO (118 BPM, TRANSPOSE -2), each played
// once. Called at start and at every loop of the script.
void ks_reset(Demo::State& s) {
    std::memset(s.bank_kit, 0, sizeof s.bank_kit);
    s.bank_kit[2] = 1;
    for (Section& sec : s.section) { std::memset(&sec, 0, sizeof sec); sec.repeats = 1; sec.bpm = 124.f; }
    Section& br = s.section[3];
    br.set = kSecSceneA | kSecSceneB | kSecEnergy; br.scene_a = 0; br.scene_b = 1; br.energy = -16;
    Section& bu = s.section[4];
    bu.set = kSecMorph | kSecEnergy; bu.morph = 50; bu.energy = 24;
    Section& dr = s.section[5];
    dr.set = kSecSceneA | kSecSceneB | kSecMorph | kSecEnergy | kSecMutes; dr.scene_a = 0; dr.scene_b = 1; dr.morph = 100;
    dr.energy = 40; dr.mutes = bit64(5) | bit64(14);
    Section& ou = s.section[7];
    ou.set = kSecTempo | kSecTranspose; ou.bpm = 118.f; ou.transpose = -2;
    s.rep_left = 0;
    s.held_slot = s.held_pat = 255;
}

namespace { void sc_reset(Demo::State& s, int scene); }   // the screens' block, below

Demo::Demo() {
    void* mem = ::operator new(sizeof(ShmLayout));
    shm_ = new (mem) ShmLayout();
    shm_->header.magic = kShmMagic;
    shm_->header.layout_version = kLayoutVersion;
    shm_->header.layout_size = sizeof(ShmLayout);
    // The machine catalogue (14 MR5), as kern-engine publishes it at start: from the registry.
    {
        static MachineCatalog cat;
        machine_catalog(cat);
        cat.entries[int(MachineId::PolyWerk)].presets = uint16_t(KERN_POLYWERK_PRESETS);
        const MbPreset* L = nullptr;
        cat.entries[int(MachineId::Sampler)].presets = uint16_t(mb_presets(int(MachineId::Sampler), &L));
        cat.entries[int(MachineId::Midi)].presets = uint16_t(mb_presets(int(MachineId::Midi), &L));
        for (MachineId m : {MachineId::Grain, MachineId::Fm4, MachineId::WavePoly})   // machines2's lists
            cat.entries[int(m)].presets = uint16_t(mb_presets(int(m), &L));
        shm_->catalog.write(cat);
        // v33: every factory preset by name for the browser's search (core/presets.cpp
        // preset_index_build in the engine): the demo's own lists.
        static PresetIndex idx;
        idx = PresetIndex{};
        auto add = [&](int m, int i, const char* name, const char* c) {
            if (idx.count >= kPresetIndexMax) return;
            PresetIndexEntry& e = idx.e[idx.count++];
            std::snprintf(e.name, kIndexNameLen, "%.17s", name);
            std::snprintf(e.category, kIndexCatLen, "%.11s", c);
            e.machine = uint8_t(m);
            e.index = uint16_t(i);
        };
        for (int i = 0; i < KERN_POLYWERK_PRESETS; ++i) add(int(MachineId::PolyWerk), i, kPolyWerkPresetNames[i], kPolyWerkPresetCategories[i]);
        for (int m : {int(MachineId::Sampler), int(MachineId::Midi), int(MachineId::Grain), int(MachineId::Fm4), int(MachineId::WavePoly)})
            for (int i = 0, n = mb_presets(m, &L); i < n; ++i) add(m, i, L[i].name, L[i].cat);
        idx.generation = 1;
        shm_->preset_index.write(idx);
    }
    s_ = new State();
    State& s = *s_;
    s.pb.reset();
    s.mb.reset();   // mbrowse
    std::snprintf(s.project, sizeof s.project, "%s", kProject);
    ks_reset(s);    // KS3: kits and sections
    sc_reset(s, 0); // the screens' block

    struct Def { const char* name; uint8_t colour, machine, len; float level, tau; };
    static const Def defs[kDemoTracks] = {
        {"KICK", 0, 0, 16, 0.82f, 0.22f},  {"SNARE", 2, 1, 16, 0.70f, 0.16f},
        {"CLAP", 5, 1, 32, 0.62f, 0.14f},  {"HAT CL", 1, 2, 16, 0.55f, 0.05f},
        {"HAT OP", 9, 2, 16, 0.50f, 0.18f}, {"PERC", 3, 3, 12, 0.58f, 0.10f},
        {"BASS", 4, 4, 32, 0.76f, 0.26f},  {"CHORDS", 14, 5, 16, 0.60f, 0.55f},
        {"KICK 2", 8, 0, 16, 0.60f, 0.20f}, {"RIM", 7, 3, 16, 0.50f, 0.06f},
        {"SHAKER", 13, 2, 8, 0.40f, 0.05f}, {"TOM", 12, 3, 16, 0.55f, 0.18f},
        {"STAB", 10, 5, 32, 0.50f, 0.30f}, {"ARP", 11, 4, 16, 0.45f, 0.12f},
        {"PAD", 6, 5, 32, 0.50f, 0.30f},   {"NOISE", 15, 2, 32, 0.35f, 0.25f},
    };
    static const int bass_notes[16] = {33, 33, 45, 33, 36, 33, 40, 38, 33, 33, 45, 43, 36, 33, 31, 33};
    for (int t = 0; t < kDemoTracks; ++t) {
        Trk& k = s.trk[t];
        std::memset(&k, 0, sizeof k);
        s.pan[t] = t < 8 ? 0.5f + 0.18f * float(int(t % 3) - 1) : 0.5f + 0.3f * (hash01(uint32_t(t)) - .5f);
        s.send[0][t] = t == 1 || t == 2 || t == 7 ? 0.45f : 0.12f * float(t % 3);
        s.send[1][t] = t == 7 || t == 14 ? 0.7f : 0.2f + 0.1f * float(t % 4);
        // The defs were picked against the screen's former table; this maps them to the shared
        // palette (ipc/palette.hpp) by nearest hue, so the demo keeps its look.
        static constexpr uint8_t kHue[16] = {0, 6, 2, 10, 4, 13, 8, 3, 1, 5, 11, 7, 14, 12, 9, 15};
        k.name = defs[t].name; k.colour = kHue[defs[t].colour & 15]; k.machine = defs[t].machine;
        k.len = defs[t].len; k.level = defs[t].level; k.tau = defs[t].tau;
        k.long_pat = 255;
        k.lock_only = 0;
        for (int st = 0; st < kTrackSteps; ++st) {
            const bool on_beat = st % 4 == 0;
            k.vel[st] = uint8_t(on_beat ? 100 + int(hash01(uint32_t(t * 97 + st)) * 27.f)
                                        : 58 + int(hash01(uint32_t(t * 131 + st)) * 50.f));
            k.note[st] = uint8_t(t == 6 ? bass_notes[st % 16] + (st % 32 >= 16 && st % 16 == 8 ? 3 : 0) + (st >= 48 && st % 4 == 2 ? 7 : 0)
                                        : t == 7 ? 57 + (st % 16 / 4) * 2 : 36 + t);
            k.prob[st] = 100;
            k.glen[st] = 4;
            for (int l = 0; l < kMaxLocks; ++l) k.lock_param[st][l] = -1;
        }
        for (int p = 0; p < kTrackParams; ++p) {
            k.params[p] = 0.25f + 0.5f * hash01(uint32_t(t * 1000 + p));
            k.scene[0][p] = k.scene[1][p] = -1.f;
        }
        k.params[7] = k.level;
        k.params[8] = t == 6 ? 0.42f : 0.62f;          // CUTOFF
        k.params[9] = t == 6 ? 0.58f : 0.30f;          // RESO
        k.params[11] = 0.1f;                          // TYPE: LP24
        k.params[12] = 0.05f; k.params[13] = 0.35f; k.params[14] = 0.6f; k.params[15] = 0.3f;
        k.params[20] = 0.5f;                          // PAN centre
        k.params[24] = float(k.note[0] - 24) / 72.f;  // NOTE
        k.params[29] = 1.f;                           // PROB
        for (int pat = 0; pat < kPatternSlots; ++pat) {
            const int v = pat == kOutro ? 5 : pat;   // OUTRO sits at C3
            uint32_t m = 0;
            switch (t) {
            case 0: m = bits({0, 4, 8, 12}) | (v % 3 == 2 ? bits({10}) : 0) | (v == 4 ? bits({3, 14}) : 0); break;
            case 1: m = bits({4, 12}) | (v >= 1 ? bits({15}) : 0) | (v == 5 ? bits({7}) : 0); break;
            case 2: m = v >= 2 ? bits({12, 28, 30}) : bits({28}); break;
            case 3: m = v >= 3 ? 0xFFFFu & ~bits({2, 10}) : bits({2, 6, 10, 14}) | (v >= 1 ? bits({0, 8}) : 0); break;
            case 4: m = v >= 1 ? bits({6, 14}) : bits({14}); break;
            case 5: m = bits({0, 3, 7, 10}) | (v >= 2 ? bits({5}) : 0); break;
            case 6: m = bits({0, 3, 6, 8, 11, 14, 16, 19, 22, 24, 27, 30}) ^ (v % 2 ? bits({6, 22, 29}) : 0); break;
            case 7: m = v >= 3 ? bits({0, 3, 8, 11}) : bits({0, 5, 8, 13}); break;   // 16 steps at 1/2X
            case 8: m = bits({0, 8}); break;
            case 9: m = bits({3, 11, 13}); break;
            case 10: m = 0xFFu; break;
            case 11: m = bits({14, 15}); break;
            case 12: m = bits({6, 22}); break;
            case 13: m = bits({0, 3, 6, 9, 12}); break;
            case 14: m = bits({0}); break;
            case 15: m = bits({8, 24}); break;
            }
            if (v >= 6 || pat == 5) m = 0;
            k.trig[pat] = m;
        }
    }
    // SQ3 / SQ4: BASS runs 64 steps in GROOVE (A2), a busier second half; HAT CL at 2X, CHORDS at
    // 1/2X (16 steps over two bars), PERC ping-pong.
    Trk& bass = s.trk[6];
    bass.long_pat = 1;
    bass.trig[1] |= uint64_t(bits({0, 3, 6, 8, 11, 14, 16, 19, 22, 24, 26, 27, 28, 30, 31})) << 32;
    bass.lock_param[35][0] = 8; bass.lock_value[35][0] = 0.92f;
    bass.lock_param[43][0] = 8; bass.lock_value[43][0] = 0.58f;
    bass.lock_param[51][0] = 9; bass.lock_value[51][0] = 0.80f;
    bass.lock_param[59][0] = 8; bass.lock_value[59][0] = 0.95f;
    bass.lock_param[45][0] = 8; bass.lock_value[45][0] = 0.40f; bass.lock_only = bit64(45);   // a lock, no trig
    bass.prob[54] = 50; bass.cond[46] = 3; bass.micro[40] = 6; bass.rtrg[62] = 3; bass.rrate[62] = 2;
    s.trk[3].speed = kSpeedX2;
    s.trk[7].speed = kSpeedHalf;
    s.trk[5].mode = kPlayPing;
    // Some locks already in the pattern, so lock marks and lanes show from the start.
    bass.lock_param[3][0] = 8;  bass.lock_value[3][0] = 0.78f;
    bass.lock_param[11][0] = 8; bass.lock_value[11][0] = 0.70f;
    bass.lock_param[19][0] = 8; bass.lock_value[19][0] = 0.85f;
    bass.lock_param[27][0] = 8; bass.lock_value[27][0] = 0.66f;
    bass.lock_param[14][0] = 9; bass.lock_value[14][0] = 0.82f;
    bass.lock_param[30][0] = 9; bass.lock_value[30][0] = 0.75f;
    bass.lock_param[14][1] = 2; bass.lock_value[14][1] = 0.9f;
    bass.prob[22] = 60; bass.prob[29] = 40;
    s.trk[3].prob[13] = 50; s.trk[3].prob[15] = 70;
    s.trk[0].lock_param[12][0] = 1; s.trk[0].lock_value[12][0] = 0.8f;
    // Conditions, retrigs and micro-timing (v6): a fill snare, 1:2 kick, rolling hats, a pushed bass.
    s.trk[0].cond[10] = 7; s.trk[0].cond[14] = 2;
    s.trk[1].cond[15] = 1; s.trk[1].rtrg[15] = 4; s.trk[1].rrate[15] = 2; s.trk[1].rramp[15] = 1;
    for (int st = 1; st < 16; st += 2) s.trk[3].micro[st] = 5;
    s.trk[3].rtrg[7] = 3; s.trk[3].rrate[7] = 2; s.trk[3].rtrg[15] = 4; s.trk[3].rrate[15] = 4;
    bass.cond[14] = 1; bass.cond[27] = 5; bass.cond[30] = 14; bass.cond[6] = 9;
    bass.micro[3] = 8; bass.micro[11] = -6; bass.micro[19] = 12; bass.micro[16] = -3;
    bass.rtrg[8] = 3; bass.rrate[8] = 1; bass.rtrg[24] = 4; bass.rrate[24] = 2; bass.rramp[24] = 1;
    bass.glen[0] = 6; bass.glen[16] = 7;
    s.trk[6].arp = true; s.trk[7].arp = true; s.trk[13].arp = true;
    static constexpr const char* kPatNames[6] = {"INTRO", "GROOVE", "BREAK", "BUILD", "DROP", "OUTRO"};
    static constexpr uint8_t kPatCols[6] = {7, 6, 10, 1, 12, 15};
    for (int p = 0; p < kPatternSlots; ++p) {
        const int n = p == kOutro ? 5 : p < 5 ? p : -1;
        if (n >= 0) std::snprintf(s.pat_name[p], kPatternNameLen, "%s", kPatNames[n]);
        else default_pattern_name(p, s.pat_name[p]);
        s.pat_col[p] = n >= 0 ? kPatCols[n] : uint8_t((p * 5) % 16);
    }
    // Scenes on every track: A dark and dry, B open and wet.
    for (int t = 0; t < kDemoTracks; ++t) {
        Trk& k = s.trk[t];
        k.scene[0][8] = 0.22f; k.scene[1][8] = 0.88f;    // CUTOFF
        k.scene[1][9] = 0.72f;                           // RESO
        k.scene[0][18] = 0.05f; k.scene[1][18] = 0.65f;  // REVERB
        k.scene[1][19] = 0.55f;                          // DELAY
        k.scene[0][13] = 0.25f; k.scene[1][13] = 0.6f;   // DECAY
    }
    // D4: what was loaded is what SHIFT + touch returns to.
    for (int t = 0; t < kDemoTracks; ++t) {
        std::memcpy(s.saved[t], s.trk[t].params, sizeof s.saved[t]);
        s.saved_level[t] = s.trk[t].level;
        s.saved_pan[t] = s.pan[t];
        s.saved_send[0][t] = s.send[0][t];
        s.saved_send[1][t] = s.send[1][t];
    }
    std::memcpy(s.saved_master, s.master, sizeof s.saved_master);
    // Presets: user presets already on the card; every track names its sound.
    static constexpr const char* kUser[][2] = {{"DUB CHORD", "USER"}, {"GLASS PAD 2", "PAD"}, {"SET 12 PAD", "PAD"},
                                                {"ACID LINE 3", "BASS"}};
    for (const auto& u : kUser) {
        std::snprintf(s.user[s.nuser].name, kPresetNameLen, "%s", u[0]);
        std::snprintf(s.user[s.nuser].cat, kPresetCatLen, "%s", u[1]);
        ++s.nuser;
    }
    sort_user(s);
    for (int t = 0; t < kDemoTracks; ++t) {
        s.preset_cur[t] = -1;
        std::snprintf(s.preset_name[t], kPresetNameLen, "%s", kTrackPreset[t]);
        std::memcpy(s.preset_params[t], s.trk[t].params, sizeof s.preset_params[t]);
    }
}

Demo::~Demo() {
    delete s_;
    shm_->~ShmLayout();
    ::operator delete(shm_);
}

bool Demo::pin_page(const char* name) {
    // Not pages: the power-on variants. The transport starts stopped, the start card shows, PLAY is
    // pressed at kBootPlay and the script runs from there; "recover": after an unclean end.
    if (!std::strcmp(name, "start") || !std::strcmp(name, "recover") || !std::strcmp(name, "restart")) {
        boot_ = !std::strcmp(name, "start") ? 1 : !std::strcmp(name, "recover") ? 2 : 3;
        s_->playing = false;
        s_->recovery = boot_ == 2;
        // restart (D7): the engine came back after a crash mid-set, the newest autosave reopened
        // (unsaved edits back), stopped; PLAY resumes.
        s_->restarted = boot_ == 3;
        s_->dirty = boot_ == 3;
        return true;
    }
    if (!std::strcmp(name, "perform")) pinned_ = 0;
    else if (!std::strcmp(name, "step")) pinned_ = 1;
    else if (!std::strcmp(name, "sound")) pinned_ = 2;
    else if (!std::strcmp(name, "mixer")) pinned_ = 3;
    else if (!std::strcmp(name, "chain")) pinned_ = 4;
    // The 2026-12-14 screens (sc_reset): the clip matrix, the groups, the capture page with the looper running,
    // with a RESAMPLE take under way, the song lines (CHAIN; AUTOMATION tab by touch or on its own).
    else if (!std::strcmp(name, "clips")) { pinned_ = 5; sc_reset(*s_, 1); }
    else if (!std::strcmp(name, "groups")) { pinned_ = 6; sc_reset(*s_, 2); }
    else if (!std::strcmp(name, "capture")) { pinned_ = 7; sc_reset(*s_, 3); }
    else if (!std::strcmp(name, "capture2")) { pinned_ = 7; sc_reset(*s_, 4); }
    else if (!std::strcmp(name, "lines")) { pinned_ = 4; sc_reset(*s_, 5); }
    else if (!std::strcmp(name, "chips")) { pinned_ = 3; sc_reset(*s_, 7); }   // UIC2-UIC7: the status chips and the crossfader marks on MIXER
    else if (!std::strcmp(name, "sampleedit")) { pinned_ = 8; sc_reset(*s_, 6); }   // SHIFT + EDIT's page over SOUND (ED3)
    else if (!std::strcmp(name, "mod")) { pinned_ = 9; sc_reset(*s_, 6); }   // SHIFT + MIXER's page over PERFORM (UI39)
    // UI40: the settings pages' screens (page_views.cpp): NOTE, TEMPO, CLICK, ARP, RECORD, GEN SONG.
    else if (!std::strcmp(name, "note")) pinned_ = 10;
    else if (!std::strcmp(name, "tempo")) pinned_ = 11;
    else if (!std::strcmp(name, "click")) pinned_ = 12;
    else if (!std::strcmp(name, "arp")) pinned_ = 13;
    else if (!std::strcmp(name, "record")) pinned_ = 14;
    else if (!std::strcmp(name, "gen")) pinned_ = 15;
    else return false;
    return true;
}

namespace {
bool pb_command(Demo::State& s, const Command& c);   // the PERFORM bank's block, below
bool mb_command(Demo::State& s, const Command& c);   // mbrowse: the browser's block, below
bool vd_command(Demo::State& s, const Command& c);   // vary: MUTATE and GEN, below
bool sc_command(Demo::State& s, const Command& c);   // the screens' block (SQ14a, CL3, FX11, IL3, RS3), below
void sc_publish(Demo::State& s, EngineView& ev, double t);
void mark_used(Demo::State& s, int p) { p = std::clamp(p, 0, kPatternSlots - 1); s.used[p >> 6] |= bit64(p); }
int demo_cycle(const Demo::State& s) {   // the current pattern's cycle in sixteenths (cycle_steps)
    int c = 1;
    for (int ti = 0; ti < s.track_count; ++ti) c = std::max(c, trk_cycle16(s.trk[ti], s.pattern));
    return c;
}
}  // namespace

void Demo::apply_command(const Command& c) {
    State& s = *s_;
    const int t = c.track < s.track_count ? c.track : -1;
    switch (c.type) {   // edits make the project dirty (the engine: every command but transport and views)
    case Cmd::SetStep: case Cmd::ToggleStep: case Cmd::ClearTrack: case Cmd::SetParam: case Cmd::NudgeParam:
    case Cmd::SetLevel: case Cmd::SetPan: case Cmd::SetSend: case Cmd::SetPatternName: case Cmd::SetPatternColour: case Cmd::SetTrackName:
    case Cmd::ChainAppend: case Cmd::ChainDelete: case Cmd::ChainClear: case Cmd::ChainSet: case Cmd::SetStepField: case Cmd::ClearStep:
    case Cmd::CopyStep: case Cmd::CopyTrack: case Cmd::CopyPattern: case Cmd::ClearPattern:
        s.dirty = 1;
        break;
    default: break;
    }
    if (pb_command(s, c)) return;   // the PERFORM bank, the scenes, the performance mixer
    if (c.type == Cmd::BrowseMachine) {   // v33: the machine, the browse kept open, a factory preset
        if (t < 0 || c.a < 0 || c.a >= kMachineCount) return;
        Command m{};
        m.track = c.track;
        m.type = Cmd::SetMachine;
        m.a = c.a;
        apply_command(m);
        m.type = Cmd::PresetBrowse;
        m.a = 1;
        apply_command(m);
        if (c.b > 0) {
            m.type = Cmd::PresetLoad;
            m.a = int16_t(c.b - 1);
            m.b = int32_t(s.preset_gen);
            apply_command(m);
        }
        return;
    }
    if (mb_command(s, c)) return;   // mbrowse: SetMachine, samples, SAMPLER / MIDI presets
    if (sc_command(s, c)) return;   // the screens' block
    if (vd_command(s, c)) return;   // vary: MUTATE, GEN, KEEP / REVERT (UNDO while a candidate plays)
    switch (c.type) {
    case Cmd::Play: if (!s.playing) { s.playing = true; s.t_start = s.prev_t - double(s.s16 + 1) / (s.bpm / 15.0); } break;
    case Cmd::PlayFromTop: s.playing = true; s.t_start = s.prev_t; s.s16 = -1; break;
    case Cmd::Stop: s.playing = false; break;
    case Cmd::SetTempo: s.bpm = std::clamp(c.f, 40.f, 300.f); break;
    case Cmd::SelectTrack: if (t >= 0) s.sel = t; break;
    case Cmd::SetMute: if (t >= 0) s.trk[t].mute = uint8_t(c.a != 0); break;
    case Cmd::SetSolo: if (t >= 0) s.trk[t].solo = uint8_t(c.a != 0); break;
    case Cmd::SetStep: if (t >= 0 && c.step < kTrackSteps) { s.trk[t].trig[s.pattern] = c.a ? s.trk[t].trig[s.pattern] | bit64(c.step) : s.trk[t].trig[s.pattern] & ~bit64(c.step); mark_used(s, s.pattern); } break;
    case Cmd::NudgeTempo: s.bpm = std::clamp(s.bpm + c.f, 40.f, 300.f); break;
    case Cmd::RecordArm: s.recording = uint8_t(c.a != 0); break;
    case Cmd::SetLevel: if (t >= 0) s.trk[t].level = std::clamp(c.f, 0.f, 1.f); break;
    case Cmd::SetPan: if (t >= 0) s.pan[t] = std::clamp(c.f, 0.f, 1.f); break;
    case Cmd::SetSend: if (t >= 0 && c.a >= 0 && c.a < 2) s.send[c.a][t] = std::clamp(c.f, 0.f, 1.f); break;
    case Cmd::ToggleStep: if (t >= 0 && c.step < kTrackSteps) { s.trk[t].trig[s.pattern] ^= bit64(c.step); mark_used(s, s.pattern); ++s.undo; } break;
    case Cmd::ClearTrack: if (t >= 0) { s.trk[t].trig[s.pattern] = 0; ++s.undo; } break;
    // As the engine: the playing pattern or the queued one again cancels the queue.
    case Cmd::QueuePattern: if (c.a >= 0 && c.a < kPatternSlots) s.queued = c.a == s.pattern || c.a == s.queued ? 255 : c.a; break;
    case Cmd::SwitchPattern: if (c.a >= 0 && c.a < kPatternSlots) { s.pattern = c.a; s.queued = 255; s.pat_start16 = std::max<int64_t>(0, s.s16); } break;
    case Cmd::SetParam: if (t >= 0 && c.param >= 0 && c.param < kTrackParams) s.trk[t].params[c.param] = std::clamp(c.f, 0.f, 1.f); break;
    case Cmd::NudgeParam: if (t >= 0 && c.param >= 0 && c.param < kTrackParams) s.trk[t].params[c.param] = std::clamp(s.trk[t].params[c.param] + c.f, 0.f, 1.f); break;
    case Cmd::Crossfader: s.xf = std::clamp(c.f, 0.f, 1.f); break;
    case Cmd::Fill: s.fill = uint8_t(c.a != 0); break;
    case Cmd::BeatRepeat: s.repeat = uint8_t(c.a); s.repeat_pitch = uint8_t(c.a && c.b); break;
    case Cmd::NoteRepeat:   // param 1 pressed, 0 let go, 2 pressure
        if (t >= 0 && c.param != 2) s.rolling = c.param ? s.rolling | 1ull << t : s.rolling & ~(1ull << t);
        break;
    case Cmd::RepeatRate: {   // param 1: a step faster (+) or slower (-), by length as the engine walks them
        static constexpr uint8_t kByLength[] = {0, 4, 1, 5, 2, 6, 3};   // 1/4 1/4T 1/8 1/8T 1/16 1/16T 1/32
        constexpr int n = int(sizeof kByLength);
        if (!c.param) { s.roll_rate = uint8_t(std::clamp<int>(c.a, 0, n - 1)); break; }
        int i = 0;
        while (i < n - 1 && kByLength[i] != s.roll_rate) ++i;
        s.roll_rate = kByLength[std::clamp(i + (c.a > 0 ? 1 : -1), 0, n - 1)];
        break;
    }
    case Cmd::JamRec:   // a = 1 start (a new file), 0 stop: the file closes ("saving") for a moment
        if (c.a && s.jam_state == 0) { s.jam_state = 1; ++s.jam_number; s.jam_t0 = s.now; s.jam_dropped = 0; }
        else if (!c.a && s.jam_state == 1) { s.jam_secs = uint32_t(std::max(0.0, s.now - s.jam_t0)); s.jam_state = 2; s.jam_closed = s.now + 0.8; }
        break;
    case Cmd::Undo: if (s.undo) { --s.undo; ++s.redo; } break;
    case Cmd::Redo: if (s.redo) { --s.redo; ++s.undo; } break;
    case Cmd::SetPatternName:
        if (c.a >= 0 && c.a < kPatternSlots) {
            uint32_t hi;
            std::memcpy(&hi, &c.f, 4);
            char n[kPatternNameLen] = {};
            for (int i = 0; i < 4; ++i) { n[i] = char(uint32_t(c.b) >> (8 * i)); n[4 + i] = char(hi >> (8 * i)); }
            if (n[0]) std::memcpy(s.pat_name[c.a], n, kPatternNameLen);
            else default_pattern_name(c.a, s.pat_name[c.a]);
        }
        break;
    case Cmd::SetPatternColour: if (c.a >= 0 && c.a < kPatternSlots) s.pat_col[c.a] = uint8_t(c.b & 15); break;
    case Cmd::SetTrackName:
        if (t >= 0 && t < kDemoTracks) track_name_of(c, s.renamed[t]);
        break;
    case Cmd::ChainAppend: if (s.chain_len < kChainLen && c.a >= 0 && c.a < kPatternSlots) s.chain[s.chain_len++] = uint8_t(c.a); break;
    case Cmd::ChainSet:   // the engine's: a = slot, b = pattern; param 1 inserts, the slot after the last appends
        if (c.a >= 0 && c.b >= 0 && c.b < kPatternSlots) {
            if (c.a >= s.chain_len) {
                if (s.chain_len < kChainLen) s.chain[s.chain_len++] = uint8_t(c.b);
            } else if (c.param == 1) {
                if (s.chain_len < kChainLen) {
                    for (int i = s.chain_len; i > c.a; --i) s.chain[i] = s.chain[i - 1];
                    s.chain[c.a] = uint8_t(c.b);
                    ++s.chain_len;
                    if (s.chain_pos >= c.a) ++s.chain_pos;
                }
            } else {
                s.chain[c.a] = uint8_t(c.b);
            }
        }
        break;
    // SQ4: speed and play mode of the track (b = 1: a is a turn, along kSpeedOrder / the modes).
    case Cmd::SetTrackSpeed:
        if (t >= 0) {
            int i = 0;
            while (i < kSpeeds - 1 && kSpeedOrder[i] != s.trk[t].speed) ++i;
            s.trk[t].speed = c.b ? kSpeedOrder[std::clamp(i + (c.a > 0 ? 1 : c.a < 0 ? -1 : 0), 0, kSpeeds - 1)]
                                 : uint8_t(std::clamp<int>(c.a, 0, kSpeeds - 1));
        }
        break;
    case Cmd::SetTrackBars:   // WM14: the shape only (the demo's steps stay as they are)
        if (t >= 0 && c.b == 0 && c.a >= 1 && c.a <= 16) {
            const int bars = c.a;
            const uint8_t sp = bars <= 4 ? (s.trk[t].speed == kSpeedX2 && bars <= 2 ? kSpeedX2 : kSpeedX1)
                                         : (bars <= 8 ? kSpeedHalf : kSpeedQuarter);
            s.trk[t].speed = sp;
            s.trk[t].len = uint8_t(bars * 16 * speed_per16(sp) / speed_div(sp));
        }
        break;
    case Cmd::SetPlayMode:
        if (t >= 0) s.trk[t].mode = uint8_t(c.b ? std::clamp(int(s.trk[t].mode) + (c.a > 0 ? 1 : c.a < 0 ? -1 : 0), 0, kPlayModes - 1)
                                                : std::clamp<int>(c.a, 0, kPlayModes - 1));
        break;
    case Cmd::ClickOut: s.click_out = uint8_t(std::clamp<int>(c.a, 0, kClickOuts - 1)); break;
    case Cmd::TempoGlide: s.tempo_glide = uint8_t(std::clamp<int>(c.a, 0, kTempoGlides - 1)); break;   // LV29
    case Cmd::SetSwingGrid:   // SQ11
        s.swing_grid = uint8_t(std::clamp<int>(c.b ? int(s.swing_grid) + c.a : int(c.a), 0, kSwingGrids - 1));
        break;
    case Cmd::SetTrackSwing:
        if (t >= 0 && t < kDemoTracks) {
            const int share = std::clamp<int>(c.b ? 100 - s.swing_off[t] + c.a : int(c.a), 0, 100);
            s.swing_off[t] = uint8_t(100 - share);
        }
        break;
    case Cmd::SetMotionRes: s.motion_res = uint8_t(std::clamp<int>(c.a, 0, kMotionRes - 1)); break;   // LV34
    case Cmd::ClearMotion:
        s.motion_cleared |= c.a < 0 ? ~0u : c.a >= kLanePerfFx ? 3u << kLanePerfFx : 1u << std::clamp<int>(c.a, 0, 31);
        break;
    case Cmd::ChainDelete:
        if (c.a >= 0 && c.a < s.chain_len) {
            for (int i = c.a; i + 1 < s.chain_len; ++i) s.chain[i] = s.chain[i + 1];
            --s.chain_len;
            if (s.chain_pos >= s.chain_len) s.chain_pos = s.chain_len - 1;
        }
        break;
    case Cmd::ChainClear: s.chain_len = 0; s.chain_pos = -1; break;
    case Cmd::ChainEnable:
        if (c.param == 1) break;   // the chain's END: the demo's chain always loops
        s.chain_on = c.a == 2 ? !s.chain_on : c.a != 0;
        break;
    case Cmd::KitSet: {   // KS3 (SQ10): as engine/song.cpp kit_command (the toast in its words)
        if (c.a < 0 || c.a >= kKitBanks) break;
        const int from = s.bank_kit[c.a] % kKits;
        const int k = std::clamp(c.param == 1 ? from + int(c.b) : int(c.b), 0, kKits - 1);
        if (k == from) break;
        bool used = false;
        for (int b = 0; b < kKitBanks; ++b) used |= s.bank_kit[b] == k;
        s.bank_kit[c.a] = uint8_t(k);
        int shared = 0;
        for (int b = 0; b < kKitBanks; ++b) shared += b != c.a && s.bank_kit[b] == k;
        if (!used) std::snprintf(s.toast, sizeof s.toast, "Bank %c: kit %d (new, a copy of kit %d)", 'A' + c.a, k + 1, from + 1);
        else if (shared) std::snprintf(s.toast, sizeof s.toast, "Bank %c: kit %d (shared with %d bank%s)", 'A' + c.a, k + 1, shared, shared == 1 ? "" : "s");
        else std::snprintf(s.toast, sizeof s.toast, "Bank %c: kit %d", 'A' + c.a, k + 1);
        ++s.toast_seq;
        s.dirty = 1;
        break;
    }
    case Cmd::SectionSet: case Cmd::SectionCapture: case Cmd::SectionClear: {   // KS3 (SQ7): engine/song.cpp section_command
        if (c.a < 0 || c.a >= s.chain_len) break;
        Section& sec = s.section[c.a];
        const int reps0 = song_view::repeats(sec);
        Section now = sec;   // the state now (what a turn from KEEP and a capture take)
        now.set = kSecAll; now.scene_a = 0; now.scene_b = 1; now.morph = uint8_t(std::lround(s.xf * 100.f));
        now.energy = s.pb.energy; now.transpose = s.pb.transpose; now.bpm = 124.f; now.mutes = 0;
        for (int ti = 0; ti < s.track_count; ++ti) if (s.trk[ti].mute) now.mutes |= bit64(ti);
        char text[16] = {};
        if (c.type == Cmd::SectionSet) {
            if (c.param < 0 || c.param >= kSectionFields) break;
            const SectionField f = SectionField(c.param);
            const song_view::FieldDef& d = song_view::field_def(f);
            int v = int(c.b);
            if (c.step == 1) {
                const int cur = song_view::field_value(sec, f);
                v = f != SectionField::Repeats && !song_view::field_set(sec, f) ? (c.b > 0 ? song_view::field_value(now, f) : d.lo - 1) : cur + int(c.b);
            }
            if (f == SectionField::Repeats) sec.repeats = uint8_t(std::clamp(v, 1, kSectionRepeats));
            else if (v < d.lo) sec.set = uint8_t(sec.set & ~d.bit);
            else {
                v = std::min(v, d.hi);
                sec.set = uint8_t(sec.set | d.bit);
                switch (f) {
                case SectionField::SceneA: sec.scene_a = uint8_t(v); break;
                case SectionField::SceneB: sec.scene_b = uint8_t(v); break;
                case SectionField::Morph: sec.morph = uint8_t(v); break;
                case SectionField::Energy: sec.energy = int8_t(v); break;
                case SectionField::Tempo: sec.bpm = float(v); break;
                case SectionField::Transpose: sec.transpose = int8_t(v); break;
                case SectionField::Mutes: sec.mutes = now.mutes; break;
                default: break;
                }
            }
            song_view::field_text(sec, f, text, sizeof text);
            std::snprintf(s.toast, sizeof s.toast, "Section %d %s %s", c.a + 1, song_view::field_name(f), text);
        } else if (c.type == Cmd::SectionCapture) {
            const uint8_t reps = sec.repeats;
            sec = now;
            sec.repeats = reps;
            std::snprintf(s.toast, sizeof s.toast, "Section %d: the state now", c.a + 1);
        } else {
            std::memset(&sec, 0, sizeof sec);
            sec.repeats = 1;
            sec.bpm = 124.f;
            std::snprintf(s.toast, sizeof s.toast, "Section %d: plain slot", c.a + 1);
        }
        // The slot playing: its plays still to come follow the new count (as the engine).
        if (c.a == s.chain_pos) s.rep_left = std::max(0, song_view::repeats(sec) - 1 - (reps0 - 1 - s.rep_left));
        ++s.toast_seq;
        s.dirty = 1;
        break;
    }
    case Cmd::ChainJump:
        if (c.a >= 0 && c.a < s.chain_len) {
            s.chain_next = c.a;
            if (c.b) { s.chain_pos = c.a; s.pattern = s.chain[c.a]; s.queued = 255; s.pat_start16 = std::max<int64_t>(0, s.s16); }
            else s.queued = s.chain[c.a];
        }
        break;
    case Cmd::ArpToggle: if (t >= 0) s.trk[t].arp = c.a == 2 ? !s.trk[t].arp : c.a != 0; break;
    case Cmd::SetStepField:
        if (t >= 0 && c.step < kTrackSteps) {
            Trk& k = s.trk[t];
            switch (StepField(c.param)) {
            case StepField::Cond: k.cond[c.step] = uint8_t(std::clamp<int>(c.a, 0, kTrigConds - 1)); break;
            case StepField::Micro: k.micro[c.step] = int8_t(std::clamp<int>(c.a, -23, 23)); break;
            case StepField::RetrigCount: k.rtrg[c.step] = uint8_t(std::clamp<int>(c.a, 0, 16)); break;
            case StepField::RetrigRate: k.rrate[c.step] = uint8_t(std::clamp<int>(c.a, 0, kRetrigRates - 1)); break;
            case StepField::Prob: k.prob[c.step] = uint8_t(std::clamp<int>(c.a, 0, 100)); break;
            default: break;
            }
        }
        break;
    case Cmd::Save:
        std::snprintf(s.toast, sizeof s.toast, "Saved to slot %d", c.a + 1);
        ++s.toast_seq;
        s.dirty = 0;
        break;
    // Quantized mute / solo: lands on the next bar line (mute_quantize 2); asking for the state the
    // track is already in cancels.
    case Cmd::QueueMute:
    case Cmd::QueueSolo:
        if (t >= 0) {
            uint64_t& pend = c.type == Cmd::QueueMute ? s.pend_mute : s.pend_solo;
            const bool cur = c.type == Cmd::QueueMute ? s.trk[t].mute : s.trk[t].solo;
            if (bool(c.a) == cur) pend &= ~(uint64_t(1) << t);
            else pend |= uint64_t(1) << t;
        }
        break;
    case Cmd::ClearStep:
        if (t >= 0 && c.step < kTrackSteps) { s.trk[t].trig[s.pattern] &= ~bit64(c.step); s.trk[t].lock_param[c.step][0] = s.trk[t].lock_param[c.step][1] = -1; }
        break;
    case Cmd::CopyStep:
        if (t >= 0 && c.step < kTrackSteps && c.a >= 0 && c.a < kTrackSteps && c.a != c.step) {
            Trk& k = s.trk[t];
            k.trig[s.pattern] = (k.trig[s.pattern] & ~bit64(c.a)) | ((k.trig[s.pattern] >> c.step & 1u) << c.a);
            for (int l = 0; l < kMaxLocks; ++l) { k.lock_param[c.a][l] = k.lock_param[c.step][l]; k.lock_value[c.a][l] = k.lock_value[c.step][l]; }
        }
        break;
    case Cmd::CopyTrack:
        if (t >= 0 && c.a >= 0 && c.a < s.track_count && c.a != t) {
            s.trk[c.a].trig[s.pattern] = s.trk[t].trig[s.pattern];
            s.trk[c.a].len = s.trk[t].len;
            s.trk[c.a].speed = s.trk[t].speed;
            s.trk[c.a].mode = s.trk[t].mode;
        }
        break;
    case Cmd::CopyPattern:
        if (c.a >= 0 && c.a < kPatternSlots && c.b >= 0 && c.b < kPatternSlots && c.a != c.b) {
            for (auto& k : s.trk) k.trig[c.b] = k.trig[c.a];
            if (s.used[c.a >> 6] >> (c.a & 63) & 1u) mark_used(s, c.b);
            else s.used[c.b >> 6] &= ~bit64(c.b);
            std::snprintf(s.toast, sizeof s.toast, "Pattern %c%d copied to %c%d", 'A' + c.a / 8, c.a % 8 + 1, 'A' + c.b / 8, c.b % 8 + 1);
            ++s.toast_seq;
        }
        break;
    case Cmd::ClearPattern:
        if (c.a >= 0 && c.a < kPatternSlots) {
            for (auto& k : s.trk) k.trig[c.a] = 0;
            s.used[c.a >> 6] &= ~bit64(c.a);
        }
        break;
    // Presets (13 §6), as engine/storage_presets.cpp does them, on the demo's POLYWERK list.
    case Cmd::PresetBrowse:
        if (t < 0) break;
        if (c.a == 1) {
            if (s.browsing && s.browse_track == t) break;
            s.browsing = 1;
            s.browse_track = uint8_t(t);
            s.browse_cursor = -1;
            s.before_cur = s.preset_cur[t];
            std::memcpy(s.before_name, s.preset_name[t], kPresetNameLen);
            std::memcpy(s.before_params, s.trk[t].params, sizeof s.before_params);
        } else if (c.a == 2) {   // LV27: jog push: the cursor's preset now; on the loaded one: keep
            if (!s.browsing || s.browse_track != t) break;
            const int cur = s.browse_cursor;
            s.browse_cursor = -1;
            if (cur >= 0 && cur != s.preset_cur[t]) preset_load(s, t, cur);
            else s.browsing = 0;
        } else if (s.browsing && s.browse_track == t) {
            s.browsing = 0;
            s.browse_cursor = -1;
            if (c.a < 0) {   // CANCEL: the sound as it was
                std::memcpy(s.preset_name[t], s.before_name, kPresetNameLen);
                std::memcpy(s.trk[t].params, s.before_params, sizeof s.before_params);
                s.preset_cur[t] = preset_find(s, s.preset_name[t]);
                std::snprintf(s.toast, sizeof s.toast, "Preset: back to %.17s", s.preset_name[t][0] ? s.preset_name[t] : "as it was");
                ++s.toast_seq;
            }
        }
        break;
    case Cmd::PresetLoad:
        if (t < 0 || s.trk[t].machine != kPolyWerk) break;
        if (uint32_t(c.b) != s.preset_gen) { std::snprintf(s.toast, sizeof s.toast, "List changed, try again"); ++s.toast_seq; break; }
        preset_load(s, t, c.a);
        break;
    case Cmd::PresetStep:
        if (t >= 0 && s.trk[t].machine == kPolyWerk) {
            const bool browse = s.browsing && s.browse_track == t;
            const int n = preset_count(s), dir = c.a < 0 ? -1 : 1;
            const int cur = browse && s.browse_cursor >= 0 ? s.browse_cursor : s.preset_cur[t];
            const int next = cur < 0 ? (dir > 0 ? 0 : n - 1) : (cur + dir + n) % n;
            if (c.step == 1 && browse && s.playing && !s.trk[t].mute) {
                // LV27, as the engine: the jog while the track is heard moves the cursor only.
                s.browse_cursor = next;
                char tx[96];
                std::snprintf(tx, sizeof tx, "%.17s  %d/%d  (push loads)", preset_entry_name(s, next), next + 1, n);
                std::snprintf(s.toast, sizeof s.toast, "%.47s", tx);
                ++s.toast_seq;
                break;
            }
            s.browse_cursor = -1;
            preset_load(s, t, next);
        }
        break;
    case Cmd::PresetName:
        if (c.a >= 0 && c.a <= 2) {
            if (c.a == 0) std::memset(s.staged, 0, sizeof s.staged);
            uint8_t bytes[8];
            std::memcpy(bytes, &c.b, 4);
            std::memcpy(bytes + 4, &c.f, 4);
            for (int i = 0; i < 8; ++i)
                if (c.a * 8 + i < kPresetNameLen - 1) s.staged[c.a * 8 + i] = char(bytes[i]);
            s.staged[kPresetNameLen - 1] = 0;
        }
        break;
    case Cmd::PresetSave:
        if (t >= 0 && s.trk[t].machine == kPolyWerk && s.nuser < kUserMax) {
            char nm[kPresetNameLen] = {};
            if (c.a == 0) std::memcpy(nm, s.staged, sizeof nm);
            else std::snprintf(nm, sizeof nm, "%.15s 2", s.preset_name[t][0] ? s.preset_name[t] : "USER");
            if (!nm[0] || (preset_find(s, nm) >= KERN_POLYWERK_PRESETS && c.b != 1)) break;
            const int cur = s.preset_cur[t];
            char cat[kPresetCatLen] = {};
            std::snprintf(cat, sizeof cat, "%.11s", cur >= 0 ? preset_entry_cat(s, cur) : "USER");
            Demo::State::UserPreset& u = s.user[s.nuser++];
            std::memcpy(u.name, nm, sizeof u.name);
            std::memcpy(u.cat, cat, sizeof u.cat);
            sort_user(s);
            std::memcpy(s.preset_name[t], nm, kPresetNameLen);   // the track takes the name
            std::memcpy(s.preset_params[t], s.trk[t].params, sizeof s.preset_params[t]);
            preset_relink(s);
            s.busy_until = s.prev_t + 0.4;
            std::snprintf(s.toast, sizeof s.toast, "Saved %.17s", nm);
            ++s.toast_seq;
        }
        break;
    case Cmd::PresetRename:
    case Cmd::PresetDelete:
        if (c.a >= KERN_POLYWERK_PRESETS && c.a < preset_count(s) && uint32_t(c.b) == s.preset_gen) {
            const int u = c.a - KERN_POLYWERK_PRESETS;
            char old[kPresetNameLen];
            std::memcpy(old, s.user[u].name, sizeof old);
            if (c.type == Cmd::PresetRename) {
                if (!s.staged[0]) break;
                std::memcpy(s.user[u].name, s.staged, kPresetNameLen);
                for (int k = 0; k < kDemoTracks; ++k)
                    if (!strcasecmp(s.preset_name[k], old)) std::memcpy(s.preset_name[k], s.staged, kPresetNameLen);
                std::snprintf(s.toast, sizeof s.toast, "Renamed to %.17s", s.staged);
            } else {
                for (int k = u; k + 1 < s.nuser; ++k) s.user[k] = s.user[k + 1];
                --s.nuser;
                std::snprintf(s.toast, sizeof s.toast, "%.17s moved to Trash", old);
            }
            ++s.toast_seq;
            sort_user(s);
            preset_relink(s);
            s.busy_until = s.prev_t + 0.4;
        }
        break;
    case Cmd::RestoreMaster: {   // D4: a MASTER (a = 0) or MASTER 2 (a = 1) parameter back to its saved value
        if (c.a == 0 && c.param >= 0 && c.param < 8) s.master[c.param] = s.saved_master[c.param];
        else if (c.a == 1 && c.param == 0) s.warmth = s.saved_warmth;
        else if (c.a == 1 && c.param >= 1 && c.param <= 3) (c.param == 1 ? s.pb.low : c.param == 2 ? s.pb.mid : s.pb.high) = 0.5f;   // flat
        else break;
        ++s.restore_seq;
        s.restore_kind = uint8_t(c.a == 0 ? 2 : 3);
        s.restore_track = 0;
        s.restore_param = uint8_t(c.param);
        break;
    }
    default: break;
    }
}

void Demo::apply_control(const ControlEvent& e) {
    State& s = *s_;
    const auto id = uint16_t(e.control);
    if (e.control == Control::ScreenTouch) return;   // UI35: input for the idle saver only
    const bool press = e.kind == EventKind::Press, release = e.kind == EventKind::Release;
    if (press) { s.last_control = id; ++s.press_seq; }   // SurfaceView v13: a press anywhere
    if (id >= uint16_t(Control::Qlink1) && id < uint16_t(Control::Qlink1) + 8) {
        const int k = id - uint16_t(Control::Qlink1);
        if (e.kind == EventKind::Touch) s.touched |= uint8_t(1u << k);
        if (e.kind == EventKind::Untouch) s.touched &= uint8_t(~(1u << k));
        if (e.kind == EventKind::Turn) {
            s.dirty = 1;
            const float d = float(e.value) * (s.shift ? 0.001f : 0.01f);
            if (s.mode == Mode::Mixer) {
                const int ti = s.track_bank * 8 + k;
                Trk& tr = s.trk[ti];
                if (s.mixer_page == 1) s.pan[ti] = std::clamp(s.pan[ti] + d, 0.f, 1.f);
                else if (s.mixer_page >= 2) s.send[s.mixer_page - 2][ti] = std::clamp(s.send[s.mixer_page - 2][ti] + d, 0.f, 1.f);
                else { tr.level = std::clamp(tr.level + d, 0.f, 1.f); tr.params[7] = tr.level; }
            } else if (s.mode == Mode::Master) {
                s.master[k] = std::clamp(s.master[k] + d, 0.f, 1.f);
            } else {
                const int p = s.bank * 8 + k;
                Trk& tr = s.trk[s.sel];
                if (s.held_step != 255) {
                    int slot = -1;
                    for (int l = 0; l < kMaxLocks; ++l) if (tr.lock_param[s.held_step][l] == p) slot = l;
                    for (int l = 0; l < kMaxLocks && slot < 0; ++l) if (tr.lock_param[s.held_step][l] < 0) {
                        slot = l; tr.lock_param[s.held_step][l] = int8_t(p); tr.lock_value[s.held_step][l] = tr.params[p];
                    }
                    if (slot >= 0) tr.lock_value[s.held_step][slot] = std::clamp(tr.lock_value[s.held_step][slot] + d, 0.f, 1.f);
                } else if (s.held_scene != 255) {
                    float& v = tr.scene[s.held_scene][p];
                    v = std::clamp((v < 0 ? tr.params[p] : v) + d, 0.f, 1.f);
                } else {
                    tr.params[p] = std::clamp(tr.params[p] + d, 0.f, 1.f);
                    if (p == 7) tr.level = tr.params[p];
                }
            }
            s.last_turn_t[k] = s.prev_t;
        }
        return;
    }
    if (id >= uint16_t(Control::TrackSel1) && id < uint16_t(Control::TrackSel1) + 8 && press) {
        s.sel = s.track_bank * 8 + id - uint16_t(Control::TrackSel1);
        return;
    }
    // Pads in STEP SEQ: the selected track's steps, as the control map does it (G1: press lights an
    // empty step, a short press on a lit one clears it on release, a hold is the lock target).
    // The screen's own step (Control::ScreenStep, value = step) behaves as the pad in any mode.
    // SQ3: the pads show the page LAUNCH 1 / 2 picked (steps 1-32 / 33-64).
    const bool screen_step = e.control == Control::ScreenStep && e.value >= 0 && e.value < kTrackSteps;
    if (s.mode == Mode::StepSeq && (e.control == launch(0) || e.control == launch(1))) {
        if (press) s.step_page = uint8_t(e.control == launch(1));
        return;
    }
    if ((is_pad(e.control) && s.mode == Mode::StepSeq && id < 32) || screen_step) {
        const int id = screen_step ? e.value : int(e.control) + 32 * s.step_page;
        Trk& tr = s.trk[s.sel];
        uint64_t& trig = tr.trig[s.pattern];
        if (press) {
            s.dirty = 1;
            s.pad_was_on = trig >> id & 1u;
            if (!s.pad_was_on) trig |= bit64(id);
            s.held_step = uint8_t(id);
            s.pad_t = s.prev_t;
        } else if (release && s.held_step == id) {
            if (s.pad_was_on && s.prev_t - s.pad_t < 0.5 && s.prev_t - s.last_turn_t[0] > 0.6) trig &= ~bit64(id);
            s.held_step = 255;
        }
        mark_used(s, s.pattern);
        return;
    }
    switch (e.control) {
    case Control::Shift: s.shift = uint8_t(press ? 1 : release ? 0 : s.shift); break;
    case Control::Play: if (press) apply_command(Command{s.shift ? Cmd::PlayFromTop : Cmd::Play, 0, 0, 0, 0, 0, 0}); break;
    case Control::Stop: if (press) apply_command(Command{Cmd::Stop, 0, 0, 0, 1, 0, 0}); break;
    case Control::Knobs:
        if (press && s.mode == Mode::Mixer) s.mixer_page = uint8_t((s.mixer_page + (s.shift ? 3 : 1)) % 4);
        else if (press) s.bank = uint8_t((s.bank + (s.shift ? 3 : 1)) % 4);
        break;
    // SQ3: in NAVIGATE LEFT / RIGHT walk the pads' bank of 16 patterns, in CLIP UP / DOWN the page of
    // 64; elsewhere LEFT / RIGHT the track bank.
    case Control::Left:
        if (press && s.mode == Mode::Navigate) s.pattern_bank = uint8_t(std::max(0, s.pattern_bank - 1));
        else if (press && s.track_bank > 0) --s.track_bank;
        break;
    case Control::Right:
        if (press && s.mode == Mode::Navigate) s.pattern_bank = uint8_t(std::min(kPatternSlots / 16 - 1, s.pattern_bank + 1));
        else if (press && (s.track_bank + 1) * 8 < s.track_count) ++s.track_bank;
        break;
    case Control::Up: if (press && s.mode == Mode::Clip) s.pattern_page = 0; break;
    case Control::Down: if (press && s.mode == Mode::Clip) s.pattern_page = 1; break;
    case Control::Edit: if (press) s.edit ^= 1; break;
    case Control::Undo: if (press) apply_command(Command{s.shift ? Cmd::Redo : Cmd::Undo, 0, 0, 0, 0, 0, 0}); break;
    case Control::StepSeq: if (press) { s.mode = Mode::StepSeq; s.edit = 0; } break;
    case Control::Matrix: if (press) { s.mode = Mode::Matrix; s.edit = 0; } break;
    case Control::Note:
        if (press && s.shift) { s.note_page ^= 1; s.click_page = 0; }   // SHIFT + NOTE: note settings, latched
        else if (press) { s.mode = Mode::Note; s.edit = 0; }
        break;
    case Control::TapTempo:
        if (press && s.shift) { s.click_page ^= 1; s.note_page = 0; }   // SHIFT + TAP TEMPO: the tempo page, latched
        break;
    case Control::Clip: if (press) { s.mode = Mode::Clip; s.edit = 0; } break;
    case Control::XyFx: if (press) { s.mode = Mode::XyFx; s.edit = 0; } break;
    case Control::Mixer: if (press) { s.mode = Mode::Mixer; s.edit = 0; } break;
    case Control::Master: if (press) { s.mode = Mode::Master; s.edit = 0; } break;
    case Control::Navigate: if (press) { s.mode = s.mode == Mode::Navigate ? Mode::StepSeq : Mode::Navigate; s.edit = 0; } break;
    case Control::Arp:
        if (press) { s.arp_held = 1; s.trk[s.sel].arp = !s.trk[s.sel].arp; }
        if (release) s.arp_held = 0;
        break;
    default:
        if (e.control == launch(3) || e.control == launch(4)) {
            const uint8_t sc = e.control == launch(3) ? 0 : 1;
            if (press) s.held_scene = sc;
            else if (release && s.held_scene == sc) s.held_scene = 255;
        } else if (e.control == launch(2)) {
            s.fill = uint8_t(press ? 1 : 0);
        }
        break;
    }
}

// ---- The PERFORM bank, the 8 scenes and the performance mixer (the STRATA port) ----------------
namespace {

void pb_toast(Demo::State& s, const char* text) {
    std::memcpy(s.toast, text, std::min(std::strlen(text) + 1, sizeof s.toast));
    s.toast[sizeof s.toast - 1] = 0;
    ++s.toast_seq;
}

// A ride (FX GLIDE), as core/perffx.cpp perf_ride_at: to 0 the old effect rides down; from 0 the
// new one is up at once and rides up; the same effect straight; two effects up: out, then in.
void pb_ride(PerfBankDemo& b, double now) {
    if (b.ride_t0 < 0) return;
    const double u = b.ride_len > 0 ? std::clamp((now - b.ride_t0) / b.ride_len, 0.0, 1.0) : 1.0;
    auto lerp = [](int a, int z, double k) { return uint8_t(std::lround(double(a) + double(z - a) * k)); };
    if (b.target_amount == 0) { b.fx = b.from_fx; b.amount = lerp(b.from_amount, 0, u); }
    else if (b.from_amount == 0 || b.from_fx == 0) { b.fx = b.target_fx; b.amount = lerp(0, b.target_amount, u); }
    else if (b.from_fx == b.target_fx) { b.fx = b.target_fx; b.amount = lerp(b.from_amount, b.target_amount, u); }
    else if (u < 0.5) { b.fx = b.from_fx; b.amount = lerp(b.from_amount, 0, u * 2); }
    else { b.fx = b.target_fx; b.amount = lerp(0, b.target_amount, u * 2 - 1); }
    if (u >= 1.0) {
        b.ride_t0 = -1;
        b.fx = b.target_amount ? b.target_fx : 0;
        b.amount = b.target_amount;
    }
}

// A macro learning catches a parameter turned (engine/perform_bank.cpp learn_touch): once each, four
// at most; track as macro_track (0xFE MASTER, 0xFD MASTER 2).
void pb_catch(PerfBankDemo& b, int track, int param) {
    if (b.learn < 0 || b.learn_count >= kMacroTargets) return;
    for (int i = 0; i < b.learn_count; ++i)
        if (b.learn_track[i] == track && b.learn_param[i] == param) return;
    b.learn_track[b.learn_count] = uint8_t(track);
    b.learn_param[b.learn_count] = uint8_t(param);
    ++b.learn_count;
}

// The engine's side of the commands (engine/perform_bank.cpp, engine/perfmix.hpp). True when the
// command was one of them.
bool pb_command(Demo::State& s, const Command& c) {
    PerfBankDemo& b = s.pb;
    const double beat = 60.0 / double(s.bpm);
    switch (c.type) {
    case Cmd::MacroSet:
        if (c.a >= 0 && c.a < kMacros) b.macro_pos[c.a] = std::clamp(c.b == 1 ? b.macro_pos[c.a] + c.f : c.f, 0.f, 1.f);
        if (c.a >= 0 && c.a < kMacros) b.perform_macro = uint8_t(c.a);
        return true;
    case Cmd::MacroLearn:
        if (c.a == 1 && c.b >= 0 && c.b < kMacros) {
            b.learn = int8_t(c.b);
            b.learn_count = 0;
            char t[96];
            std::snprintf(t, sizeof t, "Macro %d: turn up to 4 knobs, then SHIFT + KNOBS", c.b + 1);
            pb_toast(s, t);
        } else if (b.learn >= 0) {
            const int k = b.learn;
            char t[96];
            if (c.a == 0 && b.learn_count) {   // what it caught (the script's: BASS CUTOFF, RESO)
                for (int i = 0; i < kMacroTargets; ++i) {
                    b.macro_track[k][i] = i < b.learn_count ? b.learn_track[i] : 0xFF;
                    b.macro_param[k][i] = b.learn_param[i];
                }
                b.macro_count[k] = b.learn_count;
                std::snprintf(t, sizeof t, "Macro %d: %d target%s", k + 1, b.learn_count, b.learn_count == 1 ? "" : "s");
            } else {
                std::snprintf(t, sizeof t, c.a == 0 ? "Macro %d unchanged" : "Macro %d learn cancelled", k + 1);
            }
            pb_toast(s, t);
            b.learn = -1;
            b.learn_count = 0;
        }
        return true;
    case Cmd::MacroClear:
        if (c.a >= 0 && c.a < kMacros) {
            b.macro_count[c.a] = 0;
            for (auto& x : b.macro_track[c.a]) x = 0xFF;
            char t[64];
            std::snprintf(t, sizeof t, "Macro %d cleared", c.a + 1);
            pb_toast(s, t);
        }
        return true;
    case Cmd::ScenePick: {
        if (c.a < 0 || c.a > 1 || c.b < 0 || c.b >= kSceneSlots) return true;
        const int side = c.a;
        if (b.scene_ab[side] == c.b) { if (b.pick_side == side) b.pick_side = b.pick_slot = -1; return true; }
        const bool heard = side == 0 ? s.xf < 1.f : s.xf > 0.f;
        if (c.param == 1 || !s.playing || !heard) {
            if (b.scene_ab[1 - side] == c.b) b.scene_ab[1 - side] = b.scene_ab[side];
            b.scene_ab[side] = uint8_t(c.b);
            if (b.pick_side == side) b.pick_side = b.pick_slot = -1;
            char t[64];
            std::snprintf(t, sizeof t, "Scene %c: %d%s", 'A' + side, c.b + 1, b.scene_used >> c.b & 1u ? "" : " (empty)");
            pb_toast(s, t);
        } else {
            b.pick_side = int8_t(side);
            b.pick_slot = int8_t(c.b);
        }
        return true;
    }
    case Cmd::PerfFx: {
        if (c.a < 0 || c.a >= 16 || c.a == 13) return true;
        const uint8_t amt = uint8_t(std::clamp<int>(c.b, 0, 127));
        b.from_fx = b.fx;
        b.from_amount = b.amount;
        b.target_fx = uint8_t(c.a);
        b.target_amount = amt;
        static const double kBeats[4] = {0, 0.25, 1, 4};
        double len = c.param == 1 ? kBeats[b.glide & 3] * beat : 0;
        if (amt == 0) len = std::min(len, 0.25 * beat);   // a let-go: at most a 1/16
        b.ride_t0 = s.prev_t;
        b.ride_len = len;
        pb_ride(b, s.prev_t);
        return true;
    }
    case Cmd::PerfLooper:
        if (c.a == 1 && (c.b == 1 || c.b == 2 || c.b == 4 || c.b == 8)) { b.loop_state = 1; b.loop_bars = uint8_t(c.b); }
        else if (c.a == 2) { b.loop_state = 0; b.loop_bars = 0; }
        else if (c.a == 0) b.loop_mix = uint8_t(std::clamp<int>(c.b, 0, 127));
        else if (c.a == 3) b.loop_mix = uint8_t(std::clamp<int>(int(b.loop_mix) + int(std::lround(c.f * 127.f)), 0, 127));
        return true;
    case Cmd::KillEq:
        if (c.b == 0) b.kills = uint8_t(b.kills & ~c.a);
        else if (c.b == 1) b.kills = uint8_t(b.kills | c.a);
        else b.kills = uint8_t(b.kills ^ c.a);
        b.kills &= 7;
        return true;
    case Cmd::PerfGlide: b.glide = uint8_t(std::clamp<int>(c.a, 0, 3)); return true;
    case Cmd::Energy: {
        int e = b.energy;
        if (c.a == 0) e = c.b;
        else if (c.a == 1) { const int to = e + 2 * c.b; e = (e > 0 && to < 0) || (e < 0 && to > 0) ? 0 : to; }
        else e = 0;
        b.energy = int8_t(std::clamp(e, -64, 64));
        return true;
    }
    case Cmd::Transpose:
        b.transpose = int8_t(std::clamp(c.a == 0 ? c.b : c.a == 1 ? b.transpose + c.b : 0, -12, 12));
        return true;
    case Cmd::Master2Nudge:
        if (c.param >= 0 && c.param < 4) pb_catch(b, 0xFD, c.param);
        if (c.param >= 1 && c.param <= 3) {
            float* v[3] = {&b.low, &b.mid, &b.high};
            *v[c.param - 1] = std::clamp(*v[c.param - 1] + c.f, 0.f, 1.f);
            return true;
        }
        return false;
    case Cmd::NudgeParam:   // learning: a turned parameter is a target (the screen's drags too)
        if (c.param >= 0 && c.param < kTrackParams) pb_catch(b, c.track, c.param);
        return false;
    default: return false;
    }
}

// At a sixteenth `k` (from the transport's start): what waits for the bar line.
void pb_step(Demo::State& s, int64_t k) {
    PerfBankDemo& b = s.pb;
    if (k % 16 != 0) return;
    if (b.pick_side >= 0) {
        b.scene_ab[b.pick_side] = uint8_t(b.pick_slot);
        char t[64];
        std::snprintf(t, sizeof t, "Scene %c: %d", 'A' + b.pick_side, b.pick_slot + 1);
        pb_toast(s, t);
        b.pick_side = b.pick_slot = -1;
    }
    if (b.loop_state == 1) { b.loop_state = 2; b.loop_start16 = k; }
    else if (b.loop_state == 2 && k >= b.loop_start16 + 16 * int64_t(b.loop_bars)) { b.loop_state = 3; b.loop_start16 = k; }
}

// The block, 126-140 s (DESIGN.md Tools). PERFORM: the PERFORM bank on the knobs (KNOBS held +
// Q8), ECHO RISER latched riding in, macro 3 turned, macro 4 learning BASS CUTOFF and RESO (SHIFT +
// KNOBS; the knobs leave the bank), the bank brought back while it learns, scene 5 picked for B
// waiting for the line; the learn ends. MASTER (MIXER's MASTER view): MASTER 2 on the knobs, LOW
// killed (latched) and HIGH held, a 1-bar loop armed, recorded and playing, ENERGY up, TRANSPOSE
// down, FX GLIDE to 1 BAR and GATE pressed: ECHO rides out, GATE in.
void pb_script(Demo::State& s, double a, double b0) {
    PerfBankDemo& b = s.pb;
    auto at = [&](double te) { return a < te && te <= b0; };
    auto press = [&](Control c) { s.last_control = uint16_t(c); ++s.press_seq; };
    auto cmd = [&](Cmd t, int param, int ca, int cb, float f = 0) {
        Command c{};
        c.type = t;
        c.param = int16_t(param);
        c.a = int16_t(ca);
        c.b = cb;
        c.f = f;
        pb_command(s, c);
    };
    auto touch = [&](double t0, double t1, int k) {
        if (at(t0)) s.touched |= uint8_t(1u << k);
        if (at(t1)) s.touched &= uint8_t(~(1u << k));
    };
    if (at(0.0001)) b.reset();
    if (at(126.0)) {
        s.mode = Mode::StepSeq; s.edit = 0; s.bank = 1; s.sel = 6; s.xf = 0.35f; s.peek = -1;
        b.perform = 1; b.perform_macro = 0;
        press(Control::Knobs);
    }
    if (at(126.3)) cmd(Cmd::PerfFx, 1, 4, 127);                 // ECHO RISER latched (SHIFT + pad), rides in
    touch(126.8, 128.0, 2);                                     // Q3: macro 3 turned
    if (at(126.8)) b.perform_macro = 2;
    touch(128.15, 128.3, 3);                                    // Q4 touched: macro 4 is the one SHIFT + KNOBS learns
    if (at(128.2)) b.perform_macro = 3;
    if (at(128.4)) { press(Control::Knobs); cmd(Cmd::MacroLearn, 0, 1, 3); b.perform = 0; }   // SHIFT + KNOBS
    touch(128.8, 129.6, 0);                                     // Q1 CUTOFF turned: target 1
    if (at(128.9)) pb_catch(b, 6, 8);                            // BASS CUTOFF caught (1/4)
    touch(129.9, 130.6, 1);                                     // Q2 RESO turned: target 2
    if (at(130.0)) pb_catch(b, 6, 9);                            // BASS RESO (2/4)
    if (at(130.8)) { s.knobs_held = 1; b.perform = 1; press(Control::Knobs); }   // KNOBS held + Q8: the bank again
    if (at(131.0)) s.knobs_held = 0;
    if (at(131.5)) s.held_scene = 1;                            // scene B held ...
    if (at(131.7)) cmd(Cmd::ScenePick, 0, 1, 4);               // ... + pad 5: scene 5 for B, at the line (133.52)
    if (at(131.9)) s.held_scene = 255;
    if (at(133.8)) { press(Control::Knobs); cmd(Cmd::MacroLearn, 0, 0, 0); }   // SHIFT + KNOBS: done, 2 targets
    if (at(134.2)) { s.mode = Mode::Master; b.perform = 0; }
    if (at(134.4)) { b.master_bank = 1; press(Control::Knobs); }   // KNOBS: MASTER 2
    if (at(134.6)) cmd(Cmd::KillEq, 0, 1, 1);                  // SHIFT + pad 1: LOW latched
    if (at(134.8)) cmd(Cmd::PerfLooper, 0, 1, 1);              // pad 5: a 1-bar loop, armed for 135.45
    if (at(135.0)) cmd(Cmd::KillEq, 0, 4, 1);                  // pad 3 held: HIGH
    touch(136.4, 137.3, 6);                                     // Q7: ENERGY up
    for (int i = 0; i < 12; ++i) if (at(136.5 + 0.06 * i)) cmd(Cmd::Energy, 0, 1, 1);
    touch(137.3, 137.8, 7);                                     // Q8: TRANSPOSE down
    if (at(137.4) || at(137.6)) cmd(Cmd::Transpose, 0, 1, -1);
    touch(137.9, 138.1, 5);                                     // Q6: FX GLIDE to 1 BAR
    if (at(138.0)) cmd(Cmd::PerfGlide, 0, 3, 0);
    if (at(138.2)) cmd(Cmd::PerfFx, 1, 14, 127);               // pad: GATE, riding over the bar
    touch(138.5, 139.4, 0);                                     // LV34: Q1 WARMTH turned in a REC pass (live_rows)
    if (at(139.7)) cmd(Cmd::KillEq, 0, 4, 0);                  // HIGH let go
}

// Every frame: rides, the macro being turned, the loop's position, the turn timers.
void pb_frame(Demo::State& s, double t, double lt) {
    PerfBankDemo& b = s.pb;
    pb_ride(b, t);
    if (lt >= 126.8 && lt < 128.0) {   // macro 3, 25 % -> 70 %
        const double k = (lt - 126.8) / 1.2;
        b.macro_pos[2] = float(0.25 + 0.45 * (0.5 - 0.5 * std::cos(kPi * k)));
        s.last_turn_t[2] = t;
    }
    if ((lt >= 128.8 && lt < 129.6) || (lt >= 129.9 && lt < 130.6)) {   // learning: CUTOFF, RESO move
        const int k = lt < 129.7 ? 0 : 1;
        const double u = lt < 129.7 ? (lt - 128.8) / 0.8 : (lt - 129.9) / 0.7;
        s.trk[6].params[8 + k] = float(0.35 + 0.3 * std::sin(u * kPi));
        s.last_turn_t[k] = t;
    }
    if (lt >= 136.4 && lt < 138.1) for (int k = 5; k < 8; ++k) if (s.touched >> k & 1u) s.last_turn_t[k] = t;
}

// The views' fields.
void pb_publish(const Demo::State& s, EngineView& ev, double t) {
    const PerfBankDemo& b = s.pb;
    ev.scene_ab[0] = b.scene_ab[0];
    ev.scene_ab[1] = b.scene_ab[1];
    ev.scene_slots_used = b.scene_used;
    ev.scene_used = uint8_t((b.scene_used >> b.scene_ab[0] & 1u) | (b.scene_used >> b.scene_ab[1] & 1u) << 1);
    ev.scene_pick_side = b.pick_side;
    ev.scene_pick_slot = b.pick_slot;
    ev.macro_learn = b.learn;
    ev.macro_learn_count = b.learn_count;
    for (int i = 0; i < kMacroTargets; ++i) {   // v21: what the learn caught
        ev.learn_track[i] = i < b.learn_count ? b.learn_track[i] : 0;
        ev.learn_param[i] = i < b.learn_count ? b.learn_param[i] : 0;
    }
    for (int k = 0; k < kMacros; ++k) {
        ev.macro_pos[k] = b.macro_pos[k];
        ev.macro_count[k] = b.macro_count[k];
        for (int i = 0; i < kMacroTargets; ++i) {
            ev.macro_track[k][i] = b.macro_track[k][i];
            ev.macro_param[k][i] = b.macro_param[k][i];
        }
    }
    ev.perf_fx = b.fx;
    ev.perf_amount = b.amount;
    ev.perf_target_fx = b.ride_t0 >= 0 ? b.target_fx : b.fx;
    ev.perf_target_amount = b.ride_t0 >= 0 ? b.target_amount : b.amount;
    ev.perf_glide = b.glide;
    ev.kills = b.kills;
    ev.looper_state = b.loop_state;
    ev.looper_bars = b.loop_state ? b.loop_bars : 0;
    ev.looper_mix = b.loop_mix;
    if ((b.loop_state == 3 || b.loop_state == 2) && s.playing && b.loop_bars) {   // playing, or through the take (v21)
        const double pos16 = (t - s.t_start) * double(s.bpm) / 15.0 - double(b.loop_start16);
        const double len = 16.0 * b.loop_bars;
        ev.looper_pos = float(b.loop_state == 2 ? std::clamp(pos16 / len, 0.0, 1.0) : std::fmod(std::max(0.0, pos16), len) / len);
    }
    // v21: how far a glide has come (1 when none).
    ev.perf_glide_pos = b.ride_t0 >= 0 && b.ride_len > 0 ? float(std::clamp((t - b.ride_t0) / b.ride_len, 0.0, 1.0)) : 1.f;
    ev.energy = b.energy;
    ev.transpose = b.transpose;
    // MASTER 2 (v11 WARMTH; the port's LOW, MID, HIGH): the kill EQ's band gains, 0.5 flat.
    static const char* const kBand[3] = {"LOW", "MID", "HIGH"};
    const float g3[3] = {b.low, b.mid, b.high};
    for (int i = 0; i < 3; ++i) {
        ParamView& pv = ev.master2[1 + i];
        std::snprintf(pv.name, sizeof pv.name, "%s", kBand[i]);
        pv.value = pv.base = g3[i];
        pv.bipolar = 1;
        const float g = g3[i] < 0.5f ? 2.f * g3[i] : 1.f + 2.f * (g3[i] - 0.5f);
        if (g <= 0.f) std::snprintf(pv.text, sizeof pv.text, "KILL");
        else if (std::fabs(20.f * std::log10(g)) < 0.05f) std::snprintf(pv.text, sizeof pv.text, "0 dB");
        else std::snprintf(pv.text, sizeof pv.text, "%+.1f dB", double(20.f * std::log10(g)));
    }
}
void pb_surface(const Demo::State& s, SurfaceView& sv) {
    if (s.pb.perform && !s.rec_page) sv.knob_page = 9;
    sv.perform_macro = s.pb.perform_macro;
    if (sv.peek == Mode::Master) sv.master_bank = s.pb.master_bank;
}

}  // namespace

// ---- mbrowse: the machine change, SAMPLER and MIDI presets, the card's samples (block at 140-160 s) ---
namespace {

void mb_toast(Demo::State& s, const char* text) {
    std::snprintf(s.toast, sizeof s.toast, "%.47s", text);
    ++s.toast_seq;
}
// A machine from its defaults (core/params.cpp), as track_set_machine; a browse on the track ends.
void mb_set_machine(Demo::State& s, int t, int m) {
    if (t < 0 || t >= s.track_count || m < 0 || m >= kMachineCount || m == s.trk[t].machine) return;
    s.trk[t].machine = uint8_t(m);
    {   // v33: the machine to the front of RECENT
        uint8_t* r = s.mb.recent;
        int at = 15;
        for (int i = 0; i < 16; ++i) if (r[i] == m) { at = i; break; }
        std::memmove(r + 1, r, size_t(at));
        r[0] = uint8_t(m);
    }
    if (m >= kMbSampler)   // the demo's own tables stop at SUBWERK: the engine's defaults, no scene values
        for (int p = 0; p < kTrackParams; ++p) {
            s.trk[t].params[p] = param_def(MachineId(m), p).def;
            s.trk[t].scene[0][p] = s.trk[t].scene[1][p] = -1.f;
        }
    s.preset_name[t][0] = 0;
    s.preset_cur[t] = -1;
    s.mb.pcur[t] = -1;
    if (s.browsing && s.browse_track == t) { s.browsing = 0; s.browse_cursor = -1; }
    s.dirty = 1;
    ++s.undo;
}
void mb_preset_load(Demo::State& s, int t, int i) {
    const MbPreset* L = nullptr;
    const int n = mb_presets(s.trk[t].machine, &L);
    if (i < 0 || i >= n) return;
    s.mb.pcur[t] = i;
    std::snprintf(s.preset_name[t], kPresetNameLen, "%s", L[i].name);
    ++s.preset_seq;
    char tx[64];
    std::snprintf(tx, sizeof tx, "%s  %d/%d  %s", L[i].name, i + 1, n, L[i].cat);
    mb_toast(s, tx);
}
// The engine's samples commands and the machine change; the presets of SAMPLER and MIDI. True when
// the command was this block's.
bool mb_command(Demo::State& s, const Command& c) {
    MbDemo& b = s.mb;
    const int t = c.track < s.track_count ? c.track : -1;
    switch (c.type) {
    case Cmd::SetMachine: mb_set_machine(s, t, c.a); return true;
    case Cmd::FavMachine:   // v33: a star on a machine
        if (c.a >= 0 && c.a < 64) {
            b.fav ^= 1ull << c.a;
            char tx[48];
            std::snprintf(tx, sizeof tx, "%s %s", c.a < kMachineCount ? machine_desc(MachineId(c.a)).name : "?", b.fav >> c.a & 1u ? "starred: FAV" : "unstarred");
            mb_toast(s, tx);
        }
        return true;
    case Cmd::FavPreset:    // v33: a star on a POLYWERK preset (the demo's other lists have none)
        if (t >= 0 && s.trk[t].machine == kPolyWerk && c.a >= 0 && c.a < std::min(preset_count(s), 256)) {
            b.fav_pw[c.a >> 6] ^= 1ull << (c.a & 63);
            mb_toast(s, b.fav_pw[c.a >> 6] >> (c.a & 63) & 1u ? "Preset starred: FAV" : "Preset unstarred");
        }
        return true;
    case Cmd::PresetLoad:
    case Cmd::PresetStep: {
        const MbPreset* L = nullptr;
        if (t < 0 || !mb_presets(s.trk[t].machine, &L)) return false;
        const int n = mb_presets(s.trk[t].machine, &L);
        if (c.type == Cmd::PresetLoad) mb_preset_load(s, t, c.a);
        else mb_preset_load(s, t, b.pcur[t] < 0 ? 0 : (b.pcur[t] + (c.a < 0 ? -1 : 1) + n) % n);
        return true;
    }
    case Cmd::SampleBrowse: {
        char next[kSampleDirLen + kSampleEntryLen + 2];
        std::snprintf(next, sizeof next, "%s", b.dir);
        if (c.a == 1) {
            SampleEntry e[kSampleListMax];
            bool more = false;
            const int n = mb_entries(b.dir, e, &more);
            if (uint32_t(c.b) != b.gen || c.param < 0 || c.param >= n || !(e[c.param].flags & kSampleEntryDir)) return true;
            std::snprintf(next, sizeof next, "%s%s%s", b.dir, b.dir[0] ? "/" : "", e[c.param].name);
        } else if (c.a == 2) {
            char* slash = std::strrchr(next, '/');
            if (slash) *slash = 0;
            else next[0] = 0;
        } else if (c.a == 3) {
            next[0] = 0;
        }
        if (!mb_dir(next)) next[0] = 0;
        std::snprintf(b.dir, sizeof b.dir, "%.*s", int(sizeof b.dir) - 1, next);
        if (b.gen == 0) b.read_until = s.prev_t + 0.5;   // the first read takes a moment
        else ++b.gen;
        return true;
    }
    case Cmd::SampleAssign: {
        if (t < 0) return true;
        if (s.trk[t].machine != kMbSampler) { char tx[48]; std::snprintf(tx, sizeof tx, "%s is no SAMPLER", s.trk[t].name); mb_toast(s, tx); return true; }
        if (b.busy_until > s.prev_t) { mb_toast(s, "Still loading samples"); return true; }
        SampleEntry e[kSampleListMax];
        bool more = false;
        const int n = mb_entries(b.dir, e, &more);
        if (uint32_t(c.b) != b.gen || c.param < 0 || c.param >= n) { mb_toast(s, "List changed, try again"); return true; }
        b.pending.track = t;
        b.pending.zone = (e[c.param].flags & kSampleEntryDir) ? -1 : c.a;
        b.pending.dir = (e[c.param].flags & kSampleEntryDir) != 0;
        std::snprintf(b.pending.path, sizeof b.pending.path, "%s%s%s", b.dir, b.dir[0] ? "/" : "", e[c.param].name);
        b.busy_until = s.prev_t + 0.4;
        return true;
    }
    case Cmd::SampleAudition: {   // once at its own pitch; again or another: from the start; a = 0 stops
        if (c.a == 0) { b.aud_entry = -1; return true; }
        SampleEntry e[kSampleListMax];
        bool more = false;
        const int n = mb_entries(b.dir, e, &more);
        if (uint32_t(c.b) != b.gen || c.param < 0 || c.param >= n) { mb_toast(s, "List changed, try again"); return true; }
        if (e[c.param].flags & kSampleEntryDir) return true;   // a folder: nothing to hear
        const char* nm = e[c.param].name;
        const double len = std::strstr(nm, "LOOP") ? 8.0 : std::strstr(nm, "BREAK") ? 4.0 : 1.2;   // the file's length
        b.aud_entry = c.param;
        b.aud_loaded = s.prev_t + 0.25;
        b.aud_end = b.aud_loaded + len;
        return true;
    }
    case Cmd::SampleClear:
        if (t >= 0 && b.zones[t].n) {
            b.zones[t].n = 0;
            char tx[48];
            std::snprintf(tx, sizeof tx, "%s: no samples", s.trk[t].name);
            mb_toast(s, tx);
            s.dirty = 1;
        }
        return true;
    default: return false;
    }
}
// The first read and an assign landing (as the storage thread answers).
void mb_tick(Demo::State& s, double t) {
    MbDemo& b = s.mb;
    if (b.gen == 0 && b.read_until > 0 && t >= b.read_until) { b.gen = 1; b.read_until = -1; }
    if (b.aud_entry >= 0 && t >= b.aud_end) b.aud_entry = -1;   // the audition played out
    if (b.pending.track < 0 || t < b.busy_until) return;
    MbTrackZones& tz = b.zones[b.pending.track];
    const char* base = std::strrchr(b.pending.path, '/');
    base = base ? base + 1 : b.pending.path;
    char tx[64];
    if (b.pending.dir) {
        mb_zones_from(b.pending.path, tz);
        std::snprintf(tx, sizeof tx, "%.24s: %d zones", base, tz.n);
    } else {
        const int z = b.pending.zone;
        if (z < 0 || z >= tz.n) {   // the track's zones (a = -1), or one more zone over all keys
            if (z < 0) tz.n = 0;
            MbZone& nz = tz.z[std::min(tz.n, kSampleViewZones - 1)];
            nz = MbZone{};
            nz.root = 255;
            nz.klo = 0; nz.khi = 127; nz.vlo = 1; nz.vhi = 127;
            std::snprintf(nz.name, sizeof nz.name, "%.*s", int(sizeof nz.name) - 1, base);
            nz.loaded = 1;
            tz.n = std::min(tz.n + 1, kSampleViewZones);
        } else {                    // into zone z: its keys and velocities kept
            std::snprintf(tz.z[z].name, sizeof tz.z[z].name, "%.*s", int(sizeof tz.z[z].name) - 1, base);
            tz.z[z].loaded = 1;
            tz.z[z].root = 255;
        }
        std::snprintf(tx, sizeof tx, "%s: %.24s", s.trk[b.pending.track].name, base);
    }
    mb_toast(s, tx);
    s.dirty = 1;
    b.pending = MbDemo::Pending{};
    b.busy_until = -1;
}
// EngineView v25's samples, and SAMPLER's and MIDI's preset lists (the demo's list is POLYWERK's).
void mb_publish(const Demo::State& s, EngineView& ev, double t) {
    const MbDemo& b = s.mb;
    std::snprintf(ev.sample_dir, sizeof ev.sample_dir, "%s", b.dir);
    ev.sample_gen = b.gen;
    ev.sample_busy = t < b.busy_until ? 1 : 0;
    ev.sample_audition = uint8_t(b.aud_entry < 0 ? 0 : t < b.aud_loaded ? 1 : 2);
    ev.sample_audition_entry = int16_t(b.aud_entry);
    if (b.gen) {
        bool more = false;
        ev.sample_count = uint16_t(mb_entries(b.dir, ev.sample, &more));
        ev.sample_more = more ? 1 : 0;
    }
    const int st = s.sel;
    ev.sample_track = uint8_t(st);
    if (machine_has(MachineId(s.trk[st].machine), kMachSampleMap)) {   // SAMPLER, LOOP, GRAIN (machines2)
        const MbTrackZones& tz = b.zones[st];
        ev.sample_nzones = uint8_t(tz.n);
        for (int z = 0; z < tz.n; ++z) {
            std::snprintf(ev.sample_zone_name[z], kSampleEntryLen, "%s", tz.z[z].name);
            ev.sample_zone_root[z] = tz.z[z].root;
            ev.sample_zone_key_lo[z] = tz.z[z].klo;
            ev.sample_zone_key_hi[z] = tz.z[z].khi;
            ev.sample_zone_vel_lo[z] = tz.z[z].vlo;
            ev.sample_zone_vel_hi[z] = tz.z[z].vhi;
            ev.sample_zone_loaded[z] = tz.z[z].loaded;
        }
        // SLICE mode: zone 1's slices (a break's onsets are found; else the SLICES grid).
        const float mode = s.trk[st].params[2];
        if (s.trk[st].machine == kMbSampler && tz.n && tz.z[0].loaded && param_index(param_def(MachineId::Sampler, 2), mode) == 1) {
            bool brk = false;   // a break: its onsets are found
            for (const char* q = tz.z[0].name; *q && !brk; ++q) brk = !std::strncmp(q, "BREAK", 5);
            ev.sample_cues_found = brk ? 1 : 0;
            ev.sample_slices = uint16_t(brk ? 13 : 16);
        }
    }
    const MbPreset* L = nullptr;
    const int n = mb_presets(s.trk[st].machine, &L);
    if (!n || ev.preset_machine == 255) return;
    ev.preset_count = uint16_t(n);
    ev.preset_factory = uint16_t(n);
    ev.preset_ncat = 0;
    for (int i = 0; i < n; ++i) {
        PresetEntry& e = ev.preset[i];
        std::snprintf(e.name, sizeof e.name, "%s", L[i].name);
        int ci = 0;
        while (ci < ev.preset_ncat && std::strcmp(ev.preset_cat[ci], L[i].cat) != 0) ++ci;
        if (ci == ev.preset_ncat && ci < kPresetCategoriesMax) std::snprintf(ev.preset_cat[ev.preset_ncat++], kPresetCatLen, "%s", L[i].cat);
        e.category = uint8_t(std::min(ci, kPresetCategoriesMax - 1));
        e.flags = 0;
    }
    ev.preset_current = int16_t(b.pcur[st]);
    ev.preset_cursor = ev.preset_current;
    ev.preset_quiet = 0;
}
// v33: RECENT, the stars, the pools (the demo's never fill); POLYWERK's starred presets in its list.
void mb_publish_lists(const Demo::State& s, EngineView& ev) {
    const MbDemo& b = s.mb;
    std::memcpy(ev.machine_recent, b.recent, sizeof ev.machine_recent);
    ev.machine_fav = b.fav;
    ev.machine_fav_presets = (b.fav_pw[0] | b.fav_pw[1] | b.fav_pw[2] | b.fav_pw[3]) ? 1ull << int(MachineId::PolyWerk) : 0;
    ev.machine_full = 0;
    if (ev.preset_machine == uint8_t(MachineId::PolyWerk))
        for (int i = 0; i < std::min<int>(ev.preset_count, 256); ++i)
            if (b.fav_pw[i >> 6] >> (i & 63) & 1u) ev.preset[i].flags |= kPresetEntryFav;
}
// The selected track's parameters on a machine past the demo's own tables: the engine's names and
// texts (core/params.cpp param_def, param_text).
bool mb_param(const Demo::State& s, int p, float v, ParamView& pv) {
    const int m = s.trk[s.sel].machine;
    if (m < kMbSampler) return false;
    const ParamDef& d = param_def(MachineId(m), p);
    std::snprintf(pv.name, sizeof pv.name, "%s", d.name ? d.name : "");
    pv.bipolar = d.bipolar;
    param_text(MachineId(m), p, v, pv.text, int(sizeof pv.text));
    return true;
}
float mb_index(int m, int p, int index) { return param_value_of_index(param_def(MachineId(m), p), index); }

// The block's script (140-160 s); the loop's start puts the tracks back.
template <class Cmdf>
void mb_script(Demo::State& s, double a, double b0, Cmdf&& cmd) {
    auto at = [&](double te) { return a < te && te <= b0; };
    auto send = [&](Cmd type, int track, int param, int aa, int bb) {
        Command c{};
        c.type = type;
        c.track = uint8_t(track);
        c.param = int16_t(param);
        c.a = int16_t(aa);
        c.b = bb;
        cmd(c);
    };
    auto entry = [&](const char* name) {   // the index of an entry in the folder listed now
        SampleEntry e[kSampleListMax];
        bool more = false;
        const int n = mb_entries(s.mb.dir, e, &more);
        for (int i = 0; i < n; ++i) if (!std::strcmp(e[i].name, name)) return i;
        return -1;
    };
    if (at(0.0002)) {
        s.mb.reset();
        s.trk[kMbArp].machine = 4;
        s.trk[kMbPad].machine = 5;
        // PAD (T15): a SAMPLER from the project, RHODES multisampled, C5 missing on the card.
        MbTrackZones& tz = s.mb.zones[kMbPad];
        mb_zones_from("KEYS/RHODES", tz);
        MbZone& c5 = tz.z[tz.n++];
        c5 = tz.z[tz.n - 2];
        std::snprintf(c5.name, sizeof c5.name, "%s", "RHODES C5.wav");
        c5.root = 84;
        tz.z[tz.n - 2].khi = 78;
        c5.klo = 79;
        c5.khi = 127;
        c5.loaded = 0;
        // Velocity layers on C3: a soft one under the loud.
        tz.z[2].vlo = 80;
        MbZone& soft = tz.z[tz.n++];
        soft = tz.z[2];
        std::snprintf(soft.name, sizeof soft.name, "%s", "RHODES C3 SOFT.wav");
        soft.vlo = 1;
        soft.vhi = 79;
    }
    if (at(140.0)) { s.mode = Mode::StepSeq; s.edit = 1; s.bank = 0; s.sel = kMbChords; s.held_step = 255; s.touched = 0; }
    if (at(140.5)) send(Cmd::PresetBrowse, kMbChords, 0, 1, 0);                        // the machine button
    if (at(142.0)) { send(Cmd::SetMachine, kMbChords, 0, kMbSampler, 0); send(Cmd::PresetBrowse, kMbChords, 0, 1, 0); }   // SAMPLER tapped
    if (at(142.1)) send(Cmd::SampleBrowse, 0, 0, 0, 0);                                // the sheet reads the card (its SAMPLES level)
    if (at(143.6)) send(Cmd::SampleBrowse, 0, entry("DRUMS"), 1, int(s.mb.gen));        // DRUMS opened
    if (at(144.6)) send(Cmd::SampleAssign, kMbChords, entry("808 KIT"), -1, int(s.mb.gen));   // 808 KIT picked, ASSIGN TO TRACK
    if (at(146.0)) send(Cmd::SampleBrowse, 0, entry("808 KIT"), 1, int(s.mb.gen));      // 808 KIT opened
    if (at(146.9)) send(Cmd::SampleAudition, 0, entry("808 HAT OP A#1.wav"), 1, int(s.mb.gen));   // a file heard (loading, then sounding)
    if (at(148.0)) send(Cmd::PresetBrowse, kMbChords, 0, 0, 0);                         // KEEP
    if (at(150.0)) {   // PAD: the project's SAMPLER, MULTI
        s.sel = kMbPad;
        mb_set_machine(s, kMbPad, kMbSampler);
        s.trk[kMbPad].params[2] = mb_index(kMbSampler, 2, 2);   // MODE MULTI
        s.trk[kMbPad].params[8] = 0.08f;                          // ATTACK
        s.trk[kMbPad].params[11] = 0.55f;                         // RELEASE
        s.mb.pcur[kMbPad] = 8;
        std::snprintf(s.preset_name[kMbPad], kPresetNameLen, "%s", "KEYS");
    }
    if (at(152.0)) {   // ARP: a MIDI track, channel 3 on DIN+USB, program 12 sent, two CC lanes
        s.sel = kMbArp;
        mb_set_machine(s, kMbArp, kMbMidi);
        float* p = s.trk[kMbArp].params;
        p[0] = mb_index(kMbMidi, 0, 2);
        p[1] = mb_index(kMbMidi, 1, 11);
        p[2] = mb_index(kMbMidi, 2, 1);
        p[3] = 0.62f;
        p[4] = 90.f / 127.f;
        p[5] = 64.f / 127.f;
        p[8] = mb_index(kMbMidi, 8, 75);   // CC 74
        p[9] = mb_index(kMbMidi, 9, 72);   // CC 71
        p[12] = mb_index(kMbMidi, 12, 2);  // DIN+USB
        s.mb.pcur[kMbArp] = 3;
        std::snprintf(s.preset_name[kMbArp], kPresetNameLen, "%s", "FILTER");
    }
    if (at(154.0)) send(Cmd::PresetBrowse, kMbArp, 0, 1, 0);
    if (at(156.0)) send(Cmd::PresetBrowse, kMbArp, 0, 0, 0);
    if (at(159.5)) { s.sel = 6; s.edit = 0; s.bank = 1; }
}

}  // namespace
// ---- end mbrowse ------------------------------------------------------------------------------------

// ---- machines2: GRAIN, FM4 and WAVE POLY on SOUND's right column (18 GR3, 19 FW2; block 160-172 s) ---
// STAB (T13) turns into GRAIN on the factory pad with SHIMMER's settings (160.0), then its place
// moves to the file's end with a wide SPRAY that wraps round to the start (162.0); FM4 with
// E-PIANO's (164.0: two pairs, two carriers), BELL's (166.0), the browser on it (167.0-167.9); WAVE POLY with GLASS PAD's (168.0: HARMONICS
// ping-ponging over two bars) and some WARP (170.0). SOUND shows; the block's end (171.9) puts STAB back.
namespace {

constexpr int kM2Track = 12;
struct M2Saved {   // STAB's own sound before the block, put back at the block's end (and the loop's start)
    bool have = false;
    uint8_t machine = 5;
    float params[kTrackParams];
    float scene[kScenes][kTrackParams];
    uint8_t recent[16];
    int pcur = -1, preset_cur = -1;
};
M2Saved& m2_saved() {
    static M2Saved v;
    return v;
}
void m2_restore(Demo::State& s) {
    M2Saved& v = m2_saved();
    if (!v.have) return;
    Trk& k = s.trk[kM2Track];
    k.machine = v.machine;
    std::memcpy(k.params, v.params, sizeof k.params);
    std::memcpy(k.scene, v.scene, sizeof k.scene);
    std::memcpy(s.mb.recent, v.recent, sizeof s.mb.recent);
    s.mb.zones[kM2Track].n = 0;
    s.mb.pcur[kM2Track] = v.pcur;
    s.preset_cur[kM2Track] = v.preset_cur;
    std::snprintf(s.preset_name[kM2Track], kPresetNameLen, "%s", kTrackPreset[kM2Track]);
    v.have = false;
}
void m2_set(Demo::State& s, int m, const char* preset) {
    mb_set_machine(s, kM2Track, m);
    std::snprintf(s.preset_name[kM2Track], kPresetNameLen, "%s", preset);
    const MbPreset* L = nullptr;
    const int n = mb_presets(m, &L);
    for (int i = 0; i < n; ++i)
        if (!std::strcmp(L[i].name, preset)) s.mb.pcur[kM2Track] = i;
}

template <class Cmdf>
void m2_script(Demo::State& s, double a, double b0, Cmdf&& cmd) {
    auto at = [&](double te) { return a < te && te <= b0; };
    auto cmd_browse = [&](Demo::State&, int on) {   // PresetBrowse on STAB, as the machine button sends it
        Command c{};
        c.type = Cmd::PresetBrowse;
        c.track = uint8_t(kM2Track);
        c.a = int16_t(on);
        cmd(c);
    };
    float* p = s.trk[kM2Track].params;
    if (at(0.0003)) m2_restore(s);
    if (at(160.0)) {   // GRAIN: SHIMMER (core/presets_factory.cpp), the factory pad
        if (!m2_saved().have) {
            M2Saved& v = m2_saved();
            v.have = true;
            v.machine = s.trk[kM2Track].machine;
            std::memcpy(v.params, s.trk[kM2Track].params, sizeof v.params);
            std::memcpy(v.scene, s.trk[kM2Track].scene, sizeof v.scene);
            std::memcpy(v.recent, s.mb.recent, sizeof v.recent);
            v.pcur = s.mb.pcur[kM2Track];
            v.preset_cur = s.preset_cur[kM2Track];
        }
        s.sel = kM2Track; s.edit = 1; s.bank = 0; s.held_step = 255; s.touched = 0;
        m2_set(s, int(MachineId::Grain), "SHIMMER");
        constexpr int g = int(MachineId::Grain);
        p[0] = mb_index(g, 0, 36);   // TUNE +12
        p[1] = 30.f / 127.f;         // POSITION
        p[2] = 20.f / 127.f;         // SPRAY
        p[3] = 88.f / 127.f;         // SIZE 200 ms
        p[4] = 97.f / 127.f;         // DENSITY 40 a second
        p[5] = 70.f / 127.f;         // SCAN, slowly forwards
        p[6] = 30.f / 127.f;         // PITCH RND
        p[7] = 1.f;                  // SPREAD
        p[8] = 95.f / 127.f;         // ATTACK 300 ms
        p[9] = 110.f / 127.f;        // RELEASE 2 s
        p[10] = mb_index(g, 10, 1);  // PLAY HOLD
        p[11] = mb_index(g, 11, 0);  // WINDOW SMOOTH
        MbTrackZones& tz = s.mb.zones[kM2Track];
        tz.n = 1;
        tz.z[0] = MbZone{};
        std::snprintf(tz.z[0].name, sizeof tz.z[0].name, "%s", "Pad C3.wav");
        tz.z[0].root = 60; tz.z[0].klo = 0; tz.z[0].khi = 127; tz.z[0].vlo = 1; tz.z[0].vhi = 127; tz.z[0].loaded = 1;
    }
    if (at(162.0)) {   // the place near the end, SPRAY wide: the range wraps round to the start; PERC
        p[1] = 0.9f;
        p[2] = 0.58f;
        p[3] = 60.f / 127.f;
        p[11] = mb_index(int(MachineId::Grain), 11, 1);
    }
    if (at(164.0)) {   // FM4: E-PIANO
        m2_set(s, int(MachineId::Fm4), "E-PIANO");
        constexpr int fm = int(MachineId::Fm4);
        p[0] = mb_index(fm, 0, 4);   // ALGO 4>3, 2>1
        p[1] = mb_index(fm, 1, 3);   // RATIO A x1
        p[2] = mb_index(fm, 2, 3);   // RATIO B x1
        p[4] = 46.f / 127.f;         // INDEX
        p[5] = 50.f / 127.f;         // MOD DECAY
        p[6] = 0.f;                  // FEEDBACK
        p[7] = mb_index(fm, 7, 22);  // RATIO C x14
        p[11] = 0.f;                 // ATTACK
        p[12] = 96.f / 127.f;        // DECAY
        p[13] = 0.f;                 // SUSTAIN
        p[14] = 50.f / 127.f;        // RELEASE
    }
    if (at(166.0)) {   // BELL: 4>3+2>1, 2 at x3.5, 3 at x2.76; a little FEEDBACK (the preset has none)
        constexpr int fm = int(MachineId::Fm4);
        std::snprintf(s.preset_name[kM2Track], kPresetNameLen, "%s", "BELL");
        s.mb.pcur[kM2Track] = 2;
        p[0] = mb_index(fm, 0, 3);
        p[1] = mb_index(fm, 1, 10);
        p[2] = mb_index(fm, 2, 8);
        p[4] = 60.f / 127.f;
        p[5] = 100.f / 127.f;
        p[6] = 0.35f;
        p[7] = mb_index(fm, 7, 3);
    }
    if (at(167.0)) cmd_browse(s, 1);   // the browser on STAB: FM4 in SYNTH beside WAVE MONO
    if (at(167.9)) cmd_browse(s, 0);
    if (at(168.0)) {   // WAVE POLY: GLASS PAD
        m2_set(s, int(MachineId::WavePoly), "GLASS PAD");
        constexpr int w = int(MachineId::WavePoly);
        p[0] = mb_index(w, 0, 5);    // TABLE HARMONICS
        p[1] = 0.f;                  // POSITION
        p[2] = mb_index(w, 2, 5);    // SCAN PING-PONG
        p[3] = mb_index(w, 3, 4);    // CHORD MAJ7
        p[4] = 90.f / 127.f;         // CUTOFF
        p[5] = 20.f / 127.f;         // RESO
        p[8] = mb_index(w, 8, 2);    // SCAN RATE 2 BARS
        p[9] = 1.f;                  // SCAN END
        p[11] = 30.f / 127.f;        // DETUNE
        p[12] = 70.f / 127.f;        // ATTACK
        p[13] = 100.f / 127.f;       // DECAY
        p[14] = 100.f / 127.f;       // SUSTAIN
        p[7] = 90.f / 127.f;         // RELEASE
    }
    if (at(170.0)) {   // WARP turned up, SCAN END pulled in, the scan a sine
        p[10] = 0.45f;
        p[9] = 0.7f;
        p[1] = 0.15f;
        p[2] = mb_index(int(MachineId::WavePoly), 2, 7);
    }
    if (at(171.9)) { s.sel = 6; s.edit = 0; s.bank = 1; m2_restore(s); }   // STAB as it was (before the kits block)
}

}  // namespace
// ---- end machines2 ----------------------------------------------------------------------------------
// ---- vary: MUTATE and GEN (20), 191-205 s -----------------------------------------------------------
namespace {

// The demo tracks' roles (core/vary.hpp VaryRole): KICK SNARE SNARE HATS HATS PERC BASS CHORDS, the
// second bank LEAD.
int vd_role(int t) {
    static constexpr uint8_t k[8] = {0, 1, 1, 2, 2, 3, 4, 6};
    return t >= 0 && t < 8 ? k[t] : 5;
}
bool vd_anchor(int role, int st) {
    const int b = st % 16;
    return b == 0 || (role == 0 && b % 4 == 0) || (role == 1 && (b == 4 || b == 12));
}
float vd_hash(uint32_t seed, int st, int what) { return hash01(seed * 2654435761u ^ uint32_t(st * 97 + what * 7919)); }

// A variation of `in` (and its velocities) at `amount` %.
uint64_t vd_mutate(uint64_t in, uint8_t* vel, int len, int role, uint32_t seed, int amount) {
    if (amount <= 0) return in;
    const float a = float(amount) / 100.f;
    static constexpr float kTake[7] = {0.3f, 0.4f, 1.f, 0.8f, 0.6f, 0.5f, 0.f};
    uint64_t out = in;
    for (int st = 0; st < len; ++st) {
        const uint64_t b = bit64(st);
        if (in & b) {
            if (vd_anchor(role, st)) continue;
            if (vd_hash(seed, st, 1) < a * 0.3f) {   // dropped or moved to a free neighbour
                out &= ~b;
                const int to = st + (vd_hash(seed, st, 2) < .5f ? -1 : 1);
                if (vd_hash(seed, st, 3) < .5f && to >= 0 && to < len && !(out & bit64(to)) && !(in & bit64(to))) {
                    out |= bit64(to);
                    vel[to] = vel[st];
                }
            } else {
                vel[st] = uint8_t(std::clamp(int(vel[st]) + int((vd_hash(seed, st, 4) - .5f) * 60.f * a), 20, 127));
            }
        } else if (!(out & b)) {
            const float w = st % 4 == 2 ? 0.35f : st % 2 ? 0.15f : 0.05f;
            if (vd_hash(seed, st, 5) < w * a * kTake[role]) {
                out |= b;
                vel[st] = uint8_t(55 + int(vd_hash(seed, st, 6) * 30.f));
            }
        }
    }
    return out ? out : in;
}

// One bar from the role's recipe at `density` %, then each further bar a light variation of it.
uint64_t vd_generate(uint8_t* vel, int len, int role, uint32_t seed, int density) {
    const float d = float(density) / 100.f;
    uint32_t bar = 0;
    auto euclid = [](int k, int rot) {
        uint32_t m = 0;
        for (int i = 0; i < 16; ++i)
            if ((i * k) % 16 < k) m |= 1u << ((i + rot) % 16);
        return m;
    };
    switch (role) {
    case 0: bar = d < .2f ? 0x0101u : 0x1111u; if (d > .6f) bar |= 1u << 14; if (d > .8f) bar |= 1u << 7; break;
    case 1: bar = 0x1010u; if (d > .5f) bar |= 1u << 15; if (d > .7f) bar |= 1u << 7; break;
    case 2: bar = d < .34f ? 0x4444u : d < .7f ? 0x5555u | 0x2222u : 0xFFFFu; break;
    case 3: bar = euclid(3 + int(d * 6.f), int(seed % 16)); break;
    case 6: bar = d > .6f ? 0x4141u : 0x0101u; break;
    default: bar = euclid(5 + int(d * 6.f), int(seed % 7)) & ~1u; bar |= role == 4 ? 0u : 1u; break;
    }
    uint64_t out = 0;
    for (int st = 0; st < len; ++st)
        if (bar >> (st % 16) & 1u) {
            out |= bit64(st);
            vel[st] = uint8_t(st % 4 == 0 ? 112 : 84 + int(vd_hash(seed, st, 8) * 24.f));
        }
    if (len > 16) {   // the further bars: a light MUTATE of the first
        const uint64_t first = out & 0xFFFFu, rest = vd_mutate(out & ~uint64_t(0xFFFFu), vel, len, role, seed ^ 0x5bd1e995u, 12);
        out = first | (rest & ~uint64_t(0xFFFFu));
    }
    return out ? out : 1u;
}

void vd_draw(Demo::State& s, int t, int kind, int amount, uint32_t seed, bool from_now) {
    VaryDemo& v = s.vd;
    Trk& tr = s.trk[t];
    const int len = trk_len(tr, s.pattern);
    uint64_t in = from_now ? tr.trig[s.pattern] : v.base[t];
    if (!from_now) std::memcpy(tr.vel, v.base_vel[t], kTrackSteps);
    const int role = vd_role(t);
    tr.trig[s.pattern] = kind == 2 ? vd_generate(tr.vel, len, role, seed, amount) : vd_mutate(in, tr.vel, len, role, seed, amount);
}

void vd_end(Demo::State& s, bool keep) {
    VaryDemo& v = s.vd;
    if (!v.kind) return;
    char tx[72];
    if (keep) {
        ++s.undo;
        s.redo = 0;
        std::snprintf(tx, sizeof tx, "%s kept: UNDO takes it back", v.kind == 2 ? "GEN" : "MUTATE");
    } else {
        for (int t = 0; t < s.track_count; ++t)
            if (v.tracks >> t & 1u) {
                s.trk[t].trig[v.pattern] = v.orig[t];
                std::memcpy(s.trk[t].vel, v.orig_vel[t], kTrackSteps);
            }
        std::snprintf(tx, sizeof tx, "%s reverted", v.kind == 2 ? "GEN" : "MUTATE");
    }
    pb_toast(s, tx);
    v.kind = 0;
    v.tracks = 0;
}

bool vd_command(Demo::State& s, const Command& c) {
    VaryDemo& v = s.vd;
    switch (c.type) {
    case Cmd::VarySet: {
        uint8_t* p = c.param == 0 ? &v.amount : c.param == 1 ? &v.evolve : c.param == 2 ? &v.density : nullptr;
        if (!p) return true;
        const int hi = c.param == 1 ? 4 : 100;
        *p = uint8_t(std::clamp(c.b == 1 ? int(*p) + c.a : int(c.a), 0, hi));
        char tx[72];
        static constexpr const char* kEv[5] = {"OFF", "1 BAR", "2 BARS", "4 BARS", "8 BARS"};
        if (c.param == 0) std::snprintf(tx, sizeof tx, "Mutate amount %d%%", int(v.amount));
        else if (c.param == 1) std::snprintf(tx, sizeof tx, "Evolve: %s", kEv[v.evolve]);
        else std::snprintf(tx, sizeof tx, "Gen density %d%%", int(v.density));
        pb_toast(s, tx);
        return true;
    }
    case Cmd::VaryEnd: vd_end(s, c.a != 0); return true;
    case Cmd::Undo:   // while a candidate plays, UNDO is REVERT (no undo step taken back)
        if (!v.kind) return false;
        vd_end(s, false);
        return true;
    case Cmd::Mutate:
    case Cmd::Generate: {
        const int kind = c.type == Cmd::Generate ? 2 : 1;
        uint64_t mask = 0;
        if (c.a == 1) {
            for (int t = 0; t < 8 && t < s.track_count; ++t)
                if (!s.trk[t].mute) mask |= bit64(t);
        } else if (c.track < s.track_count) {
            mask = bit64(c.track);
        }
        if (!mask) return true;
        if (v.kind && (v.tracks != mask || v.pattern != s.pattern)) vd_end(s, true);
        const bool fresh = !v.kind;
        int n = 0;
        for (int t = 0; t < s.track_count; ++t) {
            if (!(mask >> t & 1u)) continue;
            if (fresh) {
                v.orig[t] = v.base[t] = s.trk[t].trig[s.pattern];
                std::memcpy(v.orig_vel[t], s.trk[t].vel, kTrackSteps);
                std::memcpy(v.base_vel[t], s.trk[t].vel, kTrackSteps);
            } else if (kind != v.kind) {
                v.base[t] = s.trk[t].trig[s.pattern];
                std::memcpy(v.base_vel[t], s.trk[t].vel, kTrackSteps);
            }
            vd_draw(s, t, kind, kind == 2 ? v.density : v.amount, v.seq * 7919u + uint32_t(t) * 104729u + 17u, false);
            ++n;
        }
        v.kind = uint8_t(kind);
        v.tracks = mask;
        v.pattern = uint8_t(s.pattern);
        ++v.seq;
        v.last_bar = s.s16 / 16;
        static constexpr const char* kRole[7] = {"KICK", "SNARE", "HATS", "PERC", "BASS", "LEAD", "CHORDS"};
        char tx[72];
        if (n > 1) std::snprintf(tx, sizeof tx, "%s ALL: %d tracks. Push keeps, UNDO reverts", kind == 2 ? "GEN" : "MUTATE", n);
        else if (kind == 1) std::snprintf(tx, sizeof tx, "MUTATE T%d %d%%: push keeps, UNDO reverts", c.track + 1, int(v.amount));
        else std::snprintf(tx, sizeof tx, "GEN T%d %s: push keeps, UNDO reverts", c.track + 1, kRole[vd_role(c.track)]);
        pb_toast(s, tx);
        return true;
    }
    default: return false;
    }
}

// EVOLVE: on every n-th bar line from the start of play, a further MUTATE of the candidate at half
// the amount; a pattern change keeps the candidate (as the engine).
void vd_tick(Demo::State& s) {
    VaryDemo& v = s.vd;
    if (!v.kind) return;
    if (v.pattern != s.pattern) { vd_end(s, true); return; }
    static constexpr int kBars[5] = {0, 1, 2, 4, 8};
    const int n = kBars[std::min<int>(v.evolve, 4)];
    const int64_t bar = std::max<int64_t>(0, s.s16) / 16;
    if (!s.playing || !n || bar == v.last_bar) return;
    v.last_bar = bar;
    if (bar % n) return;
    for (int t = 0; t < s.track_count; ++t)
        if (v.tracks >> t & 1u) vd_draw(s, t, 1, std::max(5, v.amount / 2), v.seq * 31u + uint32_t(t) + 99u, true);
    ++v.seq;
}

void vd_publish(const Demo::State& s, EngineView& ev) {
    const VaryDemo& v = s.vd;
    ev.vary_kind = v.kind;
    ev.vary_pattern = v.pattern;
    ev.vary_tracks = v.tracks;
    ev.vary_seq = v.seq;
    ev.mutate_amount = v.amount;
    ev.gen_density = v.density;
    ev.evolve = v.evolve;
    ev.vary_role = uint8_t(vd_role(s.sel));
}

void vd_surface(const Demo::State& s, SurfaceView& sv) {
    sv.vary_held = s.vd.held;
    if (s.vd.held) sv.knob_page = 10;
}

// The block (191-205 s). MASTER (the MIXER page's MASTER view): MUTATE on BASS held 191.4-193.0, Q1
// AMOUNT 30 -> 45 %, Q2 EVOLVE 2 BARS; again at 193.8; EVOLVE draws on the even bar lines; JOG PUSH
// keeps at 195.6. CLIP (PERFORM): SHIFT held 196.6-197.5 (the CLIP map), GEN ALL at 197.0; again at
// 198.4; UNDO reverts at 199.6. MUTATE on BASS at 200.4; NOTE (STEP) from 201.0: the plate, KEEP
// and REVERT; KEEP tapped at 203.2. Every track back at 204.9.
template <class Cmdf, class Ctlf>
void vd_script(Demo::State& s, double a, double b0, Cmdf&& cmd, Ctlf&& press_ctl) {
    auto at = [&](double te) { return a < te && te <= b0; };
    VaryDemo& v = s.vd;
    auto send = [&](Cmd type, int track, int param, int aa, int bb) {
        Command c{};
        c.type = type;
        c.track = uint8_t(track);
        c.param = int16_t(param);
        c.a = int16_t(aa);
        c.b = bb;
        cmd(c);
    };
    auto pad = [&](int n) { press_ctl(Control(uint16_t(Control::Pad0) + n)); };
    auto turn = [&](int k) { s.last_turn_t[k] = s.now; };
    if (at(191.0)) {
        s.mode = Mode::Master; s.edit = 0; s.sel = 6; s.held_step = 255; s.touched = 0;
        v.hold_song = true;
        for (int t = 0; t < s.track_count; ++t) { v.snap[t] = s.trk[t].trig[s.pattern]; std::memcpy(v.snap_vel[t], s.trk[t].vel, kTrackSteps); }
    }
    if (at(191.4)) { pad(22); v.held = 1; send(Cmd::Mutate, 6, 0, 0, 0); }                    // MUTATE (MASTER row 3 pad 7)
    if (at(191.8)) s.touched |= 1u;                                                            // Q1: AMOUNT
    if (at(191.95) || at(192.1) || at(192.25)) { send(Cmd::VarySet, 0, 0, 5, 1); turn(0); }  // 30 -> 45 %
    if (at(192.4)) s.touched = 2u;                                                             // Q2: EVOLVE
    if (at(192.55) || at(192.7)) { send(Cmd::VarySet, 0, 1, 1, 1); turn(1); }                 // OFF -> 2 BARS
    if (at(193.0)) { v.held = 0; s.touched = 0; }
    if (at(193.8)) { pad(22); v.held = 1; send(Cmd::Mutate, 6, 0, 0, 0); }                    // again: another draw
    if (at(194.0)) v.held = 0;
    if (at(195.6)) { press_ctl(Control::JogPush); send(Cmd::VaryEnd, 0, 0, 1, 0); }           // KEEP
    if (at(196.2)) s.mode = Mode::Clip;
    if (at(196.6)) s.shift = 1;
    if (at(197.0)) { pad(19); v.held = 2; send(Cmd::Generate, 6, 0, 1, 0); }                  // SHIFT + GEN: GEN ALL (CLIP row 3 col 4)
    if (at(197.2)) v.held = 0;
    if (at(197.5)) s.shift = 0;
    if (at(198.4)) { pad(19); v.held = 2; send(Cmd::Generate, 6, 0, 1, 0); }                  // again (ALL again: the same tracks)
    if (at(198.6)) v.held = 0;
    if (at(199.6)) { press_ctl(Control::Undo); send(Cmd::Undo, 0, 0, 0, 0); }                 // UNDO: REVERT
    if (at(200.4)) { pad(18); v.held = 1; send(Cmd::Mutate, 6, 0, 0, 0); }                    // MUTATE (CLIP row 3 col 3)
    if (at(200.6)) v.held = 0;
    if (at(201.0)) s.mode = Mode::Note;                                                        // STEP: the plate
    if (at(203.2)) send(Cmd::VaryEnd, 0, 0, 1, 0);                                             // KEEP tapped on the plate
    if (at(204.0)) s.mode = Mode::StepSeq;
    if (at(204.9)) {   // every track as the block found it; the settings back to their defaults
        for (int t = 0; t < s.track_count; ++t) { s.trk[t].trig[s.pattern] = v.snap[t]; std::memcpy(s.trk[t].vel, v.snap_vel[t], kTrackSteps); }
        v = VaryDemo{};   // after the steps are back (it clears the snapshot too); the song moves on again
    }
}

}  // namespace
// ---- end vary -----------------------------------------------------------------------------------

// ---- the screens' block (2026-12-14): SQ14a song lines, CL3 clip matrix, FX11 groups, IL3 looper, RS3 ----
namespace {

constexpr const char* kScFxNames[] = {"OFF", "DIGITAL", "TAPE", "LONG", "MULTITAP", "HALL", "PLATE", "SPACE", "CHORUS", "ENSEMBLE",
    "FLANGER", "PHASER", "TREMOLO", "DOUBLER", "DRIVE", "DISTORT", "CRUSH", "AMP", "EQ", "AUTOFILT", "COMP", "HALF", "VINYL", "TUNE", "HARMONY"};
constexpr uint8_t kScFxCats[] = {kFxNoCategory, 0, 0, 0, 0, 1, 1, 1, 2, 2, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 5, 6, 6, 6, 6};

void sc_put(Demo::State& s, int line, int target, int slot, int pos, int v) {
    ScreensDemo& c = s.sc;
    c.a_target[line] = uint8_t(target + 1);
    AutoPointView& pt = c.a_pt[line][c.a_n[line]++];
    pt = {uint8_t(slot), uint8_t(v), uint16_t(pos)};
}

// What --page clips / groups / capture / capture2 / lines set up (and the loop's start again).
void sc_reset(Demo::State& s, int scene) {
    ScreensDemo& c = s.sc;
    c = ScreensDemo{};
    c.scene = uint8_t(scene);
    std::memset(c.c_pat, kClipOwn, sizeof c.c_pat);
    std::memset(c.c_queued, kClipOwn, sizeof c.c_queued);
    // CL3: follow actions on a few clips of the first bank; track 2 (SNARE) plays BREAK's clip, HAT CL waits
    // for the launch line with BUILD's, PERC is stopped.
    c.c_follow[0][0] = follow_make(kFollowNext, 3);
    c.c_follow[0][1] = follow_make(kFollowNext, 2);
    c.c_follow[1][3] = follow_make(kFollowRandom, 1);
    c.c_follow[3][2] = follow_make(kFollowPrev, 2);
    c.c_follow[6][1] = follow_make(kFollowStop, 4);
    c.c_follow[6][4] = follow_make(kFollowFirst, 3);
    c.c_pat[1] = 2;
    c.c_bars_left[1] = 0;
    c.c_queued[3] = 3;
    c.c_pat[5] = kClipStopped;
    c.c_bars_left[0] = 3;
    // FX11: five tracks in G1 (DRUMS), BASS and CHORDS in G2; G1 has COMP then DRIVE, G2 a TAPE.
    for (int t = 0; t < 5; ++t) c.g_of[t] = 1;
    c.g_of[6] = c.g_of[7] = 2;
    c.g_ins[0][0] = 20; c.g_ins[0][1] = 14;
    c.g_ins[1][0] = 2;
    c.g_byp = 1u << 3;   // G2's INSERT 2 is empty; mark G1 INSERT 2 live
    c.g_byp = 0;
    c.g_muted = 0;
    // SQ14a: three lines over the chain's eight slots; the FILTER line is held by the hand.
    sc_put(s, 0, 0, 0, 0, 30);   sc_put(s, 0, 0, 2, 2048, 110); sc_put(s, 0, 0, 4, 0, 210); sc_put(s, 0, 0, 5, 4095, 255);
    sc_put(s, 1, 8, 2, 0, 40);   sc_put(s, 1, 8, 3, 4095, 220); sc_put(s, 1, 8, 4, 2048, 220); sc_put(s, 1, 8, 6, 0, 60);
    sc_put(s, 2, 12, 3, 0, 80);  sc_put(s, 2, 12, 5, 0, 200);   sc_put(s, 2, 12, 6, 2048, 90);
    c.a_held = 1u << 8;
    if (scene == 3) {   // IL3: a grid loop of 4 bars, 3 layers of room for 8, overdubbing
        c.il_state = 4; c.il_layers = 3; c.il_flags = kInLoopFlagGrid | kInLoopFlagRedo; c.il_bars = 4; c.il_t0 = -3.1; c.il_seconds = 7.74;
        c.rs_state = 0; c.rs_in_peak = 0.62f;
    } else if (scene == 6) {   // ED3: the selected track a SAMPLER with a drum loop; a chop's cues
        s.trk[s.sel].machine = uint8_t(MachineId::Sampler);
        c.ed_op = uint8_t(SampleEditOp::Trim);
        c.il_state = 0;
    } else if (scene == 4) {   // RS3: a take of the master, 3 of 4 bars; the loop plays beside it
        c.il_state = 3; c.il_layers = 2; c.il_flags = kInLoopFlagGrid; c.il_bars = 2; c.il_t0 = -1.4; c.il_seconds = 3.87;
        c.rs_state = 2; c.rs_bars_done = 2.6f; c.rs_in_peak = 0.30f; c.rs_source = kResampleTrack0 + 6; c.rs_track = 6; c.rs_number = 13;
    } else {
        c.il_state = 0; c.rs_in_peak = 0.f;
    }
}

bool sc_command(Demo::State& s, const Command& c) {
    ScreensDemo& d = s.sc;
    const double now = s.prev_t;
    switch (c.type) {
    case Cmd::Song: {
        if (c.param == kSongAutoRec) { d.a_armed = c.a == 2 ? !d.a_armed : c.a != 0; return true; }
        if (c.param == kSongAutoPoint) {
            int line = -1;
            for (int k = 0; k < kAutoViewLines; ++k) if (d.a_target[k] == c.a + 1) line = k;
            for (int k = 0; k < kAutoViewLines && line < 0; ++k) if (!d.a_target[k]) { line = k; d.a_target[k] = uint8_t(c.a + 1); d.a_n[k] = 0; }
            if (line < 0) return true;
            const uint32_t key = uint32_t(c.b);
            AutoPointView pt{uint8_t(key / 4096), uint8_t(std::clamp(c.f, 0.f, 1.f) * 255.f + .5f), uint16_t(key % 4096)};
            AutoPointView* a = d.a_pt[line];
            int n = d.a_n[line], i = 0;
            while (i < n && uint32_t(a[i].slot) * 4096 + a[i].pos < key) ++i;
            if (i < n && uint32_t(a[i].slot) * 4096 + a[i].pos == key) a[i] = pt;
            else if (n < kAutoViewPoints) { for (int j = n; j > i; --j) a[j] = a[j - 1]; a[i] = pt; d.a_n[line] = uint8_t(n + 1); }
            return true;
        }
        if (c.param == kSongAutoMove) {
            Command rm = c, pt = c;
            rm.param = kSongAutoRemove; rm.a = c.track; rm.b = c.step * 4096 + c.a;
            pt.param = kSongAutoPoint; pt.a = c.track;
            sc_command(s, rm);
            return sc_command(s, pt);
        }
        if (c.param == kSongAutoRemove) {
            for (int k = 0; k < kAutoViewLines; ++k) {
                if (d.a_target[k] != c.a + 1) continue;
                int best = -1; uint32_t bd = ~0u;
                for (int i = 0; i < d.a_n[k]; ++i) {
                    const uint32_t key = uint32_t(d.a_pt[k][i].slot) * 4096 + d.a_pt[k][i].pos, dd = key > uint32_t(c.b) ? key - uint32_t(c.b) : uint32_t(c.b) - key;
                    if (dd < bd) { bd = dd; best = i; }
                }
                if (best >= 0) { for (int i = best; i + 1 < d.a_n[k]; ++i) d.a_pt[k][i] = d.a_pt[k][i + 1]; --d.a_n[k]; }
                if (d.a_n[k] == 0) d.a_target[k] = 0;
            }
            return true;
        }
        if (c.param == kSongAutoClear) {
            for (int k = 0; k < kAutoViewLines; ++k)
                if (c.a < 0 || d.a_target[k] == c.a + 1) { d.a_n[k] = 0; d.a_target[k] = 0; }
            return true;
        }
        return false;
    }
    case Cmd::SetParam:   // the demo SAMPLER's START (4) and LENGTH (5) knobs: the screen's handles
        if (d.scene == 6 && c.track == s.sel && (c.param == 4 || c.param == 5)) (c.param == 4 ? d.ed_start : d.ed_len) = std::clamp(c.f, 0.f, 1.f);
        return false;
    case Cmd::SampleEditSet: {
        const int op = d.ed_op, ch = d.ed_chop;
        const int steps = sample_edit_amount_steps(SampleEditOp(op), ChopMode(ch));
        int8_t& amt = d.ed_amt[op][op == int(SampleEditOp::Chop) ? ch : 0];
        if (c.param == kEdOp) d.ed_op = uint8_t(std::clamp(c.b ? int(d.ed_op) + c.a : c.a, 0, kSampleEditOps - 1));
        else if (c.param == kEdChop) d.ed_chop = uint8_t(std::clamp(c.b ? int(d.ed_chop) + c.a : c.a, 0, kChopModes - 1));
        else if (c.param == kEdAmount && steps > 0) amt = int8_t(std::clamp(c.b ? int(amt) + c.a : c.a, 0, steps - 1));
        d.ed_text[0] = 0;
        return true;
    }
    case Cmd::SampleEdit: {
        d.ed_busy_t = now;
        const char* t = "";
        switch (SampleEditOp(d.ed_op)) {
        case SampleEditOp::Trim: t = "TRIMMED"; d.ed_start = 0.f; d.ed_len = 1.f; break;
        case SampleEditOp::Normalise: t = "-0.3dB PEAK"; break;
        case SampleEditOp::Chop: t = "15 SLICES"; break;
        case SampleEditOp::Bpm: t = "124.0 BPM"; break;
        default: t = "DONE"; break;
        }
        std::snprintf(d.ed_text, sizeof d.ed_text, "%s", t);
        return true;
    }
    case Cmd::ClipLaunch: {
        if (c.track >= kDemoTracks) return true;
        if (c.a < 0) { d.c_pat[c.track] = kClipStopped; d.c_queued[c.track] = kClipOwn; return true; }
        if (c.b & 1) { d.c_pat[c.track] = uint8_t(c.a); d.c_queued[c.track] = kClipOwn; }
        else d.c_queued[c.track] = d.c_queued[c.track] == c.a ? kClipOwn : uint8_t(c.a);
        d.c_t_q[c.track] = now;
        return true;
    }
    case Cmd::FollowSet: {
        if (c.track >= kDemoTracks || c.a < 0 || c.a >= kPatternSlots) return true;
        uint8_t& f = d.c_follow[c.track][c.a];
        int act = follow_action(f), bi = follow_bars_index(f);
        if (c.param == 0) act = c.step ? (act + c.b + kFollowActions) % kFollowActions : c.b;
        else bi = std::clamp(c.step ? bi + c.b : c.b, 0, kFollowBarsN - 1);
        f = follow_make(act, bi);
        return true;
    }
    case Cmd::GroupSet: {
        if (c.param == kGrpAssign && c.track < kDemoTracks) d.g_of[c.track] = uint8_t(std::clamp(int(c.b == 1 ? d.g_of[c.track] + c.a : c.a), 0, kGroupBuses));
        else if (c.param == kGrpLevel && c.track < kGroupBuses) d.g_level[c.track] = uint8_t(std::clamp(int(c.a), 0, 127));
        else if (c.param == kGrpMute && c.track < kGroupBuses) {
            const bool on = c.a == 2 ? !(d.g_muted >> c.track & 1u) : c.a != 0;
            d.g_muted = uint8_t(on ? d.g_muted | (1u << c.track) : d.g_muted & ~(1u << c.track));
        }
        return true;
    }
    case Cmd::FxSet: {
        if (c.param != kFxTgtGroup1 && c.param != kFxTgtGroup2) return false;
        const int g = c.track < kDemoTracks ? d.g_of[c.track] : 0, k = c.param - kFxTgtGroup1;
        if (g < 1) return true;
        if (c.step == kFxFieldType) d.g_ins[g - 1][k] = uint8_t(c.a);
        else if (c.step == kFxFieldBypass) d.g_byp ^= uint8_t(1u << (2 * (g - 1) + k));
        return true;
    }
    case Cmd::InLooper: {
        switch (c.a) {
        case kInLoopPress:
            if (d.il_state == 0) d.il_state = 2, d.il_t0 = now, d.il_layers = 0;
            else if (d.il_state == 2) { d.il_state = 3; d.il_layers = 1; d.il_seconds = std::max(0.5, now - d.il_t0); d.il_flags |= kInLoopFlagGrid; d.il_bars = uint8_t(std::clamp(int(std::lround(d.il_seconds / 1.935)), 1, 16)); d.il_t0 = now; }
            else if (d.il_state == 3) d.il_state = 4;
            else d.il_state = 3, d.il_layers = uint8_t(std::min<int>(d.il_layers + 1, d.il_max));
            return true;
        case kInLoopUndo: if (d.il_layers) { --d.il_layers; d.il_flags |= kInLoopFlagRedo; } return true;
        case kInLoopRedo: if (d.il_flags & kInLoopFlagRedo) { ++d.il_layers; d.il_flags &= ~kInLoopFlagRedo; } return true;
        case kInLoopClear: d.il_state = 0; d.il_layers = 0; d.il_flags = 0; return true;
        case kInLoopMute: d.il_flags ^= kInLoopFlagMuted; return true;
        default: return true;
        }
    }
    case Cmd::InLooperSet: {
        const int v = c.a;
        if (c.param == kInLoopLength) d.il_length = uint8_t(std::clamp(c.b == 1 ? d.il_length + v : v, 0, kResampleLengths - 1));
        else if (c.param == kInLoopMonitor) d.il_monitor = uint8_t(std::clamp(c.b == 1 ? d.il_monitor + v : v, 0, kInLoopMonitors - 1));
        else if (c.param == kInLoopLevel) d.il_level = uint8_t(std::clamp(c.b == 1 ? d.il_level + v : v, 0, 127));
        return true;
    }
    case Cmd::Resample: {
        if (c.a == 1) { d.rs_state = d.rs_state == 0 ? 1 : (d.rs_state == 1 ? 0 : 3); d.rs_bars_done = 0; d.rs_t0 = now; if (d.rs_state == 3) d.rs_state = 0; }
        else if (c.a == 0 || c.a == 2) d.rs_state = 0;
        return true;
    }
    case Cmd::ResampleSet: {
        const int v = c.a;
        if (c.param == kResampleSource) d.rs_source = uint8_t(std::clamp(c.b == 1 ? d.rs_source + v : v, 0, kResampleTrack0 + kDemoTracks - 1));
        else if (c.param == kResampleLength) d.rs_length = uint8_t(std::clamp(c.b == 1 ? d.rs_length + v : v, 0, kResampleLengths - 1));
        else if (c.param == kResampleStart) d.rs_start = uint8_t(std::clamp(c.b == 1 ? d.rs_start + v : v, 0, kResampleStarts - 1));
        return true;
    }
    default: return false;
    }
}

void sc_publish(Demo::State& s, EngineView& ev, double t) {
    ScreensDemo& d = s.sc;
    if (d.scene == 7) {   // UIC2-UIC7: what the status chips and the strips' A / B / CUE tags show
        ev.xf_any = 1;
        ev.xf_side[0] = 1; ev.xf_side[1] = 1; ev.xf_side[3] = 2; ev.xf_side[6] = 2;   // core/crossfade.hpp kXfA, kXfB
        ev.cue_mask = 1ull << 2 | 1ull << 6;
        ev.solo_cue = 1;
        ev.ex_state = 1; ev.ex_percent = 42;
        ev.learn_state = 2; ev.learn_maps = 5;
        ev.tramp_target = 128.f; ev.tramp_bars_left_x10 = 125;
        ev.vari_tenths = -12;
        ev.lock_on = 1;
        ev.live_rnd[4] = 4;
        ev.mute_state_set = 0x0B;
        ev.over_tracks = 1ull << 2 | 1ull << 5;   // LV42: a clip chip and the red caps
        ev.over_master = 1;
        ev.over_kind = 1; ev.over_idx = 2; ev.over_age_ms = 300;
    }
    // The effect catalogue (the engine publishes it; the demo had none): names and categories for the group list.
    ev.fx_types = uint8_t(sizeof kScFxNames / sizeof *kScFxNames);
    for (int i = 0; i < ev.fx_types; ++i) {
        std::snprintf(ev.fx_type_name[i], kNameLen, "%s", kScFxNames[i]);
        ev.fx_type_cat[i] = kScFxCats[i];
    }
    std::memcpy(ev.auto_target, d.a_target, sizeof ev.auto_target);
    std::memcpy(ev.auto_n, d.a_n, sizeof ev.auto_n);
    std::memcpy(ev.auto_pt, d.a_pt, sizeof ev.auto_pt);
    ev.auto_held = d.a_held;
    for (int k = 0; k < kAutoViewLines; ++k) if (d.a_target[k]) ev.auto_mask[(d.a_target[k] - 1) / 8] |= uint8_t(1u << ((d.a_target[k] - 1) % 8));
    if (d.a_armed) ev.song_flags |= kSongFlagAutoArmed;
    for (int tr = 0; tr < kDemoTracks && tr < kMaxTracks; ++tr) {
        for (int p = 0; p < kPatternSlots; ++p) {
            if (s.trk[tr].trig[p]) ev.clip_used_all[tr][p >> 6] |= 1ull << (p & 63);
            ev.clip_follow_all[tr][p] = d.c_follow[tr][p];
        }
        if (d.c_queued[tr] != kClipOwn && d.c_t_q[tr] > 0 && t - d.c_t_q[tr] > 2.0) { d.c_pat[tr] = d.c_queued[tr]; d.c_queued[tr] = kClipOwn; }   // the launch line comes
        ev.clip_pat[tr] = d.c_pat[tr];
        ev.clip_queued[tr] = d.c_queued[tr];
        ev.clip_bars_left[tr] = d.c_bars_left[tr];
        ev.group_of[tr] = d.g_of[tr];
    }
    const int sel = std::min<int>(ev.selected_track, kDemoTracks - 1);
    for (int p = 0; p < kPatternSlots; ++p) ev.clip_follow[p] = d.c_follow[sel][p];
    ev.clip_used[0] = ev.clip_used_all[sel][0];
    ev.clip_used[1] = ev.clip_used_all[sel][1];
    for (int g = 0; g < kGroupBuses; ++g) {
        ev.group_level[g] = d.g_level[g];
        const float gain = d.g_level[g] >= 100 ? 1.f + float(d.g_level[g] - 100) / 27.f : std::pow(float(d.g_level[g]) / 100.f, 2.f);
        if (gain <= 0.f) std::snprintf(ev.group_level_text[g], sizeof ev.group_level_text[g], "-inf");
        else std::snprintf(ev.group_level_text[g], sizeof ev.group_level_text[g], "%+.1fdB", 20.f * std::log10(gain));
        for (int k = 0; k < 2; ++k) ev.group_ins_type[g][k] = d.g_ins[g][k];
    }
    ev.group_muted = d.g_muted;
    ev.group_ins_bypass = d.g_byp;
    ev.group_edit = d.g_of[sel];
    for (int k = 0; k < 2; ++k) {
        ev.group_fx_type[k] = d.g_of[sel] ? d.g_ins[d.g_of[sel] - 1][k] : 0;
        std::snprintf(ev.group_fx_knob[k][0].text, sizeof ev.group_fx_knob[k][0].text, "%s", kScFxNames[ev.group_fx_type[k]]);
    }
    // The input looper and RESAMPLE.
    ev.il_state = d.il_state; ev.il_layers = d.il_layers; ev.il_max_layers = d.il_state ? d.il_max : 0; ev.il_flags = d.il_flags;
    ev.il_length = d.il_length; ev.il_monitor = d.il_monitor; ev.il_level = d.il_level; ev.il_bars = d.il_state >= 3 ? d.il_bars : 0;
    ev.il_seconds = d.il_state == 2 ? float(std::max(0.0, t - d.il_t0)) : float(d.il_seconds);
    ev.il_frames = d.il_state ? uint32_t(ev.il_seconds * kRate) : 0;
    ev.il_pos = d.il_state >= 3 && d.il_seconds > 0 ? float(std::fmod(std::max(0.0, t - d.il_t0), d.il_seconds) / d.il_seconds) : 0.f;
    if (d.il_state == 3 && ev.il_pos < 0) ev.il_pos = 0;
    ev.rs_state = d.rs_state; ev.rs_source = d.rs_source; ev.rs_length = d.rs_length; ev.rs_start = d.rs_start; ev.rs_track = d.rs_track;
    ev.rs_input = d.rs_input; ev.rs_number = d.rs_number;
    if (d.rs_state == 2) {
        const float bars = d.scene == 4 && d.rs_t0 == 0 ? d.rs_bars_done : float(std::max(0.0, t - d.rs_t0) / 1.935);
        ev.rs_bars_done = bars;
        ev.rs_frames = uint32_t(bars * 1.935 * kRate);
    } else if (d.rs_state == 1) { ev.rs_bars_done = 0; }
    ev.rs_in_peak = d.rs_in_peak;
    // SAMPLE EDIT (ED3): a four-bar drum loop at 124 BPM on the selected SAMPLER track.
    if (d.scene == 6) {
        const double sec = 4.0 * 4.0 * 60.0 / 124.0;
        ev.ed_op = d.ed_op; ev.ed_chop = d.ed_chop;
        const int ci = d.ed_op == uint8_t(SampleEditOp::Chop) ? d.ed_chop : 0;
        ev.ed_amount = uint8_t(d.ed_amt[d.ed_op][ci] < 0 ? 0 : d.ed_amt[d.ed_op][ci]);
        if (d.ed_op == uint8_t(SampleEditOp::Normalise) && d.ed_amt[d.ed_op][0] == 0 && !d.ed_text[0]) ev.ed_amount = uint8_t(kNormDefault);
        std::memcpy(ev.ed_text, d.ed_text, sizeof ev.ed_text);
        ev.sample_busy = t - d.ed_busy_t < 0.8 ? 1 : 0;
        ev.sample_nzones = 1;
        std::snprintf(ev.sample_zone_name[0], kSampleEntryLen, "%s", "DRUMLOOP 124.WAV");
        ev.sample_zone_loaded[0] = 1;
        ev.smp_frames = uint32_t(sec * 44100.0); ev.smp_rate = 44100; ev.smp_channels = 2; ev.smp_done = kSmpWaveCols;
        const double beat = 60.0 / 124.0;
        for (int c = 0; c < kSmpWaveCols; ++c) {
            const double tt = (double(c) + .5) / kSmpWaveCols * sec, ph = std::fmod(tt, beat), b = std::floor(tt / beat);
            const double kick = 0.88 * std::exp(-ph * 9.0), hat = 0.22 * std::exp(-std::fmod(tt + beat * .5, beat) * 28.0);
            const double snare = (int(b) % 2 == 1) ? 0.62 * std::exp(-ph * 11.0) : 0.0;
            const double a = std::min(1.0, std::max({kick, hat, snare}) + 0.03 + 0.02 * std::sin(tt * 90.0));
            ev.smp_wave[c][1] = int8_t(std::lround(a * 127.0));
            ev.smp_wave[c][0] = int8_t(-std::lround(a * (0.82 + 0.1 * std::sin(tt * 40.0)) * 127.0));
        }
        if (d.ed_op == uint8_t(SampleEditOp::Chop) || d.ed_text[0] == '1') {
            ev.smp_ncue = 15;
            for (int k = 0; k < 15; ++k) ev.smp_cue[k] = uint16_t((double(k + 1) / 16.0) * 65535.0);
        }
        for (int i = 0; i < kTrackParams; ++i) {
            if (!std::strcmp(ev.params[i].name, "START")) ev.params[i].value = ev.params[i].base = d.ed_start;
            if (!std::strcmp(ev.params[i].name, "LENGTH")) ev.params[i].value = ev.params[i].base = d.ed_len;
        }
    }
}

}  // namespace
// ---- end screens ----------------------------------------------------------------------------------

void Demo::script(double a, double b) {
    if (!scripted_) return;
    State& s = *s_;
    auto at = [&](double te) { return a < te && te <= b; };
    // The live review's rows (2026-12-12, EngineView v27-v30): CLICK OUT (LV26) at its default 3/4,
    // RESET PERFORM (LV30) not waiting, NOTE's pads on KEYS (LV31).
    if (at(0.0001)) { s.click_out = 1; s.pool_free = 3712; s.step_page = s.pattern_page = s.pattern_bank = 0; s.note_layout = 0; s.perf_reset_pending = 0; s.click_page = s.note_page = 0;
                      s.tempo_glide = 1; s.swing_grid = 0; s.motion_res = 0; s.motion_cleared = 0;
                      for (uint8_t& o : s.swing_off) o = 0;
                      s.swing_off[6] = 30; }   // BASS plays 70 % of the swing (SQ11, the record page at 38.8)
    if (at(0.0001)) ks_reset(s);   // KS3: the kits and sections as at start
    if (at(0.0001)) { s.mode = Mode::StepSeq; s.bank = 1; s.sel = 6; s.edit = 0; s.xf = 0; s.held_step = s.held_scene = 255; s.touched = 0; s.shift = 0; s.note_repeat = 0;
                      s.modifier = 0; s.copy_src = 255; s.peek = -1; s.pend_mute = s.pend_solo = 0; s.edit_held = s.knobs_held = 0;
                      s.del_armed = 0; s.fader_held = 0; s.fader_pos = -1; s.proj_queued = s.proj_queued_back = s.proj_undo_back = 0;
                      std::snprintf(s.project, sizeof s.project, "%s", kProject); s.master[7] = s.saved_master[7]; s.warmth = s.saved_warmth;
                      s.trk[7].machine = 5; s.browsing = 0; s.read_until = s.busy_until = -1; s.preset_cur[7] = -1;
                      std::snprintf(s.preset_name[7], kPresetNameLen, "%s", kTrackPreset[7]); }
    auto touch = [&](double t0, double t1, int k) {
        if (at(t0)) { s.touched |= uint8_t(1u << k); s.turn_base[k] = -1; }
        if (at(t1)) s.touched &= uint8_t(~(1u << k));
    };
    // One timeline. Held states never overlap unless the combination is the point (SHIFT + a Q-Link
    // touch, COPY / DELETE + a step, SHIFT + Q2 while recording, NAVIGATE held under a toast). A
    // modifier held longer than motion.overlay.delay (0.35 s) shows its overlay; the quick presses
    // (DELETE in CLIP, SHIFT while recording) show none, as on the panel. Bar lines at 124 BPM:
    // every 1.935 s from 0.
    // STEP SEQ (PERFORM)
    touch(2.0, 5.6, 0);                                   // Q1: the knob card (gallery 3.5)
    if (at(6.0)) apply_command(Command{Cmd::QueueMute, 4, 0, 0, 1, 2, 0});   // HAT OP mute waits for the line (chip count 1)
    if (at(6.3)) s.peek = int(Mode::Mixer);               // MIXER held: a peek, the light slide; the pending mark on MIXER
    if (at(7.1)) s.peek = -1;                             // ... let go; the mute lands on bar 5 (7.74 s)
    if (at(8.2)) s.modifier = 2;                          // COPY held: pick a source (layer from 8.55)
    if (at(8.8)) s.copy_src = 3;                          // ... BASS step 04: the source glows
    if (at(9.3)) apply_command(Command{Cmd::CopyStep, 6, 3, 0, 12, 0, 0});   // ... + step 13: ghost, lands
    if (at(9.5)) s.trk[5].mute = 1;
    if (at(9.8)) { s.modifier = 0; s.copy_src = 255; }
    if (at(10.1)) { s.trk[6].trig[s.pattern] |= bit64(5); s.dirty = 1; }   // BASS step 06 entered: pop
    if (at(10.4)) s.modifier = 1;                         // DELETE held (layer from 10.75; BASS stays below it)
    if (at(10.95)) apply_command(Command{Cmd::ClearStep, 6, 5, 0, 0, 0, 0});   // DELETE + step 06: red, collapses
    if (at(11.4)) s.modifier = 0;
    if (at(11.6)) s.knobs_held = 1;                       // KNOBS held (layer from 11.95)
    if (at(12.3)) s.knobs_held = 0;
    if (at(12.5)) s.trk[4].mute = 0;
    if (at(12.75)) apply_command(Command{Cmd::ClearStep, 6, 12, 0, 0, 0, 0});   // step 13 removed: collapses
    if (at(13.0)) { s.held_step = 8; s.held_track = 255; }
    touch(13.3, 16.2, 1);                                 // a lock on the held step (gallery 14.6)
    if (at(16.5)) s.held_step = 255;
    if (at(16.6)) s.edit_held = 1;                        // EDIT held (layer from 16.95)
    if (at(17.0)) s.trk[5].mute = 0;
    if (at(17.3)) s.edit_held = 0;
    if (at(17.45)) s.sel = 3;                             // TRACK SELECT HAT CL: the hand frame slides
    if (at(17.85)) s.sel = 6;
    if (at(18.0)) s.shift = 1;                            // SHIFT: the map (from 18.35)
    touch(19.5, 19.9, 1);                                 // SHIFT + touch Q2 (reset): its key turns white
    if (at(20.5)) s.shift = 0;
    if (at(20.8)) s.peek = int(Mode::Clip);               // CLIP held in STEP SEQ (G3 peek, same page)
    if (at(21.6)) s.peek = -1;
    // MIXER
    if (at(22.0)) s.mode = Mode::Mixer;
    touch(23.5, 27.0, 2);                                 // CLAP level (gallery 25)
    if (at(27.3)) s.sel = 2;                              // TRACK SELECT on MIXER: the frame slides
    if (at(27.9)) s.sel = 6;
    // NAVIGATE (CHAIN), the chain advances at 31.0 s
    if (at(28.5)) s.mode = Mode::Navigate;
    if (at(28.8)) apply_command(Command{Cmd::QueueMute, 3, 0, 0, 1, 2, 0});   // lands on bar 16 (29.03): a toast
    if (at(29.0)) s.chain_edit = 1;                       // NAVIGATE held: pattern pads append
    if (at(29.9)) s.chain_edit = 0;
    if (at(30.2)) { std::snprintf(s.toast, sizeof s.toast, "Saved to slot 2"); ++s.toast_seq; s.dirty = 0; s.saved_at = kSavedAt + 25 * 60; }   // the header's dot goes
    if (at(31.0)) apply_command(Command{Cmd::QueueMute, 3, 0, 0, 0, 2, 0});   // lands on bar 18 (32.90) under STEP: a toast
    if (at(31.8)) s.mode = Mode::StepSeq;
    // NOTE (STEP)
    if (at(32.0)) s.mode = Mode::Note;
    if (at(32.1)) s.note_repeat = 1;                      // NOTE REPEAT latched: the tag, hollow (nothing rolls yet)
    if (at(32.3)) s.rolling = 1ull << 6;                  // BASS's key held with NOTE REPEAT on: it rolls (REPEAT 1/16)
    if (at(32.75)) s.roll_rate = 3;                       // ... RATE faster: 1/32
    if (at(33.2)) { s.rolling = 0; s.roll_rate = 2; }    // the key let go: latched, quiet again
    if (at(33.6)) s.note_repeat = 0;                      // NOTE REPEAT off
    if (at(33.3)) { s.trk[6].trig[s.pattern] |= bit64(1); s.dirty = 1; }   // step 02 entered: unsaved again
    if (at(33.8)) s.trk[6].trig[s.pattern] &= ~bit64(1);  // ... and removed
    if (at(34.0)) s.held_step = 3;
    touch(34.3, 37.5, 0);                                 // a lock on step 4 (gallery 35.5)
    if (at(37.8)) s.held_step = 255;
    // Record: SHIFT + REC (the record page), REC, then SOUND with motion
    if (at(38.4)) s.rec_page = 1;
    if (at(39.4)) {                 // REC: the pass starts on the selected track
        s.rec_page = 0; s.recording = 1; s.rec_mode = 1; s.rec_replace_left = trk_len(s.trk[s.sel], s.pattern);
        s.rec_written = 0; s.rec_notes = 0; s.rec_last = 255;
    }
    if (at(40.0)) { s.mode = Mode::StepSeq; s.edit = 1; }
    touch(41.5, 44.3, 5);
    if (at(44.8)) s.bank = 2;
    if (at(44.95)) s.shift = 1;                           // SHIFT + touch Q2 while recording: erase that
    touch(45.0, 46.0, 1);                                 // parameter's motion while touched; SHIFT is let go
    if (at(45.0)) s.rec_erase_knob = 1;                   // before motion.overlay.delay, so no map covers
    if (at(45.2)) s.shift = 0;                            // the REC badge and the ERASE tag
    if (at(46.0)) s.rec_erase_knob = -1;
    if (at(46.2)) { s.recording = 0; s.rec_mode = 0; s.rec_written = 0; s.rec_last = 255; }
    if (at(46.5)) s.bank = 1;
    if (at(47.7)) s.edit = 0;
    // CLIP
    if (at(48.0)) s.mode = Mode::Clip;                    // a mode change on the same page: settles
    if (at(48.4)) s.modifier = 2;                         // COPY held: pick a pattern (layer from 48.75)
    if (at(48.9)) s.copy_src = 2;                         // ... A3
    if (at(49.4)) apply_command(Command{Cmd::CopyPattern, 0, 0, 0, 2, 6, 0});   // ... + A7: lands, ghost, toast
    if (at(49.8)) { s.modifier = 0; s.copy_src = 255; }
    if (at(50.0)) s.modifier = 1;                         // quick DELETE + A7: no layer, a red flash
    if (at(50.15)) apply_command(Command{Cmd::ClearPattern, 0, 0, 0, 6, 0, 0});
    if (at(50.3)) s.modifier = 0;
    if (at(50.5)) s.held_scene = 1;
    touch(50.7, 53.3, 0);                                 // scene B CUTOFF (gallery 52)
    if (at(53.6)) s.held_scene = 255;
    if (at(54.0)) s.trk[0].solo = 1;
    if (at(54.3)) s.shift = 1;                            // SHIFT in CLIP: PADS "switch pattern now" bright
    if (at(55.4)) s.shift = 0;
    if (at(55.6)) apply_command(Command{Cmd::QueueSolo, 0, 0, 0, 0, 2, 0});   // KICK's solo off waits, lands on bar 30 (56.13)
    // MATRIX
    if (at(56.7)) s.mode = Mode::Matrix;                  // a mode change on the same page
    if (at(57.0)) { s.modifier = 2; s.copy_src = 3; }     // COPY + TRACK SELECT HAT CL
    if (at(57.4)) apply_command(Command{Cmd::CopyTrack, 3, 0, 0, 5, 0, 0});   // ... + PERC: the lane lands
    if (at(57.8)) { s.modifier = 0; s.copy_src = 255; }
    // XYFX
    if (at(58.0)) { s.mode = Mode::XyFx; s.xy_on = true; }
    if (at(58.0)) { s.jam_state = 1; s.jam_number = 7; s.jam_t0 = s.now - 754; s.jam_dropped = 0; }   // JAM REC running (12:34 in)
    if (at(59.6)) { s.trk[5].trig[s.pattern] = bits({0, 3, 5, 7, 10}); s.trk[5].len = 12; s.trk[5].speed = kSpeedX1; s.trk[5].mode = kPlayPing; }   // PERC back
    if (at(63.0)) { s.mode = Mode::StepSeq; s.xy_on = false; }
    // Cancels (11-live-set-flow §4 item 6): a pattern queued in CLIP and tapped again before the
    // line; a mute pressed on the track row and pressed again before the line. A4 BUILD plays (the
    // chain's slot 5 since 61.9), the chain's next is A5.
    if (at(64.0)) s.mode = Mode::Clip;
    if (at(64.3)) apply_command(Command{Cmd::QueuePattern, 0, 0, 0, 1, 0, 0});   // A2 GROOVE queued for bar 35
    if (at(65.2)) apply_command(Command{Cmd::QueuePattern, 0, 0, 0, 1, 0, 0});   // ... tapped again: cancelled
    if (at(66.2)) s.mode = Mode::StepSeq;
    if (at(66.5)) apply_command(Command{Cmd::QueueMute, 0, 0, 0, 1, 2, 0});      // KICK mute waits for bar 36
    if (at(66.8)) s.jam_dropped = 4410;                                          // JAM REC: the card fell behind, 0.1 s lost
    if (at(67.3)) apply_command(Command{Cmd::QueueMute, 0, 0, 0, 0, 2, 0});      // ... pressed again: cancelled
    if (at(69.0)) apply_command(Command{Cmd::JamRec, 0, 0, 0, 0, 0, 0});         // SHIFT + pad 4 in MASTER: JAM REC stops, the file closes
    // The live set flow (11 §4-§5), on PERFORM. D2: DELETE held in CLIP, the playing pattern's pad
    // pressed: armed, not cleared; DELETE let go keeps it. Then DELETE + TRACK SELECT BASS, let go.
    if (at(70.0)) s.mode = Mode::Clip;
    if (at(70.2)) s.modifier = 1;
    if (at(70.5)) { s.del_armed = 1; s.del_index = uint8_t(s.pattern); s.del_playing = 1; }
    if (at(72.3)) { s.modifier = 0; s.del_armed = 0; }
    if (at(72.8)) s.mode = Mode::StepSeq;
    if (at(73.0)) s.modifier = 1;
    if (at(73.3)) { s.del_armed = 2; s.del_index = 6; s.del_playing = 0; }
    if (at(74.6)) { s.modifier = 0; s.del_armed = 0; }
    // D3: scene B recalled (LAUNCH 5 + SHIFT): the morph snaps to B, the physical fader stays at
    // 15 % and does nothing until it reaches 100 % (tick() moves it 76.0 .. 78.0, then back to 0).
    if (at(75.0)) { s.xf = 1.f; s.fader_pos = 0.15f; s.fader_held = 1; }
    // LV30: RESET PERFORM. DELETE held (the layer from 78.25 has MASTER's line), MASTER pressed at
    // 78.3: the reset waits for the line (the band in amber, the chip counts it); DELETE let go; it
    // lands on bar 42 (79.35) with one toast.
    if (at(77.9)) s.modifier = 1;
    if (at(78.3)) { s.last_control = uint16_t(Control::Master); ++s.press_seq; s.perf_reset_pending = 1; }
    if (at(78.6)) s.modifier = 0;
    if (at(79.36)) {
        s.perf_reset_pending = 0;
        ++s.perf_reset_seq;
        std::snprintf(s.toast, sizeof s.toast, "Perform reset");   // the engine's words (moves.cpp)
        ++s.toast_seq;
    }
    // D1: a project loaded from MENU while playing waits for the line two bars on (read, then
    // waiting), lands (tick()), and UNDO right after it swaps the set back at the line after next.
    auto queue_project = [&](const char* name, bool back, int bars) {
        std::snprintf(s.proj_queued_name, sizeof s.proj_queued_name, "%s", name);
        s.proj_queued = back ? 2 : 1;
        s.proj_queued_back = back;
        if (back) s.proj_undo_back = 0;
        s.proj_queued_bar = uint32_t(std::max<int64_t>(0, s.s16) / 16 + bars);
    };
    if (at(80.0)) queue_project("BROKEN BEAT", false, 2);   // lands on bar 44 (83.2)
    if (at(80.4)) s.proj_queued = 2;
    // LV29: its tempo glides in over the last bar (TEMPO GLIDE 1 BAR, publish()): the tempo page
    // latched 81.8-82.9 shows Q8 TEMPO GLIDE GLIDING, the header's TEMPO in amber.
    if (at(81.8)) s.click_page = 1;
    if (at(82.9)) s.click_page = 0;
    if (at(85.5)) queue_project(s.proj_back_name, true, 2);  // back on bar 47 (89.0)
    // The overlays, 90-102 s: the same project flow from the header, the band and the toasts. A
    // project load waits for the line while this one plays, lands; UNDO swaps the previous one back
    // at the next line; UNDO of an edit names what came back; SHIFT + UNDO (redo) flashes the key.
    // Bar lines (from 0): 46 at 89.03, 47 at 90.97, 48 at 92.90, 49 at 94.84, 50 at 96.77.
    auto press_ctl = [&](Control c) { s.last_control = uint16_t(c); ++s.press_seq; };
    auto engine_toast = [&](const char* text) { std::snprintf(s.toast, sizeof s.toast, "%s", text); ++s.toast_seq; };
    if (at(90.3)) {                                     // MENU, push on BROKEN BEAT: being read for the line
        queue_project("BROKEN BEAT", false, 2);         // the header: -> BROKEN BEAT · 49 in amber
        press_ctl(Control::JogPush);
    }
    if (at(90.7)) s.proj_queued = 2;                    // read: lands on bar 49 (92.90); UNDO then brings LIVE SET 12-12 back
    if (at(96.0)) {                                     // UNDO: the swap back waits for bar 51 (96.77)
        press_ctl(Control::Undo);
        queue_project(s.proj_back_name, true, 1);
        std::snprintf(s.toast, sizeof s.toast, "Undo: %.20s back at bar %u", s.proj_queued_name, unsigned(s.proj_queued_bar + 1));
        ++s.toast_seq;
    }
    if (at(98.5)) { press_ctl(Control::Undo); apply_command(Command{Cmd::Undo, 0, 0, 0, 0, 0, 0}); engine_toast("Undo: T7 CUTOFF 420Hz"); }
    // SHIFT held 100.0-102.0 (the map from 100.35); SHIFT + UNDO (redo) at 101.0: the UNDO key flashes
    // (press_seq), the toast names what came back.
    if (at(100.0)) s.shift = 1;
    if (at(101.0)) { press_ctl(Control::Undo); apply_command(Command{Cmd::Redo, 0, 0, 0, 0, 0, 0}); engine_toast("Redo: T7 CUTOFF 420Hz"); }
    if (at(102.0)) s.shift = 0;
    // STEP (NOTE), 103-109 s: a step held on the TRIG bank (its fields over their Q-Links), DELETE armed on the
    // track (D2), a track without locks (the steps take the lanes' room).
    if (at(103.0)) s.mode = Mode::Note;
    if (at(103.3)) { s.held_step = 11; s.held_track = 255; s.bank = 3; }   // step 12 held, bank TRIG
    touch(103.8, 104.8, 3);                                 // ... Q4 (MICRO) touched
    if (at(105.4)) { s.held_step = 255; s.bank = 1; }
    if (at(105.6)) s.modifier = 1;                         // DELETE + TRACK SELECT BASS: armed, waits
    if (at(105.75)) { s.del_armed = 2; s.del_index = uint8_t(s.sel); s.del_playing = 0; }
    if (at(106.7)) { s.del_armed = 0; s.modifier = 0; }    // ... let go: nothing deleted
    if (at(107.2)) { s.sel = 3; s.note_layout = 1; }   // HAT CL: no locks, nothing held; LV31: the drum layout (the pill)
    if (at(108.4)) { s.sel = 6; s.mode = Mode::StepSeq; s.note_layout = 0; }
    // SOUND and MIXER, 109-117 s. D4, the saved value (11-live-set-flow §5): SOUND shows where
    // SUSTAIN (turned at 109.3-110.5 s) and CUTOFF were saved; SHIFT + touch Q7 sends SUSTAIN back (a
    // SAVED receipt). MIXER: REV SIZE / WIDTH and BASS's level moved, then restored one by one.
    auto restore = [&](uint8_t kind, int track, int param) {
        ++s.restore_seq;
        s.restore_kind = kind;
        s.restore_track = uint8_t(track);
        s.restore_param = uint8_t(param);
    };
    if (at(109.0)) { s.mode = Mode::StepSeq; s.edit = 1; s.bank = 1; s.pool_free = 180; }   // the step pool runs low (SOUND's chip)
    if (at(111.0)) s.shift = 1;                           // SHIFT (let go before the map shows) ...
    touch(109.2, 110.6, 6);                               // Q7 turned (kTurns)
    touch(111.1, 111.6, 6);                               // ... + touch Q7: SUSTAIN back to the saved value
    if (at(111.1)) { s.trk[s.sel].params[14] = s.saved[s.sel][14]; restore(1, s.sel, 14); }
    if (at(111.3)) s.shift = 0;
    if (at(113.0)) { s.mode = Mode::Mixer; s.edit = 0; s.pool_free = 3712; }
    if (at(113.5)) { s.master[6] = std::clamp(s.saved_master[6] + 0.3f, 0.f, 1.f); s.master[7] = 0.85f; s.warmth = 0.62f;
                    s.trk[s.sel].level = s.trk[s.sel].params[7] = 0.9f; s.dirty = 1; }
    if (at(115.0)) { s.master[6] = s.saved_master[6]; restore(2, 0, 6); }
    if (at(116.0)) { s.trk[s.sel].level = s.trk[s.sel].params[7] = s.saved_level[s.sel]; restore(1, s.sel, kPVolume); }
    // Presets, 117-126 s (13 §5, the preset sheet): CHORDS on POLYWERK with WARM PAD; SHIFT + LOAD
    // while its list is still being read (the selected track's machine changed), the list arrives,
    // the jog moves the cursor over CHORUS, GLASS, DARK PAD (LV27: playing and heard, nothing loads), push
    // loads DARK PAD, Q1 turns CUTOFF (MODIFIED), the user preset GLASS PAD 2 is
    // loaded (a DELETE tap from --touch arms it, see DESIGN.md Tools), jog push keeps.
    if (at(117.0)) {
        s.mode = Mode::StepSeq; s.edit = 1; s.bank = 1; s.sel = 7;
        s.trk[7].machine = uint8_t(kPolyWerk);
        preset_load(s, 7, preset_find(s, "WARM PAD"), true);
        s.read_until = s.prev_t + 0.9;                     // the card is read until 117.9
    }
    if (at(117.4)) { press_ctl(Control::Load); apply_command(Command{Cmd::PresetBrowse, 7, 0, 0, 1, 0, 0}); }
    // The jog while CHORDS plays (LV27): the cursor walks CHORUS, GLASS, DARK PAD unheard (an amber
    // frame, PUSH LOADS); jog push at 119.45 loads DARK PAD.
    if (at(118.4) || at(118.8) || at(119.2)) apply_command(Command{Cmd::PresetStep, 7, 1, 0, 1, 0, 0});   // the jog
    if (at(119.45)) { press_ctl(Control::JogPush); apply_command(Command{Cmd::PresetBrowse, 7, 0, 0, 2, 0, 0}); }
    touch(119.6, 121.0, 0);                                // Q1 CUTOFF turned (kTurns): MODIFIED
    if (at(121.2)) apply_command(Command{Cmd::PresetLoad, 7, 0, 0, int16_t(preset_find(s, "GLASS PAD 2")), int32_t(s.preset_gen), 0});
    if (at(124.4)) { press_ctl(Control::JogPush); apply_command(Command{Cmd::PresetBrowse, 7, 0, 0, 0, 0, 0}); }
    // The PERFORM bank, the 8 scenes and MASTER's performance mixer, 126-140 s (pb_script).
    pb_script(s, a, b);
    // mbrowse: the browser's machine and sample levels, the MIDI machine, 140-160 s (mb_script).
    mb_script(s, a, b, [&](const Command& c) { apply_command(c); });
    // machines2: GRAIN, FM4 and WAVE POLY on SOUND, 160-172 s (m2_script).
    m2_script(s, a, b, [&](const Command& c) { apply_command(c); });
    // KS3, the kits block (172-191 s; docs/concept/21-kits-and-sections.md): CHAIN. The chain lands
    // a slot every 8 bars: BREAK (slot 04) on bar 89 (170.3), BUILD (slot 05) on bar 97 (185.8), so
    // the block's turns sit 16 s after the times they had when it began at 160 s, before BREAK's
    // landing. Slot 05 (BUILD, the next) held: Q1 turns REPEAT to x3, Q5 ENERGY +24 to +16 (the
    // strip and the OLEDs are its section); let go without a jump. C3 OUTRO's pad held (the pads on
    // bank C/D): Q1 gives bank C a new kit 3, then back to kit 2. BUILD lands on bar 97 (185.8)
    // playing 1 of 3, NEXT is BUILD again. Slot 08 (OUTRO) tapped at 187.0: the jump waits, kit 2 in
    // amber in the header; it lands on bar 99 (189.7) with kit 2. At 190.9 the sections and kits are
    // as at start again (the chain plays on from OUTRO).
    if (at(172.0)) { s.mode = Mode::Navigate; s.edit = 0; s.sel = 6; s.bank = 1; }
    if (at(176.5)) s.held_slot = 4;
    touch(176.7, 178.0, 0);
    auto turn = [&](int k, int slot, SectionField f, int d) {
        s.last_turn_t[k] = s.prev_t;
        apply_command(Command{Cmd::SectionSet, 0, 1, int16_t(f), int16_t(slot), d, 0});
    };
    if (at(176.95)) turn(0, 4, SectionField::Repeats, 1);
    if (at(177.35)) turn(0, 4, SectionField::Repeats, 1);
    touch(177.9, 178.9, 4);
    if (at(178.2)) turn(4, 4, SectionField::Energy, -4);
    if (at(178.5)) turn(4, 4, SectionField::Energy, -4);
    if (at(179.1)) s.held_slot = 255;
    if (at(180.0)) s.pattern_bank = 1;                    // RIGHT: the pads on bank C/D
    if (at(180.4)) s.held_pat = uint8_t(kOutro);
    if (at(181.0)) { s.last_turn_t[0] = s.prev_t; apply_command(Command{Cmd::KitSet, 0, 0, 1, 2, 1, 0}); }
    if (at(182.0)) { s.last_turn_t[0] = s.prev_t; apply_command(Command{Cmd::KitSet, 0, 0, 1, 2, -1, 0}); }
    if (at(182.6)) s.held_pat = 255;
    if (at(182.9)) s.pattern_bank = 0;
    if (at(187.0)) apply_command(Command{Cmd::ChainJump, 0, 0, 0, 7, 0, 0});   // slot 08: jump at the end (189.7)
    if (at(190.9)) { ks_reset(s); s.mode = Mode::StepSeq; s.edit = 0; s.sel = 6; s.bank = 1; }   // the sections and kits as at start
    // vary: MUTATE and GEN, 191-205 s (vd_script).
    vd_script(s, a, b, [&](const Command& c) { apply_command(c); }, [&](Control c) { s.last_control = uint16_t(c); ++s.press_seq; });
}

void Demo::tick(double t) {
    State& s = *s_;
    if (s.prev_t < 0) { s.prev_t = t; s.t_start = t; boot_t0_ = t; }
    s.now = t;
    if (s.jam_state == 2 && t >= s.jam_closed) s.jam_state = 0;   // JAM REC: the file is closed

    // Inputs from the UI first, exactly as the engine and surface thread would drain them.
    Command c;
    while (shm_->ui_to_engine.pop(c)) apply_command(c);
    ControlEvent e;
    while (shm_->ui_controls.pop(e)) apply_control(e);

    // Power-on variants: nothing happens until PLAY at kBootPlay; the script runs from there.
    if (boot_ && !booted_ && t - boot_t0_ >= kBootPlay) {
        apply_command(Command{Cmd::Play, 0, 0, 0, 0, 0, 0});
        s.restarted = 0;   // PLAY clears engine_restarted
        s.last_control = uint16_t(Control::Play);
        ++s.press_seq;
        booted_ = true;
    }
    const bool booting = boot_ && !booted_;
    // Script, on loop time; a wrap runs both pieces.
    const double la = std::fmod(s.prev_t, kLoop), lb = std::fmod(t, kLoop);
    if (t > s.prev_t && !booting) {
        if (lb >= la) script(la, lb);
        else { script(la, kLoop); script(-1e-9, lb); }
    }
    const double lt = lb;
    if (scripted_ && !booting) {
        // Crossfader sweep A -> B -> A in 49..60 s.
        if (lt >= 49.0 && lt < 60.0) s.xf = float(0.5 - 0.5 * std::cos(2 * kPi * (lt - 49.0) / 11.0));
        // D3: the physical fader travels 15 % -> 100 % (76.0 .. 78.0), picks up within 2 % of the
        // morph, then takes it back to A (78.4 .. 79.6).
        if (lt >= 76.0 && lt < 78.0 && s.fader_held) {
            const double k = (lt - 76.0) / 2.0;
            s.fader_pos = float(0.15 + 0.85 * (0.5 - 0.5 * std::cos(kPi * k)));
            if (s.fader_pos >= s.xf - 0.02f) s.fader_held = 0;
        }
        if (lt >= 78.4 && lt < 79.6) {
            s.fader_pos = float(0.5 + 0.5 * std::cos(kPi * (lt - 78.4) / 1.2));
            s.xf = s.fader_pos;
        }
        if (lt >= 79.6 && lt < 80.0 && s.fader_pos >= 0) { s.fader_pos = 0; s.xf = 0; }
        pb_frame(s, t, lt);
        // XY field circling.
        if (s.xy_on) {
            s.xy_x = float(0.5 + 0.32 * std::cos(lt * 1.7));
            s.xy_y = float(0.5 + 0.28 * std::sin(lt * 2.3));
        }
        // Scripted turns.
        for (const Turn& tu : kTurns) {
            if (lt < tu.t0 || lt >= tu.t1) continue;
            const int k = tu.knob;
            const float g = float(std::sin((lt - tu.t0) * tu.rate * 2 * kPi));
            Trk& tr = s.trk[s.sel];
            if (s.mode == Mode::Mixer) {
                Trk& mt = s.trk[k];
                if (s.turn_base[k] < 0) s.turn_base[k] = mt.level;
                mt.level = std::clamp(s.turn_base[k] + tu.amp * g, 0.f, 1.f);
                mt.params[7] = mt.level;
            } else {
                const int p = s.bank * 8 + k;
                if (s.held_step != 255) {
                    int slot = -1;
                    for (int l = 0; l < kMaxLocks; ++l) if (tr.lock_param[s.held_step][l] == p) slot = l;
                    for (int l = 0; l < kMaxLocks && slot < 0; ++l) if (tr.lock_param[s.held_step][l] < 0) {
                        slot = l; tr.lock_param[s.held_step][l] = int8_t(p);
                    }
                    if (s.turn_base[k] < 0) s.turn_base[k] = tr.params[p];
                    if (slot >= 0) tr.lock_value[s.held_step][slot] = std::clamp(s.turn_base[k] + tu.amp * std::fabs(g) + 0.1f, 0.f, 1.f);
                } else if (s.held_scene != 255) {
                    float& v = tr.scene[s.held_scene][p];
                    if (s.turn_base[k] < 0) s.turn_base[k] = v < 0 ? tr.params[p] : v;
                    v = std::clamp(s.turn_base[k] - tu.amp * std::fabs(g), 0.f, 1.f);
                } else {
                    if (s.turn_base[k] < 0) s.turn_base[k] = tr.params[p];
                    tr.params[p] = std::clamp(s.turn_base[k] + tu.amp * g, 0.f, 1.f);
                }
            }
            s.last_turn_t[k] = t;
            s.dirty = 1;   // a knob turn is an edit
        }
    }

    // Transport and sequencer.
    const double rate16 = s.bpm / 15.0;   // sixteenths per second
    if (s.playing) {
        const int64_t now16 = int64_t(std::floor((t - s.t_start) * rate16));
        for (int64_t k = s.s16 + 1; k <= now16; ++k) {
            const uint32_t trig_frame = uint32_t(uint64_t((s.t_start + double(k) / rate16) * kRate));
            // A project waiting for the line lands on its bar (D1); UNDO's swap back likewise.
            if (s.proj_queued && k == int64_t(s.proj_queued_bar) * 16) {
                if (!s.proj_queued_back) {   // UNDO now brings the previous one back
                    std::snprintf(s.proj_back_name, sizeof s.proj_back_name, "%s", s.project);
                    s.dirty = 0;
                }
                s.proj_undo_back = !s.proj_queued_back;
                std::snprintf(s.project, sizeof s.project, "%s", s.proj_queued_name);
                s.proj_queued = s.proj_queued_back = 0;
            }
            pb_step(s, k);   // a scene pick, the looper: on the bar line
            // Quantized mutes and solos land on the bar line.
            if (k % 16 == 0 && (s.pend_mute | s.pend_solo)) {
                for (int ti = 0; ti < s.track_count; ++ti) {
                    if (s.pend_mute >> ti & 1u) s.trk[ti].mute ^= 1;
                    if (s.pend_solo >> ti & 1u) s.trk[ti].solo ^= 1;
                }
                s.pend_mute = s.pend_solo = 0;
            }
            // Pattern queue: every 8 bars the next pattern is queued two bars ahead (scripted),
            // switches land on the pattern's cycle (its longest track in time: 2 bars, GROOVE 4).
            if (k % demo_cycle(s) == 0 && s.queued != 255) {
                s.pattern = s.queued;
                s.queued = 255;
                s.pat_start16 = k;
                if (s.chain_on && s.chain_len && s.chain_next >= 0 && s.chain[s.chain_next] == s.pattern) {
                    // KS3 (SQ7): the same slot again while its repeats last, else the next slot
                    // starts with its section's plays.
                    if (s.chain_next == s.chain_pos && s.rep_left > 0) --s.rep_left;
                    else { s.chain_pos = s.chain_next; s.rep_left = song_view::repeats(s.section[s.chain_pos]) - 1; }
                    s.chain_next = s.rep_left > 0 ? s.chain_pos : (s.chain_pos + 1) % s.chain_len;
                }
            }
            // Scripted: queue the next pattern at bar 7 beat 3 of every 8, so it lands on bar 9
            // (the chain's next slot while the chain is on).
            if (scripted_ && k % 128 == 104 && s.queued == 255 && !s.vd.hold_song) {
                if (s.chain_on && s.chain_len) s.queued = s.chain[s.chain_next % s.chain_len];
                else s.queued = s.pattern == 4 ? kOutro : s.pattern == kOutro ? 0 : (s.pattern + 1) % 5;
            }
            bool any_solo = false;
            for (auto& tr : s.trk) any_solo |= tr.solo != 0;
            for (int ti = 0; ti < s.track_count; ++ti) {
                Trk& tr = s.trk[ti];
                // SQ4: 1/2X and 1/4X step every second and fourth sixteenth, 2X two steps in one.
                const int len = trk_len(tr, s.pattern);
                const int64_t e16 = k - s.pat_start16;
                if (e16 % trk_div(tr) != 0) continue;
                for (int sub = 0; sub < (tr.speed == kSpeedX2 ? 2 : 1); ++sub) {
                    const int step = trk_step(tr, len, trk_elapsed(tr, e16, sub * 0.5), uint32_t(ti));
                    tr.step = step;
                    const bool audible = !tr.mute && (!any_solo || tr.solo);
                    const bool fill_hit = s.fill && ti == 1 && step % 2 == 1;
                    if ((tr.trig[s.pattern] >> step & 1u) || fill_hit) {
                        if (tr.prob[step] < 100 && hash01(uint32_t(k * 31 + ti)) * 100.f > float(tr.prob[step])) continue;
                        tr.last_trig = trig_frame;
                        if (audible) tr.env = std::max(tr.env, float(tr.vel[step]) / 127.f * tr.level);
                    }
                }
            }
            // Live recording: the player replays most of the line (notes), touched Q-Links write
            // motion on every step they pass; REC clears one cycle of the track, then overdubs.
            if (s.rec_mode) {
                const Trk& tr = s.trk[s.sel];
                if (s.rec_replace_left > 0 && --s.rec_replace_left == 0) s.rec_mode = 2;
                const bool trig = tr.trig[s.pattern] >> tr.step & 1u;
                const bool note = trig && hash01(uint32_t(k * 17 + 5)) < 0.8f;
                if (note || (trig && s.touched)) {   // motion locks land on trigs only
                    s.rec_written |= bit64(tr.step);
                    s.rec_last = uint8_t(tr.step);
                    ++s.rec_seq;
                    if (note) ++s.rec_notes;
                }
            }
        }
        s.s16 = std::max(s.s16, now16);
        s.frame = uint64_t((t - s.t_start) * kRate) + 4410;
    } else {
        s.frame += uint64_t((t - s.prev_t) * kRate);
    }

    // Meters.
    const float dt = float(std::clamp(t - s.prev_t, 0.0, 0.1));
    float sum = 0;
    for (auto& tr : s.trk) {
        tr.env *= std::exp(-dt / tr.tau);
        if (tr.env < 1e-4f) tr.env = 0;
        sum += tr.env * tr.env;
    }
    const float m = std::min(1.f, std::sqrt(sum) * 0.55f);
    s.mm[0] = std::max(m, s.mm[0] * std::exp(-dt * 8.f));
    s.mm[1] = std::max(m * 0.94f, s.mm[1] * std::exp(-dt * 8.f));
    for (float& v : s.mm) if (v < 1e-4f) v = 0;

    vd_tick(s);   // vary: EVOLVE on its bar lines
    s.prev_t = t;
    publish(t);
}

// The live review's rows (EngineView v28-v30). LV29: TEMPO GLIDE; BROKEN BEAT is at 126 BPM, the
// set at 124: the tempo glides over the bar before each swap (display only: the demo's clock stays
// at 124). SQ11: the swing grid and each track's share. LV34: motion lanes in the PERFORM / MASTER
// block (126-140 s): MACRO 1 and 6, MASTER FILTER and REVERB (the demo's names; lanes 10 and 12)
// recorded; MACRO 6 plays its move over the PERFORM bank, FILTER over MASTER; a REC pass
// 138.4-139.6 writes WARMTH (Q1 turned) and the perf FX lanes (GATE riding in).
void Demo::live_rows(const State& s, EngineView& ev, double t) {
    const double lt = std::fmod(t, kLoop);
    ev.tempo_glide = s.tempo_glide;
    ev.swing_grid = s.swing_grid;
    for (int i = 0; i < kDemoTracks; ++i) ev.track_swing[i] = uint8_t(100 - s.swing_off[i]);
    ev.motion_res = s.motion_res;
    if (!scripted_) return;
    struct Glide { double t0, t1; float from, to; };
    static constexpr Glide kGlide[] = {{81.27, 83.20, 124.f, 126.f}, {83.20, 87.07, 126.f, 126.f}, {87.07, 89.03, 126.f, 124.f},
                                       {90.97, 92.90, 124.f, 126.f}, {92.90, 96.00, 126.f, 126.f}, {96.00, 96.77, 126.f, 124.f}};
    for (const Glide& g : kGlide) {
        if (lt < g.t0 || lt >= g.t1) continue;
        const bool moves = g.from != g.to;
        if (moves && !s.tempo_glide) { ev.bpm = g.from; break; }   // OFF: the tempo jumps at the line
        ev.bpm = g.from + (g.to - g.from) * float((lt - g.t0) / (g.t1 - g.t0));
        ev.tempo_gliding = moves ? 1 : 0;
    }
    const auto bit = [](int lane) { return uint32_t(1) << lane; };
    const uint32_t fx = bit(kLanePerfFx) | bit(kLanePerfAmount);
    uint32_t lanes = 0, heard = 0, rec = 0;
    if (lt >= 126.0 && lt < 140.0) lanes |= bit(kLaneMacro0) | bit(kLaneMacro0 + 5) | bit(lane_of_master(4)) | bit(lane_of_master(6));
    if (lt >= 126.0 && lt < 134.2) heard |= bit(kLaneMacro0 + 5);
    if (lt >= 134.2 && lt < 140.0) heard |= bit(lane_of_master(4));
    if (lt >= 138.4 && lt < 139.6) rec |= bit(lane_of_master2(kM2Warmth)) | fx;
    if (lt >= 138.5 && lt < 140.0) lanes |= bit(lane_of_master2(kM2Warmth)) | fx;
    lanes &= ~s.motion_cleared;
    heard &= lanes;
    rec &= ~s.motion_cleared;
    ev.motion_lanes = lanes;
    ev.rec_lanes = rec;
    ev.lanes_heard = heard;
    if (heard & bit(kLaneMacro0 + 5)) ev.lane_value[kLaneMacro0 + 5] = float(0.45 + 0.25 * std::sin(2 * kPi * lt / 3.87));
    if (heard & bit(lane_of_master(4))) {
        const int l = lane_of_master(4);
        ev.lane_value[l] = float(0.5 + 0.3 * std::sin(2 * kPi * lt / 3.87));
        ParamView& pv = ev.master[4];
        pv.value = ev.lane_value[l];
        pv.locked_here = 1;
        format_param(pv.text, kMasterParams[4], pv.value);
    }
    if (rec) {   // the pass: REC adds (overdub), the hand on WARMTH
        ev.recording = 1;
        ev.rec_mode = 2;
        if (lt >= 138.5 && lt < 139.4) {
            ParamView& pv = ev.master2[0];
            pv.value = float(0.62 + 0.18 * std::sin(kPi * (lt - 138.5) / 0.9));
            std::snprintf(pv.text, sizeof pv.text, "%d%%", int(std::lround(pv.value * 100.f)));
        }
    }
}

void Demo::publish(double t) {
    State& s = *s_;
    static EngineView ev;   // ~12 KB, built in place, no per-frame allocation
    std::memset(&ev, 0, sizeof ev);
    ev.version = kViewVersion;
    if (pinned_ == 9) {   // MOD's page: MOD 1 a sine on the bar's FX rate, MOD 2 a free ramp at 1.3 Hz into a destination
        ev.sel_mod[0][0] = kModSine;
        ev.sel_mod[1][0] = kModRampDown;
        ev.sel_mod[1][1] = kModFree | kModRetrig;
        ev.sel_mod[1][2] = 70;
        ev.sel_mod[1][3] = uint8_t(int8_t(-38));
        ev.sel_mod[1][4] = 4;
    }
    if (pinned_ == 15) {   // GEN SONG: a score of seven sections, the drums and the bass locked
        ev.gen_have = 1;
        ev.gen_sections = 7;
        ev.gen_bars = 2;
        ev.gen_locked = 0x03;
        ev.gen_placed = 0x3f;
        const uint8_t dial[8] = {70, 45, 60, 55, 20, 30, 40, 25};
        for (int i = 0; i < 8; ++i) ev.gen_dial[i] = dial[i];
        ev.gen_dial[kSpineDialSections] = 7;
        ev.gen_dial[kSpineDialBars] = 1;
        ev.gen_dial[kSpineDialTarget] = kSpineTargetAuto;
        for (int r = 0; r < 7; ++r) {
            ev.gen_kind[r] = uint8_t(r);
            ev.gen_present[r] = uint8_t(r == 0 || r == 6 ? 0x07 : r == 3 ? 0x1f : 0x3f);
        }
        for (int p = 0; p < 6; ++p) ev.gen_part_track[p] = uint8_t(p);
    }
    ev.launch_quantize = kLaunchQuantizeDefault;   // kViewVersion 9: the header's quantize chip (1 BAR)
    // Note repeat (v17) and JAM REC (v19).
    ev.roll_rate = s.roll_rate;
    ev.repeat_pitch = s.repeat_pitch;
    ev.rolling_lo = uint32_t(s.rolling);
    ev.rolling_hi = uint32_t(s.rolling >> 32);
    ev.jam_state = s.jam_state;
    ev.jam_number = s.jam_number;
    ev.jam_seconds = s.jam_state == 1 ? uint32_t(std::max(0.0, t - s.jam_t0)) : s.jam_secs;
    ev.jam_dropped = s.jam_dropped;
    // MIDI clock (ST7, v20): the header's TEMPO legend. FOLLOW with a clock arriving over the PERFORM
    // bank block (127-139 s), so the shots of that block show the tempo coming from outside.
    {
        const double lt = std::fmod(t, kLoop);
        const bool ext = scripted_ && lt >= 127.0 && lt < 139.0;
        ev.clock_mode = uint8_t(ext ? kClockFollow : kClockInternal);
        ev.clock_in = ext ? 1 : 0;
    }
    // The open project (v7): the header's name and dot, the start card.
    std::snprintf(ev.project_name, sizeof ev.project_name, "%s", s.project);
    ev.project_dirty = s.dirty;
    ev.project_saved_time = s.saved_at;
    ev.recovery = s.recovery;
    ev.recovery_time = s.recovery ? kAutosaveAt : 0;
    ev.engine_restarted = ev.restart_autosave = ev.restart_was_playing = s.restarted;
    ev.proj_queued = s.proj_queued;
    ev.proj_queued_back = s.proj_queued_back;
    ev.proj_undo_back = s.proj_undo_back;
    std::memcpy(ev.proj_queued_name, s.proj_queued_name, sizeof ev.proj_queued_name);
    std::memcpy(ev.proj_back_name, s.proj_back_name, sizeof ev.proj_back_name);
    // BROKEN BEAT plays at 126 BPM (LV29: the glide into it, below); the set at the demo's 124.
    ev.proj_queued_bpm = s.proj_queued ? (std::strcmp(s.proj_queued_name, "BROKEN BEAT") ? s.bpm : 126.f) : 0.f;
    ev.proj_queued_bar = s.proj_queued_bar;
    if (s.playing) ev.launch_steps = float(16.0 - std::fmod(std::max(0.0, (t - s.t_start) * s.bpm / 15.0), 16.0));
    ev.pending_mute = s.pend_mute;
    ev.pending_solo = s.pend_solo;
    ev.mute_quantize = 2;
    ev.seq_publish = ++s.publish;
    ev.frame = s.frame;
    ev.bpm = s.bpm;
    ev.playing = s.playing;
    ev.recording = s.recording;
    ev.rec_mode = s.rec_mode;
    ev.rec_quantize = 1;   // 1/16
    ev.rec_track = uint8_t(s.sel);
    ev.rec_replace_left = uint8_t(s.rec_mode == 1 ? s.rec_replace_left : 0);
    if (s.rec_mode)
        for (int k = 0; k < 8; ++k)
            if (s.touched >> k & 1u) (k == s.rec_erase_knob ? ev.rec_motion_erase : ev.rec_motion) |= 1u << (s.bank * 8 + k);
    ev.rec_written64 = s.rec_mode ? s.rec_written : 0;
    ev.rec_written = uint32_t(ev.rec_written64);   // steps 1-32 for older readers
    ev.rec_pass_notes = s.rec_notes;
    ev.rec_last_step = s.rec_mode ? s.rec_last : 255;
    ev.rec_seq = s.rec_seq;
    ev.fill = s.fill;
    ev.repeat = s.repeat;
    ev.xy_on = s.xy_on;
    ev.pattern = uint8_t(s.pattern);
    ev.queued_pattern = uint8_t(s.queued);
    ev.pattern_used[0] = s.used[0];
    ev.pattern_used[1] = s.used[1];
    ev.pattern_used_mask = uint32_t(s.used[0] & 0xFFFFu);   // A1-B8 for older readers
    ev.step_count = uint8_t(kTrackSteps);
    ev.pattern_count = uint8_t(kPatternSlots);
    ev.pool_free = s.pool_free;
    ev.click_out = s.click_out;
    ev.click_out_main = 0;
    ev.perf_reset_pending = s.perf_reset_pending;   // LV30 (v27)
    ev.perf_reset_seq = s.perf_reset_seq;
    const int cyc = demo_cycle(s);
    const int64_t p16 = std::max<int64_t>(0, s.s16);
    // Where the clock is inside the sixteenth: 2X tracks play the second of their pair after half.
    const double now16 = s.playing ? std::max(0.0, (t - s.t_start) * s.bpm / 15.0) : 0.0;
    const double frac16 = now16 - std::floor(now16);
    ev.bar = uint32_t(p16 / 16);
    ev.beat = uint32_t((p16 / 4) % 4);
    ev.sixteenth = uint32_t(p16 % 4);
    ev.bar_phase = float(double((p16 - s.pat_start16) % cyc) / double(cyc));
    ev.crossfader = s.xf;
    ev.xy_x = s.xy_x;
    ev.xy_y = s.xy_y;
    ev.track_count = uint8_t(s.track_count);
    ev.selected_track = uint8_t(s.sel);
    ev.undo_depth = s.undo;
    ev.redo_depth = s.redo;
    bool any_solo = false;
    for (auto& tr : s.trk) any_solo |= tr.solo != 0;
    for (int ti = 0; ti < s.track_count; ++ti) {
        const Trk& tr = s.trk[ti];
        TrackView& v = ev.tracks[ti];
        copy_name(v.name, ti < kDemoTracks && s.renamed[ti][0] ? s.renamed[ti] : tr.name);
        v.named = 1;   // the demo's tracks all carry names
        v.colour = tr.colour;
        v.machine = tr.machine;
        v.mute = tr.mute;
        v.solo = tr.solo;
        const int len = trk_len(tr, s.pattern);
        v.length = uint8_t(len);
        int step = tr.step;
        if (tr.speed == kSpeedX2 && s.playing && s.s16 >= s.pat_start16)
            step = trk_step(tr, len, trk_elapsed(tr, s.s16 - s.pat_start16, frac16), uint32_t(ti));
        v.playing_step = s.playing && s.s16 >= 0 ? uint8_t(step) : 255;
        v.audible = !tr.mute && (!any_solo || tr.solo);
        // SQ3: all 64 steps in the 64-bit fields, steps 1-32 in the old ones.
        const uint64_t in_len = len >= 64 ? ~uint64_t(0) : bit64(len) - 1;
        uint64_t trig = tr.trig[s.pattern] & in_len, lock = 0, prob = 0;
        for (int st = 0; st < kTrackSteps; ++st) {
            if (tr.lock_param[st][0] >= 0 || tr.lock_param[st][1] >= 0) lock |= bit64(st);
            if (tr.prob[st] < 100) prob |= bit64(st);
        }
        ev.trig_mask64[ti] = trig;
        ev.lock_mask64[ti] = lock & (trig | (tr.long_pat == s.pattern ? tr.lock_only & in_len : 0));
        ev.prob_mask64[ti] = prob & trig;
        v.trig_mask = uint32_t(trig);
        v.lock_mask = uint32_t(lock & trig);
        v.prob_mask = uint32_t(prob & trig);
        std::memcpy(ev.velocity64[ti], tr.vel, kTrackSteps);
        std::memcpy(v.velocity, tr.vel, kMaxSteps);
        ev.track_speed[ti] = tr.speed;
        ev.track_mode[ti] = tr.mode;
        v.level = tr.level;
        v.meter = tr.env;
        v.last_trig_frame = tr.last_trig;
    }
    // Selected track parameters: stored value, scene morph, then the lock on the held / playing step.
    const Trk& sel = s.trk[s.sel];
    const int lock_step = s.held_step != 255 ? s.held_step : (s.playing ? sel.step : -1);
    for (int p = 0; p < kTrackParams; ++p) {
        ParamView& pv = ev.params[p];
        const char* name = sel.machine >= int(MachineId::Sampler) ? "" : p < 8 ? kMachineParams[sel.machine][p] : kBankParams[p / 8 - 1][p % 8];   // mbrowse: past SUBWERK, mb_param
        copy_name(pv.name, name);
        float v = sel.params[p];
        pv.base = v;
        const float a = sel.scene[0][p] < 0 ? v : sel.scene[0][p];
        const float b = sel.scene[1][p] < 0 ? v : sel.scene[1][p];
        v = a + (b - a) * s.xf;
        if (lock_step >= 0 && (sel.trig[s.pattern] >> lock_step & 1u || s.held_step != 255)) {
            for (int l = 0; l < kMaxLocks; ++l)
                if (sel.lock_param[lock_step][l] == p) { v = sel.lock_value[lock_step][l]; pv.locked_here = 1; }
        }
        pv.value = v;
        pv.bipolar = is_bipolar(name);
        format_param(pv.text, name, v);
        mb_param(s, p, v, pv);   // mbrowse: SAMPLER, MIDI: the engine's names and texts
        if (p == 0 && sel.machine == kPolyWerk) {   // the engine's 11 characters of the preset's name
            const int i = std::clamp(int(v * float(KERN_POLYWERK_PRESETS)), 0, KERN_POLYWERK_PRESETS - 1);
            std::snprintf(pv.text, sizeof pv.text, "%.11s", kPolyWerkPresetNames[i]);
        }
    }
    for (int i = 0; i < 8; ++i) {
        ParamView& pv = ev.master[i];
        copy_name(pv.name, kMasterParams[i]);
        pv.value = pv.base = s.master[i];
        pv.bipolar = is_bipolar(kMasterParams[i]);
        format_param(pv.text, kMasterParams[i], s.master[i]);
    }
    {   // MASTER 2 (v11): WARMTH on Q1, the other knobs unused.
        ParamView& pv = ev.master2[0];
        copy_name(pv.name, "WARMTH");
        pv.value = pv.base = s.warmth;
        std::snprintf(pv.text, sizeof pv.text, "%d%%", int(std::lround(s.warmth * 100.f)));
    }
    // D4 (v13): as saved. The demo's parameter table is its own, so on MIXER the selected track's
    // level, pan and sends stand in the engine's places (kPVolume, kPPan, kPDelay, kPReverb).
    std::memcpy(ev.saved_value, s.saved[s.sel], sizeof ev.saved_value);
    if (pinned_ == 3 || pinned_ == 6 || (pinned_ < 0 && s.mode == Mode::Mixer)) {
        ev.saved_value[kPVolume] = s.saved_level[s.sel];
        ev.saved_value[kPPan] = s.saved_pan[s.sel];
        ev.saved_value[kPDelay] = s.saved_send[0][s.sel];
        ev.saved_value[kPReverb] = s.saved_send[1][s.sel];
    }
    ev.saved_default = 1u << kPSteps;
    for (int i = 0; i < 8; ++i) {
        ev.saved_master[i] = s.saved_master[i];
        ev.saved_master2[i] = i == 0 ? s.saved_warmth : -1.f;
    }
    ev.saved_bpm = 124.f;
    ev.restore_seq = s.restore_seq;
    ev.restore_kind = s.restore_kind;
    ev.restore_track = s.restore_track;
    ev.restore_param = s.restore_param;
    ev.master_meter[0] = s.mm[0];
    ev.master_meter[1] = s.mm[1];
    // Scope: a sketch of the mix (kick sine burst, saw bass, hat noise) over ~12 ms.
    // Scope: a sketch of the mix over ~23 ms, phase-stable like a triggered scope: kick sine,
    // filtered saw bass (a few harmonics), chord partials, hat noise.
    const float kick = s.trk[0].env, bass = s.trk[6].env, hat = s.trk[3].env + s.trk[4].env;
    const float chords = s.trk[7].env;
    const float cut = sel.params[8];
    for (int i = 0; i < 256; ++i) {
        const float ph = float(i) / 256.f;
        float saw = 0;
        const int harm = 2 + int(cut * 10.f);
        for (int h = 1; h <= harm; ++h) saw += std::sin(float(2 * kPi) * ph * 1.2f * float(h)) / float(h);
        const float chord = std::sin(float(2 * kPi) * ph * 5.f) + 0.6f * std::sin(float(2 * kPi) * ph * 6.3f) +
                            0.4f * std::sin(float(2 * kPi) * ph * 7.5f);
        ev.scope[i] = kick * std::sin(float(2 * kPi) * ph * 1.1f) * 0.9f + bass * saw * 0.45f + chords * chord * 0.2f +
                      hat * (hash01(uint32_t(i * 7 + s.publish * 13)) - .5f) * 0.35f + 0.f;
        // (+ 0.f turns -0 into +0: a silent scope is then byte-identical between publishes.)
    }
    ev.cpu_load = 0.28f + 0.04f * float(std::sin(t * 0.7)) + 0.10f * (kick + bass) * 0.5f;
    ev.xruns = 0;
    std::memcpy(ev.toast, s.toast, sizeof ev.toast);
    ev.toast_seq = s.toast_seq;
    for (int ti = 0; ti < s.track_count; ++ti) {
        ev.pan[ti] = s.pan[ti];
        ev.send[0][ti] = s.send[0][ti];
        ev.send[1][ti] = s.send[1][ti];
    }
    pb_publish(s, ev, t);   // the STRATA port: 8 scenes, macros, the performance mixer
    ev.scene_pending = 255;
    // The live set flow (v12, v13): the crossfader pickup (D3), the next project and UNDO's way back (D1).
    ev.fader_pos = s.fader_pos;
    ev.fader_held_off = s.fader_held;
    if (s.proj_queued >= 2 && s.playing)
        ev.proj_queued_steps = float(std::max(0.0, double(s.proj_queued_bar) * 16.0 - (t - s.t_start) * s.bpm / 15.0));
    // Pattern identity (kViewVersion 5; all 128 since v23, A1-B8 in the old fields) and the switch
    // point: the pattern's cycle, its longest track in time (32 sixteenths, GROOVE 64).
    for (int p = 0; p < kPatternSlots; ++p) {
        std::memcpy(ev.pattern_names[p], s.pat_name[p], kPatternNameLen);
        ev.pattern_colours[p] = s.pat_col[p];
        if (p >= kPatterns) continue;
        std::memcpy(ev.pattern_name[p], s.pat_name[p], kPatternNameLen);
        ev.pattern_colour[p] = s.pat_col[p];
    }
    ev.cycle_steps = uint16_t(cyc);
    ev.cycle_len = uint8_t(std::min(cyc, 255));
    ev.switch_steps = float(cyc - (p16 - s.pat_start16) % cyc);
    ev.click_level = 0.7071f;
    // Appended detail (kViewVersion 2).
    ev.detail_flags = kDetailScenes | kDetailSteps | kDetailTrig;
    // Performance depth (v6).
    for (int ti = 0; ti < s.track_count; ++ti) {
        const Trk& tr = s.trk[ti];
        for (int st = 0; st < kTrackSteps; ++st) {
            if (tr.cond[st]) ev.cond_mask64[ti] |= bit64(st);
            if (tr.rtrg[st] > 1) ev.retrig_mask64[ti] |= bit64(st);
            if (tr.micro[st]) ev.micro_mask64[ti] |= bit64(st);
        }
        ev.cond_mask[ti] = uint32_t(ev.cond_mask64[ti]);
        ev.retrig_mask[ti] = uint32_t(ev.retrig_mask64[ti]);
        ev.micro_mask[ti] = uint32_t(ev.micro_mask64[ti]);
        if (tr.arp) ev.arp_mask |= uint64_t(1) << ti;
        ev.loop_count[ti] = uint16_t(s.s16 < 0 ? 0 : (s.s16 - s.pat_start16) / std::max<int>(1, trk_cycle16(tr, s.pattern)));
    }
    for (int st = 0; st < kTrackSteps; ++st) {
        ev.step_cond64[st] = sel.cond[st];
        ev.step_micro64[st] = sel.micro[st];
        ev.step_retrig64[st] = sel.rtrg[st];
        ev.step_retrig_rate64[st] = sel.rrate[st];
        ev.step_retrig_ramp64[st] = sel.rramp[st];
        ev.step_length64[st] = sel.glen[st];
        if (st >= kMaxSteps) continue;
        ev.step_cond[st] = sel.cond[st];
        ev.step_micro[st] = sel.micro[st];
        ev.step_retrig[st] = sel.rtrg[st];
        ev.step_retrig_rate[st] = sel.rrate[st];
        ev.step_retrig_ramp[st] = sel.rramp[st];
        ev.step_length[st] = sel.glen[st];
    }
    ev.arp_on = sel.arp;
    ev.arp_mode = s.arp_mode; ev.arp_rate = s.arp_rate; ev.arp_octaves = s.arp_oct; ev.arp_gate = s.arp_gate;
    ev.arp_latch = s.arp_latch;
    ev.arp_held_count = s.arp_count;
    std::memcpy(ev.arp_notes, s.arp_notes, sizeof ev.arp_notes);
    if (sel.arp && s.playing && s.s16 >= 0) {
        // UPDOWN over the held notes and octaves at 1/16: what the arp plays this sixteenth.
        const int n = s.arp_count * std::max<int>(1, s.arp_oct), period = std::max(1, 2 * n - 2);
        int i = int(s.s16 % period);
        if (i >= n) i = period - i;
        ev.arp_index = uint8_t(i);
        ev.arp_last_note = uint8_t(s.arp_notes[i % s.arp_count] + 12 * (i / s.arp_count));
    } else {
        ev.arp_index = ev.arp_last_note = 255;
    }
    ev.chain_on = s.chain_on;
    ev.chain_len = uint8_t(s.chain_len);
    ev.chain_pos = uint8_t(s.chain_pos < 0 ? 255 : s.chain_pos);
    ev.chain_next = uint8_t(s.chain_len ? s.chain_next : 255);
    std::memcpy(ev.chain, s.chain, sizeof ev.chain);
    // KS3 (v34): the kits (the live one follows the playing pattern's bank) and the sections.
    std::memcpy(ev.bank_kit, s.bank_kit, sizeof ev.bank_kit);
    ev.kit_live = uint8_t(s.bank_kit[pattern_kit_bank(s.pattern)] % kKits);
    ev.kits_used = uint16_t(1u << ev.kit_live);
    for (int b = 0; b < kKitBanks; ++b) ev.kits_used = uint16_t(ev.kits_used | (1u << (s.bank_kit[b] % kKits)));
    std::memcpy(ev.section, s.section, sizeof ev.section);
    ev.chain_rep_left = uint8_t(s.chain_pos >= 0 ? std::clamp(s.rep_left, 0, 255) : 0);
    for (int sc = 0; sc < kScenes; ++sc)
        for (int p = 0; p < kTrackParams; ++p) ev.scene_value[sc][p] = sel.scene[sc][p];
    for (int st = 0; st < kTrackSteps; ++st) {
        ev.step_note64[st] = sel.note[st];
        ev.step_prob64[st] = sel.prob[st];
        for (int l = 0; l < kMaxLocks; ++l) {
            ev.lock_param64[st][l] = sel.lock_param[st][l];
            ev.lock_value64[st][l] = sel.lock_value[st][l];
        }
        if (st >= kMaxSteps) continue;
        ev.step_note[st] = sel.note[st];
        ev.step_prob[st] = sel.prob[st];
        for (int l = 0; l < kMaxLocks; ++l) {
            ev.lock_param[st][l] = sel.lock_param[st][l];
            ev.lock_value[st][l] = sel.lock_value[st][l];
        }
    }
    // Presets (v18): the selected track's list (POLYWERK's in the demo; other machines name their
    // sound only), being read until read_until, a write on the card until busy_until.
    {
        const int st = s.sel;
        const bool pw = s.trk[st].machine == kPolyWerk, reading = pw && t < s.read_until;
        ev.preset_track = uint8_t(st);
        ev.preset_browsing = s.browsing && s.browse_track == st;
        ev.preset_busy = t < s.busy_until;
        ev.preset_gen = s.preset_gen;
        ev.preset_seq = s.preset_seq;
        std::memcpy(ev.preset_name, s.preset_name[st], kPresetNameLen);
        ev.preset_current = -1;
        if (reading) {
            ev.preset_machine = 255;
        } else if (!pw) {
            ev.preset_machine = s.trk[st].machine;
        } else {
            ev.preset_machine = uint8_t(kPolyWerk);
            const int n = std::min(preset_count(s), kPresetListMax);
            ev.preset_count = uint16_t(n);
            ev.preset_factory = KERN_POLYWERK_PRESETS;
            for (int i = 0; i < n; ++i) {
                PresetEntry& e = ev.preset[i];
                std::snprintf(e.name, sizeof e.name, "%.17s", preset_entry_name(s, i));
                const char* cat = preset_entry_cat(s, i);
                int ci = 0;
                while (ci < ev.preset_ncat && strncasecmp(ev.preset_cat[ci], cat, kPresetCatLen - 1) != 0) ++ci;   // 11 characters, as the view holds
                if (ci == ev.preset_ncat && ci < kPresetCategoriesMax) std::snprintf(ev.preset_cat[ev.preset_ncat++], kPresetCatLen, "%.11s", cat);
                e.category = uint8_t(std::min(ci, kPresetCategoriesMax - 1));
                e.flags = i >= KERN_POLYWERK_PRESETS ? kPresetEntryUser : 0;
            }
            ev.preset_current = int16_t(s.preset_cur[st]);
            const bool browse = s.browsing && s.browse_track == st;
            ev.preset_quiet = browse && s.playing && !s.trk[st].mute ? 1 : 0;
            ev.preset_cursor = int16_t(browse && s.browse_cursor >= 0 && s.browse_cursor < n ? s.browse_cursor : s.preset_cur[st]);
            for (int p = 0; p < 15; ++p)
                if (std::fabs(s.trk[st].params[p] - s.preset_params[st][p]) > 0.004f) ev.preset_modified = 1;
            if (ev.preset_current < 0) ev.preset_modified = 0;
        }
    }
    mb_tick(s, t);            // mbrowse: the card's samples, SAMPLER and MIDI presets
    mb_publish(s, ev, t);
    mb_publish_lists(s, ev);   // v33
    vd_publish(s, ev);        // vary: MUTATE and GEN (v32)
    sc_publish(s, ev, t);     // the screens' block (v50)
    live_rows(s, ev, t);      // LV29, SQ11, LV34 (v28-v30)
    shm_->engine.write(ev);

    SurfaceView sv{};
    sv.seq_publish = s.publish;
    Mode mode = s.mode;
    uint8_t edit = s.edit;
    if (pinned_ == 0 && (mode == Mode::Note || mode == Mode::Mixer || mode == Mode::Master)) mode = Mode::StepSeq;
    if (pinned_ == 0) edit = 0;
    if (pinned_ == 1) { mode = Mode::Note; edit = 0; }
    if (pinned_ == 2) { mode = Mode::StepSeq; edit = 1; }
    if (pinned_ == 3) { mode = mode == Mode::Master ? Mode::Master : Mode::Mixer; edit = 0; }   // MASTER: the MASTER view
    if (pinned_ == 4) { mode = Mode::Navigate; edit = 0; }
    if (pinned_ == 5) { mode = Mode::Clip; edit = 0; }
    if (pinned_ == 6) { mode = Mode::Mixer; edit = 0; }
    if (pinned_ == 7) { mode = Mode::Master; edit = 0; }
    if (pinned_ == 8 || pinned_ == 9 || pinned_ >= 10) { mode = Mode::StepSeq; edit = 0; }
    sv.mode = sv.peek = mode;
    if (pinned_ < 0 && s.peek >= 0) sv.peek = Mode(s.peek);
    sv.modifier = s.modifier;
    sv.edit_held = s.edit_held;
    sv.knobs_held = s.knobs_held;
    sv.note_repeat = uint8_t(s.note_repeat || s.rolling ? 1 : 0);
    sv.edit = edit;
    sv.assign = Assign::Mute;
    sv.shift = s.shift;
    sv.qlink_bank = s.bank;
    sv.track_bank = s.track_bank;
    sv.knob_page = sv.peek == Mode::Mixer ? 1 : (sv.peek == Mode::Master || sv.peek == Mode::XyFx) ? 2 : 0;
    if (s.held_step != 255 && s.bank == 3) sv.knob_page = 6;   // TRIG bank with a step held
    if (s.arp_held) sv.knob_page = 7;
    if (s.rec_page) sv.knob_page = 8;
    if (s.click_page) sv.knob_page = 5;
    if (s.note_page) sv.knob_page = 3;
    sv.rec_page = s.rec_page;
    sv.settings_latched = uint8_t(s.rec_page || s.click_page || s.note_page);
    sv.trig_page = s.trig_page;
    sv.arp_held = s.arp_held;
    sv.held_pattern = s.held_pat;   // KS3: a pattern pad held (the kits block)
    sv.held_slot = s.held_slot;     // KS3: a chain slot held (255 none)
    sv.chain_edit = s.chain_edit;
    sv.mixer_page = pinned_ == 6 ? 6 : s.mixer_page;
    if (pinned_ == 7) { sv.knob_page = 11; sv.settings_latched = 1; }   // RESAMPLE's page (SHIFT + MASTER)
    if (pinned_ == 8) { sv.knob_page = 15; sv.settings_latched = 1; }   // SAMPLE EDIT's page (SHIFT + EDIT)
    if (pinned_ == 9) { sv.knob_page = 16; sv.settings_latched = 1; }   // MOD's page (SHIFT + MIXER)
    if (pinned_ >= 10) {   // UI40: NOTE, TEMPO, CLICK, ARP, RECORD (latched, TEMPO and the held ones too) and GEN SONG
        static constexpr uint8_t kPg[6] = {3, 4, 5, 7, 8, 18};
        sv.knob_page = kPg[std::min(pinned_ - 10, 5)];
        sv.settings_latched = 1;
    }
    sv.held_steps64 = s.held_step != 255 ? bit64(s.held_step) : 0u;
    sv.held_steps = uint32_t(sv.held_steps64);   // steps 1-32 for older readers
    sv.step_page = s.step_page;
    sv.pattern_page = s.pattern_page;
    sv.pattern_bank = s.pattern_bank;
    sv.note_layout = s.note_layout;   // LV31 (v27)
    sv.held_steps_track = s.held_step != 255 ? uint8_t(s.sel) : uint8_t(255);
    sv.copy_source = sv.menu_armed = 255;
    sv.del_armed = s.del_armed;   // D2
    sv.del_armed_index = s.del_index;
    sv.del_armed_playing = s.del_playing;
    if (s.modifier & 2) sv.copy_source = s.copy_src;
    sv.held_step = s.held_step;
    sv.held_track = s.held_track;
    sv.held_scene = s.held_scene;
    sv.qlink_touched = s.touched;
    sv.last_control = s.last_control;
    sv.press_seq = s.press_seq;
    pb_surface(s, sv);   // the PERFORM bank on the knobs, MASTER 2
    vd_surface(s, sv);   // vary: a MUTATE / GEN pad held (knob_page 10)
    for (int k = 0; k < 8; ++k) sv.qlink_last_turn_s[k] = float(std::max(0.0, t - s.last_turn_t[k]));
    static SurfaceView prev_sv{};
    // The surface thread publishes on change only; the turn timers alone do not count.
    SurfaceView cmp = sv;
    cmp.seq_publish = prev_sv.seq_publish;
    std::memcpy(cmp.qlink_last_turn_s, prev_sv.qlink_last_turn_s, sizeof cmp.qlink_last_turn_s);
    bool recent_turn = false;
    for (int k = 0; k < 8; ++k) recent_turn |= sv.qlink_last_turn_s[k] < 1.5f;
    if (recent_turn || std::memcmp(&cmp, &prev_sv, sizeof sv) != 0) {
        shm_->surface.write(sv);
        prev_sv = sv;
    }
    shm_->header.heartbeat.store(++s.hb, std::memory_order_relaxed);
}

}  // namespace kern::ui
