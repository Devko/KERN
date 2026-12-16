# KERN on a seven-inch panel

Start with **Graphite** on the current layout. The selected track, playhead and quiet labels survive a quick glance. Try the **Signal** countdown above the grid when judging the next launch. Keep the **Ivory** study for a daylight comparison before deciding which treatments deserve a device test.

These are desktop studies. The shipping default, controls, card and audio engine stay unchanged. These theme files are named within this directory only. Use explicit paths to avoid confusing Graphite with an existing theme of the same name.

## Two comparisons

1. **Native frames** isolate the token changes on the same six scenes using the desktop KERN renderer. Look at M/S, track names, held-step labels, NEXT, current pattern and Q-Link numbers. Several native labels are still very small. A palette cannot recover area or change a hit box.
2. **Interactive sketches** use KERN's typefaces and a fictional eight-track set. The three PERFORM pages differ in layout. STEP, SOUND, MIXER, SAMPLER, BROWSER and XY share geometry to isolate the palette. Try the controls described below the frame, switch direction with 1–3 and move between screens with the arrows. The clock moves a simulated playhead. The numbers, instruments, queue and meters are illustrative and there is no audio. The sketches omit some native actions and state, including parts of solo, bank, recording and live controls. They do not authorize losing any of these in implementation.

|Study|What changes|What could go wrong|
|---|---|---|
|Graphite|Slate black, cool white labels, mint playback. Current and queued patterns share a right column. A white playhead crosses saturated hits.|Extra width for the next launch competes with pattern length and mute/solo targets.|
|Signal|Near black, lime transport, amber countdown, horizontal launch strip, wider steps.|Strong saturation competes with track identity. The launch strip costs vertical room. Verify long names and bank controls.|
|Ivory|Warm paper, dark teal playback, bounded pads, darker labels and beat groups.|Screen glow on stage and low contrast of some inherited colors on light backgrounds. Check overlays, meters and disabled states individually.|

## Design rules to test

- **Hierarchy.** Give the playing pattern, active track, active recording mode and next transition fixed anchors. Keep the action and beat countdown adjacent. Label NEXT REC separately from the active REPLACE, OVERDUB or ERASE state. Show the effective destination, including pinned tracks. Keep meters and CPU secondary.
- **Color.** Reserve red for record, clipping and destructive warnings, amber for pending actions, mint for playing, blue for audition and violet for XY. Keep track identity on the edge and on notes. The native renderer still owns its generated track colors. A label plus fill, underline or outline conveys each state without hue. Distinguish an edit cursor from queued amber in production.
- **Contrast.** The default faint token #48443D against #12110F is about 1.95 to 1. The proposed faint foreground on each base measures 8.56 for Graphite, 11.48 for Signal and 5.68 for Ivory using sRGB relative luminance. These ratios cover those pairs alone. Check actual compositing and overlays. Retain faint rules for decoration and use stronger ink for any readable label.
- **Geometry.** Work at 1280 × 800. The sketches reserve 72 px for transport and 154 for the eight aligned 160 px encoder cells. Use 8 px spacing increments, 16–24 px page gutters, 16 px B612 Mono annotations and 22–32 px Barlow Condensed labels. Test the smallest captions at playing distance. Trial 56 px minimum hit areas for stand-alone actions and larger separated targets for destructive neighbors. Dense pads and the Signal rows need physical error-rate checks before any layout changes.
- **Interaction.** A tap establishes a target. A release must never silently select a different row or project. Keep note-off on the sounding track. Show the same target on touch, wheel, LEDs and OLED. Keep SHIFT alternatives discoverable and provide an exit that leaves the musical state alone. Preserve the eight encoders and printed Force panel order.
- **Musical feedback.** In STEP distinguish velocity, gate and locks from the transport. In SOUND draw the parameter response next to its values. In MIXER show muted versus low level, peak and selection independently. In SAMPLER distinguish slice bounds from the playback cursor. In BROWSER separate a reversible preview from a pending assignment. In XY show axis values and latch state even at the edge.

## Build the standalone comparison

Run from the repository root in a POSIX shell with Node, a local desktop kern-ui build and its usual SDL environment. Set KERN_UI to the absolute path of that executable. The native gallery is optional. No card files or installed content are needed.

```sh
d=docs/reviews/refinement/design
out=$(mktemp -d)
node "$d/themes.cjs"
export KERN_UI_ASSETS="$PWD/kern/ui/assets"
sh "$d/render.sh" "$KERN_UI" "$out"
node "$d/build.cjs" "$out/KERN-design.html" "$out"
echo "$out/KERN-design.html"
```

For the sketches alone, omit render.sh and the last argument to build.cjs. Open the HTML locally. The builder embeds fonts with their licenses and any requested screenshots. Keep generated files outside the source tree. With Playwright resolvable by Node, run `node "$d/verify.cjs" "$out/KERN-design.html" "$out"` to save the 21 concept frames and check navigation. Set CHROME to use an installed Chromium executable.

## Adoption gates

1. Compare the native default and Graphite on the same set. Check the smallest values, maximum names and overlays, including missing media, busy states and modal warnings.
2. Put the Signal countdown in a single PERFORM prototype with all current functions available. Use a fixed test script to compare time to identify the queued target, accidental touches and missed launches. Try stopped, playing, external clock, replace, overdub and erase.
3. On an approved test unit check dark and daylight conditions, reach over the pad grid, glare, encoder alignment, color differences between LCD and LEDs, render time and audio deadlines. Record evidence before changing the default or the bindings.
