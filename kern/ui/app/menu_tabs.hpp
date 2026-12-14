// KERN UI: the MENU page tabs (UI36): the pages MENU holds (PROJECTS, SET LIST, SETTINGS, FIND) as a row
// of tabs under the header while one of them is up, each with the pad that opens it on the panel.
// Pure part: the tab table and what a tab press does, so the test can hold them to menu_pads.hpp.
#pragma once
#include "personalities/step/menu_pads.hpp"
#include "ui/app/routing.hpp"

namespace kern::ui {

struct MenuTab {
    const char* name;
    const char* pad;   // the panel's way to it, as printed on the tab
    Page page;         // the screen page it shows
    int menu_page;     // SurfaceView.menu_page while it is up
    int open_pad;      // the pad a touch presses (0-63), as the panel's press would
};

constexpr int kMenuTabs = 4;

// In the order of a MENU's use: what is open, what is next, what is set, where is X.
inline const MenuTab* menu_tabs() {
    namespace mp = kern::step::mpads;
    static const MenuTab kTabs[kMenuTabs] = {
        {"PROJECTS", "PAD 1", Page::Projects, mp::kPageProject, mp::pad_of_page(mp::kPageProject)},
        {"SET LIST", "PAD 5", Page::SetList, mp::kPageSetList, mp::pad_of_page(mp::kPageSetList)},
        {"SETTINGS", "PAD 3", Page::Settings, mp::kPageSettings, mp::pad_of_page(mp::kPageSettings)},
        {"FIND", "ROW 8", Page::Find, mp::kPageFind, mp::kFindCatPad0},
    };
    return kTabs;
}

// A page the tabs sit over.
inline bool is_menu_page(Page p) { return p == Page::Projects || p == Page::SetList || p == Page::Settings || p == Page::Find; }

// The tab a MENU page belongs to: the retired page 1 and AKAI MPC (page 3) show PROJECTS' list and
// light none (-1), as PROJECTS' pad is not the one that was pressed.
inline int menu_tab_of(const SurfaceView& sv) {
    if (sv.peek != Mode::Menu) return 0;   // PROJECTS pinned from the KERN mark: the project list
    for (int i = 0; i < kMenuTabs; ++i)
        if (menu_tabs()[i].menu_page == int(sv.menu_page)) return i;
    return -1;
}

}  // namespace kern::ui
