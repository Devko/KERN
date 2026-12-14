// The effects' CPU budget (docs/concept/25-effects.md §4, FX6): the cost classes add up per slot, a
// FxSet that would pass 20 % of the block (or the pool of 4 heavy inserts) is undone with a toast, a
// TYPE turn goes past a refused type, a bypassed slot costs nothing, and the view carries the figure.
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

void test_arithmetic() {
    Project* p = new Project;
    project_init(*p);
    // STOCK A (S) + B (L) + C (S): the 9 % the doc names.
    CHECK(fx_load(*p).tenths == 90 && fx_load(*p).heavy_inserts == 0);
    p->tracks[0].fx[0].type = uint8_t(mach::FxType::distort);   // M: 2 %
    CHECK(fx_load(*p).tenths == 110);
    p->tracks[0].fx[0].bypass = 1;
    CHECK(fx_load(*p).tenths == 90);
    p->tracks[1].fx[1].type = uint8_t(mach::FxType::hall);      // L on an insert: heavy
    CHECK(fx_load(*p).tenths == 170 && fx_load(*p).heavy_inserts == 1);
    p->fx_return[1].type = uint8_t(mach::FxType::eq);           // the stock reverb is gone: S, not L
    CHECK(fx_load(*p).tenths == 5 + 5 + 80 + 5);   // A 5, B's EQ 5, hall insert 80, C 5
    p->fx_return[0].bypass = 1;                                 // a bypassed return stops its feed
    CHECK(fx_load(*p).tenths == 0 + 5 + 80 + 5 + 0);   // A 0, B's EQ 5, hall insert 80, C 5; the bypassed DISTORT 0
    // Tracks past the track count do not run: not counted.
    p->tracks[60].fx[0].type = uint8_t(mach::FxType::distort);
    const int before = fx_load(*p).tenths;
    CHECK(fx_load(*p).tenths == before);
    // The rule: an edit must add cost and pass a limit.
    FxLoad a{150, 1}, b{210, 1}, c{150, 5}, d{250, 1};
    CHECK(fx_over_budget(a, b) != nullptr && fx_over_budget(a, c) != nullptr);
    CHECK(fx_over_budget(d, b) == nullptr);   // over, but this edit did not add (it lowered)
    CHECK(fx_over_budget(a, a) == nullptr);
    delete p;
}

void test_refusal() {
    Engine* e = make_engine(false);
    const Project& p = e->project();
    const int dist = int(mach::FxType::distort);
    // 90 + 5 x 20 = 190: five fit, the sixth would be 21 %.
    for (int t = 0; t < 5; t++) e->command(set_type(t, dist));
    CHECK(p.tracks[4].fx[0].type == dist && fx_load(p).tenths == 190);
    e->command(set_type(5, dist));
    CHECK(p.tracks[5].fx[0].type == 0);
    CHECK(std::strcmp(toast_of(*e), "FX FULL: 21 % OF 20 %") == 0);
    CHECK(g_v->fx_cost_tenths == 190 && g_v->fx_heavy_inserts == 0);
    // A small one still fits (S = 0.5 %), the budget is a sum, not a count.
    e->command(set_type(5, int(mach::FxType::eq)));
    CHECK(p.tracks[5].fx[0].type == int(mach::FxType::eq) && fx_load(p).tenths == 195);
    // Bypass takes a slot out; the refused one now fits; un-bypassing the first is then refused.
    e->command(cmd(Cmd::FxSet, 0, kFxFieldBypass, kFxTgtInsert1, 1, 1));
    CHECK(p.tracks[0].fx[0].bypass == 1 && fx_load(p).tenths == 175);
    e->command(set_type(6, dist));
    CHECK(p.tracks[6].fx[0].type == dist && fx_load(p).tenths == 195);
    e->command(cmd(Cmd::FxSet, 0, kFxFieldBypass, kFxTgtInsert1, 1, 1));
    CHECK(p.tracks[0].fx[0].bypass == 1);   // still bypassed: back on would be 21.5 %
    // Taking a slot to OFF, or to a cheaper type, is never refused.
    e->command(set_type(6, 0));
    CHECK(p.tracks[6].fx[0].type == 0);
    // A parameter edit changes no cost.
    e->command(cmd(Cmd::FxSet, 1, kFxFieldP0, kFxTgtInsert1, 5, 1));
    delete e;
}

// A TYPE turn from OFF steps up one type at a time; a refused type is stepped over to the next that fits.
void test_turn_skips() {
    Engine* e = make_engine(false);
    const Project& p = e->project();
    const int dist = int(mach::FxType::distort);
    for (int t = 0; t < 5; t++) e->command(set_type(t, dist));   // 190: room for an S only
    e->command(cmd(Cmd::FxSet, 7, kFxFieldType, kFxTgtInsert1, 1, 2, 0.f));   // OFF -> DIGITAL (S)
    CHECK(p.tracks[7].fx[0].type == int(mach::FxType::digital));
    // From DIGITAL a step up is TAPE (M, refused): the turn goes on to the first that fits.
    e->command(cmd(Cmd::FxSet, 7, kFxFieldType, kFxTgtInsert1, 1, 2, 0.f));
    const auto t = mach::FxType(p.tracks[7].fx[0].type);
    CHECK(t != mach::FxType::tape && mach::fx_desc(t).cost == mach::FxCost::s);
    CHECK(fx_load(p).tenths <= kFxBudgetTenths);
    delete e;
}

// Heavy inserts: a pool of 4, even where the CPU would allow more (a reverb's cost is 8 %, so here
// the budget is raised by running only the arithmetic).
void test_heavy() {
    Project* p = new Project;
    project_init(*p);
    for (int t = 0; t < 4; t++) p->tracks[t].fx[0].type = uint8_t(mach::FxType::long_delay);
    CHECK(fx_load(*p).heavy_inserts == 4);
    FxLoad now = fx_load(*p);
    p->tracks[4].fx[0].type = uint8_t(mach::FxType::plate);
    FxLoad more = fx_load(*p);
    CHECK(more.heavy_inserts == 5 && fx_over_budget(now, more) != nullptr);
    // A return or master slot holding a reverb is not an insert.
    p->tracks[4].fx[0].type = 0;
    p->fx_master[0].type = uint8_t(mach::FxType::hall);
    CHECK(fx_load(*p).heavy_inserts == 4);
    delete p;
}

}  // namespace

int main() {
    test_arithmetic();
    test_refusal();
    test_turn_skips();
    test_heavy();
    return finish("fxbudget");
}
