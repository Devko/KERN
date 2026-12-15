// KERN: the machine registry (core/machines.hpp, docs/concept/14-machines.md). One entry per
// machine, in MachineId order.
#include "machines.hpp"

#include <cctype>
#include <cstdio>
#include <cstring>

#include "energy.hpp"
#include "machine_tables.hpp"

namespace kern {

namespace {

using namespace machine_tables;

constexpr uint64_t bytes(int first, int last) {
    uint64_t m = 0;
    for (int b = first; b <= last; b++) m |= 1ull << b;
    return m;
}
constexpr uint64_t byte(int b) { return 1ull << b; }

// Voice bytes (13 §1): PNCH and TAIL pages of the kick, SNARE's CLAP page, HAT's CYM page, VA's
// TON and LVL, VA POLY's SUB. Defaults: the kick's PNCH page as core/factory.cpp's 909 has it,
// CLAP's HUM, VA's TON and LVL, the Werk machines' tone byte (the chain's tone skipped: both
// filter themselves).
constexpr VoiceDefault kKickVoice[] = {{24, 110}, {25, 50}, {26, 40}};
constexpr VoiceDefault kSnareVoice[] = {{25, 50}};
constexpr VoiceDefault kVaVoice[] = {{5, 72}, {11, 120}};
constexpr VoiceDefault kVaPolyVoice[] = {{5, 78}, {11, 105}};
constexpr VoiceDefault kWerkVoice[] = {{5, 64}};
// The WAVE pair (19 §2): what no knob reaches. MOT at its centre (no filter-envelope motion), FDE 0
// (the sweep tied to DEC), SCN's CRV straight, VA's TON and LVL; WAVE MONO's RELEASE at 0 (VA's
// 60 ms), WAVE POLY's SUB and DRV off.
constexpr VoiceDefault kWaveVoice[] = {{5, 72}, {10, 64}, {11, 118}, {43, 64}};
constexpr VoiceDefault kWavePolyVoice[] = {{5, 78}, {10, 64}, {11, 81}, {43, 64}};
// FM4 (19 §3): LVL, VEL>INDEX half way, TILT 48 (operators 3 and 4 at 0.76 of 2's depth).
constexpr VoiceDefault kFm4Voice[] = {{11, 98}, {31, 64}, {40, 48}};
// The keys machines (33 §1): LVL, and for the ORGAN its two top drawbars, which no knob reaches. The chain's
// filter is parked open: the ORGAN has no FILTER knobs (CUTOFF 127, RESO 20, F.MODE OFF).
constexpr VoiceDefault kEpianoVoice[] = {{11, 100}};
constexpr VoiceDefault kOrganVoice[] = {{11, 100}, {5, 127}, {6, 20}};
constexpr VoiceDefault kStringsVoice[] = {{11, 79}};
// ACID (28): the chain's TON, as VA's, and LVL.
constexpr VoiceDefault kAcidVoice[] = {{5, 72}, {11, 82}};
// PLUCK, SUPER, NOISE (53): LVL; SUPER and NOISE filter themselves, so the chain's TON is parked as VA's.
constexpr VoiceDefault kPluckVoice[] = {{11, 83}};
constexpr VoiceDefault kSuperVoice[] = {{5, 72}, {11, 88}};
constexpr VoiceDefault kNoiseVoice[] = {{5, 72}, {11, 55}};
#define VOICE(allowed, defs) VoiceSpec{allowed, defs, uint8_t(sizeof(defs) / sizeof(defs[0]))}
constexpr VoiceSpec kNoVoice{0, nullptr, 0};

constexpr PresetSource kFactoryTables{nullptr, nullptr, nullptr};
constexpr PresetSource kPolyWerkList{polywerk_preset_count, polywerk_preset_name, polywerk_preset_category};
constexpr PresetSource kSubWerkList{subwerk_preset_count, subwerk_preset_name, subwerk_preset_category};

constexpr uint32_t kSkipWidth = 1u << 13;   // the drums' WIDTH: where the track sits in the mix
constexpr uint32_t kSkipGroup = 1u << 6;    // HAT's GROUP: the kit's wiring
constexpr uint32_t kSkipPort = 1u << 12;    // MIDI's PORT: where the gear is plugged in

constexpr uint8_t tier(EnergyTier t) { return uint8_t(t); }

// Keys are the names the first release used: preset folders and .kpre files already carry them.
// Pools: PolyWerkPool::kSize and SubWerkPool::kSize (tests/test_machines_registry.cpp checks).
// Costs: PolyWerk 8 voices x 4 unison 6.4 % (12 section 3.6), SubWerk about 3 % (12 W6); the
// rest are not measured yet (14 MR4).
constexpr MachineDesc kMachines[kMachineCount] = {
    {MachineId::Kick, "KICK", "KICK", "KICK", MachineCategory::Drum, kTagStrata,
     kMachDrum | kMachDucks, tier(EnergyTier::kick), -1, kKick, kSkipWidth,
     VOICE(bytes(25, 31), kKickVoice), kFactoryTables, 0, 0},
    {MachineId::Snare, "SNARE", "SNARE", "SNRE", MachineCategory::Drum, kTagStrata | kTagNoise,
     kMachDrum, tier(EnergyTier::mid), -1, kSnare, kSkipWidth,
     VOICE(bytes(24, 26), kSnareVoice), kFactoryTables, 0, 0},
    {MachineId::Hat, "HAT", "HAT", "HAT", MachineCategory::Drum, kTagStrata | kTagNoise,
     kMachDrum | kMachChokeGroup, tier(EnergyTier::hats), 6, kHat, kSkipWidth | kSkipGroup,
     VoiceSpec{bytes(24, 26), nullptr, 0}, kFactoryTables, 0, 0},
    {MachineId::Perc, "PERC", "PERC", "PERC", MachineCategory::Drum, kTagStrata | kTagFm,
     kMachDrum, tier(EnergyTier::perc), -1, kPerc, kSkipWidth,
     kNoVoice, kFactoryTables, 0, 0},
    {MachineId::Va, "VA", "VA MONO", "VA", MachineCategory::Bass, kTagStrata | kTagAnalog | kTagMono,
     kMachVa | kMachOwnFilter, tier(EnergyTier::line), -1, kVa, 0,
     VOICE(byte(5) | byte(11), kVaVoice), kFactoryTables, 0, 0},
    {MachineId::VaPoly, "VA POLY", "VA POLY", "VAPL", MachineCategory::Poly,
     kTagStrata | kTagAnalog | kTagPoly, kMachVa | kMachOwnFilter | kMachChord | kMachPoly,
     tier(EnergyTier::pad), -1, kVaPoly, 0,
     VOICE(byte(5) | byte(11) | byte(30), kVaPolyVoice), kFactoryTables, 0, 46},
    {MachineId::PolyWerk, "POLYWERK", "POLYWERK", "PWRK", MachineCategory::Poly,
     kTagWerk | kTagWavetable | kTagPoly, kMachOwnFilter | kMachPresetKnob | kMachPoly | kMachStereo,
     tier(EnergyTier::pad), -1, kPolyWerk, 0,
     VoiceSpec{0, kWerkVoice, 1}, kPolyWerkList, 4, 64},
    {MachineId::SubWerk, "SUBWERK", "SUBWERK", "SWRK", MachineCategory::Bass,
     kTagWerk | kTagAnalog | kTagMono, kMachOwnFilter | kMachPresetKnob,
     tier(EnergyTier::line), -1, kSubWerk, 0,
     VoiceSpec{0, kWerkVoice, 1}, kSubWerkList, 8, 30},
    // The first machine added through the registry alone (14 MR7, 15). The sample data lives in the
    // engine's sample bank, so one instance a track is small: pool 0.
    {MachineId::Sampler, "SAMPLER", "SAMPLER", "SMPL", MachineCategory::Sample, kTagPoly,
     kMachPoly | kMachStereo | kMachSampleMap, tier(EnergyTier::mid), -1, kSampler, 0,
     kNoVoice, kFactoryTables, 0, 0},
    // No sound: its notes, program, bend and CCs go to external gear (machines/midi.hpp). SYNTH,
    // since the browser's row of 8 pads has no room for a category of its own (14 §3). Poly: it
    // plays chords and overlapping notes. ENERGY's MID tier: it thins with the snare and never
    // fills, since a ghost note sent to someone else's instrument is not a fill (core/energy.hpp).
    // A preset leaves PORT alone: loading one must not send the track to an output with nothing
    // on it.
    {MachineId::Midi, "MIDI", "MIDI", "MIDI", MachineCategory::Synth, kTagMidi,
     kMachPoly, tier(EnergyTier::midi), -1, kMidi, kSkipPort,
     kNoVoice, kFactoryTables, 0, 0},
    // A sample loop that follows the tempo (17), on the SAMPLER's sample layer: zone 1 of the
    // track's map. One loop a track, its sample in the shared bank: pool 0. ENERGY's MID tier,
    // "the backbeat and the loops" (core/energy.hpp).
    {MachineId::Loop, "LOOP", "LOOP", "LOOP", MachineCategory::Sample, 0,
     kMachStereo | kMachSampleMap | kMachOneSample, tier(EnergyTier::mid), -1, kLoop, 0,
     kNoVoice, kFactoryTables, 0, 0},
    // Granular playback of zone 1 of the track's map (18): clouds, frozen moments, stretches.
    // Four notes at once, its grains its own: pool 0. SAMPLE, so the browser gives it the
    // SAMPLES level (ui/app/browser.hpp takes_samples); ENERGY's pad tier (core/energy.hpp).
    {MachineId::Grain, "GRAIN", "GRAIN", "GRN", MachineCategory::Sample, kTagPoly,
     kMachPoly | kMachStereo | kMachSampleMap | kMachOneSample, tier(EnergyTier::pad), -1, kGrain, 0,
     kNoVoice, kFactoryTables, 0, 0},
    // The WAVE pair (19 §2): VA MONO and VA POLY's voice with a wavetable for the oscillators
    // (machines/va.cpp make_wave, machines/wavetable.hpp), harvested from STRATA. kMachVa: the
    // same ASR page, FSU following SUSTAIN. WAVE POLY's CHORD and voices are VA POLY's.
    {MachineId::Wave, "WAVE", "WAVE MONO", "WAVE", MachineCategory::Synth,
     kTagStrata | kTagWavetable | kTagMono, kMachVa | kMachOwnFilter, tier(EnergyTier::line), -1, kWave, 0,
     VOICE(byte(4) | byte(5) | byte(10) | byte(11) | byte(26) | byte(43), kWaveVoice), kFactoryTables, 0, 0},
    {MachineId::WavePoly, "WAVE POLY", "WAVE POLY", "WVPL", MachineCategory::Poly,
     kTagStrata | kTagWavetable | kTagPoly, kMachVa | kMachOwnFilter | kMachChord | kMachPoly,
     tier(EnergyTier::pad), -1, kWavePoly, 0,
     VOICE(byte(4) | byte(5) | byte(10) | byte(11) | byte(30) | byte(31) | byte(43), kWavePolyVoice),
     kFactoryTables, 0, 38},
    // FM4 (19 §3, machines/fm4.hpp): four operators, eight algorithms, KERN's own DSP. No filter of
    // its own: the insert chain's is on the FILTER bank. PAD tier, as core/energy.hpp always had it.
    {MachineId::Fm4, "FM4", "FM4", "FM4", MachineCategory::Synth, kTagFm | kTagPoly,
     kMachChord | kMachPoly, tier(EnergyTier::pad), -1, kFm4, 0,
     VOICE(byte(11) | byte(27) | byte(28) | byte(30) | byte(31) | byte(40) | byte(41), kFm4Voice), kFactoryTables, 0, 80},
    // The keys (27, machines/keys.hpp): KERN's own, polyphonic, stereo through the wide path (the
    // tremolo's pan, the rotary speaker, the ensemble), the shared voice budget (Engine::kPolyCost) and CHORD. Pad
    // tier for ENERGY. E-PIANO and STRINGS keep the chain's filter on the FILTER bank, as FM4.
    {MachineId::Epiano, "EPIANO", "E-PIANO", "EP", MachineCategory::Poly, kTagPoly,
     kMachChord | kMachPoly | kMachStereo, tier(EnergyTier::pad), -1, kEpiano, 0,
     VOICE(byte(11), kEpianoVoice), kFactoryTables, 0, 34},
    {MachineId::Organ, "ORGAN", "ORGAN", "ORGN", MachineCategory::Poly, kTagPoly,
     kMachChord | kMachPoly | kMachStereo, tier(EnergyTier::pad), -1, kOrgan, 0,
     VOICE(byte(11) | byte(42) | byte(43), kOrganVoice), kFactoryTables, 0, 37},
    {MachineId::Strings, "STRINGS", "STRINGS", "STRG", MachineCategory::Poly, kTagPoly | kTagAnalog,
     kMachChord | kMachPoly | kMachStereo, tier(EnergyTier::pad), -1, kStrings, 0,
     VOICE(byte(11), kStringsVoice), kFactoryTables, 0, 30},
    // ACID (28, machines/acid.hpp): a mono bass with its own ladder filter and the step's ACCENT and
    // SLIDE. The line tier, as VA MONO.
    {MachineId::Acid, "ACID", "ACID", "ACID", MachineCategory::Bass, kTagAnalog | kTagMono,
     kMachOwnFilter, tier(EnergyTier::line), -1, kAcid, 0,
     VOICE(byte(5) | byte(11), kAcidVoice), kFactoryTables, 0, 0},
    // PLUCK, SUPER and NOISE (53, machines/pluck.hpp, supersaw.hpp, noise.hpp): written against the machine
    // SDK (52). PLUCK and SUPER are polyphonic and share the engine's voice budget (CHORD, WID's spread as
    // FM4); NOISE is one stereo voice a track, outside it. PLUCK keeps the chain's filter on the FILTER bank;
    // SUPER and NOISE have their own.
    {MachineId::Pluck, "PLUCK", "PLUCK", "PLCK", MachineCategory::Poly, kTagPoly,
     kMachChord | kMachPoly, tier(EnergyTier::pad), -1, kPluck, 0,
     VOICE(byte(11), kPluckVoice), kFactoryTables, 0, 20},
    {MachineId::Super, "SUPER", "SUPERSAW", "SSAW", MachineCategory::Poly, kTagAnalog | kTagPoly,
     kMachOwnFilter | kMachChord | kMachPoly, tier(EnergyTier::pad), -1, kSuper, 0,
     VOICE(byte(5) | byte(11), kSuperVoice), kFactoryTables, 0, 33},
    {MachineId::Noise, "NOISE", "NOISE", "NOIS", MachineCategory::Texture, kTagNoise,
     kMachOwnFilter | kMachStereo, tier(EnergyTier::pad), -1, kNoise, 0,
     VOICE(byte(5) | byte(11), kNoiseVoice), kFactoryTables, 0, 0},
    // The drum rack (docs/concept/55-drum-rack.md): a kit on one track, a pad a zone of the track's sample
    // map (kMachSampleMap: SAMPLES assign to it, a folder fills the pads), on the SAMPLER's voice. Poly: a
    // step's chord is several pads. Its sound is the pads', so the one voice byte is the chain's.
    {MachineId::Rack, "RACK", "DRUM RACK", "RACK", MachineCategory::Sample, kTagPoly,
     kMachPoly | kMachStereo | kMachSampleMap, tier(EnergyTier::mid), -1, kRack, 0,
     kNoVoice, kFactoryTables, 0, 0},
};
#undef VOICE

constexpr bool ids_in_order() {
    for (int i = 0; i < kMachineCount; i++)
        if (int(kMachines[i].id) != i) return false;
    return true;
}
static_assert(ids_in_order(), "kMachines must list the machines in MachineId order");

constexpr MachineDesc kUnknown{MachineId::Count, "", "?", "?", MachineCategory::Count, 0, 0,
                               tier(EnergyTier::line), -1, nullptr, 0, kNoVoice, kFactoryTables, 0, 0};

static_assert(kMachineCount <= kMaxMachines, "the catalogue (ipc/catalog.hpp) holds kMaxMachines");
static_assert(int(MachineCategory::Count) == kMachineCategories, "ipc/catalog.hpp kMachineCategories");

const char* const kCategoryNames[int(MachineCategory::Count)] = {"DRUM", "BASS", "SYNTH", "POLY", "TEXTURE", "SAMPLE"};
const char* const kTagNames[kMachineTags] = {"ANALOG", "WAVETABLE", "FM", "NOISE", "MONO", "POLY", "WERK", "STRATA", "MIDI"};

}  // namespace

int machine_count() { return kMachineCount; }

const MachineDesc& machine_desc(MachineId m) {
    return int(m) < kMachineCount ? kMachines[int(m)] : kUnknown;
}

const MachineDesc* machine_by_key(const char* key) {
    if (key == nullptr) return nullptr;
    for (const MachineDesc& d : kMachines) {
        const char* a = d.key;
        const char* b = key;
        while (*a != 0 && *b != 0 && std::toupper(uint8_t(*a)) == std::toupper(uint8_t(*b))) a++, b++;
        if (*a == 0 && *b == 0) return &d;
    }
    return nullptr;
}

const char* machine_category_name(MachineCategory c) {
    return uint8_t(c) < uint8_t(MachineCategory::Count) ? kCategoryNames[int(c)] : "?";
}

const char* machine_tag_name(int bit) { return bit >= 0 && bit < kMachineTags ? kTagNames[bit] : ""; }

void machine_catalog(MachineCatalog& out) {
    std::memset(&out, 0, sizeof out);
    for (int c = 0; c < kMachineCategories; c++)
        std::snprintf(out.category_name[c], sizeof out.category_name[c], "%s", kCategoryNames[c]);
    for (int i = 0; i < kMachineCount; i++) {
        const MachineDesc& d = kMachines[i];
        MachineEntry& e = out.entries[i];
        std::snprintf(e.key, sizeof e.key, "%s", d.key);
        std::snprintf(e.name, sizeof e.name, "%s", d.name);
        std::snprintf(e.short_name, sizeof e.short_name, "%s", d.short_name);
        e.category = uint8_t(d.category);
        e.pool = d.pool;
        e.flags = d.flags;
        e.cost = d.cost;
        e.tags = d.tags;
    }
    out.count = uint8_t(kMachineCount);
    out.generation = 1;
}

// The machine tests of params.hpp, read from the descriptor.
const char* machine_name(MachineId m) { return machine_desc(m).name; }
bool machine_is_drum(MachineId m) { return machine_has(m, kMachDrum); }
bool machine_is_va(MachineId m) { return machine_has(m, kMachVa); }
bool machine_own_filter(MachineId m) { return machine_has(m, kMachOwnFilter); }

}  // namespace kern
