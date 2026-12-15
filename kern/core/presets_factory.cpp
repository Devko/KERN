// KERN: the factory presets of the built-in machines.
//
// Most are STRATA's factory sounds (<DEV>\STRATA core/sounds.cpp, db936ae; MIT, the owner's own),
// which were voiced against library loops and one-shots and level-matched by measurement
// (2026-11-27 .. 29). KERN runs the same machines, so their bytes carry over, with three
// exceptions, each said where it applies:
//
//   - KICK: KERN redefined TON (a body low-pass from 1.5 x f0, 24 x f0 at the top), DRT (a real
//     drive, 0 to +18 dB) and CLK (the click and TCK's tick together) in its sound pass
//     (machines/kick.cpp). STRATA's values are moved onto KERN's curves the way that pass moved
//     the factory 909: TON 64 + 0.6 x (S - 60), DRT 0.9 x S, CLK 1.22 x S (capped at 127).
//   - the chain's DRIVE and the VA's DRIVE make up less level in KERN (chain.cpp kDriveMakeup,
//     va.cpp), so a driven preset comes out louder than in STRATA. LEVEL (drums) and the voice's
//     LVL (VA, VA POLY) are set by measurement instead: tools/preset_probe.cpp renders every
//     preset on a phrase that suits it and reports its loudest 400 ms (LUFS). Levelled
//     2026-12-12 to within about 1.5 dB of the machine's anchor (KICK, HAT: the INIT; SNARE -17,
//     PERC -19.5, VA and VA POLY -19 LUFS on the probe's phrases). Left out on purpose: TECHNO,
//     WAREHOUSE, FAT and HEAVY (2.5-4.7 dB over the 909, as the library kicks they were matched to
//     are; LEVEL barely moves them, the drive sets their level, and STRATA's note stands: turn the
//     fader down, not LEVEL), RUMBLE (a layer, under the main kick), TIGHT, SOFT and RIM SNARE
//     (short hits, LEVEL already at the top), NOISE HAT (levelled with the hats it stands in for).
//   - VA POLY plays a CHORD from one step's note in KERN (STRATA played chords from the step's
//     notes), so a chord preset carries the chord it was meant for.
//
// Bytes are given as STRATA gives them, page by page: SRC 0-3, FLTR 4-7, AMP 8-11, then the ASR
// page 24-27 and the OSC page 28-31 (machines/track.hpp). factory_def_build turns them into KERN's
// params (core/params.cpp says which byte each knob sends) and puts the bytes no knob reaches into
// the preset's voice (core/presets.hpp voice_byte_allowed).
#include "presets_factory.hpp"

#include <cstring>

