# Key binding review, 2026-12-13

Every binding of KERN STEP read against the control grammar ([08 §3](../concept/08-interaction-model.md#3-the-control-grammar)),
the global assignments ([08 §4](../concept/08-interaction-model.md#4-global-assignments)) and live use. Read at
GitHub `main` `5b82a9d`: the binding table `kern/personalities/step/bindings.cpp` (about 150 rows), the gesture
code in `step_map.cpp` (holds, taps, the order modifiers are tried in), the assumption switches in
`open_map.hpp`, and the desktop simulator's keys (`kern/vsurface/main.cpp`, [DESKTOP §5](../../kern/DESKTOP.md)).
Nothing here was played on the Force; the fixes are host-tested (`make test`, 86 of 86).

## 1. Verdict

The map is in good shape. The table is the single source: the runtime, the SHIFT overlay on the screen,
`test_surface_bindings` (every live action reachable from the panel, no overlaps, no global shadowed)
and `test_ui_shift` all read it. Gestures are consistent across modes: hold a target + Q-Link edits it,
DELETE + target clears it, SHIFT + a mode button opens its settings, a second press before the launch
line cancels (patterns, mutes, STOP ALL, RESET PERFORM, set list NEXT), and destructive multi-object
clears ask twice. The weak spots were where two rules meet; §2 lists them. Six are fixed, three wait for
the panel photo or the owner, two are kept as they are.

How modifiers combine: a press is looked up with the held modifiers tried in this order, the first that
has a row for the control wins: DELETE, COPY, SELECT, EDIT, KNOBS held, LAUNCH 1/2 held, a scene held,
TAP held, NOTE held, ARP held, a pattern held, the drum layout, steps held, a track held, a beat repeat
held, the preset browser open, SHIFT, then none. A modifier with no row for the control falls through to
the next, so DELETE + a performance pad plays the effect (B10).

## 2. Findings

| # | Sev | Finding | Status |
|---|---|---|---|
| B1 | high | **SHIFT + touch fought SHIFT + turn.** G9 (SHIFT + touch = back to the saved value, D4) acted on the touch. On the Force every turn starts with a touch, so holding SHIFT and grabbing a knob for a fine turn (G10) first jumped it to the saved value, audibly. With a step held it removed the step's lock first | **Fixed**: the reset acts when the knob is let go without a turn. A turn in between makes it a fine turn and nothing is reset. Held steps are claimed at the touch; if the steps are let go before the knob, nothing happens (before, the track's value would have been reset instead of the lock). A mode or bank change under the finger drops the reset |
| B2 | med | **SHIFT + ASSIGN A / B cleared the scene**, while SHIFT + LAUNCH 4 / 5, the same two scene buttons, recalls the scene at once. One gesture, two meanings, one of them a wipe | **Fixed**, the owner's choice 2026-12-13: SHIFT + ASSIGN recalls now, like LAUNCH 4 / 5. Clearing is DELETE + ASSIGN or DELETE + LAUNCH 4 / 5. This leaves the Force's "SHIFT clears a crossfader side" [V:S14 p.9, p.16] |
| B3 | med | **LAUNCH did not cancel the preset browser.** Every other mode button puts the sound back and ends browsing; LAUNCH (= CLIP, [A62]) changed mode with the browser still open, and the next mode button then only cancelled | **Fixed**: LAUNCH cancels like the rest |
| B4 | med | **UP / DOWN moved the keys' octave unseen** in MIXER, MASTER, XYFX and MENU (SHIFT: the root). The next visit to NOTE played in another octave or key | **Fixed**: octave and root move only in STEP SEQ and NOTE's keys layout |
| B5 | low | **SELECT + MATRIX pad toggled the step.** G7 is "select without sounding or launching"; STEP SEQ holds the step without toggling | **Fixed**: MATRIX does the same |
| B6 | low | **Simulator: hovering a Q-Link touches it**, so moving the mouse across the knobs with SHIFT held reset each one, with DELETE held cleared each one's recorded moves, with KNOBS held picked banks | **Fixed**: with SHIFT, DELETE or KNOBS held, hovering touches nothing; a click on the knob touches it |
| B7 | low | Stale labels: STOP said "twice: to top" (it is the panic since LV33), the arrows' row did not name the keys' octave / root, the `ArpLatch` comment named SHIFT + ARP (that is the arp settings page) | **Fixed** |
| B8 | note | 08 §4 promises SHIFT functions that have no binding: SHIFT + MIXER (per-voice mixer), SHIFT + MUTE / SOLO (mute and solo settings, solo as cue), SHIFT + track assign row (Oct- / Oct+, default clip length). Pressed, they do the plain function | Open: the assign row waits for the panel photo [A63]; the other two have no feature behind them yet (UI9 solo-as-cue). The table says so in 08 §4 |
| B9 | note | G8: EDIT + a step or pad does nothing beyond the plain press (only EDIT + track select and EDIT + scene are bound) | Open: needs a step editor on the screen; a feature, not a binding fix |
| B10 | note | DELETE, COPY or SELECT + a CLIP performance pad (columns 3-8) or a MASTER pad plays the effect: no row there, so the plain one takes it | Kept: harmless, and the hand that holds DELETE is not near those pads in a set |
| B11 | note | While recording, SHIFT + touch still erases that knob's locks as the playhead passes (LV34), so a fine turn while recording motion erases until the knob moves | Kept: recording's erase is a held gesture by design; fine turns while recording are rare. Revisit after LV25 |
| B12 | note | TAP TEMPO held + Q-Links 2-8 do nothing (only Q1 is the tempo); the overlay labels all eight "tempo" | Kept: a swallowed turn is safer than a page edit while the other hand taps |
| B13 | note | A surface reconnect lets go of every touched knob; a SHIFT + touch waiting for its lift then resets on the reconnect | Kept: needs a touch with SHIFT held at the moment the panel link drops |

## 3. The map at a glance (after the fixes)

| Control | Press | SHIFT | Held, or with another control held |
|---|---|---|---|
| PLAY / STOP | Play; stop, again while stopped = panic | From the top; stop + panic | |
| REC / STOP ALL | Record (replace a cycle, then add); stop all at the line, again = cancel | Record settings; panic, playing on | DELETE + REC: clear recorded moves |
| TAP TEMPO | Tap | Tempo and click page | Held + jog or Q1: tempo |
| UNDO | Undo | Redo | |
| MENU / LOAD / SAVE | Projects (MENU, LOAD); save | Set list NEXT; preset browser; save as | Browser open: jog, push, LOAD, SAVE, a mode button cancels |
| Mode buttons | Latch (tap) or peek (hold) | The mode's settings (STEP SEQ, NOTE, ARP, CLIP = track) ; NAVIGATE = XYFX | NOTE / ARP held + Q-Links: their settings; DELETE + MASTER: RESET PERFORM |
| KNOBS | Next bank | PERFORM macro learn | Held + touch Q-Link n: bank n (Q8 PERFORM) |
| Track select row | Select | Launch quantize [A63] | Held + Q-Link: that track; EDIT + : settings; DELETE / COPY + : clear (asks twice) / copy |
| Assign row + MUTE..CLIP STOP | The row's function | | DELETE + MUTE / SOLO: clear all at the line |
| Launch column | 1-2 step page (NOTE: note repeat, rate; NAVIGATE: chain on/off), 3 fill, 4-5 scenes (at the line), 6-8 beat repeat | Fill latch; scene now; repeat an octave down | Scene held + Q-Link: edit it, + pads 1-8: stored scene; EDIT / DELETE + scene: capture / clear |
| ASSIGN A / B | Scene A / B, as LAUNCH 4 / 5 | Scene now | EDIT / DELETE + : capture / clear |
| - / + | Previous / next preset | Category | |
| Arrows | Track bank, step window; keys: octave; CLIP: pattern bank; NAVIGATE: chain page, pattern bank | First / last, add a bank; keys: root | Beat repeat held + LEFT / RIGHT: its rate |
| Jog / push | Select track (MENU: list) / confirm in MENU | Fine (tempo) | Steps held: micro-timing; pattern held: colour; browser: presets |
| Q-Links | Turn: the page's parameter; touch: show | Turn: fine; touch, let go unturned: the saved value | Steps held: locks; DELETE + touch: clear the knob's recorded moves |
| Crossfader | Scene A to B, picks up after a snap | | |

Pads per mode: STEP SEQ rows 1-4 steps, 5-8 keys; MATRIX 8 tracks x 8 steps; NOTE keys or the drum
layout; CLIP columns 1-2 patterns, 3-8 MASTER's performance pads (LV28); NAVIGATE the chain; XYFX the XY
field; MASTER row 1 kills, JAM REC, looper, rows 2-3 the 14 effects, rows 4-8 XY; MIXER faders; MENU
pages and projects. The full table with every modifier is the SHIFT overlay on the screen (hold SHIFT)
and `bindings.cpp`.

## 4. Tests

`tests/test_surface_gestures.cpp`: `test_binding_review` (B3, B4, B5), the SHIFT + touch cases in
`test_qlinks` (B1: the lift resets, a turn in between does not, steps let go first do
nothing), `test_scene_recall_quantized` (B2). `tests/test_surface_bindings.cpp` checks SHIFT + ASSIGN
has no row of its own and DELETE + ASSIGN clears. Each new check fails on `5b82a9d`.
