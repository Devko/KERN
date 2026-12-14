// KERN: the machine catalogue kern-engine publishes for kern-ui (docs/concept/14-machines.md MR5).
// Written once at start-up from the registry (core/machines.hpp, machine_catalog), so the UI names,
// groups and lays out machines without a compiled table of its own; a machine added to the engine
// appears on the screen with no UI edit. Not on the audio thread.
//
// Append-only, like the ids it mirrors: entry i is MachineId i for ever (projects store the
// number); a key never changes. Append fields at the end of MachineEntry or MachineCatalog only,
// and bump kLayoutVersion (ipc/shm.hpp).
#pragma once
#include <cstdint>

namespace kern {

constexpr int kMaxMachines = 64;            // MachineId is a byte; 64 leaves room for dozens
constexpr int kMachineKeyLen = 24;          // includes the terminating 0 (14 section 4)
constexpr int kMachineNameLen = 12;         // <= 10 characters + 0
constexpr int kMachineShortLen = 5;         // <= 4 characters + 0
constexpr int kMachineCategories = 6;       // core/machines.hpp MachineCategory
constexpr int kMachineCategoryLen = 8;      // "TEXTURE" + 0

struct MachineEntry {
    char key[kMachineKeyLen];               // "VA POLY": stable, stored in files and preset folders
    char name[kMachineNameLen];             // "VA POLY": display
    char short_name[kMachineShortLen];      // "VAPL": an OLED or a pad label
    uint8_t category;                       // index into MachineCatalog::category_name
    uint8_t pool;                           // engine instances; 0: one per track
    uint8_t pad_;
    uint16_t flags;                         // core/machines.hpp kMach*
    uint16_t cost;                          // per-mille of a block per instance; 0 unknown
    uint32_t tags;                          // core/machines.hpp kTag*
    uint16_t presets;                       // layout 33: factory presets (0: none, the browser says so)
    uint8_t pad2_[2];
};

// Every factory preset of every machine (layout 33, 14 §7 search): names and categories the touch
// sheet's search reads, written once at start-up beside the catalogue (core/presets.hpp
// preset_index_build). User presets stay on the card and in each machine's list (EngineView).
constexpr int kPresetIndexMax = 1024;
constexpr int kIndexNameLen = 18;           // views.hpp kPresetNameLen
constexpr int kIndexCatLen = 12;            // views.hpp kPresetCatLen
struct PresetIndexEntry {
    char name[kIndexNameLen];
    char category[kIndexCatLen];
    uint8_t machine;                        // MachineId
    uint8_t pad_;
    uint16_t index;                         // its factory index (Cmd::BrowseMachine b = index + 1)
};
struct PresetIndex {
    uint32_t generation;                    // 0: not written
    uint16_t count;
    uint16_t pad_;
    PresetIndexEntry e[kPresetIndexMax];    // by machine, then factory order
};

struct MachineCatalog {
    uint32_t generation;                    // 0: not written yet; changes whenever the list does
    uint8_t count;                          // entries in use: MachineId 0 .. count-1
    uint8_t pad_[3];
    char category_name[kMachineCategories][kMachineCategoryLen];   // "DRUM", "BASS", ...
    MachineEntry entries[kMaxMachines];
};

}  // namespace kern
