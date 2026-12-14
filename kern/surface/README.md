# kern/surface

The Force panel's MIDI protocol (`force_protocol.*`, numbers in `force_map.hpp`), the shadow diff to
pad colours / LEDs / OLEDs, the OLED font and drawing, and the surface runtime that runs a control map
(`personalities/step`). `kern-vsurface` speaks the same messages on the desktop.

## M1 result (S18) in kern

Source: the M1 runs of `spikes/surface` (2026-12-12), raw logs `docs/concept/probe/surface-2026-12-12_*.txt`,
summary in `spikes/surface/README.md` (Answer) and 01 §5. Every entry of `force_map.hpp` is tagged
`[V:S18]` or names its open assumption.

| Control | Measured [V:S18] | In kern |
|---|---|---|
| Ports | All input on Public; Private only duplicates PLAY / STOP / REC; output lights on both | `kInputPort = kOutputPort = Public`; the decoder reads all three ports |
| Pads | ch 10, notes 0x36 (top left) .. 0x75, Note Off `89 nn 00`, poly aftertouch from ~72 ms, every 10 ms | unchanged |
| Buttons | `90 nn 7F` / `90 nn 00`, ch 1; S10's numbers | `kButtons`; METRONOME and OVERDUB removed (no such buttons, A61); XYFX `kNone` |
| Further buttons | 0x74, 0x7B, 0x7C, 0x37, 0x36, 0x23, 0x24 (S10: LAUNCH, ASSIGN A / B, -, +, LOAD, SAVE; which is which A11) | `LaunchMode`, `AssignA/B`, `Minus`, `Plus`, `Load`, `Save` |
| Transport | CC 0x76 / 0x75 / 0x77 on Public **and** notes 0x52 / 0x51 / 0x49 on Private per press | Public CC taken, Private note dropped (`duplicates()`): one stream keeps the order against pads and chords; dropping by port cannot double-fire |
| Q-Links | touch 0x53-0x5A (release = Note Off); turn = **absolute** CC 0x10 (Q-Link 1; 0x11-0x17 A11) | decoder converts to relative Turn deltas (below) |
| Jog | CC 0x64, 1 = right, 127 = left, one per click; push 0x6F | `kJogCc = 0x64` (0x60 is a track-row note) |
| Crossfader | CC 0x20, absolute | `kCrossfaderCc = 0x20` |
| Pad colour | single `65` lit pads on both ports; batch `64` lit nothing (A10) | singles only, `kFrameBudget` per frame |
| LEDs | CC = button note, bright and dim told apart; values A12 | 0 / 1 / 3; transport LEDs on 0x52 / 0x51 / 0x49 (A12) |
| OLEDs | `0B` full-area frame, 586-byte bit stream (spike checks 10-11, A13 settled) | any change resends the whole display (599 bytes), at most `kOledFramesPerSec` (4) frames/s for all 8 together (A47: OLED traffic starved pad pressure); partial windows never sent (they left OLEDs dark until a power cycle) |
| Identity | answered on Public and Private: Akai, family 0x40, model 0x19 | sent at start-up and on every reopen; output held until the reply (300 ms max), since every lit output in S18 followed a request (A12) |

