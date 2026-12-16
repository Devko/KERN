// KERN: the sample folder list and the storage thread's sample requests (docs/concept/15-sampler.md
// SP6). The storage thread reads one folder of KERN-DATA/Samples/ (folders, then .wav files, by
// name) and publishes it to Engine::sample_list; SampleAssign answers come back as SampleResult.
#pragma once
#include <cstdint>

#include "../core/sample_data.hpp"
#include "../ipc/views.hpp"

namespace kern {

static_assert(kSampleDirLen == kSamplePathLen, "views.hpp kSampleDirLen is a sample path");
static_assert(kSampleViewZones == kSampleZones, "views.hpp kSampleViewZones");

struct SampleListData {
    uint32_t gen;                    // +1 a read
    char dir[kSampleDirLen];         // below Samples/, "" the top
    uint16_t count;
    uint8_t more;                    // the folder holds more than kSampleListMax
    uint8_t filter;                  // 0 folders, 4 drums, 5 keys, 6 WAVs, 7 favorites, 8 recent
    uint8_t scanning;
    uint16_t page;
    uint32_t total;
    int16_t estimate_entry;
    uint64_t estimate_bytes, free_bytes;
    uint8_t load_percent, cached;
    uint32_t overlong;
    uint32_t unsupported;            // skipped program headers in this index
    char query[24], pack[96], slot_names[32][32];
    uint32_t pack_index, pack_count;
    SampleEntry e[kSampleListMax];
};

// The answer to a SampleAssign or a SampleAudition (one zone): the zones, each with its sample's path, bank slot and serial.
struct SampleResultZone {
    char path[kSamplePathLen];
    uint8_t slot, root, key_lo, key_hi, vel_lo, vel_hi;
    uint8_t pad_flags;               // a drum rack's pad: choke group, play mode (core/sample_data.hpp PadVoice::flags)
    uint8_t pad_;
    uint32_t serial;
};
struct SampleResult {
    uint8_t ok;
    uint8_t track;
    int8_t zone;                     // the request's: -1 all zones, else the zone replaced
    uint8_t n;                       // zones in z
    uint8_t err;                     // SampleLoad when !ok (engine/samples.hpp); 255 a stale list
    uint8_t left;                    // a folder's files left out (no root, or past 16)
    uint8_t audition;                // 1: the answer to a SampleAudition (track = its number)
    uint8_t preset;                  // 1: the answer to a SampleAssignPath (a preset's samples)
    char what[kSampleEntryLen];      // the file or folder name, for the toast
    SampleResultZone z[kSampleZones];
    // audition 3: the answer to a SampleEdit (sample_edit.cpp). ok and n == 1: the edited file, to
    // replace zone `zone`; ok and n == 0: FIND BPM (bpm, conf).
    uint8_t op;                      // SampleEditOp
    uint8_t ncues;                   // Chop: slice points written
    uint8_t pad2_[2];
    uint32_t start, end, marks[kSampleMaxCues];   // storage-side SAMPLE EDIT analysis, no file written
    float bpm;                       // FIND BPM, and CHOP BY BEATS: the tempo used
    float conf;                      // FIND BPM: how clear the pulse was, 0..1
    float peak_db;                   // NORMALISE: the peak it found, dBFS
    uint32_t preset_generation;      // reject a cancelled/superseded preset's delayed sample assignment
};

// Reads `root`/`rel` into `out` (gen not touched). False when the folder cannot be opened.
bool sample_list_read(const char* root, const char* rel, SampleListData& out);
// The .wav files of `root`/`rel`, by name, at most `max`, names into names[i] (kSampleEntryLen
// would cut them: full names, kSamplePathLen). Returns how many.
int sample_folder_wavs(const char* root, const char* rel, char (*names)[kSamplePathLen], int max);

}  // namespace kern
