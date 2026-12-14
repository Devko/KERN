# 51: The clip indicator (LV42)

Read after [04 §2](04-performance.md#2-cpu-budget) (the block, the audio thread) and the WM15 gain-reduction readout
([QUALITY.md](../../kern/machines/QUALITY.md), `kern/engine/gr_meter.hpp`). The owner asked on 2026-12-14 for a global
clip indicator that flashes red when one track or the master clips: it is what a live set needs when there is no time
to look at each meter. Code paths are relative to `kern/`.

## 1. What it does

| Where | What |
|---|---|
| Every page, the status chips' corner (top right of the main area) | A red CLIP chip, flashing (4 Hz, `motion.clip.flash_hz`) between filled and framed. It names the newest source: `CLIP T3`, `CLIP GRP 2`, `CLIP MASTER`, and `+n` when n more are still flagged. Held for 2 s after the last clip, so a short one cannot be missed. Always the rightmost chip |
| MIXER, a strip | A red cap on the strip's meters (graphite look: above the fader slot; panel look: at the top of the meter wells) until the strip is touched. The master column has its own, GROUP page its buses (a red mark over the fader slot) |
| The panel | The top right pad flashes red with the chip (4 Hz, 2 s), over whatever the page or an animation shows there; the press still does what the pad does. Nothing else changes: the pad traffic grows by one pad a half period, and the OLEDs are not used, so their 8 frames a second [V:S18] stay for the pages and the visualizer |
| Clearing | A finger on a strip, on the master column or on a bus forgets that source's flag (and the chip when it was the newest). `Cmd::OverClear` (`param` 0 all, 1 track, 2 group, 3 master), live state: no undo, never saved |

The flags are not shown in a view from before view 67, and the chip is quiet at rest.

## 2. What counts as over

Detection is on the audio thread, once a block, from numbers the mixer already has (`engine/over_flags.hpp`):

| Source | Measured | Over when |
|---|---|---|
| A track | The largest sample of its chain's output (`mach::TrackOut::peak`): strip, inserts, duck, fader, pan, before the crossfader. One pass over the block's two planes in `Mixer::process_track`, in the track's own job, so it runs on whichever core renders the track (AU6) | above 1.0 (0 dBFS) |
| A group bus | The peak of its sum after its inserts and its fader (`Mixer::group_peak`, `groups_bus`) | above 1.0 |
| The master | What CLP and the soft limiter take off the block's peak (`Mixer::gain_reduction_db`: the number the GR meter shows) | 5.5 dB or more in one block |

Why the master is not "above 0 dBFS at the limiter's input": the master cannot clip. Its glue compressor and soft
limiter hold the output under full scale, and the limiter's input sits above 0 dBFS in any loud mix: measured on the
factory set, the peak into CLP and the limiter reaches about +4.6 dBFS (GR 5.0 dB at most, over 30 % of blocks above
3 dB; with every fader and the master up and PSH at +12 dB, 6.0 dB). A 0 dBFS line there is red from the first kick
[A140]. 5.5 dB sits between the factory set's 5.0 dB and what a mix pushed as hard as the compressor allows takes (6.0).
`OverFlags::kMasterGrDb` is the one number to move.

A track's chain holds a single sound to about +1.2 (1.16 measured with a 4.0 input), so a track goes over by a hot
fader, a boosting insert or a loud sample, not by an unbounded source. The factory set at its default levels flags
nothing; every fader at 1.0 flags tracks 2, 6 and 8 (`test_engine_over`).

## 3. State and publication

`OverFlags` (`engine/over_flags.hpp`): a 64-bit track mask, a 4-bit group mask, a master flag, the newest source and the
frame it clipped on. Sticky until `Cmd::OverClear`. The one audio thread writes, handles the command and builds the
view, so there is nothing to lock. `EngineView` v67: `over_tracks`, `over_groups`, `over_master`, `over_kind`
(0 none, 1 track, 2 group, 3 master), `over_idx`, `over_age_ms` (saturating; 65535 none). Cost: one 2 x block pass per
rendered track (a max over the block's two planes; not benchmarked on the Force), a pass per active group, three compares.

## 4. Open items

| Id | Item |
|---|---|
| OV1 | On the Force: the corner pad against a lit pad of the page (a red pad in a row of track colours), and the 4 Hz flash in a dark room |
| OV2 | A SETTINGS row to turn the pad flash off, and one for the master's line (5.5 dB), if the owner finds either too busy or too quiet |
| OV3 | The drum bus and the sends' returns are not watched (their sum reaches the master); an effect return that clips shows as master GR |
| OV4 | An OLED flash (Q8 inverted for the hold) was left out: a full frame per change, 8 a second shared by all eight, and the pad does the same job for free |
| OV5 | The strip's red cap clears on touch only; clear on PLAY from stop, or a long press on the chip, if the owner wants it |
