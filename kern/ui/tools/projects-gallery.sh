#!/bin/sh
# PROJECTS page against the REAL engine (null audio, offscreen): builds a card of seven projects
# through the panel's SAVE / SHIFT + SAVE and the engine's commands, names them like a set and
# spreads their dates, then shoots the list under MENU (jog cursor), unsaved edits with LOAD
# asking first, SAVE AS with the touch keyboard, DELETE held, a load waiting for the launch line
# while playing (D1) and UNDO's way back after it, and the recovery banner after a cut.
# Touch coordinates are the instrument panel's layout (default.theme): LOAD 920,436, SAVE AS
# 920,508, DELETE 1040,652, keyboard SPACE 952,632, B 581,632, list row 1 at y 176.
#   kern/ui/tools/projects-gallery.sh [OUT_DIR] [BUILD_DIR]
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:-/mnt/project-files/kern/screens/}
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

# 1. Seven projects: tempo, pattern colours and which patterns hold anything differ per save.
start
cat >"$TMP/make.txt" <<'EOF'
0.3 tap save
0.6 cmd tempo f=92
0.6 cmd patcolour a=0 b=9
0.6 cmd patcolour a=1 b=11
0.6 cmd #27 a=3
0.9 press shift
0.95 tap save
1.1 release shift
1.3 cmd tempo f=138
1.3 cmd patcolour a=0 b=2
1.3 cmd patcolour a=2 b=5
1.3 cmd #28 a=0 b=9
1.3 cmd #28 a=1 b=10
1.6 press shift
1.65 tap save
1.8 release shift
2.0 cmd tempo f=74
2.0 cmd patcolour a=0 b=13
2.0 cmd patcolour a=9 b=14
2.0 cmd #27 a=2
2.3 press shift
2.35 tap save
2.5 release shift
2.7 cmd tempo f=128
2.7 cmd patcolour a=0 b=6
2.7 cmd patcolour a=1 b=7
2.7 cmd #28 a=0 b=12
2.7 cmd #28 a=1 b=13
3.0 press shift
3.05 tap save
3.2 release shift
3.4 cmd tempo f=110
3.4 cmd patcolour a=0 b=4
3.4 cmd patcolour a=10 b=3
3.7 press shift
3.75 tap save
3.9 release shift
4.1 cmd tempo f=124
4.1 cmd patcolour a=0 b=1
4.1 cmd patcolour a=1 b=8
4.1 cmd #28 a=0 b=15
4.4 press shift
4.45 tap save
4.6 release shift
5.0 shot TMP/unused.png
EOF
sed -i "s|TMP/|$TMP/|" "$TMP/make.txt"
"$BUILD/kern-ui" --script "$TMP/make.txt"
stop
P="$DATA/Projects"
ren() { mv "$P/$1" "$P/$2"; touch -d "$3" "$P/$2/project.kern"; }
ren "PROJECT 01" "WAREHOUSE 4AM" "-9 days"
ren "PROJECT 02" "NIGHT DRIVE" "-6 days"
ren "PROJECT 03" "ACID TEST" "-4 days"
ren "PROJECT 04" "SUNDAY DUB" "-2 days 13:20"
ren "PROJECT 05" "BROKEN BEAT" "yesterday 22:41"
ren "PROJECT 06" "TECHNO SKETCH 3" "-5 hours"
ren "PROJECT 07" "LIVE SET 12-12" "-2 hours"
sed -i 's/^project=.*/project=LIVE SET 12-12/; s/^dirty=.*/dirty=0/' "$DATA/session.cfg"

# 2. MENU: the list with the jog cursor two rows down; then an edit (unsaved) and LOAD asking first.
start
cat >"$TMP/list.txt" <<'EOF'
0.4 tap menu
1.0 turn jog 1
1.2 turn jog 1
1.9 shot TMP/ui-live-4x-projects-1-menu.png
2.1 cmd tempo f=131
2.6 shot TMP/ui-live-4x-projects-2-unsaved.png
EOF
sed -i "s|TMP/|$TMP/|" "$TMP/list.txt"
"$BUILD/kern-ui" --script "$TMP/list.txt" --touch 920,436,2.3,2.35
# 3. SAVE AS: the sheet over the page, " B" typed after the open project's name.
# (MENU stays latched on the panel from step 2: the engine keeps the surface state.)
printf '2.3 shot %s/ui-live-4x-projects-3-save-as.png\n' "$TMP" >"$TMP/saveas.txt"
"$BUILD/kern-ui" --script "$TMP/saveas.txt" --touch 920,508,1.0,1.05 --touch 952,632,1.4,1.45 --touch 581,632,1.7,1.75
# 4. DELETE held on another project (half way to Trash).
printf '0.8 turn jog 1\n0.9 turn jog 1\n1.0 turn jog 1\n2.0 shot %s/ui-live-4x-projects-4-delete-hold.png\n' "$TMP" >"$TMP/del.txt"
"$BUILD/kern-ui" --script "$TMP/del.txt" --touch 1040,652,1.55,-1
stop

# 5. D1: playing with launch quantize 4 BARS (SetLaunchQuantize = #86, an unsaved edit), the jog
# on BROKEN BEAT, LOAD on the screen twice (the second drops the edit): it waits for the line
# (amber row, LOADS AT BAR n, LOAD is CANCEL LOAD); the open project selected by a tap; after the switch UNDO brings LIVE SET 12-12
# back (proj_undo_back); UNDO: the way back waits for its line.
sed -i 's/^dirty=.*/dirty=0/' "$DATA/session.cfg"
start
cat >"$TMP/d1.txt" <<'EOF2'
0.3 tap menu
0.6 turn jog 1
0.8 turn jog 1
0.9 tap play
1.0 cmd #86 a=2
2.2 shot TMP/ui-live-4x-projects-6-load-waits.png
3.0 shot TMP/ui-live-4x-projects-7-load-waits-open.png
10.4 shot TMP/ui-live-4x-projects-8-undo-back.png
10.6 cmd undo
11.4 shot TMP/ui-live-4x-projects-9-back-waits.png
EOF2
sed -i "s|TMP/|$TMP/|" "$TMP/d1.txt"
"$BUILD/kern-ui" --script "$TMP/d1.txt" --touch 920,436,1.3,1.35 --touch 920,436,1.6,1.65 --touch 300,176,2.5,2.55
stop

# 6. A cut with unsaved edits: session.cfg says the session never ended, the autosave is newer.
mkdir -p "$DATA/autosave"
cp "$P/NIGHT DRIVE/project.kern" "$DATA/autosave/auto-1.kern"
touch "$DATA/autosave/auto-1.kern"
printf 'project=LIVE SET 12-12\ndirty=1\nclean=0\nautosaves=1\n' >"$DATA/session.cfg"
start
printf '0.4 tap menu\n1.6 shot %s/ui-live-4x-projects-5-recovery.png\n' "$TMP" >"$TMP/rec.txt"
"$BUILD/kern-ui" --script "$TMP/rec.txt"
cp "$TMP"/ui-live-4x-projects-*.png "$OUT"
ls -la "$OUT" | grep "ui-live-4x-projects"
