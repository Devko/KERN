# 26: The visualizer

Read after [08](08-interaction-model.md). On 2026-12-13 the owner asked for "a visualizer on screen, OLED and
pads that makes cool animation bars on the master out", for the demo video and the stage, made so that new
animations can be added later. Paths without a folder are relative to `kern/`. Work item: UI24 (BACKLOG
§2.8).

## 1. What it does

MASTER pad 57 (row 8, column 1) turns the visualizer on and puts the master out on the pads, the screen and the eight
OLEDs.

The three pictures are deliberately not the same animation (the owner, 2026-12-14, after the first Force look: the
pads and the screen showed the same bars, only Q8's OLED was used, and too many pads were lit). SPECTRUM:

- **Screen**: the main area shows the spectrum large: 32 bars as segment ladders in the panel's ink, the top
  fifth amber, peak caps, a frequency scale, and L / R meters. The header and the Q-Link strip stay.
- **Pads**: rings from the middle of the pads. A bass hit starts one; it widens and fades in 0.7 s, in the hue
  of where the energy sits (a kick magenta, a hat mint). Pads under 20 % stay dark, so a ring is a thin arc: 4
  to 20 pads lit at a moment, mostly 8-16 (the first version filled every column from the bottom: 30-40). The
  four middle pads breathe with the bass, so it is seen to be up in silence. Red stays record and delete (08 §6).
- **OLEDs**: all eight, as one strip along the knobs, lows on the left. OLED k shows bands 4k to 4k+3 as four
  bars with a held peak cap (the highest of the last half second). Heights go in 2 px steps, so a still bar is
  not sent again. The OLEDs are limited by the surface link, not by drawing: whole frames only, 8 a second for
  all eight together [V:S18] (16 a second left input unaffected in the same measurement), so with music playing
  each OLED is refreshed about once a second. That is why they show held peaks and not the live level. A knob
  touched or turned in the last second shows its own card on its OLED, the other seven stay the visualizer.

SCOPE shows the wave on the screen, a dot a column tracing it on the pads (8-12 lit), and on the OLEDs the 256
samples of the wave across the eight, 32 and four pixels a sample each.

The rest of the panel keeps working: transport, Q-Links (the MASTER page's knobs), crossfader, track rows,
mutes. The pads never play while it is up:

| Input | While the visualizer is up |
|---|---|
| Any pad (with or without SHIFT, DELETE ...) | Leaves the visualizer. The press plays nothing; the next press plays |
| A touch on the screen's visualizer | The same: it is sent as a pad press |
| Jog | The next / previous kind (OLED 1 names it for 1.2 s) |
| A mode button | Leaves, and goes to that mode |
| SHIFT + LOAD (the browser), Q1 held on an FX bank | The picker takes the pads; the visualizer is back when it closes |

In the binding table this is a state, `Mod::Viz`, tried right after `FxPick` and before every hold, so a
pad under it only ever reaches `Act::VizLeave` (`personalities/step/bindings.cpp`).

The idle saver ([46](46-idle-saver.md)) is the same idea for a stopped, untouched Force: generative pictures on
the same three targets, from a registry of its own (`KERN_SAVER_KINDS`) with the same two-table recipe.

## 2. The analysis

The engine publishes the analysis; every picture is drawn from the same view fields.

| Where | What | Cost |
|---|---|---|
| Audio thread, `Engine::render` | The block as the DAC gets it, mono, into a 4096-sample ring (`engine/spectrum.hpp`) | One relaxed store a frame |
| kern-engine's main thread, every 16 ms | The newest 2048 samples (46 ms), Hann window, FFT, 32 band powers in dB, log-spaced 40 Hz-16 kHz; silence skips the FFT | Well under 1 % of a core [A92] |
| Audio thread, `build_view` | The newest result into `EngineView.viz_band[32]`, `viz_seq` (kViewVersion 46) | 32 loads |

A band at least one FFT bin wide (above about 100 Hz) sums its bins; a narrower low band reads the power at
its centre between two bins. A full-scale sine reads about 0 dB in its band. The scope reuses
`EngineView.scope` (the master's last 1024 samples, every fourth).

**Mapping and ballistics** (`core/viz.hpp`, shared by the panel and the screen). A band's dB is lifted
3 dB an octave round 1 kHz (music falls about that much, so the bars sit level), then -60 dB is an empty bar
and -12 dB a full one. Measured on the factory set (10 s in the desktop build, 2026-12-13): after the tilt the bands
peak at -12 to -26 dB and average -27 to -44 dB, so a bar spends most of its time between a third and the
top. A bar rises with a 15 ms time constant and falls 1.6 heights a second; a peak cap holds 0.5 s, then
falls 0.7 heights a second. The screen takes these from the theme (`viz.*`, `motion.viz.*`); the panel uses
the defaults.

## 3. Adding an animation

The kinds are a registry. A new one is:

1. A line in `KERN_VIZ_KINDS` (`core/viz.hpp`): its id, the name the screen and the OLED print, one line on
   what it shows.
2. Its drawing in the panel's table (`personalities/step/viz_panel.cpp` `kPanel`: pads, OLED) and the
   screen's (`ui/app/viz_view.cpp` `kScreen`). Each table has one entry per kind (a `static_assert` fails
   otherwise); an entry left empty draws SPECTRUM on that target.

A drawing gets a `viz::Frame`: 32 bars and their peak caps (0..1), the L / R meters, the bands' mean
(`energy`), the bass (`bass`), a bass hit (`onset`, once per kick), where the energy sits (`centroid`), the wave,
and whether the engine analyses. The panel's entry draws the pads and one OLED (k of eight). Nothing else changes: the jog steps through the
kinds, `SurfaceView.viz_kind` carries the number to the screen.

Built: SPECTRUM, and SCOPE (the wave, held still on its rising zero crossing and scaled to fill the
height, at most 8 x). Ideas for later kinds are BACKLOG UI24's follow-ups.

## 4. Open

- Seen on the Force only in the first version (2026-12-14); the rings and the eight-OLED strip are not. A92's cost
  is not measured. If once a second per OLED is too slow, the A47 measurement allows up to 16 frames a second:
  `kOledFramesPerSec` in `surface/force_map.hpp` is the one constant.
- An idle saver (the visualizer by itself after some minutes without input) was proposed with the pad and
  not built: it needs a SETTINGS row and a rule for what wakes it.
