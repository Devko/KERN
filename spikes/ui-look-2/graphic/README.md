# Direction C: "Graphic"

**Idea.** The screen is designed like a piece of industrial graphics, not a web app. It uses flat fields of
colour with hard edges, two typefaces and big numerals that carry the layout. Track colour appears only
where it means "this track": the track's bullet, the selected track's band, the trig that sounds right now.
Paper white is the hand, amber is "will happen", red is record, and everything else is ink-blue greys. No
glows, gradients, shadows or rounded corners.

Renders (1280 x 800): `~/shots/dir-graphic-perform.png`, `~/shots/dir-graphic-step.png`. Details at 2x:
`~/shots/dir-graphic-detail-2x.png` (NOW / NEXT / patterns, the most characteristic element) and
`~/shots/dir-graphic-detail-step-2x.png` (the STEP grid). OLEDs: `~/shots/dir-graphic-oled.png`.
Content and moment match `impl-01-perform.png` / `impl-02-step.png` (INTRO, bar 8.3, NEXT GROOVE at bar 9,
BASS step 09 held with RESO locked; STEP: BASS in A2 GROOVE, ENV AMT touched).

```sh
PREFIX=dir-graphic- PLAYWRIGHT=/opt/node-tools/node_modules/playwright CHROME=/usr/bin/google-chrome \
  node spikes/ui-look/shot.js ~/shots ../ui-look-2/graphic/perform ../ui-look-2/graphic/step
PREFIX=dir-graphic- H=440 ... node spikes/ui-look/shot.js ~/shots ../ui-look-2/graphic/oled
```

## References (conventions, not brands)

- **Transit line bullets.** Each track is a "line": a solid square in its colour with its number, like a
  metro line sign. The selected track becomes the coloured band, the way a platform sign carries the line
  colour across its full width. A pattern's length end is a terminus bar.
- **Wayfinding signage.** The NOW pattern is a departure board: one solid block, huge type, then the next
  departure on an amber band with its countdown. The held-step help is a numbered sign (1, 2, 3 in solid
  squares) instead of a paragraph. "You are here" is a frame: the playhead is a 3-px paper frame round the
  playing step, the same on every lane, on STEP and in the lock lanes.
- **Industrial equipment labelling.** Labels are sentence-case or short caps in a sober text face, set
  without letter-spacing. Values are linear scales (a rail, a solid run, a needle) as on panel meters, not
  pretend knobs. Hatching marks the uncertain: a step with a probability is hatched.
- **Poster typography.** Scale contrast does the hierarchy: 80 px NOW name, 44 px tempo and track name,
  60 px bar numerals beside the STEP rows, then 12-16 px text. There are fewer sizes, and they are further
  apart.

## Palette

