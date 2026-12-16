// KERN: the engine. Owns the live project, the sequencer (96 PPQN), the machines of all 64
// tracks, the mixer and the perform effects, and builds the EngineView. Everything after init()
// runs on the audio thread: no allocation, no locks, no files. Saving and loading hand a whole
// Project to the storage thread (storage.hpp) and back.
//
// One block:
//   command()* (block start: pad notes start at frame 0)  ->  render():
//     sequence (fires steps at their frame, sets each trig's locks)  ->  resolve params (scene
//     morph, locks, LFO)  ->  prepare machines and chains  ->  trigger  ->  render tracks into the
//     mixer  ->  master  ->  click  ->  beat repeat
#pragma once
#include "gr_meter.hpp"
#include "over_flags.hpp"
#include <atomic>
#include <cstdint>

#include "../core/favourites.hpp"
#include "../core/midi_learn.hpp"
#include "../core/midi_outbox.hpp"
#include "../core/project.hpp"
#include "../core/setlist.hpp"
#include "../core/undo.hpp"
#include "../core/vary.hpp"
#include "../machines/trackout.hpp"
#include "../core/spine.hpp"
#include "../ipc/commands.hpp"
#include "../ipc/shm.hpp"
#include "../ipc/views.hpp"
#include "export.hpp"
#include "fx_user_store.hpp"
#include "preset_store.hpp"
#include "preset_preview_data.hpp"
#include "render_pool.hpp"
#include "sample_browser.hpp"
#include "kit_file.hpp"
#include "spectrum.hpp"

namespace kern {

namespace mach { class Mixer; class BeatRepeat; class Click; class Machine; class PolyMachine; class PolyWerkPool; class PolyWerkTables; class PolyWerkPresets; class SubWerkPool; struct SubWerkPresets; }
class PadPressure;   // engine/pressure.hpp (surface-map)
class InputLooper;   // engine/input_looper.hpp (the input looper, SM19)
class PerfMix;      // engine/perfmix.hpp (the STRATA port: performance mixer, kill EQ, looper)
struct JamRing;     // engine/jamrec.hpp (the STRATA port: JAM REC)
struct TakeRing;    // engine/resample.hpp (RESAMPLE, SM2)
struct TrackRt;
class MachineBank;

// The sound of the project as last saved or loaded (D4: SHIFT + touch a Q-Link returns there):
// every track's parameters and machine, the 8 stored scenes, the master and the tempo. ~90 KiB, held by
// the engine next to the live project (storage_engine.cpp).
struct SavedSound {
    uint8_t track_count;
    uint8_t machine[kMaxTracks];
    uint8_t scene_machine[kSceneSlots][kMaxTracks];
    uint32_t scene_mask[kSceneSlots][kMaxTracks];
    float params[kMaxTracks][kTrackParams];
    mach::FxSlot fx[kMaxTracks][kTrackInserts];   // FX4b: the live kit's inserts (D4 for their parameters)
    float scene_value[kSceneSlots][kMaxTracks][kTrackParams];
    float master[kMasterParams];
    float master2[kMaster2Params];
    float bpm;
    // SQ10: the kits as saved. machine / params above are the live kit's (`kit`); a kit switch
    // brings another kit's in (saved_kit_follow). A kit not in `kits` was made after the save.
    uint8_t kit;
    uint16_t kits;                                // bit k: kit k was saved
    uint8_t kit_machine[kKits][kMaxTracks];
    float kit_params[kKits][kMaxTracks][kTrackParams];
};

// Requests to the storage thread and its answers (one outstanding at a time).
//   Save, Load        slot files <data>/slot-<n>.kern (the pre-project slots; Cmd::Save / Load)
//   Autosave          <data>/autosave/auto-<n>.kern, the oldest of 3; no toast
//   Proj*             named projects <data>/Projects/<name>/project.kern (storage.hpp)
//   Preload           the set list's next entry into preload_project() (LV23); flag/time/name as ProjLoad
//   SetListEdit       the set list (core/setlist.hpp): flag = SetListEditKind, index = entry, gen = the
//                     new index (move), name = the project (append); KERN-DATA/setlist.txt rewritten
enum class StorageOp : uint8_t { Save, Load, Autosave,
                                 ProjSave, ProjLoad, ProjNew, ProjDuplicate, ProjDelete, ProjRename, Recover, Dismiss, Rescan,
                                 ProjEarlier, ProjEarlierOpen, StageWrite, StageList, StageOpen, StageDiscard,
                                 Preload, SetListEdit,
                                 // EXPORT (SM26, engine/storage_export.cpp): slot = source, flag = format,
                                 // dirty = stems | midi << 1, name = the project; the answer's slot
                                 // is an export error (kExErr*), ok = the worker started
                                 Export,
                                 // presets (storage_presets.cpp): never touch storage_project()
                                 PresetScan, PresetSave, PresetRename, PresetDelete,
                                 // the engine swapped a loaded project in: session.cfg names it now
                                 // (review IO-4); no result comes back
                                 Opened,
                                 // SAMPLER samples (storage_samples.cpp, to_samples): index = entry,
                                 // gen = the list's; SampleScan flag 0 again, 1 open, 2 up, 3 top;
                                 // SampleAssign slot = track, flag = zone + 1 (0 all zones);
                                 // SampleAudition flag 1 load entry (slot = the engine's audition
                                 // number, handed back in SampleResult::track), 0 end (unload);
                                 // SampleAssignPath: a preset's samples (13 §3), preset.sample = the
                                 // file or folder below Samples/, slot = track, all zones replaced
                                 // SampleEdit: see StorageRequest::edit
                                 SampleScan, SampleAssign, SampleAudition, SampleAssignPath, SampleEdit,
                                 // SampleDelete / SampleRename (WG1): index = entry, gen = the list's; rename's
                                 // new name (no extension) is `name`; the answer is a SampleResult, audition 4
                                 SampleDelete, SampleRename, KitSave, KitLoad,
                                 // the USER effect presets (FX7b, engine/fx_user_store.hpp), through the presets'
                                 // rings: FxUserScan reads every folder; FxUserSave writes `fx` as the type's
                                 // preset `name` (flag 1 replaces); FxUserDelete: slot = the type, index = the
                                 // entry, gen = the library's. The result's name is the preset saved or deleted
                                 FxUserScan, FxUserSave, FxUserDelete };
// Why a request failed (StorageResult::err).
enum class StorageErr : uint8_t { None, Io, Exists, Stale, Name, Empty, Current, Full, Factory };
struct StorageRequest {
    StorageOp op;
    uint8_t slot;
    uint8_t flag;                    // ProjSave: 1 = save as (a new folder; refuses an existing name);
                                     // ProjNew: 1 = the demo (factory) project, 0 = empty,
                                     // 2 = the template `name` (WM12)
    uint8_t dirty;                   // Autosave: unsaved edits (recorded in session.cfg)
    int16_t index;                   // list index (ProjLoad, ProjDuplicate, ProjDelete); ProjLoad -1:
                                     // the project `name` (the set list's fallback when no preload is
                                     // ready); set list entry (Preload, SetListEdit, Opened: -1 none)
    uint32_t gen;                    // list generation of `index`
    char name[kProjectNameLen];      // ProjSave: target ("" = next free "PROJECT nn"); Autosave: current;
                                     // PresetRename: the new name
    // Presets: PresetScan's machine is preset.machine; PresetSave saves `preset` (flag 1 = overwrite);
    // slot = the track (PresetSave), handed back in the result.
    Preset preset;
    // FxUserSave (FX7b): the slot's type, MIX and parameter bytes.
    struct {
        uint8_t type, mix, p[mach::kFxParams];
    } fx;
    // SampleEdit (storage_samples.cpp, docs/concept/32-sample-edit.md): slot = the track, flag =
    // the zone replaced; bank_slot and serial name the sample as the engine saw it, start and end
    // the TRIM region in frames, bpm the project's tempo (BEATS, when none is found in the audio).
    struct {
        uint8_t op, chop, amount, root, bank_slot, preview, pad_[2];
        uint32_t serial, start, end;
        float bpm;
    } edit;
};
struct StorageResult {
    StorageOp op;
    uint8_t slot;
    uint8_t ok;
    StorageErr err;
    uint8_t flag;                    // the request's flag (ProjNew: 1 = the demo)
    uint32_t time;                   // unix seconds of the file written or read
    char name[kProjectNameLen];      // the project now current (save, load, new, recover); the
                                     // preset saved or renamed
    char tmpl[kProjectNameLen];      // ProjNew from a template (flag 2): the template's name (WM12)
    uint8_t missing_tracks;          // a load: tracks muted because their machine is missing
    char missing_key[kMachineKeyLen];   // the first such machine's key (core/projfile.hpp)
    uint8_t missing_samples;         // a load: samples not found or not loaded (15 SP5)
    char missing_sample[kMachineKeyLen];   // the first one's file name, cut to fit
    ProjectEarlierList earlier;
    uint8_t earlier_fallback;             // an older project revision was used to open the file
};
enum SetListEditKind : uint8_t { kSetAppend = 0, kSetRemove = 1, kSetMove = 2, kSetClear = 3, kSetEnding = 4 };
// The set list as the storage thread holds it (LV23; storage.cpp reads and writes setlist.txt).
struct SetListData {
    uint32_t gen;                    // +1 on every publish
    uint32_t opened;                 // StorageOp::Opened notes served so far (Engine::setlist_at)
    int16_t pos = -1;                // the set's position: the entry that last opened, -1 none
    uint64_t missing;                // bit i: entry i names no folder in Projects/
    SetList list;
};
// The project list as the storage thread last built it (copied into EngineView.proj at publish).
struct ProjectListData {
    uint32_t gen;
    uint16_t total;
    uint8_t count;
    uint8_t recovery;
    uint32_t recovery_time;
    ProjectEntry e[kProjectListMax];
    uint8_t tmpl_count;                       // Templates/ (WM12), by name
    char tmpl_name[kTemplatesMax][kProjectNameLen];
};

class Engine {
public:
    static constexpr int kBlock = 64;
    // The poly machines' voice budget across all tracks (VA POLY, WAVE POLY, FM4, keys, PLUCK, SUPERSAW), docs/concept/55
    // sections 4.1 and 8. A voice weighs its machine's `cost` (core/machines.hpp: 8 voices' mean per-mille of a block on the
    // Force; VA POLY 46, FM4 80, PLUCK 20), so the sum of voices x cost may not reach kPolyCost: 64 VA POLY voices, 37 FM4,
    // 128 PLUCK (about 37 % of a block, 45 % p99.9 for VA POLY), and no more than kPolyMaxVoices. A note past a limit steals the
    // quietest voice of any of them (poly_make_room), so the sum can pass the limit by one voice at most.
    // Over kPolyShed of the block (the audio thread's recent peak) and with kPolyShedFloor voices sounding, a new voice
    // steals instead of adding: a light set is never touched, a heavy one stops growing.
    static constexpr int kPolyCost = 8 * 370;
    static constexpr int kPolyMaxVoices = 128;
    static constexpr float kPolyShed = 0.85f;
    static constexpr int kPolyShedFloor = 16;
    static constexpr int kPublishBlocks = 12;     // ~60 views a second at 44.1 kHz
    // The Force is often switched off at the wall, so edits are autosaved: at most every 20 s
    // while there are unsaved edits.
    // 02 §8: every 2 minutes while there are unsaved edits, and at exit (main.cpp). A cut power
    // loses at most the last 2 minutes; the next start offers the newest autosave (Storage).
    static constexpr uint64_t kAutosaveFrames = 120 * 44100;
    // A tempo gesture (D5): tempo changes less than this apart are one undo step. 2 s is the tap
    // series' own reset, so a series of taps, a jog turn with TAP TEMPO held or a Q-Link turn on
    // the tempo page each undo at once; a pause longer than that starts a new step.
    static constexpr uint64_t kTempoGesture = 2 * 44100;
    static constexpr float kFaderPickup = 0.02f;   // the fader counts as on the morph within this (D3)
    // A project switch (load, new, recovery) fades the tracks out, swaps, fades them in: ~20 ms
    // each. The sends' returns, the line input and the master run on through it (LV29).
    static constexpr float kSwitchFadeS = 0.020f;
    // Preset loads on one track less than this apart (- / + pressed in a row) are one undo step.
    static constexpr uint64_t kPresetGesture = 2 * 44100;
    // RackPad edits within this of each other (a knob turned) are one undo step (55).
    static constexpr uint64_t kRackGesture = 44100;
    int rack_last_track_ = -1, rack_last_note_ = -1, rack_last_field_ = -1;   // the pad and field the last RackPad edit moved

    Engine();
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    // Not real-time: allocates every pool for kMaxTracks. Call once.
    bool init(float rate);
    // Not real-time: replaces the live project (start-up, tests).
    void set_project(const Project& p);
    // Start-up, after init: POLYWERK's built-in wavetables (machines/werk/polywerk.hpp), which may
    // still be building on another thread; until one is there a track asking for it plays Classic.
    // Without this call every WAVE table plays Classic (the tests).
    void set_werk_tables(const mach::PolyWerkTables* tables);
    // The poly bench (headless.cpp kDemoPoly): the voice budget across all tracks is a number to measure, so the
    // bench lifts it (and the CPU shed); the engine keeps its limits. poly_voices(): the budgeted machines' sounding voices now.
    void lift_poly_budget() {
        poly_lifted_ = true;
    }
    int poly_voices() const;
    const Project& project() const { return *live_; }
    const mach::Mixer& mixer() const { return *mixer_; }   // the effect slots' state (tests, FX1)
    // JAM REC's ring, shared with the storage thread (engine/jamrec.hpp); the output rate.
    JamRing& jam() { return *jam_; }
    // RESAMPLE's ring, shared with the storage thread (engine/resample.hpp).
    TakeRing& take() { return *take_; }
    float rate() const { return rate_; }

