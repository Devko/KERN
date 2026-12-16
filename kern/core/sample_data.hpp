// KERN: the sample layer's shared shapes (docs/concept/15-sampler.md §1). A loaded sample, the table
// of published samples the audio thread reads, and a track's zone map. No I/O, no allocation here:
// engine/samples loads and frees, machines/sampler plays.
#pragma once
#include <cstring>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace kern {

constexpr int kSampleSlots = 256;     // samples loaded at once, all projects and auditions together
constexpr int kSamplePathLen = 256;    // a sample's name: its path below KERN-DATA/Samples/, <= 255 bytes
constexpr int kSampleMaxCues = 64;    // slice points kept from a file's cue chunk
constexpr int kSampleZones = 16;      // zones a SAMPLER track maps
constexpr uint8_t kNoSample = 0xFF;   // a zone with no sample

// One sample as the audio thread reads it: float, interleaved by channel, never changed once
// published. `cues` are frame positions inside the data, sorted and unique.
struct SampleKit;
struct SampleData {
    const float* data = nullptr;
    uint32_t frames = 0;
    int channels = 1;                 // 1 or 2
    int rate = 44100;
    int root = -1;                    // the file's smpl unity note; -1 none
    bool has_loop = false;            // the file's first smpl loop, frames [loop_start, loop_end]
    uint32_t loop_start = 0, loop_end = 0;
    int ncues = 0;
    uint32_t cues[kSampleMaxCues] = {};
    bool cues_found = false;          // the cues are onsets found in the audio, not the file's markers
    uint32_t serial = 0;              // the bank's load counter: tells a reloaded slot from the old one
    const SampleKit* kit = nullptr;
    float rms = 0.f;
};

// A program occupies one published slot. All layers retire with that parent.
// XPAD drum shape per MIDI note, plus one global shape for keygroups. Plain
// bytes: the all-zero state retains the original articulation and layer mix.
struct XpadShape {
    uint8_t filter, attack, release, send, start, loop_start, loop_end, mode, articulation, expression;
    static constexpr int fields = 10;
    static constexpr int limit(int f) { return f == 7 ? 2 : f == 8 ? 3 : 127; }
    int get(int field) const {
        return field >= 0 && field < fields ? this->*members[field] : 0;
    }
    void set(int field, int value) {
        if (field >= 0 && field < fields)
            this->*members[field] = uint8_t(value < 0 ? 0 : value > limit(field) ? limit(field) : value);
    }
private:
    static constexpr uint8_t XpadShape::*members[fields] = {
        &XpadShape::filter, &XpadShape::attack, &XpadShape::release, &XpadShape::send, &XpadShape::start,
        &XpadShape::loop_start, &XpadShape::loop_end, &XpadShape::mode, &XpadShape::articulation, &XpadShape::expression
    };
};
static_assert(sizeof(XpadShape) == 10);
// All zero leaves the imported program polyphonic and its modulation unchanged.
struct KeyPerformance {
    uint8_t velocity_filter, velocity_amp, pressure, wheel, mode, glide, steal, bright, swell, space;
    static constexpr int fields = 10;
    static constexpr int limit(int f) { return f == 2 || f == 3 ? 4 : f == 4 || f == 6 ? 2 : 127; }
    int get(int field) const {
        return field >= 0 && field < fields ? this->*members[field] : 0;
    }
    void set(int field, int value) {
        if (field >= 0 && field < fields)
            this->*members[field] = uint8_t(value < 0 ? 0 : value > limit(field) ? limit(field) : value);
    }
private:
    static constexpr uint8_t KeyPerformance::*members[fields] = {
        &KeyPerformance::velocity_filter, &KeyPerformance::velocity_amp, &KeyPerformance::pressure,
        &KeyPerformance::wheel, &KeyPerformance::mode, &KeyPerformance::glide, &KeyPerformance::steal,
        &KeyPerformance::bright, &KeyPerformance::swell, &KeyPerformance::space
    };
};
static_assert(sizeof(KeyPerformance) == 10);
struct KitSwap {
    uint8_t slot = 0, lo = 0, hi = 0;
    uint32_t serial = 0;
};
struct KeyEnvelope {
    float attack = 0.f, decay = 0.f, sustain = 1.f, release = .25f;
};
struct SampleKitLayer {
    const SampleData* sample;
    int lo, hi;
    float semis, gain, pan;
    KeyEnvelope env{};
    uint8_t choke = 0;
};
struct SampleKitNote {
    int count;
    SampleKitLayer layers[4];
    int pad = -1;
};
struct SampleKit {
    SampleKitNote notes[128];
    bool keygroup = false;
    float rms = 0.f;
};

