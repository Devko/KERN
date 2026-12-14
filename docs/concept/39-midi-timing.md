# 37: MIDI timing and tidy-up (SM5, SM10, SM11, SM12)

Read after [16](16-midi-machine.md). On 2026-12-14 the backlog's MIDI timing rows were built: MIDI notes and the
clock leave late enough to land with KERN's audio (SM12, SM5's offset), SONG POSITION is followed on CONTINUE
(SM5), the gear's notes end when KERN exits (SM10), and a MIDI track's VOLUME and the performance mixer's mute bus
reach the gear (SM11). Nothing here has run on the Force: the timing rests on [A109] and [A110]. Paths without a
folder are relative to `kern/`.

## 1. Why a delay

KERN's audio leaves the DAC about one output buffer after the audio thread made it (BUFFER, 128 x 3 is 384
frames, 8.7 ms at 44.1 kHz). A MIDI message made in the same block leaves within a millisecond of it ([16 §5](16-midi-machine.md#5-ports)),
so a synth on a MIDI track sounds that much ahead of a KERN kick on the same step, and a drum machine following
KERN's clock sits ahead of KERN's audio the same way [A109].

Two rig settings (MENU > SETTINGS > MIDI, Q7 and Q8; kept in `session.cfg` as `midi_delay=` and `midi_offset=`):

| Row | Values | Does |
|---|---|---|
| MIDI DELAY | AUTO (default), 0 MS to 40 MS in 2 ms steps | How long the MIDI machines' messages wait before they are sent: notes, controllers, program, bend, CC 7. AUTO is the output buffer this start opened (the device's period times periods; no device, as in tests and the simulator, no delay) |
| CLK OFFSET (CLOCK OFFSET in this document; 11 characters fit the OLED) | -20 MS to +20 MS in 1 ms steps, 0 MS default | The clock, START, CONTINUE, STOP and SONG POSITION go MIDI DELAY plus this much later (never earlier than at once). For a drum machine that sits early or late against its own audio |

`core/midi_timing.hpp` has the arithmetic (`delay_frames`), `engine/midi_delay.cpp` the line.

## 2. How it works

Every message of the MIDI machines and of the clock goes through `Engine::midi_emit` into one of two lines of 256
messages (notes, clock), stamped with the frame it falls due at. At the end of each block `midi_release` sends what
is due to `Engine::midi_out` in order. Two lines, so the clock's offset cannot reorder a note against another note;
within a line the order sent is the order out, even when the delay is lowered while messages wait (they wait for
the ones before them). A full line sends its oldest message at once rather than drop one.

Accuracy: a message leaves at the end of the block it falls due in (up to a block, 1.5 to 3 ms, after its exact
place), then within about 1 ms on the surface thread. This is for aligning two things a few milliseconds apart,
not for sample accuracy [A109].

Not delayed: MIDI THRU ([16 §8](16-midi-machine.md#8-midi-in); it copies a keyboard as it plays), the panic (STOP
twice: what waits is sent first, so the All Notes Off ends it, then the panic's messages go at once) and the exit's Note Offs (§4).
The delay does not apply to the clock coming in: FOLLOW reads it as stamped.

## 3. SONG POSITION on CONTINUE (SM5)

In FOLLOW and FOLLOW+SEND, a SONG POSITION that arrives while KERN is stopped is kept; the CONTINUE after it
starts KERN there: the song's tick is the position times 24 (a MIDI beat is a sixteenth, 24 ticks), and the pattern
starts at step position mod its length. START forgets a position waiting; a CONTINUE with none plays on from where
KERN stopped, as before; a position that arrives while KERN plays is not followed (the other device relocating
mid-play would need a seek that keeps the sound, which is not built). A chain of patterns is not walked: the
position is taken inside the pattern that plays (open item MT3) [A110].

## 4. Note Offs at exit (SM10)

`kern-engine` asks the audio thread (`Engine::midi_exit_request`) to end every note a MIDI track holds before it
stops the surface thread; the audio thread does it at its next block, sends the Note Offs at once (what waited its
delay goes first) and sends no Note On after. The surface thread then gets up to 100 ms to empty its output queues
before the ports close. A crash, a power cut or the card pulled still leaves the gear's notes to it; STOP twice
(or the gear's own panic) ends them.

## 5. VOLUME and the mute bus (SM11)

- **VOLUME is CC 7.** A MIDI track's VOLUME (FILTER bank, the mixer's fader) is sent as Controller 7 on the
  track's channel and port: the fader's 0.7071 default is 100 (what most gear starts at), 0 is 0, the top of the
  fader 127 (`mach::volume_cc`). A track whose VOLUME was never touched sends nothing, as before; the first change
  sends CC 7, a project that opens with another volume sends it, the rate limit is 5 ms like every control. After a new
  channel or port, or picking the machine, the gear is taken to be at 100: CC 7 goes out only if VOLUME differs. A mute does not send CC 7 0: it ends the notes (§3 of 16).
- **The mute bus ends MIDI notes.** The performance mixer's MUTE BUS (the fader scale) shuts MIDI tracks too when
  it is all but closed: below 0.05 (-26 dB of the faders) their held notes end and no new one plays; they play again
  at 0.1 (-20 dB), so a ride does not chatter. Between, they play as they were.

## 6. Open

| # | What | State |
|---|---|---|
| MT1 | Device run: MIDI loopback (a MIDI track and a KERN kick on the same steps into one recorder): the offset of AUTO at 128 x 3, 64 x 3, and how it spreads over 200 hits [A109]; a drum machine on SEND and FOLLOW with CLK OFFSET [A110] | Next (with SM9, MI1) |
| MT2 | The mute bus scales CC 7 with the bus (a fade the gear can follow) instead of an on/off at -26 dB | Idea |
| MT3 | SONG POSITION through a chain (walk the slots), and a relocation while playing | Idea |
| MT4 | MIDI THRU delayed to match the notes it doubles (MI11) | Idea |
| MT5 | CLK OFFSET on the clock in (a phase for FOLLOW) | Idea |

Tests: `tests/test_engine_midi_timing.cpp` (the arithmetic, the rows and the rig, delay by blocks, order, the
clock and its offset, the panic not waiting, the exit, CC 7 and the mute bus, `session.cfg`), `tests/test_engine_midiclock.cpp`
(`test_follow_spp`).