    // Audio thread.
    void command(const Command& c);
    void render(float* out_stereo, int frames);     // interleaved L R, frames <= kBlock
    bool publish_due() const { return blocks_since_publish_ >= kPublishBlocks; }
    void build_view(EngineView& v);                  // resets the per-publish meters
    // The visualizer (UI24, spectrum.hpp): kern-engine's main thread, never the audio thread, about
    // 60 times a second; the next view carries the result. False when no audio came since the last.
    bool analyse_viz() { return spectrum_ ? spectrum_->analyse() : false; }
    void set_surface_view(const Seqlock<SurfaceView>* s) { surface_view_ = s; }
    void set_xruns(uint32_t x) { xruns_ = x; }
    // The load of the last callback, and a peak that falls by half in about 2 s of callbacks (the
    // CPU guard: AddBank is refused above kCpuGuard, 09 §1; the threshold is an estimate [A27]).
    // Audio modules reset after a NaN (review AU-1b; mach::Mixer::take_reset): how many so far,
    // and the last one's name ("T3 voices", "delay", ...). Any thread; the name may tear if two
    // come at once, it is for the log.
    uint32_t audio_resets() const { return audio_resets_.load(std::memory_order_acquire); }
    // Tests only: a NaN in track t's machine block for the next `blocks` blocks, as a machine
    // gone wrong would make it (tests/test_machines_nan.cpp).
    void test_nan(int t, int blocks) {
        test_nan_track_ = t;
        test_nan_blocks_ = blocks;
    }
    // Every machine instance and the sample bank (machine_bank.hpp): tests, and the storage thread's
    // sample loads (SampleStore's storage-thread half).
    MachineBank& machine_bank() { return *bank_; }
    // AU-7: step trigs the scheduler had no room for (should stay 0), retrig / arp / repeat hits it
    // dropped or gave up for a step's trig, and trigs played a block late because the block's
    // event table was full. Tests and the log.
    uint32_t steps_dropped() const { return steps_dropped_; }
    // Machine trigs so far and the notes of the latest sixteen (tests: what a chord step played).
    uint32_t machine_trigs() const { return trigs_; }
    int trig_note_back(int k) const { return trigs_ > uint32_t(k) && k < 16 ? trig_ring_[(trigs_ - 1 - uint32_t(k)) & 15] : -1; }
    uint32_t hits_dropped() const { return hits_dropped_; }
    uint32_t events_late() const { return events_late_; }
    // The panic (STOP twice, engine/panic.cpp), for the tests: the send returns are fading or
    // muted while their lines clear; the last panic's most bytes zeroed in a block, and in all.
    bool panicking() const;
    uint32_t panic_peak_bytes() const;
    uint32_t panic_bytes() const;
    void audio_reset_name(char* out, size_t n) const {
        size_t i = 0;
        for (; i + 1 < n && i < sizeof audio_reset_name_ - 1 && audio_reset_name_[i]; i++) out[i] = audio_reset_name_[i];
        if (n > 0) out[i] = 0;
    }
    void set_cpu_load(float load) {
        cpu_load_ = load;
        cpu_peak_ = load > cpu_peak_ ? load : cpu_peak_ * 0.999f;
    }
    static constexpr float kCpuGuard = 0.70f;
    uint64_t frame() const { return frame_; }
    bool playing() const { return playing_; }
    int pattern() const { return live_->pattern; }
    int queued() const { return queued_; }
    uint32_t bar() const { return uint32_t((song_step_ > 0 ? song_step_ - 1 : 0) / uint64_t(bar16())); }   // the sounding step's bar
    // SQ13: the project's bar and beat in sixteenths, and the bar in ticks (core/meter.hpp). 4/4: 16, 4, 384.
    int bar16() const { return meter_bar16(live_->meter_num, live_->meter_den); }
    int beat16() const { return meter_beat16(live_->meter_den); }
    double bar_ticks() const { return double(bar16()) * 24.0; }
    float crossfader() const { return xfade_; }
    int undo_depth() const { return undo_->depth(); }
    int redo_depth() const { return undo_->redo_depth(); }
    // The effective (heard) value of a track parameter as last resolved, 0..1.
    float effective(int track, int param) const;
    // Pad pressure state (engine/pressure.hpp), for tests and the view.
    const PadPressure& pressure() const { return *pressure_; }
    // Peak of the last rendered block, both channels.
    float last_peak() const { return last_peak_; }
    // The resolved-parameter cache (TrackRt::Resolved), on by default. Off resolves every track
    // from scratch every block, as before the cache: test_engine_paramcache renders both and
    // compares them bit for bit. Built with -DKERN_RESOLVE_VERIFY=1, every cache hit is checked
    // against a fresh resolve and a stale one aborts.
    void set_resolve_cache(bool on) { resolve_cache_ = on; ++resolve_gen_; }

