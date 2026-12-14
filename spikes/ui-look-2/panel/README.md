# Direction A, "Instrument panel" (slug `panel`)

**Idea.** The screen is the printed front panel of a measuring instrument: one warm off-white ink on a warm
near-black ground, ruled into cells on a visible 8 px / 80 px grid, with values read off engraved scales
instead of glowing knobs. Hierarchy comes only from type size, weight and the reverse (ink block, ground
type); colour is rationed so it means something: track hues are small printed ID marks and lit trigs, amber
frames and type mark what is queued, and vermilion is record and delete only. It looks the same as the Q-Link OLEDs already do
(name, value, scale with ticks), so screen, OLEDs and pads read as one instrument.

Renders (1280 x 800): `~/shots/dir-panel-perform.png`, `~/shots/dir-panel-step.png`.
Detail at 2x: `~/shots/dir-panel-detail.png` (NOW / NEXT, countdown, pattern table, header cells),
`~/shots/dir-panel-detail-strip.png` (Q-Link strip with engraved scales and the hand).
Content is the same as `look-impl/impl-01-perform.png` and `impl-02-step.png`.

```sh
cd spikes/ui-look
PREFIX=dir-panel- PLAYWRIGHT=/opt/node-tools/node_modules/playwright CHROME=/usr/bin/google-chrome \
  node shot.js ~/shots ../ui-look-2/panel/perform ../ui-look-2/panel/step
```

Files: `perform.html`, `step.html`, `panel.css` (tokens), `panel.js` (data, header, strip, scale, hand,
keyboard builders), `fonts/` (TTFs, `OFL-Barlow.txt`, `OFL-B612.txt`, `freeze-tnum.py`).

## References (conventions, not brands)

- **Test equipment front panels** (oscilloscopes, signal generators, meters): legends printed above the
  control, a cell per function divided by hairlines, the readout as large numerals with a short scale.
- **Mixing-console channel strips**: mute / solo as full-width cells in a column, an ink tab for the
  selected channel, a lit button as a solid block.
- **Analogue meter and fader scales**: minor ticks every 10 %, majors at 0 / 50 / 100, a needle, numerals
  only on the majors (scene crossfader, Q-Link cells, header readout, micro-timing).
- **Swiss / International-style print**: one family in a few weights, flush-left text, size contrast of
  about 9:1 (96 px pattern name against 11 px fine print), a module grid you can see, reversed type for
  emphasis.
- **Print production**: registration crosses at grid intersections; crop marks as the sign of the hand
  (what you are holding or touching); diagonal hatching for "partial" (probability).
- **Spectrum / stem plots** for parameter locks: a stem from the base level to the locked value.

## Palette

| Token | Hex | Use |
|---|---|---|
| ground | `#12110F` | the panel; one flat colour, no vignette |
| field | `#1D1B18` (`#211F1B` on beat 1) | printed fields: empty steps, wells, meter tracks |
| rule | `#3B3731` | 1 px section rules and cell dividers |
| faint | `#26231F` | 1 px rules inside a section (between lanes) |
| ink | `#ECE6D8` | the one ink: names, values, lit things, reversed blocks, the hand |
| ink2 | `#A59E90` | secondary text, meter levels |
| ink3 | `#6C665C` | legends, scales, ticks |
| ink4 | `#48443D` | fine print, inactive (muted lane, empty pattern) |
| queue | `#E9A23B` warm amber | queued / pending only: NEXT pattern, countdown, pending solo / mute, the launch cell; frames and type, never a fill |
| rec | `#FF4F1A` vermilion | record and delete only: the REC lamp, DELETE (a red reversed cell), the record rule |

Amendment (lead, round 3, implemented in kern-ui): the mocks use one vermilion for queued and
record; the implementation splits them. Queued / pending is amber (a 2 px frame and amber type,
never a fill glow), record and delete keep the vermilion. Read every vermilion frame and the NEXT /
countdown type in the mocks as amber.

