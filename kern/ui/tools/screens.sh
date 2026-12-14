#!/bin/sh
# Renders the KERN UI gallery from the demo: every page, motion moments as frame strips, a short
# animated GIF, and the rotated (Force) framebuffer. Offscreen (SDL offscreen + EGL), no X needed.
#   kern/ui/tools/screens.sh [OUT_DIR] [KERN_UI_BINARY]
# Needs ImageMagick (montage) for the strips and ffmpeg for the GIF; skips those if missing.
set -eu
OUT=${1:-/mnt/project-files/kern/screens/}
UI=${2:-$(dirname "$0")/../../build/desktop-gcc/kern-ui}
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
mkdir -p "$OUT"

shot() {   # name seconds [args]
    n=$1; t=$2; shift 2
    "$UI" --demo --screenshot "$TMP/$n.png" --at "$t" "$@" >/dev/null
    cp "$TMP/$n.png" "$OUT/ui-$n.png"
}
strip() {  # name seconds count step [args]: frames t, t+step/60, ... in one image
    n=$1; t=$2; c=$3; s=$4; shift 4
    mkdir -p "$TMP/$n"
    "$UI" --demo --frames "$TMP/$n" $((c * s)) --at "$t" "$@" >/dev/null
    files=""
    i=0
    while [ $i -lt $c ]; do files="$files $(printf "$TMP/$n/frame_%04d.png" $((i * s)))"; i=$((i + 1)); done
    if command -v montage >/dev/null; then
        # shellcheck disable=SC2086
        montage $files -tile 2x -geometry 640x400+6+6 -background "#202226" "$OUT/ui-$n.png"
    fi
}

# Pages.
shot 01-perform 3.5
shot 02-perform-held-step-lock 14.6
shot 03-step 35.5
shot 04-sound 43
shot 05-mixer 25
shot 06-shift-overlay 19.2
shot 07-perform-scene-morph 52
shot 08-perform-xyfx 60.5
shot 09-sound-bank-change 45
shot 11-chain 32.5 --page chain
# The pattern sheet: long press A2, "Name and colour", DELETE x3, U N D.
shot 12-pattern-sheet 4.12 --page perform --touch 953,316,1.0,1.7 --touch 900,497,2.0,2.05 \
    --touch 1110,724,2.5,2.55 --touch 1110,724,2.8,2.85 --touch 1110,724,3.1,3.15 --touch 799,548,3.4,3.45 \
    --touch 658,724,3.7,3.75 --touch 375,636,4.0,4.05
shot 10-force-rotate-270 14.6 --rotate 270
# Motion moments (frame strips, 2 columns, time runs left to right, top to bottom).
strip 20-motion-qlink-touch 1.95 6 3          # Q-Link 1 touched: cell rises, callout grows, others dim
strip 21-motion-page-slide 21.98 6 2          # PERFORM -> MIXER slide
strip 22-motion-pattern-lands 15.43 6 3       # A1 -> A2 at the bar: lands 1.14 -> 1
strip 23-motion-mute-fade 6.47 4 2            # HAT OP mutes: 80 ms fade
strip 24-motion-held-step 12.95 6 3           # step 9 held: lifts, strip inverts
strip 25-motion-playhead 3.0 6 2              # sub-step smooth playhead and trig flashes
strip 26-motion-bank-rows 44.75 6 3           # KNOBS on SOUND: rows re-proportion
# A short loop as GIF (half resolution, 30 fps).
if command -v ffmpeg >/dev/null; then
    mkdir -p "$TMP/gif"
    "$UI" --demo --frames "$TMP/gif" 240 --at 12.5 >/dev/null
    ffmpeg -loglevel error -y -framerate 60 -i "$TMP/gif/frame_%04d.png" \
        -vf "fps=30,scale=640:-1:flags=lanczos,split[a][b];[a]palettegen=max_colors=128[p];[b][p]paletteuse=dither=bayer" \
        "$TMP/demo.gif"
    cp "$TMP/demo.gif" "$OUT/ui-30-demo-loop.gif"
fi
ls -la "$OUT" | grep " ui-"
