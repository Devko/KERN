// The effects' CPU budget (docs/concept/25-effects.md §4, FX6): what a project's slots add up to,
// from the cost classes in the registry, before any of it runs. Header only, no DSP: the engine
// refuses a slot edit that would pass the budget, and the view shows the figure.
//
// Costs are the classes' ceilings [A90] in tenths of a percent of the 64-frame block (S 0.5 %,
// M 2 %, L 8 %), so the figure is a worst case, and the defaults (STOCK delay S, HALL L, CHORUS S)
// come to the 9 % the doc names. FX8's Force bench replaces the classes with measured numbers.
#pragma once
#include "project.hpp"

namespace kern {

constexpr int kFxBudgetTenths = 200;   // 20 % of the block, all slots together
constexpr int kFxHeavyInserts = 4;     // reverbs and LONG on tracks' and groups' inserts: a pool of 4

constexpr int fx_cost_tenths(mach::FxCost c) {
    return c == mach::FxCost::s ? 5 : (c == mach::FxCost::m ? 20 : (c == mach::FxCost::l ? 80 : 0));
}

struct FxLoad {
    int tenths = 0;          // the budget used
    int heavy_inserts = 0;   // heavy types on inserts (tracks and groups)
};

// One slot: nothing for OFF or a bypassed slot. A STOCK return (RETURN A-C at OFF) is the mixer's own
// delay (S), reverb (L) and chorus (S), which always run unless bypassed.
inline int fx_slot_cost(const mach::FxSlot& s, int stock_return /* 0 none, 1 A, 2 B, 3 C */) {
    if (s.bypass) return 0;
    if (s.type != 0 && s.type < mach::kFxTypes) return fx_cost_tenths(mach::fx_desc(s.type).cost);
    if (stock_return == 2) return fx_cost_tenths(mach::FxCost::l);
    return stock_return != 0 ? fx_cost_tenths(mach::FxCost::s) : 0;
}

inline FxLoad fx_load(const Project& p) {
    FxLoad l;
    const auto insert = [&](const mach::FxSlot& s) {
        l.tenths += fx_slot_cost(s, 0);
        if (!s.bypass && s.type != 0 && s.type < mach::kFxTypes && mach::fx_desc(s.type).heavy) l.heavy_inserts++;
    };
    for (int t = 0; t < p.track_count; t++) {
        insert(p.tracks[t].fx[0]);
        insert(p.tracks[t].fx[1]);
    }
    for (int g = 0; g < kGroups; g++) {
        insert(p.group[g].fx[0]);
        insert(p.group[g].fx[1]);
    }
    for (int r = 0; r < Project::kFxReturns; r++) l.tenths += fx_slot_cost(p.fx_return[r], r < 3 ? r + 1 : 0);
    for (const mach::FxSlot& s : p.fx_master) l.tenths += fx_slot_cost(s, 0);
    return l;
}

// Why an edit that took a slot from `before` to `after` is refused, or nullptr: it must add cost, and
// the total then be past the budget or the heavy pool.
inline const char* fx_over_budget(const FxLoad& before, const FxLoad& after) {
    if (after.heavy_inserts > kFxHeavyInserts && after.heavy_inserts > before.heavy_inserts) return "heavy";
    if (after.tenths > kFxBudgetTenths && after.tenths > before.tenths) return "cpu";
    return nullptr;
}

}  // namespace kern