Track ID colours: the pad hue from `ipc/palette.hpp`, chroma capped at 50 %, lightness 62 % (pale hues
keep up to 76 %, so ice stays apart from sky): `#CF966E #CFB06E #CFC86E #AECF6E #6ECF93 #6ECFB6 #6EC2CF
#6E9ECF #7783D2 #9485D6 #A67AD2 #BE6ECF #CF6EAB #DE9BB3 #DCC196 #A9C2DB`. Used only for: the ID numeral,
small swatches, trig blocks, velocity levels, lock stems, held keys.

State grammar (replaces glow, white and the scene hues; amber and red keep their meanings, flat):

| State | Mark |
|---|---|
| trig | flat block in the track's ID colour |
| playing step | ink block, caret above and below the column |
| engaged (mute on, NOW pattern, transport running, active bank) | reversed cell: ink fill, ground type |
| the hand (touched Q-Link, held step, the header readout) | crop marks around it; the Q-Link cell also reversed |
| queued / pending | amber: 2 px inset frame on a cell, amber type for NEXT, amber countdown (`Gfx::pending`) |
| record | vermilion lamp (hollow when armed, filled while recording, `Gfx::rec_lamp`); delete = vermilion reversed cell |
| probability < 100 % | hatched velocity level |
| muted | lane in ink4, trigs as hollow outlines |
| beyond lane length | trig at 32 % opacity, length stop as a 2 px ink3 rule |

## Type

**Barlow Condensed** (OFL, Jeremy Tribby) for everything set in words and large numerals, in Medium 500,
SemiBold 600, Bold 700. Why: a low-contrast grotesque drawn from road and industrial signage, so it has
the engineered, slightly rounded DIN-like character of equipment legends without being DIN; its
condensed width fits eight Q-Link names and 32-step lanes without abbreviating, and at 96 px it gives the
NOW pattern the poster weight that makes the page. Its tabular figures (`zero.tf`..`nine.tf`) are frozen
into the default digits by `fonts/freeze-tnum.py` (family renamed "Barlow Condensed TF"), because NanoVG
applies no OpenType features; tempo, bar and values no longer jitter as they change.

**B612 Mono** (OFL, designed for cockpit displays) only for fine-print columns of digits: step rulers,
step numbers, Q1..Q8, A1..A8, scale numerals, lock-lane base values. It is the instrument's small print.

Sizes (px): 96 (NOW pattern, countdown), 64 (scene letters), 44 (NEXT pattern), 40 (STEP track name, bar
numeral), 34 (tempo), 30 (Q-Link values), 22-24 (lane names, header readout name, note names), 18-20
(cells, pattern names, instructions), 13-15 (units, sub-lines), 12-13 (legends: Barlow Medium caps,
+3 % tracking, ink3), 11 (B612 fine print). Inter and JetBrains Mono are gone.

**Grid.** 8 px unit; 80 px module. The header is nine cells on module boundaries (160 / 160 / 400 / 80 /
80 / 80 / 160 / 80 / 80); the strip is 8 x 160; PERFORM's right column starts at 880 (11 modules) and its
perf buttons are 5 x 80; STEP's instruction plate starts at the same 880. Main 56..688, strip 688..800,
header 56: unchanged.

## How the critique is answered

1. **Glow and bloom** — none. Light is replaced by ink: what plays is an ink block; what is engaged is
   reversed; the accents are amber (queued) and vermilion (record) type and frames, never a halo.
2. **Rounded cards** — none. Radius 0 everywhere (the REC lamp is the one circle). Regions are separated by
   1 px rules and space; cells are ruled tables, not slabs, and there are no shadows or sheens.
3. **Gradients** — none. Every surface is one flat colour; the only texture is the probability hatch.
4. **Inter + JetBrains Mono, tracked grey micro-caps** — Barlow Condensed TF + B612 Mono. Legends are kept
   only where a reading needs a name (one per cell, top-left, like an engraved legend), with normal
   tracking; "16 STEPS" style sub-labels became data lines ("BD 909 · 16").
