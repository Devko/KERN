// KERN: sound presets (docs/concept/13-presets.md). One model for every machine: a preset is one
// machine's SOUND, written into one track and nothing else, so "try another kick" never takes the
// rest of the beat with it.
//
// ## What a preset holds
//
//   - params 0-14: the SOUND bank and the FILTER bank without VOLUME (preset_mask: minus HAT's
//     GROUP, which says which hat cuts which, and the drums' WIDTH, which is where the track sits
//     in the stereo mix);
//   - the track's voice: up to kVoiceBytes machine bytes that no knob reaches (VA TON and LVL,
//     the kick's PNCH and TAIL pages, SNARE's CLAP page, HAT's CYM page). They are what makes
//     STRATA's measured sounds (its core/sounds.cpp) sound and sit at the level they were measured
//     at; without them a preset can only move the knobs.
//
//   - the samples, for a machine that plays the track's sample map (SAMPLER, LOOP; kMachSampleMap):
//     a path below KERN-DATA/Samples/, a file (one zone) or a folder (its files as zones, 15 §2).
//     The factory presets name KERN's own factory samples (engine/factory_samples.hpp). A factory
//     preset's samples load only onto a track that holds none, so browsing the ways to play a
//     break keeps the break; a user preset's load whenever the track's differ, since it was
//     saved with them (13 §3).
//
//   - the track's two inserts (INSERT 1, INSERT 2: type, MIX, the six bytes; docs 13 §8): a drive, a
//     phaser or an EQ is part of how a sound was designed. A preset says whether it speaks for them
//     (`fx_has`, bit k = insert k+1): one that does replaces the slot, OFF included, so "no insert"
//     is a statement too; one that does not (every file saved before this, a MIDI track) leaves the
//     track's inserts alone. The sends, the returns, the master and the group buses are shared by
//     every track and stay out. An insert that would take the project past the FX budget is not
//     loaded (the track keeps the one it had; engine/storage_presets.cpp preset_fx_fit).
//
// And never: VOLUME, the FX bank (sends, chorus, pan, duck, LFO) and the TRIG bank. Those are the
// track's mix and performance; a preset that moved them would undo the player's balance on every
// try (STRATA's rule, kept).
//
// ## Factory and user presets
//
// Factory presets are compiled in (core/presets_factory.cpp; POLYWERK's and SUBWERK's are their own
// generated lists, a factory preset being the PRESET knob at that index and every other knob at
// its default). User presets are text files on the card, one a file, so a rename is a rename and
// a delete moves one file to Trash/ (engine/storage_presets.cpp):
//
//   KERN-DATA/Presets/<MACHINE>/<name>.kpre
//
//   KERN PRESET 1
//   MACHINE VA
//   CATEGORY BASS
//   CUTOFF = 0.3150
//   F.MODE = LP24
//   VOICE 11 = 94
//   SAMPLE = KERN Factory/Loops/Break 120 BPM.wav
//   INSERT 1 = drive
//   INSERT 1 MIX = 64
//   INSERT 1 P0 = 40
//   INSERT 2 = off
//   PAD 1 = 0 0 -3 0 40 1 0 0   (a RACK: pad n's TUNE FINE LEVEL PAN DECAY CHOKE PLAY START, 55 section 5)
//
// An INSERT n line names the effect type by its key (machines/fx_slot.hpp; one this build does not
// know, or does not allow on an insert, is skipped and leaves the insert alone); MIX and P0..P5 are
// bytes 0..127, the type's defaults where missing. A saved preset writes both inserts.
//
// Parameters by name, enums by their choice's name, the rest as 0..1: a file stays right when a
// table is reordered, an unknown line is skipped, a parameter the file lacks keeps the machine's
// default. The name is the file's name. Parsing and writing are plain functions with no I/O.
#pragma once
#include <cstddef>
#include <cstdint>
#include "project.hpp"
#include "../ipc/catalog.hpp"

