// KERN: the track parameter space. 32 parameters per track on 4 Q-Link banks of 8
// (ipc/commands.hpp: id = bank * 8 + knob), stored as 0..1 floats, and how each one reaches a
// machine: most go to one byte of the harvested machines' 0-127 TrackParams (machines/track.hpp),
// the rest are KERN's own (fader, sends, LFO, trig defaults).
//
//   bank 0 SOUND   the machine's source and amplitude (differs per machine)
//   bank 1 FILTER  drums: the insert chain's drive and filter, lo-fi, width, volume
//                  VA:    the voice's filter mode and envelope, drive, ADSR, volume
//   bank 2 FX      delay, reverb, chorus, pan, duck, LFO rate / depth / destination (all machines)
//   bank 3 TRIG    note, velocity, length, probability, slide, accent: the track's defaults for
//                  new trigs, or that step's own values while a step is held; steps; transpose
//
// No DSP here: core never includes a machine header, so the model, undo and files test alone.
#pragma once
#include <cstdint>
#include "../ipc/commands.hpp"

namespace kern {

// The machines, in the order projects v1-v5 store them by number: never reorder or reuse a number;
// a new machine goes at the end (before Count) and gets its descriptor in core/machines.cpp, which
// holds everything else about it (docs/concept/14-machines.md). PolyWerk and SubWerk: the owner's
// wavetable synth and monosynth (third_party/polywerk and subwerk, machines/werk; docs/concept/12).
// Midi: no sound, its notes and CCs go to external gear (machines/midi.hpp). Loop: a sample
// loop that follows the tempo (machines/loop.hpp, docs/concept/17-loop.md). Grain: granular
// playback of a sample (machines/grain.hpp, docs/concept/18-grain.md). Wave, WavePoly: VA MONO and
// VA POLY on the wavetables; Fm4: four-operator FM (machines/fm4.hpp; docs/concept/19-fm4-wave.md).
// Epiano, Organ, Strings: the keys machines (machines/keys.hpp; docs/concept/33-keys-acid.md); Acid: a
// 303-style bass with accent and slide (machines/acid.hpp; docs/concept/33-keys-acid.md §5). Rack: the drum rack,
// a kit on one track, a pad a zone (machines/sampler.hpp set_rack; docs/concept/55-drum-rack.md).
enum class MachineId : uint8_t { Kick = 0, Snare, Hat, Perc, Va, VaPoly, PolyWerk, SubWerk, Sampler, Midi, Loop, Grain, Wave, WavePoly, Fm4, Epiano, Organ, Strings, Acid, Pluck, Super, Noise, Rack, Count };
constexpr int kMachineCount = int(MachineId::Count);
// Read from the machine's descriptor (core/machines.hpp).
const char* machine_name(MachineId m);              // "KICK", "VA POLY", <= 10 chars; "?" unknown
bool machine_is_drum(MachineId m);                  // kMachDrum
bool machine_is_va(MachineId m);                    // kMachVa
// A machine with a filter of its own: the insert chain runs in tone mode on its track (chain.hpp).
bool machine_own_filter(MachineId m);               // kMachOwnFilter
// POLYWERK's factory presets (core/polywerk_presets.inc): how many, and each one's name and category.
int polywerk_preset_count();
const char* polywerk_preset_name(int index);        // "" out of range
const char* polywerk_preset_category(int index);    // "BASS", "PAD", ...
// SUBWERK's factory presets (core/subwerk_presets.inc), the same way.
int subwerk_preset_count();
const char* subwerk_preset_name(int index);         // "" out of range
const char* subwerk_preset_category(int index);     // "BASS", "LEAD", ...

// Banks and the fixed ids of KERN's own parameters (the same on every machine).
enum : int {
    kBankSound = 0, kBankFilter = 1, kBankFx = 2, kBankTrig = 3,
    kPVolume = 15,                                       // bank 1 knob 8 on every machine
    kPDelay = 16, kPReverb, kPChorus, kPPan, kPDuck, kPLfoRate, kPLfoDepth, kPLfoDest,
    kPNote = 24, kPVelocity, kPLength, kPProb, kPSlide, kPAccent, kPSteps, kPTranspose,
};

// Where a parameter goes. Values below 64 are a byte index into the machine's TrackParams.
enum : uint8_t {
    kTgtByte = 63,          // < this: TrackParams index
    kTgtNone = 64,          // unused knob
    kTgtVolume, kTgtChorus, kTgtDuck, kTgtWidth,
    kTgtLfoRate, kTgtLfoDepth, kTgtLfoDest,
    kTgtNote, kTgtVelocity, kTgtLength, kTgtProb, kTgtSlide, kTgtAccent, kTgtSteps, kTgtTranspose,
    kTgtChord,              // VA POLY: the chord each trig plays (chord_intervals)
    kTgtPreset,             // POLYWERK, SUBWERK: the factory preset (engine: *Presets, set_preset)
};

enum class Fmt : uint8_t {
    None, Percent, Bipolar, Hz, Ms, Sec, Semis, Enum, Db, Pan, Note, Velocity, Prob, Length,
    Steps, LfoRate, LfoDest, OnOff, Drive, Lofi, Osc2, Pulse, Cents,
    CcVal,      // MIDI: a CC value, 0-127 (the byte)
    CcNum,      // MIDI: a CC lane's number, index 0 "OFF", else "CC n" with n = index - 1
    Beat16,     // LOOP START: index i sixteenths into the file, "beat.sixteenth" from "1.1"
    RateHz,     // a rate in Hz to a tenth: lo * 2^(oct * v), "3.2Hz" (E-PIANO and STRINGS modulation)
    Drawbar,    // ORGAN: a drawbar's position, 0-8 (a step of 9)
};

struct ParamDef {
    const char* name;            // <= 10 characters, upper case
    Fmt fmt;
    uint8_t target;              // TrackParams index or a kTgt* value
    uint8_t steps;               // 0: continuous; else discrete positions 0..steps-1
    uint8_t bipolar;             // drawn from the centre
    float def;                   // default, 0..1
    float lo, oct;               // Hz / Ms / Sec curves: lo * 2^(oct * v); Semis: +-lo
    const char* const* names;    // Enum: one per step
    const uint8_t* bytes;        // Enum with a byte target: the byte each step sends
};

const ParamDef& param_def(MachineId m, int id);

// Discrete parameters: the index a 0..1 value selects, and the value at the centre of an index.
int param_index(const ParamDef& d, float v);
float param_value_of_index(const ParamDef& d, int index);
// Snaps a value to its step for discrete parameters, clamps to 0..1 for the rest.
float param_quantize(const ParamDef& d, float v);
// The byte sent to the machine for this value (continuous: round(v * 127)).
uint8_t param_byte(const ParamDef& d, float v);

// Display text, <= 10 characters plus the terminator: "2.4kHz", "-6.0dB", "C#3", "LP24".
// `m` is needed by LFO DEST, which names a parameter of the same machine.
void param_text(MachineId m, int id, float v, char* out, int n);

// The LFO's destinations: 0 off, 1..16 = params 0..15 (banks SOUND and FILTER).
constexpr int kLfoDests = 17;
constexpr int kLfoRates = 8;     // 1/16 1/8 1/4 1/2 1 2 4 8 bars, phase-locked to the song
float lfo_rate_bars(int index);

// Step length: an index into this table of steps (last = no gate: the machine decides).
constexpr int kLengths = 16;
float length_steps(int index);   // < 0: infinite
constexpr int kDefaultLengthIndex = 4;   // 1 step

// Master parameters (MasterNudge id 0..7).
enum : int {
    kMVolume = 0, kMSwing, kMFilter, kMComp, kMDelayTime, kMDelayFb, kMReverbSize, kMReverbTone,
    kMasterParams = 8,
};
struct MasterDef { const char* name; float def; uint8_t bipolar; };
const MasterDef& master_def(int id);
void master_text(int id, float v, char* out, int n);
// The master page's second Q-Link bank (KNOBS on MASTER; Master2Nudge / Master2Set id). WARMTH is
// the master saturation stage (machines/buses.hpp MasterSettings::warmth, "WRM"), 0 bypassed .. 1.
// LOW, MID, HIGH (the STRATA port, 2026-12-12): the kill EQ's band gains, a DJ isolator split at
// 250 Hz / 2.5 kHz (machines/buses.hpp kKillLowHz). Centred: 0.5 flat, 0 a kill, 1 +6 dB.
enum : int { kM2Warmth = 0, kM2Low, kM2Mid, kM2High, kMaster2Params };
// A kill EQ knob (kM2Low..kM2High, 0..1) as the band's linear gain: 0 .. 1 (flat, at 0.5) .. 2.
float kill_eq_gain(float v);
const MasterDef& master2_def(int id);
void master2_text(int id, float v, char* out, int n);
// WM7 (workflow review 2026-12-13, the owner's pick): what each of MASTER's Q-Links turns. Bank 1
// (MASTER) holds what is played live, bank 2 (KNOBS on MASTER) the set-up. The panel, the OLEDs, the
// screen and the saved values all read this one table.
enum class MasterKnob : uint8_t { Master, Master2, LoopMix, Glide, Energy, Transpose, None };
struct MasterSlot { MasterKnob kind; uint8_t id; };   // id: kM* (Master) or kM2* (Master2)
constexpr int kMasterKnobBanks = 2;
inline constexpr MasterSlot kMasterKnobs[kMasterKnobBanks][8] = {
    {{MasterKnob::Master, kMVolume}, {MasterKnob::Master, kMFilter}, {MasterKnob::Energy, 0},
     {MasterKnob::Transpose, 0}, {MasterKnob::Master, kMSwing}, {MasterKnob::Master2, kM2Low},
     {MasterKnob::Master2, kM2Mid}, {MasterKnob::Master2, kM2High}},
    {{MasterKnob::Master, kMComp}, {MasterKnob::Master2, kM2Warmth}, {MasterKnob::Master, kMDelayTime},
     {MasterKnob::Master, kMDelayFb}, {MasterKnob::Master, kMReverbSize}, {MasterKnob::Master, kMReverbTone},
     {MasterKnob::LoopMix, 0}, {MasterKnob::Glide, 0}},
};
constexpr MasterSlot master_knob(int bank, int k) {
    return bank >= 0 && bank < kMasterKnobBanks && k >= 0 && k < 8 ? kMasterKnobs[bank][k] : MasterSlot{MasterKnob::None, 0};
}
// The knob (0-7) of `bank` that turns a Master (or Master2) parameter, -1 when that bank has none.
constexpr int master_knob_of(int bank, MasterKnob kind, int id) {
    for (int k = 0; k < 8; ++k)
        if (master_knob(bank, k).kind == kind && master_knob(bank, k).id == id) return k;
    return -1;
}
constexpr int kDelayDivs = 8;    // 1/32 1/16 1/16d 1/8 1/8d 1/4 1/4d 1/2
float delay_div_beats(int index);
float swing_amount(float v);     // 0.50 .. 0.75
// SQ11: swing as a time warp of the pattern cycle, shared by every track. On the 1/16 grid each
// pair of sixteenths (48 ticks) is warped so its middle (the odd sixteenth) moves later by
// swing_depth ticks at 100 %; on the 1/8 grid each beat (96 ticks), its off-beat eighth by up to a
// sixteenth, the sixteenths between moving in proportion. A point `x` ticks into the cycle moves
// swing_offset(x, depth, grid) ticks; `depth` is swing_depth scaled by the track's share (0..1).
// At 1/16 and 100 % it is exactly the old master swing: odd sixteenths late, the rest in place.
double swing_depth(float knob, int grid);
double swing_offset(double x, double depth, int grid);

void note_name(int note, char* out, int n);   // "C3" (MIDI 60 = C3)

// VA POLY's CHORD parameter: the intervals above the step's note (the root always plays).
constexpr int kChords = 10;   // OFF MIN MAJ MIN7 MAJ7 SUS2 SUS4 MIN9 5TH OCT
int chord_intervals(int chord, int* out);   // returns the count of extra notes (<= 4)
// WM2: how many notes the CHORD's shape stacks in thirds (MINOR, MAJOR: 3; MIN7, MAJ7: 4; MIN9: 5),
// built from the project key IN KEY (core/scales.hpp key_chord); 0 for the others (SUS, FIFTH, OCTAVE).
constexpr int chord_stack(int chord) { return chord == 1 || chord == 2 ? 3 : chord == 3 || chord == 4 ? 4 : chord == 7 ? 5 : 0; }

}  // namespace kern
