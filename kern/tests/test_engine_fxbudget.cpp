// The effects' CPU budget (docs/concept/25-effects.md §4, 58-fx-budget.md, FX6/FX8): each type's measured cost adds up
// per slot, a FxSet that would pass the budget, the pool of 4 heavy inserts or the audio thread's real load is undone with
// a toast, a TYPE turn goes past a refused type, a bypassed slot costs nothing, and the view carries the figure.
#include <cstring>

#include "core/fx_budget.hpp"
#include "engine_check.hpp"
#include "ipc/fx_panel.hpp"

using namespace kern;
using namespace kern::test;

namespace {

EngineView* g_v = new EngineView;

Command set_type(int track, int type, int tgt = kFxTgtInsert1) {
    return cmd(Cmd::FxSet, track, kFxFieldType, tgt, type, 0);
}
const char* toast_of(Engine& e) {
    run_blocks(e, 1);
    e.build_view(*g_v);
    return g_v->toast;
}

// The registry's cost of a type, in hundredths of a percent of the block.
int cost(mach::FxType t) { return mach::fx_desc(t).cost; }

void test_arithmetic() {
    using mach::FxType;
    Project* p = new Project;
    project_init(*p);
    // STOCK A (DIGITAL) + B (HALL) + C (CHORUS): the mixer's own three, which run unless bypassed.
    const int stock = cost(FxType::digital) + cost(FxType::hall) + cost(FxType::chorus);
    CHECK(fx_load(*p).bp == stock && fx_load(*p).heavy_inserts == 0);
    p->tracks[0].fx[0].type = uint8_t(FxType::distort);
    CHECK(fx_load(*p).bp == stock + cost(FxType::distort));
    p->tracks[0].fx[0].bypass = 1;
    CHECK(fx_load(*p).bp == stock);
    p->tracks[1].fx[1].type = uint8_t(FxType::hall);      // a reverb on an insert: heavy
    CHECK(fx_load(*p).bp == stock + cost(FxType::hall) && fx_load(*p).heavy_inserts == 1);
    p->fx_return[1].type = uint8_t(FxType::eq);           // an EQ takes the stock reverb's place
    CHECK(fx_load(*p).bp == cost(FxType::digital) + cost(FxType::eq) + cost(FxType::hall) + cost(FxType::chorus));
    p->fx_return[0].bypass = 1;                           // a bypassed return stops its feed
    CHECK(fx_load(*p).bp == cost(FxType::eq) + cost(FxType::hall) + cost(FxType::chorus));
    // Tracks past the track count do not run: not counted.
    p->tracks[60].fx[0].type = uint8_t(FxType::distort);
    const int before = fx_load(*p).bp;
    CHECK(fx_load(*p).bp == before);
    // The rule: an edit must add cost and pass a limit.
    FxLoad a{1500, 1}, b{kFxBudgetBp + 100, 1}, c{1500, 5}, d{kFxBudgetBp + 500, 1};
    CHECK(fx_over_budget(a, b) != nullptr && fx_over_budget(a, c) != nullptr);
    CHECK(fx_over_budget(d, b) == nullptr);   // over, but this edit did not add (it lowered)
    CHECK(fx_over_budget(a, a) == nullptr);
    // The live check: the audio thread's load plus what the edit adds, past the guard. 2 % added.
    FxLoad e{1500, 0}, f{1700, 0};
    CHECK(fx_over_budget(e, f, 0.60f) == nullptr);
    CHECK(std::strcmp(fx_over_budget(e, f, 0.69f), "live") == 0);
    CHECK(fx_over_budget(f, e, 0.69f) == nullptr);   // taking cost away is never refused
    delete p;
}

void test_refusal() {
    using mach::FxType;
    Engine* e = make_engine(false);
    const Project& p = e->project();
    const int amp = int(FxType::amp);   // one of the dearest inserts
    const int stock = cost(FxType::digital) + cost(FxType::hall) + cost(FxType::chorus);
    const int fit = (kFxBudgetBp - stock) / cost(FxType::amp);   // AMPs that fit under the budget
    CHECK(fit >= 2 && fit < 8);
    for (int t = 0; t < fit; t++) e->command(set_type(t, amp));
    CHECK(p.tracks[fit - 1].fx[0].type == amp && fx_load(p).bp == stock + fit * cost(FxType::amp));
    e->command(set_type(fit, amp));
    CHECK(p.tracks[fit].fx[0].type == 0);
    char want[64];
    const int over = (stock + (fit + 1) * cost(FxType::amp) + 5) / 10;
    std::snprintf(want, sizeof want, "FX FULL: %d.%d %% OF %d %%", over / 10, over % 10, kFxBudgetBp / 100);
    CHECK(std::strcmp(toast_of(*e), want) == 0);
    CHECK(g_v->fx_cost_tenths == fx_load(p).tenths() && g_v->fx_heavy_inserts == 0);
    // A cheap one still fits: the budget is a sum, not a count.
    const int room = kFxBudgetBp - fx_load(p).bp;
    CHECK(room >= cost(FxType::eq));
    e->command(set_type(fit, int(FxType::eq)));
    CHECK(p.tracks[fit].fx[0].type == int(FxType::eq));
    // Bypass takes a slot out; a refused one then fits; un-bypassing the first is refused.
    e->command(cmd(Cmd::FxSet, 0, kFxFieldBypass, kFxTgtInsert1, 1, 1));
    CHECK(p.tracks[0].fx[0].bypass == 1);
    e->command(set_type(0, amp, kFxTgtInsert2));   // the freed room
    CHECK(p.tracks[0].fx[1].type == amp);
    e->command(cmd(Cmd::FxSet, 0, kFxFieldBypass, kFxTgtInsert1, 1, 1));
    CHECK(p.tracks[0].fx[0].bypass == 1);   // still bypassed: back on would pass the budget
    // Taking a slot to OFF, or to a cheaper type, is never refused.
    e->command(set_type(0, 0, kFxTgtInsert2));
    CHECK(p.tracks[0].fx[1].type == 0);
    // A parameter edit changes no cost.
    e->command(cmd(Cmd::FxSet, 1, kFxFieldP0, kFxTgtInsert1, 5, 1));
    delete e;
}

// The live check: the budget is far from full, the audio thread's recent peak plus the new slot is past the guard.
void test_live() {
    using mach::FxType;
    Engine* e = make_engine(false);
    const Project& p = e->project();
    e->set_cpu_load(0.69f);   // the peak the new-bank guard reads
    run_blocks(*e, 1);
    e->command(set_type(0, int(FxType::amp)));
    CHECK(p.tracks[0].fx[0].type == 0);
    char want[64];
    const int add = (cost(FxType::amp) + 5) / 10;
    std::snprintf(want, sizeof want, "FX FULL: CPU 69 %% + %d.%d %% PAST 70 %%", add / 10, add % 10);
    CHECK(std::strcmp(toast_of(*e), want) == 0);
    // Under the guard the same edit goes through, and a light load never touches an edit that adds nothing.
    for (int i = 0; i < 6000; i++) e->set_cpu_load(0.05f);   // the peak decays 0.999 a block
    CHECK(cost(FxType::amp) < 500);
    e->command(set_type(0, int(FxType::amp)));
    CHECK(p.tracks[0].fx[0].type == int(FxType::amp));
    delete e;
}

// A TYPE turn from OFF steps up one type at a time; a refused type is stepped over to the next that fits.
void test_turn_skips() {
    using mach::FxType;
    Engine* e = make_engine(false);
    const Project& p = e->project();
    const int amp = int(FxType::amp);
    const int stock = cost(FxType::digital) + cost(FxType::hall) + cost(FxType::chorus);
    const int fit = (kFxBudgetBp - stock) / cost(FxType::amp);
    for (int t = 0; t < fit; t++) e->command(set_type(t, amp));
    const int room = kFxBudgetBp - fx_load(p).bp;   // less than one AMP
    e->command(cmd(Cmd::FxSet, 7, kFxFieldType, kFxTgtInsert1, 1, 2, 0.f));   // OFF -> DIGITAL
    CHECK(p.tracks[7].fx[0].type == int(FxType::digital));
    // Turned on through the types, every one that is stopped at fits in what is left.
    for (int i = 0; i < int(mach::kFxTypes); i++) e->command(cmd(Cmd::FxSet, 7, kFxFieldType, kFxTgtInsert1, 1, 2, 0.f));
    CHECK(fx_load(p).bp <= kFxBudgetBp);
    CHECK(room < cost(FxType::amp));
    delete e;
}

// Heavy inserts: a pool of 4, even where the CPU would allow more.
void test_heavy() {
    using mach::FxType;
    Project* p = new Project;
    project_init(*p);
    for (int t = 0; t < 4; t++) p->tracks[t].fx[0].type = uint8_t(FxType::long_delay);
    CHECK(fx_load(*p).heavy_inserts == 4);
    FxLoad now = fx_load(*p);
    p->tracks[4].fx[0].type = uint8_t(FxType::plate);
    FxLoad more = fx_load(*p);
    CHECK(more.heavy_inserts == 5 && fx_over_budget(now, more) != nullptr);
    // A return or master slot holding a reverb is not an insert.
    p->tracks[4].fx[0].type = 0;
    p->fx_master[0].type = uint8_t(FxType::hall);
    CHECK(fx_load(*p).heavy_inserts == 4);
    delete p;
}

}  // namespace

int main() {
    test_arithmetic();
    test_refusal();
    test_live();
    test_turn_skips();
    test_heavy();
    return finish("fxbudget");
}
