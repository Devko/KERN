# 16: The MIDI machine

Read after [14](14-machines.md). On 2026-12-12 the owner asked for a MIDI machine ("for midi we also want
a midi machine", BACKLOG SM8) and for STOP twice as the panic (LV33). This document says what was built; §8 is the other direction, MIDI in
(BACKLOG SM4, SM14, SM22, 2026-12-14), and [39](39-midi-timing.md) the timing and tidy-up of 2026-12-14 (SM5, SM10, SM11, SM12). Paths without a folder are relative to `kern/`.

## 1. What it is

MIDI (key `MIDI`, `MachineId::Midi` = 9, category SYNTH, tag MIDI) is a machine that makes no sound. A
MIDI track's steps, p-locks, live pads, arp, note repeat and chords play external gear: every trig is a
Note On and, when its LENGTH is up, a Note Off. Because the engine sees a machine reading bytes like any
other, the sequencer, conditions, ratchets, micro timing, locks, LFO, scenes, mutes, presets, undo and
project files work on it unchanged. It was added through the registry alone (14 §3, ADR-0012):
`machines/midi.{hpp,cpp}`, its descriptor and param table, a bank entry, and four engine hooks (§4).

## 2. Knobs

| Bank | Knob | Range | Sent |
|---|---|---|---|
| SOUND | CHANNEL | 1-16 | the channel of every message |
| | PROGRAM, PRG SEND | 1-128, OFF / ON | Program Change, only while PRG SEND is ON |
| | BEND | centre +- | Pitch Bend, 14 bit, the centre exact |
| | CC A-D | 0-127 | the four lanes' values |
| FILTER | CC A-D NUM | OFF, CC 0-119 | which controller each lane sends; 120-127 are channel mode messages, never a lane |
| | PORT | DIN, USB, DIN+USB | where the track plays (§5) |
| | VOLUME | | KERN's fader, sent as CC 7 ([39 §5](39-midi-timing.md#5-volume-and-the-mute-bus-sm11)); untouched, it sends nothing |

FX and TRIG are every machine's: NOTE, VELOCITY, LENGTH, ACCENT (velocity 127), SLIDE (legato: the new
Note On goes out before the old Note Off, so a mono synth glides) and the LFO, which may move a lane, the
bend or the program. A fresh MIDI track sends nothing: all lanes OFF, PRG SEND OFF, bend centred. From
then on a track sends its program (PRG SEND ON), bend and assigned lanes when it starts (a project opens,
the machine is picked) and whenever they change. Program, bend and each lane send at most every 5 ms, the
last value always arriving, so an LFO cannot fill the 31.25 kbaud DIN port (about 1000 messages a second).
Ten factory presets are setups, not sounds (INIT, GM DRUMS on channel 10, FILTER on CC 74/71, MOD + EXPR,
PEDAL, GLIDE ...). A preset leaves PORT alone: that is the rig's wiring.

## 3. Notes

- LENGTH sets the Note Off. LENGTH's last setting (no gate) holds the note until the track's next trig or
  STOP, a tie. A KEYS pad or held note ends when the pad comes up.
- The same note again on the same channel: Note Off, then Note On. Up to 16 notes a track at once; a 17th
  ends the oldest first.
- Every Note On gets its Note Off where it went, whatever comes between: a held note keeps the channel and
  port it was played on, so a CHANNEL or PORT change (or a lock on them) ends it on the old one.