// The published samples. The storage thread stores a slot (release) once its SampleData is
// complete and clears it before freeing; the audio thread loads (acquire) when a voice starts and
// keeps the pointer for the voice's life. Freeing waits for the audio thread (engine/samples:
// SampleStore::collect).
struct SampleTable {
    std::atomic<const SampleData*> slot[kSampleSlots] = {};
    const SampleData* get(int s) const {
        return s >= 0 && s < kSampleSlots ? slot[s].load(std::memory_order_acquire) : nullptr;
    }
};

// Which slots the audio thread's voices hold, a bit a slot (published each block for the free).
struct SampleUse {
    uint32_t bits[kSampleSlots / 32] = {};
    void set(int s) { if (s >= 0 && s < kSampleSlots) bits[s >> 5] |= 1u << (s & 31); }
    bool has(int s) const { return s >= 0 && s < kSampleSlots && (bits[s >> 5] >> (s & 31) & 1u) != 0; }
    void clear() { for (uint32_t& b : bits) b = 0; }
};

// RACK pad fields (docs/concept/55-drum-rack.md §2): what only the drum rack reads, a zone being a pad there.
// Every field's zero is its default, so a zone built without them is a plain pad.
struct PadVoice {
    int8_t tune;                      // semitones -24..+24
    int8_t fine;                      // cents -50..+50
    int8_t level;                     // dB -24..+12
    int8_t pan;                       // -63..+63, 0 the middle
    uint8_t decay;                    // 0: the sample plays out; 1..127: an amp decay, 10 ms .. 2.6 s
    uint8_t flags;                    // kPadChokeMask (group 0 none, 1..8), kPadGate, kPadReverse
    uint8_t start;                    // 0..127: where in the sample the pad starts, 0-100 %
};
constexpr uint8_t kPadChokeMask = 0x0F, kPadGate = 0x10, kPadReverse = 0x20;

// A zone of a SAMPLER track (15 §2): a sample, the note it plays at its own pitch, the keys and
// velocities it answers in MULTI mode. Zone 0 is the sample ONE and SLICE play.
// In a project (Track::smap) `slot` is the project's sample index (core/project_samples.hpp); in
// the machine it is the bank slot, and `serial` the sample's serial there (0: any).
// Plain data (a Project is cleared with memset): start a zone from kZoneDefault, a map with {}.
struct SampleZone {
    uint8_t slot;
    uint8_t root;                     // 0-127; kZoneFileRoot: the file's own root (smpl), else 60
    uint8_t key_lo, key_hi;
    uint8_t vel_lo, vel_hi;
    uint32_t serial;
    PadVoice pad;                     // the drum rack's pad (55): defaults all zero
};
constexpr int kPadChokeGroups = 8;
constexpr int kPadFields = 8;         // RackPad's field ids: kPadF* below
enum PadField : uint8_t { kPadFTune = 0, kPadFFine, kPadFLevel, kPadFPan, kPadFDecay, kPadFChoke, kPadFPlay, kPadFStart };
// The rack's first pad: a rack's zones have their root at the pad's note, the 16 pads of the pad block
// being notes 36..51 (the General MIDI drum map's first octave and a half).
constexpr int kRackFirstNote = 36, kRackPads = 16;
struct SampleMap {
    uint8_t nzones;                   // zones [0, nzones) are in use
    SampleZone zones[kSampleZones];
};
constexpr uint8_t kZoneFileRoot = 255;
constexpr SampleZone kZoneDefault{kNoSample, 60, 0, 127, 1, 127, 0, {}};   // all keys and velocities

// The zone a note plays in MULTI mode: the first whose key and velocity ranges hold it; -1 none.
inline int sample_zone_for(const SampleMap& m, int note, int velocity) {
    for (int z = 0; z < m.nzones && z < kSampleZones; z++) {
        const SampleZone& s = m.zones[z];
        if (note >= s.key_lo && note <= s.key_hi && velocity >= s.vel_lo && velocity <= s.vel_hi) return z;
    }
    return -1;
}

// Round robin and layer crossfade (docs/concept/15-sampler.md §2a, SM24). Zones with the same
// keys and velocities are round-robin members: the notes that fall on them take turns, in zone
// order, by a counter of that group (rr[first member's index], the machine's). Velocity layers (zones of one key
// range whose velocity ranges meet) crossfade over kLayerXfade velocity steps either side of each
// border, with equal power, so a note near a border plays both layers instead of jumping.
constexpr int kLayerXfade = 10;

