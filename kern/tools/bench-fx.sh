#!/bin/sh
# FX bench, run ON the Force (BusyBox ash). docs/concept/58-fx-budget.md section 3. Non-invasive: writes nothing,
# opens no audio device and no screen. `kern-engine --fx-bench` runs every effect type in an FxUnit on a steady signal and
# prints each type's mean and p99 time per block as a percent of the 1451 us block, at its default bytes and at the
# dearest of every byte 0 / 64 / 127, then the per-mille table that FxDesc::cost (machines/fx.cpp) is filled from.
# Run it on the audio core like the live engine (core 3, FIFO), so the numbers are what a track's insert costs there.
#
#   scp tools/bench-fx.sh root@<ip>:/tmp/ ; ssh root@<ip> sh /tmp/bench-fx.sh [KERN_DIR]
#   (the second form in KERN mode needs the key on the card, port 2222; see 05 §4)
#
#   KERN_DIR   where bin/kern-engine and lib/ are (default /run/kern/card, else /tmp/kern, the force-run.sh copy)
#   KERN_FXB_BLOCKS (default 20000 a run), KERN_FXB_REPS (default 3, the fastest counts), KERN_FXB_TYPE (one type's key)
#   BENCH_FORCE=1   run although MPC or kern-engine runs (their load is then in the numbers)
set -eu

K=${1:-}
if [ -z "$K" ]; then
	for d in /run/kern/card /tmp/kern; do [ -x "$d/bin/kern-engine" ] && K=$d && break; done
fi
[ -n "$K" ] && [ -x "$K/bin/kern-engine" ] || { echo "no kern-engine in '${K:-/run/kern/card, /tmp/kern}': pass KERN_DIR" >&2; exit 1; }

if [ "${BENCH_FORCE:-0}" != 1 ] && [ -n "$(pidof kern-engine MPC acvs 2>/dev/null)" ]; then
	echo "kern-engine or MPC is running: its audio thread shares core 3 and the other cores with this bench." >&2
	echo "Stop it first (this is the owner's call: 05 §8), or BENCH_FORCE=1 to run anyway." >&2
	exit 1
fi

export LD_LIBRARY_PATH="$K/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
echo "== fx bench $(date)  kernel $(uname -r)  cores online: $(cat /sys/devices/system/cpu/online)"
# Pinned to core 3 like the audio thread when taskset is there (BusyBox has it on the Force).
if command -v taskset >/dev/null 2>&1; then taskset -c 3 "$K/bin/kern-engine" --fx-bench; else "$K/bin/kern-engine" --fx-bench; fi
echo "== done. Paste everything above into the thread. Nothing was written."
