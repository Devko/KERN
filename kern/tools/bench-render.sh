#!/bin/sh
# AU6 render-worker bench, run ON the Force (BusyBox ash; no awk, python, perl or chrt needed).
# docs/concept/49-render-workers.md §7. Non-invasive: it writes only to /tmp (RAM), opens no audio device
# and no screen. It renders the heavy bench set offline with `kern-engine --headless-render ... --heavy`
# for RENDER 0 (the audio thread alone), 2 (one helper) and 3 (two helpers), at several track counts,
# and prints per row: the block-time percentiles (percent of a 1451 us block), the busy percent of each
# core from /proc/stat, and whether the WAV is bit-identical to RENDER 0's (md5).
#
#   scp tools/bench-render.sh root@<ip>:/tmp/ ; ssh root@<ip> sh /tmp/bench-render.sh [KERN_DIR] [SECONDS]
#   (the second form in KERN mode needs the key on the card, port 2222; see 05 §4)
#
#   KERN_DIR  where bin/kern-engine and lib/ are (default /run/kern/card, else /tmp/kern, the force-run.sh copy)
#   SECONDS   length of each render (default 30)
#   TRACKS    space separated track counts (default "8 16 24 32")
#   MODES     RENDER settings to run (default "0 2 3"; 1 is AUTO)
#   BENCH_FORCE=1   run although MPC or kern-engine runs (their load is then in the numbers)
#
# Each run is pinned like the live engine: the render thread on core 3 at FIFO 80, helpers on cores 2
# and 1 at FIFO 79. The render is paced to real time (KERN_BENCH_REALTIME), so the core percentages are the load
# the set would put on each core live, and a run takes SECONDS of wall time: 12 runs of 30 s are 6 minutes.
# "render:" lines: blocks shared, jobs per lane, helper sleeps, how long the audio thread waited for helpers.
set -eu

K=${1:-}
if [ -z "$K" ]; then
	for d in /run/kern/card /tmp/kern; do [ -x "$d/bin/kern-engine" ] && K=$d && break; done
fi
SECS=${2:-30}
export KERN_BENCH_REALTIME=1   # paced to the clock: helpers sleep and wake as live, no core is held for minutes
TRACKS=${TRACKS:-"8 16 24 32"}
MODES=${MODES:-"0 2 3"}
[ -n "$K" ] && [ -x "$K/bin/kern-engine" ] || { echo "no kern-engine in '${K:-/run/kern/card, /tmp/kern}': pass KERN_DIR" >&2; exit 1; }

if [ "${BENCH_FORCE:-0}" != 1 ] && [ -n "$(pidof kern-engine MPC acvs 2>/dev/null)" ]; then
	echo "kern-engine or MPC is running: its audio thread shares core 3 and the other cores with this bench." >&2
	echo "Stop it first (this is the owner's call: 05 §8), or BENCH_FORCE=1 to run anyway." >&2
	exit 1
fi

export LD_LIBRARY_PATH="$K/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
W=/tmp/kern-bench-render
mkdir -p "$W"
ENG="$K/bin/kern-engine"

echo "== AU6 bench $(date)  kernel $(uname -r)  cores online: $(cat /sys/devices/system/cpu/online)"
echo "== $SECS s per render, set: factory demo script + N tracks (heavy machines, inserts, 2-3 groups, plate)"

# Prints "busy idle" jiffies of core $1 from one /proc/stat read.
core_jiffies() {
	while read -r name u n s i w q sq rest; do
		[ "$name" = "cpu$1" ] || continue
		echo "$((u + n + s + w + q + sq)) $i"
		return
	done < /proc/stat
}

pct_of() {   # pct_of busy0 idle0 busy1 idle1
	b=$(($3 - $1)); t=$((b + $4 - $2))
	[ "$t" -gt 0 ] && echo $((b * 100 / t)) || echo 0
}

for n in $TRACKS; do
	ref=""
	for m in $MODES; do
		out="$W/r$n-$m.wav"
		set -- $(core_jiffies 0); b0=$1; i0=$2
		set -- $(core_jiffies 1); b1=$1; i1=$2
		set -- $(core_jiffies 2); b2=$1; i2=$2
		set -- $(core_jiffies 3); b3=$1; i3=$2
		line=$(KERN_RENDER_CORES=$m KERN_BENCH_TRACKS=$n "$ENG" --headless-render "$SECS" "$out" --heavy 2>/dev/null | grep '^render' || true)
		set -- $(core_jiffies 0); c0=$(pct_of "$b0" "$i0" "$1" "$2")
		set -- $(core_jiffies 1); c1=$(pct_of "$b1" "$i1" "$1" "$2")
		set -- $(core_jiffies 2); c2=$(pct_of "$b2" "$i2" "$1" "$2")
		set -- $(core_jiffies 3); c3=$(pct_of "$b3" "$i3" "$1" "$2")
		sum=$(md5sum "$out" | cut -d' ' -f1)
		[ -z "$ref" ] && ref=$sum
		same=SAME; [ "$sum" = "$ref" ] || same="DIFFERENT (BUG: report it)"
		echo "tracks $n RENDER $m | cores busy % 0:$c0 1:$c1 2:$c2 3:$c3 | wav $same"
		echo "$line" | sed 's/^/    /'
		rm -f "$out"
	done
done
echo "== done. Paste everything above into the thread. Nothing was written outside $W."
