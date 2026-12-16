// KERN: the project model, sized for the MVP's limits (ipc/commands.hpp) and allocated once.
// The audio thread owns the live project. Saves stage a consistent copy across blocks
// (engine/snapshot.cpp). A load swaps in a copy the storage thread filled.
//
// Sound lives per TRACK (machine, 32 params, scenes); steps live per PATTERN and track. Track
// params are 0..1 floats; a step lock stores one byte 0..255 of the same range.
#pragma once
#include "mastering.hpp"
#include "meter.hpp"
#include <cstdint>
#include <cstring>
#include "crossfade.hpp"
#include "fx_addr.hpp"
#include "mod.hpp"
#include "motion.hpp"
#include "songauto.hpp"
#include "params.hpp"
#include "sample_data.hpp"
#include "../machines/fx_slot.hpp"
#include "../ipc/views.hpp"   // kNameLen

namespace kern {

// Event flags only (engine events carry a step's flags): the note belongs to a chord the step wrote, so the
// machine's own CHORD parameter does not build another on it (SQ16). Bit 7 here; a step's own bit 7 is LOCK RND
// (SQ5), and the engine masks a step's flags to bits 0-2 before it builds an event.
constexpr uint8_t kEvChord = 1u << 7;
// kStepGlide (SQ5): the step's locks glide in from the value heard before. Bits 4-7 hold LOCK RND,
// 0..15 (SQ5): each lock is drawn at play within +-n/15 of the knob's range around its value.
enum : uint8_t { kStepTrig = 1u << 0, kStepSlide = 1u << 1, kStepAccent = 1u << 2, kStepGlide = kStepGlideBit };

struct Lock {
    uint8_t param;     // 0..kTrackParams-1
    uint8_t value;     // 0..255 -> 0..1
};

constexpr int kStepChordMax = 4;   // SQ16: notes a step holds besides its lowest
static_assert(kStepChordMax == kViewChordMax);
struct Step {
    uint8_t flags;     // kStep*
    uint8_t note;      // MIDI note before the track's TRANSPOSE
    uint8_t velocity;  // 1..127
    uint8_t length;    // index into length_steps()
    uint8_t prob;      // 0..100
    uint8_t nlocks;
    Lock locks[kMaxLocks];
    // performance depth (03 §3); zero = plain trig
    uint8_t cond;      // trig condition 0..kTrigConds-1 (ipc/views.hpp trig_cond_name)
    int8_t micro;      // -23..+23 ticks (96 PPQN) off the step's line, at any speed (2X: +-11 heard)
    uint8_t retrig;    // hits 0..16 (0, 1: none)
    uint8_t retrig_mode;   // low nibble rate (0..kRetrigRates-1), bits 4-5 velocity ramp (0 flat, 1 up, 2 down)
    // SQ16: a chord on the step. `note` is its lowest note; chord[] holds the others as semitones
    // above it, ascending, from the front, 0 = unused. All notes share the step's velocity, length,
    // locks, retrigs and the rest; TRANSPOSE and the note knob move the whole chord.
    int8_t chord[kStepChordMax];