    // The storage thread's side. The engine pushes a request after copying the live project
    // into storage_project() (save) or before the thread fills it (load); while one is in flight
    // the audio thread does not touch storage_project().
    SpscRing<StorageRequest, 8> to_storage;
    SpscRing<StorageResult, 8> from_storage;
    Project& storage_project() { return *storage_; }
    void storage_restore_saved_sound(const Project& p) { capture_saved(p, *alt_saved_); }
    void restore_startup_saved_sound(const Project& p) { capture_saved(p, *saved_); }
    // The set list's preload (LV23): the storage thread reads the next entry into this third
    // buffer while a song plays (StorageOp::Preload); the audio thread leaves it alone while that
    // read is in flight, and swaps it with storage_ when NEXT takes it (storage_engine.cpp).
    Project& preload_project() { return *preload_; }
    const Project& stage_project() const { return *stage_project_; }
    // Written by the storage thread after every set list read, edit and Opened note.
    Seqlock<SetListData> setlist;
    // Written by the storage thread, read by the audio thread at publish (storage_engine.cpp).
    Seqlock<ProjectListData> project_list;
    Seqlock<ProjectStageList> project_stage_list;
    // The preset list of one machine (engine/preset_store.hpp), written by the storage thread after
    // every scan, save, rename and delete; the audio thread copies it when it changes.
    Seqlock<PresetListData> preset_list;
    Seqlock<FxUserLibrary> fx_user_lib;   // FX7b: the user effect presets (engine/fx_user_store.hpp), by the storage thread
    // FAV and RECENT (core/favourites.hpp; 14 §7): written by the audio thread when they change,
    // read by the storage thread, which writes KERN-DATA/Favourites.txt. set_favourites before the
    // audio starts (the file read at start-up).
    Seqlock<Favourites> favourites;
    void set_favourites(const Favourites& f);
    // The learned MIDI controllers (core/midi_learn.hpp, SM20): the same way, KERN-DATA/MidiMap.txt.
    Seqlock<midi_learn::Map> midi_map;
    void set_midi_map(const midi_learn::Map& m);   // before the audio starts: the file read at start-up
    const midi_learn::Map& midi_map_now() const { return map_; }   // tests
    const Favourites& favourites_now() const { return fav_; }   // tests
    // Preset requests (PresetScan, Save, Rename, Delete) and their answers have rings of their own:
    // the storage thread serves them when no project request waits, and they never hold up, or
    // wait behind, a project's save or load.
    SpscRing<StorageRequest, 8> to_presets;
    SpscRing<StorageResult, 8> from_presets;
    SpscRing<PreviewRequest, 4> to_preview;
    SpscRing<PreviewResult, 4> from_preview;
    std::atomic<uint32_t> preview_wanted_token{0};
    // SAMPLER samples (15 SP6, storage_samples.cpp / samples_engine.cpp): the folder being browsed,
    // written by the storage thread; requests and the zones an assign loaded, on rings of their own.
    Seqlock<SampleListData> sample_list;
    SpscRing<StorageRequest, 8> to_samples;
    SpscRing<SampleResult, 4> from_samples;
    // One kit transfer at a time. Request/result rings transfer exclusive ownership.
    struct KitTransfer {
        KitFile file{};
        uint8_t slots[129]{};
        uint32_t serials[129]{};
    } kit_transfer;
    // MIDI out: the audio thread's messages for the MIDI outputs (MidiMsg::dest), written there by
    // the surface thread. The clock (engine/midiclock.cpp) and the MIDI machine's notes and CCs
    // (machines/midi.hpp, through midi_port_).
    MidiOutbox midi_out;
    // Ordinary MIDI messages dropped because midi_out was full (the surface
    // thread fell behind or is gone). Tests and the log.
    uint32_t midi_dropped() const;
    // The main thread, at exit (SM10): asks the audio thread to end every note a MIDI track holds, then
    // waits (up to `ms`) until it has; the caller lets the surface thread flush before it stops.
    // True when the audio thread did it. No new Note On is sent after.
    bool midi_exit_request(int ms);
    // Audio thread. Panic (STOP twice): All Notes Off (CC 123) and All Sound Off (CC 120) on all 16
    // channels, DIN and USB, then a Note Off for every note a MIDI track holds.
    void midi_panic();
    // The clock mode (kClockInternal ..): set before the audio starts (session.cfg); the storage
    // thread reads clock_mode() to keep session.cfg in step with a change on the panel.
    void set_clock_mode(int mode);
    int clock_mode() const { return clk_mode_pub_.load(std::memory_order_relaxed); }
    // CLICK OUT (kClickOutMain ..; commands.hpp, LV26): set before the audio starts (session.cfg);
    // the storage thread reads click_out() to keep session.cfg in step. An engine alone (tests, the
    // headless render) starts at MAIN; the rig's default 3/4 comes from Storage.
    void set_click_out(int mode);
    int click_out() const { return click_out_pub_.load(std::memory_order_relaxed); }
    // "Start in CLIP" (LV28, Cmd::StartInClip): a session setting the surface reads from the view
    // (EngineView.start_clip) to open in CLIP; the storage thread keeps session.cfg in step.
    void set_start_clip(bool on) {
        start_clip_ = on ? 1 : 0;
        start_clip_pub_.store(start_clip_, std::memory_order_relaxed);
    }
    bool start_clip() const { return start_clip_pub_.load(std::memory_order_relaxed) != 0; }
    // SETTINGS (docs/concept/23-settings.md, engine/settings_engine.cpp). The rig's settings that
    // had no field: kRigInput .. kRigTheme, each the index of its value (core/settings.hpp). Set
    // before the audio starts (session.cfg); Cmd::Setting changes them; the storage thread reads
    // rig() to keep session.cfg in step and to set the backlight.
    static constexpr int kRigInput = 0, kRigBuffer = 1, kRigBrightness = 2, kRigTheme = 3, kRigPadCurve = 4,
                         kRigPadFloor = 5,   // PADS (WM9): CURVE, MIN VEL
                         kRigMidiIn = 6, kRigMidiThru = 7,   // MIDI IN, MIDI THRU (SM14, SM22)
                         kRigMidiChan = 8,                  // MIDI CH (MI8)
                         kRigXfCurve = 9, kRigCueOut = 10,   // AUDIO (LV38, AU9): XF CURVE, CUE OUT
                         kRigMidiDelay = 11, kRigMidiOffset = 12,   // MIDI DELAY, CLOCK OFFSET (SM12, SM5)
                         kRigResume = 13,                 // RESUME AFTER RESTART (LV32)
                         kRigSaver = 14, kRigSaverTime = 15,   // SAVER, SAVER TIME (UI35)
                         kRigRender = 16,                 // RENDER: the cores that render tracks (AU6)
                         kRigAudition = 17,               // AUDITION: a preset load plays a note while the track is silent (SN14b)
                         kRigUpdChannel = 19,             // UPDATES: the release channel, STABLE or DEV (54-online-update.md)
                         kRigKeepIns = 18,                // KEEP INSERTS: a preset load leaves the track's inserts alone (FX7b)
                         kRigCount = 20;
    void set_rig(int which, int value);
    static int rig_setting(int which);   // the settings::Id of kRig* `which`
    int rig(int which) const {
        return which >= 0 && which < kRigCount ? int(rig_pub_[which].load(std::memory_order_relaxed)) : 0;
    }
    // EXPORT (SM26, docs/concept/35-export.md; engine/export_engine.cpp). The audio thread asks the
    // storage thread for a render on an engine of its own (the transport stopped, Cmd::Setting
    // kExGo); the worker writes `export_status` and the view shows it. The choices are the rig's,
    // for the session: source, format, stems, MIDI file (core/settings.hpp kExSource ..).
    ExportStatus export_status;
    // An offline engine's notes (engine/export.cpp): called from render() for each note the
    // sequencer plays on an audible track, at its song tick (96 to the quarter) and its length in
    // ticks (0: no gate), and when the tempo changes. Not for the live engine.
    struct ExportSink {
        void (*note)(void* user, int track, int machine, uint8_t note, uint8_t velocity, double tick, double len);
        void (*tempo)(void* user, double tick, float bpm);
        void* user;
    };
    void set_export_sink(const ExportSink* s) { export_sink_ = s; }
    // Per-track stems and the mix before the master chain (machines/buses.hpp set_export_taps).
    void set_export_taps(float* stems, float* pre_l, float* pre_r);
    const mach::PolyWerkTables* werk_tables() const { return werk_tables_; }
    // WM1: the key a new empty project takes, the open one's (storage thread).
    uint32_t key_last() const { return key_pub_.load(std::memory_order_relaxed); }
    // Main thread, after the audio device opened: what this start runs with (the next-start rows'
    // running value). buffer: settings::buffer_index, or -1 for a period outside the list.
    // buffer_frames: the output buffer the device gave (period x periods), what MIDI DELAY's AUTO waits
    // for (SM12); 0 (an engine without a device: tests, the simulator) leaves AUTO at no delay.
    void set_running_audio(int input_on, int buffer, uint32_t buffer_frames = 0) {
        run_input_ = uint8_t(input_on ? 1 : 0);
        run_buffer_ = uint8_t(buffer < 0 ? 254 : buffer);
        out_buffer_frames_ = buffer_frames;
        midi_delay_set();
    }
    // AU6 (docs/concept/49-render-workers.md): the render pool, started by main before the audio device
    // (RenderPool::start). `setting` is the RENDER row: 0 1 CORE (no helpers; the pool is not used),
    // 1 AUTO (the helpers run while the set is heavy), 2 and 3 (they run whenever two tracks have work).
    // Null or 0: the audio thread renders every track alone, as it did. Not for an engine that renders
    // off the audio thread (EXPORT's, the tests'): those never get a pool.
    void set_render_pool(RenderPool* pool, int setting);
    // What the pool did, for the log (any thread, relaxed): blocks rendered, blocks the helpers shared,
    // and the highest and mean sum of the tracks' job times (ns, as measured) over the blocks since the last call.
    struct RenderStats {
        uint64_t blocks = 0, shared = 0, groups_shared = 0;   // groups_shared: blocks the group buses' inserts shared
        uint32_t jobs_max = 0;   // most jobs in a block
        uint64_t job_ns_sum = 0, job_ns_max = 0;
    };
    RenderStats take_render_stats();
    // Storage thread: the system readings (SysInfo) for the view; never blocks the audio thread.
    void publish_sysinfo(const SysInfo& s) { sys_box_.write(s); }
    // Storage thread: bumped by Cmd::Setting kWantReadings while the panel shows SETTINGS.
    uint32_t readings_wanted() const { return want_seq_.load(std::memory_order_relaxed); }
    // Storage thread: the card updater (SE7/SE10, docs/concept/54). take_update_request() hands over, once, the
    // command the audio thread accepted (settings::kUpdReq*, 0 none). request_update_restart(): INSTALL or
    // PREVIOUS was agreed and kern-update has written the request; main ends the engine with status 11 and
    // kern-launch swaps the build.
    int take_update_request() { return int(upd_req_.exchange(0, std::memory_order_acq_rel)); }
    void request_update_restart() { upd_restart_.store(true, std::memory_order_release); }
    void update_restart_failed() { upd_failed_.store(true, std::memory_order_release); }
    bool update_restart_requested() const { return upd_restart_.load(std::memory_order_acquire); }
    // Audio thread, before render(): the device's output count. Under 4 the click plays as MAIN.
    void set_out_channels(int n) { out_channels_ = n; }
    // Audio thread, before each render(): the audio input's block, interleaved L R, `frames` of
    // render()'s; nullptr when the device has none (RESAMPLE's INPUT, engine/resample.cpp). Valid
    // until render() returns.
    void set_input(const float* stereo);
    // Audio thread, after render(): the click for outputs 3/4 alone, interleaved stereo at its
    // level, for the frames just rendered; nullptr when outputs 3/4 carry just the main mix. The
    // caller adds it to outputs 3/4 (engine/main.cpp) and clamps.
    const float* cue_block() const { return cue_live_ ? click_buf_ : nullptr; }
    // AU9 / LV22: true while any track is on the cue: outputs 3/4 (or 1/2, cue_pair) carry cue_block()
    // alone instead of the main mix plus it. cue_pair: 1 outputs 3/4 (CUE OUT 3/4), 0 outputs 1/2.
    bool cue_solo() const { return cue_solo_; }
    int cue_pair() const { return rig_[kRigCueOut] == 1 ? 0 : 1; }
    // TEMPO GLIDE (kTempoGlideOff ..; commands.hpp, LV29): set before the audio starts
    // (session.cfg); the storage thread reads tempo_glide() to keep session.cfg in step.
    void set_tempo_glide(int mode);
    int tempo_glide() const { return glide_pub_.load(std::memory_order_relaxed); }
    // The tempo playing: the project's, or while a queued project's TEMPO GLIDE runs, the glided one.
    // VariSpeed (SQ9, seqextras.cpp) times it; the ratio is exactly 1 at rest.
    float tempo() const { return (glide_bpm_ > 0.0f ? glide_bpm_ : live_->bpm) * vari_ratio_; }
    // A project change's fade on the tracks (LV29): 1 none, 0 silent around the swap. For the tests.
    float switch_gain() const { return switch_gain_; }
    // Not real-time: the current project's name and whether it has unsaved edits (start-up).
    void set_project_name(const char* name, bool dirty);
    // A project opened at start-up with tracks whose machine this build lacks (core/projfile.hpp
    // ProjectReadNotes): says so in a toast. A load while running says it with its result.
    void missing_machines_toast(int tracks, const char* key);
    void missing_samples_toast(int samples, const char* name);   // 15 SP5: "MISSING <file>"
    void recovery_warning();   // startup fallback or failed exit save; before audio starts
    void earlier_save_warning(int number);
    const char* project_name() const { return proj_name_; }
    bool project_dirty() const { return dirty_forced_ || edit_seq_ != saved_seq_; }
    bool switching() const { return switch_state_ != 0; }
    // D7 (11 §5): kern-launch restarted this engine after a crash in the session. Not real-time:
    // after Storage::startup, before the audio starts. `prev` is the crashed engine's last view
    // (null when it could not be read); when it shows the same project, its tempo, pattern, launch
    // quantization, mutes, solos and crossfader carry over. The transport stays stopped: PLAY
    // resumes. `autosave`: start-up reopened the newest autosave.
    void restart_after_crash(const EngineView* prev, bool autosave);
    bool restarted() const { return restarted_; }

private:
    void handle(const Command& c);
    void perf_command(const Command& c);   // conditions, retrigs, micro, ARP, chain
    void sequence(int frames);
    void fire_step(int k, int frame, double abs_frame, double next_abs_frame);
    // SQ11: the engine frame (fractional) where track t plays the point `x` ticks into the cycle:
    // the straight line moved by the playing pattern's swing at the track's share. The block's
    // t0 and ticks a frame are sequence()'s (seq_t0_, seq_tpf_).
    double track_line(int t, double x) const;
    double track_swing_depth(int t) const;   // ticks the swung note moves on this track
    void swing_sync();                       // master[kMSwing] <-> the playing pattern's swing
    void swing_reset();                      // a new project: the knob takes its pattern's swing
    void schedule_trig(int t, const Step& s, int frame, bool live, uint8_t note, uint8_t velocity);
    void resolve_track(int t);
    void resolve_base(int t);                     // TrackRt::rc from every input but LFO and pressure
    bool resolve_fresh(int t) const;              // rc's key still matches the inputs
    void resolve_dirty() { ++resolve_gen_; }      // an input of every track's rc may have changed
    void dispatch_events();
    void trigger_machine(int t, uint8_t note, uint8_t velocity, uint8_t flags, uint32_t gate, uint32_t frame, bool held);
    void poly_make_room(int t, uint8_t note);
    void master_prepare();
    void apply_machine(int t);
    void all_notes(bool kill);
    // A sounding machine faded out over kCutFrames and then killed, instead of a hard cut: a
    // kill under a held bass was a step the size of the note (+27 dB of splatter).
    static constexpr int kCutFrames = 2 * kBlock;
    void cut(int t, mach::Machine* m);
    void fade_rise(TrackRt& r, float* l, float* rr, int frames);
    void cut_now(int t);                                 // the fade's end, or a project swap
    void werk_idle(int t);                               // POLYWERK left and silent: its synth back to the pool
    void sub_idle(int t);                                // the same for SUBWERK
    void werk_retry(int t);                              // a Werk track whose pool was full: a synth once one is free
    void fade_cut(int t, float* l, float* r, int frames, float* sl, float* sr);   // the fading machine into the block (sl, sr: a lane's scratch)
    void switch_pattern(int pattern);
    void poll_storage();
    void edit_param(int t, int param, float v, bool absolute);
    void set_track_length(int t, int len, bool turn = false);   // turn: the STEPS knob, one undo step
    void set_track_shape(int t, int len, int speed, int mode, bool turn);   // -1: unchanged (SQ4)
    void shape_command(const Command& c);         // SetTrackSpeed, SetPlayMode
    void set_track_bars(int t, int value, bool turn);
    void gain_reduction(int frames);              // WM15: the limiter's meter, once a block
    void over_block();                            // LV42: what went over 0 dBFS this block (over_flags.hpp)
    OverFlags over_{};
    GrMeter gr_{};   // WM14 BARS: value = bars, or a turn in choices
    // A step of the current pattern written whole (its page taken if need be). False, with a
    // toast, when the step pool is full (SQ3).
    bool step_write(int t, int s, const Step& v);
    void pool_full_toast();
    TrackPattern tp_bars_{};                      // BARS' result (set_track_bars)
    TrackPattern tp_scratch_{};                   // a track's pattern by value, for whole-track edits
    void toast(const char* fmt, ...) __attribute__((format(printf, 2, 3)));
    void undo_toast(bool undo, const UndoInfo& info);   // UNDO's toast names what came back
    // workflow pass: what a knob edits, quantized mutes, tap tempo, count-in, scene capture
    float* edit_slot(int t, int param, int* scene_out = nullptr);
    void mix_edit(int t, int param, float v, bool absolute);
    void mix_reference_command(const Command& c);
    void mix_reference_tick(int frames);
    void mix_reference_view(EngineView& v);
    struct StageSnapshot {
        Section section{};
        int count = 0, kit = 0;
        uint64_t solos = 0;
        float strip[kMaxTracks][6]{};
        float master[kMasterParams]{}, second[kMaster2Params]{}, macro[kMacros]{};
        float x = 0, y = 0;
        bool xy = false;
        uint8_t xy_layout = 0;
        int16_t fx = 0;
        uint8_t amount = 0, kills = 0;
    };
    struct StageState {
        StageSnapshot slot[4], from, to;
        int pending = -1, pattern = -1, left = 0, span = 1;
        bool variation = false, gestures = false, touch_fill = false;
        SongAuto take{};
        uint64_t start = 0;
    } stage_;
    void stage_command(const Command& c);
    void stage_capture(StageSnapshot& dst);
    void stage_land();
    void stage_tick(int frames);
    void stage_view(EngineView& v);
    void stage_clear();
    bool stage_fill() const { return stage_.touch_fill || (stage_.variation && fill_); }
    void mix_reference_clear() { mix_ref_count_ = 0; mix_ref_ramping_ = 0; }
    bool mix_reference_scope(int t);
    float mix_reference_value(int t, int field);
    static constexpr int kMixRefFields = 6;
    float mix_ref_[kMaxTracks][kMixRefFields] = {}, mix_ref_from_[kMaxTracks][kMixRefFields] = {};
    int8_t mix_ref_scope_[kMaxTracks][kMixRefFields] = {};
    int mix_ref_left_[kMaxTracks] = {};
    int mix_ref_count_ = 0, mix_ref_frames_ = 1, mix_ref_kit_ = 0;
    uint64_t mix_ref_ramping_ = 0;
    void queue_flip(bool solo, int t, bool on, int grid);
    void apply_pending(bool all);
    void clear_mutes(bool solo, int lq);         // DELETE + MUTE / SOLO: one command, one toast
    uint64_t next_line_step(int lq = -1) const;   // the song step of the next launch-quantize line
    void tap();
    void countin(int frames);
    void scene_capture(int sc);
    void scene_clear(int sc);
    // Save, autosave and stage checkpoints share a budget of at most
    // kSnapBytes a block (review AU-5: 64 tracks made one block copy ~880 KB); an edit meanwhile
    // starts the copy again, so the file is one moment. `r` goes to the storage thread when the
    // copy is done; storage_ counts as busy from the start.
    static constexpr int kSnapBytes = 128 * 1024;
    // head + tracks, scenes, the patterns' slots (active tracks) and the pool's map, then the step
    // pool in kSnapPoolStages runs of pages (only the pages taken are copied; SQ3)
    static constexpr int kSnapPoolStages = kStepPages / 64;
    static constexpr int kSnapStages = 3 + kSnapPoolStages + 1 + kKits;   // motion lanes, then one kit at a time
    int snap_remaining_ = kSnapBytes;
    void snapshot_to_storage(const StorageRequest& r, int busy_kind);
    void snapshot_step();                         // per block: the next stages, then the request
    bool snapshot_stage(int stage, Project& target); // false if this stage needs a fresh block
    bool stage_needed() const;
    bool stage_ready() const;
    void stage_checkpoint_step();
    void stage_result(const StorageResult& r);
    void stage_reset();
    // projects (storage_engine.cpp)
    void project_command(const Command& c);
    bool storage_push(const StorageRequest& r, int busy_kind);
    void project_result(const StorageResult& r);
    void push_opened();                           // StorageOp::Opened for the project now live
    void swap_in_storage();                       // the loaded project becomes the live one
    void switch_tracks(int frames);               // the block's fade on the tracks (LV29), before them
    void switch_fade(int frames);                 // the fade's state after the block; swaps at silence
    void glide_tick();                            // TEMPO GLIDE toward a waiting project (LV29)
    void glide_plan();                            // its length, once the line is known
    double ticks_to_step(uint64_t song_step) const;   // from this block's start, in ticks
    // D1: a load while playing swaps in at the launch line; UNDO right after a load swaps back
    void project_queue_tick(int frames);          // render(), before sequence(): fade to the line, swap
    double frames_to_step(uint64_t song_step) const;   // from this block's start, at this tempo
    uint64_t project_line() const;                // the first line a queued project can still reach
    void project_cancel(bool quiet);              // drop a queued or reading load
    bool project_undo_back();                     // UNDO right after a switch: the previous project
    void project_wait(const char* name, float bpm, bool back);   // storage_ holds it: wait for the line
    bool storage_free_for(StorageOp op) const;    // refuses ops that would overwrite a held project
    void build_view_projects(EngineView& v);
    // the set list (LV23, storage_engine.cpp)
    void setlist_command(const Command& c);
    void setlist_go(const Command& c);            // SetListNext / SetListGo
    void setlist_tick();                          // render(), after project_queue_tick: list copy,
                                                  // a change that landed, a deferred NEXT, the preload
    void setlist_result(const StorageResult& r);  // Preload and SetListEdit answers
    int setlist_at() const { return sl_landed_ >= 0 ? sl_landed_ : sl_.pos; }
    int setlist_next(int* skipped) const;         // the entry NEXT queues, -1 the end
    void build_view_setlist(EngineView& v);
    // presets (engine/storage_presets.cpp; docs/concept/13-presets.md)
    void preset_command(const Command& c);
    void preset_result(const StorageResult& r);
    void sample_command(const Command& c);        // samples_engine.cpp
    void rack_split(const Command& c);            // Cmd::RackSplit (samples_engine.cpp)
    void sample_result(const SampleResult& r);
    // An assign's or a take's zones onto its track (samples_engine.cpp): how many were placed, -1
    // when the track plays no samples (any more).
    int sample_place(const SampleResult& r);
    // RESAMPLE (engine/resample.cpp, docs/concept/22-resample.md).
    void resample_command(const Command& c);     // Cmd::Resample, Cmd::ResampleSet
    void resample_block(const float* out, int frames, double st0);   // after jam_block
    void resample_result(const SampleResult& r);  // the take's answer (SampleResult::audition 2)
    void build_view_resample(EngineView& v);
    void rs_arm_target(int t);
    uint8_t rs_destination(int t) const;
    uint8_t rs_current_target() const;
    bool rs_file_only_ = false;
    uint8_t rs_destination_ = kTakeFile, rs_machine_ = 0;
    SampleMap rs_map_{};
    // The INPUT LOOPER (engine/input_looper_engine.cpp, docs/concept/31-input-looper.md).
    void il_command(const Command& c);            // Cmd::InLooper, Cmd::InLooperSet
    void il_block(float* out, int frames, double st0);   // after the mixer: the loop into the mix
    void build_view_il(EngineView& v);
    int rs_tap_track() const;                     // the track whose bounce tap is filled, -1 none
    int rs_bar_line(double st0, int frames) const;   // a bar line's frame in the block, -1 none
    void rs_end(bool drop);                       // the take ends (drop: deleted, not loaded)
    void sample_result_assign(const SampleResult& r);
    // A preset's samples (13 §3; samples_engine.cpp): asks the storage thread for them when the
    // track should take them (preset_sample_wanted) and has other ones; one request out at a time,
    // the newest waiting one sent when the last answer is in.
    bool preset_samples(int t, const Preset& pr, bool factory);   // true: a file was asked for
    // SN14b: a preset load or pick plays one note at the track's NOTE when the track is not playing its
    // pattern (rig AUDITION); after a sample request, when the file is in (sample_result_assign).
    void preset_audition(int t);
    void preset_preview_capture(PreviewSound& out, int track);
    void preset_preview_begin(int track);
    bool preset_preview_request(int track, const Track& candidate, const Preset& preset, int index,
                                int machine = -1, int factory = 0);
    bool preset_preview_enqueue();
    void preset_preview_poll();
    void preset_preview_command(const Command& c);
    void preset_preview_output(int frames);
    void preset_preview_clear();
    void preset_samples_send();
    struct PadCache {
        uint32_t serial = 0;
        int kit = -1;
        PadVoice mix[128]{};
        KitSwap swaps[128]{};
        XpadShape shapes[129]{};
        KeyPerformance performance{};
    };
    PadCache pad_cache_[kMaxTracks]{};
    struct XpmListen {
        int track = -1, entry = -1, next = -1, pattern = 0;
        uint32_t gen = 0, serial = 0;
        uint64_t hit = 0, lease = 0;
        uint8_t slot = 0;
        float gain = 1;
    } hear_;
    bool rs_instrument_ = false, ed_slice_kit_ = false, ed_slice_remix_ = false;
    uint32_t rs_instrument_edit_ = 0, ed_slice_edit_ = 0;
    int sample_free_track(int source) const;
    bool sample_instrument(const SampleResult& r, int dst, bool sliced, bool remix=false);
    bool kit_busy_ = false, kit_invalid_ = false;
    int kit_target_ = -1;
    // sample_busy_ permits one outstanding assignment. Hold its original destination
    // on the audio thread, separately from any sound waiting for the next bar.
    struct SampleTarget {
        uint32_t project;
        int track, kit, machine;
        SampleMap map;
    } sample_target_{};
    uint32_t sample_project_ = 0;
    void sample_target_set(int track);
    bool sample_target_matches(const SampleTarget& target, int track) const;
    struct PendingSound {
        bool waiting = false, ready = false, cancelled = false;
        int track = -1, kit = -1;
        SampleTarget target{};
        double due = 0;
        SampleResult result{};
    } pending_sound_;
    void xp_bar(int frames);
    void xp_kit_command(const Command&);
    void xp_kit_result(const SampleResult&);
    int swap_note_ = -1, swap_lo_ = 0;
    uint32_t swap_parent_ = 0;
    uint8_t last_pad_[kMaxTracks]{};
    const SampleData* xp_sound(int track, bool preview = false) const;
    void xp_command(const Command&);
    void xp_cancel();
    void xp_result(const SampleResult&);
    void xp_map(int track, SampleMap&);
    void xp_tick();
    void xp_view(EngineView&);
    XpadEdit* xp_edit(int track, int note, bool create);
    void sample_poll();                           // every block: the list's new copy
    void preset_poll();                           // the list's copy; a scan when the machine changes
    void preset_load(int t, const Preset& pr, int index);
    uint8_t preset_fx_fit(int t, const mach::FxSlot (&orig)[kTrackInserts]);   // 13 §8: the FX budget on a load
    void preset_browse_end(bool keep);
    bool preset_list_ok(int t);                   // the list is track t's machine's (else asks for it)
    int preset_index_of(int t) const;             // the track's preset in the list, -1 none
    int preset_next(int from, int dir, bool category) const;   // - / + from entry `from` (-1 none)
    bool preset_quiet(int t) const;               // LV27: playing and audible: the jog only moves the cursor
    void build_view_presets(EngineView& v);
    void build_view_samples(EngineView& v);
    void build_view_wave(EngineView& v, const SampleData& d, int slot);
    // SAMPLE EDIT (sample_edit.cpp, docs/concept/32): the page's rig state, the request to the
    // storage thread and its answer (SampleResult::audition 3).
    void sample_edit_command(const Command& c);
    void sample_edit_result(const SampleResult& r);
    void build_view_edit(EngineView& v) const;
    int ed_amount_now() const;
    // the machine browser (storage_presets.cpp; 14 §7 MR6): a machine picked inside the browse,
    // FAV and RECENT
    void browse_machine(int t, int machine, int factory);
    void fav_command(const Command& c);
    void fav_publish();                           // after a change: Engine::favourites, for the card
    // the project as saved (D4)
    void capture_saved(const Project& p, SavedSound& s);
    float saved_param(int t, int param, bool* is_default = nullptr) const;   // what RestoreParam sets
    float saved_fx_value(int t, int addr, bool* is_default = nullptr) const;   // FX4b: an insert parameter as saved
    void restore_command(const Command& c);
    void restored(uint8_t kind, int track, int param);
    float tick_frames() const;
    float step_frames() const { return 24.0f * tick_frames(); }
    int master_length() const { return pattern_master_length(*live_, live_->pattern); }
    uint32_t rand();
    // performance depth (engine/perform.cpp)
    struct Pend;
    // SEQUENCER EXTRAS (engine/seqextras.cpp, docs/concept/41): EUCLID, COPY RANGE, MUTE STATES, MOD,
    // TEMPO RAMP, VARISPEED and LIVE RND.
    void seq_extras_command(const Command& c);
    void lock_command(const Command& c);          // LOCK (SQ9a): the sound stashed in scene 8
    void tempo_ramp_tick(int frames);       // each block: the ramp's tempo
    void tempo_ramp_stop();
    void vari_apply();                      // the ratio and every voice's pitch
    void mute_state_command(const Command& c);
    void seq_extras_reset();                // RESET PERFORM and a project swap: VariSpeed, LIVE RND, a ramp
    float vari_ratio_ = 1.0f;               // 2^(vari_ / 120)
    int vari_ = 0;                          // tenths of a semitone
    uint8_t live_rnd_[kMaxTracks] = {};     // N 1..16, 0 off
    uint32_t live_seed_[kMaxTracks] = {};
    bool tramp_on_ = false;
    float tramp_from_ = 0.0f, tramp_to_ = 0.0f, tramp_set_ = 0.0f;   // set: the tempo the ramp last wrote
    double tramp_total_ = 0.0, tramp_done_ = 0.0;                      // in ticks
    float mod_value(const Mod& m, float bars, const TrackRt& r, uint32_t seed) const;   // SQ6 (engine.cpp)
    void lock_jitter(Lock* locks, int n, int rnd);   // SQ5 LOCK RND (perform.cpp)
    void lock_glide_start(int t, const Pend& e);          // SQ5 LOCK GLIDE (perform.cpp)
    // `step` / `pat`: where the trig is, for ENERGY's fixed draws (-1: not a pattern step).
    void eval_trig(int t, const Step& s, uint32_t loop, double at_abs, int step = -1, int pat = -1);
    // ENERGY and TRANSPOSE (the STRATA port, engine/moves.cpp): live moves that never write the
    // pattern, are not saved and are not undone.
    void moves_command(const Command& c);
    void perform_reset_command(const Command& c);   // RESET PERFORM (LV30, moves.cpp)
    TrackPattern music_groove_{};   // volatile groove clipboard, local to this engine session
    void music_create(const Command& c);
    void quantize_command(const Command& c);        // Quantize, Humanize (SQ17, quantize_engine.cpp)
    void perform_reset_now();                       // ... lands: every overlay to neutral
    // The note a drum pad plays track t with (LV31, EngineView.pad_note): a new trig's note, its
    // TRANSPOSE parameter added (record.cpp).
    int pad_note(int t) const;
    bool energy_drops(int t, const Step& s, int step, int pat) const;   // a trig thinned out
    uint8_t energy_prob(uint8_t prob) const;                             // lifted above rest
    void energy_fill(int t, int len, int step, int pat, uint32_t loop, double at_abs);
    int moved_note(int t, int note) const;   // TRANSPOSE on a melodic track's note, held to 0..127
    // The PERFORM bank and 8 scenes (the STRATA port, engine/perform_bank.cpp; core/macros.hpp).
    void bank_command(const Command& c);     // ScenePick, MacroSet, MacroLearn, MacroClear, MacroAuto
    void macro_auto();                       // WM13: AUTO MACROS (perform_bank.cpp)
    void scene_pick_now(int side, int slot);
    // Learning: a parameter about to be turned while a macro learns. False: the macro has its
    // four targets and the turn is refused. `cur` is the value before the turn.
    bool learn_touch(uint8_t track, uint8_t param, float cur);
    float* learn_value(uint8_t track, uint8_t param);   // where (track, param) is edited now
    void learn_end(bool keep);
    void learn_reset() { learn_macro_ = -1; nlearn_ = 0; }
    // Note repeat (the STRATA port, engine/rolls.cpp): one roll per track on the arp clock.
    void roll_command(const Command& c);
    void roll_run(int frames);                    // before arp_run: the same block of the clock
    void roll_panic();
    int repeat_grid(int div) const;               // ticks a beat repeat waits to engage on
    // JAM REC (the STRATA port, engine/jamrec.cpp): the set to a WAV through the storage thread.
    void jam_command(const Command& c);
    // The panic (engine/panic.cpp): STOP twice, after the transport's own stop.
    void panic(bool playing_on = false);
    void panic_play();                            // Cmd::Panic: the panic that keeps playing
    void jam_block(const float* out, int frames);   // the finished block, after the clamp
    // MIDI clock (the STRATA port, engine/midiclock.cpp).
    bool clock_refuses(const Command& c);         // the panel's transport and tempo while following
    void clock_command(const Command& c);
    // MIDI in (engine/midi_in.cpp, SM14, SM22): a channel message from a keyboard or controller.
    void midi_in_command(const Command& c);
    void midi_push(const MidiMsg& m);   // into midi_out; a full ring counts a drop
    // MIDI timing (SM12, SM5; engine/midi_delay.cpp). The machines' and the clock's messages wait in
    // a line of their own until they are due (MIDI DELAY, CLOCK OFFSET), then go to midi_out in
    // order. Audio thread.
    enum : int { kMidiStreamNotes = 0, kMidiStreamClock = 1 };
    struct MidiHeld {
        MidiMsg m;
        uint64_t due;   // the frame it leaves at
    };
    static constexpr uint32_t kMidiHold = 256;   // per line; a full line sends at once, in order after what waits
    void midi_emit(const MidiMsg& m, int stream);
    void midi_release(uint64_t until);           // every message due before `until`, in order
    void midi_delay_set();                       // the frames, from the rig and the output buffer
    void midi_kill_all();
    void midi_exit_now();                        // Cmd-less: the exit's Note Offs (midi_exit_request)
    MidiHeld midi_hold_[2][kMidiHold];
    uint32_t midi_hold_head_[2] = {0, 0}, midi_hold_tail_[2] = {0, 0};   // running counts
    uint32_t midi_delay_frames_[2] = {0, 0};
    uint32_t out_buffer_frames_ = 0;             // the device's output buffer (set_running_audio)
    bool midi_bypass_ = false;                   // a panic or the exit: no waiting
    std::atomic<uint8_t> midi_exit_{0};          // 1 asked (main thread), 2 done (audio thread)
    bool midi_exiting_ = false;                  // after the exit's Note Offs: no new notes
    bool midi_bus_closed_ = false;               // the mute bus has the MIDI tracks silent (SM11)
    void midi_in_release(int ch);   // the notes MIDI in holds on a channel (-1: all) end
    bool set_merges_ = false;              // a SetParam in flight is a controller's: its moves join one undo step
    uint8_t midi_in_held_[16][128] = {};   // track + 1 of the note a key started, 0 none
    uint8_t midi_in_count_[kMaxTracks][128] = {};   // keys down (on any channel) on a track's note: the off goes at the last
    void midi_in_end(int ch, int note);    // a key up: the track's note ends when no other channel holds it
    uint16_t midi_in_pedal_ = 0;           // bit ch: the sustain pedal is down on channel ch (CC 64 >= 64)
    uint64_t midi_in_sus_[16][2] = {};     // keys let go while the pedal was down: their off waits for it
    // MIDI learn (engine/midi_learn.cpp, SM20; core/midi_learn.hpp): a control change that is bound
    // turns its knob; with learn on, a knob picked on the panel (Cmd::MidiLearn) takes the next one.
    void midi_in_pressure(int track, int v, bool wheel = false);   // mod wheel, channel pressure: the track's pad pressure
    void midi_learn_command(const Command& c);
    bool midi_learn_cc(int ch, int cc, int mode);   // true: a knob was waiting and took this controller
    void midi_learn_apply(const midi_learn::Target& t, int v, int turn);
    void midi_learn_publish();
    void midi_learn_name(const midi_learn::Target& t, char* out, size_t n) const;
    midi_learn::Map map_{};                // the bindings (the rig's, KERN-DATA/MidiMap.txt)
    uint8_t learn_state_ = 0;              // midi_learn::kState*: not kept, off at every start
    midi_learn::Target learn_tgt_{};       // the picked knob while learn_state_ is kStateWaitCc
    int16_t learn_hint_cc_ = -1;           // the last unbound controller that got the "touch a knob" toast
    void clock_block(double st0, int frames);     // after sequence(): F8 on every 4th tick, FA/FB/FC
    void clock_send(uint8_t a, int n = 1, uint8_t b = 0, uint8_t c = 0);
    void clock_seek(int32_t sixteenths);          // SONG POSITION followed (SM5): the pattern's step, the song's tick
    bool clock_arriving() const;
    void push_pend(const Pend& e);
    void drain_pending(int frames);
    void clear_pending();
    int boundary_target(int* slot, int64_t at = -1) const;   // the pattern the next cycle plays (-1: same),
                                                // its chain slot; `at` = that cycle's first song step
    // launch quantization (CONTROL-MAP): queued patterns, STOP ALL, quantized mutes on one grid
    bool launch_due(uint64_t song_step, int lq = -1) const;   // song_step on the grid (lq -1: project's)
    int launch_target(uint64_t song_step) const {   // queued pattern landing at song_step inside a cycle
        // A chain jump keeps to the pattern's end, NEXT's (WM4) lands on the line as a queue does.
        return queued_ != 255 && (chain_jump_ < 0 || chain_jump_line_) && launch_due(song_step) ? queued_ : -1;
    }
    int launch_quantize_steps() const;
    void stop_all_now();
    void snap_xfade(float v);   // the morph jumps (scene snap, the screen): the fader picks up
    void boundary_switch();                     // at the cycle's end: queued pattern or the chain's next
    void arp_key(int t, uint8_t note, uint8_t vel, bool on);
    void arp_stop(int t);
    void arp_run(int frames);
    void arp_latch(int t, bool on);
    void arp_resync(double clock);                // the arp clock jumps (play from top): hits onto its grid
    void arp_panic();                             // every arp stops, latched chords forgotten
    void chain_edit(int op, int a, int b, int param = 0);
    // CLIPS and FOLLOW ACTIONS (engine/clips.cpp, docs/concept/30-clip-launch.md, LV37 / WM17)
    static constexpr uint8_t kClipRefStopped = 255;   // clip_ref_: silent (a follow action's STOP)
    static constexpr uint8_t kClipRefHome = 254;      // clip_qref_ only: back on the playing pattern's row (a gate's release)
    bool clip_follow_held(int t) const { return recording_ && rec_mode_ != 0 && t == rec_target(); }   // CL11: a take waits for the hand
    void clips_clear();                          // every track back on the playing pattern's row, queues dropped
    void clips_home();                           // the same, but the queued launches stay
    // CL2: the pattern whose clip track t plays, which is the one its edits and its recording address: the
    // playing pattern's, or the row a launch or a follow action moved the track to. A stopped track edits the
    // playing pattern's clip.
    int edit_pat(int t) const {
        const uint8_t r = clip_ref_[t];
        return r == 0 || r == kClipRefStopped ? int(live_->pattern) : int(r) - 1;
    }
    bool clips_away() const {                    // a track plays another row's clip, or is stopped
        for (int t = 0; t < kMaxTracks; t++) if (clip_ref_[t] != 0) return true;
        return false;
    }
    void clips_step();                           // a step line, before the tracks: launches, follow actions
    void clip_land(int t, uint8_t ref);          // track t's clip starts (ref as clip_ref_)
    bool clip_change_next(int t) const;          // track t's clip changes at the next line
    void clip_command(const Command& c);         // ClipLaunch
    void follow_command(const Command& c);       // FollowSet
    void clip_edit_command(const Command& c);    // ClipCopy / ClipClear (CL9)
    void build_view_clips(EngineView& v, int sel);
    // SQ10 / SQ7 (engine/song.cpp, docs/concept/21-kits-and-sections.md)
    void kit_sync();                             // the playing pattern's bank's kit becomes live
    void kit_command(const Command& c);          // KitSet
    void section_command(const Command& c);      // SectionSet, SectionCapture, SectionClear
    void section_enter(int slot);                // the chain starts `slot`: its repeats, its state
    void section_capture(Section& s) const;      // the state now
    // Performing a song (WM3-WM5, song.cpp): the hand wins over the sections, HOLD, NEXT, BACK TO
    // SONG, ramps, ARR REC.
    void chain_land(int slot);                   // a slot starts (a jump or the chain's next): HOLD ends
    void section_apply(const Section& s, uint32_t ramp_steps);   // the fields the hand leaves to the song
    void song_command(const Command& c);         // Cmd::Song
    bool song_live() const;                      // the chain plays: a hand move holds its field
    void hand_take(uint8_t fields);              // kSec*: the hand moved these
    void hand_mute(int t);                       // the hand moved track t's mute (or queued it)
    void hand_clear();                           // every field back to the song (PLAY from the top)
    void song_back_now();                        // BACK TO SONG at its line
    void ramp_step();                            // a step of the playing section's ramps
    void arr_cycle();                            // ARR REC: a pattern starts (take or begin)
    void arr_end();                              // ARR REC: the take ends (one undo step)
    void build_view_hand(EngineView& v);
    void saved_kit_follow();                     // saved_'s live part becomes the live kit's
    void build_view_song(EngineView& v);
    void step_field(const Command& c);
    void note_edit(const Command& c);            // the note grid's one-note edit (noteedit.cpp, SQ15)
    void build_view_perf(EngineView& v, int sel);
    // effects FX4 (fx_engine.cpp): the panel's slots in the view; the returns as heard (the
    // freeze and the send throw's feedback ride on a slot of return A, SPACE's FREEZE)
    void build_view_fx(EngineView& v);
    void fx_listen_command(const Command& c);
    void fx_listen_tick(int frames);
    void fx_listen_clear();
    int fx_listen_slot_ = -1, fx_listen_track_ = -1, fx_listen_group_ = 0;
    int fx_listen_frames_ = 0;
    void fx_preset_command(const Command& c, mach::FxSlot& slot, uint8_t where);   // FX7 (fx_engine.cpp)
    const Step* view_step_ = nullptr;   // build_view: the selected track's held (or playing) step, for build_view_fx
    bool rec_motion_fx_turn(int t, int addr, int detents, float size);   // FX4b (record.cpp)
    mach::FxSlot fx_heard_insert(int t, int k) const;   // FX4b: a track's insert with the locks, scene and macros on its bytes
    void fx_slot_command(const Command& c, mach::FxSlot& slot, uint8_t where);   // FX6: Cmd::FxSet held to the budget
    void fx_return_heard(int k, mach::FxSlot& s) const;
    void group_command(const Command& c);   // FX11: Cmd::GroupSet
    void mastering_command(const Command& c);   // SN10 / SN11: Cmd::MasteringSet
    void choke_command(const Command& c);       // SN11: Cmd::ChokeSet
    void build_view_mastering(EngineView& v);
    // live recording (engine/record.cpp)
    struct RecPlace { int k; int micro; bool fired; int track_step; };
    void rec_command(const Command& c);
    void rec_arm(bool on, int replace);
    void rec_check_replace();
    void rec_end_pass();
    void rec_reset();
    void rec_tick();
    RecPlace rec_place(int t, double pos) const;
    int rec_write(int t, uint8_t note, uint8_t velocity, double pos, bool sounding, int length);
    void rec_note_on(int t, uint8_t note, uint8_t velocity);
    void rec_note_off(int t, uint8_t note);
    void rec_arp_note(int t, uint8_t note, uint8_t velocity, double pos, uint32_t gate);
    void rec_pass_step(int t, int ts);
    bool rec_blocks_early(int t, int npat, int nts, const Step& ns) const;
    bool rec_motion_turn(int t, int param, float v, bool absolute);
    void rec_override(int t, float* v) const;
    void rec_touch(int t);
    void rec_commit(int t);
    void rec_mark(int t, int s);
    int rec_stored_note(int t, int played) const;
    int rec_target() const;                      // the Record To track (rec_to_, or the selected one)
    void rec_length_step();                      // at each grid line: the record length's punch-out
    void build_view_rec(EngineView& v, int sel);
    // CAPTURE (WM11, engine/record.cpp): notes played while not recording, kept for COPY + REC.
    double retro_now16() const { return double(song_step_) - double(next_step_) + tick_ / 24.0; }
    void retro_note(int t, uint8_t note, uint8_t velocity, double pos, double held16, bool open);
    void retro_note_off(int t, uint8_t note);
    void retro_clear() { retro_n_ = 0; }
    void retro_capture();
    struct RetroWindow {
        double now = 0, top = 0, from = 0;
        int first = 0, last = -1, n = 0, b0 = 0, last_bar = 0, bars = 0;
    };
    RetroWindow retro_window() const;
    void retro_track_window(const RetroWindow& w, int t, int& bars, int& start, int& need) const;
    void build_capture_hint(EngineView& v);
    // performance capture (LV34, engine/capture.cpp): lanes for macros, MASTER and the PERF FX.
    void capture_command(const Command& c);      // ClearLocks, ClearMotion, SetMotionRes, LaneTouch
    bool lane_turn(int lane, float v, bool absolute);   // a recording pass: the move is the lane's
    void lane_perf_moved();                      // after Cmd::PerfFx while a pass records
    void capture_block();                        // per block, after sequence(): write and play lanes
    void capture_tick();                         // per block, with rec_tick: untouched lanes end
    void capture_end_pass();
    void rec_group_open();                       // the pass's undo group (rec_touch's first half)
    float lane_heard(int lane, float knob) const {
        return ((lanes_on_ >> lane) & 1u) ? lane_val_[lane] : knob;
    }
    int capture_slot() const;                    // where the playhead is, in lane slots
    void build_view_capture(EngineView& v);
    // song automation (SQ14, engine/songauto.cpp): knob lines over the chain.
    struct AutoRec { int8_t target; uint8_t touched; float value; uint64_t last; uint16_t n; AutoPoint s[256]; };
    static constexpr int kAutoRecs = 4;
    static constexpr int kAutoSamples = 256;
    bool auto_where(uint32_t* key) const;        // the playhead on the chain: slot * kAutoPos + position
    void auto_block();                           // per block: the lines heard now (before the pattern's lanes)
    void auto_block_rec();                       // a move being recorded is heard over them
    bool auto_turn(int lane, float v, bool absolute);   // AUTO REC: the knob move is the lane's
    void auto_touch(int lane, bool down);        // Cmd::LaneTouch
    void auto_tick();                            // per block: sample the moves, end the ones that rest
    void auto_commit(AutoRec& r, uint32_t key);
    void auto_stop_recs();
    void auto_pushed(int target, const AutoLane& before, bool group);
    void auto_command(const Command& c);         // Cmd::Song kSongAuto*
    void auto_chain_changed(const SongAuto& before);   // a chain edit moved the lines' slots: undo records
    void hand_lane(int lane);                    // a knob moved: the hand's when a line plays it
    void build_view_auto(EngineView& v);

