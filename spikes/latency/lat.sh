#!/bin/sh
# SPIKE (M2): stops MPC, runs kern-lat against ADA2, restarts MPC. Modelled on spikes/drm/drm.sh (05 §8). Runs on
# the Force from /tmp (RAM), detached from SSH so a dropped connection cannot leave MPC stopped:
#   setsid sh /tmp/lat.sh MODE [ARGS...] > /tmp/lat.log 2>&1 < /dev/null &
#   tail -f /tmp/lat.log
# MODE and ARGS go to kern-lat unchanged:
#   info                                  what the PCMs accept; MPC down about 15 s
#   rt [-o OUT -i IN] [-r REPS] [PxN ...] loopback round trip; MPC down about 1.5 minutes with the defaults
#   pass SECS [PERIOD NPERIODS]           passthrough; MPC down SECS + about 20 s
#   soak SECS [PERIOD NPERIODS] [LOADPCT] [WORKPCT]
#                                         passthrough with load and thermal log; MPC down SECS + about 20 s
# Every mode opens ADA2, which MPC holds while it runs, so every mode stops acvs; each run needs the owner's go.
# Refuses if a KERN process runs. Writes nothing outside /tmp; changes no ALSA control. The EXIT trap restarts
# acvs whatever happens.
set -u
MODE=${1:-info}
[ $# -gt 0 ] && shift
T=/tmp/kern-lat
case "$MODE" in
info) LIMIT=30 ;;
rt) LIMIT=300 ;;
pass|soak) LIMIT=$(( ${1:-0} + 120 )) ;;
*) echo "unknown mode $MODE (info|rt|pass|soak)"; exit 1 ;;
esac
LIMIT=${KERN_LAT_LIMIT:-$LIMIT}   # seconds; kern-lat's own alarm() fires earlier
log() { echo "== $(cut -d' ' -f1 /proc/uptime) $*"; }
pcm_state() { for s in /proc/asound/ADA2/pcm0p/sub0/status /proc/asound/ADA2/pcm0c/sub0/status; do
	printf '%s: %s\n' "${s#/proc/asound/ADA2/}" "$(head -n 1 "$s" 2>/dev/null)"; done; }
context() {
	# Read only: frequency, governor and temperatures; the audio DMA's interrupts and their threads (A30).
	for c in /sys/devices/system/cpu/cpu[0-9]*/cpufreq; do
		echo "  ${c%/cpufreq}: $(cat "$c/scaling_governor" 2>/dev/null) $(cat "$c/scaling_cur_freq" 2>/dev/null) kHz"
	done
	for z in /sys/class/thermal/thermal_zone*; do echo "  $(cat "$z/type" 2>/dev/null): $(cat "$z/temp" 2>/dev/null)"; done
	grep -i -E 'i2s|dma|ffb20000' /proc/interrupts | sed 's/^/  /'
	for p in /proc/[0-9]*; do
		c=$(cat "$p/comm" 2>/dev/null)
		case "$c" in irq/4[12]-*|*i2s*|*dma*)
			echo "  pid ${p#/proc/} $c: cpu rtprio policy $(cut -d' ' -f39-41 "$p/stat" 2>/dev/null)" ;;
		esac
	done
}
restart() {
	log "restart acvs"
	# A kern-lat still alive would hold ADA2 and MPC could not open it.
	for p in $(pidof kern-lat 2>/dev/null); do kill -TERM "$p" 2>/dev/null; done
	sleep 3
	for p in $(pidof kern-lat 2>/dev/null); do kill -KILL "$p" 2>/dev/null; done
	systemctl start acvs; echo "systemctl start: exit $?"
	i=0
	while [ $i -lt 60 ]; do
		grep -q RUNNING /proc/asound/ADA2/pcm0p/sub0/status 2>/dev/null && break
		sleep 1; i=$((i + 1))
	done
	log "after restart (${i} s)"
	systemctl is-active acvs; pidof MPC; pcm_state
	log "done"
}

log "start, mode $MODE $*; limit ${LIMIT} s; MPC pid $(pidof MPC)"
[ -x "$T" ] || { log "no $T"; exit 1; }
if pidof kern-engine kern-ui kern-launch kern-surf kern-drm kern-tone kern-lat > /dev/null; then
	log "a KERN process runs ($(pidof kern-engine kern-ui kern-launch kern-surf kern-drm kern-tone kern-lat)); not running"
	exit 1
fi
for p in /proc/[0-9]*; do
	if ls -l "$p/fd" 2>/dev/null | grep -q '/dev/watchdog'; then
		log "a process holds /dev/watchdog (pid ${p#/proc/} $(cat "$p/comm" 2>/dev/null)); stopping MPC may reboot the Force. Not running."
		exit 1
	fi
done
pcm_state

trap restart EXIT
trap 'exit 1' INT TERM HUP
log "stop acvs"
systemctl stop acvs; echo "systemctl stop: exit $?"
i=0
while [ $i -lt 20 ] && pidof MPC > /dev/null; do sleep 1; i=$((i + 1)); done
log "MPC gone after ${i} s: pid '$(pidof MPC)'"
pidof MPC > /dev/null && { log "MPC still running; not measuring"; exit 1; }
pcm_state
log "context (read only)"; context
sleep 3

log "kern-lat $MODE $*  (limit ${LIMIT} s)"
$T "$MODE" "$@" &
PID=$!
i=0
while [ $i -lt "$LIMIT" ] && kill -0 "$PID" 2>/dev/null; do sleep 1; i=$((i + 1)); done
if kill -0 "$PID" 2>/dev/null; then
	log "time limit ${LIMIT} s: SIGTERM to $PID (kern-lat stops its streams and prints its RESULT)"
	kill -TERM "$PID" 2>/dev/null
	j=0
	while [ $j -lt 5 ] && kill -0 "$PID" 2>/dev/null; do sleep 1; j=$((j + 1)); done
	kill -0 "$PID" 2>/dev/null && { log "still alive: kill -9 $PID"; kill -KILL "$PID" 2>/dev/null; sleep 1; }
fi
wait "$PID"; echo "kern-lat exit $? after ${i} s"
log "context after the run (read only)"; context
log "kernel messages since the stop"; dmesg | grep -i -E 'jp07|ada2|i2s|xrun|snd|dma' | tail -n 20
# The EXIT trap restarts acvs.
