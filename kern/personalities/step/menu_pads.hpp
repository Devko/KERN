// KERN STEP: where MENU's pads are (menu.cpp, settings_page.cpp). One place for the layout, so the
// screen's pad map (ui/app/pad_map.cpp) names the pads the control map acts on and cannot drift
// from it.
//
//   row 1      pages: 1 PROJECT, (2 unused), 3 SETTINGS, 4 AKAI MPC, 5 SET LIST;
//              6 DEMO (a new project from the demo), 7 RECOVER (when an autosave is on offer), 8 NEW
//   rows 2-7   PROJECT (and AKAI MPC): projects 1-48; SET LIST: the set's entries 1-48;
//              SETTINGS: row 2 the sections; PADS (WM9): rows 3-8 test pads (PAD TEST);
//              FIND: rows 2-3 the category's functions
//   row 8      FIND (WM6, find.hpp): the eight categories (not on SETTINGS: PADS' test pads)
#pragma once

namespace kern::step::mpads {

// SurfaceView.menu_page values: the page a row 1 pad opens (pads 1, 3, 4 open page 0, 2, 3, pad 5 page 4). Page 1 was
// PERSONALITY, dropped 2026-12-14 (ADR-0008): its number stays so that the others keep theirs, its pad does nothing.
enum Page : int { kPageProject = 0, kPageRetired = 1, kPageSettings = 2, kPageMpc = 3, kPageSetList = 4,
                  kPageFind = 5 };
constexpr int kPages = 6;

constexpr int kPadMpc = 3;           // row 1 pad 4: the page, then a second press confirms
constexpr int kPadSetList = 4, kPadDemo = 5, kPadRecover = 6, kPadNew = 7;
constexpr int kListPad0 = 8;         // rows 2-7: projects or set entries
constexpr int kListPads = 48;
constexpr int kSectionPad0 = 8;      // SETTINGS: row 2, a section a pad
constexpr int kFindItemPad0 = 8;     // FIND: rows 2-3, a function a pad (find::kMaxItems)
constexpr int kFindCatPad0 = 56;     // row 8: FIND's categories (find::kCats)
constexpr int kTestPad0 = 16;        // SETTINGS' PADS: rows 3-8 are PAD TEST's pads

// The page a row 1 pad opens, -1 for the action pads (DEMO, RECOVER, NEW) and every other pad.
constexpr int page_of_pad(int pad) { return pad >= 0 && pad < 4 && pad != 1 ? pad : pad == kPadSetList ? int(kPageSetList) : -1; }
constexpr int pad_of_page(int page) { return page >= 0 && page < 4 && page != 1 ? page : page == kPageSetList ? kPadSetList : -1; }
static_assert(page_of_pad(pad_of_page(kPageSetList)) == kPageSetList, "SET LIST: pad and page agree");

}  // namespace kern::step::mpads
