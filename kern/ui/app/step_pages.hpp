// KERN UI: which 32 steps STEP shows (SQ3: a track holds 64). Pure, so the rules have a host test
// (tests/test_ui_step_pages.cpp).
//
// A page is the hardware's: 32 steps, two bars of 16 on the grid's two rows (SurfaceView.step_page,
// LAUNCH 1 / 2 in STEP SEQ: 0 steps 1-32, 1 steps 33-64). The page strip over the grid shows the
// four bars; a tap on one shows its page. No command moves the surface's page from the screen
// (LAUNCH 1 / 2 page only in STEP SEQ and MATRIX, STEP is NOTE's page), so the choice is the
// screen's own:
//   - FOLLOW (the default): while playing, the page the selected track's playhead is on;
//   - a tap on the strip, or LAUNCH 1 / 2 moving the surface's page, shows that page (pinned)
//     until the playhead changes page, then FOLLOW again;
//   - a held step (pad or screen) keeps the page under the finger;
//   - another track, a pattern switch: FOLLOW (stopped: the surface's page);
//   - a track of 32 steps or fewer has one page.
#pragma once
#include <algorithm>
#include <cstdint>
#include "ipc/commands.hpp"

namespace kern::ui {

constexpr int kStepPageSteps = 32;                        // a page: the grid's two rows of 16
constexpr int kStepBars = kTrackSteps / 16;               // the strip's cells (bars of 16)

// Pages a track of `len` steps has (1 or 2).
constexpr int step_pages(int len) { return len > kStepPageSteps ? kTrackSteps / kStepPageSteps : 1; }
// Bars of 16 that hold a trig, bit b = bar b (the strip's marks).
constexpr uint32_t bars_with_trigs(uint64_t trigs, int len) {
    uint32_t out = 0;
    for (int b = 0; b < kStepBars; ++b) {
        if (b * 16 >= len) break;
        const int n = std::min(16, len - b * 16);
        const uint64_t mask = (n >= 16 ? 0xFFFFull : ((1ull << n) - 1ull)) << (b * 16);
        if (trigs & mask) out |= 1u << b;
    }
    return out;
}

class StepPager {
public:
    // The page on screen.
    int shown() const { return shown_; }
    int first_step() const { return shown_ * kStepPageSteps; }
    // Shown by a tap or the surface's page, until the playhead changes page.
    bool pinned() const { return pinned_; }
    // A tap on bar cell `bar` (0..3) of a track `len` long: its page. False when past the length.
    bool tap_bar(int bar, int len) {
        const int p = std::clamp(bar, 0, kStepBars - 1) * 16 / kStepPageSteps;
        if (bar * 16 >= len || p >= step_pages(len)) return false;
        shown_ = p;
        pinned_ = true;
        return true;
    }
    // Once a frame. playing_step: the selected track's step, -1 stopped; hw_page: SurfaceView.step_page;
    // held: a step of the selected track is held; pattern: the current pattern (a switch follows).
    int update(int track, int len, int playing_step, int hw_page, bool held, int pattern = 0) {
        const int n = step_pages(len);
        hw_page = std::clamp(hw_page, 0, kTrackSteps / kStepPageSteps - 1);
        const int pp = playing_step >= 0 && playing_step < len ? playing_step / kStepPageSteps : -1;
        if (track != track_ || pattern != pattern_) {
            const bool first = track_ < 0;
            track_ = track;
            pattern_ = pattern;
            pinned_ = false;
            play_ = pp;
            if (!held && (first || pp < 0)) shown_ = std::min(hw_page, n - 1);
        }
        if (hw_page != hw_) {
            const bool first = hw_ < 0;
            hw_ = hw_page;
            if (!first && !held && hw_page < n) { shown_ = hw_page; pinned_ = true; }
        }
        if (pp != play_) {
            play_ = pp;
            if (pp >= 0) pinned_ = false;
        }
        if (!held && !pinned_ && pp >= 0) shown_ = pp;
        if (shown_ >= n) { shown_ = n - 1; pinned_ = false; }
        return shown_;
    }

private:
    int shown_ = 0, track_ = -1, pattern_ = -1, hw_ = -1, play_ = -1;
    bool pinned_ = false;
};

}  // namespace kern::ui
