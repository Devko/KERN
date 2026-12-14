// KERN: the preset list of one machine, factory and user, and the user preset files
// (docs/concept/13-presets.md §3). Storage thread only: it reads and writes the card. The audio
// thread gets the list as a copy (PresetListData, published like the project list) and asks for
// a preset's contents by index through the storage ring.
//
//   <data>/Presets/<MACHINE>/<name>.kpre                       user presets, one a file
//   <data>/Trash/Presets/<MACHINE>/<name> <yyyymmdd-hhmmss>.kpre   deleted ones: moved, never erased
#pragma once
#include <cstddef>
#include <cstdint>

#include "../core/presets.hpp"

namespace kern {

constexpr int kPresetUserMax = 128;        // user presets per machine the list holds

// The list as the storage thread built it: the machine's factory presets in their order, then
// the user presets by name, with the user presets' contents, so the audio thread loads any entry
// at once from its copy (published through Engine::preset_list when it changes, ~22 KiB).
// PresetEntry, kPresetListMax: ipc/views.hpp (EngineView carries the names).
struct PresetListData {
    uint32_t gen;                          // bumped on every rebuild; commands quote it
    uint8_t machine;                       // MachineId; 255 before the first scan
    uint8_t ncat;
    uint16_t count;
    uint16_t factory;                      // entries [0, factory) are factory presets
    uint16_t nuser;                        // entries [factory, factory + nuser) are user[0, nuser)
    char cat[kPresetCategoriesMax][kPresetCatLen];
    PresetEntry e[kPresetListMax];
    Preset user[kPresetUserMax];
};
// Entry `index` of `L` as a preset (factory: built; user: the copy). No I/O, no allocation: the
// audio thread calls it.
bool preset_list_get(const PresetListData& L, int index, Preset& out);
// The entry for a name: a user preset of that name first, else a factory one. -1 none.
int preset_list_find(const PresetListData& L, const char* name);

enum class PresetErr : uint8_t { None, Io, Exists, Stale, Name, Factory, Full };

class PresetStore {
public:
    // Not real-time: allocates the list and the user presets.
    bool init(const char* data_dir);
    ~PresetStore();
    // Reads the machine's folder again and rebuilds the list (gen + 1).
    void scan(MachineId m);
    const PresetListData& list() const { return *list_; }
    MachineId machine() const { return MachineId(list_->machine); }
    // Saves `p` (its machine must be the list's) as a user preset named p.name. overwrite: replace
    // a user preset of that name. The list is rebuilt; `index_out` is the new entry.
    PresetErr save(const Preset& p, bool overwrite, int* index_out);
    PresetErr rename(int index, uint32_t gen, const char* name);
    PresetErr remove(int index, uint32_t gen);   // to Trash/Presets
    // The next free user name from `base`: "ACID" -> "ACID 2", "ACID 2" -> "ACID 3"; "" -> "USER 1".
    void next_free_name(const char* base, char* out) const;
    // "<data>/Presets/<MACHINE>/<name>.kpre"; false if it does not fit.
    bool file_path(MachineId m, const char* name, char* out, size_t n) const;

private:
    bool user_taken(const char* name) const;   // case-insensitive (exFAT)
    void build_list();
    int category_of(const char* cat);

    char dir_[400] = {};
    PresetListData* list_ = nullptr;       // user presets in list_->user, sorted by name
    char* text_ = nullptr;                 // file scratch
};

}  // namespace kern
