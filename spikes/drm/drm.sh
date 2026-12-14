#!/bin/sh
# SPIKE (M1): runs kern-drm on the Force from /tmp (RAM). Modelled on spikes/surface/surf.sh (05 §8).
#   sh /tmp/drm.sh info                     read-only, MPC keeps running; seconds
#   sh /tmp/drm.sh gl                       Mesa on the panfrost render node, no display; MPC keeps running
#   setsid sh /tmp/drm.sh draw [frames] [hold_s] [touch_s] > /tmp/drm.log 2>&1 < /dev/null &
#                                           INVASIVE: stops acvs, MPC is down about 50 s
#   setsid sh /tmp/drm.sh touch [timeout_s] > /tmp/drm.log 2>&1 < /dev/null &
#                                           INVASIVE: guided touch check, MPC down about 1 minute, at most about 5.5
# draw: detached from SSH so a dropped connection cannot leave MPC stopped; follow it with
#   tail -f /tmp/drm.log
# It stops acvs, lists who holds /dev/dri, runs kern-drm draw with a time limit, restarts acvs from the EXIT trap.
# Writes nothing outside /tmp. kern-drm turns Mesa's shader cache off (it would try /root/.cache).
set -u
MODE=${1:-info}
[ $# -gt 0 ] && shift
T=/tmp/kern-drm
LIMIT=${KERN_DRM_LIMIT:-90}
[ "$MODE" = touch ] && LIMIT=${KERN_DRM_LIMIT:-330}   # seconds; kern-drm's own alarm() fires earlier
log() { echo "== $(cut -d' ' -f1 /proc/uptime) $*"; }
holders() {
	for p in /proc/[0-9]*; do
		f=$(ls -l "$p/fd" 2>/dev/null | grep -o '/dev/dri/[a-zA-Z0-9]*' | sort -u | tr '\n' ' ')
		[ -n "$f" ] && echo "  pid ${p#/proc/} $(cat "$p/comm" 2>/dev/null): $f"
	done
}
restart() {
	log "restart acvs"
	# A kern-drm still alive would hold the DRM master and MPC could not draw.
	for p in $(pidof kern-drm 2>/dev/null); do kill -KILL "$p" 2>/dev/null; done
	systemctl start acvs; echo "systemctl start: exit $?"
	i=0
	while [ $i -lt 30 ] && ! pidof MPC > /dev/null; do sleep 1; i=$((i + 1)); done
	sleep 5
	log "after restart (${i} s + 5 s)"
	systemctl is-active acvs; pidof MPC
	log "/dev/dri holders now:"; holders
	log "done"
}

log "start, mode $MODE; MPC pid $(pidof MPC)"
[ -x "$T" ] || { log "no $T"; exit 1; }
log "/dev/dri holders while MPC runs:"; holders

case "$MODE" in
info)
	log "kern-drm info (read-only)"; $T info; echo "exit $?"
	log "done"; exit 0 ;;
gl)
	log "kern-drm gl (render node, no display; MPC keeps running)"
	EGL_LOG_LEVEL=debug LIBGL_DEBUG=verbose $T gl "$@"; echo "exit $?"
	log "kernel messages (panfrost)"; dmesg | grep -i -E 'panfrost|drm' | tail -n 15
	log "done"; exit 0 ;;
draw|touch) ;;
*) log "unknown mode $MODE (info|gl|draw|touch)"; exit 1 ;;
esac

for p in /proc/[0-9]*; do
	if ls -l "$p/fd" 2>/dev/null | grep -q '/dev/watchdog'; then
		log "a process holds /dev/watchdog (pid ${p#/proc/} $(cat "$p/comm" 2>/dev/null)); stopping MPC may reboot the Force. Not running."
		exit 1
	fi
done
log "read-only listing first"; $T info > /tmp/drm-info.log 2>&1; echo "info exit $? (in /tmp/drm-info.log)"

trap restart EXIT
trap 'exit 1' INT TERM HUP
log "stop acvs"
systemctl stop acvs; echo "systemctl stop: exit $?"
i=0
while [ $i -lt 20 ] && pidof MPC > /dev/null; do sleep 1; i=$((i + 1)); done
log "MPC gone after ${i} s: pid '$(pidof MPC)'"
pidof MPC > /dev/null && { log "MPC still running; not drawing"; exit 1; }
log "/dev/dri holders with MPC stopped (expected: none):"; holders
sleep 3   # the frozen screen is the cue

log "kern-drm $MODE $*  (limit ${LIMIT} s)"
EGL_LOG_LEVEL=debug LIBGL_DEBUG=verbose $T "$MODE" "$@" &
PID=$!
i=0
while [ $i -lt "$LIMIT" ] && kill -0 "$PID" 2>/dev/null; do sleep 1; i=$((i + 1)); done
if kill -0 "$PID" 2>/dev/null; then
	log "time limit ${LIMIT} s: kill -9 $PID"
	kill -KILL "$PID" 2>/dev/null; sleep 1
fi
if kill -0 "$PID" 2>/dev/null; then
	log "kern-drm $PID still alive after kill -9 (stuck in the kernel?); MPC may not get the display: power-cycle"
else
	wait "$PID"; echo "kern-drm exit $? after ${i} s"
fi
log "kernel messages since the stop"; dmesg | grep -i -E 'drm|panfrost|rockchip|dsi|vop|ili21' | tail -n 25
# The EXIT trap restarts acvs.
