// KERN: the storage thread's work. Save and load requests come from the audio thread through
// Engine::to_storage with the project already copied (save) or waiting to be filled (load);
// the answer goes back through Engine::from_storage. All file I/O of the engine process is here
// (start-up and exit run on the main thread while the audio thread is not running).
//
// The data folder (--data, KERN-DATA on the card, 02 §8):
//
//   Projects/<name>/project.kern     the project; project.kern.bak is the previous save
//   Templates/<name>/project.kern    project templates (WM12): MENU's NEW held lists them (by name,
//                                    the first kTemplatesMax), a press opens a copy as a new project
//   autosave/auto-1..3.kern          rotating autosaves (session.cfg says which is newest)
//   autosave/recover.kern            the autosave on offer (below), kept apart from the rotation
//   Trash/<name> <date-time>/        deleted projects: moved here, never erased by KERN
//   Presets/<MACHINE>/<name>.kpre    user presets (engine/preset_store.hpp, docs/concept/13)
//   Trash/Presets/<MACHINE>/         deleted user presets
//   session.cfg                      current project, unsaved edits, clean exit, autosave count,
//                                    the MIDI clock mode (engine/midiclock.cpp), CLICK OUT, the
//                                    set list's position (setpos=, the entry from 0; -1 none), the
//                                    rig's SETTINGS (audio_input=, buffer=, brightness=, theme=;
//                                    docs/concept/23-settings.md)
//   setlist.txt                      the set list (LV23, core/setlist.hpp): one project name per
//                                    line, in playing order; written on a PC or by the device
//   MidiMap.txt                       the learned MIDI controllers (core/midi_learn.hpp, SM20)
//   Favourites.txt                   the browser's FAV and RECENT (core/favourites.hpp, 14 §7):
//                                    starred machines and presets, the last 16 machines used
//   slot-<n>.kern                    the pre-project save slots (Cmd::Save / Load)
//   Jams/jam-<NNN>.wav               JAM REC's recordings of the set (engine/jamrec.hpp)
//   Samples/Resample/rs-<NNN>.wav    RESAMPLE's takes (engine/resample.hpp); "-<bpm>bpm" before
//                                    .wav for a take on the bar grid
//
// Recovery: session.cfg says clean=0 until a clean exit. If the last session did not end cleanly,
// its newest validated snapshot has unsaved edits and matches the project's activation and saved
// revision, start-up opens the project's file and offers the autosave (EngineView.recovery).
// Generation orders snapshots; session counters and filesystem timestamps do not establish ownership.
// A restart after an engine crash within the session (kern-launch passes --restarted; D7, 11 §5)
// opens that autosave itself, without the offer: a cut power on the next boot still asks.
// The offered autosave is copied to recover.kern and session.cfg says recover=1 until RECOVER,
// DISMISS or another project answers it: a second cut before that offers it again, and the new
// session's autosaves can't replace it (review IO-3). Only a newer unsaved autosave takes its place.
//
// The set list (LV23): read at start-up and on Rescan, rewritten (atomically, as the projects) on
// every edit from the device. Its position is the entry that last opened: an Opened note names it
// (the engine knows which entry it queued), else the open project's name is looked up after the
// position. A project outside the set leaves the position where it was, so NEXT carries on there.
// Entries whose folder is not in Projects/ are marked missing at every scan.
#pragma once
#include <memory>
#include "../platform/posix/update_state.hpp"
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "../core/favourites.hpp"
#include "../core/midi_learn.hpp"
#include "../core/projfile.hpp"   // ProjectReadNotes
#include "../ipc/views.hpp"
#include "jamrec.hpp"
#include "project_history.hpp"
#include "resample.hpp"
#include "stage_edits.hpp"

namespace kern {

class Engine;
class PresetStore;
class FxUserStore;
struct Project;
struct StorageRequest;
struct ProjectListData;
struct SampleListData;
class ExpansionIndex;
struct ExpansionWork;
struct SampleResult;
struct SetList;
enum class SampleLoad : uint8_t;

class Storage {
public:
    static constexpr int kAutosaves = 3;
    static constexpr int kScanMax = 256;   // projects the list knows (the view shows kProjectListMax)