    float rate_ = 44100.0f;
    // Bumped wherever a resolve input may change (resolve_dirty): every command but the performance
    // moves in Engine::command's list, a project swap, a preset load, a pattern switch, a restore.
    uint32_t resolve_gen_ = 1;
    bool resolve_cache_ = true;
    Project* live_ = nullptr;
    Project* storage_ = nullptr;
    bool storage_busy_ = false;
    UndoRing* undo_ = nullptr;
    TrackRt* tr_ = nullptr;
    MachineBank* bank_ = nullptr;   // every machine instance and the Werk pools (machine_bank.hpp)
    struct MidiPort;                 // the MIDI machines' sink into midi_out (engine.cpp)
    MidiPort* midi_port_ = nullptr;
    mach::Mixer* mixer_ = nullptr;
    Spectrum* spectrum_ = nullptr;   // the visualizer's analysis (UI24)
    // POLYWERK (docs/concept/12 section 3.6-3.7): its synths (bank_'s pool, made in init), lent to
    // the tracks that play it; the wavetables, built by kern-engine's main on a thread of their own
    // (set_werk_tables).
    mach::PolyWerkPool* werk_pool_ = nullptr;   // bank_'s
    const mach::PolyWerkPresets* werk_presets_ = nullptr;   // the 205 factory patches, made in init
    const mach::PolyWerkTables* werk_tables_ = nullptr;
    bool poly_lifted_ = false;   // lift_poly_budget: the bench only
    uint64_t poly_shed_toast_ = 0;   // the frame of the last "voice stolen" toast
    // SUBWERK (docs/concept/12 W6): its synths (1.6 KiB each; the pool is the CPU cap) and its 108
    // factory patches, both made in init.
    mach::SubWerkPool* sub_pool_ = nullptr;     // bank_'s
    const mach::SubWerkPresets* sub_presets_ = nullptr;
    mach::BeatRepeat* repeat_ = nullptr;
    PadPressure* pressure_ = nullptr;            // pad pressure routes (engine/pressure.hpp)
    PerfMix* perf_ = nullptr;                    // performance mixer, kill EQ, looper (engine/perfmix.hpp)
    float perf_phase_ = 0.0f;                    // where in the beat, for the pump and the gate
    int8_t energy_ = 0;                          // ENERGY, -64 .. +64 (core/energy.hpp), 0 rest
    int8_t transpose_ = 0;                       // TRANSPOSE, -12 .. +12 semitones, melodic tracks
    // MUTATE and GEN (engine/vary.cpp; core/vary.hpp, docs/concept/20-mutate-gen.md): a candidate in
    // pattern vary_pat_ on the tracks of vary_mask_, the steps as they were kept for REVERT.
    struct VaryStash {
        TrackPattern orig[kMaxTracks];   // the steps before the first press: REVERT, KEEP's undo BEFORE
        TrackPattern base[kMaxTracks];   // what a MIX or GEN press draws from (orig, or what another
                                         // kind made)
        TrackPattern home[kMaxTracks];   // the candidate as the last press wrote it: EVOLVE ORBIT's centre
    };
    VaryStash* vary_ = nullptr;                  // made in init (332 KiB)
    uint64_t vary_mask_ = 0;                     // tracks holding the candidate, 0 none
    uint8_t vary_kind_ = 0;                      // 1 MUTATE, 2 GEN (EngineView.vary_kind)
    uint8_t vary_mkind_ = 0;                     // the last MUTATE press's MutateKind (EVOLVE uses it)
    GenKey vary_key_{};                          // the key the last press carried (NOTES, EVOLVE)
    uint8_t vary_pat_ = 0;
    uint8_t mutate_amount_ = kMutateAmountDefault, gen_density_ = kGenDensityDefault, evolve_ = 0;
    uint32_t vary_seq_ = 0;                      // draws so far (also the seeds' counter)
    uint64_t evolve_at_ = 0;                     // EVOLVE draws on bar lines at or after this song step
    void vary_command(const Command& c);         // Mutate, Generate, VaryEnd, VarySet
    static bool vary_settles(Cmd type);          // an edit that keeps a candidate first
    void vary_end(bool keep);                    // KEEP (one undo step) or REVERT
    void vary_evolve();                          // fire_step: EVOLVE's bar lines
    uint32_t vary_seed(int t);
    // GEN (SPINE, engine/spine.cpp; core/spine.hpp, docs/concept/50-gen-song.md): a generated song written
    // as a candidate into the patterns spine_block_ .. + sections - 1, one part a track, the steps as they
    // were kept in the stash for REVERT. KEEP is one undo step (and, on CLIP, the chain's appended slots).
    struct SpineState {
        SpineScore score;                              // the draft the panel shows and the candidate holds
        SpineScore hist[kSpineHistory];                // earlier generations, newest first
        TrackPattern orig[kSpineSections * kSpineParts];   // the steps before the candidate, per (section, part)
        uint64_t orig_valid = 0;                       // bit section * 6 + part: orig holds it, the candidate wrote it
        int nhist = 0;
    };
    SpineState* spine_ = nullptr;                      // made in init (about 330 KiB)
    bool spine_have_ = false, spine_cand_ = false;
    uint8_t spine_block_ = 0;                          // the block's first pattern
    uint8_t spine_dial_[kSpineDials] = {60, 40, 50, 40, 30, 0, 20, 30, 0, 0, 1, 4, kSpineTargetAuto, 1};
    uint8_t spine_locked_ = 0, spine_assigned_ = 0;    // part masks: locked, a track the player chose
    uint8_t spine_part_track_[kSpineParts] = {255, 255, 255, 255, 255, 255};
    uint32_t spine_seq_ = 0;
    void spine_command(const Command& c);
    void spine_dial(int dial, int a, bool turn);
    SpineParams spine_params(uint32_t seed) const;     // the dials and the project's key
    void spine_map_tracks();
    int spine_find_block(int sections) const;
    void spine_generate_new(uint32_t seed);
    void spine_redraw();                               // the same seed again, after a dial moved
    void spine_write_slot(int sec, int part);
    void spine_write_all();                            // restore what the candidate wrote, write the draft
    void spine_restore_all();
    void spine_end(bool keep);
    void spine_audition();
    VaryRole track_role(int t) const;
    int8_t key_shift_[kMaxTracks][128] = {};     // the TRANSPOSE a held key started with (its release)
    int8_t learn_macro_ = -1;                    // the macro learning its targets, -1 none
    uint8_t nlearn_ = 0;
    struct LearnHit { uint8_t track, param; float orig; };
    LearnHit learn_[kMacroTargets] = {};
    int8_t pick_side_ = -1, pick_slot_ = -1;     // a ScenePick waiting for the launch line
    struct Roll { bool on; uint8_t note, velocity; double next; };   // next: arp-clock ticks
    Roll roll_[kMaxTracks] = {};
    uint8_t roll_rate_ = 2;                      // RepeatLength::sixteenth
    bool repeat_pitch_ = false;                  // the beat repeat pitched down (BeatRepeat b = 1)
    JamRing* jam_ = nullptr;                     // JAM REC's ring (Engine::init)
    uint64_t jam_frames_ = 0;                    // frames of the running (or last) jam
    uint8_t jam_seen_ = 0;                       // JamRing::State as last seen here
    bool jam_toasted_ = true;                    // its end has been said
    // RESAMPLE (resample.cpp). Settings (the rig's, for the session): SOURCE, LENGTH, START.
    TakeRing* take_ = nullptr;                   // the take's ring (Engine::init)
    float* rs_tap_ = nullptr;                    // the source track's tap: L then R, kBlock each
    // Track freeze is one session-only pattern cache. Audio owns both the metadata and the
    // preallocated planes. The saved source track, automation and notes are never rewritten.
    float* freeze_audio_ = nullptr;
    float freeze_tap_[2 * kBlock] = {};
    static constexpr int kFreezeTriggerMax = kMaxCycle16 * 16;
    static constexpr int kFreezeThawFrames = 128;
    static_assert(kBlock <= 64);   // one bit per sample in freeze_block_trigs_
    uint32_t freeze_triggers_[kFreezeTriggerMax];
    int freeze_trig_count_ = 0, freeze_trig_next_ = 0;
    uint64_t freeze_block_trigs_ = 0;
    uint32_t freeze_capacity_ = 0, freeze_frames_ = 0, freeze_edit_seq_ = 0;
    uint64_t freeze_origin_ = 0;
    uint64_t freeze_switch_frame_ = 0;
    uint64_t freeze_thaw_at_ = 0;
    float freeze_tempo_ = 0.0f;
    float freeze_entry_l_ = 0.0f, freeze_entry_r_ = 0.0f;
    int freeze_from_ = 0, freeze_to_ = -1, freeze_wrap_ = -1;
    int freeze_length_ = 0;
    uint8_t freeze_track_ = 255, freeze_pattern_ = 255, freeze_kit_ = 255;
    uint8_t freeze_thaw_track_ = 255;
    TrackFreezeState freeze_state_ = kFreezeIdle;
    bool freeze_pair_ = false, freeze_use_rs_tap_ = false;
    void freeze_init();
    void freeze_clear(const char* reason = nullptr, int offset = 0);
    void freeze_command(const Command& c);
    bool freeze_command_keeps_cache(const Command& c) const;
    bool freeze_capture_audible(int track) const;
    bool freeze_choke_coupled(int track) const;
    bool track_triggers_duck(int track) const;
    void freeze_block_start();
    void freeze_check_scope(int offset = 0);
    void freeze_cycle_line(int offset);
    void freeze_capture_block(int frames);
    void freeze_replay_duck(int frames);
    bool freeze_suppresses_event(int track, int offset) const;
    bool freeze_active(int track) const { return freeze_state_ == kFreezePlaying && track == freeze_track_; }
    int freeze_tap_track() const { return freeze_state_ == kFreezeCapturing ? freeze_track_ : -1; }
    void freeze_output(float* left, float* right, int frames) const;
    float rs_mix_[2 * kBlock] = {};              // a track's or no input's block, interleaved
    const float* in_ = nullptr;                  // this block's input (set_input), or none
    bool input_present_ = false;                 // the device delivered an input block
    bool input_monitor_enabled_ = false;
    bool input_monitor_dirty_ = false;
    float input_monitor_level_ = 0.4f;            // about -12 dB on the mixer scale
    float input_monitor_pan_ = 0.5f;
    float input_monitor_send_[4]{};
    void input_monitor_command(const Command& c);
    void input_monitor_block(int frames);
    void input_monitor_view(EngineView& v) const;
    float rs_in_peak_ = 0.0f;                    // the input's peak since the last view
    // INPUT LOOPER (input_looper_engine.cpp). Settings (the rig's, for the session); START is RESAMPLE's.
    InputLooper* il_ = nullptr;                  // Engine::init; null when its memory could not be had
    float il_raw_[2 * kBlock] = {};              // the loop's block at unity (an export's source)
    float il_heard_[2 * kBlock] = {};
    uint8_t il_len_ = 0, il_monitor_ = 0, il_level_ = kInLoopLevelDefault;   // FREE, OFF, 127
    uint8_t rs_source_ = kResampleMaster, rs_len_ = kResampleLengthDefault, rs_start_ = kResampleBar;
    uint8_t rs_phase_ = 0;                       // 0 idle, 1 armed, 2 recording, 3 saving
    uint8_t rs_track_ = 0;                       // where the take goes
    uint8_t rs_src_ = 0, rs_take_start_ = 0, rs_take_len_ = 0;   // the take's own settings
    bool rs_grid_ = false;                       // it started on a bar line: it ends on one
    bool rs_ending_ = false;                     // a press asked it to end at the next bar line
    int rs_bars_left_ = 0;                       // on the grid: bar lines until it ends (0 FREE)
    int rs_stop_at_ = -1;                        // this block's frame where it ends
    uint64_t rs_frames_ = 0;                     // frames taken
    uint64_t rs_target_ = 0;                     // off the grid: its length in frames, 0 FREE
    float rs_bar_frames_ = 0.0f;                 // a bar at the take's tempo (the view's bars)
    // MIDI clock (midiclock.cpp).
    uint8_t clk_mode_ = 0;                       // kClockInternal ..
    std::atomic<uint8_t> clk_mode_pub_{0};       // the same, for the storage thread
    bool clk_was_playing_ = false;               // the transport as the last block left it
    bool clk_top_ = false;                       // PlayFromTop since then: FA, not FB
    double clk_free_ = 0.0;                      // ticks: the stopped transport's clock phase
    uint8_t clk_pending_ = 0;                    // following: FA or FB waiting for the next F8
    int32_t clk_spp_ = -1;                       // following: SONG POSITION (sixteenths) a CONTINUE will start from, -1 none
    double clk_ext_ = 0.0;                       // following: where the outside clock is, in ticks
    uint64_t clk_last_in_ = 0;                   // frame_ + 1 at the last F8 in (0: none yet)
    uint32_t clk_stamp_[25] = {};                // the last F8s' arrival times (us), a ring
    uint8_t clk_nstamp_ = 0, clk_at_ = 0;
    float clk_trim_ = 1.0f;                      // following: the tempo's nudge toward the phase
    mach::Click* click_ = nullptr;
    mach::Click* click_low_ = nullptr;           // the LOW click sound (see Engine::init)
    float click_buf_[2 * kBlock] = {};           // the click's block before its level (at it for 3/4)
    uint8_t click_out_ = 0;                      // CLICK OUT, kClickOutMain ..
    std::atomic<uint8_t> click_out_pub_{0};      // the same, for the storage thread
    uint8_t start_clip_ = 0;                     // start in CLIP (LV28)
    std::atomic<uint8_t> start_clip_pub_{0};     // the same, for the storage thread
    uint8_t rig_[kRigCount] = {1, 0, 4, 0, 2, 0, 1, 0, 0, 0, 0, 0, 20, 0, 1, 2, 1, 1, 0, 0};   // SETTINGS: kRigInput .. kRigRender (settings.hpp defaults)
    // The same, one atomic byte each, for the storage thread. A new rig setting adds its default here too (set_rig
    // stores only the byte that changed; no packing, so there is no limit of 8).
    std::atomic<uint8_t> rig_pub_[kRigCount] = {1, 0, 4, 0, 2, 0, 1, 0, 0, 0, 0, 0, 20, 0, 1, 2, 1, 1, 0, 0};
    std::atomic<uint32_t> key_pub_{0};             // WM1: the live project's key (root | scale << 8) for a NEW project
    uint8_t run_input_ = 255, run_buffer_ = 255;   // what this start opened (255 unknown)
    uint8_t run_render_ = 0;                       // RENDER: the setting this start runs with (set_render_pool)
    Seqlock<SysInfo> sys_box_;                   // the storage thread's readings (SysInfo)
    SysInfo sys_last_{};                         // the last consistent copy (the view's)
    std::atomic<uint32_t> want_seq_{0};          // Cmd::Setting kWantReadings count
    std::atomic<uint8_t> upd_req_{0};            // the card updater's command for the storage thread (settings::kUpdReq*)
    std::atomic<bool> upd_restart_{false};       // INSTALL / PREVIOUS agreed: the engine ends with status 11
    std::atomic<bool> upd_failed_{false};        // failed child or spawn, back to editing
    uint8_t upd_checkpoint_ = 0;                 // audio thread only, awaiting autosave result
    bool upd_committing_ = false;                // snapshot accepted, awaiting updater
    void update_command(int id);                 // settings_engine.cpp: Cmd::Setting kUpdCheck .. kUpdLocal
    void settings_command(const Command& c);     // settings_engine.cpp
    void build_view_settings(EngineView& v);
    void export_request();                        // kExGo: start (stopped), or cancel a run
    void export_result(const StorageResult& r);   // the storage thread's answer: the worker started or not
    void export_poll();                           // a run ended: its toast
    void build_view_export(EngineView& v);
    uint8_t ex_opt_[4] = {kExportSong, kExportPcm24, 1, 1};   // source, format, stems, MIDI file
    uint32_t ex_run_seen_ = 0;                    // export_status.run as last toasted
    const ExportSink* export_sink_ = nullptr;
    float export_tempo_ = 0.0f;                   // the tempo last given to the sink
    int out_channels_ = 2;                       // the device's outputs (set_out_channels)
    bool cue_live_ = false;                      // click_buf_ holds this block's click for 3/4
    // AU9 / LV22 (docs/concept/37-crossfader-cue.md): the tracks on the cue (bit t), SOLO CUE, and
    // whether click_buf_ is this block's cue mix (cue_block(), cue_solo()). Live state: not saved.
    uint64_t cue_mask_ = 0;
    bool solo_cue_ = false;
    bool cue_solo_ = false;
    // LV38: some track is on a crossfader side (rechecked every block), and a track's gain at the
    // fader's place (1 for THRU; core/crossfade.hpp).
    bool xf_on_ = false;
    float xf_gain(int t) const;
    void xf_cue_command(const Command& c);   // engine/crossfade.cpp: XfSide, Cue, SoloCue
    void xf_block_prepare();                 // before the tracks render: sides, gains, cue tracks
    void xf_cue_mix(int frames, bool keep_click);   // after the click: the cue bus into click_buf_
    bool cued(int t) const { return out_channels_ >= 4 && ((cue_mask_ >> t) & 1u) != 0; }
    mach::Click* click() { return live_->click_sound ? click_low_ : click_; }
    const Seqlock<SurfaceView>* surface_view_ = nullptr;

