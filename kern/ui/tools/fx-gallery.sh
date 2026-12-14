#!/bin/sh
# The effect slots on the screen (FX5, docs/concept/25-effects.md §6) against the REAL engine (null
# audio, offscreen): SOUND with the inserts folded and with INSERT 1 on the Q-Links, the type sheet
# while Q1 is held and opened by a tap on TYPE, MIXER on SEND C, and MASTER with a return list and a
# MASTER FX bank on the Q-Links.
#   kern/ui/tools/fx-gallery.sh [OUT_DIR] [BUILD_DIR]
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:-/mnt/project-files/kern/screens/fx5/}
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
run() {   # run SCRIPT_TEXT [kern-ui args]: OUT/ is the output folder
    printf '%s\n' "$1" | sed "s|OUT/|$OUT/|g" >"$TMP/s.txt"
    shift
    SDL_VIDEO_DRIVER=${SDL_VIDEO_DRIVER:-offscreen} LIBGL_ALWAYS_SOFTWARE=1 "$BUILD/kern-ui" --script "$TMP/s.txt" "$@"
}
# The factory set's kick: TAPE on INSERT 1 (Q1 held, pad 2), FLANGER on INSERT 2 (pad 19).
INSERTS='0.3 tap edit
0.6 tap knobs
0.7 tap knobs
0.8 tap knobs
0.9 tap knobs
1.0 touch q1
1.2 press pad1
1.3 release pad1
1.5 untouch q1
1.6 turn q3 20
1.8 tap knobs
2.0 touch q1
2.2 press pad18
2.3 release pad18
2.5 untouch q1'

start
run "$INSERTS
2.7 tap knobs
3.6 shot OUT/fx5-sound.png
3.8 tap knobs
3.9 tap knobs
4.0 tap knobs
4.1 tap knobs
5.0 shot OUT/fx5-sound-insert1.png
5.2 touch q1
5.8 shot OUT/fx5-sheet-q1.png
6.0 untouch q1"
stop

start   # the sheet from the screen: a tap on INSERT 1's TYPE cell
run "$INSERTS
2.7 tap knobs
2.8 tap knobs
2.9 tap knobs
3.0 tap knobs
3.1 tap knobs
4.2 shot OUT/fx5-sheet-touch.png" --touch 60,300,3.6,3.7
stop

start   # MIXER on SEND C; MASTER: PLATE on B, CHORUS on C, DRIVE on MASTER FX 2 (on the Q-Links)
run '0.3 tap mixer
0.5 tap knobs
0.6 tap knobs
0.7 tap knobs
0.8 tap knobs
0.9 turn q2 30
1.0 turn q3 50
1.1 turn q6 60
1.6 shot OUT/fx5-mixer-send-c.png
1.8 tap master
2.0 tap knobs
2.1 tap knobs
2.2 tap knobs
2.4 touch q1
2.6 press pad9
2.7 release pad9
2.9 untouch q1
3.0 turn q2 10
3.2 tap knobs
3.3 touch q1
3.5 press pad16
3.6 release pad16
3.8 untouch q1
3.9 tap knobs
4.0 tap knobs
4.1 tap knobs
4.2 touch q1
4.4 press pad24
4.5 release pad24
4.7 untouch q1
5.6 shot OUT/fx5-master.png' --touch 1208,91,1.95,2.0
stop
ls "$OUT"