namespace kern {

namespace {

struct Def {
    const char* name;      // <= 12 characters, upper case
    const char* cat;
    bool init;             // the machine's defaults (what a new track of it is); the bytes are unused
    uint8_t src[4], fltr[4], amp[4], asr[4], osc[4];
    int8_t chord;          // VA POLY, WAVE POLY, FM4: kChordNames index; -1 the default (OFF)
    const char* sample;    // SAMPLER, LOOP: a factory sample below Samples/ (engine/factory_samples.hpp)
    uint8_t scn[4];        // bytes 40-43: the WAVE pair's SCN page, FM4's TILT (machines/track.hpp)
};

#define INIT(name, cat) {name, cat, true, {}, {}, {}, {}, {}, -1, nullptr, {}}
#define D(name, cat, src, fltr, amp, asr, osc) {name, cat, false, src, fltr, amp, asr, osc, -1, nullptr, {}}
#define DC(name, cat, src, fltr, amp, asr, osc, chord) {name, cat, false, src, fltr, amp, asr, osc, chord, nullptr, {}}
// With a factory sample (SAMPLER, LOOP).
#define INITS(name, cat, sample) {name, cat, true, {}, {}, {}, {}, {}, -1, sample, {}}
#define DS(name, cat, src, fltr, amp, asr, osc, sample) {name, cat, false, src, fltr, amp, asr, osc, -1, sample, {}}
// With bytes 40-43 too (the WAVE pair's SCN, FM4's TILT).
#define DW(name, cat, src, fltr, amp, asr, osc, scn, chord) {name, cat, false, src, fltr, amp, asr, osc, chord, nullptr, scn}
// The factory samples (engine/factory_samples.cpp kFiles; tests/test_presets.cpp checks each is one).
#define FKIT(file) "KERN Factory/Kit/" file ".wav"
#define FKEYS "KERN Factory/Keys"
#define FKITDIR "KERN Factory/Kit"
#define FKEYS_C3 "KERN Factory/Keys/Keys C3.wav"
#define FPAD "KERN Factory/Pad/Pad C3.wav"
#define FLOOP(name) "KERN Factory/Loops/" name " 120 BPM.wav"
#define B4(a, b, c, d) {a, b, c, d}
// The chain's FLTR page parked: drive off, the filter OFF but open with a little resonance.
#define FLAT B4(0, 127, 20, 0)
// The VA's FLTR slots 4-7 (FDE TON - -): the filter decay tied to DEC, TON flat (64).
#define VOICE B4(0, 64, 0, 0)
#define NO4 B4(0, 0, 0, 0)

// --- KICK: TUN FMA FMD CLK / DRV CUT RES MOD / DEC TON DRT LVL / KNK KND TCK DRP / TAIL --------
const Def kKick[] = {
    // KERN's 909 (core/params.cpp defaults, the factory kit's kick): 55 Hz, a wide FM drop, knock
    // and tick, a little drive.
    INIT("PUNCH KICK", "CLASSIC"),
    // The long one: little click and sweep, a clean sine, a 400 ms body.
    D("SUB KICK", "CLASSIC", B4(55, 30, 40, 24), FLAT, B4(118, 52, 9, 84), NO4, NO4),
    // Modern techno: the full sweep over 27 ms, full click, the body held ~130 ms then cut at the
    // next hit (TAIL HLD 41, CHK 90). Passed as a library sample in STRATA's blind tests.
    D("TECHNO", "TECHNO", B4(55, 127, 56, 127), B4(70, 127, 20, 0), B4(72, 88, 54, 95), B4(127, 50, 40, 30), B4(90, 0, 0, 41)),
    // TECHNO with a longer body. The other one that passed the blind tests.
    D("WAREHOUSE", "TECHNO", B4(55, 127, 56, 127), B4(70, 127, 20, 0), B4(102, 88, 54, 88), B4(127, 50, 40, 30), B4(60, 0, 0, 0)),
    // TECHNO with a shorter body: room for a rolling bass between hits.
    D("MINIMAL", "TECHNO", B4(55, 127, 56, 127), B4(70, 127, 20, 0), B4(75, 88, 54, 110), B4(127, 50, 40, 30), NO4),
    // TECHNO with TAIL's hold and rumble: the body at full level ~280 ms, cut at the next hit.
    D("FAT", "TECHNO", B4(55, 127, 56, 127), B4(70, 127, 20, 0), B4(95, 88, 54, 78), B4(127, 50, 40, 30), B4(100, 100, 80, 90)),
    // A massive layered kick: a slow 50 ms sweep from ~300 Hz, the knock held long, the sub held
    // 300 ms under TAIL's rumble. Loud: turn its fader down rather than LEVEL.
    D("HEAVY", "TECHNO", B4(55, 127, 72, 127), B4(90, 127, 20, 0), B4(110, 88, 114, 80), B4(127, 100, 40, 0), B4(100, 100, 80, 90)),
    // Fast and clicky, short: leaves room for the bass.
    D("TIGHT", "TECHNO", B4(55, 85, 35, 122), B4(20, 127, 20, 0), B4(40, 73, 18, 127), B4(110, 50, 40, 0), NO4),
    // Deep house: a rounder, slower drop and a dark top.
    D("DEEP", "HOUSE", B4(55, 55, 70, 49), B4(10, 127, 20, 0), B4(90, 55, 18, 112), B4(110, 50, 40, 0), NO4),
    // Dub: soft attack, no click, a dull top. Sits under a chord rather than on it.
    D("SOFT", "HOUSE", B4(55, 40, 50, 12), FLAT, B4(70, 40, 0, 127), NO4, NO4),
    // Short and hard: a big fast sweep, full click, a bright top and real drive.
    D("PUNCH", "HARD", B4(55, 90, 45, 122), B4(40, 127, 20, 0), B4(56, 76, 54, 116), B4(110, 50, 40, 0), NO4),
    // A big fast sweep into a fully driven body. Hard and industrial techno.
    D("HARD", "HARD", B4(55, 110, 30, 127), B4(120, 127, 20, 0), B4(64, 94, 114, 72), B4(110, 50, 40, 0), NO4),
    // Industrial: DRT near the top and the chain's drive with it, a long body that turns to rumble.
    D("DIST", "HARD", B4(55, 80, 60, 110), B4(100, 127, 20, 0), B4(84, 88, 114, 58), B4(110, 50, 40, 0), NO4),
    // Ambient: a slow, deep drop, no click, the longest tail. A boom on the one.
    D("BOOM", "AMBIENT", B4(55, 35, 100, 0), FLAT, B4(127, 34, 0, 81), NO4, NO4),
    // The rumble layer for a second KICK track under the main one: no click, a long dirty body
    // through the chain's 24 dB low-pass at 290 Hz, the pitch falling half an octave (DRP 60).
    // Duck it from the main kick.
    D("RUMBLE", "LAYER", B4(55, 40, 70, 0), B4(120, 50, 60, 40), B4(96, 52, 114, 36), B4(0, 0, 0, 60), NO4),
};

// --- SNARE: TUN SNP TON CLP / DRV CUT RES MOD / DEC SPR BDY LVL / CLAP BRS HUM VBR ------------
const Def kSnare[] = {
    // KERN's default: STRATA's 909 snare, 200 Hz, more drum than noise, a bright band, no clap.
    INIT("CRISP SNARE", "SNARE"),
    // The 808 snare: tuned higher, less snap, a darker band, a short body.
    D("SOFT SNARE", "SNARE", B4(80, 50, 56, 0), FLAT, B4(40, 28, 20, 104), NO4, NO4),
    // A tight snare: more drum than noise, short, with body. Busy grooves.
    D("TIGHT", "SNARE", B4(54, 54, 80, 0), FLAT, B4(25, 28, 90, 113), NO4, NO4),
    // A rim: tuned up, almost no noise, very short. A tick for a sparse groove.
    D("RIM SNARE", "SNARE", B4(110, 20, 90, 0), FLAT, B4(10, 10, 0, 127), NO4, NO4),
    // Dirty: noisy, darker, driven in the chain. Breaks and electro.
    D("DIRTY", "SNARE", B4(58, 90, 50, 0), B4(50, 127, 20, 0), B4(64, 28, 50, 70), NO4, NO4),
    // The factory clap: three bursts ~10 ms apart (HUM 50 makes them uneven), all noise.
    D("CLAP", "CLAP", B4(40, 127, 36, 64), FLAT, B4(54, 28, 0, 111), B4(0, 50, 0, 0), NO4),
    // The techno clap: four bursts at uneven gaps, the band up for the 4-8 kHz of library claps.
    D("TECHNO CLAP", "CLAP", B4(40, 127, 40, 64), FLAT, B4(48, 22, 10, 102), B4(70, 50, 0, 0), NO4),
    // A big clap: four bursts, a longer tail, tuned low so the noise reaches down to 1 kHz.
    D("BIG CLAP", "CLAP", B4(28, 127, 36, 100), FLAT, B4(48, 22, 0, 113), NO4, NO4),
    // A short clap: three bursts close together, a short tail. Tight on the 2 and 4.
    D("SHORT CLAP", "CLAP", B4(64, 127, 30, 64), FLAT, B4(30, 15, 20, 124), NO4, NO4),
    // A dark clap: tuned down, the band low, a little drive. Deep and dub techno.
    D("DARK CLAP", "CLAP", B4(36, 127, 24, 64), B4(40, 127, 20, 0), B4(50, 28, 0, 98), B4(0, 50, 0, 0), NO4),
    // Hats on the snare's noise: broadband noise rising to 8 kHz, as modern techno hats are.
    D("NOISE HAT", "NOISE", B4(70, 127, 64, 0), FLAT, B4(10, 28, 0, 61), NO4, NO4),
    // And open: a little lower, a 60 ms hold before a longer fall.
    D("NOISE OPEN", "NOISE", B4(60, 127, 64, 0), FLAT, B4(60, 28, 0, 58), NO4, NO4),
    // A noise wash: all noise, a bright band, a long tail. Ambient hits and the ends of risers.
    D("WASH", "NOISE", B4(50, 127, 80, 0), FLAT, B4(90, 28, 0, 61), NO4, NO4),
};

// --- HAT: TUN TON NOI DTN / DRV CUT RES MOD / DEC CHO CHK LVL / CYM TLV TDC THP ---------------
// CHK (GROUP) is never written: the 64 here is a placeholder. KERN's own CLOSED and OPEN put the
// band at ~6 kHz (its sound pass, cfaac27); STRATA's re-voiced hats lower it and add noise, which
// is how its TIGHT, TICK and DARK are kept, as darker choices.
const Def kHat[] = {
    // KERN's default: the 808's six squares, the band near 6 kHz with the noise up, short.
    INIT("CLOSED", "CLOSED"),
    // Tight: short, a fast choke, for busy 16ths. Noise fills the band.
    D("TIGHT", "CLOSED", B4(70, 80, 110, 64), FLAT, B4(16, 40, 64, 66), NO4, NO4),
    // A tick: very short, 16ths that sit under everything.
    D("TICK", "CLOSED", B4(74, 90, 100, 64), FLAT, B4(10, 30, 64, 74), NO4, NO4),
    // The 808's squares with a breath of noise, a little longer: the classic metallic tick.
    D("SOFT HAT", "CLOSED", B4(64, 80, 30, 64), FLAT, B4(30, 60, 64, 76), NO4, NO4),
    // Dark: the band down at TON 70, for deep and dub grooves.
    D("DARK", "CLOSED", B4(58, 70, 40, 64), FLAT, B4(22, 64, 64, 90), NO4, NO4),
    // KERN's open hat (the factory kit's): a little less noise, longer, the band ~5.5 kHz.
    D("OPEN", "OPEN", B4(64, 110, 70, 64), FLAT, B4(60, 50, 64, 65), NO4, NO4),
    // Sizzle: a long, noisy, bright open hat with the ring in CYM's tail. The big-room offbeat.
    D("SIZZLE", "OPEN", B4(64, 92, 116, 64), FLAT, B4(60, 70, 64, 52), B4(70, 50, 50, 0), NO4),
    // Trash: noisy and metallic, medium length. An industrial open hat.
    D("TRASH", "OPEN", B4(80, 69, 90, 127), FLAT, B4(56, 60, 64, 56), NO4, NO4),
    // A ride: lower, clangy, long, the stick's wash in the noise and the ring in CYM's tail.
    D("RIDE", "CYMBAL", B4(50, 84, 60, 110), FLAT, B4(90, 90, 64, 46), B4(80, 60, 40, 0), NO4),
    // A shimmer: squares spread wide, about a second of body and the rest in CYM's long tail.
    D("SHIMMER", "CYMBAL", B4(80, 90, 90, 110), FLAT, B4(100, 100, 64, 37), B4(100, 90, 30, 0), NO4),
    // A shaker: all noise, short, the band down where a shaker's grains are.
    D("SHAKER", "SHAKER", B4(64, 80, 127, 40), FLAT, B4(26, 30, 64, 68), NO4, NO4),
};

// --- PERC: TUN RAT IDX IDD / DRV CUT RES MOD / DEC SWP SWT LVL (2-op FM) ----------------------
// RAT 0-63 picks one of sixteen ratios four steps wide; the values sit mid-step.
const Def kPerc[] = {
    // KERN's default: STRATA's rimshot, high, short, inharmonic (ratio pi).
    INIT("RIM", "WOOD"),
    // A clave: high, ratio 1, a short wooden knock.
    D("CLAVE", "WOOD", B4(96, 9, 30, 20), FLAT, B4(18, 0, 10, 116), NO4, NO4),
    // A tom: 120 Hz, ratio 2, a soft index dying fast, a body and a boing.
    D("TOM", "DRUM", B4(32, 29, 40, 40), FLAT, B4(70, 40, 60, 81), NO4, NO4),
    // A conga: ratio 1, a short boing on a medium body.
    D("CONGA", "DRUM", B4(32, 9, 55, 30), FLAT, B4(60, 50, 40, 84), NO4, NO4),
    // A dub tom: low, tuned, a long body with a slow fall. Under a delay send.
    D("DUB TOM", "DRUM", B4(16, 29, 20, 50), FLAT, B4(82, 50, 80, 69), NO4, NO4),
    // A cowbell: ~800 Hz, ratio sqrt 2, the index held so it clanks.
    D("COWBELL", "METAL", B4(80, 17, 70, 100), FLAT, B4(50, 0, 10, 81), NO4, NO4),
    // Metal: a ratio past 4, a heavy index. Industrial hits.
    D("METAL", "METAL", B4(70, 90, 125, 70), FLAT, B4(52, 20, 30, 82), NO4, NO4),
    // A knock: sqrt 2, a heavy index gone in a few ms. A metallic tick.
    D("KNOCK", "METAL", B4(50, 17, 105, 40), FLAT, B4(16, 20, 10, 111), NO4, NO4),
    // A bell: ratio 3.5, a bright index that rings over a long decay.
    D("BELL", "TONAL", B4(100, 53, 80, 110), FLAT, B4(110, 0, 10, 43), NO4, NO4),
    // A chime: a ratio past 4, glassy, ringing for seconds. Ambient sparkle.
    D("CHIME", "TONAL", B4(110, 70, 50, 120), FLAT, B4(127, 0, 10, 38), NO4, NO4),
    // A blip: high and pure, very short. The bleep in bleep techno.
    D("BLIP", "FX", B4(108, 9, 20, 30), FLAT, B4(20, 10, 20, 107), NO4, NO4),
    // A zap: the full pitch sweep falling fast. The laser in electro and minimal.
    D("ZAP", "FX", B4(82, 29, 35, 40), FLAT, B4(40, 127, 30, 99), NO4, NO4),
};

// --- VA: TUN MOD CUT RES / FDE TON - - / DEC ENV GLD LVL / ATK SUS REL FSU / WAV OS2 SUB DRV ---
// MOD: 0-63 LP24, 64-95 LP12, 96-111 BP12, 112+ HP12. TON above 64 is a 12 dB high-pass after
// the voice (74 ~40 Hz, 76 45 Hz, 80 60 Hz): STRATA's bass review put it under the sub so the sub
// is weight, not a rumble under the kick. FSU is not kept: KERN derives it from SUSTAIN.
const Def kVa[] = {
    // KERN's default: STRATA's ROLL, the factory bass. 24 dB at 450 Hz, a short "wow" on its own
    // filter decay, the sub under it.
    INIT("ROLL", "BASS"),
    // A thick bass: two saws 14 cents apart, the sub, driven into a 24 dB filter that closes slowly.
    D("FAT BASS", "BASS", B4(64, 30, 58, 36), B4(70, 76, 0, 0), B4(70, 60, 0, 104), B4(0, 100, 24, 24), B4(0, 30, 60, 100)),
    // A reese: 46 cents of detune beating slowly, long, driven so the beating grinds.
    D("REESE", "BASS", B4(64, 40, 72, 30), B4(0, 78, 0, 0), B4(80, 40, 0, 102), B4(0, 110, 30, 60), B4(0, 55, 40, 100)),
    // A rubber bass: a square, short, resonant, a quick sweep. The offbeat techno bass.
    D("RUBBER", "BASS", B4(64, 40, 46, 80), B4(40, 76, 0, 0), B4(38, 80, 0, 127), NO4, B4(32, 0, 60, 70)),
    // A glide bass: portamento on every note (~40 ms), a rounder filter, the sub.
    D("GLIDE BASS", "BASS", B4(64, 40, 56, 50), B4(0, 76, 0, 0), B4(60, 70, 64, 127), NO4, B4(0, 0, 80, 16)),
    // A dub bass: the filter nearly closed, a soft sweep, the sub strong, held for its LEN.
    D("DUB BASS", "BASS", B4(64, 30, 42, 20), B4(0, 74, 0, 0), B4(90, 30, 0, 96), B4(0, 100, 30, 0), B4(0, 0, 110, 40)),
    // A growl: the band-pass, nasal and hollow, driven in the voice. Mid bass.
    D("GROWL", "BASS", B4(64, 100, 46, 40), VOICE, B4(84, 60, 10, 127), NO4, B4(0, 20, 60, 80)),
    // A sub: 12 dB at 100 Hz, the triangle sub at full and little else. Weight under a busy kit.
    D("SUB", "BASS", B4(64, 70, 22, 0), VOICE, B4(90, 10, 0, 125), NO4, B4(0, 0, 127, 0)),
    // Acid: the 303 move. 220 Hz with the resonance up, the envelope wide, the saw driven hard.
    // SUS holds each note for its LEN; accent and slide do the rest. Write the line around C3.
    D("ACID", "ACID", B4(64, 20, 40, 90), B4(50, 64, 0, 0), B4(50, 80, 0, 69), B4(0, 100, 8, 0), B4(0, 0, 0, 90)),
    // The same line on a square: hollower, rubberier.
    D("ACID SQUARE", "ACID", B4(64, 20, 44, 90), B4(50, 64, 0, 0), B4(50, 80, 0, 65), B4(0, 100, 8, 0), B4(40, 0, 0, 100)),
    // A pluck: a 33% pulse, bright, short, a fast sweep with some bite. Lines and arps.
    D("PLUCK", "LEAD", B4(64, 40, 58, 64), B4(40, 80, 0, 0), B4(30, 90, 0, 127), NO4, B4(64, 0, 0, 50)),
    // A lead: a square with a slight detune, 12 dB, resonance and glide. Melodies.
    D("LEAD", "LEAD", B4(64, 70, 78, 60), VOICE, B4(70, 46, 36, 54), B4(0, 115, 40, 90), B4(40, 22, 0, 30)),
    // A sync lead: OSC 2 synced an octave and a bit above, held, a little glide. Play it high.
    D("SYNC LEAD", "LEAD", B4(64, 70, 88, 30), VOICE, B4(80, 40, 30, 68), B4(0, 110, 40, 80), B4(0, 100, 0, 40)),
    // A drone: a slow attack and a long tail, two saws beating slowly. One or two notes a bar.
    D("DRONE", "DRONE", B4(64, 40, 60, 50), VOICE, B4(80, 40, 20, 74), B4(40, 110, 80, 64), B4(0, 40, 60, 0)),
};

// --- VA POLY: TUN MOD CUT RES / FDE TON - - / DEC ENV DET LVL / ATK SUS REL FSU / WAV OS2 SUB DRV
// Held presets keep LVL down: several voices held are far more energy than a 200 ms stab. A sub
// under every voice of a chord is mud, so only the keys, the organ and the dub chord keep a little.
// Chords (core/params.cpp kChordNames): 1 MINOR 2 MAJOR 3 MIN7 4 MAJ7 5 SUS2 6 SUS4 7 MIN9 8 FIFTH 9 OCTAVE.
const Def kVaPoly[] = {
    INIT("INIT", "STAB"),
    // The techno stab (STRATA's TSTAB, the factory kit's CHORDS sound): one saw a voice, no sub,
    // the filter high with a wide short sweep, TON 80 to keep it off the kick and bass. Gm7 feel.
    DC("TECHNO STAB", "STAB", B4(64, 70, 76, 40), B4(0, 80, 0, 0), B4(55, 75, 28, 119), NO4, B4(0, 0, 0, 30), 3),
    // The dub-techno chord: 12 dB at 1 kHz, 210 ms, a little detune and drive.
    DC("DUB STAB", "STAB", B4(64, 70, 78, 36), B4(0, 78, 0, 0), B4(66, 56, 28, 104), NO4, B4(0, 0, 0, 30), 3),
    // The dub chord: darker, longer and more resonant, OSC 2 a little apart. Delay send up.
    DC("DUB CHORD", "STAB", B4(64, 70, 68, 50), VOICE, B4(80, 65, 30, 71), NO4, B4(0, 20, 40, 0), 7),
    // The rave stab: two saws a voice, open, short, resonant, driven, in fifths.
    DC("RAVE", "STAB", B4(64, 64, 90, 56), VOICE, B4(50, 70, 60, 114), NO4, B4(0, 45, 0, 50), 8),
    // A hoover-ish rave chord: two wide saws, driven, held, in octaves.
    DC("HOOVER", "STAB", B4(64, 64, 80, 40), VOICE, B4(60, 60, 40, 78), B4(10, 100, 40, 60), B4(0, 60, 0, 60), 9),
    // A poly pluck: a 33% pulse, a fast deep sweep. Arps and chord riffs; plays single notes.
    D("PLUCK", "PLUCK", B4(64, 40, 66, 64), B4(40, 82, 0, 0), B4(40, 80, 30, 124), NO4, B4(64, 0, 0, 40)),
    // Keys: a quick attack, half sustain, a short release, on a square: an organ-ish comp.
    DC("KEYS", "KEYS", B4(64, 70, 64, 24), VOICE, B4(80, 50, 40, 55), B4(0, 64, 60, 30), B4(40, 0, 40, 0), 3),
    // An organ: a square with the sub, the filter open, held while the note is.
    DC("ORGAN", "KEYS", B4(64, 70, 90, 10), VOICE, B4(64, 0, 30, 47), B4(0, 127, 20, 64), B4(40, 0, 80, 0), 2),
    // Brass: a swell on two saws, the filter opening with it and holding.
    DC("BRASS", "KEYS", B4(64, 40, 76, 30), B4(0, 78, 0, 0), B4(70, 60, 50, 61), B4(40, 100, 40, 60), B4(0, 20, 0, 60), 6),
    // A pad: 0.4 s swell, 70% sustain, 2 s release, darker, wider: two saws a voice.
    DC("PAD", "PAD", B4(64, 70, 58, 30), VOICE, B4(96, 56, 80, 52), B4(85, 89, 91, 0), B4(0, 40, 0, 0), 7),
    // A warm pad: the 24 dB filter low, a slow swell, a long release.
    DC("WARM PAD", "PAD", B4(64, 40, 60, 20), VOICE, B4(100, 45, 70, 56), B4(70, 100, 100, 30), B4(0, 35, 20, 0), 4),
    // Strings: brighter and wider than PAD, a slower swell.
    DC("STRINGS", "PAD", B4(64, 70, 80, 16), VOICE, B4(100, 30, 100, 60), B4(95, 100, 96, 50), B4(0, 50, 0, 0), 1),
    // A swell: a slow attack with the filter opening over it. Ambient.
    DC("SWELL", "PAD", B4(64, 70, 54, 40), VOICE, B4(110, 90, 60, 56), B4(95, 110, 100, 0), B4(0, 45, 0, 0), 5),
};

// --- SAMPLER: TUNE FINE MODE SLICES / DRV CUT RES F.MODE / START LENGTH PLAY VEL / ATK DEC SUS REL
// (machines/sampler.hpp). KERN's own, 2026-12-12 (15 §4 SP4): ways to play whatever samples the
// track holds. Each names one of KERN's factory samples (15 SP8, engine/factory_samples.hpp), which
// it loads only onto a track with no samples: on a fresh track every preset is heard, and once the
// track holds samples, browsing keeps them. MODE ONE 21, SLICE 64, MULTI 106; SLICES AUTO 6, 8 44, 16 70; PLAY
// ONE SHOT 16, GATE 48, LOOP 80, REVERSE 112 (the middle of each step).
const Def kSampler[] = {
    INITS("INIT", "HITS", FKIT("01 Kick")),
    // Velocity sets the level, as a drum pad does.
    DS("DYNAMIC HIT", "HITS", B4(64, 64, 21, 6), FLAT, B4(0, 127, 16, 100), B4(0, 64, 127, 40), NO4, FKIT("02 Snare")),
    // Cut short: 45 ms to nothing, for a long sample that should stay out of the way.
    DS("TIGHT HIT", "HITS", B4(64, 64, 21, 6), FLAT, B4(0, 127, 16, 64), B4(0, 40, 0, 20), NO4, FKIT("05 Hat Open")),
    // An octave down through a 12 dB low-pass: dusty, heavy.
    DS("LOW + DUSTY", "HITS", B4(32, 64, 21, 6), B4(0, 92, 30, 19), B4(0, 127, 16, 64), B4(0, 64, 127, 40), NO4, FKIT("08 Perc")),
    // A break chopped in 16, each slice held for the step's length: notes re-sequence the break.
    DS("CHOP 16", "CHOPS", B4(64, 64, 64, 70), FLAT, B4(0, 127, 48, 40), B4(0, 64, 127, 25), NO4, FLOOP("Break")),
    // 8 slices that play out.
    DS("CHOP 8", "CHOPS", B4(64, 64, 64, 44), FLAT, B4(0, 127, 16, 40), B4(0, 64, 127, 40), NO4, FLOOP("Beat")),
    // The file's own cue markers as slices (a grid of 16 when it has none).
    DS("CUE CHOPS", "CHOPS", B4(64, 64, 64, 6), FLAT, B4(0, 127, 16, 40), B4(0, 64, 127, 40), NO4, FLOOP("Break")),
    // 16 slices backwards.
    DS("REV CHOPS", "CHOPS", B4(64, 64, 64, 70), FLAT, B4(0, 127, 112, 40), B4(0, 64, 127, 30), NO4, FLOOP("Beat")),
    // The zones as an instrument: held as long as the note, a 230 ms release.
    DS("KEYS", "KEYS", B4(64, 64, 106, 6), FLAT, B4(0, 127, 48, 90), B4(0, 64, 127, 70), NO4, FKEYS),
    // Zone 1 looped (the file's loop when it has one) while the note lasts.
    DS("SUSTAIN", "KEYS", B4(64, 64, 21, 6), FLAT, B4(0, 127, 80, 70), B4(50, 64, 127, 85), NO4, FPAD),
    // Slow in, slow out, looped, low-passed: a pad from any sustained sound.
    DS("PAD SWELL", "TEXTURE", B4(64, 64, 21, 6), B4(0, 85, 25, 37), B4(0, 127, 80, 40), B4(100, 64, 127, 110), NO4, FPAD),
    // Backwards, swelling in.
    DS("REVERSE", "TEXTURE", B4(64, 64, 21, 6), FLAT, B4(0, 127, 112, 40), B4(80, 64, 127, 70), NO4, FKEYS_C3),
};

// --- RACK: TUNE FINE - - / DRV CUT RES F.MODE / - - - VEL / ATK DEC SUS REL (core/params.cpp kRack,
// docs/concept/55-drum-rack.md §2). KERN's own, 2026-12-15: the factory kit (8 hits on pads 1-8, the two hats in
// one choke group) heard through the rack's whole-kit knobs. TUNE and FINE move every pad; the amp envelope is
// the SAMPLER's (sustain at the top: the pads play out; sustain at 0 and a DECAY cut every hit short). Each names
// the kit's folder, which loads only onto a track with no samples. A pad's own tune, level, pan, decay and choke
// group are the zones' (Cmd::RackPad) and are not in a preset yet (RK4b). TUNE bytes: 32 = -12, 50 = -5, 64 = 0,
// 76 = +5, 96 = +12.
const Def kRack[] = {
    INITS("INIT", "KITS", FKITDIR),
    // Velocity sets the level, as on a drum pad: the kit as it is.
    DS("KERN KIT", "KITS", B4(64, 64, 0, 0), FLAT, B4(0, 127, 16, 64), B4(0, 64, 127, 40), NO4, FKITDIR),
    // Every hit cut to about 230 ms: a tight, dry kit that leaves room.
    DS("TIGHT", "KITS", B4(64, 64, 0, 0), FLAT, B4(0, 127, 16, 64), B4(0, 70, 0, 30), NO4, FKITDIR),
    // Left to ring, with a long release on the gated pads.
    DS("LOOSE", "KITS", B4(64, 64, 0, 0), FLAT, B4(0, 127, 16, 64), B4(0, 64, 127, 90), NO4, FKITDIR),
    // An octave down: heavy, slow, a half-time kit.
    DS("LOW", "KITS", B4(32, 64, 0, 0), FLAT, B4(0, 127, 16, 64), B4(0, 64, 127, 40), NO4, FKITDIR),
    // A fourth up and a little brighter: a small kit.
    DS("SMALL", "KITS", B4(76, 64, 0, 0), FLAT, B4(0, 127, 16, 64), B4(0, 64, 127, 40), NO4, FKITDIR),
    // Down three semitones through a 12 dB low-pass: dusty, a sampled-record kit.
    DS("DUSTY", "KITS", B4(52, 64, 0, 0), B4(0, 92, 30, 19), B4(0, 127, 16, 64), B4(0, 64, 127, 40), NO4, FKITDIR),
    // The chain's drive on: a gritty, crushed kit.
    DS("CRUNCH", "KITS", B4(64, 64, 0, 0), B4(80, 127, 20, 0), B4(0, 127, 16, 64), B4(0, 64, 127, 40), NO4, FKITDIR),
    // Velocity all the way to level: ghost notes nearly vanish.
    DS("DYNAMIC", "PLAY", B4(64, 64, 0, 0), FLAT, B4(0, 127, 16, 127), B4(0, 64, 127, 40), NO4, FKITDIR),
    // Velocity does not set the level: a machine's evenness.
    DS("FLAT", "PLAY", B4(64, 64, 0, 0), FLAT, B4(0, 127, 16, 0), B4(0, 64, 127, 40), NO4, FKITDIR),
};

// --- MIDI: CHN PRG PGS BND / - - - - / CC A-D values / CC A-D numbers / PRT (machines/midi.hpp).
// KERN's own, 2026-12-12: setups for external gear, not sounds. A lane's number byte is the CC
// number + 1 (0 off); the values are where each control rests, sent when the preset loads. PORT is
// left alone (core/machines.cpp: the rig's wiring, not the sound), so the port byte here is unused.
#define MIDI_SRC(ch, prg, send) B4(ch, prg, send, 64)
const Def kMidi[] = {
    // Channel 1, nothing sent: a fresh MIDI track.
    INIT("INIT", "SETUP"),
    // Channel 10, the General MIDI drum channel.
    D("GM DRUMS", "SETUP", MIDI_SRC(9, 0, 0), NO4, NO4, NO4, NO4),
    // Program 1 sent when the track starts and whenever PROGRAM moves.
    D("PRG 1 ON", "SETUP", MIDI_SRC(0, 0, 1), NO4, NO4, NO4, NO4),
    // Brightness (74) and resonance (71), the usual filter pair, at their centre.
    D("FILTER", "LANES", MIDI_SRC(0, 0, 0), NO4, B4(64, 64, 0, 0), B4(75, 72, 0, 0), NO4),
    // Modulation wheel (1) at rest and expression (11) full.
    D("MOD + EXPR", "LANES", MIDI_SRC(0, 0, 0), NO4, B4(0, 127, 0, 0), B4(2, 12, 0, 0), NO4),
    // The GM2 sound controllers: brightness, resonance, attack, release, all centred.
    D("SOUND CTRL", "LANES", MIDI_SRC(0, 0, 0), NO4, B4(64, 64, 64, 64), B4(75, 72, 74, 73), NO4),
    // Channel volume (7) at 100, the GM default, and pan (10) centred.
    D("VOL + PAN", "LANES", MIDI_SRC(0, 0, 0), NO4, B4(100, 64, 0, 0), B4(8, 11, 0, 0), NO4),
    // Reverb (91) and chorus (93) send levels.
    D("FX SENDS", "LANES", MIDI_SRC(0, 0, 0), NO4, B4(40, 0, 0, 0), B4(92, 94, 0, 0), NO4),
    // The sustain pedal (64), up: lock it down on the steps that should ring.
    D("PEDAL", "LANES", MIDI_SRC(0, 0, 0), NO4, NO4, B4(65, 0, 0, 0), NO4),
    // Portamento on (65) with a short time (5): slides glide on a mono synth that follows them.
    D("GLIDE", "LANES", MIDI_SRC(0, 0, 0), NO4, B4(127, 24, 0, 0), B4(66, 6, 0, 0), NO4),
};
#undef MIDI_SRC

// --- LOOP: TUNE FINE SYNC BEATS / DRV CUT RES F.MODE / START LENGTH SLICES PLAY / ATK REL VEL GRAIN
// (machines/loop.hpp). KERN's own, 2026-12-12 (17): ways to play whatever loop the track holds. Each
// names a factory loop, loaded only onto a track with no loop (as the SAMPLER's). Discrete knobs are
// their index: SYNC 0 REPITCH, 1 BEATS, 2 SMOOTH; LENGTH 0 ALL, 3 one beat, 6 four beats; SLICES 1
// four, 2 eight, 3 sixteen; PLAY 0 LOOP, 1 LOOP REV, 2 GATE, 3 GATE REV; GRAIN 0 1/32, 1 1/16, 2 1/8,
// 3 1/4. TUNE byte 32 is -12 semitones.
const Def kLoop[] = {
    // BEATS at the file's pitch, 16 slices, a C3 a bar keeps it running.
    INITS("INIT", "BEATS", FLOOP("Beat")),
    // Every hit in its place at the file's pitch, finer divisions for fast breaks.
    DS("TIGHT BREAK", "BEATS", B4(64, 64, 1, 0), FLAT, B4(0, 0, 3, 0), B4(0, 30, 64, 0), NO4, FLOOP("Break")),
    // Steps chop the loop: each slice plays for the step's length, notes re-sequence it.
    DS("CHOP GATE", "BEATS", B4(64, 64, 1, 0), FLAT, B4(0, 0, 3, 2), B4(0, 12, 100, 1), NO4, FLOOP("Break")),
    // One bar of the file, round and round, whatever its length.
    DS("ONE BAR", "BEATS", B4(64, 64, 1, 0), FLAT, B4(0, 6, 2, 0), B4(0, 30, 64, 1), NO4, FLOOP("Beat")),
    // One beat on repeat: a stutter to throw in on a step.
    DS("STUTTER", "BEATS", B4(64, 64, 1, 0), FLAT, B4(0, 3, 1, 0), B4(0, 20, 64, 0), NO4, FLOOP("Beat")),
    // An octave down, the groove in time: heavy, slow.
    DS("OCTAVE DOWN", "BEATS", B4(32, 64, 1, 0), B4(0, 92, 30, 19), B4(0, 0, 3, 0), B4(0, 30, 64, 2), NO4, FLOOP("Break")),
    // Speed and pitch move together with the tempo, as a record does: no grains, no artefacts.
    DS("TURNTABLE", "REPITCH", B4(64, 64, 0, 0), FLAT, B4(0, 0, 3, 0), B4(0, 30, 64, 1), NO4, FLOOP("Beat")),
    // Backwards, in time.
    DS("REVERSE", "REPITCH", B4(64, 64, 0, 0), FLAT, B4(0, 0, 3, 1), B4(0, 30, 64, 1), NO4, FLOOP("Chords")),
    // Smeared and low-passed, fading in and out: a bed from any loop.
    DS("STRETCH PAD", "SMOOTH", B4(64, 64, 2, 0), B4(0, 85, 25, 37), B4(0, 0, 3, 0), B4(90, 90, 0, 3), NO4, FLOOP("Chords")),
    // Vocals and melodic loops: smooth, the grain long enough to hold a syllable.
    DS("VOCAL", "SMOOTH", B4(64, 64, 2, 0), FLAT, B4(0, 0, 3, 0), B4(0, 50, 64, 2), NO4, FLOOP("Vox")),
};

// --- GRAIN: TUN POS SPR SIZ / DRV CUT RES F.MODE / DEN SCN PRN SPD / ATK REL PLAY WIN
// (machines/grain.hpp). KERN's own, 2026-12-13 (18): ways to play whatever sample the track holds.
// Each names a factory sample, loaded only onto a track with none (as the SAMPLER's). PLAY 0 GATE,
// 1 HOLD, 2 GATE REV, 3 HOLD REV; WINDOW 0 SMOOTH, 1 PERC, 2 FLAT. SIZE byte 26 15 ms, 43 30 ms, 72 100 ms, 88 200 ms, 98 300 ms;
// DENSITY byte 54 8/s, 78 20/s, 89 30/s, 97 40/s, 123 110/s; SCAN byte 64 still, 80 a quarter of
// the file's speed; ATTACK 50 20 ms, 95 300 ms; RELEASE 75 300 ms, 97 1 s, 110 2 s.
const Def kGrain[] = {
    // A cloud from the file's start, 100 ms grains 20 a second, a little spray and spread.
    INITS("INIT", "CLOUD", FPAD),
    // Held still where it is, wide and slow to come and go: one moment of the file, sustained.
    DS("FREEZE", "TEXTURE", B4(64, 20, 6, 94), FLAT, B4(89, 64, 0, 90), B4(95, 110, 1, 0), NO4, FLOOP("Vox")),
    // The file at a quarter of its speed, its pitch kept: a slow stretch.
    DS("STRETCH", "TEXTURE", B4(64, 0, 10, 82), FLAT, B4(89, 80, 0, 64), B4(60, 97, 1, 0), NO4, FLOOP("Vox")),
    // An octave up, a little detuned, wide: a shimmer over a pad.
    DS("SHIMMER", "TEXTURE", B4(96, 30, 20, 88), B4(0, 100, 20, 91), B4(97, 70, 30, 127), B4(95, 110, 1, 0), NO4, FPAD),
    // Detuned grains either side: a chorus of the sample, played by the notes.
    DS("CHORUS PAD", "CLOUD", B4(64, 25, 15, 88), FLAT, B4(97, 72, 18, 127), B4(95, 100, 0, 0), NO4, FPAD),
    // An octave down, dark and slow.
    DS("LOW CLOUD", "CLOUD", B4(32, 25, 20, 82), B4(0, 85, 25, 37), B4(89, 70, 0, 64), B4(77, 97, 0, 0), NO4, FLOOP("Chords")),
    // Struck grains from anywhere in the file, everywhere in the stereo field.
    DS("SCATTER", "RHYTHM", B4(64, 0, 127, 50), FLAT, B4(89, 64, 0, 127), B4(0, 55, 0, 1), NO4, FLOOP("Break")),
    // A few short struck grains, scattered in place and pitch: crackle and dust.
    DS("DUST", "RHYTHM", B4(64, 0, 127, 26), FLAT, B4(54, 64, 50, 110), B4(0, 75, 1, 1), NO4, FLOOP("Beat")),
    // Short grains, even and dense: the grain rate is heard as a pitch, the file as its colour.
    DS("BUZZ", "RHYTHM", B4(64, 30, 0, 43), FLAT, B4(123, 64, 0, 0), B4(0, 55, 0, 2), NO4, FLOOP("Vox")),
    // Long grains read backwards, held: a reversed bed.
    DS("REVERSE BED", "TEXTURE", B4(64, 40, 30, 98), FLAT, B4(78, 70, 0, 90), B4(95, 110, 3, 0), NO4, FLOOP("Chords")),
};

// --- WAVE MONO: TBL POS CUT RES / FDE TON - - / DEC ENV MOT LVL / ATK SUS REL FSU / WRP DET SUB GLD
//     / SCN: MOD SPD END CRV (machines/va.cpp's WAVE table; 19 §2). STRATA's WAVE MONO sounds
// (core/sounds.cpp, its sound reviews of 2026-11-27/29), byte for byte, then KERN's own scan presets. TBL bytes are table x 8 + 4: 4 CLASSIC, 12 PWM,
// 20 SYNC, 28 FORMANT, 36 RESO SAW, 44 HARMONICS, 52 FOLD, 60 PHASE DIST, 68 FM RATIO, 76 FM TINE,
// 84 DIGITAL, 92 VOWELS, 100 GROWL, 108 E-PIANO, 116 PLUCK, 124 MALLET. MOT 64 is none. SCN MOD
// 0 OFF 1 FWD 2 REV 3 LOOP 4 LREV 5 PING 6 RET 7 SINE 8 RAND 9 DRIFT; SPD 66 8 bars, 70 4, 74 2,
// 78 1 bar, 86 1/2, 98 1/4, 110 1/8, 118 1/16. TON 72 a 30 Hz high-pass, as VA. LVL levelled with
// tools/preset_probe to VA's -19 LUFS.
#define SCN_OFF B4(0, 78, 127, 64)
const Def kWave[] = {
    // CLASSIC at its first frame (a saw), the sub, a short sweep: a plain bass to start from.
    INIT("INIT", "BASS"),
    // The envelope sweeps the classic table from its sine to its square: a wavetable "wow". 4 kHz of the
    // line 12 dB closer to the bass loops than it was, the 31 Hz rumble gone.
    DW("SWEEP", "BASS", B4(4, 0, 80, 40), B4(0, 76, 0, 0), B4(60, 40, 110, 127), B4(0, 0, 0, 0),
       B4(0, 0, 30, 0), SCN_OFF, -1),
    // A resonant sweep with no filter in it: the RESO SAW table's peak moves with the envelope.
    DW("RESO", "BASS", B4(36, 10, 100, 0), B4(0, 76, 0, 0), B4(60, 10, 120, 127), B4(0, 0, 0, 0),
       B4(0, 0, 40, 0), SCN_OFF, -1),
    // A growl bass: the GROWL table half way, held, the envelope pulling it into the snarl. The filter
    // higher with more envelope (2026-11-29): its top was 25-30 dB short of the bass loops.
    DW("GROWL", "BASS", B4(100, 40, 76, 50), B4(0, 64, 0, 0), B4(70, 65, 100, 102), B4(0, 100, 20, 0),
       B4(0, 0, 70, 0), SCN_OFF, -1),
    // STRATA's FORMNT: A talking lead: FORMANT, two readers a little apart, a touch of glide. Less sub and
    // TON 76 under it (2026-11-29): a lead does not need the rumble. CUT 110 in KERN: at STRATA's 80
    // it sat 9.5 dB under the machine on KERN's lead phrase with LVL already at the top.
    DW("FORMANT", "LEAD", B4(28, 64, 110, 20), B4(0, 76, 0, 0), B4(60, 30, 90, 127), B4(0, 100, 20, 40),
       B4(0, 30, 20, 30), SCN_OFF, -1),
    // Early digital: the stepping DIGITAL spectra, short and bright. Bleeps and arps.
    DW("DIGI", "LEAD", B4(84, 30, 110, 30), B4(0, 64, 0, 0), B4(56, 40, 100, 127), B4(0, 0, 0, 0),
       B4(0, 0, 0, 0), SCN_OFF, -1),
    // A vowel lead: VOWELS opening from "oo" as the envelope rises, glide on every note. The filter higher
    // with more envelope (2026-11-29), so the vowels are heard.
    DW("VOWEL", "LEAD", B4(92, 20, 106, 20), B4(0, 64, 0, 0), B4(80, 35, 120, 79), B4(0, 110, 30, 60),
       B4(0, 40, 0, 40), SCN_OFF, -1),
    // A bent bass: PHASE DIST with WRP bending the cycle as well. CZ-style. CUT 80 opens 8 kHz by 14 dB;
    // the sub and TON 76 as the others.
    DW("WARP", "BASS", B4(60, 40, 80, 50), B4(0, 76, 0, 0), B4(60, 60, 90, 127), B4(0, 0, 0, 0),
       B4(60, 0, 40, 0), SCN_OFF, -1),
    // STRATA's FMBASS: An FM bass: the FM RATIO table, the sub under it (half what it was, TON 76 under 45
    // Hz), the filter more open.
    DW("FM BASS", "BASS", B4(68, 50, 82, 30), B4(0, 76, 0, 0), B4(60, 50, 40, 127), B4(0, 0, 0, 0),
       B4(0, 0, 50, 0), SCN_OFF, -1),
    // STRATA's ACIDWV: Acid on a wavetable: the SYNC table, resonant and closed, held, the envelope wide.
    // CUT 46 rather than 30: at 30 its fourth to eighth harmonics were 33-38 dB under the library's acid
    // one-shots, a thud more than a squelch (2026-11-29); the 500 Hz-2 kHz of a line 5-7 dB closer.
    DW("ACID", "ACID", B4(20, 30, 46, 96), B4(0, 64, 0, 0), B4(44, 100, 64, 81), B4(0, 100, 8, 0),
       B4(0, 0, 0, 0), SCN_OFF, -1),
    // STRATA's HARMBS: A harmonic bass: HARMONICS, the envelope adding partials, the sub under it. The
    // filter higher with more envelope (2026-11-29).
    DW("HARM BASS", "BASS", B4(44, 20, 76, 30), B4(0, 64, 0, 0), B4(60, 55, 90, 127), B4(0, 0, 0, 0),
       B4(0, 20, 100, 0), SCN_OFF, -1),
    // A fold lead: the FOLD table pushed by the envelope, held, a little glide. CUT 106 lets its highest
    // partials through (17 dB more), TON 80 (60 Hz) thins the low end a lead does not use.
    DW("FOLD", "LEAD", B4(52, 30, 106, 30), B4(0, 80, 0, 0), B4(70, 40, 110, 71), B4(0, 100, 30, 0),
       B4(30, 30, 0, 30), SCN_OFF, -1),
    // A tine: FM TINE from its sine, short, bright: a bell pluck for lines.
    DW("TINE", "PLUCK", B4(76, 10, 110, 10), B4(0, 64, 0, 0), B4(70, 20, 100, 110), B4(0, 0, 0, 0),
       B4(0, 0, 0, 0), SCN_OFF, -1),
    // STRATA's SCANLD: A scanning lead: each note runs HARMONICS from its sine to its brightest over one
    // beat, slow to start (SCN FWD, synced). MOT stays out of it, so the scan is the only movement. CUT
    // 110, so the scan reaches its brightest partials (its 4-8 kHz were 44-58 dB under the synth loops,
    // now about 33), and TON 80 as FOLD.
    DW("SCAN LEAD", "LEAD", B4(44, 0, 110, 20), B4(0, 80, 0, 0), B4(70, 20, 64, 74), B4(0, 100, 30, 0),
       B4(0, 30, 0, 30), B4(1, 96, 127, 90), -1),
    // A wobble bass: GROWL scanned up and back once a beat (SCN PING, synced), held. The filter higher
    // with more envelope (2026-11-29).
    DW("WOBBLE", "BASS", B4(100, 20, 86, 50), B4(0, 64, 0, 0), B4(70, 55, 64, 100), B4(0, 100, 20, 0),
       B4(0, 0, 70, 0), B4(5, 96, 110, 64), -1),
    // KERN's own (2026-12-13): the scan modes at work.
    // VOWELS scanned there and back every quarter: a talking bass.
    DW("TALK BASS", "BASS", B4(92, 0, 72, 30), B4(0, 74, 0, 0), B4(70, 30, 64, 108), B4(0, 100, 10, 0),
       B4(0, 0, 60, 0), B4(5, 98, 127, 64), -1),
    // PWM swept on a sine over a bar, detuned: the moving lead.
    DW("PWM LEAD", "LEAD", B4(12, 64, 84, 20), B4(0, 72, 0, 0), B4(80, 30, 64, 84), B4(10, 110, 50, 0),
       B4(0, 25, 30, 30), B4(7, 78, 127, 64), -1),
    // DIGITAL, a new random frame every 16th: a bleeping arp from one held line.
    DW("DIGI ARP", "LEAD", B4(84, 0, 100, 10), B4(0, 76, 0, 0), B4(70, 30, 64, 127), NO4,
       B4(0, 80, 20, 0), B4(8, 118, 127, 64), -1),
    // PLUCK's frames swept forward once over an eighth: a pluck that ends darker than it started.
    DW("PLUCK SWEEP", "PLUCK", B4(116, 0, 110, 20), B4(0, 76, 0, 0), B4(98, 40, 64, 127), NO4,
       B4(0, 0, 0, 0), B4(1, 110, 127, 64), -1),
    // SYNC's frames, the envelope moving them up, a little detune and glide. Play it high.
    DW("SYNC LEAD", "LEAD", B4(20, 30, 90, 20), B4(0, 72, 0, 0), B4(70, 40, 100, 84), B4(0, 100, 40, 0),
       B4(0, 30, 0, 40), SCN_OFF, -1),
};

// --- WAVE POLY: TBL POS CUT RES / FDE TON - - / DEC ENV MOT LVL / ATK SUS REL FSU / WRP DET SUB DRV
//     / SCN as WAVE MONO. Held presets keep LVL down, as VA POLY's; no sub under a chord. STRATA's
//     WAVE POLY sounds byte for byte (chords added: STRATA set them per pattern), then KERN's own.
const Def kWavePoly[] = {
    INIT("INIT", "PAD"),
    // A pad on HARMONICS: a slow swell, two readers beating, the envelope brightening it.
    DW("PAD", "PAD", B4(44, 30, 80, 20), B4(0, 64, 0, 0), B4(96, 30, 90, 67), B4(85, 89, 91, 40),
       B4(0, 60, 0, 0), SCN_OFF, 7),
    // STRATA's EPIANO: An electric piano: E-PIANO barking as it is struck and mellowing as it holds.
    DW("E-PIANO", "KEYS", B4(108, 20, 100, 10), B4(0, 64, 0, 0), B4(90, 20, 90, 56), B4(0, 70, 60, 64),
       B4(0, 20, 0, 0), SCN_OFF, 3),
    // A bell: FM TINE from its sine, the tine rising on the strike and ringing away.
    DW("BELL", "BELL", B4(76, 0, 110, 10), B4(0, 64, 0, 0), B4(110, 20, 110, 78), B4(0, 0, 0, 0),
       B4(0, 30, 0, 0), SCN_OFF, -1),
    // Mallets: the MALLET table at marimba, struck brighter. Chords and patterns.
    DW("MALLET", "BELL", B4(124, 30, 110, 10), B4(0, 64, 0, 0), B4(80, 20, 100, 127), B4(0, 0, 0, 0),
       B4(0, 0, 0, 0), SCN_OFF, -1),
    // A pluck: PLUCK from its bright end to its dull one as the envelope falls. The filter more open (CUT
    // 120: its top harmonics were 22-27 dB under the library's synth one-shots, about 13 now) and TON 80
    // (60 Hz) under it (2026-11-29).
    DW("PLUCK", "PLUCK", B4(116, 127, 120, 20), B4(0, 80, 0, 0), B4(70, 20, 0, 127), B4(0, 0, 0, 0),
       B4(0, 0, 0, 0), SCN_OFF, -1),
    // A choir: VOWELS held, two readers, a slow swell.
    DW("CHOIR", "PAD", B4(92, 50, 80, 10), B4(0, 64, 0, 0), B4(100, 20, 80, 64), B4(90, 100, 96, 50),
       B4(0, 50, 0, 0), SCN_OFF, 1),
    // STRATA's PWMPAD: A PWM pad: the PWM table's widths, two readers, held.
    DW("PWM PAD", "PAD", B4(12, 40, 80, 20), B4(0, 64, 0, 0), B4(96, 30, 100, 69), B4(80, 95, 90, 50),
       B4(0, 40, 0, 0), SCN_OFF, 1),
    // Glass: FM TINE held, two readers, a slow swell: a crystalline ambient pad.
    DW("GLASS", "PAD", B4(76, 60, 100, 10), B4(0, 64, 0, 0), B4(110, 20, 80, 46), B4(60, 90, 100, 30),
       B4(0, 40, 0, 0), SCN_OFF, 4),
    // STRATA's DIGPAD: A digital pad: the stepping DIGITAL spectra, held, the envelope moving through
    // them.
    DW("DIGI PAD", "PAD", B4(84, 40, 70, 20), B4(0, 64, 0, 0), B4(100, 30, 100, 64), B4(90, 100, 100, 40),
       B4(0, 50, 0, 0), SCN_OFF, 7),
    // STRATA's RESOPD: A resonant pad: RESO SAW's moving peak, held, a long slow sweep.
    DW("RESO PAD", "PAD", B4(36, 20, 90, 20), B4(0, 64, 0, 0), B4(110, 20, 110, 79), B4(90, 95, 100, 30),
       B4(0, 50, 0, 0), SCN_OFF, 1),
    // A stab on HARMONICS: short, warm, for dub chords. CUT 100 (its top harmonic was 26 dB under the
    // library's stabs, 7 now) and TON 78 to keep the chord off the bass (2026-11-29).
    DW("STAB", "STAB", B4(44, 60, 100, 30), B4(0, 78, 0, 0), B4(64, 50, 80, 117), B4(0, 0, 0, 0),
       B4(0, 20, 0, 0), SCN_OFF, 3),
    // STRATA's VOXSTB: A vowel stab: VOWELS opening on the strike. Chord hits that talk.
    DW("VOX STAB", "STAB", B4(92, 40, 90, 20), B4(0, 64, 0, 0), B4(60, 30, 100, 115), B4(0, 0, 0, 0),
       B4(0, 30, 0, 0), SCN_OFF, 3),
    // A drifting pad: VOWELS gliding between random vowels about every five seconds (SCN DRFT). Its own
    // filter decay and TON 76 (2026-11-29).
    DW("DRIFT", "DRONE", B4(92, 10, 80, 10), B4(40, 76, 0, 0), B4(100, 20, 64, 84), B4(90, 100, 96, 50),
       B4(0, 50, 0, 0), B4(9, 74, 110, 64), 7),
    // A swirling pad: the PWM table's widths swung to and fro about every three seconds (SCN SINE), free
    // of the tempo.
    DW("SWIRL", "PAD", B4(12, 0, 80, 20), B4(0, 64, 0, 0), B4(96, 30, 64, 47), B4(80, 95, 90, 50),
       B4(0, 40, 0, 0), B4(7, 78, 127, 64), 4),
    // KERN's own (2026-12-13).
    // RESO SAW from its first frame to its last over eight bars: a pad that opens over a phrase.
    DW("SWEEP PAD", "PAD", B4(36, 0, 80, 40), B4(0, 78, 0, 0), B4(100, 10, 64, 54), B4(50, 110, 80, 0),
       B4(0, 35, 0, 0), B4(1, 66, 127, 64), 1),
    // FM RATIO's frames, the envelope sweeping them down: FM-like keys. MAJ7.
    DW("FM KEYS", "KEYS", B4(68, 60, 100, 10), B4(0, 78, 0, 0), B4(70, 20, 30, 70), B4(0, 50, 50, 0),
       B4(0, 10, 0, 0), SCN_OFF, 4),
    // GROWL in fifths, driven, short: the rave stab on a wavetable.
    DW("GROWL STAB", "STAB", B4(100, 40, 84, 40), B4(0, 80, 0, 0), B4(60, 50, 90, 127), NO4,
       B4(20, 30, 0, 50), SCN_OFF, 8),
    // DIGITAL, short and bright, the envelope moving the frames: a stab. MIN7.
    DW("DIGI STAB", "STAB", B4(84, 30, 90, 30), B4(0, 80, 0, 0), B4(50, 60, 96, 117), NO4,
       B4(0, 20, 0, 20), SCN_OFF, 3),
};
#undef SCN_OFF

// --- FM4: ALG RTA RTB IDX / DRV CUT RES MODE (the insert chain) / DEC MDC FBK LVL / ATK SUS REL MAT
//     / DET RTC MSU VIX / TLT KTR (bytes 40, 41). machines/fm4.hpp, 19 §3. STRATA's FM presets (core/sounds.cpp)
//     mapped onto FM4's knobs (19 §6: spectra within 1-2 dB of STRATA's voice), then KERN's own.
// ALG bytes 16 a + 8: 8 4>3>2>1, 24 3+4>2>1, 40 3>2+4>1, 56 4>3+2>1, 72 4>3,2>1, 88 4>1,2,3,
// 104 4>3,1,2, 120 1+2+3+4. Ratio bytes: 8 x0.5, 18 x1, 24 x1.41, 29 x1.5, 34 x2, 40 x2.5, 45 x2.76,
// 50 x3, 56 x3.5, 61 x4, 72 x5, 77 x5.41, 82 x6, 88 x7, 93 x8, 114 x12, 120 x14. The chain's MODE:
// 0 OFF, 19 LP12, 37 LP24. TLT 64 is operators 3 and 4 as deep as 2, 0 leaves them out.
#define FM_OPEN B4(0, 127, 20, 19)
const Def kFm4[] = {
    // The stack at ratio 1 throughout, a quarter-second brightness that falls to a sine: a soft
    // FM key to start from.
    INIT("INIT", "KEYS"),
    // STRATA's EPIANO: An electric piano: two pairs at 1:1, a hair of detune, the strike bright (IDX 95,
    // the index envelope at the top) and the ring mellow; VEL makes a hard hit bark.
    DW("E-PIANO", "KEYS", B4(72, 18, 18, 95), FM_OPEN, B4(98, 88, 7, 70), B4(14, 0, 43, 15),
       B4(34, 18, 0, 120), B4(64, 60, 0, 0), -1),
    // STRATA's BELL: A bell: 1:3.5, inharmonic, ringing for seconds while the index falls away.
    DW("BELL", "BELL", B4(72, 56, 18, 60), FM_OPEN, B4(116, 105, 0, 66), B4(14, 0, 43, 15),
       B4(45, 56, 17, 60), B4(64, 30, 0, 0), -1),
    // STRATA's CHIME: A chime: 1:14, high glassy partials over a long ring.
    DW("CHIME", "BELL", B4(72, 120, 18, 40), FM_OPEN, B4(120, 110, 0, 67), B4(14, 0, 43, 15),
       B4(34, 120, 17, 60), B4(64, 30, 0, 0), -1),
    // STRATA's MALLET: Mallets: 1:4, the index all in the strike.
    DW("MALLET", "BELL", B4(72, 61, 18, 40), FM_OPEN, B4(78, 69, 0, 81), B4(14, 0, 43, 15),
       B4(0, 61, 0, 80), B4(64, 40, 0, 0), -1),
    // STRATA's GLASS: Glass: 1:7, bright and brittle, the feedback adding a breath.
    DW("GLASS", "BELL", B4(56, 88, 18, 45), FM_OPEN, B4(88, 78, 15, 86), B4(14, 0, 43, 15),
       B4(22, 88, 17, 70), B4(64, 50, 0, 0), -1),
    // STRATA's BASS: A bass: the full stack with feedback, short and growling, the index snapping shut.
    DW("FM BASS", "BASS", B4(8, 18, 18, 80), FM_OPEN, B4(64, 55, 40, 92), B4(14, 0, 43, 15),
       B4(0, 18, 17, 70), B4(64, 0, 0, 0), -1),
    // STRATA's ORGAN: An organ: four sines at 1 and 2, detuned into a chorus, held, the feedback adding
    // the upper drawbars.
    DW("ORGAN", "KEYS", B4(120, 34, 18, 30), FM_OPEN, B4(68, 59, 22, 56), B4(14, 127, 56, 15),
       B4(34, 34, 127, 0), B4(64, 0, 0, 0), -1),
    // STRATA's BRASS: Brass: a slow index rise to a held, half-open tone, feedback for the rasp. FIFTH.
    DW("BRASS", "PAD", B4(40, 18, 18, 75), FM_OPEN, B4(83, 74, 37, 45), B4(49, 100, 63, 55),
       B4(22, 18, 94, 60), B4(64, 40, 0, 0), 8),
    // STRATA's PAD: A pad: one modulator under three carriers, a slow swell, detuned, held. MAJ7.
    DW("PAD", "PAD", B4(88, 18, 18, 60), FM_OPEN, B4(92, 83, 29, 52), B4(94, 110, 102, 105),
       B4(67, 18, 95, 30), B4(64, 30, 0, 0), 4),
    // STRATA's DRONE: A drone: three carriers over one modulator, a slow swell, the index held, feedback
    // for breath.
    DW("DRONE", "DRONE", B4(88, 34, 18, 50), FM_OPEN, B4(102, 92, 29, 60), B4(67, 120, 109, 75),
       B4(56, 34, 118, 30), B4(64, 30, 0, 0), -1),
    // STRATA's BLIP: A blip: two pairs at 1:1, the index all in the strike, short. The bleep in bleep
    // techno.
    DW("BLIP", "PLUCK", B4(72, 18, 18, 90), FM_OPEN, B4(59, 51, 0, 120), B4(14, 0, 43, 15),
       B4(0, 18, 0, 80), B4(64, 40, 0, 0), -1),
    // STRATA's DUBSTB: A dub stab: pairs at 1:1, the index falling over a medium decay, a touch of detune
    // and feedback. MIN7.
    DW("DUB STAB", "STAB", B4(72, 18, 18, 80), FM_OPEN, B4(73, 65, 22, 74), B4(14, 0, 43, 15),
       B4(22, 18, 17, 60), B4(64, 50, 0, 0), 3),
    // KERN's own (2026-12-13).
    // Two pairs: 2>1 the body, 4>3 a x14 tine on the strike, a little detune. Velocity opens it.
    DW("TINE EP", "KEYS", B4(72, 18, 18, 46), FM_OPEN, B4(96, 50, 0, 71), B4(0, 0, 50, 0),
       B4(20, 120, 0, 110), B4(60, 0, 0, 0), -1),
    // 3>2 and a x0.5 4 into 1, feedback, a fast index fall, held, through the chain's LP24: the
    // DX bass.
    DW("GLASS BASS", "BASS", B4(40, 18, 18, 76), B4(0, 90, 30, 37), B4(70, 40, 40, 82), B4(0, 80, 20, 0),
       B4(0, 8, 0, 64), B4(40, 0, 0, 0), -1),
    // Inharmonic stack with feedback, short: a metallic stab on MIN7.
    DW("METAL STAB", "STAB", B4(8, 24, 45, 90), FM_OPEN, B4(60, 60, 60, 87), NO4,
       B4(0, 77, 0, 80), B4(50, 0, 0, 0), 3),
    // 4>3 at x7 beside two plain carriers at x2 and x3: a bright digital chord, MIN9.
    DW("DIGI CHORD", "STAB", B4(104, 34, 50, 50), FM_OPEN, B4(64, 50, 0, 78), NO4,
       B4(0, 88, 0, 64), B4(64, 0, 0, 0), 7),
};
#undef FM_OPEN

// The chain's FLTR page for the keys: drive off, LP12 open with a little resonance (FM4's).
#define KEYS_OPEN B4(0, 127, 20, 19)
// --- E-PIANO: TYP TON BRK - / chain (DRV CUT RES MODE) / DEC BEL HAM LVL / - - REL - / TRR TRD - VTN / KTK (byte 40).
//     machines/keys.hpp, 33 §2. TYP: 32 TINE, 96 REED. Chord indices: 3 MIN7, 4 MAJ7, 7 MIN9.
const Def kEpiano[] = {
    INIT("INIT", "KEYS"),
    // A Rhodes-like tine, mellow: soft bell, a little bark, a slow auto-pan.
    DW("MELLOW TINE", "KEYS", B4(32, 58, 30, 0), KEYS_OPEN, B4(88, 50, 34, 91), B4(0, 0, 70, 0),
       B4(55, 30, 0, 80), B4(40, 0, 0, 0), -1),
    // The suitcase: a bright tine with real bark and the pan tremolo going.
    DW("SUITCASE", "KEYS", B4(32, 84, 74, 0), KEYS_OPEN, B4(80, 62, 40, 105), B4(0, 0, 60, 0),
       B4(66, 74, 0, 100), B4(45, 0, 0, 0), -1),
    // Struck hard: the dynamic range of the pickup, bright and barking at the top of the velocity.
    DW("DYNO", "KEYS", B4(32, 96, 104, 0), KEYS_OPEN, B4(70, 92, 50, 105), B4(0, 0, 55, 0),
       B4(0, 0, 0, 120), B4(30, 0, 0, 0), -1),
    // Mostly the tine's bell, long: a glassy ring for slow lines.
    DW("TINE BELLS", "BELL", B4(32, 104, 22, 0), KEYS_OPEN, B4(104, 122, 20, 97), B4(0, 0, 82, 0),
       B4(40, 40, 0, 70), B4(0, 0, 0, 0), -1),
    // A Wurlitzer-like reed: nasal, short, a little tremolo.
    DW("WURLY", "KEYS", B4(96, 72, 64, 0), KEYS_OPEN, B4(58, 50, 44, 125), B4(0, 0, 48, 0),
       B4(60, 40, 0, 90), B4(35, 0, 0, 0), -1),
    // The reed pushed: bark at the strike, closing to a hollow tone; velocity does the work.
    DW("WURLY BARK", "KEYS", B4(96, 86, 112, 0), KEYS_OPEN, B4(52, 74, 56, 127), B4(0, 0, 44, 0),
       B4(0, 0, 0, 120), B4(20, 0, 0, 0), -1),
    // Short reed chord, no tremolo: a minor seventh stab.
    DW("REED STAB", "STAB", B4(96, 80, 78, 0), KEYS_OPEN, B4(34, 40, 30, 111), B4(0, 0, 30, 0),
       B4(0, 0, 0, 100), B4(30, 0, 0, 0), 3),
    // The tine through a dark low-pass: a lo-fi loop piano.
    DW("LOFI TINE", "KEYS", B4(32, 44, 46, 0), B4(0, 88, 24, 19), B4(80, 34, 50, 100), B4(0, 0, 66, 0),
       B4(40, 54, 0, 60), B4(60, 0, 0, 0), -1),
    // A long tine chord, little bark, the auto-pan slow and wide: a pad from keys.
    DW("TINE PAD", "PAD", B4(32, 40, 18, 0), KEYS_OPEN, B4(116, 34, 12, 62), B4(0, 0, 100, 0),
       B4(30, 100, 0, 40), B4(70, 0, 0, 0), 4),
    // Rounded and quick to let go: for chords played short.
    DW("SOFT KEYS", "KEYS", B4(32, 36, 20, 0), KEYS_OPEN, B4(64, 30, 40, 99), B4(0, 0, 40, 0),
       B4(0, 0, 0, 70), B4(70, 0, 0, 0), -1),
    // Low keys: a tine's weight for a bass line, bell and tremolo off.
    DW("BASS EP", "BASS", B4(32, 40, 60, 0), KEYS_OPEN, B4(70, 12, 60, 103), B4(0, 0, 32, 0),
       B4(0, 0, 0, 100), B4(0, 0, 0, 0), -1),
    // A minor ninth stab on the tine: soul, bright at the strike.
    DW("SOUL STAB", "STAB", B4(32, 80, 66, 0), KEYS_OPEN, B4(54, 70, 44, 86), B4(0, 0, 36, 0),
       B4(0, 0, 0, 110), B4(30, 0, 0, 0), 7),
};

// --- ORGAN: 16' 5 1/3' 8' 4' / chain parked / PRC CLK DRV LVL / ATK - REL LES / LSD - 1' - / 2 2/3' 2' 1 3/5' 1 1/3'.
//     machines/keys.hpp, 33 §3. DB(n): the byte of drawbar position n (0-8). PRC 12 OFF, 38 2ND FAST, 64 2ND SLOW,
//     89 3RD FAST, 115 3RD SLOW. LES 21 STOP, 64 SLOW, 106 FAST.
#define DB(n) ((n) == 0 ? 0 : (n) == 1 ? 16 : (n) == 2 ? 32 : (n) == 3 ? 48 : (n) == 4 ? 63 : (n) == 5 ? 79 : (n) == 6 ? 95 : (n) == 7 ? 111 : 127)
// d16 d513 d8 d4 | d223 d2 d135 d113 | d1
#define ORG(d16, d513, d8, d4, d223, d2, d135, d113, d1, perc, click, drive, lvl, atk, rel, les, lsd, chord, name, cat) \
    DW(name, cat, B4(DB(d16), DB(d513), DB(d8), DB(d4)), B4(0, 127, 20, 0), B4(perc, click, drive, lvl), \
       B4(atk, 0, rel, les), B4(lsd, 0, DB(d1), 0), B4(DB(d223), DB(d2), DB(d135), DB(d113)), chord)
const Def kOrgan[] = {
    INIT("INIT", "KEYS"),
    // Jimmy Smith's 888000000 with the third harmonic percussion, fast rotor: the jazz organ.
    ORG(8, 8, 8, 0, 0, 0, 0, 0, 0, 89, 70, 30, 89, 20, 36, 106, 100, -1, "JIMMY", "KEYS"),
    // Full drawbars, slow rotor, a church's weight.
    ORG(8, 8, 8, 8, 8, 8, 8, 8, 8, 12, 40, 30, 76, 24, 50, 64, 110, -1, "FULL ORGAN", "KEYS"),
    // Rock: 888800000 driven hard, rotor slow.
    ORG(8, 8, 8, 8, 0, 0, 0, 0, 0, 12, 50, 100, 56, 14, 30, 64, 100, -1, "ROCK ORGAN", "KEYS"),
    // Gospel: the 16' and 8' deep, the upper work bright, fast rotor.
    ORG(8, 7, 8, 6, 5, 4, 0, 0, 0, 38, 56, 60, 74, 20, 40, 106, 120, -1, "GOSPEL", "KEYS"),
    // Reggae bubble: 8' and 4' only, the 2nd percussion, no rotor, short.
    ORG(0, 0, 8, 6, 0, 0, 0, 0, 0, 38, 90, 20, 90, 6, 14, 21, 0, -1, "BUBBLE", "KEYS"),
    // Soft flutes, 8' and 4' and a breath of 2': a pipe organ's flute stop.
    ORG(0, 0, 8, 4, 0, 2, 0, 0, 0, 12, 24, 0, 115, 40, 60, 64, 70, -1, "FLUTES", "KEYS"),
    // A percussive lead: 8' with the third harmonic ringing, the rotor off.
    ORG(0, 0, 8, 0, 0, 0, 0, 0, 3, 115, 80, 40, 81, 8, 20, 21, 0, -1, "PERC LEAD", "KEYS"),
    // Drawbars up and driven, short: a stab for techno chords on a minor seventh.
    ORG(8, 0, 8, 8, 0, 0, 0, 0, 0, 12, 90, 120, 59, 4, 12, 21, 0, 3, "ORGAN STAB", "STAB"),
    // A slow, wide chord: the 16' and the upper partials with the rotor slow.
    ORG(7, 0, 8, 5, 4, 0, 0, 0, 4, 12, 20, 40, 52, 60, 90, 64, 120, 4, "SLOW CHORD", "PAD"),
    // A tonewheel bass: 16' and 8' with the click, no rotor.
    ORG(8, 0, 4, 0, 0, 0, 0, 0, 0, 12, 60, 50, 107, 6, 20, 21, 0, -1, "ORGAN BASS", "BASS"),
};
#undef ORG
#undef DB

// --- STRINGS: VLN VLA CEL - / chain / BRT - DET LVL / ATK - REL - / ENS ERT EDP VIB. machines/keys.hpp, 33 §4.
const Def kStrings[] = {
    INIT("INIT", "PAD"),
    // The Solina's sound: all three registrations, the ensemble full, a slow bloom.
    DW("SOLINA", "PAD", B4(110, 80, 60, 0), KEYS_OPEN, B4(64, 0, 40, 75), B4(40, 0, 60, 0),
       B4(110, 50, 80, 40), B4(0, 0, 0, 0), -1),
    // Violins alone, bright and thin, with some vibrato on the top.
    DW("VIOLINS", "PAD", B4(122, 20, 0, 0), KEYS_OPEN, B4(84, 0, 50, 96), B4(44, 0, 62, 0),
       B4(110, 56, 80, 70), B4(0, 0, 0, 0), -1),
    // Cellos and violas: dark, wide, slow ensemble.
    DW("CELLOS", "PAD", B4(0, 70, 120, 0), KEYS_OPEN, B4(40, 0, 36, 70), B4(50, 0, 70, 0),
       B4(120, 30, 90, 20), B4(0, 0, 0, 0), -1),
    // A pad that takes four seconds to arrive and a long time to leave.
    DW("SLOW PAD", "PAD", B4(100, 100, 80, 0), KEYS_OPEN, B4(56, 0, 70, 41), B4(96, 0, 100, 0),
       B4(120, 30, 100, 50), B4(0, 0, 0, 0), 4),
    // Staccato: no attack to speak of and a short release, chords on a minor seventh.
    DW("STACCATO", "STAB", B4(110, 70, 40, 0), KEYS_OPEN, B4(76, 0, 20, 70), B4(0, 0, 36, 0),
       B4(90, 60, 40, 30), B4(0, 0, 0, 0), 3),
    // An arpeggiator's string: bright with a snappy attack and little ensemble, for single lines.
    DW("ARP STRINGS", "PLUCK", B4(120, 40, 10, 0), KEYS_OPEN, B4(90, 0, 24, 112), B4(2, 0, 40, 0),
       B4(40, 60, 40, 10), B4(0, 0, 0, 0), -1),
    // Old tape strings: detuned, the vibrato up, the filter taking the top off.
    DW("VINTAGE", "PAD", B4(100, 90, 70, 0), B4(0, 92, 30, 19), B4(48, 0, 90, 61), B4(40, 0, 70, 0),
       B4(110, 40, 100, 100), B4(0, 0, 0, 0), -1),
    // A big major seventh chord under everything.
    DW("STRING BED", "PAD", B4(90, 80, 70, 0), KEYS_OPEN, B4(60, 0, 50, 44), B4(60, 0, 80, 0),
       B4(100, 40, 90, 40), B4(0, 0, 0, 0), 4),
    // Dark, close, and moving a little: a drone for a breakdown.
    DW("DARK ENSEMBLE", "DRONE", B4(20, 80, 120, 0), B4(0, 70, 30, 19), B4(30, 0, 60, 68), B4(80, 0, 100, 0),
       B4(120, 20, 110, 60), B4(0, 0, 0, 0), -1),
    // A minor ninth for slow chord changes.
    DW("MINOR NINTH", "PAD", B4(100, 90, 60, 0), KEYS_OPEN, B4(60, 0, 40, 43), B4(52, 0, 70, 0),
       B4(110, 50, 80, 50), B4(0, 0, 0, 0), 7),
};

// --- ACID: WAV CUT RES ENV / - TON - - / DEC ACC SLD LVL / ATK KTK REL - / DRV TUN SUB ASW. machines/acid.hpp, 33 §5.
#define ACID_FLT B4(0, 72, 0, 0)
const Def kAcid[] = {
    INIT("INIT", "ACID"),
    // The 303 as it was: a saw, a closed cutoff, resonance at four fifths, the envelope half way.
    D("ACID CLASSIC", "ACID", B4(0, 52, 100, 90), ACID_FLT, B4(42, 100, 40, 82), B4(10, 0, 40, 0), B4(0, 64, 0, 70)),
    // Resonance up, a deep sweep and heavy accents: the squelch.
    D("SQUELCH", "ACID", B4(0, 40, 118, 110), ACID_FLT, B4(36, 127, 44, 77), B4(10, 0, 40, 0), B4(10, 64, 0, 100)),
    // The square wave: hollower, a woodwind's vowel under the acid.
    D("SQUARE ACID", "ACID", B4(127, 56, 90, 80), ACID_FLT, B4(40, 100, 40, 68), B4(10, 0, 40, 0), B4(0, 64, 0, 70)),
    // A sub an octave down and a low cutoff: acid with weight, for the floor.
    D("DEEP ACID", "ACID", B4(0, 34, 92, 70), ACID_FLT, B4(34, 90, 40, 74), B4(10, 0, 60, 0), B4(20, 64, 90, 60)),
    // The cutoff open and the envelope shallow: a resonant lead.
    D("RESO LEAD", "ACID", B4(40, 82, 110, 50), ACID_FLT, B4(70, 80, 30, 125), B4(16, 0, 60, 0), B4(0, 64, 0, 60)),
    // Short decays, little resonance: the rolling bassline under a four on the floor.
    D("ROLLER", "ACID", B4(0, 46, 60, 76), ACID_FLT, B4(18, 100, 30, 82), B4(8, 0, 30, 0), B4(0, 64, 20, 50)),
    // Everything up: resonance at the edge of singing, a long decay, drive.
    D("SCREAM", "ACID", B4(0, 60, 124, 120), ACID_FLT, B4(70, 127, 50, 73), B4(10, 0, 40, 0), B4(60, 64, 0, 127)),
    // Long slides: the notes glide into each other when a step carries SLIDE.
    D("FAT SLIDE", "ACID", B4(0, 44, 84, 80), ACID_FLT, B4(48, 90, 100, 78), B4(10, 0, 50, 0), B4(20, 64, 80, 60)),
    // Driven and gritty: the signal into a hard stage.
    D("DRIVEN ACID", "ACID", B4(0, 50, 96, 90), ACID_FLT, B4(40, 100, 40, 78), B4(10, 0, 40, 0), B4(110, 64, 40, 70)),
    // Quiet envelope, low resonance, a pluck: a minimal bass.
    D("MINIMAL", "ACID", B4(30, 38, 50, 40), ACID_FLT, B4(24, 70, 30, 119), B4(6, 0, 50, 0), B4(0, 64, 40, 20)),
};
// --- PLUCK: EXC TON PCK - / chain (DRV CUT RES MODE) / DEC DMP BDY LVL / - KTK REL - / - TUN STR VTN. machines/pluck.hpp, 53 §2.
#define PL_OPEN B4(0, 127, 20, 19)
const Def kPluck[] = {
    INIT("INIT", "PLUCK"),
    // A steel string picked near the bridge: a noise pluck, the highs fading first.
    DW("GUITAR", "PLUCK", B4(15, 75, 35, 0), PL_OPEN, B4(72, 55, 25, 82), B4(0, 50, 60, 0), B4(0, 64, 0, 80), B4(0, 0, 0, 0), -1),
    // Softer: a finger on a nylon string, dull and round.
    DW("NYLON", "PLUCK", B4(10, 45, 45, 0), PL_OPEN, B4(66, 72, 30, 80), B4(0, 50, 70, 0), B4(0, 64, 0, 60), B4(0, 0, 0, 0), -1),
    // Bright and long, a little tone off the end of the string.
    DW("HARP", "PLUCK", B4(25, 95, 12, 0), PL_OPEN, B4(88, 28, 10, 77), B4(0, 40, 80, 0), B4(0, 64, 0, 60), B4(0, 0, 0, 0), -1),
    // A saw in the string: the sharp, synthetic pluck of a techno stab, decaying fast.
    DW("TECHNO PLUCK", "PLUCK", B4(110, 95, 15, 0), PL_OPEN, B4(40, 60, 55, 100), B4(0, 60, 25, 0), B4(0, 64, 0, 100), B4(0, 0, 0, 0), -1),
    // Short and even, for sixteenth arpeggios: each note gone before the next.
    DW("ARP PLUCK", "PLUCK", B4(100, 80, 10, 0), PL_OPEN, B4(34, 70, 30, 109), B4(0, 70, 20, 0), B4(0, 64, 0, 70), B4(0, 0, 0, 0), -1),
    // The saw pluck as a minor seventh chord: a stab with the string's own decay.
    DW("STAB MIN7", "STAB", B4(105, 90, 15, 0), PL_OPEN, B4(46, 50, 20, 78), B4(0, 60, 30, 0), B4(0, 64, 0, 90), B4(0, 0, 0, 0), 3),
    // A minor ninth, darker and longer: the dub chord.
    DW("DEEP STAB", "STAB", B4(90, 60, 40, 0), PL_OPEN, B4(56, 40, 40, 63), B4(0, 40, 40, 0), B4(0, 64, 0, 60), B4(0, 0, 0, 0), 7),
    // A major seventh left to ring for seconds: a pad made of plucks.
    DW("PLUCK PAD", "PAD", B4(60, 60, 20, 0), PL_OPEN, B4(110, 30, 10, 45), B4(0, 20, 110, 0), B4(0, 64, 0, 40), B4(0, 0, 0, 0), 4),
    // STRETCH turns the harmonics inharmonic: a struck glass.
    DW("GLASS BELL", "BELL", B4(40, 115, 10, 0), PL_OPEN, B4(100, 20, 40, 73), B4(0, 30, 100, 0), B4(0, 64, 90, 60), B4(0, 0, 0, 0), -1),
    // A short bar, the body's thump under it.
    DW("MARIMBA", "BELL", B4(20, 80, 50, 0), PL_OPEN, B4(34, 70, 90, 98), B4(0, 40, 25, 0), B4(0, 64, 60, 70), B4(0, 0, 0, 0), -1),
    // A touch of stiffness and a hard hammer: the beginning of a piano.
    DW("PIANO STRING", "KEYS", B4(30, 70, 30, 0), PL_OPEN, B4(80, 35, 50, 81), B4(0, 60, 50, 0), B4(0, 64, 30, 100), B4(0, 0, 0, 0), -1),
    // A bass pluck with its body: for a rolling line at C2.
    DW("SUB PLUCK", "BASS", B4(30, 55, 40, 0), PL_OPEN, B4(45, 50, 80, 78), B4(0, 30, 30, 0), B4(0, 64, 0, 50), B4(0, 0, 0, 0), -1),
    // A tine in a box: a quick pluck, a clear second partial.
    DW("KALIMBA", "BELL", B4(60, 110, 20, 0), PL_OPEN, B4(55, 45, 60, 90), B4(0, 50, 60, 0), B4(0, 64, 40, 80), B4(0, 0, 0, 0), -1),
    // A fifth that does not stop: the loop gain is almost 1.
    DW("DRONE STRING", "DRONE", B4(50, 50, 30, 0), PL_OPEN, B4(127, 15, 10, 43), B4(0, 0, 127, 0), B4(0, 64, 10, 30), B4(0, 0, 0, 0), 8),
};
#undef PL_OPEN

// --- SUPER: DET MIX SUB - / chain (tone) / DEC CUT RES LVL / ATK SUS REL ENV / FDC - DRV VFL / KTK. machines/supersaw.hpp, 53 §3.
#define SS_FLT B4(0, 72, 0, 0)
const Def kSuper[] = {
    INIT("INIT", "STAB"),
    // Seven saws and a closing filter: the stab, a minor seventh.
    DW("TRANCE STAB", "STAB", B4(95, 110, 0, 0), SS_FLT, B4(50, 80, 30, 92), B4(0, 0, 40, 100), B4(50, 0, 0, 50), B4(60, 0, 0, 0), 3),
    // Gentler: less detune, the filter opening less. For a minor chord under a melody.
    DW("MELODIC STAB", "STAB", B4(75, 100, 10, 0), SS_FLT, B4(56, 70, 25, 86), B4(0, 0, 50, 96), B4(60, 0, 10, 40), B4(50, 0, 0, 0), 3),
    // One note, seven saws, the cutoff sweeping at the strike.
    DW("SUPER LEAD", "LEAD", B4(70, 100, 20, 0), SS_FLT, B4(60, 95, 30, 50), B4(8, 100, 50, 80), B4(60, 0, 20, 60), B4(64, 0, 0, 0), -1),
    // All the detune and all the saws on a major chord: a hands-up lead.
    DW("ANTHEM", "LEAD", B4(110, 127, 30, 0), SS_FLT, B4(70, 110, 20, 36), B4(10, 110, 60, 70), B4(70, 0, 30, 40), B4(70, 0, 0, 0), 2),
    // A slow attack and release, the filter still: a chord bed.
    DW("SAW PAD", "PAD", B4(100, 90, 10, 0), SS_FLT, B4(70, 70, 20, 38), B4(70, 110, 80, 64), B4(80, 0, 0, 0), B4(40, 0, 0, 0), 4),
    // The cutoff opens through the whole attack: a chord that rises.
    DW("SWELL", "PAD", B4(90, 100, 20, 0), SS_FLT, B4(80, 40, 25, 45), B4(100, 110, 90, 110), B4(100, 0, 0, 0), B4(30, 0, 0, 0), 2),
    // One detune, a fast filter: a synthetic pluck.
    DW("SAW PLUCK", "PLUCK", B4(40, 60, 0, 0), SS_FLT, B4(48, 70, 20, 114), B4(0, 0, 30, 90), B4(30, 0, 0, 50), B4(60, 0, 0, 0), -1),
    // A minor ninth, the filter breathing once a note.
    DW("DREAM CHORDS", "PAD", B4(85, 95, 10, 0), SS_FLT, B4(80, 65, 15, 38), B4(50, 100, 70, 70), B4(90, 0, 0, 20), B4(40, 0, 0, 0), 7),
    // Detuned saws and a sub under a low cutoff: a growling bass.
    DW("REESE", "BASS", B4(35, 60, 70, 0), SS_FLT, B4(60, 55, 45, 66), B4(0, 127, 30, 90), B4(40, 0, 25, 30), B4(40, 0, 0, 0), -1),
    // Short and tight: for a sixteenth bassline.
    DW("ROLLING SAW", "BASS", B4(25, 50, 90, 0), SS_FLT, B4(40, 50, 20, 113), B4(0, 0, 20, 80), B4(30, 0, 0, 50), B4(50, 0, 0, 0), -1),
    // A fifth on every note: a thick lead.
    DW("POWER FIFTHS", "LEAD", B4(80, 100, 20, 0), SS_FLT, B4(60, 100, 25, 36), B4(5, 110, 50, 70), B4(60, 0, 30, 50), B4(60, 0, 0, 0), 8),
    // Everything up and driven: the rave stab sustained.
    DW("HOOVER", "LEAD", B4(127, 127, 40, 0), SS_FLT, B4(75, 80, 40, 51), B4(5, 110, 60, 90), B4(60, 0, 70, 50), B4(50, 0, 0, 0), -1),
    // A major seventh, short, the filter fast.
    DW("PLUCK CHORD", "STAB", B4(60, 90, 0, 0), SS_FLT, B4(40, 75, 30, 117), B4(0, 0, 35, 95), B4(35, 0, 0, 50), B4(50, 0, 0, 0), 4),
    // A saw bass with the sub up: weight under a kick.
    DW("WIDE SUB", "BASS", B4(20, 40, 127, 0), SS_FLT, B4(70, 40, 20, 71), B4(0, 127, 40, 70), B4(50, 0, 0, 30), B4(30, 0, 0, 0), -1),
};

// --- NOISE: COL SWP DST TUN / chain (tone) / DEC CUT RES LVL / ATK SUS REL MOD / TIM - SPR MOT / KTK. machines/noise.hpp, 53 §4.
const Def kNoise[] = {
    INIT("INIT", "TEXTURE"),
    // A band-pass climbing four and a half octaves over about four seconds: the build before a drop.
    DW("RISER", "RISER", B4(20, 64, 0, 0), SS_FLT, B4(60, 100, 50, 42), B4(110, 127, 50, 64), B4(90, 0, 127, 0), B4(0, 0, 0, 0), -1),
    // The same, downward: the cutoff falls five octaves.
    DW("FALL", "RISER", B4(10, 20, 0, 0), SS_FLT, B4(100, 105, 45, 41), B4(0, 127, 60, 64), B4(80, 0, 127, 0), B4(0, 0, 0, 0), -1),
    // Pink noise through a drifting band: the bed under a breakdown.
    DW("WIND", "WIND", B4(64, 64, 0, 0), SS_FLT, B4(60, 70, 60, 59), B4(90, 100, 70, 32), B4(60, 0, 127, 100), B4(0, 0, 0, 0), -1),
    // One burst, the filter closing fast: a crash and gone.
    DW("IMPACT", "HIT", B4(0, 20, 0, 0), SS_FLT, B4(60, 105, 30, 91), B4(0, 0, 60, 20), B4(40, 0, 127, 0), B4(0, 0, 0, 0), -1),
    // Dense ticks through a high band: rain on a window.
    DW("RAIN", "TEXTURE", B4(40, 64, 90, 0), SS_FLT, B4(60, 110, 30, 76), B4(30, 127, 60, 100), B4(60, 0, 127, 60), B4(0, 0, 0, 0), -1),
    // Brown noise and sparse crackle: the floor of an old record.
    DW("VINYL", "TEXTURE", B4(80, 64, 40, 0), SS_FLT, B4(60, 90, 20, 63), B4(20, 127, 60, 40), B4(60, 0, 100, 20), B4(0, 0, 0, 0), -1),
    // Noise through a comb at the note: it breathes the pitch.
    DW("BREATH", "TONAL", B4(10, 64, 0, 100), SS_FLT, B4(70, 100, 20, 64), B4(60, 127, 70, 20), B4(60, 0, 127, 40), B4(60, 0, 0, 0), -1),
    // The comb at its limit and a resonant filter: a thin, wandering whistle.
    DW("WHISTLE", "TONAL", B4(0, 64, 0, 127), SS_FLT, B4(60, 90, 80, 125), B4(40, 127, 70, 30), B4(60, 0, 100, 60), B4(70, 0, 0, 0), -1),
    // Brown noise swelling and ebbing: the sea.
    DW("WAVES", "WIND", B4(95, 70, 0, 0), SS_FLT, B4(80, 50, 40, 56), B4(100, 127, 90, 20), B4(110, 0, 127, 100), B4(0, 0, 0, 0), -1),
    // A short high-passed burst: an off-beat hat made of noise.
    DW("STEAM", "HIT", B4(0, 64, 0, 0), SS_FLT, B4(40, 110, 20, 91), B4(0, 0, 50, 127), B4(40, 0, 127, 0), B4(0, 0, 0, 0), -1),
    // A quiet bed of hiss: under a pad, it makes the room.
    DW("TAPE HISS", "TEXTURE", B4(30, 64, 0, 0), SS_FLT, B4(60, 120, 10, 47), B4(30, 127, 60, 32), B4(60, 0, 127, 0), B4(0, 0, 0, 0), -1),
    // Brown noise falling to nothing: a boom to follow a break.
    DW("SUB DROP", "HIT", B4(127, 30, 0, 0), SS_FLT, B4(80, 40, 40, 70), B4(0, 0, 70, 0), B4(70, 0, 127, 0), B4(0, 0, 0, 0), -1),
    // The comb on a low note with the cutoff drifting: a drone from noise.
    DW("NOISE DRONE", "DRONE", B4(40, 64, 0, 120), SS_FLT, B4(60, 60, 40, 93), B4(70, 127, 80, 20), B4(60, 0, 127, 80), B4(40, 0, 0, 0), -1),
};
#undef SS_FLT

#undef KEYS_OPEN
#undef ACID_FLT

#undef INIT
#undef D
#undef DC
#undef INITS
#undef DS
#undef DW
#undef FKIT
#undef FKEYS
#undef FKEYS_C3
#undef FPAD
#undef FLOOP
#undef B4
#undef FLAT
#undef VOICE
#undef NO4

struct Table {
    const Def* defs;
    int count;
};
template <int N>
constexpr Table table(const Def (&d)[N]) { return {d, N}; }

Table table_for(MachineId m) {
    switch (m) {
        case MachineId::Kick: return table(kKick);
        case MachineId::Snare: return table(kSnare);
        case MachineId::Hat: return table(kHat);
        case MachineId::Perc: return table(kPerc);
        case MachineId::Va: return table(kVa);
        case MachineId::VaPoly: return table(kVaPoly);
        case MachineId::Sampler: return table(kSampler);
        case MachineId::Rack: return table(kRack);
        case MachineId::Midi: return table(kMidi);
        case MachineId::Loop: return table(kLoop);
        case MachineId::Grain: return table(kGrain);
        case MachineId::Wave: return table(kWave);
        case MachineId::WavePoly: return table(kWavePoly);
        case MachineId::Fm4: return table(kFm4);
        case MachineId::Epiano: return table(kEpiano);
        case MachineId::Organ: return table(kOrgan);
        case MachineId::Strings: return table(kStrings);
        case MachineId::Acid: return table(kAcid);
        case MachineId::Pluck: return table(kPluck);
        case MachineId::Super: return table(kSuper);
        case MachineId::Noise: return table(kNoise);
        default: return {nullptr, 0};
    }
}

const Def* def_at(MachineId m, int i) {
    const Table t = table_for(m);
    return i >= 0 && i < t.count ? &t.defs[i] : nullptr;
}

// The 0..1 value that sends `byte` for this parameter (core/params.cpp param_byte).
float value_of_byte(const ParamDef& d, uint8_t byte) {
    if (param_byte(d, d.def) == byte) return d.def;   // keeps "0.0st", not "+0.2st"
    if (d.bytes != nullptr) {
        int k = 0;
        for (int i = 0; i < d.steps; i++)
            if (d.bytes[i] <= byte) k = i;
        return param_value_of_index(d, k);
    }
    return param_quantize(d, float(byte) / 127.0f);
}

}  // namespace

int factory_def_count(MachineId m) { return table_for(m).count; }

const char* factory_def_name(MachineId m, int i) {
    const Def* d = def_at(m, i);
    return d ? d->name : "";
}

const char* factory_def_category(MachineId m, int i) {
    const Def* d = def_at(m, i);
    return d ? d->cat : "";
}

bool factory_def_build(MachineId m, int i, Preset& out) {
    const Def* def = def_at(m, i);
    if (!def) return false;
    preset_init(out, m);
    std::strncpy(out.name, def->name, sizeof out.name - 1);
    std::strncpy(out.category, def->cat, sizeof out.category - 1);
    if (def->sample) std::strncpy(out.sample, def->sample, sizeof out.sample - 1);
    if (def->init) return true;
    uint8_t img[64] = {};
    for (int k = 0; k < 4; k++) {
        img[k] = def->src[k];
        img[4 + k] = def->fltr[k];
        img[8 + k] = def->amp[k];
        img[24 + k] = def->asr[k];
        img[28 + k] = def->osc[k];
        img[40 + k] = def->scn[k];
    }
    const uint32_t mask = preset_mask(m);
    for (int p = 0; p < kPresetParams; p++) {
        if (!((mask >> p) & 1u)) continue;
        const ParamDef& d = param_def(m, p);
        if (d.target < kTgtByte) out.params[p] = value_of_byte(d, img[d.target]);
        else if (d.target == kTgtChord && def->chord >= 0) out.params[p] = param_value_of_index(d, def->chord);
    }
    out.nvoice = 0;
    for (int b = 0; b < 64 && out.nvoice < kVoiceBytes; b++)
        if (voice_byte_allowed(m, b) && img[b] != hidden_byte_default(m, b))
            out.voice[out.nvoice++] = VoiceByte{uint8_t(b), img[b]};
    return true;
}

}  // namespace kern
