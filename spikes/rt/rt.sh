#!/bin/sh
# SPIKE (M2): runs kern-rt on the Force from /tmp (RAM). Modelled on spikes/drm/drm.sh and spikes/surface/surf.sh
# (05 §8). Writes nothing outside /tmp; irqtest changes IRQ thread priorities and an IRQ affinity and restores them.
#
#   sh /tmp/rt.sh irqs        read-only, MPC keeps running; about 10 s
#   sh /tmp/rt.sh plan        read-only, MPC keeps running: what irqtest would change; seconds
#   sh /tmp/rt.sh join        MPC keeps running (its load biases the result; keep MPC idle, nothing playing):
#                             spinfutex and futex, 30 s each, about 70 s
#   setsid sh /tmp/rt.sh stopped > /tmp/rt.log 2>&1 < /dev/null &
#                             INVASIVE: stops acvs; irqs, then join spin 10 s, spinfutex 60 s, futex 30 s;
#                             restarts acvs from the EXIT trap. MPC down about 2.5 minutes
#   setsid sh /tmp/rt.sh irqtest > /tmp/rt.log 2>&1 < /dev/null &
#                             INVASIVE: stops acvs; kern-rt irqtest --apply (record, set, read back, join 10 s,
#                             restore, read back); the EXIT trap runs kern-rt irqrestore, then restarts acvs.
#                             MPC down about 1 minute
# Follow a detached run with: tail -f /tmp/rt.log
# KERN_RT_IRQTEST_ARGS adds arguments to irqtest (e.g. "--ehci"); see spikes/rt/README.md.
set -u
MODE=${1:-irqs}
T=/tmp/kern-rt
log() { echo "== $(cut -d' ' -f1 /proc/uptime) $*"; }

# run_limited LIMIT_S CMD...: runs CMD in the background, kill -9 after LIMIT_S seconds (BusyBox has no timeout).
run_limited() {
	lim=$1
	shift
	"$@" &
	pid=$!
	i=0
	while [ $i -lt "$lim" ] && kill -0 "$pid" 2>/dev/null; do sleep 1; i=$((i + 1)); done
	if kill -0 "$pid" 2>/dev/null; then
		log "time limit ${lim} s: kill -9 $pid"
		kill -KILL "$pid" 2>/dev/null
		sleep 1
	fi
	wait "$pid"
	rc=$?
	echo "exit $rc after ${i} s"
	return $rc
}

restart() {
	log "EXIT trap"
	for p in $(pidof kern-rt 2>/dev/null); do kill -KILL "$p" 2>/dev/null; done
	log "kern-rt irqrestore (no-op unless irqtest left values changed)"
	$T irqrestore; echo "irqrestore exit $?"
	log "restart acvs"
	systemctl start acvs; echo "systemctl start: exit $?"
	i=0
	while [ $i -lt 30 ] && ! pidof MPC > /dev/null; do sleep 1; i=$((i + 1)); done
	sleep 5
	log "after restart (${i} s + 5 s)"
	systemctl is-active acvs; pidof MPC
	log "done"
}

log "start, mode $MODE; MPC pid '$(pidof MPC)'"
[ -x "$T" ] || { log "no $T"; exit 1; }
$T version
busy=$(pidof kern-engine kern-ui kern-launch kern-surf kern-drm 2>/dev/null)
if [ -n "$busy" ]; then
	log "a KERN process runs (pids $busy); not running"
	exit 1
fi
others=$(pidof kern-rt 2>/dev/null)
if [ -n "$others" ]; then
	log "another kern-rt runs (pids $others); not running"
	exit 1
fi

case "$MODE" in
irqs)
	log "kern-rt irqs 5 (read-only; MPC keeps running)"
	run_limited 30 $T irqs 5
	log "done"; exit 0 ;;
plan)
	log "kern-rt irqtest (plan only; nothing changes)"
	$T irqtest ${KERN_RT_IRQTEST_ARGS:-}; echo "exit $?"
	log "done"; exit 0 ;;
join)
	log "kern-rt join 30 spinfutex,futex with MPC running: MPC's RR 20 audio threads share cores 1-3, so the"
	log "result is biased; MPC's own audio may drop out while it runs. Pure spin is skipped while MPC runs."
	run_limited 120 $T join 30 spinfutex,futex
	log "done"; exit 0 ;;
stopped|irqtest) ;;
*) log "unknown mode $MODE (irqs|plan|join|stopped|irqtest)"; exit 1 ;;
esac

# ---- invasive modes: MPC is stopped ----
if ! pidof MPC > /dev/null; then
	log "MPC is not running; this mode expects to stop and restart it. Not running."
	exit 1
fi
for p in /proc/[0-9]*; do
	if ls -l "$p/fd" 2>/dev/null | grep -q '/dev/watchdog'; then
		log "a process holds /dev/watchdog (pid ${p#/proc/} $(cat "$p/comm" 2>/dev/null)); stopping MPC may reboot the Force. Not running."
		exit 1
	fi
done
if [ "$MODE" = irqtest ]; then
	log "irqtest plan (read-only, before anything stops)"
	$T irqtest ${KERN_RT_IRQTEST_ARGS:-}; echo "exit $?"
fi

trap restart EXIT
trap 'exit 1' INT TERM HUP
log "stop acvs"
systemctl stop acvs; echo "systemctl stop: exit $?"
i=0
while [ $i -lt 20 ] && pidof MPC > /dev/null; do sleep 1; i=$((i + 1)); done
log "MPC gone after ${i} s: pid '$(pidof MPC)'"
pidof MPC > /dev/null && { log "MPC still running; stopping here"; exit 1; }
sleep 2

if [ "$MODE" = stopped ]; then
	log "kern-rt irqs 5 (MPC stopped)"
	run_limited 30 $T irqs 5
	log "kern-rt join 10 spin (workers never sleep: cores 1 and 2 are starved below FIFO 79 for 10 s)"
	run_limited 60 $T join 10 spin
	log "kern-rt join 60 spinfutex"
	run_limited 120 $T join 60 spinfutex
	log "kern-rt join 30 futex"
	run_limited 90 $T join 30 futex
else
	log "kern-rt irqtest --apply ${KERN_RT_IRQTEST_ARGS:-}"
	run_limited 90 $T irqtest --apply ${KERN_RT_IRQTEST_ARGS:-}
fi
log "kernel messages (rcu, throttling, usb) since boot, last 15"
dmesg | grep -i -E 'rcu|throttl|sched|usb|xhci|ehci' | tail -n 15
# The EXIT trap restores IRQ values if needed and restarts acvs.
