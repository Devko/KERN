// The set list's words on screen (ui/app/setlist_logic.hpp, LV23): NEXT's legend for a change the
// set queued, the header's "NEXT 4/12", the quiet "SET 3/12 · NEXT ..." line, the SET LIST page's
// row states; PERFORM's proj_next_text picks the set's legend up.
#include <cstring>
#include "tests/ui_check.hpp"
#include "ui/app/perform_logic.hpp"
#include "ui/app/setlist_logic.hpp"

using namespace kern;
using namespace kern::ui;

namespace {

EngineView& view() {
    static EngineView ev;
    std::memset(&ev, 0, sizeof ev);
    ev.version = kViewVersion;
    ev.queued_pattern = 255;
    ev.setlist_pos = ev.setlist_at = ev.setlist_next = ev.setlist_preload_entry = 255;
    return ev;
}

// A set of five: OPENER, Broken beat, GONE (missing), ACID TEST, CLOSER; the open project is entry
// 2 (Broken beat), NEXT skips GONE and opens ACID TEST.
EngineView& set_of_five() {
    EngineView& ev = view();
    const char* names[5] = {"OPENER", "Broken beat", "GONE", "ACID TEST", "CLOSER"};
    for (int i = 0; i < 5; ++i) std::strcpy(ev.setlist_name[i], names[i]);
    ev.setlist_count = 5;
    ev.setlist_missing = 1u << 2;
    ev.setlist_at = ev.setlist_pos = 1;
    ev.setlist_next = 3;
    std::strcpy(ev.project_name, "Broken beat");
    return ev;
}

}  // namespace

