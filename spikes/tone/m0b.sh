#!/bin/sh
# SPIKE (M0b): stops MPC, runs kern-tone against ADA2, restarts MPC. Runs on the Force from /tmp (RAM), detached
# from SSH so a dropped connection cannot leave MPC stopped:
#   setsid sh /tmp/m0b.sh [full|listen] > /tmp/m0b.log 2>&1 < /dev/null &
# full (default): rates, capture, tones, memory. listen: waits 8 s after MPC stops, so the codec drops to standby
# and a listener gets a cue, then plays `kern-tone ident` (about 44 s).
# Writes nothing outside /tmp. The EXIT trap restarts acvs whatever happens.
set -u
MODE=${1:-full}
T=/tmp/kern-tone
log() { echo "== $(cut -d' ' -f1 /proc/uptime) $*"; }
mem() { grep -E '^(MemTotal|MemFree|MemAvailable|Cached|Unevictable|Mlocked|AnonPages|Shmem|CmaFree):' /proc/meminfo; }
pcm_state() { for s in /proc/asound/ADA2/pcm0p/sub0/status /proc/asound/ADA2/pcm0c/sub0/status; do
	printf '%s: %s\n' "${s#/proc/asound/ADA2/}" "$(head -n 1 "$s")"; done; }
restart() {
	log "restart acvs"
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
trap restart EXIT
trap 'exit 1' INT TERM HUP

log "start, mode $MODE; MPC pid $(pidof MPC)"
pcm_state
log "stop acvs"
systemctl stop acvs; echo "systemctl stop: exit $?"
i=0
while [ $i -lt 20 ] && pidof MPC > /dev/null; do sleep 1; i=$((i + 1)); done
log "MPC gone after ${i} s: pid '$(pidof MPC)'"
pcm_state
codec() { journalctl -k -o short-monotonic --no-pager | grep jp07 | tail -n "$1" | sed -r 's/^(\[ *[0-9.]+\]) [^ ]+ /\1 /'; }

if [ "$MODE" = listen ]; then
	log "waiting 8 s; the codec drops to standby 5 s after its last stream closes"
	sleep 8
	log "codec power changes so far"; codec 4
	log "ident";               $T ident ADA2;          echo "exit $?"
	log "codec power changes"; codec 4
	exit 0
fi

sleep 2
log "meminfo, MPC stopped"; mem

log "info";                $T info ADA2;           echo "exit $?"
log "capture 44100";       $T capture ADA2 44100;  echo "exit $?"
log "play 44100";          $T play ADA2 44100;     echo "exit $?"
sleep 1
log "play 48000";          $T play ADA2 48000;     echo "exit $?"
log "capture 48000";       $T capture ADA2 48000;  echo "exit $?"
log "kernel messages since the stop"; dmesg | tail -n 25
