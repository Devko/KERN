// KERN STEP: the machine browser on the pads (docs/concept/14-machines.md §7, MR6). While the
// browser is open (SHIFT + LOAD, or the screen's sheet) the pads are its first two levels:
//
//   row 1      FAV, RECENT, then the six categories (DRUM BASS SYNTH POLY TEXTURE SAMPLE): a tap
//              opens that list on rows 2-8; the open one lit, the track's machine's category marked
//   rows 2-8   the open list's machines, up to 56, in the category's colour: the track's machine
//              white, a starred one brighter, a full pool dark. A tap picks the machine
//              (Cmd::BrowseMachine: one undo step with the browse, plays once while stopped);
//              SHIFT + tap stars or unstars it (Cmd::FavMachine)
//
// The jog stays on the third level, the presets (13 §5): turn plays them, push or LOAD keeps,
// SHIFT + push stars the preset under the cursor. Two gestures reach any machine: a category pad,
// then a machine pad. Pure: host-tested in tests/test_surface_browser.cpp; browse.cpp lights the
// pads and sends the commands. Machines come from the registry (core/machines.hpp), so a machine
// added there (GRAIN) shows on its category's pads with no edit here.
#pragma once
#include <cstdint>

#include "../../core/favourites.hpp"
#include "../../core/machines.hpp"
#include "../../ipc/views.hpp"

namespace kern::step::bpads {

constexpr int kTabFav = -2, kTabRecent = -1;   // row 1 pads 1 and 2; pads 3-8: categories 0-5
constexpr int kNoTab = -100;
constexpr int kRowPads = 8;
constexpr int kMachinePads = 56;               // rows 2-8
static_assert(kMachineCategories + 2 <= kRowPads, "FAV, RECENT and the categories fill row 1");

// Row 1: pad 0-7 -> its tab; kNoTab past the categories.
inline int tab_of_pad(int pad) {
    if (pad == 0) return kTabFav;
    if (pad == 1) return kTabRecent;
    return pad >= 2 && pad < 2 + kMachineCategories ? pad - 2 : kNoTab;
}
inline int pad_of_tab(int tab) { return tab == kTabFav ? 0 : tab == kTabRecent ? 1 : tab >= 0 && tab < kMachineCategories ? tab + 2 : -1; }

// The tab the pads open on: the track's machine's category.
inline int open_tab(int machine) {
    return machine >= 0 && machine < kMachineCount ? int(machine_desc(MachineId(machine)).category) : 0;
}

// What FAV and RECENT hold (EngineView v33).
struct Lists {
    uint64_t fav = 0, fav_presets = 0, full = 0;
    uint8_t recent[kRecentMax];
    Lists() { for (uint8_t& r : recent) r = kRecentNone; }
};
inline Lists lists_of(const EngineView& v) {
    Lists l;
    if (v.version < 33) return l;
    l.fav = v.machine_fav;
    l.fav_presets = v.machine_fav_presets;
    l.full = v.machine_full;
    for (int i = 0; i < kRecentMax; ++i) l.recent[i] = v.machine_recent[i];
    return l;
}
inline bool bit(uint64_t m, int i) { return i >= 0 && i < 64 && (m >> i & 1u) != 0; }

// The machines on rows 2-8 under `tab`, in pad order: FAV, the starred machines and those with a
// starred preset, by id; RECENT, the newest first; a category, its machines by id. At most max.
inline int machines_of(int tab, const Lists& l, uint8_t* out, int max) {
    int k = 0;
    if (tab == kTabRecent) {
        for (int i = 0; i < kRecentMax && k < max; ++i)
            if (l.recent[i] != kRecentNone && l.recent[i] < kMachineCount) out[k++] = l.recent[i];
        return k;
    }
    for (int m = 0; m < kMachineCount && k < max; ++m) {
        const bool in = tab == kTabFav ? bit(l.fav, m) || bit(l.fav_presets, m)
                                       : int(machine_desc(MachineId(m)).category) == tab;
        if (in) out[k++] = uint8_t(m);
    }
    return k;
}
inline int tab_size(int tab, const Lists& l) {
    uint8_t buf[64];
    return machines_of(tab, l, buf, 64);
}
// A machine pad (8..63): the machine on it under `tab`, -1 an empty pad or row 1.
inline int machine_at(int tab, const Lists& l, int pad) {
    if (pad < kRowPads || pad >= kRowPads + kMachinePads) return -1;
    uint8_t ms[kMachinePads];
    const int n = machines_of(tab, l, ms, kMachinePads);
    const int i = pad - kRowPads;
    return i < n ? int(ms[i]) : -1;
}
// The tab's name for the OLED and toasts.
inline const char* tab_name(int tab) {
    if (tab == kTabFav) return "FAV";
    if (tab == kTabRecent) return "RECENT";
    return machine_category_name(MachineCategory(tab));
}

// A tap on pad n while browsing, decided: open a tab, pick a machine, star one, or nothing.
enum class Tap : uint8_t { None, Tab, Pick, Star };
struct TapResult {
    Tap what = Tap::None;
    int tab = kNoTab;      // Tap::Tab
    int machine = -1;      // Tap::Pick, Tap::Star
};
inline TapResult tap(int tab, const Lists& l, int pad, bool shift) {
    TapResult r;
    if (pad >= 0 && pad < kRowPads) {
        const int t = tab_of_pad(pad);
        if (t != kNoTab) { r.what = Tap::Tab; r.tab = t; }
        return r;
    }
    const int m = machine_at(tab, l, pad);
    if (m < 0) return r;
    r.machine = m;
    r.what = shift ? Tap::Star : Tap::Pick;
    return r;
}

}  // namespace kern::step::bpads
