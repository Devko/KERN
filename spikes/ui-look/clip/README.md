# Spike: ui-look / clip (the screens of KERN CLIP)

**Question.** What should the screens of [KERN CLIP](../../../docs/concept/03-personalities.md#4-kern-clip)
look like in "Graphite & Light", so that the clip matrix, its live states, a held clip, the clip editors and
the overview read from a metre away, map 1:1 onto the pads, the LAUNCH column, the track rows and the Q-Link
OLEDs, and feel continuous with KERN STEP ([08 §1](../../../docs/concept/08-interaction-model.md#1-goals),
goal 3)?

**Answer (2026-12-12, waiting for the owner's review).** Nine HTML mocks at 1280 x 800 with the kern-ui
geometry (header 56 px with the round-2 mode pill and launch-quantize chip, main 632 px, Q-Link strip 112 px
with the next-action band). The session page is the pads: 8 track columns x 8 scene rows, slot for slot,
with the LAUNCH column on the right and the track row below. A clip has nine states, told by brightness on
the pads and by light, amber and red on the screen. Holding a clip (G1) turns the Q-Links into that clip's
settings and raises a knob-aligned panel, as a held step does in STEP. A STEP project opens in CLIP with
pattern An as scene n on the same pad row. No kern-ui code; the decisions below need the owner's OK before
anything is built.

Throwaway, like the parent spike: the HTML uses only effects NanoVG has (gradients, rounded rects, strokes,
blur glow). The OLED renders are 1-bit approximations with a system font, not the surface's 6x13 font.

```sh
PREFIX=clip- PLAYWRIGHT=/opt/node-tools/node_modules/playwright CHROME=/usr/bin/google-chrome \
  node spikes/ui-look/shot.js ~/shots clip/matrix clip/live clip/scene clip/held clip/edit clip/audio \
  clip/overview clip/states clip/from-step
```

`shot.js` gained `PREFIX` (default `look-`) and names the file after the page's base name, so pages in
subfolders render. `clip.js` holds the data and builders shared by the pages (header, strip, matrix,
slot, countdown ring, pad grid, OLED).

## Mocks

| Page | PNG | Shows |
|---|---|---|
| `matrix.html` | `clip-matrix.png` | Home: scene 2 GROOVE plays, LEAD plays a clip of scene 3; HATS muted, VOX armed (red rings on its empty slots); BASS selected; track row on CLIP STOP; strip on BASS · SOUND |
| `live.html` | `clip-live.png` | One frame 3 beats before the line: the DROP row playing, BASS queued to WOBBLE 2 (amber, ring), LOOP stopping at the line (stop square, track-row button amber), VOX recording a new clip (red, REC badge in the mode pill, red top line, REC prompt); Q chip counts 2 |
| `scene.html` | `clip-scene.png` | LAUNCH 6 pressed: DROP 2's slots queued (NEXT), the scene cell counts down "AT BAR 41"; CHORDS has no clip in DROP 2, so its playing clip is marked to stop; Q chip counts 8 |
| `held.html` | `clip-held.png` | BASS ROOT held (G1): the slot lifts with a white ring, the band grows into a panel aligned with the knobs (length and loop over the notes, launch Q override, launch mode, follow action), strip on the CLIP bank with inverted names, Q3 turning |
| `edit.html` | `clip-edit.png` | Note clip editor (STEP SEQ or EDIT): piano roll of BASS WOBBLE, scale rows, the pads' window (steps 1-32) as the white frame, steps 9 and 13 held on the pads (white notes), velocity and automation lanes, TRIG bank |
| `audio.html` | `clip-audio.png` | Sample clip editor: LOOP AMEN in SLICE mode, 16 slices on the waveform, the slice sequence (which slice each step plays), step 7 held with slice 11 in the hand, the pad layout, SAMPLE bank |
| `overview.html` | `clip-overview.png` | NAVIGATE held (peek): 16 tracks x 24 scenes, the pads' window as the white frame, the pads as blocks (one pad = one 8 x 8 block), arrows and peek explained |
| `states.html` | `clip-states.png` | Board: the nine slot states with their pad colour, one clip over time (tap, wait, the line, playing, CLIP STOP, stops), the pads of frame 2a, the held clip's OLEDs |
| `from-step.html` | `clip-from-step.png` | Board: a STEP project opened in CLIP; STEP's CLIP-mode pads next to CLIP's session; what becomes what |

Contact sheet: `~/shots/clip-contact.png` (made with PIL from the nine PNGs; not in the repo).

## Decisions in the mocks

1. **The session page is the pads.** Eight columns of 126 px, eight rows of 58 px; column n is track n of
   the bank (track select n and track-row button n), row n is scene n (LAUNCH n). No zoom or scroll on this
   page: other banks come with the arrows (whole banks, [08 §4](../../../docs/concept/08-interaction-model.md#4-global-assignments)),
   and the whole session is NAVIGATE's. The header of the scene column says which window the pads address
   (`PADS T1-8 · S1-8`).
2. **A slot is a slab, an empty slot a recess.** The slab carries the clip's name (14 px), its length or
   position (`3.3/4` = bar 3, beat 3 of 4 bars), a thumbnail (drum hits, note bars or the waveform) and the
   track hue as its left edge. Names are capped at 8 characters, as STEP's pattern names.
3. **Playing = light sweeping the slab.** The slab is tinted in the hue, brighter left of the playhead
   beam, with a progress bar along the bottom and the hit under the beam white-hot. Tint, not a full fill,
   because a whole row plays at once: eight fully lit slabs would drown the amber and red marks.
4. **Queued, stopping, recording.** Queued to play: amber outline and tint, and a ring with one segment per
   beat to the line (the NOW/NEXT ring of PERFORM, small). Queued by a scene launch: NEXT instead of the
   ring; the scene cell carries the one countdown. Queued to stop: a stop square with the beats left, and
   the track-row button turns amber. Recording: red outline and fill, REC tag, a red progress bar; red
   nowhere else but the armed track's empty slots (a red ring) and the REC badge, as in STEP.
5. **Scenes on the right, the track row below**, where the LAUNCH column and the assign row sit on the
   panel. A playing scene is lit in its colour, a queued one amber with its countdown and the bar it lands
   on. The track row shows the current function (CLIP STOP: lit where a clip plays) and a small selector of
   the four functions.
6. **Track headers** carry the hue bar (glows while the track plays), the number, the name, the machine,
   M / S / armed badges and a vertical meter. The selected track gets the white hand frame and a
   `SELECTED` tab, as the lanes in PERFORM.
7. **A held clip raises a panel over the lower rows**, aligned with the knobs: Q1-Q3 (length, loop start,
   loop length) over a ruler with the loop region in white, Q4 launch quantize with the project value
   beside it, Q5 launch mode, Q6-Q8 follow action as "this clip → next clip, after 2 loops, 75 %". It is
   STEP's held-step TRIG panel in CLIP's terms: the eye reads up from a knob to what it changes.
8. **The editor shows where the pads are.** The white frame on the piano roll is the 32 steps on pad rows
   1-4; the keys the pads play (rows 5-8) are marked on the keyboard; held step pads turn their notes
   white. The same on the sample editor: slices are the keys.
9. **Overview as blocks.** NAVIGATE shows the whole session in miniature with the pads' window as the
   white frame; on the pads each pad is one 8 x 8 block. Same frame, same tag as STEP's NAVIGATE mock.
10. **Header.** `KERN` with `CLIP` under it (the personality, [08 §7](../../../docs/concept/08-interaction-model.md#7-the-touchscreen));
    the two-line mode pill (CLIP / LAUNCH CLIPS); tabs SESSION, EDIT, SOUND, MIXER, ARRANGE; the
    launch-quantize chip with its amber count and fill, unchanged from STEP.

## Screen, pads, OLEDs

| Thing | Screen | Pads and buttons | OLEDs |
|---|---|---|---|
| Track n of the bank | Column n, header with hue, name, meter | Pad column n; track select n; track-row button n | - |
| Scene n of the bank | Row n; scene cell n on the right | Pad row n; LAUNCH n | - |
| Empty slot | Recess, a dash | Off | - |
| Empty slot, armed track | Recess, red ring | Dim red (proposal) | - |
| Stopped clip | Slab, hue edge | Dim, clip colour | - |
| Playing clip | Light to the playhead, progress | Full | - |
| Queued to play | Amber outline, beats-left ring | Pulse dim to full (the Force flashes both queued states [V:S14 p.106]; opposite pulses as [10 §2.1](../../../docs/concept/10-force-workflow-study.md#21-clip-launch-and-the-matrix) proposes) | - |
| Queued to stop | Stop square, beats left | Pulse full to dim | - |
| Recording | Red slab, REC | Fast red flash | - |
| Held clip (G1) | Lifted, white ring; panel | White | Header inverted, tag CLIP |
| Selected clip | Thin white line | No change (one colour per pad) | Q-Links follow it |
| Pads' window | `PADS T1-8 · S1-8`; white frame in NAVIGATE | Arrows move it by banks | - |
| Q-Link n | Strip cell n; in the held panel, column n | Q-Link n | Name, value, bar or pips |
| Track-row function | Row under the columns; selector bottom right | MUTE, SOLO, REC ARM, CLIP STOP | - |

The launch-quantize count (header chip) counts every slot and scene waiting for the line.

## Gestures reused from STEP

| Gesture | KERN STEP (bindings today) | KERN CLIP (mocks) |
|---|---|---|
| Tap a pad in CLIP mode | Queue the pattern at the line | Launch the clip at the line |
| SHIFT + pad | Switch the pattern now | Launch the clip now |
| Hold a target + Q-Link (G1) | Step: lock; pattern: (jog = colour) | Clip: its settings (CLIP bank); jog = colour |
| DELETE + pad (G5) | Clear the step / pattern, red flash | Clear the clip, red flash and collapse |
| COPY + source + destinations (G6) | Step, track, pattern; white ghost flies, lands | Clip to slots; COPY + LAUNCH n + LAUNCH m duplicates a scene ([10 §2.2](../../../docs/concept/10-force-workflow-study.md#22-scene-launch)) |
| SELECT + pad (G7) | Hold the pattern silently | Select the clip without launching [V:S14 p.43] |
| EDIT (G8) | Selected track's sound page | Selected clip's editor (piano roll or sample) |
| Hold EDIT + track select | Track settings | Track settings |
| SHIFT + track select | Launch quantize (printed values [A63]) | Same |
| NAVIGATE / hold NAVIGATE | Chain / peek | Session overview / peek, release returns with the new window |
| Arrows | Track banks | Track banks (left, right), scene banks (up, down) |
| STEP SEQ, held step + key | 32 steps + keys; note lock | Same layout on the selected clip; held step + slice pad = slice |
| STOP ALL | Every track stops at the line | Every clip stops at the line [V:S14 p.14] |
| Track row | MUTE default; CLIP STOP stops a track until the next pattern | CLIP STOP default; stops the track's clip at the line |
| REC | Record into the pattern; red badge, red line | Record a new clip on an armed track or overdub; same badge and line |

## Motion (proposed additions to the DESIGN.md motion table)

| What | How |
|---|---|
| Clip playing | Light sweeps the slab to the playhead beam; on the loop wrap the sweep restarts from the left edge with a short flash of the edge (decay, tau 60 ms) |
| Clip queued | Amber outline at once; the slot pulses on the beat; the ring drains with the UI clock, as the NEXT ring |
| Clip lands | On the UI clock's frame nearest the line: the slab scales 1.12 -> 1 (under-damped, the pattern-lands spring), a ring of light bursts from it, the amber fades |
| Clip stops | At the line the light drains out of the slab (decay, about 180 ms); the stop square shrinks into the slot |
| Scene launch | The scene cell turns amber with its ring; at the line the whole row lands left to right (12 ms stagger, as a lane paste), the old row's light drains |
| Held clip | Slot lifts 3 px with the white ring (as a held step); the panel rises from the band (under-damped spring, as the held-step panel); release drops it |
| Recording | Red slab, the take's content draws in as it is played; REC badge and top line pulse on the beat (as in STEP) |
| NAVIGATE peek | The page slides 20 % and cross-fades (`motion.mode.peek_slide`); the window frame springs to the block pressed (`motion.spring.hand`) |

## Open questions for the owner

1. **A launched scene with an empty slot: does that track stop?** Recommendation: yes, it stops at the line
   (mock 2b). Then a scene row is a snapshot: what you see in the row is what you hear. The alternative
   (the track keeps playing) makes the result depend on what played before.
2. **Tap on a playing clip.** Recommendation: the clip's launch mode decides, default TRIGGER (restart at
   the line); stopping is the track row's job (CLIP STOP). The Force has Trigger and Toggle per clip
   [V:S14 p.105]; 03 adds Gate.
3. **Does a tap launch and select?** Recommendation: yes, launch and select (Q-Links and EDIT follow what
   you just launched); SELECT + pad selects without launching (G7). The Force has this as an option
   [V:S14 p.43]; a fixed rule is one thing less to set.
4. **MATRIX and CLIP in KERN CLIP.** 03 calls the home "MATRIX / CLIP", and 08 §1 goal 5 says MATRIX always
   leads home. Recommendation: both buttons show the session (pill "CLIP / LAUNCH CLIPS" either way); no
   multi-track step view in CLIP's MVP.
5. **The CLIP Q-Link bank.** 03's bank 1 (length, loop start, loop length, transpose, velocity scale,
   quantize, launch mode, follow action) has no launch-quantize override and no follow-action timing or
   chance. Recommendation: CLIP bank = LENGTH, LOOP AT, LOOP LEN, LAUNCH Q, MODE, FOLLOW, AFTER, CHANCE
   (mock 3); TRANSPOSE, VELO SCALE and QUANTIZE move to a NOTES bank; with steps held in the editor the TRIG
   bank of STEP, unchanged.
6. **Scenes get a name and a colour.** 03's data model has none. Recommendation: yes, eight characters and
   a palette colour, as STEP's patterns; that is what makes the STEP import read naturally (mock 6).
7. **Clip colour.** Recommendation: a new clip takes its track's hue; recolouring (hold + jog, as a STEP
   pattern) changes the pad and the slab's fill, but the slab edge keeps the track hue, so a column always
   reads as one track.
8. **An armed track's empty slots on the pads.** 03 says "off empty". Recommendation: dim red, so a player
   sees where a tap records without the screen (screen-covered task: "record four 4-bar clips").
9. **Recording length.** Recommendation: open-ended by default (a tap on the recording slot closes it at
   the next bar and loops it; a scene launch also ends it, [10 §2.14](../../../docs/concept/10-force-workflow-study.md#214-recording-overdub-capture));
   a fixed length from SHIFT + REC or the printed default clip length on the track row's SHIFT labels [A63].
10. **The editor's page.** Recommendation: STEP SEQ in CLIP shows the editor of the selected clip with the
    pad window (screen follows hardware, as NOTE shows STEP's step page); EDIT opens the same editor and
    leaves the pads as they are.
11. **Pad rows 7-8 in a sliced sample clip** (16 slices fill rows 5-6). Recommendation: leave them dark in
    the MVP; 32 slices use them.
12. **LAUNCH LEDs.** The mocks draw the playing scene's button in the scene colour. Whether the LAUNCH
    column's LEDs take colours is not measured; if they are single-colour, lit = playing and blink =
    queued.
13. **Tab names.** SESSION, EDIT, SOUND, MIXER, ARRANGE (STEP has PERFORM, STEP, SOUND, MIXER, CHAIN).
    Recommendation: keep; none collides with a printed button name except EDIT, which opens that page.

## Proposed changes to 03 and 08 (not made here)

- [03 §4](../../../docs/concept/03-personalities.md#4-kern-clip) data model: scene name and colour;
  clip launch-quantize override (08 §4 already says a clip may override it); follow action with "after n
  loops" and a chance.
- 03 §4 Q-Links: the CLIP bank as in question 5, a NOTES bank, the TRIG bank with steps held; a SAMPLE
  bank for sample clips (start, pitch, mode, slices, attack, decay, gain).
- 03 §4 matrix modes: "off empty" becomes "off empty, dim red on an armed track"; queued-to-stop pulses
  full to dim (doc 10 change 2); STEP SEQ on a sample clip: rows 5-6 = slices.
- 03 §4 launch: a scene launch stops tracks whose slot in that scene is empty; tap = launch and select.
- 03 §4 screen pages: SESSION, EDIT (piano roll, sample editor, automation lanes), SOUND, MIXER, ARRANGE.
- 03 §4 or §3: opening a STEP project in CLIP (mock 6): pattern An -> scene n, a track's part -> a clip,
  chain -> arrangement; STEP's 8 banks x 8 patterns fit CLIP's 64 scenes and 16 tracks exactly.
- [08 §6](../../../docs/concept/08-interaction-model.md#6-pads): held pad = white is used by CLIP; say it
  for every personality.

## What a build would need from the engine (for later)

Per slot of the window: has clip, colour, name, length, kind (drum, note, sample), state (stopped, playing,
queued, stopping, recording); per track: playing slot, position in its clip, pending stop, armed; per
scene: name, colour, pending; `launch_pending` as today. Thumbnails need the clips' notes or a peak table
per sample. None of this exists in EngineView yet; KERN CLIP has no code.

## Not covered

Arrangement view, MIXER in CLIP (crossfader A / B per track), the browser, the SHIFT overlay for CLIP's
control map, NOTE mode's page. The track-row SHIFT labels and the LAUNCH button rest on [A62] and [A63].
