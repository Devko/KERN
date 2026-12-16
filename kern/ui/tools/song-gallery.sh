#!/bin/sh
# Desktop rehearsal. Use fresh storage and a private virtual surface, then restart
# the engine with the same project and check the recorded stereo frames.
# Usage: sh ui/tools/song-gallery.sh OUT_DIR BUILD_DIR
set -eu
out=${1:?output directory required}
build=${2:?desktop build directory required}
tmp=$(mktemp -d)
mkdir -p "$out" "$tmp/data"
export KERN_AUDIO=null KERN_SHM_PREFIX="kern-song-$$"
export SDL_VIDEODRIVER=${SDL_VIDEODRIVER:-offscreen}
engine=
stop() {
    if [ -n "$engine" ]; then
        kill "$engine" 2>/dev/null || true
        wait "$engine" 2>/dev/null || true
        engine=
    fi
}
trap 'stop; rm -rf "$tmp"' EXIT
start() {
    "$build/kern-engine" --data "$tmp/data" "$@" >> "$tmp/engine.log" 2>&1 &
    engine=$!
    sleep 1
    kill -0 "$engine"
}
start --factory
sed "s|OUT/|$tmp/|" > "$tmp/play.txt" <<'EOF'
0.5 tap menu
1.0 tap pad7
1.6 tap stepseq
# Enter a kick and snare, then record four notes.
2 tap pad0
2.1 tap pad4
2.2 tap pad8
2.3 tap pad12
2.5 tap tracksel2
2.7 tap pad4
2.8 tap pad12
3 tap play
3.5 shot OUT/song-01-rhythm.png
3.7 tap tracksel5
3.9 tap note
4.2 tap rec
4.5 tap pad48
4.95 tap pad51
5.45 tap pad48
5.9 tap pad53
6.1 tap rec
6.5 shot OUT/song-02-take.png
6.7 tap stop
# Copy A1 to A2 and add two hits to the end of the bar.
7 tap clip
7.3 press copy
7.5 tap pad0
7.8 tap pad8
8 release copy
8.3 press shift
8.5 tap pad8
8.7 release shift
9 tap stepseq
9.2 tap tracksel1
9.4 tap pad14
9.6 tap pad15
10 shot OUT/song-03-variation.png
# Build A1, A2, A1 with COPY and the pattern row.
10.2 tap navigate
10.5 press copy
10.65 tap pad32
10.9 tap pad33
11.1 tap pad32
11.4 release copy
11.7 tap launch1
12.1 shot OUT/song-04-chain.png
12.5 tap mixer
12.8 turn q1 -6
13.1 turn q5 4
13.4 tap knobs
13.6 turn q2 -10
14 shot OUT/song-05-mix.png
14.2 tap stepseq
14.5 press shift
14.6 tap save
14.8 release shift
15.3 shot OUT/song-06-save.png
# Record the master, take over, return, then learn X and leave XY.
15.6 tap master
16 tap pad0
16.4 press shift
16.5 tap play
16.7 release shift
17.1 tap navigate
18 shot OUT/song-07-section.png
19.6 shot OUT/song-08-section.png
20.6 tap clip
20.9 tap launch1
21.3 shot OUT/song-09-hold.png
22.3 press delete
22.4 tap launch1
22.6 release delete
23 shot OUT/song-10-return.png
23.3 press shift
23.4 tap navigate
23.6 release shift
24 tap right
24.2 press shift
24.3 tap knobs
24.5 release shift
24.7 turn q1 6
25 tap mixer
25.4 shot OUT/song-11-learn.png
25.7 press shift
25.8 tap knobs
26 release shift
26.3 tap master
26.8 press shift
26.9 tap pad0
27.1 release shift
27.4 tap stop
27.8 tap clip
28.7 shot OUT/song-12-help.png
EOF
"$build/kern-ui" --script "$tmp/play.txt" --touch 240,28,28.12,28.20
stop
start
sed "s|OUT/|$tmp/|" > "$tmp/reopen.txt" <<'EOF'
1 tap navigate
1.6 shot OUT/song-13-reopened.png
1.8 press shift
1.9 tap play
2 release shift
2.6 shot OUT/song-14-resumed.png
4.6 shot OUT/song-15-resumed.png
5 tap stop
5.4 tap menu
6 shot OUT/song-16-project.png
6.2 turn jog 1
6.9 shot OUT/song-17-selected.png
7.1 tap stepseq
7.4 cmd tempo f=117
7.7 tap save
8.6 tap menu
9 press edit
9.15 tap pad8
9.3 release edit
10 shot OUT/song-18-earlier.png
EOF
"$build/kern-ui" --script "$tmp/reopen.txt"
stop
python3 - "$tmp/data/Jams/jam-001.wav" <<'PY'
import sys
import wave
with wave.open(sys.argv[1]) as take:
    frames = take.getnframes()
    if take.getnchannels() != 2 or frames < 8 * take.getframerate():
        raise SystemExit('missing stereo take or recording ended early')
    audio = take.readframes(frames)
    if len(audio) != frames * take.getsampwidth() * 2 or not any(audio):
        raise SystemExit('incomplete or silent recording')
    print('JAM REC', frames, 'stereo frames at', take.getframerate(), 'Hz')
PY
test "$(find "$tmp" -name 'song-*.png' | wc -l)" -eq 18
cp "$tmp"/song-*.png "$tmp/data/Jams/jam-001.wav" "$out/"
