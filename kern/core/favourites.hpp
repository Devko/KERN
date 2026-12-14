// KERN: the browser's FAV and RECENT (docs/concept/14-machines.md §7). Starred machines, starred
// presets and the machines used last, once per card (KERN-DATA/Favourites.txt), not per project.
// Pure: parse, write, edit. The engine holds one (Cmd::FavMachine, FavPreset; a machine change
// touches RECENT), publishes it when it changes, and the storage thread writes the file.
//
// The file is text, by key and name, so it survives a build whose MachineIds differ:
//   # KERN favourites: the browser's FAV and RECENT
//   MACHINE KICK
//   PRESET VA POLY/WARM PAD
//   RECENT LOOP
// A line naming a machine this build lacks is kept as read and written back (14 §4: a missing
// machine is kept, not converted). Keys and preset names never hold '/' (machines.hpp, presets.hpp).
#pragma once
#include <cstddef>
#include <cstdint>

#include "../ipc/views.hpp"   // kPresetNameLen
#include "params.hpp"

namespace kern {

constexpr int kFavPresetsMax = 64;    // starred presets, all machines together
constexpr int kRecentMax = 16;        // RECENT: the last 16 machines used (14 §7)
constexpr int kFavKeptMax = 512;      // bytes of lines this build cannot place, written back
constexpr int kFavTextMax = 4096;     // the file at most (64 presets of 40 bytes, keys, kept lines)
constexpr uint8_t kRecentNone = 255;

struct FavPreset {
    uint8_t machine;                  // MachineId
    char name[kPresetNameLen];
};

struct Favourites {
    uint64_t machines;                // bit m: MachineId m is starred
    uint8_t npresets;
    uint8_t pad_[1];
    uint16_t nkept;
    FavPreset presets[kFavPresetsMax];
    uint8_t recent[kRecentMax];       // MachineIds, the newest first; kRecentNone past the last
    char kept[kFavKeptMax];           // whole lines ("MACHINE VENDOR.X\n"), nkept bytes
};

void favourites_clear(Favourites& f);

bool fav_machine(const Favourites& f, int machine);
// Stars or unstars a machine; returns the new state.
bool fav_toggle_machine(Favourites& f, int machine);
bool fav_preset(const Favourites& f, int machine, const char* name);
// Stars or unstars a preset: 1 starred, 0 unstarred, -1 not starred because the list is full.
int fav_toggle_preset(Favourites& f, int machine, const char* name);
// A preset of the machine is starred: the machine shows under FAV with its starred presets.
bool fav_any_preset(const Favourites& f, int machine);
// A renamed user preset keeps its star; a deleted one loses it. False: it had none.
bool fav_rename_preset(Favourites& f, int machine, const char* from, const char* to);
bool fav_remove_preset(Favourites& f, int machine, const char* name);
// The machine was just used (picked in the browser, SetMachine): to the front of RECENT. False
// when it is there already.
bool fav_recent_touch(Favourites& f, int machine);
int fav_recent_count(const Favourites& f);

// The file's text into `f` (cleared first); unknown lines and blank ones are dropped, lines of
// machines this build lacks are kept.
void favourites_parse(Favourites& f, const char* text, size_t n);
// The file's text; returns its length, 0 when it does not fit `cap`.
size_t favourites_write(const Favourites& f, char* buf, size_t cap);

}  // namespace kern
