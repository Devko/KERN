#!/bin/sh
# The set list (LV23) against the REAL engine (null audio, offscreen): seven projects on the card
# (made as projects-gallery.sh makes them), a KERN-DATA/setlist.txt of eight entries with one that
# names no project (missing), then: MENU's SET LIST page (pad 5) with the jog's cursor; PERFORM with
# the set's quiet line; NEXT (SHIFT + MENU) waiting for the line on PERFORM, in the header and on
# the band; the same on the SET LIST page; the song landed (UNDO's way back, then after an edit the
# set's quiet line); PROJECTS' SET LIST cell; the SHIFT map
# (SHIFT + MENU = NEXT, SHIFT + STOP ALL = the panic); editing the ending on Q1 and touch;
# REMOVE held; the set cleared (empty).
#   kern/ui/tools/setlist-gallery.sh [OUT_DIR] [BUILD_DIR]
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:-/mnt/project-files/kern/screens/setlist/}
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
stop() {
    if [ -n "$ENGINE" ]; then
        kill "$ENGINE" 2>/dev/null || true
        wait "$ENGINE" 2>/dev/null || true
        ENGINE=
    fi
}
trap 'stop; rm -rf "$DATA" "$TMP"' EXIT
run() {   # run SCRIPT_TEXT [kern-ui args]: the script's TMP/ is this run's folder
    printf '%s\n' "$1" | sed "s|TMP/|$TMP/|g" >"$TMP/s.txt"
    shift
    "$BUILD/kern-ui" --script "$TMP/s.txt" "$@"
}

# 1. Seven projects: tempo, pattern colours and which patterns hold anything differ per save.
start
run '0.3 tap save
0.6 cmd tempo f=92
0.6 cmd patcolour a=0 b=9
0.6 cmd patcolour a=1 b=11
0.9 press shift
0.95 tap save
1.1 release shift
1.3 cmd tempo f=138
1.3 cmd patcolour a=0 b=2
1.6 press shift
1.65 tap save
1.8 release shift
2.0 cmd tempo f=74
2.0 cmd patcolour a=0 b=13
2.3 press shift
2.35 tap save
2.5 release shift
2.7 cmd tempo f=128
2.7 cmd patcolour a=0 b=6
3.0 press shift
3.05 tap save
3.2 release shift
3.4 cmd tempo f=110
3.4 cmd patcolour a=0 b=4
3.7 press shift
3.75 tap save
3.9 release shift
4.1 cmd tempo f=124
4.1 cmd patcolour a=0 b=1
4.4 press shift
4.45 tap save
4.6 release shift
5.0 shot TMP/unused.png'
stop
P="$DATA/Projects"
mv "$P/PROJECT 01" "$P/WAREHOUSE 4AM"
mv "$P/PROJECT 02" "$P/NIGHT DRIVE"
mv "$P/PROJECT 03" "$P/ACID TEST"
mv "$P/PROJECT 04" "$P/SUNDAY DUB"
mv "$P/PROJECT 05" "$P/BROKEN BEAT"
mv "$P/PROJECT 06" "$P/TECHNO SKETCH 3"
mv "$P/PROJECT 07" "$P/LIVE SET 12-12"
cat >"$DATA/setlist.txt" <<'SET'
# Saturday, 12-12
WAREHOUSE 4AM	RING
NIGHT DRIVE	FADE	4
LIVE SET 12-12
OLD JAM 2019
BROKEN BEAT
ACID TEST
SUNDAY DUB
TECHNO SKETCH 3
SET
sed -i 's/^project=.*/project=LIVE SET 12-12/; s/^dirty=.*/dirty=0/' "$DATA/session.cfg"

# 2. MENU, pad 5: the SET LIST page; the jog two entries down (the missing one); playing with
# launch quantize 1 BAR (#86); NEXT from the page's cell waits for the line; it lands.
start
run '0.3 tap menu
0.6 press pad4 100
0.65 release pad4
1.1 shot TMP/setlist-1-page.png
1.3 turn jog 1
1.9 shot TMP/setlist-2-page-missing.png
2.1 turn jog 1
2.6 tap play
2.7 cmd #86 a=3
3.2 press shift
3.25 tap menu
3.3 release shift
3.6 shot TMP/setlist-3-page-next-waits.png'
# 3. PERFORM: the queued song in NEXT, the header and the band.
run '0.3 tap stepseq
0.9 shot TMP/setlist-4-perform-next-waits.png'
sleep 4
run '1.6 shot TMP/setlist-5-perform-landed.png
1.8 cmd tempo f=126
2.4 shot TMP/setlist-5b-perform-set-line.png'
# 4. PROJECTS with its SET LIST cell; then the SHIFT map.
run '0.2 tap menu
0.5 press pad0 100
0.55 release pad0
1.2 shot TMP/setlist-6-projects-cell.png
1.4 tap stepseq
1.8 press shift
2.6 shot TMP/setlist-7-shift-map.png
2.7 release shift'
# 5. Change an ending from CUT to FADE on Q1, then to the next length on touch.
run '0.3 tap menu
0.6 press pad4 100
0.65 release pad4
0.9 turn q1 2
1.4 shot TMP/setlist-8a-ending-q1.png
2.2 shot TMP/setlist-8b-ending-touch.png' --oled --touch 1160,660,1.65,1.75
# 6. The page again: REMOVE held by a finger (half way), then the set cleared (#133 SetListClear).
run '0.3 tap menu
0.6 press pad4 100
0.65 release pad4
1.65 shot TMP/setlist-8-page-remove-hold.png' --touch 920,652,1.2,-1
run '0.3 cmd #133
1.2 shot TMP/setlist-9-page-empty.png'
stop
cp "$TMP"/setlist-*.png "$OUT"
ls -la "$OUT" | grep "setlist-"
