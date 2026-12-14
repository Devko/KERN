// KERN STEP: the Q-Link OLED pages. Every page draws its knobs with one card grammar, so the eye
// learns it once (08 §5, ADR-0010: the hardware is primary; the screen's Q-Link strip, ui/app/knobs.hpp,
// uses the same names):
//
//   rows  0-11  header   NAME in the large font (1 px between glyphs), left; TAG (page / held object) small, right.
//                        Held target or settings page (G1): the header band inverts.
//                        Touched (G9): a frame around the display, the tag inverts.
//   rows 13-21  value    the value in the large font, left; a chip right of it (LOCK, REC, MUTE ...)
//   rows 23-24  caret    the stored value, when what is heard differs (scene morph, lock)
//   rows 25-31  bar      continuous: a fill on a dotted rail (bipolar: from the centre notch), the
//                        position as a 2 px cap, scene A / B as small letters in the bar.
//                        A dithered (grey) fill: not heard (MUTE) or not set by the held scene.
//                        D4: the saved value (where SHIFT + touch returns it) as a hollow 5 x 7 box
//                        in the bar while the value differs; after a restore, SAVED in the chip.
//                        Discrete: the choices as a list (current inverted) when the names fit,
//                        else pips (current one tall and filled).
//   unused knob          a short dash in the middle, nothing else.
//   MENU                 the same rows: project name, tempo and tracks, the list cursor inverted.
//
// The StepMap's render_oleds / render_menu_oled (declared in step_map.hpp) are defined in
// oled_pages.cpp: they derive one OledCard per knob from the map's state and draw it here.
// Surface thread: no allocation, no I/O.
#pragma once
#include <cstdint>
#include "../../surface/oled.hpp"

namespace kern::step {

enum class OledBar : uint8_t {
    None,       // no bar (text only)
    Unipolar,   // fill from the left
    Bipolar,    // fill from the centre
    Choice,     // `choices` positions, `index` selected: list or pips
};

struct OledCard {
    const char* name = nullptr;       // nullptr or "" = unused knob
    const char* value = "";
    const char* tag = "";             // header right, small
    const char* chip = nullptr;       // value row right, inverted ("LOCK"); nullptr = none
    bool chip_outline = false;        // the chip drawn as an outline (a weaker mark: a lock plays now)
    OledBar bar = OledBar::Unipolar;
    float val = 0.f;                  // 0..1
    float base = -1.f;                // 0..1 stored value; < 0 = none. A caret when it differs from val.
    float saved = -1.f;               // 0..1 the project's saved value (D4); < 0 = none. A hollow box in
                                      // the bar when it differs from val.
    float scene[2] = {-1.f, -1.f};    // 0..1 scene A / B value; < 0 = the scene does not set it
    int scene_hot = -1;               // 0 / 1: that scene is held, its letter drawn bold
    float meter = -1.f;               // 0..1 level meter under the fill (MIXER); < 0 = none
    bool greyed = false;              // fill dithered: muted / not in the held scene
    int choices = 0, index = 0;       // OledBar::Choice
    const char* (*choice_name)(int) = nullptr;   // the list's names; nullptr = pips
    const char* foot = nullptr;       // small text in the bar band, for OledBar::None (MENU)
    bool held = false, touched = false;
    bool inverse = false;             // the whole display inverted (MENU: the list cursor)
};

// Draws one card (clears the display first).
void draw_card(Oled& o, const OledCard& c);

// Layout constants, shared with the tests.
namespace oled_layout {
constexpr int kX = 3;                       // left margin (the touched frame is at x 0)
constexpr int kRight = kOledW - 3;          // one past the last content column
constexpr int kHeaderH = 12;                // rows 0..11
constexpr int kNameY = 0, kValueY = 11;     // large-font cells (ink 2..10, 13..21)
constexpr int kTagY = 3;                    // small-font cell (ink 3..8)
constexpr int kChipY = 13, kChipH = 9;
constexpr int kCaretY = 23;
constexpr int kBarY = 25, kBarH = 7;        // rows 25..31
constexpr int kBarX = kX, kBarW = kRight - kX;
constexpr int kLargeGap = 1;                // extra column between large glyphs
}  // namespace oled_layout

}  // namespace kern::step
