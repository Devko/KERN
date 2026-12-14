# 36: Crossfader between tracks and the cue mix

Read after [08](08-interaction-model.md) and [11 §2.7](11-live-set-flow.md#27-scenes-and-the-crossfader). Two live
features from the [Force gap list](../reviews/2026-12-14-force-gap-list.md): the crossfader that fades tracks put on
a side (BACKLOG **LV38**, with the fader curve of UI9) and the cue mix on its own output pair with solo-as-cue
(**AU9**, **LV22**). Both are KERN's own code. Paths without a folder are relative to `kern/`. Doc 37 and A107-A108
are this work's numbers.

## 1. The crossfader between tracks

**Model.** Every track has a side: THRU (default), A or B (`Project::xf_side`, `core/crossfade.hpp`). The fader is
the one KERN already has: `Engine::xfade_`, 0 at the A end and 1 at the B end, moved by the panel's fader (with its
pickup, D3 / A71), by a scene snap at the launch line (ASSIGN A / B tapped, LAUNCH 4 / 5) and by a section's MORPH.
A track on side A plays at the curve's gain of 1 - x, a track on side B at the gain of x, a THRU track always at 1.
Nothing about the scene morph changes: with a track on a side the fader does both, and with no scene stored it moves
the tracks alone. A project with every track THRU plays bit for bit as before (`test_engine_crossfade`).

Not a mode switch: a mode would have needed the 15 call sites of `scene_morph` to read another value, and the fader's
pickup, snap and ramps again for a second value. Both together is also a musical use (drums on A, pads on B, a filter
scene morphing as they trade places). A performer who wants the tracks alone keeps the scenes empty.

**The gain is the track's whole way in**, its dry sound and its three sends, after its chain, ramped over the block
(`Mixer::set_track_gain`, `machines/buses.hpp`). So a send's tail rings on after the track is faded out, as on a DJ
mixer: the delay and reverb returns are not on the fader. A drum track on the drum bus fades at the bus's input.

**Curve.** The rig's setting XF CURVE (SETTINGS > AUDIO Q4, `session.cfg` `xf_curve=`), KERN's definitions of the
Force's three names [V:S14 p.211], [A107]. With u a side's opening (1 at its own end, 0 at the far end):

| Curve | Gain | Middle (two unrelated sounds) |
|---|---|---|
| LINEAR (default) | u | each at 0.5: a dip of 3 dB in power |
| EXPO | u x u | each at 0.25: a deep cut |
| LOG | sqrt(u) | each at 0.71: constant power, both loud over most of the throw |

**Saved** in the project as chunk `XFAD` (a byte a track up to the last track on a side), written only when a track
is on a side; older readers skip it. Not undoable (as mute and solo), an edit that marks the project dirty.

## 2. The cue mix

**What the cue pair carries.** A track on the cue is also summed, after its chain and before the crossfader's gain,
into the mixer's cue bus (`Mixer::set_cue_tracks`, `cue_left` / `cue_right`). While any track is cued the cue pair
carries that bus (plus the click when CLICK OUT is 3/4 or BOTH) in place of the main mix; with no track cued it
carries the main mix as before (and the click on 3/4, LV26). The cue is the track's dry sound, not its sends. The
main mix is unchanged by cuing an audible track (`test_engine_crossfade`).

**A muted track stays audible on the cue** (the point of pre-listening): its chain keeps running at its level, its
trigs still play, and the mixer takes it off the main mix by a gain of 0 and off the kit's duck (a cued, muted kick
does not duck the main mix). Mute and solo are untouched.

**The jacks (Q11).** Which of the four outputs is which jack is still unmeasured [A68], so the pair is a setting:
CUE OUT (SETTINGS > AUDIO Q5, `cue_out=`) 3/4 (default, as CLICK OUT) or 1/2. The pair that is not the cue pair keeps
the main mix. CLICK OUT 3/4 follows the setting. Verify with `kern-tone ident` and the headphone knob (A68, A108).

**Devices without four outputs** (the desktop simulator) have no cue pair: a cue is refused with a toast and the click
plays as MAIN (as CLICK OUT).

**Level.** The cue is not through the master chain (no master level, kill EQ or limiter): the sum of the cued tracks
is clamped at full scale in `engine/main.cpp`. One or two tracks sit well under; many loud tracks can clip [A108].

## 3. Controls (STEP personality)

| Gesture | What it does |
|---|---|
| Hold ASSIGN A or B (or LAUNCH 4 / 5) + a track button | The track on that side; again on the same side: off (THRU). The track row lights the sides while the button is held: that side bright, the other side dim, THRU nearly off |
| Tap ASSIGN A / B (LAUNCH 4 / 5) | As before: scene A / B at the launch line (SHIFT: now); with tracks on sides the fader snaps to that end, so it cuts to side A / B |
| SHIFT + SOLO | SOLO sets a track's cue instead of its solo; again: back. The SOLO button flashes while it does |
| Track assign row, SOLO function, SOLO CUE on | A press toggles that track's cue; cued tracks show in a magenta cue hue |
| SETTINGS > AUDIO Q4 XF CURVE, Q5 CUE OUT | The curve; the cue pair |

Commands: `Cmd::XfSide` (track, side, b = 1 toggle), `Cmd::Cue` (track, 0 / 1 / 2), `Cmd::SoloCue` (a, param 1 clear
every cue). EngineView v52: `xf_side[]`, `xf_any`, `cue_mask`, `solo_cue`, `cue_avail`, `set_xf_curve`,
`set_cue_out`; layout 55. The cue is live state, off at start and cleared on a project change; SOLO CUE is not saved.

## 4. Code and tests

`core/crossfade.hpp` (sides, curves, gains), `engine/crossfade.cpp` (gains and cue per block, the cue mix, the
commands), `machines/buses.{hpp,cpp}` (per-track gain ramp, cue bus, both on the chain's set-aside output path),
`engine/main.cpp` (the pair), `engine/perform.cpp` (a cued, muted track still plays), `core/settings.hpp` (rows),
`personalities/step/` (bindings, `step_map.cpp`, `feedback.cpp`). `tests/test_engine_crossfade.cpp`: the curves,
bit-exact THRU, the ends and the middle of the fader, the file round trip, the commands and view, XF CURVE, the cue
(main unchanged, muted track, no cue pair, SOLO CUE, clear).

## 5. Open items

| Id | Item | Status |
|---|---|---|
| XF1 | The screen: a side chip (A / B) on the track strips, the crossfader widget showing the tracks it moves, the cue hue on the strips, the two SETTINGS rows. Needs kern-ui, which cannot be built in the cloud: **LV41** | Open |
| XF2 | Sides undoable; a side set from MIXER's screen; kits and sections keeping sides | Open |
| XF3 | Cue with the track's sends, a cue level, the cue pair through the headphone limiter | Open, after [A108] |
| XF4 | A cue on the desktop simulator (a second output pair is not there): the cue could replace the main mix on a two-output device | Open |
| XF5 | One-finger cue (a gesture without the SOLO CUE mode) | Open |
| XF6 | Which jack is which (Q11, A68) and the curve shapes against the stock Force (A107): the owner on the Force | Owner |
