# Spike: ui-look

**Question.** What should a high-end look for the KERN screen (1280 x 800 touch, logical landscape) be,
so that it reads from a metre away in a dark room and still maps 1:1 onto kern-ui's NanoVG renderer?

**Answer (2026-12-12, waiting for the owner's OK).** "Graphite & Light": matte graphite surfaces that
separate by elevation instead of borders, and light that appears only where sound is. Mock screens of
PERFORM, STEP, MIXER and NAVIGATE plus a direction board, as HTML rendered by headless Chrome.
Renders: `/mnt/project-files/kern/screens/look/look-*.png`. Workflow inputs: doc
[10](../../docs/concept/10-force-workflow-study.md) (NAVIGATE as overview with the pad window, launch
quantize in the header, pending marks in amber).

Throwaway: the HTML is not the implementation. kern-ui keeps NanoVG; the mocks only use effects that
NanoVG has (linear, radial and box gradients, rounded rects, strokes, font blur for text glow).

```sh
npm i playwright   # or point PLAYWRIGHT at an install
CHROME=/usr/bin/google-chrome node spikes/ui-look/shot.js OUT_DIR perform step mixer navigate board
```

## Direction

**Surfaces.** Four levels: ground #08090B (vertical vignette from #12161C at the top), recess #0A0C0F
(empty slots, meter tracks; inner shadow), slab #121519 (lanes, cards; 1 px top sheen at 6 % white,
soft shadow 10/28 px), float #1A1E24 (knob card, menus, held-step card; shadow 24/60 px). No outlines
for hierarchy; a 1-2 px outline means state (amber pending, white held).

**Light means sound.** Only what plays or is live emits light: a trig, a playing pattern, a hot meter,
the playhead. Glow is additive light under the shape (`nvgBoxGradient` with feather), never a border.
Everything at rest is matte. This keeps the track hues meaningful at a glance and keeps the frame
cheap: glows exist only around the few moving things.

**Accents.** Track hue = identity (ipc/palette.hpp, unchanged, pads = screen). State is brightness
(08 §6): off (recess), content (hue at ~30 %), playing (hue gradient with sheen), trig (white-hot core
fading into the hue, glow). White = the hand (held step, touched control, the pad window). Amber
#FFB020 = will happen (queued pattern, pending mute/solo, launch quantize). Red #FF2D2D = record and
delete only. Scene A #7FB2FF, scene B #FFA94D.

**Type.** Inter for words, JetBrains Mono for numbers (tabular), both already in `assets/fonts/`.
Six sizes: 52 (NOW pattern), 34 (tempo), 22 (values), 18 (track names), 13 (tabs, buttons), 11 caps
+12 % tracking (labels). Text: #EEF0F3, #9AA3AE, #5E6772, #3A414A.

**Grid.** Header 56 px, main 632 px, Q-Link strip 112 px; 16 px margins; radii 4 (steps), 8-12
(controls), 14-16 (slabs). Beat groups of four steps with a wider gap; a step ruler above the lanes.

**Motion.** Light decays, objects spring. Light (trig flash, landing burst, meter release) fades
exponentially; cards, pages and cells move on critically damped springs, retargetable mid-flight. Only
a confirmation overshoots (the pattern landing in NOW, a held step lifting). The motion table in
`kern/ui/DESIGN.md` stays; its timings are unchanged.

## What the mocks change against the current UI

| Area | Change |
|---|---|
| All | Graphite surfaces with elevation; off steps recessed instead of flat grey; glow only on sound |
| Header | NAVIGATE tab; launch quantize chip (`Q 1 BAR`, doc 10 §3 item 1); tempo with soft glow |
| PERFORM | Step ruler; playhead as a beam per lane; trig cells white-hot; length boundary tick; pattern tiles 2 x 4 with readable names and a NEXT tag; NOW card with the pattern colour wash; scenes card with a cap-style crossfader |
| STEP | 2 x 16 large cells with note, velocity fill, probability (dotted outline), condition and lock markers; held step lifted with a white ring; held-step card as a float; lock lanes as automation lanes; strip band inverted (LOCK · STEP 09) |
| MIXER | Channel strips as slabs with a hue cap that glows with level; console dB scale shared with the master; Q-Link address band across the eight faders; fader caps as light metal |
| NAVIGATE | New page: tracks x patterns matrix with step-density cells, the pad window as a white frame, NOW column lit, NEXT amber; pad preview and arrow hints in the strip area |

## Open for implementation

- Dotted outlines (probability) need dots along the rounded rect; NanoVG has no dashed stroke.
- STEP lock lanes are 32 columns under a 2 x 16 grid, so they do not align with the cells; align them
  per row (two 16-column lanes) or accept it.
- Cost: glows add draws only where light is; the lane layer cache (`kit/layer.hpp`) keeps the matte
  content. Check draws per frame under llvmpipe against the 4.3 ms baseline (DESIGN.md, Performance).

## Storyboard: the live set flow

**Question.** What does the player see at the moments of a live set where the flow is least clear today
(doc [11](../../docs/concept/11-live-set-flow.md))? **Answer (2026-12-12).** Seven frames, each the screen and,
below it, the panel (pads, launch column, the LEDs that matter, the eight OLEDs) with the hands' action; they
mock the proposed fixes of 11 §4 on the built look, so they are proposals, not the current screen.

| PNG | Moment | 11 §4 |
|---|---|---|
| `flow-1-start.png` | After power-on: the start card names the project, its saved state and what PLAY starts | 10, 5 |
| `flow-2-cancel.png` | A queued pattern cancelled by a second tap: NEXT struck through, a toast | 6 |
| `flow-3-delete.png` | DELETE + the playing pattern: armed, the second press clears | 2 |
| `flow-4-saved.png` | SHIFT + touch Q1: a live sound back to the value saved | 8 |
| `flow-5-next-project.png` | The next project queued for bar 33 while the current one plays | 1 |
| `flow-6-end.png` | STOP ALL waiting for the line, with its cancel; unsaved edits marked | 6, 5 |
| `flow-7-restart.png` | After an engine crash: the autosave reopened, PLAY resumes | 9 |

Files: `flow/flow.js` (header with the proposed project line, PERFORM lanes and right column, the strip with
its next-action prompt, toasts, the panel band) on top of `base.css` and `common.js`; one HTML file per frame.
Render (1280 x 1040):

```sh
PLAYWRIGHT=/opt/node-tools/node_modules/playwright CHROME=/usr/bin/google-chrome PREFIX=flow- H=1040 \
  node spikes/ui-look/shot.js OUT_DIR flow/1-start flow/2-cancel flow/3-delete flow/4-saved \
  flow/5-next-project flow/6-end flow/7-restart
```

The panel band cannot animate: a ring round a pad means it pulses or flashes, a striped LED bar means the
LED blinks.
