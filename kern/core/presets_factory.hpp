// KERN: the factory presets of the built-in machines (core/presets_factory.cpp). Private to
// core/presets.cpp, which also serves POLYWERK's and SUBWERK's generated lists.
#pragma once
#include "presets.hpp"

namespace kern {

int factory_def_count(MachineId m);
bool factory_def_build(MachineId m, int index, Preset& out);
const char* factory_def_name(MachineId m, int index);       // "" out of range
const char* factory_def_category(MachineId m, int index);   // "" out of range

// The factory presets' inserts (core/presets_inserts.cpp, docs/concept/13-presets.md §8): sets
// `out.fx` and `out.fx_has` from the machine's rows, by the preset's name and category. A preset with
// no row has both inserts OFF (it clears them); a MIDI track's presets leave the inserts alone.
void factory_inserts(MachineId m, Preset& out);

// The rows, for the tests: the i-th row of machine `m` (false past the end) and the references it
// names (an effect type's key and one of its factory presets: "drive/WARM", "digital/EIGHTH@30" with
// a MIX; nullptr an insert left OFF), and whether such a reference names a real preset.
bool factory_insert_row(MachineId m, int i, const char** name, const char** a, const char** b);
bool factory_insert_ref_ok(const char* ref);

}  // namespace kern
