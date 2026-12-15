// KERN: the machine registry. One descriptor per machine holds every fact KERN needs about it
// outside its DSP class: the stable key projects and presets store, names, category and tags for
// the browser, flags the engine and the model test, the param table, the preset voice and factory
// source, pool size and CPU cost (docs/concept/14-machines.md, ADR-0012).
//
// Adding a machine: append its MachineId (core/params.hpp; numbers are stored in files, never
// reuse or reorder them), write its param table, add its descriptor to kMachines in machines.cpp.
// Nothing else in core/ switches on the machine, and kern-ui reads the machines from the catalogue
// the engine publishes (ipc/catalog.hpp). (The engine's per-track instances still switch, until 14
// MR3.)
//
// No DSP here: core never includes a machine header.
#pragma once
#include <cstdint>

#include "../ipc/catalog.hpp"
#include "params.hpp"

namespace kern {

// Few on purpose: with FAV and RECENT they fill one row of 8 pads (14 §7).
enum class MachineCategory : uint8_t { Drum, Bass, Synth, Poly, Texture, Sample, Count };
const char* machine_category_name(MachineCategory c);   // "DRUM", "BASS", ...; "?" out of range

// What the engine and the model test, instead of comparing ids.
enum : uint16_t {
    kMachDrum = 1u << 0,        // one-shot drum: drum bus, no global TRANSPOSE, WIDTH is the mix's
    kMachOwnFilter = 1u << 1,   // filters itself: the insert chain runs in tone mode (chain.hpp)
    kMachVa = 1u << 2,          // the VA family (va.cpp): FSU follows SUSTAIN
    kMachChord = 1u << 3,       // a CHORD param: one trig plays a chord (chord_intervals)
    kMachChokeGroup = 1u << 4,  // a GROUP param: tracks in the same group cut each other
    kMachDucks = 1u << 5,       // a trig ducks the sidechained sends (the kick)
    kMachPresetKnob = 1u << 6,  // param 0 is PRESET (kTgtPreset); presets are knob positions (13 §1)
    kMachPoly = 1u << 7,        // plays chords and overlapping notes
    kMachStereo = 1u << 8,      // renders stereo (the engine's wide path)
    kMachSampleMap = 1u << 9,   // plays the track's sample map (Track::smap): SAMPLES assign to it
    kMachOneSample = 1u << 10,  // with kMachSampleMap: plays zone 1 only (LOOP, GRAIN): a file, not a folder
};

// For the browser's filter and search; a machine has any number.
enum : uint32_t {
    kTagAnalog = 1u << 0,       // analog-modelled oscillators and filter
    kTagWavetable = 1u << 1,
    kTagFm = 1u << 2,
    kTagNoise = 1u << 3,        // noise is the main source (snare, hat)
    kTagMono = 1u << 4,
    kTagPoly = 1u << 5,
    kTagWerk = 1u << 6,         // ported from the owner's Werk plugins (12)
    kTagStrata = 1u << 7,       // harvested from STRATA
    kTagMidi = 1u << 8,         // plays external gear over MIDI, makes no sound itself
};
constexpr int kMachineTags = 9;
const char* machine_tag_name(int bit);   // "ANALOG", ...; "" out of range

// A machine byte no knob reaches and its value when a preset's voice does not say (13 §1).
struct VoiceDefault {
    uint8_t byte, value;
};
struct VoiceSpec {
    uint64_t allowed;                 // bit b: a preset's voice may hold TrackParams byte b
    const VoiceDefault* defaults;     // bytes not listed play 0
    uint8_t ndefaults;
};

// Where the factory presets come from. All null: the compiled tables of core/presets_factory.cpp.
// Set: a list the machine brings (POLYWERK's and SUBWERK's .inc files), one per PRESET position.
struct PresetSource {
    int (*count)();
    const char* (*name)(int index);
    const char* (*category)(int index);
};

struct MachineDesc {
    MachineId id;               // == its index in the registry
    const char* key;            // stored in files and preset folders; frozen once released
    const char* name;           // display, <= 10 characters
    const char* short_name;     // <= 4 characters, for an OLED or a pad label
    MachineCategory category;
    uint32_t tags;              // kTag*
    uint16_t flags;             // kMach*
    uint8_t energy;             // EnergyTier (core/energy.hpp) as a byte
    int8_t choke_param;         // kMachChokeGroup: the GROUP param's id; -1 none
    const ParamDef* params;     // kTrackParams entries
    uint32_t preset_skip;       // bit p: params 0-14 a preset leaves alone (drums' WIDTH, HAT's GROUP)
    VoiceSpec voice;
    PresetSource presets;
    uint8_t pool;               // instances the engine makes; 0: one per track
    uint16_t cost;              // one instance, 8 voices held: mean per-mille of a 64-frame block on the Force, above the empty
                                // project; 0 unknown. The poly machines' (56 §4.1) are the voice weight of Engine's budget
};

int machine_count();                                // == kMachineCount
const MachineDesc& machine_desc(MachineId m);        // out of range: a "?" machine with no params
const MachineDesc* machine_by_key(const char* key);  // case-insensitive; nullptr when unknown
inline bool machine_has(MachineId m, uint16_t flag) { return (machine_desc(m).flags & flag) != 0; }

// The catalogue kern-engine publishes for kern-ui (ipc/catalog.hpp): every machine, in id order,
// with generation 1.
void machine_catalog(MachineCatalog& out);

}  // namespace kern
