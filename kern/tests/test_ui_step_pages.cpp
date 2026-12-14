// SQ3 / SQ4 on the screen: STEP's pages of 32 (step_pages.hpp), the lane playhead's fraction at a
// track's speed (model.hpp step_fraction), pattern slots and banks, the taps that step SPEED, PLAY
// and CLICK OUT (touch.hpp switch_tap).
#include <cmath>
#include "tests/ui_check.hpp"
#include "ui/app/step_pages.hpp"
#include "ui/app/touch.hpp"
#include "ui/data/model.hpp"

using namespace kern;
using namespace kern::ui;

int main() {
    // Pages and the strip's marks.
    UCHECK(step_pages(16) == 1 && step_pages(32) == 1 && step_pages(33) == 2 && step_pages(64) == 2);
    UCHECK(bars_with_trigs(0, 64) == 0);
    UCHECK(bars_with_trigs(1ull << 0 | 1ull << 40, 64) == (1u | 1u << 2));
    UCHECK(bars_with_trigs(1ull << 40, 32) == 0);          // past the length: not shown
    UCHECK(bars_with_trigs(1ull << 20 | 1ull << 63, 21) == 2u);   // bar 2 holds step 21, the rest is past the end

    // Stopped: the surface's page; a short track has one page.
    {
        StepPager p;
        UCHECK(p.update(6, 64, -1, 1, false) == 1 && !p.pinned() && p.first_step() == 32);
        UCHECK(p.update(6, 64, -1, 0, false) == 0 && p.pinned());   // LAUNCH 1 moved the surface: shown
        StepPager q;
        UCHECK(q.update(6, 32, -1, 1, false) == 0);                  // one page only
    }
    // Playing: FOLLOW the playhead; a tap pins until the playhead changes page.
    {
        StepPager p;
        UCHECK(p.update(6, 64, 3, 0, false) == 0);
        UCHECK(p.update(6, 64, 33, 0, false) == 1 && !p.pinned());   // playhead on page 2: follows
        UCHECK(p.tap_bar(0, 64) && p.shown() == 0 && p.pinned());
        UCHECK(p.update(6, 64, 40, 0, false) == 0);                   // same playhead page: stays pinned
        UCHECK(p.update(6, 64, 0, 0, false) == 0 && !p.pinned());     // the playhead changed page: follow
        UCHECK(p.update(6, 64, 32, 0, false) == 1);
        UCHECK(!p.tap_bar(3, 32) && p.shown() == 1);                  // past a 32-step track's end
        // A held step keeps the page under the finger while the playhead moves on.
        UCHECK(p.tap_bar(1, 64) && p.shown() == 0);
        UCHECK(p.update(6, 64, 63, 0, true) == 0);
        UCHECK(p.update(6, 64, 2, 0, true) == 0);
        UCHECK(p.update(6, 64, 34, 0, false) == 1);                   // let go: follow again
        // Another track: follow its playhead; shorter than the page shown: its one page.
        UCHECK(p.update(2, 16, 5, 0, false) == 0 && !p.pinned());
        // A pattern switch unpins.
        UCHECK(p.update(2, 64, 5, 0, false) == 0);
        UCHECK(p.tap_bar(2, 64) && p.pinned());
        UCHECK(p.update(2, 64, 6, 0, false, 1) == 0 && !p.pinned());
        // LAUNCH 2 while playing on page 1: shown (pinned), until the playhead moves on.
        UCHECK(p.update(2, 64, 7, 1, false, 1) == 1 && p.pinned());
        UCHECK(p.update(2, 64, 40, 1, false, 1) == 1 && !p.pinned());
    }

    // The lane playhead's fraction through a step at each speed (the UI clock in sixteenths).
    UNEAR(step_fraction(kSpeedX1, kPlayFwd, 10.25), 0.25, 1e-9);
    UNEAR(step_fraction(kSpeedX2, kPlayFwd, 10.25), 0.5, 1e-9);   // two steps a sixteenth
    UNEAR(step_fraction(kSpeedX2, kPlayFwd, 10.75), 0.5, 1e-9);
    UNEAR(step_fraction(kSpeedHalf, kPlayFwd, 11.5), 0.75, 1e-9);  // a step of two sixteenths
    UNEAR(step_fraction(kSpeedHalf, kPlayFwd, 10.5), 0.25, 1e-9);
    UNEAR(step_fraction(kSpeedQuarter, kPlayFwd, 14.0), 0.5, 1e-9);
    UNEAR(step_fraction(kSpeedX1, kPlayRev, 10.25), 0.75, 1e-9);   // right to left
    UNEAR(step_fraction(kSpeedX1, kPlayPing, 10.25), 0.5, 1e-9);   // direction unknown: the middle
    UNEAR(step_fraction(kSpeedX1, kPlayRnd, 10.9), 0.5, 1e-9);

    // Pattern slots: 128 in 8 banks of 16, letters A..P.
    UCHECK(pattern_slot(130) == 2 && pattern_slot(-1) == 127);
    UCHECK(pattern_bank_of(15) == 0 && pattern_bank_of(16) == 1 && pattern_bank_of(127) == kPatternBanks - 1);
    UCHECK(pattern_letter(8) == 1 && pattern_letter(127) == 15);

    // The taps on a switch cell (strip, SOUND's track row): SPEED slow to fast and round, PLAY and
    // CLICK OUT round; nothing before the view has them.
    UCHECK(next_speed(kSpeedQuarter) == kSpeedHalf && next_speed(kSpeedHalf) == kSpeedX1);
    UCHECK(next_speed(kSpeedX1) == kSpeedX2 && next_speed(kSpeedX2) == kSpeedQuarter);
    {
        static Model m;
        m.ev.version = kViewVersion;
        m.ev.selected_track = 4;
        m.ev.track_speed[4] = kSpeedX2;
        m.ev.track_mode[4] = kPlayRnd;
        m.sv.knob_page = 3;   // NOTE's settings
        Command c;
        UCHECK(switch_tap(m, 5, c) && c.type == Cmd::SetTrackSpeed && c.track == 4 && c.a == kSpeedQuarter);
        UCHECK(switch_tap(m, 6, c) && c.type == Cmd::SetPlayMode && c.track == 4 && c.a == kPlayFwd);
        UCHECK(!switch_tap(m, 0, c));
        m.sv.knob_page = 5;   // the click page
        m.ev.click_out = kClickOutBoth;
        UCHECK(switch_tap(m, 6, c) && c.type == Cmd::ClickOut && c.a == kClickOutMain);
        m.ev.version = 23;
        UCHECK(!switch_tap(m, 6, c));
        m.sv.knob_page = 3;
        m.ev.version = 22;
        UCHECK(!switch_tap(m, 5, c));
    }
    return uitest_result("test_ui_step_pages");
}
