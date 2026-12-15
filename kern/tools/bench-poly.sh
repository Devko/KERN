#!/bin/sh
# Poly bench, run ON the Force (BusyBox ash; no awk, python, perl or chrt needed).
# docs/concept/56-poly-bench.md. Non-invasive: it writes nothing (the WAV goes to /dev/null), opens no audio
# device and no screen. For each polyphonic machine it renders N tracks that each hold 8 notes (retriggered every
# bar, release tails overlapping, SUSTAIN at full so the voices do not die away) with `kern-engine
# --headless-render ... --poly-bench`, for N = 1, 2, 4, ... and prints the block time as a percent of the 1451 us
# block: mean, p50, p99, p99.9 and the worst block. The engine's own 16-voice budget is lifted for the bench, so the
# numbers are what the CPU can do, not what KERN lets a player do today.
#
#   scp tools/bench-poly.sh root@<ip>:/tmp/ ; ssh root@<ip> sh /tmp/bench-poly.sh [KERN_DIR] [SECONDS]
#   (the second form in KERN mode needs the key on the card, port 2222; see 05 §4)
#
#   KERN_DIR   where bin/kern-engine and lib/ are (default /run/kern/card, else /tmp/kern, the force-run.sh copy)
#   SECONDS    length of each run (default 8; the first second is not measured)
#   MACHINES   "|"-separated list, each NAME or NAME:VOICES (default every polyphonic machine; SUBWERK is mono)
#   TRACKS     track counts, ascending (default "1 2 4 8 16 32"); a machine's ladder stops at the first count
#              whose p99.9 reaches LIMIT, and at the end of a pool (POLYWERK 4, SUBWERK 8 unless built larger)
#   LIMIT      percent of a block at which a ladder stops (default 100, an xrun; 80 keeps a margin)
#   MODES      RENDER settings (default "0": the audio thread alone; "0 3" adds the two helpers, AU6)
#   INSERTS    inserts per track, 0-2 (default 0; 2 = chorus + drive on every track)
#   PRESET     POLYWERK and SUBWERK: a factory preset index (default 0), -1 a different one per track
#   BENCH_FORCE=1   run although MPC or kern-engine runs (their load is then in the numbers)
#
# Each run is paced to real time (KERN_BENCH_REALTIME) and pinned like the live engine (render thread on core 3 at
# FIFO 80, helpers on cores 2 and 1), so a run takes SECONDS of wall time: the default set is up to 10 machines x 6
# counts x 8 s, about 8 minutes, less as ladders stop.
set -eu

K=${1:-}
if [ -z "$K" ]; then
	for d in /run/kern/card /tmp/kern; do [ -x "$d/bin/kern-engine" ] && K=$d && break; done
fi
SECS=${2:-8}
export KERN_BENCH_REALTIME=1
TRACKS=${TRACKS:-"1 2 4 8 16 32"}
MODES=${MODES:-"0"}
LIMIT=${LIMIT:-100}
INSERTS=${INSERTS:-0}
PRESET=${PRESET:-0}
MACHINES=${MACHINES:-"VA POLY|WAVE POLY|FM4|E-PIANO|STRINGS|ORGAN|PLUCK|SUPERSAW|POLYWERK|SUBWERK:1"}
[ -n "$K" ] && [ -x "$K/bin/kern-engine" ] || { echo "no kern-engine in '${K:-/run/kern/card, /tmp/kern}': pass KERN_DIR" >&2; exit 1; }

if [ "${BENCH_FORCE:-0}" != 1 ] && [ -n "$(pidof kern-engine MPC acvs 2>/dev/null)" ]; then
	echo "kern-engine or MPC is running: its audio thread shares core 3 and the other cores with this bench." >&2
	echo "Stop it first (this is the owner's call: 05 §8), or BENCH_FORCE=1 to run anyway." >&2
	exit 1
fi

export LD_LIBRARY_PATH="$K/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
ENG="$K/bin/kern-engine"

echo "== poly bench $(date)  kernel $(uname -r)  cores online: $(cat /sys/devices/system/cpu/online)"
echo "== $SECS s per run, 8 notes per track, SUSTAIN full, inserts $INSERTS, preset $PRESET; percent of a 1451 us block; stop at p99.9 >= $LIMIT"
printf '%-10s %6s %3s %6s | %6s %6s %6s %7s %7s | %s\n' machine tracks RND voices mean p50 p99 p99.9 worst note

OLDIFS=$IFS
IFS='|'
set -- $MACHINES
IFS=$OLDIFS
for spec in "$@"; do
	name=${spec%%:*}
	voices=8
	case $spec in *:*) voices=${spec##*:} ;; esac
	for m in $MODES; do
		for n in $TRACKS; do
			out=$(KERN_RENDER_CORES=$m KERN_BENCH_MACHINE="$name" KERN_BENCH_TRACKS=$n KERN_BENCH_VOICES=$voices \
				KERN_BENCH_INSERTS=$INSERTS KERN_BENCH_PRESET=$PRESET "$ENG" --headless-render "$SECS" /dev/null --poly-bench 2>&1 || true)
			nums=$(echo "$out" | sed -n 's/.*cpu mean \([0-9.]*\)% p50 \([0-9.]*\)% p99 \([0-9.]*\)% p99\.9 \([0-9.]*\)% max \([0-9.]*\)%.*/\1 \2 \3 \4 \5/p')
			if [ -z "$nums" ]; then
				echo "$out" | tail -3 | sed 's/^/    /'
				break
			fi
			set -- $nums
			mean=$1 p50=$2 p99=$3 p999=$4 worst=$5
			snd=$(echo "$out" | sed -n 's/.*sounding voices min \([0-9]*\) mean \([0-9.]*\) max \([0-9]*\).*/\3/p')
			pool=$(echo "$out" | sed -n 's/.*pools PolyWerk \([0-9]*\) SubWerk \([0-9]*\).*/\1 \2/p')
			note=""
			case $name in
				POLYWERK) pl=${pool%% *}; [ "$n" -gt "$pl" ] && note="pool is $pl: tracks past it are silent (build with BENCH_DEFS)" ;;
				SUBWERK) pl=${pool##* }; [ "$n" -gt "$pl" ] && note="pool is $pl: tracks past it are silent (build with BENCH_DEFS)" ;;
			esac
			[ -n "$note" ] || { [ "$name" = SUBWERK ] && note="monosynth: one voice a track" || note="max $snd voices sounding"; }
			printf '%-10s %6s %3s %6s | %5s%% %5s%% %5s%% %6s%% %6s%% | %s\n' "$name" "$n" "$m" "$((n * voices))" "$mean" "$p50" "$p99" "$p999" "$worst" "$note"
			[ -n "${note##pool is*}" ] || break
			[ "${p999%.*}" -ge "$LIMIT" ] && { echo "           -> p99.9 reached $LIMIT % at $n tracks"; break; }
		done
	done
done
echo "== done. Paste everything above into the thread. Nothing was written."