struct ZonePick {
    int zone[2];       // the zone(s) to play, -1 none
    float gain[2];     // each one's level, 1 alone
    int n;             // 0 none, 1 one, 2 a crossfade
};

inline bool zone_same_range(const SampleZone& a, const SampleZone& b) {
    return a.key_lo == b.key_lo && a.key_hi == b.key_hi && a.vel_lo == b.vel_lo && a.vel_hi == b.vel_hi;
}

// The next member of the round-robin group zone `z` is in; its counter (rr[first member]) moves on.
inline int sample_zone_rr(const SampleMap& m, int z, uint32_t* rr) {
    int members = 0, first = -1;
    for (int i = 0; i < m.nzones && i < kSampleZones; i++)
        if (zone_same_range(m.zones[i], m.zones[z])) {
            members++;
            if (first < 0) first = i;
        }
    if (members < 2) return z;
    int want = int(rr[first]++ % uint32_t(members));
    for (int i = 0; i < m.nzones && i < kSampleZones; i++)
        if (zone_same_range(m.zones[i], m.zones[z]) && want-- == 0) return i;
    return z;
}

// A zone of the layer that starts at velocity `vel_lo` (or ends at `vel_hi`), under the key `note`.
inline int sample_zone_layer(const SampleMap& m, int note, int vel_lo, int vel_hi) {
    for (int i = 0; i < m.nzones && i < kSampleZones; i++) {
        const SampleZone& s = m.zones[i];
        if (note < s.key_lo || note > s.key_hi) continue;
        if ((vel_lo > 0 && s.vel_lo == vel_lo) || (vel_hi > 0 && s.vel_hi == vel_hi)) return i;
    }
    return -1;
}

inline ZonePick sample_zone_pick(const SampleMap& m, int note, int velocity, uint32_t* rr) {
    ZonePick pk{{-1, -1}, {1.0f, 0.0f}, 0};
    const int z0 = sample_zone_for(m, note, velocity);
    if (z0 < 0) return pk;
    const SampleZone& a = m.zones[z0];
    pk.zone[0] = sample_zone_rr(m, z0, rr);
    pk.n = 1;
    int other = -1;
    bool a_upper = false;
    int border = 0;
    if (a.vel_hi < 127 && velocity + kLayerXfade > a.vel_hi) {          // near the border above
        border = a.vel_hi + 1;
        other = sample_zone_layer(m, note, border, 0);
    } else if (a.vel_lo > 1 && velocity - a.vel_lo < kLayerXfade) {      // near the border below
        border = a.vel_lo;
        other = sample_zone_layer(m, note, 0, border - 1);
        a_upper = true;
    }
    if (other < 0) return pk;
    // p: 0 all the lower layer, 1 all the upper one; the border itself is the middle.
    float p = (float(velocity) + 0.5f - float(border) + float(kLayerXfade)) / float(2 * kLayerXfade);
    p = p < 0.0f ? 0.0f : (p > 1.0f ? 1.0f : p);
    const float upper = std::sin(p * 1.5707963f), lower = std::cos(p * 1.5707963f);
    const float mine = a_upper ? upper : lower, theirs = a_upper ? lower : upper;
    pk.gain[0] = mine;
    if (theirs > 0.02f) {
        pk.zone[1] = sample_zone_rr(m, other, rr);
        pk.gain[1] = theirs;
        pk.n = 2;
    }
    return pk;
}

// The rack's pad for a note: the zone whose root is the note (keys and velocities mean nothing there:
// a pad is one note, every velocity); -1 none.
inline int sample_zone_pad(const SampleMap& m, int note) {
    for (int z = 0; z < m.nzones && z < kSampleZones; z++)
        if (m.zones[z].root == note) return z;
    return -1;
}

