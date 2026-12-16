// The preset browser sheet's logic (ui/app/preset_sheet.hpp): the list under a category filter and
// the filter following the jog, scrolling (clamp, the row under a finger, reveal), the category
// grid, which actions run when (KEEP / CANCEL / SAVE / RENAME / DELETE), DELETE's two taps, the
// counter, names (taken, valid, the next free one, the PresetName chunks).
#include <cstring>
#include "tests/ui_check.hpp"
#include "ui/app/preset_sheet.hpp"
#include "ui/theme/theme.hpp"

using namespace kern;
using namespace kern::ui;
using psheet::Act;

namespace {

void entry(EngineView& ev, int i, const char* name, int cat, bool user = false) {
    std::snprintf(ev.preset[i].name, sizeof ev.preset[i].name, "%s", name);
    ev.preset[i].category = uint8_t(cat);
    ev.preset[i].flags = user ? kPresetEntryUser : 0;
}

// Six factory presets in BASS / PAD / LEAD, then two user presets; the track on WARM PAD, browsing.
EngineView& view() {
    static EngineView ev;
    std::memset(&ev, 0, sizeof ev);
    ev.version = kViewVersion;
    ev.preset_machine = 6;
    ev.preset_track = 7;
    ev.preset_browsing = 1;
    ev.preset_gen = 41;
    std::snprintf(ev.preset_cat[0], kPresetCatLen, "BASS");
    std::snprintf(ev.preset_cat[1], kPresetCatLen, "PAD");
    std::snprintf(ev.preset_cat[2], kPresetCatLen, "LEAD");
    ev.preset_ncat = 3;
    entry(ev, 0, "SUB BASS", 0);
    entry(ev, 1, "ACID BASS", 0);
    entry(ev, 2, "WARM PAD", 1);
    entry(ev, 3, "GLASS PAD", 1);
    entry(ev, 4, "SAW LEAD", 2);
    entry(ev, 5, "ACID BASS 2", 0);
    entry(ev, 6, "GLASS PAD 2", 1, true);
    entry(ev, 7, "DUB CHORD", 1, true);
    ev.preset_count = 8;
    ev.preset_factory = 6;
    ev.preset_current = 2;
    std::snprintf(ev.preset_name, sizeof ev.preset_name, "WARM PAD");
    return ev;
}

}  // namespace