    // transport
    bool playing_ = false, recording_ = false, fill_ = false;
    double tick_ = 0.0;           // ticks into the current pattern cycle
    double song_ticks_ = 0.0;     // ticks since play, for the LFOs
    double block_ticks_ = -1.0;   // song_ticks_ at this block's start while playing, else -1 (live notes' grid)
    int next_step_ = 0;           // the next step of the pattern cycle to fire
    uint32_t cycle_step_ = 0;     // steps since the pattern started (polymeter positions)
    uint64_t song_step_ = 0;      // steps since play (bar counter)
    int queued_ = 255;
    bool stop_all_pending_ = false;   // STOP ALL waits for the launch-quantize line
    bool perf_reset_pending_ = false;   // RESET PERFORM waits for the launch-quantize line (LV30)
    uint32_t perf_reset_seq_ = 0;       // resets done (EngineView.perf_reset_seq)
    bool all_stopped_ = false;        // STOP ALL landed: every track silent until a pattern launches
    int repeat_div_ = 0, repeat_pending_ = 0;
    float xfade_ = 0.0f;
    // The scene side the machines follow (review AU-4): B from 50 %, back to A only under 48 %, so a
    // fader resting at the centre (7-bit, 63 <-> 64) does not swap machines every few blocks.
    bool xside_ = false;
    float machine_xf() const { return xside_ ? 1.0f : 0.0f; }
    void xside_follow() {
        if (xside_ ? xfade_ < 0.48f : xfade_ >= 0.5f) xside_ = !xside_;
    }
    float fader_pos_ = -1.0f;     // the physical crossfader (Cmd::Crossfader b = 1); -1 unknown
    bool fader_held_off_ = false; // a snap moved the morph away from the fader: pickup pending (D3)
    bool fader_hint_ = false;     // the pickup toast was shown for this snap
    int scene_pending_ = -1;      // SceneRecall waiting for the launch-quantize line: scene 0 / 1
    void xy_edit(const Command&);
    bool xy_learn_turn(const Command&);
    void xy_view(EngineView&) const;
    void xy_tick(int frames);
    void xy_reset();
    XyLayout xy_preview_{};
    uint8_t xy_learning_ = 0;
    float xy_pos_[2]{};
    const float xy_full_[2]{1.f, 0.f};
    bool xy_on_ = false;
    float xy_x_ = 0.5f, xy_y_ = 0.0f;
    float last_bpm_ = 0.0f;