    // Not real-time: allocates the serialization buffer and a scratch project.
    bool init(const char* data_dir);
    // SETTINGS: a rig setting as session.cfg has it (Engine::kRig*), for the main thread before
    // the audio opens (INPUT, BUFFER) and for startup().
    static constexpr int kRigs = 20;   // Engine::kRigCount (storage.cpp checks)
    int rig(int which) const { return which >= 0 && which < kRigs ? rig_[which] : 0; }
    ~Storage();
    // Main thread, before the audio starts: picks the project to start with (above), gives it to
    // the engine with its name, publishes the list and marks the session as running.
    // factory: start from the factory set whatever the folder holds (recovery is still offered).
    // restarted: the engine crashed in this session (above): the newest autosave opens by itself.
    void startup(Engine& e, bool factory, bool restarted = false);
    // Main thread, after the audio has stopped: the exit autosave if there are unsaved edits,
    // then session.cfg says clean=1.
    void shutdown(Engine& e);
    // Serves one request if there is one, and moves JAM REC's and RESAMPLE's rings to their files;
    // returns true if it did any. For tests and run().
    bool poll(Engine& e);
    // Serves one preset request (Engine::to_presets) if there is one (storage_presets.cpp).
    bool preset_poll(Engine& e);
    bool preview_poll(Engine& e);
    struct PreviewWorker;
    // EXPORT (storage_export.cpp): started by StorageOp::Export, reaped by poll() and shutdown().
    struct ExportJob;
    // Serves one sample request (Engine::to_samples) if there is one (storage_samples.cpp).
    bool sample_poll(Engine& e);
    // Loops until quit, sleeping a few ms between polls.
    void run(Engine& e, const std::atomic<bool>& quit);
    // "<dir>/slot-<n>.kern" (n from 1); false if it does not fit.
    bool slot_path(int slot, char* out, size_t n) const;
    // "<dir>/Projects/<name>/project.kern"
    bool project_path(const char* name, char* out, size_t n) const;
    // "<dir>/Templates/<name>/project.kern" (WM12: NEW from a template)
    bool template_path(const char* name, char* out, size_t n) const;
    // "<dir>/autosave/auto-<k+1>.kern"
    bool autosave_path(int k, char* out, size_t n) const;
    const char* dir() const { return dir_; }
    // What start-up decided (tests).
    bool recovery_offered() const { return recovery_; }
    bool restart_autosave() const { return restart_autosave_; }   // a restart opened the autosave
    uint32_t autosave_count() const { return auto_seq_; }
    void set_jam_limit(uint64_t bytes) { jam_.set_limit(bytes); }   // tests: a file's size
    // The factory samples (engine/factory_samples.hpp) go into Samples/ on the storage thread's
    // first sample request when the card has none yet. On in kern-engine; off by default, so
    // tests see only the files they make.
    void set_factory_samples(bool on) { factory_samples_ = on; }
    // The set list (tests): its entries and the set's position (-1 none).
    const SetList& set_list() const { return *set_; }
    int set_pos() const { return set_pos_; }

private:
    PreviewWorker* preview_worker_ = nullptr;
    void preview_shutdown();
    bool reserve_export(uint64_t& sample_limit);
    struct Cached {
        char name[kProjectNameLen];
        int64_t mtime_ns;
        int64_t size;
        bool used;
        ProjectEntry e;
    };
    bool save_project(Engine& e, const char* name, bool as_new, uint8_t& err, uint32_t& time);
    bool load_project(Project& p, const char* name, uint32_t& time);   // fills notes_
    bool load_earlier(Project& p, const char* primary, uint32_t* time = nullptr, uint64_t* revision = nullptr);
    void list_earlier(const char* name);
    bool open_earlier(Engine& e, const StorageRequest& req, char* name, uint32_t& time, uint8_t& saved_sound, uint8_t& err);
    project_history::File earlier_files_[kProjectEarlierMax]{};
    ProjectEarlierList earlier_{};
    uint8_t load_fallback_ = 0;
    std::vector<stage_edits::File> stage_files_;
    uint32_t stage_generation_ = 0;
    void publish_stage(Engine& e);
    // Newest validated generation belonging to this activation, regardless of session count/time.
    // Copies the selected bytes into recover.kern for an offer, before scratch is reused.
    bool load_newest_autosave(Project& p, uint32_t& time, bool offer = false);
    void autosave_generations();
    void new_recovery_identity();
    void opened_project(Engine& e, const StorageRequest& req);
    void refresh_recovery_baseline();
    bool recover_path(char* out, size_t n) const;   // "<dir>/autosave/recover.kern"
    bool write_autosave(const Project& p, bool dirty);
    void next_default_name(char* out) const;
    void scan_templates(ProjectListData& L);   // WM12
    bool name_taken(const char* name) const;      // case-insensitive (exFAT)
    bool index_name(int index, uint32_t gen, char* out) const;
    void read_session();
    bool write_session();
    void resume_project_rename();
    // Rebuild and publish the list. quiet (a Rescan from a page opening): nothing changed on the
    // card, so nothing is published and the list's generation stays (no cascade, no cursor drift);
    // set_same: the set list was not changed by the same Rescan.
    void scan(Engine& e, bool quiet = false, bool set_same = false);
    void fill_entry(const char* name, const char* path, ProjectEntry& out);
    void forget(const char* name);                 // a file we wrote: its cached entry is stale
    // Presets (storage_presets.cpp): scan, save, rename, delete; publishes Engine::preset_list.
    bool preset_op(Engine& e, const StorageRequest& req, uint8_t& err, char* name);
    bool fx_user_op(Engine& e, const StorageRequest& req, uint8_t& err, char* name);   // FX7b (storage_presets.cpp)
    // The set list (LV23).
    void read_setlist();                            // setlist.txt into set_ (none: empty)
    bool write_setlist();                           // set_ to setlist.txt, atomically
    void setlist_follow(int entry);                 // the position onto the open project (cur_)
    void setlist_publish(Engine& e);                // missing marks, folder case; Engine::setlist
    bool setlist_edit(const StorageRequest& req, uint8_t& err, char* name, uint8_t& number);

