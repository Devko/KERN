# Spike: the surface without MPC (M1)

**Question.** With MPC stopped, does the surface MCU send pad, button and Q-Link input to a process that opens
its MIDI ports, with no start-up sequence and no keep-alive (A07, risk R2)? Which port and which message does
each control send (A08, A09, A11, A44)? Do the pad colour messages (single and batch), the "clear" message, the
button LED CCs and the OLED bitmaps work without MPC (A10, A12, A13)? Does a 60 Hz full pad repaint leave input
flowing (first look at A47)? See [ASSUMPTIONS.md](../../docs/concept/ASSUMPTIONS.md) and
[01 §5](../../docs/concept/01-target-platform.md#5-surface-usb-midi).

**Status.** Done 2026-12-12, in three runs and ten follow-up checks with the owner's go-ahead (S18 in
[docs/concept/README.md](../../docs/concept/README.md#sources); logs in `docs/concept/probe/surface-2026-12-12_*.txt`).
Left open: whether the partial window latched the OLEDs dark (see Answer). `load` and `budget` (A47, below) ran
2026-12-12 with the owner drumming; A47 is settled (see Answer). **Invasive**: it stops MPC for about 9 minutes (`run`), 5-8 minutes (`resume`) or 2 minutes
(`out`), and needs the owner's go-ahead for each run. Nothing is written to the eMMC.

## Files

- `surf.c`: `kern-surf`, built on the kernel's rawmidi ioctls (`<sound/asound.h>`) like `spikes/tone`, static, no
  libasound. It opens the three subdevices of the surface's rawmidi device (Public, Private, MIDI Port
  [V:S12 "ALSA"]) and prints every incoming message with a time stamp and the current prompt. `info` lists the
  rawmidi devices (reads only, safe with MPC running); `dump SECS` only listens; `run` is the guided session;
  `resume` is `run` from the named buttons onwards; `out` only the output tests; `check` the follow-up,
  whose yes/no questions the owner answers on two pads (top-left yes, top-right no), so the log holds the
  answers; `check2` the second follow-up (OLED page layout, a Q-Link value set by the host, the 60 Hz `65`
  repaint); `check3` the OLED shapes on Public with two controls; `check4` what the OLEDs need; `check5` a Q-Link touch; `check6` output sent once vs refreshed; `check7` OLEDs after a minute and a Q-Link touch; `check8` (a replay of `check`, never run); `check9` full-area OLEDs after the power cycle; `check10` raw patterns for photos; `check11` the bit-stream encoder; `load` input under full OLED and
  pad traffic (A47); `budget` the same at 1, 4, 8 and 16 OLED frames per second in all.
- `build.sh`: cross-compiles it with Ubuntu's `arm-linux-gnueabihf-gcc`, as for `kern-tone`.
- `surf.sh [run|resume|out|check|check2 ... check11|load|budget]`: the run on the device, the same pattern as `spikes/tone/m0b.sh`
  ([05 §8](../../docs/concept/05-dev-workflow.md#8-spikes)): it stops `acvs`, lists who holds the rawmidi device,
  runs `kern-surf`, and restarts `acvs` from an `EXIT` trap. Detached with `setsid`.

## Check 12: colour on the track rows (2026-12-13)

**Question.** How do the two button rows under the pads (0x60-0x67, 0x29-0x30) take a colour? In M1 the LED
CCs at 1 and 3 that light every other button left them dark; the owner: "they need colour like the pads". S10
names them COLUMN_PAD and MUTE_PAD. KERN lights the selected track and mute / solo state there (BACKLOG UI14)
and needs the message. `check12` sends, each followed by a yes / no question on the pads: (1) the LED CC with
values 5-127, read as a colour index; (2) the pads' `65` message with pad numbers 64-79; (3) the `65` message
with the buttons' notes as pad numbers (0x29-0x30 are also grid pads 41-48, which may light). Only the `65`
message and LED CCs go out, both MPC's own, on Public after the early clear. **Invasive**: MPC is stopped for
about 2 minutes, from a Force booted without the KERN card. **Answer** (run 2026-12-13, MPC stopped about 4 minutes,
the owner watching): the rows are RGB and take the pads' `65` message as pads 64-79: 64-71 the bottom row (0x29-0x30),
72-79 the row directly under the pads (0x60-0x67), left to right (owner: "blue 2nd and lowest red to yellow", red end
on the left). LED CCs never light them; values above 3 on their CC numbers light some other menu buttons instead.
The buttons' notes as pad numbers are no alias: they lit grid pads 41-48. KERN sends both rows in the pads' repaint
(`surface/force_map.hpp` `row_colour_index`, BACKLOG UI14).

## What `run` does

1. **Input, nothing sent** (about 7 minutes). The log prompts one step at a time, with 4 s warning: hands off
   for 10 s (unsolicited traffic, keep-alive); the 64 pads row by row from the top left; one pad held with
   changing pressure; the launch column; the two button rows below the pads; then the identity request on Public, and all button LEDs (CC 0-127 at value 3) and the
   pads (dim white) lit, first on Public, then on Private too, because without MPC the labels are hard to read
   (sent on Private alone, they stayed dark on 2026-12-12); nothing else is sent until the output tests; then 33 named
   buttons, pressed once
   each: each name waits for the press (skipped after 20 s), and the next name comes as soon as the button is
   released; then any other labelled
   button (the owner notes their names in order); each Q-Link touched, turned 3 clicks right and 3 left, again
   waiting for the touch, then recording 7 s; jog wheel; crossfader; the analog volume knobs (expected:
   nothing). After each step the log prints what arrived in first-seen order, which turns the presses into the
   map.
2. **Identity request** (`F0 7E 7F 06 01 F7`) on Public and Private, not on the rear DIN port. The reply is
   printed up to its version bytes; the rest, which may hold a serial number, is not printed. Then 10 s of pads
   and buttons again, to see whether input changes after the request.
3. **Output, on Public, then the same on Private** (about 50 s each). The owner watches and notes what is seen at each prompt: pads lit red
   one by one (one `65` message each; note the order); all pads green, then a gradient, through the 192-byte
   batch `64`; the "clear" message `62 00 01 02`; button LEDs, CC 0-127 at values 1, 2 and 3; each OLED white in
   turn, then stripes (their shape shows whether the 7-bit packing guess is right), then blank; a 60 Hz batch
   repaint for 10 s with write and drain times while the owner taps pads.

Only messages that MPC itself sends to the surface are sent (S4 via 01 §5), plus the standard identity request.
Nothing else is tried, and nothing concerns the authentication between Linux and the surface MCU, which is out
of scope.

## What `load` does (A47)

**Question.** Does full OLED and pad traffic delay pad and Q-Link input? A47 measured only the 60 Hz pad
repaint [V:S18]; OLED traffic was never sent at rate.

**Invasive**: MPC is stopped about 2.5-3 minutes (`surf.sh load`; the tool itself runs about 2.3 minutes); the
`EXIT` trap restarts `acvs`; worst case a power cycle (R22). Needs the owner's go-ahead
([05 §8](../../docs/concept/05-dev-workflow.md#8-spikes)). Status: run 2026-12-12, see Answer.

`budget` runs the same loop with seven 20 s phases: nothing sent, the pad repaint at 60 Hz, then the pad repaint
plus 1, 4, 8 and 16 full-area OLED frames per second in all (one OLED after another), and nothing sent again;
MPC stopped about 3 minutes.

All output on Public, after the identity request and 20 s past the early clear, as `check10` and `check11`.
OLEDs only as full-area frames (`id 0 31 0 127`, 599 bytes, encoded with `oled_encode`, A13); no partial
window (R22). Six phases of 18 s; the owner drums on the pads without a break from GO to LOAD DONE (hits, a pad
held about 1 s with changing pressure every few seconds, a Q-Link turned now and then):

| Phase | Output | Offered bytes/s |
|---|---|---|
| 0 baseline | none | 0 |
| 1 | `65` repaint of all 64 pads (264 bytes) at 60 Hz | 15 840 |
| 2 | pads 60 Hz, all 8 OLEDs at 10 Hz | 63 760 |
| 3 | pads 60 Hz, all 8 OLEDs at 30 Hz | 159 600 |
| 4 | pads 60 Hz, all 8 OLEDs at 60 Hz | 303 360 |
| 5 baseline | none (drift check of the drumming) | 0 |

Every frame differs from the previous one (a moving bar on each OLED, a moving column on the pads); the eight
OLED frames are spread over the period. At about 240 bytes per ms (A47's drain figure) phase 4 offers more than
the link carried then.

Output goes through a queue written without blocking, in the same poll loop that reads input, so a full kernel
buffer never keeps input from being read. A frame that would push the queue past 6000 bytes is skipped and
counted (coalesced, as KERN would). A phase stops early if the kernel buffer stays full for 200 ms at once, or
stalls of 20 ms or more add up to 200 ms. The queue holds whole messages only and is always written out, so
no message is cut. Per-message log lines are off from GO on; the table at the end is the result.

**Measured per phase**: bytes offered and sent per second; OLED and pad frames sent and skipped; `write()` time
(mean, max), `EAGAIN`; how long the kernel buffer was full (share of the phase, longest stall, stalls of 20 ms or
more); time until drained after the last frame (`SNDRV_RAWMIDI_IOCTL_DRAIN`); the loop's longest time outside
`poll` (how long input could wait on the tool itself). Input, time-stamped with `CLOCK_MONOTONIC` right after
`read()`: pad note-ons; pressure (polyphonic aftertouch) messages per second; Q-Link CCs; messages per `read()`;
the gap between two pressure messages of one held pad (p50, p90, p99, max; share under 5 ms, i.e. bunched, as
the MCU sends at most every 10 ms [V:S18]); the time from a note-on to its first pressure message. A last table
gives each phase's difference from phase 0.

**What it can measure**: write blocking, and the host-side arrival rate and timing of input under load,
relative to the baselines. Bunched or stretched pressure gaps, a longer note-on-to-pressure time or fewer
messages per second under load point to input delayed by output traffic.

**What it cannot measure**: absolute press-to-receive latency (no external reference such as a contact
microphone or a scope); what happens inside the MCU (whether it queues, drops or delays messages before they
reach USB); input lost before it reaches the host is seen only as a lower rate. The owner's drumming is not
repeatable, so every result is relative to the baselines, and phase 5 shows how much the drumming drifted.

## Running it

```sh
sh spikes/surface/build.sh                                   # in WSL or on Linux
ssh root@<force> 'cat > /tmp/kern-surf && chmod 755 /tmp/kern-surf' < spikes/surface/build/kern-surf
ssh root@<force> 'cat > /tmp/surf.sh' < spikes/surface/surf.sh
ssh root@<force> '/tmp/kern-surf info'                       # read-only check first, MPC keeps running
ssh root@<force> 'setsid sh /tmp/surf.sh run > /tmp/surf.log 2>&1 < /dev/null &'
ssh root@<force> 'tail -f /tmp/surf.log'                     # second window: the prompts; Ctrl-C when "done"
# a second session after the pads and button rows are mapped: surf.sh resume instead of run (about 5 minutes)
# A47 under load: surf.sh load (or budget) instead of run (MPC stopped about 3 minutes; drum from GO to LOAD DONE)
ssh root@<force> 'cat /tmp/surf.log' > surf-raw.txt
ssh root@<force> 'rm -f /tmp/kern-surf /tmp/surf.sh /tmp/surf.log'
```

Have the Force in front of you, a photo of the panel at hand, and a note for what you see during the output
steps. Before storing the log under `docs/concept/probe/`, check it for anything to redact (host name, serial
numbers); `kern-surf` prints none on purpose.

**How MPC comes back**: the `EXIT` trap runs `systemctl start acvs` however `kern-surf` ends, also after a crash or a
dropped SSH session. If that fails: `ssh root@<force> systemctl start acvs`, or
power-cycle the Force, which boots MPC as normal. MPC repaints the pads and LEDs itself when it starts.

## Answer

From the three runs of 2026-12-12 (MPC stopped each time, back within 7 s after each) and the owner's
observations; the full protocol table is in
[01 §5](../../docs/concept/01-target-platform.md#5-surface-usb-midi).

- **Input needs nothing from MPC** (A07, R2 retired): with nothing sent, every control arrived; nothing came
  unasked in 10 s; no keep-alive.
- **Nearly all input is on Public**, not Private (A08): pads on channel 10, notes 0x36-0x75 from the top left,
  row by row, with polyphonic aftertouch every 10 ms while held (A09); buttons, Q-Links, jog and crossfader on
  channel 1. Only PLAY, STOP and REC also send notes on Private (0x52, 0x51, 0x49), beside CCs 0x76, 0x75,
  0x77 on Public.
- **S10's numbers are right where S4 and S10 disagreed**: UNDO 0x43, DELETE 0x26, COPY 0x7A, SELECT 0x34,
  EDIT 0x25, SHIFT 0x31, TAP TEMPO 0x35, STEP SEQ 0x75, ARP 0x76, MUTE-CLIP STOP 0x5B-0x5E, STOP ALL 0x5F,
  cursor 0x70-0x73, Q-Link touch 0x53-0x5A, the two button rows 0x60-0x67 and 0x29-0x30. New: jog CC 0x64
  (1 / 127 per click), jog push 0x6F, crossfader CC 0x20 (absolute), and the Q-Link turn is an **absolute** CC
  (Q-Link 1: 0x10), not relative. The panel has no XYFX, METRONOME or OVERDUB button (A61).
- **Output works on Public at once, on Private only after an identity request or earlier Public output**
  (A12): LEDs sent on Private before either stayed dark twice; which one unlocks it was not separated. Single-pad colours, button LEDs and OLEDs light. Pad colour index 0 is the top-left pad.
- **Full pad repaint** (A10): S4's `64` message lit nothing in five forms; the single-pad message `65` with 64
  `<pad> <r> <g> <b>` entries (264 bytes) sets all pads at once.
- **LED values**: 1 dim and steady, 3 full and steady, 2 does not flash (the owner: "partially dim", many
  buttons dim but apparently not all alike).
- **Labels and Q-Links** (check): LAUNCH 0x74, LOAD 0x23, SAVE 0x24, ASSIGN A 0x7B, ASSIGN B 0x7C, – 0x37 and
  + 0x36 (named by the owner after the run); Q-Links 2-8 turn CCs 0x11-0x17, absolute like Q-Link 1's 0x10. The host can
  set the value: after CC 0x10 = 100 went out on both ports, Q-Link 1's next click gave 101 (check 2, one
  reading).
- **OLEDs** (A13): in check 1 a top band drawn in the first 128 bytes appeared; a left half and a left-edge
  line drawn as rows of 16 bytes did not, which fits a page layout (bytes are 8 pixels down a column). From
  check 2 on every OLED stayed dark, through checks 2-7 (page-layout shapes, all white, sent once or every
  500 ms, on Private and on Public, after waits, the LED sweep, `64` messages, a Q-Link touch). Then the owner
  found the OLEDs dark in MPC too; after a full power cycle of the Force they worked again in MPC. So a message
  latched the displays dark in a state that MPC restarts do not reset. Prime suspect: the partial-window OLED
  message (`F0 47 00 40 0B 01 18 <04 00 1F 60 7F>`, 147 packed bytes, Q-Link 5, x 96-127), first sent in check
  2 together with the first images that stayed dark, again in check 3 and by KERN's 12:52 and 13:19 runs (dirty
  rectangles; full-area only since 13:27). The OLED results of checks 2-7 are void. After the power cycle, check 9 sent full-area frames only, on
  Public, 20 s after the start: all eight OLEDs white, and a left half, a line along page 0 with bit 0, the same
  with bit 7, and a left-edge column all appeared, but the "thin" lines were not one-pixel lines: "not pixel perfect but more a bit
  muschi" (owner). So the coarse shapes fit a page layout, the pixel detail does not yet; and both lines looked
  to be at the top, though one should be 7 pixels lower. Check 10 held eight raw patterns for
  photos (`F0 47 00 40 0B 04 4F 00 00 1F 00 7F` + 586 data bytes as given): byte 0 = 0x01 lit one pixel at the
  top-left; 0x7F a 7-pixel vertical line; bytes 0-7 = 0x7F a 7x8 block; the first 73 bytes 0x7F the left half
  of the top page (511 pixels); every byte 0x01 or 0x40 diagonal stripes over the whole screen. So **the 7 data
  bits of each MIDI byte form one continuous bit stream** (4096 bits, 586 bytes), regrouped into 8-pixel page
  bytes, page 0 columns 0-127 first. The 7-in-8 packing used so far lands per group of 7 bytes but shuffles the
  bits inside it. `check11` draws one shape in the four variants of the two open bit orders (MIDI byte LSB or
  MSB first; page rows top-down or bottom-up). Check 11 (photos): only the variant with both orders reversed was
  sharp. So: **SSD1306 page bytes (bit 0 = top row), their bits concatenated most significant first and cut into
  7-bit MIDI bytes most significant first**; stream bit k is pixel x = (k / 8) mod 128, y = 8 (k / 1024) + 7 - k
  mod 8, in MIDI byte k / 7, bit 6 - k mod 7 (`oled_encode` in `surf.c`, tested on the PC). Q-Links 5-8, drawn
  in the first variant, were hatched as expected; the left half was white.
- **60 Hz flood** (A47): with the `65` repaint (check 2), 600 frames of 264 bytes on Private: write 76 us mean
  (at most 112), drain 1.10 ms mean (at most 1.34), no `EAGAIN`; pad notes and pressure kept arriving, and the
  owner saw the bar move smoothly and the pads feel normal. Run 2's flood used the `64` message, which lights
  nothing.
- **Identity**: answered on Public and Private: Akai, family 0x0040, model 0x0019.

MATRIX is 0x03: its two 0x0B readings were probably MIXER, pressed by mistake (owner). - **Load** (A47, `load` and `budget`, the owner drumming throughout): the link carries about 53 KB/s
  sustained. Full-area OLED frames at 80-480 per second in all kept the kernel buffer full 96-100 % of the time
  and cut pad pressure from 122-215 to 1-6 messages per second; note-on to first pressure rose from about 72 to
  about 120 ms. With the pad repaint at 60 Hz plus 1, 4, 8 or 16 OLED frames per second in all (16-25 KB/s) the
  buffer was never full, pressure kept its rate, and note-on to first pressure stayed at 75-76 ms median (90th
  percentile 81 ms with pads alone, 85 at 8 per second, 93 at 16). Budget for KERN: OLEDs on change only, at
  most 8 frames per second in all. Q-Links were not turned in either run. Absolute latency needs an external
  reference.

Open: whether the partial window latched the OLEDs dark (R22).

**What changed in the tool during the runs** (spike 1 to 3): the named buttons were 3 s slots, too fast to find
unlit buttons, so each name now waits for the press and moves on at its release (skip after 20 s); the
Q-Links wait for the touch, then record 7 s; `resume` repeats `run` from the named buttons; before the named
buttons the tool sends the identity request and lights the LEDs and pads, first on Public, then on Private;
the output tests run on Public, then on Private; `check` and `check2` to `check11` were added for the follow-ups.
