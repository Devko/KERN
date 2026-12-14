// KERN: building a SAMPLER's zones from a folder, and finding slices in a sample with no cue
// markers (docs/concept/15-sampler.md §2, SP6). Pure functions: the storage thread calls them with
// what it read from the card.
#pragma once
#include <cstdint>

#include "sample_data.hpp"

namespace kern {

// The note a file name gives, MIDI 60 = C3 as KERN prints notes: the last token like "C3", "F#2",
// "Db4", "A-1" standing alone (between separators: start, end, space, '_', '-', '.', '(' ...).
// -1 when the name has none. The extension is ignored.
int sample_note_from_name(const char* name);
// The velocity layer a file name gives: the last "v<1-127>" token ("Pad F#2 v100.wav"); 0 none.
int sample_velocity_from_name(const char* name);
// The round-robin take a file name gives: the last "rr<1-99>" token ("Snare C3 v100 rr2.wav"); 0 none.
// Files on one root and velocity layer with different takes become zones with the same keys and
// velocities, which the SAMPLER plays in turn (15 §2a).
int sample_round_robin_from_name(const char* name);

// One file of a folder being assigned: its bank slot, its smpl root (-1 none), its name.
struct ZoneFile {
    uint8_t slot;
    int file_root;
    const char* name;
};

// The zones of a folder (15 §2): each file's root from its smpl chunk, else a note in its name;
// keys split half way between roots, the lowest zone down to 0 and the highest up to 127; files on
// the same root with a "v<n>" in the name are velocity layers, each up to its n, the top one to
// 127. Files with no root are left out, unless there is only one file (it plays at 60). At most
// kSampleZones zones, lowest root first; returns how many files were left out (no root, or past
// 16).
int sample_zones_from_files(const ZoneFile* files, int n, SampleMap& out);

// Slice starts found in the audio, for AUTO on a file with no cue markers: rises of a high-passed
// energy envelope, at least 60 ms apart, placed where the rise begins. Sorted; at most `max`;
// returns how many.
// rise_db: how clear a rise must be (6; the sample editor's CHOP offers 3 to 12).
int sample_onsets(const float* data, uint32_t frames, int channels, int rate, uint32_t* out, int max,
                  float rise_db = 6.0f);

}  // namespace kern