namespace kern {

constexpr int kPresetParams = 15;          // params 0..14
constexpr int kPresetFileVersion = 1;

struct Preset {
    uint8_t machine;                       // MachineId
    char name[kPresetNameLen];
    char category[kPresetCatLen];
    float params[kPresetParams];           // only the preset_mask bits mean anything
    uint8_t nvoice;
    VoiceByte voice[kVoiceBytes];
    char sample[kSamplePathLen];           // below Samples/: a file or a folder; "" none
    mach::FxSlot fx[kTrackInserts];        // the inserts (bypass 0, feed 0); meaningful where fx_has says
    uint8_t fx_has;                        // bit k: this preset sets insert k+1 (an OFF type clears it)
    int8_t fx_trim;                        // tenths of a dB off the preset's LEVEL when its inserts load: see below
    uint16_t pad_has;                      // RACK: bit n = this preset says pad n's values (55 section 5, `PAD n = ...` lines)
    PadVoice pad[kRackPads];               // ... the pad's tune, fine, level, pan, decay, choke / gate / reverse, start
};

// A factory preset's inserts add level (a tape saturation on a -19 LUFS bass: +6 dB) and the factory sounds
// are levelled to within 1.5 dB of their machine's anchor (13 §5), so such a preset carries `fx_trim`: taken
// off its own LEVEL (the drums' LEVEL param, else the voice's LVL byte 11; both square law) when, and only
// when, its inserts are applied. The preset without inserts is as it always was. `preset_trimmed` is the
// preset as the track gets it.
void preset_level_trim(Preset& p, int tenths);

// The samples of a preset that the track should take: "" when it names none or the machine plays
// no samples. `factory`: the preset is a factory one, whose samples go only onto a track with no
// zones (`track_has_zones`).
const char* preset_sample_wanted(const Preset& p, bool factory, bool track_has_zones);

// The params 0..14 a preset of `m` writes (bit p = param p).
uint32_t preset_mask(MachineId m);

// The bytes of `m` a voice may set (no knob reaches them), and what the engine plays there when
// the track's voice does not say (engine/engine.cpp hidden_bytes reads this table).
bool voice_byte_allowed(MachineId m, int byte);
uint8_t hidden_byte_default(MachineId m, int byte);

// --- factory presets ------------------------------------------------------------------------
int factory_preset_count(MachineId m);
// Fills `out`; false out of range.
bool factory_preset(MachineId m, int index, Preset& out);
const char* factory_preset_name(MachineId m, int index);       // "" out of range
const char* factory_preset_category(MachineId m, int index);   // "" out of range
// The catalogue's factory preset counts (MachineEntry::presets, 14 MR6). Here, not in
// machine_catalog: kern-ui links core/machines.cpp without the preset tables.
void machine_catalog_presets(MachineCatalog& c);
// Every factory preset of every machine, for the touch sheet's search (ipc/catalog.hpp PresetIndex).
// Past kPresetIndexMax the rest is left out (returns false).
bool preset_index_build(PresetIndex& out);
// The machine's categories in their browser order ("BASS", "ACID", ...); returns the count.
int preset_categories(MachineId m, const char** out, int max);

// --- tracks ---------------------------------------------------------------------------------
// The preset of a fresh track of `m`: the machine's defaults, no voice ("INIT").
void preset_init(Preset& p, MachineId m);
// Writes the preset's params and voice into the track and names it; the machine, VOLUME, FX and
// TRIG banks stay. False (nothing written) when the preset is for another machine.
// `with_fx` false leaves the inserts alone (the showcase generators, whose songs predate them).
bool preset_apply(const Preset& p, Track& t, bool with_fx = true);
// The track's sound as a preset (name and category left empty; no samples: the track holds
// indices into its project's table, preset_capture_samples fills them in). Both inserts are
// captured; a bypassed one as OFF, since it is not part of what is heard.
void preset_capture(const Track& t, Preset& out);
// The samples of track `t` of `p` as a preset's path: one zone gives its file; zones that all lie
// in one folder give that folder; anything else (no zones, files from several folders) "".
void preset_capture_samples(const Project& p, int t, Preset& out);
// The track sounds as the preset does: every masked param equal (within half a byte), the same
// voice and, for an insert the preset speaks for, the same type, MIX and bytes (a bypassed one is not). The browser's "modified" mark is the negation.
// `with_fx` false leaves the inserts out of the comparison (KEEP INSERTS on).
bool preset_matches(const Preset& p, const Track& t, bool with_fx = true);

// --- the text format ------------------------------------------------------------------------
// Writes the file's text (no name: that is the file name). Returns the length, 0 if it does not fit.
size_t preset_write_text(const Preset& p, char* buf, size_t cap);
// Parses a file's text for machine `m` (the folder it was found in); the name is set by the
// caller. False when it is not a preset or is another machine's.
bool preset_read_text(Preset& p, MachineId m, const char* text, size_t n);
// The machine's folder under Presets/: its registry key, which the file's MACHINE line names too
// ("KICK", "VA POLY", "POLYWERK"; core/machines.hpp).
const char* preset_folder(MachineId m);
// A user preset name: 1..17 characters, the project name rules (projfile.hpp project_name_valid).
bool preset_name_valid(const char* name);

}  // namespace kern
