// KERN: the addresses of an insert's parameters (docs/concept/40-effects-backlog.md §5, FX4b).
//
// Step locks, scenes, macros and motion name a parameter of a TRACK by a number, 0..kTrackParams-1
// (the 32 Q-Links of the machine). An effect slot's bytes are not among them: they live in the
// track's `fx[2]`, and what they mean depends on the slot's type. So the track's address space is
// WIDENED, not changed: the 32 machine addresses stay as they were, and the two inserts' parameters
// follow them,
//
//     kFxAddrBase + slot * kFxFields + field      slot 0 / 1 = INSERT 1 / 2, field 0..5 = the
//                                                  type's parameters, field 6 = MIX
//
// 14 addresses, 32..45. A step's `Lock::param` is a byte, so it holds them; a file from before
// reads a lock past 31 as nothing (projfile.cpp drops it), an old build does the same with a new
// file. Only the track's two inserts have addresses: RETURN A-D, MASTER FX and a group's inserts are
// the project's, not a track's, and stay edit-only (a macro or a lock has no track to name them by).
//
// The value of an address is the slot's byte / 127, 0..1, like every other parameter, so the
// machinery that holds a 0..1 float per parameter (the scene morph, a macro's sweep, the glide) works
// on it unchanged; the engine turns it back into a byte for the slot it feeds (round(v * 127)).
// A lock on a field the slot's type does not have (a lock on P5 of a type with four parameters) is
// kept in the step and ignored while the slot holds that type.
#pragma once
#include <cstdint>

#include "../ipc/commands.hpp"
#include "../machines/fx_slot.hpp"

namespace kern {

constexpr int kFxSlotsAddr = 2;                          // the track's inserts (kTrackInserts)
constexpr int kFxFields = mach::kFxParams + 1;            // P0..P5 and MIX
constexpr int kFxMixField = mach::kFxParams;              // field 6
constexpr int kFxAddrBase = kTrackParams;
constexpr int kFxAddrs = kFxSlotsAddr * kFxFields;        // 14
constexpr int kAddrs = kFxAddrBase + kFxAddrs;            // 46: the machine's 32 and the inserts' 14

constexpr bool addr_is_fx(int a) { return a >= kFxAddrBase && a < kAddrs; }
constexpr int fx_addr(int slot, int field) { return kFxAddrBase + slot * kFxFields + field; }
constexpr int fx_addr_slot(int a) { return (a - kFxAddrBase) / kFxFields; }
constexpr int fx_addr_field(int a) { return (a - kFxAddrBase) % kFxFields; }

// The byte of a field of a slot: P0..P5, then MIX.
inline uint8_t& fx_field_byte(mach::FxSlot& s, int field) { return field == kFxMixField ? s.mix : s.p[field]; }
inline uint8_t fx_field_byte(const mach::FxSlot& s, int field) { return field == kFxMixField ? s.mix : s.p[field]; }
// A byte as an address value and back.
constexpr float fx_byte_value(uint8_t b) { return float(b) * (1.0f / 127.0f); }
inline uint8_t fx_value_byte(float v) {
    const float x = (v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v)) * 127.0f + 0.5f;
    return uint8_t(x);
}
// The Cmd::FxSet field (mach::FxField) of an address's field, and back (-1 for TYPE, BYPASS, FEED).
constexpr int fx_cmd_field(int field) { return field == kFxMixField ? int(mach::FxField::mix) : int(mach::FxField::p0) + field; }
constexpr int fx_field_of_cmd(int cmd_field) {
    return cmd_field == int(mach::FxField::mix) ? kFxMixField
           : cmd_field >= int(mach::FxField::p0) && cmd_field < int(mach::FxField::p0) + mach::kFxParams
               ? cmd_field - int(mach::FxField::p0)
               : -1;
}
// Whether the field has a meaning for the slot's type (MIX always, a parameter up to nparams).
inline bool fx_field_live(const mach::FxSlot& s, int field) {
    return field == kFxMixField || field < int(mach::fx_desc(s.type).nparams);
}
// Whether the field is a choice (a division, a switch, a mode): it switches, it does not slide.
inline bool fx_addr_stepped(const mach::FxSlot& s, int field) {
    return field != kFxMixField && field < mach::kFxParams && mach::fx_field_stepped(mach::fx_desc(s.type).field[field]);
}

}  // namespace kern
