# KERN UI: design brief

The owner's first priority is the UI and a workflow for ongoing live performance, with animation
(09 §3). The screen is never required to play (ADR-0010), so it must earn its place by showing at a
glance **what is playing, what comes next, and what the hand is on**, readable from a metre away in
a dark room: contrast and size over density.

Screens of every page and several motion moments: `/mnt/project-files/kern/screens/` (regenerate
with `kern/ui/tools/screens.sh`, the demo). The same screen attached to the real kern-engine while
it plays: `ui-live-*.png` (`kern/ui/tools/live-gallery.sh`, below).

## Canvas

- Logical 1280 x 800 landscape. On the Force the panel is 800 x 1280 and mounted rotated
  [V:S12 "DRM and display"]; the whole frame goes through one transform (`kit/xform.hpp`,
  `--rotate 0|90|180|270`), touch through its inverse. Which of 90/270 the Force needs is A31.
- Layout: header 56 px, nine ruled cells on the 80 px module (wordmark with the open project's
  name 0-160, MODE 160-320 (what the pads do, the mode), five page tabs 320-720 (the knob card
  covers them), LAUNCH 720-800, BAR, BEAT, TEMPO 960-1120, PLAY 1120-1200, CPU); two badges take
  no cell of their own: while NOTE REPEAT is on (SurfaceView v21 `note_repeat`, latched or held)
  MODE's legend line is a tag "REPEAT 1/16", hollow (ink3 rule, ink2 type) while no note rolls and
  reversed while one does (EngineView v17 `rolling_*`), and while JAM REC records (v19) the wordmark cell's room right of KERN holds
  "JAM 007" over the running time in vermilion (SAVING in ink2 while the file closes; frames lost
  reverse the block in vermilion, legend "JAM GAPS"); with a set list (LV23) that room says where the set is, SET 3/12 in ink3, or NEXT 4/12 in amber while the set's change waits; on the wordmark's line in the same room, once the project uses kits (KS3, below), KIT and the kit heard ("KIT 2"), the next kit after an amber arrow while the next pattern brings another ("KIT 1 →2"; JAM REC wins the room); main area 632 px;
  Q-Link strip 112 px at the bottom (a 32 px legend line (24 in `graphite-light.theme`) saying what the knobs address or the next
  action, then eight 160 px ruled cells in the order of the knobs, 08 §5). Touch targets:
  `touch.min` 52 px (6 mm on the 7-inch panel), 64 px for primary controls, the audit under
  "Touch sizes" (PERFORM's step cells are narrower: a step is also on a pad). All sizes are
  theme tokens (`theme/tokens.def`); `classic.theme` restores the 64/128 layout.

## Visual language: "Instrument panel" (default since 2026-12-12, round 3)

The owner found Graphite & Light "vibe-coded, AI-generated" (glow on everything, rounded cards,
gradients, Inter + JetBrains Mono, full-chroma rainbow). Direction A, mocks and reasoning:
`spikes/ui-look-2/panel/README.md`. The screen is the printed front panel of a measuring
instrument, the same language as the Q-Link OLEDs:

- **Flat and ruled.** One warm near-black ground (#12110F), printed fields (#1D1B18, #211F1B on the
  beat) for empty steps and wells, 1 px rules (#3B3731 between sections, #26231F inside one) on an
  8 px unit / 80 px module (`layout.grid.*`): the header is nine cells on module boundaries, the
  strip 8 x 160. Radius 0, no gradients, no shadows, no glow (`light.glow` 0 scales every glow to
  nothing). Registration crosses mark grid intersections.
- **One ink** (#ECE6D8) in four tiers (#A59E90, #6C665C, #48443D: `colour.text .. faint`).
  Hierarchy by size, weight and the reverse, not colour.
- **State grammar** (replaces glow, white, scene hues): trig = flat block in the track's ID colour;
  playing step = ink block (`Gfx::hot` mixes to the ink), playhead an ink line (`Gfx::beam`);
  engaged (mute on, NOW, transport running, the touched cell) = **reversed** cell (ink fill, ground
  type: `Gfx::reversed`, `rev_ink`); **the hand** (held step, touched Q-Link, held mode button,
  tempo moving, pinned tab) = **crop marks** (`Gfx::hand`); **queued / pending** = **amber**
  (#E9A23B): a 2 px inset frame and amber type, never a fill (`Gfx::pending`; NEXT, the launch
  cell, a pending mute / solo); **record and delete = red** (#FF4F1A vermilion): the REC lamp,
  hollow armed / filled recording (`Gfx::rec_lamp`), DELETE as a red reversed cell; probability
  < 100 % = hatch (`Gfx::hatch`); muted = ink4 and hollow trigs.
- **Track ID colours**: the pads' hue printed at half chroma, lightness 62-76 %
  (`colour.id.*`, derived into `T.id`; `track_col()` returns them, `pad_col()` the full pad colour,
  the pads themselves keep full chroma). Used small: ID numerals, swatches, trig blocks, levels.
- **Values on engraved scales**, not knobs: `Gfx::scale` (minor / major ticks, needle, run from 0
  or the centre, the unlocked base value as a hollow mark, scene A / B ticks).
- **Type**: Barlow Condensed TF (OFL; tabular figures frozen into the digits by
  `tools/freeze-tnum.py` because NanoVG applies no OpenType features) for words and numerals,
  Medium / SemiBold / Bold; B612 Mono (OFL) for fine-print digit columns. Legends: Barlow Medium
  caps, +3 % tracking, ink3, one per reading, set by their cap top (`Gfx::legend`, `text_cap`).
  Faces are theme tokens (`font.*`; `kSans*` words, `kMonoBold` numerals, `kMono` / `kFineBold`
  fine print, `kLegend` legends).
- Patterns have an identity: name (8 chars) and palette colour (EngineView v5), the same in NOW /
  NEXT, the 2 x 4 pattern bank, CHAIN, PROJECTS and the CLIP pads.
- Everything is NanoVG rects, 1-3 px rule rects (pixel-snapped), text, one image pattern (hatch);
  cheaper per frame than Graphite & Light (no box-gradient glows).
- The kit's Graphite & Light helpers honour the theme: with `look.panel` 1, `slab` / `float_panel`
  are flat ruled fields, `recess` a flat field, `lit` a flat block, `hot` a block mixing to the
  ink, `beam` an ink line, `sheen` / `shadow` / glows nothing. Header, knob card and strip draw the
  panel layout (`draw_panel`); pages are restyled one by one (round 3) and branch on
  `panel_look()` where the layout differs.
- **Graphite & Light stays available**: `kern-ui --theme kern/ui/theme/graphite-light.theme` (every key
  at its round 2 value, `look.panel` 0; pixel-identical to the round 2 build at the protected demo
  moments). `classic.theme` and `stage.theme` sit on it (`base = graphite-light.theme`).
- The lint in `tests/test_ui_theme.cpp` keeps colours, sizes, springs and decays in the theme:
  no literal colour or size in `ui/app/` outside `theme/lint-allow.txt`.

### Graphite & Light (round 1 and 2, now `graphite-light.theme`)

Matte graphite by elevation (ground / recess / slab / float: `Gfx::ground recess slab float_panel
sheen shadow`), light only where sound is (`Gfx::lit hot beam`, glow), white = the hand, amber
#FFB020 = queued, red #FF2D2D = record / delete, scene A #7FB2FF / B #FFA94D, Inter + JetBrains
Mono, full-chroma track colours. Mocks `spikes/ui-look/`.

## Motion

Every animation shows a state change or time; nothing decorative loops. Springs are critically
damped unless they "land"; all are retargetable mid-flight (position and velocity kept).

| What | How | Where |
|---|---|---|
| Playhead | Column of light per lane, sub-step smooth: the UI clock advances between publishes and is phase-locked into the published sixteenth (`data/model.hpp Playhead`); each lane at its own position (polymeter) | PERFORM, STEP |
| Trig flash | The step that played brightens and glows, decays with tau 60 ms (gone by ~150 ms) | PERFORM, STEP |
| Level | Peak meter ballistics: instant attack, ~35 dB/s release, 0.8 s peak hold | lanes, MIXER |
| Queued pattern | NEXT (under NOW) shows the queued pattern's name in its colour, pulsing on the beat; a countdown ring has one segment per beat of the pattern cycle, the beats still to play lit amber, the current one draining with the clock; the number inside is beats left ("3 BEATS"), bars when more than one bar is left | PERFORM |
| Pattern lands | On the UI clock's frame nearest to the cycle end (where the engine switches, not when the view reports it): the NEXT name rises into NOW, grows to NOW's size and lands 1.16 -> 1 (under-damped) in its colour, a ring of light bursts from the countdown, the grid cell lands | PERFORM |
| Count-in | The countdown ring turns red and counts the count-in beats | PERFORM |
| Mute / solo | Lane fades to 30 % in 80 ms (tween); solo dims the others; M/S badges stay bright. When it lands: a ring of light bursts from the badge (amber turning white when it waited for the line) and, quantized, the line it landed on flashes across the lane and decays where it was | PERFORM, MIXER |
| Q-Link touch (G9) | Cell rises 3 px (under-damped, `layout.strip_rise`; it stays clear of the band's prompt and its 18 px pill), ring enlarges 16 %, glows; the other cells dim to 60 %; a knob card drops out of the header over the page tabs (name, value at 38 px, value bar with stored value and scene marks); the tabs fade under it. On SOUND the page focuses the parameter instead | strip, header |
| Held step (G1) | Step lifts with a white glow ring; the strip band says what the next move does ("STEP 09" pill: "turn a Q-Link to lock"), the cell headers invert; screen hold by long press does the same | strip, PERFORM, STEP |
| Held scene | Strip band prompt with a pill in the scene's colour ("SCENE B"); tile shows EDIT with a ring | strip, PERFORM |
| Mode pill | Two lines: the mode as printed and what the pads do (STEP SEQ / STEPS + KEYS); a held modifier takes it over (DELETE red, COPY / SELECT cyan, the mode under it), a held mode button turns it amber with the mode it returns to ("CLIP / ↩ STEP SEQ"). A change cross-fades (the old content leaves up first, the new comes in from below, `motion.spring.hint`), the width springs (`motion.spring.hint_w`, lands), a held control taking the pill flashes white (`motion.hint_flash`) | header |
| Next action | While anything is held or armed, the strip band carries one prompt (with nothing held: what PLAY starts while stopped, or a waiting thing and its cancel, see "Mode and next action"): the held control in a pill (white = the hand; red for DELETE and the record page; the scene colour), then what the next press does in the panel's words, then the track as context; nothing held: the band's title. Same cross-fade and width spring as the mode pill; a new held control's pill flashes white | strip |
| KNOBS | The band names the four banks (MIXER: LEVEL, PAN, SEND A, SEND B), the underline slides to the current one; the cells flip in left to right (22 ms stagger, 160 ms each, from below going forward); on SOUND the bank rows re-proportion (spring); on MIXER a band slides to the addressed row of all eight strips | strip, SOUND, MIXER |
| Bank overview | Every track bank as eight cells that flash on trigs, hollow when muted, cyan cap when soloed, amber outline while a quantized mute/solo waits; the frame slides to the bank on the lanes | PERFORM |
| Record | Red line along the top edge pulsing on the beat, red ring and dot on the play key, the record target lane outlined red; a red two-line badge replaces the mode pill (ERASE / COUNT-IN n / REPLACE n / OVERDUB / REC, then `Q 1/16` and `+N` notes this pass), dot and outline pulse on the beat | header, PERFORM |
| Written this pass | Steps in `rec_written` get a short red line (under the cell on PERFORM, above on STEP); the last written step flashes red-hot and decays (`motion.rec_flash`, 0.12 s) | PERFORM, STEP |
| Motion record | A parameter being motion-recorded gets a red ring and a filled REC tag on its Q-Link cell; while erasing, an outlined ERASE tag | strip |
| Launch quantize | The chip in the header shows the launch quantize (NONE .. 1/16, EngineView v9). Anything waiting for the line (a queued pattern, pending mutes and solos, STOP ALL) shows as an amber count on the chip's corner (pops 1.35 -> 1 when it grows, fades with the last), the chip pulses on the beat and a thin amber line inside fills towards the line (`launch_steps`); STOP ALL pulses it harder | header |
| Tempo moves | The number pops (1.08 -> 1) and turns amber, the change since the gesture began shows under BPM for 1.5 s; TAP n while tapping | header |
| MIDI clock (ST7, v20) | Panel look: TEMPO's legend line says MIDI CLOCK IN in ink while following a clock that arrives (the panel's tempo and PLAY are refused then), FOLLOW · NO CLOCK or CLOCK OUT in ink3; the tempo move and TAP texts win the line. Demo: 127-139 s | header |
| Page change | Slide in the direction of the page order, critically damped (omega 40, ~165 ms to 1 %), the leaving page fades under a veil of the ground. A peek (mode button held, G3; and its release) slides 20 % of the width and cross-fades (`motion.mode.peek_slide`) | all |
| Mode change, same page | STEP SEQ -> CLIP -> MATRIX -> XYFX all show PERFORM: the page dips to 55 % and 12 px down and settles (`motion.spring.mode`, ~220 ms); a peek only dims to 82 %, no shift. A latched change after a short press is the real one (the press was a peek) | all |
| Action receipts | Every edit the views show gets a confirmation at its target (`app/feedback_fx`, below): a step entered pops (1.28 -> 1, under-damped, white flash decays); a step removed collapses into its slot; DELETE + step flashes red and collapses; COPY's source glows white (a halo, the content stays readable) while COPY is held; a paste lands (1.36 -> 1) when a white ghost of the source, flying from the source (critically damped), arrives; a lane cleared flashes red and its steps collapse; a lane pasted rings white and its steps land left to right (12 ms stagger); a pattern tile pasted springs, cleared flashes red. All `motion.receipt.*`, gone within 0.6 s | PERFORM, STEP, CHAIN |
| Track select | A white hand frame slides to the selected lane / strip (`motion.spring.hand`, slight overshoot), bright with a halo after the select, then rests at 32 % | PERFORM, MIXER |
| Crossfader | Tiles A and B blend by the morph; rings show A/B marks and the morphed value with a ghost tick at the stored value | PERFORM, strip |
| Value under a finger | A value dragged on the screen (touch.hpp) is the hand: its Q-Link is touched (the rows above); where none addresses it, a white ring (`touch.ring`) around the cell, field or ring while the finger is down; the machine button rings white while pressed | SOUND, MIXER, STEP |
| Header | Tempo glows on each beat; beat dots; a float pill slides between page tabs (amber outline when the screen is pinned away from the hardware page); CPU bar amber > 70 %, red > 90 %; xruns red for 3 s | header |
| Toasts | Receipts for actions whose target is not on screen, in the hardware's words ("HAT CL MUTED AT BAR 16", "CLEARED STEP 09", "COPIED A3 → B7", engine notices in caps): float panels that come out from under the header, at most two (the newer on top, the older a slot down, a third pushes the oldest out, fading), 1.5 s each, then back under the header; the same text again refreshes it. The mark: track colour (mute / solo), white (copy), red (clear), green (engine confirmations). Panel look: a ruled receipt line on the ground (1 px rule frame, no shadow) whose frame prints in ink as it arrives (`motion.receipt.flash`), the mark in its own ruled cell (the track's ID swatch for mute / solo, a red block for a clear, a 2 px amber frame for a cancel, ink for copies and the engine), the words in 18 px caps (`type.size.toast`); the engine's "Undo: ..." / "Redo: ..." set UNDO / REDO as a reversed key cap with what came back after it ("UNDO │ T7 CUTOFF 420HZ") | all |
| SHIFT and the other held modifiers | Nothing for the first 0.35 s of a hold (`motion.overlay.delay`: a quick SHIFT + PLAY or an EDIT tap shows nothing); then the panel drops from the header and lands (`motion.spring.overlay`, 30 / 0.78), the page behind dims; the key caps cascade in reading order (8 ms stagger, 140 ms each, rising 8 px, out-back); release fades it out in 90 ms. A key whose control the hand is on turns white while held and decays after (`motion.pulse.hand`, 0.22 s); a key whose control was just pressed (SurfaceView v13 `last_control`, `press_seq`: PLAY, UNDO, SAVE, the arrows too) flashes the same way. Panel look: the panel and the keys move by whole pixels (rules stay crisp); held = a reversed cap in crop marks, a press = the same, decaying | all |
| Chain advance | The playing block always sits second from the left; at the switch the new block lands (1.10 -> 1, under-damped, a burst of its colour) and the row slides one block left (critically damped, ~300 ms); a block appended a moment ago grows in (out-back) | CHAIN |
| Jump / queue in the song | The waiting block pulses amber on the beat ("JUMP" when it is not the next slot) | CHAIN |
| Chain advance (panel) | The row slides one block left as above; the new NOW block's reversed ink fills it from the left in `motion.chain.land_wipe` (0.12 s); no burst, no scale; an appended block's content rises 16 px into place. Between advances the timeline comes from the page's layer and only NOW's scale and bar count are drawn per frame | CHAIN |
| Jump / queue in the song (panel) | Amber 2 px frame on the waiting block, its name and "JUMP" / "NEXT" amber; the title row's NEXT / IN cells framed amber with the count; steady, no pulse (the count is the time) | CHAIN |
| Project load waits (D1, panel) | The waiting project's row in an amber frame with "LOADS AT BAR n" (state 1 "ABOUT BAR n"), the detail's status cell framed amber with the same at 20 px and what cancels it; LOAD reads CANCEL LOAD in amber. When it lands the open row flashes reversed (decays, `motion.pulse.tap`) | PROJECTS |
| STEP room | With nothing held and no locks the steps take the room below (cells 160 -> 280 px, spring; panel: 104 -> 200 px, the lock lanes fade, the plate stays) | STEP |
| Held step, TRIG detail | The hint band grows (spring) into a panel with the step's eight trig fields at 32 px, in the TRIG bank's knob order; the field under a touched or turning Q-Link is ringed; lock lanes move down (panel: the band over the strip grows over the lanes, `motion.spring.glide`, its eight ruled cells over their Q-Links, values 26 -> 64 px, a line on what each field does) | STEP |
| ARP | The key the arp just played flashes white on the keys strip (tau 90 ms) | STEP, PERFORM |
| Pattern sheet | Rises from the bottom (under-damped spring), the backdrop dims; a typed letter pops 1.35 -> 1; a pressed key flashes in the pattern colour; the chosen swatch rises with a ring. Panel look: a ruled sheet; the name 64 px in ink after the pattern's ID swatch; DONE reversed; the colours one ruled row, the chosen one in crop marks; the keyboard a ruled grid of ten columns (112 x 88 cells, the cell is the target), a pressed key reverses and decays (`motion.pulse.key`) | all |
| Start | Wordmark within the first frame, screen fades in by 1 s; then, if the engine is stopped, the start card rises in (`motion.spring.start_card`, lands, 18 px) over the lanes: READY (green; amber RECOVERY ON OFFER after an unclean end), the project, saved time, tempo, tracks, song, quantize (amber), what PLAY starts and where, the other ways in; a line along its foot drains with the time left (`motion.start_card_s` 4 s, 8 s with an autosave on offer); PLAY, any press on the panel, a touch or the timeout fades it (`motion.spring.ui`). Panel look: a ruled card (`layout.start_card.panel_*`, eight modules over the lanes): READY in ink (amber RECOVERY ON OFFER), the project 44 px, the facts with Q in amber, a ruled PLAY row (the key, what it starts with the pattern's ID swatch, AT and the position), the other ways in; a 2 px ink rule drains along its foot. **Restart card** (D7, EngineView v13 `engine_restarted`): when an engine that restarted after a crash answers stopped (the UI kept running under WAITING FOR ENGINE), the same card again: ENGINE RESTARTED · AUTOSAVE REOPENED (`restart_autosave`; else THE SAVED PROJECT REOPENED) · PLAY RESUMES (`restart_was_playing`, the verb "resumes"), and "SAVE keeps the recovered edits" when SAVE has its binding; no timeout, it goes with PLAY, a press (`press_seq`), a turn or a touch | all |
| Open project | The project's name under the wordmark in caption size, tertiary text (identity, not light); an amber dot after it while there are unsaved edits, fading in with the first edit and out on a save (`motion.spring.ui`). A tap opens PROJECTS. D1 (v13): while a project load waits for the launch line (`proj_queued`), the name that comes in amber, "→ BROKEN BEAT · 49" (the bar it lands on); UNDO's swap back the same way | header |
| Restore (D4) | A SHIFT + touch restore: the box at the value and SAVED at the parameter, held `motion.saved.hold` then decaying (`motion.saved.tau`); while a value differs from its saved one the hollow box stays on its scale | SOUND, MIXER, strip, OLEDs |
| Cancel | A queued pattern or a pending mute / solo that goes without landing: NEXT's name is struck through in amber (the line draws across in 0.12 s) and drops 10 px as it fades, "CANCELLED · BUILD PLAYS ON" in its label, then what comes next now fades in; on the tile and on the M / S badge the amber outline collapses inwards and fades (`motion.receipt.cancel_in`); always a toast with an amber mark ("A2 GROOVE CANCELLED · A4 BUILD PLAYS ON", "KICK MUTE CANCELLED") | PERFORM, MIXER, CHAIN |
| Next project (D1) | A project loaded while playing waits for its line: NEXT turns into the project in amber ("NEXT PROJECT · AT BAR 44", the name at 44 px, its tempo under it; "· READING" while the engine reads it), the countdown counts down to that bar. It lands like a pattern (the name rises into NOW's place and settles); then "UNDO → BACK TO <name>" on NOW's data line while `proj_undo_back`; UNDO queues the way back ("BACK TO · AT BAR n", "UNDO AGAIN CANCELS") | PERFORM (panel) |
| Next song (LV23) | A change the set list queued (NEXT = SHIFT + MENU, or GO on the SET LIST page) is a D1 project change: NEXT's legend says "NEXT SONG 4/12 · AT BAR 44 · READY" ("· READING" while the card is read, "· NOW" while it fades in), the header's tag beside KERN says NEXT 4/12 in amber over "→ NAME · 44"; it lands as D1. With nothing waiting, NOW / NEXT's data line says "SET 3/12 · NEXT SONG ACID TEST · READY" in ink3 (UNDO's way back wins the line) | PERFORM (panel), header |
| DELETE armed (D2) | DELETE + a pattern pad or a track arms, it does not clear: the tile or the lane gets a red 2 px frame and "PRESS A1 AGAIN TO CLEAR" / "PRESS AGAIN TO CLEAR" in red; a red rule along its foot drains over the arm window (3 s, `perform_logic.hpp kDelArmS`, an estimate: the engine publishes no deadline). On the playing pattern the legend says "A1 INTRO IS PLAYING" | PERFORM (panel) |
| MUTATE / GEN candidate (20, v32) | Undecided until KEEP or REVERT, so pending: STEP's grid and PERFORM's rows of the candidate's tracks framed amber, the band's amber pill (MUTATE BASS · JOG PUSH keeps · UNDO reverts · evolves at bar 85), MASTER's MUTATE / GEN cell framed amber; each draw (a press, again, an EVOLVE step) lands as receipts on the steps it changed; KEEP rings the rows in ink, REVERT's steps come back as receipts. "MUTATE and GEN" below | STEP, PERFORM, MIXER (MASTER), strip |
| Crossfader pickup (D3) | While `fader_held_off` (a scene recall snapped the morph away from the fader): a hollow amber cap marks the physical fader on the scale, an amber rule joins it to the morph's cap, and "MOVE FADER TO 100 % TO TAKE OVER" under the scale; gone when it picks up | PERFORM (panel) |

## Action receipts (`app/feedback_fx`)

The engine publishes state, not events, so the UI learns what the player did by comparing each
publish with the last (`ReceiptDetector`, pure, `test_ui_feedback`): a trig bit that lit is a step
entered; removed with DELETE held (or let go up to 0.35 s before) a clear; a lane that emptied (two
or more steps) a track clear; with COPY held, a lane that now equals the source track (length and
locks too) a track paste, else a change on the selected track's steps a step paste from
`copy_source`; a pattern's used bit dropping a pattern clear (not the playing pattern emptied by
hand); a mute or solo flag that flipped a landing, quantized when its pending bit was set, with the
bar it landed on; a pending bit that dropped with the flag unchanged a cancel (pressed again before
the line); a queued pattern gone while the playing one plays on a cancel too (not a landing, a
replacement by another queue, STOP ALL landing or a relaunch after it, or a stop). The engine's own
toast "Pattern A1 copied to A5" is the pattern paste. MUTATE and GEN (v32): a new `vary_seq` is a
draw on `vary_tracks` (steps in StepOn, out StepOff, a trig kept with another velocity, or note on
the selected track, VaryChange: lands again); a candidate gone with its steps changed and no new
undo step is a REVERT (the same receipts back), else a KEEP (VaryKeep: the row rings in ink); the
candidate's tracks are never read as a DELETE, a clear or a paste then. The engine's toasts say the
words ("MUTATE kept: UNDO takes it back" is the undo hint). Nothing
counts across a pattern switch, a length edit, the record target while recording (the record marks
show those), a project load or a shrinking track count. COPY's source is read by mode (CLIP and
NAVIGATE: a pattern, STEP SEQ: a step, else a track) until a paste shows what it was: in STEP SEQ
the view cannot tell a step source from a track source, and the pads light the step too.

Receipts live 0.6 s; pages draw them at their targets as closed-form envelopes of their age
(`spring_offset`: the analytic damped spring, so a cell needs no state of its own). A receipt whose
target is not on screen (another bank, another page, the pattern bank not shown) becomes a toast;
a pattern clear speaks for its lanes, several mutes on one line are one toast ("KICK +2 MUTED AT
BAR 25"); steps in and out and selects never toast. A cancel always toasts, also when its target is
on screen: what did not happen leaves nothing on the pads or the lane to look at, and the player's
eyes are on the pads when the second press goes in (11-live-set-flow §4 item 6). Tempo moves already pop in the header; a queued
pattern lands in NOW / NEXT (both unchanged).

In the instrument panel the shared `fx_*` draw square and flat, without glow: a step entered
springs from larger in its ID colour with an ink frame (`stroke.rule_heavy`), both fading with
`motion.receipt.flash` so nothing is left standing on the page's own mark when the receipt ends; a
removed step collapses; DELETE collapses in vermilion; a paste lands from larger with an ink frame;
COPY's ghost flies as an ink outline and its source carries the hand's crop marks; a cancel's amber
frame draws in; a mute / solo landing bursts a frame (amber turning ink when it waited) and flashes
its line. PERFORM keeps its own `pn::rx_*` of the same grammar; `HandFrame` draws crop marks.

## Pages and "screen follows hardware"

The surface view decides the page (`app/routing.hpp page_for`); the peeked mode counts (G3), so
holding MIXER shows the mixer while held.

| Page | Shown when | Content |
|---|---|---|
| PERFORM (home) | STEP SEQ, MATRIX, CLIP, XYFX, MENU | 8 lanes of the current track bank (name, machine, length with the speed and play mode when not 1X FWD, ARP chip, 32 steps, or 64 compact ones while a track of the pattern is longer than 32 (SQ3), with a white corner for a condition, two slits for a retrig, a floor notch for micro-timing with ghost repeats past the track's length, locks, probability, playhead, flashes, meter, M/S, pending mute/solo); the bank overview with + BANK under the lanes; NOW -> NEXT with the countdown ring (NEXT is the queued pattern, else the chain's next slot: "SONG 04/06"); the selected track's ARP under the lanes (two banks or fewer); pattern grid 2 x 8 (current, queued, used with its colour, empty); scenes A/B with crossfader, morph % and EMPTY on a scene that stores nothing; FILL and beat repeat pads (momentary) and REC; in XYFX the grid and scenes cross-fade to the XY field. Instrument panel (`perform.cpp draw_panel`, mock `spikes/ui-look-2/panel/perform.html`): lanes as ruled 56 px rows (64 before UI12; ID numeral in the track colour, name, data line MACHINE · length, M / S as full ruled cells, reversed when on), trigs as flat blocks in the ID colour on 13 px cells at a 17 px pitch, the playing step an ink block with carets above and below, muted lanes hollow, probability hatched; the selected lane in crop marks; NOW at 96 px over NEXT in amber (legend line 23 px, name 44 px: "Stage reading" below) with a 96 px countdown numeral and one cell per beat; a waiting STOP ALL in NEXT's place; the live-state row (below) between the lanes and the bottom row; the pattern table as a ruled 4 x 2 (one letter of the 128 patterns) with the bank's two letter tabs between bank arrows (SQ3: "64 steps, 128 patterns" below); scenes as letters on an engraved crossfader scale; FILL, 1/8, 1/16, 1/32 and the REC lamp as 80 px cells; the pad bank strip and the ARP row (keys, mode, rate, octaves) under the lanes |
| STEP | NOTE | Selected track's steps large, a page of 32 of its up to 64 under the page strip (SQ3): note names, velocity bars; per step the condition as a white chip (F, !F, P, !P, 1ST, !1, 1:2 .. 4:4), probability as an amber chip, the trig block offset in true time by its micro-timing (a line from the grid dot to it), retrigs as slits in the block and as hits on the RETRIG line (spacing from the rate, height from the ramp), locks as dots; ARP row beside the name (mode, rate, octaves, LATCH, the held notes on two octaves of keys); held step: every trig field large (v6) or one line (older engine); one lock lane per locked parameter |
| SOUND | EDIT (G8, SurfaceView.edit) | Selected track's 32 parameters in 4 bank rows (the bank on the knobs is tall, touched knob highlighted); filter response and amp envelope drawn live from the parameters; output scope (MIDI: channel, port, program, bend and CC lanes; SAMPLER: the zone map); the machine button opens the browser (below). Panel layout: below |
| CHAIN | NAVIGATE (latched or held, v6) | The song as a row of pattern blocks in their colours and names (slot number, slot label), NOW lit with a playhead through it, NEXT outlined, a jump pulsing amber, the played blocks dim; with the chain on the start follows the end ghosted after a loop mark; which slots the NAVIGATE pads show; NAVIGATE held (chain_edit) or an empty slot held (SQ18): a pulsing "+" slot (the end, where the next pattern lands); a filled slot held: the title row's SLOT n HELD cell (PATTERN: REPLACE · COPY: INSERT); the pad window's tab names the other page (UP: 1-32 / DOWN: 33-64) when the chain runs past 32. Below: the whole project, banks A and B, each pattern's name and colour and how often it is in the chain (x3). Panel (KS3): each block's song section and kit, the SECTION and KIT cells, the held slot in crop marks (see "Kits and song sections") |
| PROJECTS | MENU or LOAD (latched), or the header's KERN / project tap (v7) | The card's projects as a table (name, saved, tempo, tracks, the 16 patterns as tiny blocks; OPEN, unsaved edits, a load waiting for the line, UNDO's way back on their rows); the selected one (the jog cursor in MENU) with its readouts, patterns, a status cell and LOAD, SAVE, SAVE AS (the name sheet), DUPLICATE, NEW EMPTY, LOAD DEMO, DELETE (hold); the recovery banner after an unclean end |
| SET LIST | MENU's SET LIST page (pad 5, SurfaceView v26 `menu_page` 4), or PROJECTS' SET LIST cell | The set list (LV23): the entries in playing order (number, the project's ID mark, name, tempo; OPEN, NEXT with the read-ahead, the waiting one in amber, played ones quiet, missing ones faint with a MISSING tag), the selected one (the jog cursor) with its readouts and what happens to it, NEXT at the stage floors, GO, ADD OPEN PROJECT, MOVE UP / DOWN, REMOVE (hold). "Set list" below |
| MIXER | MIXER, MASTER | Per track of the bank: pan bar, send A and B rings, fader with meter and dB, M/S with pending marks; the row the Q-Links address (SurfaceView.mixer_page) lit across the bank; master: stereo meter, 8 master rings, scope. Panel layout: below |

STEP in the instrument panel (round 3, `look.panel`; mock `spikes/ui-look-2/panel/step.html`,
`layout.step.*` panel tokens): a 64 px title row on the module (ID numeral in the ID colour, the
name at 40, machine legend and counts | PATTERN, a queued one in amber | ARP mode, rate, octaves,
LATCH and printed keys | TRACK swatches, the selected taller over an ink bar). The grid: 16
columns of 64 px at 72 (8 more after each group of four) from x 80, the BAR numeral at 40 in the
gutter (ink for the bar the playhead is in), B612 step numerals; fields flat (`field`,
`field_beat`), past the length a faint ruled outline and a heavy ink3 length stop. A trig: note
at 22, a 7 px ink lock mark, condition / probability tag, velocity as a flat ID-colour level in a
52 px well (hatched with a hairline frame under 100 %, split into up to six hits for a retrig,
their heights following the ramp, hollow when muted, 32 % past the length), micro-timing as an
engraved scale under the cell (± one step, the needle where the trig plays). The playing step is
an ink block (ink3 when empty) with carets above and below; the held step carries crop marks;
`rec_written` a vermilion rule along the top, the last write a vermilion flash; DELETE armed on
this track (D2, `del_armed` 2) a vermilion frame round the grid and the ID numeral on vermilion
(`del_armed` 1 on the playing pattern frames PATTERN). Lock lanes (up to three, `+N MORE`): ruled
to the grid's sixteen columns and, like the grid, two rows per lane (bar 1 over bar 2, small 1 / 2
right of the columns), so a stem sits exactly under its step; the base level a hairline, a tick
under each trig without a lock there, stems (3 px, a 17 px head) in the ID colour, at the playhead
and the hand in ink; the playhead's column a hairline in its bar's row; the held column crop-marked
with the locked value beside the stem; the lane a touched Q-Link turns has its name reversed. (The
mock and Graphite & Light lay 32 lane columns under the 2 x 16 grid, which never line up.) The
band over the strip (80 px, a 20 px legend line): at rest the instruction plate (three numbered
lines, the key: LOCK, RETRIG, PROB, MICRO); with a step held HELD STEP nn, TRIG / NO TRIG, its
locks, and its eight TRIG fields (`kTrigPage`, page 0 off the TRIG bank) as 160 px ruled cells with
engraved scales, each over the Q-Link that turns it on the TRIG bank; the field under a touched or
turning Q-Link or a finger is reversed with crop marks inside. Every field takes a drag
(`field_drag` off the TRIG bank, `knob_drag` on it). The probability hatch is drawn with a scissor
and diagonal quads at the token's 5 px (`Gfx::hatch`'s 8 x 8 image tile rounds it to 4 px).
A step that holds a lock and no trig (EngineView v25) keeps its empty field with the lock mark
hollow where a trig's sits; on PERFORM's lane the lock square alone in the ID colour.

### 64 steps, 128 patterns, speed and play mode (SQ3, SQ4)

EngineView v23 carries 64 steps a track (`kTrackSteps`, the `*64` fields), 128 patterns
(`kPatternSlots`: 8 banks of 16, A1-B8 .. O1-P8; `pattern_names`, `pattern_colours`,
`pattern_used[2]`), the cycle in sixteenths (`cycle_steps`, up to 256 at 1/4X), each track's
`track_speed` / `track_mode` and the step pool (`pool_free`). `ui/app` sizes by those constants
only; `kMaxSteps` / `kPatterns` are the older readers' fields.

- **STEP pages are the hardware's: 32 steps.** The grid stays two rows of 16 (bar n over bar n+1),
  the same page LAUNCH 1 / 2 put on STEP SEQ's pads (`SurfaceView.step_page`), so the screen and
  the pads never disagree about which 32 steps a hand is on. Over the grid a 40 px page strip
  (`layout.step.pages_h`) shows the four bars of 16 as numbered cells with sixteen mini cells each:
  a trig a mini block in the ID colour, the playhead's step light, bars past the length empty and
  faint; the page on the grid is underlined in ink across its two bars. Which page: the playhead's
  while playing (FOLLOW); a tap on a bar, or LAUNCH 1 / 2 moving the pads, pins that page until the
  playhead turns the page; a held step keeps the page under the finger; another track or pattern
  follows again; a track of 32 steps or fewer has one page and no second-page cells
  (`app/step_pages.hpp StepPager`, `tests/test_ui_step_pages.cpp`). Pages of 16 would halve the
  grid's context and stop matching the pads, so the strip counts bars of 16 and the grid pages by 32.
- **PERFORM lanes keep one time scale.** While any track of the pattern is longer than 32 steps
  every lane shows 64 compact columns (`layout.perform.panel.step_w64`, `step_pitch64`,
  `step_group64`: 6 px blocks at 8, marks shrunk to fit), else 32 as before; a shorter lane repeats
  as ghosts to the end, so the columns line up in time across lanes. A page of the long track
  would hide the other lanes' second half and jump at every page turn; the compact cycle reads as
  the whole pattern at a glance, and STEP is where a step is touched. Columns are steps, so a
  1/2X lane's trigs are twice as far apart in time; the data line says "16 · 1/2X", "12 · PING".
  The lane playhead's fraction follows the speed (2X twice a sixteenth, 1/2X and 1/4X over two and
  four), REV runs right to left, PING and RND sit mid-step (the view does not say PING's way).
- **Banks of 16.** PERFORM's PATTERNS shows one letter (8 tiles); its title row holds the bank's
  two letter tabs between bank arrows (ink where NOW's bank lies that way, amber where NEXT's).
  The letter follows the music (a newly queued pattern's, else the playing one's) and in NAVIGATE
  the pads' bank (`SurfaceView.pattern_bank`; an arrow there moves the pads too, as LEFT / RIGHT),
  in CLIP the pads' page of 64 (`pattern_page`, UP / DOWN) when the letter shown is not on it.
  CHAIN's project table shows a bank of 16 (8 x 2) with the eight banks as tabs in its legend row
  (the shown one reversed, a swatch where a bank holds patterns, NOW's with the play mark, a
  waiting one framed amber). The pattern sheet edits one pattern and names its bank in the title
  ("PATTERN C3 · BANK CD"). Names default to the slot ("C3"); `Model::pattern_slot` wraps an index
  to 0..127.
- **SPEED and PLAY** are track settings: SOUND's track row under the preset holds them as two
  ruled cells (the value large over a four-position engraved scale, SPEED in Q-Link order 1/4X
  1/2X 1X 2X, PLAY FWD REV PING RND); a tap steps to the next (SetTrackSpeed / SetPlayMode,
  direct). The NOTE settings page puts them on Q6 / Q7 (two detents a value), as the OLEDs do. STEP's
  counts and PERFORM's data line name them when they are not 1X FWD.
- **The step pool** (`pool_free`, pages of 16 steps): under 256 pages (4,096 steps) a quiet chip
  "2880 STEPS LEFT" in the warn ink (no amber: nothing waits, no vermilion: nothing is deleted) at
  the right of SOUND's title row and as a legend on STEP's title row; "STEP MEMORY FULL" at 0,
  where the engine refuses new steps (its toast says so).

Refinement over the first brief: STEP SEQ (the hardware home) shows PERFORM, not STEP: in a set
the overview of all lanes is what matters, and the held step already lifts in its lane. STEP is the
NOTE-mode page (record a line from the keys and watch it land).

A Q-Link touched or turned on a sound bank moves the focus to that parameter: on SOUND (EDIT
latched) the page highlights it in its bank row; on every other page the knob card drops out of the
header. The knobs' assignment itself always comes from `SurfaceView.knob_page`, so TAP held shows
the tempo on Q1, NOTE held scale / root / octave, XYFX the master.

A tap on a header tab **pins** that page on the screen only; it never changes what the pads do.
The pin holds until the hardware asks for a different page, the mode changes, or a page button
(NAVIGATE, MENU, MATRIX, NOTE, MASTER, CLIP, MIXER, STEP SEQ, XYFX, LOAD) is pressed at all, even
the one already lit; the tab underline is amber while pinned. KNOBS, ARP, pads and Q-Links keep the
pin. Before 2026-12-13 only a page change released it, so after a tab tap CLIP or MATRIX from STEP
SEQ (all four pad modes share PERFORM) or MIXER again in MIXER left the screen on the pinned page
while the pads moved on (the owner's Force run; `PagePin`, `test_ui_routing`, BACKLOG UI20).


### SOUND and MIXER in the instrument panel (round 3, branch pg-soundmix)

No mocks; both pages are drawn as a test instrument's front panel / a console in the panel grammar.
Geometry tokens `layout.sound.*`, `layout.mixer.*`; Graphite & Light keep their layout
(`panel_look()` branches; pixel-identical at the protected moments).

**SOUND** (`app/sound.cpp draw_panel`). Left 880 px (`sound.banks_w`): the four banks as ruled
sections, each a 24 px legend row (`sound.head_h`: "2  FILTER / AMP", reversed while the bank is on
the Q-Links, then "ON THE Q-LINKS Q1-Q8" right; the others "TAP: TO THE Q-LINKS") over eight cells
of 110 px. A cell: name (Barlow SemiBold 14, the lock as a 5 px square after it), Qn on the bank on
the knobs, the value with its unit, and an engraved scale. The bank on the Q-Links takes the room
the other three leave (rows of `sound.row_h` 104, springs as before): its values at 40 px and
vertical scales (`vscale`: ticks right, 0 / 100 or - / 0 / + fine print, stored value as a hollow
triangle left, scenes A / B left of it) dragged like faders; the other banks a horizontal
`Gfx::scale` under a 22 px value. Touched Q-Link or finger: the cell reversed and crop marks. FX /
SENDS answers "how do I set the FX" on screen: its legend row says "DELAY, REVERB: SENDS TO THE
MASTER FX · SET THE FX ON MASTER (PRESS MASTER, OR MIXER)" and the DELAY / REVERB cells say "TO
MASTER DLY / REV". Right column: ID numeral (track colour) and name at 40 px; the machine button,
the full column wide and 80 px tall (`sound.machine_h`: MACHINE legend, the machine at 30 px, a
ruled 120 px key "CHANGE ▾", reversed "CLOSE ▴" while open, crop marks while pressed); under it the
filter response (log axis 100 / 1k / 10k, 0 dB rule, the cutoff as a tick in the track colour), the
amp envelope (A / D / S / R, square nodes) and the output. The picker replaces those three with a
ruled two-column table of the catalogue's machines (`sound.pick_h` 64; as many rows as fit),
numerals, the current machine reversed with NOW, and what a change does ("A NEW SOUND FROM THE
MACHINE'S DEFAULTS", "STEPS, LOCKS, NAME AND COLOUR STAY · UNDO TAKES IT BACK"). The bank rows are
cached in a layer (Performance). Since the machine browser (below, "Machine browser and sample
sheet") the machine button's key reads "CHANGE ▸" and opens the browser; the picker table is only
the fallback for an engine without the browser. A machine without a filter or an envelope draws
what it has in the right column instead (MIDI: the MIDI OUT summary; SAMPLER: the zone map).

**MIXER** (`app/mixer.cpp draw_panel`). Eight console columns of 120 px (`mixer.strip_w`), top to
bottom: ID cell 56 px (`mixer.id_h`: "07" in the track colour, name 22 px, machine legend; the tap
selects; an ink tab 4 px over the selected column, sliding with `motion.spring.hand`); PAN, SEND A,
SEND B rows of 64 px (`mixer.row_h`: legend, value, `Gfx::scale`, pan bipolar), the row the
Q-Links address with its legend reversed in every column; LEVEL: a vertical dB scale (+6, 0, -6,
-12, -24, -48 majors with numerals, minors between) on a slot line, the fader cap a 22 x 9 ink mark
(`mixer.cap_w` / `cap_h`) with an index line in the track colour on the selected column, the meter
pair beside it as flat bars in fields (ink at and above 0 dB) with the held peak as a tick, the dB
readout 22 px under it; M / S as full half-width cells (64 px, `mixer.ms_h`): reversed when on,
amber frame and type while pending, the landing and cancel receipts on the cell. Right: MASTER BUS
(peak readout, OUT 1·2 · STEREO, the stereo meter lying flat on the same dB scale), then "MASTER
FX" with "PRESS MASTER: Q-LINKS" (reversed and "ON THE Q-LINKS" in MASTER) over the eight master
values as 160 x 88 cells in Q-Link order (`mixer.master_h`: name, Qn, value 30 px, scale), then
"MASTER 2" (MASTER, THEN KNOBS) with WARMTH and the scope. Mute and solo dim a column as before.

### PERFORM bank, stored scenes, MASTER (EngineView v14 / v16 / v21, branch perfbank)

Pure logic in `app/perform_bank.hpp` (`test_ui_perform_bank`): what a macro drives, its state and
the learn prompt, the slots' A / B / pick, the perf FX names (mirrored from `core/perffx.cpp`, the
test compares), kills, the looper's words, ENERGY and TRANSPOSE.

**The PERFORM bank** (`knob_page` 9, `KnobTarget::Perform`, `strip.cpp draw_macro_cell`). Each strip
cell is a macro: MACRO n and Qn, four pips (one per target, `strip.macro_pip`), the first target in
fine print ("BASS CUTOFF", "MASTER REVERB", "MASTER 2 LOW") with +N for the rest, the position as
a numeral and on the engraved scale (rest at 0 %); no targets: EMPTY and NO TARGETS faint, with
SHIFT + KNOBS LEARNS on the selected one. The ink tab marks `perform_macro` (the one SHIFT + KNOBS
learns). The band names the selected macro's whole list. Learning (`macro_learn` >= 0): the
control map takes the knobs off the PERFORM bank, so the prompt lives in the band on every knob page
(a reversed tab MACRO n LEARNS, then the engine's toast's words: TURN UP TO 4 KNOBS, THEN SHIFT +
KNOBS; once something is caught (v21 `learn_track` / `learn_param`) the catches by name, BASS CUTOFF
· KICK DECAY · 2/4 · THEN SHIFT + KNOBS, and · 4/4 FULL · SHIFT + KNOBS at four) and, with the bank
back, the learning cell is reversed with the first catch and +N (LEARNING · TURN KNOBS before any)
and n / 4. A parameter caught carries the learning macro's tag (M4, legend caps on an ink block, in
place of its Q-number; `draw_ink_tag`, as SAVED) on the strip cell, the SOUND cell and the MIXER
master cell that show it. Hand, not amber: nothing is queued. Names: the engine publishes (track,
param) only; the UI names a track by its name (its machine's, `machine_label`, when it has none)
and the parameter by KERN's own names (15-31), the selected track's ParamViews where the track
plays the same machine, else that machine's table (`core/params.cpp param_def`, linked into
kern-ui); "07 SOUND Q3" only for a machine this build has no table for.

**Stored scenes** (PERFORM's SCENES area, panel look, v16). The crossfader row keeps MORPH and its
percentage over the scale's right end, A and B as letters with the slot each holds; under it the 8
slots as a ruled 4 x 2 table: the number, a reversed A / B tag on the slot at that side, EMPTY
faint. A ScenePick waiting for the launch line is queued: the slot framed amber with a hollow amber
side tag and AT THE LINE; the slot it replaces shows its tag hollow and LEAVES AT THE LINE.

**MASTER view** (`app/master_view.cpp`, MIXER in MASTER, v14). The eight console columns give way to
the performance panel; MASTER BUS, MASTER FX and MASTER 2 stay right. PERFORMANCE FX: the effect
heard (DRY when none) with its amount numeral and scale; a glide in progress in amber (→ GATE ·
RIDES IN OVER 1 BAR, the target as an amber tick; under the words a 2 px rule, faint, filling amber
as v21 `perf_glide_pos` runs 0..1 to the landing, `mv_glide_h`); the 14 pad effects as 120 x 64 cells in pad order
(CLIP's and MASTER's columns 7-8 since WM10; 13 MORPH and 16 LOOPER are noted, not cells), the heard one reversed with its amount as a
run, the target framed amber. KILL EQ: three switches, killed = hatched with KILLED reversed (never
red), else TAP: KILL; the MASTER 2 gains under them. MASTER LOOPER: the lamp (faint idle, amber
hollow ARMED, vermilion RECORDING, ink square PLAYING), the state and its line (1 · 2 · 4 · 8 BARS
FROM THE BAR LINE / RECORDS FROM THE BAR LINE / 1 BAR OF THE MIX / 1 BAR · BAR 1 OF 1), LOOP MIX, the
position field (bar dividers, the run while playing; while recording the take so far in vermilion
at `mv_take_a` with a vermilion head, v21 `looper_pos` running through the take, BAR n OF m in the
line; hatched for an engine before v21), the 1 / 2 / 4 / 8
BARS keys (the current reversed, framed amber while armed) and LEAVE. ENERGY (-64..+64) and
TRANSPOSE (-12..+12 ST) from the centre on bipolar scales with what they do, FX GLIDE's four
positions. A section on MASTER 2's knobs has its legend reversed (ON THE KNOBS: Q7). Tokens
`layout.mixer.master_view.*`, `layout.perform.panel.scene_*`, `layout.strip.macro_pip*`,
`colour.knob_perform`. Demo 126-140 s.

### Live-state row and stage reading (UI12, live review LP10 / LP19)

**The row** (`app/live_row.hpp` words, pure, `test_ui_live_row`; `app/live_row.cpp` draws; panel
look only, `layout.perform.panel.live_h` 64, 0 hides it). Every performance-only state that changes
the sound without being in the pattern, in one ruled row of eleven modules between the lanes and the
bottom row (the lanes went from 64 to 56 px to make the room; nothing else left the page): PERF FX
(2 modules: the effect heard and its amount, a glide's target in the aside "→ GATE 100%"; TAPE STOP
while the tape stop runs), KILL (L M H), LOOPER (2: lamp, length, PLAYING · BAR 2/4), ENERGY,
TRANSPOSE (signed, a run from the centre), MACRO n (2: the macro last touched, SurfaceView
`perform_macro`, or the one learning; its position, the first target +N, or "+3 MORE UP" when other
macros are off rest), CLOCK (INT, OUT, MIDI IN, NO CLOCK), JAM REC (running time, number, GAPS in
vermilion). Grammar: at rest the legend and the reading in `colour.faint` (DRY, OFF, 0, INT), so a
neutral set reads as an empty row; engaged = reversed (an effect up, a band killed, the loop
playing, ENERGY / TRANSPOSE off zero, a macro up, MIDI clock in); a glide riding or the loop armed
= amber frame and type (pending); the loop's take and JAM REC = the red lamp; a fact that is not
engaged (CLOCK OUT, FOLLOW with no clock, JAM SAVING, the touched macro at rest while others are up)
in ink. A run along a cell's foot shows the amount, the loop's position or the centred offset.
Readings at `type.size.live_row` (26 px, cap 18). A tap on FX, KILL, LOOPER, ENERGY, TRANSPOSE or
JAM REC presses MASTER (the panel's button: the pads become those controls, MIXER shows MASTER's
view); MACRO and CLOCK take no tap (their controls are the PERFORM bank and SHIFT + TAP TEMPO).
`graphite-light.theme` keeps its layout and shows no row. Demo: 126-140 s with `--page perform`
(`screens/live-row/`); the real engine: `engine-*.png` there.

**Stage reading** (LP19: read at about 70 cm in low light on the 7-inch panel, 1280 x 800 on a 7-inch
diagonal = 8.49 px/mm). Two floors, theme tokens checked by `test_ui_theme` for the built-in theme and
every example theme:

| Token | Cap height | On the panel | At 70 cm | For |
|---|---|---|---|---|
| `type.live_min` | 30 px | 3.5 mm | 17 arcmin | the reading of a live decision: NEXT's name (`type.size.next` 44, never fitted smaller), the countdown numeral (96), a waiting STOP ALL |
| `type.live_min_text` | 16 px | 1.9 mm | 9 arcmin | the words with it: NEXT's legend line ("NEXT A2 · AT BAR 73", "EVERY TRACK STOPS · AT BAR 3"), the countdown's unit (BEATS, BARS, amber while something waits), NOW / NEXT's data line (UNDO → BACK TO, the next project's tempo), the strip band's held control and prompt, the live-state row |

Why these: 16 arcmin is the usual floor for reading characters (ISO 9241-303 asks 16, prefers 20-22)
and 3-5 mm the military panel guide's range for critical markings on a lit display at 71 cm
(MIL-STD-1472); a decision read in passing gets 17 arcmin. The words beside it are short caps in a
known place, read once the decision is found: 9 arcmin is about twice the 20/20 acuity limit (5
arcmin), light type on the near-black ground, and the most the strip band can hold (it grew from 24
to 32 px; its cells from 88 to 80, the value now sits over the scale's needle). `type.size.live` (23
px) sets those words; a text too wide at its floor is condensed sideways to `type.live_squeeze`
(0.8) and then cut (`live_text`), never shrunk below the floor. Toasts (18 px), legends (12 px) and
the lanes' data lines carry no decision and keep their sizes; CHAIN's and PROJECTS' NEXT cells are
not yet on the floors.

**A waiting STOP ALL** (EngineView v9 `stop_all_pending`, while playing) takes NEXT's place: STOP
ALL at 44 px in amber, "EVERY TRACK STOPS · AT BAR n" (or "AT 72.3" on a beat line), and the
countdown counts `launch_steps` to the line. Before, only the LAUNCH chip's pulse showed it.

### Set list (LV23, EngineView / SurfaceView v26, branch setlist)

The engine keeps the set in `KERN-DATA/setlist.txt` and reads the next song ahead while one plays
(`core/setlist.hpp`, `engine/storage_engine.cpp`); a change from the set is D1's project change with
`proj_queued_setlist` set. The words are `app/setlist_logic.hpp` (pure, `test_ui_setlist`); the page
is `app/setlist.cpp` (`Page::SetList`, after PROJECTS; no header tab). Where it shows:

- **PERFORM**: NEXT's legend for the set's change, "NEXT SONG 4/12 · AT BAR 44 · READY" (the entry's
  place in the set, the bar, READING / READY from `proj_queued` 1 / 2, NOW at 3), the name and the
  tempo as for D1, at the stage floors. Nothing waiting: the data line under NEXT says where the set
  is and what NEXT opens, "SET 3/12 · NEXT SONG ACID TEST · READY" (`setlist_preload` about
  `setlist_next`: READING, READY, FAILED), in ink3: a fact, not a decision; UNDO's way back wins it.
- **Header**: the wordmark cell's right-hand room (JAM REC's, which wins) says SET 3/12 on the open
  project's entry, AFTER 3/12 when the open project is not the set's (NEXT goes on after entry 3), SET
  OF 12 before the first song; NEXT 4/12 in amber while the set's change waits, the name line under
  KERN then "→ NAME · 44" in amber as for any D1 change (it keeps its size: the number went to the tag).
- **The band**: the song in an amber pill, "next song at bar 44 · SHIFT + MENU again cancels"
  (`Held::WaitSet`, checked against the Act::SetListNext binding). The mode pill reads MENU / SET LIST.
- **SET LIST page** (panel layout in both looks; `layout.setlist.*`): a title row (SET LIST and its
  size, the open project and SET n/N, how the panel plays it, OPEN PROJECTS: a tap pins that page), the
  entries as a ruled table of 56 px rows, and the selected entry on the right. A row: the number
  (mono), the project's ID mark (from the card's list; hollow when the list does not hold it), the
  name, its state line, the tempo. OPEN a reversed tag; NEXT a hollow ink2 tag with the read-ahead
  (READY, READING, "READ AHEAD FAILED: NEXT READS IT FIRST"); the waiting entry an amber 2 px frame and
  "OPENS AT BAR 44 · READY" in amber; entries before the set's position quiet (ink3, PLAYED); a
  missing entry (`setlist_missing`, no folder in Projects/) faint with a hollow MISSING tag in
  `colour.setlist.missing` (ink2) and "NOT IN PROJECTS/ · NEXT SKIPS IT": a quiet warning, neither
  amber (pending) nor vermilion (record / delete). The selection is the jog's cursor
  (`SurfaceView.setlist_cursor`) while the panel shows the page, crop marks and a printed field as on
  PROJECTS; a tap on a row selects it here until the jog moves. The right side: #5 OF 8, the name at
  40 px, BPM / TRACKS / PATTERNS / IN THE SET, a status cell (what happens to it: opens at bar n,
  read ahead, missing, open, played), then the actions as ruled cells. **NEXT** (`Cmd::SetListNext`)
  at the stage floors: "NEXT SONG 6/8 · READY · AT THE LINE (1 BAR)" (AT ONCE when stopped) at
  `type.size.live`, the song at `type.size.next`; while any change waits it is CANCEL in an amber
  frame (the engine's NEXT cancels whatever waits), the only amber frame on the right (the status
  and GO's CANCEL in amber type). **GO** (`SetListGo`, the selected entry at the line; on the waiting
  one CANCEL; on the open one or a missing one greyed). **ADD OPEN PROJECT** (`SetListAppend` with
  `proj_current` and `proj_gen`; "IT IS #3 · ADDS IT AGAIN" when it is in the set). **MOVE UP / DOWN**
  (`SetListMove`, the selection follows the entry). **REMOVE** (`SetListRemove`) held 0.9 s as
  PROJECTS' DELETE, vermilion: it takes the entry out, the project stays. The engine's toasts confirm
  each edit. Empty: THE SET IS EMPTY and the three ways to fill it.
- **PROJECTS**: a SET LIST cell in the title row (two modules at the list's right edge: SET 5/8, or
  EMPTY); a tap pins the SET LIST page.

Screens (real engine, `tools/setlist-gallery.sh`): `kern/screens/setlist/`. Not done: the pads
light missing entries dim red (menu.cpp), which 08 §6 reserves for record and DELETE (the screen
does not follow it); PROJECTS' rows do not say which projects are in the set.

### The live review's rows on screen (LV28-LV31, LV34, SQ11; EngineView v27-v30)

- **CLIP's live layout** (LV28): what the pads do comes from the table's pad columns
  (`Binding::cols`): the SHIFT / DELETE / COPY / SELECT maps say COLUMNS 1-2, PADS 3-5, COL 7-8
  ROW 1-7 with exact dot maps; the pill PATTERNS + KILLS + LOOP + FX; PERFORM's PATTERNS legend
  "PAD COLUMNS 1-2 · 3-8 KILLS LOOP FX".
- **RESET PERFORM** (LV30): DELETE's map has MASTER "Reset perform at the launch line"; while it
  waits, the amber band and one on the launch chip; the engine's toast when it lands.
- **NOTE's drum layout** (LV31): NOTE settings Q8 LAYOUT (KEYS / DRUMS, as the OLED), the pill
  TRACKS × VELOCITY, a held step's prompt "a pad plays its track".
- **Record settings** (SHIFT + REC): Q6 MOTION RES (1/16, 1/32, 1/64; LV34), Q7 SWING GRID (1/16,
  1/8; the playing pattern's), Q8 SWING (the selected track's share, 0-100 %, in the track's
  colour; SQ11). Touch: the switches two detents a value and a tap steps them; SWING 5 % a detent.
- **TEMPO GLIDE** (LV29): the tempo page's Q8 (OFF, 1, 2, 4 BARS); while `tempo_gliding` the cell
  says GLIDING and it and Q5 TEMPO are amber (`KnobInfo::queued`), and the header's TEMPO numeral is
  amber with GLIDE → the waiting project's tempo on its legend line (it waits for the line: amber,
  not the hand; no pop, no crop marks).
- **Motion lanes** (LV34): MASTER knobs (FILTER .. REV TONE, WARMTH LOW MID HIGH; not VOLUME, SWING)
  and the PERFORM macros record into the pattern's lanes. A knob whose lane has moves carries MOTION
  in small caps under its Q-number (the strip's cells, MIXER's MASTER FX and MASTER 2 cells; a
  macro's right on its value line), ink2; while a recorded move plays it is ink and the lock
  mark follows the name (`ParamView.locked_here`, a macro's `lanes_heard`), the scale's needle at
  the heard value over the knob's hollow base. While a REC pass writes a lane (`rec_lanes`) the cell
  is framed vermilion with REC, as a track parameter's motion. The perf FX lanes: MOTION or REC
  (vermilion) after MASTER's PERFORMANCE FX head. DELETE's map lists REC "Clear recorded moves" and
  Q-LINK TOUCH "Clear this knob's recorded moves" (the table's rows).
- **start in CLIP** (`start_clip`): no place on screen (no settings page).

### Kits and song sections (KS3; SQ10, SQ7; EngineView / SurfaceView v34)

[21](../../docs/concept/21-kits-and-sections.md): a kit per pattern letter (A..P), song sections
on the chain's slots. What the screen and the OLEDs read of them is in one header,
`personalities/step/song_view.hpp` (field names, ranges and words mirror `core/song.cpp`; checked
value by value in `test_surface_song_view`). Nothing shows until a project uses kits (more than
one, or not kit 1): a project that never gave a letter a kit looks as before.

- **Header**: KIT and the kit heard on the wordmark's line (the number at `type.size.live`); while
  the next pattern (a queued one, else the chain's next slot while playing) plays another kit, the
  arrow and that kit in amber: the swap waits for the pattern's line. JAM REC takes the room.
- **CHAIN** (panel): the title row's empty middle is SECTION (NOW's: "PLAY 1 OF 3 · SCN 1/2 ·
  E-24", "ONCE · SETS NOTHING" for a plain slot; tokens that do not fit become "+n") and KIT
  (modules 9-11, `layout.chain.kit_cell_m`: the kit heard, "OF 2" kits in use; framed amber with
  "1 → 2" and legend KIT · NEXT while the next pattern brings another). Each block: ×n right of the
  label when it plays more than once, the fields it sets in fine print under the name
  (`layout.chain.sec_line_u`), "· KIT n" after the label where the song changes kit (it differs from
  the slot before); NOW: PLAY n OF m (`layout.chain.play_line_u`, from `chain_rep_left`). A repeat
  waiting is not a jump: NEXT reads "A3 AGAIN · 2 OF 3", no amber. The slot held on the panel
  (`held_slot`) is in crop marks inside its block. The project's legend row names the shown
  letters' kits ("C: KIT 2 · D: KIT 1"). Long press a block: also "Section: the state now"
  (SectionCapture, as EDIT + slot) and "Section: plain slot" (SectionClear).
- **The strip under a held slot** (`KnobTarget::Section`): the eight section fields in Q-Link order,
  REPEAT ×n, the scenes, MORPH, ENERGY / TRANSP from the centre, TEMPO; a field that keeps reads
  KEEP in ink3 over AS LEFT, no scale (nothing is set). The band: the pill SLOT 04, "turn Q1-Q8 to
  set its section · let go to jump there", the slot's pattern. A drag on a cell turns its Q-Link
  (MORPH and TEMPO one value a detent, the rest one per two, as the control map). A pattern pad held
  in CLIP or NAVIGATE: "turn Q1: kit of its bank · the jog: colour", context BANK C · KIT 2; the
  strip's and the header's Q1 cell read KIT and the kit number (no saved mark), Q2-Q8 stay the track's.
- **Pattern sheet** (panel): the title "NAME, COLOUR AND KIT" and, right, "C PLAYS KIT 2 · WITH 1
  MORE BANK"; under the colours a kit row of 16 ruled cells (`layout.sheet.panel_kit_h`; the sheet
  rises to `layout.sheet.panel_y` 136 to make room): the letter's kit reversed, the heard kit with
  the play mark, kits in use in ink, the rest ink3. A tap sends KitSet at once (an unused kit
  starts as a copy of the letter's, the engine's toast says so); CANCEL gives the letter its kit
  back, as it does the colour.
- **OLEDs**: a held slot's section and a held pattern's kit (below, "Q-Link OLEDs").
- Demo: 172-191 s (the "kits" block). Graphite & Light shows none of this (round 2 kept).

### MUTATE and GEN (20, MG3; EngineView / SurfaceView v32)

A press of MUTATE or GEN (CLIP and MASTER row 3 columns 3 / 4) writes a candidate
into the playing pattern, heard at once, until the jog push keeps it (one undo step) or UNDO / DELETE
+ the pad reverts it ([20](../../docs/concept/20-mutate-gen.md) §2). Undecided, so it is drawn as
pending (amber), never as the hand or a record / delete; the hand is the held pad. Words and numbers
in `app/vary_logic.hpp` (pure, `test_ui_vary`); the role and EVOLVE names mirror `core/vary.hpp`.

- **The strip** (`knob_page` 10, `KnobTarget::Vary`, the OLED page's cells): while a pad is held Q1
  AMOUNT (MUTATE) or DENSITY (GEN) on a scale, Q2 EVOLVE (MUTATE; OFF, 1, 2, 4, 8 BARS), Q3 TRACK
  "T7 BASS" (the role GEN writes; a fact, no scale), Q8 "PUSH: KEEP" in amber while a candidate
  plays. Drags turn them (Q1 fine detents, Q2 two a value), as the Q-Links do with the pad held.
- **The band**: the pad held, a white MUTATE / GEN pill, "turn Q1: amount · Q2: evolve · the next
  press draws with them" (GEN: "turn Q1: density · the next press writes a LEAD part"), checked
  against VaryTurn (MASTER, CLIP). A candidate playing, with nothing held, in every mode but MENU:
  an amber pill with the candidate ("MUTATE BASS", "GEN ALL · 8") and "JOG PUSH keeps · UNDO
  reverts", "· evolves at bar 85" while EVOLVE waits for its line; checked against JogPush and Undo;
  before UNDO's way back to the last project (UNDO reverts first), not while the preset browser has
  the jog or while recording.
- **STEP** (panel): the grid framed amber while the selected track holds the candidate; the band's
  plate in place of the instructions while one plays in the pattern on screen: the legend "MUTATE
  CANDIDATE · DRAW 2 · NOT KEPT YET" in amber and KEEP: ONE UNDO STEP; the candidate at
  `type.size.live` in amber with AMOUNT 45 % (GEN: DENSITY and the part); EVOLVES AT BAR 91 in amber
  (EVERY 2 BARS, HALF THE AMOUNT) or EVOLVE OFF; AGAIN: ANOTHER DRAW FROM THE SAME STEPS; KEEP and
  REVERT as band-tall keys over Q7 / Q8 (JOG PUSH · AS HEARD, UNDO · AS IT WAS), reversed with crop
  marks under a finger, Cmd::VaryEnd.
- **PERFORM** (panel): a candidate's rows framed amber round the steps and "MUTATE · NOT KEPT" /
  "GEN · DRAW 3" in amber in place of the data line.
- **MASTER view**: the two cells after the effects are row 3's pads 7 and 8 (pad order), MUTATE and
  GEN: the pad number, the amount, the name, the selected track (GEN: its role); the candidate's
  kind framed amber with PUSH KEEPS; DELETE held while one plays: REVERT, DELETE + PAD in vermilion
  (what that press does); held on the panel or under a finger: crop marks. The note on 13 MORPH and
  16 LOOPER moved to the section's legend line.
- **Receipts** ("Action receipts" above): each draw on the changed steps, KEEP's ring, REVERT's
  steps; draws counted since the candidate began (`Feedback::vary_draws`).
- **The SHIFT map** reads the table: in CLIP PAD 19 "MUTATE every track heard", PAD 20 "GEN every
  track heard", in MASTER PAD 23 / 24; DELETE's layer PADS 19-20 / 23-24 "revert MUTATE / GEN". A
  single pad now reads PAD n (it read PADS 19-19).

Demo 191-205 s (`vd_script`, the "vary" blocks; the song holds its pattern there): MASTER
191.0-196.2 (MUTATE on BASS held 191.4-193.0, Q1 30 → 45 %, Q2 EVOLVE 2 BARS; again at 193.8; EVOLVE
on the even bar lines; JOG PUSH keeps at 195.6), CLIP 196.2-201.0 (SHIFT 196.6-197.5, GEN ALL at
197.0, again at 198.4, UNDO reverts at 199.6, MUTATE on BASS at 200.4), NOTE / STEP 201.0-204.0
(the plate; KEEP at 203.2). Screens: `/mnt/project-files/kern/screens/mutate/`.

### The screens of 2026-12-14 (CL3, SQ14a, FX11, RS3, IL3, ED3; view 58)

Written up in [45](../../docs/concept/45-touch-screens.md). The widgets and where they hang:
`clip_matrix.cpp` (PERFORM's lanes while CLIP is the mode; `perform.cpp` swaps them), `auto_lines.cpp` +
`auto_logic.hpp` (a child of the CHAIN page over the project's table; the lane's columns are the blocks',
`scroll_.x` and the 160 px pitch), `group_view.cpp` (MIXER page 6) with the group insert slots 8 and 9 in
`fx_view.cpp`, `capture_view.cpp` (MASTER view, knob page 11; the CAPTURE tab in `master_view.cpp`),
`sample_edit_view.cpp` (a root overlay over the main area while knob page 15 is up, `sample_edit_up`). Demo
pages for stills: `--page clips | groups | capture | capture2 | lines | sampleedit | mod` (`ui/data/demo.cpp`, the
screens' block: `sc_reset`, `sc_command`, `sc_publish`). No theme tokens were added: positions are on the 8 px
unit, sizes are existing tokens. `core/sample_edit.cpp` and `core/sample_zones.cpp` are linked into kern-ui for the
AMOUNT names (`sample_edit_amount_text`).

### Note grid (SQ15, `app/roll_view.cpp`, `app/roll_logic.hpp`)

STEP's ROLL key (the page strip's first cell, where "BARS" stood) opens the selected track's notes as a
piano roll over the main area ([29](../../docs/concept/29-note-grid.md)); its own STEP key closes it. On the panel, STEP SEQ pressed again
while it is the mode opens it (and once more closes it); `RollOpenKey` in routing.hpp. It draws
in the panel's grammar, reading only the views the STEP page reads (`trig_mask64`, `step_note64`,
`step_length64`, `step_micro64`, `step_prob64`, `velocity64`, `key_root` / `key_scale`):

- Title row (the STEP page's cells): the track's ID numeral and name, NOTES (count and range), ZOOM (steps
  across, - / + keys), FOLLOW (reversed while on), STEP (back). Then a 32 px ruler (steps, bar numerals in
  `kMonoBold`), the grid of 12 semitone rows of `layout.roll.row_h` 28 px (the rows that fit; this is
  **below** `touch.min` on purpose: a row is a lane, a note's hit area reaches `layout.roll.slack` 6 px past
  it, and A95 is the check on the Force), the velocity lane under it on the same columns, and the band over
  the Q-Links (the STEP page's height and cells).
- Left gutter: a printed keyboard, white-key rows a field, black keys a block from the left, C and the key's
  root named, a mark on in-key rows. The grid's rows: black-key rows on the ground, out-of-key rows veiled,
  a rule over each C; every other beat lifted; past the track's length veiled with a heavy end rule.
- Notes: a flat block in the ID colour, the pitch named inside from 44 px wide; hatch under 100 % probability,
  hollow while the track is muted, an ink block while it plays, the hand's crop marks and a handle bar when
  selected. The selected note's bar in the lane is ink. The playhead is the STEP page's ink line from the ruler
  through the lane. No animation: nothing here changes state on its own, and a drag is its own feedback.
- Band: PITCH, STEP, LENGTH, VELOCITY, MICRO in the first five cells (value at 26 px over an engraved scale,
  the cell the finger drags reversed), a hint in cells 6-7 with nothing selected, DELETE in cell 8 (vermilion
  frame: it clears) with a note selected.
- Gestures are previewed from the widget's own state and sent once on lift (`Cmd::EditNote`); after the lift
  the preview stays until the view carries the note or 0.4 s have passed, so the note never jumps back.
  Pitch changes sound the track through `Cmd::NoteOn` / `NoteOff`, except while REC is armed (they would be
  recorded). `KERN_UI_ROLL=1` opens it at start (stills, `test_ui_roll` covers the logic).
- Demo timeline: none; the grid needs the engine's note data, so stills come from the real engine
  (`tools/live-gallery.sh` style) or `kern-ui --demo --page step` with `KERN_UI_ROLL=1`.

### Saved values (D4, EngineView v13, `app/saved.hpp`)

SHIFT + touch on a Q-Link returns the parameter to its saved value (the control map's
RestoreParam). The screen shows where that would go: wherever a scale's current value differs from
the saved one (`saved_value`, `saved_master`, `saved_master2`, `saved_bpm`; more than 0.005 apart)
a hollow 7 px box (`layout.scale.saved`, ground fill, 1 px ink frame) sits on the scale at the
saved value: SOUND's 32 cells (not STEPS, `saved_default`; only on the plain track page, held steps
and a held scene restore nothing), MIXER's level / pan / sends of the selected track (the view
carries saved mix values for the selected track only), the master and MASTER 2 cells, and the
Q-Link strip for whatever the knobs address (track params, MIXER rows, MASTER, the tempo).
`restore_seq` counts restores; on a change (not the first view) the restored parameter answers for
`motion.saved.hold` 1.2 s, then decays with `motion.saved.tau` 0.3 s: the box at the value, now
equal to the saved one, and a SAVED tag (ink block, legend type) at the cell (SOUND, MIXER, master
cells, the strip cell in place of its Qn). The OLEDs carry the same: a hollow 4 x 7 box on the bar
at the saved value and a SAVED chip on the value row for 1.5 s after a restore (OLED section).

## Touch (same actions as the hardware)

| Where | Tap | Drag | Long press |
|---|---|---|---|
| Lane header | select track | | menu: mute, solo, select, clear track |
| M / S badge | mute / solo, on the project's quantize grid (QueueMute / QueueSolo) like the assign row | | |
| Step cell | the step's pad: Press on touch, Release on lift (tap = toggle, hold = G1, as on the panel) | | another lane in STEP SEQ: TRACK SELECT, then its pad held. Where no pad shows a step of the selected track (NOTE, CLIP, XYFX, another MATRIX window): Control::ScreenStep Press / Release (value = step), which the control map treats as that step's pad: tap toggles, hold is a G1 target (Q-Links lock it, a NOTE key sets its note, the OLEDs say STEP n). Another lane: TRACK SELECT first, then the same |
| Pattern cell | queue at the bar | | menu: switch now, queue, name and colour (the sheet), append to chain, clear |
| Song block (CHAIN) | jump there at the end of the pattern (ChainJump b=0) | | menu: jump now, jump at the end, name and colour, delete slot |
| Project tile (CHAIN) | queue | | menu: append to chain, queue, switch now, name and colour, chain on/off |
| Pattern sheet | key: type (A-Z, 0-9, space, '-', 8 max); swatch: SetPatternColour at once; DONE: SetPatternName; CANCEL or outside: restore the colour | | |
| Scene tile | jump morph to A / B | crossfader track: morph | |
| Scene slot (PERFORM panel, v16, 8) | ScenePick at the line to the side the morph is further from (B under 50 %); nothing on a slot already at A or B | | menu: at A / at B at the line, at A / at B now (ScenePick param 1) |
| PERFORM macro cell (strip, `knob_page` 9) | Q-Link touch; double tap: MacroSet back to rest (0 %) | MacroSet b=1 (delta), like Q1-Q8 | menu: back to rest, clear its targets (MacroClear) |
| MASTER view: effect cell (14) | PerfFx param 1 (the pad: up at the amount, riding in over FX GLIDE; on the effect up, let go); held past `mixer.master_view.hold_s` it is momentary: lifting lets go | | |
| MASTER view: kill switch LOW / MID / HIGH | KillEq b=2 (toggle: a tap latches, as SHIFT + pad) | | |
| MASTER view: kill gain (MASTER 2 Q2-Q4) | double tap: back to the saved value (RestoreMaster a=1, as SHIFT + touch) | Master2Nudge, like a knob | |
| MASTER view: 1 / 2 / 4 / 8 BARS, LEAVE | PerfLooper a=1 b=bars from the bar line; the playing length again or LEAVE: a=2 | | |
| MASTER view: LOOP MIX / FX GLIDE / ENERGY / TRANSPOSE | double tap: 127 (the loop alone) / BEAT (the default) / rest (ENERGY, TRANSPOSE a=2) | PerfLooper a=3, PerfGlide, Energy a=1, Transpose a=1: MASTER 2 Q5-Q8 | |
| FILL, 1/8, 1/16, 1/32 | momentary while touched | | |
| XY field | | XY FX while touched | |
| Q-Link cell | touch = Q-Link touch; double tap: reset (below) | the value, up = more (drag-to-change, below) | menu: reset, clear lock |
| Strip band tab (SOUND .. TRIG, LEVEL .. SEND B) | bring that bank / MIXER row to the knobs (KNOBS presses) | | |
| Bank overview | bring that bank to the lanes (LEFT / RIGHT, MATRIX: UP / DOWN presses); + BANK: AddBank, then walk to it | | |
| MIXER fader / pan / send | pan: to the finger; double tap: level to unity, pan to the centre, send to 0 | SetLevel (the cap follows the finger on the dB scale) / SetPan (across: to the finger; up or down: like a knob) / SetSend (like a knob): the MIXER pads' commands; the Q-Link touched while its row is on the knobs | pan to centre, send to 0 |
| MIXER master ring / cell, MASTER 2 WARMTH | double tap: back to the saved value (RestoreMaster a=0, WARMTH a=1, as SHIFT + touch) | MasterNudge / Master2Nudge, like a knob; Q-Link touched in MASTER | |
| SOUND parameter cell | bring its bank to the knobs (KNOBS presses, only while the knobs address the track); double tap: reset | the value (NudgeParam, NudgeLock on held steps, SceneEditParam on a held scene); on its Q-Link when its bank is on the knobs | |
| SOUND machine button | PresetBrowse a=1: the browser on the track's machine (its category tab, its presets or samples); an engine without the browser (before v18): open / close the machine tiles, a tile: SetMachine | | |
| SOUND SAMPLES key (SAMPLER's right column) | PresetBrowse a=1 with the browser on its SAMPLES level | | |
| Browser: category tab (ALL + the catalogue's) | show that category's machines (ALL: every machine, by category) | | |
| Browser: machine row | SetMachine at once (a new sound from its defaults; UNDO takes it back), then PresetBrowse a=1 again (the engine ends a browse on a machine change); the tab, the view and the preset list follow | scrolls, flings | |
| Browser: PRESETS / SAMPLES (sample machines) | switch the third level | | |
| Browser samples: TOP / UP | SampleBrowse a=3 / a=2 (b = sample_gen) | | |
| Browser samples: folder row / its PICK key | open it (SampleBrowse a=1, param = entry) / pick the folder (ASSIGN TO TRACK then takes all its files) | scrolls, flings | |
| Browser samples: file row | pick it (crop marks; the actions name it) and hear it: SampleAudition a=1 (param = entry, b = gen); on the file heard or loading: a=0. Before v31: pick only | scrolls, flings | |
| Browser samples: zone row / + NEW ZONE | the target zone for TO ZONE n (a second tap lets go) | scrolls | |
| Browser samples: ASSIGN TO TRACK / TO ZONE n | SampleAssign (track, param = entry, b = gen, a = -1 / n): instant, one UNDO step | | |
| Browser samples: CLEAR ZONES | first tap arms (vermilion, 3 s), the second: SampleClear (one UNDO step) | | |
| Browser samples: leaving the level | an open folder, TOP / UP, PRESETS, another machine, KEEP / CANCEL / a mode button: SampleAudition a=0 when something is heard or loading | | |
| SOUND preset row (panel look, when the view has the preset fields) | PresetBrowse a=1 for the selected track: the preset sheet | | |
| Preset sheet: row | PresetLoad (index, preset_gen); nothing on the current row | scrolls, flings on release | |
| Preset sheet: category cell | filter the list to it (ALL first), scroll to its first row; the filter follows the loaded preset's category | | |
| Preset sheet: KEEP / CANCEL | PresetBrowse a=0 / a=-1 | | |
| Preset sheet: SAVE / RENAME | the name entry (keys as the pattern sheet's; 1-17 letters, A-Z 0-9 space -); SAVE / RENAME there: PresetName chunks, then PresetSave a=0 / PresetRename (index, gen); a taken name greys it | | |
| Preset sheet: DELETE (user presets) | first tap arms (vermilion, 3 s), the second: PresetDelete (index, gen) | | |
| Preset sheet: a greyed action | a toast saying why (READING THE CARD, FACTORY PRESETS STAY ...) | | |
| Held step card (STEP) | double tap: the field to a plain trig's value | the field (NudgeStepField); on the TRIG bank the tiles are their Q-Links | |
| REC tile (PERFORM) | the REC button (Press / Release through the control map) | | |
| STEP (panel): KEEP / REVERT on the candidate's plate (20) | Cmd::VaryEnd a=1 / a=0, as the jog push / UNDO | | |
| MASTER view: MUTATE / GEN cell (20) | the pad, on the press: Cmd::Mutate / Generate on the selected track (GEN with the NOTE pads' key, `vary_gen_key`), SHIFT held: ALL (a=1), DELETE held: VaryEnd a=0 (REVERT) | | |
| Header tab / play | pin page / PLAY or STOP | | |

### Drag-to-change (`app/touch`, 2026-12-12)

Owner feedback after the first run on the Force: "I cannot change the parameters on the
touchscreen, e.g. cutoff". Every value the screen shows now changes by a vertical drag on it,
relative, like a knob: up = more. Nothing moves until the finger has gone `touch.drag.slop` (8 px)
up or down, so a tap stays a tap and keeps its old meaning; the slop is not counted. A continuous
value moves its full range over `touch.drag.range` (280 px, about 33 mm) at a normal speed
(`touch.drag.fast` 400 px/s and up) and a quarter as far when dragged slowly (`touch.drag.fine`
at `touch.drag.slow` 60 px/s and below, smooth between): fine is slower motion, no second finger
(the second finger is often the one holding a step). A choice (condition, quantize, mode, scale ...)
moves one value per `touch.drag.step` (28 px). A double tap (`touch.double_tap_s` 0.35 s,
`touch.double_tap_px` 40 px) resets where the engine has a command, the same resets as SHIFT +
touch on the Q-Link: ResetParam (held steps: ClearLock), SetLevel unity, SetPan centre, SetSend 0,
SetClickLevel, SetStepField to a plain trig's value, RestoreMaster (MASTER both banks: the saved
value, also from the strip's MASTER bank cells); none for tempo, a held scene and the control map's
own settings.

What a drag sends is what a Q-Link turn sends in that state (`touch.cpp drag_msgs`,
`test_ui_touch`): NudgeParam on the selected track; NudgeLock on every held step (on the surface,
the first move goes through the Q-Link as one detent so the control map marks the held pad used: its
release is a hold, not a tap that would toggle the step); SceneEditParam on the held scene (the
same first detent, so the scene is not recalled on release); NudgeLevel / NudgePan / NudgeSend,
MasterNudge, Master2Nudge, NudgeClickLevel, NudgeTempo (64 BPM over the full drag); NudgeStepField
on the held steps. Values the control map keeps itself (record settings, click sound / count-in /
on, NOTE's scale / root / octave / velocity / pressure, ARP, the TRIG bank) go through the Q-Link
as Turn detents: two per value where the map counts two, fine detents (`touch.drag.unit` 6 px) for
velocity, probability, gate and pressure, which the map accelerates. Commands rather than detents
for continuous values: the control map's acceleration (G10) reads the gaps between detents, which a
finger's event rate would turn into 8x at any normal drag speed.

While a finger is on a value that is on a Q-Link now, that Q-Link is Touched (G9) and Untouched on
lift: the strip cell rises, the knob card drops on other pages, SOUND focuses the cell, the OLED
shows the parameter, and motion recording records the drag. Where no Q-Link addresses the value
(a SOUND bank not on the knobs, another MIXER row) the page rings it white (`touch.ring`): the hand.

| Where | Covers | Sends |
|---|---|---|
| Q-Link strip cell | whatever the knobs address: track params, locks, scene, MIXER rows, MASTER both banks (bank 2 Q5-Q8: LOOP MIX, FX GLIDE, ENERGY, TRANSPOSE), record, click, NOTE settings, TAP tempo, TRIG fields, ARP, the PERFORM macros | `knob_drag` |
| MIXER's MASTER view | kill gains, LOOP MIX, FX GLIDE, ENERGY, TRANSPOSE | `gain_drag` (Master2), `perf_drag` |
| SOUND | all 32 parameters, CUTOFF included, any bank | `param_drag` |
| MIXER | faders, pans, sends (absolute, as before, plus the Q-Link touch and double tap); the 8 master rings | `mixer_drag`, `master_drag` |
| STEP held-step card | NOTE, VEL, PROB, LENGTH, COND, MICRO, RETRIG; on the TRIG bank the 8 tiles | `field_drag`, `knob_drag` |

Not draggable: the ARP bar on PERFORM and the ARP row on STEP (ARP held puts the fields on the
strip), the header's tempo and launch quantize (TAP TEMPO / SHIFT pages on the strip), NOW / NEXT.

### Touch sizes (audit, 2026-12-12)

The Force's panel is the 7-inch 16:10 (01-target-platform §6, "the 7-inch panel"): about 151 x
94 mm, so 1 mm = 8.5 logical px and 10 mm = 85 px (not the 10.1-inch 217 x 136 mm the task
assumed, where 10 mm = 59 px). Floors: `touch.min` 52 px (6 mm) for anything touchable,
`touch.primary` 64 px (7.5 mm) for primary controls. A drawn target smaller than that grows
invisibly around its centre (`grow_to`); where grown neighbours overlap the drawn rect wins, then
the nearest centre (`pick`, host-tested). `Widget::hit_test` lets a hit area reach past a widget's
rect (the strip's tabs into the gap above it, the pattern tabs into the title row). Hit areas in
logical px, w x h; "was" where this pass changed it:

| Page | Target | Drawn | Hit now | Was |
|---|---|---|---|---|
| header | KERN / project (PROJECTS) | wordmark | 260 x 56 | |
| header | page tab (5) | 86 x 32 pill | 86 x 56 | |
| header | PLAY | 44 x 36 | 60 x 56 | |
| strip | Q-Link cell (8) | 149 x 78 | 157 x 88 (74 tall under a tab) | 157 x 88, drag = 3 px per detent, accelerated |
| strip | band tab (4, when the band has tabs) | caption 104 x 24 | 104 x 52 (nearest centre with the cells) | not touchable |
| PERFORM | lane header: select | name | 100 x 64 | 134 x 64 |
| PERFORM | M badge | 28 x 28 | 52 x 64 | 34 x 52 |
| PERFORM | S badge | 28 x 28 | 41 x 64 (to the first step) | 34 x 52 |
| PERFORM | step cell (32 per lane) | 15 x 40 | 19 x 64 pitch | same: below the floor, see below |
| PERFORM | bank overview box / + BANK | 164 x 36 / 92 x 36 | 174 x 48 / 92 x 48 | 36 tall (the press test reached 48, the widget's rect did not) |
| PERFORM | pattern cell (8) | 92 x 48 | 98 x 54 | |
| PERFORM | pattern bank tab A / B | 36 x 20 | 70 x 52 (the cells win where nearer: 70 x 47) | 44 x 26 |
| PERFORM | scene tile A / B | 96 x 116 | 104 x 116 | |
| PERFORM (panel, v16) | scene slot (8) | 100 x 52 ruled cell | 100 x 52 | new |
| PERFORM | crossfader | 28 x 42 cap, 132 track | 152 x 128 | |
| PERFORM | FILL, 1/8, 1/16, 1/32 | 72 x 56 | 72 x 56 | |
| PERFORM | REC tile | 72 x 56 | 72 x 56 | not touchable (drawn as a key) |
| PERFORM | XY field (XYFX) | 392 x 316 | 392 x 316 | |
| STEP | step cell (32) | 65 x 100 (held) .. 140 (tall) | 71 x 144 .. 184 pitch | |
| STEP | held step: NOTE / field (6) | text | 112 x 84 / 60 x 44 | not touchable |
| STEP | held step on TRIG: tile (8) | 149 x 192 | 157 x 212 | not touchable |
| STEP (panel) | step cell (32) | 64 x 104 .. 200 (tall) | 72 x 144 .. 240 pitch | |
| STEP (panel) | held step: field cell (8, over the Q-Links) | 160 x 60 ruled cell | 160 x 60 | |
| STEP (panel) | held step on TRIG: cell (8) | 160 x 252 | 160 x 252 | |
| STEP (panel) | KEEP / REVERT (a candidate plays, nothing held) | 160 x 80 ruled key (the band tall) | 160 x 80 | new (20) |
| SOUND | parameter cell (32) | panel: 110 x 104 (short row), 110 x 224 (the bank on the knobs); Graphite: 92 x 85 / 92 x 210 | panel: the cell; Graphite: 98 x 98 / 98 x 224 | the row only (tap) |
| SOUND | bank row title (tap) | panel: 880 x 24; Graphite: 784 x 20 | the same + the cells' tap | |
| SOUND | machine | panel: 400 x 80 ruled button; Graphite: 224 x 52 | panel: 400 x 80; Graphite: 224 x 64 | 170 x 24 chip under the name |
| SOUND | machine tile (8, one per MachineId) | panel: 200 x 64 table cell; Graphite: 136 x 49 | the same | |
| MIXER | strip top: select | panel: 120 x 56 ID cell; Graphite: 116 x 56 | the same | |
| MIXER | pan | panel: 120 x 64 row; Graphite: 88 x 6 bar | panel: 120 x 64; Graphite: 116 x 52 | 116 x 46 |
| MIXER | send A / B | panel: 120 x 64 rows; Graphite: 32 px ring | panel: 120 x 64; Graphite: 58 x 61 | 58 x 64 |
| MIXER | fader | panel: 22 x 9 cap on a 240 px travel; Graphite: 40 x 268 track | panel: 120 x 320 (LEVEL cell); Graphite: 80 x 300 | |
| MIXER | M / S | panel: 60 x 64 cells; Graphite: 44 x 36 | panel: 60 x 64; Graphite: 58 x 60 | |
| MIXER | master ring (8) / WARMTH | panel: 160 x 88 cells; Graphite: 32 px ring | panel: 160 x 88; Graphite: 54 x 73 | not touchable |
| MIXER (MASTER view, v14) | effect cell (14) | 120 x 64 | 120 x 64 | new |
| MIXER (MASTER view, v32) | MUTATE / GEN cell (2) | 120 x 64 | 120 x 64 | new (20) |
| MIXER (MASTER view) | kill switch (3) / kill gain (3) | 120 x 104 / 120 x 80 | the same | new |
| MIXER (MASTER view) | loop key 1 / 2 / 4 / 8, LEAVE / LOOP MIX | 120 x 80 / 160 x 64 | the same | new |
| MIXER (MASTER view) | ENERGY, TRANSPOSE / FX GLIDE | 400 x 184 / 160 x 184 | the same | new |
| CHAIN | song block | 150 x 178 (panel: 160 x 192 ruled cell) | 150 x 190 (panel: 160 x 216, the ruler too) | |
| CHAIN | project tile (16) | 138 x 121 (panel: 160 x 144 ruled cell) | 146 x 129 (panel: the cell, 160 x 144) | |
| PROJECTS | list row | 784 x 78 (panel: 800 x 80 ruled row) | 784 x 78 (panel: 800 x 80) | |
| PROJECTS | LOAD / SAVE ... tile (7) | 200 x 72 (panel: 240 x 72 ruled cell, DELETE 480 x 72) | same as drawn | |
| PROJECTS | RECOVER / DISMISS | 150 / 140 x 52 (panel: 160 x 80 cells) | same as drawn | |
| PROJECTS | SAVE AS sheet: key / suggestion | 98 x 80 / w x 64 (panel: 106 x 80 ruled keys / w x 56) | same as drawn | |
| pattern sheet | key / swatch / CANCEL, DONE | 98 x 80 / 74 x 74 / 170 x 76 | same | |
| SOUND (panel) | preset row (BROWSE) | 400 x 64 ruled row | the same | new |
| preset sheet | list row / category cell / action | 800 x 56 / 120 x 62 (2 columns, up to 64 tall) / 240 x 72 | same as drawn | new |
| preset sheet | name entry: key / CANCEL, SAVE | 112 x 88 / 176 x 80 | same as drawn | new |
| browser | category tab (7) / machine row / PRESETS, SAMPLES | 148 x 56 / 240 x 52 / 400 x 56 | same as drawn | new |
| browser | preset row / preset category cell (2 columns) | 560 x 56 / 120 x 52 .. 64 (the footer goes before a cell falls under 52) | same as drawn | new |
| browser samples | TOP, UP / file or folder row / PICK key / zone row | 80 x 56 / 480 x 56 / 80 x 56 / 320 x 56 | same as drawn | new |
| SOUND (panel, SAMPLER) | SAMPLES key | 120 x 56 ruled cell (a framed key inside) | 120 x 56 | new |
| menu | item | 300 x 64 | 300 x 64 | |
| overlays, knob card, toasts, start card | none (the start card ends at any touch, which also reaches the page) | | | |

Below the floor by design: the 32 step cells of a PERFORM lane (19 px pitch, 2.2 mm; 8 px with 64
columns): eight lanes of 32 or 64 steps in 614 px cannot be finger-sized; the pads are the steps' primary control, STEP (NOTE)
has them at 71 x 144, and a long press holds one (G1) for locks. PERFORM's S badge is 41 px across
(the lane's 64 px tall): the steps begin there; the TRACK ROW buttons are mute and solo's primary
control, MIXER has M / S at 58 x 60. The pattern tabs and the strip's
band tabs reach 47-52 px only by taking the gap around them. Display-only things that look like
chips and take no touch: the launch-quantize chip in the header, CHAIN ON and the pads' window
chip on CHAIN, the track chips on STEP.

### FX settings: where they are

- **A track's effect sends and modulation** (DELAY and REVERB send, CHORUS, PAN, DUCK, LFO RATE /
  DEPTH / DEST): the track's bank 3, FX / SENDS. Press EDIT: SOUND opens; its row "3 FX / SENDS"
  says TAP: TO THE Q-LINKS (Graphite: TAP FOR Q-LINKS) and that DELAY / REVERB are sends to the
  master FX, set on MASTER: a tap puts it on Q1-Q8 (or press KNOBS until FX / SENDS is underlined in
  the strip's band, or tap FX / SENDS in the band on any page); turn the Q-Links or drag the values
  on the screen.
- **The effects themselves** (DLY TIME, DLY FDBK, REV SIZE, REV TONE, master FILTER, COMP, SWING,
  VOLUME): press MASTER: the MIXER page, its MASTER column says ON Q-LINKS and Q1-Q8 turn them;
  KNOBS flips to MASTER 2 (WARMTH). The master cells (Graphite: rings) drag on the screen in any mode ("PRESS MASTER:
  Q-LINKS" over them while the knobs are elsewhere).
- **How much of each track goes to the effects, all tracks at once**: press MIXER, then KNOBS to
  SEND A (delay) or SEND B (reverb) (or tap the band's SEND A / SEND B); the send rings on each
  strip drag too.
- XYFX has no button on the Force (A61); the XY field shows only where the mode is reached otherwise.

Commands (`ui_to_engine`) for edits; ControlEvents (`ui_controls`) for things the panel has
(Q-Links, PLAY, KNOBS, mode buttons, arrows, track select, and the pad of a touched step), so they
go through the control map exactly like the panel: a step held on the screen is a held pad, the
surface thread knows it and the Q-Links lock it as in G1 (`routing.hpp step_pad`). A hold that
starts with a long press releases its pad no sooner than 0.55 s after the press, so the control map
never reads it as a tap (which toggles). In two windows (`KERN_DESKTOP=windows`) kern-ui's own window
maps a few keys as kern-vsurface does ([DESKTOP.md §5](../DESKTOP.md#5-controls)): Space PLAY, Backspace
STOP, R REC, Shift, Tab MENU, K KNOBS, E EDIT, F1-F8 the mode buttons (SHIFT + F8: XYFX); F9 toggles the
OLED mirror. (Before the binding review of 2026-12-13 it had its own map: Tab KNOBS, F2 NOTE, F5 an XYFX
button the panel does not have, O the OLED mirror.)

## Mode and next action (`app/hints.cpp`)

Owner feedback after the first run on the Force (2026-12-12): the workflow was "not always clear".
The screen now answers two questions at every moment, from the views alone:

- **What mode am I in, what do the pads do?** The header's mode pill: `mode_line(sv)`, the peeked
  mode while a mode button is held (G3), with the latched one it returns to. The pads text of each
  mode is checked against the action a plain pad press runs there (`test_ui_hints`).
- **What will my next press do?** The strip band: `next_action(sv, ev, ...)` walks one table, in
  priority order (record page, DELETE, COPY with and without a source, SELECT, EDIT, KNOBS,
  NAVIGATE held, ARP, TAP TEMPO, NOTE held, scene, step(s) on the TRIG bank, step(s), track select,
  pattern pad, FILL, repeat, MENU armed, a held mode button, latched settings pages, SHIFT). Each
  row names the binding the next press runs (control, trigger, modifier, action) and shows only
  when the STEP control map has that binding in the current mode; placeholders take the binding's
  own label (`%`, "turn Q1-Q5: arp mode, rate, octaves, gate, latch") and its control as printed
  (`&`, "SHIFT + REC closes"), so a prompt cannot promise what the panel no longer does.
  `test_ui_hints` checks every row in every mode it is written for, and the prompts of the common
  states.
- **Will something happen at the next line?** The amber count on the launch-quantize chip
  (`launch_pending`, `launch_progress`).
- **With nothing held** (11-live-set-flow §2.4, §4 items 6 and 10), the table's last rows are
  states, not holds, and still name the binding the next press runs: while something waits for the
  line and one press cancels it, an amber pill with what waits and how ("A2 GROOVE" · "lands at bar 35
  · tap it again to cancel" in CLIP, PatternQueue; "KICK MUTE" · "at bar 36 · press it again on the
  TRACK ROW to cancel", TrackAssign, only while the assign row is on that function and the track is
  in the row's bank; "2 MUTES" for several); stopped, a white PLAY pill with what it starts ("starts
  A1 INTRO at 1.1", Play) or continues ("continues A2 GROOVE at 8.3 · SHIFT + PLAY from the top",
  Play and PlayFromTop, both checked). Where the cancel is not one press (a queued pattern outside
  CLIP, the track on another bank, STOP ALL: D6) nothing is promised; NOW / NEXT and the chip
  show it. Not while armed to record (REC from stop counts in).
- **The set's change waits** (LV23, EngineView v26): while `proj_queued_setlist` (not UNDO's way
  back), an amber pill with the song and "next song at bar 44 · SHIFT + MENU again cancels"
  (`Held::WaitSet`, names Act::SetListNext), in every mode, before a waiting pattern.
- **UNDO after a project switch** (D1, EngineView v13): while `proj_undo_back`, the band says UNDO ·
  "→ back to LIVE SET 12-12" (`proj_back_name`); while that swap waits for the line
  (`proj_queued_back`), an amber pill with the project and "back at bar 41 · UNDO again cancels".
  Both name the Undo binding (Press, no modifier), so they show only where it exists.
- **RESET PERFORM waits** (LV30, `Held::WaitReset`, EngineView v27 `perf_reset_pending`): an
  amber pill RESET PERFORM with "at bar 42 · DELETE + MASTER again cancels" (the table's
  PerformReset row on DELETE + MASTER), and one more on the launch chip. When it lands the toast is
  the engine's ("Perform reset", `perf_reset_seq` counts the resets). Demo 77.9-79.4 s.
- **The pads text follows the layout** (`mode_line(sv)`): CLIP reads "PATTERNS + KILLS + LOOP +
  FX" while the table gives CLIP's patterns some pad columns and a kill, loop or effect the rest
  (`shift_map.cpp clip_live_layout`, Binding::cols, LV28); NOTE reads "TRACKS × VELOCITY" while
  `SurfaceView.note_layout` is the drum layout (LV31, v27), and a held step's prompt then says "a
  pad plays its track" (Mod::DrumLayout comes before the held step in the control map).
- **The start card** (`hints.cpp start_card`, drawn in `overlays.cpp`): the same views and the same
  check; each "how" line ("SHIFT + PLAY from the top", "CLIP + a pattern pad picks another first
  pattern", "MENU another project", "MENU, THEN RECOVER") only when its bindings exist in the mode.
  It reads `project_name`, `project_dirty`, `project_saved_time`, `recovery`, `recovery_time`, the
  pattern and the position; the saved time says "today 13:40" or "12 DEC 13:40" (local time). It
  never shows when the engine is already playing as the UI attaches (a UI restart mid-set).

COPY's source in STEP SEQ is read as a step: SurfaceView.copy_source does not say whether it is a
step or a track there (see the report of 2026-12-12; a `copy_kind` field would settle it).

## Held-modifier overlays (G4 SHIFT, G5 DELETE, G6 COPY, G7 SELECT, G8 EDIT, KNOBS)

Holding a button that changes what other controls do shows what every control does now, generated
from the STEP control map's binding table itself (`personalities/step/bindings.cpp`, 08 §9):
`app/bindings_link.cpp` compiles the table (and the Force protocol its check needs) into kern-ui;
`app/shift_map.cpp layer_lines(modifier, mode)` picks every binding with that modifier whose modes
include the mode, plus "<NAME> = ..." notes of plain bindings ("page parameter; SHIFT = fine"),
names the controls as printed ("TRACK SELECT", "LAUNCH 4-5", "ASSIGN A / B") and tiers them. Each
line carries the index of its table row; `test_ui_shift` checks every line against its row (label,
control, area, tier) and every row of the layer in every mode against the lines, so nothing on the
overlay can be written by hand. Which layer shows follows the control map's lookup order
(`held_layer`: DELETE, COPY, SELECT, EDIT, KNOBS before SHIFT).

- **SHIFT: the map.** A float panel over the dimmed page (`overlay.dim`). Title: the SHIFT key cap
  lit white (held: the hand), the mode's name (the peeked mode counts), the tier legend. Below,
  one recessed tray per panel area as 08 §2 groups the panel (PAD MATRIX, LAUNCH COLUMN, TRACK ROWS,
  Q-LINKS, MODE BUTTONS, EDIT BUTTONS, TEMPO, TRANSPORT, NAVIGATION, CROSSFADER, OTHER BUTTONS),
  in that order, packed first-fit into rows. Positions inside an area are not claimed; only the
  pad, launch and track-row keys carry a small dot map of which of the group's controls they mean
  (pads 8 x 8 with row 0 at the top, launch column top to bottom, track rows left to right:
  `ipc/controls.hpp`). Each key: a key cap with the printed name, the function under it (up to
  four lines; a tray's keys are as tall as its own longest text).
- **Three tiers by brightness**, as on the pads: bound only in some modes, so special to this one
  (bright cap with a ring of light, white text); the control map's own (normal); global
  assignments of 08 §4 (dim). Amber is not used: it means queued. A "SHIFT = ..." note (the fine
  Q-Link turn, G10) carries a fine-scale mark (five close ticks) instead of the dot map.
- **DELETE, COPY, SELECT, EDIT, KNOBS: the layer, compact.** A smaller float panel dropped from the
  header, centred: the modifier's key cap (DELETE red, the others white), what the button itself
  does (its own plain binding's label: "Hold + target: clear"), the mode on the right, then up to
  five keys per row, this mode's first. The page stays readable behind (`overlay.dim_compact`).
- **The hand.** While an overlay is up, a key whose control SurfaceView reports held turns white:
  a touched or turning Q-Link, a held track select (bank-relative), launch button, step pad
  (STEP SEQ), pattern pad, ARP, a peeked mode button (`shift_map.cpp line_in_hand`). A press of
  any control (SurfaceView v13 `last_control`, a new `press_seq`) flashes the key whose range holds
  it and decays (`motion.pulse.hand`), so buttons with no held state (PLAY, UNDO, SAVE, the
  arrows) answer too: SHIFT + UNDO lights UNDO while the toast names what came back. The first
  view after attaching only adopts the count.
- **Panel look** (`look.panel`): a ruled panel on the ground (1 px `colour.rule` frame, no shadow),
  on the 8 px grid (`layout.overlay.panel.*`): the title row (the held key as a reversed cap in
  crop marks, DELETE a red cell; the mode at 30 px or the button's own label; the tiers on the
  right as sample caps), a rule, then per panel area its legend over a faint section rule and its
  keys. A key cap is a ruled cell 176 x 32 with the printed name (Barlow SemiBold 16) and the dot
  map in fine squares; the function under it (Barlow Medium 16). Tiers by ink: this mode's own on
  a printed field with an ink2 rule and ink text, the control map's ink2, global ink3 on a faint
  rule. The hand and a press: the cap reversed, crop marks round it.
- **An area wider than a row** (MODE BUTTONS has seven keys in STEP SEQ since SHIFT + MENU = NEXT):
  cut into trays of a row each, the second placed first fit on a row below the first, with the
  area's legend again. A wrapped tray left ARP alone on a row and pushed OTHER BUTTONS off the panel.
- **Denser when it would run over** (`ModOverlay::layout_keys`): the map is laid out at full size
  first; when its foot passes the main area it is laid out again with eight keys a row
  (`layout.overlay.panel.dense_key_w` 144, `dense_area_gap` 16), then also a smaller type
  (`type.size.overlay_dense` 14). CLIP's map with LV28's rows needs the first step (four rows,
  OTHER BUTTONS on the panel); the other maps fit at full size.
- Cost: landed caps are batched (one path for the edges, one per tier for the faces, one for the
  highlights, the rings and the dot maps; the trays one path), so the map is about 80 draw calls.
- **Pad columns** (`Binding::cols`, LV28): a pad binding limited to some columns of the matrix
  reads "COLUMNS 1-2" when it covers whole columns, "COL 7-8 ROW 1-7" when not, and its dot map
  lights exactly the pads the table covers (`ShiftLine.pads`, `binding_pads`). CLIP's SHIFT map:
  COLUMNS 1-2 "Switch pattern now", PADS 3-5 "Latch the kill", COL 7-8 ROW 1-7 "Latch the
  effect"; the pattern lines of every layer read COLUMNS 1-2. DELETE lists the table's MASTER
  "Reset perform at the launch line" (LV30), REC "Clear recorded moves" and Q-LINK TOUCH "Clear this
  knob's recorded moves" (LV34). `test_ui_shift` checks every pad line's dots against the table.
  Demo: the DELETE layer 10.75 s and 78.25 s (the MASTER key flashes at 78.3), SHIFT in CLIP 54.65 s.

## Pad map (UI22, `app/pad_map.*`, `app/pad_overlay.cpp`)

The owner, 2026-12-13: on pages where the pads are a menu, "can we have an overlay on the screen
that shows what the buttons will do?" The pad map is the 64 pads as an 8 x 8 ruled grid over the
main area, row 1 at the top as on the Force, each cell naming what that pad does now.

- **Built from the control map's sources.** `build_pad_map(model, mode, layer)` asks
  `step::lookup` (the table the surface thread runs) which action each pad runs, with the state the
  SurfaceView publishes (NOTE's drum layout, RESAMPLE's page `knob_page` 11, the held layer) in
  the control map's order. MENU's layout (pages, DEMO, RECOVER, NEW, the 48 list pads, SETTINGS'
  sections) comes from `personalities/step/menu_pads.hpp`, which `menu.cpp` and `settings_page.cpp`
  read too; MASTER's effects from `step_map.hpp perf_slot_of_pad`, CLIP's columns 3-8 from
  `clip_master_pad`. The file has only the words (`pad_act_word`); `test_ui_pad_map` fails when the
  table gains a pad action without one, and checks each cell's action against the table.
- **What a cell shows.** The name large (`type.size.padmap_name`): the page, the function, the
  project, pattern, set entry or effect; fine print under it (`type.size.padmap_sub`): the SHIFT
  layer ("SHIFT: LATCH"), else a detail ("SLOT 3", "NEXT", "OPEN"); the pad's number 1-64 in the
  corner (the docs count pads that way). State in the panel grammar: engaged reversed (the open
  page and project, the playing pattern, a killed band, the effect heard, a running loop), JAM REC
  and RESAMPLE in record red (a red cell while recording), waiting amber (a queued pattern or
  project, RECOVER on offer), the jog's cursor and a pad just pressed crop marks, items with their
  identity colour as a bar down the left edge, unavailable pads (RECOVER with nothing
  to recover, a missing set entry) in the faint ink. A whole binding that plays one surface (keys,
  XY, levels, STEP's steps) is one block with the table's label (`pad_blocks`).
- **A held layer.** With SHIFT, DELETE, COPY, SELECT or EDIT held the map stays and the fine print
  becomes the layer's word for each pad (DELETE in red); a pad the layer does nothing to dims
  (DELETE / COPY + a pad with no such binding, R3; COPY + a page pad on MENU). The held-modifier
  overlay stays away while the map is up. The foot line lists the other layers on these pads with
  their words ("SHIFT + PAD  LATCH, STOP, EVERY TRACK").
- **When.** By itself when the pads turn into a menu whose page does not show them: MASTER,
  RESAMPLE's page. Not MENU: its pages (PROJECTS, SET LIST, SETTINGS, FIND) are their own pages and
  lay the pads out themselves (a project a pad, a section a pad), so the map over them was a second
  page for one menu (the owner, 2026-12-14: "two pages for many menus"); on MENU the map is never up
  (a map pinned earlier does not carry over either: it showed MENU twice, once as the list, once as the pads) and
  the header's MODE cell lists the MENU pages instead (PROJECTS, SET LIST, SETTINGS, FIND: the pads that open them). It stays `motion.padmap.linger` (5 s) after that and after each pad
  press, so it is there while the hand works the menu and leaves when it stops. A tap on the
  header's MODE cell (which names what the pads do) pins it in any mode, CLIP and NAVIGATE
  included; MODE again or the CLOSE / UNPIN cell puts it away (a map that came by itself stays away
  until the pads change again). A TRACK or LAUNCH 1 / 2 / 4 / 5 button held for `motion.padmap.hold`
  (0.5 s) brings it up until the button is let go (the clip a track plays, a length, a scene's side;
  a held step, KNOBS and the modifiers do not: their pages and overlays are what the hand is working).
  Not on a G3 peek: holding a mode button is for working that mode's
  page, which the map would cover. The KERN wordmark alone (left of MODE) still opens PROJECTS.
- **Touch.** A cell is its pad: touch down presses it, lift releases (`Actions::pad_down / pad_up`),
  so the map is also a touch menu (tap SET LIST on the screen) and a held kill holds.
- Screens (real engine, `tools/padmap-gallery.sh`): `kern/screens/padmap/`.

## Data

- `data/link.cpp`: maps the engine's segment (platform `shm_attach`, retried every 0.5 s; dropped
  after 2 s without heartbeat so a restarted engine is found), copies the three views through their
  seqlocks each frame.
- The view counters `bar, beat, sixteenth` are read as a 4/4 display position (beat 0..3,
  sixteenth 0..3 within the beat); the playhead interpolates `bar*16 + beat*4 + sixteenth`.
- Appended to the contract for the UI (kViewVersion 2): `EngineView.detail_flags`, `scene_value`,
  `step_note`, `step_prob`, `lock_param`, `lock_value` (selected track); `SurfaceView.edit`. With
  `detail_flags = 0` the UI hides scene marks and lock lanes. The engine fills them (selected track).
- Read from the later appends (v3, v4): `SurfaceView.knob_page` (what the Q-Links address, also
  TAP and NOTE held), `held_steps` / `held_steps_track`, `step_window`, `mixer_page`;
  `EngineView.pan`, `send`, `pending_mute` / `pending_solo`, `count_in_left`, `tap_count`, `scene_used`.
- v5 (live pass 2): `EngineView.pattern_name`, `pattern_colour`; the switch point `cycle_len`,
  `switch_steps` (steps to the wrap, where a queued pattern lands) and `switch_frame`; the click
  `click_level`, `click_sound`; `SurfaceView.knob_page` 5 = click settings. The countdown is
  `cycle_len - cycle_pos`, the position from `switch_steps` (step) and the UI clock (fraction)
  (`data/model.hpp`, tested in `test_ui_live`); an older publisher falls back to the longest track
  and `bar_phase`.
- v6 (performance depth, engine agent): per step of the selected track `step_cond`, `step_micro`,
  `step_retrig`, `step_retrig_rate`, `step_retrig_ramp`, `step_length`, `step_flags`
  (`detail_flags` bit 2, kDetailTrig); per track `cond_mask`, `retrig_mask`, `micro_mask`,
  `arp_mask`; the selected track's ARP (`arp_mode` .. `arp_last_note`); the chain (`chain_on`,
  `chain_len`, `chain_pos`, `chain_next`, `chain`); SurfaceView `knob_page` 6 (TRIG bank with a
  step held: `kTrigPage[trig_page]`) and 7 (ARP held: `kArpPage`), `chain_edit`, `chain_scroll`;
  Mode::Navigate -> CHAIN. `knobs.hpp step_field / arp_field` format the fields for the strip, the
  knob card and the held-step panel. The step length table is copied from `core/params.cpp`
  (kern-ui does not link core).
- v7 (projects): the header and the start card read `project_name`, `project_dirty`,
  `project_saved_time`, `recovery`, `recovery_time`; the receipts treat a new name or
  `project_busy == 2` as a load (nothing was done by hand).
- The OLED mirror (`--oled`, `KERN_UI_OLED=1`, key F9) draws the eight SurfaceOut bitmaps 1:1 in the
  strip cells instead of the rings; off by default.
- The live review's rows (EngineView v27-v30, SurfaceView v27) are read straight from the views:
  `perf_reset_pending` (the waiting prompt and the chip), `note_layout` (the pill, NOTE Q8 LAYOUT),
  `tempo_glide` / `tempo_gliding` (the tempo page's Q8, the header), `swing_grid` / `track_swing`
  (the record page's Q7 / Q8), `motion_res`, `motion_lanes`, `rec_lanes`, `lanes_heard`,
  `lane_value` (the record page's Q6, the MOTION and REC marks). `ui/data/asks.hpp` (the demo-only
  stand-ins) is gone. LV26's `click_out`: the tempo page's Q7 CLICK OUT reads
  `EngineView.click_out` (v24; "BOTH → MAIN" when `click_out_main` says the device has no outputs
  3/4, as the OLED's MAIN chip) and a tap on the cell sends `Cmd::ClickOut`.

## Q-Link OLEDs (surface thread)

The eight 128x32 1-bit OLEDs are drawn by the control map, not by kern-ui
(`personalities/step/oled_pages.cpp`; the MENU list too). One card grammar on every page, so the eye
learns it once and reads a knob's job without the screen (ADR-0010):

| Rows | Part | Content |
|---|---|---|
| 0-11 | header | NAME in 6x13 bold with a 1 px gap between glyphs (they touch without it), left; TAG in 5x7, right: the bank (SOUND, FILTER/AMP, FX/SENDS, TRIG), the MIXER page, or the held object (STEP n, STEP n+ for several, SCENE A, TRACK n), or the settings page (NOTE, TAP TEMPO, CLICK, REC, ARP ON/OFF, MASTER, XYFX) |
| 0-11 | held / settings | the band inverts (white = the hand): a G1 target is held or a latched settings page owns the knobs |
| 13-21 | value | the value in 6x13 bold; a chip right of it: LOCK (inverted: a lock on the held step; outlined: a lock plays now), REC / ERASE (motion recording), MUTE / SOLO (MIXER), OPEN / OPEN* (MENU) |
| 23-24 | caret | the stored value, when the heard value differs (scene morph, lock) |
| 25-31 | saved (D4) | a hollow 4 x 7 box on the bar at the saved value where the value differs from it (EngineView v13: track params on the plain track page, MIXER rows of the selected track, MASTER, MASTER 2, the tempo); a SAVED chip on the value row for 1.5 s after a restore (`restore_seq`) |
| 25-31 | bar | continuous: a fill on a dotted rail, bipolar from a centre notch, the position as a 2 px full-height cap, scene A / B as 3x5 letters at their values; grey (dithered) fill = not heard (MUTE) or not set by the held scene; MIXER: the meter as the bottom row. Discrete: the choices as a list with the current inverted when every name fits its slot (REC MODE, QUANTIZE, COUNT-IN, SOUND, CLICK, SLIDE, ACCENT, RTRG RAMP, OCTAVE, ARP OCTAVES, LATCH), else pips (SCALE, ROOT, COND, LENGTH, RTRG RATE, ARP MODE, RATE) |
| frame | touched | G9: a 1 px frame round the display, the tag inverts |
| - | unused | an 8 px dash in the middle, nothing else |

Names and texts are the strip's (`ui/app/knobs.hpp`); MIXER level and pan text is the engine's
(`core/params.cpp` Fmt::Db, Fmt::Pan), so VOLUME / PAN read the same on the track banks and in MIXER.
Where screen and OLEDs still differ: the strip's MIXER level text (`level_text`, 40 log10(v / 0.8))
and pan text (+-100) disagree with the engine's gain 2 v^2 and pan +-50 that the OLEDs show; the
OLEDs show NOTE Q4 VELOCITY / Q5 PRESSURE, which the strip lacks (the strip's click page shows Q5
TEMPO and Q6 MIDI CLOCK as the OLEDs do since LV26). NOTE Q8 LAYOUT (KEYS / DRUMS), the tempo
page's Q8 TEMPO GLIDE (the OLED's GLIDE chip; the strip says GLIDING in amber) and the record page's
Q6 MOTION RES, Q7 SWING GRID, Q8 SWING read the same on both.
**The LIVE card** (UI12, `oled_pages.cpp live_card`): when the live state changes (an effect up or
gone, a glide's target, a kill, the looper's state or length, ENERGY, TRANSPOSE, the MIDI clock, JAM
REC), Q8's OLED shows a card for 2 s in the same grammar: what changed as the name (PERF FX, KILL,
LOOPER, ENERGY, TRANSPOSE, MIDI CLOCK, JAM REC), tag LIVE, its new state as the value with a chip
(the amount, GLIDE / ARMED outlined, REC, PLAY, GAPS), and every state away from rest on the foot
in the small font ("ECHO>GATE KILL LH ARM 1 E+24", 24 glyphs, cut past that; "ALL AT REST" when
neutral). It yields to Q8: not while Q8 is touched or within 2 s of a turn of it, and only on the
plain knob pages (a track bank with nothing held, MIXER, MASTER, PERFORM; never on settings pages or
MENU). ENERGY and TRANSPOSE turned on MASTER 2 (their own cards on Q7 / Q8) do not raise it. Several
fields changing in one publish: the first in the order FX, KILL, LOOPER, ENERGY, TRANSPOSE, CLOCK,
JAM names the card. Budget: one frame when it comes, one when it goes, one per change while it
shows; the glide's moving amount and the jam's clock do not raise it [A47]. Pictures:
`oled-live-*.png` (`KERN_OLED_SHOTS`).
**Song sections and kits** (KS3, `oled_pages.cpp section_card`, `kit_card`): a chain slot held in
NAVIGATE (SurfaceView v34 `held_slot`) turns the eight OLEDs into its section in Q-Link order
(REPEAT, SCN A, SCN B, MORPH, ENERGY, TEMPO, TRANSP, MUTES), the band inverted, tag SLOT nn; values in
the engine's words (x4, 2, 50%, +20, 128.0 BPM, 2 OFF): REPEAT as pips of 16, the scenes as the list
1-8, MORPH and TEMPO a bar, ENERGY and TRANSP bipolar, MUTES the muted tracks' numbers on the foot.
A field that keeps reads KEEP, AS LEFT on the foot, no bar. The playing slot's REPEAT carries "2 OF 4"
outlined (a state now). A pattern pad held in CLIP or NAVIGATE: Q1's OLED is KIT, tag BANK C,
"KIT 2" over pips of the 16 kits, HEARD outlined when it is the kit playing; the other knobs keep
theirs. A frame per change only (a turn); the budget is untouched. Pictures: `oled-section-held.png`,
`oled-section-plain.png`, `oled-kit-held.png`.
Host test and pictures: `tests/test_surface_oled_pages.cpp` (pixel checks of the grammar, every page
through the control map, no allocation); `KERN_OLED_SHOTS=DIR` writes `oled-<page>.png` (4x) and the
contact sheets `oled-sheet.png` (2x) and `oled-sheet-1x.png` (real size).
Not yet: track parameters that are discrete (WAVE, F.MODE, LFO DEST ...) still draw a bar, because
ParamView carries no step count; a held scene's value has no engine text (the OLED shows 0-100).

## Coverage (UI coverage audit, 2026-12-14)

Every control of the panel has a place on the screen; `tests/test_ui_coverage.cpp` keeps it so. A pad
binding of the control map shows in the pad map (`pad_map.cpp`): the plain press in its cell, a held
layer in the fine print, a hold (a track's select button, a scene button, LAUNCH 1 / 2, a step) in the
foot and in the cells while it is held. A Q-Link page of the control map (`KnobPage`) has a `KnobTarget`
in `routing.hpp`, a `knob_info` branch in `knobs.hpp` and a band line in `strip.cpp`, with the same
names and values as the OLEDs' page. The effect type picker, the machine browser and the visualizer own
the main area while they are up and are the test's named exceptions. The gap list is
[docs/reviews/2026-12-14-ui-coverage.md](../../docs/reviews/2026-12-14-ui-coverage.md).

### Status chips (UIC2-UIC7)

`status_chips.hpp` (pure, `test_ui_status_chips`) lists the states no page shows: EXPORT, LEARN, RAMP,
VARI, LOCK, RND, CUE, XF and, on MIXER, MUTES. `status_chips.cpp` draws them as ruled cells at the main
area's top right (amber: waits or runs; reversed: engaged; red: failed), no touch. The MIXER strips
carry A / B and CUE tags on the machine's line. A new engine state a hand changes and no page shows goes
in the list.

### QUANTIZE sheet (SQ17b)

The QUANT key sits under ROLL in the STEP page's first cell (the page strip is 56 px high so each key has
28 px of touch area). It opens `quant_sheet.cpp`: a ruled panel with GRID, STRENGTH, TIMING, VELOCITY and
the QUANTIZE and HUMANIZE cells, over the page; CLOSE, a tap outside or leaving STEP closes it.

## Performance

- Frame loop on vsync; the UI reads the seqlocks every frame and renders only while something moves
  or the views changed (frame counter, publish counter and sub-percent CPU jitter excluded). Idle:
  a 16 ms event wait and a 12 KB memcmp.
- Cost is draw calls, not geometry: NanoVG issues one or two GL draws per path. The lanes' static
  content (cells, names, badges) is cached in an FBO layer (`kit/layer.hpp`) and re-rendered per
  lane only when its content key changes; playhead, flashes, fades and meters draw on top.
- Measured with `kern-ui --demo --bench 300 --at 14` under llvmpipe at 1280x800: about 500 draws,
  UI thread 3.2 ms CPU per frame (NanoVG 0.2 ms, layers 0.15 ms, driver submit 2.7 ms); before the
  layer: about 1100 draws and 10 ms. After the live pass (bank overview, countdown ring, header
  card): 4.3 ms (driver submit 3.7 ms); the bank overview and the strip are the next layer candidates. Target device: Mali-T760 via panfrost [A37]; the driver's
  per-draw CPU cost is what to watch; next candidates for layers are the strip and the right column.
- Instrument panel vs Graphite & Light (round 3 foundation, `--bench 300 --at 14`, 3 alternating
  runs on a shared container): UI thread CPU 7.9-8.3 ms vs 8.1-8.6 ms, wall incl. GPU 20-21 ms vs
  26-28.5 ms, NanoVG path building 0.39-0.42 vs 0.50-0.55 ms: no box-gradient glow quads, so less
  overdraw; the rules and scale ticks batch into one path per mark group.
- SOUND (panel): the 32 cells and the four legend rows (about 250 draws) are cached in a layer,
  one region each, re-rendered when the region's key changes (its rect, ParamView, scene values,
  the hand's reversal, a receipt, the saved value; any theme change); the crop marks draw on top.
  `--bench 300 --page sound`: 2.8 ms at 25 s, 6.3 ms at 3.5 s, 7.3 ms at 43 s vs 9.4-9.8 ms for the
  Graphite & Light SOUND; uncached the panel cells cost 16 ms. MIXER (panel, uncached) 8.6 ms vs
  11.5 ms at 25 and 114 s.
- No per-frame allocation: views are copied into fixed structs, text formatting uses stack buffers.

## Tools

```sh
kern-ui --demo                                   # window, scripted 205 s loop (performance, cancels, panel pages' blocks, presets, PERFORM bank, browser, GRAIN / FM4 / WAVE, kits, MUTATE / GEN)
kern-ui --demo --page step|sound|mixer|perform   # pin one page in the demo
kern-ui --demo --screenshot out.png --at 14.6    # offscreen PNG (SDL offscreen + EGL, no X needed)
kern-ui --demo --frames DIR 30 --at 14           # 30 frames at 60 fps
kern-ui --demo --bench 300 --at 14               # CPU per frame
kern-ui --screenshot out.png --at 3 --play       # with a running kern-engine
kern-ui --script live.txt                        # drive the engine: panel events, commands, shots
                                                 # (cmd machine track=6 a=6: POLYWERK on track 7)
kern-ui --script t.txt --touch 367,245,2,3.6     # ... with a scripted finger (long press at 2.45 s)
kern-ui --script t.txt --touch 166,390,2,2.4,166,540   # ... a finger dragging from 2.0 to 2.4 s, then lifting
                                                 # (with EDIT on SOUND, the factory KICK: CUTOFF 18.0kHz -> 616Hz)
kern-ui --oled                                   # OLED mirror in the strip
kern/ui/tools/live-gallery.sh [OUT]              # real engine (null audio, factory) -> ui-live-*.png,
                                                 # ui-live-2x-*.png (live-gallery-2x.txt), ui-live-3x-*.png
                                                 # (live-gallery-3x*.txt), vsurface-live-clip.png
kern/ui/tools/setlist-gallery.sh [OUT]           # real engine: seven projects, a setlist.txt with a
                                                 # missing entry -> setlist-*.png (LV23)
kern/ui/tools/padmap-gallery.sh [OUT]            # real engine: the pad map on MENU's pages, MASTER (SHIFT,
                                                 # RESAMPLE), CLIP pinned by MODE -> padmap-*.png (UI22)
kern/ui/tools/fx-gallery.sh [OUT]                # real engine: SOUND's inserts, the type sheet, MIXER SEND C,
                                                 # MASTER's returns -> fx5-*.png (FX5, 25 §6)
kern-ui --demo --page chain                      # the song page in the demo
kern-ui --demo --page start --screenshot s.png --at 2      # power-on: stopped, the start card, PLAY at 3.2 s
kern-ui --demo --page recover --screenshot r.png --at 2    # ... after an unclean end (autosave on offer)
kern-ui --demo --page restart --screenshot r.png --at 2    # ... the engine restarted after a crash (D7)
kern-ui --demo --script click.txt                # the demo takes panel events too: "0.5 press shift",
                                                 # "0.6 tap tap", "0.75 release shift", "1.7 shot c.png":
                                                 # the tempo page (LV26 CLICK OUT); "tap note": note settings
```

The demo is one 205 s timeline (`data/demo.cpp script`): 64 s of performance, the cancels (64-70 s),
then one block per page: PERFORM's live set flow D1-D3 (70-90 s), the overlays' project flow, toasts
and SHIFT + UNDO (90-102 s), STEP (103-109 s), SOUND and MIXER's saved values D4 (109-117 s), the
preset sheet (117-126 s; the loop puts CHORDS back on its own machine), the PERFORM bank, the stored
scenes and MASTER (126-140 s; `pb_script` and friends, its own block: the demo's engine half for
the v16 fields lives in `PerfBankDemo`), the machine browser, the sample sheet and the MIDI
machine (140-160 s; `mb_script`, the "mbrowse" blocks: `MbDemo` plays the card's sample folders,
the zones and SAMPLER / MIDI presets), GRAIN, FM4 and WAVE POLY on SOUND (160-172 s; `m2_script`,
the "machines2" block: STAB changes machine and gets its own sound back at 171.9), then kits and song
sections (172-191 s, KS3: CHAIN; `ks_reset` puts bank C on kit 2 and sections on BREAK, BUILD, DROP
and OUTRO, each played once, so the timeline before 176 s is as it was; the demo shows a section's
state, it applies only REPEAT; the block's turns follow the chain's landings, every 8 bars, and its
end puts the sections and kits back), MUTATE and GEN (191-205 s; `vd_script`, the "vary" blocks:
`VaryDemo` keeps the candidate as the engine does, with the demo's own draws; the song holds its
pattern, OUTRO after the kits block, and the block puts every track's steps back at 204.9).
Held states do not overlap unless the
combination is the point; a modifier held past `motion.overlay.delay` shows its layer, the quick
presses (DELETE in CLIP, SHIFT while recording) show none, as on the panel. Bar lines every
1.935 s (124 BPM). `--at` moments (the gallery moments in bold):

| s | Mode / page | On screen |
|---|---|---|
| **3.5** | STEP SEQ / PERFORM | Q1 touched: knob card, the cell risen; mode pill STEP SEQ / STEPS + KEYS |
| 3.5 ... | | the header's project LIVE SET 12-12 with the amber dot from the first Q1 turn (2.4 s) |
| 6.2 | | HAT OP's mute waits for the line: amber M, count 1 on the quantize chip; the band: HAT OP MUTE · at bar 5 · press it again on the TRACK ROW to cancel |
| 6.9 | MIXER peek | MIXER held 6.3-7.1: the light slide, amber pill MIXER / ↩ STEP SEQ, HAT OP's pending M |
| 7.8 | | the mute lands on bar 5 (ring, line flash). NOW also plays a landing here, though the demo switches at bar 7 (as on main; open) |
| 8.75 / 9.05 / 9.4 | | COPY held 8.2-9.8: layer from 8.55, "pick a step"; BASS step 04 picked at 8.8 (glows, COPY STEP 04); pasted to step 13 at 9.3 (ghost, lands) |
| 10.15 | | BASS step 06 entered (pop) |
| 11.05 | | DELETE held 10.4-11.4: layer from 10.75, red pill; DELETE + step 06 at 10.95 (red, collapses) below the layer |
| 12.2 | | KNOBS held 11.6-12.3: layer from 11.95 |
| 12.8 | | HAT OP unmuted at 12.5 (ring); step 13 removed at 12.75 (collapses) |
| **14.6** | | step 09 held 13.0-16.5, Q2 touched: lock, STEP 09 prompt |
| 17.15 | | EDIT held 16.6-17.3: layer from 16.95 |
| 17.55 | | TRACK SELECT HAT CL 17.45-17.85: the hand frame slides |
| 19.7 | | SHIFT 18.0-20.5: the map from 18.35; Q2 touched 19.5-19.9, its key white |
| 21.3 | CLIP peek | CLIP held 20.8-21.6 (same page): amber pill CLIP / ↩ STEP SEQ |
| **25** | MIXER | Q3 touched: CLAP level |
| 27.45 | | TRACK SELECT CLAP 27.3-27.9: the frame on MIXER |
| 29.2 | NAVIGATE / CHAIN | NAVIGATE held 29.0-29.9 (append prompt); HAT CL muted at bar 16: toast |
| 30.4 | | "SAVED TO SLOT 2" stacked over the mute toast, the header's dot gone (unsaved again from 33.3); the chain advances at 31.0 |
| 32.2 / 32.5 | NOTE / STEP | NOTE REPEAT latched 32.1-33.6 (v21 `note_repeat`): REPEAT 1/16 hollow on MODE's legend line; BASS's key held 32.3-33.2: the tag reversed (rolling), 1/32 from 32.75 |
| 33.0 / 33.35 | NOTE / STEP | HAT CL unmuted at bar 18: toast; step 02 in (33.3) and out (33.8) |
| **35.5** | | step 04 held, Q1 touched: CUTOFF lock |
| 38.8 | | SHIFT + REC: the record page, Q1-Q8 (QUANTIZE, COUNT-IN, REC MODE, RECORD TO, LENGTH, MOTION RES 1/16, SWING GRID 1/16, SWING 70 % in BASS's colour); the band RECORD · turn Q1-Q8 |
| 43 | STEP SEQ / SOUND | REC from 39.4: REPLACE badge, Q6 motion recorded |
| 45.5 | | SHIFT (44.95-45.2) + Q2 touched 45.0-46.0: ERASE on Q2, the badge stays |
| 48.1 | CLIP / PERFORM | SOUND -> CLIP (47.7, 48.0): the page settles |
| 48.85 / 49.1 / 49.5 | | COPY held 48.4-49.8: layer from 48.75; A3 at 48.9; pasted to A7 at 49.4 (tile lands) |
| 50.2 | | quick DELETE + A7 (50.0-50.3): red flash, no layer |
| **52** | | scene B held 50.5-53.6, Q1 turns its CUTOFF |
| 54.9 | | KICK soloed at 54.0; SHIFT 54.3-55.4: the CLIP map, dense (LV28 from the table): COLUMNS 1-2 "switch pattern now", PADS 3-5 "latch the kill", COL 7-8 ROW 1-7 "latch the effect", each with its dot map, OTHER BUTTONS on the panel; the pill PATTERNS + KILLS + LOOP + FX and the PATTERNS legend "PAD COLUMNS 1-2 · 3-8 KILLS LOOP FX" from 48.0 |
| 55.9 / 56.2 | | KICK's solo off waits (55.6), lands on bar 30 (56.13) |
| 56.8 / 57.2 / 57.5 | MATRIX | CLIP -> MATRIX settle; COPY + TRACK SELECT HAT CL 57.0-57.8, pasted to PERC at 57.4 |
| **60.5** | XYFX | the XY field (58.0-63.0); PERC restored at 59.6 |
| 64.6 | CLIP | A2 GROOVE queued at 64.3 (A4 BUILD plays): NEXT, the tile, the band: A2 GROOVE · lands at bar 35 · tap it again to cancel |
| 65.35 | | tapped again at 65.2: GROOVE struck through and dropping, CANCELLED · BUILD PLAYS ON, the tile's amber collapses, toast A2 GROOVE CANCELLED · A4 BUILD PLAYS ON; NEXT returns to the song (A5) |
| 66.9 | STEP SEQ | KICK mute waits (66.5): amber M, the band: KICK MUTE · at bar 36 · press it again on the TRACK ROW to cancel |
| 67.45 | | pressed again at 67.3: the M's amber collapses, toast KICK MUTE CANCELLED (`--page mixer`: on the MIXER badge) |
| 71.5 | CLIP / PERFORM | D2: DELETE held 70.2-72.3, the playing pattern's pad at 70.5: the A4 tile framed red, "PRESS A4 AGAIN TO CLEAR" / "A4 BUILD IS PLAYING", the rule draining |
| 73.9 | STEP SEQ | D2: DELETE held 73.0-74.6, TRACK SELECT BASS at 73.3: the lane framed red, "PRESS AGAIN TO CLEAR" |
| 75.6 / 77.0 | | D3: scene B recalled at 75.0, the morph snaps to 100 %, the fader stays at 15 % (hollow amber cap, "MOVE FADER TO 100 % TO TAKE OVER"); it travels 76.0-78.0 and picks up; 78.4-79.6 it takes the morph back to A |
| **78.35** / **79.0** / 79.7 | | LV30: DELETE held 77.9-78.6 (the layer from 78.25 with MASTER "Reset perform at the line"), MASTER pressed at 78.3 (its key flashes; `perf_reset_pending`): the launch chip counts 1; DELETE let go: the band RESET PERFORM · "at bar 42 · DELETE + MASTER again cancels" in amber; it lands on bar 42 (79.36) with the engine's one toast PERFORM RESET (`perf_reset_seq` +1). The layer also lists REC and Q-LINK TOUCH "clear recorded moves" (LV34) |
| 80.2 / 81.5 | | D1: project BROKEN BEAT loaded at 80.0 for bar 44 (READING until 80.4), then waiting: NEXT PROJECT · AT BAR 44, 126.0 BPM, the countdown |
| 82.4 | | LV29: TEMPO GLIDE 1 BAR: the tempo glides 124 -> 126 over bar 43 (81.27-83.2; the demo's clock stays at 124, display only): the header's TEMPO in amber with GLIDE → 126.0, no pop; the tempo page latched 81.8-82.9: Q5 TEMPO in amber, Q8 TEMPO GLIDE GLIDING in amber. Back to 124 over bar 46 (87.07-89.0) and again for the second trip (90.97-92.90, 96.0-96.77) |
| 84.5 | | landed on bar 44 (83.2): the header's project, "UNDO → BACK TO LIVE SET 12-12" under NOW |
| 87.0 | | UNDO at 85.5: BACK TO · AT BAR 47, LIVE SET 12-12, UNDO AGAIN CANCELS; lands at 89.0 |
| 91.5 | STEP SEQ | D1: BROKEN BEAT queued at 90.3 (read by 90.7): the header's name says → BROKEN BEAT · 49 in amber |
| 94.5 | | landed at 92.90 (bar 49): the header says BROKEN BEAT; the band: UNDO · → back to LIVE SET 12-12 |
| 96.4 | | UNDO at 96.0: toast UNDO │ LIVE SET 12-12 BACK AT BAR 51; → LIVE SET 12-12 · 51 in the header; the band: amber LIVE SET 12-12 · back at bar 51 · UNDO again cancels; lands at 96.77 |
| 98.8 | | UNDO of an edit at 98.5: toast UNDO │ T7 CUTOFF 420HZ |
| 101.08 | | SHIFT 100.0-102.0 (the map from 100.35); SHIFT + UNDO (redo) at 101.0: the UNDO key flashes (press_seq), toast REDO │ T7 CUTOFF 420HZ |
| 104.3 | NOTE / STEP | step 12 held 103.3-105.4 on the TRIG bank, Q4 (MICRO) touched 103.8-104.8: the band grown over the lanes, MICRO reversed |
| 105.9 | | DELETE held 105.6-106.7, BASS armed (`del_armed` 2) from 105.75: the grid framed vermilion, the ID numeral on vermilion, the band: DELETE BASS |
| 108.2 | | HAT CL selected 107.2-108.4: 16 steps, no locks, nothing held: the steps take the lanes' room; LV31: the drum layout on (`SurfaceView.note_layout` 1), the pill NOTE / TRACKS × VELOCITY |
| 110 | STEP SEQ (`--page sound`: SOUND) | FILTER / AMP on the knobs (109.0); Q7 SUSTAIN touched 109.2-110.6 and turned 109.3-110.5: its cell reversed, the hollow saved box where it was |
| 110.4 | | SUSTAIN turned to 69, the saved box at 60 on SOUND's vertical scale and on the strip |
| 111.5 | | SHIFT 111.0-111.3 + Q7 touched 111.1: SUSTAIN restored, SAVED on the SOUND cell and in the strip cell (decays by 112.6) |
| 114 | MIXER | REVERB (master Q7) and WIDTH up, WARMTH 62 %, BASS level +2.0 dB (113.5): saved boxes on all four |
| 115.3 | | REVERB restored at 115.0: SAVED on its cell, the box at the value |
| 116.3 | | BASS level restored at 116.0: SAVED at the fader |
| 117.2 | SOUND | CHORDS (T8) turned to POLYWERK at 117.0, WARM PAD loaded quietly; the card is read until 117.9: SOUND's PRESET row (WARM PAD, BROWSE) has no count yet |
| **117.75** | | LOAD + PresetBrowse at 117.4: the preset sheet over the page, READING THE CARD, skeleton rows, SAVE / RENAME / DELETE greyed "READING THE CARD", CANCEL "BACK TO WARM PAD" |
| 118.6 / 119.0 / **119.35** | | the jog (PresetStep +1, step 1) at 118.4, 118.8, 119.2 while CHORDS plays (LV27, `preset_quiet`): the cursor walks WIDE CHORUS PAD, GLASS PAD, DARK PAD in an amber frame with PUSH LOADS, WARM PAD stays reversed, KEEP says PUSH LOADS DARK PAD, the plate TURN MOVES · PUSH LOADS in amber; the engine's toasts "(push loads)" |
| 119.6 | | JOG PUSH (PresetBrowse a=2) at 119.45: DARK PAD loads, its row wipes in reversed, the counter 58 / 209 |
| **121.05** | | Q1 CUTOFF turned 119.7-120.9 while browsing: DARK PAD MODIFIED in the title and on its row, SAVE "AS DARK PAD 2", RENAME / DELETE greyed "FACTORY PRESETS STAY" |
| 122.0 | | GLASS PAD 2 (a user preset, 208 / 209) tapped-loaded at 121.2: the list scrolls to the user block (USER in SOURCE, a rule where it starts); RENAME and DELETE live |
| 123.0 (`--touch 1160,492,122.6,122.7`) | | DELETE tapped once: the DELETE cell and GLASS PAD 2's row framed vermilion, "TAP AGAIN TO DELETE", the rule draining (3 s, `kDelArmS`) |
| 123.4 (`--touch 1160,348,122.9,123.0`) | | SAVE tapped: the name entry, "GLASS PAD 3" (the engine's next free name) in the field, 11/17, CANCEL / SAVE and the key grid |
| 125.0 | | JOG PUSH + PresetBrowse a=0 (KEEP) at 124.4: the sheet gone; SOUND's PRESET row 208 / 209 GLASS PAD 2 with BROWSE |
| 127.0 | STEP SEQ / PERFORM | the PERFORM bank on the knobs (126.0, `knob_page` 9): eight macro cells (pips for the targets, the first target and +N, the position on an engraved scale); ECHO RISER latched (126.3); Q3 MACRO 3 turned 126.8-128.0: its cell reversed, crop marks, the band PERFORM · MACRO 3: HAT CL VOLUME · HAT OP VOLUME · MASTER FILTER; LV34 (126-140 s): MACRO 1 and MACRO 6 have recorded moves (MOTION right on the value line), MACRO 6's plays (ink, its heard position on the scale) |
| 129.2 | | SHIFT + KNOBS at 128.4 (Q4 touched just before: `perform_macro` 3): MACRO 4 learns, the knobs go back to FILTER / AMP; the band's reversed tab MACRO 4 LEARNS, BASS CUTOFF · 1/4 · THEN SHIFT + KNOBS, CUTOFF's strip cell tagged M4; CUTOFF turned 128.8-129.6 (the first target at 128.9), RESO 129.9-130.6 (2/4: BASS CUTOFF · BASS RESO · 2/4) |
| **132.6** | | KNOBS + Q8 at 130.8: the PERFORM bank back, MACRO 4 reversed, BASS CUTOFF +1, 2 / 4; scene B held 131.5-131.9, pad 5 at 131.7 (ScenePick B = 5, at the line): slot 5 framed amber, a hollow amber B tag, AT THE LINE; slot 2 LEAVES AT THE LINE |
| 134.0 | | the pick landed at 133.52 (B = 5, B's numeral 5); SHIFT + KNOBS at 133.8 ends the learn: toast MACRO 4 · 2 TARGETS, the cell BASS CUTOFF +1 |
| 135.2 | MASTER (`--page mixer`: MIXER, the MASTER view) | MASTER at 134.2, MASTER 2 on the knobs (134.4); LOW killed (latched 134.6: hatched, KILLED reversed), HIGH held from 135.0; LOOP 1 BAR at 134.8: ARMED in amber, the 1 BAR key framed amber, RECORDS FROM THE BAR LINE; LV34: MASTER FX FILTER (heard: MOTION in ink, the lock mark, the heard value over the knob's hollow base) and REVERB (MOTION) |
| 136.5 | | recording from 135.45: the vermilion lamp, 1 BAR OF THE MIX · BAR 1 OF 1, the take so far in vermilion on the position field (v21 `looper_pos`) |
| **138.9** | | playing from 137.39: the ink lamp, PLAYING 1 BAR · BAR 1 OF 1, the position run; ENERGY +24 (Q7 136.4-137.3), TRANSPOSE -2 ST (137.4, 137.6), FX GLIDE 1 BAR (138.0); GATE pressed at 138.2: ECHO RISER → GATE · RIDES IN OVER 1 BAR in amber over the glide's progress rule (v21 `perf_glide_pos`, about a third at 138.9), GATE's cell framed amber, the target as an amber tick on the amount scale; HIGH let go at 139.7. LV34: a REC pass 138.4-139.6 (the header's lamp, OVERDUB): Q1 WARMTH turned 138.5-139.4 writes its lane (the strip's and MASTER 2's WARMTH cell framed vermilion with REC), PERFORMANCE FX's head says REC (GATE riding in) |
| **141.2** | STEP SEQ / SOUND | CHORDS (POLYWERK) selected at 140.0, the machine button at 140.5: the browser, the POLY tab (square = the track's category), VA POLY and POLYWERK (reversed), the presets as before |
| 141.8 (`--touch 70,150,141.4,141.5`) | | the ALL tab: the ten machines by category, the column scrolled to POLYWERK |
| 142.3 | | SAMPLER tapped at 142.0 (SetMachine, then PresetBrowse a=1): the SAMPLE tab, the SAMPLES level (the machine's own view), the card read from 142.1 ("READING THE CARD"), CANCEL "UNDO BRINGS BACK POLYWERK" |
| **145.5** | | DRUMS opened at 143.6, the folder 808 KIT assigned to the track at 144.6 (ASSIGN TO TRACK, a=-1): toast 808 KIT · 8 ZONES, ZONES 8 / 16 |
| **146.8** | | 808 KIT opened at 146.0: its files, each with the zone it plays (ink square, ZONE n) and a hollow play mark in its key column, HEARD ON CUE 3/4 over the list, the zones column with key ranges and roots |
| 147.0 | | 808 HAT OP auditioned at 146.9 (SampleAudition a=1): its row bold, the storage steps in its key column (LOADING) |
| **147.5** | | the audition sounding from 147.15: the play mark filled in ink, HEARD ON CUE 3/4 in ink |
| 147.6 (`--touch 400,372,146.9,147.0 --touch 880,415,147.15,147.25`) | | a file picked (crop marks; ASSIGN TO TRACK names it) and heard (it replaces HAT OP), zone 3 the target: TO ZONE 3 "KEEPS ITS KEYS AND VELOCITIES" |
| 147.8 (`--touch 400,484,147.3,147.4`) | | a second tap on HAT OP (sounding): a=0, its mark hollow again, the pick stays |
| 147.6 (`--touch 1150,490,147.3,147.4`) | | CLEAR ZONES armed: vermilion frame, "TAP AGAIN: SILENT · UNDO TAKES IT BACK" |
| 149 | | KEEP at 148.0 (the sheet's close stops the audition): SOUND with SAMPLER's right column, the 808 zone map, ONE / PLAY ONE SHOT, the amp envelope |
| **151** | | PAD (T15), the project's SAMPLER in MULTI: RHODES multisampled with a soft velocity layer, C5 MISSING (hatched, "1 MISSING") |
| **153** | | ARP (T14) a MIDI track (152.0): MIDI OUT (channel 3, DIN+USB, program 12 SENT, bend), CC lanes A CC 74 / B CC 71, C / D OFF |
| 155 | | the browser on ARP (154.0): SYNTH tab, MIDI, its presets SETUP / LANES; KEEP at 156.0, back to STEP at 159.5 |
| 161 | STEP SEQ / SOUND | machines2 (160-172 s): STAB (T13) a GRAIN track on SHIMMER (160.0): zone 1's file, POSITION, SPRAY's range, SCAN, the grains in SMOOTH windows; the place near the end with a wide SPRAY wrapping round, PERC (162.0) |
| 165 | | FM4 E-PIANO (164.0): the algorithm diagram (4>3, 2>1), the index envelope; BELL with some FEEDBACK at 166.0; the browser on STAB 167.0-167.9 (FM4 in SYNTH beside WAVE MONO) |
| 169 | | WAVE POLY GLASS PAD (168.0): HARMONICS ping-ponging over two bars, CHORD MAJ7; WARP up, SCAN END in, the scan a sine at 170.0; back to STEP and STAB its own sound at 171.9 |
| **177.6** | NAVIGATE / CHAIN | KS3 (172-191 s; NAVIGATE from 172.0): slot 05 (BUILD, the next; BREAK landed on bar 89 at 170.3) held 176.5-179.1: crop marks in its block, the band SLOT 05, the strip its section (REPEAT ×3 turned at 176.95 / 177.35, Q1 touched: the knob card), KEEP cells in ink3 |
| 181.3 | | C3 OUTRO's pad held 180.4-182.6 (the pads on C/D): the band "turn Q1: kit of its bank", context BANK C · KIT 3 after Q1 at 181.0 (toast "Bank C: kit 3 (new, a copy of kit 2)"); back to kit 2 at 182.0 |
| 184.6 (`--touch 880,230,183.5,184.3`) | | long press OUTRO's block: the menu with "Section: the state now", "Section: plain slot"; then `--touch 810,411,184.8,184.9` at 185.8: the pattern sheet, C PLAYS KIT 2, the kit row |
| **187.5** | | BUILD playing 1 of 3 (landed on bar 97, 185.8): PLAY 1 OF 3, SECTION 05 · PLAY 1 OF 3 · M 50% · E+16; slot 08 tapped at 187.0: JUMP C3 OUTRO, the KIT cell and the header "KIT 1 →2" in amber |
| 190.5 | | OUTRO landed (bar 99, 189.7): KIT 2 heard; NEXT INTRO brings kit 1 again (amber "2 →1"); the sections and kits as at start from 190.9 |
| **192.3** | MASTER (MIXER, the MASTER view) | 20: MUTATE on BASS held (191.4-193.0): the MUTATE cell framed amber with crop marks, the strip Q1 AMOUNT 45 % (turned 191.95-192.25), Q2 EVOLVE, Q3 T7 BASS, Q8 PUSH: KEEP in amber; the band MUTATE · turn Q1: amount · Q2: evolve |
| **193.5** | | let go: the band's amber MUTATE BASS · JOG PUSH keeps · UNDO reverts · evolves at bar 101 |
| 195.65 | | JOG PUSH at 195.6: KEEP, toast MUTATE KEPT · UNDO TAKES IT BACK |
| 197.3 | CLIP / PERFORM | SHIFT held 196.6-197.5: the CLIP map with PAD 19 / PAD 20 (MUTATE / GEN every track heard) |
| **197.9** | | GEN ALL at 197.0: eight rows framed amber, GEN · NOT KEPT (DRAW 2 after the EVOLVE line at bar 103, 197.4), the band GEN ALL · 8; the song panel shows its next (INTRO) as NOW for a moment at that line (197.4-197.8), as the block holds the song |
| 199.7 | | UNDO at 199.6: REVERT, the steps back as receipts, toast GEN REVERTED |
| **202.0** | NOTE / STEP | MUTATE on BASS at 200.4: the grid framed amber, the plate (MUTATE BASS, AMOUNT 45 %, EVOLVES AT BAR 107, KEEP, REVERT) |
| 203.3 | | KEEP tapped at 203.2: the grid rings in ink, the plate gone |

Power-on variants (`--page start`, `--page recover`, `--page restart`): the transport stopped at 1.1, the script held
until PLAY at 3.2 s. 2.0: the start card (READY, LIVE SET 12-12, saved today / 12 DEC 13:40, 124.0
BPM, 16 TRACKS, SONG 8 SLOTS, Q 1 BAR; PLAY starts A1 INTRO at 1.1; CLIP / MENU) and the band's
PLAY prompt; `recover` adds RECOVERY ON OFFER and LAST SESSION ENDED UNSAVED · AUTOSAVE 13:52 · MENU,
THEN RECOVER; `restart` (D7) is the restart card instead: ENGINE RESTARTED · AUTOSAVE REOPENED ·
PLAY RESUMES, "resumes A1 INTRO at 1.1", SAVE keeps the recovered edits. 3.32: PLAY pressed, the
card fading.

Script lines (`data/script.hpp`): `T tap play`, `T press pad4 100`, `T release pad4`,
`T press screenstep 4` / `T release screenstep 4`, `T position crossfader 45`,
`T touch q1`, `T turn q1 -3`, `T cmd queue a=1`, `T cmd #47 track=2 f=0.5`, `T shot FILE.png`;
v6: `cmd stepfield track=4 step=3 param=5 a=7` (StepField 5 = condition), `cmd arp track=5 a=1`,
`cmd noteon track=5 a=60 b=100`, `cmd chainappend a=0`, `cmd chainon a=1`, `cmd chainjump a=5 b=0`.

## Built state

Instrument-panel foundation (round 3, branch panel-base): the look is the default theme, header,
knob card and Q-Link strip in the panel layout, kit primitives (`kit/gfx.hpp` "The instrument
panel"), Graphite & Light helpers flat under `look.panel`; pages restyle on top of it.
Overlays in the panel grammar (round 3b, branch pg-overlays): the SHIFT map and the DELETE / COPY
/ SELECT / EDIT / KNOBS layers, the start card and the D7 restart card, toasts as receipt lines,
the context menu, the pattern sheet with its ruled key grid, the splash and WAITING FOR ENGINE
(each `draw_panel` / `*_panel`, Graphite & Light unchanged and pixel-identical); a pressed key
flashes on the overlays (`last_control`, `press_seq`); D1 in the header (the queued project in
amber) and the band (UNDO → back to ...). Frame cost unchanged (SHIFT map 10.6 ms against 11.0 ms
before, llvmpipe).
Pages PERFORM, STEP, SOUND, MIXER, CHAIN with slides (five header tabs); the pattern sheet; header with knob card, REC and tempo feedback;
Q-Link strip with bank tabs, flip-in, inverted lock band, OLED mirror; held-modifier overlays (SHIFT map, DELETE / COPY / SELECT / EDIT / KNOBS layers); toasts;
context menus; demo source; offscreen screenshots, frames, bench and scripts. Verified against the
real kern-engine (null audio, factory project, `live-gallery.sh`): PLAY through ui_controls, knob
card, queued pattern countdown and landing, a step held through its pad with two locks, a long
press on another lane (TRACK SELECT + pad, lock on Q1), MIXER level / pan / send pages via KNOBS,
REC with a mute and tempo nudges, a second bank added and shown, EDIT focus on SOUND, OLED mirror.
Live pass 2 (`ui-live-2x-*`): GROOVE -> BREAK by name with the countdown from the engine's switch
point, lock lanes on STEP from steps held on the screen in NOTE mode (ScreenStep, through the
control map), scene A/B marks on the rings, the click page (SHIFT + METRONOME), CLIP with a queued
pattern; `vsurface-live-clip.png`: the CLIP pads in the pattern colours.
Performance depth (`ui-live-3x-*`, real engine): BASS with 1ST / 1:2 / FILL conditions, a 60 %
step, micro-timing +9 and -6, retrigs 3 x 1/16T and 4 x 1/32 ramp up; step 11 held on the screen
with KNOBS on TRIG (the panel and the strip on kTrigPage, Q5 turning the condition); ARP on CHORDS
with three keys and its page while ARP is held; PERFORM with the ARP bar and NEXT from the song
(SONG 04/06); CHAIN before, during (land, slide) and after an advance, a jump pulsing; the SHIFT
overlay in NAVIGATE and STEP SEQ, generated (it shows the new NAVIGATE / ARP / chain bindings
without a line of UI code); the pattern sheet naming A5 "FILL1" with a colour, then the tile.
Host tests: `test_ui_routing` (pages, knob targets, step pads), `test_ui_live` (countdown,
script parser), `test_ui_depth` (SHIFT overlay = table, TRIG / ARP knob fields, NAVIGATE page),
`test_ui_shift` (every held-modifier overlay line = its table row, the layer order, areas, the hand),
`test_ui_link`, `test_ui_playhead`, `test_ui_anim`, `test_ui_xform`, `test_ui_hints` (mode pill,
next-action table against the control map, launch-line count),
`test_ui_feedback` (receipts).

Action receipts (2026-12-12, `app/feedback_fx`, `test_ui_feedback`): receipts at the target on
PERFORM (lanes, pattern bank), STEP and CHAIN (tiles), mute / solo landings on PERFORM and MIXER,
the hand frame on PERFORM and MIXER, toasts as stacked receipts, the mode-change settle and the
light peek slide. Demo moments: the timeline under Tools; `--frames DIR 30 --at 9.25` shows a
paste moving.

STEP in the instrument panel (round 3, branch pg-step): title row, ruled grid, lock lanes on the
grid's columns, the band (plate / held fields / TRIG grown) as described under Pages; graphite-light.theme
pixel-identical at the protected moments. Frame cost `--page step --bench 200`, llvmpipe, three runs: 10.8-12.1 ms
at 14.6 s and 35.5 s against 13.4-14.6 ms for main's flat-degraded STEP (marks batched one path
per fill), 9.0-9.6 ms tall (108.2 s).

Graphite & Light (2026-12-12): PERFORM (lanes as slabs, 2 x 4 pattern bank with A/B tabs, glass
scene tiles), STEP (two rows of 16 large cells on one slab, lock lanes as automation lanes, held
step as a float card; full-width TRIG tiles only on the TRIG bank), MIXER (console dB scale; the
fader drag follows that scale), CHAIN, PROJECTS, header, strip, overlays, and the recording UI
with the record settings page (SHIFT + REC: Q1 QUANTIZE, Q2 COUNT-IN, Q3 REC MODE, and since
EngineView v10 Q4 RECORD TO and Q5 LENGTH, data only, drawn as the other record knobs). The old look
is `classic.theme`. Screens: `/mnt/project-files/kern/screens/look-impl/impl-*.png`.
PROJECTS cannot be shown by the demo (no project list, `--page` does not know it): screenshots and
bench need the real engine (`KERN_AUDIO=null kern-engine --data DIR`).

CHAIN and PROJECTS in the instrument panel (round 3b, branch pg-chainproj; graphite-light.theme draws
them as before). CHAIN: the song as a ruled timeline (title row SONG / CHAIN reversed while on /
SLOT / the append prompt / NEXT, JUMP or QUEUED / IN; a ruler with slot numbers in fine print;
blocks two modules wide on the Q-Link columns with label, ID mark, name at 40, NOW reversed with
its bars on an engraved scale and "BAR n OF m", NEXT / JUMP in amber frames, played ones ink4; a
repeat sign (chain on, the start again at 40 %) or a final bar line and END; the NAVIGATE pads'
window as crop marks with "PADS · SLOTS a-b"); a bank of 16 of the project's 128 patterns as a ruled 8 x 2
table on the same columns, the eight banks as tabs in its legend row, with the slots that use each ("x3 02 03 07"). A pattern queued that is the song's
next slot anyway is not a change of course (the demo queues every chain step); one queued from
outside the song is what NEXT shows (kern-engine then publishes no chain_next). The title row's
rules, the project table and, between advances, the timeline are one layer.
PROJECTS: title row (the card's count, the storage at work with four stepping squares, OPEN and
the project with SAVED or the amber dot); the list as a ruled table (ID mark, NAME, SAVED, BPM,
TRACKS, PATTERNS as 12 px blocks), the selection a field with crop marks sliding between rows,
OPEN a reversed tag; the detail: name at 40, BPM / TRACKS / PATTERNS / SAVED cells, the patterns as
a ruled 8 x 2 strip, a status cell, the actions as ruled cells (LOAD with the project's ID mark and
"AT THE NEXT LINE · 1 BAR" while playing, DELETE red with its hold filling it red and a red rule
growing under the row); the recovery banner and the name sheet (ruled field, suggestions, keyboard)
in the same grammar. D1: a load waiting for the line (`proj_queued` 1 reading / 2 waiting / 3
fading) shows on the waiting project's row and in the status cell ("LOADS AT BAR n", the bar from
`proj_queued_bar` + 1); LOAD on that project or on the open one reads CANCEL LOAD and sends
`Cmd::ProjectCancel`; the hint names the panel's cancel as bound (menu.cpp: MENU, then PUSH, the jog
starting on the open project; "PUSH CANCELS" while MENU is latched and the jog is on the waiting or
the open project). After a switch `proj_undo_back` puts "UNDO BRINGS IT BACK" on the previous
project's row and "UNDO BRINGS BACK <name>" in the open one's status; UNDO's swap back waiting for
its line (`proj_queued_back`) reads "COMES BACK AT BAR n · UNDO AGAIN CANCELS" (engine.cpp: UNDO
cancels it from state 2). A tap on a row in MENU now keeps the selection until the jog moves (it
snapped back to the jog's cursor on the next frame). `tools/projects-gallery.sh` uses the panel's
coordinates and adds the D1 shots (`ui-live-4x-projects-6..9`). Frame cost (`--bench 300`,
llvmpipe, a shared container): CHAIN 3.0-3.6 ms CPU per frame against 4.9-5.4 ms on main (wall
9-12 ms against 14-16 ms); PROJECTS with the list 2.5 ms against 4.0 ms.
Q-Link OLEDs (2026-12-12): one card grammar for every page (see "Q-Link OLEDs"), drawn in
`personalities/step/oled_pages.cpp`; 22 page states in `tests/test_surface_oled_pages.cpp`.

Clarity pass (2026-12-12): the two-line mode pill, the next-action prompt in the strip band and the
launch-line count (section "Mode and next action"); host test `test_ui_hints`. Demo moments: the timeline under
Tools. The header tabs moved right
(`layout.tab_x` 268, `tab_w` 86; the knob card with them) to give the mode pill room.

Live set flow (2026-12-12, `docs/concept/11-live-set-flow.md` §4 items 5, 6 (UI part), 10): the
open project's name and unsaved dot in the header; the start card after power-on; the stopped and
waiting prompts in the band; cancel receipts (Rx::PatternCancel, MuteCancel, SoloCancel) at NOW /
NEXT, the pattern tiles (PERFORM, CHAIN) and the M / S badges (PERFORM, MIXER), always with a toast.
Host tests in `test_ui_feedback` (cancel detection, words, always a toast) and `test_ui_hints`
(stopped and waiting rows against the control map, the start card). Not done here, owner decisions
D1-D8 (11 §5): the queued project load, DELETE's confirm, crossfader pickup, SHIFT + touch = saved,
tempo undo, STOP ALL's cancel, autosave reopen, the boot chooser.

Touch (2026-12-12, `app/touch`, `test_ui_touch`): drag-to-change on every value the screen shows
(strip, SOUND, MIXER including the master rings, the held step's card), double tap = reset, the
band's bank tabs and the REC tile take taps, finger-sized hit areas (audit and floors under
"Touch sizes"), the machine as a button. Verified against kern-engine (null audio, factory):
CUTOFF dragged on SOUND 18.0kHz -> 1.45kHz (mid-drag, ringed) -> 616Hz, a double tap back to
18.0kHz; FILTER / AMP tapped in the band, Q3 RESO dragged 16 % -> 43 % with the knob card; in
MASTER, REV SIZE dragged to 3.8 s with the knob card; a step held as ScreenStep in NOTE, its COND
dragged NONE -> !FILL -> PRE; the machine tiles opened by a tap.

PERFORM in the instrument panel (round 3, branch pg-perform): the page per
`spikes/ui-look-2/panel/perform.html` (Pages table), every round 2/3 feature kept: receipts at the
target drawn square (`pn::rx_*` in perform.cpp: pop, collapse, ghost, red clear, the landing line),
the selected lane's hand as crop marks (`LaneHand`), cancel
strike-through on NEXT, pending amber frames, the REC lane outline and the written-step marks.
The screen side of the live set flow's D1 (queued project, UNDO back), D2 (DELETE armed) and D3
(crossfader pickup) from EngineView / SurfaceView v12-v13, panel look only (Graphite & Light shows
none of them); their words and clocks in `app/perform_logic.hpp`, host test `test_ui_perform`.
Layout tokens `layout.perform.panel.*`. Verified against kern-engine (null audio, factory): three
banks (the pad bank strip takes the ARP row's room), REC with the lane outlined, probability
hatch. Frame cost (`--bench 300 --at 14 --page perform`): UI thread 5.5-5.8 ms CPU vs 8.4-9.1 ms
before (wall 15-20 ms vs 27-28 ms): ruler, scale ticks and the ARP keys batch into one path each.

SOUND and MIXER in the panel, saved values (D4, 2026-12-12, branch pg-soundmix): SOUND's banks as
ruled sections with vertical scales on the knobs' bank, the machine button and the picker table;
MIXER as console columns and the MASTER BUS column; the D4 saved box on every scale where the value
differs and the SAVED receipt after a restore, on SOUND, MIXER, the strip and the OLEDs
(`test_surface_oled_pages`: the box and the chip). Demo 109-117 s. Screens: `~/shots/pg-soundmix-*`.

Integration (2026-12-12, branch panel-int on tl2 29d2cd1): panel-base and the five page branches
(pg-perform, pg-step, pg-soundmix, pg-chainproj, pg-overlays) merged; the demo's page blocks
re-timed one after another (PERFORM 70-90, overlays 90-102, STEP 103-109, SOUND / MIXER 109-117 s;
loop 117 s), the two D1 scripts on one state (the project lands on its bar in `tick()`). Shared
fixes: `Gfx::hatch` on an 8 x 8 tile (GLES2 repeats no 5 x 5 texture; PERFORM and STEP keep their
5 px vector hatches); the receipts square and fading in the panel (above); `launch_pending` counts
a queued project load, so LAUNCH frames amber with the count (D1); no band prompt and no track dot
while WAITING FOR ENGINE (the views are empty). POLYWERK's PRESET (`app/presets`): ParamView.text
holds 11 characters, the preset names up to 16, so SOUND, the strip and the knob card read the
whole name from `core/polywerk_presets.inc` by the knob's index (when the engine's text agrees) and
set it as words: two lines on the knobs' bank and in the strip, one line in a short row and the
card, shrunk to fit, an ellipsis last. Graphite & Light pixel-identical to tl2 at 3.5, 14.6, 25,
35.5, 52, 60.5 s (default, perform, step, sound, mixer, chain: 36 shots). Frame cost (`--bench 300`,
llvmpipe): 6.4 ms CPU at 14 s and 6.1 ms at 25 s against tl2's 8.8 / 9.7 ms (wall 15.7 / 13.3 ms
against 29.7 / 27.8 ms).

Preset sheet (2026-12-12, branch preset-sheet; `docs/concept/13-presets.md` §5-6, EngineView v18
preset fields): `app/preset_sheet.cpp`, logic in `app/preset_sheet.hpp` (host test
`test_ui_presets_sheet`). Opened by PresetBrowse a=1 (LOAD on the panel, or SOUND's preset row), it
covers the content area while the header and the strip stay: a title row (TRACK with its ID numeral
in the track colour, MACHINE, PRESET with the hollow MODIFIED box, IN THE LIST "58 / 209", CARD
READY / READING / WRITING), then three columns. CATEGORY (240 px; the place the machine level of
14-machines §7 will take later): ALL and the engine's categories as a two-column grid of ruled cells
with counts, the filter reversed, a square on the loaded preset's category. The list: ruled 56 px
rows (NO., name at 30 px, CATEGORY, SOURCE), the loaded preset reversed (it wipes in over
`motion.presets.land`), MODIFIED on its row, user presets quiet (USER in SOURCE, a full rule where
they start), crop marks on the touched row; drag scrolls with a fling, a jog step or a load reveals
the current row. Actions (240 px): KEEP (reversed, "JOG PUSH OR LOAD"), CANCEL ("BACK TO <name at
open>"), SAVE ("AS <next free name>"), RENAME and DELETE (user presets only; DELETE vermilion, armed
by the first tap as D2 arms: frame, "TAP AGAIN TO DELETE", the rule draining over 3 s), then a plate
of what the panel does meanwhile. SAVE / RENAME open a name entry in the sheet (field at 44 px, n/17,
TAKEN, the pattern sheet's ruled keys). While the card is read the list is skeleton rows and
"READING THE CARD"; every greyed action says why on its cell and in a toast. The same sheet in
Graphite & Light (panel grammar, the theme's colours and faces); Graphite's SOUND has no preset row.
Tokens `layout.presets.*`, `layout.sound.preset_h`, `motion.presets.land`. Demo 117-126 s.
Screens: `kern/screens/presets/` in the project files.

Quiet browsing (LV27, EngineView v22 `preset_cursor`, `preset_quiet`): while the transport runs and
the browsed track is heard, the jog moves a cursor and loads nothing (jog push or LOAD loads it).
The loaded preset stays reversed; the cursor's row, when it is another, is a pending choice: the
amber frame (`Gfx::pending`) and PUSH LOADS in amber in SOURCE; the list and the filter follow the
cursor. KEEP's line says PUSH LOADS <name> (KEEP itself keeps what plays); the plate's JOG line
reads TURN MOVES · PUSH LOADS in amber, with PLAYING AND HEARD: NO AUDITION under it. A tap on a
row still loads at once (PresetLoad). Logic `psheet::cursor / pending / quiet`, tested in
`test_ui_presets_sheet`. Demo 118.4-119.45 s. Screen `kern/screens/live-review/lv27-*`.

Machine browser and sample sheet (2026-12-12, branch mbrowse; 14-machines §7 MR6 screen side,
15-sampler SP7, 16-midi-machine; EngineView v25 sample fields): the preset sheet became the browser
(`app/preset_sheet.cpp`; logic in `app/browser.hpp`, namespace `mbrowse`, host test
`test_ui_browser`). Under the title row a row of category tabs: ALL, then the catalogue's
categories (DRUM, BASS, SYNTH, POLY, TEXTURE, SAMPLE) with their machine counts, the shown one
reversed, a square on the track machine's category, an empty one faint. Left a 240 px machine
column (`brw_mach_w`): ruled 52 px rows (`brw_mach_h`) with the name, the short name in mono and up
to three tags ("ANALOG · POLY · STRATA"), the track's machine reversed (it wipes in on a change),
drag and fling like the lists, so any number of machines fits (ALL lists them by category; a
machine whose category the catalogue does not know goes last). The third level is 800 px: the
presets as before (category grid 240 + list 560), or for a sample machine (`takes_samples`: the
SAMPLE category or `MachineId::Sampler`) a PRESETS / SAMPLES switch row (`brw_view_h`; "12 OF THIS
MACHINE" / "8 ZONES · 1 MISSING") over the sample level: a crumb row with TOP and UP keys
(`brw_key_w`) and the folder "SAMPLES / DRUMS / 808 KIT" (cut from the left), the file list
(480 px, `brw_files_w`: folders with a tab mark and a PICK key, files with the zone they play as an
ink square and ZONE n, the picked one in crop marks; with `sample_more` the count legend says "FIRST
128 SHOWN · THE FOLDER HOLDS MORE" and a last warn row "THE LIST ENDS HERE: MORE FILES ON THE CARD")
and the track's zones (320 px: number, name, "C1-C2 · ALL VEL · ROOT C1"; a missing sample in the
quiet warn ink with MISSING and "MISSING ON THE CARD: SILENT"; a + NEW ZONE row while fewer than
16; the target zone in crop marks). The actions column keeps KEEP / CANCEL (after a machine change
CANCEL says "UNDO BRINGS BACK <old machine>"); its lower cells are ASSIGN TO TRACK (a = -1, the file
or the whole folder), TO ZONE n / AS ZONE n (the target zone), CLEAR ZONES (vermilion, armed by the
first tap: "TAP AGAIN: SILENT · UNDO TAKES IT BACK"), under the legend "SAMPLES · UNDO TAKES IT BACK";
each greyed one says why (PICK A FILE, PICK A ZONE, LOADING SAMPLES, NOT A SAMPLER TRACK ...). A
pick is kept by name and found again after the engine rereads the folder (`Pick::resolve`).
Every command carries `sample_gen`; the first view of the samples level sends SampleBrowse a=0
when nothing was read yet.

FAV, RECENT, SEARCH and stars (2026-12-13, 14 MR6; EngineView v33 `machine_recent`,
`machine_fav`, `machine_fav_presets`, `machine_full`, the `kPresetEntryFav` flag; ShmLayout v33
`preset_index`): the tab row is FAV (with a star), RECENT, ALL, the categories and SEARCH
(`mbrowse::tab_of_cell`). FAV lists starred machines and machines with a starred preset, RECENT the
card's last 16 machines, newest first. Each machine row ends in a star key (`star_w`, 8 U: FavMachine)
and says its factory preset count; a machine whose pool is full reads FULL. Each preset row has the
same key at its end (FavPreset with the list's generation), drawn filled when starred and hollow only
on the loaded row or under a finger, so the column stays quiet. A machine tap sends BrowseMachine
(v33; older engines SetMachine + PresetBrowse a=1): the engine keeps the browse open, so CANCEL says
"BACK TO <sound>". SEARCH opens the on-screen keyboard (title "WORDS", DONE says SHOW); the query
matches machine names, short names, categories, tags, every factory preset (`PresetIndex`) and the
listed machine's user presets, case ignored; the tab shows the query in quotes, the machine column
the machines with hits, the third level one list of results (a machine row bold, a preset row
indented with its machine and category); a tap on a result sends BrowseMachine with b = factory
index + 1, or PresetLoad for a user preset. LOOP and GRAIN (`kMachOneSample`) play one file: their
SAMPLES level says FILE n / 1, "THE TRACK'S FILE", "NO FILE: SILENT", TO ZONE reads "ONE FILE:
ASSIGN TO TRACK" and a folder "A FOLDER: PLAYS ONE FILE". The demo publishes RECENT, two stars and a
preset index from its own lists. `kern/screens/mbrowse-v32/` in the project files.

Audition and undo (2026-12-12, branch ui-audition; EngineView v31 `sample_audition`,
`sample_audition_entry`; ASSIGN and CLEAR one UNDO step each, the engine's toast "Undo: track N
samples"): a tap on a file picks it and plays it (SampleAudition a=1, once at its own pitch, -6 dB);
a tap on the file heard, or still loading, stops it (a=0); another file starts over. Decision: the
whole row is the target (56 px, `brw_file_h`), with no separate play key: picking and hearing are
one gesture, the way the preset rows load on a tap, and a key would split a 56 px row into two
targets for one meaning. The file rows get a key column as the folders' PICK (`brw_key_w`) that
only shows the state: a hollow play mark in the quiet ink at rest (a tap here plays), the storage
steps while it loads (quiet, as the CARD cell), the mark filled in ink while it sounds (no level:
one shot, no meter needed); the name goes bold. The folder row's legend says where it is heard,
right: HEARD ON CUE 3/4 (CLICK OUT 3/4 on a device with outputs 3/4) or HEARD ON MAIN (MAIN, BOTH,
or the desktop: `click_out_main`), in ink while something sounds; the count takes what is left. The
plate reads TAP A FOLDER OPENS · A FILE PLAYS, AGAIN THE FILE HEARD STOPS. Leaving the level stops
it (a=0 when the view says heard or loading): another folder, TOP / UP (the row that says what
sounds would be gone, and the engine's entry names the old list), PRESETS, a machine without
samples, KEEP / CANCEL / a mode button. CLEAR keeps its two taps (it silences the track at once)
but its arm says UNDO takes it back. No amber (nothing waits) and no vermilion (nothing is
recorded or deleted). An engine before v31: a tap only picks, the plate says NO AUDITION ON THIS
ENGINE, nothing about where. Logic `mbrowse::tap_audition / audition_of / stop_on_leave /
left_level / heard_on`, tested in `test_ui_browser`. Demo 146.9-148.0 s. Screens
`kern/screens/browser/aud-*`.

Decision, SOUND's quick picker: replaced. The machine button opens the browser straight on the
track's machine, its category tab and its presets (or samples), so a change is one tap on the
button and one on a machine, the same as the picker's two, with the presets right there for the
next tap; the picker's 8 tiles could not hold 10+ machines and said nothing of categories. The
picker stays only as the fallback for an engine without the browser (EngineView before v18), sized
to the area (2 x as many rows as fit). A machine tap sends SetMachine at once (a live change, UNDO
takes it back) and PresetBrowse a=1 again, since the engine ends a browse on a machine change; the
sheet stays up through that (1 s, `kReopenS`). The pads and jog levels of MR6 are the MVP's side.

SOUND's right column per machine (`side_kind`): a machine tagged MIDI (or `MachineId::Midi` without
a catalogue) draws MIDI OUT: "NO SOUND HERE · IT PLAYS YOUR GEAR", CHANNEL / PORT / PROGRAM (SENT or
NOT SENT) / BEND cells (`snd_midi_cell_h`), CC LANES A-D (`snd_midi_lane_h`: the CC number, a scale
and the value, or "OFF · SENDS NOTHING"), and what STOP twice and VOLUME do; no filter or envelope.
A sample machine draws ZONES n / 16 with a "n MISSING" chip or "SILENT: NO SAMPLES" and a SAMPLES
key to the browser's sample level (`snd_zone_head_h`), the zone map (keys across with octave
labels, velocity up; a missing zone hatched in warn ink; zone numbers), the mode and slices row and
the amp envelope. Other machines keep the filter and envelope. Graphite keeps its column. Tokens
`layout.browser.*` and `layout.sound.zone_head_h` / `midi_cell_h` / `midi_lane_h`. Demo 140-160 s. Screens:
`kern/screens/browser/` in the project files.

GRAIN, FM4 and WAVE columns (2026-12-13, branch ui-sound-pages; 18-grain GR3, 19-fm4-wave FW2):
`side_kind` gives the three their own right column, drawn from the parameters the view publishes
(no new view fields); the arithmetic mirrors the machines' and lives in `app/machine_views.hpp`
(namespace `mview`, host test `test_ui_machine_views`). **GRAIN**: the head (zone head's 56 px)
says SAMPLE and zone 1's file, MISSING ON THE CARD: SILENT in the warn ink or SILENT without one,
with the SAMPLES key to the browser's sample level as on the SAMPLER. THE FILE: a field 0-100 %
with POSITION as a needle in the track colour ("POS 24 %"), SPRAY's range (+-SPRAY^2 / 2 of the
file) as a light block with ink2 edges that wraps round the ends as the machine's places do, SCAN
as an arrow from the needle (its length the speed) and in words on the legend row ("SCAN
STRETCHED 4.0X", "FREEZE: THE PLACE HOLDS STILL", "THE FILE'S OWN TIME"). GRAINS: one stream's
launches over a lane of a few launches and a whole grain (20 ms - 2 s, the span at its right),
each grain its WINDOW's shape (SMOOTH, PERC, FLAT) SIZE long, the first one heavy, SPRAY
loosening the gaps as the machine does (repeatable draws, so it holds still), the legend row
"197ms · 41Hz · 8.0 AT ONCE" and the window's name; REV says EACH GRAIN READ BACKWARDS. Under
them two halves (`layout.sound.mach_low_h` 104): CLOUD, where grains land (SPREAD across L-R,
PITCH RND +-12 u^2 st up, the range framed and 40 repeatable dots in it) and STREAM, the note's
ATTACK and RELEASE with PLAY (THE NOTE for GATE, UNTIL STOP for HOLD). **FM4**: ALGORITHM, the
legend row naming the algorithm and its carriers ("4>3, 2>1 · 2 CARRIERS"); the eight wirings
as a diagram (`mview::kFmAlgo`, checked against fm4.cpp's run<A> and carriers): operator boxes
(`layout.sound.fm_op_w` / `fm_op_h` 48 x 32, the number in mono bold), carriers framed heavy on
a field and wired down to an OUT rule, modulators framed in ink2 one row above what they
modulate, wires in ink2 with arrowheads landing apart on a shared target, each ratio beside its
box on the side `fm_label_left` picks so no gap holds two (operator 1 x1, 2-4 RATIO A-C; smaller
type between boxes), operator 4's feedback as a loop with "FB 35 %", quiet ink3 at 0. Rows are as
tall as four would need (the boxes keep their size when ALGO turns) and the rows used are centred.
Under it INDEX ENVELOPE (INDEX the peak, MOD DECAY the fall; MOD ATTACK and MOD SUS are voice
bytes the view does not carry, so the default's instant rise and fall to 0) beside the AMP
ENVELOPE. **WAVE MONO / WAVE POLY**: WAVETABLE, the table's name at 30 px and "TABLE 6 / 16";
SCAN: the table position over two cycles of SCAN RATE after a note (`mview::scan_travel`, va.cpp's
travel per mode, the straight curve), the 16 frames up the side (numerals 1, 8, 16), POSITION as
a rule in the track colour, SCAN END dashed, the travel in ink, the legend row "PING-PONG · 2 BARS
A CYCLE" or "OFF: THE POSITION STAYS", ONCE A NOTE for FORWARD, REVERSE and RETURN; WARP: the
phase bend as a small square plot (the knee from the middle to 2 %), DETUNE beside it (TWO
READERS, SPLIT / ONE READER); the AMP ENVELOPE. No amber or vermilion (nothing waits, nothing is
recorded). Graphite keeps its filter / envelope / output plots for the three. The demo lists the
three machines' factory presets so the preset row and the browser show them (FM4 in SYNTH beside
WAVE MONO; GRAIN in SAMPLE with its SAMPLES level). Demo 160-172 s (STAB: GRAIN SHIMMER 160, the
wrap 162, FM4 E-PIANO 164, BELL 166, the browser 167-167.9, WAVE POLY GLASS PAD 168, WARP and SINE
170). Screens `kern/screens/machines2/`.

## Open

- GRAIN, FM4 and WAVE columns (18 GR3, 19 FW2): engine needs. GRAIN: zone 1's waveform (a
  `sample_peaks[128]` min / max overview of the selected track's zone 1), its length (to place SIZE
  on the file), each stream's place (`grain_stream_pos[4]`, -1 idle) and the grains sounding (their
  places, or at least a count and the skips), so THE FILE can show the sound instead of the
  settings. FM4: the voice bytes MOD ATTACK, MOD SUS, TILT and VEL>INDEX (the index envelope is
  drawn as the default's instant rise and fall to 0; TILT would set operators 3 and 4's depth), the
  index envelope's live level. WAVE: the table's frames (16 x 64 points, int8, of the selected
  track's table) for a frame picture at POSITION, each voice's scan phase (a playhead on the SCAN
  plot), SCAN's curve (CRV, byte 43; drawn straight) and MOTION (byte 10), and whether the table is
  built yet (`WaveLibrary::resident`; a note before it plays the sub alone). Graphite draws the
  filter and envelope for the three. Not yet run against kern-engine (demo only).

- MUTATE and GEN (20, MG3): engine needs. KEEP and REVERT are not told apart in the view: the UI
  reads a REVERT from the steps changing back with no new undo step (a full undo ring, or a REVERT
  that changes nothing it can see, would read as a KEEP); a `vary_end` (kept / reverted, with a
  count) would settle it. EVOLVE's next bar line is computed from `bar` (assumed counted from the
  start of play, as `song_step_`); a published `vary_evolve_bar` would not need the assumption. The
  view does not say which steps differ from the steps before the first press (only each draw's
  receipts show changes), so STEP cannot keep the changed steps marked; a `vary_changed64` per
  track (or the selected track's) would. `vary_role` is the selected track's only, so GEN ALL cannot
  name each row's part. A draw by EVOLVE and one by a press are the same `vary_seq` step. Graphite &
  Light draws the strip, the band, the receipts and MASTER's cells, not the plate or the amber rows.
  MASTER's mode pill still says KILLS + JAM + LOOP + FX + XY (the pill's 31 characters). Demo only;
  not yet run against kern-engine.

- Machine browser and sample sheet (MR6, SP7): the catalogue has tag bits but no tag names (the UI
  names them, `machine_tag_name`); search does not reach other machines' user presets (the engine
  lists one machine at a time). Samples: slice positions are not published (the row shows the
  count only); a zone's key and velocity ranges on assign are the engine's (TO ZONE keeps them).
  The pads and jog levels (category, machine) are the MVP's; whether the jog auditions the file
  under its cursor (the panel's SAMPLES level) is theirs too. The audition's entry is of the list
  the engine publishes, and the engine keeps it over a new list read; the sheet stops it before it
  opens another folder, so an audition from elsewhere (the panel) across a folder change would mark
  the wrong row. Graphite's SOUND right
  column still draws the filter and envelope for MIDI and SAMPLER. Not yet run against kern-engine
  (demo only).
- Presets: `kPresetCatLen` 12 cuts "BRASS & WIND" to "BRASS & WIN" (the view's 11 characters; the
  demo matches the factory category by 11 characters). `preset_busy`
  does not say what the card is doing (save, rename, delete), so the title says WRITING for all;
  the engine's load toasts cover the title's PRESET cell for a moment after each load. The strip's
  band has no browse prompt yet (the plate in the sheet says what JOG / MODE / Q-LINKS do). SAVE
  always goes through the name entry (PresetSave a=0); "save at once as the next free name" (a=1)
  is not offered on screen. Not yet run against kern-engine (demo only).

- Live review rows (EngineView v27-v30): `start_clip` (LV28) has no place on screen (no settings
  page, its knob went to TEMPO GLIDE); NOTE's drum layout is on the pill, the Q8 LAYOUT cell and the
  held step's prompt, but the STEP page's keys still draw the scale (`pad_note` per track is
  published, not drawn yet). The table's SHIFT + REC and SHIFT + NOTE labels do not name Q6-Q8 (the
  map shows the table's words). The perf FX lanes show on MASTER's PERFORMANCE FX head only (no
  per-effect mark); the kill EQ's GAIN cells (MASTER 2 Q2-Q4 lanes) have no MOTION mark on the MASTER
  view, only on the strip. TEMPO GLIDE: the demo glides the shown tempo only; the header has no
  count of the bars left (the engine does not publish where the glide is). PresetLoad (a row tap)
  leaves the engine's cursor where the jog put it, so after a tap on another row the old cursor row
  still reads PUSH LOADS (`engine/storage_presets.cpp`: PresetLoad could drop `browse_cursor_`).
- 64 steps, 128 patterns (SQ3, SQ4): PROJECTS still shows a project's first 16 patterns (the
  card's `ProjectEntry` holds `used_mask` / `colour[]` for 16; the screen needs them for 128).
  PING's direction is not published, so a ping-pong lane's playhead sits mid-step instead of
  gliding; a `track_dir` bit would let it glide. The page strip's bars are display and tap only
  (no drag across pages). Not yet run against kern-engine (demo only).
- Demo: at bar 5 (7.74 s) NOW / NEXT plays the pattern landing although the demo source switches
  INTRO -> GROOVE only at bar 7 (8.75 s shows INTRO again, "AT BAR 7"); the same on main 0fba56e.
  Either the demo's queue or the countdown's cycle end is off by one cycle.
- PERFORM panel: the DELETE layer's scrim dims the D2-armed pattern tile under it; the demo's
  project load (D1) changes the name and the UNDO line but not the patterns.
- The OLED test has no page for MASTER bank 2 (WARMTH); `test_surface_gestures` checks it.
- classic.theme: the BPM label sits under the PLAY button (`layout.play_x` 1098), as on main.
- Receipts the views cannot carry: COPY's source in STEP SEQ is a step or a track (a
  `SurfaceView.copy_kind` would settle it before the paste); a step paste onto a step with the same
  trig, locks and probability shows nothing (no per-step content hash); a scene capture / clear, a
  chain slot removed, a track length set and SetStepNote have no receipt at their target yet (the
  engine's toast or nothing). An `EngineView` edit counter with the last edit's kind, track, step and
  source (one entry, like `rec_seq`) would replace the diffing and cover all of them.
- Start card and header name were seen only in the demo; on the device the first engine answer
  comes some seconds after the UI's splash ("WAITING FOR ENGINE"), the card then rises over
  PERFORM. Whether 4 s is long enough to read it at a set's start is for the owner to try.
- When the chain is on, NEXT shows the song's next slot again right after a cancel; the pattern
  tile of that slot turns amber at once while NOW / NEXT still shows the struck name (0.6 s).
- The pages set their own `nvgGlobalAlpha` inside, so page fades use a veil of the ground over the
  leaving page; the arriving page still fades in by global alpha (parts of it reach full alpha
  early, as before).

- Grid names on PERFORM are small (8 letters in a 42 px cell); NOW / NEXT and CHAIN carry the
  name at size. The pattern sheet has no desktop-keyboard input yet (touch only).
- CHAIN shows a block's bars only for NOW (`cycle_len`): EngineView has no per-pattern length;
  a `pattern_len[16]` (steps of each pattern's cycle) would let every block print its bars and
  the timeline be proportional.
- CHAIN does not yet scroll by drag (the row follows the playing slot; long songs show from one
  block before NOW); the NAVIGATE pads' second page (chain_scroll 32) is marked but untested live.
- The LOW click is the click initialised for a 1.5x rate (a fifth lower, longer decay); a pitch
  setting in `mach::Click` (machines/) would be cleaner.
- Context menus are minimal; browsing pages are not in the MVP.
- D4: the view carries saved mix values (level, pan, sends) for the selected track only, so MIXER
  shows the saved box on one column; a `saved_mix[16][4]` in EngineView would show all eight. The
  demo's FX / SENDS bank and master names are the demo's own (REVERB, WIDTH, LIMIT ...), not the
  engine's (DLY TIME, REV SIZE ...); aligning them changes the Graphite demo shots.
- Touch: a held scene has no "take this parameter out" command. A drag on a SOUND cell of a bank
  not on the knobs while steps are held on the pads goes by command only (no Q-Link to send the
  first detent through), so a pad released within 0.5 s of its press would still read as a tap.
  The touch floors are from the panel's diagonal (7-inch,
  01 §6); the touch controller's accuracy on the device, and whether 52 / 64 px are enough with a
  finger, is for the owner to try. A31 (which rotation) decides whether touches land at all.
- Recording: since EngineView v10 `rec_track` is the Record To track (FOLLOW = the selected
  track), so a pass into another track outlines and marks that lane on PERFORM; STEP still shows
  only the selected track, so it draws no written steps then. The badge does not show the target
  or the record length (`rec_length`, `rec_length_left` steps to the punch-out): left to the
  visual design. The ERASE-notes and COUNT-IN badge states are not yet run against kern-engine.
  The badge says "Q" for record quantize; the Force's own name for it is unchecked.
- RECORD TO picks the track a pass records into; the Force guide's "Record To" (08 §4,
  [V:S14 p.33-34]) was not re-read for this, so whether KERN's meaning matches the Force's is open.
- Graphite & Light costs more GPU under llvmpipe (slab shadows, glow quads): PERFORM 9-10 ms,
  STEP ~7.6 ms, MIXER ~11.6 ms, CHAIN ~11.3 ms CPU per frame; PROJECTS wall time about 1.2x the old
  look. Measure on the Mali before adding layer caches (A37).
- Frame cost (old look): PERFORM 4.2-6 ms, CHAIN ~5 ms, STEP with a held step, ARP keys and lock lanes 7-7.3 ms
  under llvmpipe (`--bench 300`, a container shared with other builds, so +-1 ms); cell backgrounds,
  dashed lock baselines and the 28 arp keys are batched into one path per colour. Frame cost was 4.3 ms; layer the bank overview and the strip if the Mali
  driver's per-draw cost is high (A37).
