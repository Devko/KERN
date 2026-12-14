// KERN: kits per pattern bank (SQ10) and song sections (SQ7), the project side
// (docs/concept/21-kits-and-sections.md). None of these allocate; all are safe on the audio thread.
//
// Kits. Project::tracks is the sound heard: the kit `kit_live`. The other kits wait in
// Project::kits; kits[kit_live] is stale while that kit is live (tracks holds it). Each pattern bank
// (A..P) names the kit it plays in bank_kit; a pattern switch into a bank with another kit swaps
// the sound (kit_switch), so one project holds several songs, each with its own sounds, and every
// change between them is a pattern switch: no load, send-FX tails ring on. A kit carries every
// field of Track but mute and solo, which stay with the track's place in the mixer.
//
// Sections. Each chain slot carries a Section (ipc/commands.hpp): repeats, and the scenes, the
// crossfader, ENERGY, tempo, TRANSPOSE and mutes the slot sets when the chain starts it. A field
// not set is kept, so an old chain plays as before.
#pragma once
#include "project.hpp"
#include "undo.hpp"

namespace kern {

// --- kits ----------------------------------------------------------------------------------------

inline int bank_kit(const Project& p, int bank) { return p.bank_kit[bank % kKitBanks] % kKits; }
inline int pattern_kit(const Project& p, int pattern) { return bank_kit(p, pattern_kit_bank(pattern)); }
bool kit_used(const Project& p, int kit);             // a bank plays it, or it is live
uint16_t kits_used_mask(const Project& p);            // bit k: kit_used(p, k)
// A kit's track: Project::tracks for the live kit, else the stored one.
const Track& kit_track(const Project& p, int kit, int t);
Track& kit_track(Project& p, int kit, int t);
// The sound only (every field but mute and solo).
void kit_copy_sound(Track& dst, const Track& src);
// The live kit becomes `kit`: tracks 0..n-1 go back to kits[kit_live] and come from kits[kit].
// Returns the tracks whose machine changed (bit t). Nothing happens when `kit` is live.
uint64_t kit_switch(Project& p, int kit, int n);
// Bank `bank` plays `kit`. A kit no bank plays (and not live) first becomes a copy of the kit the
// bank played, all kMaxTracks tracks. False when nothing changed.
bool kit_assign(Project& p, int bank, int kit);
// Every bank on kit 1 and kit 1 live: what a new project and a file without kits hold. Every
// kit's tracks become copies of Project::tracks (project_init: the default machines).
void kits_init(Project& p);

// --- sections ------------------------------------------------------------------------------------

void section_default(Section& s);                     // repeats 1, nothing set
int section_repeats(const Section& s);                // 1..kSectionRepeats
// Field values as integers (Cmd::SectionSet). keep = min - 1 for every field but REPEAT.
int section_field_min(SectionField f);
int section_field_max(SectionField f);
int section_field_keep(SectionField f);
int section_field_value(const Section& s, SectionField f);   // keep when the field is not set
void section_field_assign(Section& s, SectionField f, int v); // clamped; keep clears the field
const char* section_field_name(SectionField f);       // "REPEAT", "SCN A", "MORPH" ...
void section_field_text(const Section& s, SectionField f, char* out, int n);   // "x4", "KEEP", "62%" ...
// The chain's slots and their sections move together.
void chain_sections_clear(Project& p);                // every slot's section back to the default
void chain_state_get(const Project& p, ChainState& out);   // for undo: the slots and their sections

}  // namespace kern
