// KERN UI: the preset browser sheet's logic (docs/concept/13-presets.md §5-6, 14-machines.md §7):
// what the list shows under a category filter, how it scrolls, which actions a tap may run, the
// DELETE two-step arm, the next free name, the counter. Pure (no GL, no App): host-tested in
// tests/test_ui_presets_sheet.cpp; app/preset_sheet.cpp draws the sheet and sends the commands.
//
// The sheet is up while EngineView.preset_browsing (kViewVersion 18) says the browser is open on
// preset_track. The list is the selected track's machine's: preset[0, preset_factory) factory, the
// rest user presets (files on the card). preset_machine 255: the card is being read.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "ipc/commands.hpp"
#include "ipc/views.hpp"
#include "ui/app/perform_logic.hpp"   // kDelArmS: DELETE's arm window, the same as the control map's

namespace kern::ui::psheet {

constexpr int kAll = -1;                       // the category filter: every preset
constexpr int kNameMax = kPresetNameLen - 1;   // 17 characters

// ---------------------------------------------------------------- the list

inline bool has_view(const EngineView& ev) { return ev.version >= 18; }
inline bool open(const EngineView& ev) { return has_view(ev) && ev.preset_browsing; }
inline bool match_keep_enabled(const EngineView& ev) {
    return open(ev) && ev.preset_match_available && !ev.preset_match_pending;
}
inline void match_text(const EngineView& ev, char* out, size_t n) {
    if (ev.preset_match_pending) std::snprintf(out, n, "MEASURING %.17s", ev.preset_candidate);
    else if (ev.preset_match_raw) std::snprintf(out, n, "RAW - ORIGINAL GAIN");
    else if (ev.preset_match_available) std::snprintf(out, n, "MATCH %+.1f dB", double(ev.preset_match_db));
    else if (ev.preset_match_unmeasured) std::snprintf(out, n, "RAW - MEASUREMENT UNAVAILABLE");
    else std::snprintf(out, n, "MATCH ON - CHOOSE A SOUND");
}
inline bool reading(const EngineView& ev) { return has_view(ev) && ev.preset_machine == 255; }
inline bool ready(const EngineView& ev) { return has_view(ev) && ev.preset_machine != 255; }
inline int count(const EngineView& ev) { return ready(ev) ? std::min<int>(ev.preset_count, kPresetListMax) : 0; }
inline int ncat(const EngineView& ev) { return ready(ev) ? std::min<int>(ev.preset_ncat, kPresetCategoriesMax) : 0; }
inline bool valid(const EngineView& ev, int i) { return i >= 0 && i < count(ev); }
// A user preset (a file on the card): renamed and deleted from the sheet; factory presets stay.
inline bool is_user(const EngineView& ev, int i) {
    return valid(ev, i) && (i >= int(ev.preset_factory) || (ev.preset[i].flags & kPresetEntryUser));
}
// The track's preset in the list, -1 none (a fresh track, a name the list lacks, no list).
inline int current(const EngineView& ev) { return valid(ev, ev.preset_current) ? int(ev.preset_current) : -1; }
// LV27 (kViewVersion 22): the entry the browser points at. While the transport runs and the browsed
// track is heard (preset_quiet) the jog moves only this cursor, nothing loads; jog push
// (PresetBrowse a = 2) or LOAD loads it. Elsewhere it is the loaded entry. -1: none, or an older view.
inline int cursor(const EngineView& ev) {
    return ev.version >= 22 && valid(ev, ev.preset_cursor) ? int(ev.preset_cursor) : current(ev);
}
// The jog only moves the cursor: what the panel's push does differs from what a turn does.
inline bool quiet(const EngineView& ev) { return ev.version >= 22 && open(ev) && ev.preset_quiet; }
// A choice waits for the push: the cursor is on an entry that is not the track's preset. The sheet
// marks it as everything that waits is marked (the amber frame), the loaded one stays reversed.
inline int pending(const EngineView& ev) {
    const int c = cursor(ev);
    return c >= 0 && c != current(ev) ? c : -1;
}
inline const char* row_role(const EngineView& ev, int row) {
    if (!valid(ev, row)) return "";
    return row == current(ev) ? "ACTIVE" : row == pending(ev) ? "CANDIDATE" : "";
}
inline int category_of(const EngineView& ev, int i) {
    if (!valid(ev, i)) return kAll;
    const int c = ev.preset[i].category;
    return c < ncat(ev) ? c : kAll;
}
inline bool in_filter(const EngineView& ev, int i, int cat) { return valid(ev, i) && (cat == kAll || category_of(ev, i) == cat); }
// Presets in category `cat` (kAll: the whole list).
inline int category_size(const EngineView& ev, int cat) {
    if (cat == kAll) return count(ev);
    int k = 0;
    for (int i = 0; i < count(ev); ++i) k += category_of(ev, i) == cat;
    return k;
}
// The rows the list shows under the filter: indices into preset[], in list order.
inline int filter_rows(const EngineView& ev, int cat, int16_t* out, int max) {
    int k = 0;
    for (int i = 0; i < count(ev) && k < max; ++i)
        if (in_filter(ev, i, cat)) out[k++] = int16_t(i);
    return k;
}
// The row showing entry `index`, -1 when the filter hides it.
inline int row_of(const int16_t* rows, int n, int index) {
    for (int r = 0; r < n; ++r)
        if (rows[r] == index) return r;
    return -1;
}
// The filter after the track's preset moved (the jog, - / +, a load) to `cur`: unchanged while it
// shows it, else the category the preset is in, so the cursor never walks off the list.
inline int follow_filter(const EngineView& ev, int filter, int cur) {
    if (filter == kAll || !valid(ev, cur) || category_of(ev, cur) == filter) return filter;
    return category_of(ev, cur);
}

// "57 / 208": the track's preset's place in the whole list; "- / 208" with none; "" while reading.
inline void counter(const EngineView& ev, char* out, std::size_t n) {
    if (!ready(ev)) { std::snprintf(out, n, "%s", ""); return; }
    const int cur = current(ev);
    if (cur >= 0) std::snprintf(out, n, "%d / %d", cur + 1, count(ev));
    else std::snprintf(out, n, "\xE2\x80\x93 / %d", count(ev));
}

// ---------------------------------------------------------------- scrolling (one axis, px)

// How far the list scrolls: rows of row_h in a body view_h tall.
inline float max_scroll(int rows, float row_h, float view_h) { return std::max(0.f, float(rows) * row_h - view_h); }
inline float clamp_scroll(float s, int rows, float row_h, float view_h) {
    return std::clamp(s, 0.f, max_scroll(rows, row_h, view_h));
}
// The row under y (from the body's top) at scroll s; -1 past the last.
inline int row_at(float y, float s, float row_h, int rows) {
    if (y < 0 || row_h <= 0) return -1;
    const int r = int(std::floor((y + s) / row_h));
    return r >= 0 && r < rows ? r : -1;
}
// A scroll that shows row r whole with `margin` px around it, moving as little as it can; a move
// lands with a whole row at the top (the cut row is at the foot: there is more below).
inline float reveal(float s, int r, int rows, float row_h, float view_h, float margin) {
    if (r < 0) return clamp_scroll(s, rows, row_h, view_h);
    const float top = float(r) * row_h, bot = top + row_h, was = s;
    if (top - margin < s) s = top - margin;
    if (bot + margin > s + view_h) s = bot + margin - view_h;
    if (s < was && row_h > 0) s = std::floor(s / row_h + 1e-4f) * row_h;   // up: a whole row above it
    else if (s > was && row_h > 0) {                                        // down: it stays whole
        const float aligned = std::ceil(s / row_h - 1e-4f) * row_h;
        if (aligned <= top) s = aligned;
    }
    return clamp_scroll(s, rows, row_h, view_h);
}

// The category grid: ALL then each category, two columns, rows of at most max_h (and at least what
// fits: the cells share `avail` px).
struct CatGrid {
    int cells = 1, rows = 1;
    float cell_h = 0;
};
inline CatGrid cat_grid(int ncats, float avail, float max_h) {
    CatGrid g;
    g.cells = std::max(0, ncats) + 1;
    g.rows = (g.cells + 1) / 2;
    g.cell_h = std::min(max_h, std::floor(avail / float(g.rows)));
    return g;
}
// Cell c of the grid is the filter it sets: 0 ALL, c the category c - 1.
inline int cell_filter(int c) { return c - 1; }
inline int filter_cell(int filter) { return filter + 1; }

// ---------------------------------------------------------------- the actions

enum class Act : uint8_t { Keep, Cancel, Save, Rename, Delete, kCount };

inline bool enabled(const EngineView& ev, Act a) {
    if (!open(ev)) return false;
    switch (a) {
    case Act::Keep:
    case Act::Cancel: return true;
    case Act::Save: return ready(ev) && !ev.preset_busy;
    case Act::Rename:
    case Act::Delete: return ready(ev) && !ev.preset_busy && is_user(ev, current(ev));
    default: return false;
    }
}
// Why an action cannot run now, in the panel's words; nullptr when it can.
inline const char* why_not(const EngineView& ev, Act a) {
    if (enabled(ev, a)) return nullptr;
    if (!open(ev)) return "BROWSER CLOSED";
    if (reading(ev)) return "READING THE CARD";
    if (ev.preset_busy) return "THE CARD IS BUSY";
    if (a == Act::Rename || a == Act::Delete) return current(ev) < 0 ? "NO PRESET LOADED" : "FACTORY PRESETS STAY";
    return "NOT NOW";
}

// DELETE in two steps, as everywhere a delete reaches the card (D2): the first tap arms it on the
// track's preset; a second tap within kDelArmS deletes it (PresetDelete to Trash). Another preset
// loaded, a new list or the time running out disarms it.
struct DeleteArm {
    int index = -1;
    uint32_t gen = 0;
    double t0 = -100;
    bool armed(const EngineView& ev, double now) const {
        return index >= 0 && index == current(ev) && gen == ev.preset_gen && now - t0 < kDelArmS && now >= t0;
    }
    // Fraction of the window left, 1 at the arm, 0 when it runs out.
    float left(double now) const { return float(std::clamp(1.0 - (now - t0) / kDelArmS, 0.0, 1.0)); }
    // A tap on DELETE: true when it is the second one (delete now; the arm is spent), false when it
    // armed (or nothing could be armed).
    bool tap(const EngineView& ev, double now) {
        if (armed(ev, now)) { index = -1; return true; }
        if (!enabled(ev, Act::Delete)) { index = -1; return false; }
        index = current(ev);
        gen = ev.preset_gen;
        t0 = now;
        return false;
    }
    void clear() { index = -1; }
};

// ---------------------------------------------------------------- names

inline char upper(char c) { return c >= 'a' && c <= 'z' ? char(c - 32) : c; }
inline bool same_name(const char* a, const char* b) {
    for (;; ++a, ++b) {
        if (upper(*a) != upper(*b)) return false;
        if (!*a) return true;
    }
}
// A name any entry of the list has (case does not count on the card).
inline bool name_taken(const EngineView& ev, const char* name) {
    for (int i = 0; i < count(ev); ++i) {
        char e[kPresetNameLen + 1] = {};
        std::memcpy(e, ev.preset[i].name, kPresetNameLen);
        if (same_name(e, name)) return true;
    }
    return false;
}
// The user preset name rules (core/presets.hpp preset_name_valid: the project's): 1..17 of
// A-Z a-z 0-9 space - _ . ( ) + & ! #, not starting or ending in a space or a dot.
inline bool name_ok(const char* s) {
    const std::size_t n = std::strlen(s);
    if (n == 0 || n > std::size_t(kNameMax)) return false;
    if (s[0] == ' ' || s[0] == '.' || s[n - 1] == ' ' || s[n - 1] == '.') return false;
    for (std::size_t i = 0; i < n; ++i) {
        const char c = s[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || std::strchr(" -_.()+&!#", c))) return false;
    }
    return true;
}
// The name SAVE suggests: as the engine's next free name (engine/preset_store.cpp): "ACID" ->
// "ACID 2", "ACID 2" -> "ACID 3", none -> "USER 1"; a base too long for its number is cut.
inline void next_free_name(const EngineView& ev, const char* base_in, char* out, std::size_t n) {
    char base[kPresetNameLen + 1] = {};
    std::snprintf(base, sizeof base, "%.*s", int(kNameMax), base_in && base_in[0] ? base_in : "USER");
    int start = base_in && base_in[0] ? 2 : 1;
    std::size_t len = std::strlen(base), sp = len;
    while (sp > 0 && base[sp - 1] >= '0' && base[sp - 1] <= '9') --sp;
    if (sp < len && sp > 0 && base[sp - 1] == ' ') {
        start = std::atoi(base + sp) + 1;
        base[sp - 1] = 0;
    }
    for (int k = start; k < 1000; ++k) {
        char suffix[16];
        std::snprintf(suffix, sizeof suffix, " %d", k);
        const int room = int(kNameMax) - int(std::strlen(suffix));
        char cand[kPresetNameLen + 8] = {};
        std::snprintf(cand, sizeof cand, "%.*s%s", room, base, suffix);
        if (!name_taken(ev, cand) && name_ok(cand)) { std::snprintf(out, n, "%s", cand); return; }
    }
    std::snprintf(out, n, "%s", "USER");
}
// The staged name for PresetSave a = 0 and PresetRename: three PresetName chunks of 8 bytes (b, f
// bit copies, as ProjectName); chunk 0 clears what was staged before.
inline void name_chunks(const char* name, Command out[3]) {
    char buf[24] = {};
    std::memcpy(buf, name, std::min<std::size_t>(std::strlen(name), std::size_t(kNameMax)));
    for (int k = 0; k < 3; ++k) {
        Command c{};
        c.type = Cmd::PresetName;
        c.a = int16_t(k);
        std::memcpy(&c.b, buf + 8 * k, 4);
        std::memcpy(&c.f, buf + 8 * k + 4, 4);
        out[k] = c;
    }
}

}  // namespace kern::ui::psheet
