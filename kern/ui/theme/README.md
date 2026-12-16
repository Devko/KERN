# kern-ui theme layer

Every visual decision kern-ui makes is a token here: colours (the sixteen track colours too),
type faces, sizes and tracking, radii, stroke widths, glow shape, springs, decays, easing and the
main layout metrics. Pages (`ui/app`) and the kit (`ui/kit`) read tokens only; a test fails when a
literal colour, type size, radius, stroke, glow, spring or decay appears in `ui/app`.

| File | What it is |
|---|---|
| `tokens.def` | The token list (X-macro): field, key, default, what it changes. The single source. |
| `theme.hpp/.cpp` | `Theme`, the live `T`, the `.theme` parser and writer. |
| `default.theme` | The built-in theme as a file (generated, identical to the compiled defaults): the instrument panel. |
| `graphite.theme` | SETTINGS > SCREEN > GRAPHITE. Neutral panel, brighter legends and beat divisions. |
| `graphite-light.theme` | Graphite & Light (rounds 1 and 2), every key; `look.panel = 0`. |
| `stage.theme` | Example: high-contrast stage variant of Graphite & Light (`base = graphite-light.theme`). |
| `classic.theme` | The look before Graphite & Light, every key at its old value (`base = graphite-light.theme`). |
| `lint-allow.txt` | `ui/app` files the token lint still skips (pages not yet on tokens). |
| `../tools/theme-diff.sh` | Pixel comparison of two builds, or of one build under two themes. |

## Trying a theme live (designer loop)

```sh
cd kern && make                                    # once
cp ui/theme/default.theme /tmp/my.theme            # or start from stage.theme
build/desktop-gcc/kern-ui --demo --theme /tmp/my.theme
# edit /tmp/my.theme in any editor and save: the window restyles within ~0.25 s
```

- The desktop app watches the theme file (mtime, 4x a second) and reloads it on save; **F10**
  forces a reload (F5 is the XY FX button in the desktop key map). A reload builds a fresh UI under
  the new theme and hands it the old one's state (page, held steps, data), so layout, springs and
  cached layers all follow without a restart and the splash does not replay.
- A file only needs the keys it changes; everything else keeps the built-in value. Unknown keys and
  bad values are reported on stderr with their line and skipped (the rest still applies).
- Without `--theme`, kern-ui looks for `$KERN_UI_THEME`, then `default.theme` next to the binary,
  `../share/theme/default.theme` (card layout) and the source tree; none found = built-in theme.
- Stills without a window: `kern-ui --demo --theme my.theme --screenshot out.png --at 14.6`
  (any `--demo` time or `--page`, see `tools/screens.sh` for the gallery moments).
- `kern-ui --theme-dump FILE` writes the built-in theme (regenerates `default.theme` after
  `tokens.def` changed; `test_ui_theme` fails until it is regenerated).

Format: `key = value  # comment`. A line `base = other.theme` (a path relative to the file) applies
that theme first, so a file lists only what differs from it. Colours `#RRGGBB` or `#RRGGBB/alpha` (the alpha multiplies
whatever alpha the drawing asks for), numbers in logical px or seconds, springs `omega zeta`
(rad/s and damping; zeta 1 = no overshoot, settles in about 6.6 / omega s), easing one of
`linear out_cubic in_out_cubic out_expo out_back`, fonts a file name in `ui/assets/fonts`.

## The instrument panel (the default since round 3, 2026-12-12)

Flat, ruled, one ink on a warm near-black ground (`spikes/ui-look-2/panel/README.md`,
`../DESIGN.md` "Visual language"). The "look" tokens:

- `look.panel` 1 switches the kit's Graphite & Light helpers to flat marks and the header, knob
  card and strip (and restyled pages) to their panel layout (`panel_look()` in code).
- `colour.field`, `colour.field_beat`, `colour.rule`, `colour.rule_faint`: printed fields and the
  two rule weights; the ink tiers are `colour.text .. faint`, reversed cells `colour.invert` with
  `colour.ink` type; `colour.queue` amber = queued / pending (frames, type), `colour.rec`
  vermilion = record and delete.
