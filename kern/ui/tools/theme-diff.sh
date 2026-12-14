#!/bin/sh
# Pixel comparison of two kern-ui builds (or one build under two themes): renders the screens.sh
# gallery plus a grid of --demo scenes (every page, rotated, OLED mirror, frame runs) with each and
# counts differing pixels per image (ImageMagick compare -metric AE).
#   kern/ui/tools/theme-diff.sh UI_A UI_B [OUT_DIR] [-- extra args for B, e.g. --theme FILE]
# Exit status 1 if any image differs.
set -eu
A=$1; B=$2; shift 2
OUT=/tmp/kern-theme-diff
if [ $# -gt 0 ] && [ "$1" != "--" ]; then OUT=$1; shift; fi
[ $# -gt 0 ] && [ "$1" = "--" ] && shift
BARGS="$*"
HERE=$(dirname "$0")
rm -rf "$OUT"; mkdir -p "$OUT/a" "$OUT/b"

scenes() {   # dir binary [args]
    d=$1; ui=$2; shift 2
    for t in 0.4 2.1 3.5 6.5 12.97 14.6 15.5 19.2 25 32.5 35.5 43 45 52 60.5; do
        "$ui" --demo --screenshot "$d/demo-$t.png" --at "$t" "$@" >/dev/null
    done
    for p in perform step sound mixer chain; do
        "$ui" --demo --page "$p" --screenshot "$d/page-$p.png" --at 9 "$@" >/dev/null
    done
    "$ui" --demo --oled --screenshot "$d/oled.png" --at 14.6 "$@" >/dev/null
    "$ui" --demo --rotate 90 --screenshot "$d/rot90.png" --at 44 "$@" >/dev/null
    mkdir -p "$d/run"
    "$ui" --demo --frames "$d/run" 90 --at 21.9 "$@" >/dev/null
}
# screens.sh takes no extra args; with BARGS (a theme) only the scene grid is compared.
scenes "$OUT/a" "$A"
# shellcheck disable=SC2086
scenes "$OUT/b" "$B" $BARGS
if [ -z "$BARGS" ]; then
    sh "$HERE/screens.sh" "$OUT/a/screens/" "$A" >/dev/null
    sh "$HERE/screens.sh" "$OUT/b/screens/" "$B" >/dev/null
fi
n=0; bad=0
for f in $(cd "$OUT/a" && find . -name '*.png' | sort); do
    n=$((n + 1))
    ae=$(compare -metric AE "$OUT/a/$f" "$OUT/b/$f" null: 2>&1 || true)
    if [ "$ae" != "0" ]; then echo "DIFF $f: $ae px"; bad=$((bad + 1)); fi
done
g=""
[ -f "$OUT/a/screens/ui-30-demo-loop.gif" ] && { cmp -s "$OUT/a/screens/ui-30-demo-loop.gif" "$OUT/b/screens/ui-30-demo-loop.gif" && g=" (GIF identical)" || { g=" (GIF differs)"; bad=$((bad + 1)); }; }
echo "$n images compared, $bad differ$g"
[ $bad = 0 ]
