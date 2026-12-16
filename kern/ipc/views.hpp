// KERN: read-only views kern-engine publishes for kern-ui (and for its own surface thread).
// Position-independent plain structs: no pointers, fixed sizes. Published through a seqlock
// (ipc/shm.hpp). EngineView comes from the audio thread about 60 times a second; SurfaceView from
// the surface thread whenever its state changes.
//
// Owner: thread session. Append fields at the end of a struct only; bump kViewVersion.
#pragma once
#include <cstdint>
#include <cstring>
#include "../core/meter.hpp"
#include "commands.hpp"
#include "fx_panel.hpp"

namespace kern {

constexpr int kModViewSlots = 2;   // core/mod.hpp kModSlots (commands.hpp ModField)
constexpr int kSpineViewSections = 7;   // core/spine.hpp kSpineSections
constexpr uint32_t kViewVersion = 85;  // live launch, checkpoint and polyphony feedback
                                       // 83: expansion wheel and effective pad feedback
                                       // 81: expansion index, preview and pad mix
                                       // 72: temporary mixer reference; 2: UI agent appended EngineView detail, SurfaceView edit
                                       // 3: surface agent appended SurfaceView held_steps .. menu_armed
                                       // 4: workflow agent appended EngineView pan .. scene_machine,
                                       //    SurfaceView mixer_page
                                       // 5: UI agent appended EngineView pattern_name .. click_sound
                                       // 6: engine agent appended EngineView step_cond .. chain_*,
                                       //    SurfaceView trig_page .. chain_edit, Mode::Navigate
                                       // 7: projects agent appended EngineView project_name .. proj,
                                       //    SurfaceView menu_page .. proj_armed
                                       // 8: recording agent appended EngineView rec_mode .. rec_seq,
                                       //    SurfaceView rec_page .. rec_erase_held
                                       // 9: CONTROL-MAP appended EngineView launch_quantize ..
                                       //    all_stopped, SurfaceView edit_held .. rec_overdub
                                       // 10: recording agent appended EngineView rec_to ..
                                       //    rec_length_left (Record To, record length); rec_track
                                       //    is now the resolved Record To track
                                       // 11: PERF appended EngineView master2 .. scene_pending,
                                       //    SurfaceView master_bank
                                       // 12: MVP thread appended EngineView fader_pos,
                                       //    fader_held_off (11 §4 item 3), SurfaceView del_armed
                                       //    .. del_armed_playing (11 §4 item 2)
                                       // 13: MVP thread appended EngineView saved_value ..
                                       //    restart_*, SurfaceView last_control, press_seq
                                       //    (11 §4 items 1, 7, 8, 9; D1, D4, D5, D7)
                                       // 18: preset thread appended EngineView preset_machine ..
                                       //    preset (the selected track's preset list, 13 §6)
                                       // 22: preset thread appended EngineView preset_cursor,
                                       //    preset_quiet (LV27: quiet browsing while playing)
                                       // 23: SQ3 / SQ4 appended EngineView step_count .. rec_written64
                                       //    (64 steps, 128 patterns, track speed and play mode),
                                       //    SurfaceView held_steps64 .. pattern_bank
                                       // 24: MVP thread appended EngineView click_out,
                                       //    click_out_main (CLICK OUT, LV26)
                                       // 25: SAMPLER appended EngineView sample_dir ..
                                       //    sample_zone_loaded (15 SP6)
                                       // 26: the set list (LV23) appended EngineView setlist_count ..
                                       //    setlist_name, SurfaceView setlist_cursor (LV23)
                                       // 27: MVP thread appended EngineView start_clip (LV28),
                                       //    perf_reset_pending, perf_reset_seq (LV30), pad_note
                                       //    (LV31); SurfaceView note_layout (LV31)
                                       // 28: MVP thread appended EngineView tempo_glide,
                                       //    tempo_gliding (TEMPO GLIDE, LV29)
                                       // 29: MVP thread appended EngineView swing_grid,
                                       //    track_swing (swing per pattern, SQ11)
                                       // 30: capture thread appended EngineView motion_lanes ..
                                       //    lane_value (performance capture, LV34)
                                       // 31: SAMPLER appended EngineView sample_audition,
                                       //    sample_audition_entry (15 SP6)
                                       // 32: MUTATE and GEN appended EngineView vary_kind ..
                                       //    vary_tracks, SurfaceView vary_held (20)
                                       // 33: machine browser appended EngineView machine_recent,
                                       //    machine_fav, machine_fav_presets, machine_full and
                                       //    kPresetEntryFav (14 MR6)
                                       // 34: kits and song sections (SQ10, SQ7) appended
                                       //    EngineView kit_live .. section, SurfaceView held_slot
                                       // 35: RESAMPLE appended EngineView rs_* (SM2, 22)
                                       // 36: SETTINGS appended EngineView set_* .. sys (23),
                                       //    SurfaceView settings_*
                                       // 37: perf FX DEPTH / TIME appended EngineView perf_depth,
                                       //    perf_time, SurfaceView perf_held
                                       // 38: track names (24): TrackView pad_ is now named;
                                       //    name is the shown name (user's, preset's or T<n>)
                                       // 39: performing a song (WM3-WM5) appended EngineView
                                       //    hand_set .. hand_mutes; Section pad_ is now ramp
                                       // 40: BARS (WM14) appended SurfaceView note_page_bars
                                       // 41: gain reduction (WM15) appended EngineView master_gr,
                                       //    master_gr_warn
                                       // 42: templates (WM12) appended EngineView tmpl_count,
                                       //    tmpl_name
                                       // 43: PADS (WM9): EngineView set_pad_curve, set_pad_floor,
                                       //    SurfaceView pad_hits, pad_hit_seq (PAD TEST);
                                       //    WM8: SurfaceView browse_samples, sample_cursor
                                       // 44: workflow review appended EngineView key_root ..
                                       //    key_follow (WM1 the project key), SurfaceView
                                       //    find_cat, find_cursor (WM6 FIND, menu_page 5)
                                       // 45: effects FX4 appended EngineView fx_knob .. send_cd
                                       //    (the panel's slots, ipc/fx_panel.hpp), SurfaceView
                                       //    fx_bank, fx_picker; knob_page 14, mixer_page 4-5
                                       // 46: the visualizer (UI24, docs/concept/26) appended
                                       //    EngineView viz_band, viz_seq, SurfaceView viz,
                                       //    viz_kind
                                       // 47: group buses (FX11) appended EngineView group_of ..
                                       //    group_fx_knob, SurfaceView mixer_page 6 (GROUP)
                                       // 48: clips and follow actions (docs/concept/30) appended
                                       //    EngineView clip_pat, clip_queued, clip_bars_left,
                                       //    clip_follow, clip_used
                                       // 49: the input looper (SM19, docs/concept/31) appended
                                       //    EngineView il_*, Cmd::InLooper, InLooperSet
                                       // 50: sample edit (SM25, docs/concept/32) appended
                                       //    EngineView ed_op .. ed_text; knob_page value 15 (SHIFT + EDIT)
                                       // 51: EXPORT (SM26, docs/concept/35-export.md) appended
                                       //    EngineView ex_* (after the sample edit's ed_*)
                                       // 52: MIDI learn (SM20, docs/concept/36-midi-learn.md): set_midi_chan,
                                       //    learn_state, learn_maps, learn_pick take the 4 spare bytes, Cmd::MidiLearn
                                       // 53: the crossfader between tracks and the cue mix (LV38,
                                       //    AU9, LV22; docs/concept/37) appended EngineView xf_side
                                       //    .. set_cue_out
                                       // 54: MIDI timing (SM5, SM12, docs/concept/39-midi-timing.md) appended
                                       //    EngineView set_midi_delay, set_midi_offset
                                       // 55: RESUME AFTER RESTART (LV32): EngineView set_resume (in pad51_)
                                       // 56: chords on steps (SQ16) appended EngineView step_chord64
                                       // 57: sequencer extras (docs/concept/41) appended
                                       //    EngineView live_rnd .. sel_mod, Cmd::Euclid .. ModSet
                                       // 58: LOCK (SQ9a): EngineView lock_on (in pad61_), Cmd::Lock
                                       // 59: the screens (SQ14a, CL3, FX11, ED3): EngineView auto_* (the
                                       //    song lines' points), clip_*_all (every track's clips),
                                       //    group_ins_* (every group's inserts), smp_* (the sample waveform)
                                       // 60: the FX budget (fx_cost_tenths), FX9's types (kFxTypesMax 40), SN10/SN11's
                                       //    mg_knob, choke_of, FX7's fx_preset_*; Cmd::MasteringSet, ChokeSet, FxPreset
                                       // 61: SurfaceView seq_held .. copy_nudge (in pad60_), ramp_to_lo .. ramp_bars (in pad49_): values
                                       //    the strip shows for knob pages 17 (Seq) and 4 (Tempo Q2 / Q3)
                                       // 62: the idle saver (UI35): EngineView set_saver, set_saver_time (after fx_preset_cur),
                                       //     SurfaceView saver, saver_kind (in pad60_), Control::ScreenTouch
                                       // 63: time signatures (SQ13): EngineView meter_num, meter_den; Cmd::SetMeter
                                       // 64: render workers (AU6): EngineView set_render, run_render (in pad51_)
                                       // 65: GEN SONG (PS3, docs/concept/50-gen-song.md) appended
                                       //    EngineView gen_*, Cmd::Spine; SurfaceView gen, gen_bank; knob_page 18
                                       // 66: preset audition (SN14b): EngineView set_audition (in pad51_)
                                       // 67: the clip indicator (LV42, docs/concept/51) appended
                                       //    EngineView over_*, Cmd::OverClear
                                       // 68: KEEP INSERTS (FX7b): EngineView set_keep_ins (in pad51_)
                                       // 69: FX4b (docs/concept/40 §5) appended EngineView fx_saved,
                                       //    rec_motion_fx, rec_motion_fx_erase; an insert's parameter has a track
                                       //    address (core/fx_addr.hpp: 32..45), so a step's lock_param and
                                       //    ParamView.locked_here reach it; Cmd::NudgeLock / RestoreParam take it;
                                       //    FX7b: EngineView fx_user_n, fx_user_gen, Cmd::FxUser (user .kfx)
                                       // 70: the card updater (SE7/SE10, docs/concept/54): SysInfo upd_*
                                       // 71: the drum rack (docs/concept/55): EngineView rack_pad, rack_have
constexpr int kNameLen = 12;   // includes the terminating 0
constexpr int kViewChordMax = 4;   // SQ16: notes a step holds besides its lowest (core/project.hpp kStepChordMax)
// The visualizer's bands (UI24, docs/concept/26-visualizer.md; core/viz.hpp viz::band_hz).
constexpr int kVizBands = 32;
constexpr float kVizFloorDb = -120.f;   // a band with nothing in it

// Cmd::SetTrackName carries a whole name (kNameLen bytes, the last 0) in one command.
inline Command track_name_command(int track, const char* name) {
    uint8_t b[kNameLen] = {};
    for (int i = 0; name && i < kNameLen - 1 && name[i]; i++) b[i] = uint8_t(name[i]);
    Command c{};
    c.type = Cmd::SetTrackName;
    c.track = uint8_t(track);
    const uint16_t p = uint16_t(b[0] | b[1] << 8), a = uint16_t(b[2] | b[3] << 8);
    const uint32_t lo = uint32_t(b[4]) | uint32_t(b[5]) << 8 | uint32_t(b[6]) << 16 | uint32_t(b[7]) << 24;
    const uint32_t hi = uint32_t(b[8]) | uint32_t(b[9]) << 8 | uint32_t(b[10]) << 16 | uint32_t(b[11]) << 24;
    std::memcpy(&c.param, &p, 2);
    std::memcpy(&c.a, &a, 2);
    std::memcpy(&c.b, &lo, 4);
    std::memcpy(&c.f, &hi, 4);
    return c;
}
inline void track_name_of(const Command& c, char (&out)[kNameLen]) {
    uint16_t p, a;
    uint32_t lo, hi;
    std::memcpy(&p, &c.param, 2);
    std::memcpy(&a, &c.a, 2);
    std::memcpy(&lo, &c.b, 4);
    std::memcpy(&hi, &c.f, 4);
    const uint8_t b[kNameLen] = {uint8_t(p), uint8_t(p >> 8), uint8_t(a), uint8_t(a >> 8),
                                 uint8_t(lo), uint8_t(lo >> 8), uint8_t(lo >> 16), uint8_t(lo >> 24),
                                 uint8_t(hi), uint8_t(hi >> 8), uint8_t(hi >> 16), uint8_t(hi >> 24)};
    for (int i = 0; i < kNameLen; i++) out[i] = char(b[i]);
    out[kNameLen - 1] = 0;
}
constexpr int kPatternNameLen = 9;   // 8 characters + 0

// Projects (projects agent, kViewVersion 7). Names: 1..23 characters of A-Z a-z 0-9 space - _ . ( ) + & !
// # (exFAT- and Windows-safe; see core/projfile.hpp project_name_valid).
constexpr int kProjectNameLen = 24;          // includes the terminating 0
constexpr int kProjectListMax = 48;          // projects listed in the view, newest first
constexpr int kTemplatesMax = 8;             // project templates listed (KERN-DATA/Templates/, WM12)
constexpr int kSetListMax = 64;              // set list entries (core/setlist.hpp, LV23)
struct ProjectEntry {
    char name[kProjectNameLen];
    uint32_t modified;                       // unix seconds of project.kern
    float bpm;
    uint8_t track_count;
    uint8_t flags;                           // kProj* below
    uint16_t used_mask;                      // bit p: pattern p has content
    uint8_t colour[kPatterns];               // pattern colours (palette index), the mini-preview
};
constexpr uint8_t kProjCurrent = 1u << 0;    // the live project
constexpr uint8_t kProjHasBak = 1u << 1;     // project.kern.bak exists
constexpr uint8_t kProjBroken = 1u << 2;     // project.kern unreadable (the .bak may open)

constexpr int kProjectEarlierMax = 5;
struct ProjectEarlierEntry {
    uint32_t modified;   // original save time, Unix seconds
    uint32_t bytes;
};
struct ProjectEarlierCue {
    float bpm;  // zero if unavailable
    uint8_t pattern;
};
struct ProjectEarlierList {
    uint32_t generation;
    uint8_t count;
    char name[kProjectNameLen];
    ProjectEarlierEntry entry[kProjectEarlierMax];   // newest first
    ProjectEarlierCue cue[kProjectEarlierMax];
};
constexpr int kProjectStageMax = 20;
struct ProjectStageEntry {
    char name[kProjectNameLen];
    uint32_t modified, bytes;
};
struct ProjectStageList {
    uint32_t generation;
    uint8_t count, pad_[3];
    ProjectStageEntry entry[kProjectStageMax];
};

// Presets (preset thread, kViewVersion 17; docs/concept/13-presets.md, core/presets.hpp). Names:
// 1..17 characters, the project name rules.
constexpr int kPresetNameLen = 18;           // includes the terminating 0 (POLYWERK's are up to 17)
constexpr int kPresetCatLen = 12;            // a category name, includes the terminating 0
constexpr int kPresetCategoriesMax = 16;     // per machine
constexpr int kPresetListMax = 336;          // entries: POLYWERK's 205 factory + 128 user, rounded
// Samples (SAMPLER, kViewVersion 25; docs/concept/15-sampler.md SP6): the folder of
// KERN-DATA/Samples/ being browsed, folders first, then .wav files, by name.
constexpr int kSampleListMax = 128;          // entries shown; sample_more says the folder has more
constexpr int kSampleEntryLen = 256;          // any complete name that fits the project sample path
constexpr int kSampleDirLen = 256;            // a folder below Samples/, terminated
constexpr int kSampleViewZones = 16;         // core/sample_data.hpp kSampleZones
struct SampleEntry {
    char name[kSampleEntryLen];
    uint8_t flags;                           // kSampleEntry* below
    uint8_t pad_[3];
};
constexpr uint8_t kSampleEntryDir = 1u << 0;    // a folder (SampleBrowse a = 1 opens it)

constexpr uint8_t kSampleEntryKit = 1u << 1;    // an expansion program, whole SAMPLER track only
constexpr uint8_t kSampleEntryReadOnly = 1u << 2;
constexpr uint8_t kSampleEntryKeys = 8, kSampleEntryFav = 16;

struct PresetEntry {
    char name[kPresetNameLen];
    uint8_t category;                        // index into EngineView.preset_cat
    uint8_t flags;                           // kPresetEntry* below
};
constexpr uint8_t kPresetEntryUser = 1u << 0;   // a user preset (a file on the card)
constexpr uint8_t kPresetEntryFav = 1u << 1;    // v33: starred (FAV, Cmd::FavPreset)

struct ParamView {
    char name[kNameLen];       // "CUTOFF"
    char text[kNameLen];       // "2.4kHz", "-6dB", "C#3"
    float value;               // 0..1, after scene morph and modulation (what is heard)
    float base;                // 0..1, the stored value
    uint8_t bipolar;           // draw from the centre
    uint8_t locked_here;       // a lock on the held / current step
    uint8_t pad_[2];
};

struct TrackView {
    char name[kNameLen];
    uint8_t colour;            // palette index 0..15, the same on pads and screen
    uint8_t machine;           // machine id
    uint8_t mute, solo;
    uint8_t length;            // steps
    uint8_t playing_step;      // 0..length-1, 255 when stopped
    uint8_t audible;           // after mute/solo
    uint8_t named;             // v38: the user named the track (name is theirs; else preset or T<n>)
    uint32_t trig_mask;        // current pattern, bit n = step n has a trig
    uint32_t lock_mask;        // bit n = step n has at least one lock
    uint32_t prob_mask;        // bit n = step n has probability < 100%
    uint8_t velocity[kMaxSteps];
    float level;               // 0..1 fader
    float meter;               // peak 0..1 since last publish
    uint32_t last_trig_frame;  // engine frame counter at the last trig, for flashes
};

// The system readings SETTINGS shows (docs/concept/23-settings.md §3, §5): gathered by the storage
// thread every 2 s (platform/posix/sysinfo.cpp), handed to the view through a seqlock. Never written
// back anywhere: KERN reads the network, it does not change it (the owner, 2026-12-13).
constexpr int kNetNameLen = 33;              // an SSID is up to 32 bytes; shown as UTF-8 or '?'
constexpr uint8_t kNetUnknown = 0, kNetOff = 1, kNetNone = 2, kNetConnecting = 3, kNetConnected = 4,
                  kNetOnline = 5;
constexpr uint8_t kNetKindNone = 0, kNetKindWifi = 1, kNetKindWired = 2;
// PAD TEST (v43, core/settings.hpp pad_text): one press of a test pad on SETTINGS' PADS section.
struct PadHit {
    uint8_t pad;                             // 0..63
    uint8_t vel;                             // the strike's velocity as the surface sent it, 1..127
    uint8_t out;                             // what it plays at through CURVE and MIN VEL
    uint8_t press_first;                     // the first poly aftertouch value, 0 none (yet)
    uint8_t press_max;                       // the highest while held
    uint8_t pad_;
    uint16_t first_ms;                       // ms from the strike to press_first
};
struct SysInfo {
    uint8_t net_state;                       // kNet*: kNetUnknown until the first reading
    uint8_t net_kind;                        // kNetKind*
    uint8_t net_signal;                      // 0..100 %, 255 none (wired, or no reading)
    uint8_t ssh_on;                          // something listens on TCP 2222 (kern-devssh, PL9)
    uint8_t clock_synced;                    // 0 no, 1 systemd-timesyncd says synchronized, 255 unknown
    uint8_t have_name;                       // net_name came from connman (not only from the link)
    uint8_t pad_[2];
    uint32_t card_free_mb, card_total_mb;    // KERN-DATA's file system; 0 / 0 unknown
    char net_name[kNetNameLen];              // "" unknown
    char net_addr[16];                       // dotted IPv4, "" none
    char clock[6];                           // local "HH:MM", "" unknown
    char kern_id[40];                        // the card's kern.id first line, "" none (desktop)
    uint8_t pad2_;
    uint32_t seq;                            // +1 each reading (0: none yet)
    // The card updater (v70, SE7/SE10; docs/concept/54): KERN-DATA/update/state as kern-update wrote it.
    uint8_t upd_state;                       // kUpd*
    uint8_t upd_pct;                         // the download's progress 0..100, 255 none
    uint8_t upd_busy;                        // a kern-update command is running now
    uint8_t upd_prev;                        // a previous build (KERN.old-*) is on the card
    uint16_t upd_seq;                        // the release the state is about
    uint8_t upd_channel;                     // the release channel the engine runs with: 0 STABLE, 1 DEV (the UPDATES setting)
    uint8_t upd_pad_;
    char upd_ver[12];                        // its version label, "" none
    char upd_msg[20];                        // FAILED / ROLLED_BACK: a short reason, "" none
    char rel_ver[12];                        // the version label of the build that runs (install/RELEASE, a build made by release.sh), "" none
};
// SysInfo.upd_state. kUpdOff: no updater on this card (the desktop, an old card, no release key).
constexpr uint8_t kUpdNone = 0, kUpdChecking = 1, kUpdUpToDate = 2, kUpdAvailable = 3, kUpdDownloading = 4,
                  kUpdStaged = 5, kUpdFailed = 6, kUpdApplied = 7, kUpdRolledBack = 8, kUpdOff = 255;

// A song automation point as the screens read it (core/songauto.hpp AutoPoint): chain slot, value
// 0..255 for 0..1, position 0..4095 along the slot's whole play.
struct AutoPointView {
    uint8_t slot;
    uint8_t v;
    uint16_t pos;
};
static_assert(sizeof(AutoPointView) == 4);
constexpr int kAutoViewLines = 8, kAutoViewPoints = 48;
constexpr int kSmpWaveCols = 304, kSmpViewCues = 64;   // SAMPLE EDIT's waveform columns (4 px each at 1216) and cues   // core/songauto.hpp kAutoLanes, kAutoPoints (engine static_asserts)

struct XyTargetView {
    uint8_t on, track, param, mode, curve;
    float high;
    char label[24];
};

struct EngineView {
    uint32_t version;
    uint32_t seq_publish;      // increments per publish
    uint64_t frame;            // engine frame counter (44.1 kHz)
    float bpm;
    uint8_t playing, recording, metronome, fill;
    uint8_t repeat;            // 0, 8, 16, 32
    uint8_t xy_on;
    uint8_t pattern, queued_pattern;     // queued = 255 when none
    uint32_t pattern_used_mask;          // bit n: pattern n has content
    uint32_t bar, beat, sixteenth;       // position, from 0
    float bar_phase;           // 0..1 within the current pattern length of the longest track
    float crossfader;          // 0..1
    float xy_x, xy_y;
    uint8_t track_count;       // 8, 16, ... kMaxTracks
    uint8_t selected_track;
    uint8_t undo_depth, redo_depth;
    TrackView tracks[kMaxTracks];
    ParamView params[kTrackParams];      // the selected track, all 4 banks
    ParamView master[8];
    float master_meter[2];
    float scope[256];          // last master output, mono, for the scope
    float cpu_load;            // audio thread render time / block time, 0..1+
    uint32_t xruns;
    char toast[48];            // short notice ("Saved to slot 3"), empty when none
    uint32_t toast_seq;
    // --- appended by the UI agent (kViewVersion 2): detail of the selected track for the STEP page
    // lock lanes and the scene A/B marks on the Q-Link rings. Leave detail_flags 0 until filled;
    // the UI then hides what it cannot show. ---
    uint32_t detail_flags;                     // bit 0: scene_value valid, bit 1: step_* / lock_* valid
    float scene_value[kScenes][kTrackParams];  // selected track: value stored in scene A / B, 0..1;
                                               // < 0 when the scene does not set that parameter
    uint8_t step_note[kMaxSteps];              // selected track, current pattern: MIDI note per step
    uint8_t step_prob[kMaxSteps];              // probability 0..100
    int8_t lock_param[kMaxSteps][kMaxLocks];   // param id per lock slot, -1 = empty
    float lock_value[kMaxSteps][kMaxLocks];    // locked value 0..1
    // --- appended by the workflow agent (kViewVersion 4): the mixer's other pages, quantized
    // mutes, tap tempo, count-in, scenes. ---
    float pan[kMaxTracks];                     // stored pan 0..1, 0.5 = centre
    float send[2][kMaxTracks];                 // stored send A (delay) and B (reverb) 0..1
    uint64_t pending_mute;                     // bit t: track t's mute flips at the next grid line
    uint64_t pending_solo;                     // bit t: track t's solo flips at the next grid line
    uint8_t mute_quantize;                     // 0 off, 1 beat, 2 bar (project setting)
    uint8_t count_in;                          // setting: bars of count-in, 0 off
    uint8_t count_in_left;                     // beats left of a running count-in, 0 when none
    uint8_t tap_count;                         // taps in the current series (0 after the 2 s reset)
    uint8_t scene_used;                        // bit s: scene s stores anything
    uint8_t pad5_[3];
    uint8_t machine_heard[kMaxTracks];         // the machine heard after the scene morph (switches at
                                               // 50 % when a scene stores another machine)
    // --- appended by the UI agent (kViewVersion 5): pattern identity, the switch point, the click.
    char pattern_name[kPatterns][kPatternNameLen];   // "GROOVE"; default "A1".."B8"
    uint8_t pattern_colour[kPatterns];         // palette index 0..15
    uint8_t cycle_len;                         // steps of the current pattern cycle (the longest track)
    uint8_t click_sound;                       // 0 high, 1 low
    uint8_t pad7_[2];
    float switch_steps;                        // steps (fractional) until the cycle wraps, where a
                                               // queued pattern switches; valid while playing
    uint64_t switch_frame;                     // engine frame of that wrap at the current tempo
    float click_level;                         // 0..1 (gain 2 v^2)
    uint32_t pad8_;
    // --- appended by the engine agent (kViewVersion 6): performance depth. Selected track, current
    // pattern, like step_note (valid with detail_flags bit 2, kDetailTrig). ---
    uint8_t step_cond[kMaxSteps];              // trig condition 0..kTrigConds-1 (trig_cond_name)
    int8_t step_micro[kMaxSteps];              // micro-timing -23..+23 ticks of 24
    uint8_t step_retrig[kMaxSteps];            // retrig hits 0..16 (0, 1: none)
    uint8_t step_retrig_rate[kMaxSteps];       // 0..kRetrigRates-1 (retrig_rate_name)
    uint8_t step_retrig_ramp[kMaxSteps];       // 0 flat, 1 up, 2 down
    uint8_t step_length[kMaxSteps];            // length index (core/params.hpp length_steps)
    uint8_t step_flags[kMaxSteps];             // bit 1 slide, bit 2 accent (as the project's Step)
    uint32_t cond_mask[kMaxTracks];            // every track: bit n = step n has a condition
    uint32_t retrig_mask[kMaxTracks];          // bit n = step n retrigs
    uint32_t micro_mask[kMaxTracks];           // bit n = step n is off the grid
    uint16_t loop_count[kMaxTracks];           // cycles of each track since its pattern started
                                               // (what A:B counts: loop 0 is the FIRST)
    // ARP. arp_mask: every track; the rest: the selected track.
    uint64_t arp_mask;                         // bit t: track t's arp is on
    uint8_t arp_on, arp_mode, arp_rate, arp_octaves;   // kArpModes / kArpRates names below
    uint8_t arp_gate;                          // 5..100 % of the rate
    uint8_t arp_latch;
    uint8_t arp_held_count;                    // notes in arp_notes
    uint8_t arp_index;                         // index into the played sequence, 255 idle
    uint8_t arp_notes[16];                     // held (or latched) notes, in the order played
    uint8_t arp_last_note;                     // last note the arp played, 255 none
    // The chain (NAVIGATE): a song of pattern slots.
    uint8_t chain_on;                          // chain playback: each pattern end plays the next slot
    uint8_t chain_len;                         // slots used 0..kChainLen
    uint8_t chain_pos;                         // slot playing, 255 none (chain empty or off and
                                               // the pattern not jumped to from the chain)
    uint8_t chain_next;                        // slot that plays after the current pattern, 255 none
    uint8_t chain[kChainLen];                  // pattern per slot
    uint8_t chain_end;                         // after the last slot: kChainEnd* 0 LOOP, 1 LAST, 2 STOP
                                               // (was padding: an older engine leaves 0, LOOP)
    uint8_t pad9_;
    // --- appended by the projects agent (kViewVersion 7): named projects (02 §8). The list is a
    // small fixed array here rather than a separate seqlock region: ~2.5 KiB on an ~11 KiB view,
    // and the surface thread (MENU on the OLEDs) and kern-ui then read one consistent snapshot
    // with no new shared-memory contract. The storage thread builds the list; the audio thread
    // copies it in at publish time.
    char project_name[kProjectNameLen];        // current project, "" = untitled
    uint8_t project_dirty;                     // edits since the last save (or load)
    uint8_t project_busy;                      // storage working: 0 idle, 1 saving, 2 loading,
                                               // 3 list work (duplicate, delete, scan)
    uint8_t recovery;                          // 1: the last session ended without a clean exit and
                                               // an autosave is newer than the project's file
    uint8_t proj_count;                        // entries valid in proj[]
    uint16_t proj_total;                       // projects on the card (> proj_count: the oldest
                                               // are not listed)
    uint8_t proj_current;                      // index of the current project in proj[], 255 none
    uint8_t pad11_;
    uint32_t proj_gen;                         // list generation (commands quote it)
    uint32_t recovery_time;                    // unix seconds of the autosave on offer
    uint32_t project_saved_time;               // unix seconds of the current project's last save, 0 none
    ProjectEntry proj[kProjectListMax];        // newest first
    // --- appended by the recording agent (kViewVersion 8): live recording (03 §3, 08 §4). ---
    uint8_t rec_mode;                          // 0 off, 1 REC (replace, then overdub), 2 OVERDUB;
                                               // also set while armed and stopped (== recording)
    uint8_t rec_quantize;                      // setting: 0 off (micro-timing kept), 1 1/16, 2 1/32
    uint8_t rec_track;                         // where keys, motion and erase record: the Record To
                                               // track (v10; before v10 always the selected track).
                                               // Valid whether recording or not
    uint8_t rec_replace_left;                  // REC: steps of the replace cycle still to clear on
                                               // rec_track; 0 = overdubbing
    uint32_t rec_motion;                       // bit p: param p of rec_track is motion-recording
                                               // (Q-Link touched or moving); its value is params[p]
    uint32_t rec_motion_erase;                 // bit p: param p's locks are erased as the playhead passes
    uint32_t rec_written;                      // rec_track, current pattern: bit n = step n written
                                               // (note, lock or erase) in this pass
    uint16_t rec_pass_notes;                   // notes written in this pass (0 when a pass starts)
    uint8_t rec_last_step;                     // the step last written, 255 none
    uint8_t rec_erase_count;                   // notes held to erase (DELETE + key): rec_erase_notes
    uint8_t rec_erase_notes[8];                // 255 = every note
    uint32_t rec_seq;                          // increments on every write (a flash per recorded step)
    // --- appended by CONTROL-MAP (kViewVersion 9): launch quantization (08 §4), STOP ALL.
    // mute_quantize above stays published, derived from launch_quantize (none -> 0, 1/4 .. 1/16 ->
    // 1 beat, bars -> 2 bar), until every reader has moved.
    uint8_t launch_quantize;                   // 0..7, kLaunchQuantizeSteps / launch_quantize_name
    uint8_t stop_all_pending;                  // STOP ALL waits for the next launch-quantize line
    uint8_t all_stopped;                       // every track silent after STOP ALL (transport runs)
    uint8_t pad14_;
    float launch_steps;                        // steps (fractional) to the next launch-quantize line
                                               // (where a queued pattern or STOP ALL lands); valid
                                               // while playing
    // --- appended by the recording agent (kViewVersion 10): Record To and record length. ---
    uint8_t rec_to;                            // setting: 0 follow the selected track, else track + 1
                                               // (rec_track above is the track it resolves to)
    uint8_t rec_length;                        // setting: bars per pass, 0 off, 1, 2, 4, 8
    uint8_t rec_length_left;                   // recording with a length: whole steps the pass still
                                               // records after the one playing; the pass ends at
                                               // the grid line after them. 0 otherwise
    uint8_t pad15_;
    // --- appended by PERF (kViewVersion 11): the master page's second Q-Link bank, scene recall.
    ParamView master2[8];                      // KNOBS on MASTER, bank 2: [0] WARMTH (the master
                                               // saturation, WRM); name "" = an unused knob
    uint8_t scene_pending;                     // 255 none, else the scene (0 A, 1 B) the crossfader
                                               // snaps to at the next launch-quantize line
    uint8_t pad16_[3];
    // --- appended by the MVP thread (kViewVersion 12): crossfader pickup (11 §4 item 3, D3) ---
    float fader_pos;                           // the physical crossfader, 0..1; -1 not moved yet
    uint8_t fader_held_off;                    // 1: the fader is away from the morph after a snap and
                                               // does nothing until it reaches or crosses `crossfader`
    uint8_t pad18_[3];
    // --- appended by the MVP thread (kViewVersion 13): the live set flow's decisions (11 §5) ---
    // D4: SHIFT + touch a Q-Link returns the parameter to the project as last saved or loaded.
    float saved_value[kTrackParams];           // selected track: the value SHIFT + touch sets for each
                                               // param (in the slot the knob edits: a scene's or the
                                               // track's), 0..1: the ring's "saved" mark
    uint32_t saved_default;                    // bit p: saved_value[p] is only the machine's default
                                               // (the machine changed since the save, a track added
                                               // after it, or STEPS, which keeps its value)
    float saved_master[8];                     // master[i] as saved
    float saved_master2[8];                    // master2[i] as saved; -1 for an unused knob
    float saved_bpm;                           // the tempo as saved (SHIFT + touch the tempo knob)
    uint32_t restore_seq;                      // increments on every restore (SHIFT + touch): the
                                               // OLED / ring "SAVED" flash
    uint8_t restore_kind;                      // what the last restore set: 1 track param, 2 master,
                                               // 3 master2, 4 tempo
    uint8_t restore_track;                     // kind 1: the track
    uint8_t restore_param;                     // kind 1: param id; 2, 3: the master knob
    uint8_t pad19_;
    // D1: a project load while playing waits for the launch line (SHIFT + push: now); UNDO right
    // after a load swaps the previous project back.
    uint8_t proj_queued;                       // 0 none; 1 being read for the line (bar estimated);
                                               // 2 read, lands at proj_queued_bar; 3 fading out to the
                                               // line (lands within ~25 ms)
    uint8_t proj_queued_back;                  // 1: the waiting change is UNDO's swap back to
                                               // proj_queued_name (UNDO again cancels it)
    uint8_t proj_undo_back;                    // 1: UNDO now brings back proj_back_name (a project was
                                               // switched to and nothing UNDO takes back, no save
                                               // and no autosave happened since)
    uint8_t pad20_;
    char proj_queued_name[kProjectNameLen];    // the project that comes; "" none (or untitled)
    float proj_queued_bpm;                     // the tempo it brings; 0 unknown
    uint32_t proj_queued_bar;                  // the bar it lands on, from 0 like `bar`: it starts its
                                               // pattern (or chain) from the top on that bar's first
                                               // step. Valid with proj_queued != 0
    float proj_queued_steps;                   // steps (fractional) until it lands; valid in states 2
                                               // and 3 while playing, else 0
    char proj_back_name[kProjectNameLen];      // what UNDO would bring back (with proj_undo_back)
    // D7: after an engine crash kern-launch restarts the engine once (launch/kern-launch.sh); it
    // reopens the newest autosave by itself and keeps the tempo, pattern and launch quantization.
    uint8_t engine_restarted;                  // 1: this engine is a restart after a crash in this
                                               // session; cleared by PLAY (or SHIFT + PLAY)
    uint8_t restart_autosave;                  // 1: it reopened the newest autosave (unsaved edits back)
    uint8_t restart_was_playing;               // 1: the engine that crashed was playing (PLAY resumes)
    uint8_t pad21_;
    // --- appended by the STRATA port (kViewVersion 14): performance mixer, kill EQ, looper
    // (engine/perfmix.hpp; names: core/perffx.hpp perf_fx_name / perf_fx_short) ---
    uint8_t perf_fx;                           // the effect heard now (PerfFx), 0 none
    uint8_t perf_amount;                       // its amount now, 0..127 (a glide moves it)
    uint8_t perf_target_fx;                    // where a glide is going (= perf_fx when none runs)
    uint8_t perf_target_amount;
    uint8_t perf_glide;                        // FX GLIDE: 0 OFF, 1 1/16, 2 1 BEAT, 3 1 BAR
    uint8_t kills;                             // kill EQ switches: bit 0 LOW, 1 MID, 2 HIGH
    uint8_t looper_state;                      // 0 idle, 1 armed (waits for the bar), 2 recording, 3 playing
    uint8_t looper_bars;                       // the take's or loop's bars, 0 none
    uint8_t looper_mix;                        // 0 live .. 127 only the loop
    uint8_t tape_stopping;                     // 1: the tape stop is held or fading back
    uint8_t pad22_[2];
    float looper_pos;                          // 0..1 through the loop while it plays
    int8_t energy;                             // ENERGY, -64 .. +64, 0 rest (Cmd::Energy)
    int8_t transpose;                          // TRANSPOSE, -12 .. +12 semitones (Cmd::Transpose)
    uint8_t pad23_[2];
    // --- appended by the STRATA port (kViewVersion 16): 8 stored scenes and the PERFORM bank's
    // macros (core/macros.hpp, engine/perform_bank.cpp). scene_value / scene_used above stay per
    // side: the scenes now at A and B ---
    uint8_t scene_ab[kScenes];                 // the stored scene (0..7) at A and at B
    uint8_t scene_slots_used;                  // bit s: stored scene s stores anything
    int8_t scene_pick_side;                    // a ScenePick waiting for the launch line: side, -1 none
    int8_t scene_pick_slot;                    // and the scene it brings
    int8_t macro_learn;                        // the macro learning its targets, -1 none
    uint8_t macro_learn_count;                 // parameters turned so far (0..4)
    uint8_t pad24_;
    float macro_pos[kMacros];                  // each macro's knob, 0..1
    uint8_t macro_count[kMacros];              // its usable targets, 0..4
    uint8_t macro_track[kMacros][kMacroTargets];   // per target: a track, 0xFE MASTER bank 1, 0xFD
                                                   // MASTER bank 2, 0xFF none
    uint8_t macro_param[kMacros][kMacroTargets];   // and its parameter id
    // --- appended by the STRATA port (kViewVersion 17): note repeat, the fuller beat repeat ---
    uint8_t roll_rate;                         // note repeat rate: machines/repeat.hpp RepeatLength
    uint8_t repeat_pitch;                      // the beat repeat is pitched down (EngineView.repeat
                                               // is now a bar division: 4 6 8 12 16 24 32 48)
    uint8_t pad26_[2];
    uint32_t rolling_lo, rolling_hi;           // bit t: track t's note repeat is rolling (0-31, 32-63)
    // --- appended by the preset thread (kViewVersion 18): the selected track's presets (13 §5-6).
    // The list is the selected track's machine's (the storage thread reads the card when that
    // machine changes); PresetLoad, PresetRename and PresetDelete quote preset_gen. ---
    uint8_t preset_machine;                    // MachineId of the list; 255 while it is being read
    uint8_t preset_track;                      // the track the fields below describe (selected)
    uint8_t preset_browsing;                   // 1: the browser is open on preset_track (CANCEL
                                               // brings back its sound as it was)
    uint8_t preset_modified;                   // the track no longer sounds as preset_current
    int16_t preset_current;                    // the track's preset in the list, -1 none (a fresh
                                               // track, or a name the list lacks)
    uint16_t preset_count;                     // entries in preset[]
    uint16_t preset_factory;                   // preset[0, factory) factory, the rest user presets
    uint8_t preset_ncat;                       // categories in preset_cat
    uint8_t preset_busy;                       // a save, rename or delete is on the card
    uint32_t preset_gen;                       // the list's generation
    uint32_t preset_seq;                       // +1 on every preset load (an overlay, an OLED flash)
    char preset_name[kPresetNameLen];          // the track's preset name, "" none
    uint8_t pad27_[2];
    char preset_cat[kPresetCategoriesMax][kPresetCatLen];
    PresetEntry preset[kPresetListMax];
    // v19 (the STRATA port, ST6): JAM REC (engine/jamrec.hpp).
    uint8_t jam_state;                         // 0 off, 1 recording, 2 saving (closing the file)
    uint8_t pad28_;
    uint16_t jam_number;                       // Jams/jam-NNN.wav being written, or the last one; 0 none
    uint32_t jam_seconds;                      // the running jam's length, or the last one's
    uint32_t jam_dropped;                      // frames lost because the card fell behind: 0 when healthy
    // v20 (the STRATA port, ST7): MIDI clock (engine/midiclock.cpp).
    uint8_t clock_mode;                        // kClockInternal .. kClockFollowSend (commands.hpp)
    uint8_t clock_in;                          // 1: a MIDI clock is arriving (the last within 0.5 s)
    uint8_t pad29_[2];
    // v21 (the STRATA port, the screen's asks): what a macro learn has caught so far (the first
    // macro_learn_count entries; track as macro_track: 0xFE MASTER bank 1, 0xFD bank 2), and how
    // far a performance effect's glide has come (0..1; 1 when none is under way). looper_pos also
    // runs 0..1 through a take while it records (looper_state 2).
    uint8_t learn_track[kMacroTargets];
    uint8_t learn_param[kMacroTargets];
    float perf_glide_pos;
    // v22 (the preset thread, LV27): the browser's cursor. While the transport runs and the browsed
    // track is audible the jog moves only the cursor, so scrolling is not heard; jog push, LOAD and
    // - / + load at once. Elsewhere the jog loads where it lands and the cursor is the loaded entry.
    int16_t preset_cursor;                     // the entry the browser points at, -1 none
    uint8_t preset_quiet;                      // 1: the jog moves the cursor only (push loads)
    uint8_t pad30_;
    // v23 (SQ3, SQ4): 64 steps a track, 128 patterns, each track's speed and play mode. The fields
    // above sized kMaxSteps or kPatterns (TrackView.trig_mask .. velocity, step_note .. lock_value,
    // pattern_name, pattern_colour, step_cond .. step_flags, cond_mask .. micro_mask, rec_written,
    // pattern_used_mask) keep steps 1-32 and patterns A1-B8 for older readers; these hold the
    // whole range, with the same meanings. pattern, queued_pattern, chain[], chain slots and
    // TrackView.length / playing_step above already carry patterns 0-127 and steps 0-63.
    uint8_t step_count;                        // kTrackSteps: steps a track pattern holds (64)
    uint8_t pattern_count;                     // kPatternSlots: patterns a project holds (128 =
                                               // 8 banks of 16, named A1-B8 .. O1-P8)
    uint16_t cycle_steps;                      // the current pattern's cycle in sixteenths, its longest
                                               // track in time (up to kTrackSteps x 4 = 256 at 1/4X);
                                               // cycle_len above stops at 255
    uint8_t track_speed[kMaxTracks];           // current pattern: kSpeed* (speed_name below:
                                               // 0 1X, 1 2X, 2 1/2X, 3 1/4X; a step lasts 1, 1/2, 2, 4
                                               // sixteenths)
    uint8_t track_mode[kMaxTracks];            // current pattern: 0 FWD, 1 REV, 2 PING, 3 RND (play_mode_name)
    uint64_t pattern_used[2];                  // bit p of [p / 64]: pattern p has content
    uint32_t pool_free;                        // step pages (16 steps each) still free in the project;
                                               // 0: new steps are refused (a toast says so)
    uint32_t pad31_;
    char pattern_names[kPatternSlots][kPatternNameLen];
    uint8_t pattern_colours[kPatternSlots];
    uint64_t trig_mask64[kMaxTracks];          // every track, current pattern: bit n = step n has a trig
    uint64_t lock_mask64[kMaxTracks];          // bit n = step n has at least one lock
    uint64_t prob_mask64[kMaxTracks];          // bit n = step n has probability < 100%
    uint64_t cond_mask64[kMaxTracks];          // bit n = step n has a condition
    uint64_t retrig_mask64[kMaxTracks];        // bit n = step n retrigs
    uint64_t micro_mask64[kMaxTracks];         // bit n = step n is off the grid
    uint8_t velocity64[kMaxTracks][kTrackSteps];
    // The selected track, current pattern (valid with detail_flags, as the fields they extend).
    uint8_t step_note64[kTrackSteps];
    uint8_t step_prob64[kTrackSteps];
    uint8_t step_cond64[kTrackSteps];
    int8_t step_micro64[kTrackSteps];
    uint8_t step_retrig64[kTrackSteps];
    uint8_t step_retrig_rate64[kTrackSteps];
    uint8_t step_retrig_ramp64[kTrackSteps];
    uint8_t step_length64[kTrackSteps];
    uint8_t step_flags64[kTrackSteps];
    int8_t lock_param64[kTrackSteps][kMaxLocks];
    float lock_value64[kTrackSteps][kMaxLocks];
    uint64_t rec_written64;                    // as rec_written, steps 1-64
    // v24 (MVP thread, LV26): CLICK OUT. click_out is the setting (kClickOutMain ..); click_out_main
    // is 1 when this device has no outputs 3/4 (the desktop), so the click plays as MAIN anyway.
    uint8_t click_out;
    uint8_t click_out_main;
    uint8_t pad32_[2];
    // v25 (SAMPLER, 15 SP6): the sample folder being browsed (Cmd::SampleBrowse / SampleAssign quote
    // sample_gen), and the selected track's zones.
    uint8_t xp_filter, xp_scanning, xpm_kind, xpm_preview, xpm_note, xpm_swap, xpm_loading, xpm_drum;
    uint16_t xp_page;
    uint32_t xp_total;
    char sample_query[24], sample_pack[96];
    uint32_t sample_pack_index, sample_pack_count, xp_slots;
    char xp_slot_names[32][32];
    uint8_t xpm_shape[10], xp_pending;
    uint8_t xp_perf[10], xp_cached, xp_progress;
    int16_t xp_estimate_entry;
    uint64_t xp_estimate_bytes, xp_free_bytes;
    uint8_t xpm_notes[128];
    int8_t xpm_mix[6];
    float xpm_trim;
    char sample_dir[kSampleDirLen];            // below Samples/, "" the top
    uint32_t sample_gen;                       // the list's generation; 0 not read yet
    uint16_t sample_count;                     // entries in sample[]
    uint8_t sample_more;                       // the folder holds more than kSampleListMax
    uint8_t sample_busy;                       // an assign is loading files
    SampleEntry sample[kSampleListMax];
    uint8_t sample_track;                      // the track the zone fields describe (selected)
    uint8_t sample_nzones;                     // its zones (0 on a track that is no SAMPLER)
    uint8_t sample_cues_found;                 // zone 1's slices are onsets found in the audio
    uint8_t pad33_;
    uint16_t sample_slices;                    // zone 1's slices at the track's SLICES (SLICE mode)
    uint16_t pad34_;
    char sample_zone_name[kSampleViewZones][kSampleEntryLen];   // each zone's file name
    uint8_t sample_zone_root[kSampleViewZones];   // 255: the file's own root
    uint8_t sample_zone_key_lo[kSampleViewZones];
    uint8_t sample_zone_key_hi[kSampleViewZones];
    uint8_t sample_zone_vel_lo[kSampleViewZones];
    uint8_t sample_zone_vel_hi[kSampleViewZones];
    uint8_t sample_zone_loaded[kSampleViewZones]; // 0: missing on the card (silent)
    // v26 (the set list, LV23): the set list (core/setlist.hpp; KERN-DATA/setlist.txt). NEXT (SHIFT +
    // MENU, Cmd::SetListNext) queues setlist_next at the launch line through the project change of
    // D1, so the waiting change itself is proj_queued .. proj_queued_steps above, with
    // proj_queued_setlist = 1. The engine reads setlist_next ahead (the preload) while the song
    // plays; when it is ready NEXT waits for the line without a card read.
    uint8_t setlist_count;                     // entries in setlist_name, 0 = no set list
    uint8_t setlist_pos;                       // the entry the open project is, 255: not in the set
    uint8_t setlist_at;                        // the set's position (the last entry that opened;
                                               // NEXT goes on from here), 255: none yet
    uint8_t setlist_next;                      // the entry NEXT queues: the first entry after
                                               // setlist_at that is not missing; 255: the end
    uint8_t setlist_preload;                   // setlist_next read ahead: 0 none, 1 reading, 2 ready
                                               // (NEXT is instant), 3 failed (NEXT reads it first)
    uint8_t setlist_preload_entry;             // the entry setlist_preload is about, 255 none
    uint8_t proj_queued_setlist;               // 1: the waiting change (proj_queued) came from the
                                               // set list (NEXT or a set entry)
    uint8_t pad35_;
    uint32_t setlist_gen;                      // +1 whenever the storage thread republishes the list
    uint64_t setlist_missing;                  // bit i: entry i names no folder in Projects/
                                               // (shown, skipped by NEXT)
    char setlist_name[kSetListMax][kProjectNameLen];   // in playing order
    // v27 (MVP thread, the live review's rows). LV28: the session setting "start in CLIP"
    // (Cmd::StartInClip, session.cfg start_clip=): the surface opens in CLIP when it is 1.
    uint8_t start_clip;
    // LV30: RESET PERFORM (Cmd::PerformReset). pending: it waits for the launch line;
    // seq: counts the resets done (the surface drops its latches when it moves).
    uint8_t perf_reset_pending;
    uint8_t pad39_[2];
    uint32_t perf_reset_seq;
    // LV31: the note a pad plays each track with in NOTE's drum layout: what a new trig on the
    // track plays (its NOTE parameter plus its TRANSPOSE parameter, as heard at the crossfader;
    // the live TRANSPOSE comes on top in the engine, as for keys). Recorded, it is stored as the
    // track's NOTE, as a key would be.
    uint8_t pad_note[kMaxTracks];
    // v28 (MVP thread, LV29): TEMPO GLIDE, the setting (kTempoGlideOff ..), and 1 while a queued
    // project's glide moves the tempo (bpm is then the glided tempo, not the project's).
    uint8_t tempo_glide;
    uint8_t tempo_gliding;
    // v29 (MVP thread, SQ11): the playing pattern's swing grid (kSwingGrid16 / 8; its amount is
    // master[kMSwing], which shows the playing pattern's) and each track's share of it, 0..100 %.
    uint8_t swing_grid;
    uint8_t pad37_[3];
    uint8_t track_swing[kMaxTracks];
    // v30 (LV34, performance capture; core/motion.hpp): the current pattern's motion lanes (bit =
    // kLane*: 0-7 macros, 8-13 MASTER FILTER..REV TONE, 14-17 WARMTH LOW MID HIGH, 18-19 PERF FX),
    // the lanes being recorded now (the red REC tag on a MASTER / PERFORM knob), the lanes heard
    // over their knob now, and the record page's MOTION RES (0 1/16, 1 1/32, 2 1/64).
    uint32_t motion_lanes;
    uint32_t rec_lanes;
    uint32_t lanes_heard;
    uint8_t motion_res;
    uint8_t pad38_[3];
    float lane_value[20];                      // kMotionLanes: the heard value 0..1 where lanes_heard
    // v31 (SAMPLER audition, 15 SP6): Cmd::SampleAudition's file.
    uint8_t sample_audition;                   // 0 off, 1 loading, 2 sounding
    uint8_t pad40_;
    int16_t sample_audition_entry;             // its entry in sample[] (of sample_gen); -1 none
    // v32 (MUTATE and GEN, docs/concept/20-mutate-gen.md; core/vary.hpp): the candidate that
    // plays until KEEP or REVERT, and the live settings (not saved).
    uint8_t vary_kind;                         // 0 none, 1 a MUTATE candidate plays, 2 a GEN one
    uint8_t vary_pattern;                      // the pattern the candidate is in
    uint8_t mutate_amount;                     // MUTATE AMOUNT, 0..100 %
    uint8_t gen_density;                       // GEN DENSITY, 0..100 %
    uint8_t evolve;                            // EVOLVE, 0..kEvolveChoices-1 (OFF, ORBIT 1-8, DRIFT 1-8)
    uint8_t vary_role;                         // the selected track's role (core/vary.hpp VaryRole):
                                               // what GEN writes there (KICK .. CHORDS)
    uint8_t pad41_[2];
    uint32_t vary_seq;                         // +1 per draw (a press, an EVOLVE step)
    uint32_t pad42_;
    uint64_t vary_tracks;                      // bit t: track t holds the candidate
    // v33 (the machine browser, 14 §7 MR6): the card's FAV and RECENT (KERN-DATA/Favourites.txt),
    // and machines whose pool has no free instance now (a pick would leave the track silent: the
    // browser shows them dark). Bit m: MachineId m.
    uint8_t machine_recent[16];                // core/favourites.hpp kRecentMax, newest first; 255 past the last
    uint64_t machine_fav;                      // starred machines
    uint64_t machine_fav_presets;              // machines with a starred preset
    uint64_t machine_full;                     // pool full (POLYWERK's 4, SUBWERK's 8 in use)
    // v34 (SQ10 / SQ7, docs/concept/21-kits-and-sections.md; core/song.hpp): the kit each pattern
    // bank A..P plays, the kit heard, the kits some bank plays; each chain slot's song section and
    // how many more times the playing slot's pattern plays before the chain moves on.
    uint8_t kit_live;                          // 0..15 (kit 1..16)
    uint8_t chain_rep_left;
    uint16_t kits_used;                        // bit k: kit k is live or a bank plays it
    uint8_t bank_kit[kKitBanks];
    uint8_t pad44_[4];
    Section section[kChainLen];
    // v35 (RESAMPLE, BACKLOG SM2, docs/concept/22-resample.md): the take and its settings.
    uint8_t rs_state;                          // 0 off, 1 armed (waits for the bar, PLAY or the
                                               // level), 2 recording, 3 saving (to the card, then
                                               // into the track)
    uint8_t rs_source;                         // kResampleMaster, kResampleInput, kResampleTrack0 + t
    uint8_t rs_length;                         // index into kResampleBars (0 FREE)
    uint8_t rs_start;                          // kResampleBar, kResampleNow, kResampleLevelStart
    uint8_t rs_track;                          // the take's track (armed .. saving), else the last one's
    uint8_t rs_input;                          // 1: the device has an audio input (INPUT can be taken)
    uint16_t rs_number;                        // Samples/Resample/rs-NNN being written, or the last; 0 none
    uint32_t rs_frames;                        // the take's length so far, or the last one's
    uint32_t rs_dropped;                       // frames lost because the card fell behind: 0 when healthy
    float rs_bars_done;                        // a take on the bar grid: bars recorded (for a progress bar)
    float rs_in_peak;                          // the input's peak since the last view, both sides
    // v36 (SETTINGS, docs/concept/23-settings.md; core/settings.hpp): the rig's settings that had no
    // field (the others are clock_mode, click_out, start_clip, tempo_glide), as stored in
    // session.cfg, and for the next-start rows what this start opened with (255 unknown: an engine
    // alone, tests).
    uint8_t set_input;                         // settings kInput: 0 OFF, 1 ON
    uint8_t set_buffer;                        // kBuffer: settings::buffer_* index
    uint8_t set_brightness;                    // kBrightness: 0..9 = 10..100 %
    uint8_t set_theme;                         // kTheme: 0 PANEL, 1 GRAPHITE
    uint8_t run_input;                         // INPUT as opened (0 / 1; KERN_AUDIO_INPUT may differ)
    uint8_t run_buffer;                        // BUFFER as opened: its index, 254 another period
    uint8_t pad46_[2];
    SysInfo sys;
    // v37 (2026-12-13): each performance effect's DEPTH and TIME (Cmd::PerfShape, core/perffx.hpp),
    // index slot - 1. DEPTH 0..127 (127 all of it); TIME a PerfTime (0 AUTO: FX GLIDE; the tape
    // stop's is its stop length, AUTO 2 beats).
    uint8_t perf_depth[16];
    uint8_t perf_time[16];
    // v39 (performing a song, workflow review WM3-WM5; Cmd::Song): what the hand holds against
    // the song's sections, HOLD, NEXT and BACK TO SONG waiting, ARR REC.
    uint8_t hand_set;                          // kSec* fields the hand holds (kSecMutes: some
                                               // track's mute, hand_mutes says which)
    uint8_t song_flags;                        // kSongFlag*
    uint8_t arr_slots;                         // ARR REC taking: slots written so far
    uint8_t auto_mask[3];                      // SQ14: bit per target (motion lane 0..17) with a song line
    uint8_t pad47_[2];
    uint64_t hand_mutes;                       // bit t: track t's mute is the hand's
    // v41 (workflow review WM15): the master's gain reduction, what CLP and the soft limiter take off
    // its peaks: a meter in dB (instant up, 12 dB a second down; the highest since the last view),
    // and the warning: 1 once it stayed above 6 dB through 8 bars of play, until it is under 3 dB
    // for two bars (Engine::gain_reduction).
    float master_gr;
    uint8_t master_gr_warn;
    uint8_t pad50_[3];
    // v42 (workflow review WM12): the project templates, KERN-DATA/Templates/<name>/project.kern,
    // by name; Cmd::ProjectNew a = 2, b = the index here (list generation proj_gen in step).
    uint8_t tmpl_count;
    uint8_t set_resume;   // kResume (LV32), in the padding: 0 OFF, 1 NEXT BAR (zero in an older view)
    // v64
    uint8_t set_render;   // kRender (AU6), in the padding: 0 1 CORE, 1 AUTO, 2 2 CORES, 3 3 CORES (zero in an older view)
    uint8_t run_render;   // what this start runs with: the same values (0 in an older view)
    uint8_t set_audition; // kAudition (SN14b), in the padding: 0 OFF, 1 ON (read as ON below view 66)
    uint8_t set_keep_ins; // kKeepIns (FX7b), in the padding: 0 OFF, 1 ON (OFF below view 68)
    uint8_t pad51_[2];
    char tmpl_name[kTemplatesMax][kProjectNameLen];
    // v43 (PADS, BACKLOG WM9; core/settings.hpp kPadCurve): the pad velocity curve, as stored in
    // session.cfg; the control map plays every strike through it (settings::pad_curve).
    int8_t set_pad_curve;                      // -2 SOFT+, -1 SOFT, 0 LINEAR, 1 HARD, 2 HARD+ (the
                                               // row's index - settings kPadCurveDefault: a zeroed
                                               // view is LINEAR)
    uint8_t set_pad_floor;                     // index into settings kPadFloorVel (0: MIN VEL 1)
    // MIDI in (SM14, SM22; core/midi_in.hpp), in the padding: the rows' indices as stored (a
    // view from before them reads 0: MIDI IN OFF, MIDI THRU OFF).
    uint8_t set_midi_in;                       // kMidiIn: 0 OFF, 1 SELECTED, 2 MULTI
    uint8_t set_midi_thru;                     // kMidiThru: 0 OFF, 1 DIN>USB, 2 USB>DIN, 3 BOTH
    // MIDI CH and MIDI learn (SM20, MI8), in the padding left: the channel row's index as stored (0
    // ALL, 1-16); learn_state 0 off, 1 on and waiting for a knob, 2 a knob picked and waiting for a
    // controller (core/midi_learn.hpp kState*; not kept, off at every start); learn_maps the
    // controllers mapped; learn_pick the picked knob's midi_learn::Kind (0 none).
    uint8_t set_midi_chan;
    uint8_t learn_state;
    uint8_t learn_maps;
    uint8_t learn_pick;
    // v44 (WM1): the project key (core/scales.hpp, Cmd::KeySet) and TRANSPOSE's mode.
    uint8_t key_root;        // 0..11, C..B
    uint8_t key_scale;       // kScales index
    uint8_t key_follow;   // core/scales.hpp kKeyFree / kKeyIn / kKeyClose (bits: 1 in key, 2 close voicing)
    uint8_t pad55_[5];
    // v45 (effects FX4, docs/concept/25-effects.md §5; ipc/fx_panel.hpp): the panel's eight slots
    // (the selected track's INSERT 1 / 2, RETURN A-D, MASTER FX 1 / 2), each knob as
    // fx_panel_knob lays it out: name, text, value (the byte / 127, a STOCK knob MASTER's value);
    // an unused knob has no name. The type picker's catalogue (this build's types, by number).
    ParamView fx_knob[kFxPanelSlots][8];
    uint8_t fx_type[kFxPanelSlots];            // the FxType number, 0 OFF (STOCK on RETURN A-C)
    uint8_t fx_bypass;                         // bit s: panel slot s bypassed
    uint8_t fx_refused;                        // bit s: its type's pool is spent, the slot is silent
    uint8_t fx_types;                          // types in the registry (<= kFxTypesMax)
    uint8_t pad57_[5];
    uint8_t fx_type_cat[kFxTypesMax];          // 0 DELAY .. 6 SPECIAL, kFxNoCategory for OFF
    uint8_t fx_type_where[kFxTypesMax];        // bit 0 insert, 1 return, 2 master (fx_slot.hpp)
    char fx_type_name[kFxTypesMax][kNameLen];  // "TAPE"
    uint8_t send_cd[2][kMaxTracks];            // SEND C (chorus) and SEND D, 0..127
    // v46 (the visualizer, UI24, docs/concept/26-visualizer.md): the master out's spectrum, what
    // the DAC gets. kern-engine's main thread analyses the audio thread's last 2048 samples about
    // 60 times a second (engine/spectrum.hpp); the view carries the newest analysis. Per band
    // (log-spaced, core/viz.hpp viz::band_hz) its power in dB: a full-scale sine in the band reads
    // about 0, silence kVizFloorDb.
    float viz_band[kVizBands];
    uint32_t viz_seq;                          // +1 per analysis (0: none yet, a headless engine)
    uint8_t pad59_[4];
    // v47 (group buses FX11, docs/concept/25-effects.md §10): each track's group (0 none, 1..4),
    // each group's fader byte (100 = 0 dB) with its text, the mutes (bit g), and the INSERT 1 / 2 of
    // the group the selected track is in (group_edit, 0 none), laid out as fx_knob's slots are:
    // panel slots kFxPanelGroup1 / 2 (ipc/fx_panel.hpp), read through fx_knob_at().
    uint8_t group_of[kMaxTracks];
    uint8_t group_level[kGroupBuses];
    uint8_t group_muted;
    uint8_t group_edit;
    uint8_t group_fx_type[2];
    uint8_t group_fx_bypass;                   // bit k: group INSERT k bypassed
    uint8_t group_fx_refused;                  // bit k: its type's pool is spent
    uint8_t pad60_[2];
    char group_level_text[kGroupBuses][8];     // "-6.0dB", "+2.1dB", "-inf"
    ParamView group_fx_knob[2][8];
    // v48 (clips and follow actions, docs/concept/30-clip-launch.md; Cmd::ClipLaunch, FollowSet):
    // per track, the pattern whose clip it plays (kClipOwn: the playing pattern's, kClipStopped:
    // stopped, by a follow action or a stop launch), the clip queued for the launch line
    // (kClipOwn: none), and the bars until its follow action fires (0: none; the bar in progress
    // counts). clip_follow: for the selected track, each pattern's follow byte (core/follow.hpp);
    // clip_used: which of its clips hold steps.
    uint8_t clip_pat[kMaxTracks];
    uint8_t clip_queued[kMaxTracks];
    uint8_t clip_bars_left[kMaxTracks];
    uint8_t clip_follow[kPatternSlots];
    uint64_t clip_used[2];                     // for the selected track: bit p of [p / 64], its clip in pattern p holds steps
    // v47 (the input looper, BACKLOG SM19, docs/concept/31-input-looper.md; engine/input_looper.hpp)
    uint8_t il_state;                          // 0 idle, 1 armed, 2 recording the first pass, 3 playing, 4 overdubbing
    uint8_t il_layers;                         // layers heard
    uint8_t il_max_layers;                     // what the loop's length leaves room for (0 no loop)
    uint8_t il_flags;                          // kInLoopFlag*
    uint8_t il_length;                         // LENGTH setting: index into kResampleBars (0 FREE)
    uint8_t il_monitor;                        // MONITOR setting: 0 OFF, 1 REC, 2 ALWAYS
    uint8_t il_level;                          // LEVEL setting 0..127
    uint8_t il_bars;                           // a grid loop's bars, else 0
    float il_pos;                              // 0..1 through the loop while it plays
    float il_seconds;                          // the loop's length (recording: so far), s
    uint32_t il_frames;                        // the loop's length (recording: so far), frames; 0 none
    // v50 (sample edit, SM25, docs/concept/32-sample-edit.md): the rig's operation (SampleEditOp),
    // chop mode (ChopMode) and AMOUNT step; the answer of the last one as text ("128.0 BPM",
    // "7 SLICES", "-3.0dB PEAK"), empty while none came. sample_busy is set while one runs.
    uint8_t ed_op, ed_chop, ed_amount, ed_pad_;
    char ed_text[16];
    // v51 (EXPORT, SM26, docs/concept/35-export.md; core/settings.hpp kExSource ..): the rig's export
    // choices for the session (not saved), and the worker's state (engine/export.hpp kEx*).
    uint8_t ex_source, ex_format, ex_stems, ex_midi;   // EXP SOURCE, FORMAT, STEMS, MIDI FILE: row index
    uint8_t ex_state;                          // kExIdle .. kExCancelled
    uint8_t ex_percent;                        // 0..100 while running
    uint8_t ex_err;                            // kExErr*, with ex_state kExFailed
    uint8_t ex_capped;                         // completed at duration limit: labeled partial output
    uint16_t ex_seq;                           // the last run's folder number (Export/<name>-NNN)
    uint16_t ex_files;                         // the last run's files
    uint32_t ex_seconds;                       // the last run's length, whole seconds
    // v52 (the crossfader between tracks and the cue mix, LV38 / AU9 / LV22, docs/concept/37):
    uint8_t xf_side[kMaxTracks];               // each track's side, kXfThru / kXfA / kXfB
    uint64_t cue_mask;                         // bit t: track t is on the cue
    uint8_t xf_any;                            // 1: some track is on a side (the fader crossfades them)
    uint8_t solo_cue;                          // 1: SOLO sets a track's cue (Cmd::SoloCue)
    uint8_t cue_avail;                         // 1: this device has the cue pair (4 outputs)
    uint8_t set_xf_curve;                      // XF CURVE: kXfCurveLinear .. (SETTINGS, session.cfg)
    uint8_t set_cue_out;                       // CUE OUT: 0 outputs 3/4, 1 outputs 1/2 (SETTINGS)
    uint8_t pad60e_[3];
    // v53 (MIDI timing, SM12, SM5; core/midi_timing.hpp): MIDI DELAY's index (0 AUTO) and CLOCK OFFSET
    // in ms (the row's index - 20; a zeroed view is the defaults).
    uint8_t set_midi_delay;
    int8_t set_midi_offset;
    uint8_t pad_mt_[2];
    // v56 (chords on steps, SQ16): the selected track's steps, current pattern, valid with
    // detail_flags kDetailSteps like step_note64 (the step's lowest note): the others as semitones
    // above it, ascending, 0 = none (core/project.hpp Step::chord).
    int8_t step_chord64[kTrackSteps][kViewChordMax];
    // --- v53 (sequencer extras, docs/concept/41-sequencer-extras.md) ---
    uint8_t live_rnd[kMaxTracks];   // SQ9 LIVE RND: N 1..16 a track plays at random, 0 off
    int16_t vari_tenths;            // SQ9 VARISPEED, -120..120 tenths of a semitone
    uint16_t tramp_bars_left_x10;   // LV24 TEMPO RAMP: tenths of a bar still to run, 0 none
    float tramp_target;             // the ramp's end tempo (bpm), 0 none
    uint8_t mute_state_set;         // SQ9: bit n, mute state n is stored
    uint8_t lock_on;                // SQ9a LOCK: 1 when scene 8 holds the stashed sound
    uint8_t pad61_[2];
    uint64_t mute_state_now[2];     // the mutes and solos as they are now (bit t), for the stored sets to compare
    uint8_t sel_mod[kModViewSlots][5];   // SQ6: the selected track's MOD slots: shape, mode, rate, depth (int8), dest
    uint8_t pad62_[6];
    // v58 (the screens: song automation lines SQ14a, the clip matrix CL3, the group list FX11).
    // The song lines (core/songauto.hpp): line k of kAutoLanes has target auto_target[k] - 1 (0: unused),
    // auto_n[k] points sorted by slot and position; auto_held: bit per target the hand holds (a knob moved
    // by hand while the line plays, until BACK TO SONG).
    uint8_t auto_target[kAutoViewLines];
    uint8_t auto_n[kAutoViewLines];
    AutoPointView auto_pt[kAutoViewLines][kAutoViewPoints];
    uint32_t auto_held;
    // Every track's clips (clip_used / clip_follow above are the selected track's): bit p of [p / 64] of
    // clip_used_all[t] = track t's clip in pattern p holds steps; clip_follow_all[t][p] its follow byte.
    uint64_t clip_used_all[kMaxTracks][2];
    uint8_t clip_follow_all[kMaxTracks][kPatternSlots];
    // Every group's INSERT 1 / 2 type (the group_fx_* above are the selected track's group's) and bypass bits
    // (bit 2 * g + k).
    uint8_t group_ins_type[kGroupBuses][2];
    uint8_t group_ins_bypass;
    uint8_t pad_v58_[3];
    // SAMPLE EDIT's screen (ED3, docs/concept/32-sample-edit.md): the selected track's zone 1 sample as the
    // engine reads it. smp_frames 0: none (no sample machine, not loaded). smp_wave holds the lowest and
    // highest value (-127..127, the channels mixed) of each of kSmpWaveCols columns of equal length; the
    // engine fills them a slice of the sample a publish, so smp_done columns are final (a long sample
    // draws itself in within a second or two). smp_cue: each cue (slice point) as 0..65535 of the length.
    uint32_t smp_frames;
    uint32_t smp_rate;
    uint16_t smp_done;
    uint8_t smp_ncue, smp_channels;
    int8_t smp_wave[kSmpWaveCols][2];
    uint16_t smp_cue[kSmpViewCues];
    // v60 (FX6, docs/concept/25-effects.md §4): what the project's effect slots add up to, from the
    // cost classes (core/fx_budget.hpp): tenths of a percent of the block against the 200 budget, and
    // heavy types on tracks' and groups' inserts against the pool of 4. Also the room for FX9's
    // types in kFxTypesMax.
    uint16_t fx_cost_tenths;
    uint8_t fx_heavy_inserts;
    uint8_t pad_fx_[5];
    // v60 (SN10 / SN11, core/mastering.hpp): the MASTERING (bank 0) and SIDECHAIN (bank 1) knobs of
    // MASTER's banks past GROUP INS, named and valued by the engine as fx_knob is (an unused knob has no
    // name), and each track's choke group (0 none, 1..kChokeGroups).
    ParamView mg_knob[2][8];
    uint8_t choke_of[kMaxTracks];
    // v60 (FX7, core/fx_presets.hpp): how many factory presets each type has (the picker's row 8, pads 2-7,
    // loads them with Cmd::FxPreset), and which one each panel slot's bytes equal now (-1 none: modified).
    uint8_t fx_preset_n[kFxTypesMax];
    int8_t fx_preset_cur[kFxPanelAll];
    // v62 (the idle saver, UI35, core/settings.hpp kSaver, kSaverTime): the rows' indices
    uint8_t set_saver;              // 0 OFF, 1 ON (an older view reads 0: the saver stays off)
    uint8_t set_saver_time;         // index into settings::kSaverMinutes
    uint8_t pad63_[4];
    // v63 (SQ13, docs/concept/48-time-signatures.md): the project's time signature, num beats of
    // kMeterDen[meter_den] (core/meter.hpp). bar / beat / sixteenth above count in it. 4/4: 4 and 0.
    uint8_t meter_num, meter_den;
    uint8_t pad_meter_[2];
    // v65 (GEN, docs/concept/50-gen-song.md; core/spine.hpp, engine/spine.cpp): the draft song of the GEN
    // panel and what it is written into. gen_cand: a candidate sits in the patterns gen_block ..
    // gen_block + gen_sections - 1 until KEEP or REVERT (vary_kind reads 3 then). The dials are the
    // panel's: Cmd::Spine kSpineOpDial's kSpineDial* in order (the first eight 0..100).
    uint8_t gen_have;               // a score exists (the panel has generated since the project opened)
    uint8_t gen_cand;               // 1: a GEN candidate plays, KEEP / REVERT pending
    uint8_t gen_sections, gen_bars;
    uint8_t gen_block;              // the first pattern of the block, 0..127
    uint8_t gen_hist;               // earlier generations a PREVIOUS can bring back
    uint8_t gen_locked;             // bit p: part p is locked (kept through a new generation)
    uint8_t gen_placed;             // bit p: part p has a track to play on
    uint8_t gen_dial[16];           // kSpineDial*: density .. space, vibe, progression, bars, sections, target, to
    uint8_t gen_kind[8];            // SpineSection of each row (7 used)
    uint8_t gen_present[8];         // bit p: part p plays in the row
    uint8_t gen_part_track[8];      // the track each part plays on (6 used), 255 none
    uint8_t gen_chord[kSpineViewSections];   // the chord degree of each section's first bar
    uint8_t pad_gen_[1];
    uint32_t gen_seed;              // the master seed
    uint32_t gen_seq;               // +1 per generation, re-roll, toggle or redraw
    // v67 (the clip indicator, LV42, docs/concept/51-clip-indicator.md; engine/over_flags.hpp): what went
    // over 0 dBFS and has not been cleared (Cmd::OverClear): bit t of over_tracks, bit g of over_groups,
    // over_master. over_kind / over_idx name the newest source (kOver*; 0 none: kOverTrack's track, a
    // group, the master), over_age_ms the time since it clipped (65535: none). The chip holds 2 s.
    uint64_t over_tracks;
    uint16_t over_age_ms;
    uint8_t over_groups, over_master;
    uint8_t over_kind, over_idx;
    uint8_t pad_over_[2];
    // v68 (FX4b, docs/concept/40-effects-backlog.md §5; core/fx_addr.hpp): the selected track's INSERT 1 / 2 knobs
    // (fx_knob[0..1][k]) as the project was saved (D4, SHIFT + touch), 0..1, -1 where the knob has none or the slot
    // holds another type than at the save; and which of their parameters (bit = slot * 7 + field, P1..P6 then MIX,
    // as the insert's Q2-Q8) are being motion-recorded or erased while REC plays.
    float fx_saved[2][8];
    uint16_t rec_motion_fx;
    uint16_t rec_motion_fx_erase;
    // v68 (FX7b, engine/fx_user_store.hpp): how many user presets (.kfx) each type has and the library's
    // generation. The picker's row 8 lists the type's factory presets, then these; Cmd::FxPreset's a is the
    // index in that list and b the generation (a load made against an older list is refused).
    // fx_preset_cur counts in the same list.
    uint8_t fx_user_n[kFxTypesMax];
    uint32_t fx_user_gen;
    // v71 (the drum rack, docs/concept/55-drum-rack.md; core/sample_data.hpp PadVoice): while the selected track
    // is a RACK, its pads 1..16 (note 36 + n): rack_pad[n] = {tune, fine, level, pan (signed bytes), decay, flags,
    // start, 1 where the pad has a sample}; rack_have has bit n for those. All zero on any other track.
    uint8_t rack_pad[16][8];
    uint16_t rack_have;
    uint8_t pad_rack_[6];
    char rack_name[16][8];   // each pad's name as the screen prints it (rack_pad_label: its file's name, 6 letters), "" none
    uint8_t freeze_state, freeze_track, freeze_pattern, pad_freeze_;
    uint64_t mix_ref_changed, mix_ref_ramping;
    uint8_t mix_ref_valid;
    uint8_t mix_ref_scope;   // 0 base, 1..8 scene, 255 mixed; recall refuses changed editing scope
    uint8_t pad_mix_ref_[6];
    uint64_t capture_tracks;   // destinations of recent input COPY+REC can retain
    uint16_t capture_notes;
    uint8_t capture_bars, capture_min_bars;   // max/min per-track availability; min0: partial bar/64-step cap
    uint8_t preset_match_pending, preset_match_available, preset_match_raw;
    uint8_t preset_match_unmeasured;
    float preset_match_db;
    char preset_candidate[kPresetNameLen];
    float input_monitor_level, input_monitor_pan, input_monitor_send[4];  // session mixer values, 0..1
    uint8_t input_monitor_enabled;
    uint8_t input_monitor_status;  // kInputMonitorLooper*: the separate CAPTURE direct feed
    uint8_t pad_input_monitor_[2];
    ProjectEarlierList project_earlier;
    uint8_t xy_slot, xy_learning, xy_release;
    char xy_name[16];
    XyTargetView xy_target[2][8];
    uint8_t setlist_end[kSetListMax], setlist_end_bars[kSetListMax];
    ProjectStageList project_stage;
    uint64_t rec_erase_tracks;  // tracks actually being erased by held pads (may differ from rec_track)
    uint8_t rs_take_source, rs_take_length, rs_take_start, rs_take_flags;  // active snapshot, separate from next take
    uint8_t sample_trim_status;  // SampleTrimStatus for the selected track (core/sample_edit.hpp)
    char xy_replaced[8][24];  // labels of pre-learn targets on the active XY axis
    uint8_t stage_mask, stage_pending, stage_variation, stage_fill, stage_gestures, stage_ramping;
    int8_t stage_energy[4];
    uint8_t stage_mix[4][3];   // selected track's level, delay and reverb
    uint8_t rs_file_only, rs_destination;  // preference and effective CaptureDestination
    uint8_t fx_listen, fx_listen_ready;     // panel slot + 1 while comparing
    float fx_listen_db;
    int32_t ed_token;
    uint32_t ed_loop_start, ed_loop_end, ed_marks[kSmpViewCues];
    uint8_t ed_beats, ed_points;
    uint16_t xp_preview_row;   // 1-based in this sample_gen, 0 when no preview
    // v85. Voice load is the higher of weighted cost and voice count, in percent.
    uint8_t poly_voices, poly_load, poly_limited, cpu_hot;
    uint8_t launch_saving, launch_ringing, launch_release, checkpoint_pending;
    uint8_t checkpoint_failed;
    char checkpoint_name[kProjectNameLen];
};

enum TrackFreezeState : uint8_t { kFreezeIdle, kFreezeArmed, kFreezeCapturing, kFreezePlaying };
enum ResampleTakeFlags : uint8_t {
    kResampleTakeGrid = 1u << 0, kResampleTakeEnding = 1u << 1,
    kResampleTakeAssign = 1u << 2, kResampleTakeLoop = 1u << 3
};

// SQ13: the view's time signature. A writer before v63 (and a view built by hand) has meter_num 0:
// that is 4/4.
inline int view_meter_num(const EngineView& v) { return v.meter_num >= 1 && v.meter_num <= kMeterNumMax ? v.meter_num : kMeterNumDefault; }
inline int view_meter_den(const EngineView& v) { return v.meter_den < kMeterDens ? v.meter_den : kMeterDenDefault; }
inline int view_bar16(const EngineView& v) { return meter_bar16(view_meter_num(v), view_meter_den(v)); }
inline int view_beat16(const EngineView& v) { return meter_beat16(view_meter_den(v)); }
// The panel slot s (0..kFxPanelAll - 1): the eight of fx_knob, then the selected track's group's
// INSERT 1 / 2.
inline const ParamView& fx_knob_at(const EngineView& v, int s, int k) {
    return s >= kFxPanelSlots ? v.group_fx_knob[(s - kFxPanelSlots) & 1][k & 7] : v.fx_knob[s % kFxPanelSlots][k & 7];
}
inline int fx_type_at(const EngineView& v, int s) {
    return s >= kFxPanelSlots ? v.group_fx_type[(s - kFxPanelSlots) & 1] : v.fx_type[s % kFxPanelSlots];
}
inline bool fx_bypass_at(const EngineView& v, int s) {
    return s >= kFxPanelSlots ? ((v.group_fx_bypass >> ((s - kFxPanelSlots) & 1)) & 1u) != 0 : ((v.fx_bypass >> (s & 7)) & 1u) != 0;
}
inline bool fx_refused_at(const EngineView& v, int s) {
    return s >= kFxPanelSlots ? ((v.group_fx_refused >> ((s - kFxPanelSlots) & 1)) & 1u) != 0 : ((v.fx_refused >> (s & 7)) & 1u) != 0;
}
constexpr uint8_t kClipOwn = 255, kClipStopped = 254;
// EngineView::il_flags (v47)
constexpr uint8_t kInLoopFlagGrid = 1u << 0;      // on the bar grid: follows the transport
constexpr uint8_t kInLoopFlagMuted = 1u << 1;     // MUTE
constexpr uint8_t kInLoopFlagWaiting = 1u << 2;   // a grid loop waits for its bar line
constexpr uint8_t kInLoopFlagRedo = 1u << 3;      // an undone layer can come back
constexpr uint8_t kInLoopFlagExport = 1u << 4;    // an export waits for the loop's start or runs
constexpr uint8_t kInLoopFlagNoInput = 1u << 5;   // the device has no audio input
constexpr uint8_t kInLoopFlagNoMem = 1u << 6;     // the loop's memory could not be had
constexpr uint8_t kInputMonitorLooperLive = 1u << 0;
constexpr uint8_t kInputMonitorLooperPaused = 1u << 1;
// EngineView::song_flags (v39)
constexpr uint8_t kSongFlagHold = 1u << 0;      // HOLD: the playing slot repeats
constexpr uint8_t kSongFlagNext = 1u << 1;      // NEXT waits for the launch line
constexpr uint8_t kSongFlagBack = 1u << 2;      // BACK TO SONG waits for the launch line
constexpr uint8_t kSongFlagArmed = 1u << 3;     // ARR REC armed: the take starts with the next pattern
constexpr uint8_t kSongFlagTaking = 1u << 4;    // ARR REC taking
constexpr uint8_t kSongFlagRamp = 1u << 5;      // a section's MORPH / ENERGY ramp runs
constexpr uint8_t kSongFlagAutoArmed = 1u << 6; // AUTO REC armed (SQ14)
constexpr uint8_t kSongFlagAutoRec = 1u << 7;   // AUTO REC: a move is being recorded
// NOTE's drum layout (LV31): the velocity of each pad row, bottom row first. Equal steps of about
// 16 from 16 to 127: a soft row the ear still places, the top row the full hit (A75: firm hits
// reach 127 whatever the finger does, so the dynamics are in the position, not in the strike).
constexpr uint8_t kDrumVelocity[8] = {16, 32, 48, 64, 79, 95, 111, 127};
constexpr uint32_t kDetailTrig = 1u << 2;
// Trig conditions (03 §3): the order a TRIG knob steps through. 0 = none.
constexpr int kTrigConds = 16;
inline const char* trig_cond_name(int c) {
    static constexpr const char* k[kTrigConds] = {"---", "FILL", "!FILL", "PRE", "!PRE", "1ST", "!1ST", "1:2",
                                                  "2:2", "1:3", "2:3", "3:3", "1:4", "2:4", "3:4", "4:4"};
    return c >= 0 && c < kTrigConds ? k[c] : "---";
}
// Retrig rates (spacing of the hits): 1/16, 1/16 triplet, 1/32, 1/32 triplet, 1/64.
constexpr int kRetrigRates = 5;
constexpr uint8_t kRetrigTicks[kRetrigRates] = {24, 16, 12, 8, 6};   // 96 PPQN
inline const char* retrig_rate_name(int r) {
    static constexpr const char* k[kRetrigRates] = {"1/16", "1/16T", "1/32", "1/32T", "1/64"};
    return r >= 0 && r < kRetrigRates ? k[r] : "1/16";
}
inline const char* retrig_ramp_name(int r) { return r == 1 ? "UP" : (r == 2 ? "DOWN" : "FLAT"); }
// SQ4: a track's speed (how long its step lasts) and play mode, per pattern like its length. Zero
// is 1X FWD, which is what every older file and a cleared track mean.
constexpr uint8_t kSpeedX1 = 0, kSpeedX2 = 1, kSpeedHalf = 2, kSpeedQuarter = 3;
constexpr int kSpeeds = 4;
constexpr uint8_t kSpeedOrder[kSpeeds] = {kSpeedQuarter, kSpeedHalf, kSpeedX1, kSpeedX2};   // knob order, slow to fast
constexpr uint8_t kPlayFwd = 0, kPlayRev = 1, kPlayPing = 2, kPlayRnd = 3;
constexpr int kPlayModes = 4;
// Track steps per sixteenth (2X: two) and sixteenths per track step (1/2X: two, 1/4X: four). The
// global clock stays in sixteenths of 24 ticks (MIDI song position, the beat repeat's grid); a
// track's step position is derived from it.
constexpr int speed_per16(int sp) { return sp == kSpeedX2 ? 2 : 1; }
constexpr int speed_div(int sp) { return sp == kSpeedHalf ? 2 : (sp == kSpeedQuarter ? 4 : 1); }
constexpr int speed_ticks(int sp) { return 24 * speed_div(sp) / speed_per16(sp); }   // 96 PPQN ticks a step lasts
inline const char* speed_name(int sp) {
    static constexpr const char* k[kSpeeds] = {"1X", "2X", "1/2X", "1/4X"};
    return sp >= 0 && sp < kSpeeds ? k[sp] : "1X";
}
inline const char* play_mode_name(int m) {
    static constexpr const char* k[kPlayModes] = {"FWD", "REV", "PING", "RND"};
    return m >= 0 && m < kPlayModes ? k[m] : "FWD";
}

// ARP modes and rates.
constexpr int kArpModes = 5;
inline const char* arp_mode_name(int m) {
    static constexpr const char* k[kArpModes] = {"UP", "DOWN", "UPDOWN", "RANDOM", "PLAYED"};
    return m >= 0 && m < kArpModes ? k[m] : "UP";
}
constexpr int kArpRates = 6;
constexpr uint8_t kArpTicks[kArpRates] = {96, 48, 32, 24, 16, 12};
inline const char* arp_rate_name(int r) {
    static constexpr const char* k[kArpRates] = {"1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32"};
    return r >= 0 && r < kArpRates ? k[r] : "1/16";
}
// The TRIG Q-Link bank with a step held (03 §3): page 0, then KNOBS on bank TRIG opens page 1.
constexpr StepField kTrigPage[2][8] = {
    {StepField::Note, StepField::Velocity, StepField::Length, StepField::Micro, StepField::Cond, StepField::Prob,
     StepField::RetrigRate, StepField::RetrigCount},
    {StepField::Slide, StepField::Accent, StepField::RetrigRamp, StepField::LockRnd, StepField::LockGlide,
     StepField::Count, StepField::Count, StepField::Count},   // Count = unused knob (SQ5: LOCK RND, GLIDE)
};
// The ARP page (ARP held): knob n -> field, Count = unused.
constexpr ArpField kArpPage[8] = {ArpField::Mode, ArpField::Rate, ArpField::Octaves, ArpField::Gate,
                                  ArpField::Latch, ArpField::Count, ArpField::Count, ArpField::Count};
constexpr uint32_t kDetailScenes = 1u << 0, kDetailSteps = 1u << 1;
// pattern name of slot p when none is stored: "A1".."B8", and since SQ3 on to "P8" (slot 127)
inline void default_pattern_name(int p, char* out) {
    out[0] = char('A' + (p / 8) % 16); out[1] = char('1' + p % 8); out[2] = 0;
}

// Fills EngineView's v22 fields (SQ3) from the older ones: for a view from a writer before v22, or
// a stand-in engine that keeps 32 steps and 16 patterns. Readers can then use the 64-step and
// 128-pattern fields alone.
inline void view_widen(EngineView& v) {
    v.step_count = uint8_t(kMaxSteps);
    v.pattern_count = uint8_t(kPatterns);
    v.cycle_steps = v.cycle_len;
    v.pattern_used[0] = v.pattern_used_mask;
    v.pattern_used[1] = 0;
    for (int p = 0; p < kPatternSlots; ++p) {
        if (p < kPatterns) {
            std::memcpy(v.pattern_names[p], v.pattern_name[p], kPatternNameLen);
            v.pattern_colours[p] = v.pattern_colour[p];
        } else {
            std::memset(v.pattern_names[p], 0, kPatternNameLen);
            default_pattern_name(p, v.pattern_names[p]);
            v.pattern_colours[p] = uint8_t((p * 5) % 16);
        }
    }
    for (int t = 0; t < kMaxTracks; ++t) {
        const TrackView& tv = v.tracks[t];
        v.trig_mask64[t] = tv.trig_mask;
        v.lock_mask64[t] = tv.lock_mask;
        v.prob_mask64[t] = tv.prob_mask;
        v.cond_mask64[t] = v.cond_mask[t];
        v.retrig_mask64[t] = v.retrig_mask[t];
        v.micro_mask64[t] = v.micro_mask[t];
        std::memset(v.velocity64[t], 0, kTrackSteps);
        std::memcpy(v.velocity64[t], tv.velocity, kMaxSteps);
    }
    for (int s = 0; s < kTrackSteps; ++s) {
        const bool in = s < kMaxSteps;
        v.step_note64[s] = in ? v.step_note[s] : 48;
        v.step_prob64[s] = in ? v.step_prob[s] : 100;
        v.step_cond64[s] = in ? v.step_cond[s] : 0;
        v.step_micro64[s] = in ? v.step_micro[s] : 0;
        v.step_retrig64[s] = in ? v.step_retrig[s] : 0;
        v.step_retrig_rate64[s] = in ? v.step_retrig_rate[s] : 0;
        v.step_retrig_ramp64[s] = in ? v.step_retrig_ramp[s] : 0;
        v.step_length64[s] = in ? v.step_length[s] : 0;
        v.step_flags64[s] = in ? v.step_flags[s] : 0;
        for (int l = 0; l < kMaxLocks; ++l) {
            v.lock_param64[s][l] = in ? v.lock_param[s][l] : int8_t(-1);
            v.lock_value64[s][l] = in ? v.lock_value[s][l] : 0.f;
        }
    }
    v.rec_written64 = v.rec_written;
    std::memset(v.track_speed, 0, sizeof v.track_speed);   // 1X FWD, all a writer before v22 had
    std::memset(v.track_mode, 0, sizeof v.track_mode);
}

enum class Mode : uint8_t { StepSeq, Matrix, Note, Clip, XyFx, Mixer, Master, Menu,
                           Navigate /* v6: the chain, 03 §3 NAVIGATE */ };
enum class Assign : uint8_t { Mute, Solo, RecArm, ClipStop };

struct SurfaceView {
    uint32_t seq_publish;
    Mode mode;                 // latched mode
    Mode peek;                 // == mode unless a mode button is held (G3)
    Assign assign;
    uint8_t shift;
    uint8_t qlink_bank;        // 0..3
    uint8_t track_bank;        // which 8 tracks the track rows and MATRIX show
    uint8_t step_page;         // STEP SEQ: 0 steps 1-32, 1 steps 33-64 (SQ3; LAUNCH 1 / 2)
    uint8_t held_step;         // 255 when none (G1 target)
    uint8_t held_track;        // 255 when none
    uint8_t held_scene;        // 255, 0 (LAUNCH 4) or 1 (LAUNCH 5)
    uint8_t modifier;          // bit 0 DELETE, 1 COPY, 2 SELECT held
    uint8_t qlink_touched;     // bit n: Q-Link n touched (G9)
    uint8_t note_octave;
    uint8_t scale;
    uint8_t root;
    uint8_t pad_[2];
    float qlink_last_turn_s[8];  // seconds since the knob last moved, for UI emphasis
    // --- appended by the UI agent (kViewVersion 2) ---
    uint8_t edit;              // G8: EDIT opened the selected track's editor; the screen shows SOUND
    uint8_t pad3_[3];
    // --- appended by the surface agent (kViewVersion 3) ---
    uint32_t held_steps;       // bit n: step n of held_steps_track held (G1 targets; held_step = lowest)
    uint8_t held_steps_track;  // the track those steps belong to (MATRIX holds any track's steps)
    uint8_t step_window;       // MATRIX: the 8 steps the columns show, 0..7 (steps 1-8 .. 57-64; SQ3)
    uint8_t knob_page;         // what the Q-Links address: 0 track bank, 1 mixer levels, 2 master,
                               // 3 note settings (NOTE held), 4 tempo (TAP held),
                               // 5 click settings (SHIFT + TAP TEMPO, latched; v5)
    uint8_t xy_latched;        // XYFX latched by a tap
    uint8_t copy_source;       // COPY held: 255 none, else the source (step, track or pattern)
    uint8_t held_launch;       // bit n: LAUNCH n+1 held (FILL, scenes, repeat)
    uint8_t menu_armed;        // MENU: 255 none, else slot (0-7 save, 8-15 load) waiting for its confirm press
    uint8_t pad4_;
    // --- appended by the workflow agent (kViewVersion 4) ---
    uint8_t mixer_page;        // MIXER: what the Q-Links and pads address: 0 level, 1 pan, 2 send A, 3 send B
    uint8_t pad6_[3];
    // --- appended by the engine agent (kViewVersion 6) ---
    // knob_page values added: 6 trig (a step held on the TRIG bank: kTrigPage[trig_page]),
    //                         7 arp (ARP held: kArpPage)
    uint8_t trig_page;         // 0 or 1, see kTrigPage
    uint8_t arp_held;          // ARP button held (the Q-Links set the selected track's arp)
    uint8_t held_pattern;      // CLIP / NAVIGATE: pattern pad held, 255 none (jog = its colour)
    uint8_t chain_edit;        // NAVIGATE held: pattern pads append to the chain
    uint8_t chain_scroll;      // NAVIGATE: first chain slot the pads show (0 or 32: rows 1-4 slots,
                               // rows 5-8 patterns to append)
    uint8_t pad10_[3];
    // --- appended by the projects agent (kViewVersion 7) ---
    uint8_t menu_page;         // MENU: 0 projects, 1 unused (was personality), 2 settings
                               // (v36, docs/concept/23), 3 switch to Akai MPC, 4 the set list (v25, LV23)
    uint8_t proj_cursor;       // MENU: the project row the jog points at (index into EngineView.proj)
    uint8_t proj_armed;        // 0, or 1: a load waits for its confirm press (unsaved changes),
                               // 2: a new project waits for it, 3: recovery waits for it
    uint8_t pad12_;
    // --- appended by the recording agent (kViewVersion 8) ---
    // knob_page value added: 8 record settings (SHIFT + REC, latched: Q1 quantize, Q2 count-in,
    // Q3 REC MODE; v10: Q4 RECORD TO, Q5 LENGTH)
    uint8_t rec_page;          // the record settings page is open
    uint8_t rec_erase_held;    // DELETE + key held while recording: that note is being erased
    uint8_t pad13_[2];
    // --- appended by CONTROL-MAP (kViewVersion 9): printed labels (08 §4) ---
    uint8_t edit_held;         // EDIT held: track select opens that track's settings (G8)
    uint8_t knobs_held;        // KNOBS held: touching Q-Link n picks bank n
    uint8_t rec_overdub;       // record setting (SHIFT + REC, Q3): REC starts adding, not replacing
    uint8_t settings_latched;  // the knob_page was latched by SHIFT + a button (TAP TEMPO, ARP, NOTE,
                               // STEP SEQ, REC); the same press again or a mode button closes it
    // --- appended by PERF (kViewVersion 11) ---
    uint8_t master_bank;       // MASTER / XYFX Q-Links: 0 EngineView.master, 1 EngineView.master2
                               // (KNOBS flips; hold KNOBS + touch Q-Link 1 / 2 picks)
    uint8_t pad16_[3];
    // --- appended by the MVP thread (kViewVersion 12): DELETE asks twice (11 §4 item 2, D2) ---
    uint8_t del_armed;         // 0 none; DELETE + this target waits for its second press (kArmS):
                               // 1 pattern, 2 track, 3 the chain (NAVIGATE row 8 pad 1)
    uint8_t del_armed_index;   // the pattern (0-15) or track (0-63); 0 for the chain
    uint8_t del_armed_playing; // 1: the armed pattern is the one playing
    uint8_t pad17_;
    // --- appended by the MVP thread (kViewVersion 13): a press anywhere, for overlays that flash
    // the key that was pressed (any Control, bound or not, panel or the screen's equivalents) ---
    uint16_t last_control;     // the Control id (ipc/controls.hpp) last pressed; kControlCount none yet
    uint8_t pad19_[2];
    uint32_t press_seq;        // increments on every press: a new value = a new press of last_control
    // --- appended by the STRATA port (kViewVersion 16): the PERFORM bank ---
    // knob_page value added: 9 PERFORM (the 8 macros; KNOBS past a page's last bank, or hold KNOBS
    // + touch Q-Link 8). EngineView.macro_* has the macros, macro_learn the one learning.
    uint8_t perform_macro;     // the macro last touched or turned (SHIFT + KNOBS learns it)
    uint8_t note_repeat;       // v21: NOTE REPEAT is on (latched or held; rolling_lo/hi say which roll)
    uint8_t pad25_[2];
    // --- v22 (SQ3): steps 33-64 and patterns past B8 ---
    uint64_t held_steps64;     // bit n: step n of held_steps_track held (held_steps above: 1-32 only)
    uint8_t pattern_page;      // the 64 patterns pattern_bank is in, 0 A1-H8, 1 I1-P8 (v27: CLIP shows
                               // one bank of 16, see pattern_bank)
    uint8_t pattern_bank;      // the bank of 16, 0..7 (patterns 16n..16n+15): NAVIGATE's rows 5-6
                               // (LEFT / RIGHT) and, v27 (LV28), CLIP's columns 1-2 (UP / DOWN)
    uint8_t setlist_cursor;    // v26 (LV23): MENU's SET LIST page, the entry the jog points at
                               // (index into EngineView.setlist_name)
    uint8_t pad31_[5];
    // --- v27 (MVP thread, LV31): NOTE's pad layout ---
    uint8_t note_layout;       // 0 keys (scale, fourths), 1 drums: a column a track of track_bank
                               // (column 1 = track 8 track_bank + 1), rows = kDrumVelocity, bottom
                               // soft; the pads play EngineView.pad_note[t]
    uint8_t pad36_[7];
    // --- v32 (MUTATE and GEN, 20): knob_page value added: 10 (a MUTATE or GEN pad held: Q1 MUTATE
    // AMOUNT or GEN DENSITY, Q2 EVOLVE) ---
    uint8_t vary_held;         // 0 none, 1 the MUTATE pad held, 2 the GEN pad held
    uint8_t pad43_[7];
    // --- v34 (SQ7, kits and song sections) ---
    uint8_t held_slot;         // NAVIGATE, the chain slot pad held, 255 none: the Q-Links edit its
                               // section (EngineView.section[held_slot])
    uint8_t pad45_[7];
    // --- v36 (SETTINGS, docs/concept/23): MENU's page 3 (menu_page 2). knob_page value added: 12
    // (the open section's rows on the Q-Links) ---
    uint8_t settings_section;  // settings::Section the page shows
    uint8_t settings_cursor;   // the row (0-7 within the section) the jog points at
    uint8_t settings_armed;    // an action row waiting for its second push (0-7), 255 none
    uint8_t pad47_[5];
    // --- v37 (2026-12-13): knob_page value added: 13 (an effect pad held on MASTER or CLIP: Q1
    // DEPTH, Q2 TIME of that effect; EngineView.perf_depth / perf_time) ---
    uint8_t perf_held;         // the slot (1..16) of the effect pad held, 0 none
    uint8_t pad48_[7];
    // --- v40 (BARS, workflow review WM14): the note page (knob_page 3) opened by SHIFT + STEP SEQ
    // has BARS on Q5 (the selected track's length in bars, Cmd::SetTrackBars) where SHIFT + NOTE
    // has PRESSURE ---
    uint8_t note_page_bars;
    // v61 (the UI coverage audit): the tempo page's TEMPO RAMP settings (Q2 RAMP TO, Q3 OVER) for the strip
    uint8_t ramp_to_lo, ramp_to_hi;   // the target in tenths of a bpm (little endian), 0: not set
    uint8_t ramp_bars;                // 1-64
    uint8_t pad49_[4];
    // --- v43 (PADS, BACKLOG WM9): PAD TEST, the last hits on the PADS section's rows 3-8 ---
    PadHit pad_hits[16];       // ring: the newest at (pad_hit_seq - 1) % 16 (settings::kPadHits)
    uint16_t pad_hit_seq;      // hits since the panel started or CLEAR (0: none)
    // v43 (WM8, 15 SP7): the browser's third level on the panel (browse_samples.cpp)
    uint8_t browse_samples;    // 1: the browser is on a sample machine's SAMPLES level
    uint8_t pad53_;
    int16_t sample_cursor;     // the jog's entry in EngineView.sample[] on that level, -1 none
    uint8_t pad54_[2];
    // --- v44 (WM6): MENU's FIND page (menu_page 5, personalities/step/find.hpp) ---
    uint8_t find_cat;          // the category (row 8 pad), 0..7
    uint8_t find_cursor;       // the function pointed at (rows 2-3), 0..15
    uint8_t pad56_[6];
    // --- v45 (effects FX4, 25 §5): knob_page value added: 14 (a slot bank: the Q-Links turn panel
    // slot fx_bank's knobs, EngineView.fx_knob[fx_bank]); mixer_page values added: 4 SEND C, 5 SEND D ---
    uint8_t fx_bank;           // the panel slot on the Q-Links (ipc/fx_panel.hpp), 255 none
    uint8_t fx_picker;         // 1: Q1 held on a slot bank, the pads are the type picker
    uint8_t pad58_[6];
    // --- v46 (the visualizer, UI24, docs/concept/26): MASTER pad 57 shows the master out on the pads,
    // the screen and the eight OLEDs until a pad or a mode button; the jog picks the kind ---
    uint8_t viz;               // 1: the visualizer is up (the pads show it, a pad press only leaves)
    uint8_t viz_kind;          // core/viz.hpp viz::Kind
    // --- v61 (the UI coverage audit, docs/reviews/2026-12-14-ui-coverage.md): knob_page 17 (Seq) for
    // the strip: what is held (1 an EUCLID pad, 2 a LIVE RND pad, 0 a COPY RANGE made: its settings) and the values the
    // Q-Links set. The screen reads them; the engine does not. ---
    uint8_t seq_held;
    uint8_t eu_hits, eu_rot, eu_steps;   // EUCLID: hits 0-64, rotation 0-63, steps 0-63 (0: the track's length)
    int8_t copy_tr, copy_nudge;          // COPY RANGE: transpose (semitones, -24..24) and nudge (ticks, -23..23)
    // --- v62 (the idle saver, UI35, docs/concept/46-idle-saver.md): five minutes without input and
    // with the transport stopped, the pads, the OLEDs and the screen draw a generative animation;
    // the first input wakes it and does nothing else ---
    uint8_t saver;             // 1: the saver is up
    uint8_t saver_kind;        // core/viz.hpp viz::SaverKind
    uint8_t pad60_[4];
    // --- v65 (GEN, docs/concept/50-gen-song.md): MASTER pad 58 opens the GEN panel on the pads and the
    // Q-Links (knob_page 18) until a pad outside it or a mode button leaves it ---
    uint8_t gen;               // 1: the GEN panel is up
    uint8_t gen_bank;          // the Q-Links' bank: 0 SHAPE (the eight dials), 1 HARMONY
    uint8_t pad_gen_[6];
    // LV43: a project pad opened EARLIER SAVES on the surface; the screen mirrors the jog.
    uint32_t project_earlier_base;
    uint8_t project_earlier_cursor;
    uint8_t project_earlier_confirm;
    char project_earlier_name[kProjectNameLen];    // empty when the surface browser is closed
    uint8_t project_stage_active, project_stage_discard_armed;
    // v83. Only the open expansion panel consumes these event counters.
    uint32_t xp_wheel_gen;
    uint16_t xp_turn, xp_push;
    uint8_t xp_wheel_track;
    // Effective expansion pad override. note_layout remains the Q8 preference.
    uint8_t xpm_map;           // 0 normal layout, 1 kit banks, 2 chromatic keys
    uint8_t xpm_page;          // 0 A-D, 1 E-H
    uint8_t xpm_upper;         // any mapped pad in E-H
    uint8_t xpm_audition;      // expansion browser overrides plain pads across modes
};

}  // namespace kern
