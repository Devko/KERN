#!/bin/sh
# INVASIVE, runs ON THE FORCE (BusyBox ash), copied there by tools/force-run.sh. Stops MPC, runs KERN
# from /tmp/kern (RAM), and restarts MPC from an EXIT trap whatever happens: KERN quits, crashes,
# the watchdog fires, or the session is killed. Modelled on spikes/tone/m0b.sh (05 §8).
#
#   setsid sh /tmp/kern/force-session.sh [max_minutes] > /tmp/kern/session.log 2>&1 < /dev/null &
#
# Writes nothing outside /tmp: binaries in /tmp/kern, logs in /tmp/kern/logs. Stopping MPC is safe
# (no process holds /dev/watchdog, systemd's runtime watchdog is off, nothing depends on acvs
# [V:S13]); the script re-checks the first point and refuses to run if it changed.
set -u
MAX_MIN=${1:-30}
MAX_SEC=${KERN_MAX_SEC:-$((MAX_MIN * 60))}
K=/tmp/kern
export KERN_RUN_DIR=$K KERN_LOG_DIR=$K/logs KERN_DATA=$K/data
log() { echo "== $(cut -d' ' -f1 /proc/uptime) $*"; }
up() { cut -d. -f1 /proc/uptime; }

restart() {
	log "restart acvs"
	[ -n "${LPID:-}" ] && kill -0 "$LPID" 2>/dev/null && { sh "$K/bin/kern-launch" stop; sleep 1; kill -KILL "$LPID" 2>/dev/null; }
	# Anything of ours still alive would hold ADA2 or the DRM master and break MPC's start.
	for p in $(pidof kern-engine kern-ui 2>/dev/null); do kill -KILL "$p" 2>/dev/null; done
	systemctl start acvs; echo "systemctl start: exit $?"
	i=0
	while [ $i -lt ${KERN_ACVS_WAIT:-60} ]; do
		grep -q RUNNING /proc/asound/ADA2/pcm0p/sub0/status 2>/dev/null && break
		sleep 1; i=$((i + 1))
	done
	log "after restart (${i} s): acvs $(systemctl is-active acvs), MPC pid '$(pidof MPC)'"
	log "done"
}

log "start; max runtime ${MAX_MIN} min; MPC pid '$(pidof MPC)'"
[ -x "$K/bin/kern-engine" ] && [ -x "$K/bin/kern-launch" ] || { log "no KERN in $K"; exit 1; }
for p in /proc/[0-9]*; do
	if ls -l "$p/fd" 2>/dev/null | grep -q '/dev/watchdog'; then
		log "a process holds /dev/watchdog (pid ${p#/proc/} $(cat "$p/comm" 2>/dev/null)); stopping MPC may reboot the Force. Not running."
		exit 1
	fi
done
mkdir -p "$K/logs"
# shellcheck disable=SC1091
[ -f "$K/env" ] && { . "$K/env"; log "environment: $(tr '\n' ' ' < "$K/env")"; }

trap restart EXIT
trap 'exit 1' INT TERM HUP

log "stop acvs"
systemctl stop acvs; echo "systemctl stop: exit $?"
i=0
while [ $i -lt 20 ] && pidof MPC > /dev/null; do sleep 1; i=$((i + 1)); done
log "MPC gone after ${i} s: pid '$(pidof MPC)'"
pidof MPC > /dev/null && { log "MPC still running; not starting KERN"; exit 1; }
sleep 3   # the frozen screen is the cue that KERN is coming

sh "$K/bin/kern-launch" force &
LPID=$!
log "kern-launch pid $LPID; log: $K/logs/kern.log"

t0=$(up)
while kill -0 "$LPID" 2>/dev/null; do
	if [ $(( $(up) - t0 )) -ge "$MAX_SEC" ]; then
		log "max runtime ${MAX_SEC} s reached: stopping KERN"
		sh "$K/bin/kern-launch" stop
		break
	fi
	sleep 2
done
wait "$LPID" 2>/dev/null
log "kern-launch ended (status $?) after $(( $(up) - t0 )) s"
log "kernel messages (last 20)"; dmesg | tail -n 20
# EXIT trap restarts MPC.