    struct Event {
        uint8_t track, note, velocity, flags;
        uint16_t frame;
        uint8_t held, pad_;
        uint32_t gate;
    };
    static constexpr int kMaxEvents = 512;
    Event events_[kMaxEvents];
    int nevents_ = 0;

    // AU6: the tracks' render jobs. Each active track is a job (a machine, its fades and its chain, into
    // outs_[t] of its own); the audio thread, or the pool's helpers, run them and the audio thread sums
    // the results in track order (render(), render_track()).
    struct RenderLane {
        float a[kBlock], b[kBlock];   // the track's block, left (mono) and right
        float c[kBlock], d[kBlock];   // a machine fading out: its block
        mach::MixLane mix;
    };
    static constexpr uint8_t kJobBad = 1, kJobCut = 2, kJobIdle = 4;
    void render_track(int t, int lane);
    static void render_job(void* self, int index, int lane);
    void render_tracks(int frames);   // the jobs, then the sums, then the group buses' inserts
    static void group_job(void* self, int index, int lane);
    uint8_t group_list_[kGroups] = {};   // Mixer::group_jobs
    RenderPool* pool_ = nullptr;
    int render_setting_ = 0;                          // the RENDER row this start runs with
    bool pool_on_ = false;                            // the helpers share this block's jobs
    int pool_calm_ = 0;                               // blocks AUTO has seen the jobs cheap
    mach::TrackOut* outs_ = nullptr;           // kMaxTracks
    RenderLane* lanes_ = nullptr;                     // RenderPool::kLanes
    int job_frames_ = 0, job_tap_track_ = -1;
    int njobs_ = 0;                                   // jobs this block, tracks ascending in job_track_
    int8_t job_track_[kMaxTracks] = {};
    uint8_t job_flags_[kMaxTracks] = {};              // per track: kJob*
    int nexec_ = 0;
    int8_t exec_track_[kMaxTracks] = {};              // the pool's list: costliest first
    uint32_t exec_ns_[kMaxTracks] = {};
    uint32_t job_cost_[kMaxTracks] = {};              // each track's job time (ns), smoothed
    std::atomic<uint64_t> rs_blocks_{0}, rs_shared_{0}, rs_groups_{0}, rs_ns_sum_{0}, rs_ns_max_{0};
    std::atomic<uint32_t> rs_jobs_max_{0};