- `colour.id.chroma`, `light_min`, `light_max`: the screen prints the pads' track colours at this
  saturation cap and lightness range (derived, `T.id`); 1 / 0 / 1 = the pads' colours.
- `light.glow` scales every additive glow (0 = none); `elev.slab_rule` the rule round slabs and
  floating cards; `light.beam_core` the playhead line.
- `layout.grid.unit` 8 / `layout.grid.module` 80, `stroke.rule` / `stroke.rule_heavy`,
  `layout.hand.*` (crop marks), `layout.pending.inset`, `layout.scale.*` (engraved scales),
  `layout.reg_arm`, `layout.lamp_r`, `layout.hatch.gap`, `type.cap_h` (text set by its cap top),
  `type.size.legend` / `40` / `64` / `96`.
- Faces: `font.sans*` words (Barlow Condensed TF), `font.mono_bold` numerals (Barlow Condensed TF
  SemiBold, tabular), `font.mono` / `font.fine_bold` fine-print digits (B612 Mono), `font.legend`
  legends (Gfx::label). Files in `ui/assets/fonts` with their OFL texts.

Radii are 0 and the elevation and light strengths (`elev.*`, `light.lit` / `hot` / `beam_*`) are 0,
so anything not yet restyled already draws flat.

## Graphite & Light (`graphite-light.theme`)

Matte graphite surfaces separated by elevation, light only where sound is (`spikes/ui-look`).
The kit draws it with `Gfx::ground`, `slab`, `float_panel`, `recess`, `sheen`, `lit`, `hot`, `beam`
and `label`, all tuned by the "elevation and light" tokens (`elev.*`, `light.*`, `colour.slab_*`,
`colour.float_*`, `colour.recess`, `colour.ground_hi`, `type.tracking.label`). `graphite-light.theme`
lists every key, so a token added later takes the panel's default there until a line is added for
it (add one whenever a new token would change how Graphite & Light looks). Proof: the 30 demo
shots (PERFORM, STEP, SOUND, MIXER, CHAIN at 3.5, 14.6, 25, 35.5, 52, 60.5 s) under
`--theme graphite-light.theme` are pixel-identical (AE 0) to the round 2 build.

## Which token changes what

`default.theme` lists every key with a one-line note of where it shows; the families:

- **`colour.*` text** — `text`, `text2`, `text3`, `faint` are the four text tiers; `ink` is dark
  text on bright fills (chips, inverted cells); `tempo` the BPM digits.
- **`colour.*` surfaces** — `bg` behind everything; `surface` / `surface_alt` / `surface_hi` the
  panel elevations; `well` and `scope_bg` sunken areas; `line`, `cell`, `chip`, `groove`, `tick`,
  `track_off` the small structure. Selected things mix a surface with the track colour, so the
  surface sets how far a selection can lift.
- **`colour.*` lanes and steps** — `step_cell` / `step_off` / `step_cur` (PERFORM),
  `step_bg_0..2` (STEP page), `lane_tint` (selected lane base).
- **`colour.*` light and state** — `light` is every additive glow, the playhead, focus rings and
  handles; `queue` amber means "queued" everywhere; `rec`, `warn`, `cyan` (solo, repeat, select),
  `scene_a` / `scene_b`, `fill`, `xy`, `knob_*` (Q-Link rings on non-track pages); `overlay.*` the
  held-modifier overlays' key caps by tier.