    bool trig() const { return (flags & kStepTrig) != 0; }
    int lock_rnd() const { return flags >> kStepRndShift; }
    int find_lock(int param) const {
        for (int i = 0; i < nlocks; i++) if (locks[i].param == param) return i;
        return -1;
    }
    bool empty() const { return flags == 0 && nlocks == 0; }
};
static_assert(sizeof(Step) == 10 + 2 * kMaxLocks + kStepChordMax);
// SQ16: the notes of a step, ascending: `note`, then note + chord[i]. Returns the count (1 .. 1 + kStepChordMax).
inline int step_notes(const Step& s, int* out) {
    int n = 0;
    out[n++] = s.note;
    for (int i = 0; i < kStepChordMax && s.chord[i] > 0; i++) out[n++] = s.note + s.chord[i];
    return n;
}
inline int step_chord_size(const Step& s) { return s.chord[0] > 0 ? 1 + (s.chord[1] > 0) + (s.chord[2] > 0) + (s.chord[3] > 0) : 0; }   // extra notes
inline bool step_has_note(const Step& s, int note) {
    int a[1 + kStepChordMax];
    const int n = step_notes(s, a);
    for (int i = 0; i < n; i++) if (a[i] == note) return true;
    return false;
}
// Sets the step's notes from `notes[0..n)` (any order, repeats dropped, 0..127): the lowest becomes `note`,
// at most 1 + kStepChordMax are kept (the lowest ones). n >= 1.
inline void step_set_notes(Step& s, const int* notes, int n) {
    int a[16];
    int m = 0;
    for (int i = 0; i < n && m < 16; i++) {
        const int v = notes[i] < 0 ? 0 : notes[i] > 127 ? 127 : notes[i];
        int j = 0;
        while (j < m && a[j] < v) j++;
        if (j < m && a[j] == v) continue;
        for (int k = m; k > j; k--) a[k] = a[k - 1];
        a[j] = v;
        m++;
    }
    if (m == 0) return;
    if (m > 1 + kStepChordMax) m = 1 + kStepChordMax;
    s.note = uint8_t(a[0]);
    for (int i = 0; i < kStepChordMax; i++) s.chord[i] = i + 1 < m ? int8_t(a[i + 1] - a[0]) : int8_t(0);
}
// Toggles `note` in the step's chord (op 0), adds it (1) or removes it (2). Removing the last note
// leaves the step as it is. Returns whether the step changed. A full chord (5 notes) takes no more.
inline bool step_chord_edit(Step& s, int note, int op) {
    if (note < 0 || note > 127) return false;
    int a[1 + kStepChordMax + 1];
    int n = step_notes(s, a);
    int at = -1;
    for (int i = 0; i < n; i++) if (a[i] == note) at = i;
    if (at >= 0 && op != 1) {
        if (n == 1) return false;
        for (int i = at; i + 1 < n; i++) a[i] = a[i + 1];
        n--;
    } else if (at < 0 && op != 2) {
        if (n >= 1 + kStepChordMax) return false;
        a[n++] = note;
    } else {
        return false;
    }
    const Step before = s;
    step_set_notes(s, a, n);
    return std::memcmp(&before, &s, sizeof s) != 0;
}
inline int step_retrig_rate(const Step& s) { const int r = s.retrig_mode & 15; return r < kRetrigRates ? r : 0; }
inline int step_retrig_ramp(const Step& s) { const int r = (s.retrig_mode >> 4) & 3; return r <= 2 ? r : 0; }

// --- steps: 64 a track, 128 patterns, stored in a pool (SQ3) -----------------------------------
//
// The full matrix (128 patterns x 64 tracks x 64 steps x 26 bytes) would be 13.6 MB a Project, and
// a Project is copied whole (live, storage, the storage thread's scratch) and snapshotted for every
// save. So steps live in pages of 16 in a pool shared by the whole project, and a pattern's track
// holds only its length, speed and mode and four page numbers (0: sixteen empty steps). A page is
// taken when a step on it is first written and given back when it is empty again (track_put, or
// pool_collect when the pool runs dry). kStepPages pages (1.7 MB) hold 65536 steps: twice the old
// 16 x 64 x 32 matrix, so every older project fits whatever it holds, and 128 patterns of 32
// tracks with one page each, or 128 patterns of 8 tracks at 64 steps, fit together.
constexpr int kPageSteps = 16;
constexpr int kTrackPages = kTrackSteps / kPageSteps;   // 4
constexpr int kStepPages = 4096;
struct StepPage {
    Step steps[kPageSteps];
};

// SQ4: a track's speed and play mode (kSpeed*, kPlay*, speed_name ...) are in ipc/views.hpp.

// One pattern's track in the project: its shape and its steps' pages.
struct TrackSlot {
    uint8_t length;    // 1..kTrackSteps
    uint8_t speed;     // kSpeed*
    uint8_t mode;      // kPlay*
    uint8_t follow;    // the clip's follow action (core/follow.hpp): action | bars index << 3; 0 OFF
    uint16_t page[kTrackPages];   // 0: no page (16 empty steps), else 1 + the pool index
};
static_assert(sizeof(TrackSlot) == 12);

struct Pattern {
    TrackSlot tracks[kMaxTracks];
    // SQ11 (live review LP9): the pattern's groove. `swing` is the MASTER SWING knob's value for
    // this pattern (0..1, swing_amount: 50..75 %); the knob edits the playing pattern's, a switch
    // brings the new pattern's. `swing_grid`: kSwingGrid16 (the odd sixteenths) or kSwingGrid8 (the
    // off-beat eighths); ipc/views.hpp. Each track plays its Track::swing share of it.
    float swing;
    uint8_t swing_grid;
    uint8_t pad_[3];
};

// A pattern's track by value: what undo records, track copies and the file hold. Not stored in
// the Project (track_get / track_put move it in and out of the pool).
struct TrackPattern {
    uint8_t length;    // 1..kTrackSteps
    uint8_t speed;     // kSpeed*
    uint8_t mode;      // kPlay*
    uint8_t pad_;
    Step steps[kTrackSteps];
    bool empty() const {
        for (const Step& s : steps) if (!s.empty()) return false;
        return true;
    }
};

struct StepPool {
    uint32_t used;                       // pages taken
    uint32_t fails;                      // writes that found the pool full (a toast's cue)
    uint64_t map[kStepPages / 64];       // bit: page taken
    StepPage page[kStepPages];
    Step sink;                           // where a write goes when the pool is full (dropped)
    // Audio-thread bookkeeping only. A writer requeues its page during a staged save.
    uint64_t pending[kStepPages / 64];
    void touch(int i) { pending[i >> 6] |= uint64_t(1) << (i & 63); }
};

// A machine byte that no knob reaches, set by the track's preset (core/presets.hpp, docs/concept/13):
// VA TON and LVL, the kick's PNCH and TAIL pages, SNARE's CLAP page, HAT's CYM page. The engine
// plays the machine's own value (presets.hpp hidden_byte_default) for every byte the voice lacks.
struct VoiceByte {
    uint8_t index;     // TrackParams byte (machines/track.hpp)
    uint8_t value;     // 0..127
};
constexpr int kVoiceBytes = 8;

constexpr int kTrackInserts = 2;   // INSERT 1, INSERT 2 (machines/chain.hpp InsertChain::kInserts)

struct Track {
    char name[kNameLen];
    uint8_t machine;   // MachineId
    uint8_t colour;    // palette index 0..15
    uint8_t mute, solo;
    float params[kTrackParams];
    // ARP (03 §3): a track setting, not a parameter (no lock or scene reaches it)
    uint8_t arp_on, arp_mode, arp_rate, arp_octaves, arp_gate, arp_latch;
    uint8_t swing;     // SQ11: 0..100 % of the playing pattern's swing (a track setting, like the ARP)
    uint8_t pad_;
    // The preset (core/presets.hpp): its voice bytes and the name it was loaded as ("" none). A
    // machine change clears both; knobs moved afterwards leave the name (the browser marks it
    // modified by comparing).
    uint8_t nvoice;
    VoiceByte voice[kVoiceBytes];
    char preset[kPresetNameLen];
    // SAMPLER (docs/concept/15-sampler.md): the track's zones, each naming a sample by the
    // project's sample index (Project::sample_path). Kept across machine changes; saved as SMAP.
    SampleMap smap;
    // The effect slots (docs/concept/25-effects.md, FX1): INSERT 1 and 2, part of the track's sound
    // (so a kit holds them), and how much the track sends to RETURN D, 0..127. Saved as FXTR / FXKT.
    mach::FxSlot fx[kTrackInserts];
    uint8_t send_d;
    uint8_t pad_fx_[3];
    // SQ6: the MOD slots (core/mod.hpp): slot 0 adds shape, free rate and retrig to the FX bank's
    // LFO, slot 1 is a second LFO. Part of the track's sound (a kit holds them). Saved as MODT / MODK.
    Mod mod[kModSlots];
};

// A group bus (FX11): level 0..127 (kGroupUnity is 0 dB, 127 is +6 dB), mute, two inserts. The
// slots are insert slots: TYPE, MIX (dry / wet) and the type's parameters.
constexpr int kGroups = 4;
constexpr uint8_t kGroupUnity = 100;
struct Group {
    uint8_t level;
    uint8_t mute;
    uint8_t pad_[2];
    mach::FxSlot fx[kTrackInserts];
    bool operator==(const Group&) const = default;
};
// The fader's gain: 0 silent, kGroupUnity 1 (0 dB), 127 2 (+6 dB); under unity a square, so the
// travel is about perceptual (a half-way fader is -12 dB).
inline float group_gain(uint8_t level) {
    if (level >= kGroupUnity) return 1.0f + float(level - kGroupUnity) * (1.0f / float(127 - kGroupUnity));
    const float x = float(level) * (1.0f / float(kGroupUnity));
    return x * x;
}
inline bool group_default(const Group& g) { return g == Group{kGroupUnity, 0, {0, 0}, {}}; }

// A scene stores only the params it overrides (mask bit set), and optionally a machine.
struct Scene {
    uint32_t mask[kMaxTracks];
    float value[kMaxTracks][kTrackParams];
    uint8_t machine[kMaxTracks];   // MachineId + 1; 0: the track's own machine
    // FX4b (core/fx_addr.hpp): the track's two inserts' parameters. fx_mask bit = address - kFxAddrBase;
    // fx_val the byte 0..127; fx_type the slot's type when stored: a stored byte counts only while the
    // track's slot still holds that type (the bytes mean something else for another).
    uint16_t fx_mask[kMaxTracks];
    uint8_t fx_type[kMaxTracks][kTrackInserts];
    uint8_t fx_val[kMaxTracks][kFxAddrs];
};

// A macro target (the STRATA port, core/macros.hpp): `track` is a track, or kMacroMaster /
// kMacroMaster2 for the MASTER page's first and second Q-Link banks; `high` is the value at the
// top of the knob. `on` 0 is an unused target, which is also what zeroed memory means.
constexpr uint8_t kMacroMaster = 0xFE, kMacroMaster2 = 0xFD;
struct MacroTarget {
    uint8_t on, track, param, pad_;
    float high;
};
struct Macro {
    MacroTarget targets[kMacroTargets];
};

constexpr int kXyLayouts = 4;    // 0 is the built-in DJ filter and delay
constexpr int kXyAxes = 2;
constexpr int kXyTargets = 8;    // each axis has its own array
constexpr int kXyNameLen = 16;
enum XyRelease : uint8_t { kXyBack, kXyStay };
enum XyMode : uint8_t { kXySet, kXyAdd };
enum XyCurve : uint8_t { kXyLinear, kXyExp };

struct XyTarget {
    MacroTarget address;   // high is absolute for SET, a signed normalized offset for ADD
    uint8_t mode, curve;
    uint8_t pad_[2];
};

struct XyLayout {
    char name[kXyNameLen];    // empty uses the slot's default name
    XyTarget axes[kXyAxes][kXyTargets];
    uint8_t release;
    uint8_t pad_[3];
};

constexpr int kProjectSamples = 128;   // samples one project names (15 SP5)

// SQ10: a kit, the sound of every track (core/song.hpp). Mute and solo in it mean nothing.
struct Kit {
    Track tracks[kMaxTracks];
};

enum : uint8_t { kChainEndLoop = 0, kChainEndLast = 1, kChainEndStop = 2, kChainEnds = 3 };

// Sparse drum overrides. The sample table owns the program and replacement paths.
constexpr int kXpadCount = 256;
struct XpadEdit {
    uint8_t active, kit, track, program, note;
    PadVoice pad;
    XpadShape shape;
    KeyPerformance performance;
    uint8_t lo, replacement; // lo 0 disables the replacement
};
struct Project {
    float bpm;
    float master[kMasterParams];
    uint8_t track_count;   // 8, 16, ... kMaxTracks
    uint8_t pattern;       // the pattern playing / edited
    uint8_t selected;      // selected track
    uint8_t metronome;
    uint8_t launch_quantize; // 0..7 (kLaunchQuantizeSteps): the grid for pattern launches, STOP ALL and
                             // quantized mutes / solos (08 §4); was mute_quantize 0-2 (PERF chunk)
    uint8_t count_in;      // bars of count-in when REC starts the transport, 0 off
    Track tracks[kMaxTracks];
    Scene scenes[kSceneSlots];   // stored scenes; scene_ab picks the two the crossfader morphs
    Pattern patterns[kPatternSlots];
    // Pattern identity: a name (8 chars max, default "A1".."P8") and a palette colour, shown in
    // NOW / NEXT, the pattern grid and on the CLIP pads, so a set reads as GROOVE -> BREAK.
    char pattern_name[kPatternSlots][kPatternNameLen];
    uint8_t pattern_colour[kPatternSlots];
    // The click (SHIFT + METRONOME): level 0..1 (gain 2 v^2, 0.7071 = unity), sound 0 high, 1 low.
    float click_level;
    uint8_t click_sound;
    // The chain (NAVIGATE): a song of pattern slots, played in order when chain_on.
    uint8_t chain_on;
    uint8_t chain_len;
    uint8_t chain[kChainLen];
    // What the chain does after its last slot (kChainEnd*): LOOP back to slot 1, stay on the LAST
    // slot's pattern, or STOP the transport (PLAY then starts the song from slot 1). Saved in CHAN.
    uint8_t chain_end;
    // Live recording (recording agent): record quantize 0 off (micro-timing kept), 1 1/16, 2 1/32.
    uint8_t rec_quantize;
    uint8_t rec_length;    // bars per recording pass, 0 off, 1, 2, 4, 8 (kRecLengthBars)
    // PERF: the master page's second Q-Link bank (core/params.hpp kM2*): WARMTH.
    float master2[kMaster2Params];
    // The STRATA port (2026-12-12): 8 stored scenes, two of them at the crossfader's ends, and the
    // PERFORM bank's 8 macros with their knob positions. All saved (projfile chunk PRFM).
    uint8_t scene_ab[kScenes];   // the stored scene at A and at B (0, 1 in a new project)
    Macro macros[kMacros];
    float macro_pos[kMacros];    // 0..1: 0 leaves every target where it is
    // SAMPLER (15 SP5): the samples the project's zones name, by path below KERN-DATA/Samples/
    // ("" free). sample_slot / sample_serial are not saved: the storage thread fills them when it
    // loads the samples (engine/samples.hpp; serial 0: not loaded, the zone is silent).
    char sample_path[kProjectSamples][kSamplePathLen];
    uint8_t sample_slot[kProjectSamples];
    uint32_t sample_serial[kProjectSamples];
    XpadEdit xpads[kXpadCount];
    // SQ7: each chain slot's song section (repeats, and the state the slot sets; core/song.hpp).
    Section section[kChainLen];
    // SQ10: the kit each pattern bank A..P plays, the kit `tracks` holds now, and the kits'
    // sounds. kits[kit_live] is stale while that kit is live (core/song.hpp).
    uint8_t bank_kit[kKitBanks];
    uint8_t kit_live;
    // WM1: the project's key (core/scales.hpp): root 0..11 (C..B), scale an index into kScales.
    // key_follow: IN KEY (1): TRANSPOSE moves by the key's degrees and the poly machines' third-
    // stacked CHORD shapes (MINOR, MAJOR, MIN7, MAJ7, MIN9) are built from the key (WM2); FREE (0):
    // semitones and fixed shapes, as a file from before the key played. Saved (projfile KEY).
    uint8_t key_root;
    uint8_t key_scale;
    uint8_t key_follow;   // kKeyFree / kKeyIn / kKeyClose (core/scales.hpp): CLOSE also voices chords close
    // SQ13: the project's time signature (core/meter.hpp): meter_num beats of 1 / kMeterDen[meter_den].
    // 4/4 is 4 and 0; the bar is meter_num x 16 / den sixteenths. Saved (projfile METR, only when not 4/4).
    uint8_t meter_num;
    uint8_t meter_den;
    Kit kits[kKits];
    // SQ14: knob lines over the chain (core/songauto.hpp). Saved as SAUT.
    SongAuto song_auto;
    // SQ3: snapshots copy the step pages in use (see StepPool above).
    StepPool pool;
    // LV34: every pattern's motion lanes, the macro and MASTER moves recorded (core/motion.hpp).
    // Snapshots compare motion data in the same small spans as the other fields.
    MotionStore motion;
    // RETURN A-D's slots (A-C: OFF is STOCK, the mixer's own effects) and MASTER FX 1, 2
    // (25-effects.md, FX1, FX2). Saved as FXPR.
    static constexpr int kFxReturns = 4;
    mach::FxSlot fx_return[kFxReturns];
    mach::FxSlot fx_master[2];
    // GROUP BUSES (25-effects.md §10, FX11): a track's dry sound goes to the mix, or to one of
    // kGroups buses, each with its own fader, mute and two insert slots. track_group[t]: 0 none,
    // 1..kGroups. Routing is the project's (a kit swap leaves it). Saved as GRPS, only when used.
    uint8_t track_group[kMaxTracks];
    Group group[kGroups];
    // LV38 (docs/concept/37-crossfader-cue.md): each track's side on the crossfader, kXfThru /
    // kXfA / kXfB (core/crossfade.hpp). All THRU is the project from before: the fader moves the
    // scene morph alone. Saved as XFAD, only when a track is on a side.
    uint8_t xf_side[kMaxTracks];
    // SQ9 MUTE STATES: kMuteStates stored sets of mutes and solos (bit t: track t); mute_state_set
    // bit n: slot n holds one. Saved as MUTS, only when a slot is set.
    uint64_t mute_state[kMuteStates][2];
    uint8_t mute_state_set;
    // SN10 / SN11 (core/mastering.hpp): the mastering stage, the sidechain, and the choke groups.
    // Saved as MSTR and CHOK, each only when off its defaults.
    uint8_t mastering[8];
    uint8_t sidechain[8];
    uint8_t choke_group[kMaxTracks];
    XyLayout xy_layouts[kXyLayouts - 1];  // custom slots 1..3, saved in XYLY
    uint8_t xy_layout_slot;               // 0 is the built-in layout
    uint16_t pending_kits;                // like StepPool::pending, never serialized
};

// --- helpers (none allocate; all are safe on the audio thread) -----------------------------

inline MachineId track_machine(const Project& p, int t) { return MachineId(p.tracks[t].machine); }
inline TrackSlot& track_slot(Project& p, int pattern, int t) { return p.patterns[pattern].tracks[t]; }
inline const TrackSlot& track_slot(const Project& p, int pattern, int t) { return p.patterns[pattern].tracks[t]; }

// Steps. Reading never takes a page (an empty step reads as Step{}); step_at on a non-const
// Project takes the step's page for writing. When the pool is full even after pool_collect, it
// returns pool.sink, zeroed, and counts pool.fails: the write is lost, nothing else breaks. A
// reference from step_at stays valid until the next step_at or track_put that may take a page
// (pool_collect may move nothing but frees empty pages), so read a second step with step_get.
const Step& step_get(const Project& p, int pattern, int t, int s);
inline const Step& step_at(const Project& p, int pattern, int t, int s) { return step_get(p, pattern, t, s); }
Step& step_at(Project& p, int pattern, int t, int s);
// A pattern's track by value, and back (pages taken for non-empty runs of 16, freed for empty
// ones). track_put returns false when the pool could not hold it (what fit is kept).
void track_get(const Project& p, int pattern, int t, TrackPattern& out);
bool track_put(Project& p, int pattern, int t, const TrackPattern& tp);
bool track_empty(const Project& p, int pattern, int t);   // no step with content
void track_slot_clear(Project& p, int pattern, int t);    // pages freed, length 16, 1X FWD
int pool_collect(Project& p);                              // frees empty pages; returns how many
int pool_free_pages(const Project& p);
bool pool_valid(const Project& p);                         // the map, the count and the slots agree (tests)

// SQ4: where a track is. `g` counts the track's own steps since its pattern started (from the
// global sixteenth count, speed_per16 / speed_div); the step that plays there, and the pass it is
// in (what the trig conditions count). PING walks 1..len..2 (period 2 len - 2); RND is a fixed
// draw per (g, track), so a step decided early is the step that plays.
int track_play_step(int len, int mode, uint64_t g, int t);
// SQ9 LIVE RND: a random step of the first `len`, drawn from `g` and the track; `seed` makes each
// arming its own order. The same arguments draw the same step (the look-ahead and the line agree).
int track_play_step_rnd(int len, uint64_t g, int t, uint32_t seed);
uint32_t track_play_loop(int len, int mode, uint64_t g, uint64_t g0);
// The track step count at global sixteenth n, and whether a track step starts on n (2X: two do,
// at n and half way to n + 1).
inline uint64_t track_g_at(int speed, uint64_t n) {
    return speed == kSpeedX2 ? 2 * n : n / uint64_t(speed_div(speed));
}
inline bool track_steps_on(int speed, uint64_t n) { return n % uint64_t(speed_div(speed)) == 0; }
// How long one pass of the track lasts, in sixteenths (2X: half its length, rounded up).
inline int track_time16(const TrackSlot& ts) {
    const int len = ts.length < 1 ? 1 : ts.length;
    const int sp = ts.speed < kSpeeds ? ts.speed : 0;
    return (len * speed_div(sp) + speed_per16(sp) - 1) / speed_per16(sp);
}
constexpr int kMaxCycle16 = kTrackSteps * 4;   // the longest pattern: 64 steps at 1/4X, 16 bars

// The old mute quantize (0 at once, 1 beat, 2 bar) nearest to a launch quantization: what version-1
// readers of the file and EngineView.mute_quantize get.
constexpr uint8_t launch_quantize_legacy(int lq) { return lq <= 0 ? 0 : lq >= 5 ? 1 : 2; }
// SetMuteQuantize (old senders): 0 none, 1 1/4, 2 1 bar.
constexpr uint8_t launch_quantize_from_legacy(int mq) { return mq == 1 ? 5 : mq == 2 ? 4 : 0; }

void project_init(Project& p);                         // empty project: 8 tracks, defaults
void track_init(Track& t, MachineId m, int index);     // no name, colour, machine defaults
// A track's name (docs/concept/24-track-names.md): Track::name is the name the user gave it, "" none.
// What the screen, the OLEDs and toasts show is track_shown_name: the user's name, else the name of
// the preset the track was loaded with (cut to kNameLen - 1), else "T" and its number ("T1".."T64").
// A machine change clears the preset, so an unnamed track goes back to its number. No allocation,
// no snprintf: the engine fills the view with it.
void track_shown_name(const Track& t, int index, char (&out)[kNameLen]);
struct ShownName { char s[kNameLen]; };   // for a toast: toast("%s ...", track_shown(p, t).s)
inline ShownName track_shown(const Project& p, int t) {
    ShownName n;
    track_shown_name(p.tracks[t], t, n.s);
    return n;
}
// Sets the user's name: printable ASCII, a-z as A-Z, leading and trailing spaces dropped, at most
// kNameLen - 1 characters. "" (or only spaces) clears it: the track shows its preset or number again.
void track_set_name(Track& t, const char* name);
// Project files before version 10 stored "<machine> <n>" ("KICK 1", "VA POLY 6") on every track that
// was never named: true for such a name, which a read turns into "" (projfile.cpp).
bool track_name_was_default(const char* name, int index);
// SQ11: every pattern's swing the master knob's, on the 1/16 grid: an empty project, and a file
// from before SQ11 (whose one swing was the master's).
void pattern_swing_from_master(Project& p);
void track_set_machine(Track& t, MachineId m);         // keeps FX + TRIG banks, resets SOUND/FILTER
void track_pattern_clear(TrackPattern& tp);            // no trigs, length 16, 1X FWD
bool pattern_used(const Project& p, int pattern);
// LV38: some track in use is on side A or B (the fader crossfades tracks).
bool xf_any(const Project& p);      // any trig or lock in the active tracks
// The pattern's cycle in sixteenths: its longest active track in time (track_time16), >= 1.
int pattern_master_length(const Project& p, int pattern);

// A new trig from the track's TRIG bank defaults.
void step_make_trig(const Project& p, int t, Step& s);
// Sets or removes a lock; false when the step already has kMaxLocks other locks.
bool step_set_lock(Step& s, int param, float value);
void step_clear_lock(Step& s, int param);
inline float lock_value(const Lock& l) { return float(l.value) * (1.0f / 255.0f); }
inline uint8_t lock_byte(float v) { return uint8_t((v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v)) * 255.0f + 0.5f); }

