// KERN: the inserts of the factory presets (docs/concept/13-presets.md §8, FX7b).
//
// A sound's character often lives in its inserts: the drive on an acid line, the chorus on a pad, the
// transient shaper that makes a kick tight. Every factory preset of a machine that makes sound says
// what its two inserts are, as references into the factory effect presets (core/fx_presets.cpp), so a
// byte lives in one place and the picker's names ("WARM", "DOTTED PING-PONG") mean the same here.
//
//   "drive/CRUNCH"        the DRIVE type's factory preset CRUNCH, its own MIX
//   "digital/EIGHTH@30"   the same with MIX 30 (a delay under the sound rather than beside it; a
//                         processor at 40 is parallel: the dry sound keeps its body)
//   nullptr               the insert is OFF
//
// A preset with no row has both inserts OFF: loading it clears them, the same as a row that says
// {nullptr, nullptr}. The rows say it for the ones that matter.
//
// Level. A saturator or a chorus at full MIX adds level (a tape saturation on a -19 LUFS bass is +6 dB), and
// the factory presets are levelled to within 1.5 dB of their machine's anchor (13 §5). So a row may carry a
// trim, in tenths of a dB, taken off the preset's own LEVEL (the drums' LEVEL, the voice's LVL of the
// others; square law, core/presets_factory.cpp says how they were set) so that the preset with its inserts
// is as loud as it was without: `preset_probe --compare` measures it, and the trims below are its
// answers. Machines that play samples and the two Werk synths have no such knob; their inserts are kept
// to a mix that adds under 2 dB.
//
// Cost. Inserts come out of the FX budget (20 % of the block, core/fx_budget.hpp), so these are
// the cheap ones: cost class S nearly everywhere (drive, tape saturation, crush, EQ, compressor,
// transient, chorus, ensemble, flanger, tremolo, ring, the clean DIGITAL delay), M only where the
// sound is that effect (DISTORT, DUB, PHASER, TAPE). Never a reverb: those are heavy inserts, a pool
// of four for the whole project; a reverb belongs on a return (the stock send B, RETURN A-D).
//
// POLYWERK and SUBWERK have 205 and 108 presets, each the PRESET knob at one index: they get their
// inserts from the preset's category and a few words in its name (werk_rule), not a row each.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "fx_presets.hpp"
#include "presets_factory.hpp"

