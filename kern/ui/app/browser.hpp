// KERN UI: the browser's machine and sample levels (docs/concept/14-machines.md §7: one browser,
// three levels, category, machine, preset; 15-sampler.md SP7: a SAMPLES level for SAMPLER tracks).
// Pure (no GL, no App): host-tested in tests/test_ui_browser.cpp; app/preset_sheet.cpp draws the
// sheet and sends the commands, app/sound.cpp opens it.
//
// Machines come from the catalogue (machines.hpp: Model::catalog, the compiled table without one),
// so a machine the engine adds shows in its category with no UI edit. Samples come from EngineView
// v25: the folder being browsed (sample_dir, sample[]) and the selected track's zones; v31: the
// audition (a file heard before it is assigned).
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "core/machines.hpp"
#include "ipc/commands.hpp"
#include "ipc/views.hpp"
#include "ui/app/machines.hpp"
#include "ui/app/perform_logic.hpp"   // kDelArmS: the two-tap window, the same as DELETE's

namespace kern::ui::mbrowse {

constexpr int kAll = -1;      // the category tab that shows every machine
constexpr int kRecent = -2;   // v33: the last 16 machines used (the card's, any project)
constexpr int kFav = -3;      // v33: starred machines and machines with a starred preset
constexpr int kSearch = -4;   // the search's machines (14 §7: names, tags, preset names)

// The tab row (14 §7 "tabs"): FAV, RECENT, ALL, the engine's categories, then SEARCH.
constexpr int kTabCells = 3 + kMachineCategories + 1;
inline int tab_of_cell(int c) { return c == kTabCells - 1 ? kSearch : c - 3; }
inline int cell_of_tab(int t) { return t == kSearch ? kTabCells - 1 : t + 3; }
inline const char* tab_label(int t) {
    switch (t) {
    case kAll: return "ALL";
    case kRecent: return "RECENT";
    case kFav: return "FAV";
    case kSearch: return "SEARCH";
    default: return category_label(t);
    }
}

// FAV, RECENT and the full pools as the engine publishes them (EngineView v33); empty before.
struct Lists {
    uint64_t fav = 0, fav_presets = 0, full = 0;
    uint8_t recent[16];
    Lists() { std::memset(recent, 255, sizeof recent); }
};
inline Lists lists_of(const EngineView& ev) {
    Lists l;
    if (ev.version < 33) return l;
    l.fav = ev.machine_fav;
    l.fav_presets = ev.machine_fav_presets;
    l.full = ev.machine_full;
    std::memcpy(l.recent, ev.machine_recent, sizeof l.recent);
    return l;
}
inline bool has(uint64_t mask, int m) { return m >= 0 && m < 64 && (mask >> m & 1u) != 0; }
inline bool starred(const Lists& l, int m) { return has(l.fav, m); }
inline bool pool_full(const Lists& l, int m) { return has(l.full, m); }

// ---------------------------------------------------------------- machines

// Machines in category `cat` (kAll: every one the engine knows).
inline int category_size(int cat) {
    int k = 0;
    for (int m = 0, n = machines_known(); m < n; ++m) k += cat == kAll || machine_category(m) == cat;
    return k;
}
// The machine column under a tab: MachineIds in category order (ALL: by category, then by id, so
// the drums come together), at most `max`.
inline int machines_in(int cat, uint8_t* out, int max) {
    int k = 0;
    const int n = machines_known();
    if (cat != kAll) {
        for (int m = 0; m < n && k < max; ++m)
            if (machine_category(m) == cat) out[k++] = uint8_t(m);
        return k;
    }
    for (int c = 0; c < kMachineCategories; ++c)
        for (int m = 0; m < n && k < max; ++m)
            if (machine_category(m) == c) out[k++] = uint8_t(m);
    for (int m = 0; m < n && k < max; ++m)   // a category this UI does not know: at the end
        if (machine_category(m) < 0) out[k++] = uint8_t(m);
    return k;
}
// The column under FAV and RECENT (and the categories, as above). FAV: by category order, as ALL;
// RECENT: the newest first.
inline int machines_in(int cat, const Lists& l, uint8_t* out, int max) {
    if (cat == kRecent) {
        int k = 0;
        for (int i = 0; i < 16 && k < max; ++i)
            if (l.recent[i] != 255 && l.recent[i] < machines_known()) out[k++] = l.recent[i];
        return k;
    }
    if (cat == kFav) {
        uint8_t all[kMaxMachines];
        const int n = machines_in(kAll, all, kMaxMachines);
        int k = 0;
        for (int i = 0; i < n && k < max; ++i)
            if (has(l.fav, all[i]) || has(l.fav_presets, all[i])) out[k++] = all[i];
        return k;
    }
    return machines_in(cat, out, max);
}
inline int category_size(int cat, const Lists& l) {
    uint8_t buf[kMaxMachines];
    return machines_in(cat, l, buf, kMaxMachines);
}

// The tab the browser opens on: the track's machine's category, so its machine is in the column.
inline int open_category(int machine) { return machine_category(machine) >= 0 ? machine_category(machine) : kAll; }
// After a tab change or a machine change: the tab still shows the machine, else the machine's.
inline int follow_category(int cat, int machine) {
    return cat == kAll || machine_category(machine) == cat ? cat : open_category(machine);
}
// The same where FAV, RECENT or the search may hold it: a list that has the machine stays.
inline int follow_tab(int tab, int machine, const Lists& l, const uint8_t* shown = nullptr, int nshown = 0) {
    if (tab == kFav || tab == kRecent) {
        uint8_t buf[kMaxMachines];
        const int n = machines_in(tab, l, buf, kMaxMachines);
        for (int i = 0; i < n; ++i) if (buf[i] == machine) return tab;
        return open_category(machine);
    }
    if (tab == kSearch) {
        for (int i = 0; i < nshown; ++i) if (shown[i] == machine) return tab;
        return open_category(machine);
    }
    return follow_category(tab, machine);
}
// A tap on machine `tapped` changes the track's machine (SetMachine) unless it plays it already.
inline bool changes_machine(int current, int tapped) { return tapped >= 0 && tapped < machines_known() && tapped != current; }

// Machines whose sound is samples (the catalogue's kMachSampleMap: SAMPLER, LOOP, GRAIN; else its SAMPLE
// category; MachineId::Sampler without a catalogue): the browser has a SAMPLES level for them.
inline bool takes_samples(int m) {
    if (machine_flags(m) & kMachSampleMap) return true;
    const int c = machine_category(m);
    if (c >= 0 && std::strcmp(category_label(c), "SAMPLE") == 0) return true;
    return m == int(MachineId::Sampler);
}
// A sample machine that plays one file (LOOP, GRAIN: kMachOneSample): ASSIGN takes a file, TO ZONE none.
inline bool one_sample(int m) {
    if (published_catalog()) return (machine_flags(m) & kMachOneSample) != 0;
    return m == int(MachineId::Loop) || m == int(MachineId::Grain);   // no catalogue: the compiled machines
}
// The machine's tags in a line: "WAVETABLE · POLY · WERK" (core/machines.hpp names; at most
// `max_tags`, "" with none or no catalogue).
inline void tag_line(int m, char* out, std::size_t n, int max_tags = 3) {
    if (n == 0) return;
    out[0] = 0;
    const uint32_t tags = machine_tags(m);
    std::size_t len = 0;
    int k = 0;
    for (int b = 0; b < 32 && k < max_tags; ++b) {
        if (!(tags >> b & 1u)) continue;
        const char* name = machine_tag_name(b);
        if (!name[0]) continue;
        const int w = std::snprintf(out + len, n - len, "%s%s", k ? " \xC2\xB7 " : "", name);
        if (w < 0 || std::size_t(w) >= n - len) { out[len] = 0; break; }
        len += std::size_t(w);
        ++k;
    }
}

// ---------------------------------------------------------------- search (14 §7)

// Typed on the sheet's keys (A-Z, 0-9, '-', space), matched anywhere in a name, case aside.
constexpr int kQueryMax = 17;
inline bool contains(const char* hay, std::size_t n, const char* q) {
    const std::size_t ql = std::strlen(q);
    if (ql == 0) return false;
    std::size_t hl = 0;
    while (hl < n && hay[hl]) ++hl;
    auto up = [](char c) { return c >= 'a' && c <= 'z' ? char(c - 32) : c; };
    for (std::size_t i = 0; i + ql <= hl; ++i) {
        std::size_t k = 0;
        while (k < ql && up(hay[i + k]) == up(q[k])) ++k;
        if (k == ql) return true;
    }
    return false;
}
// A machine found by its own words: name, short name, category, tags.
inline bool machine_matches(int m, const char* q) {
    if (contains(machine_label(m), 64, q) || contains(machine_short(m), 8, q)) return true;
    if (machine_category(m) >= 0 && contains(category_label(machine_category(m)), 16, q)) return true;
    const uint32_t tags = machine_tags(m);
    for (int b = 0; b < 32; ++b)
        if ((tags >> b & 1u) && contains(machine_tag_name(b), 16, q)) return true;
    return false;
}
// One result: the machine itself, a factory preset (the engine's PresetIndex entry), or a user
// preset of the browsed machine (the view's list; user presets of other machines are on the card
// only, the search does not reach them).
enum class HitKind : uint8_t { Machine, Factory, User };
struct Hit {
    uint8_t machine;
    HitKind kind;
    int16_t entry;   // Factory: PresetIndex entry; User: the view's list index
};
constexpr int kHitsMax = 512;
// Results grouped by machine, machines in ALL's order (by category); a machine's own hit first.
inline int search(const char* q, const EngineView& ev, Hit* out, int max) {
    if (!q || !q[0]) return 0;
    uint8_t order[kMaxMachines];
    const int nm = machines_in(kAll, order, kMaxMachines);
    const PresetIndex* x = published_preset_index();
    const bool list = ev.version >= 18 && ev.preset_machine != 255;
    int k = 0;
    for (int i = 0; i < nm && k < max; ++i) {
        const int m = order[i];
        if (machine_matches(m, q)) out[k++] = Hit{uint8_t(m), HitKind::Machine, -1};
        if (x)
            for (int e = 0; e < int(x->count) && k < max; ++e)
                if (x->e[e].machine == m && (contains(x->e[e].name, kIndexNameLen, q) || contains(x->e[e].category, kIndexCatLen, q)))
                    out[k++] = Hit{uint8_t(m), HitKind::Factory, int16_t(e)};
        if (list && ev.preset_machine == m)
            for (int e = ev.preset_factory; e < std::min<int>(ev.preset_count, kPresetListMax) && k < max; ++e)
                if (contains(ev.preset[e].name, kPresetNameLen, q)) out[k++] = Hit{uint8_t(m), HitKind::User, int16_t(e)};
    }
    return k;
}
// The machines the results hold, in their order (the machine column under SEARCH).
inline int hit_machines(const Hit* h, int n, uint8_t* out, int max) {
    int k = 0;
    for (int i = 0; i < n && k < max; ++i)
        if (k == 0 || out[k - 1] != h[i].machine) out[k++] = h[i].machine;
    return k;
}
inline int hit_presets(const Hit* h, int n) {
    int k = 0;
    for (int i = 0; i < n; ++i) k += h[i].kind != HitKind::Machine;
    return k;
}
// A tap on a result: the machine (BrowseMachine), the machine with that factory preset
// (BrowseMachine b = index + 1), or the user preset (PresetLoad). False: nothing to send.
inline bool hit_cmd(const Hit& h, const EngineView& ev, int track, Command& out) {
    out = Command{};
    out.track = uint8_t(track);
    switch (h.kind) {
    case HitKind::Machine:
        out.type = Cmd::BrowseMachine;
        out.a = int16_t(h.machine);
        return true;
    case HitKind::Factory: {
        const PresetIndex* x = published_preset_index();
        if (!x || h.entry < 0 || h.entry >= int(x->count)) return false;
        out.type = Cmd::BrowseMachine;
        out.a = int16_t(h.machine);
        out.b = int32_t(x->e[h.entry].index) + 1;
        return true;
    }
    case HitKind::User:
        if (ev.preset_machine != h.machine || h.entry < 0 || h.entry >= ev.preset_count) return false;
        out.type = Cmd::PresetLoad;
        out.a = h.entry;
        out.b = int32_t(ev.preset_gen);
        return true;
    }
    return false;
}
// The result's name ("ACID LINE"; the machine's for a machine hit) and its category ("" for one).
inline const char* hit_name(const Hit& h, const EngineView& ev) {
    if (h.kind == HitKind::Factory)
        if (const PresetIndex* x = published_preset_index(); x && h.entry >= 0 && h.entry < int(x->count)) return x->e[h.entry].name;
    if (h.kind == HitKind::User && h.entry >= 0 && h.entry < kPresetListMax) return ev.preset[h.entry].name;
    return machine_label(h.machine);
}
inline const char* hit_category(const Hit& h) {
    if (h.kind == HitKind::Factory)
        if (const PresetIndex* x = published_preset_index(); x && h.entry >= 0 && h.entry < int(x->count)) return x->e[h.entry].category;
    return h.kind == HitKind::User ? "USER" : "";
}

// ---------------------------------------------------------------- stars (v33)

// The machine tap a version older than v33 sends: SetMachine, then the browse again on it.
inline bool has_browse_machine(const EngineView& ev) { return ev.version >= 33; }
inline Command star_machine_cmd(int m) {
    Command c{};
    c.type = Cmd::FavMachine;
    c.a = int16_t(m);
    return c;
}
inline Command star_preset_cmd(const EngineView& ev, int track, int index) {
    Command c{};
    c.type = Cmd::FavPreset;
    c.track = uint8_t(track);
    c.a = int16_t(index);
    c.b = int32_t(ev.preset_gen);
    return c;
}
inline bool preset_starred(const EngineView& ev, int i) {
    return ev.version >= 33 && i >= 0 && i < kPresetListMax && (ev.preset[i].flags & kPresetEntryFav) != 0;
}

// ---------------------------------------------------------------- the level-3 view

// What the column right of the machines shows: the machine's presets, or (a sample machine) the
// card's samples and the track's zones. A sample machine opens on SAMPLES: without samples it is
// silent, and its presets are ways to play (15 §4).
enum class View : uint8_t { Presets, Samples };
inline View open_view(int machine, int request) {
    if (!takes_samples(machine)) return View::Presets;
    if (request == 0) return View::Presets;
    return View::Samples;
}
// What SOUND asks the sheet to open on (its SAMPLES key: 1; the machine and preset rows: -1, the
// machine's own view); read once by the sheet when it opens.
inline int& open_request() {
    static int r = -1;
    return r;
}

// ---------------------------------------------------------------- samples (EngineView v25)

inline bool has_samples_view(const EngineView& ev) { return ev.version >= 25; }
inline int sample_count(const EngineView& ev) { return has_samples_view(ev) ? std::min<int>(ev.sample_count, kSampleListMax) : 0; }
inline bool sample_valid(const EngineView& ev, int i) { return i >= 0 && i < sample_count(ev); }
inline bool is_dir(const EngineView& ev, int i) { return sample_valid(ev, i) && (ev.sample[i].flags & kSampleEntryDir); }
inline bool is_kit(const EngineView& ev, int i) { return sample_valid(ev, i) && (ev.sample[i].flags & kSampleEntryKit); }
inline bool read_only(const EngineView& ev, int i) { return sample_valid(ev, i) && (ev.sample[i].flags & kSampleEntryReadOnly); }
inline bool list_read(const EngineView& ev) { return has_samples_view(ev) && ev.sample_gen != 0; }
inline bool at_top(const EngineView& ev) { return ev.sample_dir[0] == 0; }
// Folders in the list (they come first).
inline int dir_count(const EngineView& ev) {
    int k = 0;
    for (int i = 0; i < sample_count(ev); ++i) k += is_dir(ev, i);
    return k;
}
// The folder as a breadcrumb: "SAMPLES / DRUMS / 808" (the folder names as the card has them),
// cut from the left to `max_chars` ("… / 808 / KITS") so the folder you are in always shows.
inline void crumb_text(const char* dir, char* out, std::size_t n, std::size_t max_chars) {
    if (n == 0) return;
    char full[kSampleDirLen + 16] = {};
    std::size_t k = 0;
    auto put = [&](const char* s) { for (; *s && k + 1 < sizeof full; ++s) full[k++] = *s; };
    put("SAMPLES");
    for (const char* p = dir; *p;) {
        const char* e = std::strchr(p, '/');
        const std::size_t len = e ? std::size_t(e - p) : std::strlen(p);
        if (len) {
            put(" / ");
            for (std::size_t i = 0; i < len && k + 1 < sizeof full; ++i) full[k++] = p[i];
        }
        p += len + (e ? 1 : 0);
    }
    full[k] = 0;
    const char* show = full;
    if (k > max_chars && max_chars > 4) {
        // From the first " / " that leaves the tail within max_chars - 2 (room for the ellipsis).
        const char* cut = full + (k - (max_chars - 2));
        const char* sep = std::strstr(cut, " / ");
        show = sep ? sep + 3 : cut;
        std::snprintf(out, n, "\xE2\x80\xA6 / %s", show);
        return;
    }
    std::snprintf(out, n, "%s", show);
}
// How deep the folder is: 0 at the top (UP and TOP do nothing there).
inline int depth(const char* dir) {
    if (!dir[0]) return 0;
    int d = 1;
    for (const char* p = dir; *p; ++p) d += *p == '/' && p[1];
    return d;
}

// The selected track's zones (sample_track is the selected track; 0 on a track that is no SAMPLER).
inline int zones(const EngineView& ev, int track) {
    return has_samples_view(ev) && ev.sample_track == track ? std::min<int>(ev.sample_nzones, kSampleViewZones) : 0;
}
inline bool zone_missing(const EngineView& ev, int z) { return z >= 0 && z < kSampleViewZones && !ev.sample_zone_loaded[z]; }
inline int missing_count(const EngineView& ev, int track) {
    int k = 0;
    for (int z = 0; z < zones(ev, track); ++z) k += zone_missing(ev, z);
    return k;
}
inline bool all_keys(int lo, int hi) { return lo <= 0 && hi >= 127; }
inline bool all_vels(int lo, int hi) { return lo <= 1 && hi >= 127; }
// "C1–G2", "C3" (one key), "ALL KEYS".
inline void key_range(int lo, int hi, char* out, std::size_t n) {
    if (all_keys(lo, hi)) { std::snprintf(out, n, "%s", "ALL KEYS"); return; }
    char a[8], b[8];
    kern::note_name(lo, a, int(sizeof a));
    kern::note_name(hi, b, int(sizeof b));
    if (lo == hi) std::snprintf(out, n, "%s", a);
    else std::snprintf(out, n, "%s\xE2\x80\x93%s", a, b);
}
// "V 1–64", "ALL VEL".
inline void vel_range(int lo, int hi, char* out, std::size_t n) {
    if (all_vels(lo, hi)) std::snprintf(out, n, "%s", "ALL VEL");
    else std::snprintf(out, n, "V %d\xE2\x80\x93%d", lo, hi);
}
// "ROOT C3", "FILE ROOT" (255: the file's own, from its smpl chunk or name).
inline void root_text(int root, char* out, std::size_t n) {
    if (root == 255 || root < 0 || root > 127) { std::snprintf(out, n, "%s", "FILE ROOT"); return; }
    char a[8];
    kern::note_name(root, a, int(sizeof a));
    std::snprintf(out, n, "ROOT %s", a);
}
// The zone playing a file of this name (the view names a zone by its file name), -1 none.
inline int zone_of(const EngineView& ev, int track, const char* name) {
    for (int z = 0; z < zones(ev, track); ++z)
        if (std::strncmp(ev.sample_zone_name[z], name, kSampleEntryLen) == 0) return z;
    return -1;
}

// The entry picked in the list (a tap picks a file and auditions it; nothing is assigned until
// ASSIGN): held by name, so a list read again (another sample_gen) keeps the pick where the file
// still is.
struct Pick {
    int index = -1;
    uint32_t gen = 0;
    char name[kSampleEntryLen] = {};
    void set(const EngineView& ev, int i) {
        if (!sample_valid(ev, i)) { clear(); return; }
        index = i;
        gen = ev.sample_gen;
        std::memcpy(name, ev.sample[i].name, kSampleEntryLen);
        name[kSampleEntryLen - 1] = 0;
    }
    void clear() { index = -1; gen = 0; name[0] = 0; }
    // The entry now, -1 when it is gone (another folder, the file removed).
    int resolve(const EngineView& ev) {
        if (index < 0) return -1;
        if (gen == ev.sample_gen && sample_valid(ev, index)) return index;
        for (int i = 0; i < sample_count(ev); ++i)
            if (std::strncmp(ev.sample[i].name, name, kSampleEntryLen) == 0) { index = i; gen = ev.sample_gen; return i; }
        clear();
        return -1;
    }
};

// ---------------------------------------------------------------- audition (EngineView v31)

// Cmd::SampleAudition: a file of the list heard once at its own pitch (-6 dB) where CLICK OUT sends
// the click. Not an edit. A tap on a file picks it and plays it; a tap on the file heard (or still
// loading) stops it; another file starts over. Leaving the level (the sheet closes, PRESETS, another
// folder, another machine) stops it: the row that says what sounds is gone.
inline bool has_audition_view(const EngineView& ev) { return ev.version >= 31; }
enum class Aud : uint8_t { Off, Loading, Sounding };
// What entry i is doing: the view's audition names an entry of the list it publishes.
inline Aud audition_of(const EngineView& ev, int i) {
    if (!has_audition_view(ev) || ev.sample_audition == 0 || i < 0 || ev.sample_audition_entry != i || is_dir(ev, i)) return Aud::Off;
    return ev.sample_audition == 1 ? Aud::Loading : Aud::Sounding;
}
inline bool auditioning(const EngineView& ev) { return has_audition_view(ev) && ev.sample_audition != 0; }
inline Command audition_cmd(const EngineView& ev, int a, int entry = 0) {
    Command c{};
    c.type = Cmd::SampleAudition;
    c.a = int16_t(a);
    c.param = int16_t(a ? entry : 0);
    c.b = a ? int32_t(ev.sample_gen) : 0;
    return c;
}
// What a tap on entry i sends: a = 1 (play it, from the start) or a = 0 (it is the one heard or
// loading: stop). False: nothing (a folder, not an entry, an engine without the audition).
inline bool tap_audition(const EngineView& ev, int i, Command& out) {
    if (!has_audition_view(ev) || !sample_valid(ev, i) || is_dir(ev, i) || is_kit(ev, i)) return false;
    out = audition_cmd(ev, audition_of(ev, i) != Aud::Off ? 0 : 1, i);
    return true;
}
// Leaving the sample level: a = 0 when something is heard or loading.
inline bool stop_on_leave(const EngineView& ev, Command& out) {
    if (!auditioning(ev)) return false;
    out = audition_cmd(ev, 0);
    return true;
}
// The sheet was at the sample level and is not now (closed, PRESETS, a machine without samples).
inline bool left_level(bool was_at, bool now_at) { return was_at && !now_at; }
// Where the audition is heard (CLICK OUT, EngineView v24): "CUE 3/4" while the click goes to 3/4
// only on a device that has them; else "MAIN" (BOTH plays it on 1/2 too). nullptr: no audition.
inline const char* heard_on(const EngineView& ev) {
    if (!has_audition_view(ev)) return nullptr;
    return !ev.click_out_main && ev.click_out == kClickOut34 ? "CUE 3/4" : "MAIN";
}

// The zone ASSIGN TO ZONE fills: 0..nzones-1 replace (its keys and velocities kept), nzones adds
// one (while there is room for 16).
inline bool zone_target_ok(const EngineView& ev, int track, int z) {
    const int nz = zones(ev, track);
    return z >= 0 && z <= nz && z < kSampleViewZones;
}

// The sample actions: ASSIGN TO TRACK (a file: one zone over all keys; a folder: a zone a file),
// TO ZONE (a file into the chosen zone), CLEAR (the track's zones; two taps). Each is one UNDO step.
enum class SAct : uint8_t { Track, Zone, Clear, kCount };
struct SCtx {
    bool sampler = false;   // the browsed track plays a sample machine
    bool one = false;       // ... that plays one file (LOOP, GRAIN: zone 1; 17, 18)
    int entry = -1;         // the picked entry (Pick::resolve)
    int zone = -1;          // the chosen zone, -1 none
};
inline bool s_enabled(const EngineView& ev, int track, const SCtx& c, SAct a) {
    if (!has_samples_view(ev) || !c.sampler || ev.sample_busy) return false;
    if (a != SAct::Clear && is_kit(ev, c.entry))
        return a == SAct::Track && track >= 0 && track < kMaxTracks && ev.tracks[track].machine == uint8_t(MachineId::Sampler);
    switch (a) {
    case SAct::Track: return sample_valid(ev, c.entry) && !(c.one && is_dir(ev, c.entry));
    case SAct::Zone: return !c.one && sample_valid(ev, c.entry) && !is_dir(ev, c.entry) && zone_target_ok(ev, track, c.zone);
    case SAct::Clear: return zones(ev, track) > 0;
    default: return false;
    }
}
inline const char* s_why_not(const EngineView& ev, int track, const SCtx& c, SAct a) {
    if (s_enabled(ev, track, c, a)) return nullptr;
    if (!has_samples_view(ev)) return "NO SAMPLES ON THIS ENGINE";
    if (!c.sampler) return "NOT A SAMPLER TRACK";
    if (ev.sample_busy) return "LOADING SAMPLES";
    if (a == SAct::Clear) return "NO ZONES";
    if (is_kit(ev, c.entry)) return "KIT NEEDS SAMPLER TRACK";
    if (c.one && a == SAct::Zone) return "ONE FILE: ASSIGN TO TRACK";
    if (!sample_valid(ev, c.entry)) return "PICK A FILE";
    if (c.one && is_dir(ev, c.entry)) return "A FOLDER: PLAYS ONE FILE";
    if (a == SAct::Zone && is_dir(ev, c.entry)) return "A FOLDER: ASSIGN TO TRACK";
    if (a == SAct::Zone) return "PICK A ZONE";
    return "NOT NOW";
}
// The commands (ipc/commands.hpp SampleAssign: param the entry, b the list's generation).
inline Command assign_cmd(const EngineView& ev, int track, int entry, int zone) {
    Command c{};
    c.type = Cmd::SampleAssign;
    c.track = uint8_t(track);
    c.param = int16_t(entry);
    c.a = int16_t(zone);
    c.b = int32_t(ev.sample_gen);
    return c;
}
inline Command browse_cmd(const EngineView& ev, int a, int entry = 0) {
    Command c{};
    c.type = Cmd::SampleBrowse;
    c.param = int16_t(entry);
    c.a = int16_t(a);
    c.b = int32_t(ev.sample_gen);
    return c;
}

// CLEAR in two taps (the track goes silent at once; UNDO takes it back): the first arms it on the
// track, a second within kDelArmS clears; another track or the zones gone disarm it.
struct ClearArm {
    int track = -1;
    double t0 = -100;
    bool armed(const EngineView& ev, int t, double now) const {
        return track >= 0 && track == t && zones(ev, t) > 0 && now >= t0 && now - t0 < kDelArmS;
    }
    float left(double now) const { return float(std::clamp(1.0 - (now - t0) / kDelArmS, 0.0, 1.0)); }
    bool tap(const EngineView& ev, int t, double now) {
        if (armed(ev, t, now)) { track = -1; return true; }
        if (zones(ev, t) == 0) { track = -1; return false; }
        track = t;
        t0 = now;
        return false;
    }
    void clear() { track = -1; }
};

}  // namespace kern::ui::mbrowse
