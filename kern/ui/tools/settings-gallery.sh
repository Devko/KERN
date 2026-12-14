#!/bin/sh
# SETTINGS (docs/concept/23-settings.md) against the REAL engine (null audio, offscreen): MENU pad 3
# opens the page on AUDIO; BUFFER turned to 64 x 3 (stored for the next start, amber); NETWORK with
# the readings this machine gives; SYSTEM with RESET armed by the first push; SCREEN with THEME
# turned to GRAPHITE (kern-ui reloads graphite.theme beside default.theme); PADS (WM9) with CURVE
# turned to HARD and eight PAD TEST hits, soft to firm, some with pressure.
#   kern/ui/tools/settings-gallery.sh [OUT_DIR] [BUILD_DIR]
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:-/mnt/project-files/kern/screens/settings/}
BUILD=${2:-$HERE/../../build/desktop-gcc}
DATA=$(mktemp -d)
TMP=$(mktemp -d)
mkdir -p "$OUT"
KERN_AUDIO=null "$BUILD/kern-engine" --data "$DATA" >"$TMP/engine.log" 2>&1 &
ENGINE=$!
trap 'kill "$ENGINE" 2>/dev/null; wait "$ENGINE" 2>/dev/null || true; rm -rf "$DATA" "$TMP"' EXIT
sleep 1
cat >"$TMP/s.txt" <<SCRIPT
0.5 tap menu
0.8 tap pad2
2.5 shot $OUT/settings-1-audio.png
2.6 touch q2
2.7 turn q2 4
2.8 untouch q2
3.4 shot $OUT/settings-2-buffer-next-start.png
3.5 tap pad12
5.0 shot $OUT/settings-3-network.png
5.1 tap pad14
5.3 turn jog 1
5.5 tap jogpush
5.9 shot $OUT/settings-4-system-armed.png
9.5 tap pad11
9.7 turn q2 2
11.0 shot $OUT/settings-5-graphite.png
11.2 turn q2 -2
12.5 shot $OUT/settings-6-screen.png
12.6 tap pad15
12.8 turn q1 2
13.0 press pad16 20
13.1 release pad16
13.2 press pad25 48
13.3 release pad25
13.4 press pad34 70
13.5 pressure pad34 40
13.6 pressure pad34 96
13.7 release pad34
13.8 press pad43 96
13.9 release pad43
14.0 press pad52 127
14.1 release pad52
14.2 press pad61 127
14.3 pressure pad61 60
14.4 pressure pad61 127
14.5 release pad61
14.6 press pad20 110
14.7 release pad20
14.8 press pad21 127
14.9 release pad21
15.5 shot $OUT/settings-7-pads.png
SCRIPT
"$BUILD/kern-ui" --script "$TMP/s.txt"
echo "screens in $OUT"
