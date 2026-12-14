#!/bin/sh
# Screens of kern-ui attached to the REAL engine (not the demo): starts kern-engine with the null
# audio device and the factory project, drives it with kern-ui --script (live-gallery.txt: PLAY,
# Q-Link touches, a queued pattern, a held step through its pad, MIXER pages, REC, a second bank,
# EDIT), then a screen-touch hold on another lane and the OLED mirror. Offscreen, no X needed.
#   kern/ui/tools/live-gallery.sh [OUT_DIR] [BUILD_DIR]
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:-/mnt/project-files/kern/screens/}
BUILD=${2:-$HERE/../../build/desktop-gcc}
DATA=$(mktemp -d)
TMP=$(mktemp -d)
mkdir -p "$OUT"
KERN_AUDIO=null "$BUILD/kern-engine" --data "$DATA" --factory >"$TMP/engine.log" 2>&1 &
ENGINE=$!
trap 'kill $ENGINE 2>/dev/null; wait $ENGINE 2>/dev/null; rm -rf "$DATA" "$TMP"' EXIT
sleep 1
sed "s|OUT/|$TMP/|" "$HERE/live-gallery.txt" >"$TMP/live.txt"
"$BUILD/kern-ui" --script "$TMP/live.txt"
# A long press on step 9 of the HAT lane (not selected): TRACK SELECT, then its pad held (G1),
# Q1 turned = a lock, all through ui_controls like the panel.
printf '2.8 turn q1 5\n3.0 shot %s/ui-live-12-screen-hold-other-lane.png\n' "$TMP" >"$TMP/touch.txt"
"$BUILD/kern-ui" --script "$TMP/touch.txt" --touch 367,245,2.0,3.6
printf '1.4 touch q2\n1.5 turn q2 3\n1.8 shot %s/ui-live-13-oled-mirror.png\n' "$TMP" >"$TMP/oled.txt"
"$BUILD/kern-ui" --script "$TMP/oled.txt" --oled
# Live pass 2 on a fresh engine: names, lock lanes from screen-held steps, scene marks, the click
# page, then CLIP; kern-vsurface photographs the panel while the engine stays in CLIP.
kill $ENGINE 2>/dev/null; wait $ENGINE 2>/dev/null || true
rm -rf "$DATA"; DATA=$(mktemp -d)
KERN_AUDIO=null "$BUILD/kern-engine" --data "$DATA" --factory >"$TMP/engine2.log" 2>&1 &
ENGINE=$!
sleep 1
sed "s|OUT/|$TMP/|" "$HERE/live-gallery-2x.txt" >"$TMP/live2.txt"
"$BUILD/kern-ui" --script "$TMP/live2.txt"
if command -v xvfb-run >/dev/null; then
    xvfb-run -a -s "-screen 0 1600x1100x24" "$BUILD/kern-vsurface" --screenshot "$TMP/vsurface-live-clip.png" >/dev/null 2>&1 || true
    [ -f "$TMP/vsurface-live-clip.png" ] && cp "$TMP/vsurface-live-clip.png" "$OUT"
fi
# Performance depth on a fresh engine: STEP conditions / retrigs / micro, the held step on the
# TRIG bank, ARP, the CHAIN page advancing and jumping, SHIFT overlays; then the pattern sheet
# with scripted fingers (long press A5, "Name and colour", F I L L 1, DONE).
kill $ENGINE 2>/dev/null; wait $ENGINE 2>/dev/null || true
rm -rf "$DATA"; DATA=$(mktemp -d)
KERN_AUDIO=null "$BUILD/kern-engine" --data "$DATA" --factory >"$TMP/engine3.log" 2>&1 &
ENGINE=$!
sleep 1
sed "s|OUT/|$TMP/|" "$HERE/live-gallery-3x.txt" >"$TMP/live3.txt"
"$BUILD/kern-ui" --script "$TMP/live3.txt"
sed "s|OUT/|$TMP/|" "$HERE/live-gallery-3x-name.txt" >"$TMP/live3n.txt"
"$BUILD/kern-ui" --script "$TMP/live3n.txt" --touch 734,457,1.0,1.7 --touch 734,692,2.0,2.05 \
    --touch 481,636,2.4,2.45 --touch 905,548,2.7,2.75 --touch 1011,636,3.0,3.05 --touch 1011,636,3.3,3.35 \
    --touch 163,460,3.6,3.65 --touch 1171,246,4.0,4.05
cp "$TMP"/ui-live-*.png "$OUT"
ls -la "$OUT" | grep -E " (ui-live-|vsurface-live-clip)"
