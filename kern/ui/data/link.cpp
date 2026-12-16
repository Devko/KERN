#include "ui/data/link.hpp"
#include <dirent.h>
#include <signal.h>
#include <sys/mman.h>
#include <cerrno>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include "core/crossfade.hpp"
#include "platform/platform.hpp"

namespace kern::ui {

Link::~Link() { detach(); }

void Link::detach() {
    if (shm_ && owned_map_) munmap(shm_, sizeof(ShmLayout));
    shm_ = nullptr;
    owned_map_ = false;
    // The next segment (a restarted engine) starts its counters over: read its views afresh.
    heartbeat_ = 0;
    heartbeat_t_ = 0;
    ev_seq_ = sv_seq_ = so_seq_ = 0;
    ev_read_ = false;
    cat_seq_ = 0;
    cat_read_ = false;
    pidx_seq_ = 0;
    pidx_read_ = false;
    cpu_pct_ = -1;
    prev_ = EngineView{};
}

// The segment's engine process is gone (crashed or killed); pid 0 (the demo) never is.
static bool engine_gone(const ShmLayout* s) {
    const pid_t pid = static_cast<pid_t>(s->header.engine_pid);
    return pid > 0 && kill(pid, 0) != 0 && errno == ESRCH;
}

// True when /dev/shm holds something that may be an engine segment (<prefix>-<id>, not vmidi).
// Checked first so a missing engine costs a directory scan, not a log line from shm_attach.
static bool engine_segment_present() {
    const char* prefix = std::getenv("KERN_SHM_PREFIX");
    if (!prefix || !*prefix) prefix = "kern";
    const size_t n = std::strlen(prefix);
    DIR* d = opendir("/dev/shm");
    if (!d) return true;   // unknown: let shm_attach decide
    bool found = false;
    while (dirent* e = readdir(d)) {
        if (std::strncmp(e->d_name, prefix, n) == 0 && e->d_name[n] == '-' &&
            std::strncmp(e->d_name + n + 1, "vmidi-", 6) != 0) { found = true; break; }
    }
    closedir(d);
    return found;
}

// Counts and indices the pages use as array bounds, held to the arrays once after a good read
// (a newer or broken engine must not walk the UI off an array).
template <class T, class N>
static void cap(T& v, N n) { if (v > T(n)) v = T(n); }
template <class T, class N>
static void index_or(T& v, N n, T none) { if (v < 0 || v >= T(n)) v = none; }

static void clamp_view(EngineView& ev) {
    cap(ev.track_count, kMaxTracks);
    cap(ev.selected_track, ev.track_count > 0 ? ev.track_count - 1 : 0);
    // A writer before SQ3 (kViewVersion 23) has 32 steps and 16 patterns: the 64-step and 128-pattern
    // fields from its own, so every page reads those alone.
    if (ev.version < 23) view_widen(ev);
    for (TrackView& t : ev.tracks) {
        cap(t.length, kTrackSteps);
        index_or(t.playing_step, kTrackSteps, uint8_t(255));
    }
    cap(ev.cycle_steps, kTrackSteps * 4);
    for (uint8_t& sp : ev.track_speed) index_or(sp, kSpeeds, uint8_t(kSpeedX1));
    for (uint8_t& md : ev.track_mode) index_or(md, kPlayModes, uint8_t(kPlayFwd));
    for (auto& n : ev.pattern_names) n[kPatternNameLen - 1] = 0;
    index_or(ev.pattern, kPatternSlots, uint8_t(0));
    index_or(ev.queued_pattern, kPatternSlots, uint8_t(255));
    index_or(ev.click_out, kClickOuts, uint8_t(kClickOutMain));
    for (uint8_t& sd : ev.xf_side) index_or(sd, kXfSides, uint8_t(kXfThru));   // v47 (LV38)
    index_or(ev.set_xf_curve, kXfCurves, uint8_t(kXfCurveDefault));
    index_or(ev.set_cue_out, 2, uint8_t(0));
    cap(ev.arp_held_count, sizeof ev.arp_notes);
    cap(ev.chain_len, kChainLen);
    index_or(ev.chain_pos, kChainLen, uint8_t(255));
    index_or(ev.chain_next, kChainLen, uint8_t(255));
    cap(ev.proj_count, kProjectListMax);
    index_or(ev.proj_current, ev.proj_count, uint8_t(255));
    cap(ev.rec_track, kMaxTracks - 1);
    cap(ev.rec_erase_count, sizeof ev.rec_erase_notes);
    cap(ev.macro_learn_count, kMacroTargets);
    index_or(ev.macro_learn, kMacros, int8_t(-1));
    for (uint8_t& c : ev.macro_count) cap(c, kMacroTargets);
    cap(ev.preset_track, kMaxTracks - 1);
    cap(ev.preset_count, kPresetListMax);
    cap(ev.preset_factory, ev.preset_count);
    cap(ev.preset_ncat, kPresetCategoriesMax);
    index_or(ev.preset_current, ev.preset_count, int16_t(-1));
}

static void clamp_view(SurfaceView& sv) {
    index_or(sv.held_step, kTrackSteps, uint8_t(255));
    cap(sv.step_page, kTrackSteps / 32 - 1);
    cap(sv.step_window, kTrackSteps / 8 - 1);
    cap(sv.pattern_page, kPatternSlots / 64 - 1);
    cap(sv.pattern_bank, kPatternSlots / 16 - 1);
    if (!sv.held_steps64 && sv.held_steps) sv.held_steps64 = sv.held_steps;   // a publisher before SQ3
    index_or(sv.held_track, kMaxTracks, uint8_t(255));
    index_or(sv.held_steps_track, kMaxTracks, uint8_t(255));
}

// The catalogue (ipc/catalog.hpp): the count held to the array, every string terminated, so a
// newer or broken engine cannot walk a page off an entry or a name.
template <std::size_t N>
static void terminate(char (&s)[N]) { s[N - 1] = 0; }

static void clamp_catalog(MachineCatalog& c) {
    cap(c.count, kMaxMachines);
    for (auto& n : c.category_name) terminate(n);
    for (MachineEntry& e : c.entries) {
        terminate(e.key);
        terminate(e.name);
        terminate(e.short_name);
    }
}

bool Link::try_attach() {
    if (shm_) return true;
    if (!engine_segment_present()) return false;
    shm_ = shm_attach(0);
    owned_map_ = shm_ != nullptr;
    cat_seq_ = 0;
    cat_read_ = false;
    heartbeat_t_ = 0;
    // A restarted kern-ui: the presses a crashed one never released end now (SF-4).
    if (shm_) control(Control::kControlCount, EventKind::Release);
    return shm_ != nullptr;
}

bool Link::read(Model& m, double now) {
    if (!shm_) {
        const bool was = m.engine || m.online;
        m.engine = m.online = false;
        return was;
    }
    bool changed = false;

    // Heartbeat: the audio thread bumps it every block. 1 s without a bump = engine gone; an
    // attached (not demo) segment is then dropped so a restarted engine can be found again. A
    // heartbeat that did not move since the last frame asks whether the engine process still
    // exists (one kill(pid, 0)): a crash detaches at once, not after the 2 s stall with dead touch.
    const uint64_t hb = shm_->header.heartbeat.load(std::memory_order_relaxed);
    const bool stalled = hb == heartbeat_ && heartbeat_t_ != 0;
    if (!stalled) { heartbeat_ = hb; heartbeat_t_ = now; }
    const bool online = now - heartbeat_t_ < 1.0;
    if (online != m.online) { m.online = online; changed = true; }
    if ((stalled && engine_gone(shm_)) || (!online && owned_map_ && now - heartbeat_t_ > 2.0)) {
        detach();
        m.engine = m.online = false;
        return true;
    }

    const uint32_t evs = shm_->engine.version();
    if ((!ev_read_ || evs != ev_seq_) && shm_->engine.read(ev_tmp_)) {
        ev_read_ = true;
        ev_seq_ = evs;
        clamp_view(ev_tmp_);
        std::memcpy(&m.ev, &ev_tmp_, sizeof(EngineView));
        if (!m.engine) changed = true;
        m.engine = true;
        m.ph.publish(now, m.ev.frame, position16(m.ev), m.ev.bpm, m.ev.playing != 0);
        // Compare against the previous copy with the ever-changing counters masked out.
        const uint32_t v = m.ev.version, sp = m.ev.seq_publish;
        const uint64_t fr = m.ev.frame;
        const float cpu = m.ev.cpu_load;
        m.ev.version = prev_.version; m.ev.seq_publish = prev_.seq_publish; m.ev.frame = prev_.frame;
        m.ev.cpu_load = prev_.cpu_load;
        prev_.viz_seq = m.ev.viz_seq;   // the bands themselves still invalidate the screen
        if (std::memcmp(&m.ev, &prev_, sizeof(EngineView)) != 0) changed = true;
        m.ev.version = v; m.ev.seq_publish = sp; m.ev.frame = fr; m.ev.cpu_load = cpu;
        const int pct = int(std::lround(cpu * 100.f));
        if (pct != cpu_pct_) { cpu_pct_ = pct; changed = true; }
        std::memcpy(&prev_, &m.ev, sizeof(EngineView));
    }
    const uint32_t svs = shm_->surface.version();
    if (svs != sv_seq_ && shm_->surface.read(sv_tmp_)) {
        clamp_view(sv_tmp_);
        // The panel publishes at 60 Hz even at rest. Ignore its heartbeat and
        // elapsed knob times once every turn indicator has faded.
        m.sv.seq_publish = sv_tmp_.seq_publish;
        for (int i = 0; i < 8; ++i)
            if (m.sv.qlink_last_turn_s[i] >= 1.5f && sv_tmp_.qlink_last_turn_s[i] >= 1.5f)
                m.sv.qlink_last_turn_s[i] = sv_tmp_.qlink_last_turn_s[i];
        if (std::memcmp(&m.sv, &sv_tmp_, sizeof m.sv) != 0) changed = true;
        std::memcpy(&m.sv, &sv_tmp_, sizeof(SurfaceView));
        sv_seq_ = svs;
    }
    const uint32_t sos = shm_->surface_out.version();
    if (sos != so_seq_ && shm_->surface_out.read(so_tmp_)) {
        m.so.frame = so_tmp_.frame;
        m.so.oled_dirty = so_tmp_.oled_dirty;
        if (std::memcmp(&m.so, &so_tmp_, sizeof m.so) != 0) {
            std::memcpy(&m.so, &so_tmp_, sizeof(SurfaceOut));
            changed = true;
        }
        so_seq_ = sos;
    }

    // The machine catalogue (14 MR5): after an attach, and when its seqlock counter moved since
    // the last good read (the engine writes it once at start). Never written (counter 0): no
    // catalogue, the pages fall back to their compiled names (ui/app/machines.hpp).
    const uint32_t cs = shm_->catalog.version();
    if (!cat_read_ || cs != cat_seq_) {
        if (cs == 0) {
            cat_read_ = true;
            cat_seq_ = 0;
            if (m.catalog.generation != 0) { m.catalog = MachineCatalog{}; changed = true; }
        } else if (shm_->catalog.read(cat_tmp_)) {
            clamp_catalog(cat_tmp_);
            cat_read_ = true;
            cat_seq_ = cs;
            if (std::memcmp(&m.catalog, &cat_tmp_, sizeof(MachineCatalog)) != 0) {
                std::memcpy(&m.catalog, &cat_tmp_, sizeof(MachineCatalog));
                changed = true;
            }
        }
    }

    // The preset index (14 §7 search), the same way.
    const uint32_t ps = shm_->preset_index.version();
    if (!pidx_read_ || ps != pidx_seq_) {
        if (ps == 0) {
            pidx_read_ = true;
            pidx_seq_ = 0;
            if (m.preset_index.generation != 0) { m.preset_index.generation = 0; m.preset_index.count = 0; changed = true; }
        } else if (shm_->preset_index.read(pidx_tmp_)) {
            cap(pidx_tmp_.count, kPresetIndexMax);
            for (PresetIndexEntry& e : pidx_tmp_.e) {
                terminate(e.name);
                terminate(e.category);
            }
            pidx_read_ = true;
            pidx_seq_ = ps;
            std::memcpy(&m.preset_index, &pidx_tmp_, sizeof(PresetIndex));
            changed = true;
        }
    }

    m.ph.advance(now);
    m.frame_now = m.ph.frame(now);
    return changed;
}

bool Link::send(const Command& c) {
    if (!shm_ || !shm_->ui_to_engine.push(c)) { ++dropped_; return false; }
    return true;
}

bool Link::control(Control c, EventKind k, int16_t value) {
    ControlEvent e{};
    e.control = c;
    e.kind = k;
    e.value = value;
    return control(e);
}

bool Link::control(ControlEvent e) {
    e.time_ns = sys::now_ns();
    if (!shm_ || !shm_->ui_controls.push(e)) { ++dropped_; return false; }
    return true;
}

}  // namespace kern::ui