- **`colour.track.0..15`** — the screen side of the track palette (defaults = `ipc/palette.hpp`,
  the pads' table). The pads keep the palette, so changing these breaks "same hue on pad and screen".
  The screen draws them through `colour.id.*` (same hue, capped chroma and lightness).
- **`type.size.N`** — the type scale, named after the default size of the step: `type.size.13` is
  every 13 px label. `type.size.tempo` / `.title` are the BPM digits and overlay titles.
  `type.tracking.<face>` letter spacing per face; `type.fit_min` / `fit_squeeze` how far long names
  shrink. `font.*` the faces.
- **`radius.N`, `stroke.N`, `glow.N`** — the corner, line-width and glow-spread scales, named after
  their default px. `glow.shape.*` sets how all glows fall off (one place, `kit/gfx.cpp`).
- **`motion.spring.*`** — named springs (`nav` page slide, `land` things that land, `ui` the
  default, ...), `motion.pulse.*` beat-pulse and flash decays, `motion.mute_fade` / `mute_ease`,
  `motion.trig_tau`, `motion.toast_s`.
- **`layout.*`** — header and strip height (pages resize between them), page margin, the PERFORM
  columns and lane gap, STEP grid, MIXER rows, CHAIN blocks, sheet keys. Positions inside a widget
  (where a label sits in its cell) stay layout code in the page; these tokens are the frame they
  hang from. Moving the big ones far (e.g. `layout.header_h`) works but has not been tuned.

Adding a token: one line in `tokens.def`, use `T.<field>` in the page, run
`kern-ui --theme-dump kern/ui/theme/default.theme`.

## No-regression proof (the refactor changed no pixel)

`tools/theme-diff.sh` renders the `tools/screens.sh` gallery (11 pages, 7 motion strips, the demo
GIF) plus a grid of `--demo` scenes (15 moments, every page pinned, OLED mirror, rotated, a 90-frame
page-slide run): 131 PNGs and the GIF.

| Compared | Result |
|---|---|
| commit before the theme layer vs. the theme layer (clean worktrees of `abac52f^` and `abac52f`), with `default.theme` loaded | **131 / 131 PNGs pixel-identical (ImageMagick AE = 0), GIF byte-identical** |
| same, against the working tree mid-way | 2 differ (SHIFT overlay, `demo-19.2` and `ui-06`): new SHIFT bindings (SAVE / MASTER / ...) from a concurrent STEP-map commit, i.e. content, not style; gone in the clean comparison above |

Tokens default to the exact literals they replaced (floats round-trip through the file bit for bit,
the glow maths is the same expression), so identity is expected, not approximate.

Frame cost (`--bench 300 --at 4`, 5 alternating runs each, llvmpipe on a shared container): UI
thread CPU 4.75-6.71 ms before, 4.60-6.91 ms after. Tokens are plain loads from one global; nothing
per frame was added.

## Compare Panel and Graphite

Run `python3 ui/tools/panel-proof.py /path/to/kern-ui /tmp/KERN-Graphite.html` from
`kern/` with the desktop renderer and its SDL libraries available. Open the file offline.
Click the screen to swap themes at the same demo time. Left and right move through nine
pages. The stills show layout and contrast. Test timing, glare and touch on the Force.

## The stage example

`stage.theme`: black base, lighter surfaces and step cells so the grid reads under stage light,
brighter second and third text tiers, small type one step up, tighter corners, thicker strokes,
wider glow, saturated accents, slightly snappier navigation. No code change. Shots:
`/mnt/project-files/kern/screens/theme-stage-*.png`.

## Lint

`tests/test_ui_theme.cpp` (in `make test`) scans `ui/app` with comments and strings blanked:
`0xRRGGBB` and `nvgRGB*`, numeric literals in the size / radius / stroke / glow / tracking argument
of the drawing calls, `Spring` initialisers with a numeric omega, `decay()` with a numeric time;
`ui/kit` for colour literals. `0` radius and spacing are allowed (no rounding is not a style).
It also proves itself on a probe file. Files listed in `lint-allow.txt` are skipped and printed.

## Not done / notes

- `ui/app/projects.cpp` (PROJECTS page, written in parallel) still has its own literals; it is in
  `lint-allow.txt` until it moves to tokens (its header already plans `projects.*`).
- `make dist` ships Panel and Graphite under `share/theme/` and the fonts under `share/assets/`.
  Graphite & Light, Classic and Stage are desktop references.
- Alpha factors in drawing code (e.g. a glow at 0.35 of `colour.light`) are relative intensities
  and stay in the pages; the token sets the colour (and, with `/alpha`, scales all its uses).
