// FIND (WM6, personalities/step/find.hpp, ui/app/find.cpp): "where is X?" cannot drift from the
// controls. Every entry that names an Act has a binding for it in each mode the entry names (a
// binding moved to another mode, or removed, fails here); the MASTER category is kMasterKnobs itself;
// every category has 1-16 functions with a name and a path; MENU's FIND page shows the FIND page.
#include <cstdio>
#include <cstring>
#include "personalities/step/find.hpp"
#include "personalities/step/menu_pads.hpp"
#include "tests/ui_check.hpp"
#include "ui/app/routing.hpp"

using namespace kern;
using namespace kern::ui;
namespace fd = kern::step::find;

namespace {

bool bound(step::Act a, step::ModeMask where) {
    int n = 0;
    const step::Binding* b = step::bindings(n);
    for (unsigned m = 0; m < 16; ++m) {
        if (!((where >> m) & 1u)) continue;
        bool any = false;
        for (int i = 0; i < n && !any; ++i) any = b[i].act == a && ((b[i].modes >> m) & 1u);
        if (!any) return false;
    }
    return true;
}

}  // namespace

int main() {
    EngineView ev{};
    std::snprintf(ev.master[kMSwing].name, sizeof ev.master[0].name, "SWING");
    std::snprintf(ev.master[kMFilter].name, sizeof ev.master[0].name, "FILTER");
    for (const fd::Entry& e : fd::kEntries) {
        if (e.act == step::Act::None) continue;
        const bool ok = bound(e.act, e.where);
        if (!ok) std::fprintf(stderr, "  FIND %s: no binding for its act in the modes it names\n", e.name ? e.name : "?");
        UCHECK(ok);
        UCHECK(e.name && e.path && std::strlen(e.name) < 16 && std::strlen(e.path) < 40);
    }
    for (int c = 0; c < fd::kCats; ++c) {
        int raw = 0;
        for (const fd::Entry& e : fd::kEntries) raw += e.cat == c;
        UCHECK(raw <= fd::kMaxItems);   // find_count clamps: an entry past the pads would vanish
        const int n = fd::find_count(c);
        UCHECK(n >= 1 && n <= fd::kMaxItems);
        for (int i = 0; i < n; ++i) {
            fd::Item it;
            UCHECK(fd::find_item(ev, c, i, it) && it.name[0] && it.path[0]);
        }
    }
    // Coverage: every action the control map binds is findable, or listed in kNotListed with a reason.
    {
        int n = 0;
        const step::Binding* b = step::bindings(n);
        for (int i = 0; i < n; ++i) {
            const step::Act a = b[i].act;
            if (a == step::Act::None || fd::listed(a)) continue;
            bool seen = false;
            for (int j = 0; j < i && !seen; ++j) seen = b[j].act == a;
            if (seen) continue;
            std::fprintf(stderr, "  FIND: Act %d (%s) is bound but neither in kEntries nor in kNotListed\n", int(a), b[i].label);
            UCHECK(false);
        }
        for (step::Act a : fd::kNotListed) UCHECK(!fd::in_entries(a));   // a stale exemption
    }
    // MASTER: the knob table, in its order: bank 1 Q3 ENERGY, bank 2 Q8 FX GLIDE.
    fd::Item it;
    UCHECK(fd::find_item(ev, fd::kMasterCat, 2, it) && !std::strcmp(it.name, "ENERGY") && !std::strcmp(it.path, "MASTER, Q3"));
    UCHECK(it.go == uint8_t(Mode::Master) && it.bank == 0);
    UCHECK(fd::find_item(ev, fd::kMasterCat, 15, it) && !std::strcmp(it.name, "FX GLIDE") && !std::strcmp(it.path, "MASTER, KNOBS, Q8"));
    UCHECK(it.bank == 1);
    UCHECK(fd::find_item(ev, fd::kMasterCat, 1, it) && !std::strcmp(it.name, "FILTER"));   // named by the view
    // SONG's SWING is the MASTER knob's entry, wherever the table puts it.
    bool swing = false;
    for (int i = 0; i < fd::find_count(3); ++i)
        if (fd::find_item(ev, 3, i, it) && !std::strcmp(it.name, "SWING")) swing = !std::strcmp(it.path, "MASTER, Q5");
    UCHECK(swing);
    // The page.
    SurfaceView sv{};
    sv.mode = sv.peek = Mode::Menu;
    sv.menu_page = step::mpads::kPageFind;
    UCHECK(page_for(sv) == Page::Find && !std::strcmp(page_name(Page::Find), "FIND"));
    return uitest_result("test_ui_find");
}
