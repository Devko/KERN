// KERN STEP: every control-map choice that rests on an open assumption, in one table, so the photo
// of the owner's panel (M1) or A11's short session can flip it in one place (08 §4, ADR-0010 rule 2).
// bindings.cpp, step_map.cpp and feedback.cpp read these constants; nothing else hard-codes them.
//
// Owner: surface agent (CONTROL-MAP pass, 2026-12-12).
#pragma once
#include <cstdint>
#include "../../ipc/controls.hpp"

namespace kern::step::open {

// [A63] Which row carries the printed launch-quantize values as SHIFT labels. The Force guide prints
// them under the track select buttons [V:S14 p.9]; M1 measured the row directly below the pads
// (0x60-0x67, Control::TrackSel1..) and the next row (0x29-0x30, Control::TrackAssign1..) [V:S18], and
// force_map assumes the first is track select. true: SHIFT + track select row = launch quantize.
// false: SHIFT + assign row = launch quantize (the photo shows the labels on the other row).
constexpr bool kLaunchQuantizeOnSelectRow = true;
// [A63] The value each of the 8 buttons sets, left to right (index into kLaunchQuantizeSteps:
// 0 none, 1 8 bars, 2 4 bars, 3 2 bars, 4 1 bar, 5 1/4, 6 1/8, 7 1/16). Assumed in the guide's order.
constexpr uint8_t kLaunchQuantizeOrder[8] = {0, 1, 2, 3, 4, 5, 6, 7};
// [A63] The other row's SHIFT labels (Oct- / Oct+, default clip length): left unbound until the photo
// says which button carries which. false keeps SHIFT + that row free (no binding).
constexpr bool kBindOtherRowShift = false;

// [A61] XYFX has no button [V:S18]; the guide opens it with SHIFT + NAVIGATE [V:S14 p.9, p.111]. The
// binding stays even if the panel prints nothing there (08 §4), so this only documents the choice.
constexpr Control kXyFxButton = Control::Navigate;   // with SHIFT

// [A62, A11] The pad-mode button S10 names LAUNCH (0x74): the pattern-launch grid, i.e. what CLIP
// does, until the v3.9 guide says how LAUNCH and CLIP split.
constexpr bool kLaunchIsClip = true;
// [A62] ASSIGN A / B (0x7B / 0x7C, S10 names). The Force: held + track button = that crossfader side,
// SHIFT clears [V:S14 p.9, p.16]. KERN STEP's crossfader morphs scene A -> B, so a "side" is a scene:
// ASSIGN A / B act as the scene buttons (LAUNCH 4 / 5): tap snaps the fader, hold + Q-Link edits,
// EDIT + captures, DELETE + clears. Per-track sides (a DJ-style fade) are not built.
constexpr bool kAssignAreScenes = true;
// [A62] - / + (0x37 / 0x36: M1 measured both with the owner naming each [V:S18]): the selected
// track's previous / next preset (docs/concept/13 §5). false unbinds them if the photo says otherwise.
constexpr bool kBindMinusPlus = true;

// NAVIGATE's chain on / off lost SHIFT + NAVIGATE to XYFX (item 5): it is LAUNCH 1 (launch column, top)
// while in NAVIGATE, whose LED shows the chain playing. Not an assumption about the panel, a KERN choice.
constexpr int kChainToggleLaunch = 0;

}  // namespace kern::step::open