    // view
    uint64_t frame_ = 0;
    int blocks_since_publish_ = 0;
    float master_peak_[2] = {0, 0};
    float last_peak_ = 0.0f;
    float scope_[256] = {};
    int scope_at_ = 0, scope_skip_ = 0;
    float cpu_load_ = 0.0f;
    float cpu_peak_ = 0.0f;
    uint32_t xruns_ = 0;
    // AU-1b: a track's machine block checked while the mixer diagnoses; and the reset report.
    bool voices_ok(int t, float* l, float* r, int frames);   // any thread: false marks the track (kJobBad)
    void report_reset(const char* what);
    std::atomic<uint32_t> audio_resets_{0};
    char audio_reset_name_[32] = {};
    char voice_reset_[24] = {};
    uint64_t reset_toast_at_ = 0;
    int test_nan_track_ = -1, test_nan_blocks_ = 0;
    char toast_[48] = {};
    uint32_t toast_seq_ = 0;
    uint32_t seq_publish_ = 0;
    uint64_t used_mask_[2] = {};   // bit p of [p / 64]: pattern p has content
    bool used_dirty_ = true;
    uint32_t rng_ = 0x9E3779B9u;
    uint64_t drum_mask_ = ~0ull;
    bool edited_ = false;
    bool any_solo_ = false;
    uint64_t autosave_at_ = kAutosaveFrames;

    // the project as saved (D4) and the last restore, for the view
    SavedSound* saved_ = nullptr;
    uint32_t restore_seq_ = 0;
    uint8_t restore_kind_ = 0, restore_track_ = 0, restore_param_ = 0;

    // projects
    char proj_name_[kProjectNameLen] = {};
    char staged_name_[kProjectNameLen] = {};      // ProjectName chunks, for ProjectSaveAs
    uint32_t edit_seq_ = 0, saved_seq_ = 0, save_seq_ = 0;
    uint32_t autosave_seq_ = 0;                   // only a successful matching acknowledgment clears edits
    StorageRequest snap_req_{};                   // the request a running snapshot ends with
    int snap_stage_ = -1;                         // next stage to copy; -1: none running
    uint8_t snap_kind_ = 0;
    uint32_t snap_seq_ = 0;                       // edit_seq_ the copy is of   // dirty = edits since the last save
    bool dirty_forced_ = false;                   // recovered or unsaved-at-exit state
    uint8_t busy_kind_ = 0;                       // EngineView.project_busy
    uint32_t saved_time_ = 0;
    int switch_state_ = 0;                        // 0 none, 1 fading out to a swap, 2 fading in,
                                                  // 4 silent at the end of a fade, waiting for the line
    bool switch_back_ = false;                    // the swap is UNDO's swap back (D1)
    // D1: the project change that waits for the launch line, and the one UNDO would bring back.
    uint8_t pq_state_ = 0;                        // 0 none, 1 being read (a quantized load), 2 read and
                                                  // waiting for its line, 3 fading out to the line
    bool pq_cancel_ = false;                      // cancelled while being read: drop the answer
    bool pq_back_ = false;                        // the waiting change is UNDO's swap back
    char pq_name_[kProjectNameLen] = {};
    float pq_bpm_ = 0.0f;
    uint64_t pq_line_ = 0;                        // the song step it lands on (states 2, 3)
    bool alt_ = false;                            // storage_ holds the project the last switch replaced
    char alt_name_[kProjectNameLen] = {};         // its name, unsaved edits and save time
    bool alt_dirty_ = false;
    uint32_t alt_saved_time_ = 0;
    SavedSound* alt_saved_ = nullptr;             // its sound as saved (D4)
    // D7: a restart after a crash (EngineView.engine_restarted until PLAY)
    bool restarted_ = false, restart_autosave_ = false, restart_playing_ = false;
    bool restart_resume_ = false;   // LV32: the first block after a restart may start the set (RESUME)
    bool opened_owed_ = false;                    // StorageOp::Opened not yet in the ring (push_opened)
    bool sync_owed_ = false;                      // tell the storage thread the open project (an autosave
                                                  // as soon as it is free: after a cancel, a swap back)
    // SQ11: the master SWING knob mirrors the playing pattern's swing (swing_sync, each block).
    int swing_pat_ = -1;                          // the pattern the mirror was last synced with
    float swing_seen_ = 0.0f;                     // the value both held then
    double seq_t0_ = 0.0, seq_tpf_ = 1.0;         // sequence()'s block start (cycle ticks), ticks a frame
    SetEnding ending_{};
    bool ringing_ = false;
    uint64_t ring_start_ = 0;
    float switch_gain_ = 1.0f;                    // the tracks' fade at the end of the last block
    float switch_next_ = 1.0f;                    // ... and at the end of this one (switch_tracks)
    uint8_t glide_ = 0;                           // TEMPO GLIDE, kTempoGlideOff ..
    std::atomic<uint8_t> glide_pub_{0};           // the same, for the storage thread
    float glide_bpm_ = 0.0f;                      // the glided tempo while a glide runs, else 0
    double glide_span_ = 384.0;                   // its length in ticks, up to the line (glide_plan)
    StorageResult switch_result_{};               // the result that asked for the swap
    ProjectListData list_tmp_{}, list_{};         // seqlock copy, last good copy
    ProjectEarlierList project_earlier_{};
    ProjectStageList project_stage_{}, project_stage_tmp_{};
    uint32_t list_seen_ = 0;
    // The set list (LV23). preload_ is the third Project (init): the next entry, read ahead.
    Project* preload_ = nullptr;
    uint8_t pl_state_ = 0;                        // 0 none, 1 being read (hands off), 2 ready, 3 failed,
                                                  // 4 held: preload_ keeps what storage_ held (the
                                                  // project UNDO brings back) while the entry waits
    int16_t pl_entry_ = -1;                       // the entry it was read for
    char pl_name_[kProjectNameLen] = {};
    uint32_t pl_gen_ = 0;                         // sl_.gen at the request (a failed read retries
                                                  // after the list changes)
    StorageResult pl_result_{};                   // its answer, for the switch (time, missing machines)
    SetListData sl_tmp_{}, sl_{};                 // seqlock copy, last good copy
    uint32_t sl_seen_ = 0;
    bool sl_wait_ = false;                        // the change that waits (or is read, or fades) is the
                                                  // set list's
    bool sl_swapped_ = false;                     // ... taken from the preload: storage_ and preload_
                                                  // were swapped for it (a cancel swaps them back)
    bool sl_alt_ = false;                         // alt_ before that swap (a cancel gives it back)
    int16_t sl_wait_entry_ = -1;
    Project* sl_wait_proj_ = nullptr;             // the buffer that holds the coming project
    int16_t sl_open_entry_ = -1;                  // the entry the next Opened note names, -1 none
    int16_t sl_landed_ = -1;                      // the entry that just opened, until the storage
                                                  // thread has the Opened note (sl_.opened)
    uint32_t opened_sent_ = 0;                    // Opened notes pushed
    Command sl_defer_{};                          // a NEXT that waits for the card (an autosave)
    char sl_defer_name_[kProjectNameLen]{};
    SetEnding sl_defer_ending_{};
    Project* stage_project_ = nullptr;
    int stage_part_ = -1;
    uint32_t stage_revision_ = 0, stage_saved_revision_ = 0;
    uint32_t stage_activation_ = 0, stage_request_activation_ = 0;
    bool stage_inflight_ = false, stage_saved_ = false, stage_failed_ = false;
    bool stage_ignore_failure_ = false;
    bool sl_deferred_ = false;

