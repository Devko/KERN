// KERN UI: the set list's words (LV23; core/setlist.hpp, EngineView v26). NEXT (SHIFT + MENU,
// Cmd::SetListNext) or a set entry (Cmd::SetListGo) queues a project change of D1, so the waiting
// change is proj_queued .. with proj_queued_setlist = 1; the engine reads the next entry ahead (the
// preload) while the song plays. Pure: host-tested in test_ui_setlist; header.cpp, perform.cpp and
// setlist.cpp draw them.
#pragma once
#include "ipc/launch_feedback.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "ipc/views.hpp"

namespace kern::ui {

// The engine publishes the set list (v26) and it has entries.
inline bool set_published(const EngineView& ev) { return ev.version >= 26; }
inline int set_count(const EngineView& ev) {
    return set_published(ev) ? (ev.setlist_count < kSetListMax ? int(ev.setlist_count) : kSetListMax) : 0;
}
inline bool set_on(const EngineView& ev) { return set_count(ev) > 0; }
inline bool set_valid(const EngineView& ev, int i) { return i >= 0 && i < set_count(ev); }
// Entry i names no folder in Projects/ (shown, NEXT skips it).
inline bool set_missing(const EngineView& ev, int i) { return set_valid(ev, i) && ((ev.setlist_missing >> i) & 1u); }
inline bool set_is(const EngineView& ev, int i, const char* name) {
    return set_valid(ev, i) && std::strncmp(ev.setlist_name[i], name, kProjectNameLen) == 0;
}

// The waiting change came from the set list (NEXT or a set entry), not UNDO's way back.
inline bool set_change_waits(const EngineView& ev) {
    return set_on(ev) && ev.proj_queued && ev.proj_queued_setlist && !ev.proj_queued_back;
}
// The entry the waiting change brings: the next one when its name matches, else the first entry
// of that name (as personalities/step/menu.cpp set_waiting); -1 none.
inline int set_waiting(const EngineView& ev) {
    if (!set_change_waits(ev)) return -1;
    if (set_is(ev, ev.setlist_next, ev.proj_queued_name)) return ev.setlist_next;
    for (int i = 0; i < set_count(ev); ++i)
        if (set_is(ev, i, ev.proj_queued_name)) return i;
    return -1;
}

// The read-ahead of the next entry (setlist_preload, about setlist_preload_entry).
enum class SetPreload : uint8_t { None, Reading, Ready, Failed };
inline SetPreload set_preload(const EngineView& ev) {
    if (!set_valid(ev, ev.setlist_next) || ev.setlist_preload_entry != ev.setlist_next) return SetPreload::None;
    switch (ev.setlist_preload) {
    case 1: return SetPreload::Reading;
    case 2: return SetPreload::Ready;
    case 3: return SetPreload::Failed;
    default: return SetPreload::None;
    }
}
inline const char* set_preload_word(SetPreload p) {
    switch (p) {
    case SetPreload::Reading: return "READING";
    case SetPreload::Ready: return "READY";
    case SetPreload::Failed: return "FAILED";
    default: return "";
    }
}
// The waiting change itself (proj_queued): 1 the card is read, 2 read (lands at the line without a
// card read), 3 fading in now.
inline const char* set_wait_word(const EngineView& ev) {
    switch (ev.proj_queued) {
    case 1: return "READING";
    case 2: return "READY";
    case 3: return "NOW";
    default: return "";
    }
}

// A name as the panel prints it: caps; "UNTITLED" for none.
inline void set_caps(const char* in, char* out, std::size_t n) {
    if (!n) return;
    if (!in || !in[0]) in = "untitled";
    std::size_t i = 0;
    for (; in[i] && i + 1 < n && i < std::size_t(kProjectNameLen); ++i)
        out[i] = (in[i] >= 'a' && in[i] <= 'z') ? char(in[i] - 'a' + 'A') : in[i];
    out[i] = 0;
}

// "4/12": entry i of the set, counted from 1.
inline void set_number(const EngineView& ev, int i, char* out, std::size_t n) {
    std::snprintf(out, n, "%d/%d", i + 1, set_count(ev));
}

// NEXT's legend for a change the set list queued: "NEXT SONG 4/12 · AT BAR 44 · READY" ("· READING"
// while the card is read, "NEXT SONG 4/12 · NOW" while it fades in). False when the waiting change
// is not the set list's.
inline bool set_next_legend(const EngineView& ev, char* out, std::size_t n) {
    if (!set_change_waits(ev)) return false;
    const int e = set_waiting(ev);
    char num[16] = "";
    if (e >= 0) set_number(ev, e, num, sizeof num);
    const char* sp = num[0] ? " " : "";
    char when[24];
    if (ev.proj_queued >= 2 && launch_feedback(ev, when, sizeof when) &&
        (ev.launch_ringing || ev.launch_release || ev.launch_saving || (ev.playing && ev.proj_queued_steps > 0)))
        std::snprintf(out, n, "NEXT SONG%s%s / %s", sp, num, when);
    else if (ev.proj_queued == 3) std::snprintf(out, n, "NEXT SONG%s%s \xC2\xB7 NOW", sp, num);
    else
        std::snprintf(out, n, "NEXT SONG%s%s \xC2\xB7 AT BAR %u \xC2\xB7 %s", sp, num, unsigned(ev.proj_queued_bar) + 1,
                      set_wait_word(ev));
    return true;
}

// Where the set is, quiet (the header, beside the wordmark): "SET 3/12" on the open project's entry,
// "AFTER 3/12" when the open project is not the set's (NEXT goes on after entry 3), "SET OF 12"
// before the first song.
inline bool set_tag(const EngineView& ev, char* out, std::size_t n) {
    if (!set_on(ev)) return false;
    char num[16];
    if (set_valid(ev, ev.setlist_pos)) {
        set_number(ev, ev.setlist_pos, num, sizeof num);
        std::snprintf(out, n, "SET %s", num);
    } else if (set_valid(ev, ev.setlist_at)) {
        set_number(ev, ev.setlist_at, num, sizeof num);
        std::snprintf(out, n, "AFTER %s", num);
    } else {
        std::snprintf(out, n, "SET OF %d", set_count(ev));
    }
    return true;
}

// The header's tag beside the wordmark: set_tag, or "NEXT 4/12" while the set's change waits for the
// line (*pending: amber; the name line under the wordmark says "→ NAME · 44" as for any project
// change, D1).
inline bool set_header_tag(const EngineView& ev, char* out, std::size_t n, bool* pending) {
    *pending = false;
    if (set_change_waits(ev)) {
        const int e = set_waiting(ev);
        char num[16];
        if (e >= 0) {
            set_number(ev, e, num, sizeof num);
            std::snprintf(out, n, "NEXT %s", num);
        } else {
            std::snprintf(out, n, "NEXT SONG");
        }
        *pending = true;
        return true;
    }
    return set_tag(ev, out, n);
}

// The quiet line on PERFORM while nothing waits: where the set is and what NEXT opens, with the
// read-ahead: "SET 3/12 · NEXT SONG BROKEN BEAT · READY", "SET 12/12 · END OF THE SET". False with no
// set, or while a change waits (NEXT says it then).
inline bool set_where_line(const EngineView& ev, char* out, std::size_t n) {
    if (!set_on(ev) || (ev.proj_queued && ev.version >= 13)) return false;
    char tag[32];
    set_tag(ev, tag, sizeof tag);
    if (!set_valid(ev, ev.setlist_next)) {
        std::snprintf(out, n, "%s \xC2\xB7 END OF THE SET", tag);
        return true;
    }
    char caps[kProjectNameLen + 1] = {};
    set_caps(ev.setlist_name[ev.setlist_next], caps, sizeof caps);
    const SetPreload p = set_preload(ev);
    if (p == SetPreload::None)
        std::snprintf(out, n, "%s \xC2\xB7 NEXT SONG %s", tag, caps);
    else
        std::snprintf(out, n, "%s \xC2\xB7 NEXT SONG %s \xC2\xB7 %s", tag, caps, set_preload_word(p));
    return true;
}

// ---------------------------------------------------------------- the SET LIST page (setlist.cpp)

// What an entry is now. Open: the open project's entry (setlist_pos); Next: what NEXT opens;
// Waiting: the change waiting for the line brings it; Played: before the set's position.
enum SetRowFlag : uint8_t { kSetOpen = 1, kSetNext = 2, kSetWaiting = 4, kSetMissing = 8, kSetPlayed = 16 };
inline uint8_t set_row_flags(const EngineView& ev, int i) {
    if (!set_valid(ev, i)) return 0;
    uint8_t f = 0;
    if (i == ev.setlist_pos) f |= kSetOpen;
    if (i == ev.setlist_next) f |= kSetNext;
    if (i == set_waiting(ev)) f |= kSetWaiting;
    if (set_missing(ev, i)) f |= kSetMissing;
    if (set_valid(ev, ev.setlist_at) && i < ev.setlist_at && !(f & kSetOpen)) f |= kSetPlayed;
    return f;
}
// The row's state line: "LANDS AT BAR 44 · READY" (waiting), "NEXT · READY" / "NEXT · READING" /
// "NEXT · READ AHEAD FAILED: NEXT READS IT FIRST", "NOT IN PROJECTS/ · NEXT SKIPS IT" (missing);
// null for nothing to say.
inline const char* set_row_text(const EngineView& ev, int i, char* buf, std::size_t n) {
    const uint8_t f = set_row_flags(ev, i);
    if (f & kSetWaiting) {
        if ((ev.launch_release || ev.launch_ringing || ev.launch_saving ||
             (ev.proj_queued == 3 && ev.proj_queued_steps > 0)) && launch_feedback(ev, buf, n)) return buf;
        if (ev.proj_queued == 3) std::snprintf(buf, n, "OPENS NOW");
        else std::snprintf(buf, n, "OPENS AT BAR %u \xC2\xB7 %s", unsigned(ev.proj_queued_bar) + 1, set_wait_word(ev));
        return buf;
    }
    if (f & kSetMissing) return "NOT IN PROJECTS/ \xC2\xB7 NEXT SKIPS IT";
    if (f & kSetNext) {
        const SetPreload p = set_preload(ev);
        if (p == SetPreload::Failed) return "NEXT \xC2\xB7 READ AHEAD FAILED: NEXT READS IT FIRST";
        if (p == SetPreload::None) return "NEXT";
        std::snprintf(buf, n, "NEXT \xC2\xB7 %s", set_preload_word(p));
        return buf;
    }
    return nullptr;
}

// The project list's entry of a set entry's name (EngineView.proj, the newest kProjectListMax), -1
// when the list does not hold it (older, or missing).
inline int set_project(const EngineView& ev, int i) {
    if (!set_valid(ev, i) || ev.version < 7) return -1;
    for (int k = 0; k < ev.proj_count && k < kProjectListMax; ++k)
        if (std::strncmp(ev.proj[k].name, ev.setlist_name[i], kProjectNameLen) == 0) return k;
    return -1;
}

// The first entry of that name, -1 none (ADD OPEN says when the open project is in the set already).
inline int set_find(const EngineView& ev, const char* name) {
    for (int i = 0; i < set_count(ev); ++i)
        if (set_is(ev, i, name)) return i;
    return -1;
}

}  // namespace kern::ui
