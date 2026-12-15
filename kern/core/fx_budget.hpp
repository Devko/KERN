// The effects' CPU budget (docs/concept/25-effects.md §4, docs/concept/58-fx-budget.md, FX6/FX8): what a project's slots
// add up to before any of it runs, from each type's measured cost in the registry, and the live check against the
// audio thread's real load. Header only, no DSP: the engine refuses a slot edit that would pass the budget, and the
// view shows the figure.
//
// Costs are `FxDesc::cost`: the mean time one slot of the type takes at its dearest setting (every byte 0, 64 or 127),
// in hundredths of a percent of the 64-frame block (1451 us), from `kern-engine --fx-bench` on the Force [A128]. The
// stock returns are the mixer's own DIGITAL, HALL and CHORUS and cost what those types cost.
#pragma once
#include "project.hpp"

namespace kern {

constexpr int kFxBudgetBp = 3000;      // 30 % of the block, all slots together (hundredths of a percent)
constexpr int kFxHeavyInserts = 4;     // reverbs and LONG on tracks' and groups' inserts: a pool of 4
// The live check: an edit that adds cost is refused when the audio thread's recent peak (Engine::cpu_peak_) plus
// what it adds passes this share of the block. It is Engine::kCpuGuard, the line the new-bank guard already uses.
constexpr float kFxLiveGuard = 0.70f;

struct FxLoad {
    int bp = 0;              // the budget used, hundredths of a percent of the block
    int heavy_inserts = 0;   // heavy types on inserts (tracks and groups)
    int tenths() const { return (bp + 5) / 10; }   // tenths of a percent, rounded
};

// One slot: nothing for OFF or a bypassed slot. A STOCK return (RETURN A-C at OFF) is the mixer's own
// delay, reverb and chorus, which always run unless bypassed.
inline int fx_slot_cost(const mach::FxSlot& s, int stock_return /* 0 none, 1 A, 2 B, 3 C */) {
    if (s.bypass) return 0;
    if (s.type != 0 && s.type < mach::kFxTypes) return mach::fx_desc(s.type).cost;
    if (stock_return == 0) return 0;
    const mach::FxType stock = stock_return == 1 ? mach::FxType::digital
                                                 : (stock_return == 2 ? mach::FxType::hall : mach::FxType::chorus);
    return mach::fx_desc(stock).cost;
}

inline FxLoad fx_load(const Project& p) {
    FxLoad l;
    const auto insert = [&](const mach::FxSlot& s) {
        l.bp += fx_slot_cost(s, 0);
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
    for (int r = 0; r < Project::kFxReturns; r++) l.bp += fx_slot_cost(p.fx_return[r], r < 3 ? r + 1 : 0);
    for (const mach::FxSlot& s : p.fx_master) l.bp += fx_slot_cost(s, 0);
    return l;
}

// Why an edit that took a slot from `before` to `after` is refused, or nullptr: it must add cost, and the total then be
// past the budget ("cpu"), the heavy pool ("heavy"), or the audio thread's real load plus the cost it adds past
// kFxLiveGuard ("live"; `cpu_peak` is that load as a share of the block, 0 where it is not known).
inline const char* fx_over_budget(const FxLoad& before, const FxLoad& after, float cpu_peak = 0.0f) {
    if (after.heavy_inserts > kFxHeavyInserts && after.heavy_inserts > before.heavy_inserts) return "heavy";
    if (after.bp > kFxBudgetBp && after.bp > before.bp) return "cpu";
    if (after.bp > before.bp && cpu_peak + float(after.bp - before.bp) * 1e-4f > kFxLiveGuard) return "live";
    return nullptr;
}

}  // namespace kern
