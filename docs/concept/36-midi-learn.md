# 36. MIDI learn

BACKLOG SM20, with SM4 and SM14's leftovers (MI8, MI9 of [16 §8](16-midi-machine.md#8-midi-in)). A knob or
fader of an external controller, on the rear MIDI In or a USB MIDI port, is mapped to a knob of KERN by
touching the knob and moving the controller. A learnt controller wins over the fixed map of control changes
71-94 that MIDI in shipped with, which stays as a fallback for the ones nothing was learnt for (§3). The same change brings the mod wheel, the channel pressure and the sustain pedal, and a
channel filter for SELECTED.

Code: `core/midi_learn.hpp` (targets, the map, its file), `engine/midi_learn.cpp` (learn, applying a
binding), `engine/midi_in.cpp`, `personalities/step/learn.cpp` (the panel's side), SETTINGS rows in
`core/settings.hpp`. Tests: `tests/test_engine_midi_learn.cpp`, `tests/test_engine_midi_in.cpp`.

## 1. Using it

1. MENU > SETTINGS > MIDI > MIDI LEARN (Q5): ON. The toast says to touch a knob.
2. Leave SETTINGS (a mode button). Touch a Q-Link: its name shows in the toast ("CUTOFF: move a
   controller"). Turning it is not needed, and a turn does what it always does.
3. Move the controller's knob or fader. The toast says "CC 74 ch 1: CUTOFF". Learning stays on: touch the
   next knob and move the next controller.
4. MIDI LEARN: OFF (or any time later) ends it. The map is kept.

Forgetting: DELETE + touch while learning is on takes that knob's controller away. CLEAR MAP (Q6, push
twice) forgets every controller. RESET in SETTINGS leaves the map alone (it is not a setting) and turns
learning off. A controller moved while learning waits for a knob gets a one-line hint, once per number.

Learning works with MIDI IN OFF (the toast says so); a binding acts only once MIDI IN is on, like the
keys.

## 2. What a touch resolves to

The knob's page decides, as for turning it:

| Page | Target | Follows |
|---|---|---|
| TRACK (SOUND, FILTER, FX banks) | param `bank * 8 + knob` | the selected track (MULTI: the channel's track); with a track select button held, that track |
| MIXER (level, pan, send A-C) | the page's value of the track under the knob (or the held one) | that track only |
| MASTER (both banks) | the MASTER or kill-EQ parameter of the knob | |
| PERFORM | the macro | |

No controller yet: the TRIG bank (a step's fields, not a sound), SEND D, the MASTER page's ENERGY, TRANSPOSE,
GLIDE and LOOP MIX, the tempo and click pages, the crossfader, SETTINGS' rows. Touching one of those says so
and learning waits for the next knob.

A bound knob "follows the selection" on purpose: one controller knob is always the filter of the track in
front of you. Hold a track select button while touching to pin it to that track instead.

## 3. What a binding does

- The value is absolute: 0-127 is 0..1 of the knob's range, as a Q-Link at that position. There is no
  pickup (soft takeover): the knob jumps to the controller's position at its first message (ML1).
- It goes through the commands the panel sends (`SetParam`, `MasterNudge` with b = 1, `Master2Set`,
  `MacroSet`, `SetLevel`, `SetPan`, `SetSend`), so a recording pass writes it as locks and lanes, a macro
  learning sees it, and a sweep is one UNDO step, as a Q-Link turn is. Mixer moves and MASTER moves are
  not undoable, as before.
- The fallback (71-94, §6) answers only where no binding exists for that number and channel.
- A binding is a controller number on a channel. It matches from either port, ignores MIDI CH (it names its
  channel itself) and beats the built-in meaning of its number: CC 1 or CC 64 can be a knob. 120-127 are
  channel mode messages and cannot be bound.
- One binding for each controller and one for each knob: learning a knob again replaces its old controller,
  learning a controller again replaces its old knob. 64 bindings at most; a full map says so.
- MULTI: a TRACK-page binding turns the track of the channel the message came on; a MIXER binding stays on
  its track.

## 4. The map file

`KERN-DATA/MidiMap.txt`, the card's, not the project's: a controller belongs to the rig, a song does not move
with it. Text, one binding a line, tracks counted from 1, written by the storage thread when the map
changes (the engine publishes it as it does the favourites):

```
# KERN MIDI map: controller -> knob
CC 1 74 SELPARAM 3          channel 1, number 74: the selected track's param 3
CC 1 21 MASTER 1
CC 2 7 LEVEL 5              channel 2, number 7: track 5's fader
CC 1 1 MACRO 0
```

A line this build cannot place is dropped. A TRACK binding names a parameter by its place (bank and
knob), so a track on another machine takes the same place's knob under another name.

## 5. The rest of MIDI in

- **MIDI CH** (Q4: ALL, 1-16, `session.cfg` `midi_chan=`): SELECTED listens to one channel for notes, the
  wheel, pressure and sustain. MULTI plays by channel and does not use it. Rig setting 9 of 9 (`Engine::kRigMidiChan`).
- **Mod wheel (CC 1) and channel pressure** are the track's pressure, the destination of PRESSURE AMOUNT
  (CUTOFF unless set, 0.4 of the knob) through `Cmd::PadPressure` route 2: smoothed as the pads' pressure is,
  and kept apart from it, so a key-up, STOP or a pattern change does not drop a wheel still held. The larger of
  the two moves the knob. MIDI IN changed or RESET: the wheel is let go [A106].
- **Sustain (CC 64, 64 or more is down)**: a key let go while the pedal is down keeps sounding; the pedal up
  ends those notes, a key struck again ends and restarts its note, All Notes Off ends them. Per channel.
- Not used: pitch bend, polyphonic pressure, program change.

## 6. Decisions taken

None of these had the owner's word; each is easy to change.

- The fixed map 71-94 stays as a fallback (the owner's OK, 2026-12-14): a controller number with no binding on
  its channel turns the SOUND, FILTER or FX Q-Link of that number (71-78, 79-86, 87-94; the selected track,
  in MULTI the channel's), on any channel, so a keyboard's knobs work the moment it is plugged in. A learnt
  binding of the same number and channel wins; DELETE + touch gives the number back to the fallback. MIDI CH
  applies to the fallback, not to a learnt binding. A knob learnt to another controller still also answers
  to its fallback number.
- The map is the rig's, not the project's.
- One controller, one knob, and the other way round.
- A TRACK-page binding follows the selection.
- Learning is not kept across a restart (it is a mode, not a setting).

## 7. Open

| # | What | State |
|---|---|---|
| ML1 | Pickup: a controller that has not reached the knob's value yet moves nothing, so a song does not jump when the hand touches a fader (the crossfader's D3 does this already) | Idea |
| ML2 | Relative encoders (two's complement, sign bit, bin offset), 14-bit pairs and NRPN [A105] | Idea, after the owner names the controller |
| ML3 | Buttons: a controller's button or a pad to a toggle (a mute, a solo, STOP ALL, a scene, REC, PLAY), and MIDI notes as triggers | Idea |
| ML4 | More targets: the crossfader, ENERGY, TRANSPOSE, tempo, the looper, SEND D, a track's FX slot parameters, the TRIG bank | Idea |
| ML5 | Feedback to a controller with motor faders or LEDs (send the value back out on the same CC) | Idea |
| ML6 | A list of the map on the screen (number, channel, knob; delete a row), and the controller's last number shown while learning | Idea |
| ML7 | Device run: a USB controller and one on the rear MIDI In, every page's knobs, a recording pass, the wheel on a pad and a drum, a pedal [A93, A94, A105, A106] | Next |
| ML8 | Pitch bend (to the track's pitch), polyphonic pressure, program change | Idea |
