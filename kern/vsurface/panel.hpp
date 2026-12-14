// kern-vsurface: the Force panel's layout (design units, 1500 x 1000 canvas) and its controls.
// Positions follow the Force's arrangement loosely: Q-Links with OLEDs across the top, the 8x8 pads
// with the launch column on their right and the two track rows below, edit and transport buttons on
// the left, mode buttons, arrows, jog and crossfader on the right. The button set is the one M1 found
// [V:S18]: no XYFX, METRONOME or OVERDUB; LAUNCH, ASSIGN A / B and - / + added [A62, A11]. Each
// button carries its printed SHIFT label where the Force guide gives one (08 §4; [A61, A63]).
//
// Owner: surface agent.
#pragma once
#include <cstdint>
#include <vector>
#include "../ipc/controls.hpp"

namespace kern::vs {

constexpr float kCanvasW = 1500.f, kCanvasH = 1000.f;
// With --screen the touchscreen takes this much room left of the panel (main.cpp kScr*).
constexpr float kScreenAreaW = 1060.f;

enum class Shape : uint8_t { Pad, Button, Knob, Jog, JogPush, Fader };
enum class Accent : uint8_t { White, Red, Green, Amber };

struct Element {
    Control control;
    Shape shape;
    float x, y, w, h;
    const char* label;
    const char* key;      // keyboard shortcut shown on the panel, or ""
    Accent accent;
    const char* shift = "";   // the printed SHIFT label (08 §4), drawn under the button
};

// OLED n's screen rectangle (pixel size kOledPx).
constexpr float kOledPx = 1.35f;
inline float oled_x(int k) { return 34.f + float(k) * 182.f; }
constexpr float kOledY = 58.f;

std::vector<Element> build_layout();

struct Shortcut { const char* key; const char* what; };
// The keyboard legend; with pad keys on, the letter rows play pads instead.
const std::vector<Shortcut>& shortcuts(bool pad_keys);

}  // namespace kern::vs
