#include "storage.hpp"
#include "expansion_index.hpp"
#include "../core/scales.hpp"
#include "../core/settings.hpp"
#include "../platform/platform.hpp"
#include "../platform/posix/sysinfo.hpp"

#include <new>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/random.h>
#include "recovery.hpp"
#include "stage_edits.hpp"

#include "../core/factory.hpp"
#include "../core/projfile.hpp"
#include "../core/setlist.hpp"
#include "engine.hpp"
#include "../core/scales.hpp"

namespace kern {

namespace {

static_assert(Storage::kRigs == Engine::kRigCount, "session.cfg keeps every rig setting");

// SETTINGS (23): session.cfg's key of each Engine::kRig* setting; -1 for another key.
int rig_key(const char* k) {
    static constexpr const char* keys[Engine::kRigCount] = {"audio_input", "buffer", "brightness", "theme",
                                                            "pad_curve", "pad_floor", "midi_in", "midi_thru", "midi_chan", "xf_curve", "cue_out",
                                                            "midi_delay", "midi_offset", "resume_restart", "saver", "saver_time", "render_cores", "preset_audition", "keep_inserts", "update_channel"};
    for (int i = 0; i < Engine::kRigCount; ++i)
        if (!std::strcmp(k, keys[i])) return i;
    return -1;
}

bool stat_file(const char* path, int64_t* mtime_ns, int64_t* size) {
    struct stat st;
    if (::stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return false;
    if (mtime_ns) *mtime_ns = int64_t(st.st_mtim.tv_sec) * 1000000000 + st.st_mtim.tv_nsec;
    if (size) *size = st.st_size;
    return true;
}

void copy_name(char* dst, const char* src) {   // bounded, always terminated (src may alias dst)
    int i = 0;
    for (; i < kProjectNameLen - 1 && src[i]; i++) dst[i] = src[i];
    for (; i < kProjectNameLen; i++) dst[i] = 0;
}

uint32_t now_s() { return uint32_t(std::time(nullptr)); }

uint64_t random_identity() {
    uint64_t id = 0;
    ssize_t n;
    do { n = ::getrandom(&id, sizeof id, 0); } while (n < 0 && errno == EINTR);
    return n == sizeof id ? id : 0;
}

}  // namespace

bool Storage::init(const char* data_dir) {
    std::snprintf(dir_, sizeof dir_, "%s", data_dir != nullptr && data_dir[0] ? data_dir : ".");
    char p[512];
    ::mkdir(dir_, 0755);   // fine if it exists
    for (const char* sub : {"Projects", "autosave", "Trash", "Samples"}) {   // Samples: 15 SP5
        std::snprintf(p, sizeof p, "%s/%s", dir_, sub);
        ::mkdir(p, 0755);
    }
    buf_ = new (std::nothrow) uint8_t[kProjectFileMax];
    scratch_ = new (std::nothrow) Project;
    cache_ = new (std::nothrow) Cached[kScanMax]();
    list_ = new (std::nothrow) ProjectListData();
    fxu_store_ = new (std::nothrow) FxUserStore();
    if (!buf_ || !scratch_ || !cache_ || !list_ || !fxu_store_ || !fxu_store_->init(dir_)) return false;
    presets_ = new (std::nothrow) PresetStore();
    slist_ = new (std::nothrow) SampleListData();
    expansion_index_ = new (std::nothrow) ExpansionIndex;
    if (!presets_ || !slist_ || !expansion_index_ || !presets_->init(dir_)) return false;
    set_ = new (std::nothrow) SetList();
    set_text_ = new (std::nothrow) char[kSetListTextMax];
    fav_ = new (std::nothrow) Favourites();
    if (!set_ || !set_text_ || !fav_) return false;
    favourites_clear(*fav_);
    fav_text_ = new (std::nothrow) char[kFavTextMax];
    map_ = new (std::nothrow) midi_learn::Map();
    map_text_ = new (std::nothrow) char[midi_learn::kTextMax];
    if (!fav_text_ || !map_ || !map_text_) return false;
    read_session();
    autosave_generations();
    return true;
}

Storage::~Storage() {
    preview_shutdown();
    export_reap(true);
    delete[] buf_;
    delete scratch_;
    delete[] cache_;
    delete list_;
    delete presets_;
    delete fxu_store_;
    delete slist_;
    delete expansion_index_;
    delete set_;
    delete[] set_text_;
    delete fav_;
    delete[] fav_text_;
    delete map_;
    delete[] map_text_;
}

bool Storage::slot_path(int slot, char* out, size_t n) const {
    const int k = std::snprintf(out, n, "%s/slot-%d.kern", dir_, slot + 1);
    return k > 0 && size_t(k) < n;
}

bool Storage::project_path(const char* name, char* out, size_t n) const {
    const int k = std::snprintf(out, n, "%s/Projects/%.23s/project.kern", dir_, name);
    return k > 0 && size_t(k) < n;
}

bool Storage::template_path(const char* name, char* out, size_t n) const {
    const int k = std::snprintf(out, n, "%s/Templates/%.23s/project.kern", dir_, name);
    return k > 0 && size_t(k) < n;
}

bool Storage::autosave_path(int k, char* out, size_t n) const {
    const int m = std::snprintf(out, n, "%s/autosave/auto-%d.kern", dir_, k + 1);
    return m > 0 && size_t(m) < n;
}

// ---------------------------------------------------------------- session.cfg

void Storage::read_session() {
    char path[512];
    std::snprintf(path, sizeof path, "%s/session.cfg", dir_);
    const size_t n = file_read(path, buf_, 4096);
    have_session_ = n > 0;
    clean_ = true;
    if (!have_session_) return;
    buf_[n] = 0;
    char* save = nullptr;
    for (char* line = strtok_r(reinterpret_cast<char*>(buf_), "\n", &save); line; line = strtok_r(nullptr, "\n", &save)) {
        char* eq = std::strchr(line, '=');
        if (eq == nullptr) continue;
        *eq = 0;
        const char* v = eq + 1;
        if (!std::strcmp(line, "project")) {
            if (project_name_valid(v)) copy_name(cur_, v);
        } else if (!std::strcmp(line, "dirty")) {
            dirty_ = std::atoi(v) != 0;
        } else if (!std::strcmp(line, "clean")) {
            clean_ = std::atoi(v) != 0;
        } else if (!std::strcmp(line, "autosaves")) {
            auto_seq_ = uint32_t(std::strtoul(v, nullptr, 10));
        } else if (!std::strcmp(line, "recovery_id")) {
            recovery_identity_ = std::strtoull(v, nullptr, 10);
        } else if (!std::strcmp(line, "auto_generation")) {
            auto_generation_ = std::strtoull(v, nullptr, 10);
        } else if (!std::strcmp(line, "recover_floor")) {
            recovery_floor_ = std::strtoull(v, nullptr, 10);
        } else if (!std::strcmp(line, "recovery_previous")) {
            if (project_name_valid(v)) copy_name(recovery_previous_, v);
        } else if (!std::strcmp(line, "pending_rename")) {
            if (project_name_valid(v)) copy_name(pending_rename_, v);
        } else if (!std::strcmp(line, "exit_save_failed")) {
            exit_save_failed_ = std::atoi(v) != 0;
        } else if (!std::strcmp(line, "offer_project")) {
            if (!v[0] || project_name_valid(v)) copy_name(recovery_name_, v);
        } else if (!std::strcmp(line, "offer_id")) {
            offered_identity_ = std::strtoull(v, nullptr, 10);
        } else if (!std::strcmp(line, "offer_baseline")) {
            offered_baseline_ = std::strtoull(v, nullptr, 10);
        } else if (!std::strcmp(line, "recover")) {
            recovery_ = std::atoi(v) != 0;
        } else if (!std::strcmp(line, "recover_time")) {
            recovery_time_ = uint32_t(std::strtoul(v, nullptr, 10));
        } else if (!std::strcmp(line, "clock")) {
            const int m = std::atoi(v);
            clock_ = uint8_t(m >= 0 && m < kClockModes ? m : kClockInternal);
        } else if (!std::strcmp(line, "click_out")) {
            const int m = std::atoi(v);
            click_out_ = uint8_t(m >= 0 && m < kClickOuts ? m : kClickOutDefault);
        } else if (!std::strcmp(line, "start_clip")) {
            start_clip_ = std::atoi(v) == 1 ? 1 : 0;
        } else if (!std::strcmp(line, "tempo_glide")) {
            const int m = std::atoi(v);
            glide_ = uint8_t(m >= 0 && m < kTempoGlides ? m : kTempoGlideOff);
        } else if (rig_key(line) >= 0) {
            // SETTINGS (23): an index into the row's values; out of range: the default
            const int w = rig_key(line);
            const settings::Row& r = settings::row(settings::Id(Engine::rig_setting(w)));
            const int m = std::atoi(v);
            rig_[w] = uint8_t(m >= 0 && m < r.count ? m : r.def);
        } else if (!std::strcmp(line, "setpos")) {
            const int m = std::atoi(v);
            set_pos_ = set_pos_written_ = m >= 0 && m < kSetListMax ? m : -1;
        }
    }
}

bool Storage::write_session() {
    char path[512], text[1024];
    std::snprintf(path, sizeof path, "%s/session.cfg", dir_);
    const int n = std::snprintf(text, sizeof text, "project=%s\ndirty=%d\nclean=%d\nautosaves=%u\nrecovery_id=%llu\nauto_generation=%llu\nrecover_floor=%llu\nexit_save_failed=%d\noffer_project=%s\noffer_id=%llu\noffer_baseline=%llu\nrecover=%d\nrecover_time=%u\nclock=%u\nclick_out=%u\nstart_clip=%u\ntempo_glide=%u\nsetpos=%d\n"
                                "recovery_previous=%s\npending_rename=%s\n"
                                "audio_input=%u\nbuffer=%u\nbrightness=%u\ntheme=%u\npad_curve=%u\npad_floor=%u\nmidi_in=%u\nmidi_thru=%u\nmidi_chan=%u\nxf_curve=%u\ncue_out=%u\nmidi_delay=%u\nmidi_offset=%u\nresume_restart=%u\nsaver=%u\nsaver_time=%u\nrender_cores=%u\npreset_audition=%u\nkeep_inserts=%u\nupdate_channel=%u\n",
                                cur_, dirty_ ? 1 : 0, clean_ ? 1 : 0, auto_seq_,
                                static_cast<unsigned long long>(recovery_identity_),
                                static_cast<unsigned long long>(auto_generation_), static_cast<unsigned long long>(recovery_floor_),
                                exit_save_failed_ ? 1 : 0,
                                recovery_name_, static_cast<unsigned long long>(offered_identity_), static_cast<unsigned long long>(offered_baseline_),
                                recovery_ ? 1 : 0, recovery_time_,
                                unsigned(clock_), unsigned(click_out_), unsigned(start_clip_), unsigned(glide_), set_pos_,
                                recovery_previous_, pending_rename_,
                                unsigned(rig_[0]), unsigned(rig_[1]), unsigned(rig_[2]), unsigned(rig_[3]),
                                unsigned(rig_[4]), unsigned(rig_[5]), unsigned(rig_[6]), unsigned(rig_[7]), unsigned(rig_[8]), unsigned(rig_[9]), unsigned(rig_[10]), unsigned(rig_[11]), unsigned(rig_[12]), unsigned(rig_[13]), unsigned(rig_[14]), unsigned(rig_[15]), unsigned(rig_[16]), unsigned(rig_[17]), unsigned(rig_[18]), unsigned(rig_[19]));
    if (n > 0 && size_t(n) < sizeof text && file_write_atomic(path, reinterpret_cast<const uint8_t*>(text), size_t(n), false)) {
        set_pos_written_ = set_pos_;
        return true;
    }
    std::fprintf(stderr, "kern-engine: writing %s failed\n", path);
    return false;
}

void Storage::resume_project_rename() {
    if (!pending_rename_[0] || !recovery_previous_[0]) return;
    char parent[512];
    std::snprintf(parent, sizeof parent, "%s/Projects", dir_);
    DIR* projects = ::opendir(parent);
    if (!projects) return;
    bool old = false, target = false;
    // Compare actual directory names, including case-only renames on exFAT.
    while (const dirent* row = ::readdir(projects)) {
        old |= std::strcmp(row->d_name, recovery_previous_) == 0;
        target |= std::strcmp(row->d_name, pending_rename_) == 0;
    }
    ::closedir(projects);
    if (target && !old) copy_name(cur_, pending_rename_);
    else if (old) copy_name(cur_, recovery_previous_);
    pending_rename_[0] = 0;
}

// ---------------------------------------------------------------- SETTINGS (23)

// The system readings for SETTINGS every 2 s, and the backlight when BRIGHTNESS changed. connman is
// asked (one busctl, about 10 ms) only while the panel shows SETTINGS: Cmd::Setting kWantReadings
// arrives every second from the control map then, and keeps the asking on for 5 s.
void Storage::sys_poll(Engine& e) {
    const int b = e.rig(Engine::kRigBrightness);
    if (b != backlight_set_) {
        sys::set_backlight(settings::brightness_percent(b));
        backlight_set_ = b;
    }
    const uint64_t now = sys::now_ns();
    const uint32_t w = e.readings_wanted();
    const bool fresh_want = w != want_seen_;
    if (fresh_want) {
        want_seen_ = w;
        want_until_ns_ = now + 5000000000ull;
    }
    if (e.rig(Engine::kRigUpdChannel) != sys_.upd_channel) sys_next_ns_ = 0;   // UPDATES changed: show it now
    if (now < sys_next_ns_ && !(fresh_want && !sys_.have_name)) return;   // SETTINGS just opened: now
    sys_next_ns_ = now + 2000000000ull;
    if (!kern_id_read_) {
        sys::read_kern_id(kern_id_, sizeof kern_id_);
        sys::read_release_version(rel_ver_, sizeof rel_ver_);
        kern_id_read_ = true;
    }
    sys::read_sysinfo(sys_, dir_, now < want_until_ns_);
    sys::read_update(sys_, dir_);
    sys_.upd_busy = upd_.busy() ? 1 : 0;
    sys_.upd_channel = uint8_t(e.rig(Engine::kRigUpdChannel));
    std::memcpy(sys_.kern_id, kern_id_, sizeof sys_.kern_id);
    std::memcpy(sys_.rel_ver, rel_ver_, sizeof sys_.rel_ver);
    sys_.seq++;
    if (sys_.seq == 0) sys_.seq = 1;
    e.publish_sysinfo(sys_);
}

// The card updater (SE7/SE10, docs/concept/54-online-update.md): what the audio thread accepted
// (Engine::take_update_request) becomes one kern-update child process; its end is read at once, and an agreed
// INSTALL or PREVIOUS ends the engine with status 11 (main.cpp), so kern-launch swaps.
void Storage::upd_poll(Engine& e) {
    sys::UpdateRun::Command c;
    int status = 0;
    if (upd_.poll(c, status)) {
        sys_next_ns_ = 0;   // the state file is new: show it now
        if (status != 0) std::fprintf(stderr, "kern-engine: kern-update %d failed (status %d)\n", int(c), status);
        if (c == sys::UpdateRun::kApply || c == sys::UpdateRun::kRollback) {
            if (status == 0) e.request_update_restart();
            else e.update_restart_failed();
        }
    }
    if (upd_.busy()) return;
    const int req = e.take_update_request();
    if (req < settings::kUpdReqCheck || req > settings::kUpdReqRollback) return;
    if (upd_.start(sys::UpdateRun::Command(req - 1), dir_, e.rig(Engine::kRigUpdChannel))) {
        sys_.upd_busy = 1;
        sys_next_ns_ = 0;
    } else {
        if (req == settings::kUpdReqApply || req == settings::kUpdReqRollback) e.update_restart_failed();
        std::fprintf(stderr, "kern-engine: kern-update did not start\n");
    }
}

// ---------------------------------------------------------------- autosave

void Storage::new_recovery_identity() {
    // A name alone is not an identity: load/save-as/overwriting the baseline starts a new lineage.
    recovery_identity_ = random_identity();
    recovery_floor_ = 0;
    recovery_previous_[0] = pending_rename_[0] = 0;
}

void Storage::autosave_generations() {
    // Also inspect backups left by an interrupted atomic rotation. Never trust session.cfg's count.
    auto_generation_ = std::max(auto_generation_, recovery_floor_);
    for (int k = 0; k < kAutosaves; ++k) {
        char path[512], bak[520];
        autosave_path(k, path, sizeof path);
        std::snprintf(bak, sizeof bak, "%s.bak", path);
        for (const char* f : {path, bak}) {
            const size_t n = file_read(f, buf_, kProjectFileMax);
            recovery::Snapshot s;
            if (recovery::read(buf_, n, s)) auto_generation_ = std::max(auto_generation_, s.generation);
        }
    }
    // An unanswered offer may be the only remaining durable generation after rotation damage.
    char rp[512];
    if (recover_path(rp, sizeof rp)) {
        const size_t n = file_read(rp, buf_, kProjectFileMax);
        recovery::Snapshot s;
        if (recovery::read(buf_, n, s)) auto_generation_ = std::max(auto_generation_, s.generation);
    }
}

void Storage::refresh_recovery_baseline() {
    recovery_baseline_ = 0;
    if (!cur_[0]) return;
    char path[512], bak[520];
    project_path(cur_, path, sizeof path);
    std::snprintf(bak, sizeof bak, "%s.bak", path);
    for (const char* f : {path, bak}) {
        const size_t n = file_read(f, buf_, kProjectFileMax);
        if (n && project_read(*scratch_, buf_, n)) {
            recovery_baseline_ = recovery::saved_revision(buf_, n);
            return;
        }
    }
    load_earlier(*scratch_, path, nullptr, &recovery_baseline_);
}

bool Storage::write_autosave(const Project& p, bool dirty) {
    if (!recovery_identity_ || auto_generation_ == UINT64_MAX) return false;
    recovery::Snapshot s;
    s.identity = recovery_identity_;
    s.generation = ++auto_generation_;
    s.dirty = dirty;
    s.baseline = recovery_baseline_;
    copy_name(s.name, cur_);
    char path[512];
    if (!autosave_path(int((s.generation - 1) % kAutosaves), path, sizeof path)) return false;
    size_t n = project_write(p, buf_, kProjectFileMax);
    n = recovery::append(buf_, n, kProjectFileMax, s);
    if (!n || !file_write_atomic(path, buf_, n, true)) return false;
    char bak[520];
    std::snprintf(bak, sizeof bak, "%s.bak", path);
    ::unlink(bak);   // the rotation is the history: no .bak per autosave
    auto_seq_++;
    return true;
}

bool Storage::recover_path(char* out, size_t n) const {
    const int k = std::snprintf(out, n, "%s/autosave/recover.kern", dir_);
    return k > 0 && size_t(k) < n;
}

bool Storage::load_newest_autosave(Project& p, uint32_t& time, bool offer) {
    uint64_t best = 0;
    char chosen[520] = {};
    for (int k = 0; k < kAutosaves; ++k) {
        char path[512], bak[520];
        autosave_path(k, path, sizeof path);
        std::snprintf(bak, sizeof bak, "%s.bak", path);
        for (const char* f : {path, bak}) {
            const size_t n = file_read(f, buf_, kProjectFileMax);
            recovery::Snapshot s;
            if (!recovery::read(buf_, n, s) || s.identity != recovery_identity_ ||
                (recovery_baseline_ && s.baseline != recovery_baseline_) ||
                (std::strcmp(s.name, cur_) && (!recovery_previous_[0] || std::strcmp(s.name, recovery_previous_))) ||
                s.generation <= recovery_floor_ || s.generation <= best || !project_read(p, buf_, n)) continue;
            best = s.generation;
            std::snprintf(chosen, sizeof chosen, "%s", f);
        }
    }
    if (!chosen[0]) return false;
    const size_t n = file_read(chosen, buf_, kProjectFileMax);
    recovery::Snapshot s;
    if (!recovery::read(buf_, n, s) || !s.dirty || !project_read(p, buf_, n, &notes_)) return false;
    int64_t mt = 0;
    stat_file(chosen, &mt, nullptr);
    time = uint32_t(mt / 1000000000);
    if (offer) {
        char rp[512];
        if (std::strcmp(s.name, cur_) != 0) {
            copy_name(s.name, cur_);
            recovery::rename_snapshot(buf_, n, s.name);
        }
        if (!recover_path(rp, sizeof rp) || !file_write_atomic(rp, buf_, n, false)) return false;
        copy_name(recovery_name_, s.name);
        offered_identity_ = s.identity;
        offered_baseline_ = s.baseline;
        offered_generation_ = s.generation;
    }
    return true;
}

// ---------------------------------------------------------------- start and exit

void Storage::startup(Engine& e, bool factory, bool restarted) {
    notes_ = ProjectReadNotes{};
    e.set_clock_mode(clock_);   // the rig's MIDI clock mode (engine/midiclock.cpp)
    e.set_click_out(click_out_);   // the rig's CLICK OUT (LV26): 3/4 unless session.cfg says
    e.set_start_clip(start_clip_ != 0);   // start in CLIP (LV28): STEP SEQ unless session.cfg says
    e.set_tempo_glide(glide_);     // the rig's TEMPO GLIDE (LV29): OFF unless session.cfg says
    for (int i = 0; i < Engine::kRigCount; ++i) e.set_rig(i, rig_[i]);   // SETTINGS (23)
    Project& p = *scratch_;
    bool loaded = false, dirty = false;
    bool recovery_warning = exit_save_failed_;
    uint32_t t = 0;
    if (!have_session_ || factory) {
        cur_[0] = 0;
        recovery_ = false;
        new_recovery_identity();
        recovery_baseline_ = 0;
    } else {
        resume_project_rename();
        refresh_recovery_baseline();
        // A snapshot is authoritative for its own identity/generation/dirty bit. In particular,
        // the first complete write is recoverable even if session.cfg still says dirty=0/count=0.
        uint32_t auto_time = 0;
        // A clean exit without edits must not silently accept a still-unanswered recovery offer.
        const bool matching = (!clean_ || dirty_) && recovery_identity_ &&
                              load_newest_autosave(p, auto_time, !clean_ && !restarted);
        if (matching && (clean_ || restarted)) {
            loaded = dirty = true;
            restart_autosave_ = restarted && !clean_;
            recovery_ = false;
        } else if (matching) {
            recovery_ = true;
            recovery_time_ = auto_time;
        }
        if (dirty_ && !matching) recovery_warning = true;
        if (!loaded && cur_[0]) loaded = load_project(p, cur_, t);
        if (!loaded) cur_[0] = 0;   // never put factory data under an unreadable saved project's name
        // Preserve an unanswered offer only when its checksum and ownership still match.
        char rp[512];
        const bool have_rp = recover_path(rp, sizeof rp);
        if (recovery_) {
            recovery::Snapshot s;
            const size_t n = have_rp ? file_read(rp, buf_, kProjectFileMax) : 0;
            recovery_ = recovery::read(buf_, n, s) && s.identity == offered_identity_ &&
                        s.baseline == offered_baseline_ && !std::strcmp(s.name, recovery_name_) &&
                        (!recovery_baseline_ || (s.baseline == recovery_baseline_ && !std::strcmp(s.name, cur_)));
            if (recovery_) offered_generation_ = s.generation;
        }
        if (!recovery_identity_) new_recovery_identity();
    }
    if (!loaded) {
        factory_project(p);
        name_factory_patterns(p);
        if (cur_[0] && !factory) std::fprintf(stderr, "kern-engine: %s did not open, factory project\n", cur_);
        if (factory || !cur_[0]) cur_[0] = 0;
        std::fprintf(stderr, "kern-engine: factory project\n");
    } else if (cur_[0]) {
        std::fprintf(stderr, "kern-engine: project %s\n", cur_);
    }
    missing_samples_ = 0;
    if (loaded) resolve_samples(e, p);
    e.set_project(p);
    e.set_project_name(cur_, dirty);
    if (loaded) e.missing_samples_toast(missing_samples_, missing_sample_);
    if (loaded && notes_.missing_tracks > 0) e.missing_machines_toast(notes_.missing_tracks, notes_.missing_key);
    if (loaded && !dirty && load_fallback_) e.earlier_save_warning(load_fallback_);
    if (recovery_warning) e.recovery_warning();
    if (dirty && cur_[0] && load_project(p, cur_, t)) e.restore_startup_saved_sound(p);
    exit_save_failed_ = false;
    dirty_ = dirty;
    clean_ = false;   // running: a cut from here on is not a clean exit
    read_setlist();   // the set list and its position (setpos=, kept from the last session)
    setlist_follow(-1);
    read_favourites(e);   // FAV and RECENT (14 §7)
    read_midimap(e);      // the learned MIDI controllers (SM20)
    write_session();
    scan(e);          // publishes the set list too
    publish_stage(e);
}

static bool write_stage_checkpoint(const char* root, const char* name, const Engine& e, uint8_t* scratch) {
    if (stage_edits::preserve(root, name, e.stage_project(), scratch, std::time(nullptr))) return true;
    std::fprintf(stderr, "kern-engine: stage checkpoint failed for %s\n", name[0] ? name : "Untitled");
    return false;
}

void Storage::shutdown(Engine& e) {
    preview_shutdown();
    export_reap(true);   // an export still running is cancelled and joined: its files are removed
    jam_.shutdown(e.jam(), dir_, uint32_t(e.rate() + 0.5f));   // a running jam: written out, closed
    take_.shutdown(e, dir_);                                    // likewise a running take
    // Audio has stopped. A swap in its final block can have queued its Opened note just as the
    // storage loop quit. Apply those notifications before publishing the exit identity, including
    // same-name recovery/load. Other unfinished requests never became the live project.
    StorageRequest pending;
    while (e.to_storage.pop(pending)) {
        if (pending.op == StorageOp::Opened) opened_project(e, pending);
        // The last live launch may have handed its outgoing snapshot to the worker
        // after it stopped. There is only one pinned buffer and no audio reader now.
        if (pending.op == StorageOp::StageWrite) write_stage_checkpoint(dir_, pending.name, e, buf_);
    }
    const bool dirty = e.project_dirty();
    if (std::strcmp(cur_, e.project_name())) {
        copy_name(cur_, e.project_name());
        new_recovery_identity();
        refresh_recovery_baseline();
    }
    copy_name(cur_, e.project_name());
    exit_save_failed_ = dirty && !write_autosave(e.project(), true);
    if (exit_save_failed_) std::fprintf(stderr, "kern-engine: exit autosave failed; only matching snapshots may resume\n");
    dirty_ = dirty;
    clean_ = true;
    write_session();
}

// ---------------------------------------------------------------- names

bool Storage::name_taken(const char* name) const {
    for (int i = 0; i < nnames_; i++)
        if (strcasecmp(names_[i], name) == 0) return true;
    char p[512];
    std::snprintf(p, sizeof p, "%s/Projects/%.23s", dir_, name);
    struct stat st;
    return ::stat(p, &st) == 0;
}

void Storage::next_default_name(char* out) const {
    for (int n = 1; n < 1000; n++) {
        char cand[kProjectNameLen];
        std::snprintf(cand, sizeof cand, "PROJECT %02d", n);
        if (!name_taken(cand)) {
            copy_name(out, cand);
            return;
        }
    }
    copy_name(out, "PROJECT X");
}

bool Storage::index_name(int index, uint32_t gen, char* out) const {
    if (gen != list_->gen || index < 0 || index >= list_->count) return false;
    copy_name(out, list_->e[index].name);
    return true;
}

// ---------------------------------------------------------------- projects

bool Storage::load_project(Project& p, const char* name, uint32_t& time) {
    char path[512];
    if (!project_path(name, path, sizeof path)) return false;
    load_fallback_ = 0;
    bool from_bak = false;
    if (!project_load_file(p, path, buf_, kProjectFileMax, &from_bak, &notes_)) return load_earlier(p, path, &time);
    if (from_bak) {
        load_fallback_ = 1;
        std::fprintf(stderr, "kern-engine: %s opened from its .bak\n", name);
    }
    int64_t mt = 0;
    char bak[520];
    std::snprintf(bak, sizeof bak, "%s.bak", path);
    stat_file(from_bak ? bak : path, &mt, nullptr);
    time = uint32_t(mt / 1000000000);
    return true;
}

bool Storage::load_earlier(Project& p, const char* primary, uint32_t* time, uint64_t* revision) {
    project_history::File files[kProjectEarlierMax];
    const int count = project_history::list(primary, files, *scratch_, buf_);
    for (int i = 0; i < count; ++i) {
        size_t bytes = 0;
        if (!project_history::read_file(files[i].path, p, buf_, bytes, &notes_) ||
            recovery::saved_revision(buf_, bytes) != files[i].revision) continue;
        if (time) *time = files[i].details.modified;
        if (revision) *revision = files[i].revision;
        load_fallback_ = uint8_t(i + 1);
        std::fprintf(stderr, "kern-engine: opened earlier save %d (%s)\n", i + 1, files[i].path);
        return true;
    }
    return false;
}

void Storage::list_earlier(const char* name) {
    ++earlier_.generation;
    copy_name(earlier_.name, name);
    char primary[512];
    const int n = project_path(name, primary, sizeof primary) ? project_history::list(primary, earlier_files_, *scratch_, buf_) : 0;
    earlier_.count = uint8_t(n);
    for (int i = 0; i < kProjectEarlierMax; ++i) {
        earlier_.entry[i] = i < n ? earlier_files_[i].details : ProjectEarlierEntry{};
        earlier_.cue[i] = i < n ? earlier_files_[i].cue : ProjectEarlierCue{};
    }
}

bool Storage::open_earlier(Engine& e, const StorageRequest& req, char* name, uint32_t& time, uint8_t& saved_sound, uint8_t& err) {
    if (req.gen != earlier_.generation || req.index < 0 || req.index >= earlier_.count) {
        err = uint8_t(StorageErr::Stale);
        return false;
    }
    copy_name(name, earlier_.name);
    // The Q-Link saved-value gesture still means the project as currently saved on disk.
    if (load_project(*scratch_, name, time)) {
        e.storage_restore_saved_sound(*scratch_);
        saved_sound = 1;
    }
    load_fallback_ = 0;
    notes_ = ProjectReadNotes{};
    const project_history::File& old = earlier_files_[req.index];
    size_t bytes = 0;
    if (!project_history::read_file(old.path, e.storage_project(), buf_, bytes, &notes_) ||
        recovery::saved_revision(buf_, bytes) != old.revision) {
        err = uint8_t(StorageErr::Io);
        return false;
    }
    return true;
}

void Storage::publish_stage(Engine& e) {
    stage_files_ = stage_edits::list(dir_);
    ProjectStageList view{};
    view.generation = ++stage_generation_;
    view.count = uint8_t(stage_files_.size());
    for (size_t i = 0; i < stage_files_.size(); ++i) {
        copy_name(view.entry[i].name, stage_files_[i].name);
        view.entry[i].modified = stage_files_[i].modified;
        view.entry[i].bytes = stage_files_[i].bytes;
    }
    e.project_stage_list.write(view);
}

bool Storage::save_project(Engine& e, const char* name_in, bool as_new, uint8_t& err, uint32_t& time) {
    char name[kProjectNameLen];
    if (name_in[0] == 0) next_default_name(name);
    else copy_name(name, name_in);
    if (!project_name_valid(name)) { err = uint8_t(StorageErr::Name); return false; }
    // Save as onto another project's name is refused; onto the current one it is a save.
    if (as_new && name_taken(name) && strcasecmp(name, cur_) != 0) {
        err = uint8_t(StorageErr::Exists);
        return false;
    }
    if (as_new && cur_[0] && strcasecmp(name, cur_) == 0) {
        copy_name(name, cur_);
        as_new = false;
    }
    char folder[512], path[512];
    std::snprintf(folder, sizeof folder, "%s/Projects/%.23s", dir_, name);
    ::mkdir(folder, 0755);
    if (!project_path(name, path, sizeof path)) {
        err = uint8_t(StorageErr::Io);
        return false;
    }
    size_t bytes = project_write(e.storage_project(), buf_, kProjectFileMax);
    uint64_t unchanged_revision = 0;
    const bool unchanged = !as_new && project_history::matches(path, buf_, bytes, unchanged_revision);
    if (bytes && !as_new && !unchanged) {
        // preserve reads the old saves through the same bounded storage buffer.
        bytes = project_history::preserve(path, *scratch_, buf_)
            ? project_write(e.storage_project(), buf_, kProjectFileMax) : 0;
    }
    bytes = recovery::append_revision(buf_, bytes, kProjectFileMax, random_identity());
    if (!bytes || !file_write_atomic(path, buf_, bytes, !as_new && !unchanged)) {
        err = uint8_t(StorageErr::Io);
        return false;
    }
    if (unchanged) project_history::discard_checkpoint(path, unchanged_revision);
    else project_history::prune(path);
    if (std::strcmp(earlier_.name, name) == 0) list_earlier(name);
    copy_name(cur_, name);
    forget(name);
    time = now_s();
    err = 0;
    return true;
}

// The cache compares mtime and size, but a save within the card's timestamp resolution (exFAT:
// 10 ms, FAT-style 2 s) with the same size would look unchanged: what we write we forget.
void Storage::forget(const char* name) {
    for (Cached* c = cache_; c < cache_ + ncache_; c++)
        if (strcasecmp(c->name, name) == 0) c->mtime_ns = -1;
}

void Storage::fill_entry(const char* name, const char* path, ProjectEntry& out) {
    std::memset(&out, 0, sizeof out);
    copy_name(out.name, name);
    Project& p = *scratch_;
    bool from_bak = false;
    if (!project_load_file(p, path, buf_, kProjectFileMax, &from_bak)) {
        out.flags = kProjBroken;
        return;
    }
    if (from_bak) out.flags |= kProjBroken;
    out.bpm = p.bpm;
    out.track_count = p.track_count;
    for (int pat = 0; pat < kPatterns; pat++) {
        out.colour[pat] = p.pattern_colour[pat];
        if (pattern_used(p, pat)) out.used_mask = uint16_t(out.used_mask | (1u << pat));
    }
}

// Lists Projects/, newest first. Unchanged files (same mtime and size) keep their cached entry,
// so a rescan after a save reads one file, not all of them.
void Storage::scan(Engine& e, bool quiet, bool set_same) {
    static ProjectListData before;   // storage thread only: the list as published, for a quiet rescan
    if (quiet) before = *list_;
    char base[512];
    std::snprintf(base, sizeof base, "%s/Projects", dir_);
    struct Found {
        char name[kProjectNameLen];
        int64_t mt, size;
        bool bak, archived;
    };
    static Found found[kScanMax];   // storage thread only
    int nf = 0;
    if (DIR* d = ::opendir(base)) {
        while (dirent* de = ::readdir(d)) {
            if (nf >= kScanMax) break;
            if (!project_name_valid(de->d_name)) continue;
            char path[512], bak[520];
            if (!project_path(de->d_name, path, sizeof path)) continue;
            std::snprintf(bak, sizeof bak, "%s.bak", path);
            Found& f = found[nf];
            f.bak = stat_file(bak, nullptr, nullptr);
            f.archived = false;
            if (!stat_file(path, &f.mt, &f.size)) {
                if (!f.bak || !stat_file(bak, &f.mt, &f.size)) {
                    // A missing primary and backup must not hide a surviving Earlier folder.
                    project_history::File files[kProjectEarlierMax];
                    if (!project_history::list(path, files, *scratch_, buf_) ||
                        !stat_file(files[0].path, &f.mt, &f.size)) continue;
                    f.archived = true;
                }
            }
            copy_name(f.name, de->d_name);
            nf++;
        }
        ::closedir(d);
    }
    std::sort(found, found + nf, [](const Found& a, const Found& b) {
        return a.mt != b.mt ? a.mt > b.mt : std::strcmp(a.name, b.name) < 0;
    });
    for (Cached* c = cache_; c < cache_ + ncache_; c++) c->used = false;
    ProjectListData& L = *list_;
    L.gen++;
    L.total = uint16_t(nf);
    L.count = uint8_t(std::min(nf, kProjectListMax));
    nnames_ = nf;
    for (int i = 0; i < nf; i++) copy_name(names_[i], found[i].name);
    for (int i = 0; i < L.count; i++) {
        const Found& f = found[i];
        Cached* hit = nullptr;
        for (Cached* c = cache_; c < cache_ + ncache_; c++)
            if (std::strcmp(c->name, f.name) == 0) { hit = c; break; }
        if (hit == nullptr || hit->mtime_ns != f.mt || hit->size != f.size || f.archived) {
            if (hit == nullptr) {
                if (ncache_ < kScanMax) hit = &cache_[ncache_++];
                else hit = &cache_[i];   // full: reuse (rare; the list shows 48)
            }
            char path[512];
            project_path(f.name, path, sizeof path);
            copy_name(hit->name, f.name);
            hit->mtime_ns = f.archived ? -1 : f.mt;   // a restored primary may have the archive's time and size
            hit->size = f.size;
            fill_entry(f.name, path, hit->e);
        }
        hit->used = true;
        L.e[i] = hit->e;
        L.e[i].modified = uint32_t(f.mt / 1000000000);
        if (f.bak) L.e[i].flags |= kProjHasBak;
    }
    L.recovery = recovery_;
    L.recovery_time = recovery_time_;
    scan_templates(L);
    if (quiet) {   // the same list as before: keep its generation and publish nothing
        const uint32_t gen = L.gen;
        before.gen = gen;
        if (std::memcmp(&before, &L, sizeof L) == 0) {
            L.gen = gen - 1;
            if (!set_same) setlist_publish(e);
            return;
        }
    }
    e.project_list.write(L);
    setlist_publish(e);   // missing entries follow the folders
}

// Templates/ (WM12): the folders holding a project.kern (or its .bak), by name, the first kTemplatesMax.
void Storage::scan_templates(ProjectListData& L) {
    char base[512];
    std::snprintf(base, sizeof base, "%s/Templates", dir_);
    struct Name { char s[kProjectNameLen]; };
    static Name names[kScanMax];   // storage thread only
    int n = 0;
    if (DIR* d = ::opendir(base)) {
        while (dirent* de = ::readdir(d)) {
            if (n >= kScanMax) break;
            if (!project_name_valid(de->d_name)) continue;
            char path[512], bak[520];
            if (!template_path(de->d_name, path, sizeof path)) continue;
            std::snprintf(bak, sizeof bak, "%s.bak", path);
            if (!stat_file(path, nullptr, nullptr) && !stat_file(bak, nullptr, nullptr)) continue;
            copy_name(names[n++].s, de->d_name);
        }
        ::closedir(d);
    }
    std::sort(names, names + n, [](const Name& a, const Name& b) { return std::strcmp(a.s, b.s) < 0; });
    L.tmpl_count = uint8_t(std::min(n, kTemplatesMax));
    std::memset(L.tmpl_name, 0, sizeof L.tmpl_name);
    for (int i = 0; i < L.tmpl_count; i++) copy_name(L.tmpl_name[i], names[i].s);
}

// ---------------------------------------------------------------- FAV and RECENT (14 §7)

void Storage::read_favourites(Engine& e) {
    char path[512];
    std::snprintf(path, sizeof path, "%s/Favourites.txt", dir_);
    const size_t n = file_read(path, buf_, size_t(kFavTextMax));
    favourites_parse(*fav_, reinterpret_cast<const char*>(buf_), n);
    e.set_favourites(*fav_);
    fav_seen_ = e.favourites.version();   // as the file has it: nothing to write
}

void Storage::write_favourites() {
    char path[512];
    std::snprintf(path, sizeof path, "%s/Favourites.txt", dir_);
    const size_t n = favourites_write(*fav_, fav_text_, size_t(kFavTextMax));
    if (n > 0 && file_write_atomic(path, reinterpret_cast<const uint8_t*>(fav_text_), n, false)) return;
    std::fprintf(stderr, "kern-engine: writing %s failed\n", path);
}

// ---------------------------------------------------------------- the learned MIDI controllers (SM20)

void Storage::read_midimap(Engine& e) {
    char path[512];
    std::snprintf(path, sizeof path, "%s/MidiMap.txt", dir_);
    const size_t n = file_read(path, buf_, size_t(midi_learn::kTextMax));
    midi_learn::parse(*map_, reinterpret_cast<const char*>(buf_), n);
    e.set_midi_map(*map_);
    map_seen_ = e.midi_map.version();   // as the file has it: nothing to write
}

void Storage::write_midimap() {
    char path[512];
    std::snprintf(path, sizeof path, "%s/MidiMap.txt", dir_);
    const size_t n = midi_learn::write(*map_, map_text_, size_t(midi_learn::kTextMax));
    if (n > 0 && file_write_atomic(path, reinterpret_cast<const uint8_t*>(map_text_), n, false)) return;
    std::fprintf(stderr, "kern-engine: writing %s failed\n", path);
}

// ---------------------------------------------------------------- the set list (LV23)

void Storage::read_setlist() {
    char path[512];
    std::snprintf(path, sizeof path, "%s/setlist.txt", dir_);
    constexpr size_t kCap = 1u << 20;   // far more than 64 names and their comments
    const size_t n = file_read(path, buf_, kCap);
    int dropped = 0;
    setlist_parse(reinterpret_cast<const char*>(buf_), n, *set_, &dropped);
    if (n == 0 && stat_file(path, nullptr, nullptr))
        std::fprintf(stderr, "kern-engine: %s is empty, unreadable or over 1 MiB\n", path);
    if (dropped > 0)
        std::fprintf(stderr, "kern-engine: set list: %d names past the first %d left out\n", dropped, kSetListMax);
}

bool Storage::write_setlist() {
    char path[512];
    std::snprintf(path, sizeof path, "%s/setlist.txt", dir_);
    const size_t n = setlist_write(*set_, set_text_, kSetListTextMax);
    if (n > 0 && file_write_atomic(path, reinterpret_cast<const uint8_t*>(set_text_), n, false)) return true;
    std::fprintf(stderr, "kern-engine: writing %s failed\n", path);
    return false;
}

// The entry that opened when the engine knows it (and it still names the project), else the open
// project's first entry after the position (wrapping); a project outside the set keeps it.
void Storage::setlist_follow(int entry) {
    const SetList& S = *set_;
    if (entry >= 0 && entry < S.count && cur_[0] && strcasecmp(S.name[entry], cur_) == 0) {
        set_pos_ = entry;
    } else if (cur_[0] && !(set_pos_ >= 0 && set_pos_ < S.count && strcasecmp(S.name[set_pos_], cur_) == 0)) {
        const int f = setlist_find(S, cur_, set_pos_ + 1);
        if (f >= 0) set_pos_ = f;
    }
    if (set_pos_ >= S.count) set_pos_ = S.count - 1;
    if (set_pos_ < -1) set_pos_ = -1;
}

void Storage::setlist_publish(Engine& e) {
    static SetListData d;   // storage thread only
    d = SetListData{};
    SetList& S = *set_;
    for (int i = 0; i < S.count; i++) {
        bool found = false;
        for (int k = 0; k < nnames_ && !found; k++)
            if (strcasecmp(names_[k], S.name[i]) == 0) {
                copy_name(S.name[i], names_[k]);   // the folder's spelling: the engine compares exactly
                found = true;
            }
        if (!found) d.missing |= uint64_t(1) << i;
    }
    if (set_pos_ != set_pos_written_) write_session();
    d.gen = ++set_gen_;
    d.opened = opened_;
    d.pos = int16_t(set_pos_);
    d.list = S;
    e.setlist.write(d);
}

bool Storage::setlist_edit(const StorageRequest& req, uint8_t& err, char* name, uint8_t& number) {
    SetList& S = *set_;
    const int i = req.index;
    switch (req.flag) {
    case kSetAppend:
        if (!project_name_valid(name)) { err = uint8_t(StorageErr::Name); return false; }
        if (S.count >= kSetListMax) { err = uint8_t(StorageErr::Full); return false; }
        setlist_append(S, name);
        number = S.count;
        break;
    case kSetRemove:
    case kSetMove:
        // The engine's copy may be older than the list: the entry must still be the one it named.
        if (i < 0 || i >= S.count || strcasecmp(S.name[i], name) != 0) { err = uint8_t(StorageErr::Stale); return false; }
        if (req.flag == kSetRemove) {
            setlist_remove(S, i, &set_pos_);
        } else {
            const int to = int(req.gen) < S.count ? int(req.gen) : S.count - 1;
            setlist_move(S, i, to, &set_pos_);
            number = uint8_t(to + 1);
        }
        break;
    case kSetEnding:
        if (req.gen != set_gen_ || i < 0 || i >= S.count || strcasecmp(S.name[i], name) != 0) {
            err = uint8_t(StorageErr::Stale);
            return false;
        }
        S.ending[i] = setlist_ending(req.slot, req.dirty);
        break;
    case kSetClear: setlist_clear(S, &set_pos_); break;
    default: return false;
    }
    if (req.flag != kSetClear && req.flag != kSetEnding) setlist_follow(-1);
    if (!write_setlist()) err = uint8_t(StorageErr::Io);   // in effect for the session all the same
    return true;
}

// ---------------------------------------------------------------- requests

void Storage::opened_project(Engine& e, const StorageRequest& req) {
    copy_name(cur_, req.name);
    new_recovery_identity();
    refresh_recovery_baseline();
    if (req.flag) {
        // Explicit RECOVER may replace newer current edits with an older offered snapshot. It
        // starts a new lineage, with a durable checkpoint, so a failed later exit cannot select
        // those intentionally replaced edits just because their old generation was higher.
        char rp[512];
        const size_t n = recover_path(rp, sizeof rp) ? file_read(rp, buf_, kProjectFileMax) : 0;
        recovery::Snapshot s;
        const bool ok = recovery::read(buf_, n, s) && s.identity == offered_identity_ &&
                        s.generation == offered_generation_ && s.baseline == offered_baseline_ &&
                        !std::strcmp(s.name, cur_) && project_read(*scratch_, buf_, n) &&
                        write_autosave(*scratch_, true);
        if (!ok) {
            exit_save_failed_ = true;
            std::fprintf(stderr, "kern-engine: recovery checkpoint failed; saved project remains the fallback\n");
        }
    }
    dirty_ = req.dirty != 0;
    recovery_ = false;
    setlist_follow(req.index);
    ++opened_;
    write_session();
    scan(e);
}

bool Storage::poll(Engine& e) {
    // JAM REC first: a save or a list scan must not hold the ring up for long.
    export_reap(false);   // a worker that has ended
    preview_poll(e);
    const bool jam_busy = jam_.service(e.jam(), dir_, uint32_t(e.rate() + 0.5f));
    const bool take_busy = take_.service(e, dir_);   // both serviced every poll
    const bool jammed = jam_busy || take_busy;
    if (e.clock_mode() != clock_) {   // MIDI CLOCK changed on the panel: the rig keeps it
        clock_ = uint8_t(e.clock_mode());
        write_session();
    }
    if (e.click_out() != click_out_) {   // CLICK OUT changed on the panel: likewise
        click_out_ = uint8_t(e.click_out());
        write_session();
    }
    if (e.start_clip() != (start_clip_ != 0)) {   // start in CLIP changed on the panel: likewise
        start_clip_ = e.start_clip() ? 1 : 0;
        write_session();
    }
    if (e.tempo_glide() != glide_) {   // TEMPO GLIDE likewise (LV29)
        glide_ = uint8_t(e.tempo_glide());
        write_session();
    }
    {   // SETTINGS (23): the rig's other settings likewise
        bool changed = false;
        for (int i = 0; i < Engine::kRigCount; ++i)
            if (e.rig(i) != rig_[i]) {
                rig_[i] = uint8_t(e.rig(i));
                changed = true;
            }
        if (changed) write_session();
    }
    upd_poll(e);   // the card updater: a request in, a finished run out
    sys_poll(e);   // SETTINGS' readings and the backlight (every 2 s, sysinfo.cpp)
    // FAV and RECENT changed (a star, a machine picked): the card keeps them.
    if (const uint32_t fv = e.favourites.version(); fv != fav_seen_ && (fv & 1u) == 0 && e.favourites.read(*fav_, 4)) {
        fav_seen_ = fv;
        write_favourites();
    }
    // A controller learned or forgotten: the card keeps the map.
    if (const uint32_t mv = e.midi_map.version(); mv != map_seen_ && (mv & 1u) == 0 && e.midi_map.read(*map_, 4)) {
        map_seen_ = mv;
        write_midimap();
    }
    StorageRequest req;
    bool opened = false;
    for (;;) {
        if (!e.to_storage.pop(req)) return jammed || opened;
        if (req.op != StorageOp::Opened) break;
        // The engine swapped a loaded project in (IO-4): a note, not a request; the next one is
        // served in the same call.
        opened_project(e, req);
        opened = true;
    }
    StorageResult res{};
    res.op = req.op;
    res.flag = req.flag;
    res.slot = req.slot;
    char path[512];
    bool ok = false, rescan = false, quiet_scan = false;
    uint8_t err = 0;
    char name[kProjectNameLen];
    copy_name(name, req.name);
    notes_ = ProjectReadNotes{};
    load_fallback_ = 0;
    switch (req.op) {
    case StorageOp::SampleScan:
    case StorageOp::SampleAssign:
    case StorageOp::SampleAudition:
    case StorageOp::SampleAssignPath:
    case StorageOp::SampleEdit:
    case StorageOp::SampleDelete:
    case StorageOp::KitSave:
    case StorageOp::KitLoad:
    case StorageOp::SampleRename:
        break;   // on Engine::to_samples (storage_samples.cpp), never here
    case StorageOp::Save:
    case StorageOp::Load:
        ok = slot_path(req.slot, path, sizeof path);
        if (ok) {
            if (req.op == StorageOp::Load) ok = project_load_file(e.storage_project(), path, buf_, kProjectFileMax, nullptr, &notes_);
            else ok = project_save_file(e.storage_project(), path, buf_, kProjectFileMax);
        }
        if (!ok && req.op == StorageOp::Save) std::fprintf(stderr, "kern-engine: saving %s failed\n", path);
        break;
    case StorageOp::Autosave:
        if (strcasecmp(cur_, name) != 0) {   // UNDO's swap back or a cancel: another project is open
            copy_name(cur_, name);
            new_recovery_identity();
            refresh_recovery_baseline();
            setlist_follow(-1);
            setlist_publish(e);
        }
        copy_name(cur_, name);
        ok = write_autosave(e.storage_project(), req.dirty != 0);
        if (ok) {
            dirty_ = req.dirty != 0;
            ok = write_session();   // ordinary recovery also needs durable session metadata
        } else {
            std::fprintf(stderr, "kern-engine: autosave failed\n");
        }
        break;
    case StorageOp::ProjSave: {
        uint32_t t = 0;
        ok = save_project(e, name, req.flag != 0, err, t);
        res.time = t;
        if (ok) {
            copy_name(name, cur_);
            new_recovery_identity();
            refresh_recovery_baseline();
            recovery_ = false;
            dirty_ = false;
            write_session();
            rescan = true;
        } else if (name[0] == 0) {
            next_default_name(name);
        }
        break;
    }
    case StorageOp::ProjLoad: {
        uint32_t t = 0;
        if (req.index < 0) {   // by name: the set list's entry, not read ahead (LV23)
            if (!project_name_valid(name)) { err = uint8_t(StorageErr::Stale); break; }
        } else if (!index_name(req.index, req.gen, name)) {
            err = uint8_t(StorageErr::Stale);
            break;
        }
        ok = load_project(e.storage_project(), name, t);
        res.time = t;   // session.cfg names it at StorageOp::Opened, once it plays (IO-4)
        break;
    }
    case StorageOp::ProjEarlier:
        if (!index_name(req.index, req.gen, name)) { err = uint8_t(StorageErr::Stale); break; }
        list_earlier(name);
        res.earlier = earlier_;
        ok = true;
        break;
    case StorageOp::ProjEarlierOpen:
        ok = open_earlier(e, req, name, res.time, res.flag, err);
        break;
    case StorageOp::StageWrite:
        ok = write_stage_checkpoint(dir_, name, e, buf_);
        if (ok) publish_stage(e);
        break;
    case StorageOp::StageList:
        publish_stage(e);
        return true;
    case StorageOp::StageOpen:
    case StorageOp::StageDiscard: {
        if (req.index < 0 || size_t(req.index) >= stage_files_.size() || req.gen != stage_generation_) {
            err = uint8_t(StorageErr::Stale);
            break;
        }
        const auto& file = stage_files_[req.index];
        if (!stage_edits::unchanged(file)) {
            err = uint8_t(StorageErr::Stale);
            publish_stage(e);
            break;
        }
        if (req.op == StorageOp::StageDiscard) {
            copy_name(name, file.name);
            ok = stage_edits::discard(dir_, file);
            if (ok) publish_stage(e);
        } else {
            copy_name(res.tmpl, file.name);
            ok = project_load_file(e.storage_project(), file.path, buf_, kProjectFileMax, nullptr, &notes_) &&
                 stage_edits::unchanged(file);
        }
        if (!ok) err = uint8_t(StorageErr::Io);
        break;
    }
    case StorageOp::ProjNew: {
        Project& p = e.storage_project();
        if (req.flag == 2) {   // WM12: a template, read as a project is (its .bak if the file is cut)
            char tname[kProjectNameLen];
            copy_name(tname, req.name);
            copy_name(res.tmpl, tname);
            char path[512];
            if (!project_name_valid(tname) || !template_path(tname, path, sizeof path) ||
                !project_load_file(p, path, buf_, kProjectFileMax, nullptr, &notes_)) {
                err = uint8_t(StorageErr::Io);
                break;
            }
        } else if (req.flag == 1) {   // the demo
            factory_project(p);
            name_factory_patterns(p);
        } else {
            project_init(p);   // empty: the 8 default machines at their defaults, no steps
            const uint32_t key = e.key_last();   // WM1: in the key of the project open now
            p.key_root = uint8_t((key & 0xffu) % 12);
            p.key_scale = uint8_t(((key >> 8) & 0xffu) < uint32_t(kScaleCount) ? (key >> 8) & 0xffu : 0);
        }
        next_default_name(name);
        char was[kProjectNameLen];
        copy_name(was, cur_);
        uint32_t t = 0;
        ok = save_project(e, name, true, err, t);
        copy_name(cur_, was);   // still the open one until the engine has swapped (Opened, IO-4)
        res.time = t;
        if (ok) rescan = true;   // the new folder is in the list
        break;
    }
    case StorageOp::ProjDuplicate: {
        if (!index_name(req.index, req.gen, name)) { err = uint8_t(StorageErr::Stale); break; }
        // The bytes of whichever file opens: project.kern, or its .bak if that one is cut or broken
        // (review IO-9: a broken file was copied as it was, the good .bak ignored). Copied, not
        // re-encoded, so chunks this build does not know stay.
        char src[512], bak[520];
        project_path(name, src, sizeof src);
        std::snprintf(bak, sizeof bak, "%s.bak", src);
        bool from_bak = false;
        size_t n = 0;
        if (project_load_file(*scratch_, src, buf_, kProjectFileMax, &from_bak))
            n = file_read(from_bak ? bak : src, buf_, kProjectFileMax);
        if (n == 0) { err = uint8_t(StorageErr::Io); break; }
        // "<name> 2", "<name> 3", ...: the base shortened so the number fits.
        char cand[kProjectNameLen] = {};
        for (int k = 2; k < 1000; k++) {
            char num[8];
            const int nl = std::snprintf(num, sizeof num, " %d", k);
            int bl = int(std::strlen(name));
            if (bl + nl > kProjectNameLen - 1) bl = kProjectNameLen - 1 - nl;
            while (bl > 0 && name[bl - 1] == ' ') bl--;
            std::snprintf(cand, sizeof cand, "%.*s%s", bl, name, num);
            if (!name_taken(cand)) break;
        }
        char folder[512], dst[512];
        std::snprintf(folder, sizeof folder, "%s/Projects/%.23s", dir_, cand);
        ::mkdir(folder, 0755);
        forget(cand);
        ok = project_path(cand, dst, sizeof dst) && file_write_atomic(dst, buf_, n, false);
        if (!ok) err = uint8_t(StorageErr::Io);
        copy_name(name, cand);
        rescan = true;
        break;
    }
    case StorageOp::ProjRename: {   // WG2
        char old[kProjectNameLen];
        if (!index_name(req.index, req.gen, old)) { err = uint8_t(StorageErr::Stale); break; }
        char to[kProjectNameLen];
        copy_name(to, req.name);
        copy_name(name, to);
        if (!project_name_valid(to)) { err = uint8_t(StorageErr::Name); break; }
        const bool case_only = strcasecmp(old, to) == 0;
        if (std::strcmp(old, to) == 0 || (!case_only && name_taken(to))) { err = uint8_t(StorageErr::Exists); break; }
        char from[512], dst[512];
        std::snprintf(from, sizeof from, "%s/Projects/%.23s", dir_, old);
        std::snprintf(dst, sizeof dst, "%s/Projects/%.23s", dir_, to);
        const bool open = cur_[0] && strcasecmp(cur_, old) == 0;
        if (open) {
            if (req.dirty && !write_autosave(e.storage_project(), true)) {
                err = uint8_t(StorageErr::Io);
                break;
            }
            dirty_ = req.dirty != 0;
            copy_name(recovery_previous_, old);
            copy_name(pending_rename_, to);
            if (!write_session()) {
                pending_rename_[0] = 0;
                err = uint8_t(StorageErr::Io);
                break;
            }
        }
        ok = ::rename(from, dst) == 0;
        if (!ok) {
            if (open) {
                pending_rename_[0] = 0;
                write_session();
            }
            err = uint8_t(StorageErr::Io);
            break;
        }
        forget(old);
        if (open) {
            copy_name(cur_, to);
            // Until the directory rename is durable, keep both names in the journal so
            // startup can use the spelling that survived a cut.
            char folder[512];
            std::snprintf(folder, sizeof folder, "%s/Projects", dir_);
            const int fd = ::open(folder, O_RDONLY | O_DIRECTORY);
            if (fd >= 0) {
                if (::fsync(fd) == 0) pending_rename_[0] = 0;
                ::close(fd);
            }
            if (recovery_ && std::strcmp(recovery_name_, old) == 0) {
                char path[512];
                const size_t n = recover_path(path, sizeof path) ? file_read(path, buf_, kProjectFileMax) : 0;
                recovery::Snapshot s;
                if (recovery::read(buf_, n, s) && s.identity == offered_identity_ &&
                    s.generation == offered_generation_ && !std::strcmp(s.name, old)) {
                    copy_name(s.name, to);
                    recovery::rename_snapshot(buf_, n, s.name);
                    if (file_write_atomic(path, buf_, n, false)) copy_name(recovery_name_, to);
                }
            }
            write_session();
        }
        res.slot = open ? 1 : 0;
        SetList& S = *set_;
        bool moved = false;
        for (int i = 0; i < S.count; i++)
            if (strcasecmp(S.name[i], old) == 0) { copy_name(S.name[i], to); moved = true; }
        rescan = true;
        if (moved) write_setlist();
        break;
    }
    case StorageOp::ProjDelete: {
        char open_name[kProjectNameLen];
        copy_name(open_name, req.name);
        if (!index_name(req.index, req.gen, name)) { err = uint8_t(StorageErr::Stale); break; }
        if (open_name[0] && strcasecmp(open_name, name) == 0) { err = uint8_t(StorageErr::Current); break; }
        // Moved, never erased: Trash/<name> <yyyymmdd-hhmmss>[ k].
        char from[512], to[600], stamp[32];
        std::snprintf(from, sizeof from, "%s/Projects/%.23s", dir_, name);
        const time_t now = std::time(nullptr);
        struct tm tmv;
        localtime_r(&now, &tmv);
        std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tmv);
        for (int k = 1; k < 100; k++) {
            if (k == 1) std::snprintf(to, sizeof to, "%s/Trash/%s %s", dir_, name, stamp);
            else std::snprintf(to, sizeof to, "%s/Trash/%s %s %d", dir_, name, stamp, k);
            struct stat st;
            if (::stat(to, &st) != 0) break;
        }
        ok = ::rename(from, to) == 0;
        if (!ok) err = uint8_t(StorageErr::Io);
        rescan = true;
        break;
    }
    case StorageOp::Recover: {
        uint32_t t = 0;
        // Exactly the autosave that was offered (IO-3), not the newest, which may be this session's.
        refresh_recovery_baseline(); // the card may have changed since we published the offer
        char rp[512];
        const size_t n = recovery_ && recover_path(rp, sizeof rp) ? file_read(rp, buf_, kProjectFileMax) : 0;
        recovery::Snapshot s;
        const bool valid = recovery::read(buf_, n, s) && s.identity == offered_identity_ &&
             s.generation == offered_generation_ && s.baseline == offered_baseline_ && !std::strcmp(s.name, recovery_name_) &&
             (!cur_[0] || !std::strcmp(s.name, cur_));
        const bool superseded = valid && recovery_baseline_ && s.baseline != recovery_baseline_;
        if (superseded) err = uint8_t(StorageErr::Stale);
        ok = valid && !superseded && project_read(e.storage_project(), buf_, n, &notes_);
        if (ok) t = recovery_time_;
        res.time = t;
        if (ok) copy_name(name, s.name);
        recovery_ = false;   // session.cfg says so at Opened, once it plays
        if (!ok) write_session();   // a broken offer is not offered again
        rescan = true;
        break;
    }
    case StorageOp::Dismiss:
        // Dismiss exactly the offered history, not newer edits made during the current session.
        // With no offer this command is idempotent and cannot disable valid crash protection.
        if (recovery_ && offered_identity_ == recovery_identity_ && !std::strcmp(recovery_name_, cur_))
            recovery_floor_ = std::max(recovery_floor_, offered_generation_);
        recovery_ = false;
        write_session();   // else the next start offers it again
        ok = true;
        rescan = true;
        break;
    case StorageOp::Opened:
        break;   // answered above, without a result
    case StorageOp::Rescan: {
        // A page opening asks too (the panel's MENU, the screen's tabs): a PC copy onto the card
        // shows without a restart. Nothing new on the card: nothing is published (quiet).
        const SetList before = *set_;
        read_setlist();   // a set list written on a PC since (LV23)
        setlist_follow(-1);
        set_same_ = std::memcmp(&before, set_, sizeof before) == 0;
        ok = true;
        rescan = true;
        quiet_scan = true;
        break;
    }
    case StorageOp::Preload: {   // the set list's next entry, read ahead into its own buffer (LV23)
        uint32_t t = 0;
        ok = project_name_valid(name) && load_project(e.preload_project(), name, t);
        res.time = t;
        if (!ok) std::fprintf(stderr, "kern-engine: set list: %s did not open\n", name);
        // Its samples into RAM now too, the point of reading ahead (15 SP5). Never at the cost of
        // the song playing: a sample with no room left without retiring others fails the preload,
        // and NEXT reads the project at the press as MENU's load does, which makes the room then.
        if (ok) {
            resolve_samples(e, e.preload_project(), false);
            if (lacked_room_) {
                ok = false;
                std::fprintf(stderr, "kern-engine: set list: no room for %s's samples while a song plays\n", name);
            }
        }
        break;
    }
    case StorageOp::Export: {
        uint8_t why = 0;
        ok = export_start(e, req, why);
        res.slot = why;
        break;
    }
    case StorageOp::SetListEdit: {
        uint8_t number = 0;
        ok = setlist_edit(req, err, name, number);
        res.slot = number;
        if (ok) setlist_publish(e);
        break;
    }
    case StorageOp::PresetScan:
    case StorageOp::PresetSave:
    case StorageOp::PresetRename:
    case StorageOp::PresetDelete:
    case StorageOp::FxUserScan:
    case StorageOp::FxUserSave:
    case StorageOp::FxUserDelete:
        ok = preset_op(e, req, err, name);
        break;
    }
    if (rescan) scan(e, quiet_scan, quiet_scan && set_same_);
    res.ok = uint8_t(ok);
    res.err = StorageErr(err);
    res.earlier_fallback = load_fallback_;
    if (req.op == StorageOp::ProjSave && ok) res.earlier = earlier_;
    copy_name(res.name, name);
    if (ok && (req.op == StorageOp::Load || req.op == StorageOp::ProjLoad || req.op == StorageOp::ProjEarlierOpen || req.op == StorageOp::StageOpen || req.op == StorageOp::Recover ||
               req.op == StorageOp::Preload || (req.op == StorageOp::ProjNew && req.flag == 2))) {   // a template's samples
        if (req.op != StorageOp::Preload) resolve_samples(e, e.storage_project());   // Preload: above
        res.missing_samples = uint8_t(missing_samples_ < 255 ? missing_samples_ : 255);
        std::memcpy(res.missing_sample, missing_sample_, sizeof res.missing_sample);
        res.missing_tracks = notes_.missing_tracks;
        std::memcpy(res.missing_key, notes_.missing_key, sizeof res.missing_key);
    }
    while (!e.from_storage.push(res)) {
        const timespec ts{0, 1000000};
        nanosleep(&ts, nullptr);
    }
    return true;
}

void Storage::run(Engine& e, const std::atomic<bool>& quit) {
    while (!quit.load(std::memory_order_acquire)) {
        if (!poll(e) && !preset_poll(e) && !sample_poll(e)) {   // presets, then samples, wait behind projects
            const timespec ts{0, 5000000};
            nanosleep(&ts, nullptr);
        }
    }
}

}  // namespace kern