namespace kern {

namespace {

struct Row {
    const char* name;
    const char* a;   // INSERT 1
    const char* b;   // INSERT 2
    int8_t trim = 0; // tenths of a dB on the preset's own LEVEL, to keep its loudness with the inserts on
};

constexpr const char* N = nullptr;

// --- KICK -----------------------------------------------------------------------------------------
// The kicks that are driven in the machine take a little parallel saturation or a shaper, not more of
// the same; the long soft ones are left alone.
constexpr Row kKick[] = {
    {"PUNCH KICK", N, N},
    {"SUB KICK", N, N},
    {"TECHNO", "tapesat/GLUE@35", N, -45},
    {"WAREHOUSE", "drive/WARM@40", N, -47},
    {"MINIMAL", "transient/TIGHTEN", N, 6},
    {"FAT", "tapesat/HOT TAPE@35", N, -11},
    {"HEAVY", "distort/CLIP@30", N},
    {"TIGHT", "transient/TIGHTEN", N, 8},
    {"DEEP", "tapesat/WARM@35", N, -26},
    {"SOFT", "eq/WARM", N, -33},
    {"PUNCH", "transient/PUNCH", N, -53},
    {"HARD", "distort/FOLDER@30", N, 76},
    {"DIST", "distort/FUZZ@30", N, -41},
    {"BOOM", "tapesat/WARM@35", N, -31},
    {"RUMBLE", N, N},
};

// --- SNARE ----------------------------------------------------------------------------------------
constexpr Row kSnare[] = {
    {"CRISP SNARE", N, N},
    {"SOFT SNARE", N, N},
    {"TIGHT", "transient/PUNCH", N, -45},
    {"RIM SNARE", N, N},
    {"DIRTY", "crush/GRIT@50", "transient/PUNCH", -31},
    {"CLAP", N, N},
    {"TECHNO CLAP", "digital/SLAPBACK@25", N, -9},
    {"BIG CLAP", "tapesat/GLUE@35", "digital/SLAPBACK@30", -23},
    {"SHORT CLAP", "transient/TIGHTEN", N, 1},
    {"DARK CLAP", "eq/WARM", N, 1},
    {"NOISE HAT", N, N},
    {"NOISE OPEN", "eq/AIR", N, -43},
    {"WASH", "eq/LOW CUT", "digital/DARK EIGHTH@35", -13},
};

// --- HAT ------------------------------------------------------------------------------------------
constexpr Row kHat[] = {
    {"SIZZLE", "eq/AIR", N, -19},
    {"TRASH", "crush/GRIT@40", N, 2},
    {"SHIMMER", "digital/DARK EIGHTH@30", N, -11},
};

// --- PERC -----------------------------------------------------------------------------------------
constexpr Row kPerc[] = {
    {"DUB TOM", "digital/DOTTED PING-PONG@35", N, -8},
    {"METAL", "ring/METALLIC@30", N, 24},
    {"BELL", "digital/DOTTED PING-PONG@30", N, -10},
    {"CHIME", "digital/EIGHTH@30", "chorus/SUBTLE", -76},
    {"BLIP", "digital/EIGHTH@35", N, -31},
    {"ZAP", "digital/DOTTED PING-PONG@40", N, -27},
};

// --- VA (mono) ------------------------------------------------------------------------------------
constexpr Row kVa[] = {
    {"ROLL", N, N},   // the default sound of a new track (a test holds it so)
    {"FAT BASS", "tapesat/GLUE@35", N, -26},
    {"REESE", "chorus/WIDE SLOW@50", "drive/SOFT SATURATION@40", -54},
    {"RUBBER", "autofilt/ENVELOPE@60", N, 51},
    {"GLIDE BASS", "tapesat/WARM@35", N, -28},
    {"DUB BASS", "tapesat/WARM@35", N, -31},
    {"GROWL", "distort/FOLDER@30", N, -97},
    {"SUB", N, N},
    {"ACID", "drive/CRUNCH@40", "digital/DOTTED PING-PONG@25", -89},
    {"ACID SQUARE", "distort/CLIP@30", "digital/EIGHTH@25", -99},
    {"PLUCK", "digital/DOTTED PING-PONG@35", "chorus/SUBTLE", -48},
    {"LEAD", "digital/DOTTED PING-PONG@35", "chorus/SUBTLE", -51},
    {"SYNC LEAD", "drive/CRUNCH@35", "digital/EIGHTH@30", -99},
    {"DRONE", "ensemble/SLOW SWIRL@50", "tapesat/WARM@35", -53},
};

// --- VA POLY --------------------------------------------------------------------------------------
constexpr Row kVaPoly[] = {
    {"TECHNO STAB", "digital/DOTTED PING-PONG@35", N, -9},
    {"DUB STAB", "dub/DUB ECHO@35", N, -32},
    {"DUB CHORD", "dub/DUB DOTTED@35", "chorus/LUSH@40", -45},
    {"RAVE", "chorus/LUSH", "digital/EIGHTH@30", -65},
    {"HOOVER", "flanger/SLOW SWEEP@50", "drive/HOT@40", -63},
    {"PLUCK", "digital/DOTTED PING-PONG@35", N, -9},
    {"KEYS", "chorus/SUBTLE", N, -46},
    {"ORGAN", "tremolo/SOFT", "drive/WARM@30", -33},
    {"BRASS", "tapesat/WARM@35", "chorus/SUBTLE", -75},
    {"PAD", "chorus/LUSH", N, -29},
    {"WARM PAD", "ensemble/SLOW SWIRL", N, -33},
    {"STRINGS", "ensemble/STRING ENSEMBLE", N, -32},
    {"SWELL", "ensemble/SLOW SWIRL", "digital/QUARTER WASH@30", -36},
};

// --- SAMPLER, LOOP, GRAIN -------------------------------------------------------------------------
constexpr Row kSampler[] = {
    {"TIGHT HIT", "transient/TIGHTEN", N},
    {"LOW + DUSTY", "vinyl/DUSTY", "tapesat/WARM@35"},
    {"CUE CHOPS", "transient/PUNCH", N},
    {"REV CHOPS", "digital/EIGHTH@30", N},
    {"KEYS", "chorus/SUBTLE", N},
    {"SUSTAIN", "tapesat/WARM@35", N},
    {"PAD SWELL", "ensemble/SLOW SWIRL", N},
    {"REVERSE", "digital/QUARTER WASH@40", N},
};

constexpr Row kLoop[] = {
    {"TIGHT BREAK", "tapesat/GLUE@35", N},
    {"CHOP GATE", "comp/PUNCH", N},
    {"ONE BAR", "tapesat/GLUE@35", N},
    {"OCTAVE DOWN", "tapesat/WARM@35", N},
    {"TURNTABLE", "vinyl/OLD RECORD", N},
    {"REVERSE", "digital/EIGHTH@30", N},
    {"STRETCH PAD", "ensemble/SLOW SWIRL", N},
    {"VOCAL", "digital/SLAPBACK@25", "doubler/VOCAL DOUBLE@40"},
};

constexpr Row kGrain[] = {
    {"FREEZE", "ensemble/SLOW SWIRL@50", N},
    {"STRETCH", "chorus/WIDE SLOW", N},
    {"SHIMMER", "digital/DOTTED PING-PONG@40", N},
    {"CHORUS PAD", "ensemble/STRING ENSEMBLE", N},
    {"LOW CLOUD", "tapesat/WARM@35", N},
    {"SCATTER", "digital/DOTTED PING-PONG@35", N},
    {"DUST", "vinyl/DUSTY", N},
    {"BUZZ", "crush/LO-FI@50", N},
    {"REVERSE BED", "digital/QUARTER WASH@35", N},
};

// --- WAVE (mono), WAVE POLY, FM4 ------------------------------------------------------------------
constexpr Row kWave[] = {
    {"SWEEP", "drive/WARM@40", N, -50},
    {"RESO", "drive/CRUNCH@40", N, -78},
    {"GROWL", "distort/FOLDER@30", N, -86},
    {"FORMANT", "digital/DOTTED PING-PONG@30", N, -3},
    {"DIGI", "digital/EIGHTH@30", "chorus/SUBTLE", -32},
    {"VOWEL", "digital/DOTTED PING-PONG@30", N, -3},
    {"WARP", "distort/CLIP@30", N, -65},
    {"FM BASS", "tapesat/WARM@35", N, -29},
    {"ACID", "drive/CRUNCH@40", "digital/DOTTED PING-PONG@25", -89},
    {"HARM BASS", "tapesat/WARM@35", N, -30},
    {"FOLD", "digital/DOTTED PING-PONG@30", "drive/WARM@30", -42},
    {"TINE", "digital/DOTTED PING-PONG@35", "chorus/SUBTLE", -49},
    {"SCAN LEAD", "digital/DOTTED PING-PONG@35", N, -2},
    {"WOBBLE", "tapesat/WARM@35", N, -29},
    {"TALK BASS", "autofilt/BAND WAH@40", N, 53},
    {"PWM LEAD", "chorus/LUSH", "digital/DOTTED PING-PONG@30", -31},
    {"DIGI ARP", "digital/DOTTED PING-PONG@40", N, -1},
    {"PLUCK SWEEP", "digital/EIGHTH@35", N, -12},
    {"SYNC LEAD", "drive/CRUNCH@35", "digital/EIGHTH@30", -90},
};

constexpr Row kWavePoly[] = {
    {"PAD", "chorus/LUSH", N, -26},
    {"E-PIANO", "chorus/SUBTLE", "tapesat/WARM@35", -74},
    {"BELL", "digital/DOTTED PING-PONG@40", N, -8},
    {"MALLET", "digital/EIGHTH@30", N, -19},
    {"PLUCK", "digital/DOTTED PING-PONG@35", N, -7},
    {"CHOIR", "ensemble/SLOW SWIRL", N, -27},
    {"PWM PAD", "chorus/WIDE SLOW", N, -35},
    {"GLASS", "digital/QUARTER WASH@30", "chorus/SUBTLE", -39},
    {"DIGI PAD", "ensemble/BRIGHT", N, -31},
    {"RESO PAD", "phaser/SLOW PHASE@50", N, 26},
    {"STAB", "digital/DOTTED PING-PONG@35", N, -9},
    {"VOX STAB", "digital/EIGHTH@30", "chorus/SUBTLE", -65},
    {"DRIFT", "ensemble/SLOW SWIRL@50", "tapesat/WARM@35", -47},
    {"SWIRL", "phaser/SWIRL@60", N, 41},
    {"SWEEP PAD", "chorus/LUSH", "digital/QUARTER WASH@25", -28},
    {"FM KEYS", "chorus/SUBTLE", N, -37},
    {"GROWL STAB", "distort/FOLDER@30", "digital/EIGHTH@30", -45},
    {"DIGI STAB", "digital/DOTTED PING-PONG@35", N, -9},
};

constexpr Row kFm4[] = {
    {"E-PIANO", "chorus/SUBTLE", "tapesat/WARM@35", -64},
    {"BELL", "digital/DOTTED PING-PONG@40", N, -7},
    {"CHIME", "digital/EIGHTH@35", "chorus/SUBTLE", -63},
    {"MALLET", "digital/EIGHTH@30", N, -14},
    {"GLASS", "digital/QUARTER WASH@35", N, -19},
    {"FM BASS", "tapesat/WARM@35", N, -25},
    {"ORGAN", "tremolo/SOFT", "drive/WARM@30", -34},
    {"BRASS", "tapesat/WARM@35", "chorus/SUBTLE", -57},
    {"PAD", "chorus/LUSH", N, -37},
    {"DRONE", "ensemble/SLOW SWIRL@50", N, 1},
    {"BLIP", "digital/EIGHTH@35", N, -27},
    {"DUB STAB", "dub/DUB ECHO@35", N, -34},
    {"TINE EP", "chorus/SUBTLE", "tapesat/WARM@35", -71},
    {"GLASS BASS", "tapesat/GLUE@35", N, -26},
    {"METAL STAB", "ring/METALLIC@30", "digital/EIGHTH@30", -2},
    {"DIGI CHORD", "chorus/LUSH", "digital/DOTTED PING-PONG@30", -41},
};

// --- the keys machines, ACID ----------------------------------------------------------------------
constexpr Row kEpiano[] = {
    {"MELLOW TINE", "chorus/SUBTLE", N, -40},
    {"SUITCASE", "chorus/LUSH", "tapesat/WARM@35", -65},
    {"DYNO", "tremolo/AUTO-PAN@60", "tapesat/WARM@35", -16},
    {"TINE BELLS", "digital/DOTTED PING-PONG@30", N, -3},
    {"WURLY", "tremolo/SOFT", "drive/WARM@30", -32},
    {"WURLY BARK", "drive/CRUNCH@40", "tremolo/SOFT", -63},
    {"REED STAB", "digital/EIGHTH@30", "chorus/SUBTLE", -61},
    {"LOFI TINE", "vinyl/OLD RECORD", "crush/LO-FI@40"},
    {"TINE PAD", "ensemble/SLOW SWIRL", N, -19},
    {"SOFT KEYS", "chorus/SUBTLE", N, -43},
    {"BASS EP", "tapesat/WARM@35", N, -30},
    {"SOUL STAB", "chorus/SUBTLE", "digital/EIGHTH@30", -54},
};

constexpr Row kStrings[] = {
    {"SOLINA", "ensemble/STRING ENSEMBLE", N, -34},
    {"VIOLINS", "ensemble/SLOW SWIRL", N, -28},
    {"CELLOS", "ensemble/TWO VOICES", N, -43},
    {"SLOW PAD", "ensemble/SLOW SWIRL", "digital/QUARTER WASH@25", -36},
    {"STACCATO", "digital/EIGHTH@30", N, -14},
    {"ARP STRINGS", "ensemble/STRING ENSEMBLE", "digital/DOTTED PING-PONG@30", -32},
    {"VINTAGE", "ensemble/STRING ENSEMBLE", "tapesat/WARM@35", -50},
    {"STRING BED", "ensemble/SLOW SWIRL", N, -20},
    {"DARK ENSEMBLE", "ensemble/SLOW SWIRL@50", "eq/WARM", -33},
    {"MINOR NINTH", "ensemble/STRING ENSEMBLE", "digital/QUARTER WASH@30", -35},
};

constexpr Row kAcid[] = {
    {"ACID CLASSIC", "drive/CRUNCH@40", "digital/DOTTED PING-PONG@25", -92},
    {"SQUELCH", "drive/CRUNCH@40", "digital/EIGHTH@25", -104},
    {"SQUARE ACID", "distort/CLIP@30", "digital/EIGHTH@25", -110},
    {"DEEP ACID", "tapesat/WARM@35", N, -32},
    {"RESO LEAD", "digital/DOTTED PING-PONG@35", "drive/CRUNCH@35", -79},
    {"ROLLER", "drive/CRUNCH@35", N, -74},
    {"SCREAM", "distort/FUZZ@20", "digital/EIGHTH@25", -105},
    {"FAT SLIDE", "tapesat/GLUE@35", "chorus/SUBTLE", -73},
    {"DRIVEN ACID", "distort/CLIP@30", "digital/DOTTED PING-PONG@25", -104},
    {"MINIMAL", "drive/WARM@35", N, -46},
};

struct Table {
    const Row* rows;
    int n;
};

template <size_t K>
constexpr Table tab(const Row (&r)[K]) { return {r, int(K)}; }

Table table_for(MachineId m) {
    switch (m) {
        case MachineId::Kick: return tab(kKick);
        case MachineId::Snare: return tab(kSnare);
        case MachineId::Hat: return tab(kHat);
        case MachineId::Perc: return tab(kPerc);
        case MachineId::Va: return tab(kVa);
        case MachineId::VaPoly: return tab(kVaPoly);
        case MachineId::Sampler: return tab(kSampler);
        case MachineId::Loop: return tab(kLoop);
        case MachineId::Grain: return tab(kGrain);
        case MachineId::Wave: return tab(kWave);
        case MachineId::WavePoly: return tab(kWavePoly);
        case MachineId::Fm4: return tab(kFm4);
        case MachineId::Epiano: return tab(kEpiano);
        case MachineId::Strings: return tab(kStrings);
        case MachineId::Acid: return tab(kAcid);
        default: return {nullptr, 0};
    }
}

// --- POLYWERK and SUBWERK: by category and a word in the name --------------------------------------

bool has(const char* name, const char* word) { return std::strstr(name, word) != nullptr; }

// One rule: the first whose category matches (nullptr any) and whose word is in the name (nullptr any).
struct Rule {
    const char* cat;
    const char* word;
    const char* a;
    const char* b;
};

constexpr Rule kPolyWerk[] = {
    {"TEMPLATES", nullptr, N, N},
    // BASS: the clean low ones stay clean.
    {"BASS", "SUB", N, N},
    {"BASS", "DEEP", N, N},
    {"BASS", "ACID", "drive/CRUNCH@15", "digital/EIGHTH@25"},
    {"BASS", "REESE", "chorus/WIDE SLOW@25", "drive/SOFT SATURATION@16"},
    {"BASS", "NEURO", "distort/FOLDER@25", N},
    {"BASS", "GROWL", "distort/FOLDER@25", N},
    {"BASS", "FOLD", "distort/FOLDER@22", N},
    {"BASS", "WOBBLE", "tapesat/GLUE@20", N},
    {"BASS", nullptr, "tapesat/WARM@14", N},
    {"LEAD", "SCREAMER", "drive/CRUNCH@14", "digital/DOTTED PING-PONG@30"},
    {"LEAD", "SYNC", "drive/CRUNCH@14", "digital/EIGHTH@25"},
    {"LEAD", "HOOVER", "flanger/SLOW SWEEP@50", "drive/HOT@20"},
    {"LEAD", nullptr, "digital/DOTTED PING-PONG@28", "chorus/SUBTLE@20"},
    {"PAD", "FLANGER", "flanger/SLOW SWEEP@50", "ensemble/SLOW SWIRL@35"},
    {"PAD", "DRONE", "ensemble/SLOW SWIRL@50", N},
    {"PAD", nullptr, "ensemble/SLOW SWIRL@35", "digital/QUARTER WASH@25"},
    {"SYNTH", "STAB", "digital/DOTTED PING-PONG@28", "chorus/SUBTLE@20"},
    {"SYNTH", nullptr, "chorus/LUSH@22", N},
    {"ARP & SEQ", "BASS", "tapesat/WARM@14", "digital/EIGHTH@25"},
    {"ARP & SEQ", nullptr, "digital/DOTTED PING-PONG@28", N},
    {"PLUCK", nullptr, "digital/EIGHTH@25", "chorus/SUBTLE@20"},
    {"BELL", nullptr, "digital/DOTTED PING-PONG@40", N},
    {"FX", "RISER", "digital/QUARTER WASH@45", N},
    {"FX", "SWEEP", "digital/QUARTER WASH@45", N},
    {"FX", "IMPACT", N, N},
    {"FX", "GLITCH", N, N},
    {"FX", nullptr, "digital/QUARTER WASH@35", N},
    {"KEYS", "ORGAN", "tremolo/SOFT", "drive/WARM@16"},
    {"KEYS", "CLAV", N, N},
    {"KEYS", "HARPSICHORD", N, N},
    {"KEYS", nullptr, "chorus/LUSH@22", "tapesat/WARM@14"},
    {"DRUM & PERC", "KICK", "transient/PUNCH", N},
    {"DRUM & PERC", nullptr, N, N},
    {"BRASS & WIND", nullptr, "tapesat/WARM@14", "chorus/SUBTLE@20"},
    {"STRINGS", nullptr, "ensemble/STRING ENSEMBLE@35", N},
    {"VOCAL", "ROBOT", "ring/ROBOT@30", N},
    {"VOCAL", nullptr, "chorus/LUSH@12", "digital/SLAPBACK@16"},
};

constexpr Rule kSubWerk[] = {
    {"TEMPLATES", nullptr, N, N},
    {"BASS", "DEEP", N, N},
    {"BASS", "SUB", N, N},
    {"BASS", "FOUNDATION", N, N},
    {"BASS", "ACID", "drive/CRUNCH@15", "digital/EIGHTH@25"},
    {"BASS", "SQUELCH", "drive/CRUNCH@15", "digital/EIGHTH@25"},
    {"BASS", "GROWL", "distort/FOLDER@25", N},
    {"BASS", "GRIT", "distort/CLIP@22", N},
    {"BASS", nullptr, "tapesat/WARM@14", N},
    {"LEAD", "SCREAM", "drive/CRUNCH@14", "digital/DOTTED PING-PONG@30"},
    {"LEAD", "FUZZ", "distort/FUZZ@10", "digital/EIGHTH@25"},
    {"LEAD", "SYNC", "drive/CRUNCH@14", "digital/EIGHTH@25"},
    {"LEAD", "DRONE", "ensemble/SLOW SWIRL@50", N},
    {"LEAD", nullptr, "digital/DOTTED PING-PONG@28", "chorus/SUBTLE@20"},
    {"KEYS", "STRING", "ensemble/STRING ENSEMBLE@35", N},
    {"KEYS", nullptr, "digital/DOTTED PING-PONG@28", "chorus/SUBTLE@20"},
    {"FX", "IMPACT", N, N},
    {"FX", nullptr, "digital/QUARTER WASH@35", N},
    {"PAD", nullptr, "ensemble/SLOW SWIRL@35", "digital/QUARTER WASH@25"},
    {"SEQUENCE", "ACID", "drive/CRUNCH@15", "digital/EIGHTH@25"},
    {"SEQUENCE", nullptr, "digital/DOTTED PING-PONG@30", N},
};

template <size_t K>
bool werk_rule(const Rule (&rules)[K], const Preset& p, const char** a, const char** b) {
    for (const Rule& r : rules) {
        if (r.cat && std::strcmp(r.cat, p.category) != 0) continue;
        if (r.word && !has(p.name, r.word)) continue;
        *a = r.a;
        *b = r.b;
        return true;
    }
    return false;
}

// "drive/CRUNCH@50": the type's key, the preset's name, an optional MIX. False when it names nothing.
bool resolve(const char* ref, mach::FxSlot& out) {
    if (ref == nullptr) {
        out = mach::FxSlot{};
        return true;
    }
    const char* slash = std::strchr(ref, '/');
    if (slash == nullptr) return false;
    const mach::FxType type = mach::fx_type_from_key(ref, size_t(slash - ref));
    if (type == mach::FxType::count || type == mach::FxType::off || !(mach::fx_desc(type).where & mach::kFxInsert))
        return false;
    char name[40];
    const char* at = std::strchr(slash + 1, '@');
    const size_t nl = at ? size_t(at - (slash + 1)) : std::strlen(slash + 1);
    if (nl == 0 || nl >= sizeof name) return false;
    std::memcpy(name, slash + 1, nl);
    name[nl] = 0;
    const int count = fx_preset_count(type);
    for (int i = 0; i < count; i++) {
        const FxPreset* pr = fx_preset(type, i);
        if (pr == nullptr || std::strcmp(pr->name, name) != 0) continue;
        mach::fx_slot_set_type(out, type);
        if (!fx_preset_apply(out, i, true)) return false;
        if (at) {
            const int mix = std::atoi(at + 1);
            if (mix < 0 || mix > 127) return false;
            out.mix = uint8_t(mix);
        }
        out.bypass = 0;
        out.feed = 0;
        return true;
    }
    return false;
}

}  // namespace

bool factory_insert_ref_ok(const char* ref) {
    mach::FxSlot s{};
    return resolve(ref, s);
}

bool factory_insert_row(MachineId m, int i, const char** name, const char** a, const char** b) {
    const Table t = table_for(m);
    if (i < 0 || i >= t.n) return false;
    *name = t.rows[i].name;
    *a = t.rows[i].a;
    *b = t.rows[i].b;
    return true;
}

void factory_inserts(MachineId m, Preset& out) {
    out.fx[0] = out.fx[1] = mach::FxSlot{};
    out.fx_has = 0;
    if (m == MachineId::Midi) return;   // external gear: there is no sound here to put an insert on
    const char* a = nullptr;
    const char* b = nullptr;
    int trim = 0;
    if (m == MachineId::PolyWerk) werk_rule(kPolyWerk, out, &a, &b);
    else if (m == MachineId::SubWerk) werk_rule(kSubWerk, out, &a, &b);
    else {
        const Table t = table_for(m);
        for (int i = 0; i < t.n; i++) {
            if (std::strcmp(t.rows[i].name, out.name) != 0) continue;
            a = t.rows[i].a;
            b = t.rows[i].b;
            trim = t.rows[i].trim;
            break;
        }
    }
    resolve(a, out.fx[0]);
    resolve(b, out.fx[1]);
    out.fx_has = 3;
    out.fx_trim = int8_t(trim);
}

}  // namespace kern