**Q-Link absolute -> relative** (`ForceInputDecoder`, `fmap::qlink_delta`). Per Q-Link the last value is kept;
the difference to the new one, read the short way round the 7-bit circle (-63..+64), is the Turn delta.
The first value after start, and after a reconnect (`SurfaceCore::port_opened` -> `reset_references`),
only sets the reference: one message's 1-3 steps are lost, nothing jumps. 127 -> 0 reads as +1 in case the
MCU wraps; if it stops at the ends instead (S18's turn ended at exactly 0), turning further sends nothing
and KERN cannot see it (A11). A repeat is a delta of 0. The virtual surface keeps absolute values like the
MCU and repeats the current value before each move, so a kern-engine started after it never swallows a turn.

**Output budget (A47).** A full pad repaint is one 0x65 message of 264 bytes. S18 drained 200-byte writes in 0.87 ms
(~230 KB/s) at 60 Hz with pad input unharmed. KERN sends at most 1024 bytes per 60 Hz frame (61 KB/s,
~4.5 ms of link time): all pads plus all LEDs fit in one frame, whole OLED frames (599 bytes) take the rest, at most 4 per second in total [A47],
so a full OLED repaint (~4.8 KB) takes about 2 s. Spike check 12 measured the link saturating near 53 KB/s. Pads resume where a cut frame stopped and
OLEDs rotate, so nothing starves; changes between frames coalesce to the latest state. Whether the MCU
keeps up with 1 KB per frame is not measured (A47).

## Run 1 result for kern (superseded by S18 where they differ)


Source: the first device run of `spikes/surface` (2026-12-12, `run` mode, stopped at OVERDUB). Raw
log `surf-raw-2026-12-12-run1.txt` with the spike's README; `docs/concept` and `spikes/` are owned
elsewhere and are not changed here.

**Settled.** With MPC stopped, the surface sends input to a process holding its rawmidi ports with no
start-up message and no keep-alive: 10 s idle showed no traffic (A07 settled, risk R2 retired).

| Control | Measured | Used in `force_map.hpp` |
|---|---|---|
| Input port | Public (subdevice 0) for everything seen | `kInputPort = kPortPublic` (was Private) |
| Pads | ch 10; notes 0x36 top left .. 0x75 bottom right, row by row; Note Off `89 nn 00` | unchanged numbers, now "measured run 1" (A08) |
| Pad velocity | 127 on every firm press (66 of 66); 1..87 only on glancing touches | velocity passed through by default (below) |
| Pad pressure | poly aftertouch `A9 nn pp`, first value 67-77 ms after the Note On (median 72), then every 10 ms on change; a 0 before the Note Off | `kAftertouchOnsetMs`, `kAftertouchPeriodMs` (A09) |
| Launch column | ch 1 notes 0x38-0x3F, top to bottom | LAUNCH 1-8 measured (A11 for 6-8 settled) |
| Row directly below the pads | ch 1 notes 0x60-0x67 | track select (role assumed, A44) |
| Next row down | ch 1 notes 0x29-0x30 | assign row MUTE/SOLO/REC ARM/CLIP STOP (role assumed, A44) |
| Button release | Note On velocity 0 (`90 nn 00`), not Note Off | the virtual surface now sends the same |

**Assumed, and why.** The two rows' roles follow S10's names ("column pads" = track select, "mute
pads" = the function row) and the Force's panel as 08 §2 describes it: the MUTE / SOLO / REC ARM /
CLIP STOP buttons sit beside the bottom row, so the bottom row is the one they assign. Run 2 with a
photo confirms or swaps the two (one line each in `force_map.hpp`).

**Inconclusive.** Named buttons: prompt KNOBS got 0x00, MATRIX got 0x01 and 0x02, NOTE got 0x0B,
NAVIGATE and MENU nothing; read as one prompt late this matches S4/S10 for NAVIGATE KNOBS MENU, but
0x0B (S10's MIXER) under NOTE does not fit. Unprompted after LAUNCH 8: 0x05 (S10 MASTER) and 0x5F
(S10 STOP ALL). The table keeps S4/S10 for all named buttons until run 2. Still pending: Q-Links
(turn, touch), jog, crossfader, all output (pad colours, batch, LEDs, OLEDs: A10, A12, A13, A44).

## What changed in kern

- `force_map.hpp`: every entry tagged "measured run 1" or with its remaining assumption; input on
  Public; aftertouch timing constants. `force_protocol.cpp`: the virtual surface's button release
  is `90 nn 00` as on the hardware. `tests/test_surface_protocol.cpp`: byte sequences from the log
  replayed through the decoder.
- **Velocity** (`personalities/step/step_map.cpp`, `pad_velocity`). The Note On velocity is real
  but saturates; the dynamics are in the aftertouch, which starts ~72 ms late. Deriving velocity
  from the first 10-20 ms of aftertouch would delay every note by ~85-90 ms against the pad-to-sound
  target of under 6 ms (08 §8, A36), so it is not offered. Default: the pad's own velocity (zero
  added latency; firm = 127, glancing = quiet). NOTE held + Q-Link 4: a fixed velocity (127, 110,
  96, 80, 64) instead.
- **Pressure as a performance control** (`engine/pressure.*`, `Cmd::PadPressure`,
  `Cmd::SetPressureAmount`). Key pads (NOTE mode, the STEP keys rows) move the selected track's
  CUTOFF by a per-track amount (default +40 % of the knob, NOTE held + Q-Link 5, -100..+100 %); a
  chord follows the hardest finger. While a beat repeat (LAUNCH 6-8) is held, a held key or XY pad's
  pressure sets how much of the loop is heard against the live master. Step pads ignore pressure.
  The map sends only changes; the engine smooths (one-pole per block, 12 ms rise, 30 ms fall; the
  repeat level ramps per sample), so the 10 ms staircase of the aftertouch does not zip. Residual:
  CUTOFF reaches the machines as a 0..127 byte, so the finest step is one byte (about a semitone of
  cutoff), as for a knob turn. Amounts are live state, not yet saved with the project.
- `kern-vsurface`: dragging on a held pad sends aftertouch (top of the pad = 127), so pressure can
  be played on the desktop.
