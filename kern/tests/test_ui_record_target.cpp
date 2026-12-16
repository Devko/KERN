// A3: the active recording header names the effective destination, including when
// another track is selected, and retains it during count-in and erase.
#include <cstring>
#include "tests/ui_check.hpp"
#include "ui/app/draw.hpp"

using namespace kern;
using namespace kern::ui;

int main() {
    Model m;
    m.ev.version = kViewVersion;
    m.ev.track_count = 8;
    m.ev.selected_track = 0;
    m.ev.rec_track = 1;
    m.ev.recording = 1;
    m.ev.rec_mode = 1;
    m.ev.rec_replace_left = 16;
    std::snprintf(m.ev.tracks[0].name, kNameLen, "KICK");
    std::snprintf(m.ev.tracks[1].name, kNameLen, "CLAP");
    RecBadgeText text;
    UCHECK(rec_badge_text(m, text));
    UCHECK(std::strstr(text.sub, "02 CLAP") != nullptr);
    UCHECK(std::strstr(text.sub, "KICK") == nullptr);
    m.ev.count_in_left = 4;
    UCHECK(rec_badge_text(m, text) && std::strstr(text.sub, "02 CLAP"));
    m.ev.count_in_left = 0;
    m.ev.rec_erase_count = 1;
    m.ev.rec_erase_notes[0] = 60;
    UCHECK(rec_badge_text(m, text) && std::strstr(text.sub, "02 CLAP"));
    return uitest_result("test_ui_record_target");
}
