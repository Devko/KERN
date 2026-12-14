#!/bin/sh
# The MENU page tabs (BACKLOG UI36, ui/app/menu_tabs.cpp) against the REAL engine (null audio,
# offscreen): MENU opens PROJECTS with the tabs; a touch on SETTINGS, SET LIST, FIND (the panel's own
# pad presses); then the panel's pad 3 and pad 5 with the tabs following; PROJECTS pinned from the
# KERN mark with a tap on SETTINGS (MENU is pressed first); and a touch on the tab already up (does nothing).
# Tab x (logical): PROJECTS 120, SET LIST 360, SETTINGS 600, FIND 840 at y 80.
#   kern/ui/tools/menutabs-gallery.sh [OUT_DIR] [BUILD_DIR]
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:-/mnt/project-files/kern/screens/menu-tabs/}
BUILD=${2:-$HERE/../../build/desktop-gcc}
DATA=$(mktemp -d)
TMP=$(mktemp -d)
mkdir -p "$OUT"
ENGINE=
start() {
    KERN_AUDIO=null "$BUILD/kern-engine" --data "$DATA" >>"$TMP/engine.log" 2>&1 &
    ENGINE=$!
    sleep 1
}
stop() { kill "$ENGINE" 2>/dev/null; wait "$ENGINE" 2>/dev/null || true; }
trap 'stop; rm -rf "$DATA" "$TMP"' EXIT
run() {
    printf '%s\n' "$1" | sed "s|TMP/|$TMP/|g" >"$TMP/s.txt"
    shift
    "$BUILD/kern-ui" --script "$TMP/s.txt" "$@"
}
start
# 1. MENU, then a touch on each tab in turn (SETTINGS at 1.2, SET LIST at 2.2, FIND at 3.2, PROJECTS at 4.2).
run '0.3 tap menu
1.0 shot TMP/tabs-1-projects.png
1.9 shot TMP/tabs-2-settings.png
2.9 shot TMP/tabs-3-setlist.png
3.9 shot TMP/tabs-4-find.png
4.9 shot TMP/tabs-5-projects.png' --touch 600,80,1.2,1.3 --touch 360,80,2.2,2.3 --touch 840,80,3.2,3.3 --touch 120,80,4.2,4.3
# 2. The panel's pads, the tabs following; then MENU again.
run '0.3 tap menu
0.6 press pad2 100
0.65 release pad2
1.2 shot TMP/tabs-6-pad3-settings.png
1.4 press pad4 100
1.45 release pad4
2.0 shot TMP/tabs-7-pad5-setlist.png
2.2 tap menu'
# 3. PROJECTS pinned from the KERN mark while the panel is on PERFORM: a tap on SETTINGS presses MENU first.
run '1.3 shot TMP/tabs-8-pinned-projects.png
2.5 shot TMP/tabs-9-after-settings.png' --touch 40,28,0.5,0.6 --touch 600,80,1.8,1.9
stop
cp "$TMP"/tabs-*.png "$OUT"
ls -la "$OUT"