    char dir_[400] = {};
    uint8_t* buf_ = nullptr;
    // 15 SP5: loads the samples a project names into the bank, fills its sample_slot / serial;
    // counts what is missing (missing_samples_, the first one's file name).
    // may_evict = false (the set list's preload, LV23): no sample is retired to make room; one that
    // finds none sets lacked_room_.
    void resolve_samples(Engine& e, Project& p, bool may_evict = true);
    bool export_start(Engine& e, const StorageRequest& req, uint8_t& err);
    void export_reap(bool wait);
    ExportJob* export_ = nullptr;
    // An assign's file (one zone) or folder (its files as zones) into res (storage_samples.cpp).
    void assign_into(Engine& e, const char* root, const char* path, bool dir, SampleResult& res, SampleLoad& why);
    void sample_edit(Engine& e, const char* root, const StorageRequest& req);   // storage_sample_edit.cpp
    void sample_file(Engine& e, const char* root, const StorageRequest& req);   // SampleDelete / SampleRename (WG1)
    int missing_samples_ = 0;
    bool lacked_room_ = false;                     // resolve_samples(.., false) found no room
    bool factory_samples_ = false;                 // set_factory_samples; cleared once installed
    char missing_sample_[kMachineKeyLen] = {};
    ProjectReadNotes notes_{};   // the last project read for playing: machines it lacked (14 MR2)
    Project* scratch_ = nullptr;
    Cached* cache_ = nullptr;
    int ncache_ = 0;
    ProjectListData* list_ = nullptr;
    PresetStore* presets_ = nullptr;
    FxUserStore* fxu_store_ = nullptr;   // FX7b: the user effect presets (engine/fx_user_store.hpp)
    std::shared_ptr<ExpansionWork> expansion_work_;
    ExpansionIndex* expansion_index_ = nullptr;
    SampleListData* slist_ = nullptr;             // the sample folder being browsed (storage_samples.cpp)
    char names_[kScanMax][kProjectNameLen] = {};  // every project, newest first
    int nnames_ = 0;
    bool set_same_ = false;                       // the last Rescan left the set list as it was
    // session
    char cur_[kProjectNameLen] = {};
    bool dirty_ = false;
    bool clean_ = true;
    bool have_session_ = false;
    uint32_t auto_seq_ = 0;
    uint64_t recovery_identity_ = 0, auto_generation_ = 0;
    uint64_t recovery_floor_ = 0, offered_generation_ = 0;
    uint64_t recovery_baseline_ = 0;
    char recovery_name_[kProjectNameLen] = {};
    char recovery_previous_[kProjectNameLen] = {}; // valid alias in this activation after a rename
    char pending_rename_[kProjectNameLen] = {};     // target journaled before moving the open folder
    uint64_t offered_identity_ = 0;
    uint64_t offered_baseline_ = 0;
    bool exit_save_failed_ = false;
    bool recovery_ = false;                        // the offer stands (session.cfg recover=1)
    bool restart_autosave_ = false;
    uint32_t recovery_time_ = 0;
    JamWriter jam_;                                // JAM REC's file (jamrec.hpp)
    TakeWriter take_;                              // RESAMPLE's take (resample.hpp)
    uint8_t clock_ = 0;                            // session.cfg clock=: the MIDI clock mode
    uint8_t click_out_ = kClickOutDefault;         // session.cfg click_out=: CLICK OUT (LV26)
    uint8_t start_clip_ = 0;                       // session.cfg start_clip=: open in CLIP (LV28)
    uint8_t glide_ = kTempoGlideOff;               // session.cfg tempo_glide=: TEMPO GLIDE (LV29)
    // SETTINGS (docs/concept/23-settings.md): session.cfg audio_input=, buffer=, brightness=, theme=, pad_curve=, pad_floor=, midi_in=, midi_thru=, midi_chan=, midi_delay=, midi_offset=, resume_restart=, saver=, saver_time=,
    // the Engine::kRig* order; the defaults of core/settings.hpp.
    uint8_t rig_[kRigs] = {1, 0, 4, 0, 2, 0, 1, 0, 0, 0, 0, 0, 20, 0, 1, 2, 1, 1, 0, 0};
    int backlight_set_ = -1;                       // the BRIGHTNESS index last written to the backlight
    uint64_t sys_next_ns_ = 0;                     // the next system reading (every 2 s)
    uint32_t want_seen_ = 0;                       // Engine::readings_wanted() last seen
    uint64_t want_until_ns_ = 0;                   // ask connman until then (SETTINGS is shown)
    SysInfo sys_{};
    char kern_id_[40] = {};                        // the card's kern.id, read once
    char rel_ver_[12] = {};                        // the running release's version label, read once
    bool kern_id_read_ = false;
    void sys_poll(Engine& e);                      // storage.cpp: readings, the backlight
    sys::UpdateRun upd_;                           // the card updater's child process (kern-update), one at a time
    void upd_poll(Engine& e);                      // storage.cpp: starts what the audio thread accepted, reaps it
    SetList* set_ = nullptr;                       // the set list (LV23)
    int set_pos_ = -1;                             // session.cfg setpos=: the set's position
    int set_pos_written_ = -1;                     // as session.cfg has it
    uint32_t set_gen_ = 0;
    uint32_t opened_ = 0;                          // Opened notes served (SetListData.opened)
    char* set_text_ = nullptr;                     // the file's text when written
    // FAV and RECENT (14 §7): Favourites.txt, read at start-up, written when the engine's change.
    void read_favourites(Engine& e);
    void write_favourites();
    Favourites* fav_ = nullptr;
    char* fav_text_ = nullptr;
    uint32_t fav_seen_ = 0;                        // Engine::favourites' version last written
    // The learned MIDI controllers (SM20): MidiMap.txt, read at start-up, written when the engine's change.
    void read_midimap(Engine& e);
    void write_midimap();
    midi_learn::Map* map_ = nullptr;
    char* map_text_ = nullptr;
    uint32_t map_seen_ = 0;                        // Engine::midi_map's version last written
};

}  // namespace kern
