// A3: the active recording header names the effective destination, including when
// another track is selected, and retains it during count-in and erase.
#include <cstring>
#include "tests/ui_check.hpp"
#include "ui/app/draw.hpp"
#include "ui/app/knobs.hpp"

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
    UCHECK(std::strcmp(text.what, "REPLACE") == 0 && std::strcmp(text.num, "16") == 0);
    UCHECK(std::strstr(text.sub, "02 CLAP") != nullptr);
    UCHECK(std::strstr(text.sub, "KICK") == nullptr);
    m.ev.count_in_left = 4;
    UCHECK(rec_badge_text(m, text) && std::strstr(text.sub, "02 CLAP"));
    UCHECK(std::strcmp(text.what, "COUNT-IN") == 0);
    m.ev.count_in_left = 0;
    m.ev.rec_mode = 2;
    UCHECK(rec_badge_text(m, text) && std::strcmp(text.what, "OVERDUB") == 0);
    m.sv.knob_page = 8;
    m.sv.rec_overdub = 0;
    const auto q3 = knob_info(m, 2, -1);
    UCHECK(!std::strcmp(q3.name, "NEXT REC") && !std::strcmp(q3.text, "REPLACE"));
    UCHECK(rec_badge_text(m, text) && !std::strcmp(text.what, "OVERDUB"));
    m.ev.rec_erase_count = 1;
    m.ev.rec_erase_notes[0] = 60;
    m.ev.rec_erase_tracks = 1;
    UCHECK(rec_badge_text(m, text) && std::strcmp(text.what, "ERASE") == 0);
    UCHECK(text.erased && std::strstr(text.sub, "01 KICK") && !std::strstr(text.sub, "CLAP"));
    m.ev.rec_erase_count = 8;
    for (int i = 0; i < 8; ++i) m.ev.rec_erase_notes[i] = uint8_t(60 + i);
    UCHECK(rec_badge_text(m, text) && std::strstr(text.sub, "8 NOTES") && std::strstr(text.sub, "01 KICK"));
    UCHECK(record_lane(m.ev) == 0);
    m.ev.rec_erase_tracks = 3;
    UCHECK(rec_badge_text(m, text) && std::strcmp(text.sub, "TRACKS 01 02") == 0);
    UCHECK(record_lane(m.ev) == -1);   // never draw one lane as all erased tracks
    m.ev.rec_erase_count = 0;
    UCHECK(record_lane(m.ev) == 1);    // pinned destination still takes precedence
    return uitest_result("test_ui_record_target");
}
