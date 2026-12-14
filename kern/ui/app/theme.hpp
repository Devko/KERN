// KERN UI: the layout and motion names the pages use, as aliases into the live theme
// (ui/theme/tokens.def, README.md there). Logical pixels, 1280 x 800.
#pragma once
#include "ui/theme/theme.hpp"

namespace kern::ui::th {

constexpr float W = kPanelW, H = kPanelH;
inline const float& kHeaderH = T.header_h;
inline const float& kStripH = T.strip_h;
inline const float& kMainY = T.main_y;   // = kHeaderH
inline const float& kMainH = T.main_h;   // H - kHeaderH - kStripH
inline const float& kPad = T.pad;

// Type sizes (stage distance: nothing that must be read below 15 px).
inline const float& kTempo = T.fs_tempo;
inline const float& kTitle = T.fs_title;

// Motion.
inline const SpringSpec& kNav = T.sp_nav;      // page slide: critically damped, ~165 ms to 1 %
inline const SpringSpec& kLand = T.sp_land;    // things that land (queued pattern, touch rise)
inline const float& kMuteFade = T.mute_fade;   // s
inline const float& kTrigTau = T.trig_tau;     // s: trig flash, visibly gone after ~150 ms
inline const float& kToastS = T.toast_s;

}  // namespace kern::ui::th
