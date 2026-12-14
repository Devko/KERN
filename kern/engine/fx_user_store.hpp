// KERN: the user effect presets (docs/concept/40-effects-backlog.md §4, FX7b): the .kfx files of
// KERN-DATA/Presets/FX/<TYPE>/<name>.kfx, one effect's settings a file (core/fx_presets.hpp has the text).
// Storage thread only: it reads and writes the card. The audio thread gets the whole library as a copy
// (FxUserLibrary, published through Engine::fx_user_lib like the preset list), so a user preset loads
// from the copy at once and the panel lists the names. Every type's folder is scanned together: a folder
// that does not exist costs one failed open, and a save or a delete scans again.
//
//   <data>/Presets/FX/<TYPE key>/<name>.kfx
//   <data>/Trash/Presets/FX/<TYPE key>/<name> <yyyymmdd-hhmmss>.kfx    deleted ones: moved, never erased
#pragma once
#include <cstddef>
#include <cstdint>

#include "../core/fx_presets.hpp"
#include "../ipc/fx_panel.hpp"

namespace kern {

constexpr int kFxUserMax = 16;   // user presets a type holds (more files are left out of the list)

struct FxUserEntry {
    char name[kFxPresetNameLen];
    uint8_t mix;
    uint8_t p[mach::kFxParams];
};

// The library as the storage thread built it: a type's entries by name. `gen` is bumped on every scan;
// commands that name an entry quote it, so one made against an older list is refused.
struct FxUserLibrary {
    uint32_t gen;
    uint8_t n[kFxTypesMax];
    FxUserEntry e[kFxTypesMax][kFxUserMax];
};
static_assert(kFxTypesMax >= mach::kFxTypes, "a type without a slot in the library");

enum class FxUserErr : uint8_t { None, Io, Exists, Stale, Name, Full };

class FxUserStore {
public:
    bool init(const char* data_dir);   // not real-time: allocates
    ~FxUserStore();
    // Reads every type's folder again (gen + 1).
    void scan();
    const FxUserLibrary& lib() const { return *lib_; }
    // Saves `slot` (its type names the folder) as `name`. overwrite: replace the file of that name.
    FxUserErr save(const mach::FxSlot& slot, const char* name, bool overwrite);
    // Moves entry `index` of `type` to Trash (index and gen as the list showed them).
    FxUserErr remove(int type, int index, uint32_t gen);
    // "<TYPE> 1", "<TYPE> 2" ...: the first name no preset of the type has.
    void next_free_name(int type, char* out) const;
    // "<data>/Presets/FX/<key>/<name>.kfx"; false if it does not fit.
    bool file_path(int type, const char* name, char* out, size_t n) const;

private:
    bool taken(int type, const char* name) const;   // case-insensitive (exFAT)
    void scan_type(int type);

    char dir_[400] = {};
    FxUserLibrary* lib_ = nullptr;
    char* text_ = nullptr;
};

// The entry as a slot's settings (the type's number, MIX, the bytes), for Cmd::FxPreset's load.
bool fx_user_entry(const FxUserLibrary& L, int type, int index, FxUserEntry& out);

}  // namespace kern