int main() {
    char s[128];
    // No set (or an engine before v26): nothing to say anywhere.
    {
        EngineView& ev = view();
        UCHECK(!set_on(ev));
        UCHECK(!set_tag(ev, s, sizeof s));
        UCHECK(!set_where_line(ev, s, sizeof s));
        UCHECK(!set_next_legend(ev, s, sizeof s));
        bool pend = true;
        UCHECK(!set_header_tag(ev, s, sizeof s, &pend) && !pend);
        ev.setlist_count = 3;
        ev.version = 25;
        UCHECK(!set_on(ev) && set_count(ev) == 0);
    }
    // Where the set is: on the open project's entry, after it, before the first song.
    {
        EngineView& ev = set_of_five();
        UCHECK(set_tag(ev, s, sizeof s) && !std::strcmp(s, "SET 2/5"));
        ev.setlist_pos = 255;   // another project opened from MENU: NEXT goes on after entry 2
        UCHECK(set_tag(ev, s, sizeof s) && !std::strcmp(s, "AFTER 2/5"));
        ev.setlist_at = 255;
        UCHECK(set_tag(ev, s, sizeof s) && !std::strcmp(s, "SET OF 5"));
    }
    // The quiet line while nothing waits, with the read-ahead of the next entry.
    {
        EngineView& ev = set_of_five();
        UCHECK(set_where_line(ev, s, sizeof s) && !std::strcmp(s, "SET 2/5 \xC2\xB7 NEXT SONG ACID TEST"));
        ev.setlist_preload_entry = 3;
        ev.setlist_preload = 1;
        UCHECK(set_where_line(ev, s, sizeof s) && !std::strcmp(s, "SET 2/5 \xC2\xB7 NEXT SONG ACID TEST \xC2\xB7 READING"));
        ev.setlist_preload = 2;
        UCHECK(set_where_line(ev, s, sizeof s) && !std::strcmp(s, "SET 2/5 \xC2\xB7 NEXT SONG ACID TEST \xC2\xB7 READY"));
        ev.setlist_preload = 3;
        UCHECK(set_where_line(ev, s, sizeof s) && !std::strcmp(s, "SET 2/5 \xC2\xB7 NEXT SONG ACID TEST \xC2\xB7 FAILED"));
        // A preload about another entry (the list changed) says nothing about this one.
        ev.setlist_preload_entry = 4;
        UCHECK(set_preload(ev) == SetPreload::None);
        // The last song: the end of the set.
        ev.setlist_at = ev.setlist_pos = 4;
        ev.setlist_next = 255;
        UCHECK(set_where_line(ev, s, sizeof s) && !std::strcmp(s, "SET 5/5 \xC2\xB7 END OF THE SET"));
        // While a change waits, NEXT says it: no quiet line.
        ev.proj_queued = 2;
        UCHECK(!set_where_line(ev, s, sizeof s));
    }
    // NEXT (SHIFT + MENU) queued ACID TEST for bar 44: NEXT's legend, the header, the row.
    {
        EngineView& ev = set_of_five();
        ev.proj_queued = 1;   // being read (the read-ahead was not ready)
        ev.proj_queued_setlist = 1;
        std::strcpy(ev.proj_queued_name, "ACID TEST");
        ev.proj_queued_bar = 43;
        ev.proj_queued_bpm = 132.f;
        UCHECK(set_change_waits(ev) && set_waiting(ev) == 3);
        UCHECK(set_next_legend(ev, s, sizeof s) && !std::strcmp(s, "NEXT SONG 4/5 \xC2\xB7 AT BAR 44 \xC2\xB7 READING"));
        ProjNext pn;
        UCHECK(proj_next_text(ev, pn) && !std::strcmp(pn.legend, "NEXT SONG 4/5 \xC2\xB7 AT BAR 44 \xC2\xB7 READING"));
        UCHECK(!std::strcmp(pn.name, "ACID TEST") && !std::strcmp(pn.sub, "132.0 BPM"));
        ev.proj_queued = 2;   // read: it lands at the line without a card read
        UCHECK(proj_next_text(ev, pn) && !std::strcmp(pn.legend, "NEXT SONG 4/5 \xC2\xB7 AT BAR 44 \xC2\xB7 READY"));
        bool pend = false;
        UCHECK(set_header_tag(ev, s, sizeof s, &pend) && pend && !std::strcmp(s, "NEXT 4/5"));
        UCHECK(set_row_flags(ev, 3) == (kSetNext | kSetWaiting));
        UCHECK(set_row_text(ev, 3, s, sizeof s) && !std::strcmp(s, "OPENS AT BAR 44 \xC2\xB7 READY"));
        ev.proj_queued = 3;   // fading in
        UCHECK(proj_next_text(ev, pn) && !std::strcmp(pn.legend, "NEXT SONG 4/5 \xC2\xB7 NOW"));
        // A set entry picked on the page (SetListGo): its own number, not NEXT's.
        ev.proj_queued = 2;
        std::strcpy(ev.proj_queued_name, "OPENER");
        UCHECK(set_waiting(ev) == 0);
        UCHECK(set_next_legend(ev, s, sizeof s) && !std::strcmp(s, "NEXT SONG 1/5 \xC2\xB7 AT BAR 44 \xC2\xB7 READY"));
        // The same change from MENU (not the set list): PERFORM keeps "NEXT PROJECT".
        ev.proj_queued_setlist = 0;
        UCHECK(!set_change_waits(ev) && set_waiting(ev) < 0);
        UCHECK(proj_next_text(ev, pn) && !std::strcmp(pn.legend, "NEXT PROJECT \xC2\xB7 AT BAR 44"));
        UCHECK(set_header_tag(ev, s, sizeof s, &pend) && !pend && !std::strcmp(s, "SET 2/5"));
        // UNDO's way back is never the set's.
        ev.proj_queued_setlist = 1;
        ev.proj_queued_back = 1;
        UCHECK(!set_change_waits(ev));
        UCHECK(proj_next_text(ev, pn) && !std::strcmp(pn.legend, "BACK TO \xC2\xB7 AT BAR 44"));
    }
    // The page's rows: open, played, missing, next with its read-ahead.
    {
        EngineView& ev = set_of_five();
        UCHECK(set_row_flags(ev, 0) == kSetPlayed);
        UCHECK(set_row_flags(ev, 1) == kSetOpen);
        UCHECK(set_row_flags(ev, 2) == kSetMissing);
        UCHECK(set_row_flags(ev, 3) == kSetNext);
        UCHECK(set_row_flags(ev, 4) == 0);
        UCHECK(set_row_flags(ev, 5) == 0);   // past the set
        UCHECK(!set_row_text(ev, 1, s, sizeof s));
        UCHECK(!std::strcmp(set_row_text(ev, 2, s, sizeof s), "NOT IN PROJECTS/ \xC2\xB7 NEXT SKIPS IT"));
        UCHECK(!std::strcmp(set_row_text(ev, 3, s, sizeof s), "NEXT"));
        ev.setlist_preload_entry = 3;
        ev.setlist_preload = 2;
        UCHECK(!std::strcmp(set_row_text(ev, 3, s, sizeof s), "NEXT \xC2\xB7 READY"));
        ev.setlist_preload = 3;
        UCHECK(!std::strcmp(set_row_text(ev, 3, s, sizeof s), "NEXT \xC2\xB7 READ AHEAD FAILED: NEXT READS IT FIRST"));
        // The card's list gives a set entry its colour and tempo.
        ev.proj_count = 2;
        std::strcpy(ev.proj[0].name, "CLOSER");
        std::strcpy(ev.proj[1].name, "ACID TEST");
        UCHECK(set_project(ev, 3) == 1 && set_project(ev, 4) == 0 && set_project(ev, 0) == -1);
        UCHECK(set_find(ev, "Broken beat") == 1 && set_find(ev, "NOPE") == -1);
    }
    // Names are printed in caps and never overrun.
    {
        char c[8];
        set_caps("broken beat", c, sizeof c);
        UCHECK(!std::strcmp(c, "BROKEN "));
        set_caps("", c, sizeof c);
        UCHECK(!std::strcmp(c, "UNTITLE"));
    }
    return uitest_result("test_ui_setlist");
}