- A muted track (or one a solo leaves out) ends its notes at once and plays no new ones; its program and
  lanes still follow the knobs, they are settings. The performance mixer's mute bus, when all but closed, ends
  the notes too ([39 §5](39-midi-timing.md#5-volume-and-the-mute-bus-sm11)).
- STOP once ends every held note. A machine change away from MIDI or a project load ends them at once
  (there is no sound to fade).

## 4. STOP twice: the panic

STOP twice already cut KERN's voices, arps and rolls (Force convention [V:S14 p.9-10]); it now also sends
`Engine::midi_panic`: All Notes Off (CC 123) and All Sound Off (CC 120) on all 16 channels to DIN and USB,
then a Note Off for every note a MIDI track holds. The CCs go first, so if the queue is nearly full the
messages that end everything get in. The panic gesture and its other halves are the *panic* thread's
(BACKLOG LV33). In FOLLOW clock mode a STOP is refused while a clock arrives (ST7), so the panic does not
reach these hooks there yet.

## 5. Ports

The machine's messages share `Engine::midi_out` with the MIDI clock (ST7, `engine/midiclock.cpp`). Each
`MidiMsg` carries `dest`: DIN, USB or both; the clock stays DIN. The surface thread drains the ring into a
queue a port (`surface/midi_out_queue.hpp`): whole messages only, bytes a port did not take go first next
time, a message that does not fit (2 KiB, about 0.65 s of DIN) is dropped whole and counted (logged at most
every 10 s). Before this a short write could drop the tail of a message and corrupt the stream. Realtime
bytes (the clock) go ahead of queued channel messages, never ahead of a system message such as SONG
POSITION.

- **DIN**: the surface MCU's MIDI Port, rawmidi subdevice 2, the rear MIDI Out [A74].
- **USB**: class-compliant USB MIDI devices on the Force's USB host ports, as ALSA rawmidi nodes
  `/dev/snd/midiC*D*` on their own USB card [A76]. The surface thread rescans every 2 s, opens up to four
  devices (`O_WRONLY | O_NONBLOCK`, never the panel's card), writes USB-bound messages to all of them, and
  closes one on a write error until the next scan (`platform/posix/rawmidi_out.hpp`,
  `platform/force/usb_midi.cpp`). An interface with several ports plays on its first only.

Timing: a message leaves within the block it falls in and the surface thread's next poll, up to a 64-frame
block plus 1 ms off its place, and ahead of KERN's own audio by the output buffer [A77]. MIDI DELAY and
CLK OFFSET (SM12, SM5) hold the messages back to land with the audio: [39](39-midi-timing.md) [A109].

## 6. Tests and what is untried

`tests/test_machines_midi.cpp` (808 checks: byte tables, steps, gates, ties, slides, locks, LFO rate limit,
program, mute, channel change mid-note, STOP once and twice, machine change, project load, no allocation,
exact silence) and `tests/test_surface_midi_out.cpp` (the queue, partial writes, drops, realtime order, a
full 512-message burst through the runtime, a USB device lost and found). Nothing here has run on the
Force: the rear port is A74's, USB MIDI A76's, the timing A77's.

## 7. Open

| # | What | State |
|---|---|---|
| MI1 | Device run: a synth on the rear MIDI Out and one on USB, a pattern with locks, STOP twice; a MIDI monitor on the cable | Next (with ST7's device run, A74) |
| MI2 | Note Offs when kern-engine exits (a crash or a power-off still leaves the gear's notes to it) | Done 2026-12-14 ([39 §4](39-midi-timing.md#4-note-offs-at-exit-sm10)), untried on the Force |
| MI3 | VOLUME on a MIDI track sends CC 7 (the mixer fader plays the gear's level) | Done 2026-12-14 ([39 §5](39-midi-timing.md#5-volume-and-the-mute-bus-sm11)), untried |
| MI4 | The performance mixer's mute bus ends MIDI notes too | Done 2026-12-14 (37 §5), untried |
| MI5 | An output delay so MIDI lands with KERN's audio (with SM5's clock offset) | Done 2026-12-14 ([39 §1](39-midi-timing.md#1-why-a-delay)): MIDI DELAY, CLK OFFSET; device run MT1 [A109] |
| MI6 | A machine picker with room for 10+ machines (SAMPLER and MIDI are past the 8 tiles of SOUND's picker today, 14 MR6) | Done 2026-12-12 (*design*, branch mbrowse): 14 MR6's browser on screen; SOUND shows a MIDI track's channel, port, program, bend and CC lanes instead of the filter and envelope |

## 8. MIDI in

The other direction (BACKLOG SM4, SM14, SM22; the owner asked for MIDI in with Multi and Thru on
2026-12-14). Notes and controllers from a keyboard or controller on the rear MIDI In or a USB MIDI port
play KERN's tracks, and MIDI THRU copies them on to other gear. Nothing here makes KERN a USB MIDI
device to a computer (SM17). Controllers map to parameters by MIDI learn ([36](36-midi-learn.md)).
Code: `core/midi_in.hpp` (modes, maps, pure functions), `surface/midi_in_parser.hpp` (bytes to messages),
`engine/midi_in.cpp`, the USB read side of `platform/posix/rawmidi_out.hpp`.

**Path.** The surface thread parses each input's bytes on its own (the rear port, each of up to four USB
devices) into whole channel messages, with running status; realtime bytes (the clock stays the clock's,
ST7) may sit anywhere and SysEx and system common messages are skipped. Each message goes to the audio
thread as `Cmd::MidiIn` with its source, so the policy below is the engine's and is tested without a port.

**Settings** (MENU > SETTINGS > MIDI, Q2 and Q3; the rig's, kept in `session.cfg`, not the project's):

| Row | Values | Does |
|---|---|---|
| MIDI IN | OFF, SELECTED (default), MULTI | SELECTED: every channel plays the selected track, or the Record To track when one is set. MULTI: channel n plays track n of the group of 16 the selected track is in (tracks 1-16 on channels 1-16, 17-32 likewise); a channel with no track plays nothing. OFF: nothing plays (THRU still works) |
| MIDI THRU | OFF (default), DIN>USB, USB>DIN, BOTH | Copies every channel message that arrives on one port to the other, as it came: notes, controllers, bend, pressure, program change. The clock is never copied. An input is never sent back to its own kind, so a daisy chain cannot loop through KERN |

**What a message does** (under MIDI IN):

- **Note On / Off** are a key of that track: its sound, the arp (the held keys), note repeat, a recording
  pass and CAPTURE, the live TRANSPOSE all treat it as a pad's. Velocity is the keyboard's own; the pad
  curve (WM9) is for the pads. A note off ends the note on the track its note on went to, so changing the
  selected track or the mode with a key down leaves nothing hanging; two channels holding the same note on one track end it with the last key up. A full ring to the audio thread never costs a note off: offs and All Notes Off wait on the surface thread (up to 256) and go first when the ring has room; a note on or a controller is dropped instead. Note On with velocity 0 is a note off.
  On a MIDI track the keyboard plays external gear through KERN: the track's CHANNEL, PORT and the rest
  of the machine apply.
- **Controllers** turn what MIDI learn mapped them to ([36](36-midi-learn.md)): a Q-Link of the SOUND, FILTER or
  FX banks, a MASTER knob, a macro, a track's fader. Absolute values. While a pass records, a sweep is
  written as locks or lanes, as a Q-Link turn is; a sweep is one UNDO step. A controller nothing was learnt
  for falls back to the first version's fixed map: 71-94 turn the SOUND (71-78), FILTER (79-86) and FX (87-94)
  Q-Links of the track, on any channel; a learnt binding wins. With no binding either, CC 1 (mod wheel) and
  channel pressure are the track's pressure (the PRESSURE AMOUNT destination, [A106]) and CC 64 is the
  sustain pedal; MIDI CH limits SELECTED to one channel for those and the notes.
- **All Sound Off / All Notes Off** (120, 123) end the notes the channel holds. Changing MIDI IN, or
  RESET in SETTINGS, ends every note MIDI in holds.
- Not used yet: pitch bend, polyphonic pressure, program change. (SONG POSITION on the clock in is followed on CONTINUE: [39 §3](39-midi-timing.md#3-song-position-on-continue-sm5).)

**Open.**

| # | What | State |
|---|---|---|
| MI7 | Device run: a USB keyboard and one on the rear MIDI In, SELECTED and MULTI, THRU both ways, a keyboard unplugged with a key down [A93, A94] | Next (SM14) |
| MI8 | A channel filter for SELECTED (one device on a busy cable) | **Done** (MIDI CH, [36 §5](36-midi-learn.md#5-the-rest-of-midi-in)); a per-track input channel (the Force's 3.6 filters), instead of MULTI's fixed 16-track groups, stays an Idea |
| MI9 | Mod wheel and channel aftertouch to the track's pressure destination, sustain pedal as hold [A106] | **Done** ([36 §5](36-midi-learn.md#5-the-rest-of-midi-in)); pitch bend stays an Idea (ML8) |
| MI10 | The device's name on screen when a keyboard is found or lost; today only the surface log says | Idea |
| MI11 | THRU for SysEx and the clock, and a THRU that the MIDI machine's tracks do not double (a keyboard playing a MIDI track and THRU to the same synth sounds twice) | Idea |
