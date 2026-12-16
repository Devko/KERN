// KERN: the set list (LV23, 11 §4 item 14). An ordered list of project names that a gig walks
// through: NEXT (SHIFT + MENU) queues the next entry at the launch line, and the engine has it read
// ahead of time (engine/storage_engine.cpp, the preload).
//
// The file is KERN-DATA/setlist.txt, so it can be written on a PC (the card is exFAT): UTF-8 text,
// one project name per line, in playing order. A tab adds RING or FADE (with optional tab and bar
// count); a name alone means CUT. Blank lines and lines whose first non-blank
// character is '#' are ignored ('#' inside a name is allowed, as in project names). Leading and
// trailing blanks, a CR before the LF and a UTF-8 BOM are tolerated. At most kSetListMax entries;
// later lines are dropped. A line longer than a project name is cut to kProjectNameLen - 1 bytes
// (at a character boundary); such a name matches no project folder, so it shows as missing.
// An edit on the device rewrites the file with a short header comment and the entries: comments
// written on the PC do not survive it.
//
// Pure functions, no I/O: the storage thread reads and writes the file (engine/storage.cpp).
#pragma once
#include <cstddef>
#include <cstdint>
#include "../ipc/views.hpp"   // kProjectNameLen, kSetListMax

namespace kern {

enum SetEnd : uint8_t { kSetEndCut, kSetEndRing, kSetEndFade };
struct SetEnding {
    SetEnd mode = kSetEndCut;
    uint8_t bars = 0;
};

inline constexpr SetEnding kSetEndingChoices[] = {
    {kSetEndCut, 0}, {kSetEndRing, 0}, {kSetEndFade, 1}, {kSetEndFade, 2}, {kSetEndFade, 4},
};
inline constexpr const char* kSetEndingLabels[] = {
    "CUT", "RING", "FADE 1 BAR", "FADE 2 BARS", "FADE 4 BARS",
};
inline constexpr int kSetEndingChoiceCount = sizeof kSetEndingChoices / sizeof kSetEndingChoices[0];
static_assert(sizeof kSetEndingLabels / sizeof kSetEndingLabels[0] == kSetEndingChoiceCount);

inline constexpr int setlist_ending_choice(int mode, int bars) {
    for (int i = 0; i < kSetEndingChoiceCount; ++i)
        if (mode == kSetEndingChoices[i].mode && bars == kSetEndingChoices[i].bars) return i;
    return 0;
}

struct SetList {
    uint8_t count = 0;
    char name[kSetListMax][kProjectNameLen] = {};
    SetEnding ending[kSetListMax];
};

SetEnding setlist_ending(int mode, int bars);
// The file's bytes into `out`. Returns the entries read; *dropped (if given) counts the names past
// kSetListMax that were left out.
int setlist_parse(const char* text, size_t n, SetList& out, int* dropped = nullptr);
// The file's text for `s` (LF line endings, a header comment). Returns its length, 0 if `cap` is
// too small. kSetListTextMax always fits.
constexpr size_t kSetListTextMax = 256 + size_t(kSetListMax) * (kProjectNameLen + sizeof "\tFADE\t4");
size_t setlist_write(const SetList& s, char* out, size_t cap);

// Edits. `pos` is the set's position (the entry playing, -1 none): each edit keeps it on the same
// entry where that entry stays, so NEXT still means the one after it.
bool setlist_append(SetList& s, const char* name);            // false: full or not a name
// `bits` (if given): one bit per entry (the missing marks), moved with the entries.
bool setlist_remove(SetList& s, int i, int* pos, uint64_t* bits = nullptr);   // the position's own
                                                             // entry removed: it moves to the one
                                                             // before, so NEXT is the one that followed
bool setlist_move(SetList& s, int from, int to, int* pos, uint64_t* bits = nullptr);   // `from` lands at `to`
void setlist_clear(SetList& s, int* pos);
// The first entry named `name` (case-insensitive, as exFAT compares) at or after `from`, wrapping
// round; -1 none.
int setlist_find(const SetList& s, const char* name, int from);

}  // namespace kern
