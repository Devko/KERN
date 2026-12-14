// The effect slots on the panel (docs/concept/25-effects.md §5, FX4): which slot each Q-Link bank
// addresses and what each of its eight knobs turns. One table for the control map, the engine's
// view and the screen. Header only: the field numbers mirror machines/fx_slot.hpp FxField and the
// master ids core/params.hpp kMDelayTime .. kMReverbTone (both checked by static_assert where the
// two meet, machines/fx.cpp and personalities/step/fx_panel.cpp), so ipc/ needs neither header.
#pragma once
#include <cstdint>

#include "commands.hpp"

namespace kern {

// The panel's eight slots. 0-1: the selected track's INSERT 1 / 2 (SOUND: KNOBS past TRIG);
// 2-5: RETURN A-D, 6-7: MASTER FX 1 / 2 (MASTER: KNOBS past MASTER 2).
constexpr int kFxPanelSlots = 8;
constexpr int kFxPanelReturnA = 2, kFxPanelMaster1 = 6;
// FX11: panel slots 8-9 are INSERT 1 / 2 of the group the selected track is in (MASTER: KNOBS past
// MASTER FX 2). They live in their own view fields (EngineView group_fx_*, read through
// fx_knob_at() and friends), so the eight above keep their layout; a panel slot is 0..kFxPanelAll - 1.
constexpr int kFxPanelGroup1 = 8, kFxPanelAll = 10;
// The GROUPS bank (faders and mutes) is no slot; SurfaceView.fx_bank says it with this number.
constexpr int kFxPanelGroupsBank = kFxPanelAll;
// SN10 / SN11: MASTER's MASTERING and SIDECHAIN banks, after GROUP INS 2: no slots either (EngineView.mg_knob).
constexpr int kFxPanelMasteringBank = kFxPanelAll + 1, kFxPanelSidechainBank = kFxPanelAll + 2;
constexpr bool fx_panel_is_group(int s) { return s >= kFxPanelGroup1 && s < kFxPanelAll; }
constexpr bool fx_panel_is_insert(int s) { return s == 0 || s == 1 || fx_panel_is_group(s); }
constexpr bool fx_panel_is_return(int s) { return s >= kFxPanelReturnA && s < kFxPanelMaster1; }
// RETURN A-C: OFF is STOCK (the mixer's own delay, reverb, chorus) and FEED goes to the next return.
constexpr bool fx_panel_has_stock(int s) { return s >= kFxPanelReturnA && s < kFxPanelReturnA + 3; }
// The Cmd::FxSet param (kFxTgt*) of a panel slot.
constexpr int fx_panel_target(int s) {
    switch (s) {
    case 0: return kFxTgtInsert1;
    case 1: return kFxTgtInsert2;
    case 2: return kFxTgtReturnA;
    case 3: return kFxTgtReturnB;
    case 4: return kFxTgtReturnC;
    case 5: return kFxTgtReturnD;
    case 6: return kFxTgtMaster1;
    case 8: return kFxTgtGroup1;
    case 9: return kFxTgtGroup2;
    default: return kFxTgtMaster2;
    }
}
// The bank's name on the OLEDs and the screen, <= 10 characters.
constexpr const char* fx_panel_name(int s) {
    constexpr const char* k[kFxPanelAll] = {"INSERT 1", "INSERT 2", "RETURN A", "RETURN B", "RETURN C",
                                            "RETURN D", "MASTER FX1", "MASTER FX2", "GROUP INS1", "GROUP INS2"};
    return k[s < 0 ? 0 : (s >= kFxPanelAll ? kFxPanelAll - 1 : s)];
}

// The fields Cmd::FxSet addresses (machines/fx_slot.hpp FxField).
constexpr int kFxFieldType = 0, kFxFieldBypass = 1, kFxFieldMix = 2, kFxFieldP0 = 3, kFxFieldFeed = 9;
// The MASTER knobs a STOCK return's Q-Links reach (core/params.hpp kMDelayTime .. kMReverbTone).
constexpr int kFxStockDelayTime = 4, kFxStockDelayFb = 5, kFxStockReverbSize = 6, kFxStockReverbTone = 7;

// What knob k (0-7) of a slot bank turns.
enum class FxKnobKind : uint8_t { None, Field, Master };
struct FxKnob {
    FxKnobKind kind;
    uint8_t id;   // Field: kFxField*; Master: a kM* id (MasterNudge)
};
// Q1 TYPE, Q8 MIX (an insert, a master slot) or LEVEL (a return). Q2-Q7 the type's six parameters,
// except on RETURN A-C, where Q7 is FEED and Q2-Q6 the first five. `stock`: RETURN A-C holding
// STOCK: Q2-Q3 (A) or Q2, Q4 (B) are MASTER's delay and reverb knobs, at the type's standard places
// (delays TIME FDBK, reverbs DECAY .. TONE); Q8 has nothing (the stock level is the mix's).
constexpr FxKnob fx_panel_knob(int s, int k, bool stock) {
    if (k == 0) return {FxKnobKind::Field, uint8_t(kFxFieldType)};
    const bool feed = fx_panel_has_stock(s);
    if (feed && k == 6) return {FxKnobKind::Field, uint8_t(kFxFieldFeed)};
    if (stock && feed) {
        if (s == kFxPanelReturnA && k == 1) return {FxKnobKind::Master, uint8_t(kFxStockDelayTime)};
        if (s == kFxPanelReturnA && k == 2) return {FxKnobKind::Master, uint8_t(kFxStockDelayFb)};
        if (s == kFxPanelReturnA + 1 && k == 1) return {FxKnobKind::Master, uint8_t(kFxStockReverbSize)};
        if (s == kFxPanelReturnA + 1 && k == 3) return {FxKnobKind::Master, uint8_t(kFxStockReverbTone)};
        return {FxKnobKind::None, 0};
    }
    if (k == 7) return {FxKnobKind::Field, uint8_t(kFxFieldMix)};
    return {FxKnobKind::Field, uint8_t(kFxFieldP0 + k - 1)};
}

// The type picker (Q1 held on a slot bank): rows 1-7 the categories, a type a pad in the registry's
// order; row 8 pad 1 BYPASS, pad 8 OFF (STOCK on RETURN A-C).
constexpr int kFxCategories = 7;   // DELAY REVERB MOD DRIVE FILTER DYNAMICS SPECIAL
constexpr int kFxTypesMax = 40;    // EngineView.fx_type_*: 38 types with FX9's, 2 to spare
constexpr uint8_t kFxNoCategory = 255;
constexpr int kFxPickBypassPad = 56, kFxPickOffPad = 63;
// FX7: row 8's pads 2-7 (57-62) load the current type's factory presets 1-6.
constexpr int kFxPickPreset0 = 57, kFxPickPresets = 6;

}  // namespace kern
