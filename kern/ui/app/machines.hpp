// KERN UI: machine names as the screen prints them (PERFORM lane sub-line, STEP title, MIXER strip,
// SOUND, the browser sheet), and the categories and tags the browser groups them by. They come from the catalogue the engine publishes
// (ipc/catalog.hpp, docs/concept/14-machines.md MR5; Model::catalog, read by data/link.cpp), so a
// machine added to the engine shows here with no UI edit. The table below stands in while no
// catalogue was published (generation 0: an engine before layout 20, or one still starting).
#pragma once
#include "core/params.hpp"
#include "ipc/catalog.hpp"

namespace kern::ui {

// The fallback, in MachineId order (core/params.hpp).
inline constexpr const char* kMachineLabels[] = {"KICK", "SNARE", "HAT", "PERC", "VA MONO", "VA POLY", "POLYWERK", "SUBWERK", "SAMPLER", "MIDI", "LOOP", "GRAIN", "WAVE MONO", "WAVE POLY", "FM4", "E-PIANO", "ORGAN", "STRINGS", "ACID", "PLUCK", "SUPERSAW", "NOISE", "DRUM RACK"};
inline constexpr int kMachineLabelCount = int(sizeof kMachineLabels / sizeof kMachineLabels[0]);
static_assert(kMachineLabelCount >= kMachineCount, "ui/app/machines.hpp: a MachineId has no screen name");

// The fallback categories (core/machines.cpp kCategoryNames) and each machine's, in MachineId order.
inline constexpr const char* kCategoryLabels[kMachineCategories] = {"DRUM", "BASS", "SYNTH", "POLY", "TEXTURE", "SAMPLE"};
inline constexpr uint8_t kMachineCategoryFallback[] = {0, 0, 0, 0, 1, 3, 3, 1, 5, 2, 5, 5, 2, 3, 2, 3, 3, 3, 1, 3, 3, 4, 5};
static_assert(int(sizeof kMachineCategoryFallback) >= kMachineCount, "ui/app/machines.hpp: a MachineId has no category");

// The catalogue the pages read: the app points this at its Model::catalog every frame
// (App::update). Null, generation 0 or no entries: the table above.
inline const MachineCatalog*& machine_catalog_slot() {
    static const MachineCatalog* c = nullptr;
    return c;
}
inline void set_machine_catalog(const MachineCatalog* c) { machine_catalog_slot() = c; }
inline const MachineCatalog* published_catalog() {
    const MachineCatalog* c = machine_catalog_slot();
    return c && c->generation != 0 && c->count > 0 ? c : nullptr;
}

// The preset index (ipc/catalog.hpp PresetIndex, 14 §7 search), the same way: null or generation 0
// without one (the demo, an older engine).
inline const PresetIndex*& preset_index_slot() {
    static const PresetIndex* p = nullptr;
    return p;
}
inline void set_preset_index(const PresetIndex* p) { preset_index_slot() = p; }
inline const PresetIndex* published_preset_index() {
    const PresetIndex* p = preset_index_slot();
    return p && p->generation != 0 && p->count > 0 ? p : nullptr;
}

// Machines the engine knows: the catalogue's count, else every MachineId of this build.
inline int machines_known() {
    const MachineCatalog* c = published_catalog();
    return c ? int(c->count) : kMachineCount;
}
// The category (0 .. kMachineCategories-1) a machine is in; -1 for one nobody knows.
inline int machine_category(int m) {
    if (const MachineCatalog* c = published_catalog(); c && m >= 0 && m < int(c->count))
        return c->entries[m].category < kMachineCategories ? int(c->entries[m].category) : -1;
    return m >= 0 && m < kMachineCount ? int(kMachineCategoryFallback[m]) : -1;
}
// A category's name ("DRUM"): the catalogue's, else the fallback's; "?" out of range.
inline const char* category_label(int cat) {
    if (cat < 0 || cat >= kMachineCategories) return "?";
    if (const MachineCatalog* c = published_catalog(); c && c->category_name[cat][0]) return c->category_name[cat];
    return kCategoryLabels[cat];
}
// The machine's tags (core/machines.hpp kTag*); 0 without a catalogue.
inline uint32_t machine_tags(int m) {
    const MachineCatalog* c = published_catalog();
    return c && m >= 0 && m < int(c->count) ? c->entries[m].tags : 0u;
}

// The machine's flags (core/machines.hpp kMach*); 0 without a catalogue.
inline uint16_t machine_flags(int m) {
    const MachineCatalog* c = published_catalog();
    return c && m >= 0 && m < int(c->count) ? c->entries[m].flags : uint16_t(0);
}
// Its factory presets (layout 33); -1 without a catalogue.
inline int machine_presets(int m) {
    const MachineCatalog* c = published_catalog();
    return c && m >= 0 && m < int(c->count) ? int(c->entries[m].presets) : -1;
}

// The display name ("VA POLY"); "?" for a machine neither the catalogue nor the table knows.
inline const char* machine_label(int m) {
    if (const MachineCatalog* c = published_catalog(); c && m >= 0 && m < int(c->count) && c->entries[m].name[0])
        return c->entries[m].name;
    return m >= 0 && m < kMachineLabelCount ? kMachineLabels[m] : "?";
}
// The short name (<= 4 characters: "VAPL") where room is tight; the display name without one.
inline const char* machine_short(int m) {
    if (const MachineCatalog* c = published_catalog(); c && m >= 0 && m < int(c->count) && c->entries[m].short_name[0])
        return c->entries[m].short_name;
    return machine_label(m);
}

}  // namespace kern::ui