| Token | Hex | Use |
|---|---|---|
| ground | `#161B23` | the page: ink blue, dark but not black, so colour fields do not vibrate |
| plinth | `#0F1319` | the Q-Link strip base (one step darker: the screen's "panel edge") |
| field | `#1F2631` | a control, an empty step, a card |
| field2 | `#2A3240` | off-step marks, rails, the active bank |
| paper | `#EEEAE2` | text; **the hand** as a solid fill with ink type (touched Q-Link, held step, header readout) |
| g1 / g2 / g3 | `#A9B0BC` / `#6E7787` / `#444D5D` | trigs at rest, secondary text, step numbers |
| ink | `#0D1015` | type and marks on a colour field |
| amber | `#FFAE1A` | queued / pending only (NEXT band, NEXT tile, pending mute) |
| red | `#FF3B30` | record / delete only |
| track hues | `ipc/palette.hpp`, unchanged | bullets, the selected band, the sounding trig, pattern swatches, the NOW block |

Scenes A and B lose their blue and orange. They are places (left, right) with letters, so they don't need
hues. The play button loses its green.

## Type

Two families, five static instances in `fonts/`, made by `fonts/make_fonts.py` from the Google Fonts
variable files (OFL 1.1, no Reserved Font Name, licences alongside):

| Face | File | Sizes | Use |
|---|---|---|---|
| Archivo Expanded ExtraBold (wdth 125, wght 800) | `Archivo-ExpandedExtraBold.ttf` | 80, 60, 44, 40, 28, 24, 20, 16 | the display face: NOW name, tempo, track title, values, notes, bar numerals, bullets |
| Archivo Bold (wdth 100) | `Archivo-Bold.ttf` | 22, 19, 18, 16 | track names, buttons, mode |
| Archivo Condensed Bold (wdth 75) | `Archivo-CondensedBold.ttf` | 16, 13, 12 | step numbers, slots, Q numbers, ruler |
| Public Sans Medium / Bold | `PublicSans-*.ttf` | 11-16 | sober text: labels, machine names, help |

Archivo is a grotesque with real character in its wide, heavy cut, which gives the poster and
equipment-plate feel. Public Sans comes from a government design system and stays neutral. `make_fonts.py`
bakes Archivo's tabular figures (`tnum`) into the cmap, because NanoVG applies no OpenType features. With
them, the tempo and the values do not jitter as digits change.

## How each critique point is answered

1. **Glow and bloom:** there are none. Sound shows as a colour change: the trig that plays turns from grey
   to its track colour. State shows as a solid fill or a thick frame, never as light.
2. **Rounded cards:** radius 0 everywhere. Lanes are not boxed at all; they are rows on the ground with
   structure from the M/S column, the bullets and the ruler. Only real controls are fields.
3. **Gradients:** none. Every surface is one flat colour.
4. **Inter + JetBrains Mono, tracked micro-caps:** they are replaced by Archivo (display) and Public Sans
   (text). Section headings are sentence case ("Patterns", "Scenes", "Locks", "Hold a step"). Remaining
   caps labels (MODE, LAUNCH, BAR, BPM) are untracked and few. Redundant labels are cut: "16 STEPS" per
   lane (the terminus shows length), "BEATS", the strip's ring art.
5. **Rainbow at full chroma:** the lanes are grey. A track's hue appears in its bullet, on the selected
   track's band, and for the moment a trig sounds. Two state hues remain, used only for state.
6. **Equal emphasis:** three things are big: the NOW block, the selected band and the hand readout (paper).
   Next come the patterns and the transport, then the rest. Huge numerals ("INTRO", "124.0", bar "1" / "2")
   set the grid. The Q-Link strip is a 160-px, eight-column grid in knob order, and its tabs sit on the same
   columns.
7. **Ornamental knobs:** replaced by linear scales: a rail, a solid run, a needle, and A / B scene ticks.
   Bipolar runs grow from a centre mark. The lock's base value is a ghost needle.

## Usability notes (from the owner's touch complaints)

- The **machine chip** (60 x 16 px today, "nothing happens when I click") is a 152 x 48 button on the
  STEP title band, with a "MACHINE" label and a chevron. The mode field is 128 x 56. Bank tabs in the strip
  band are 158 x 40, so **FX / SENDS** is a full target. M / S are 40 x 62 (tall rather than wide). The
  pattern tiles are 97 x 56 and the performance buttons 77 x 72.
- The hand is unmistakable. Whatever the finger or Q-Link is on turns solid paper with ink type, in three
  places: the header readout (name, value at 40 px, scale), the strip cell, and the held step. This shows
  that a touch registered, and it answers the "I cannot change cutoff" moment: either the cell went paper,
  or the touch did not land.

## Pads and OLEDs

- **Pads**: the same grammar. Track colour means this track, dim white means a trig at rest on other
  tracks' pages, full white means the hand, amber blinks for queued, red is record/delete. The screen's grey
  trigs map to the pads' dim state, so the screen no longer over-colours compared with the pads.
- **OLEDs** (`oled.html`, `dir-graphic-oled.png`) use the same layout in 1 bit: the name small at the top,
  the value as a big numeral, a solid run on a rail with A/B ticks. **The hand inverts the whole OLED**,
  just as the screen cell turns paper. Queued shows as the slot in a solid box, because amber is not
  possible in 1 bit. On the device this wants a hand-tuned bitmap font. The mock thresholds Archivo, which
  breaks up at 10 px.

## NanoVG feasibility and cost

Everything is `nvgRect` + `nvgFill`, `nvgPathWinding` triangles and diamonds, and text in five static
TTFs. There are no `nvgBoxGradient` glows, no `nvgLinearGradient` surfaces, no rounded rects and no
shadows. The probability hatch is one `nvgImagePattern` of an 8 x 8 stripe tile (or 6 clipped lines). The
hollow frames are 4 thin rects or one 3-px `nvgStroke`, and dashed outlines are no longer needed.

**Cost: this should be cheaper than today.** The draw count per frame is about the same (one rect per step
and mark). Fill area drops, because the feathered glow quads (each a box gradient several times the size of
its shape) are gone, and flat fills use NanoVG's cheapest shader path. That matters most under llvmpipe,
which is fill-bound. The large NOW block is a single rect. The lane layer cache (`kit/layer.hpp`) still
fits: only the playhead frames, the sounding trig and the meters change per frame.

## Risks and weaknesses

- **Dominant paper field.** The hand readout in the header is the brightest thing on the screen. While a
  Q-Link is turned, that is right. At rest it must fall back to something quieter (the next-action prompt
  on ground), or it will shout.
- **Grey lanes and the pad mapping.** Grey lanes lose the at-a-glance "which lane is which hue" that the
  pads teach. The bullets carry it, but a player used to coloured trigs may find PERFORM colder. A middle
  path is trigs in the track hue at about 45 % lightness, at the cost of some calm.
- **Pattern colours versus state colours.** Pattern colours come from the track palette, so a pattern
  coloured amber (BUILD) sits next to the amber NEXT state. Either reserve amber-like hues from pattern
  colours, or rely on the outline form (a pending item is always an outline or band, never a tile fill).
- **Wide type is wide.** Archivo Expanded at 80 px fits about 7 characters in the NOW block, but the
  pattern names allow more, so long names need a step-down size or the Bold cut. Track names stay in the
  normal width for that reason.
- **Hard edges at 1 m in the dark.** Hard edges at 1 m in a dark room have not been tested on the panel.
  Flat paper on ink is high-contrast, but the large NOW block may bloom on the Force's LCD, so check its
  brightness on the device.
- **The STEP lock lanes still don't line up with the steps.** They have 32 columns under a 2 x 16 grid,
  inherited and unchanged.
- The mocks are HTML; the OLED font in particular is only indicative.

## Files

`gfx.css` (tokens, font faces), `gfx.js` (data, primitives, header, strip, pictograms), `perform.html`,
`step.html`, `oled.html`, `fonts/` (5 TTFs, 2 OFL texts, `make_fonts.py`).