    // presets (storage_presets.cpp)
    PresetListData* plist_ = nullptr;             // the last good copy of preset_list (heap, init)
    PresetListData* plist_tmp_ = nullptr;         // the seqlock read's target
    FxUserLibrary* fxu_ = nullptr;                // FX7b: the last good copy of fx_user_lib, and its read target
    FxUserLibrary* fxu_tmp_ = nullptr;
    uint32_t fxu_seen_ = 0;
    bool fxu_scan_sent_ = false;                  // the first scan was asked for
    void fx_user_command(const Command& c);       // Cmd::FxUser (engine/fx_user.cpp)
    void fx_user_poll();                          // the library's new copy, the first scan
    void fx_user_result(const StorageResult& r);  // a save's or a delete's answer
    uint32_t plist_seen_ = 0;
    SampleListData* slist_ = nullptr;             // the last good copy of sample_list (heap, init)
    SampleListData* slist_tmp_ = nullptr;
    uint32_t slist_seen_ = 0;
    bool sample_file_busy_ = false;               // a SampleDelete / SampleRename (WG1) is out
    bool sample_busy_ = false;                    // a SampleAssign (or a SampleEdit) is out
    uint8_t ed_op_ = 0, ed_chop_ = 0;             // SAMPLE EDIT's operation and chop mode (rig, kept for the session)
    int8_t ed_amt_[8][4] = {};                    // its AMOUNT step per operation and chop mode; 0 is the default (stored +1)
    // The waveform of the selected track's zone 1 sample for the screen (ED3, view v58): built a slice a publish
    // (the view is built on the audio thread, a long sample is not scanned in one go).
    // The clip matrix's data for every track (CL3, view v58): kept between publishes, redone whole when the project
    // was edited (edit_seq_) or its track count changed, and a slice of eight patterns every publish besides (an
    // edit that bumps nothing shows within 16 publishes), so a publish costs a few hundred track_empty, not 8000.
    uint64_t clip_all_used_[kMaxTracks][2] = {};
    uint8_t clip_all_follow_[kMaxTracks][kPatternSlots] = {};
    uint32_t clip_all_seq_ = 0;
    int clip_all_tracks_ = -1;
    uint8_t clip_all_slice_ = 0;
    uint16_t param_join_ = 0;                      // the undo group of the last SetParam, for one that joins it (step = 1)
    int wave_slot_ = -1;
    uint32_t wave_serial_ = 0, wave_frames_ = 0, wave_pos_ = 0, wave_next_ = 0;
    int wave_col_ = 0;
    float wave_min_[kSmpWaveCols] = {}, wave_max_[kSmpWaveCols] = {};
    bool ed_trim_ = false;                        // the answer awaited is a TRIM's: START and LENGTH go back
    struct EditProposal {
        int32_t token = 0;
        uint32_t serial = 0, start = 0, end = 0, marks[kSampleMaxCues] = {};
        uint8_t track = 0, slot = 0, points = 0, beat_index = 0;
        float chop_bpm = 0;
    } ed_preview_;
    int32_t ed_generation_ = 0;
    bool ed_analysis_ = false;
    char ed_text_[16] = {};                       // the last answer, for the view
    bool sample_scanned_ = false;                 // the first list was asked for
    int8_t psample_track_ = -1;                   // a preset's samples waiting for sample_busy_, -1 none
    uint8_t psample_kit_ = 0;
    bool psample_factory_ = false;                // ... from a factory preset (only onto a track with none)
    uint32_t preset_sample_token_ = 0;
    char psample_[kSamplePathLen] = {};
    uint16_t ppad_has_ = 0;                       // a RACK preset's pad values (55 section 5): bit n = pad n, waiting for its zone
    PadVoice ppad_[kRackPads] = {};
    void preset_pads_now(int t);                  // ... written into the pads the track has
    // The audition (Cmd::SampleAudition): its number (a newer request makes older answers stale),
    // its state (0 off, 1 loading, 2 sounding), its entry, and an unload the ring refused.
    uint8_t aud_seq_ = 0;
    uint8_t aud_state_ = 0;
    int16_t aud_entry_ = -1;
    bool aud_end_due_ = false;
    int8_t audition_wait_ = -1;                   // SN14b: the track whose preset audition waits for its sample file
    uint8_t preset_scan_ = 255;                   // the machine a scan was asked for, 255 none in flight
    bool preset_busy_ = false;                    // a save, rename or delete is on the card
    bool preset_browsing_ = false;                // the browser is open on browse_track_
    int browse_track_ = -1;
    int browse_cursor_ = -1;                      // LV27: the entry the jog moved to without loading, -1 none
    SoundState browse_before_{};                  // that track's sound when the browser opened
    uint8_t browse_machine_ = 255;                // the machine the browse is on now (BrowseMachine moves it)
    Favourites fav_{};                            // FAV and RECENT (core/favourites.hpp), the card's
    uint64_t preset_last_load_ = 0;               // engine frame of the last load (undo merging)
    int preset_last_track_ = -1;
    char preset_staged_[kPresetNameLen] = {};     // PresetName chunks, for PresetSave / PresetRename
    char preset_old_[kPresetNameLen] = {};        // a rename in flight: the name tracks played it under
    uint32_t preset_seq_ = 0;
    PreviewSound preview_reference_{};
    uint8_t preview_sample_slot_[kSampleZones]{};
    uint32_t preview_sample_serial_[kSampleZones]{};
    Preset preview_preset_{};
    Track preview_candidate_{};
    uint32_t preview_token_ = 0, preview_edit_seq_ = 0;
    int preview_index_ = -1, preview_machine_ = -1, preview_factory_ = 0;
    int preview_track_ = -1, preview_gain_track_ = -1;
    bool preview_pending_ = false, preview_loading_ = false, preview_raw_ = false, preview_available_ = false, preview_failed_ = false, preview_queued_ = false;
    float preview_db_ = 0, preview_gain_ = 1, preview_target_ = 1;
    Preset* pv_preset_ = nullptr;                 // the view's current entry as a preset (heap, init)
    int pv_index_ = -2;                           // its list index (-2: none built yet)
    uint32_t pv_gen_ = 0;

    // workflow pass
    uint64_t pend_mute_ = 0, pend_solo_ = 0;      // bit t: track t's mute / solo flips at its grid line
    uint8_t pend_mute_grid_[kMaxTracks] = {}, pend_solo_grid_[kMaxTracks] = {};   // 1 beat, 2 bar
    uint64_t taps_[5] = {};                       // engine frames of the last taps
    int ntaps_ = 0;
    bool countin_on_ = false;
    int countin_left_ = 0;                        // clicks still to come
    double countin_wait_ = 0.0;                   // frames from this block's start to the next event

    // performance depth: trigs scheduled ahead (micro-timing, retrigs, arp notes), by engine frame.
    // Step trigs with negative micro-timing are decided one step early, so they can sound before
    // their grid line.
    struct Pend {
        uint64_t at;          // engine frame
        uint32_t gate;
        uint8_t track, note, velocity, flags;
        uint8_t kind;         // 0 step trig (applies its locks), 1 retrig hit, 2 arp note, 3 note repeat hit,
                              // 4 lock step (a step with locks and no trig: its locks join the held ones)
        uint8_t nlocks;
        Lock locks[kMaxLocks];
    };
    // AU-7: 64 tracks of 16-hit retrigs on every step keep ~140 hits a track in flight; past
    // this a step's own trig still gets in (push_pend), a hit does not.
    static constexpr int kMaxPend = 4096;
    uint32_t steps_dropped_ = 0, hits_dropped_ = 0, events_late_ = 0;
    uint32_t trigs_ = 0;
    uint8_t trig_ring_[16] = {};
    Pend* pend_ = nullptr;
    int npend_ = 0;
    uint32_t cycle_start_ = 0;                    // cycle_step_ when the pattern started (A:B, FIRST)
    int chain_pos_ = -1;                          // chain slot playing, -1 none
    int chain_jump_ = -1;                         // chain slot queued by ChainJump, -1 none
    bool chain_stop_ = false;                     // END STOP: boundary_switch() wrapped the song; stop now
    int chain_rep_left_ = 0;                      // SQ7: plays of chain_pos_'s pattern still to come
    bool chain_jump_line_ = false;                // WM4 NEXT: chain_jump_ lands at the launch line
    // CLIPS (clips.cpp): per track, the clip it plays (0 the pattern's own, else pattern + 1,
    // kClipRefStopped silent), the clip queued for the launch line (same coding), and the cycle
    // step its clip began on.
    uint8_t clip_ref_[kMaxTracks] = {};
    uint8_t clip_qref_[kMaxTracks] = {};
    uint8_t clip_prev_[kMaxTracks] = {};   // the clip a track played before its last change (clip_ref_'s coding): a gate's release goes back to it
    uint32_t clip_t0_[kMaxTracks] = {};
    // WM3-WM5 (song.cpp): the hand, HOLD, BACK TO SONG, the playing section's ramps, ARR REC.
    uint8_t hand_set_ = 0;                        // kSec* the hand holds (kSecMutes never: per track)
    uint64_t hand_mutes_ = 0;                     // bit t: track t's mute is the hand's
    bool song_hold_ = false;                      // HOLD: chain_pos_ repeats, its REPEAT not counted
    bool song_back_pending_ = false;              // BACK TO SONG waits for the launch line
    uint64_t slot_start_ = 0;                     // song_step_ when chain_pos_ started
    uint32_t slot_steps_ = 0;                     // its pattern x REPEAT, sixteenths
    uint8_t ramp_on_ = 0;                         // kSecMorph / kSecEnergy gliding
    float ramp_morph_[2] = {};                    // from, to
    int ramp_energy_[2] = {};
    uint64_t ramp_start_ = 0;                     // song_step_ the ramps started on
    uint32_t ramp_steps_ = 0;                     // their length, sixteenths
    uint8_t arr_state_ = 0;                       // ARR REC: 0 off, 1 armed, 2 taking
    Section arr_ref_{};                           // the state the take's last slot set
    ChainState arr_before_{};                     // the chain before the take (its undo)
    double arp_clock_ = 0.0;                      // ticks; follows song_ticks_ while playing

    // live recording (engine/record.cpp). recording_ is the arm; rec_mode_ says how it writes.
    uint8_t rec_mode_ = 0;                        // 0 off, 1 REC (replace), 2 OVERDUB
    int rec_track_ = -1;                          // REC: the track whose passed steps are cleared
    int rec_replace_pattern_ = -1;                // never clear a newly selected clip from the old pass
    int rec_replace_left_ = 0;                    // REC: steps of rec_track_ still to clear
    uint16_t rec_group_ = 0;                      // the pass's undo group, 0 = none yet
    uint64_t rec_written_[kMaxTracks] = {};       // steps written in this pass (current pattern)
    int16_t rec_written_pat_[kMaxTracks] = {};    // per track: the pattern its clip was in when its bits were set (-1 none)
    uint16_t rec_notes_ = 0;
    uint8_t rec_last_step_ = 255;
    // SQ16: where each track's last note was written, to tell a chord (notes struck together) from the next note.
    static constexpr float kChordMs = 50.0f;
    int16_t rec_chord_step_[kMaxTracks] = {};     // step + 1 (0: none)
    int16_t rec_chord_pat_[kMaxTracks] = {};
    uint64_t rec_chord_frame_[kMaxTracks] = {};
    uint32_t rec_seq_ = 0;
    uint64_t rec_preskip_ = 0;                    // tracks with step 0 recorded in the count-in's tail
    int rec_to_ = -1;                             // Record To: -1 follow the selected track, else a track
    int rec_len_left_ = -1;                       // record length: steps the pass still records, -1 none
    struct RecOpen { uint8_t track, note, pattern, step; double start; };   // keys down, for the gate
    static constexpr int kRecOpen = 16;
    RecOpen rec_open_[kRecOpen] = {};
    int rec_nopen_ = 0;
    struct Motion { int8_t param; uint8_t erase; uint8_t touched; float value; uint64_t last; };
    static constexpr int kMotion = 8;
    Motion motion_[kMotion] = {};
    int nmotion_ = 0;
    int motion_track_ = -1;
    uint64_t motion_touch_ = 0;                   // addresses touched on motion_track_ (core/fx_addr.hpp)
    struct RecErase { uint8_t track; int16_t note; };
    static constexpr int kRecErase = 8;
    RecErase rec_erase_[kRecErase] = {};
    int rec_nerase_ = 0;
    // performance capture (engine/capture.cpp). A lane being recorded: its value (heard at once,
    // the knob's own value stays, as with track motion), whether its knob is held, its last move,
    // and the last slot it wrote.
    struct LaneRec { int8_t lane; uint8_t touched; float value; uint64_t last; int16_t slot; int16_t pattern; };
    static constexpr int kLaneRecs = 8;
    LaneRec lane_rec_[kLaneRecs] = {};
    int nlane_rec_ = 0;
    uint32_t lane_touch_ = 0;                     // LaneTouch: lanes whose knob is held
    uint32_t auto_on_ = 0;                        // SQ14: lanes a song line plays this block
    uint32_t hand_lanes_ = 0;                     // SQ14: lanes the hand holds against their song line
    float auto_val_[kMotionLanes] = {};           // the song lines' values
    bool auto_armed_ = false;                     // AUTO REC
    AutoRec auto_rec_[kAutoRecs] = {};
    int nauto_rec_ = 0;
    uint32_t lanes_on_ = 0;                       // lanes heard over their knob this block
    float lane_val_[kMotionLanes] = {};           // their values (0..1; PERF FX slot / amount raw)
    float macro_heard_[kMacros] = {};             // the macros' positions as heard (lanes over knobs)
    MotionLaneData lane_scratch_{};               // undo's BEFORE of a clear or a pass's first write
    // CAPTURE (WM11, engine/record.cpp): the notes played on the keys, pads, ARP and note repeat
    // while the transport plays and REC is off; COPY + REC writes the last bars of them into the
    // playing pattern. `at16`: sixteenths since play (song_step_'s count, the fraction from tick_);
    // `held16`: how long it sounded (a key: until its release; `open` while it is down).
    struct Retro { double at16; float held16; uint8_t track, note, velocity, open; uint64_t start; };
    static constexpr int kRetro = 512;            // a ring; the oldest note goes first
    Retro retro_[kRetro] = {};
    int retro_head_ = 0, retro_n_ = 0;            // the next slot, and the notes held (<= kRetro)
    TrackPattern retro_before_{};                 // a captured track's BEFORE, for undo
};


}  // namespace kern
