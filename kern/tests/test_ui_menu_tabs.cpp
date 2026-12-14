// The MENU page tabs (ui/app/menu_tabs.hpp, BACKLOG UI36): each tab names the page the panel's pad
// opens (menu_pads.hpp), the screen page page_for() shows for it, and the pad shown on the tab is the
// pad a touch presses. A new MENU page that gets a screen page but no tab fails here.
#include <cstdio>
#include <initializer_list>
#include <cstring>
#include "personalities/step/menu_pads.hpp"
#include "tests/ui_check.hpp"
#include "ui/app/menu_tabs.hpp"

using namespace kern;
using namespace kern::ui;
namespace mp = kern::step::mpads;

namespace {

void test_table() {
    const MenuTab* t = menu_tabs();
    for (int i = 0; i < kMenuTabs; ++i) {
        SurfaceView sv{};
        sv.mode = sv.peek = Mode::Menu;
        sv.menu_page = uint8_t(t[i].menu_page);
        UCHECK(page_for(sv) == t[i].page);          // the screen shows this tab's page for that MENU page
        UCHECK(menu_tab_of(sv) == i);               // and lights this tab
        UCHECK(is_menu_page(t[i].page));
        UCHECK(t[i].open_pad >= 0 && t[i].open_pad < 64);
        // The pad number printed on the tab is the pad the touch presses (1-based, row 8 as "ROW 8").
        char want[16];
        if (t[i].open_pad >= mp::kFindCatPad0) std::snprintf(want, sizeof want, "ROW 8");
        else std::snprintf(want, sizeof want, "PAD %d", t[i].open_pad + 1);
        UCHECK(std::strcmp(want, t[i].pad) == 0);
        // The pad opens that page on the panel (row 1 pages) or is a FIND category (row 8).
        if (t[i].open_pad < 8) UCHECK(mp::page_of_pad(t[i].open_pad) == t[i].menu_page);
        else UCHECK(t[i].menu_page == mp::kPageFind);
        for (int j = i + 1; j < kMenuTabs; ++j) UCHECK(t[j].page != t[i].page);
    }
}

// Every page MENU can show has a tab, except the retired page 1 and AKAI MPC (the list of projects
// under no lit tab: the pad pressed was not PROJECTS').
void test_every_page() {
    for (int p = 0; p < mp::kPages; ++p) {
        SurfaceView sv{};
        sv.mode = sv.peek = Mode::Menu;
        sv.menu_page = uint8_t(p);
        UCHECK(is_menu_page(page_for(sv)));
        const bool tabbed = p != mp::kPageRetired && p != mp::kPageMpc;
        UCHECK((menu_tab_of(sv) >= 0) == tabbed);
    }
    SurfaceView off{};
    off.mode = off.peek = Mode::StepSeq;
    UCHECK(menu_tab_of(off) == 0);   // PROJECTS pinned from the KERN mark
    for (Page p : {Page::Perform, Page::Step, Page::Sound, Page::Mixer, Page::Chain}) UCHECK(!is_menu_page(p));
}

}  // namespace

int main() {
    test_table();
    test_every_page();
    return uitest_result("test_ui_menu_tabs");
}