int main() {
    {
        EngineView e = view();
        e.preset_cursor = 3;
        UCHECK(!std::strcmp(psheet::row_role(e, 2), "ACTIVE"));
        UCHECK(!std::strcmp(psheet::row_role(e, 3), "CANDIDATE"));
        UCHECK(!std::strcmp(psheet::row_role(e, 1), ""));
        UCHECK(!std::strcmp(psheet::row_role(e, -1), ""));
    }
    // The list and the filter.
    {
        EngineView& ev = view();
        UCHECK(psheet::ready(ev) && psheet::open(ev) && !psheet::reading(ev));
        UCHECK(psheet::count(ev) == 8 && psheet::current(ev) == 2);
        UCHECK(!psheet::is_user(ev, 5) && psheet::is_user(ev, 6) && psheet::is_user(ev, 7));
        UCHECK(!psheet::is_user(ev, 8) && !psheet::is_user(ev, -1));
        UCHECK(psheet::category_size(ev, psheet::kAll) == 8);
        UCHECK(psheet::category_size(ev, 0) == 3 && psheet::category_size(ev, 1) == 4 && psheet::category_size(ev, 2) == 1);
        int16_t rows[kPresetListMax];
        UCHECK(psheet::filter_rows(ev, psheet::kAll, rows, kPresetListMax) == 8);
        const int n = psheet::filter_rows(ev, 1, rows, kPresetListMax);
        UCHECK(n == 4 && rows[0] == 2 && rows[1] == 3 && rows[2] == 6 && rows[3] == 7);   // list order
        UCHECK(psheet::row_of(rows, n, 6) == 2 && psheet::row_of(rows, n, 0) == -1);
        UCHECK(psheet::filter_rows(ev, 1, rows, 2) == 2);   // never past the room given
        // The jog moves the preset: ALL stays ALL; a category that hides it gives way to the preset's.
        UCHECK(psheet::follow_filter(ev, psheet::kAll, 4) == psheet::kAll);
        UCHECK(psheet::follow_filter(ev, 1, 3) == 1);
        UCHECK(psheet::follow_filter(ev, 1, 4) == 2);
        UCHECK(psheet::follow_filter(ev, 1, -1) == 1);   // no preset: the filter stays
        // The counter.
        char c[24];
        psheet::counter(ev, c, sizeof c);
        UCHECK(!std::strcmp(c, "3 / 8"));
        ev.preset_current = -1;
        psheet::counter(ev, c, sizeof c);
        UCHECK(!std::strcmp(c, "\xE2\x80\x93 / 8") && psheet::current(ev) == -1);
        ev.preset_current = 99;   // past the list: none
        UCHECK(psheet::current(ev) == -1);
    }
    // Reading the card: no list, the counter blank, nothing but KEEP / CANCEL.
    {
        EngineView& ev = view();
        ev.preset_machine = 255;
        UCHECK(psheet::reading(ev) && !psheet::ready(ev) && psheet::count(ev) == 0 && psheet::current(ev) == -1);
        char c[24] = "x";
        psheet::counter(ev, c, sizeof c);
        UCHECK(c[0] == 0);
        UCHECK(psheet::enabled(ev, Act::Keep) && psheet::enabled(ev, Act::Cancel));
        UCHECK(!psheet::enabled(ev, Act::Save) && !psheet::enabled(ev, Act::Rename) && !psheet::enabled(ev, Act::Delete));
        UCHECK(!std::strcmp(psheet::why_not(ev, Act::Save), "READING THE CARD"));
        UCHECK(psheet::ncat(ev) == 0);
    }
    // An older engine (no preset fields): nothing is open.
    {
        EngineView& ev = view();
        ev.version = 17;
        UCHECK(!psheet::open(ev) && !psheet::ready(ev) && !psheet::enabled(ev, Act::Keep));
    }
    // Actions: a factory preset can be saved from, not renamed or deleted; a user preset can.
    {
        EngineView& ev = view();
        UCHECK(psheet::enabled(ev, Act::Save) && !psheet::enabled(ev, Act::Rename) && !psheet::enabled(ev, Act::Delete));
        UCHECK(!std::strcmp(psheet::why_not(ev, Act::Delete), "FACTORY PRESETS STAY"));
        UCHECK(psheet::why_not(ev, Act::Save) == nullptr);
        ev.preset_current = 6;
        UCHECK(psheet::enabled(ev, Act::Rename) && psheet::enabled(ev, Act::Delete));
        ev.preset_busy = 1;   // a write on the card: nothing else goes to it
        UCHECK(!psheet::enabled(ev, Act::Save) && !psheet::enabled(ev, Act::Delete) && psheet::enabled(ev, Act::Keep));
        UCHECK(!std::strcmp(psheet::why_not(ev, Act::Rename), "THE CARD IS BUSY"));
        ev.preset_busy = 0;
        ev.preset_current = -1;
        UCHECK(!std::strcmp(psheet::why_not(ev, Act::Rename), "NO PRESET LOADED"));
        ev.preset_browsing = 0;   // closed: nothing
        UCHECK(!psheet::enabled(ev, Act::Keep) && !psheet::enabled(ev, Act::Save));
        // A user flag on an entry below preset_factory counts too.
        EngineView& e2 = view();
        e2.preset[3].flags = kPresetEntryUser;
        e2.preset_current = 3;
        UCHECK(psheet::enabled(e2, Act::Delete));
    }
    // DELETE: two taps within the window on the same preset of the same list.
    {
        EngineView& ev = view();
        psheet::DeleteArm d;
        UCHECK(!d.tap(ev, 10.0) && d.index == -1);   // a factory preset: nothing to arm
        ev.preset_current = 6;
        UCHECK(!d.tap(ev, 10.0) && d.armed(ev, 10.5));
        UNEAR(d.left(10.0 + kDelArmS / 2), 0.5, 1e-6);
        UCHECK(d.tap(ev, 11.0) && !d.armed(ev, 11.0));   // the second: delete; the arm is spent
        UCHECK(!d.tap(ev, 20.0));                          // armed again ...
        UCHECK(!d.armed(ev, 20.0 + kDelArmS + 0.01));      // ... and it runs out
        UCHECK(!d.tap(ev, 20.0 + kDelArmS + 0.01));        // a late tap arms anew, deletes nothing
        UCHECK(d.armed(ev, 24.0));
        ev.preset_current = 7;                             // another preset loaded: disarmed
        UCHECK(!d.armed(ev, 24.1));
        ev.preset_current = 6;
        ++ev.preset_gen;                                   // a new list: disarmed
        UCHECK(!d.armed(ev, 24.1) && !d.tap(ev, 24.2));
        UCHECK(d.armed(ev, 24.3));
        d.clear();
        UCHECK(!d.armed(ev, 24.3));
    }
    // Scrolling: 8 rows of 56 in 200 px.
    {
        const float rh = 56, vh = 200;
        UNEAR(psheet::max_scroll(8, rh, vh), 248, 1e-4);
        UNEAR(psheet::max_scroll(3, rh, vh), 0, 1e-4);
        UNEAR(psheet::clamp_scroll(-30, 8, rh, vh), 0, 1e-4);
        UNEAR(psheet::clamp_scroll(400, 8, rh, vh), 248, 1e-4);
        UCHECK(psheet::row_at(10, 0, rh, 8) == 0);
        UCHECK(psheet::row_at(60, 0, rh, 8) == 1);
        UCHECK(psheet::row_at(10, 100, rh, 8) == 1);     // 110 px into the list
        UCHECK(psheet::row_at(190, 248, rh, 8) == 7);
        UCHECK(psheet::row_at(-1, 0, rh, 8) == -1 && psheet::row_at(10, 0, rh, 0) == -1);
        UCHECK(psheet::row_at(199, 0, rh, 3) == -1);     // under the last row
        // Reveal: a visible row stays put; one below lands whole, with a whole row at the top.
        UNEAR(psheet::reveal(0, 1, 8, rh, vh, 0), 0, 1e-4);
        const float s = psheet::reveal(0, 5, 8, rh, vh, 0);
        UCHECK(s >= 6 * rh - vh && s <= 5 * rh && std::fmod(s, rh) < 1e-3f);
        // One above: it shows with the row above it whole (margin), aligned.
        const float u = psheet::reveal(248, 2, 8, rh, vh, rh * .5f);
        UNEAR(u, 56, 1e-4);
        UCHECK(psheet::reveal(248, -1, 8, rh, vh, 0) == 248);   // nothing to show: clamped only
        UNEAR(psheet::reveal(0, 7, 8, rh, vh, rh * .5f), 248, 1e-4);   // the end clamps
    }
    // The category grid: ALL and 14 categories in two columns, cells at most 64 tall; touch-sized.
    {
        const psheet::CatGrid g = psheet::cat_grid(14, 496, 64);
        UCHECK(g.cells == 15 && g.rows == 8);
        UNEAR(g.cell_h, 62, 1e-4);
        UCHECK(g.cell_h >= T.touch_min);
        const psheet::CatGrid h = psheet::cat_grid(3, 496, 64);
        UCHECK(h.cells == 4 && h.rows == 2 && h.cell_h == 64);
        const psheet::CatGrid most = psheet::cat_grid(kPresetCategoriesMax, 496, 64);   // 17 cells, 9 rows
        UCHECK(most.rows == 9 && most.cell_h >= T.touch_min);
        UCHECK(psheet::cell_filter(0) == psheet::kAll && psheet::cell_filter(3) == 2 && psheet::filter_cell(2) == 3);
        UCHECK(T.psh_row_h >= T.touch_min && T.psh_act_h >= T.touch_min && T.snd_preset_h >= T.touch_min);
    }
    // Names.
    {
        EngineView& ev = view();
        UCHECK(psheet::name_taken(ev, "warm pad") && psheet::name_taken(ev, "DUB CHORD") && !psheet::name_taken(ev, "WARM PAD 2"));
        UCHECK(psheet::name_ok("WARM PAD 2") && psheet::name_ok("A") && psheet::name_ok("12345678901234567"));
        UCHECK(!psheet::name_ok("") && !psheet::name_ok(" PAD") && !psheet::name_ok("PAD ") && !psheet::name_ok(".PAD"));
        UCHECK(!psheet::name_ok("123456789012345678") && !psheet::name_ok("PAD/2") && !psheet::name_ok("PAD*"));
        char n[kPresetNameLen + 1];
        psheet::next_free_name(ev, "WARM PAD", n, sizeof n);
        UCHECK(!std::strcmp(n, "WARM PAD 2"));
        psheet::next_free_name(ev, "GLASS PAD", n, sizeof n);   // GLASS PAD 2 is taken
        UCHECK(!std::strcmp(n, "GLASS PAD 3"));
        psheet::next_free_name(ev, "ACID BASS 2", n, sizeof n);   // counts on from the number
        UCHECK(!std::strcmp(n, "ACID BASS 3"));
        psheet::next_free_name(ev, "", n, sizeof n);
        UCHECK(!std::strcmp(n, "USER 1"));
        psheet::next_free_name(ev, "STACCATO STRINGS", n, sizeof n);   // 16 + " 2" is too long: cut
        UCHECK(!std::strcmp(n, "STACCATO STRING 2") && psheet::name_ok(n));
        // PresetName chunks: 8 bytes each, b then f, chunk 0 first.
        Command c[3];
        psheet::name_chunks("WARM PAD 2", c);
        char back[25] = {};
        for (int k = 0; k < 3; ++k) {
            UCHECK(c[k].type == Cmd::PresetName && c[k].a == k);
            std::memcpy(back + 8 * k, &c[k].b, 4);
            std::memcpy(back + 8 * k + 4, &c[k].f, 4);
        }
        UCHECK(!std::strcmp(back, "WARM PAD 2"));
        psheet::name_chunks("12345678901234567890", c);   // never more than 17 characters
        std::memset(back, 0, sizeof back);
        for (int k = 0; k < 3; ++k) { std::memcpy(back + 8 * k, &c[k].b, 4); std::memcpy(back + 8 * k + 4, &c[k].f, 4); }
        UCHECK(!std::strcmp(back, "12345678901234567"));
    }
    // LV27 (kViewVersion 22): the jog's cursor while the track is heard. On the loaded preset, or
    // from an older publisher, nothing waits; on another, that one waits for the push.
    {
        EngineView& ev = view();
        ev.preset_cursor = 2;
        ev.preset_quiet = 1;
        UCHECK(psheet::cursor(ev) == 2 && psheet::pending(ev) < 0 && psheet::quiet(ev));
        ev.preset_cursor = 4;
        UCHECK(psheet::cursor(ev) == 4 && psheet::pending(ev) == 4 && psheet::current(ev) == 2);
        UCHECK(psheet::follow_filter(ev, 1, psheet::cursor(ev)) == 2);   // the filter follows the cursor
        ev.preset_cursor = 99;                                         // off the list: the loaded one
        UCHECK(psheet::cursor(ev) == 2 && psheet::pending(ev) < 0);
        ev.preset_cursor = -1;
        UCHECK(psheet::cursor(ev) == 2 && psheet::pending(ev) < 0);
        ev.preset_cursor = 4;
        ev.version = 21;                                               // before LV27: no cursor, no quiet
        UCHECK(psheet::cursor(ev) == 2 && psheet::pending(ev) < 0 && !psheet::quiet(ev));
        ev.version = kViewVersion;
        ev.preset_browsing = 0;                                        // closed: not quiet
        UCHECK(!psheet::quiet(ev));
        ev.preset_browsing = 1;
        ev.preset_quiet = 0;                                           // stopped or muted: the jog loads
        UCHECK(!psheet::quiet(ev));
        ev.preset_current = -1;                                        // nothing loaded, the cursor on 4
        UCHECK(psheet::pending(ev) == 4);
    }
    {
        EngineView& ev = view();
        ev.preset_browsing = 1;
        ev.preset_match_available = 1;
        ev.preset_match_db = -6.5f;
        char text[64];
        psheet::match_text(ev, text, sizeof text);
        UCHECK(std::strstr(text, "-6.5"));
        UCHECK(psheet::match_keep_enabled(ev));
        ev.preset_match_pending = 1;
        std::snprintf(ev.preset_candidate, sizeof ev.preset_candidate, "HEAVY");
        psheet::match_text(ev, text, sizeof text);
        UCHECK(std::strstr(text, "MEASURING HEAVY"));
        UCHECK(!psheet::match_keep_enabled(ev));
        ev.preset_match_pending = 0;
        ev.preset_match_raw = 1;
        psheet::match_text(ev, text, sizeof text);
        UCHECK(std::strstr(text, "ORIGINAL GAIN"));
        ev.preset_match_raw = ev.preset_match_available = 0;
        ev.preset_match_unmeasured = 1;
        psheet::match_text(ev, text, sizeof text);
        UCHECK(std::strstr(text, "UNAVAILABLE"));
    }
    return uitest_result("test_ui_presets_sheet");
}
