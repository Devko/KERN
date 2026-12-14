#!/bin/sh
# The pad map (BACKLOG UI22, ui/app/pad_overlay.cpp) against the REAL engine (null audio,
# offscreen): MENU's PROJECTS, SET LIST and SETTINGS pages, MASTER with a kill held and SHIFT held,
# RESAMPLE's page, CLIP pinned by a tap on the header's MODE cell, and the SET LIST page with DELETE
# held. Five projects and a set list of four (one missing), made as setlist-gallery.sh makes them.
#   kern/ui/tools/padmap-gallery.sh [OUT_DIR] [BUILD_DIR]
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:-/mnt/project-files/kern/screens/padmap/}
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
run() {   # run SCRIPT_TEXT [kern-ui args]: the script's TMP/ is this run's folder
    printf '%s\n' "$1" | sed "s|TMP/|$TMP/|g" >"$TMP/s.txt"
    shift
    "$BUILD/kern-ui" --script "$TMP/s.txt" "$@"
}

# 1. Five projects, each with its own pattern colour.
start
run '0.3 tap save
0.6 cmd patcolour a=0 b=9
0.9 press shift
0.95 tap save
1.1 release shift
1.3 cmd patcolour a=0 b=2
1.6 press shift
1.65 tap save
1.8 release shift
2.0 cmd patcolour a=0 b=13
2.3 press shift
2.35 tap save
2.5 release shift
2.7 cmd patcolour a=0 b=6
3.0 press shift
3.05 tap save
3.2 release shift
3.5 shot TMP/unused.png'
stop
P="$DATA/Projects"
mv "$P/PROJECT 01" "$P/WAREHOUSE 4AM"
mv "$P/PROJECT 02" "$P/NIGHT DRIVE"
mv "$P/PROJECT 03" "$P/ACID TEST"
mv "$P/PROJECT 04" "$P/SUNDAY DUB"
mv "$P/PROJECT 05" "$P/LIVE SET 12-12"
cat >"$DATA/setlist.txt" <<'SET'
WAREHOUSE 4AM
NIGHT DRIVE
OLD JAM 2019
LIVE SET 12-12
SET
sed -i 's/^project=.*/project=LIVE SET 12-12/; s/^dirty=.*/dirty=0/' "$DATA/session.cfg"

start
# 2. MENU: PROJECTS (the map comes by itself), SET LIST (pad 5), SETTINGS (pad 3).
run '0.3 tap menu
0.6 turn jog 1
1.2 shot TMP/padmap-1-menu-projects.png
1.4 press pad4 100
1.45 release pad4
2.2 shot TMP/padmap-2-menu-setlist.png
2.4 press delete
3.0 shot TMP/padmap-3-menu-setlist-delete.png
3.1 release delete
3.3 press pad2 100
3.35 release pad2
4.0 shot TMP/padmap-4-menu-settings.png
4.2 tap menu'
# 3. MASTER: playing, a kill held, an effect latched (SHIFT + pad); then SHIFT held.
run '0.2 tap play
0.4 tap master
0.6 press shift
0.65 press pad8 100
0.7 release pad8
0.75 release shift
0.9 press pad0 100
1.4 shot TMP/padmap-5-master.png
1.5 release pad0
1.7 press shift
2.4 shot TMP/padmap-6-master-shift.png
2.5 release shift
2.7 press shift
2.75 tap master
2.8 release shift
3.5 shot TMP/padmap-7-resample.png
3.7 press shift
3.75 tap master
3.8 release shift
3.9 tap stop'
# 4. CLIP: no map by itself (a playing page); a tap on the header's MODE cell pins it.
run '0.3 tap clip
0.6 shot TMP/padmap-8-clip-none.png
1.4 shot TMP/padmap-9-clip-pinned.png' --touch 240,28,0.8,0.85
stop
cp "$TMP"/padmap-*.png "$OUT"
ls -la "$OUT" | grep "padmap-"