5. **Full-chroma rainbow** — track hues at half chroma and only as small marks and trigs; one accent.
   Scene A / B lose their blue and orange: they are letters on a scale.
6. **Equal emphasis** — a deliberate size ladder (96 / 44 / 30 / 22 / 13 / 11), lots of empty ground in
   the NOW and scenes sections, and the visible module grid.
7. **Ornamental knobs** — every Q-Link is a numeric readout over an engraved linear scale with a needle
   (bipolar from the centre, the unlocked base value as a hollow mark under the scale), the same drawing
   as on the OLED.

Touch, from the owner's notes: every control is a whole ruled cell, so the target is visible and large:
MODE is a 160 x 56 cell (the old chip was 26 px tall), mute / solo are 56 x 63 (were 28 x 28), perf
buttons 80 x 88, pattern cells 92 x 56, Q-Link cells 160 x 88 (their scale reads as a horizontal fader to
drag).

## OLEDs and pads

- **OLEDs**: already this language (name, value, inverted header for context, tick scale with a pointer,
  see `screens/round2/r2-oled-sheet.png`). The screen's Q-Link cell becomes the OLED at 5x: same order
  (name / Q / value / scale), the same reversed treatment for "the hand / context", the base-value mark.
  Proposal: draw the OLED scale with majors at 0 / 50 / 100 like the screen.
- **Pads**: keep full-chroma track colours (LEDs need it; `pad_tint` stays). The screen prints the same
  hues desaturated, so the pad is the "lit" version of the printed mark, as a lit button is the lit
  version of its legend. Playing step on the pads stays white (= the ink). Queued pattern / pending on the
  pads stays amber, REC red, as today.

## NanoVG feasibility and cost

All marks are `nvgRect` fills, 1-3 px rects for rules and ticks, `nvgText`, one 4-step path (play
triangle), one circle (REC). The hatch is a 6 x 6 RGBA image used with `nvgImagePattern` (or a scissor
plus 12 diagonal lines). Crop marks are 8 rects. No `nvgBoxGradient`, no radial gradients, no blur, no
additive passes: **cheaper per frame than Graphite & Light**, which draws a box-gradient glow under every
lit trig, the tempo, the play button, the rings and the tiles (large feathered quads, the costly overdraw
under llvmpipe). No arcs: the eight ring knobs (stroked arcs, tessellated every frame) become ~30 rects
each. Rect count is higher (scale ticks: ~25 per scale), but these are tiny and batch well; the lane layer
cache (`kit/layer.hpp`) still holds the static rulings. Fonts: three Barlow weights + one or two B612
weights replace Inter x3 + JetBrains Mono x2; the 96 px glyphs need a larger fontstash atlas page (or
render NOW at 96 once into a cached image when the name changes).

## Risks and weaknesses (honest)

- **Austere**: without light the screen can look cold or "unfinished" next to the pads; it needs the pads
  to carry the colour and joy. Some will read it as too quiet for a performance instrument.
- Vermilion meant two things (queued and record) in the mocks; resolved by the amendment: queued is
  amber, record / delete vermilion, apart by hue and by form (frame vs lamp, type vs block).
- **Desaturated trigs** at 1 m in a dark room: lime / yellow / sand and sky / blue / ice are closer than at
  full chroma; the ID numeral and the lane position carry identity, the hue is a second cue.
- **Playing step vs held**: both involve ink; the hand relies on the crop marks, which are thin (2 px) at a
  distance. In motion the playhead caret moves and the hand does not, which helps.
- **Thin marks**: 1 px rules and 3 px ticks are crisp at 1280 x 800 on the Force panel but have no margin
  for scaling; never draw them at fractional positions (snap to pixel centres in NanoVG).
- **Fine print** (11 px B612) is for close reading only; nothing needed at a distance is that small.
- Barlow is popular in UI kits; the character here comes from the system (grid, reverse, scales,
  crop-mark hand), not from the face alone.
- Lock lanes still have 32 columns under a 2 x 16 grid (as in the current STEP screen); they line up with
  the PERFORM lanes' rhythm, not with the cells above.