// One pad field's value, clamped to its range (core/sample_data.hpp PadField). `v` is the value as the
// Command carries it: tune -24..24, fine -50..50, level -24..12, pan -63..63, decay 0..127, choke 0..8,
// play 0 ONE SHOT / 1 GATE / 2 REVERSE (a reverse pad plays one shot backwards), start 0..127.
inline bool pad_field_set(SampleZone& z, int field, int v) {
    auto clamp = [](int x, int lo, int hi) { return x < lo ? lo : (x > hi ? hi : x); };
    switch (field) {
        case kPadFTune: z.pad.tune = int8_t(clamp(v, -24, 24)); return true;
        case kPadFFine: z.pad.fine = int8_t(clamp(v, -50, 50)); return true;
        case kPadFLevel: z.pad.level = int8_t(clamp(v, -24, 12)); return true;
        case kPadFPan: z.pad.pan = int8_t(clamp(v, -63, 63)); return true;
        case kPadFDecay: z.pad.decay = uint8_t(clamp(v, 0, 127)); return true;
        case kPadFChoke: z.pad.flags = uint8_t((z.pad.flags & ~kPadChokeMask) | clamp(v, 0, kPadChokeGroups)); return true;
        case kPadFPlay:
            z.pad.flags = uint8_t(z.pad.flags & ~(kPadGate | kPadReverse));
            if (v == 1) z.pad.flags |= kPadGate;
            else if (v >= 2) z.pad.flags |= kPadReverse;
            return true;
        case kPadFStart: z.pad.start = uint8_t(clamp(v, 0, 127)); return true;
    }
    return false;
}
inline int pad_field_get(const SampleZone& z, int field) {
    switch (field) {
        case kPadFTune: return z.pad.tune;
        case kPadFFine: return z.pad.fine;
        case kPadFLevel: return z.pad.level;
        case kPadFPan: return z.pad.pan;
        case kPadFDecay: return z.pad.decay;
        case kPadFChoke: return z.pad.flags & kPadChokeMask;
        case kPadFPlay: return (z.pad.flags & kPadReverse) ? 2 : (z.pad.flags & kPadGate) ? 1 : 0;
        case kPadFStart: return z.pad.start;
    }
    return 0;
}
// Whether a zone's pad fields are all at their defaults (a file then leaves them out).
inline bool pad_is_default(const SampleZone& z) {
    return z.pad.tune == 0 && z.pad.fine == 0 && z.pad.level == 0 && z.pad.pan == 0 && z.pad.decay == 0 &&
           z.pad.flags == 0 && z.pad.start == 0;
}

// Slice `index` (0 = the first) of a sample, [start, end) in frames. grid > 0: an equal grid of
// that many slices; grid 0 (AUTO): the file's cues as slice starts, a slice from 0 added when the
// first cue is past the start, and a grid of 16 when the file has no cues. False when the index
// is outside the slices.
inline bool sample_slice(const SampleData& s, int grid, int index, uint32_t& start, uint32_t& end) {
    if (index < 0 || s.frames == 0) return false;
    if (grid <= 0 && s.ncues > 0) {
        const int lead = s.cues[0] > 0 ? 1 : 0;   // the audio before the first cue is a slice too
        const int count = s.ncues + lead;
        if (index >= count) return false;
        const int c = index - lead;
        start = c < 0 ? 0 : s.cues[c];
        end = c + 1 < s.ncues ? s.cues[c + 1] : s.frames;
        return end > start;
    }
    const int n = grid <= 0 ? 16 : grid;
    if (index >= n) return false;
    start = uint32_t(uint64_t(s.frames) * uint64_t(index) / uint64_t(n));
    end = uint32_t(uint64_t(s.frames) * uint64_t(index + 1) / uint64_t(n));
    return end > start;
}

// How many slices sample_slice gives for `grid`.
inline int sample_slice_count(const SampleData& s, int grid) {
    if (grid <= 0 && s.ncues > 0) return s.ncues + (s.cues[0] > 0 ? 1 : 0);
    return grid <= 0 ? 16 : grid;
}

// A pad's label from its sample's path ("KERN Factory/Kit/03 Hat Closed.wav" -> "HAT CL"): the file name without its
// extension and the number in front, upper case, 6 letters at most; `out` holds 8 bytes.
inline void rack_pad_label(const char* path, char* out) {
    const char* base = path;
    for (const char* c = path; *c; ++c)
        if (*c == '/') base = c + 1;
    const char* end = base;
    for (const char* c = base; *c; ++c)
        if (*c == '.') end = c;
    if (end == base) end = base + std::strlen(base);   // no extension
    while (base < end && ((*base >= '0' && *base <= '9') || *base == ' ' || *base == '-' || *base == '_' || *base == '.')) ++base;
    int n = 0;
    for (const char* c = base; c < end && n < 6; ++c) out[n++] = (*c >= 'a' && *c <= 'z') ? char(*c - 32) : *c;
    while (n > 0 && out[n - 1] == ' ') --n;
    out[n] = 0;
}

}  // namespace kern
