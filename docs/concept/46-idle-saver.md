# 45: The idle saver

Read after [26](26-visualizer.md). On 2026-12-14 the owner asked for "a screensaver that can be activated and
disabled that draws nice stuff on pads, OLEDs and display when not using Force for 5 min; this only happens
when not playing". Paths without a folder are relative to `kern/`. Work item: UI35 (BACKLOG §2.8).

## 1. What it does

After **5 minutes without input with the transport stopped**, the 8 x 8 pads, the eight OLEDs and the screen
draw a slow, generative animation. Nothing is playing, so nothing is audio-driven. Each start shows the next
kind: AURORA, FIREFLIES, TIDE, then round again.

| Kind | Pads | OLEDs (one picture across the eight) | Screen |
|---|---|---|---|
| AURORA | A dim plasma, mint through indigo to magenta; about half of the pads dark | Two ribbons, the lower one dotted, a dithered veil under the upper | Four curtains with a lit, slowly bending upper edge |
| FIREFLIES | Five warm lights wandering on slow paths, each blinking on its own beat | Stars at fixed places, each twinkling on a 25 to 60 s period: a point, a small cross | Forty drifting lights with halos |
| TIDE | Rings widening from a centre that drifts about the middle, cyan to blue | One waterline over a dithered body that rises and falls over minutes | A moon and five layers of swell |

The three pictures are different on purpose (as the visualizer's are, [26 §1](26-visualizer.md#1-what-it-does)).
The OLEDs take whole frames only and 8 a second for all eight together [V:S18], so each is refreshed about once a
second: their drawings move slowly in 2 px steps, and FIREFLIES' changes about once in two seconds on each OLED. The
pads step 20 times a second. The screen fades in over 2 s and out in 0.25 s.

**Waking.** Any touch of the screen, pad, knob (touch or turn), jog, button or the crossfader wakes it. That
first input only wakes it: the event and the rest of its gesture (the release, a knob's turns while it is still
touched) never reach the control map, so no note plays and nothing changes. The next press acts. A release of
something that was already held when it started (SHIFT held through the idle time) still ends that hold.

**Not while in use.** The idle time counts from the last input. It does not run, and a running saver steps
aside, while the transport plays or records, and while the visualizer ([26](26-visualizer.md)) is up.

## 2. Settings

MENU > SETTINGS > SCREEN ([23](23-settings.md)), `session.cfg` `saver=`, `saver_time=`, at once:

| Q | Row | Values | Default |
|---|---|---|---|
| Q3 | SAVER | OFF, ON | ON |
| Q4 | SAVER TIME | 1, 2, 5, 10, 20, 30 MIN | 5 MIN |

Two more rig settings, one byte each, appended at the end (`Engine::kRigSaver` 14, `kRigSaverTime` 15; the rig
is 16 bytes). RESET sets both to the defaults.

## 3. Where it lives

| Part | File |
|---|---|
| The registry: one line a kind (`KERN_SAVER_KINDS`), `SaverGen` (seconds since the start, fade-in), `saver_hash` | `core/viz.hpp` |
| The idle clock, the wake gate (`StepMap::saver_gate`, `saver_tick`), the pads' and OLEDs' drawings (`kSaverPanel`) | `personalities/step/saver_panel.cpp` |
| The screen overlay (whole screen, over everything) and its drawings (`kSaverScreen`) | `ui/app/saver_view.cpp` |
| `Control::ScreenTouch`: kern-ui sends Press at the first finger down and Release at the last up, whatever the touch hits | `ipc/controls.hpp`, `ui/app/app.cpp` |
| View v62, layout 65: `EngineView.set_saver`, `set_saver_time`; `SurfaceView.saver`, `saver_kind` | `ipc/views.hpp` |

The control map owns the state, so the panel and the screen start and stop together: `SurfaceView.saver` is
what the screen draws from. A touch while it is up goes to the saver widget, which takes it, and is also sent as
`ScreenTouch`, which wakes the map.

## 4. Adding a kind

1. A line in `KERN_SAVER_KINDS` (`core/viz.hpp`): id, name, one line on what it shows on each target.
2. Its drawings in `kSaverPanel` (pads, one OLED k of eight; `saver_panel.cpp`) and `kSaverScreen`
   (`saver_view.cpp`). Each table has one entry per kind (a `static_assert` fails otherwise).

A drawing is a pure function of `SaverGen.t`, so nothing is kept between frames and a still can be rendered at
any time. Keep the OLEDs slow (2 px steps, a change a second at most) and dark pads dark.

## 5. Open

- UI35a: whether 5 minutes is right and whether it should also hold while a sheet or text entry is open: the
  owner's call after seeing it. Held controls do not postpone it; a MIDI keyboard on the In port does not wake
  it (the engine plays; touch the panel to wake it).
- UI35b: a SAVER STYLE row (AUTO or one kind) if the owner wants to pick; more kinds; the screen's `T.*` tokens
  (the drawings use the palette and fixed values now).
- UI35c: the first run on the Force: pad brightness and the OLED look at 8 frames a second [A130], the screen's
  GPU load [A131].