// The step fields bank 3 edits while a step is held: read and write as 0..1 param values.
bool step_field_param(int param);                       // NOTE VELOCITY LENGTH PROB SLIDE ACCENT
float step_field_get(const Step& s, int param);
void step_field_set(Step& s, int param, float v);

// Scene lookups: whether stored scene `sc` (0..kSceneSlots-1) overrides (t, param), and the
// morphed base value. `scene_slot` turns a crossfader side (0 A, 1 B) into the stored scene there.
//
// The morph is musical rather than linear: continuous parameters interpolate; discrete ones
// (filter type, note, chord, LFO destination, ...) cannot sit between two values, so they switch
// at the crossfader's centre. When the two sides play different machines, the same parameter id
// means different things on each, so then everything switches at the centre with the machine.
inline int scene_slot(const Project& p, int side) {
    const int s = p.scene_ab[side & 1];
    return s < kSceneSlots ? s : (side & 1);
}
// An insert parameter (FX4b): stored and for the type the slot holds now.
inline bool scene_fx_has(const Project& p, int sc, int t, int addr) {
    const int slot = fx_addr_slot(addr);
    return ((p.scenes[sc].fx_mask[t] >> (addr - kFxAddrBase)) & 1u) && p.scenes[sc].fx_type[t][slot] == p.tracks[t].fx[slot].type;
}
inline bool scene_has(const Project& p, int sc, int t, int param) {
    return param >= kFxAddrBase ? addr_is_fx(param) && scene_fx_has(p, sc, t, param) : ((p.scenes[sc].mask[t] >> param) & 1u) != 0;
}
// The stored value of (sc, t, param) 0..1: a machine parameter's float, an insert parameter's byte / 127.
inline float scene_value(const Project& p, int sc, int t, int param) {
    return param >= kFxAddrBase ? fx_byte_value(p.scenes[sc].fx_val[t][param - kFxAddrBase]) : p.scenes[sc].value[t][param];
}
MachineId scene_machine(const Project& p, int sc, int t);        // the scene's machine, or the track's
MachineId morph_machine(const Project& p, int t, float crossfader);   // the machine heard
float scene_morph(const Project& p, int t, int param, float crossfader);
bool param_sceneable(int param);                        // everything but STEPS and the step fields
bool scene_used(const Project& p, int sc);              // stores anything for an active track
// The track's own value of an address 0..1 (the base a scene, a lock or a macro starts from): a machine
// parameter's float, an insert parameter's byte / 127 (FX4b).
float track_value(const Project& p, int t, int param);
// What a scene capture stores: the sound, not the mix (VOLUME and PAN stay on the mixer, so a
// captured scene never fights the faders).
bool param_capturable(int param);
// The value a knob turn edits so that what is heard moves: the scene the crossfader is nearer to
// when it stores the parameter, else the track's own value. Returns the stored scene or -1.
int edit_scene(const Project& p, int t, int param, float crossfader);

