// KERN: effect presets (docs/concept/25-effects.md §9, FX7). One preset is one effect's settings: the
// six parameter bytes and, on an insert, MIX. It never changes the type, the bypass or the FEED.
//
//   factory   compiled in below, a table a type (`kFactory`), so they are there without a card
//   user      KERN-DATA/Presets/FX/<TYPE>/<name>.kfx, a few text lines (fx_preset_write / _parse);
//             the storage thread's scan and the browser are FX7b (25 §9)
//
// Pure functions of bytes: host-tested in tests/test_machines_fxpresets.cpp.
#pragma once
#include <cstddef>
#include <cstdint>

#include "../machines/fx_slot.hpp"

namespace kern {

constexpr int kFxPresetsMax = 6;       // a type's factory presets: the six pads of the picker's row 8 (2-7)
constexpr int kFxPresetNameLen = 17;   // 16 characters and the end

struct FxPreset {
    const char* name;   // on the OLED and in a toast: capitals, at most 16 characters
    uint8_t mix;        // an insert's MIX; ignored on a return or a master slot (its LEVEL is the user's)
    uint8_t p[mach::kFxParams];
};

// How many factory presets `type` has (0 for OFF), and the i-th (null out of range).
int fx_preset_count(mach::FxType type);
const FxPreset* fx_preset(mach::FxType type, int index);

// Sets the slot's parameter bytes (and MIX when `with_mix`) to the preset's; false for none.
bool fx_preset_apply(mach::FxSlot& slot, int index, bool with_mix);
// The factory preset the slot's bytes equal (MIX not compared), -1 for none: "modified" once a knob moves.
int fx_preset_match(const mach::FxSlot& slot);

// A user preset as text:
//   KERN-FX 1
//   type=<key>
//   name=<name>
//   mix=<0..127>
//   p0=..p5=<0..127>
// Written without the unused parameters' lines. The text is ASCII, lines end with \n.
// Returns the length written (not counting the end), 0 if `n` is too small.
size_t fx_preset_write(const mach::FxSlot& slot, const char* name, char* out, size_t n);
// Reads a text. The slot gets the type's defaults first, so a missing line is the default; `name` (at
// least kFxPresetNameLen) the name. False for text that is not a preset, a type this build does not know
// (slot untouched) or a value out of 0..127.
bool fx_preset_parse(const char* text, size_t len, mach::FxSlot& slot, char* name);

}  // namespace kern
