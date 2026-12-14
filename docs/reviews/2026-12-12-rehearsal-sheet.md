# Rehearsal sheet: the first live set on the Force

The [live review](2026-12-12-live-performance-review.md)'s §5 script and its listening pass on one sheet, to print
or keep on a second screen. Backlog LV25 (rehearsal) and SN19 (listening). Run it with the newest card the MVP
thread builds; note its `KERN/kern.id`.

**Before**: speakers or a PA on outputs 1/2, headphones on, a pen. Optional: a drum machine with MIDI In and Out
for line 14. No line needs SSH except 15. Nothing here writes to the Force's eMMC.

**After**: take the card to the PC and copy `KERN-DATA/logs/kern.log*` (the render-time lines, restarts) and
`KERN-DATA/Jams/` (line 12). Give both to the thread, or put them in the project files.

Mark each line **P** (pass), **F** (fail: what happened) or **-** (skipped).

## 1. The set

| # | Do | Pass when | P / F / - | Notes |
|---|---|---|---|---|
| 1 | Card in, power on from off. Time it | First frame within about 10 s [A66]; the start card names the project and what PLAY starts | | s to frame: |
| 2 | PLAY. STOP. PLAY. SHIFT + PLAY. STOP twice | PLAY continues where it stopped; SHIFT + PLAY from the top; STOP twice: playhead to 1.1, notes off | | |
| 3 | CLIP: tap a pattern, tap it again; tap another; SHIFT + tap a third. SHIFT + track select through the 8 quantize values | Queued pad pulses, second tap cancels with a toast, SHIFT = now; the header chip shows each quantize value | | |
| 4 | Assign row on MUTE: mute 2 tracks, cancel one before the line. SOLO one. Hold DELETE + MUTE | Changes land on the line; cancel works; DELETE + MUTE clears all at the line, one toast | | |
| 5 | Scene A, then B (launch 4 / 5). Move the crossfader after each snap | Snap at the line; the fader does nothing until it reaches the morph, then takes over smoothly [A71] | | |
| 6 | FILL held and latched. Beat repeat 1/8, 1/16, 1/32, SHIFT = pitched. NOTE: note repeat, press harder | Repeats stay on the grid; note repeat gets louder with pressure | | |
| 7 | MASTER: each kill held and latched; loops 1/2/4/8 bars; each of the 14 perf FX held, then latched; tape stop twice | No clicks on the way in or out; latched pads stay lit; the loop starts on the bar | | which FX click: |
| 8 | ENERGY low to high, TRANSPOSE through its range. SHIFT + KNOBS, turn 2 knobs, play the macro | ENERGY thins and fills musically; TRANSPOSE stays in key; the macro moves both | | |
| 9 | REC with count-in on a VA track, play 16 hits from very soft to very hard, REC out. Open STEP, hold each step: read VELOCITY on the Q-Links. UNDO | Write down the 16 velocities: do they spread or sit at 127 (AU14, [A75])? UNDO removes the pass | | velocities: |
| 10 | On a playing track: `-` / `+`, then SHIFT + LOAD and scroll | Note what the room hears today (LV27 changes the jog) | | |
| 11 | Tap tempo, hold TAP TEMPO + jog, UNDO; SHIFT + TAP TEMPO, SHIFT + touch the tempo knob | UNDO restores the tempo; SHIFT + touch = the saved tempo | | |
| 12 | MASTER pad 4: JAM REC at the start of the run; SHIFT + pad 4 at the end | The header shows JAM; the WAV on the PC has no gaps; note whether the click is in it | | file: |
| 13 | MENU: queue a project at another tempo while playing. Then UNDO | Switches on the line [A69]; UNDO swaps back. Listen to the cut and the tempo jump (LV29) | | |
| 14 | (Optional) SHIFT + TAP TEMPO, Q6 MIDI CLOCK = SEND into a drum machine; then FOLLOW from it | The slave holds tempo; the two kicks together, or note by how much [A74] (SM5) | | offset: |
| 15 | SSH (below): stop kern-ui once; later, kill kern-engine **once** | UI back within about a second, audio on. Engine: PLAY blinks, toast, ready within about 3 s [A70] | | s to ready: |
| 16 | Stand about 70 cm away in low light; read PERFORM, STEP, MIXER, CHAIN. Change Q-Link banks | NEXT, the countdown, the strip prompt readable; OLED labels catch up (note how long) | | small text: |
| 17 | Keep the set running at least 20 minutes, everything above mixed in | No dropouts heard; the log's render times (after) give AU3 | | |
| 18 | Hold the power button 1.5 s | Force switches off; next boot opens the project without an autosave offer (PL5) | | |
| 19 | (Optional) MENU > AKAI MPC; then power off, back to KERN with the card in | MPC starts; KERN starts again on the next boot (PL6) | | |

**Line 15 commands** (from the PC; needs the key on the card, `KERN-DATA/ssh/`, and the Force's address from
your router; read-only except the two kills):

```sh
ssh -p 2222 -i ~/.ssh/kern_force_ed25519 root@FORCE-IP 'kill $(pidof kern-ui)'
ssh -p 2222 -i ~/.ssh/kern_force_ed25519 root@FORCE-IP 'kill -9 $(pidof kern-engine)'
```

Kill the engine only once in a run: a second crash within 120 s restarts from the saved file, a third ends KERN
and starts MPC (PL7). MPC comes back by itself in that case; power off and on with the card to return to KERN.

## 2. Listening

On headphones first, from the project files `kern/audio/` (`kern-tour.wav`, `factory-demo-3.wav`,
`presets/presets-*.wav`); then through the speakers during the set. Short words per line are enough: "too
quiet", "harsh at 4 kHz", "good".

| Listen for | Headphones | Speakers |
|---|---|---|
| Kick: weight against the bass, the click, DIRT at 0 and full | | |
| Bass: sits 4-6 LU under the kick? Drive at full | | |
| Hats: harsh or fine; level against the clap | | |
| Clap and snare: level, snap | | |
| Chords and lead: width, detune, filter movement (stepping?) | | |
| Master COMP at 0, default, full: more glue or just louder? | | |
| WARMTH at 0, default 30 %, full | | |
| Each perf FX at full, and its glide in and out | | |
| ENERGY at both ends: musical or random? | | |
| Limiter on the loudest drop: pumping, distortion? | | |
| Factory presets: the ones you would keep, the ones to drop (kicks especially) | | |

Results go back to this thread; the machine and preset threads take them as rows.