constexpr uint32_t kTrackColours = 16;

// --- performance depth (core/perform.cpp) ---------------------------------------------------
// Whether a trig with condition `cond` plays. `loop`: the track's pattern cycle since the pattern
// started (0 = FIRST); `fill`: FILL held; `pre`: the last condition result on this track.
bool trig_cond_passes(int cond, uint32_t loop, bool fill, bool pre);
// Conditions that set the track's PRE state when evaluated (everything but none and PRE / !PRE).
inline bool trig_cond_sets_pre(int cond) { return cond != 0 && cond != 3 && cond != 4; }
// Step fields as integers (commands.hpp StepField ranges).
int step_field_min(StepField f);
int step_field_max(StepField f);
int step_field_value(const Step& s, StepField f);
void step_field_assign(Step& s, StepField f, int v);   // clamped
void step_field_text(const Step& s, StepField f, char* out, int n);   // "C3", "1:4", "+5", "1/32T"
const char* step_field_name(StepField f);              // "MICRO", "COND", "RTRG", "RATE" ...
// ARP fields on a track.
int arp_field_min(ArpField f);
int arp_field_max(ArpField f);
int arp_field_value(const Track& t, ArpField f);
void arp_field_assign(Track& t, ArpField f, int v);
void arp_defaults(Track& t);
// The cycle an arp walks over `notes` (count, in the order played), for mode / octaves: sorted
// for UP / DOWN / UPDOWN / RANDOM, as given for PLAYED, repeated an octave up per extra octave.
// UPDOWN does not repeat the ends. Returns its length; `out` holds kArpMaxCycle.
constexpr int kArpMaxInput = 16, kArpMaxCycle = 2 * kArpMaxInput * 4;
int arp_cycle(const uint8_t* notes, int count, int mode, int octaves, uint8_t* out);
// Chain helpers.
bool chain_append(Project& p, int pattern);
bool chain_delete(Project& p, int slot);
bool chain_insert(Project& p, int slot, int pattern);   // before `slot` (later slots and their sections move up)

// Pattern identity defaults: slot name ("A1"), colour 5p mod 16 (as the track palette's cycle).
void pattern_identity_default(Project& p, int pattern);
bool pattern_name_is_default(const Project& p, int pattern);
void pattern_set_name(Project& p, int pattern, const char* name);   // upper-cased, 8 chars max
// The names and colours of the factory set's four patterns (GROOVE, BREAK, BUILD, DROP). Kept out
// of core/factory.cpp, which holds the sound content.
void name_factory_patterns(Project& p);

}  // namespace kern
